#include "http_client.h"
#include "i18n_strings.h"
#include "AppManager.hpp"
#include "AppRegistry.hpp"
#include "CoreUpdate.hpp"
#include "PartitionTableRead.hpp"
#include "PartitionTableWrite.hpp"
#include "PoolAllocator.hpp"
#include "board.h"
#include "config.h"
#include "market_auth.h"
#include "install_receipts.h"
#include "HttpRange.hpp"
#include "QueryValue.hpp"
#include "HttpTransport.hpp"
#include "HubClock.hpp"
#include "HttpsRedirect.hpp"

#include "esp_crt_bundle.h"
#include "esp_crc.h"
#include "esp_flash.h"
#include "esp_flash_partitions.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_system.h"
#include "psa/crypto.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <strings.h>
#include <string>
#include <utility>
#include <vector>

namespace {
const char *TAG = "installer";
const char *install_error = kInstallDownloadFailed;
bool manifest_account_required = false;
bool manifest_catalog_changed = false;
const std::atomic<bool> *install_cancel = nullptr;
LocalInstallRead local_install_read = nullptr;
void *local_install_context = nullptr;
bool install_cancelled() {
    if (!install_cancel || !install_cancel->load()) return false;
    install_error = "Installation cancelled";
    return true;
}
constexpr uint32_t kPartitionTableOffset = partition_table::kOffset;
constexpr uint32_t kPartitionTableSize = partition_table::kSectorSize;
constexpr uint32_t kAppAlignment = 0x10000;
constexpr uint32_t kSector = 0x1000;

class HttpGet {
public:
    explicit HttpGet(const char *url, uint32_t range_offset = 0, uint32_t range_size = 0,
                     const char *credential = nullptr, const char *body = nullptr) {
        if (!https_redirect::safe(url) || (credential && !*credential)) return;
        body_=body;
        range_size_ = range_size;
        range_offset_ = range_offset;
        authenticated_ = credential != nullptr;
        esp_http_client_config_t config = {};
        config.url = url;
        config.method = body?HTTP_METHOD_POST:HTTP_METHOD_GET;
        config.timeout_ms = 30000;
        config.buffer_size = 4096;
        // The request line includes the signed URL. IDF's default 512-byte TX
        // buffer cannot also hold Range and the normal headers (or a device
        // bearer header). Reserve a bounded header budget in addition to the
        // manifest URL limit; receive-buffer size does not enlarge this buffer.
        config.buffer_size_tx = MANIFEST_URL_LEN + 1536;
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.disable_auto_redirect = true;
        config.user_data = this;
        config.event_handler = [](esp_http_client_event_t *event) -> esp_err_t {
            auto *self = static_cast<HttpGet *>(event->user_data);
            if (!self || event->event_id != HTTP_EVENT_ON_HEADER || !event->header_key) return ESP_OK;
            if (!strcasecmp(event->header_key, "Location")) {
                // Location 不截断，重复头也不能被接受。
                if (self->seen_location_ || !https_redirect::safe(event->header_value)) {
                    self->invalid_location_ = true;
                } else {
                    self->location_ = event->header_value;
                }
                self->seen_location_ = true;
            }
            if (!strcasecmp(event->header_key, "Content-Range")) {
                // 拒绝重复 Header；多个中间层对重复值的解释可能不同。
                self->valid_range_ = !self->seen_range_ &&
                    http_range::matches(event->header_value, self->range_offset_, self->range_size_);
                self->seen_range_ = true;
            }
            if (!strcasecmp(event->header_key, "Content-Encoding") &&
                (!event->header_value || strcasecmp(event->header_value, "identity"))) self->encoded_ = true;
            if (self->trusted_clock_ && !strcasecmp(event->header_key, "Date"))
                self->hub_date_.observe(event->header_value);
            return ESP_OK;
        };
        if (!transport_.Configure(config)) return;
        trusted_clock_ = authenticated_ && transport_.UsesNativeTls() && !strncmp(url, "https://", 8);
        client_ = esp_http_client_init(&config);
        if(client_&&body)esp_http_client_set_header(client_,"Content-Type","application/json");
        if (client_ && authenticated_) {
            char header[544] = {};
            char device[18] = {};
            const int length = snprintf(header, sizeof(header), "Bearer %s", credential);
            if (length < 0 || static_cast<size_t>(length) >= sizeof(header) ||
                !market_auth_identity(device,sizeof(device)) ||
                esp_http_client_set_header(client_, "Device-Id", device) != ESP_OK ||
                esp_http_client_set_header(client_, "Authorization", header) != ESP_OK) {
                esp_http_client_cleanup(client_);
                client_ = nullptr;
            }
        }
        if (client_ && range_size) {
            // Range 端点在生成 Header 前做减法形式的边界检查，避免恶意
            // manifest 让 offset + size - 1 在 uint32_t 中回绕。
            if (range_offset > UINT32_MAX - (range_size - 1)) {
                esp_http_client_cleanup(client_);
                client_ = nullptr;
            } else {
                char range[64] = {};
                const int written = snprintf(range, sizeof(range), "bytes=%lu-%lu",
                                             static_cast<unsigned long>(range_offset),
                                             static_cast<unsigned long>(range_offset + range_size - 1));
                if (written < 0 || static_cast<size_t>(written) >= sizeof(range) ||
                    esp_http_client_set_header(client_, "Range", range) != ESP_OK) {
                    esp_http_client_cleanup(client_);
                    client_ = nullptr;
                }
            }
        }
    }
    ~HttpGet() { if (client_) esp_http_client_cleanup(client_); }
    bool open(bool ranged) {
        if (!client_) { ESP_LOGW(TAG, "HTTP client initialization failed"); return false; }
        int64_t length = -1;
        for (unsigned redirects = 0;; ++redirects) {
            seen_range_ = valid_range_ = encoded_ = false;
            seen_location_ = invalid_location_ = false;
            location_.clear();
            const auto opened = esp_http_client_open(client_,body_?strlen(body_):0);
            if (opened != ESP_OK) { ESP_LOGW(TAG, "HTTP request open failed: %d", opened); return false; }
            if(body_){size_t size=strlen(body_);for(size_t sent=0;sent<size;){int n=esp_http_client_write(client_,body_+sent,size-sent);if(n<=0)return false;sent+=n;}}
            length = esp_http_client_fetch_headers(client_);
            status_ = esp_http_client_get_status_code(client_);
            if (status_ != 307 && status_ != 308) break;
            // Hub 的短期下载票据跳转到对象存储；仅无 Authorization 的
            // 二进制流允许跳转，Range 会保留。最多三跳且每跳验证 HTTPS。
            if (authenticated_ || redirects >= 3 || invalid_location_ ||
                !seen_location_ || location_.empty()) {
                ESP_LOGW(TAG, "HTTP redirect rejected: authenticated=%d hops=%u invalid=%d present=%d",
                         authenticated_, redirects, invalid_location_, seen_location_);
                return false;
            }
            esp_http_client_close(client_);
            // fetch_headers may already have cached the redirect's HTML body.
            // Closing/reopening the transport resets the parser, but IDF does
            // not clear that cached body. Never prepend it to firmware bytes.
            if (esp_http_client_clear_response_buffer(client_) != ESP_OK) return false;
            if (esp_http_client_set_url(client_, location_.c_str()) != ESP_OK) return false;
        }
        /* Range 是协议的一部分：服务器不支持 206 时不能把整包错当成一个片段。 */
        // 对 Range 响应必须严格匹配请求长度；否则服务器返回短包或错误
        // Content-Range 时，后续写 Flash 不能把不完整数据当成成功。
        const bool accepted = length >= 0 && !encoded_ && status_ == (ranged ? 206 : 200) &&
               (!ranged || (valid_range_ && static_cast<uint64_t>(length) == range_size_));
        if (!accepted) ESP_LOGW(TAG, "HTTP response rejected: status=%d length=%lld ranged=%d range_valid=%d encoded=%d",
                               status_, static_cast<long long>(length), ranged, valid_range_, encoded_);
        return accepted;
    }
    int read(char *data, int length) { return client_ ? esp_http_client_read(client_, data, length) : -1; }
    bool complete() const { return client_ && esp_http_client_is_complete_data_received(client_); }
    int status() const { return status_; }
    void sync_clock_if_unset() const {
        if (complete()) hub_date_.use_if_unset();
    }
    template <class SetClock>
    bool sync_clock_if_unset(std::time_t current, SetClock set_clock) const {
        return complete() && hub_date_.use_if_unset(current, set_clock);
    }
private:
 const char *body_=nullptr;
    int status_ = 0;
    HttpTransport transport_;
    esp_http_client_handle_t client_ = nullptr;
    uint32_t range_size_ = 0;
    uint32_t range_offset_ = 0;
    bool seen_range_ = false, valid_range_ = false, encoded_ = false;
    bool authenticated_ = false, seen_location_ = false, invalid_location_ = false;
    bool trusted_clock_ = false;
    hub_clock::DateHeader hub_date_;
    std::string location_;
};

using Write = bool (*)(const uint8_t *, size_t, void *);

bool stream(const char *url, uint32_t source_offset, uint32_t length, Write writer, void *context,
            InstallProgress progress = nullptr, void *progress_context = nullptr,
            const char *stage = "Download", bool report_complete = true)
{
    if (!url || !writer || !context || !length ||
        source_offset > UINT32_MAX - (length - 1)) return false;
    const bool local = local_install_read != nullptr;
    std::unique_ptr<HttpGet> http;
    if (!local) {
        http.reset(new (std::nothrow) HttpGet(url, source_offset, length));
        if (!http || !http->open(true)) return false;
    }
    // TLS handshakes share this worker's stack with installer state. Keep the
    // bounded transfer buffer off that stack, and fail cleanly on low memory.
    constexpr size_t buffer_size = 4096;
    std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[buffer_size]);
    if (!buffer) return false;
    uint32_t received = 0;
    unsigned last_percent = 0;
    if (progress) progress(stage, 0, progress_context);
    while (received < length) {
        if (install_cancelled()) return false;
        const int request = static_cast<int>(std::min<uint32_t>(buffer_size, length - received));
        const int count = local
            ? (local_install_read(source_offset + received, buffer.get(), request, local_install_context) ? request : -1)
            : http->read(reinterpret_cast<char *>(buffer.get()), request);
        if (count <= 0 || static_cast<uint32_t>(count) > length - received || !writer(buffer.get(), count, context)) {
            ESP_LOGW(TAG, "HTTP stream failed: read=%d received=%lu expected=%lu", count,
                     static_cast<unsigned long>(received), static_cast<unsigned long>(length));
            return false;
        }
        received += static_cast<uint32_t>(count);
        const unsigned percent = static_cast<uint64_t>(received) * 100 / length;
        if (progress && percent < 100 && percent / 5 != last_percent / 5) {
            progress(stage, percent, progress_context);
            last_percent = percent;
        }
    }
    if (!local) {
        char extra = 0;
        if (http->read(&extra, 1) != 0 || !http->complete()) return false;
    }
    if (progress && report_complete) progress(stage, 100, progress_context);
    return true;
}

bool fetch_exact(const char *url, uint32_t offset, uint32_t length, uint8_t *out)
{
    struct Reader { uint8_t *dst; uint32_t at = 0; } reader{out};
    return stream(url, offset, length, [](const uint8_t *data, size_t size, void *ctx) {
        auto *r = static_cast<Reader *>(ctx);
        memcpy(r->dst + r->at, data, size); r->at += static_cast<uint32_t>(size); return true;
    }, &reader);
}

const char *finish_sha256(psa_hash_operation_t *hash, const char *expected)
{
    uint8_t digest[32] = {};
    size_t length = 0;
    if (!expected || psa_hash_finish(hash, digest, sizeof(digest), &length) != PSA_SUCCESS ||
        length != sizeof(digest)) return kInstallVerificationFailed;
    static constexpr char hex[] = "0123456789abcdef";
    char actual[65] = {};
    for (size_t i = 0; i < sizeof(digest); ++i) { actual[i * 2] = hex[digest[i] >> 4]; actual[i * 2 + 1] = hex[digest[i] & 0xf]; }
    return strcasecmp(actual, expected) == 0 ? nullptr : kInstallChecksumMismatch;
}

bool hash_matches(psa_hash_operation_t *hash, const char *expected)
{
    return !finish_sha256(hash, expected);
}

struct DataWriter {
    const esp_partition_t *partition;
    uint32_t offset = 0;
    psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
    ~DataWriter() { psa_hash_abort(&hash); }
};

bool write_data(const uint8_t *data, size_t count, void *context)
{
    auto *writer = static_cast<DataWriter *>(context);
    if (!writer->partition || writer->offset > writer->partition->size ||
        count > writer->partition->size - writer->offset ||
        esp_partition_write(writer->partition, writer->offset, data, count) != ESP_OK ||
        psa_hash_update(&writer->hash, data, count) != PSA_SUCCESS) return false;
    writer->offset += static_cast<uint32_t>(count);
    return true;
}
bool write_app(const uint8_t *data, size_t count, void *context) { return static_cast<AppManager *>(context)->write_chunk(data, count); }

struct HashOnly {
    psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
    bool update_failed = false;
    ~HashOnly() { psa_hash_abort(&hash); }
};

bool hash_only_write(const uint8_t *data, size_t count, void *context) {
    auto *writer = static_cast<HashOnly *>(context);
    if (!writer) return false;
    writer->update_failed = !data || !count || psa_hash_update(&writer->hash, data, count) != PSA_SUCCESS;
    return !writer->update_failed;
}

const char *verify_merged_sha256(const ManifestApp &app, InstallProgress progress, void *context) {
    HashOnly writer;
    if (!app.sha256[0] || psa_hash_setup(&writer.hash, PSA_ALG_SHA_256) != PSA_SUCCESS)
        return kInstallVerificationFailed;
    if (!stream(app.bin_url, 0, static_cast<uint32_t>(app.size), hash_only_write,
                &writer, progress, context, "Verify package", false))
        return writer.update_failed ? kInstallVerificationFailed : kInstallDownloadFailed;
    const char *error = finish_sha256(&writer.hash, app.sha256);
    if (!error && progress) progress("Verify package", 100, context);
    return error;
}

bool align_up(uint32_t value, uint32_t alignment, uint32_t *out)
{
    if (!out || !alignment || (alignment & (alignment - 1)) || value > UINT32_MAX - (alignment - 1)) return false;
    *out = (value + alignment - 1) & ~(alignment - 1);
    return true;
}
esp_partition_subtype_t data_subtype(const char *subtype)
{
    if (!strcmp(subtype, "spiffs")) return ESP_PARTITION_SUBTYPE_DATA_SPIFFS;
    if (!strcmp(subtype, "littlefs")) return ESP_PARTITION_SUBTYPE_DATA_LITTLEFS;
    if (!strcmp(subtype, "fat")) return ESP_PARTITION_SUBTYPE_DATA_FAT;
    return ESP_PARTITION_SUBTYPE_ANY;
}

// IDF 的表校验检查 magic/MD5/Flash 上界，不检查重叠、重复 label
// 或整数加法回绕。动态写表必须额外检查这些布局条件。
bool valid_table_geometry(const std::vector<esp_partition_info_t> &entries, uint32_t flash_size)
{
    if (entries.empty()) return false;
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto &a = entries[i];
        if (a.magic != ESP_PARTITION_MAGIC || !a.pos.size || a.pos.offset < 0x9000 ||
            a.pos.offset > flash_size || a.pos.size > flash_size - a.pos.offset ||
            (a.pos.offset & (kSector - 1)) || (a.pos.size & (kSector - 1)) ||
            !a.label[0] || !memchr(a.label, 0, sizeof(a.label)) ||
            (a.type != ESP_PARTITION_TYPE_APP && a.type != ESP_PARTITION_TYPE_DATA) ||
            (a.type == ESP_PARTITION_TYPE_APP && (a.pos.offset & (kAppAlignment - 1)))) return false;
        for (size_t j = 0; j < i; ++j) {
            const auto &b = entries[j];
            if (!strncmp(reinterpret_cast<const char *>(a.label), reinterpret_cast<const char *>(b.label), sizeof(a.label)) ||
                (a.pos.offset < b.pos.offset + b.pos.size && b.pos.offset < a.pos.offset + a.pos.size)) return false;
        }
    }
    return true;
}

bool recovery_boundaries_match(const std::vector<esp_partition_info_t> &entries)
{
    const esp_partition_t *fixed[] = {
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, "nvs"),
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, "otadata"),
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_PHY, "phy_init"),
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, "factory")};
    for (const auto *partition : fixed) if (!partition) return false;
    const uint64_t pool_begin = uint64_t(fixed[3]->address) + fixed[3]->size;
    bool found[4] = {};
    for (const auto &entry : entries) {
        bool protected_partition = false;
        for (size_t i = 0; i < 4; ++i) {
            if (strncmp(reinterpret_cast<const char *>(entry.label), fixed[i]->label, sizeof(entry.label))) continue;
            if (found[i] || entry.type != fixed[i]->type || entry.subtype != fixed[i]->subtype ||
                entry.pos.offset != fixed[i]->address || entry.pos.size != fixed[i]->size || entry.flags != 0) return false;
            found[i] = protected_partition = true;
        }
        // 恢复区之间的对齐空洞也不属于可分配动态池。
        if (!protected_partition && entry.pos.offset < pool_begin) return false;
    }
    return found[0] && found[1] && found[2] && found[3];
}

bool read_current_table(std::vector<esp_partition_info_t> *entries, uint32_t flash_size)
{
    partition_table::RawTable raw;
    int count = 0;
    if (!partition_table::ReadChecksummed(raw, count)) return false;
    entries->clear();
    for (int i = 0; i < count; ++i) {
        const auto &info = raw[i];
        if (info.pos.offset > flash_size || info.pos.size > flash_size - info.pos.offset) return false;
        entries->push_back(info);
    }
    return valid_table_geometry(*entries, flash_size) && recovery_boundaries_match(*entries);
}

bool protected_entry(const esp_partition_info_t &e, const char *label, uint8_t type, uint8_t subtype)
{
    return e.type == type && e.subtype == subtype && strncmp(reinterpret_cast<const char *>(e.label), label, 16) == 0;
}

bool source_table_matches(const uint8_t *raw, const ManifestApp &app)
{
    if (!raw) return false;
    // 网络缓冲区只保证 byte 对齐；先复制到对齐存储，再交给 IDF 的
    // esp_partition_table_verify，避免在 Xtensa/RISC-V 上产生未对齐访问。
    alignas(4) std::array<uint8_t, kPartitionTableSize> aligned{};
    memcpy(aligned.data(), raw, aligned.size());
    raw = aligned.data();
    int count = 0;
    if (esp_partition_table_verify(reinterpret_cast<const esp_partition_info_t *>(raw), true, &count) != ESP_OK ||
        count <= 0 || static_cast<size_t>(count) > kPartitionTableSize / sizeof(esp_partition_info_t)) return false;
    const auto *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    const auto *nvs = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, "nvs");
    const auto *otadata = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, "otadata");
    const auto *phy = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_PHY, "phy_init");
    if (!factory || !nvs || !otadata || !phy) return false;
    bool app_found = false, nvs_found = false, ota_found = false, phy_found = false, factory_found = false;
    bool data_found[MANIFEST_MAX_INSTALL_PARTITIONS] = {};
    std::vector<esp_partition_info_t> entries;
    for (int i = 0; i < count; ++i) {
        esp_partition_info_t e;
        memcpy(&e, raw + i * sizeof(e), sizeof(e));
        entries.push_back(e);
        const char *label = reinterpret_cast<const char *>(e.label);
        if (e.type == ESP_PARTITION_TYPE_DATA && e.subtype == ESP_PARTITION_SUBTYPE_DATA_NVS && !strncmp(label, "nvs", 16)) {
            nvs_found = e.pos.offset == nvs->address && e.pos.size == nvs->size;
        }
        if (e.type == ESP_PARTITION_TYPE_DATA && e.subtype == ESP_PARTITION_SUBTYPE_DATA_OTA && !strncmp(label, "otadata", 16)) {
            ota_found = e.pos.offset == otadata->address && e.pos.size == otadata->size;
        }
        if (e.type == ESP_PARTITION_TYPE_DATA && e.subtype == ESP_PARTITION_SUBTYPE_DATA_PHY && !strncmp(label, "phy_init", 16)) {
            phy_found = e.pos.offset == phy->address && e.pos.size == phy->size;
        }
        if (e.type == ESP_PARTITION_TYPE_APP && e.subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY && !strncmp(label, "factory", 16)) {
            // This table describes downloaded byte ranges, never the device's
            // live recovery table. Compact source envelopes carry no Core.
            // Destination writes separately enforce recovery_boundaries_match.
            factory_found = e.pos.offset == factory->address && e.pos.size >= kAppAlignment &&
                            !(e.pos.size & (kSector - 1)) && e.flags == 0;
        }
        if (e.type == ESP_PARTITION_TYPE_APP && e.subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0 && !strncmp(label, "app", 16)) {
            if (e.pos.offset != app.app_source_offset || e.pos.size < app.app_partition_size) return false;
            app_found = true;
        }
        for (int p = 0; p < app.install_partition_count; ++p) {
            const auto &want = app.install_partitions[p];
            const uint8_t subtype = data_subtype(want.subtype);
            if (e.type == ESP_PARTITION_TYPE_DATA && e.subtype == subtype && !strncmp(label, want.label, 16)) {
                    if (e.pos.offset != want.source_offset || e.pos.size < want.partition_size) return false;
                data_found[p] = true;
            }
        }
    }
    for (int p = 0; p < app.install_partition_count; ++p) if (!data_found[p]) return false;
    uint32_t flash_size = 0;
    return count == 5 + app.install_partition_count &&
           esp_flash_get_size(nullptr, &flash_size) == ESP_OK && valid_table_geometry(entries, flash_size) &&
           app_found && nvs_found && ota_found && phy_found && factory_found;
}

struct DynamicPlan {
    std::vector<esp_partition_info_t> entries;
    std::vector<esp_partition_info_t> previous_entries;
    esp_partition_info_t app{};
    std::vector<esp_partition_info_t> data;
    std::vector<std::string> data_labels; /* source partition -> target label */
    char previous_label[16] = {};
    std::vector<std::string> previous_data_labels;
};

bool same_label(const esp_partition_info_t &entry, const char *label) {
    return label && strncmp(reinterpret_cast<const char *>(entry.label), label, sizeof(entry.label)) == 0;
}

bool dynamic_app(const esp_partition_info_t &entry) {
    return entry.type == ESP_PARTITION_TYPE_APP &&
           entry.subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_MIN &&
           entry.subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MAX;
}

bool normalize_ota_subtypes(std::vector<esp_partition_info_t> *entries)
{
    // IDF 6.0.x 只统计从 ota_0 开始连续存在的槽位。卸载中间槽后必须
    // 重新编号，否则 esp_ota_set_boot_partition 会拒绝其后的 App。
    unsigned index = 0;
    for (auto &entry : *entries) {
        if (!dynamic_app(entry)) continue;
        if (index >= 16) return false;
        entry.subtype = static_cast<uint8_t>(ESP_PARTITION_SUBTYPE_APP_OTA_MIN + index++);
    }
    return true;
}

/*
 * 新布局优先保留旧版的可执行文件和资源。空间或资源标签冲突时，
 * 调用方只有收到明确确认才可采用复用旧范围的布局。
 * 其它应用的分区始终保留原址。
 */
bool build_dynamic_table(const ManifestApp &app, uint32_t flash_size, DynamicPlan *plan,
                         bool keep_previous = false) {
    if (!plan || app.install_partition_count < 0 ||
        app.install_partition_count > MANIFEST_MAX_INSTALL_PARTITIONS) return false;
    std::vector<esp_partition_info_t> current;
    if (!read_current_table(&current, flash_size)) return false;

    const auto factory_it = std::find_if(current.begin(), current.end(), [](const auto &e) {
        return protected_entry(e, "factory", ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY);
    });
    if (factory_it == current.end()) return false;

    std::unique_ptr<AppRegistry> registry(new (std::nothrow) AppRegistry{});
    if (!registry || !app_registry_load(registry.get())) return false;
    const InstalledAppRecord *old_record = app_registry_find(*registry, app.id);
    if (!old_record && registry->count >= XIAOKE_MAX_INSTALLED_APPS) {
        install_error = "App slots full. Remove one";
        return false;
    }
    const esp_partition_info_t *old_app = nullptr;
    std::vector<esp_partition_info_t> old_data;
    for (const auto &entry : current) {
        if (!dynamic_app(entry)) continue;
        if (old_record && same_label(entry, old_record->label)) old_app = &entry;
        /* 初始五分区 app 是未注册的可替换占位槽；已注册的 app 不能被另一应用覆盖。 */
        if (!old_record && same_label(entry, APP_PARTITION_NAME)) {
            bool tracked = false;
            for (size_t i = 0; i < registry->count; ++i) {
                tracked = tracked || (registry->apps[i].valid && same_label(entry, registry->apps[i].label));
            }
            if (!tracked) old_app = &entry;
        }
    }
    if (old_record) {
        for (const auto &entry : current) {
            for (size_t i = 0; i < old_record->data_count; ++i) {
                if (entry.type == ESP_PARTITION_TYPE_DATA && entry.pos.offset >= factory_it->pos.offset + factory_it->pos.size &&
                    same_label(entry, old_record->data_labels[i])) old_data.push_back(entry);
            }
        }
        if (!old_app || old_app->pos.offset != old_record->address || old_app->pos.size != old_record->size ||
            old_data.size() != old_record->data_count) return false; /* 注册表与分区表不一致，拒绝覆盖。 */
    }
    const bool keep = keep_previous && old_app && old_record;

    uint32_t app_size = 0;
    // 可执行槽按实际镜像长度分配；源包中的编译预留容量不占用动态池。
    // 数据分区则保留其声明容量，不能按下载长度截短文件系统。
    // Address alignment is 64 KiB. Unsigned App lengths only need whole erase
    // sectors; sharing the last MMU page with read-only data is supported by
    // IDF partition mapping. Secure Boot v1 retains its 64 KiB size rule.
    uint32_t size_alignment = kAppAlignment;
#if !defined(CONFIG_SECURE_BOOT_V1_ENABLED) || !CONFIG_SECURE_BOOT_V1_ENABLED
    if (flash_size == 0x400000) size_alignment = kSector;
#endif
    if (!align_up(app.app_image_size, size_alignment, &app_size) || app_size < size_alignment || app_size > flash_size) return false;

    std::vector<esp_partition_info_t> retained;
    for (const auto &entry : current) {
        const bool fixed = protected_entry(entry, "nvs", ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS) ||
                           protected_entry(entry, "otadata", ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA) ||
                           protected_entry(entry, "phy_init", ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_PHY) ||
                           protected_entry(entry, "factory", ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY);
        bool remove = old_app && entry.pos.offset == old_app->pos.offset;
        for (const auto &data : old_data) remove = remove || entry.pos.offset == data.pos.offset;
        if (fixed || !remove || keep) retained.push_back(entry);
    }
    std::sort(retained.begin(), retained.end(), [](const auto &a, const auto &b) { return a.pos.offset < b.pos.offset; });

    const uint32_t pool_begin = factory_it->pos.offset + factory_it->pos.size;
    const auto allocate = [&](const std::vector<esp_partition_info_t> &entries, uint32_t size,
                              uint32_t alignment, uint32_t preferred, uint32_t *address) {
        std::vector<PoolRange> occupied;
        for (const auto &entry : entries) occupied.push_back({entry.pos.offset, entry.pos.size});
        return allocate_pool_range(occupied, pool_begin, flash_size, size, alignment, preferred, address);
    };
    uint32_t app_start = 0;
    if (!allocate(retained, app_size, kAppAlignment, old_app && !keep ? old_app->pos.offset : 0, &app_start)) {
        install_error = "Not enough space. Remove app";
        return false;
    }

    uint8_t subtype = old_record ? old_record->subtype : static_cast<uint8_t>(ESP_PARTITION_SUBTYPE_APP_OTA_0);
    if (!old_record || keep) {
        bool subtype_used[16] = {};
        for (const auto &entry : retained) {
            if (dynamic_app(entry)) subtype_used[entry.subtype - ESP_PARTITION_SUBTYPE_APP_OTA_MIN] = true;
        }
        if (subtype_used[subtype - ESP_PARTITION_SUBTYPE_APP_OTA_MIN]) {
            bool found = false;
            for (uint8_t n = 0; n < 16; ++n) {
                if (!subtype_used[n]) {
                    subtype = static_cast<uint8_t>(ESP_PARTITION_SUBTYPE_APP_OTA_MIN + n);
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
    }

    const auto available_app_label = [&](const char *label) {
        if (std::any_of(retained.begin(), retained.end(), [&](const auto &entry) {
                return same_label(entry, label);
            })) return false;
        for (int i = 0; i < app.install_partition_count; ++i)
            if (!strcmp(app.install_partitions[i].label, label)) return false;
        return true;
    };
    char label[16] = {};
    if (old_record && !keep) {
        strncpy(label, old_record->label, sizeof(label) - 1);
    } else if (available_app_label(APP_PARTITION_NAME)) {
        strncpy(label, APP_PARTITION_NAME, sizeof(label) - 1);
    } else {
        for (unsigned n = 1; n < 100 && !label[0]; ++n) {
            char candidate[16] = {};
            snprintf(candidate, sizeof(candidate), "app%u", n);
            if (available_app_label(candidate)) strncpy(label, candidate, sizeof(label) - 1);
        }
    }
    if (!label[0]) return false;

    plan->entries = retained;
    plan->app = {};
    plan->app.magic = ESP_PARTITION_MAGIC;
    plan->app.type = ESP_PARTITION_TYPE_APP;
    plan->app.subtype = subtype;
    plan->app.pos.offset = app_start;
    plan->app.pos.size = app_size;
    strncpy(reinterpret_cast<char *>(plan->app.label), label, sizeof(plan->app.label) - 1);
    plan->entries.push_back(plan->app);
    plan->data.clear();
    plan->data_labels.clear();

    for (int i = 0; i < app.install_partition_count; ++i) {
        const auto &want = app.install_partitions[i];
        /* App 二进制会按它自己的 label 查找资源分区，设备端不能偷偷
           把 assets 改名为 assets1，否则镜像虽然可启动但业务会丢资源。
           因此 label 必须保持源值；冲突交给用户卸载旧 App 或由发布者为
           不同 App 编译独立 label。 */
        const std::string target_label = want.label;
        if (keep)
            for (size_t j = 0; j < old_record->data_count; ++j)
                if (target_label == old_record->data_labels[j]) return false;
        if (std::any_of(plan->entries.begin(), plan->entries.end(), [&](const auto &e) {
                return same_label(e, target_label.c_str());
            })) { install_error = "Resource conflict. Remove app"; return false; }
        if (target_label.empty() || target_label.size() >= sizeof(plan->app.label)) return false;
        esp_partition_info_t data{};
        data.magic = ESP_PARTITION_MAGIC;
        data.type = ESP_PARTITION_TYPE_DATA;
        data.subtype = data_subtype(want.subtype);
        if (!align_up(want.partition_size, kSector, &data.pos.size) ||
            !allocate(plan->entries, data.pos.size, kSector, 0, &data.pos.offset)) {
            install_error = "Not enough space. Remove app";
            return false;
        }
        strncpy(reinterpret_cast<char *>(data.label), target_label.c_str(), sizeof(data.label) - 1);
        plan->data.push_back(data);
        plan->data_labels.push_back(target_label);
        plan->entries.push_back(data);
    }
    std::sort(plan->entries.begin(), plan->entries.end(), [](const auto &a, const auto &b) {
        return a.pos.offset < b.pos.offset;
    });
    for (size_t i = 1; i < plan->entries.size(); ++i) {
        if (plan->entries[i - 1].pos.offset + plan->entries[i - 1].pos.size > plan->entries[i].pos.offset)
            return false;
    }
    if (!normalize_ota_subtypes(&plan->entries)) return false;
    if (plan->entries.size() >= ESP_PARTITION_TABLE_MAX_LEN / sizeof(esp_partition_info_t))
        return false;
    for (const auto &entry : plan->entries) {
        if (same_label(entry, label)) { plan->app.subtype = entry.subtype; break; }
    }
    plan->previous_entries = std::move(current);
    if (keep) {
        strncpy(plan->previous_label, old_record->label, sizeof(plan->previous_label) - 1);
        for (size_t i = 0; i < old_record->data_count; ++i)
            plan->previous_data_labels.emplace_back(old_record->data_labels[i]);
    }
    return true;
}

bool write_dynamic_table(const std::vector<esp_partition_info_t> &entries)
{
    uint32_t flash_size = 0;
    if (esp_flash_get_size(nullptr, &flash_size) != ESP_OK || !valid_table_geometry(entries, flash_size) ||
        !recovery_boundaries_match(entries)) return false;
    alignas(4) std::array<uint8_t, kPartitionTableSize> raw{};
    raw.fill(0xff);
    if (entries.size() > (ESP_PARTITION_TABLE_MAX_LEN / sizeof(esp_partition_info_t)) - 1) return false;
    for (size_t i = 0; i < entries.size(); ++i) memcpy(raw.data() + i * sizeof(esp_partition_info_t), &entries[i], sizeof(esp_partition_info_t));
    auto *md5 = reinterpret_cast<esp_partition_info_t *>(raw.data() + entries.size() * sizeof(esp_partition_info_t));
    md5->magic = ESP_PARTITION_MAGIC_MD5;
    psa_hash_operation_t md5_hash = PSA_HASH_OPERATION_INIT;
    if (psa_hash_setup(&md5_hash, PSA_ALG_MD5) != PSA_SUCCESS ||
        psa_hash_update(&md5_hash, raw.data(), entries.size() * sizeof(esp_partition_info_t)) != PSA_SUCCESS) {
        psa_hash_abort(&md5_hash);
        return false;
    }
    uint8_t digest[16] = {};
    size_t digest_size = 0;
    if (psa_hash_finish(&md5_hash, digest, sizeof(digest), &digest_size) != PSA_SUCCESS || digest_size != sizeof(digest)) return false;
    memcpy(reinterpret_cast<uint8_t *>(md5) + ESP_PARTITION_MD5_OFFSET, digest, sizeof(digest));
    int count = 0;
    if (esp_partition_table_verify(reinterpret_cast<const esp_partition_info_t *>(raw.data()), true, &count) != ESP_OK ||
        count <= 0 || static_cast<size_t>(count) > kPartitionTableSize / sizeof(esp_partition_info_t)) return false;
    return partition_table::Write(raw.data(), raw.size());
}
} // namespace

static bool fetch_manifest(const char *url, ManifestIndex *out, const char *body,
                           const InstallTask *task)
{
    market_retry_install_receipt();
    manifest_account_required = false;manifest_catalog_changed=false;
    if (!url || !out) return false;
    // 清单只允许项目配置的两个 Hub 端点及其查询参数。对 CDN 的 bin
    // 请求从不携带设备令牌；禁止调用方把 Authorization 发给任意 URL。
    const auto endpoint = [url](const char *trusted) {
        const size_t length = strlen(trusted);
        return !strncmp(url, trusted, length) && (url[length] == '\0' || url[length] == '?');
    };
    const char *search=PLATFORM_BASE_URL "/api/v1/device/search";
    if (!endpoint(MARKET_INDEX_URL) && !endpoint(MARKET_DEVICE_INDEX_URL)&&!endpoint(search)) return false;
    if(body&&(!endpoint(search)||strlen(body)>1535))return false;
    // 设备市场没有匿名降级路径；公开/私有只表示应用可见范围。
    char token[513] = {};
    const bool authenticated = (endpoint(MARKET_DEVICE_INDEX_URL)||endpoint(search)) && market_auth_get(token, sizeof(token));
    if (!authenticated) {
        manifest_account_required = true;
        *out = ManifestIndex{};
        return false;
    }
    uint64_t user = 0, device = 0;
    if (task && (!market_auth_token_binding(token, user, device) || !task->belongs_to(user, device)))
        return false;
#if XIAOKE_CARD_ARTWORK
    const auto art_url = std::string(url) + (strchr(url, '?') ? "&" : "?") + "card_icons=1";
    if (art_url.size() >= MANIFEST_URL_LEN) return false;
    url = art_url.c_str();
#endif
    HttpGet http(url, 0, 0, token, body);
    if (!http.open(false)) {
        manifest_catalog_changed=http.status()==409;
        // 只相信 Hub TLS 请求明确返回的 401；超时、证书失败或 5xx
        // 不能误撤销账户连接。重新配对后才再次获取私有清单。
        if (http.status() == 401) {
            manifest_account_required = market_auth_clear_if(token);
            *out = ManifestIndex{};
        }
        return false;
    }
    // 设备每页只请求 8 项。给无 PSRAM 的板卡保留 TLS/Wi-Fi 堆空间，
    // 不为整个远端市场一次分配数百 KiB，也不接受无限增长的响应。
    constexpr size_t capacity = 64 * 1024;
    std::unique_ptr<char, decltype(&free)> json(static_cast<char *>(malloc(capacity)), free);
    if (!json) return false;
    size_t used = 0;
    for (;;) {
        const int count = http.read(json.get() + used, static_cast<int>(std::min<size_t>(4096, capacity - used - 1)));
        if (count < 0) return false;
        if (!count) break;
        used += static_cast<size_t>(count);
        if (used >= capacity - 1) return false;
    }
    if (!http.complete() || !market_auth_is_current(token)) return false;
    json.get()[used] = 0;
    uint32_t flash_size = 0;
    if (esp_flash_get_size(nullptr, &flash_size) != ESP_OK) return false;
    if (!manifest_parse(json.get(), flash_size, Board::GetInstance().name(), CONFIG_IDF_TARGET, XIAOKE_LAYOUT_ID, out))
        return false;
    http.sync_clock_if_unset();
    return true;
}

bool http_fetch_manifest(const char *url, ManifestIndex *out, const char *body) {
    return fetch_manifest(url, out, body, nullptr);
}

const char *market_index_url()
{
    return MARKET_DEVICE_INDEX_URL;
}

const char *http_install_error() { return install_error; }
bool http_manifest_catalog_changed(){return manifest_catalog_changed;}
bool http_manifest_account_required() { return manifest_account_required; }

bool http_refresh_artifact(ManifestApp *artifact, CardIcon *icon, const InstallTask *task)
{
    if (!artifact) return false;
    // 签名 URL 过期后，按已确认的身份/版本/摘要取同一个发布物。
    // 版本可能含 '+'、'&' 等字符，因此所有查询值都编码后再拼接。
    using query_value::encode;
    const std::string url = std::string(market_index_url()) + "?board_type=" + encode(artifact->board) +
        "&app_id=" + encode(artifact->id) + "&release=" + encode(artifact->version) + "&sha256=" + encode(artifact->sha256) + "&language=" + encode(i18n_current_lang());
    std::unique_ptr<ManifestIndex> index(new (std::nothrow) ManifestIndex{});
    if (!index || !fetch_manifest(url.c_str(), index.get(), nullptr, task)) return false;
    const auto refresh = [&](const ManifestApp &candidate) {
        if (strcmp(candidate.id, artifact->id) || strcmp(candidate.version, artifact->version) ||
            strcasecmp(candidate.sha256, artifact->sha256)) return false;
        *artifact = candidate;
        return true;
    };
    if (index->has_base && refresh(index->base)) return true;
    for (int i = 0; i < index->count; ++i) if (refresh(index->apps[i])) {
#if XIAOKE_CARD_ARTWORK
        if (icon) *icon = index->card_icons[i];
#else
        (void)icon;
#endif
        return true;
    }
    return false;
}

static uint32_t layout_crc(const std::vector<esp_partition_info_t> &entries) {
    return esp_crc32_le(0, reinterpret_cast<const uint8_t *>(entries.data()),
                        entries.size() * sizeof(entries.front()));
}

static bool planned_layout_pending(const PendingLayout &pending,
                                   const std::vector<esp_partition_info_t> &current) {
    return pending.planned_table_crc &&
           (pending.planned_table_crc != pending.original_table_crc || !pending.write_started) &&
           layout_crc(current) == pending.original_table_crc;
}

static bool remove_previous_layout(const PendingLayout &pending, bool &changed) {
    if (!pending.previous_label[0]) return true;
    uint32_t flash_size = 0;
    std::vector<esp_partition_info_t> current;
    const auto *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    if (!factory || esp_flash_get_size(nullptr, &flash_size) != ESP_OK ||
        !read_current_table(&current, flash_size)) return false;
    const auto past = std::remove_if(current.begin(), current.end(), [&](const auto &entry) {
        if (dynamic_app(entry) && same_label(entry, pending.previous_label)) return true;
        if (entry.type == ESP_PARTITION_TYPE_DATA && entry.pos.offset >= factory->address + factory->size)
            for (size_t i = 0; i < pending.previous_data_count; ++i)
                if (same_label(entry, pending.previous_data_labels[i])) return true;
        return false;
    });
    if (past == current.end()) return true;
    current.erase(past, current.end());
    changed = normalize_ota_subtypes(&current) && write_dynamic_table(current);
    return changed;
}

static bool install_matches_registry(const PendingLayout &pending, const InstalledAppRecord *app) {
    return app && app->address == pending.address && !strcmp(app->label, pending.app_label) &&
           !strcmp(app->version, pending.release_version) &&
           !memcmp(app->install_id, pending.receipt_nonce, sizeof(app->install_id)) &&
           std::any_of(std::begin(app->install_id), std::end(app->install_id),
                       [](uint8_t byte) { return byte != 0; });
}

static bool app_install_committed(const PendingLayout &pending) {
    auto registry = std::unique_ptr<AppRegistry>(new (std::nothrow) AppRegistry{});
    if (!registry || !app_registry_load(registry.get())) return false;
    const auto *app = app_registry_find(*registry, pending.app_id);
    return install_matches_registry(pending, app);
}

static bool complete_app_install(AppManager *manager,
                                 const PendingLayout &pending, const esp_partition_t *factory,
                                 InstallProgress progress, void *context, bool send_receipt = true) {
    bool table_changed = false;
    if (!remove_previous_layout(pending, table_changed) ||
        esp_ota_set_boot_partition(factory) != ESP_OK) return false;
    if (!market_stage_install_receipt(pending) || !manager->clear_install_request()) {
        install_error = "Cannot save request";
        return false;
    }
    if (local_install_read) {
        if (table_changed && progress) progress("Installed / restart", 100, context);
        return true;
    }
    if (send_receipt && pending.install_user) market_retry_install_receipt();
    if (table_changed) esp_restart();
    return true;
}

void http_recover_committed_install(AppManager *manager) {
    if (!manager || !manager->running_from_factory() || core_update_active()) return;
    PendingLayout pending{};
    if (!manager->load_pending_layout(&pending) || !app_install_committed(pending) ||
        !partition_table::CurrentChecksummed()) return;
    const auto *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    if (factory && !complete_app_install(manager, pending, factory, nullptr, nullptr, false))
        ESP_LOGW(TAG, "Committed installation still needs finalization");
}

bool http_install_artifact(const ManifestApp &app, AppManager *manager, InstallProgress progress,
                           void *context, const std::atomic<bool> *cancel, bool replace,
                           const InstallTask *task)
{
    struct CancelScope { ~CancelScope() { install_cancel = nullptr; } } cancellation;
    install_cancel = cancel;
    install_error = kInstallDownloadFailed;
    uint32_t flash_size = 0;
    if (!manager || !manager->running_from_factory() || esp_flash_get_size(nullptr, &flash_size) != ESP_OK ||
        !manifest_validate_artifact(&app, flash_size, Board::GetInstance().name(), CONFIG_IDF_TARGET, XIAOKE_LAYOUT_ID)) return false;
    if (install_cancelled()) return false;
    const auto current_binding = [task] {
        if (!task) return true;
        uint64_t user = 0, device = 0;
        if (market_auth_binding(user, device) && task->belongs_to(user, device)) return true;
        install_error = "Registration changed. Cancel installation";
        return false;
    };
    if (!current_binding()) return false;
    if (core_update_active()) {
        install_error = "Restart to finish Core update";
        return false;
    }
    const bool core = !strcmp(app.id, "xiaoke-base");
    const auto *recovery = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    if (core && (!recovery || app.install_partition_count || app.app_image_size > recovery->size)) {
        install_error = "Core exceeds factory. Full recovery required";
        return false;
    }
    if (!partition_table::CurrentChecksummed()) {
        ESP_LOGE(TAG, "Partition table cannot be verified; use USB recovery");
        install_error = "Restart to retry / USB recovery";
        return false;
    }

    PendingLayout pending{};
    const bool staged = manager->load_pending_layout(&pending);
    if (staged && (strcmp(pending.app_id, app.id) || strcmp(pending.release_version, app.version) ||
                   strcasecmp(pending.artifact_sha256, app.sha256))) {
        install_error = "Finish or cancel pending install";
        return false;
    }
    if (staged && !core &&
        (task ? !task->belongs_to(pending.install_user, pending.install_device)
              : pending.install_user || pending.install_device)) return false;
    if (staged && !core && recovery && app_install_committed(pending))
        return complete_app_install(manager, pending, recovery, progress, context);

    std::unique_ptr<std::array<uint8_t, kPartitionTableSize>> source_table(new (std::nothrow) std::array<uint8_t, kPartitionTableSize>{});
    if (!source_table) return false;
    if (!fetch_exact(app.bin_url, kPartitionTableOffset, kPartitionTableSize, source_table->data())) {
        ESP_LOGE(TAG, "could not fetch merged image source partition table");
        return false;
    }
    if (!source_table_matches(source_table->data(), app)) {
        ESP_LOGE(TAG, "merged image source partition table does not match install metadata");
        install_error = kInstallVerificationFailed;
        return false;
    }
    if (const auto *error = verify_merged_sha256(app, progress, context)) {
        if (!install_cancelled()) {
            install_error = error;
            ESP_LOGE(TAG, "%s", error);
        }
        return false;
    }
    const auto *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    if (!factory || !current_binding() || esp_ota_set_boot_partition(factory) != ESP_OK) return false;

    /*
     * esp_ota_begin() 在 IDF 6.0.x 内部会调用 esp_partition_verify()，
     * 因而不能把“尚未加载到分区缓存”的临时 descriptor 传给它。安装被
     * 明确拆成两次启动：第一次只提交动态表并保留 factory 启动；factory
     * 重启后 IDF 重新加载分区表，第二次才使用真实 esp_partition_t 写镜像。
     * 用户确认的任务与动态布局分别持久化。
     */
    DynamicPlan plan;
    bool needs_table = !staged;
    if (staged && pending.planned_table_crc) {
        std::vector<esp_partition_info_t> current;
        if (!read_current_table(&current, flash_size)) return false;
        const auto current_crc = layout_crc(current);
        needs_table = current_crc != pending.planned_table_crc;
        if (needs_table && current_crc != pending.original_table_crc) return false;
    }
    if (needs_table) {
        if (progress) progress("Prepare storage", 0, context);
        if (!build_dynamic_table(app, flash_size, &plan, true)) {
            if (!build_dynamic_table(app, flash_size, &plan)) {
                ESP_LOGE(TAG, "Launcher-style dynamic layout has no free flash range");
                return false;
            }
            if (!replace) {
                install_error = kInstallReplaceRequired;
                return false;
            }
        }
        if (install_cancelled() || !current_binding()) return false;
        pending = PendingLayout{};
        esp_fill_random(pending.receipt_nonce, sizeof(pending.receipt_nonce));
        if (task && !core) {
            pending.install_user = task->user;
            pending.install_device = task->device;
        }
        strncpy(pending.app_id, app.id, sizeof(pending.app_id) - 1);
        strncpy(pending.release_version, app.version, sizeof(pending.release_version) - 1);
        strncpy(pending.artifact_sha256, app.sha256, sizeof(pending.artifact_sha256) - 1);
        strncpy(pending.app_label, reinterpret_cast<const char *>(plan.app.label), sizeof(pending.app_label) - 1);
        pending.subtype = plan.app.subtype;
        pending.address = plan.app.pos.offset;
        pending.size = plan.app.pos.size;
        pending.planned_table_crc = layout_crc(plan.entries);
        pending.original_table_crc = layout_crc(plan.previous_entries);
        pending.data_count = static_cast<uint8_t>(app.install_partition_count);
        for (int i = 0; i < app.install_partition_count; ++i)
            strncpy(pending.data_labels[i], plan.data_labels[static_cast<size_t>(i)].c_str(), sizeof(pending.data_labels[i]) - 1);
        strncpy(pending.previous_label, plan.previous_label, sizeof(pending.previous_label) - 1);
        pending.previous_data_count = plan.previous_data_labels.size();
        for (size_t i = 0; i < pending.previous_data_count; ++i)
            strncpy(pending.previous_data_labels[i], plan.previous_data_labels[i].c_str(),
                    sizeof(pending.previous_data_labels[i]) - 1);
        if (!manager->save_pending_layout(pending)) {
            install_error = "Cannot save download request";
            return false;
        }
        if (!write_dynamic_table(plan.entries)) {
            ESP_LOGE(TAG, "writing generated partition table failed; recover with Web Serial full.bin");
            return false;
        }
        if (install_cancelled() || !manager->set_install_phase(InstallPhase::Restart) ||
            install_cancelled())
            return false;
        if (local_install_read) {
            if (progress) progress("Restart Core", 100, context);
            return true;
        }
        esp_restart();
        return true;
    }

    const esp_partition_t *target_app = manager->find_app_partition(pending.app_label);
    if (!target_app || target_app->subtype != pending.subtype || target_app->address != pending.address ||
        target_app->size != pending.size || pending.data_count != app.install_partition_count)
        return false;
    if (!pending.write_started && pending.planned_table_crc &&
        pending.planned_table_crc == pending.original_table_crc) {
        if (install_cancelled()) return false;
        pending.write_started = true;
        if (!manager->save_pending_layout(pending)) return false;
    }
    if (!current_binding() || !manager->begin_write(target_app, app.app_image_size)) return false;
    if (!stream(app.bin_url, app.app_source_offset, app.app_image_size, write_app, manager, progress, context, "Install app") || !manager->finish_write(app.app_sha256)) {
        manager->abort_write();
        return false;
    }

    if (core) {
        // Only a fully verified, durable staging image can replace factory.
        // Do not register it as a user App or clear its request before reboot.
        if (!core_update_prepare(app, target_app) || esp_ota_set_boot_partition(target_app) != ESP_OK) {
            install_error = "Core update pending. Restart to retry";
            return false;
        }
        esp_restart();
        return true;
    }

    /* 第二次启动后使用已加载的新表；资源写入失败仍留在 factory。 */
    for (int i = 0; i < app.install_partition_count; ++i) {
        const auto &source = app.install_partitions[i];
        const auto *target = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, data_subtype(source.subtype), pending.data_labels[i]);
        if (strcmp(pending.data_labels[i], source.label) || !target ||
            target->address < factory->address + factory->size || target->size != source.partition_size ||
            esp_partition_erase_range(target, 0, target->size) != ESP_OK) return false;
        DataWriter writer{target};
        if (psa_hash_setup(&writer.hash, PSA_ALG_SHA_256) != PSA_SUCCESS ||
            !stream(app.bin_url, source.source_offset, source.copy_size, write_data, &writer, progress, context, "Install resources") ||
            !hash_matches(&writer.hash, source.sha256)) return false;
    }
    const char *data_labels[MANIFEST_MAX_INSTALL_PARTITIONS] = {};
    for (int i = 0; i < app.install_partition_count; ++i) data_labels[i] = pending.data_labels[i];
    if (install_cancelled() || !current_binding()) return false;
    if (!manager->record_install(app, pending.app_label, pending.subtype,
                                  pending.address, pending.size, data_labels,
                                  static_cast<size_t>(app.install_partition_count), pending.receipt_nonce)) {
        ESP_LOGE(TAG, "installed image validation succeeded but registry could not be saved");
        return false;
    }
    return complete_app_install(manager, pending, factory, progress, context);
}

bool local_install_artifact(const ManifestApp &app, AppManager *manager, LocalInstallRead read,
                            InstallProgress progress, void *context)
{
    if (!manager || !read || local_install_read || !strcmp(app.id, "xiaoke-base")) return false;
    local_install_read = read;
    local_install_context = context;
    const bool ok = http_install_artifact(app, manager, progress, context);
    local_install_read = nullptr;
    local_install_context = nullptr;
    return ok;
}

bool http_cancel_install(AppManager *manager, bool *completed)
{
    if (completed) *completed = false;
    if (!manager || !manager->running_from_factory()) return false;
    if (core_update_active()) return false;
    PendingLayout pending{};
    if (!manager->load_pending_layout(&pending)) return manager->clear_install_request();
    if (!manager->set_install_phase(InstallPhase::Cancelling)) return false;
    AppRegistry registry;
    if (!app_registry_load(&registry)) return false;
    const auto *registered = app_registry_find(registry, pending.app_id);
    const bool committed = install_matches_registry(pending, registered);
    if (committed) {
        const auto *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
        if (!factory || !complete_app_install(manager, pending, factory, nullptr, nullptr)) return false;
        if (completed) *completed = true;
        return true;
    }
    uint32_t flash_size = 0;
    std::vector<esp_partition_info_t> current, next;
    const auto *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    if (!factory || esp_flash_get_size(nullptr, &flash_size) != ESP_OK || !read_current_table(&current, flash_size)) return false;
    if (planned_layout_pending(pending, current))
        return manager->clear_install_request();
    for (const auto &entry : current) {
        bool remove = same_label(entry, pending.app_label);
        if (remove && (!dynamic_app(entry) || entry.pos.offset != pending.address || entry.pos.size != pending.size)) return false;
        for (size_t i = 0; i < pending.data_count; ++i) {
            if (same_label(entry, pending.data_labels[i])) {
                if (entry.type != ESP_PARTITION_TYPE_DATA) return false;
                remove = true;
            }
        }
        if (remove && entry.pos.offset < factory->address + factory->size) return false;
        if (!remove) next.push_back(entry);
    }
    const bool remove_registration = !pending.previous_label[0] && registered &&
                                     !strcmp(registered->label, pending.app_label);
    if (!normalize_ota_subtypes(&next) || esp_ota_set_boot_partition(factory) != ESP_OK ||
        !write_dynamic_table(next) ||
        (remove_registration && !app_registry_remove(pending.app_id)) ||
        !manager->clear_install_request()) return false;
    esp_restart();
    return true;
}

bool http_uninstall_artifact(const char *app_id, AppManager *manager)
{
    if (!app_id || !app_id[0] || !manager || !manager->running_from_factory()) return false;
    if (core_update_active()) return false;
    AppRegistry registry;
    if (!app_registry_load(&registry)) return false;
    const auto *record = app_registry_find(registry, app_id);
    if (!record) return false;
    PendingLayout pending{};
    if (manager->load_pending_layout(&pending)) return false;

    uint32_t flash_size = 0;
    std::vector<esp_partition_info_t> current;
    if (esp_flash_get_size(nullptr, &flash_size) != ESP_OK || !read_current_table(&current, flash_size)) return false;
    std::vector<esp_partition_info_t> next;
    for (const auto &entry : current) {
        bool remove = same_label(entry, record->label);
        for (size_t i = 0; i < record->data_count; ++i) remove = remove || same_label(entry, record->data_labels[i]);
        if (!remove) next.push_back(entry);
    }
    const auto *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    if (!factory || !manager->running_from_factory()) return false;
    // 注册表来自共享 NVS：即使记录损坏，也不得据 label 擦除固定恢复区。
    bool found_app = false;
    for (const auto &entry : current) {
        bool remove = same_label(entry, record->label);
        if (remove) {
            if (!dynamic_app(entry) || entry.pos.offset != record->address || entry.pos.size != record->size) return false;
            found_app = true;
        }
        for (size_t i = 0; i < record->data_count; ++i) {
            if (same_label(entry, record->data_labels[i])) {
                if (entry.type != ESP_PARTITION_TYPE_DATA) return false;
                remove = true;
            }
        }
        if (remove && entry.pos.offset < factory->address + factory->size) return false;
    }
    if (found_app) {
        if (!normalize_ota_subtypes(&next)) return false;
    } else {
        // A prior attempt can commit the new table before the registry save
        // fails. Remove only the stale record once its ranges are gone.
        if (next.size() != current.size() || std::any_of(current.begin(), current.end(), [&](const auto &entry) {
            return uint64_t(entry.pos.offset) < uint64_t(record->address) + record->size &&
                   uint64_t(record->address) < uint64_t(entry.pos.offset) + entry.pos.size;
        })) return false;
    }
    if (esp_ota_set_boot_partition(factory) != ESP_OK) return false;
    /* 先清空内容，再提交新表；期间启动目标仍是 factory。 */
    for (const auto &entry : current) {
        bool remove = same_label(entry, record->label);
        for (size_t i = 0; i < record->data_count; ++i) remove = remove || same_label(entry, record->data_labels[i]);
        if (remove && esp_flash_erase_region(nullptr, entry.pos.offset, entry.pos.size) != ESP_OK) return false;
    }
    if ((found_app && !write_dynamic_table(next)) || !app_registry_remove(app_id)) return false;
    // 与安装相同：分区表由 IDF 在下一次启动重新加载，不能继续用旧缓存。
    esp_restart();
    return true;
}

bool http_finish_core_update(AppManager *manager)
{
    CoreUpdateRecord record;
    if (!manager || !manager->running_from_factory() ||
        core_update_resume(&record) != CoreUpdateAction::Reclaim) return false;
    uint32_t flash_size = 0;
    std::vector<esp_partition_info_t> current, next;
    if (esp_flash_get_size(nullptr, &flash_size) != ESP_OK || !read_current_table(&current, flash_size)) return false;
    AppRegistry registry;
    if (!app_registry_load(&registry)) return false;
    for (size_t i = 0; i < registry.count; ++i)
        if (!strcmp(registry.apps[i].label, record.label)) return false;
    for (const auto &entry : current) {
        if (same_label(entry, record.label)) {
            if (!dynamic_app(entry) || entry.pos.offset != record.address || entry.pos.size != record.partition_size) return false;
        } else next.push_back(entry);
    }
    const auto *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    // Repeating after a reset is safe even if the staging entry is already
    // gone. Clear the durable copy request last, only from verified factory.
    return normalize_ota_subtypes(&next) && factory && esp_ota_set_boot_partition(factory) == ESP_OK &&
           write_dynamic_table(next) &&
           manager->clear_install_request() && core_update_clear();
}

bool http_search_manifest(const char *filter,unsigned page,uint64_t epoch,ManifestIndex *out,unsigned page_size) {
 char url[MANIFEST_URL_LEN]{};
 const int n=snprintf(url,sizeof(url),PLATFORM_BASE_URL "/api/v1/device/search?board_type=%s&page=%u&page_size=%u&language=%s&epoch=%llu",Board::GetInstance().name(),page,page_size,i18n_current_lang(),static_cast<unsigned long long>(page>1?epoch:0));
 return n>0&&size_t(n)<sizeof(url)&&filter&&*filter&&http_fetch_manifest(url,out,filter);
}

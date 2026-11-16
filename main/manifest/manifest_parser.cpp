#include "manifest_parser.h"
#include <cmath>
#include <cstring>
#include <memory>
#include "cJSON.h"

namespace {
bool string_field(const cJSON *obj, const char *key, char *out, size_t capacity)
{
    const char *value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, key));
    if (!value || !*value || strlen(value) >= capacity) return false;
    memcpy(out, value, strlen(value) + 1);
    return true;
}
bool uint32_value(const cJSON *item, uint32_t *out, bool allow_zero)
{
    if (!cJSON_IsNumber(item) || !std::isfinite(item->valuedouble) || item->valuedouble < 0 ||
        item->valuedouble > 0xffffffffu || std::floor(item->valuedouble) != item->valuedouble ||
        (!allow_zero && item->valuedouble == 0)) return false;
    *out = static_cast<uint32_t>(item->valuedouble);
    return true;
}
bool uint32_field(const cJSON *obj, const char *key, uint32_t *out, bool allow_zero)
{
    return uint32_value(cJSON_GetObjectItemCaseSensitive(obj, key), out, allow_zero);
}
template <size_t N> bool terminated(const char (&value)[N]) { return memchr(value, 0, N) != nullptr; }
bool sha256_ok(const char *value)
{
    if (!value || strlen(value) != 64) return false;
    for (int i = 0; i < 64; ++i) {
        const char c = value[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
}
bool slug(const char *value, bool category = false)
{
    if (!value || (!category && !*value)) return false;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(value); *p; ++p) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_') continue;
        if (!category && ((*p >= 'A' && *p <= 'Z') || *p == '.')) continue;
        return false;
    }
    return true;
}
bool https_url(const char *value)
{
    if (!value || strncmp(value, "https://", 8) || !value[8] || value[8] == '/') return false;
    // 禁止控制字符、反斜线和用户信息，避免 URL 被不同 HTTP 层歧义解析。
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(value); *p; ++p)
        if (*p <= 32 || *p == 127 || *p == '\\') return false;
    const size_t authority = strcspn(value + 8, "/?#");
    return authority && !memchr(value + 8, '@', authority) && !strchr(value, '#');
}

bool parse_install_partition(const cJSON *obj, ManifestInstallPartition *out)
{
    if (!cJSON_IsObject(obj) || !out || !string_field(obj, "type", out->type, sizeof(out->type)) ||
        !string_field(obj, "subtype", out->subtype, sizeof(out->subtype)) ||
        !string_field(obj, "label", out->label, sizeof(out->label)) ||
        !uint32_field(obj, "source_offset", &out->source_offset, true) ||
        !uint32_field(obj, "copy_size", &out->copy_size, false) ||
        !uint32_field(obj, "size", &out->partition_size, false) ||
        !string_field(obj, "sha256", out->sha256, sizeof(out->sha256))) return false;
    return !strcmp(out->type, "data") &&
           (!strcmp(out->subtype, "spiffs") || !strcmp(out->subtype, "littlefs") || !strcmp(out->subtype, "fat")) &&
           sha256_ok(out->sha256);
}

const cJSON *selected_field(const cJSON *parent, const cJSON *variant, const char *key)
{
    const cJSON *value = variant ? cJSON_GetObjectItemCaseSensitive(variant, key) : nullptr;
    return value ? value : cJSON_GetObjectItemCaseSensitive(parent, key);
}

bool selected_string_field(const cJSON *parent, const cJSON *variant, const char *key,
                           char *out, size_t capacity)
{
    const cJSON *item = selected_field(parent, variant, key);
    const char *value = cJSON_GetStringValue(item);
    if (!value || !*value || strlen(value) >= capacity) return false;
    memcpy(out, value, strlen(value) + 1);
    return true;
}

bool selected_size_field(const cJSON *parent, const cJSON *variant, size_t *out)
{
    const cJSON *item = selected_field(parent, variant, "size");
    if (!cJSON_IsNumber(item) || !std::isfinite(item->valuedouble) || item->valuedouble <= 0 ||
        item->valuedouble > 0xffffffffu || std::floor(item->valuedouble) != item->valuedouble) return false;
    *out = static_cast<size_t>(item->valuedouble);
    return true;
}

bool board_is_supported(const cJSON *obj, const char *board)
{
    const cJSON *boards = cJSON_GetObjectItemCaseSensitive(obj, "supported_boards");
    if (!cJSON_IsArray(boards)) return false;
    for (const cJSON *entry = boards->child; entry; entry = entry->next) {
        const char *name = cJSON_GetStringValue(entry);
        if (name && !strcmp(name, board)) return true;
    }
    return false;
}

/*
 * Hub 对外把同一 App 的各板卡构建物聚合到一个对象中：
 *
 *   { id, name, supported_boards: [...], variants: [ { supported_boards,
 *       version, target, bin_url, ... } ] }
 *
 * Base 请求时仍然必须选择一个精确 variant。variant 可以继承父对象的
 * 展示字段，但镜像地址、摘要、容量、安装描述等字段必须来自选中的
 * variant（或明确的父级默认值），不能把另一块板的 bin 写入 Flash。
 */
bool parse_app(const cJSON *obj, const char *board, ManifestApp *out)
{
    if (!cJSON_IsObject(obj) || !board || !out) return false;
    const cJSON *variant = nullptr;
    const cJSON *variants = cJSON_GetObjectItemCaseSensitive(obj, "variants");
    if (variants) {
        if (!cJSON_IsArray(variants)) return false;
        for (const cJSON *entry = variants->child; entry; entry = entry->next) {
            if (cJSON_IsObject(entry) && board_is_supported(entry, board)) {
                variant = entry;
                break;
            }
        }
        if (!variant) return false;
    } else if (!board_is_supported(obj, board)) {
        return false;
    }
    if (strlen(board) >= sizeof(out->board)) return false;
    strcpy(out->board, board);
    if (!selected_string_field(obj, variant, "id", out->id, sizeof(out->id)) ||
        !selected_string_field(obj, variant, "name", out->name, sizeof(out->name)) ||
        !selected_string_field(obj, variant, "version", out->version, sizeof(out->version)) ||
        !selected_string_field(obj, variant, "target", out->target, sizeof(out->target)) ||
        !selected_string_field(obj, variant, "layout_id", out->layout_id, sizeof(out->layout_id)) ||
        !selected_string_field(obj, variant, "sha256", out->sha256, sizeof(out->sha256)) ||
        !selected_string_field(obj, variant, "bin_url", out->bin_url, sizeof(out->bin_url)) ||
        !selected_size_field(obj, variant, &out->size)) return false;
    const cJSON *category = selected_field(obj, variant, "category");
    const cJSON *description = selected_field(obj, variant, "description");
    const char *category_text = cJSON_GetStringValue(category);
    const char *description_text = cJSON_GetStringValue(description);
    if (category_text && strlen(category_text) < sizeof(out->category)) strcpy(out->category, category_text);
    if (description_text && strlen(description_text) < sizeof(out->description)) strcpy(out->description, description_text);
    const cJSON *featured = selected_field(obj, variant, "featured");
    out->featured = cJSON_IsBool(featured) ? (cJSON_IsTrue(featured) ? 1 : 0) : 0;
 out->favorited=cJSON_IsTrue(selected_field(obj,variant,"favorited"));
    uint32_t min_flash = 0;
    const cJSON *minimum = selected_field(obj, variant, "min_flash_size");
    if (minimum && !uint32_value(minimum, &min_flash, true)) return false;
    out->min_flash_size = min_flash;
    const cJSON *install = selected_field(obj, variant, "install");
    const cJSON *app = install ? cJSON_GetObjectItemCaseSensitive(install, "app") : nullptr;
    if (!cJSON_IsObject(install) || !cJSON_IsObject(app) ||
        !uint32_field(app, "source_offset", &out->app_source_offset, true) ||
        !uint32_field(app, "image_size", &out->app_image_size, false) ||
        !uint32_field(app, "partition_size", &out->app_partition_size, false) ||
        !string_field(app, "sha256", out->app_sha256, sizeof(out->app_sha256))) return false;
    const cJSON *partitions = cJSON_GetObjectItemCaseSensitive(install, "partitions");
    if (!cJSON_IsArray(partitions)) return false;
    for (const cJSON *item = partitions->child; item; item = item->next) {
        if (out->install_partition_count >= MANIFEST_MAX_INSTALL_PARTITIONS ||
            !parse_install_partition(item, &out->install_partitions[out->install_partition_count])) return false;
        ++out->install_partition_count;
    }
    return true;
}
} // namespace

void manifest_clear(ManifestIndex *index) { if (index) memset(index, 0, sizeof(*index)); }

bool manifest_validate_artifact(const ManifestApp *app, size_t max_image_size, const char *board,
                                const char *target, const char *layout_id)
{
    if (!app || !board || !target || !layout_id || !terminated(app->id) || !terminated(app->name) ||
        !terminated(app->version) || !terminated(app->board) || !terminated(app->target) ||
        !terminated(app->layout_id) || !terminated(app->sha256) || !terminated(app->bin_url) ||
        !terminated(app->app_sha256) || !terminated(app->category) || !terminated(app->description)) return false;
    if (!slug(app->id) || !slug(app->category, true) || !app->name[0] || !app->version[0] || strcmp(app->board, board) ||
        strcmp(app->target, target) || !sha256_ok(app->layout_id) || !sha256_ok(app->sha256) ||
        !sha256_ok(app->app_sha256) || !https_url(app->bin_url) || !app->size || app->size > max_image_size || app->size > UINT32_MAX ||
        (app->min_flash_size && app->min_flash_size > max_image_size) ||
        !app->app_image_size || !app->app_partition_size || app->app_partition_size > max_image_size || app->app_image_size > app->app_partition_size ||
        app->app_source_offset < 0x120000 || (app->app_source_offset & 0xffff) || (app->app_partition_size & 0xfff) ||
        app->app_source_offset > app->size || app->app_image_size > app->size - app->app_source_offset ||
        app->install_partition_count < 0 || app->install_partition_count > MANIFEST_MAX_INSTALL_PARTITIONS) return false;
    for (int i = 0; i < app->install_partition_count; ++i) {
        const auto &p = app->install_partitions[i];
        if (!terminated(p.type) || !terminated(p.subtype) || !terminated(p.label) || !terminated(p.sha256) ||
            !slug(p.label) || !strcmp(p.label, "nvs") || !strcmp(p.label, "otadata") ||
            !strcmp(p.label, "phy_init") || !strcmp(p.label, "factory") || !strcmp(p.label, "app") ||
            !sha256_ok(p.sha256) || p.source_offset > app->size || !p.copy_size || !p.partition_size || p.partition_size > max_image_size ||
            p.copy_size > app->size - p.source_offset || p.copy_size > p.partition_size ||
            (p.source_offset & 0xfff) || (p.partition_size & 0xfff) || strcmp(p.type, "data") ||
            (strcmp(p.subtype, "spiffs") && strcmp(p.subtype, "littlefs") && strcmp(p.subtype, "fat"))) return false;
        const uint64_t begin = p.source_offset, end = begin + p.copy_size;
        if (begin < uint64_t(app->app_source_offset) + app->app_image_size && app->app_source_offset < end) return false;
        for (int j = 0; j < i; ++j) {
            const auto &other = app->install_partitions[j];
            if (!strcmp(p.label, other.label) ||
                (begin < uint64_t(other.source_offset) + other.copy_size && other.source_offset < end)) return false;
        }
    }
    return true;
}

bool manifest_parse_local_app(const char *json, size_t max_image_size, const char *board,
                              const char *target, const char *layout_id, ManifestApp *out)
{
    if (!json || !board || !out) return false;
    *out = {};
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> root(cJSON_ParseWithOpts(json, nullptr, true), cJSON_Delete);
    if (!cJSON_IsObject(root.get()) || cJSON_HasObjectItem(root.get(), "variants")) return false;
    const auto *schema = cJSON_GetObjectItemCaseSensitive(root.get(), "schema_version");
    if (!cJSON_IsNumber(schema) || schema->valuedouble != 2) return false;
    cJSON_DeleteItemFromObjectCaseSensitive(root.get(), "bin_url");
    if (!cJSON_AddStringToObject(root.get(), "bin_url", kLANInstallSource)) return false;
    return parse_app(root.get(), board, out) && strcmp(out->id, "xiaoke-base") &&
           manifest_validate_artifact(out, max_image_size, board, target, layout_id);
}

bool manifest_parse(const char *json, size_t max_image_size, const char *board,
                    const char *target, const char *layout_id, ManifestIndex *out)
{
    if (!out || !json || !board || !target || !layout_id) return false;
    manifest_clear(out);
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> root(cJSON_ParseWithOpts(json, nullptr, true), cJSON_Delete);
    if (!root || !cJSON_IsObject(root.get())) return false;
    const cJSON *schema = cJSON_GetObjectItemCaseSensitive(root.get(), "version");
    if (!cJSON_IsNumber(schema) || schema->valuedouble != 2) return false;
    out->version = 2;
    const auto *epoch=cJSON_GetObjectItemCaseSensitive(root.get(),"epoch");
    if(cJSON_IsNumber(epoch) && epoch->valuedouble>=0 && epoch->valuedouble<=9007199254740991.0)out->epoch=static_cast<uint64_t>(epoch->valuedouble);
    out->page = 1;
    (void)uint32_field(root.get(), "page", &out->page, false);
    (void)uint32_field(root.get(), "total", &out->total, true);
    out->has_more = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root.get(), "has_more"));
    const cJSON *categories = cJSON_GetObjectItemCaseSensitive(root.get(), "categories");
    if (cJSON_IsArray(categories)) for (const cJSON *entry = categories->child; entry; entry = entry->next) {
        const char *name = cJSON_GetStringValue(entry);
        if (name && name[0] && strlen(name) < sizeof(out->categories[0]) && out->category_count < MANIFEST_MAX_APPS) {
            // 分类会进入下次 URL 查询，仅接受发布协议的 ASCII slug。
            bool valid = true;
            for (const char *p = name; *p; ++p) if (!( (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) valid = false;
            if (valid) strcpy(out->categories[out->category_count++], name);
        }
    }
    const char *base_text = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(root.get(), "base_version"));
    if (base_text && strlen(base_text) < sizeof(out->base_version)) strcpy(out->base_version, base_text);
    const auto select_base = [&](const cJSON *entry) {
        ManifestApp candidate = {};
        if (parse_app(entry, board, &candidate) && manifest_validate_artifact(&candidate, max_image_size, board, target, layout_id)) {
            out->base = candidate; out->has_base = true; strcpy(out->base_version, candidate.version);
        }
    };
    const cJSON *bases = cJSON_GetObjectItemCaseSensitive(root.get(), "bases");
    if (cJSON_IsArray(bases)) for (const cJSON *entry = bases->child; entry && !out->has_base; entry = entry->next) select_base(entry);
    const cJSON *base = cJSON_GetObjectItemCaseSensitive(root.get(), "base");
    if (!out->has_base && base) select_base(base);
    const cJSON *apps = cJSON_GetObjectItemCaseSensitive(root.get(), "apps");
    if (!cJSON_IsArray(apps)) return false;
    for (const cJSON *item = apps->child; item && out->count < MANIFEST_MAX_APPS; item = item->next) {
        ManifestApp candidate = {};
        if (parse_app(item, board, &candidate) && manifest_validate_artifact(&candidate, max_image_size, board, target, layout_id)) {
#if XIAOKE_CARD_ARTWORK
            out->card_icons[out->count].parse(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "card_icon")));
#endif
            out->apps[out->count++] = candidate;
        }
    }
    return true;
}

#include "install_geometry_stubs.hpp"
#include "pending_layout.inc"
#include "http_client.h"
#include "AppRegistry.hpp"

#include <atomic>
#include <cstdio>
#include <memory>
#include <string>

constexpr uint32_t kPartitionTableOffset = 0x8000;
constexpr int PSA_SUCCESS = 0, PSA_ALG_SHA_256 = 1;
constexpr const char *CONFIG_IDF_TARGET = "esp32s3";
constexpr int XIAOKE_LAYOUT_ID = 1;
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)

enum class Fault {
    None, WrongBoard, CancelInitially, CoreUpdate, UncheckedTable, SourceFetch, SourceTable,
    PackageTransfer, PackageHashSetup, PackageHashUpdate, PackageHashFinish, MergedHash,
    CancelDuringVerification, RebindDuringVerification, FactorySelection, Allocate, TableWrite, SaveLayout,
    MissingApp, BeginApp, StreamApp, AppHash, MissingResource, ResourceErase,
    ResourceHashSetup, StreamResource, ResourceHash, CancelAtEnd, Registry,
    ReturnToFactory, ReceiptPersistence, ClearRequest, ForeignPending,
};

struct State {
    Fault fault = Fault::None;
    bool table_committed = false;
    bool queued = false;
    bool registered = false;
    bool app_verified = false;
    bool resource_verified = false;
    bool receipt_pending = false;
    unsigned boots = 0, boot_selections = 0, aborts = 0, receipts = 0;
    std::atomic<bool> cancelled{false};
    PendingLayout pending;
};
State state;
const std::atomic<bool> *install_cancel = nullptr;
const char *install_error = nullptr;
const esp_partition_t candidate{0, 16, 0x1e0000, 0x40000, "app_test"};
const esp_partition_t resource{1, 0x82, 0x220000, 0x2000, "test_assets"};

bool fails(Fault fault) { return state.fault == fault; }
bool install_cancelled() {
    if (!install_cancel || !install_cancel->load()) return false;
    install_error = "Installation cancelled";
    return true;
}
bool core_update_active() { return fails(Fault::CoreUpdate); }
uint64_t binding_user = 1;
bool market_auth_binding(uint64_t &user, uint64_t &device) {
    user = binding_user;
    device = 2;
    return true;
}
void esp_fill_random(void *out, size_t size) { std::memset(out, 7, size); }
bool core_update_prepare(const ManifestApp &, const esp_partition_t *) { return false; }
namespace partition_table { bool CurrentChecksummed() { return !fails(Fault::UncheckedTable); } }

struct Board {
    static Board GetInstance() { return {}; }
    const char *name() const { return "bread-compact-wifi-lcd-st7735-80x160-3key"; }
};

bool manifest_validate_artifact(const ManifestApp *, uint32_t bytes, const char *board,
                                const char *target, int layout) {
    assert(bytes == physical_flash && !std::strcmp(board, Board::GetInstance().name()));
    assert(!std::strcmp(target, CONFIG_IDF_TARGET) && layout == XIAOKE_LAYOUT_ID);
    return !fails(Fault::WrongBoard);
}

class AppManager {
public:
    bool running_from_factory() const { return true; }
    bool load_pending_layout(PendingLayout *pending) const {
        *pending = state.pending;
        return pending->app_id[0] != 0;
    }
    bool set_install_phase(InstallPhase phase) {
        assert(phase == InstallPhase::Restart);
        return true;
    }
    bool save_pending_layout(const PendingLayout &pending) {
        if (fails(Fault::SaveLayout)) return false;
        state.pending = pending;
        return true;
    }
    const esp_partition_t *find_app_partition(const char *label) const {
        assert(std::strcmp(label, candidate.label) == 0);
        return state.table_committed && !fails(Fault::MissingApp) ? &candidate : nullptr;
    }
    bool begin_write(const esp_partition_t *target, size_t size) {
        assert(target == &candidate && size > 0 && size <= target->size);
        state.app_verified = false;
        return !fails(Fault::BeginApp);
    }
    bool finish_write(const char *) {
        state.app_verified = !fails(Fault::AppHash);
        return state.app_verified;
    }
    void abort_write() { ++state.aborts; }
    bool record_install(const ManifestApp &app, const char *label, uint8_t subtype,
                        uint32_t address, uint32_t size, const char *const *labels,
                        size_t count, const uint8_t *install_id) {
        assert(state.app_verified && (!app.install_partition_count || state.resource_verified));
        assert(std::strcmp(label, candidate.label) == 0 && subtype == candidate.subtype);
        assert(address == candidate.address && size == candidate.size);
        assert(count == static_cast<size_t>(app.install_partition_count));
        assert(count == 0 || std::strcmp(labels[0], resource.label) == 0);
        assert(install_id[0] == state.pending.receipt_nonce[0]);
        if (fails(Fault::Registry)) return false;
        state.registered = true;
        return true;
    }
    bool clear_install_request() {
        if (fails(Fault::ClearRequest)) return false;
        state.pending = {};
        state.queued = false;
        return true;
    }
};

bool fetch_exact(const char *, uint32_t offset, size_t size, uint8_t *) {
    assert(offset == kPartitionTableOffset && size == kPartitionTableSize);
    return !fails(Fault::SourceFetch);
}
bool source_table_matches(const uint8_t *, const ManifestApp &) { return !fails(Fault::SourceTable); }
int esp_ota_set_boot_partition(const esp_partition_t *target) {
    assert(target == &fixed[3]);
    ++state.boot_selections;
    return fails(Fault::FactorySelection) ||
           (fails(Fault::ReturnToFactory) && state.registered) ? 1 : ESP_OK;
}

struct DynamicPlan {
    std::vector<esp_partition_info_t> entries;
    std::vector<esp_partition_info_t> previous_entries;
    esp_partition_info_t app{};
    std::vector<std::string> data_labels;
    char previous_label[16] = {};
    std::vector<std::string> previous_data_labels;
};
bool build_dynamic_table(const ManifestApp &app, uint32_t, DynamicPlan *plan, bool = false) {
    if (fails(Fault::Allocate)) return false;
    plan->previous_entries.resize(1);
    std::strcpy(reinterpret_cast<char *>(plan->previous_entries[0].label), "previous");
    plan->app.subtype = candidate.subtype;
    plan->app.pos = {candidate.address, candidate.size};
    std::strcpy(reinterpret_cast<char *>(plan->app.label), candidate.label);
    plan->entries.push_back(plan->app);
    if (app.install_partition_count) plan->data_labels.emplace_back(resource.label);
    return true;
}
bool write_dynamic_table(const std::vector<esp_partition_info_t> &table) {
    assert(state.boot_selections);
    if (fails(Fault::TableWrite)) return false;
    state.table_committed = std::strcmp(reinterpret_cast<const char *>(table.front().label),
                                        candidate.label) == 0;
    return true;
}

const esp_partition_t *find_partition(uint8_t type, uint8_t subtype, const char *label) {
    if (type != resource.type) return esp_partition_find_first(type, subtype, label);
    assert(subtype == resource.subtype && label && std::strcmp(label, resource.label) == 0);
    return fails(Fault::MissingResource) ? nullptr : &resource;
}
esp_partition_subtype_t data_subtype(const char *subtype) {
    assert(std::strcmp(subtype, "spiffs") == 0);
    return resource.subtype;
}
int esp_partition_erase_range(const esp_partition_t *target, size_t offset, size_t size) {
    assert(target == &resource && offset == 0 && size == target->size && state.app_verified);
    state.resource_verified = false;
    return fails(Fault::ResourceErase) ? 1 : ESP_OK;
}
struct DataWriter {
    const esp_partition_t *target;
    int hash = 0;
};
int psa_hash_setup(int *, int algorithm) {
    assert(algorithm == PSA_ALG_SHA_256);
    return fails(Fault::ResourceHashSetup) ? 1 : PSA_SUCCESS;
}
bool hash_matches(int *, const char *) {
    state.resource_verified = !fails(Fault::ResourceHash);
    if (fails(Fault::CancelAtEnd)) state.cancelled = true;
    return state.resource_verified;
}
bool write_app(const uint8_t *, size_t, void *) { return true; }
bool write_data(const uint8_t *, size_t, void *) { return true; }
struct psa_hash_operation_t {};
constexpr psa_hash_operation_t PSA_HASH_OPERATION_INIT{};
void psa_hash_abort(psa_hash_operation_t *) {}
int psa_hash_setup(psa_hash_operation_t *, int algorithm) {
    assert(algorithm == PSA_ALG_SHA_256);
    return fails(Fault::PackageHashSetup) ? 1 : PSA_SUCCESS;
}
int psa_hash_update(psa_hash_operation_t *, const uint8_t *, size_t size) {
    assert(size > 0);
    return fails(Fault::PackageHashUpdate) ? 1 : PSA_SUCCESS;
}
int psa_hash_finish(psa_hash_operation_t *, uint8_t *out, size_t capacity, size_t *size) {
    assert(capacity == 32);
    if (fails(Fault::PackageHashFinish)) return 1;
    std::memset(out, fails(Fault::MergedHash) ? 0xbb : 0xaa, capacity);
    *size = capacity;
    return PSA_SUCCESS;
}
bool hash_only_write(const uint8_t *, size_t, void *);
bool stream(const char *, uint32_t offset, size_t size, bool (*writer)(const uint8_t *, size_t, void *),
            void *context, InstallProgress, void *, const char *stage, bool report_complete = true) {
    assert(size > 0);
    if (writer == hash_only_write) {
        assert(offset == 0 && std::strcmp(stage, "Verify package") == 0 && !report_complete);
        if (fails(Fault::CancelDuringVerification)) {
            state.cancelled = true;
            return !install_cancelled();
        }
        if (fails(Fault::RebindDuringVerification)) binding_user = 3;
        const uint8_t bytes[] = {0xaa};
        return !fails(Fault::PackageTransfer) && writer(bytes, sizeof(bytes), context);
    }
    if (writer == write_app) {
        assert(offset == 0x20000);
        return !fails(Fault::StreamApp);
    }
    assert(writer == write_data && offset == 0x60000 && state.app_verified);
    return !fails(Fault::StreamResource);
}
#include "production_verify.inc"
void esp_restart() { ++state.boots; }
bool market_stage_install_receipt(const PendingLayout &pending) {
    assert(state.registered && state.pending.app_id[0] && state.queued);
    assert(pending.install_user == 1 && pending.install_device == 2 && pending.receipt_nonce[0] == 7);
    if (fails(Fault::ReceiptPersistence)) return false;
    state.receipt_pending = true;
    return true;
}
void market_retry_install_receipt() {
    assert(state.registered && !state.pending.app_id[0] && !state.queued);
    if (state.receipt_pending) {
        state.receipt_pending = false;
        ++state.receipts;
    }
}

static uint32_t layout_crc(const std::vector<esp_partition_info_t> &entries) {
    return entries.empty() ? 0 : entries.front().label[0];
}

static bool read_current_table(std::vector<esp_partition_info_t> *entries, uint32_t) {
    entries->resize(1);
    entries->front().label[0] = state.table_committed ? candidate.label[0] : 'p';
    return true;
}

static bool app_install_committed(const PendingLayout &) { return state.registered; }
#include "commit_identity.inc"

static constexpr bool local_install_read = false;
static bool remove_previous_layout(const PendingLayout &, bool &changed) {
    changed = false;
    return true;
}

#define esp_partition_find_first find_partition
#include "production_install.inc"
#undef esp_partition_find_first

ManifestApp release(bool has_resource) {
    ManifestApp app{};
    std::strcpy(app.id, "counter");
    std::strcpy(app.version, "1.0.0");
    std::memset(app.sha256, 'a', 64);
    app.size = 0x80000;
    app.app_source_offset = 0x20000;
    app.app_image_size = 0x36b80;
    if (has_resource) {
        app.install_partition_count = 1;
        auto &data = app.install_partitions[0];
        std::strcpy(data.label, resource.label);
        std::strcpy(data.subtype, "spiffs");
        data.source_offset = 0x60000;
        data.copy_size = 0x1000;
        data.partition_size = resource.size;
    }
    return app;
}

void reset() {
    state.fault = Fault::None;
    state.table_committed = state.queued = state.registered = false;
    state.app_verified = state.resource_verified = false;
    state.receipt_pending = false;
    binding_user = 1;
    state.boots = state.boot_selections = state.aborts = state.receipts = 0;
    state.cancelled = false;
    state.pending = {};
    physical_flash = 16u << 20;
    fixed[3].size = 0x1c0000;
}

bool install(AppManager &manager, const ManifestApp &app) {
    state.queued = true;
    const InstallTask task{1, 2};
    const bool result = http_install_artifact(app, &manager, nullptr, nullptr, &state.cancelled, false, &task);
    assert(install_cancel == nullptr);
    return result;
}

unsigned check_plan(bool resources, Fault fault) {
    reset();
    AppManager manager;
    const auto app = release(resources);
    state.fault = fault;
    state.cancelled = fails(Fault::CancelInitially);
    if (fault != Fault::None) {
        assert(!install(manager, app));
        assert(!state.registered && state.receipts == 0 && state.boots == 0);
        assert(bool(state.pending.app_id[0]) == (fault == Fault::TableWrite));
        switch (fault) {
        case Fault::SourceFetch:
        case Fault::PackageTransfer:
            assert(std::strcmp(install_error, kInstallDownloadFailed) == 0);
            break;
        case Fault::SourceTable:
        case Fault::PackageHashSetup:
        case Fault::PackageHashUpdate:
        case Fault::PackageHashFinish:
            assert(std::strcmp(install_error, kInstallVerificationFailed) == 0);
            break;
        case Fault::MergedHash:
            assert(std::strcmp(install_error, kInstallChecksumMismatch) == 0);
            break;
        case Fault::CancelDuringVerification:
            assert(std::strcmp(install_error, "Installation cancelled") == 0);
            break;
        case Fault::RebindDuringVerification:
            assert(std::strcmp(install_error, "Registration changed. Cancel installation") == 0);
            binding_user = 1;
            break;
        default:
            break;
        }
        if (fault >= Fault::SourceFetch && fault <= Fault::RebindDuringVerification)
            assert(!state.boot_selections);
        if (fault == Fault::UncheckedTable) assert(!state.boot_selections);
        if (state.table_committed) {
            std::fprintf(stderr, "Planning failure %d changed the live table without durable handoff\n",
                         static_cast<int>(fault));
            return 1;
        }
        state.cancelled = false;
        state.fault = Fault::None;
    }
    assert(install(manager, app));
    assert(std::strcmp(install_error, kInstallDownloadFailed) == 0);
    assert(state.table_committed && state.pending.app_id[0] && state.queued);
    assert(state.boots == 1 && !state.registered && state.receipts == 0);
    assert(install(manager, app));
    assert(state.boots == 1 && state.registered && state.receipts == 1 && !state.queued);
    return 0;
}

void check_unchanged_layout_is_marked_before_write() {
    reset();
    AppManager manager;
    const auto app = release(true);
    assert(install(manager, app));
    state.pending.original_table_crc = state.pending.planned_table_crc;
    state.fault = Fault::BeginApp;
    assert(!install(manager, app));
    assert(state.pending.write_started && state.receipts == 0);
}

void check_committed_offline_recovery() {
    reset();
    AppManager manager;
    const auto app = release(true);
    assert(install(manager, app));
    http_recover_committed_install(&manager);
    assert(state.queued && !state.registered && state.receipts == 0);
    state.fault = Fault::ClearRequest;
    assert(!install(manager, app) && state.queued && state.registered && state.receipt_pending);
    state.fault = Fault::UncheckedTable;
    http_recover_committed_install(&manager);
    assert(state.queued && state.receipts == 0);
    state.fault = Fault::None;
    binding_user = 3;
    http_recover_committed_install(&manager);
    assert(state.registered && !state.queued && state.receipt_pending && state.receipts == 0);
    http_recover_committed_install(&manager);
    binding_user = 1;
    market_retry_install_receipt();
    assert(state.receipts == 1);
}

void check_resume(bool resources, Fault fault) {
    reset();
    AppManager manager;
    const auto app = release(resources);
    assert(install(manager, app));
    state.fault = fault;
    const unsigned initial_boot_selections = state.boot_selections;
    if (fails(Fault::ForeignPending)) std::strcpy(state.pending.release_version, "2.0.0");
    assert(!install(manager, app));
    assert(state.table_committed && state.boots == 1 && state.receipts == 0 && state.queued);
    assert(state.pending.app_id[0]);
    if (fault == Fault::UncheckedTable) assert(!state.app_verified && !state.resource_verified &&
                                               state.boot_selections == initial_boot_selections);
    assert(state.registered == (fails(Fault::ReturnToFactory) || fails(Fault::ReceiptPersistence) ||
                                fails(Fault::ClearRequest)));
    assert(state.receipt_pending == fails(Fault::ClearRequest));
    assert(state.aborts == (fails(Fault::StreamApp) || fails(Fault::AppHash) ? 1u : 0u));
    std::strcpy(state.pending.release_version, app.version);
    state.cancelled = false;
    state.fault = Fault::None;
    assert(install(manager, app));
    assert(state.boots == 1 && state.registered && state.receipts == 1 && !state.queued);
}

int main() {
    unsigned failures = 0, cases = 0;
    check_unchanged_layout_is_marked_before_write();
    check_committed_offline_recovery();
    {
        PendingLayout pending{};
        InstalledAppRecord previous{};
        pending.address = previous.address = candidate.address;
        strcpy(pending.release_version, "1.0.0");strcpy(previous.version, "1.0.0");
        strcpy(pending.app_label, candidate.label);strcpy(previous.label, candidate.label);
        assert(!install_matches_registry(pending, &previous));
        pending.receipt_nonce[0] = 7;previous.install_id[0] = 4;
        assert(!install_matches_registry(pending, &previous));
        memcpy(previous.install_id, pending.receipt_nonce, sizeof(previous.install_id));
        assert(install_matches_registry(pending, &previous));
    }
    reset();
    {
        AppManager manager;
        const auto app = release(true);
        assert(install(manager, app));
        binding_user = 3;
        assert(!install(manager, app) && state.queued && state.pending.install_user == 1);
        assert(!state.app_verified && !state.registered && !state.receipts);
    }
    for (bool resources : {false, true}) {
        for (int fault = static_cast<int>(Fault::None); fault <= static_cast<int>(Fault::SaveLayout); ++fault) {
            failures += check_plan(resources, static_cast<Fault>(fault));
            ++cases;
        }
        for (int index = static_cast<int>(Fault::MissingApp); index <= static_cast<int>(Fault::ForeignPending); ++index) {
            const auto fault = static_cast<Fault>(index);
            if (!resources && fault >= Fault::MissingResource && fault <= Fault::CancelAtEnd) continue;
            check_resume(resources, fault);
            ++cases;
        }
        check_resume(resources, Fault::UncheckedTable);
        ++cases;
    }
    std::printf("%u/%u two-phase install and retry scenarios passed\n", cases - failures, cases);
    return failures ? 1 : 0;
}

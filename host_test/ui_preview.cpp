// 主机预览复用正式渲染器与正式字库，屏幕输出储存为无损压缩的 PPM。
// 不接入 OTA、网络或具体板卡驱动，不把预览能力编入 Base。
#include "board.h"
#include "columns.hpp"
#include "list_renderer.hpp"
#include "manager_ui.h"
#include "http_client.h"
#include "market_auth.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include <zlib.h>

static int width = 240, height = 320;
static bool monochrome = false;
static bool pointer = false, round_display = false;
static int safe_inset = 0;
static std::string output;
static const char *screen_name;
static bool connected = true, voice_available = true, list_scenes = false;

#ifdef XIAOKE_PREVIEW_ELEMENTS
static FILE *elements;
struct TextInkRun {
    int left, top, right, bottom;
    uint16_t ink;
    std::string text;
};
static std::vector<TextInkRun> text_ink_runs;
static bool check_text_ink;
bool preview_glyph_audit_enabled;
static FILE *glyph_report;
static FILE *frame_report;
static FILE *touch_report;
struct VisibleTarget {
    std::string kind, label;
    base_ui::Box bounds;
};
static std::vector<VisibleTarget> visible_targets;
static std::map<std::pair<int, PreviewGlyphSource>, unsigned> glyph_counts;
struct GlyphIssue {
    unsigned codepoint;
    int size, x, y;
    const char *reason;
};
static std::vector<GlyphIssue> glyph_issues;
static unsigned windowed_glyphs;

void preview_glyph(unsigned cp, int size, PreviewGlyphSource source,
                   int x, int y, bool screen_clipped, bool window_clipped,
                   unsigned painted, unsigned contrasting) {
    // No ink is required for spacing characters and discretionary soft hyphens.
    if (cp == 0xa0 || cp == 0xad || cp == 0x202f || cp == 0x3000 ||
        (cp >= 0x2000 && cp <= 0x200a))
        return;
    ++glyph_counts[{size, source}];
    if (window_clipped)
        ++windowed_glyphs;
    const char *reason = source == PreviewGlyphSource::missing ? "missing"
        : screen_clipped ? "screen-clipped"
        : !painted && !window_clipped ? "blank"
        : painted && !contrasting && !window_clipped ? "no-contrast"
        : nullptr;
    if (reason)
        glyph_issues.push_back({cp, size, x, y, reason});
}

static void write_glyph_audit() {
    fprintf(glyph_report, "frame\t%s\t%u\n", screen_name, windowed_glyphs);
    for (const auto &[key, count] : glyph_counts) {
        static constexpr const char *sources[] = {"native", "solid", "scaled", "missing"};
        fprintf(glyph_report, "glyphs\t%d\t%s\t%u\n",
                key.first, sources[static_cast<unsigned>(key.second)], count);
    }
    for (const auto &issue : glyph_issues)
        fprintf(glyph_report, "issue\t%s\tU+%04X\t%d\t%d\t%d\n",
                issue.reason, issue.codepoint, issue.size, issue.x, issue.y);
}

static unsigned rgb_distance(uint16_t lhs, uint16_t rhs) {
    return 2 * std::abs(int(lhs >> 11) - int(rhs >> 11))
        + std::abs(int((lhs >> 5) & 63) - int((rhs >> 5) & 63))
        + 2 * std::abs(int(lhs & 31) - int(rhs & 31));
}

static void write_text_ink_audit(const uint16_t *pixels) {
    const auto path = output + "/" + screen_name + ".ink.tsv";
    FILE *file = fopen(path.c_str(), "w");
    if (!file) std::abort();
    fprintf(file, "runs\t%zu\n", text_ink_runs.size());
    for (const auto &run : text_ink_runs) {
        if (run.left < 0 || run.top < 0 || run.right > width || run.bottom > height) {
            fprintf(file, "bounds\t%s\n", run.text.c_str());
            continue;
        }
        unsigned nearest = 190, farthest = 0;
        for (int y = run.top; y < run.bottom; ++y)
            for (int x = run.left; x < run.right; ++x) {
                const auto delta = rgb_distance(pixels[y * width + x], run.ink);
                nearest = std::min(nearest, delta);
                farthest = std::max(farthest, delta);
            }
        // Glyphs without a full-coverage pixel still qualify if their edge
        // moves visibly toward the ink color.
        if (farthest < 12 || nearest * 2 > farthest)
            fprintf(file, "no-contrast\t%s\n", run.text.c_str());
    }
    fclose(file);
}

static void write_frame_audit(const uint16_t *pixels) {
    const auto size = size_t(width) * height;
    const auto signature = crc32_z(0, reinterpret_cast<const Bytef *>(pixels),
                                   size * sizeof(*pixels));
    const uint16_t background = pixels[0];
    bool has_content = false, outside = false, nonbinary = false;
    const int cx = width / 2, cy = height / 2;
    const int radius = std::min(width, height) / 2 - std::max(3, safe_inset);
    for (int y = 0; y < height; ++y) {
        const int dy = y - cy;
        for (int x = 0; x < width; ++x) {
            const uint16_t pixel = pixels[size_t(y) * width + x];
            nonbinary |= monochrome && pixel != 0 && pixel != 0xffff;
            if (pixel == background)
                continue;
            has_content = true;
            const int dx = x - cx;
            outside |= round_display ? dx * dx + dy * dy > radius * radius
                : x < safe_inset || x >= width - safe_inset ||
                  y < safe_inset || y >= height - safe_inset;
        }
    }
    fprintf(frame_report, "%s\t%d\t%d\t%zu\t%08lx\t%d\t%d\t%d\n", screen_name,
            width, height, size, signature, has_content, outside, nonbinary);
}

void preview_element(const char *kind, int x, int y, int w, int h,
                     const char *text, int size, int color, int selected) {
    if (!elements || w <= 0 || h <= 0)
        return;
    if (touch_report && (!strcmp(kind, "control") || !strcmp(kind, "card") ||
                         !strcmp(kind, "row") || !strcmp(kind, "header-back") ||
                         !strcmp(kind, "column-menu") || !strcmp(kind, "direct-link") ||
                         !strcmp(kind, "favorite") || !strcmp(kind, "description-reader")))
        visible_targets.push_back({kind, text, {x, y, w, h}});
    if (check_text_ink && strcmp(kind, "text") == 0 && text[strspn(text, " \t\r\n")])
        text_ink_runs.push_back({x, y, x + w, y + h, uint16_t(color), text});
    fprintf(elements, "%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t",
            kind, x, y, x + w, y + h, size, color, selected);
    for (const char *p = text; *p; ++p)
        fputc(*p == '\n' || *p == '\t' || *p == '\r' ? ' ' : *p, elements);
    fputc('\n', elements);
}
#endif

static bool scene(const char *name) {
    screen_name = name;
    if (list_scenes) {
        puts(name);
        return false;
    }
    const auto *filter = std::getenv("XIAOKE_PREVIEW_SCENES");
    const bool include = !filter || std::string(filter).find("\n" + std::string(name) + "\n") != std::string::npos;
#ifdef XIAOKE_PREVIEW_ELEMENTS
    if (elements)
        fclose(elements);
    text_ink_runs.clear();
    visible_targets.clear();
    glyph_counts.clear();
    glyph_issues.clear();
    windowed_glyphs = 0;
    preview_glyph_audit_enabled = include && glyph_report;
    check_text_ink = include && std::getenv("XIAOKE_PREVIEW_TEXT_INK");
    elements = include && std::getenv("XIAOKE_PREVIEW_ELEMENTS") && !std::getenv("XIAOKE_PREVIEW_NO_PSRAM")
        ? fopen((output + "/" + name + ".tsv").c_str(), "w") : nullptr;
#endif
    return include;
}
static int64_t preview_now = 0;
int64_t esp_timer_get_time() { return preview_now; }

class PreviewBoard final : public Board {
    std::vector<uint16_t> rows_;
    int next_row_ = 0;
public:
    void Initialize() override {}
    const char *name() const override {
        if (const auto *name = std::getenv("XIAOKE_PREVIEW_BOARD"))
            return name;
        return "preview";
    }
    const char *type() const override { return "preview"; }
    int DisplayWidth() const override { return width; }
    int DisplayHeight() const override { return height; }
    bool MonochromeDisplay() const override { return monochrome; }
    bool AllowsTextAnimation() const override { return !std::getenv("XIAOKE_PREVIEW_STATIC_TEXT"); }
    bool HasPointer() const override { return pointer; }
    bool HasPhysicalColumnGesture() const override {
        return !std::getenv("XIAOKE_PREVIEW_NO_PHYSICAL_COLUMN");
    }
    const char *NetworkSetupHint() const override {
        const auto *network = std::getenv("XIAOKE_PREVIEW_NETWORK");
        if (network && !strcmp(network, "ml307")) return "Insert SIM / check mobile signal";
        if (network && !strcmp(network, "rndis")) return "Connect USB RNDIS adapter / DHCP";
        return Board::NetworkSetupHint();
    }
    bool NeedsHttpTransport() const override {
        const auto *network = std::getenv("XIAOKE_PREVIEW_NETWORK");
        return network && !strcmp(network, "ml307");
    }
    bool RoundDisplay() const override { return round_display; }
    int DisplaySafeInset() const override { return safe_inset; }
    bool SupportsPartialFlush() const override { return !monochrome; }
    void FlushDisplayRows(const uint16_t *pixels, int y, int count) override {
        // 验证展开后的行完整、连续；最后一条可不足四行。
        if (y != next_row_ || count <= 0 || y + count > height) std::abort();
        if (y == 0) rows_.resize(size_t(width) * height);
        std::copy_n(pixels, size_t(width) * count, rows_.begin() + size_t(y) * width);
        next_row_ += count;
        if (next_row_ == height) { FlushDisplay(rows_.data()); next_row_ = 0; }
    }
    const char *NavigationHint() const override {
        if (const auto *hint = std::getenv("XIAOKE_PREVIEW_NAVIGATION"))
            return hint;
        return "Up/down: choose; confirm: open; hold confirm: return";
    }
    const char *PrimaryControlLabel() const override { return std::getenv("XIAOKE_PREVIEW_PRIMARY"); }
    const char *NextControlLabel() const override { return std::getenv("XIAOKE_PREVIEW_NEXT"); }
    void FlushDisplay(const uint16_t *pixels) override {
#ifdef XIAOKE_PREVIEW_ELEMENTS
        if (frame_report)
            write_frame_audit(pixels);
        if (check_text_ink && elements)
            write_text_ink_audit(pixels);
        if (preview_glyph_audit_enabled)
            write_glyph_audit();
#endif
        if (std::getenv("XIAOKE_PREVIEW_TRACE_ONLY"))
            return;
        const auto path = output + "/" + screen_name + ".ppm.gz";
        gzFile file = gzopen(path.c_str(), "wb1");
        if (!file) std::abort();
        if (gzprintf(file, "P6\n%d %d\n255\n", width, height) <= 0) std::abort();
        std::vector<unsigned char> row(size_t(width) * 3);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const uint16_t rgb = pixels[y * width + x];
                row[3 * x] = (rgb >> 11) * 255 / 31;
                row[3 * x + 1] = ((rgb >> 5) & 63) * 255 / 63;
                row[3 * x + 2] = (rgb & 31) * 255 / 31;
            }
            if (gzwrite(file, row.data(), unsigned(row.size())) != int(row.size())) std::abort();
        }
        if (gzclose(file) != Z_OK) std::abort();
    }
};
Board *create_board() { static PreviewBoard board; return &board; }
bool Board::StartNetwork() { return false; }
bool Board::ConfigureNetwork() { return false; }
bool Board::NetworkConnected() const { return connected; }
bool Board::SynchronizeClock() { return false; }

bool app_registry_load(AppRegistry *) { return false; }
bool app_registry_summary(const InstalledAppRecord &, char *, size_t) { return false; }
bool app_registry_save_summary(const InstalledAppRecord &, const char *) { return false; }
bool app_registry_last_label(char *, size_t) { return false; }
const InstalledAppRecord *app_registry_find(const AppRegistry &registry, const char *id) {
    for (unsigned i = 0; i < registry.count; ++i)
        if (!strcmp(registry.apps[i].id, id))
            return &registry.apps[i];
    return nullptr;
}
bool http_fetch_manifest(const char *, ManifestIndex *, const char *) { return false; }
bool http_search_manifest(const char *, unsigned, uint64_t, ManifestIndex *, unsigned) { return false; }
bool http_manifest_account_required() { return false; }
bool http_manifest_catalog_changed() { return false; }
bool http_refresh_artifact(ManifestApp *, CardIcon *, const InstallTask *) { return false; }
#if XIAOKE_CARD_ARTWORK
void app_registry_icon(const InstalledAppRecord &, CardIcon &out) { out = {}; }
void app_registry_save_icon(const InstalledAppRecord &, const CardIcon &) {}
#endif
bool http_install_artifact(const ManifestApp &, AppManager *, InstallProgress, void *,
                           const std::atomic<bool> *, bool, const InstallTask *) { return false; }
bool http_uninstall_artifact(const char *, AppManager *) { return false; }
bool http_cancel_install(AppManager *, bool *) { return false; }
void http_recover_committed_install(AppManager *) {}
const char *market_index_url() { return ""; }
const char *http_install_error() { return ""; }
int market_auth_pair(char[7]) { return -1; }
int market_auth_pair(char[7], uint32_t &) { return -1; }
extern "C" bool wifi_manager_portal_active() { return false; }
extern "C" bool wifi_manager_request_startup_setup() { return false; }
extern "C" bool wifi_manager_show_setup() { return false; }
extern "C" bool wifi_manager_finish_setup() { return false; }
bool market_auth_binding(uint64_t &, uint64_t &) { return false; }
int market_auth_favorite(const char *, bool) { return -1; }
int market_auth_wait(char[7], bool, const std::atomic<bool> &, uint32_t *) { return -1; }
VoiceClient &VoiceClient::Instance() { static VoiceClient client; return client; }
bool VoiceClient::Available() const { return voice_available; }
bool VoiceClient::CloseAndWait(uint32_t) { return true; }
void VoiceClient::AnnounceRegistrationCode(const char *) {}
bool VoiceClient::ToggleConversation() {
    active_ = automatic_ = !Conversing();
    return true;
}
void VoiceClient::Close() { active_ = automatic_ = false; }
void VoiceClient::Cancel() {}
void VoiceClient::Snapshot(VoiceSnapshot &out) { out.Reset(); }
void VoiceClient::StatusText(char *out, size_t capacity) { if (capacity) out[0] = 0; }
bool VoiceClient::TakeAction(VoiceAction &) { return false; }
bool VoiceClient::Favorite(const char *, bool) { return false; }
void VoiceClient::Context(uint32_t, const char *, const char *, const char *, const char *) {}
void VoiceClient::View(const char *, uint64_t, const char *, const char *, int, uint64_t, uint64_t,
                       const VoiceEntry *, int, const char *, const char *, const char *) {}

#ifdef XIAOKE_PREVIEW_DEVICE_FIXTURES
static const char *local_install_address = "";
namespace lan_install {
const char *address() { return local_install_address; }
const char *pin() { return "010203"; }
}
#endif

struct PreviewScenes {
#ifdef XIAOKE_PREVIEW_ELEMENTS
    static void check_taps(const ManagerUI &ui, const char *name) {
        if (!touch_report)
            return;
        using Tap = ManagerUI::Tap;
        bool outside = true;
        for (const auto &point : {std::pair{-1, height / 2}, {width, height / 2},
                                 {width / 2, -1}, {width / 2, height}})
            outside &= ui.pointer_target(point.first, point.second).tap == Tap::Outside;
        fprintf(touch_report, "frame\t%s\t%d\n", name, outside);
        for (const auto &[kind, label, box] : visible_targets) {
            const auto expected = kind == "header-back" ? Tap::Back
                : kind == "column-menu" || kind == "direct-link" ? Tap::Column
                : kind == "favorite" ? Tap::Favorite
                : kind == "control" && (label == i18n_text("Voice apps") ||
                                         label == i18n_text("End voice")) ? Tap::Voice
                : kind == "control" && label == i18n_text("HOLD MIC") ? Tap::None
                : Tap::Item;
            const int right = box.x + box.width, bottom = box.y + box.height;
            const int cx = box.x + box.width / 2, cy = box.y + box.height / 2;
            const auto target = ui.pointer_target(cx, cy);
            bool positive = target.tap == expected;
            if (positive && expected == Tap::Item) {
                char title[96]{}, subtitle[128]{};
                ui.item_text(target.item, title, sizeof(title), subtitle, sizeof(subtitle));
                positive &= kind == "description-reader" ? target.item == 1 : label == title;
            }
            bool negative = true, boundary = true;
            for (const auto &point : {std::pair{box.x, cy}, {right - 1, cy},
                                     {cx, box.y}, {cx, bottom - 1}}) {
                const auto received = ui.pointer_target(point.first, point.second);
                boundary &= received.tap == target.tap && received.item == target.item;
            }
            // A hold-to-talk label itself is not a tap target. Its press
            // duration is covered by the voice pointer state-machine tests.
            if (expected != Tap::None) {
                for (const auto &point : {std::pair{box.x - 1, cy}, {right, cy},
                                         {cx, box.y - 1}, {cx, bottom}}) {
                    const auto received = ui.pointer_target(point.first, point.second);
                    negative &= received.tap != target.tap || received.item != target.item;
                }
            }
            fprintf(touch_report, "target\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n",
                    kind.c_str(), box.x, box.y, right, bottom, int(expected),
                    int(target.tap), positive, negative, boundary);
        }
    }
#endif
    static void render(Board &board) {
        using Screen = ManagerUI::Screen;
        using Access = terminal::Access;
        ManagerUI ui(nullptr);
        const char *fixture = std::getenv("XIAOKE_PREVIEW_DEVICE_CASE");
        const char *network = std::getenv("XIAOKE_PREVIEW_NETWORK");
        const bool mobile_transport = network && (!strcmp(network, "ml307") || !strcmp(network, "rndis"));
        const bool long_text = fixture && !strcmp(fixture, "long-text");
        const bool missing_summary = fixture && !strcmp(fixture, "missing-summary");
        const bool chinese = i18n_current_lang()[0] == 'z';
        // Use valid manifest records at the byte limit. Oversized names are
        // rejected by the parser before they can reach a device screen.
        constexpr char han_name[] = "本地混排应用 Wi-Fi 802.11n ESP32-S3 图像语音与离线";
        constexpr char han_summary[] = "这段描述包含中英文 Wi-Fi、版本 1.3.3 和 100% 等文字，验证名称和摘要在紧凑卡片中的显示范围。";
        constexpr char latin_name[] = "Extended offline release for Wi-Fi 802.11 n ESP32-S3 v1.3.3 RC1";
        static_assert(sizeof(han_name) == sizeof(ManifestApp::name));
        static_assert(sizeof(han_summary) == sizeof(ManifestApp::description));
        static_assert(sizeof(latin_name) == sizeof(ManifestApp::name));
        const char *extended_name = chinese ? han_name : latin_name;
        const char *app = std::getenv("XIAOKE_PREVIEW_TRANSFER_APP");
        if (!app) app = long_text ? extended_name : "Xiaozhi AI";
        const char *summary = i18n_current_lang()[0] == 'z'
            ? "语音聊天，支持你好小智唤醒和多轮对话。也可以继续追问，查看更完整的应用介绍。"
            : "Voice chat with wake-word activation and follow-up conversations. "
              "Open the summary to read the complete description.";
        const auto status = [&](const char *key) {
            snprintf(ui.status_, sizeof(ui.status_), "%s", i18n_text(key));
        };
        const auto show = [&](const char *name) {
            if (scene(name)) {
                ui.redraw();
#ifdef XIAOKE_PREVIEW_ELEMENTS
                check_taps(ui, name);
#endif
            }
        };
        const auto view = [&](Screen screen) {
            ui.navigate(screen);
            status("");
        };
        struct Example {
            const char *id, *zh, *en, *zh_summary, *en_summary;
        };
        const Example xiaozhi{"xiaozhi", "小智 AI", "Xiaozhi AI",
                             "语音聊天，随时陪你聊一聊", "Voice chat whenever you like"};
        const Example snake{"snake", "贪吃蛇", "Snake",
                           "不用联网，也能轻松玩", "Play without a network"};
        const Example clock{"offline-clock", "离线时钟", "Offline Clock",
                           "时间、日期，一眼看清", "Time and date at a glance"};
        const Example private_clock{"private-clock", "私有时钟", "Private Clock",
                                   "我有权限使用的应用", "An app shared with me"};
        const Example paint{"pixel-photo", "像素画板", "Pixel Canvas",
                           "最近发布，画一点小创意", "Draw something in pixels"};
        const Example puzzle{"pixel-puzzle", "像素拼图", "Pixel Puzzle",
                            "益智游戏 · 尚未安装", "Puzzle game · Not installed"};
        const Example bricks{"arcade-bricks", "打砖块", "Brick Breaker",
                            "经典闯关游戏", "A classic arcade game"};
        const auto name_of = [&](const Example &sample) {
            return long_text ? extended_name : chinese ? sample.zh : sample.en;
        };
        const auto description_of = [&](const Example &sample) {
            if (missing_summary) return "";
            if (long_text && !chinese)
                return "An extended description for the local Wi-Fi 802.11 application. "
                       "Check label readability and focus with long titles and copy.";
            if (long_text)
                return han_summary;
            return chinese ? sample.zh_summary : sample.en_summary;
        };
        const auto set_catalog = [&](std::initializer_list<Example> apps) {
            ui.index_.total = ui.index_.count = int(apps.size());
            ui.total_known_ = true;
            int i = 0;
            for (const auto &sample : apps) {
                auto &entry = ui.index_.apps[i++];
                snprintf(entry.id, sizeof(entry.id), "%s", sample.id);
                snprintf(entry.name, sizeof(entry.name), "%s", name_of(sample));
                snprintf(entry.description, sizeof(entry.description), "%s", description_of(sample));
            }
        };
        const auto pages = [&](const char *first, int page_limit = 0) {
            const bool navigation = ui.screen_ == Screen::Navigation;
            const auto layout = base_ui::layout(board);
            const auto list = base_ui::catalog_layout(layout, board, navigation,
                                                       ui.list_notice(layout), ui.root_view(),
                                                       ui.market_ready() && voice_available);
            const int capacity = list.capacity();
            const int count = ui.item_count() - (list.return_rail &&
                ui.action(ui.item_count() - 1) == ManagerUI::Action::Back);
            const int last = std::max(0, count - 1);
            const int actual = last / capacity + 1;
            page_limit = page_limit ? std::min(page_limit, actual) : actual;
            show(first);
            for (int i = 1; i < page_limit; ++i) {
                ui.selected_ = std::min(last, i * capacity);
                show((std::string(first) + " page " + std::to_string(i + 1)).c_str());
            }
            ui.selected_ = 0;
        };
        ui.access_ = Access::Registered;
        const Example local_apps[] = {xiaozhi, snake, clock};
        const auto installed_count = ui.installed_.count = std::size(local_apps);
        for (unsigned i = 0; i < installed_count; ++i) {
            const auto &sample = local_apps[i];
            auto &local = ui.installed_.apps[i];
            snprintf(local.id, sizeof(local.id), "%s", sample.id);
            snprintf(local.name, sizeof(local.name), "%s", name_of(sample));
            snprintf(local.version, sizeof(local.version), "2.5.2");
            snprintf(ui.installed_summaries_[i], sizeof(ui.installed_summaries_[i]), "%s",
                     description_of(sample));
        }
        view(Screen::Installed);
        pages("XIAOKE");
        pages("Startup apps");
        pages("Return from app");
        ui.cleanup_ = true;
        pages("Choose apps to remove");
        ui.cleanup_ = false;
        const bool column_picker = base_ui::has_column_picker(board);
#ifdef XIAOKE_PREVIEW_DEVICE_FIXTURES
        if (!column_picker || network) {
            if (!column_picker && !mobile_transport) {
                local_install_address = long_text ? "255.255.255.254" : "192.168.100.200";
                pages("LAN install address and PIN");
                ui.installed_.count = 0;
                pages("LAN install without local apps");
                ui.installed_.count = installed_count;
                local_install_address = "";
            }
            if (!mobile_transport) {
                ui.network_after_job_ = true;
                pages("Wi-Fi setup queued");
                ui.network_after_job_ = false;
            }
            status("Cannot start app");
            pages("Local app launch failed");
            status("");
            ui.cleanup_ = true;
            ui.installed_.count = 0;
            pages("No app to remove");
            ui.installed_.count = installed_count;
            status("Cannot remove app");
            pages("Cleanup removal failed");
            ui.cleanup_ = false;
            status("");
        }
        if (network && column_picker && !mobile_transport) {
            view(Screen::Info);
            local_install_address = long_text ? "255.255.255.254" : "192.168.100.200";
            show("LAN system address and PIN");
            local_install_address = "";
            view(Screen::Installed);
        }
#endif
        if (column_picker) {
        for (int i = 1; i < int(terminal::Column::Count); ++i) {
            ui.column_ = terminal::Column(i);
            if (ui.column_ == terminal::Column::System) {
                view(Screen::Info);
                ui.selected_ = ui.first_action();
                show(terminal::column_title(ui.column_));
                for (int index = ui.first_action(); index < ui.item_count(); ++index) {
                    ui.selected_ = index;
                    show((std::string("System information focus ") +
                          std::to_string(index - ui.first_action())).c_str());
                }
                continue;
            }
            view(Screen::Store);
            switch (ui.column_) {
            case terminal::Column::Mine: set_catalog({private_clock, xiaozhi}); break;
            case terminal::Column::Latest: set_catalog({paint, xiaozhi, snake}); break;
            case terminal::Column::Growth: set_catalog({clock, snake, xiaozhi}); break;
            default: set_catalog({xiaozhi, snake, clock}); break;
            }
            pages(terminal::column_title(ui.column_), ui.index_.count);
        }
        ui.access_ = Access::Unregistered;
        show("Device information unregistered");
        connected = false;
        ui.access_ = Access::Offline;
        show("Device information offline");
        }
        connected = false;
        ui.access_ = Access::Offline;
        view(Screen::Installed);
        pages("My apps offline");
        status("Connection failed. Try again");
        pages("Network recovery");
        ui.installed_.count = 0;
        status("");
        pages("My apps empty");
        ui.installed_.count = installed_count;
        status("Installation cancelled");
        pages("Installation cancelled");
        if (column_picker) {
        view(Screen::Store);
        ui.column_ = terminal::Column::Latest;
        ui.index_.count = 0;
        ui.total_known_ = false;
        ui.catalog_needed_ = true;
        show("Market offline");
        connected = true;
        ui.access_ = Access::Registered;
        status("Loading apps");
        show("Market loading");
        set_catalog({paint, xiaozhi, snake});
        pages("Market loading with apps");
        ui.index_.count = 0;
        ui.total_known_ = false;
        status("Market unavailable");
        ui.catalog_needed_ = false;
        show("Market unavailable");
        ui.total_known_ = true;
        status("");
        show("Market empty");
        ui.voice_view_ = true;
        const Example voice_apps[] = {snake, puzzle, bricks};
        ui.voice_.total = ui.voice_.count = std::size(voice_apps);
        for (int i = 0; i < ui.voice_.count; ++i) {
            const auto &sample = voice_apps[i];
            auto &entry = ui.voice_.entries[i];
            snprintf(entry.id, sizeof(entry.id), "%s", sample.id);
            snprintf(entry.name, sizeof(entry.name), "%s", name_of(sample));
            snprintf(entry.summary, sizeof(entry.summary), "%s", description_of(sample));
        }
        VoiceClient::Instance().ToggleConversation();
        pages("VOICE SEARCH");
        ui.voice_.count = ui.voice_.total = 0;
        show("Voice search empty");
        VoiceClient::Instance().Close();
        ui.voice_view_ = false;
        }
        connected = true;
        ui.access_ = Access::Registered;
        view(Screen::Installed);
        for (const auto &[name, notice] : {std::pair{"Voice listening", "Listening..."},
             {"Voice thinking", "Thinking..."}, {"Voice speaking", "Speaking..."},
             {"Voice unavailable", "Voice needs a registered online device"},
             {"Application removed", "Removed"}}) {
            voice_available = strcmp(name, "Voice unavailable") != 0;
            if (voice_available && strcmp(name, "Application removed") != 0)
                VoiceClient::Instance().ToggleConversation();
            status(notice);
            pages(name);
            VoiceClient::Instance().Close();
        }
        if (column_picker) {
            voice_available = false;
            ui.column_ = terminal::Column::Installed;
            ui.open_navigation();
            pages("Switch view");
            ui.back();
            view(Screen::Store);
            ui.column_ = terminal::Column::Latest;
            ui.open_navigation();
            show("Switch view from Latest");
        }
        set_catalog({xiaozhi});
        snprintf(ui.index_.apps[0].name, sizeof(ui.index_.apps[0].name), "%s", app);
        snprintf(ui.index_.apps[0].description, sizeof(ui.index_.apps[0].description), "%s", summary);
        ui.pending_valid_ = true;
        ui.pending_ = ui.index_.apps[0];
        view(column_picker ? Screen::Info : Screen::Installed);
        if (!column_picker)
            pages("Local apps with installation");
        for (int i = 0; i < ui.item_count(); ++i)
            if (ui.action(i) == ManagerUI::Action::Transfer) {
                ui.selected_ = i;
                show("Current installation entry");
            }
        ui.pending_valid_ = false;
        voice_available = true;

        view(Screen::App);
        ui.detail_ = ui.index_.apps[0];
        snprintf(ui.detail_.version, sizeof(ui.detail_.version), "2.5.3");
        snprintf(ui.detail_.sha256, sizeof(ui.detail_.sha256), "sample");
        const auto action_focus = [&](const char *base) {
            const bool reader = ui.screen_ == Screen::App && ui.detail_.description[0];
            ui.physical_focus_ = true;
            const int initial = ui.selected_;
            const int first = reader ? 2 : ui.first_action();
            for (int focus = 0; first + focus < ui.item_count(); ++focus) {
                ui.selected_ = first + focus;
                show((std::string(base) + " focus " + std::to_string(focus)).c_str());
            }
            if (reader) {
                ui.selected_ = 1;
                show((std::string(base) + " focus reader").c_str());
            }
            ui.selected_ = initial;
            ui.physical_focus_ = false;
        };
        if (column_picker) {
        show("App");
        action_focus("App");
        ui.physical_focus_ = true;
        ui.selected_ = 3;
        show("App remove focus");
        ui.selected_ = 2;
        ui.physical_focus_ = false;
        // The overview and the favorite references show an installed app
        // at the current version. Keep the separate update capture above.
        snprintf(ui.installed_.apps[0].version, sizeof(ui.installed_.apps[0].version), "%s", ui.detail_.version);
        show("App overview");
        action_focus("App overview");
        ui.detail_.favorited = true;
        status("Saved");
        show("App saved");
        action_focus("App saved");
        status("Could not save");
        show("Save failed");
        action_focus("Save failed");
        status("");
        ui.reading_ = true;
        for (int offset = 0; offset <= base_ui::reading_limit(board, ui.detail_.description); ++offset) {
            ui.reading_offset_ = offset;
            show(offset ? ("FULL SUMMARY page " + std::to_string(offset + 1)).c_str() : "FULL SUMMARY");
        }
        ui.reading_offset_ = 0;
        ui.reading_ = false;
        ui.installed_.count = 0;
        show("App available to install");
        action_focus("App available to install");
        ui.installed_.count = installed_count;
        connected = false;
        show("App installed offline");
        action_focus("App installed offline");
        ui.detail_.description[0] = 0;
        show("App without summary");
        status("Cannot start app");
        show("App launch failed");
        connected = true;
        }

        view(Screen::Remove);
        ui.remove_ = ui.installed_.apps[1];
        show("Remove");
        ui.selected_ = 1;
        show("Remove confirm focus");
        ui.selected_ = 0;
        status("Please wait");
        show("Remove busy");
#ifdef XIAOKE_PREVIEW_DEVICE_FIXTURES
        status("Cannot remove app");
        show("Remove failed");
        view(Screen::Replace);
        show("Replace app in place");
        action_focus("Replace app in place");
#endif

        view(Screen::Registration);
        ui.selected_ = ui.first_action();
        ui.access_ = Access::Checking;
        ui.pair_checking_ = true;
        show("Registration checking");
        action_focus("Registration checking");
        ui.pair_checking_ = false;
        ui.access_ = Access::Unregistered;
        snprintf(ui.pair_code_, sizeof(ui.pair_code_), "123456");
        show("Register device");
        action_focus("Register device");
        ui.pair_checking_ = true;
        show("Registration checking with code");
        ui.pair_checking_ = false;
        ui.selected_ = ui.first_action();
        show("Register device back focus");
        ui.pair_code_[0] = 0;
        status("Market unavailable");
        show("Registration unavailable");
        action_focus("Registration unavailable");
        connected = false;
        status("Offline");
        show("Registration offline");
        action_focus("Registration offline");
        connected = true;
        ui.access_ = Access::Registered;

        view(Screen::Transfer);
        ui.selected_ = 1;
        ui.pending_valid_ = ui.install_running_ = true;
        status("Downloading / verifying");
        {
            const auto app_release = ui.pending_;
            ui.pending_ = {};
            snprintf(ui.pending_.id, sizeof(ui.pending_.id), "xiaoke-base");
            snprintf(ui.pending_.name, sizeof(ui.pending_.name), "%s", i18n_text("XIAOKE"));
            ui.displayed_percent_ = -1;
            ui.core_notice_since_ = 0;
            preview_now = 3000000;
            show("Core update in progress");
            action_focus("Core update in progress");
            if (width <= 128 && height <= 64) {
                struct Stage { const char *scene; const char *label; int percent; };
                for (const auto &stage : {Stage{"Core update preparing", "Prepare storage", 0},
                                         Stage{"Core update verifying", "Verify package", 42},
                                         Stage{"Core update writing", "Writing app", 100}}) {
                    ui.displayed_percent_ = stage.percent;
                    snprintf(ui.status_, sizeof(ui.status_), "%s %d%%", i18n_text(stage.label), stage.percent);
                    show(stage.scene);
                }
                ui.displayed_percent_ = -1;
                status("Downloading / verifying");
                for (const auto &[name, time] :
                     {std::pair{"Core update power notice", 0}, {"Core update apps kept", 6000000},
                      {"Core update pairing kept", 9000000}}) {
                    preview_now = time;
                    show(name);
                    action_focus(name);
                }
            }
            preview_now = 0;
            ui.core_notice_since_ = -1;
            ui.pending_ = app_release;
        }
        show("Installing");
        for (const auto &[stage, percent] :
             {std::pair{"Download", 42}, {"Verify package", 100}, {"Prepare storage", 0},
              {"Install app", 68}, {"Install resources", 66}}) {
            ui.displayed_percent_ = percent;
            const char *label = strcmp(stage, "Install app") == 0 ? "Writing app" : stage;
            snprintf(ui.status_, sizeof(ui.status_), "%s %d%%", i18n_text(label), percent);
            show(stage);
            action_focus(stage);
        }
        status("Cancelling installation");
        ui.displayed_percent_ = -1;
        ui.cancel_pending_ = true;
        ui.selected_ = 1;
        show("Cancelling installation");
        action_focus("Cancelling installation");
        ui.cancel_pending_ = false;
        ui.install_running_ = false;
        status(kInstallDownloadFailed);
        show("Installation paused");
        action_focus("Installation paused");
        status(kInstallVerificationFailed);
        show("Package verification failed");
        action_focus("Package verification failed");
        status(kInstallChecksumMismatch);
        show("Package checksum mismatch");
        action_focus("Package checksum mismatch");
        ui.needs_space_ = true;
        status("Not enough space. Remove app");
        show("Installation needs space");
        action_focus("Installation needs space");
        status("Cannot cancel. Retry later");
        show("Installation cancellation failed");
#ifdef XIAOKE_PREVIEW_DEVICE_FIXTURES
        ui.needs_space_ = false;
        ui.install_binding_changed_ = true;
        show("Installation binding changed");
        action_focus("Installation binding changed");
        ui.install_binding_changed_ = false;
        ui.install_task_.phase = InstallPhase::Cancelling;
        show("Installation restart during cancellation");
        action_focus("Installation restart during cancellation");
        ui.install_task_ = {};
        connected = false;
        status(kInstallDownloadFailed);
        show("Installation retry offline");
        action_focus("Installation retry offline");
        connected = true;
        ui.access_ = Access::Unregistered;
        show("Installation retry needs registration");
        action_focus("Installation retry needs registration");
        ui.access_ = Access::Registered;
#endif
        ui.needs_space_ = ui.pending_valid_ = false;
        ui.completed_valid_ = true;
        status("Installed");
        show("Installed");
        action_focus("Installed");

        const char *setup_ssid = long_text ? "Xiaozhi-1234-5678-9023-4567-89012" : "Xiaozhi-1234";
        if (!mobile_transport) {
        for (const auto &[name, note] : {std::pair{"WIFI SETUP", "Connect your phone"},
             {"CONNECTING", "Connecting..."}, {"Wi-Fi failed", "Connection failed. Try again"},
             {"Wi-Fi save failed", "Cannot save network. Retry"}, {"Wi-Fi connected", "Connected"}}) {
            const bool single = base_ui::single_primary_key(board);
            const bool connecting = !strcmp(name, "CONNECTING");
            char hint[96];
            base_ui::back_key_hint(board, hint, sizeof(hint));
            const int count = base_ui::wifi_setup(board, setup_ssid, i18n_text(note),
                                                  hint, pointer || single, 0, false, connecting);
            for (int part = 0; part < count; ++part) {
                const std::string frame = part ? std::string(name) + " page " + std::to_string(part + 1) : name;
                if (scene(frame.c_str()))
                    base_ui::wifi_setup(board, setup_ssid, i18n_text(note),
                                        hint, pointer || single, part, true, connecting);
            }
        }
        }
        if ((network ? mobile_transport : !fixture) && scene("Mobile network"))
            base_ui::message(board, i18n_text("Mobile network"), i18n_text("Connecting..."),
                             "", "", "", false, true);
        if (scene("Startup"))
            base_ui::message(board, i18n_text("XIAOKE"), i18n_text("Starting Base..."),
                             "", "", "", false, true);
        for (const char *reason : {"Storage unavailable", "Core update paused"}) {
            if (scene(reason))
                base_ui::message(board, i18n_text("RECOVERY"), i18n_text(reason), "xiaoke.click",
                                 i18n_text("Restart to retry / USB recovery"), i18n_text("Keep the staging image"));
        }
    }
};

int main(int argc, char **argv) {
    list_scenes = argc >= 2 && std::string(argv[1]) == "--list-scenes";
    if (list_scenes && argc == 2) {
        width = 480;
        height = 320;
    } else {
        if (argc < 4 || argc > 9) return 2;
        const int dimensions = list_scenes ? 2 : 1;
        width = std::atoi(argv[dimensions]);
        height = std::atoi(argv[dimensions + 1]);
        monochrome = argc >= 8 ? std::string(argv[7]) == "mono" : height <= 64;
        if (!list_scenes) output = argv[3];
        pointer = argc >= 5 && std::string(argv[4]) == "touch";
        round_display = argc >= 6 && std::string(argv[5]) == "round";
        safe_inset = argc >= 7 ? std::atoi(argv[6]) : 0;
        if (width < 32 || height < 32 || width > 2048 || height > 2048) return 2;
        if (!list_scenes) std::filesystem::create_directories(output);
    }
    i18n_set_lang(argc >= 9 ? argv[8] : "en");
    auto &board = Board::GetInstance();
#ifdef XIAOKE_PREVIEW_ELEMENTS
    if (!list_scenes && std::getenv("XIAOKE_PREVIEW_GLYPHS")) {
        glyph_report = fopen((output + "/glyph-audit.tsv").c_str(), "w");
        if (!glyph_report) std::abort();
    }
    if (!list_scenes && std::getenv("XIAOKE_PREVIEW_FRAMES")) {
        frame_report = fopen((output + "/frame-audit.tsv").c_str(), "w");
        if (!frame_report) std::abort();
    }
    if (!list_scenes && pointer && std::getenv("XIAOKE_PREVIEW_TOUCH_TARGETS") &&
        !std::getenv("XIAOKE_PREVIEW_NO_PSRAM")) {
        touch_report = fopen((output + "/touch-targets.tsv").c_str(), "w");
        if (!touch_report) std::abort();
    }
#endif
    if (!list_scenes) board.DisplayInit();
    PreviewScenes::render(board);
#ifdef XIAOKE_PREVIEW_ELEMENTS
    if (glyph_report && fclose(glyph_report) != 0) std::abort();
    if (frame_report && fclose(frame_report) != 0) std::abort();
    if (touch_report && fclose(touch_report) != 0) std::abort();
#endif
}

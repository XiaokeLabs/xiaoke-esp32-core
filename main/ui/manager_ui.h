#pragma once
#include "AppManager.hpp"
#include "InstallTask.hpp"
#include "board.h"
#include "columns.hpp"
#include "manifest_parser.h"
#include "pointer_gestures.hpp"
#include "primary_click.hpp"
#include "terminal_policy.hpp"
#include "voice/client.hpp"
#include "voice/hold.hpp"
#include <atomic>
#include <memory>

namespace base_ui {
struct Layout;
}

class ManagerUI {
public:
  explicit ManagerUI(AppManager *manager) : manager_(manager) {}
  void run();

private:
#ifdef HOST_TEST
  friend struct PreviewScenes;
#endif
#ifdef CONFIG_XIAOKE_LAB_DIAGNOSTICS
  void lab_poll();
  bool lab_begin_transfer_frame(int header_end, int footer_start);
  void lab_finish_transfer_frame();
  std::atomic<int> lab_clock_sync_{0};
#endif
  enum class Screen {
    Store,
    Installed,
    Info,
    App,
    Remove,
    Replace,
    Registration,
    Transfer,
    Navigation
  };
  enum class Job {
    None,
    Network,
    Register,
    Watch,
    Catalog,
    Favorite,
    Install,
    LANInstall,
    Cancel,
    Remove
  };
  enum class Action {
    None,
    App,
    Back,
    Open,
    Install,
    Remove,
    Keep,
    ConfirmRemove,
    ConfirmReplace,
    Cancel,
    Retry,
    Clean,
    Navigation,
    Transfer
  };
  void redraw();
  bool update_core_notice();
  const char *view_switch_label() const;
  const char *list_notice(const base_ui::Layout &layout) const;
  int first_action() const;
  int system_field_count() const;
  void poll_buttons();
  void voice_tick();
  bool voice_pointer(bool valid, const BoardPointer &sample);
  void voice_edge(voice_input::Edge);
  void refresh_list();
  void select_column(terminal::Column column);
  void publish_context();
  void leave_results();
  void open_navigation();
  void invalidate_cloud();
  void favorite_committed(const char *id, bool add);
  void fetch_page(unsigned page, bool display);
  struct CachedPage {
    struct Entry {
      char id[64], name[64], version[32], description[128], sha[65];
      bool favorited = false;
    } apps[MANIFEST_MAX_APPS]{};
#if XIAOKE_CARD_ARTWORK
    CardIcon card_icons[MANIFEST_MAX_APPS]{};
#endif
    uint32_t page = 0, total = 0;
    uint64_t epoch = 0;
    int count = 0;
    bool more = false;
    void save(const ManifestIndex &source);
    void load(ManifestIndex &target) const;
  };
  CachedPage adjacent_[2];
  terminal::Column column_ = terminal::Column::Installed;
  uint32_t view_generation_ = 1, request_generation_ = 0;
  terminal::Column request_column_ = terminal::Column::Installed;
  unsigned desired_page_ = 1;
  uint64_t request_epoch_ = 0, seen_results_changed_ = 0,
           external_revision_ = 0;
  char request_filter_[1536]{};
  bool request_result_ = false, favorites_changed_ = false,
       conversation_was_on_ = false;
  bool catalog_needed_ = false, total_known_ = false, catalog_loading_ = false,
       catalog_refreshing_ = false;
  int navigation_scroll_ = 0;
  int64_t background_draw_at_ = 0;
  int result_origin_selected_ = 0, app_origin_selected_ = 0,
      navigation_selected_ = 0;
  bool request_display_ = true;

  void refresh_installed();
  void pair_account();
  void show_registration();
  void show_wifi_setup();
  void enter_transfer();
  struct Focus {
    Action action = Action::None;
    char app[64]{};
  };
  Focus current_focus() const;
  void restore_flow(Screen screen, int selection, const Focus *focus = nullptr);
  void system_text(int index, char *title, size_t title_size,
                   char *subtitle, size_t subtitle_size) const;
  void install(const ManifestApp &app, bool replace = false, bool background = false);
  void cancel_install();
  void request_network();
  void request_board_wifi_setup();
  void choose();
  void back();
  void navigate(Screen screen);
  void move(int direction);
  void switch_page(int direction);
  bool single_key() const;
  bool local_only() const;
  bool root_view() const;
  enum class Tap { Outside, None, Item, Back, Column, Voice, Favorite };
  struct TapTarget {
    Tap tap;
    int item = -1;
  };
  TapTarget pointer_target(int x, int y) const;
  void handle_pointer(const base_ui::PointerEvent &event);
  int item_count() const;
  Action action(int item) const;
  void item_text(int index, char *title, size_t title_size, char *subtitle,
                 size_t subtitle_size, bool *localized_title = nullptr) const;
  bool market_ready() const;
  bool submit(Job job, const ManifestApp *app = nullptr, unsigned page = 0,
              bool display = true, const InstallTask *task = nullptr);
  void background_tick();
  static void worker(void *context);
  void work();
  void progress(const char *stage, unsigned percent);
  bool stop_voice();
  void open_app(const char *id);
  uint32_t free_bytes() const;
  int candidates() const;
#if XIAOKE_CARD_ARTWORK
  const CardIcon *list_icon(int item) const;
#endif
  unsigned catalog_page_size() const;
  unsigned voice_page_size() const;
  AppManager *manager_;
  ManifestIndex index_{};
  AppRegistry installed_{};
  char installed_summaries_[XIAOKE_MAX_INSTALLED_APPS][128]{};
#if XIAOKE_CARD_ARTWORK
  CardIcon installed_icons_[XIAOKE_MAX_INSTALLED_APPS]{};
  CardIcon detail_icon_{};
#endif
  ManifestApp detail_{}, pending_{};
  InstallTask install_task_{}, request_install_task_{};
  InstalledAppRecord remove_{};
  VoiceSnapshot voice_{};
  voice_input::Hold voice_touch_, voice_button_;
  bool reading_ = false;
  int reading_offset_ = 0;
  bool pending_valid_ = false, cleanup_ = false, voice_view_ = false;
  bool install_running_ = false, needs_space_ = false, reply_cancelled_ = false,
       completed_valid_ = false, reply_committed_ = false;
  enum class CoreNotice { Power, Progress, Apps, Pairing, Inactive };
  int64_t core_notice_since_ = -1;
  CoreNotice core_notice_ = CoreNotice::Inactive;
  unsigned request_page_ = 1;
  bool voice_held_ = false, voice_dirty_ = false, voice_touch_contact_ = false;
  bool network_was_up_ = false, auto_checked_ = false, resume_install_ = false;
  int64_t voice_draw_at_ = 0, last_input_ = 0, retry_watch_at_ = 0, retry_modem_at_ = 0;
  Screen screen_ = Screen::Installed, origin_ = Screen::Installed;
  Screen registration_origin_ = Screen::Installed, transfer_origin_ = Screen::Installed;
  int registration_selection_ = 0, transfer_selection_ = 0, removal_selection_ = 0;
  Focus registration_focus_, transfer_focus_;
  bool pair_checking_ = false;
  bool registration_shown_ = false, wifi_setup_pending_ = false;
  uint32_t reply_pair_valid_ms_ = 0;
  int64_t pair_expiry_ = 0;
  char expired_pair_code_[7] = {};
  uint32_t input_target_ = 0;
  uint32_t selected_target() const;
  terminal::Access access_ = terminal::Access::Offline;
  uint64_t cloud_user_ = 0, cloud_device_ = 0;
  int selected_ = 0, scroll_ = 0;
  unsigned page_ = 1;
  bool previous_page_ = false;
  bool network_after_job_ = false, ptt_pending_ = false;
  bool install_binding_changed_ = false;
  Screen navigation_origin_ = Screen::Installed;
  base_ui::PrimaryClick primary_click_;
#ifdef XIAOKE_WIFI_RUNTIME_AUX_TRIPLE
  base_ui::PrimaryClick auxiliary_wifi_click_;
#endif
  base_ui::DirectionPress up_press_, down_press_, back_press_;
  base_ui::DirectionRepeat up_repeat_, down_repeat_;
  base_ui::PointerGestures pointer_;
  bool physical_focus_ = false;
  bool wifi_primary_source_ = false;
  char status_[160] = {}, pair_code_[7] = {}, open_after_job_[64] = {};
  // One worker serializes TLS/AT transport, partition writes and registry
  // writes. UI owns all rendering and input; result publication is protected by
  // mutex.
  SemaphoreHandle_t worker_mutex_ = nullptr;
  TaskHandle_t worker_task_ = nullptr;
  Job queued_ = Job::None, active_ = Job::None, finished_ = Job::None;
  std::atomic<bool> interrupt_watch_{false}, cancel_install_{false};
  bool cancel_pending_ = false;
  ManifestApp request_{};
  std::unique_ptr<ManifestIndex> reply_index_;
  ManifestApp reply_app_{};
  int reply_auth_ = -1;
  bool reply_ok_ = false, watch_enabled_ = false, watch_bound_ = false;
  char reply_code_[7] = {}, reply_error_[160] = {}, progress_[128] = {};
  bool progress_dirty_ = false;
  int pending_percent_ = -1, displayed_percent_ = -1;
};

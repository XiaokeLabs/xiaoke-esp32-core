#include "manager_ui.h"
#include "HubClock.hpp"
#include "button_names.hpp"
#include "QueryValue.hpp"
#include "ReleaseVersion.hpp"
#include "cJSON.h"
#include "config.h"
#include "esp_app_desc.h"
#include "esp_flash.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "http_client.h"
#if defined(ESP_PLATFORM) || defined(XIAOKE_PREVIEW_DEVICE_FIXTURES)
#include "lan_install.h"
#endif
#include "i18n_strings.h"
#include "list_renderer.hpp"
#include "market_auth.h"
#include "wifi_manager.h"
#include "screen_profile.hpp"
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>

namespace {
// Text buffers are measured in bytes. Keep a complete UTF-8 prefix when a
// translated label, server message or formatted status reaches its capacity.
void format_display(char *output, size_t capacity, const char *format, ...)
    __attribute__((format(printf, 3, 4)));
void format_display(char *output, size_t capacity, const char *format, ...) {
  if (!output || !capacity)
    return;
  va_list arguments;
  va_start(arguments, format);
  std::vsnprintf(output, capacity, format, arguments);
  va_end(arguments);
  text_metrics::trim_invalid_tail(output);
}
} // namespace

void ManagerUI::CachedPage::save(const ManifestIndex &s) {
  page = s.page;
  epoch = s.epoch;
  total = s.total;
  count = s.count;
  more = s.has_more;
  for (int i = 0; i < count; ++i) {
#if XIAOKE_CARD_ARTWORK
    card_icons[i] = s.card_icons[i];
#endif
    auto &d = apps[i];
    const auto &a = s.apps[i];
    d.favorited = a.favorited;
    snprintf(d.id, sizeof(d.id), "%s", a.id);
    snprintf(d.name, sizeof(d.name), "%s", a.name);
    snprintf(d.version, sizeof(d.version), "%s", a.version);
    snprintf(d.description, sizeof(d.description), "%s", a.description);
    snprintf(d.sha, sizeof(d.sha), "%s", a.sha256);
  }
}
void ManagerUI::CachedPage::load(ManifestIndex &s) const {
  // Adjacent pages keep only display/identity fields; installation always
  // resolves the exact release again. No signed download URLs survive in this
  // cache.
  s.count = count;
  s.page = page;
  s.epoch = epoch;
  s.total = total;
  s.has_more = more;
  for (int i = 0; i < count; ++i) {
#if XIAOKE_CARD_ARTWORK
    s.card_icons[i] = card_icons[i];
#endif
    auto &a = s.apps[i];
    a = ManifestApp{};
    const auto &d = apps[i];
    a.favorited = d.favorited;
    snprintf(a.id, sizeof(a.id), "%s", d.id);
    snprintf(a.name, sizeof(a.name), "%s", d.name);
    snprintf(a.version, sizeof(a.version), "%s", d.version);
    snprintf(a.description, sizeof(a.description), "%s", d.description);
    snprintf(a.sha256, sizeof(a.sha256), "%s", d.sha);
    snprintf(a.board, sizeof(a.board), "%s", Board::GetInstance().name());
  }
}
void ManagerUI::publish_context() {
  const char *focus = "";
  if (screen_ == Screen::App || reading_)
    focus = detail_.id;
  else if (screen_ == Screen::Store && selected_ >= 0 &&
           selected_ < candidates())
    focus = voice_view_ ? voice_.entries[selected_].id
                        : index_.apps[selected_].id;
  else if (screen_ == Screen::Installed && selected_ >= 0 &&
           selected_ < int(installed_.count))
    focus = installed_.apps[selected_].id;
  const char *name = "", *version = "", *sha = "";
  if (screen_ == Screen::App || reading_) {
    name = detail_.name;
    version = detail_.version;
    sha = detail_.sha256;
  } else if (focus[0]) {
    if (voice_view_) {
      for (int i = 0; i < voice_.count; i++)
        if (!strcmp(focus, voice_.entries[i].id)) {
          name = voice_.entries[i].name;
          version = voice_.entries[i].version;
          sha = voice_.entries[i].sha;
          break;
        }
    } else if (screen_ == Screen::Installed) {
      for (uint32_t i = 0; i < installed_.count; i++)
        if (!strcmp(focus, installed_.apps[i].id)) {
          name = installed_.apps[i].name;
          version = installed_.apps[i].version;
          break;
        }
    } else
      for (int i = 0; i < index_.count; i++)
        if (!strcmp(focus, index_.apps[i].id)) {
          name = index_.apps[i].name;
          version = index_.apps[i].version;
          sha = index_.apps[i].sha256;
          break;
        }
  }
  VoiceClient::Instance().View(
      terminal::column_id(column_), view_generation_, focus,
      voice_view_ && voice_.filter[0] ? voice_.filter : nullptr,
      voice_view_ ? voice_.page : 0, voice_view_ ? voice_.epoch : 0,
      voice_view_ ? voice_.external_revision : 0,
      voice_view_ ? voice_.entries : nullptr, voice_view_ ? voice_.count : 0,
      name, version, sha);
}
void ManagerUI::open_navigation() {
  if (local_only() || !root_view()) return;
  navigation_origin_ = screen_;
  navigation_selected_ = selected_;
  navigation_scroll_ = scroll_;
  navigate(Screen::Navigation);
  selected_ = int(column_);
}
void ManagerUI::leave_results() {
  if (!voice_view_)
    return;
  network_after_job_ = false;
  voice_view_ = false;
  ++view_generation_;
  screen_ = column_ == terminal::Column::Installed ? Screen::Installed
            : column_ == terminal::Column::System  ? Screen::Info
                                                   : Screen::Store;
  selected_ = result_origin_selected_;
  scroll_ = 0;
  publish_context();
}
void ManagerUI::select_column(terminal::Column c) {
  if (local_only() && c != terminal::Column::Installed)
    return;
  network_after_job_ = false;
  column_ = c;
  ++view_generation_;
  voice_view_ = false;
  cleanup_ = false;
  page_ = desired_page_ = 1;
  catalog_refreshing_ = false;
  for (auto &cached : adjacent_) {
    cached.page = 0;
    cached.count = 0;
  }
  index_.count = 0;
  index_.total = 0;
  index_.has_more = false;
  index_.epoch = 0;
  total_known_ = false;
  if (c == terminal::Column::Installed) {
    refresh_installed();
    navigate(Screen::Installed);
    status_[0] = 0;
    if (market_ready() && !local_only()) {
      catalog_needed_ = true;
      refresh_list();
    }
  } else if (c == terminal::Column::System) {
    navigate(Screen::Info);
    status_[0] = 0;
  } else {
    navigate(Screen::Store);
    catalog_needed_ = true;
    if (market_ready())
      refresh_list();
    else {
      status_[0] = 0;
      if (Board::GetInstance().NetworkConnected() && !registration_shown_ &&
          access_ != terminal::Access::Unavailable)
        show_registration();
    }
  }
  publish_context();
}
void ManagerUI::invalidate_cloud() {
  ++view_generation_;
  cloud_user_ = cloud_device_ = 0;
  voice_view_ = false;
  voice_.Reset();
  index_ = ManifestIndex{};
  total_known_ = false;
  catalog_needed_ = false;
  catalog_refreshing_ = false;
  detail_.favorited = false;
  for (auto &cached : adjacent_)
    cached = CachedPage{};
  VoiceClient::Instance().Close();
  if (screen_ == Screen::App && !app_registry_find(installed_, detail_.id)) {
    reading_ = false;
    restore_flow(Screen::Installed, 0);
  }
  publish_context();
}
void ManagerUI::favorite_committed(const char *id, bool add) {
  if (!strcmp(detail_.id, id))
    detail_.favorited = add;
  for (int i = 0; i < index_.count; i++)
    if (!strcmp(index_.apps[i].id, id))
      index_.apps[i].favorited = add;
  for (int i = 0; i < voice_.count; i++)
    if (!strcmp(voice_.entries[i].id, id))
      voice_.entries[i].favorited = add;
  for (auto &cached : adjacent_) {
    cached.page = 0;
    cached.count = 0;
  }
  favorites_changed_ = true;
}
void ManagerUI::fetch_page(unsigned target, bool display) {
  if (voice_view_ && voice_.installed_mode) {
    auto *filter = cJSON_Parse(voice_.filter);
    const char *text =
        filter ? cJSON_GetStringValue(
                     cJSON_GetObjectItemCaseSensitive(filter, "query"))
               : nullptr;
    std::string query = text ? text : "";
    if (filter)
      cJSON_Delete(filter);
    std::transform(query.begin(), query.end(), query.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    refresh_installed();
    voice_.count = 0;
    voice_.total = 0;
    const int page_size = static_cast<int>(voice_page_size());
    const int start = (target - 1) * page_size;
    for (uint32_t i = 0; i < installed_.count; i++) {
      const auto &a = installed_.apps[i];
      std::string name = std::string(a.name) + " " + installed_summaries_[i];
      std::transform(name.begin(), name.end(), name.begin(),
                     [](unsigned char c) { return std::tolower(c); });
      if (name.find(query) == std::string::npos)
        continue;
      const int ordinal = voice_.total++;
      if (ordinal < start || voice_.count >= page_size)
        continue;
      auto &v = voice_.entries[voice_.count++];
      v = VoiceEntry{};
      snprintf(v.id, sizeof(v.id), "%s", a.id);
      snprintf(v.name, sizeof(v.name), "%s", a.name);
      snprintf(v.version, sizeof(v.version), "%s", a.version);
      snprintf(v.summary, sizeof(v.summary), "%s", installed_summaries_[i]);
    }
    voice_.page = target;
    voice_.has_more = voice_.total > int(target * page_size);
    voice_.external_revision = ++external_revision_;
    selected_ =
        previous_page_ ? std::max(0, voice_.count - 1) : 0;
    previous_page_ = false;
    scroll_ = 0;
    return;
  }
  if (!market_ready())
    return;
  for (auto &cached : adjacent_)
    if (display && !voice_view_ && screen_ == Screen::Store &&
        cached.page == target) {
      CachedPage old;
      old.save(index_);
      cached.load(index_);
      cached = old;
      page_ = desired_page_ = target;
      selected_ =
          previous_page_ ? std::max(0, index_.count - 1) : 0;
      scroll_ = 0;
      previous_page_ = false;
      total_known_ = true;
      status_[0] = 0;
      return;
    }
  desired_page_ = display ? target : desired_page_;
  if (Board::GetInstance().NeedsHttpTransport() &&
      VoiceClient::Instance().Conversing()) {
    if (voice_view_) {
      VoiceClient::Instance().Browse(target);
      return;
    }
    catalog_needed_ = true;
    format_display(status_, sizeof(status_), "%s",
             i18n_text("Ask by voice; lists load after conversation"));
    return;
  }
  if (submit(Job::Catalog, nullptr, target, display)) {
    catalog_needed_ = false;
    if (display && screen_ == Screen::Store)
      format_display(status_, sizeof(status_), "%s", i18n_text("Loading apps"));
  } else if (display)
    catalog_needed_ = true;
}
bool ManagerUI::market_ready() const {
  return terminal::market(access_, Board::GetInstance().NetworkConnected());
}
bool ManagerUI::single_key() const {
  return base_ui::single_primary_key(Board::GetInstance());
}
bool ManagerUI::local_only() const {
  return !base_ui::has_column_picker(Board::GetInstance());
}
bool ManagerUI::root_view() const {
  return !reading_ && !cleanup_ && !voice_view_ &&
         (screen_ == Screen::Installed || screen_ == Screen::Store || screen_ == Screen::Info);
}
int ManagerUI::candidates() const {
  return voice_view_ ? voice_.count : index_.count;
}
unsigned ManagerUI::catalog_page_size() const {
  // The catalog response must contain at least one complete viewport.  Keep
  // the established eight-item minimum for compact boards, while allowing a
  // tall panel to receive enough entries to fill its first page.  The parser
  // bound is the final guard for boards with unusually large displays.
  const auto &board = Board::GetInstance();
  const int visible = base_ui::catalog_layout(base_ui::layout(board), board, false, nullptr, true).capacity();
  return std::min<unsigned>(MANIFEST_MAX_APPS,
                            std::max<unsigned>(8, std::max(1, visible)));
}
unsigned ManagerUI::voice_page_size() const {
  // Search results use the same response capacity as the regular catalog;
  // otherwise the ordinal shown for a later result page would drift from the
  // server's page boundaries.
  return catalog_page_size();
}
void ManagerUI::navigate(Screen screen) {
  if (local_only() && ((screen == Screen::Store && !voice_view_) ||
                       screen == Screen::Info || screen == Screen::Navigation))
    screen = Screen::Installed;
  if (screen != screen_) {
    if (screen_ == Screen::Registration)
      VoiceClient::Instance().AnnounceRegistrationCode(nullptr);
    network_after_job_ = false;
    open_after_job_[0] = 0;
  }
  primary_click_.Cancel();
  reading_ = false;
  screen_ = screen;
  scroll_ = 0;
  selected_ = screen == Screen::App ? 2 : 0;
  base_ui::reset_text_pages();
}

ManagerUI::Focus ManagerUI::current_focus() const {
  Focus focus;
  focus.action = action(selected_);
  if (focus.action == Action::App) {
    const auto *id = screen_ == Screen::Installed ? installed_.apps[selected_].id
                     : voice_view_ ? voice_.entries[selected_].id : index_.apps[selected_].id;
    snprintf(focus.app, sizeof(focus.app), "%s", id);
  }
  return focus;
}

void ManagerUI::restore_flow(Screen screen, int selection, const Focus *focus) {
  navigate(screen);
  selected_ = std::clamp(selection, 0, item_count() - 1);
  if (focus && focus->action != Action::None) {
    for (int i = 0; i < item_count(); ++i) {
      if (action(i) != focus->action) continue;
      if (focus->action == Action::App) {
        const auto *id = screen_ == Screen::Installed ? installed_.apps[i].id
                         : voice_view_ ? voice_.entries[i].id : index_.apps[i].id;
        if (strcmp(focus->app, id)) continue;
      }
      selected_ = i;
      break;
    }
  }
  status_[0] = 0;
}

void ManagerUI::show_registration() {
  registration_shown_ = true;
  registration_origin_ = screen_;
  registration_selection_ = selected_;
  registration_focus_ = current_focus();
  navigate(Screen::Registration);
  if (pair_code_[0])
    VoiceClient::Instance().AnnounceRegistrationCode(pair_code_);
  status_[0] = 0;
}

void ManagerUI::show_wifi_setup() {
  wifi_setup_pending_ = false;
  primary_click_.DiscardPress();
  pointer_.Cancel();
  (void)wifi_manager_show_setup();
  primary_click_.DiscardPress();
  base_ui::reset_text_pages();
  redraw();
}

void ManagerUI::enter_transfer() {
  if (screen_ != Screen::Transfer) {
    transfer_origin_ = screen_;
    transfer_selection_ = selected_;
    transfer_focus_ = current_focus();
    navigate(Screen::Transfer);
    selected_ = first_action();
  }
}
void ManagerUI::refresh_installed() {
  memset(installed_summaries_, 0, sizeof(installed_summaries_));
  if (!app_registry_load(&installed_)) {
    installed_ = AppRegistry{};
    format_display(status_, sizeof(status_), "%s", i18n_text("Storage unavailable"));
  }
  for (uint32_t i = 0; i < installed_.count; i++) {
    app_registry_summary(installed_.apps[i], installed_summaries_[i],
                         sizeof(installed_summaries_[i]));
#if XIAOKE_CARD_ARTWORK
    app_registry_icon(installed_.apps[i], installed_icons_[i]);
#endif
  }
}
#if XIAOKE_CARD_ARTWORK
const CardIcon *ManagerUI::list_icon(int item) const {
  if (screen_ == Screen::Installed) return &installed_icons_[item];
  if (!voice_view_) return &index_.card_icons[item];
  const auto &entry = voice_.entries[item];
  if (entry.card_icon.state != CardIcon::Unspecified) return &entry.card_icon;
  const auto *local = app_registry_find(installed_, entry.id);
  return local ? &installed_icons_[local - installed_.apps] : nullptr;
}
#endif
bool ManagerUI::stop_voice() {
  voice_button_.Reset();
  voice_touch_.Reset();
  voice_held_ = false;
  voice_touch_contact_ = false;
  return VoiceClient::Instance().CloseAndWait();
}
bool ManagerUI::submit(Job job, const ManifestApp *app, unsigned page,
                       bool display, const InstallTask *task) {
  if (!worker_mutex_)
    return false;
  xSemaphoreTake(worker_mutex_, portMAX_DELAY);
  const bool idle = (active_ == Job::None || active_ == Job::Watch) &&
                    finished_ == Job::None;
  // These background jobs do not consume request_. A confirmed local
  // removal can wait for their completion without overwriting another action.
  const auto allows_removal = [](Job background) {
    return background == Job::Network || background == Job::Register ||
           background == Job::Watch || background == Job::Catalog;
  };
  const bool after_background = (job == Job::Remove || job == Job::Cancel) &&
      ((finished_ == Job::None && allows_removal(active_)) ||
       (active_ == Job::None && allows_removal(finished_)));
  const bool accepted = queued_ == Job::None && (idle || after_background);
  if (accepted) {
    if (app)
      request_ = *app;
    if (task)
      request_install_task_ = *task;
    if (job == Job::Cancel)
      manager_->set_install_phase(InstallPhase::Cancelling);
    queued_ = job;
    if (job == Job::Catalog)
      catalog_loading_ = true;
    if (job == Job::Catalog) {
      request_page_ = page ? page : desired_page_;
      request_generation_ = view_generation_;
      request_column_ = column_;
      request_result_ = voice_view_ && voice_.filter[0];
      request_epoch_ = request_result_ ? voice_.epoch : index_.epoch;
      snprintf(request_filter_, sizeof(request_filter_), "%s",
               request_result_ ? voice_.filter : "");
      if (!request_result_ && column_ == terminal::Column::Installed) {
        auto *query = cJSON_CreateObject();
        auto *ids = query ? cJSON_AddArrayToObject(query, "ids") : nullptr;
        if (ids) {
          for (uint32_t i = 0; i < installed_.count; i++)
            cJSON_AddItemToArray(ids,
                                 cJSON_CreateString(installed_.apps[i].id));
          if (!installed_.count)
            cJSON_AddItemToArray(ids, cJSON_CreateString("installed-none"));
        }
        char *raw = query ? cJSON_PrintUnformatted(query) : nullptr;
        snprintf(request_filter_, sizeof(request_filter_), "%s",
                 raw && strlen(raw) < sizeof(request_filter_)
                     ? raw
                     : "{\"ids\":[\"installed-none\"]}");
        if (raw)
          cJSON_free(raw);
        if (query)
          cJSON_Delete(query);
      }
      request_display_ = display;
    }
    interrupt_watch_ = true;
    if (job == Job::Install) {
      cancel_install_ = false;
      pending_percent_ = -1;
      progress_dirty_ = false;
    } else if (job == Job::Cancel) {
      cancel_pending_ = true;
    }
    watch_enabled_ = false;
  }
  xSemaphoreGive(worker_mutex_);
  if (!accepted)
    format_display(status_, sizeof(status_), "%s", i18n_text("Please wait"));
  return accepted;
}
void ManagerUI::pair_account() {
  if (!Board::GetInstance().NetworkConnected())
    return;
  if (pair_checking_)
    return;
  if (!stop_voice())
    return;
  if (submit(Job::Register)) {
    pair_checking_ = true;
    if (access_ != terminal::Access::Unregistered)
      access_ = terminal::Access::Checking;
  }
}
void ManagerUI::refresh_list() {
  if (!market_ready())
    return;
  fetch_page(desired_page_, true);
}
void ManagerUI::install(const ManifestApp &app, bool replace, bool background) {
  if (!market_ready()) {
    pair_account();
    return;
  }
  if (Board::GetInstance().NeedsHttpTransport() && !stop_voice())
    return;
  if (pending_valid_ &&
      (strcmp(pending_.id, app.id) || strcmp(pending_.version, app.version) ||
       strcmp(pending_.sha256, app.sha256))) {
    enter_transfer();
    format_display(status_, sizeof(status_), "%s",
             i18n_text("Finish or cancel the current installation"));
    return;
  }
  if (install_running_) {
    enter_transfer();
    return;
  }
  uint64_t user = 0, device = 0;
  if (!market_auth_binding(user, device) ||
      (pending_valid_ && (install_task_.phase == InstallPhase::Cancelling ||
                         !install_task_.belongs_to(user, device)))) {
    install_binding_changed_ = pending_valid_;
    if (pending_valid_ && !background) enter_transfer();
    format_display(status_, sizeof(status_), "%s",
                   i18n_text("Registration changed. Cancel installation"));
    return;
  }
  const bool prior_replace = pending_valid_ && install_task_.replace;
  if (!replace && !prior_replace && pending_valid_ && install_task_.phase == InstallPhase::Replace) {
    detail_ = app;
    navigate(Screen::Replace);
    return;
  }
  const InstallTask task{user, device, InstallPhase::Waiting, replace || prior_replace};
  if (submit(Job::Install, &app, 0, true, &task)) {
    pending_ = app;
    pending_valid_ = true;
    completed_valid_ = false;
    install_running_ = true;
    displayed_percent_ = -1;
    needs_space_ = false;
    resume_install_ = false;
    install_task_ = task;
    install_binding_changed_ = false;
    if (!background) enter_transfer();
    format_display(status_, sizeof(status_), "%s",
             i18n_text("Downloading / verifying"));
  }
}

void ManagerUI::cancel_install() {
  xSemaphoreTake(worker_mutex_, portMAX_DELAY);
  const bool downloading = active_ == Job::Install || queued_ == Job::Install;
  if (downloading) {
    cancel_install_ = true;
    manager_->set_install_phase(InstallPhase::Cancelling);
    cancel_pending_ = true;
  }
  xSemaphoreGive(worker_mutex_);
  resume_install_ = false;
  if (!downloading && pending_valid_ && stop_voice() && submit(Job::Cancel)) {
    install_task_.phase = InstallPhase::Cancelling;
  }
}

void ManagerUI::request_network() {
  if (!worker_mutex_ || !stop_voice())
    return;
  xSemaphoreTake(worker_mutex_, portMAX_DELAY);
  interrupt_watch_ = true;
  watch_enabled_ = false;
  xSemaphoreGive(worker_mutex_);
  network_after_job_ = true;
  redraw();
}
void ManagerUI::request_board_wifi_setup() {
  if (wifi_manager_request_startup_setup() ||
      access_ == terminal::Access::Checking || screen_ == Screen::Registration)
    return;
  request_network();
}
void ManagerUI::progress(const char *stage, unsigned percent) {
  xSemaphoreTake(worker_mutex_, portMAX_DELAY);
  const char *label = strcmp(stage, "Install app") == 0 ? "Writing app" : stage;
  format_display(progress_, sizeof(progress_), "%s %u%%", i18n_text(label), percent);
  pending_percent_ = static_cast<int>(std::min(percent, 100u));
  progress_dirty_ = true;
  xSemaphoreGive(worker_mutex_);
}
void ManagerUI::worker(void *context) {
  static_cast<ManagerUI *>(context)->work();
}
void ManagerUI::work() {
  for (;;) {
    xSemaphoreTake(worker_mutex_, portMAX_DELAY);
    Job job = Job::None;
    if (finished_ == Job::None) {
      job = queued_;
      queued_ = Job::None;
      if (job == Job::None && watch_enabled_) {
        job = Job::Watch;
        interrupt_watch_ = false;
      }
    }
    active_ = job;
    xSemaphoreGive(worker_mutex_);
    if (job == Job::None) {
      vTaskDelay(pdMS_TO_TICKS(30));
      continue;
    }
    bool ok = false, cancelled = false, committed = false;
    int registration = -1;
    uint32_t pair_valid_ms = 0;
    char code[7] = {};
    const char *error = "Market unavailable";
    if (job == Job::Network) {
      ok = Board::GetInstance().StartNetwork();
    } else if (job == Job::Register) {
      auto &board = Board::GetInstance();
      if (board.NetworkConnected()) {
        [[maybe_unused]] const bool synchronized = std::time(nullptr) >= hub_clock::kFirstValidUtc ||
                                                  board.SynchronizeClock();
#ifdef CONFIG_XIAOKE_LAB_DIAGNOSTICS
        lab_clock_sync_ = synchronized ? 1 : -1;
#endif
      }
      registration = market_auth_pair(code, pair_valid_ms);
      ok = registration >= 0;
    } else if (job == Job::Watch) {
      registration = market_auth_wait(code, watch_bound_, interrupt_watch_, &pair_valid_ms);
      ok = registration >= 0;
    } else if (job == Job::Catalog) {
      reply_index_.reset(new (std::nothrow) ManifestIndex{});
      char url[MANIFEST_URL_LEN];
      const int n = snprintf(
          url, sizeof(url),
          "%s?board_type=%s&page=%u&page_size=%u&column=%s&language=%s&epoch=%llu",
          market_index_url(),
          query_value::encode(Board::GetInstance().name()).c_str(),
          request_page_,
          catalog_page_size(),
          terminal::column_id(request_column_ == terminal::Column::Installed
                                  ? terminal::Column::Latest
                                  : request_column_),
          i18n_current_lang(),
          static_cast<unsigned long long>(request_page_ > 1 ? request_epoch_
                                                            : 0));
      ok = reply_index_ &&
           (request_result_
            ? http_search_manifest(request_filter_, request_page_,
                                   request_epoch_, reply_index_.get(),
                                   catalog_page_size())
            : request_column_ == terminal::Column::Installed
                ? http_search_manifest(request_filter_, request_page_,
                                       request_epoch_, reply_index_.get(),
                                       catalog_page_size())
                : (n > 0 && size_t(n) < sizeof(url) &&
                   http_fetch_manifest(url, reply_index_.get())));
      if (ok && request_column_ == terminal::Column::Installed &&
          !request_result_) {
        AppRegistry local;
        if (app_registry_load(&local))
          for (int i = 0; i < reply_index_->count; i++) {
            const auto &app = reply_index_->apps[i];
            const auto *installed = app_registry_find(local, app.id);
            if (installed && !strcmp(installed->version, app.version)) {
              (void)app_registry_save_summary(*installed, app.description);
#if XIAOKE_CARD_ARTWORK
              app_registry_save_icon(*installed, reply_index_->card_icons[i]);
#endif
            }
          }
      }
    } else if (job == Job::Favorite) {
      registration = market_auth_favorite(request_.id, request_.favorited);
      ok = registration == 1;
#ifdef ESP_PLATFORM
    } else if (job == Job::LANInstall) {
      ok = lan_install::run(manager_, reply_app_);
      error = "App unavailable. Check installation";
#endif
    } else if (job == Job::Install) {
      // Revalidate the selected release and current ACL immediately before any
      // write.
      reply_app_ = request_;
      uint64_t user = 0, device = 0;
      xSemaphoreTake(worker_mutex_, portMAX_DELAY);
      auto task = request_install_task_;
      if (cancel_install_) task.phase = InstallPhase::Cancelling;
      const bool matches = market_auth_binding(user, device) && task.belongs_to(user, device);
      const bool saved = matches && manager_->queue_install(request_, task);
      xSemaphoreGive(worker_mutex_);
#if XIAOKE_CARD_ARTWORK
      CardIcon icon;
      ok = saved && !cancel_install_ && http_refresh_artifact(&reply_app_, &icon, &task);
#else
      ok = saved && !cancel_install_ && http_refresh_artifact(&reply_app_, nullptr, &task);
#endif
      if (ok) {
        xSemaphoreTake(worker_mutex_, portMAX_DELAY);
        if (cancel_install_) task.phase = InstallPhase::Cancelling;
        ok = manager_->queue_install(reply_app_, task);
        xSemaphoreGive(worker_mutex_);
        if (ok) {
          ok = http_install_artifact(
              reply_app_, manager_,
              [](const char *stage, unsigned percent, void *ctx) {
                static_cast<ManagerUI *>(ctx)->progress(stage, percent);
              },
              this, &cancel_install_, task.replace, &task);
          error = http_install_error();
#if XIAOKE_CARD_ARTWORK
          if (ok && icon.state != CardIcon::Unspecified) {
            AppRegistry local;
            if (app_registry_load(&local)) {
              const auto *installed = app_registry_find(local, reply_app_.id);
              if (installed && !strcmp(installed->version, reply_app_.version))
                app_registry_save_icon(*installed, icon);
            }
          }
#endif
        } else {
          error = "Cannot save download request";
        }
      } else
        error = matches && !saved ? "Cannot save download request" : "App or permission changed / search again";
      if (!ok && cancel_install_) {
        cancelled = true;
        manager_->abort_write();
        ok = http_cancel_install(manager_, &committed);
        cancelled = !committed;
        error = ok ? (committed ? "Installed" : "Installation cancelled")
                   : "Cannot cancel. Retry later";
      } else if (!ok && !strcmp(error, kInstallReplaceRequired))
        manager_->set_install_phase(InstallPhase::Replace);
      else if (!ok && (strstr(error, "space") || strstr(error, "slots") ||
                       strstr(error, "Resource conflict")))
        manager_->set_install_phase(InstallPhase::Space);
    } else if (job == Job::Cancel) {
      ok = http_cancel_install(manager_, &committed);
      error = "Cannot cancel. Retry later";
    } else if (job == Job::Remove) {
      ok = http_uninstall_artifact(request_.id, manager_);
      error = "Cannot remove app";
    }
    xSemaphoreTake(worker_mutex_, portMAX_DELAY);
    active_ = Job::None;
    if (job != Job::Watch || registration != 2) {
      reply_ok_ = ok;
      reply_cancelled_ = cancelled;
      reply_committed_ = committed;
      reply_auth_ = registration;
      reply_pair_valid_ms_ = pair_valid_ms;
      snprintf(reply_code_, sizeof(reply_code_), "%s", code);
      format_display(reply_error_, sizeof(reply_error_), "%s", i18n_text(error));
      finished_ = job;
      if (job == Job::Watch)
        watch_enabled_ = false;
    }
    xSemaphoreGive(worker_mutex_);
  }
}

uint32_t ManagerUI::free_bytes() const {
  uint32_t flash = 0;
  if (esp_flash_get_size(nullptr, &flash) != ESP_OK)
    return 0;
  const auto *factory = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
  if (!factory || factory->address + factory->size > flash)
    return 0;
  uint64_t used = factory->address + factory->size;
  auto iterator = esp_partition_find(ESP_PARTITION_TYPE_ANY,
                                     ESP_PARTITION_SUBTYPE_ANY, nullptr);
  while (iterator) {
    const auto *part = esp_partition_get(iterator);
    if (part->address >= factory->address + factory->size)
      used += part->size;
    iterator = esp_partition_next(iterator);
  }
  return used < flash ? flash - used : 0;
}
void ManagerUI::open_app(const char *id) {
  const auto *app = app_registry_find(installed_, id);
  if (!app)
    return;
  if (!stop_voice())
    return;
  xSemaphoreTake(worker_mutex_, portMAX_DELAY);
  const bool idle = active_ != Job::Install && active_ != Job::LANInstall &&
                    active_ != Job::Remove && active_ != Job::Cancel &&
                    queued_ != Job::Install && queued_ != Job::LANInstall &&
                    queued_ != Job::Remove && queued_ != Job::Cancel;
  const bool watching = active_ == Job::Watch && queued_ == Job::None;
  if (idle)
    watch_enabled_ = false;
  if (watching) {
    watch_enabled_ = false;
    interrupt_watch_ = true;
    snprintf(open_after_job_, sizeof(open_after_job_), "%s", id);
  }
  xSemaphoreGive(worker_mutex_);
  if (idle && !watching) {
    if (!manager_->switch_to_app(app->label, true))
      format_display(status_, sizeof(status_), "%s", i18n_text("Cannot start app"));
  } else if (!watching)
    format_display(status_, sizeof(status_), "%s", i18n_text("Please wait"));
}
void ManagerUI::background_tick() {
  auto &board = Board::GetInstance();
  if (wifi_manager_finish_setup())
    wifi_setup_pending_ = false;
  const bool connected = board.NetworkConnected();
  if (pair_code_[0] && pair_expiry_ && esp_timer_get_time() >= pair_expiry_) {
    pair_code_[0] = 0;
    VoiceClient::Instance().AnnounceRegistrationCode(nullptr);
    if (connected && access_ != terminal::Access::Registered)
      pair_account();
    if (screen_ == Screen::Registration || screen_ == Screen::Info || local_only())
      redraw();
  }
  if (!connected && network_was_up_) {
    access_ = terminal::Access::Offline;
    retry_modem_at_ = esp_timer_get_time() + 5000000;
    registration_shown_ = false;
    pair_code_[0] = 0;
    expired_pair_code_[0] = 0;
    pair_expiry_ = 0;
    index_ = ManifestIndex{};
    voice_view_ = false;
    interrupt_watch_ = true;
    {
      xSemaphoreTake(worker_mutex_, portMAX_DELAY);
      watch_enabled_ = false;
      xSemaphoreGive(worker_mutex_);
    }
    VoiceClient::Instance().Close();
    ++view_generation_;
    if (screen_ == Screen::Store) {
      column_ = terminal::Column::Installed;
      for (auto &cached : adjacent_) {
        cached.page = 0;
        cached.count = 0;
      }
      navigate(Screen::Installed);
      status_[0] = 0;
    } else if (screen_ == Screen::Registration) {
      restore_flow(registration_origin_, registration_selection_, &registration_focus_);
    }
    redraw();
  }
  xSemaphoreTake(worker_mutex_, portMAX_DELAY);
  Job done = finished_;
  finished_ = Job::None;
  const bool ok = reply_ok_;
  const int auth = reply_auth_;
  const uint32_t pair_valid_ms = reply_pair_valid_ms_;
  char reply_code[sizeof(reply_code_)];
  memcpy(reply_code, reply_code_, sizeof(reply_code));
  const bool idle = active_ == Job::None && queued_ == Job::None;
  const bool changed_progress =
      progress_dirty_ &&
      (board.AllowsTextAnimation() ||
       esp_timer_get_time() - background_draw_at_ >= 2000000);
  if (changed_progress) {
    background_draw_at_ = esp_timer_get_time();
    format_display(status_, sizeof(status_), "%s", progress_);
    displayed_percent_ = pending_percent_;
    progress_dirty_ = false;
    voice_dirty_ = true;
  }
  xSemaphoreGive(worker_mutex_);
  if (changed_progress)
    redraw();
  if (done == Job::Network) {
    // StartNetwork may have opened the phone portal without a Wi-Fi connection.
    if (!connected) {
      access_ = terminal::Access::Offline;
      retry_modem_at_ = esp_timer_get_time() + 5000000;
    }
    wifi_setup_pending_ = wifi_manager_portal_active();
  } else if (done == Job::Register || done == Job::Watch) {
    if (done == Job::Register) pair_checking_ = false;
    uint64_t user = 0, device = 0;
    if (!connected) {
      access_ = terminal::Access::Offline;
    } else if (auth == 1 && market_auth_binding(user, device)) {
      const bool changed = cloud_user_ && (cloud_user_ != user || cloud_device_ != device);
      const bool newly = changed || access_ != terminal::Access::Registered;
      if (changed) invalidate_cloud();
      cloud_user_ = user;
      cloud_device_ = device;
      access_ = terminal::Access::Registered;
      registration_shown_ = false;
      pair_code_[0] = 0;
      expired_pair_code_[0] = 0;
      pair_expiry_ = 0;
      if (screen_ == Screen::Registration)
        restore_flow(registration_origin_, registration_selection_, &registration_focus_);
      if (newly && connected) {
        if (column_ != terminal::Column::System) {
          desired_page_ = 1;
          catalog_needed_ = !local_only();
          refresh_list();
        }
      }
    } else if (auth == 0 || auth == -2) {
      const bool changed = access_ != terminal::Access::Unregistered;
      access_ = terminal::Access::Unregistered;
      if (changed || auth == -2) invalidate_cloud();
      if (auth == -2) {
        registration_shown_ = false;
        pair_code_[0] = 0;
        expired_pair_code_[0] = 0;
        pair_expiry_ = 0;
      } else if (reply_code[0] && strcmp(expired_pair_code_, reply_code)) {
        snprintf(pair_code_, sizeof(pair_code_), "%s", reply_code);
        snprintf(expired_pair_code_, sizeof(expired_pair_code_), "%s", reply_code);
        pair_expiry_ = pair_valid_ms ?
            esp_timer_get_time() + int64_t(pair_valid_ms) * 1000 : 0;
        if (screen_ == Screen::Registration)
          VoiceClient::Instance().AnnounceRegistrationCode(pair_code_);
      }
      if (screen_ == Screen::Registration)
        status_[0] = 0;
    } else {
      access_ =
          connected ? terminal::Access::Unavailable : terminal::Access::Offline;
      if (screen_ == Screen::Registration)
        format_display(status_, sizeof(status_), "%s",
                       i18n_text(connected ? "Market unavailable" : "Offline"));
      retry_watch_at_ = esp_timer_get_time() + 5000000;
    }
  } else if (done == Job::Catalog) {
    catalog_loading_ = false;
    if (request_generation_ != view_generation_) {
      catalog_needed_ = screen_ == Screen::Store;
    } else if (ok && connected && access_ == terminal::Access::Registered) {
      if (request_result_ && screen_ != Screen::Store) {
        status_[0] = 0;
      } else if (request_result_) {
        voice_.count = reply_index_->count;
        voice_.page = reply_index_->page;
        voice_.total = reply_index_->total;
        voice_.has_more = reply_index_->has_more;
        voice_.epoch = reply_index_->epoch;
        voice_.external_revision = ++external_revision_;
        voice_.revision++;
        for (int i = 0; i < voice_.count; i++) {
          const auto &a = reply_index_->apps[i];
          auto &v = voice_.entries[i];
          snprintf(v.id, sizeof(v.id), "%s", a.id);
          snprintf(v.name, sizeof(v.name), "%s", a.name);
          snprintf(v.summary, sizeof(v.summary), "%s", a.description);
          snprintf(v.version, sizeof(v.version), "%s", a.version);
          snprintf(v.sha, sizeof(v.sha), "%s", a.sha256);
          v.favorited = a.favorited;
#if XIAOKE_CARD_ARTWORK
          v.card_icon = reply_index_->card_icons[i];
#endif
        }
        selected_ = previous_page_ ? std::max(0, voice_.count - 1) : 0;
        previous_page_ = false;
        scroll_ = 0;
        status_[0] = 0;
      } else if (column_ == terminal::Column::Installed) {
        refresh_installed();
        // Home stays local. The first authenticated fetch supplies only
        // automatic Core update metadata; it never replaces installed
        // applications.
        if (request_page_ == 1) {
          index_ = *reply_index_;
          adjacent_[0].save(*reply_index_);
        } else
          adjacent_[1].save(*reply_index_);
        index_.base = reply_index_->base;
        index_.has_base = reply_index_->has_base;
        if (reply_index_->has_more && request_page_ < 2) {
          desired_page_ = request_page_ + 1;
          catalog_needed_ = true;
        }

        if (screen_ == Screen::Installed && !cleanup_)
          status_[0] = 0;
      } else if (request_display_ && screen_ == Screen::Store) {
        if (catalog_refreshing_ && !reply_index_->count && request_page_ > 1) {
          const unsigned size = std::max(1u, catalog_page_size());
          const unsigned last = reply_index_->total ? 1 + (reply_index_->total - 1) / size : 1;
          desired_page_ = last < request_page_ ? last : 1;
          catalog_needed_ = true;
        } else {
          const int last = std::max(0, reply_index_->count - 1);
          int focus = previous_page_ ? last : 0;
          if (catalog_refreshing_) {
            focus = std::clamp(selected_, 0, last);
            if (selected_ >= 0 && selected_ < index_.count)
              for (int i = 0; i < reply_index_->count; ++i)
                if (!strcmp(index_.apps[selected_].id, reply_index_->apps[i].id)) {
                  focus = i;
                  break;
                }
          } else if (index_.count) {
            adjacent_[page_ < request_page_ ? 0 : 1].save(index_);
          }
          index_ = *reply_index_;
          page_ = desired_page_ = request_page_;
          total_known_ = true;
          selected_ = focus;
          scroll_ = 0;
          previous_page_ = false;
          catalog_refreshing_ = false;
          status_[0] = 0;
        }
      } else if (catalog_refreshing_) {
        catalog_needed_ = true;
      } else {
        adjacent_[request_page_ < page_ ? 0 : 1].save(*reply_index_);
      }
    } else if (http_manifest_catalog_changed()) {
      for (auto &cached : adjacent_) {
        cached.page = 0;
        cached.count = 0;
      }
      catalog_refreshing_ = !request_result_ && screen_ == Screen::Store;
      desired_page_ = catalog_refreshing_ ? page_ : 1;
      index_.epoch = 0;
      catalog_needed_ = true;
      format_display(status_, sizeof(status_), "%s",
               i18n_text("App changed / search again"));
    } else if (http_manifest_account_required()) {
      access_ = terminal::Access::Unregistered;
      invalidate_cloud();
      pair_account();
    } else
      format_display(status_, sizeof(status_), "%s", i18n_text("Market unavailable"));
    reply_index_.reset();
  } else if (done == Job::Favorite) {
    if (ok) {
      favorite_committed(request_.id, request_.favorited);
      format_display(
          status_, sizeof(status_), "%s",
          i18n_text(request_.favorited ? "Saved" : "Removed from favorites"));
    } else if (auth == -2) {
      access_ = terminal::Access::Unregistered;
      invalidate_cloud();
      pair_account();
    } else
      format_display(status_, sizeof(status_), "%s",
               i18n_text("Could not save favorites"));
  } else if (done == Job::Install || done == Job::LANInstall) {
    install_running_ = false;
    cancel_pending_ = false;
    refresh_installed();
    if (ok && reply_cancelled_) {
      pending_valid_ = false;
      if (screen_ == Screen::Transfer)
        select_column(terminal::Column::Installed);
      format_display(status_, sizeof(status_), "%s",
               i18n_text("Installation cancelled"));
    } else if (ok) {
      pending_valid_ = false;
      completed_valid_ = true;
      pending_ = reply_app_;
      format_display(status_, sizeof(status_), "%s", i18n_text("Installed"));
    } else {
      pending_valid_ = manager_->take_pending_install(&pending_, &install_task_);
      if (done == Job::LANInstall && pending_valid_)
        install_binding_changed_ = !strcmp(pending_.bin_url, kLANInstallSource);
      needs_space_ = pending_valid_ && install_task_.phase == InstallPhase::Space;
      format_display(status_, sizeof(status_), "%s", reply_error_);
    }
  } else if (done == Job::Cancel) {
    cancel_pending_ = false;
    refresh_installed();
    if (ok) {
      pending_valid_ = false;
      completed_valid_ = reply_committed_;
      if (completed_valid_)
        format_display(status_, sizeof(status_), "%s", i18n_text("Installed"));
      else if (screen_ == Screen::Transfer)
        select_column(terminal::Column::Installed);
    } else {
      install_task_.phase = InstallPhase::Cancelling;
      format_display(status_, sizeof(status_), "%s", reply_error_);
    }
  } else if (done == Job::Remove) {
    refresh_installed();
    if (screen_ == Screen::Remove) {
      if (cleanup_ && pending_valid_) {
        if (ok) {
          cleanup_ = false;
          navigate(Screen::Transfer);
          selected_ = first_action();
        } else {
          restore_flow(Screen::Installed, removal_selection_);
        }
      } else if (ok) {
        restore_flow(origin_, app_origin_selected_);
      }
    }
    format_display(status_, sizeof(status_), "%s", ok ? i18n_text("Removed") : reply_error_);
  }
  if ((done == Job::Install) && !ok && http_manifest_account_required()) {
    access_ = terminal::Access::Unregistered;
    invalidate_cloud();
    pair_account();
  }
  if (done != Job::None) {
    if (pending_valid_ && !install_running_) {
      uint64_t user = 0, device = 0;
      if (done == Job::Install || done == Job::Catalog || done == Job::Register ||
          done == Job::Watch || done == Job::Favorite) {
        if (market_ready())
          install_binding_changed_ = !market_auth_binding(user, device) ||
                                     !install_task_.belongs_to(user, device);
        else if (access_ == terminal::Access::Unregistered)
          install_binding_changed_ = true;
      }
    }
    selected_ = std::min(selected_, std::max(0, item_count() - 1));
    redraw();
  }
  // A link can recover while an install or another worker job is still active.
  // Offline remains pending until the worker accepts the registration check.
  if (connected && access_ == terminal::Access::Offline && idle)
    pair_account();
  network_was_up_ = connected;
  if (!idle || done != Job::None)
    return;
  const bool can_prompt = root_view() && !primary_click_.InProgress() &&
                          !pointer_.InProgress() && !open_after_job_[0];
  if (wifi_setup_pending_ && wifi_manager_portal_active() && can_prompt) {
    show_wifi_setup();
    return;
  }
  if (connected && access_ == terminal::Access::Unregistered &&
      !registration_shown_ && can_prompt && screen_ != Screen::Info) {
    show_registration();
    redraw();
  }
  if (network_after_job_) {
    network_after_job_ = false;
    if (stop_voice()) {
#ifdef ESP_PLATFORM
      lan_install::stop();
#endif
      const bool configured = board.ConfigureNetwork();
      primary_click_.DiscardPress();
      if (!configured)
        format_display(status_, sizeof(status_), "%s", i18n_text("Network setup closed"));
      if (configured && wifi_manager_portal_active())
        show_wifi_setup();
      redraw();
    }
    return;
  }
  if (ptt_pending_) {
    ptt_pending_ = false;
    voice_edge(voice_input::Edge::Begin);
    return;
  }
  if (open_after_job_[0]) {
    char id[64];
    snprintf(id, sizeof(id), "%s", open_after_job_);
    open_after_job_[0] = 0;
    open_app(id);
    return;
  }
  if (!connected && board.NeedsHttpTransport() && retry_modem_at_ &&
      esp_timer_get_time() >= retry_modem_at_ && submit(Job::Network)) {
    retry_modem_at_ = 0;
    return;
  }
  if (pending_valid_ && install_task_.phase == InstallPhase::Cancelling && resume_install_) {
    resume_install_ = false;
    if (submit(Job::Cancel) && screen_ == Screen::Transfer)
      redraw();
    return;
  }
  if (market_ready() && pending_valid_ && !install_running_ && resume_install_) {
    uint64_t user = 0, device = 0;
    install_binding_changed_ = !market_auth_binding(user, device) ||
                               !install_task_.belongs_to(user, device);
    resume_install_ = false;
    if (!install_binding_changed_)
      install(pending_, install_task_.replace, true);
    return;
  }
  // Automatic Core update uses a fresh authenticated index, never a manual
  // menu.
  if (market_ready() && !auto_checked_ && index_.has_base && !pending_valid_ &&
      !VoiceClient::Instance().Conversing() && !voice_held_ &&
      screen_ != Screen::App && screen_ != Screen::Remove && screen_ != Screen::Replace &&
      esp_timer_get_time() - last_input_ >= 30000000) {
    auto_checked_ = true;
    if (release_version::newer(index_.base.version,
                               esp_app_get_description()->version)) {
      install(index_.base);
      return;
    }
  }
  if (connected && esp_timer_get_time() >= retry_watch_at_ &&
      access_ == terminal::Access::Unavailable) {
    pair_account();
  } else if (connected && access_ == terminal::Access::Unregistered &&
             esp_timer_get_time() >= retry_watch_at_) {
    xSemaphoreTake(worker_mutex_, portMAX_DELAY);
    if (active_ == Job::None && queued_ == Job::None &&
        finished_ == Job::None) {
      watch_bound_ = false;
      // Avoid concurrent HTTP on AT-only modems while a voice transport is
      // leased.
      watch_enabled_ = !voice_view_ || !board.NeedsHttpTransport();
    }
    xSemaphoreGive(worker_mutex_);
  }
}

int ManagerUI::system_field_count() const {
#if defined(ESP_PLATFORM) || defined(XIAOKE_PREVIEW_DEVICE_FIXTURES)
  if (*lan_install::address()) return 5;
#endif
  return 4;
}

int ManagerUI::item_count() const {
  // Pointer boards already expose a fixed Back control.
  // Do not add a second list row that invokes the same back() transition.
  const bool touch_back = Board::GetInstance().HasPointer() && !single_key();
  switch (screen_) {
  case Screen::Store:
    return std::max(1, candidates());
  case Screen::Installed: {
    const int apps = std::max(1, int(installed_.count));
    if (cleanup_) return apps + !touch_back;
    return local_only() ? apps + system_field_count() + 1 +
                             int(pending_valid_ || completed_valid_) : apps;
  }
  case Screen::Navigation:
    return int(terminal::Column::Count) + (touch_back ? 0 : 1);
  case Screen::Info:
    return system_field_count() + !touch_back + int(pending_valid_ || completed_valid_);
  case Screen::Registration:
    return 1;
  case Screen::App: {
    const bool local = app_registry_find(installed_, detail_.id);
    return 2 + (touch_back ? 0 : 1) + (local ? 2 : 0) +
           (market_ready() && detail_.sha256[0] &&
                    (!local ||
                     release_version::newer(
                         detail_.version,
                         app_registry_find(installed_, detail_.id)->version))
                ? 1
                : 0);
  }
  case Screen::Remove:
  case Screen::Replace:
    return 2;
  case Screen::Transfer:
    if (completed_valid_)
      return touch_back ? 2 : 3;
    if (cancel_pending_)
      return touch_back ? 1 : 2;
    if (install_running_)
      return 3;
    if (install_binding_changed_ || install_task_.phase == InstallPhase::Cancelling)
      return touch_back ? 2 : 3;
    return (needs_space_ ? 5 : 4) - (touch_back ? 1 : 0);
  }
  return 1;
}
int ManagerUI::first_action() const {
  switch (screen_) {
  case Screen::App: return detail_.description[0] ? 1 : 2;
  case Screen::Info: return system_field_count();
  case Screen::Transfer:
    return !completed_valid_ && !cancel_pending_ && !install_running_ &&
           !install_binding_changed_ && install_task_.phase != InstallPhase::Cancelling &&
           !market_ready() ? 2 : 1;
  default: return 0;
  }
}
ManagerUI::Action ManagerUI::action(int item) const {
  if (screen_ == Screen::Navigation) {
    if (item < int(terminal::Column::Count))
      return Action::Navigation;
    return Action::Back;
  }
  if (screen_ == Screen::Store || screen_ == Screen::Installed) {
    if (item < 0)
      return Action::None;
    if (screen_ == Screen::Store)
      return item < candidates() ? Action::App : Action::None;
    if (item < int(installed_.count))
      return Action::App;
    int system = item - std::max(1, int(installed_.count));
    if (system < 0) return Action::None;
    if (cleanup_) return Action::Back;
    if (!local_only()) return Action::None;
    if (system < system_field_count()) return Action::None;
    system -= system_field_count();
    if ((pending_valid_ || completed_valid_) && system == 0) return Action::Transfer;
    return Action::Back;
  }
  if (screen_ == Screen::Info) {
    const int field_count = system_field_count();
    if (item < field_count) return Action::None;
    item -= field_count;
    return item == 0 && (pending_valid_ || completed_valid_) ? Action::Transfer : Action::Back;
  }
  if (screen_ == Screen::Registration)
    return item == 0 ? Action::Back : Action::None;
  if (screen_ == Screen::Remove)
    return item == 0 ? Action::Keep : Action::ConfirmRemove;
  if (screen_ == Screen::Replace)
    return item == 0 ? Action::Back : Action::ConfirmReplace;
  if (screen_ == Screen::Transfer) {
    if (completed_valid_)
      return item == 1 ? Action::Open : item == 2 ? Action::Back : Action::None;
    if (!item)
      return Action::None;
    if (cancel_pending_)
      return item == 1 ? Action::Back : Action::None;
    if (install_running_)
      return item == 1 ? Action::Cancel : Action::Back;
    if (install_binding_changed_ || install_task_.phase == InstallPhase::Cancelling)
      return item == 1 ? Action::Cancel : Action::Back;
    return item == 1                   ? (market_ready() ? Action::Retry : Action::None)
           : item == 2                 ? Action::Cancel
           : item == 3 && needs_space_ ? Action::Clean
                                       : Action::Back;
  }
  if (screen_ == Screen::App) {
    if (item < 2)
      return Action::None;
    int n = 2;
    const auto *local = app_registry_find(installed_, detail_.id);
    if (local) {
      if (item == n++)
        return Action::Open;
      if (item == n++)
        return Action::Remove;
    }
    if (market_ready() && detail_.sha256[0] &&
        (!local || release_version::newer(detail_.version, local->version))) {
      if (item == n++)
        return Action::Install;
    }
    return Action::Back;
  }
  return Action::None;
}
void ManagerUI::system_text(int field, char *title, size_t title_size,
                            char *subtitle, size_t subtitle_size) const {
#if defined(ESP_PLATFORM) || defined(XIAOKE_PREVIEW_DEVICE_FIXTURES)
  if (field == 4 || (field == 1 && *lan_install::address())) {
    format_display(title, title_size, "%s", field == 4 ? "PIN" : "IP");
    format_display(subtitle, subtitle_size, "%s", field == 4 ? lan_install::pin() : lan_install::address());
    return;
  }
#endif
  const char *label = field == 0 ? "Base version" : field == 1 ? "Network"
                      : field == 2 ? "Available space" : "Registration";
  format_display(title, title_size, "%s", i18n_text(label));
  if (field == 2) {
    format_display(subtitle, subtitle_size, "%.1f MiB", free_bytes() / 1048576.0);
    return;
  }
  const char *value = field == 0 ? esp_app_get_description()->version
                      : field == 1 ? i18n_text(Board::GetInstance().NetworkConnected() ? "Connected" : "Offline")
                      : Board::GetInstance().NetworkConnected() && pair_code_[0] ? pair_code_
                      : i18n_text(access_ == terminal::Access::Registered ? "Registered"
                        : access_ == terminal::Access::Unregistered ? "Unregistered"
                        : access_ == terminal::Access::Checking ? "Checking registration"
                        : access_ == terminal::Access::Offline ? "Offline" : "Market unavailable");
  format_display(subtitle, subtitle_size, "%s", value);
}

void ManagerUI::item_text(int item, char *title, size_t title_size,
                          char *subtitle, size_t subtitle_size,
                          bool *localized_title) const {
  title[0] = subtitle[0] = 0;
  if (localized_title)
    *localized_title = false;
  auto set = [&](const char *name, const char *hint = "", bool localized = true) {
    format_display(title, title_size, "%s", localized ? i18n_text(name) : name);
    format_display(subtitle, subtitle_size, "%s", hint);
    if (localized_title)
      *localized_title = localized;
  };
  const auto a = action(item);
  if (a == Action::Navigation) {
    set(terminal::column_title(terminal::Column(item)));
    return;
  }
  if (a == Action::Transfer) {
    set("Current installation", pending_.name);
  } else if (a == Action::App) {
    if (screen_ == Screen::Installed) {
      const auto &app = installed_.apps[item];
      format_display(title, title_size, "%s", app.name[0] ? app.name : app.id);
      format_display(subtitle, subtitle_size, "%s",
                     pending_valid_ && !strcmp(app.id, pending_.id) &&
                             !manager_->app_startable(app.label)
                         ? i18n_text("App unavailable. Check installation")
                         : installed_summaries_[item]);
    } else if (voice_view_) {
      const auto &app = voice_.entries[item];
      const unsigned rank = (voice_.page - 1) * voice_page_size() + item + 1;
      format_display(title, title_size, "%u. %s", rank, app.name);
      format_display(subtitle, subtitle_size, "%s", app.summary);
    } else {
      const auto &app = index_.apps[item];
      format_display(title, title_size, "%s", app.name);
      format_display(subtitle, subtitle_size, "%s", app.description);
    }
  } else if (a == Action::Back)
    set("Back");
  else if (a == Action::Open)
    set("Open");
  else if (a == Action::Remove)
    set("Remove");
  else if (a == Action::Install)
    set(app_registry_find(installed_, detail_.id) ? "Update app"
                                                  : "Install app");
  else if (a == Action::Keep)
    set("Keep app", remove_.name);
  else if (a == Action::ConfirmRemove)
    set("Confirm remove", remove_.name);
  else if (a == Action::ConfirmReplace)
    set("Update app", detail_.name);
  else if (a == Action::Retry)
    set(install_task_.phase == InstallPhase::Replace ? "Update app" : "Retry download",
        pending_.name);
  else if (a == Action::Cancel)
    set("Cancel installation", pending_.name);
  else if (a == Action::Clean)
    set("Free up space");
  else if (screen_ == Screen::App) {
    if (item == 0)
      set(detail_.name, detail_.version, false);
    else
      set("About this app",
          detail_.description[0] ? detail_.description : i18n_text("Installed"));
  } else if (screen_ == Screen::Transfer)
    set(pending_.name, status_, false);
  else if (screen_ == Screen::Installed && item >= std::max(1, int(installed_.count))) {
    system_text(item - std::max(1, int(installed_.count)), title, title_size, subtitle, subtitle_size);
  } else if (screen_ == Screen::Store || screen_ == Screen::Installed) {
    set(screen_ == Screen::Installed               ? (cleanup_ ? "No apps to remove" : "No installed apps")
        : voice_view_ || total_known_              ? "No matching apps"
        : !Board::GetInstance().NetworkConnected() ? "Market offline"
        : catalog_loading_ || catalog_needed_      ? "Loading apps"
                                                   : "Market unavailable");
  } else if (screen_ == Screen::Info)
    system_text(item, title, title_size, subtitle, subtitle_size);
  // A 32-pixel panel has two lines in total. Combine informational app /
  // status text, while preserving an action's exact translated label so the
  // renderer can choose its compact variant within the same selected row.
  if (base_ui::layout(Board::GetInstance()).height <= 40 && subtitle[0] &&
      a == Action::None && screen_ != Screen::Store) {
    const size_t used = strlen(title);
    if (used < title_size)
      format_display(title + used, title_size - used, ": %s", subtitle);
    subtitle[0] = 0;
    if (localized_title)
      *localized_title = false;
  }
  text_metrics::trim_invalid_tail(title);
  text_metrics::trim_invalid_tail(subtitle);
}
const char *ManagerUI::view_switch_label() const {
  if (!local_only() && root_view() &&
      Board::GetInstance().HasPointer())
    return i18n_text("MENU");
  return nullptr;
}
const char *ManagerUI::list_notice(const base_ui::Layout &layout) const {
  if (network_after_job_)
    return i18n_text("Waiting to open Wi-Fi setup. Back to cancel");
  if (screen_ == Screen::Installed && installed_.count && !Board::GetInstance().NetworkConnected())
    return i18n_text(layout.height <= 90 ? "Available offline" : "Offline: installed apps");
  if (status_[0] && ((screen_ == Screen::Installed && installed_.count) ||
                     (screen_ == Screen::Store && candidates())))
    return status_;
  return nullptr;
}
bool ManagerUI::update_core_notice() {
  auto &board = Board::GetInstance();
  if (screen_ != Screen::Transfer || !install_running_ || cancel_pending_ ||
      network_after_job_ || install_binding_changed_ ||
      board.DisplayWidth() > 128 || board.DisplayHeight() > 64 ||
      strcmp(pending_.id, "xiaoke-base") != 0) {
    const bool changed = core_notice_ != CoreNotice::Inactive;
    core_notice_since_ = -1;
    core_notice_ = CoreNotice::Inactive;
    return changed;
  }
  const int64_t now = esp_timer_get_time();
  if (core_notice_since_ < 0)
    core_notice_since_ = now;
  // Keep the controls visible while the copy uses the single available row.
  const auto next = board.AllowsTextAnimation()
      ? static_cast<CoreNotice>(((now - core_notice_since_) / 3000000) % static_cast<int>(CoreNotice::Inactive))
      : CoreNotice::Power;
  const bool changed = next != core_notice_;
  core_notice_ = next;
  return changed;
}

void ManagerUI::redraw() {
  update_core_notice();
  auto &board = Board::GetInstance();
  const bool can_speak = market_ready() && VoiceClient::Instance().Available();
  if (reading_) {
    base_ui::read_text(board, detail_.name, detail_.description, reading_offset_, can_speak);
    return;
  }
  auto layout = base_ui::layout(board);
  selected_ = std::clamp(selected_, 0, std::max(0, item_count() - 1));
  const bool info = screen_ == Screen::Info && base_ui::action_screen_info(layout);
  if (screen_ == Screen::App || screen_ == Screen::Remove || screen_ == Screen::Replace ||
      screen_ == Screen::Transfer || screen_ == Screen::Registration || info) {
    const bool app = screen_ == Screen::App, transfer = screen_ == Screen::Transfer;
    const bool reader_link = app && detail_.description[0] && base_ui::detail_reader_link(layout);
    const int first = reader_link ? 2 : first_action();
    const int count = std::max(0, item_count() - first);
    if (transfer)
      selected_ = std::max(first, selected_);
    base_ui::ActionLabel buttons[5];
    const bool replace = screen_ == Screen::Replace;
    const bool remove = screen_ == Screen::Remove || replace;
    const char *title = app ? detail_.name
        : replace ? i18n_text("Update app") : remove ? i18n_text("Remove")
        : transfer ? i18n_text(completed_valid_ ? "Installed"
                                 : cancel_pending_ && layout.height > 90 ? "Cancelling installation"
                                 : install_running_ || cancel_pending_ ? "Installing" : "Installation paused")
        : i18n_text(info ? "System information" : "Register device");
    char removal_label[112]{};
    if (remove && !replace)
      format_display(removal_label, sizeof(removal_label), "%s%s%s", remove_.name,
                     remove_.version[0] ? " · " : "", remove_.version);
    const char *first_line = app ? detail_.version : replace ? detail_.name : remove ? removal_label
                            : transfer ? pending_.name : info ? nullptr : pair_code_;
    const bool registering = screen_ == Screen::Registration;
    const bool checking = registering && pair_checking_ && !pair_code_[0];
    const char *action_status = network_after_job_ ? i18n_text("Waiting to open Wi-Fi setup. Back to cancel")
        : replace ? i18n_text(kInstallReplaceRequired)
        : transfer && cancel_pending_ ? (layout.height <= 90 ? i18n_text("Cancelling installation") : "")
        : transfer && install_binding_changed_ && !completed_valid_ &&
              strcmp(pending_.bin_url, kLANInstallSource)
            ? i18n_text("Registration changed. Cancel installation")
        : transfer && first == 2
            ? i18n_text(!board.NetworkConnected() ? "Offline" :
                        access_ == terminal::Access::Unregistered ? "Unregistered" :
                        access_ == terminal::Access::Checking ? "Checking registration" :
                                                               "Market unavailable")
        : registering && pair_checking_ ? i18n_text("Checking registration") : status_;
    const char *second = app ? detail_.description
        : !registering || !pair_code_[0] ? nullptr
        : i18n_text("Community > My devices > Add device");
    base_ui::InfoField information[5];
    if (info) {
      for (int i = 0; i < system_field_count(); ++i) {
        auto &field = information[i];
        item_text(i, field.label, sizeof(field.label), field.value, sizeof(field.value));
        // Build identifiers can be long. Fit the version in its own value
        // column without shrinking labels and actions across the screen.
        field.fit_value = i == 0;
#if defined(ESP_PLATFORM) || defined(XIAOKE_PREVIEW_DEVICE_FIXTURES)
        field.fit_value |= i == 1 && *lan_install::address();
#endif
      }
    }
    for (int i = 0; i < count; ++i) {
      char subtitle[128];
      item_text(first + i, buttons[i].text, sizeof(buttons[i].text), subtitle, sizeof(subtitle));
      using Style = base_ui::ActionStyle;
      const auto a = action(first + i);
      buttons[i].style = a == Action::ConfirmRemove || a == Action::ConfirmReplace ? Style::ConfirmRemove
          : a == Action::Remove ? Style::Destructive
          : a == Action::Cancel ? Style::Cancel
          : a == Action::Back ? Style::Back
          : a == Action::Open || a == Action::Install ||
            a == Action::Retry || a == Action::Keep ? Style::Primary : Style::Secondary;
    }
    const char *favorite = app && board.HasPointer() && market_ready() && layout.width >= 96
                           ? i18n_text(detail_.favorited ? "Unsave" : "Save") : nullptr;
    if (remove && board.HasPointer() && base_ui::touch_toolbar(layout)) {
      base_ui::render_remove_dialog(board, title, first_line, action_status, buttons,
                                    physical_focus_ ? selected_ : -1);
      return;
    }
#ifdef CONFIG_XIAOKE_LAB_DIAGNOSTICS
    const bool capture = transfer && lab_begin_transfer_frame(
        layout.y + layout.items.header, layout.y + layout.height - layout.items.footer);
#endif
    const char *notice = core_notice_ == CoreNotice::Power ? i18n_text("Keep power on")
                        : core_notice_ == CoreNotice::Apps ? i18n_text("Apps kept")
                        : core_notice_ == CoreNotice::Pairing ? i18n_text("Pairing kept") : nullptr;
    const bool compact_update = core_notice_ != CoreNotice::Inactive;
    char short_stage[96]{};
    const char *update_copy = notice ? notice : action_status;
    if (compact_update && !notice) {
      if (displayed_percent_ < 0) {
        update_copy = i18n_compact(i18n_text("Downloading / verifying"));
      } else {
        for (const char *key : {"Verify package", "Prepare storage", "Writing app"}) {
          const char *stage = i18n_text(key);
          const size_t length = strlen(stage);
          if (strncmp(action_status, stage, length) == 0 && action_status[length] == ' ') {
            format_display(short_stage, sizeof(short_stage), "%s %d%%", i18n_compact(stage), displayed_percent_);
            update_copy = short_stage;
            break;
          }
        }
      }
    }
    const bool copy_in_header = compact_update && layout.height <= 40;
    const char *render_title = copy_in_header ? update_copy
        : compact_update ? i18n_compact(i18n_text("Update Base")) : title;
    base_ui::render_actions(board, render_title,
                            compact_update ? nullptr : first_line, compact_update ? nullptr : second,
                            copy_in_header ? nullptr : update_copy, buttons, count,
                            board.HasPointer() && base_ui::touch_toolbar(layout) && !physical_focus_
                                ? -1 : selected_ - first,
                            can_speak, app, favorite,
                            transfer && install_running_ && !cancel_pending_ && !notice ? displayed_percent_ : -1,
                            info ? information : nullptr, info ? system_field_count() : 0,
                            transfer && (install_running_ || cancel_pending_) && !notice, view_switch_label(), checking,
#if XIAOKE_CARD_ARTWORK
                            app ? &detail_icon_ : nullptr,
#else
                            nullptr,
#endif
                            reader_link ? i18n_compact(i18n_text("About this app")) : nullptr,
                            reader_link && selected_ == 1 && (!board.HasPointer() || physical_focus_),
                            registering, root_view());
#ifdef CONFIG_XIAOKE_LAB_DIAGNOSTICS
    if (capture)
      lab_finish_transfer_frame();
#endif
    return;
  }
  const char *heading =
      screen_ == Screen::Navigation ? "Switch view"
      : screen_ == Screen::Store
          ? (voice_view_ ? "Search results" : terminal::column_title(column_))
      : screen_ == Screen::Installed ? (cleanup_ ? "Free up space" : "XIAOKE")
                                     : "System information";
  const bool store = screen_ == Screen::Store;
  const bool installed = screen_ == Screen::Installed;
  const int batch = store ? (voice_view_ ? voice_page_size() : catalog_page_size()) : 0;
  const int batch_number = store ? (voice_view_ ? voice_.page : page_) : 1;
  const int total_apps = store ? (voice_view_ ? voice_.total : total_known_ ? int(index_.total) : -1)
                               : installed ? int(installed_.count) : -1;
  const bool loading = store && !voice_view_ && market_ready() &&
      (catalog_loading_ || catalog_needed_) &&
      (!candidates() || !strcmp(status_, i18n_text("Loading apps")));
  const bool repeated_empty_status = store && !candidates() &&
      !strcmp(status_, i18n_text("Market unavailable"));
  const char *header_status = list_notice(layout);
  if (screen_ != Screen::Info)
    layout = base_ui::catalog_layout(layout, board, screen_ == Screen::Navigation,
                                    header_status, root_view(), can_speak);
  const bool list_has_return = single_key() && action(item_count() - 1) == Action::Back;
  const bool hide_header_back = (root_view() && screen_ != Screen::Info && !network_after_job_) ||
                                list_has_return;
  layout.return_rail &= action(item_count() - 1) == Action::Back;
  const int rows = layout.capacity();
  scroll_ = std::max(0, std::min(selected_, item_count() - 1 - layout.return_rail)) / rows * rows;
  const char *footer_status = repeated_empty_status || loading || screen_ == Screen::Navigation ||
                              header_status == status_ ? "" : status_;
  base_ui::render(
      board, i18n_text(heading), footer_status, selected_, item_count(), scroll_,
      [&](int i, base_ui::Row *row) {
        item_text(i, row->title, sizeof(row->title), row->subtitle,
                  sizeof(row->subtitle), &row->localized_title);
        row->selected = !board.HasPointer() || physical_focus_ ? i == selected_
            : screen_ == Screen::Navigation && i == int(column_);
        const auto row_action = action(i);
        row->interactive = row_action != Action::None;
#ifdef XIAOKE_PREVIEW_ELEMENTS
        switch (row_action) {
        case Action::Back: row->preview_role = "list-back"; break;
        case Action::Transfer: row->preview_role = "list-transfer"; break;
        default: break;
        }
#endif
        row->placeholder = i == 0 && ((installed && !installed_.count) || (store && !candidates()));
        if (row_action == Action::App) {
          const char *id = installed ? installed_.apps[i].id
                           : voice_view_ ? voice_.entries[i].id : index_.apps[i].id;
          row->app = true;
#if XIAOKE_CARD_ARTWORK
          row->art = list_icon(i);
#endif
          if (store && app_registry_find(installed_, id)) {
            const size_t used = strlen(row->subtitle);
            format_display(row->subtitle + used, sizeof(row->subtitle) - used, "%s%s",
                           used ? " · " : "", i18n_text("Installed"));
            text_metrics::trim_invalid_tail(row->subtitle);
          }
        }
      },
      can_speak, total_apps, board.HasPointer() ? hide_header_back : root_view(),
      action(selected_) == Action::App ? (batch_number - 1) * batch + selected_ + 1 : 0,
      true, view_switch_label(), loading, header_status, &layout, batch,
      store || installed ? (store ? candidates() : int(installed_.count)) : -1,
      VoiceClient::Instance().Conversing(), screen_ == Screen::Navigation);
  if (voice_view_ && screen_ == Screen::Store)
    VoiceClient::Instance().Displayed(voice_.revision);
}
void ManagerUI::choose() {
  if (!worker_mutex_)
    return;
  if (reading_) {
    if (single_key())
      reading_ = false;
    return;
  }
  if (screen_ == Screen::App && selected_ == 1 && detail_.description[0]) {
    reading_ = true;
    reading_offset_ = 0;
    return;
  }
  const auto a = action(selected_);
  const int app_index = selected_;
  if (a == Action::Navigation) {
    select_column(terminal::Column(selected_));
    return;
  }
  if (a == Action::Transfer) {
    enter_transfer();
    return;
  }
  if (a == Action::App) {
    if (cleanup_) {
      removal_selection_ = selected_;
      remove_ = installed_.apps[app_index];
      navigate(Screen::Remove);
      return;
    }
    if (screen_ == Screen::Installed && local_only()) {
      const auto &local = installed_.apps[app_index];
      if (pending_valid_ && !strcmp(local.id, pending_.id) &&
          !manager_->app_startable(local.label))
        enter_transfer();
      else
        open_app(local.id);
      return;
    }
    origin_ = screen_;
    app_origin_selected_ = selected_;
    if (pending_valid_) {
      const bool local = screen_ == Screen::Installed;
      const char *id = local ? installed_.apps[app_index].id
                           : voice_view_ ? voice_.entries[app_index].id
                                     : index_.apps[app_index].id;
      if (!strcmp(id, pending_.id) &&
          (!local || !manager_->app_startable(installed_.apps[app_index].label))) {
        enter_transfer();
        return;
      }
    }
#if XIAOKE_CARD_ARTWORK
    const auto *art = list_icon(app_index);
    detail_icon_ = art ? *art : CardIcon{};
#endif
    if (screen_ == Screen::Installed) {
      detail_ = ManifestApp{};
      const auto &local = installed_.apps[app_index];
      snprintf(detail_.id, sizeof(detail_.id), "%s", local.id);
      snprintf(detail_.name, sizeof(detail_.name), "%s", local.name);
      snprintf(detail_.version, sizeof(detail_.version), "%s", local.version);
      snprintf(detail_.description, sizeof(detail_.description), "%s",
               installed_summaries_[app_index]);
      // A matching current page can supply optional update metadata; never
      // fetch to open locally.
      for (int i = 0; i < index_.count; i++)
        if (!strcmp(index_.apps[i].id, local.id))
          detail_ = index_.apps[i];
      for (const auto &batch : adjacent_)
        for (int i = 0; i < batch.count; i++)
          if (!strcmp(batch.apps[i].id, local.id) &&
              release_version::newer(batch.apps[i].version, local.version)) {
            const auto &a = batch.apps[i];
            snprintf(detail_.version, sizeof(detail_.version), "%s", a.version);
            snprintf(detail_.sha256, sizeof(detail_.sha256), "%s", a.sha);
            snprintf(detail_.board, sizeof(detail_.board), "%s",
                     Board::GetInstance().name());
          }
      navigate(Screen::App);
    } else if (voice_view_) {
      const auto &v = voice_.entries[app_index];
      ManifestApp app{};
      snprintf(app.id, sizeof(app.id), "%s", v.id);
      snprintf(app.version, sizeof(app.version), "%s", v.version);
      snprintf(app.sha256, sizeof(app.sha256), "%s", v.sha);
      snprintf(app.board, sizeof(app.board), "%s", Board::GetInstance().name());
      if (voice_.installed_mode) {
        detail_ = app;
        snprintf(detail_.name, sizeof(detail_.name), "%s", v.name);
        navigate(Screen::App);
      } else {
        detail_ = app;
        snprintf(detail_.name, sizeof(detail_.name), "%s", v.name);
        snprintf(detail_.description, sizeof(detail_.description), "%s",
                 v.summary);
        detail_.favorited = v.favorited;
        text_metrics::trim_invalid_tail(detail_.description);
        navigate(Screen::App);
      }
    } else {
      detail_ = index_.apps[app_index];
      navigate(Screen::App);
    }
  } else if (a == Action::Open)
    open_app(screen_ == Screen::Transfer && completed_valid_ ? pending_.id
                                                             : detail_.id);
  else if (a == Action::Install)
    install(detail_);
  else if (a == Action::ConfirmReplace)
    install(detail_, true);
  else if (a == Action::Remove) {
    const auto *app = app_registry_find(installed_, detail_.id);
    if (app) {
      remove_ = *app;
      navigate(Screen::Remove);
    }
  } else if (a == Action::Keep)
    back();
  else if (a == Action::ConfirmRemove) {
    if (stop_voice()) {
      ManifestApp app{};
      snprintf(app.id, sizeof(app.id), "%s", remove_.id);
      submit(Job::Remove, &app);
    } else
      format_display(status_, sizeof(status_), "%s", i18n_text("Please wait"));
  } else if (a == Action::Back)
    back();
  else if (a == Action::Retry) {
    if (pending_valid_)
      install(pending_);
  } else if (a == Action::Cancel)
    cancel_install();
  else if (a == Action::Clean) {
    cleanup_ = true;
    refresh_installed();
    navigate(Screen::Installed);
  }
}
void ManagerUI::back() {
  open_after_job_[0] = 0;
  if (network_after_job_) {
    network_after_job_ = false;
    return;
  }
  if (reading_) {
    reading_ = false;
    return;
  }
  primary_click_.Cancel();
  if (screen_ == Screen::Navigation) {
    screen_ = navigation_origin_;
    selected_ = navigation_selected_;
    scroll_ = navigation_scroll_;
  } else if (screen_ == Screen::App) {
    screen_ = origin_;
    selected_ = app_origin_selected_;
    scroll_ = 0;
  } else if (screen_ == Screen::Registration)
    restore_flow(registration_origin_, registration_selection_, &registration_focus_);
  else if (screen_ == Screen::Replace)
    navigate(Screen::Transfer);
  else if (screen_ == Screen::Remove)
    restore_flow(cleanup_ ? Screen::Installed : Screen::App, cleanup_ ? removal_selection_ : 2);
  else if (screen_ == Screen::Installed && cleanup_) {
    cleanup_ = false;
    navigate(Screen::Transfer);
    selected_ = first_action();
  } else if (screen_ == Screen::Transfer)
    restore_flow(transfer_origin_, transfer_selection_, &transfer_focus_);
  else if (voice_view_)
    leave_results();
  else if (screen_ == Screen::Installed && local_only())
    status_[0] = 0;
  else
    select_column(terminal::Column::Installed);
  if (favorites_changed_ && screen_ == Screen::Store) {
    favorites_changed_ = false;
    desired_page_ = 1;
    fetch_page(1, true);
  }
  publish_context();
}
void ManagerUI::switch_page(int direction) {
  if (!root_view() || local_only())
    move(direction);
  else {
    open_navigation();
    redraw();
  }
}
void ManagerUI::move(int direction) {
  open_after_job_[0] = 0;
  primary_click_.Cancel();
  if (reading_) {
    const int limit =
        base_ui::reading_limit(Board::GetInstance(), detail_.description);
    if (single_key() && reading_offset_ >= limit && direction > 0) {
      reading_ = false;
      redraw();
      return;
    }
    reading_offset_ = std::clamp(
        reading_offset_ + direction, 0,
        base_ui::reading_limit(Board::GetInstance(), detail_.description));
    redraw();
    return;
  }
  if (screen_ == Screen::Store && market_ready()) {
    if (voice_view_) {
      if (direction > 0 && selected_ == voice_.count - 1 &&
          voice_.has_more) {
        fetch_page(voice_.page + 1, true);
        return;
      }
      if (direction < 0 && selected_ == 0 && voice_.page > 1) {
        previous_page_ = true;
        fetch_page(voice_.page - 1, true);
        return;
      }
    } else {
      if (direction > 0 && selected_ == index_.count - 1 &&
          index_.has_more) {
        previous_page_ = false;
        fetch_page(page_ + 1, true);
        redraw();
        return;
      }
      if (direction < 0 && selected_ == 0 && page_ > 1) {
        previous_page_ = true;
        fetch_page(page_ - 1, true);
        redraw();
        return;
      }
    }
  }
  const int total = item_count();
  const int first = std::min(screen_ == Screen::Info &&
                                !base_ui::action_screen_info(base_ui::layout(Board::GetInstance()))
                            ? 0 : first_action(), total - 1);
  const int count = total - first;
  selected_ = selected_ < first ? (direction > 0 ? first : total - 1)
                                : first + (selected_ - first + count + direction) % count;
  base_ui::reset_text_pages();
  redraw();
}

uint32_t ManagerUI::selected_target() const {
  uint32_t key = (unsigned(screen_) + 1) * 16777619u;
  const auto a = action(selected_);
  key = (key ^ unsigned(a)) * 16777619u;
  key = (key ^ unsigned(selected_)) * 16777619u;
  const char *id = "";
  if (a == Action::App) {
    if (screen_ == Screen::Installed)
      id = installed_.apps[selected_].id;
    else
      id = voice_view_ ? voice_.entries[selected_].id : index_.apps[selected_].id;
  } else if (screen_ == Screen::Transfer)
    id = pending_.id;
  else if (screen_ == Screen::App || screen_ == Screen::Replace)
    id = detail_.id;
  else if (screen_ == Screen::Remove)
    id = remove_.id;
  for (; *id; ++id)
    key = (key ^ uint8_t(*id)) * 16777619u;
  return key;
}
ManagerUI::TapTarget ManagerUI::pointer_target(int x, int y) const {
  const auto &board = Board::GetInstance();
  auto l = base_ui::layout(board);
  const bool action_screen = screen_ == Screen::App || screen_ == Screen::Remove ||
                             screen_ == Screen::Replace ||
                             screen_ == Screen::Transfer || screen_ == Screen::Registration ||
                             (screen_ == Screen::Info && base_ui::action_screen_info(l));
  const bool browse = !reading_ && !action_screen;
  const bool can_speak = market_ready() && VoiceClient::Instance().Available();
  if (browse && screen_ != Screen::Info)
    l = base_ui::catalog_layout(l, board, screen_ == Screen::Navigation,
                                list_notice(l), root_view(), can_speak);
  if (!base_ui::Box{l.x, l.y, l.width, l.height}.contains(x, y))
    return {Tap::Outside};
  if ((screen_ == Screen::Remove || screen_ == Screen::Replace) && base_ui::touch_toolbar(l)) {
    for (int i = 0; i < 2; ++i)
      if (base_ui::remove_action_box(l, i).contains(x, y))
        return {Tap::Item, i};
    return {Tap::None};
  }
  if (screen_ == Screen::App && !reading_ && market_ready() &&
      base_ui::action_favorite_box(l, l.width >= 96).contains(x, y))
    return {Tap::Favorite};
  if (y < l.y + l.items.header) {
    const bool has_return_action = action(item_count() - 1) == Action::Back;
    const bool hide_back = !reading_ && (action_screen ? has_return_action
        : (root_view() && screen_ != Screen::Info && !network_after_job_) ||
          (single_key() && has_return_action));
    if (!hide_back && base_ui::touch_back_box(l, true).contains(x, y))
      return {Tap::Back};
    if (const auto *label = view_switch_label();
        label && base_ui::touch_menu_box(l, label).contains(x, y))
      return {Tap::Column};
    return {Tap::None};
  }
  const int footer = l.y + l.height - l.items.footer;
  if (browse && can_speak && base_ui::touch_list_voice_box(l).contains(x, y))
    return {Tap::Voice};
  if (!reading_ && action_screen) {
    const bool reader_link = screen_ == Screen::App && detail_.description[0] &&
                             base_ui::detail_reader_link(l);
    const int first = reader_link ? 2 : first_action(), count = item_count() - first;
    const bool bottom_rail = l.round() || can_speak;
    if (reader_link && base_ui::detail_reader_box(l, count, detail_.version,
                   board.MonochromeDisplay(), bottom_rail,
                   i18n_compact(i18n_text("About this app"))).contains(x, y))
      return {Tap::Item, 1};
    for (int i = 0; i < count; ++i)
      if (base_ui::action_box(l, i, count, bottom_rail, screen_ == Screen::App).contains(x, y))
        return {Tap::Item, first + i};
  }
  if (browse && y < footer) {
    const int item = l.row_at(x, y, scroll_, item_count(), board.MonochromeDisplay(), true);
    if (item >= 0 && action(item) != Action::None)
      return {Tap::Item, item};
  }
  return {Tap::None};
}

void ManagerUI::handle_pointer(const base_ui::PointerEvent &event) {
  using base_ui::PointerAction;
  const auto a = event.action;
#ifdef XIAOKE_WIFI_RUNTIME_TOUCH_HOLD
  if (a == PointerAction::Settings) {
    request_board_wifi_setup();
    return;
  }
#endif
  if (a == PointerAction::Tap) {
#ifdef XIAOKE_WIFI_STARTUP_TOUCH
    if (event.duration_us < 500000 && wifi_manager_request_startup_setup())
      return;
#endif
    const auto target = pointer_target(event.x, event.y);
    if (target.tap == Tap::Outside)
      return;
    if (physical_focus_) {
      physical_focus_ = false;
      redraw();
    }
    switch (target.tap) {
    case Tap::Item:
      selected_ = target.item;
      choose();
      redraw();
      break;
    case Tap::Back:
      back();
      redraw();
      break;
    case Tap::Column:
      open_navigation();
      redraw();
      break;
    case Tap::Favorite: {
      if (VoiceClient::Instance().Conversing()) {
        publish_context();
        VoiceClient::Instance().Favorite(detail_.id, !detail_.favorited);
        return; // Only the committed Hub action changes the saved state.
      }
      ManifestApp change = detail_;
      change.favorited = !detail_.favorited;
      submit(Job::Favorite, &change);
      break;
    }
    case Tap::Voice:
      voice_edge(voice_input::Edge::Begin);
      voice_edge(voice_input::Edge::End);
      pointer_.Update({}, esp_timer_get_time());
      redraw();
      break;
    default:
      break;
    }
    return;
  }
  if (a != PointerAction::None)
    physical_focus_ = false;
  if (a == PointerAction::Previous || a == PointerAction::Next) {
    const auto &board = Board::GetInstance();
    auto l = base_ui::layout(board);
    const bool browse = screen_ == Screen::Store || screen_ == Screen::Installed ||
                        screen_ == Screen::Navigation ||
                        (screen_ == Screen::Info && !base_ui::action_screen_info(l));
    if (!reading_ && browse && screen_ != Screen::Info)
      l = base_ui::catalog_layout(l, board, screen_ == Screen::Navigation,
                                  list_notice(l), root_view(),
                                  market_ready() && VoiceClient::Instance().Available());
    const int direction = a == PointerAction::Next ? 1 : -1;
    if (reading_) {
      const int lines = std::max(1, (l.height - l.items.header - l.items.footer) / 14 - 1);
      reading_offset_ = std::clamp(reading_offset_ + direction * lines, 0,
                                  base_ui::reading_limit(board, detail_.description));
      redraw();
    } else if (browse) {
      const int total = item_count();
      const int edge = direction > 0 ? std::min(total - 1, scroll_ + l.capacity() - 1) : scroll_;
      if (edge + direction >= 0 && edge + direction < total) {
        selected_ = edge + direction;
        primary_click_.Cancel();
        open_after_job_[0] = 0;
        base_ui::reset_text_pages();
        redraw();
      } else if (screen_ == Screen::Store &&
                 (direction > 0 ? (voice_view_ ? voice_.has_more : index_.has_more)
                                : (voice_view_ ? voice_.page : page_) > 1)) {
        selected_ = edge;
        move(direction);
      }
    }
  } else if (a == PointerAction::Back) {
    back();
    redraw();
  }
  // A held touch outside the microphone is not a hidden settings shortcut.
}
void ManagerUI::voice_edge(voice_input::Edge edge) {
  if (edge == voice_input::Edge::Begin) {
    primary_click_.Cancel();
    if (VoiceClient::Instance().Conversing()) {
      VoiceClient::Instance().ToggleConversation();
      voice_held_ = false;
      format_display(status_, sizeof(status_), "%s", i18n_text("Conversation ended"));
      redraw();
      return;
    }
    if (!market_ready() || !VoiceClient::Instance().Available()) {
      const char *why = !Board::GetInstance().NetworkConnected() ? "Offline"
                       : access_ == terminal::Access::Checking ? "Checking registration"
                       : access_ == terminal::Access::Unregistered ? "Register to use voice"
                       : "Voice unavailable";
      format_display(status_, sizeof(status_), "%s",
                     i18n_text(why));
      return;
    }
    if (!worker_mutex_)
      return;
    xSemaphoreTake(worker_mutex_, portMAX_DELAY);
    const bool watching = active_ == Job::Watch;
    const bool idle =
        active_ == Job::None || watching ||
        (active_ == Job::Install && !Board::GetInstance().NeedsHttpTransport());
    if (idle) {
      interrupt_watch_ = true;
      if (Board::GetInstance().NeedsHttpTransport())
        watch_enabled_ = false;
    }
    xSemaphoreGive(worker_mutex_);
    if (watching && Board::GetInstance().NeedsHttpTransport()) {
      ptt_pending_ = true;
      return;
    }
    if (!idle) {
      format_display(status_, sizeof(status_), "%s", i18n_text("Please wait"));
      return;
    }
    xSemaphoreTake(worker_mutex_, portMAX_DELAY);
    const bool downloading = active_ == Job::Install || queued_ == Job::Install;
    xSemaphoreGive(worker_mutex_);
    VoiceClient::Instance().Context(
        free_bytes(), esp_app_get_description()->version,
        downloading        ? "installing"
        : pending_valid_   ? "failed"
        : completed_valid_ ? "installed"
                           : "idle",
        (pending_valid_ || completed_valid_) ? pending_.id : "",
        downloading ? progress_ : "");
    publish_context();
    if (!VoiceClient::Instance().ToggleConversation())
      return;
    voice_held_ = true;
    seen_results_changed_ = 0;
    voice_.changed = 0;
    publish_context();
    pointer_.Cancel();
  } else if (edge == voice_input::Edge::End ||
             edge == voice_input::Edge::Cancel) {
    // A long press toggles once. Releasing or moving the finger never closes
    // the newly started conversation or submits a manual ASR stop.
    voice_held_ = false;
  }
}
bool ManagerUI::voice_pointer(bool valid, const BoardPointer &sample) {
  if (!market_ready() || !VoiceClient::Instance().Available())
    return false;
  const auto &board = Board::GetInstance();
  const auto l = base_ui::layout(board);
  const bool browse = !reading_ &&
      (screen_ == Screen::Installed || screen_ == Screen::Store || screen_ == Screen::Navigation ||
       (screen_ == Screen::Info && !base_ui::action_screen_info(l)));
  if (browse)
    return false;
  if ((screen_ == Screen::Remove || screen_ == Screen::Replace) && base_ui::touch_toolbar(l))
    return false;
  if (!voice_touch_contact_ && base_ui::list_footer(l) && !reading_)
    return false;
  const auto voice_box = base_ui::touch_voice_box(l);
  const bool inside = voice_box.contains(sample.x, sample.y);
  if (valid && sample.down && inside)
    voice_touch_contact_ = true;
  if (!voice_touch_contact_)
    return false;
  const auto edge = voice_touch_.Update(valid, sample.down, inside, esp_timer_get_time());
  voice_edge(edge);
  pointer_.Cancel();
  if (!valid || !sample.down) {
    voice_touch_contact_ = false;
    voice_touch_.Reset();
  }
  return true;
}
void ManagerUI::voice_tick() {
  VoiceSnapshot next;
  VoiceClient::Instance().Snapshot(next);
  if (next.registration_required) {
    access_ = terminal::Access::Unregistered;
    invalidate_cloud();
    navigate(Screen::Installed);
    pair_account();
    redraw();
    return;
  }
  if (!VoiceClient::Instance().Conversing())
    return;
  if (VoiceClient::Instance().Conversing() && next.changed != voice_.changed) {
    xSemaphoreTake(worker_mutex_, portMAX_DELAY);
    const bool downloading = active_ == Job::Install || queued_ == Job::Install;
    xSemaphoreGive(worker_mutex_);
    VoiceClient::Instance().Context(
        free_bytes(), esp_app_get_description()->version,
        downloading        ? "installing"
        : pending_valid_   ? "failed"
        : completed_valid_ ? "installed"
                           : "idle",
        (pending_valid_ || completed_valid_) ? pending_.id : "",
        downloading ? progress_ : "");
  }
  if (next.changed != voice_.changed) {
    const bool new_results = next.results_changed != seen_results_changed_ &&
                             next.generation == view_generation_;
    if (!local_only() && new_results && next.revision > 0 && !next.restored &&
        screen_ != Screen::Transfer) {
      if (!voice_view_)
        result_origin_selected_ =
            screen_ == Screen::App ? app_origin_selected_ : selected_;
      scroll_ = 0;
      selected_ =
          previous_page_ ? std::max(0, next.count - 1) : 0;
      previous_page_ = false;
      voice_view_ = true;
      screen_ = Screen::Store;
    }
    if (new_results) {
      voice_ = next;
      seen_results_changed_ = next.results_changed;
    } else {
      voice_.changed = next.changed;
      format_display(voice_.text, sizeof(voice_.text), "%s", next.text);
      format_display(voice_.status, sizeof(voice_.status), "%s", next.status);
    }
    voice_dirty_ = true;
    format_display(status_, sizeof(status_), "%.159s",
             voice_.text[0] ? voice_.text : i18n_text(voice_.status));
    text_metrics::trim_invalid_tail(status_);
  }
  if (voice_dirty_ &&
      esp_timer_get_time() - voice_draw_at_ >=
          (Board::GetInstance().AllowsTextAnimation() ? 160000 : 1000000)) {
    redraw();
    voice_dirty_ = false;
    voice_draw_at_ = esp_timer_get_time();
  }
  VoiceAction a;
  if (!VoiceClient::Instance().TakeAction(a))
    return;
  if (!strcmp(a.kind, "cancel")) {
    if (!pending_valid_ || strcmp(a.id, pending_.id))
      return;
    cancel_install();
    return;
  }
  if (!strcmp(a.kind, "task")) {
    if (pending_valid_ || completed_valid_) {
      enter_transfer();
      redraw();
    }
    return;
  }
  if (!strcmp(a.kind, "retry")) {
    if (pending_valid_ && !strcmp(a.id, pending_.id))
      install(pending_);
    return;
  }
  if (!strcmp(a.kind, "network")) {
#ifdef XIAOKE_WIFI_VOICE_SETUP
    request_network();
#endif
    return;
  }
  if (!strcmp(a.kind, "back")) {
    back();
    redraw();
    return;
  }
  if (!strcmp(a.kind, "detail")) {
    if (local_only()) return;
    for (int i = 0; i < voice_.count; i++)
      if (!strcmp(voice_.entries[i].id, a.id)) {
        if (screen_ == Screen::App) {
          screen_ = Screen::Store;
        }
        selected_ = i;
        choose();
        redraw();
        return;
      }
    return;
  }
  if (!strcmp(a.kind, "navigate")) {
    if (local_only()) return;
    select_column(terminal::column_from(a.id));
    redraw();
    return;
  }
  if (!strcmp(a.kind, "favorite") || !strcmp(a.kind, "unfavorite")) {
    format_display(status_, sizeof(status_), "%s",
             i18n_text(!strcmp(a.kind, "favorite") ? "Saved"
                                                   : "Removed from favorites"));
    favorite_committed(a.id, !strcmp(a.kind, "favorite"));
    redraw();
    return;
  }
  if (!strcmp(a.kind, "open")) {
    open_app(a.id);
    return;
  }
  if (strcmp(a.kind, "install"))
    return;
  ManifestApp app{};
  snprintf(app.id, sizeof(app.id), "%s", a.id);
  snprintf(app.version, sizeof(app.version), "%s", a.version);
  snprintf(app.sha256, sizeof(app.sha256), "%s", a.sha);
  snprintf(app.board, sizeof(app.board), "%s", Board::GetInstance().name());
  for (int i = 0; i < voice_.count; i++)
    if (!strcmp(voice_.entries[i].id, a.id))
      snprintf(app.name, sizeof(app.name), "%s", voice_.entries[i].name);
  install(app);
}
void ManagerUI::poll_buttons() {
  auto &b = Board::GetInstance();
  if (b.TakeStartupWifiGesture())
    wifi_manager_request_startup_setup();
  const bool up_edge = b.ButtonPressed(BoardButton::Up),
             down_edge = b.ButtonPressed(BoardButton::Down);
  const bool up = b.ButtonRead(BoardButton::Up),
             down = b.ButtonRead(BoardButton::Down);
  const auto now = esp_timer_get_time();
#ifdef XIAOKE_WIFI_RUNTIME_AUX_TRIPLE
  if (auxiliary_wifi_click_.UpdateLevel(b.ButtonRead(BoardButton::Left), now, true, 0, true) ==
      base_ui::PrimaryAction::Triple)
    request_board_wifi_setup();
#endif
  const auto navigate_key = [&](base_ui::DirectionAction action,
                                int direction) {
#if defined(XIAOKE_WIFI_STARTUP_NEXT) || defined(XIAOKE_WIFI_STARTUP_PREVIOUS)
    constexpr int startup_directions =
#ifdef XIAOKE_WIFI_STARTUP_NEXT
        1 |
#endif
#ifdef XIAOKE_WIFI_STARTUP_PREVIOUS
        2 |
#endif
        0;
    if (action == base_ui::DirectionAction::Step &&
        (startup_directions & (direction > 0 ? 1 : 2)) &&
        wifi_manager_request_startup_setup())
      return;
#endif
    if (action == base_ui::DirectionAction::Step)
      move(direction);
    else if (action == base_ui::DirectionAction::Page)
      switch_page(direction);
  };
  const bool independent_back = base_ui::has_independent_back(b);
  if (single_key() || XIAOKE_SELECTION_BACK) {
  } // Native single-key BSPs also synthesize a Down click; ignore that alias.
  else if (independent_back) {
    if (up_repeat_.Update(up, up_edge, now))
      move(-1);
    if (down_repeat_.Update(down, down_edge, now))
      move(1);
  } else {
    navigate_key(up_press_.Update(up, up_edge, now), -1);
    navigate_key(down_press_.Update(down, down_edge, now), 1);
  }
  const bool swap_boot = base_ui::swaps_primary_key(b);
  const bool ok_down = b.ButtonRead(BoardButton::Ok),
             back_down = b.ButtonRead(BoardButton::Back);
  // Consume native click queues; the UI owns mutually exclusive gestures.
  (void)b.ButtonPressed(BoardButton::Ok);
  (void)b.ButtonPressed(BoardButton::Back);
  const bool primary = swap_boot ? (back_down && !ok_down) : ok_down;
  if (up || down || up_edge || down_edge || primary || back_down)
    physical_focus_ = true;
#ifdef XIAOKE_WIFI_STARTUP_TRIPLE
  constexpr bool triple_click = true;
#else
  constexpr bool triple_click = false;
#endif
  auto handle_primary = [&](bool down, base_ui::PrimaryAction click) {
    if (down && !input_target_ && click == base_ui::PrimaryAction::None) {
      input_target_ = selected_target();
      wifi_primary_source_ = b.PrimaryButtonSource() != 2;
    }
    if (!down && voice_held_)
      voice_edge(voice_input::Edge::End);
    if (click == base_ui::PrimaryAction::None)
      return;
    const uint32_t observed_target = selected_target();
    const bool same_target = input_target_ == observed_target;
    // A late press can resolve the preceding single click in the same poll.
    // Remember what was selected before that click changes the page or focus.
    input_target_ = down ? observed_target : 0;
    last_input_ = now;
    // Stock firmware reserves the board's original startup gesture while the
    // saved networks are being tried. A second Core-only BOOT alias keeps its
    // normal list behaviour.
#if defined(XIAOKE_WIFI_STARTUP_SINGLE)
    constexpr auto setup_gesture = base_ui::PrimaryAction::Execute;
#elif defined(XIAOKE_WIFI_STARTUP_DOUBLE)
    constexpr auto setup_gesture = base_ui::PrimaryAction::Back;
#elif defined(XIAOKE_WIFI_STARTUP_HOLD)
    constexpr auto setup_gesture = base_ui::PrimaryAction::Hold;
#else
    constexpr auto setup_gesture = base_ui::PrimaryAction::None;
#endif
    if (click == setup_gesture && wifi_primary_source_ &&
        wifi_manager_request_startup_setup())
      return;
    if (click == base_ui::PrimaryAction::Triple) {
      request_board_wifi_setup();
      return;
    }
#ifdef XIAOKE_WIFI_RUNTIME_HOLD
    if (click == base_ui::PrimaryAction::Hold && wifi_primary_source_) {
      request_board_wifi_setup();
      return;
    }
#endif
    if (click == base_ui::PrimaryAction::Hold) {
      voice_edge(voice_input::Edge::Begin);
      if (!down && voice_held_)
        voice_edge(voice_input::Edge::End);
    } else if (!same_target) {
      redraw();
      return;
    } else if (single_key()) {
      if (click == base_ui::PrimaryAction::Back) {
        if (reading_)
          back();
        else
          choose();
      } else
        move(1);
    } else if (click == base_ui::PrimaryAction::Back)
      back();
    else
      choose();
    redraw();
  };
  PrimaryButtonInput buffered;
  if (!swap_boot && b.TakePrimaryButtonInput(buffered))
    primary_click_.Replay(buffered, esp_timer_get_time(), true, handle_primary, triple_click);
  else
    handle_primary(primary, primary_click_.UpdateLevel(primary, now, true,
                                                        b.PrimaryButtonSource(), triple_click));
  if (!primary_click_.InProgress())
    input_target_ = 0;
  if (!single_key() && (independent_back || XIAOKE_SELECTION_BACK || XIAOKE_BACK_DIRECTION)) {
    const bool secondary = swap_boot ? ok_down : (back_down && !ok_down);
    const auto event = back_press_.Update(secondary, false, now);
    if (event == base_ui::DirectionAction::Step) {
#ifdef XIAOKE_WIFI_RUNTIME_BACK
      request_board_wifi_setup();
      return;
#endif
      if (XIAOKE_BACK_DIRECTION)
        move(XIAOKE_BACK_DIRECTION);
      else if (XIAOKE_SELECTION_BACK)
        move(1);
      else
        back();
      redraw();
    } else if (event == base_ui::DirectionAction::Page) {
      if (XIAOKE_BACK_DIRECTION) {
        switch_page(XIAOKE_BACK_DIRECTION);
      } else if (XIAOKE_SELECTION_BACK) {
        if (root_view() && !local_only())
          open_navigation();
        else
          move(1);
      } else if (root_view()) {
        open_navigation();
      }
      redraw();
    }
  }
  if (primary || up || down)
    last_input_ = now;
}
void ManagerUI::run() {
#ifdef XIAOKE_WIFI_RUNTIME_TOUCH_HOLD
  constexpr bool setup_on_release = true;
#else
  constexpr bool setup_on_release = false;
#endif
  VoiceClient::Instance().AudioResults(local_only());
  http_recover_committed_install(manager_);
  refresh_installed();
  pending_valid_ = manager_->take_pending_install(&pending_, &install_task_);
  if (pending_valid_) {
    needs_space_ = install_task_.phase == InstallPhase::Space;
    resume_install_ = install_task_.phase == InstallPhase::Cancelling ||
                      (install_task_.phase == InstallPhase::Restart &&
                       esp_reset_reason() == ESP_RST_SW);
    if (install_task_.phase == InstallPhase::Restart) {
      install_task_.phase = InstallPhase::Waiting;
      if (!manager_->set_install_phase(InstallPhase::Waiting))
        resume_install_ = false;
    }
    install_binding_changed_ = !install_task_.user || !install_task_.device;
  }
  selected_ = 0;
  char last_label[16]{};
  const bool has_last = app_registry_last_label(last_label, sizeof(last_label));
  bool have_focus = false;
  for (uint32_t i = 0; i < installed_.count; ++i) {
    if (!manager_->app_startable(installed_.apps[i].label)) continue;
    if (!have_focus) selected_ = i;
    have_focus = true;
    if (has_last && !strcmp(installed_.apps[i].label, last_label)) {
      selected_ = i;
      break;
    }
  }
  last_input_ = esp_timer_get_time();
  redraw();
  worker_mutex_ = xSemaphoreCreateMutex();
  if (worker_mutex_ &&
      xTaskCreate(worker, "market_io", 16384, this, 3, &worker_task_) == pdPASS)
    submit(Job::Network);
  else {
    format_display(status_, sizeof(status_), "%s", i18n_text("Market unavailable"));
    redraw();
  }
  for (;;) {
#ifdef CONFIG_XIAOKE_LAB_DIAGNOSTICS
    lab_poll();
#endif
    auto &b = Board::GetInstance();
    if (worker_task_) {
      background_tick();
#ifdef ESP_PLATFORM
      if (lan_install::sync() && (screen_ == Screen::Info || local_only())) redraw();
      if (!install_running_ && lan_install::queued() && stop_voice() && submit(Job::LANInstall))
        install_running_ = true;
#endif
    }
    if (b.HasPointer()) {
      BoardPointer sample;
      const bool valid = b.ReadPointer(sample);
      if (valid && sample.down)
        last_input_ = esp_timer_get_time();
      if (voice_pointer(valid, sample)) {
      } else if (valid)
        handle_pointer(pointer_.Update(sample, esp_timer_get_time(), setup_on_release));
      else
        pointer_.Cancel();
    }
    poll_buttons();
    publish_context();
    if (catalog_needed_ &&
        (screen_ == Screen::Store ||
         (screen_ == Screen::Installed &&
          column_ == terminal::Column::Installed)) &&
        market_ready())
      refresh_list();
    if (screen_ == Screen::Store && !voice_view_ && total_known_ &&
        !catalog_needed_ && index_.has_more &&
        selected_ >= index_.count - 2 &&
        adjacent_[1].page != page_ + 1) {
      xSemaphoreTake(worker_mutex_, portMAX_DELAY);
      bool idle = active_ == Job::None && queued_ == Job::None &&
                  finished_ == Job::None;
      xSemaphoreGive(worker_mutex_);
      if (idle)
        fetch_page(page_ + 1, false);
    }
    voice_tick();
    const bool talking = VoiceClient::Instance().Conversing();
    if (conversation_was_on_ && !talking) {
      if (voice_view_) leave_results();
      voice_.Reset();
      seen_results_changed_ = 0;
      if (screen_ != Screen::Transfer &&
          access_ == terminal::Access::Registered) {
        char ended_status[sizeof(voice_.status)];
        VoiceClient::Instance().StatusText(ended_status, sizeof(ended_status));
        format_display(
            status_, sizeof(status_), "%s",
            i18n_text(ended_status[0] ? ended_status : "Conversation ended"));
        redraw();
      }
    }
    conversation_was_on_ = talking;
    if (update_core_notice())
      redraw();
    base_ui::animate_footer(b);
    // Sample between the two presses of a quick physical BOOT double-click.
    vTaskDelay(std::max<int>(1, pdMS_TO_TICKS(5)));
  }
}

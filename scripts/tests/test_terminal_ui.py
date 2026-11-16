"""Run production ManagerUI transitions with SDK I/O replaced, under ASan/UBSan."""
from pathlib import Path
import json
import os,subprocess,tempfile,unittest,shutil
from host_prefix import library_flags
ROOT=Path(__file__).resolve().parents[2]
class TerminalUITests(unittest.TestCase):
 def test_local_apps_registration_installation_and_background_transitions(self):
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);(p/'freertos').mkdir()
   for name in ['FreeRTOS.h','task.h','semphr.h']:(p/'freertos'/name).write_text('#include "stubs.hpp"\n')
   for name in ['AppManager.hpp','board.h','config.h','esp_app_desc.h','esp_flash.h','esp_partition.h','esp_system.h','esp_timer.h','http_client.h','i18n_strings.h','list_renderer.hpp','market_auth.h','wifi_manager.h']:(p/name).write_text('#include "stubs.hpp"\n')
   (p/'stubs.hpp').write_text(r'''
#pragma once
#include <atomic>
#include <cassert>
#include <cstring>
#include <cstdint>
#include <string>
#include "boards/common/primary_button_input.hpp"
#include "manifest_parser.h"
#include "AppRegistry.hpp"
#include "InstallTask.hpp"
struct Stop{};
constexpr int ESP_OK=0,pdPASS=1,portMAX_DELAY=0;
#define CONFIG_IDF_TARGET "esp32s3"
#define XIAOKE_LAYOUT_ID "layout"
#define PLATFORM_BASE_URL "https://example.test"
#ifndef XIAOKE_DEDICATED_BACK
#define XIAOKE_DEDICATED_BACK 0
#endif
#ifndef XIAOKE_BACK_KEY_NAME
#define XIAOKE_BACK_KEY_NAME ""
#endif
#ifndef XIAOKE_CONFIRM_KEY_NAME
#define XIAOKE_CONFIRM_KEY_NAME ""
#endif
#define pdMS_TO_TICKS(x) (x)
using SemaphoreHandle_t=void*;using TaskHandle_t=void*;
inline void* xSemaphoreCreateMutex(){return (void*)1;}
inline void xSemaphoreTake(void*,int){} inline void xSemaphoreGive(void*){}
inline int xTaskCreate(void(*)(void*),const char*,int,void*,int,void**){return 0;}
inline void vTaskDelay(int){throw Stop{};}
inline int64_t now_us=1000000;
inline int64_t esp_timer_get_time(){return now_us;}
constexpr int ESP_RST_SW=3;
inline int esp_reset_reason(){return 0;}
inline const char *i18n_text(const char*s){return s;}
inline const char *i18n_compact(const char*s){return s;}
inline const char *i18n_current_lang(){return "en";}
struct Desc{const char*version="1.2.0";};inline const Desc*esp_app_get_description(){static Desc d;return &d;}
enum class BoardButton{Up,Down,Ok,Back,Left};
struct BoardPointer{int x=0,y=0;bool down=false;};
struct PrimaryButtonInput;
struct Board{
 bool connected=false,touch=false,http=false,physical_columns=true,animated=true;
 int display_height=320,display_width=320;
 bool levels[5]{},edges[5]{};
 PrimaryButtonInput primary_buffer{};
 bool use_primary_buffer=false;
 const char *hint="Up/down: choose; confirm: open; hold confirm: return";
 static Board&GetInstance(){static Board b;return b;}
 const char*name()const{return "board";}
 const char*PhysicalNavigationHint()const{return hint;}
 const char*PrimaryControlLabel()const{return nullptr;}
 const char*NextControlLabel()const{return nullptr;}
 const char*NetworkSetupHint()const{return "Connect or change Wi-Fi";}
 bool NetworkConnected()const{return connected;}bool StartNetwork(){return true;}
 bool startup_wifi_gesture=false;
 bool TakeStartupWifiGesture(){
  const bool gesture=startup_wifi_gesture;
  startup_wifi_gesture=false;
  return gesture;
 }
 int network_configurations=0;
 bool ConfigureNetwork(){++network_configurations;return false;}bool SynchronizeClock(){return true;}
 uint8_t primary_source=0;
 uint8_t PrimaryButtonSource()const{return primary_source;}
 bool HasPointer()const{return touch;}bool MonochromeDisplay()const{return false;}bool NeedsHttpTransport()const{return http;}
 bool HasPhysicalColumnGesture()const{return physical_columns;}
 int DisplayHeight()const{return display_height;}
 int DisplayWidth()const{return display_width;}
 bool AllowsTextAnimation()const{return animated;}
 bool TakePrimaryButtonInput(PrimaryButtonInput& out){
  if(!use_primary_buffer)return false;
  out=primary_buffer;primary_buffer.count=0;return true;
 }
 bool ReadPointer(BoardPointer&){return false;}bool ButtonPressed(BoardButton b){bool v=edges[int(b)];edges[int(b)]=false;return v;}bool ButtonRead(BoardButton b){return levels[int(b)];}
};
struct esp_partition_t{uint32_t address=0x20000,size=0x1c0000;};
using esp_partition_iterator_t=void*;
constexpr int ESP_PARTITION_TYPE_APP=0,ESP_PARTITION_TYPE_ANY=255,ESP_PARTITION_SUBTYPE_APP_FACTORY=0,ESP_PARTITION_SUBTYPE_ANY=255;
inline const esp_partition_t*esp_partition_find_first(int,int,const char*){static esp_partition_t p;return &p;}
inline esp_partition_iterator_t esp_partition_find(int,int,const char*){return nullptr;}
inline const esp_partition_t*esp_partition_get(void*){return nullptr;}
inline esp_partition_iterator_t esp_partition_next(void*){return nullptr;}
inline int esp_flash_get_size(void*,uint32_t*out){*out=16*1024*1024;return 0;}
inline AppRegistry registry;
inline bool app_registry_load(AppRegistry*r){*r=registry;return true;}
inline const InstalledAppRecord*app_registry_find(const AppRegistry&r,const char*id){for(unsigned i=0;i<r.count;i++)if(!strcmp(id,r.apps[i].id))return &r.apps[i];return nullptr;}
struct AppManager{
 int opened=0;bool pending=false;
 std::string unstartable;
 bool switch_to_app(const char*,bool=false){++opened;return true;}
 bool take_pending_install(ManifestApp*,InstallTask* =nullptr){return pending;}
 bool queue_install(const ManifestApp&,const InstallTask&){return true;}
 bool set_install_phase(InstallPhase){return true;}
 bool app_startable(const char* label)const{return unstartable.empty()||unstartable!=label;}
 void abort_write(){}
};
inline bool account_required=false,install_ok=false,catalog_changed=false;
inline constexpr char kInstallReplaceRequired[]="The old version may be lost if the update fails";
inline bool http_manifest_catalog_changed(){return catalog_changed;}
inline bool http_manifest_account_required(){return account_required;}
inline const char*market_index_url(){return "https://example.test/api/v1/device/index.json";}
inline std::string last_app_label;
inline bool app_registry_last_label(char* out,size_t size){
 if(last_app_label.empty())return false;
 snprintf(out,size,"%s",last_app_label.c_str());return true;
}
inline bool app_registry_save_summary(const InstalledAppRecord&,const char*){return true;}
inline bool app_registry_summary(const InstalledAppRecord&,char*out,size_t size){snprintf(out,size,"Voice chat and conversations");return true;}
inline std::string search_filter;
inline bool http_search_manifest(const char* filter,unsigned,uint64_t,ManifestIndex*,unsigned=5){search_filter=filter;return false;}
inline std::string manifest_url;
inline bool http_fetch_manifest(const char*url,ManifestIndex*){manifest_url=url;return false;}
struct CardIcon;
inline bool http_refresh_artifact(ManifestApp*,CardIcon * = nullptr,const InstallTask* = nullptr){return true;}
inline const char*http_install_error(){return "Download failed";}
inline bool http_install_artifact(const ManifestApp&,AppManager*,void(*)(const char*,unsigned,void*),void*,const std::atomic<bool>*,bool,const InstallTask*){return install_ok;}
inline bool http_cancel_install(AppManager*,bool* =nullptr){return true;}
inline void http_recover_committed_install(AppManager*){}
inline bool http_uninstall_artifact(const char*,AppManager*){registry.count=0;return true;}
inline int market_auth_favorite(const char*,bool){return 1;}
inline int market_auth_pair(char code[7],uint32_t& ms){strcpy(code,"123456");ms=600000;return 0;}
inline bool portal_active=false,portal_done=false,wifi_connecting=false;
inline unsigned portal_shown=0,startup_wifi_requests=0;
inline bool wifi_manager_portal_active(){return portal_active;}
inline bool wifi_manager_finish_setup(){
 if(!portal_active||!portal_done)return false;
 portal_done=portal_active=false;
 Board::GetInstance().connected=true;
 return true;
}
inline bool wifi_manager_show_setup(){++portal_shown;return false;}
inline bool wifi_manager_request_startup_setup(){
 if(!wifi_connecting)return false;
 ++startup_wifi_requests;return true;
}
inline uint64_t auth_user=1,auth_device=1;
inline bool market_auth_binding(uint64_t& user,uint64_t& device){user=auth_user;device=auth_device;return user&&device;}
inline int market_auth_wait(char[7],bool,const std::atomic<bool>&,uint32_t*){return 2;}
namespace text_metrics{inline void trim_invalid_tail(char*){}}
namespace base_ui{
enum class AppIcon{Generic};
inline AppIcon app_icon(const char*){return AppIcon::Generic;}
struct Row{char title[160]{},subtitle[256]{};bool app=false;bool selected=false;bool localized_title=false;bool interactive=true;bool placeholder=false;bool back_action=false;};
struct Layout{int x=0,y=0,width=160,height=80;bool cards=false,return_rail=false;struct{int count=1,header=16,footer=32;}items;bool round()const{return false;}int row_at(int,int,int,int,bool,bool)const{return 0;}int capacity()const{return items.count;}};
struct Box{int x,y,w,h;bool contains(int px,int py)const{return px>=x&&px<x+w&&py>=y&&py<y+h;}};
inline Box touch_menu_box(const Layout&,const char* =nullptr){return {124,0,36,13};}
inline bool test_toolbar=false;
inline bool touch_toolbar(const Layout&){return test_toolbar;}
inline bool test_list_footer=false;
inline bool list_footer(const Layout&){return test_list_footer;}
inline Box touch_back_box(const Layout&,bool browse=false){return {0,0,test_toolbar||browse?16:0,13};}
inline Box touch_voice_box(const Layout&){return {54,64,52,16};}
inline Box touch_list_voice_box(const Layout&){return {54,64,52,16};}
inline Box action_favorite_box(const Layout&,bool visible){return {108,0,visible?52:0,13};}
inline Box action_box(const Layout&,int i,int count,bool=false,bool=false){return {160*i/count,32,160/count,16};}
inline bool detail_reader_link(const Layout&){return test_list_footer;}
inline bool wide_detail(const Layout&){return false;}
inline Box detail_reader_box(const Layout&,int,const char*,bool,bool,const char*){return {45,17,60,14};}
inline Box remove_action_box(const Layout&l,int index){return action_box(l,index,2);}
enum class ActionStyle { Secondary, Primary, Destructive, ConfirmRemove, Cancel, Back };
struct ActionLabel { char text[96]{}; ActionStyle style; };
struct TextLine { const char *value; unsigned color; };
struct InfoField { char label[96]{}; char value[128]{}; bool fit_value=false; };
inline void render_remove_dialog(Board&,const char*,const char*,const char*,const ActionLabel*,int){}
inline bool action_screen_info(const Layout&){return false;}
inline int renders=0;inline Layout layout(const Board &board){Layout l;l.height=board.DisplayHeight();return l;}
inline Layout catalog_layout(Layout l,const Board&,bool,const char*,bool=false,bool=false){return l;}
inline std::string detail_body,detail_action,selected_status,header_status,list_title;
inline bool show_loading=false;
inline int reading_limit(const Board&,const char*){return 4;}
inline void read_text(Board&,const char*,const char*body,int,bool=true){detail_body=body;}
inline void render_actions(Board&,const char*,const char*,const char*body,const char*status,
                           const ActionLabel *actions,int count,int selected,bool,bool,const char*,int,const InfoField*,int,bool,const char*,bool loading,const CardIcon*,const char*,bool,bool,bool){
 detail_body=body?body:"";detail_action=selected>=0&&selected<count?actions[selected].text:"";
 selected_status=status?status:"";show_loading=loading;++renders;
}
inline void reset_text_pages(){} inline uint64_t text_page(){return 0;}
inline bool animated_text(Board&){return false;}inline bool animate_footer(Board&){return false;}
inline int list_total=-1,list_position=-1,list_app_rows=-1;
template<class F>
void render(Board&,const char*title,const char*status,int selected,int count,int,F draw,bool,
            int total=-1,bool=false,int position=-1,bool=true,const char* =nullptr,
            bool loading=false,const char*header=nullptr,const Layout* =nullptr,
            int=0,int app_rows=-1,bool=false,bool=false){
 assert(count>0&&selected>=0&&selected<count);
 Row row;draw(selected,&row);
 list_title=title;selected_status=status;header_status=header?header:"";show_loading=loading;
 list_total=total;list_position=position;list_app_rows=app_rows;
 ++renders;
}
}
''')
   (p/'manager.cpp').write_text((ROOT/'main/ui/manager_ui.cpp').read_text())
   (p/'test.cc').write_text(r'''
#include <memory>
#include <atomic>
#include "stubs.hpp"
#define private public
#include "manager_ui.h"
#undef private
VoiceClient&VoiceClient::Instance(){static VoiceClient v;return v;}
inline int favorite_requests=0;inline std::string favorite_target;inline bool favorite_add=false, voice_available=true;
bool VoiceClient::Favorite(const char*id,bool add){++favorite_requests;favorite_target=id;favorite_add=add;return true;}
bool VoiceClient::Available()const{return voice_available;}
bool VoiceClient::CloseAndWait(uint32_t){return true;}
inline std::string announced_code;
inline unsigned announcements=0;
void VoiceClient::AnnounceRegistrationCode(const char *code){
 announced_code=code?code:"";
 if(code) ++announcements;
}
void VoiceClient::Close(){active_=automatic_=false;announced_code.clear();}void VoiceClient::Hold(bool){}void VoiceClient::Cancel(){}
void VoiceClient::Snapshot(VoiceSnapshot &out){out=state_;}
void VoiceClient::StatusText(char *out,size_t capacity){if(capacity)snprintf(out,capacity,"%s",state_.status);}
bool VoiceClient::ToggleConversation(){active_=!active_;automatic_=active_.load();return active_;}
inline const char *next_voice_action=nullptr;
bool VoiceClient::TakeAction(VoiceAction &out){
 if(!next_voice_action)return false;
 snprintf(out.kind,sizeof(out.kind),"%s",next_voice_action);
 next_voice_action=nullptr;
 return true;
}
void VoiceClient::View(const char*,uint64_t,const char*,const char*,int,uint64_t,uint64_t,const VoiceEntry*,int,const char*,const char*,const char*){}
void VoiceClient::Context(uint32_t,const char*,const char*,const char*,const char*){}
int main(){
 registry.count=1;auto &r=registry.apps[0];strcpy(r.id,"xiaozhi");strcpy(r.name,"Xiaozhi");strcpy(r.label,"app0");strcpy(r.version,"2.5.3");
 registry.apps[1]=r;
 strcpy(registry.apps[1].id,"remembered-app");strcpy(registry.apps[1].label,"app1");
 for(int scenario:{0,1,2,3}){
  registry.count=scenario==3?0:2;
  last_app_label=scenario==2?"app-removed":"app1";
  AppManager manager;if(scenario==1)manager.unstartable="app1";
  ManagerUI ui(&manager);
  try{ui.run();}catch(const Stop&){}
  assert(ui.screen_==ManagerUI::Screen::Installed&&manager.opened==0);
  if(scenario==3)assert(ui.action(ui.selected_)==ManagerUI::Action::None);
  else assert(ui.selected_==(scenario==0?1:0)&&ui.action(ui.selected_)==ManagerUI::Action::App);
 }
 registry.count=1;last_app_label.clear();
 {AppManager manager;ManagerUI check(&manager);check.worker_mutex_=(void*)1;check.refresh_installed();check.screen_=ManagerUI::Screen::Installed;char title[160],summary[256];check.item_text(0,title,sizeof(title),summary,sizeof(summary));assert(!strcmp(summary,"Voice chat and conversations"));
 check.adjacent_[0].page=1;check.adjacent_[0].count=1;strcpy(check.adjacent_[0].apps[0].id,"xiaozhi");strcpy(check.adjacent_[0].apps[0].version,"99.0");check.item_text(0,title,sizeof(title),summary,sizeof(summary));assert(!strcmp(summary,"Voice chat and conversations"));}
 for(auto access:{terminal::Access::Offline,terminal::Access::Checking,terminal::Access::Unregistered,terminal::Access::Registered,terminal::Access::Unavailable}){
  AppManager m;ManagerUI ui(&m);ui.worker_mutex_=(void*)1;ui.access_=access;ui.refresh_installed();
  assert(terminal::local_apps(access));
  ui.screen_=ManagerUI::Screen::Installed;ui.selected_=0;ui.choose();assert(ui.screen_==ManagerUI::Screen::App);
  assert(ui.action(ui.selected_)==ManagerUI::Action::Open);ui.redraw();
  assert(base_ui::detail_action=="Open"&&base_ui::detail_body.find("Voice chat and conversations")!=std::string::npos);
  ui.choose();assert(m.opened==1);
  // Read-only network startup must never lock local launch.
  ui.active_=ManagerUI::Job::Network;ui.choose();assert(m.opened==2);ui.active_=ManagerUI::Job::None;
  ui.move(1);assert(ui.action(ui.selected_)==ManagerUI::Action::Remove);
  assert(base_ui::detail_action=="Remove"&&base_ui::detail_body.find("Voice chat and conversations")!=std::string::npos);
  ui.choose();assert(ui.screen_==ManagerUI::Screen::Remove);
  ui.back();assert(ui.screen_==ManagerUI::Screen::App);ui.back();assert(ui.screen_==ManagerUI::Screen::Installed);
 }
 for(auto background:{ManagerUI::Job::Network,ManagerUI::Job::Register,
                      ManagerUI::Job::Watch,ManagerUI::Job::Catalog}){
  for(bool finished:{false,true}){
   AppManager manager;ManagerUI ui(&manager);ui.worker_mutex_=(void*)1;
   ui.screen_=ManagerUI::Screen::Remove;ui.selected_=1;ui.remove_=r;
   ui.active_=finished?ManagerUI::Job::None:background;
   ui.finished_=finished?background:ManagerUI::Job::None;
   strcpy(ui.request_filter_,"{\"ids\":[\"catalog-request\"]}");
   ui.choose();
   assert(ui.queued_==ManagerUI::Job::Remove&&!strcmp(ui.request_.id,"xiaozhi"));
   assert(!strcmp(ui.request_filter_,"{\"ids\":[\"catalog-request\"]}"));
  }
 }
 for(auto conflict:{ManagerUI::Job::Favorite,ManagerUI::Job::Install,
                    ManagerUI::Job::Cancel,ManagerUI::Job::Remove}){
  AppManager manager;ManagerUI ui(&manager);ui.worker_mutex_=(void*)1;
  ui.screen_=ManagerUI::Screen::Remove;ui.selected_=1;ui.remove_=r;
  ui.active_=conflict;strcpy(ui.request_.id,"active-request");
  ui.choose();
  assert(ui.queued_==ManagerUI::Job::None&&!strcmp(ui.request_.id,"active-request"));
  assert(!strcmp(ui.status_,"Please wait"));
 }
 AppManager m;ManagerUI ui(&m);ui.worker_mutex_=(void*)1;ui.refresh_installed();
 ui.screen_=ManagerUI::Screen::App;ui.selected_=1;strcpy(ui.detail_.description,"Long application summary to read in full");
 ui.choose();assert(ui.reading_&&ui.reading_offset_==0);ui.move(1);assert(ui.reading_offset_==1);ui.move(-1);assert(ui.reading_offset_==0);
 ui.back();assert(!ui.reading_&&ui.screen_==ManagerUI::Screen::App);ui.choose();assert(ui.reading_);ui.choose();assert(ui.reading_);ui.back();assert(!ui.reading_);
 auto &voice=VoiceClient::Instance();voice.active_=voice.automatic_=true;
 ui.voice_view_=false;voice.state_.changed=42;voice.state_.revision=0;strcpy(voice.state_.text,"Continue talking");
 ui.voice_tick();assert(ui.voice_.changed==42&&!strcmp(ui.status_,"Continue talking"));
 ui.voice_edge(voice_input::Edge::Begin);assert(!voice.Conversing()); // stop even during another view
 auto &b=Board::GetInstance();
 {
  using Notice=ManagerUI::CoreNotice;
  ManagerUI updating(&m);
  updating.screen_=ManagerUI::Screen::Transfer;
  updating.install_running_=true;
  strcpy(updating.pending_.id,"xiaoke-base");
  assert(!updating.update_core_notice()&&updating.core_notice_==Notice::Inactive);
  b.display_width=b.display_height=64;
  const auto start=now_us;
  assert(updating.update_core_notice()&&updating.core_notice_==Notice::Power);
  now_us=start+2999999;
  assert(!updating.update_core_notice()&&updating.core_notice_==Notice::Power);
  now_us++;
  assert(updating.update_core_notice()&&updating.core_notice_==Notice::Progress);
  now_us=start+6000000;
  assert(updating.update_core_notice()&&updating.core_notice_==Notice::Apps);
  now_us=start+9000000;
  assert(updating.update_core_notice()&&updating.core_notice_==Notice::Pairing);
  now_us=start+12000000;
  assert(updating.update_core_notice()&&updating.core_notice_==Notice::Power);
  updating.cancel_pending_=true;
  assert(updating.update_core_notice()&&updating.core_notice_==Notice::Inactive);
  updating.cancel_pending_=false;
  assert(updating.update_core_notice()&&updating.core_notice_==Notice::Power);
  b.animated=false;now_us+=9000000;
  assert(!updating.update_core_notice()&&updating.core_notice_==Notice::Power);
  updating.install_running_=false;
  assert(updating.update_core_notice()&&updating.core_notice_==Notice::Inactive);
  updating.install_running_=true;strcpy(updating.pending_.id,"another-app");
  assert(!updating.update_core_notice());
  b.animated=true;b.display_width=b.display_height=320;
 }
 {
  b.display_width=b.display_height=64;
  b.hint="Click: next; double-click: open; hold: return";
  ManagerUI compact(&m);compact.worker_mutex_=(void*)1;compact.refresh_installed();
  for(bool online:{false,true}){
   b.connected=online;
   compact.access_=online?terminal::Access::Registered:terminal::Access::Offline;
   compact.status_[0]=0;
   compact.navigate(ManagerUI::Screen::Installed);
   assert(compact.item_count()==6&&compact.action(0)==ManagerUI::Action::App);
   assert(compact.action(compact.item_count()-1)==ManagerUI::Action::Back);
   compact.redraw();
   assert(base_ui::header_status==(online?"":"Available offline"));
   b.levels[int(BoardButton::Ok)]=true;
   now_us+=100000;compact.poll_buttons();
   now_us+=650000;compact.poll_buttons();
   assert(compact.screen_==ManagerUI::Screen::Installed);
   assert(compact.column_==terminal::Column::Installed&&!compact.view_switch_label());
   b.levels[int(BoardButton::Ok)]=false;
   now_us+=100000;compact.poll_buttons();
   VoiceClient::Instance().Close();
   compact.select_column(terminal::Column::Latest);
   assert(compact.screen_==ManagerUI::Screen::Installed&&compact.selected_==0);
  }
  const auto key=[&](bool down,int64_t elapsed){
   now_us+=elapsed;b.levels[int(BoardButton::Ok)]=down;compact.poll_buttons();
  };
  const auto single=[&]{key(true,100000);key(false,100000);key(false,360000);};
  const auto twice=[&]{key(true,100000);key(false,100000);key(true,100000);key(false,100000);};
  compact.installed_.apps[1]=compact.installed_.apps[0];
  strcpy(compact.installed_.apps[1].id,"offline-2");
  compact.installed_.count=2;
  compact.selected_=0;
  b.connected=false;
  compact.access_=terminal::Access::Offline;
  compact.redraw();
  assert(base_ui::list_total==2&&base_ui::list_app_rows==2&&base_ui::list_position==1);
  compact.selected_=compact.item_count()-1;
  compact.redraw();
  assert(base_ui::list_total==2&&base_ui::list_app_rows==2&&base_ui::list_position==0);
  compact.selected_=0;
  single();assert(compact.selected_==1);
  assert(base_ui::list_total==2&&base_ui::list_position==2);
  key(true,100000);key(false,100000);
  strcpy(compact.installed_.apps[1].id,"changed-after-first-click");
  const int opened=m.opened;
  key(true,100000);key(false,100000);
  assert(m.opened==opened);
  twice();assert(m.opened==opened+1);
  m.opened=opened;
  for(int apps:{0,2}){
   compact.installed_.count=apps;
   compact.selected_=0;
   compact.redraw();
   assert(base_ui::list_total==apps&&base_ui::list_app_rows==apps);
   for(int row=std::max(1,apps);row<compact.item_count()-1;row++)
    assert(compact.action(row)==ManagerUI::Action::None);
  }
  b.connected=true;
  compact.network_was_up_=true;
  compact.access_=terminal::Access::Unregistered;
  strcpy(compact.pair_code_,"123456");
  compact.background_tick();
  assert(compact.screen_==ManagerUI::Screen::Registration);
  single();assert(compact.action(compact.selected_)==ManagerUI::Action::Back);
  twice();assert(compact.screen_==ManagerUI::Screen::Installed);
  compact.background_tick();
  assert(compact.screen_==ManagerUI::Screen::Installed);
  b.connected=false;b.display_width=b.display_height=320;
  b.hint="Up/down: choose; confirm: open; hold confirm: return";
 }
 for(bool buffered:{false,true}){
  b.display_width=b.display_height=64;
  b.hint="Click: next; double-click: open; hold: return";
  AppManager manager;ManagerUI compact(&manager);compact.worker_mutex_=(void*)1;
  compact.refresh_installed();
  compact.installed_.apps[1]=compact.installed_.apps[0];
  strcpy(compact.installed_.apps[1].id,"second-app");
  compact.installed_.count=2;
  b.use_primary_buffer=buffered;
  const auto key=[&](bool down,int64_t elapsed){
   now_us+=elapsed;
   b.primary_buffer={};b.primary_buffer.down=down;
   if(b.levels[int(BoardButton::Ok)]!=down){
    b.primary_buffer.edges[0]={down,now_us};b.primary_buffer.count=1;
   }
   b.levels[int(BoardButton::Ok)]=down;
   compact.poll_buttons();
  };
  key(true,100000);key(false,40000);
  key(true,350001);
  assert(compact.selected_==1&&manager.opened==0);
  key(false,40000);key(false,350000);
  assert(compact.selected_==1&&manager.opened==0); // old press cannot affect the new selection
  key(true,40000);key(false,40000);key(true,40000);key(false,40000);
  assert(compact.selected_==1&&manager.opened==1);
  b.use_primary_buffer=false;
  b.display_width=b.display_height=320;
  b.hint="Up/down: choose; confirm: open; hold confirm: return";
 }
 {
  b.touch=b.connected=true;base_ui::test_list_footer=true;
  ManagerUI touch(&m);touch.worker_mutex_=(void*)1;touch.refresh_installed();
  touch.screen_=ManagerUI::Screen::Installed;touch.access_=terminal::Access::Registered;
  const BoardPointer press{100,70,true},release{100,70,false};
  assert(!touch.voice_pointer(true,press));now_us+=100000;
  assert(!touch.voice_pointer(true,release));
  touch.handle_pointer({base_ui::PointerAction::Tap,100,70});
  assert(touch.screen_==ManagerUI::Screen::Installed&&voice.Conversing());
  touch.handle_pointer({base_ui::PointerAction::Tap,100,70});
  assert(touch.screen_==ManagerUI::Screen::Installed&&!voice.Conversing());
  touch.handle_pointer({base_ui::PointerAction::Tap,15,26});
  assert(touch.screen_==ManagerUI::Screen::App);
  touch.handle_pointer({base_ui::PointerAction::Tap,48,20});assert(touch.reading_);
  touch.back();touch.back();assert(touch.screen_==ManagerUI::Screen::Installed);
  assert(!touch.voice_pointer(true,press));now_us+=400000;
  assert(!touch.voice_pointer(true,press));assert(!touch.voice_pointer(true,release));
  assert(touch.screen_==ManagerUI::Screen::Installed);
  voice.Close();base_ui::test_list_footer=false;b.touch=b.connected=false;
 }
 {
  ManagerUI states(&m);
  states.screen_=ManagerUI::Screen::Installed;states.installed_=registry;
  b.connected=false;
  strcpy(states.status_,"Installation cancelled");
  states.redraw();
  assert(base_ui::header_status=="Offline: installed apps"&&base_ui::selected_status=="Installation cancelled");
  states.installed_.count=0;states.redraw();
  assert(base_ui::header_status.empty());
  b.connected=true;
  states.status_[0]=0;
  states.screen_=ManagerUI::Screen::Registration;
  states.access_=terminal::Access::Checking;states.pair_checking_=true;states.redraw();
  assert(base_ui::show_loading&&base_ui::detail_body.empty()&&
         base_ui::selected_status=="Checking registration");
  states.pair_checking_=false;strcpy(states.pair_code_,"123456");states.redraw();
  assert(!base_ui::show_loading&&!base_ui::detail_body.empty()&&
         base_ui::selected_status.empty());
  b.connected=false;
 }
 {
  AppManager modal_manager;ManagerUI modal(&modal_manager);
  modal.worker_mutex_=(void*)1;modal.remove_=r;modal.screen_=ManagerUI::Screen::Remove;
  b.touch=base_ui::test_toolbar=true;
  modal.handle_pointer({base_ui::PointerAction::Tap,1,1});
  assert(modal.screen_==ManagerUI::Screen::Remove&&modal.queued_==ManagerUI::Job::None);
  modal.handle_pointer({base_ui::PointerAction::Tap,10,35});
  assert(modal.screen_==ManagerUI::Screen::App&&modal.queued_==ManagerUI::Job::None);
  modal.screen_=ManagerUI::Screen::Remove;
  modal.handle_pointer({base_ui::PointerAction::Tap,120,35});
  assert(modal.queued_==ManagerUI::Job::Remove);
  b.touch=base_ui::test_toolbar=false;
 }
 {
  ManagerUI nav(&m);
  nav.worker_mutex_=(void*)1;
  b.touch=base_ui::test_toolbar=true;
  nav.screen_=ManagerUI::Screen::App;
  nav.handle_pointer({base_ui::PointerAction::Tap,145,7});
  assert(nav.screen_==ManagerUI::Screen::App);
  nav.screen_=ManagerUI::Screen::Installed;
  nav.handle_pointer({base_ui::PointerAction::Tap,145,7});
  assert(nav.screen_==ManagerUI::Screen::Navigation);
  nav.handle_pointer({base_ui::PointerAction::Tap,145,7});
  assert(nav.screen_==ManagerUI::Screen::Navigation);
  nav.handle_pointer({base_ui::PointerAction::Tap,8,7});
  assert(nav.screen_==ManagerUI::Screen::Installed);
  nav.screen_=ManagerUI::Screen::Registration;
  nav.handle_pointer({base_ui::PointerAction::Tap,8,7});
  assert(nav.screen_==ManagerUI::Screen::Registration);
  nav.handle_pointer({base_ui::PointerAction::Tap,120,38});
  assert(nav.screen_==ManagerUI::Screen::Installed);
  b.touch=base_ui::test_toolbar=false;
 }
 // Automatic provisioning and registration stay independent of current local navigation.
 {
  AppManager manager;
  ManagerUI setup(&manager);
  setup.worker_mutex_=(void*)1;
  setup.refresh_installed();
  setup.auto_checked_=true;
  b.connected=false;
  portal_active=true;
  unsigned shown=portal_shown;
  setup.finished_=ManagerUI::Job::Network;
  setup.background_tick();
  assert(setup.wifi_setup_pending_&&portal_shown==shown);
  setup.background_tick();
  assert(portal_active&&portal_shown==shown+1&&setup.screen_==ManagerUI::Screen::Installed);
  setup.background_tick();
  assert(portal_shown==shown+1&&setup.action(0)==ManagerUI::Action::App);

  setup.choose();
  assert(setup.screen_==ManagerUI::Screen::App&&setup.action(2)==ManagerUI::Action::Open);
  portal_done=true;
  setup.background_tick();
  assert(!portal_active&&setup.queued_==ManagerUI::Job::Register&&setup.screen_==ManagerUI::Screen::App);
  setup.queued_=ManagerUI::Job::None;
  setup.finished_=ManagerUI::Job::Register;
  setup.reply_auth_=0;
  setup.reply_pair_valid_ms_=10000;
  strcpy(setup.reply_code_,"012345");
  setup.background_tick();
  assert(setup.screen_==ManagerUI::Screen::App&&!strcmp(setup.pair_code_,"012345"));
  setup.selected_=2;
  setup.choose();
  assert(manager.opened==1);
  setup.back();
  setup.background_tick();
  assert(setup.screen_==ManagerUI::Screen::Registration&&setup.item_count()==1);
  setup.back();
  assert(setup.screen_==ManagerUI::Screen::Installed&&setup.selected_==0);
  setup.finished_=ManagerUI::Job::Watch;
  setup.reply_auth_=1;
  setup.background_tick();
  assert(setup.screen_==ManagerUI::Screen::Installed&&setup.selected_==0&&
         setup.access_==terminal::Access::Registered&&!setup.pair_code_[0]);
 }
 {
  AppManager manager;
  ManagerUI failure(&manager);
  failure.worker_mutex_=(void*)1;
  b.connected=true;
  failure.network_was_up_=true;
  failure.finished_=ManagerUI::Job::Register;
  failure.reply_auth_=-1;
  failure.background_tick();
  assert(failure.access_==terminal::Access::Unavailable);
  now_us+=4999999;
  failure.background_tick();
  assert(failure.queued_==ManagerUI::Job::None);
  ++now_us;
  failure.background_tick();
  assert(failure.queued_==ManagerUI::Job::Register);
  failure.queued_=ManagerUI::Job::None;
  failure.finished_=ManagerUI::Job::Register;
  failure.reply_auth_=0;
  strcpy(failure.reply_code_,"123456");
  b.connected=false;
  failure.background_tick();
  assert(failure.access_==terminal::Access::Offline&&!failure.pair_code_[0]);
 }
 // Reconnect while an accepted install owns the worker. Its completion must
 // still be followed by exactly one registration check.
 {
  AppManager manager;
  ManagerUI reconnect(&manager);
  reconnect.worker_mutex_=(void*)1;
  reconnect.refresh_installed();
  reconnect.active_=ManagerUI::Job::Install;
  reconnect.screen_=ManagerUI::Screen::Transfer;
  reconnect.install_running_=true;
  b.connected=false;
  reconnect.background_tick();
  b.connected=true;
  reconnect.background_tick();
  assert(reconnect.queued_==ManagerUI::Job::None&&!reconnect.pair_checking_);
  reconnect.active_=ManagerUI::Job::None;
  reconnect.background_tick();
  assert(reconnect.queued_==ManagerUI::Job::Register&&reconnect.pair_checking_);
  reconnect.queued_=ManagerUI::Job::None;
  reconnect.active_=ManagerUI::Job::Register;
  reconnect.background_tick();
  assert(reconnect.queued_==ManagerUI::Job::None&&reconnect.screen_==ManagerUI::Screen::Transfer);
 }
 // A valid code must not interrupt the first half of a local tap or BOOT gesture.
 for(const bool touch:{false,true}){
  AppManager manager;
  ManagerUI prompt(&manager);
  prompt.worker_mutex_=(void*)1;
  prompt.network_was_up_=true;
  prompt.access_=terminal::Access::Unregistered;
  b.connected=true;
  b.touch=touch;
  const auto announced_before=announcements;
  strcpy(prompt.pair_code_,"012345");
  if(touch)
   (void)prompt.pointer_.Update({8,45,true},now_us);
  else
   (void)prompt.primary_click_.UpdateLevel(true,now_us);
  prompt.background_tick();
  assert(!prompt.registration_shown_&&prompt.screen_==ManagerUI::Screen::Installed);
  assert(announcements==announced_before);
  prompt.pointer_.Cancel();
  prompt.primary_click_.DiscardPress();
  prompt.background_tick();
  assert(prompt.registration_shown_&&prompt.screen_==ManagerUI::Screen::Registration);
  assert(announcements==announced_before+1&&announced_code=="012345");
  prompt.finished_=ManagerUI::Job::Watch;
  prompt.reply_auth_=0;
  strcpy(prompt.reply_code_,"001234");
  prompt.reply_pair_valid_ms_=1000;
  prompt.background_tick();
  assert(announcements==announced_before+2&&announced_code=="001234");
  prompt.finished_=ManagerUI::Job::Watch;
  prompt.background_tick();
  assert(announcements==announced_before+2&&announced_code=="001234");
  now_us+=1000000;
  prompt.background_tick();
  assert(announced_code.empty()&&announcements==announced_before+2);
  prompt.finished_=ManagerUI::Job::Watch;
  strcpy(prompt.reply_code_,"000123");
  prompt.background_tick();
  assert(announced_code=="000123");
  prompt.navigate(ManagerUI::Screen::Installed);
  assert(announced_code.empty());
  prompt.finished_=ManagerUI::Job::Watch;
  strcpy(prompt.reply_code_,"000012");
  prompt.background_tick();
  assert(announced_code.empty()&&announcements==announced_before+3);
 }
 b.touch=false;
 for(const bool modem:{false,true}){
  AppManager manager;
  ManagerUI retry(&manager);
  retry.worker_mutex_=(void*)1;
  b.connected=false;
  b.http=modem;
  retry.finished_=ManagerUI::Job::Network;
  retry.background_tick();
  now_us+=4999999;
  retry.background_tick();
  assert(retry.queued_==ManagerUI::Job::None);
  ++now_us;
  retry.background_tick();
  assert(retry.queued_==(modem?ManagerUI::Job::Network:ManagerUI::Job::None));
 }
 b.http=false;
 {
  AppManager manager;
  ManagerUI boot(&manager);
  boot.worker_mutex_=(void*)1;
  boot.refresh_installed();
  auto click=[&](uint8_t source){
   b.primary_source=source;
   b.levels[int(BoardButton::Ok)]=true; now_us+=50000; boot.poll_buttons();
   b.primary_source=0;
   b.levels[int(BoardButton::Ok)]=false; now_us+=50000; boot.poll_buttons();
   now_us+=350000; boot.poll_buttons();
  };
  wifi_connecting=true;
  const auto requests=startup_wifi_requests;
  click(1);
  assert(startup_wifi_requests==requests+1&&boot.screen_==ManagerUI::Screen::Installed);
  click(2);
  assert(startup_wifi_requests==requests+1&&boot.screen_==ManagerUI::Screen::App);
  boot.back();
  wifi_connecting=false;
  click(1);
  assert(startup_wifi_requests==requests+1&&boot.screen_==ManagerUI::Screen::App);
 }
 b.connected=false;
 // Touch save during an active conversation reuses its WS, including AT
 // boards. No HTTP job, disconnect, or optimistic saved-state update.
 for(bool modem:{false,true}){
  b.connected=b.touch=true;b.http=modem;voice.active_=voice.automatic_=true;
  ui.access_=terminal::Access::Registered;ui.screen_=ManagerUI::Screen::App;ui.reading_=false;strcpy(ui.detail_.id,"xiaozhi");ui.detail_.favorited=false;
  const int before=favorite_requests;ui.handle_pointer({base_ui::PointerAction::Tap,142,7});
  assert(favorite_requests==before+1&&favorite_target=="xiaozhi"&&favorite_add&&voice.Conversing()&&!ui.detail_.favorited&&ui.queued_==ManagerUI::Job::None);
 }
 b.touch=b.http=false;voice.Close();
 {
  AppManager manager;ManagerUI limited(&manager);limited.worker_mutex_=(void*)1;
  limited.screen_=ManagerUI::Screen::App;limited.origin_=ManagerUI::Screen::Installed;
  limited.access_=terminal::Access::Registered;
  strcpy(limited.detail_.id,"xiaozhi");b.touch=true;b.connected=false;
  limited.handle_pointer({base_ui::PointerAction::Tap,142,7});
  assert(!limited.detail_.favorited&&limited.queued_==ManagerUI::Job::None);
  limited.voice_edge(voice_input::Edge::Begin);
  assert(!voice.Conversing()&&!strcmp(limited.status_,"Offline"));
  b.connected=true;limited.access_=terminal::Access::Unregistered;
  limited.voice_edge(voice_input::Edge::Begin);
  assert(!voice.Conversing()&&!strcmp(limited.status_,"Register to use voice"));
  limited.access_=terminal::Access::Registered;voice_available=false;
  limited.voice_edge(voice_input::Edge::Begin);
  assert(!voice.Conversing()&&!strcmp(limited.status_,"Voice unavailable"));
  limited.back();
  assert(limited.screen_==ManagerUI::Screen::Installed);
  voice_available=true;b.touch=false;
 }
 // Directory refresh waits for the single AT connection without stopping
 // voice. Wi-Fi can submit the same request while the conversation continues.
 for(bool modem:{false,true}){
  AppManager manager;ManagerUI sharing(&manager);sharing.worker_mutex_=(void*)1;
  sharing.column_=terminal::Column::Latest;sharing.screen_=ManagerUI::Screen::Store;
  sharing.access_=terminal::Access::Registered;
  b.connected=true;b.http=modem;voice.active_=voice.automatic_=true;
  sharing.fetch_page(2,true);
  assert(voice.Conversing()&&sharing.desired_page_==2);
  if(modem){
   assert(sharing.queued_==ManagerUI::Job::None&&sharing.catalog_needed_);
   sharing.refresh_list();
   assert(sharing.queued_==ManagerUI::Job::None&&voice.Conversing());
   voice.Close();
   sharing.refresh_list();
  }
  assert(sharing.queued_==ManagerUI::Job::Catalog&&!sharing.catalog_needed_&&sharing.request_page_==2);
  try{sharing.work();}catch(const Stop&){}
  assert(manifest_url.find("page=2")!=std::string::npos);
  voice.Close();b.http=false;
 }
 b.connected=false;ui.access_=terminal::Access::Registered;ui.refresh_list();assert(ui.queued_==ManagerUI::Job::None);
 b.connected=true;ui.access_=terminal::Access::Unregistered;ui.refresh_list();assert(ui.queued_==ManagerUI::Job::None);
 ui.finished_=ManagerUI::Job::Register;ui.reply_auth_=0;strcpy(ui.reply_code_,"123456");ui.network_was_up_=true;
 ui.background_tick();assert(ui.access_==terminal::Access::Unregistered&&!strcmp(ui.pair_code_,"123456"));
 assert(ui.installed_.count==1&&ui.watch_enabled_==false); // event wait is enabled only on idle iteration
 ui.background_tick();assert(ui.watch_enabled_);
 ui.access_=terminal::Access::Registered;ui.watch_enabled_=false;ui.background_tick();assert(!ui.watch_enabled_); // no registered-state watcher
 ui.finished_=ManagerUI::Job::Register;ui.reply_auth_=1;ui.access_=terminal::Access::Unregistered;ui.watch_enabled_=false;ui.background_tick();
 assert(ui.access_==terminal::Access::Registered&&ui.queued_==ManagerUI::Job::Catalog);
 for(const auto origin:{terminal::Column::Installed,terminal::Column::Latest}){
  ManagerUI registered(&m);
  registered.worker_mutex_=(void*)1;
  registered.network_was_up_=registered.auto_checked_=true;
  registered.column_=origin;
  registered.registration_origin_=origin==terminal::Column::Installed?ManagerUI::Screen::Installed:ManagerUI::Screen::Store;
  registered.navigate(ManagerUI::Screen::Registration);
  registered.access_=terminal::Access::Unregistered;
  strcpy(registered.pair_code_,"123456");
  registered.finished_=ManagerUI::Job::Watch;
  registered.reply_auth_=1;
  registered.background_tick();
  assert(registered.access_==terminal::Access::Registered&&!registered.pair_code_[0]);
  const bool local=origin==terminal::Column::Installed;
  assert(registered.screen_==(local?ManagerUI::Screen::Installed:ManagerUI::Screen::Store));
  assert(registered.queued_==ManagerUI::Job::Catalog);
  registered.reply_index_.reset(new ManifestIndex{});
  registered.reply_index_->count=1;
  strcpy(registered.reply_index_->apps[0].id,"hub-only");
  registered.queued_=ManagerUI::Job::None;
  registered.finished_=ManagerUI::Job::Catalog;
  registered.reply_ok_=true;
  registered.background_tick();
  assert(registered.screen_==(local?ManagerUI::Screen::Installed:ManagerUI::Screen::Store));
  registered.redraw();
  assert(base_ui::list_title==(local?"XIAOKE":"Latest")&&base_ui::header_status.empty());
  if(local)assert(registered.installed_.count==1&&!strcmp(registered.installed_.apps[0].id,"xiaozhi"));
  else assert(registered.index_.count==1&&!strcmp(registered.index_.apps[0].id,"hub-only"));
 }
 {
  ManagerUI waiting(&m);
  waiting.worker_mutex_=(void*)1;
  waiting.network_was_up_=waiting.auto_checked_=true;
  waiting.refresh_installed();
  waiting.registration_origin_=ManagerUI::Screen::Installed;
  waiting.navigate(ManagerUI::Screen::Registration);
  waiting.finished_=ManagerUI::Job::Register;
  waiting.reply_auth_=0;
  waiting.reply_pair_valid_ms_=5000;
  strcpy(waiting.reply_code_,"012345");
  waiting.background_tick();
  const int64_t expiration=waiting.pair_expiry_;
  assert(!strcmp(waiting.pair_code_,"012345")&&expiration==now_us+5000000);
  now_us+=1000000;
  waiting.finished_=ManagerUI::Job::Register;
  waiting.background_tick();
  assert(waiting.pair_expiry_==expiration&&!strcmp(waiting.pair_code_,"012345"));
  waiting.finished_=ManagerUI::Job::Watch;
  waiting.reply_auth_=-1;
  waiting.background_tick();
  assert(waiting.access_==terminal::Access::Unavailable&&!strcmp(waiting.pair_code_,"012345"));
  now_us=expiration;
  waiting.background_tick();
  assert(!waiting.pair_code_[0]&&waiting.queued_==ManagerUI::Job::Register);
  waiting.queued_=ManagerUI::Job::None;
  waiting.finished_=ManagerUI::Job::Register;
  waiting.reply_auth_=0;
  waiting.background_tick();
  assert(!waiting.pair_code_[0]);
  waiting.finished_=ManagerUI::Job::Watch;
  strcpy(waiting.reply_code_,"000042");
  waiting.reply_pair_valid_ms_=10000;
  waiting.background_tick();
  assert(!strcmp(waiting.pair_code_,"000042")&&waiting.pair_expiry_==now_us+10000000);
  waiting.navigate(ManagerUI::Screen::Installed);
  waiting.selected_=0;
  waiting.finished_=ManagerUI::Job::Watch;
  waiting.reply_auth_=1;
  waiting.background_tick();
  assert(waiting.access_==terminal::Access::Registered&&waiting.screen_==ManagerUI::Screen::Installed&&waiting.selected_==0);
  waiting.queued_=ManagerUI::Job::None;
  waiting.pending_valid_=true;
  waiting.install_task_.user=auth_user;
  waiting.install_task_.device=auth_device;
  waiting.index_.count=1;
  waiting.adjacent_[0].count=1;
  waiting.detail_.favorited=true;
  waiting.voice_.count=1;
  auth_user=9;
  const uint32_t previous=waiting.view_generation_;
  waiting.finished_=ManagerUI::Job::Register;
  waiting.background_tick();
  assert(waiting.cloud_user_==9&&waiting.view_generation_>previous&&!waiting.index_.count&&!waiting.adjacent_[0].count);
  assert(!waiting.detail_.favorited&&!waiting.voice_.count&&waiting.pending_valid_&&waiting.install_binding_changed_);
  assert(waiting.screen_==ManagerUI::Screen::Installed&&waiting.selected_==0&&waiting.installed_.count==1);
  auth_user=1;
 }
 ui.queued_=ManagerUI::Job::None;ui.active_=ManagerUI::Job::Install;ui.pending_valid_=true;ui.screen_=ManagerUI::Screen::Transfer;ui.install_running_=true;ui.selected_=1;
 ui.choose();assert(ui.cancel_install_&&ui.active_==ManagerUI::Job::Install); // cancellation never races partition cleanup
 ui.screen_=ManagerUI::Screen::Installed;ui.selected_=0;ui.choose();assert(ui.screen_==ManagerUI::Screen::App || ui.screen_==ManagerUI::Screen::Transfer);if(ui.screen_==ManagerUI::Screen::App){ui.selected_=2;ui.choose();}assert(m.opened==0); // cannot reboot during partition mutation
 ui.active_=ManagerUI::Job::None;ui.screen_=ManagerUI::Screen::Installed;
 ui.screen_=ManagerUI::Screen::Info;ui.selected_=4;assert(ui.action(4)==ManagerUI::Action::Transfer);
 ui.choose();assert(ui.screen_==ManagerUI::Screen::Transfer);
 ui.finished_=ManagerUI::Job::Catalog;ui.reply_ok_=false;ui.request_generation_=ui.view_generation_;account_required=true;ui.background_tick();
 assert(ui.access_==terminal::Access::Unregistered&&ui.pair_checking_);
 assert(ui.queued_==ManagerUI::Job::Register);assert(ui.installed_.count==1);
 account_required=false;ui.queued_=ManagerUI::Job::None;ui.access_=terminal::Access::Registered;ui.network_was_up_=true;ui.screen_=ManagerUI::Screen::Store;b.connected=false;
 ui.background_tick();assert(ui.access_==terminal::Access::Offline&&ui.screen_==ManagerUI::Screen::Installed&&ui.installed_.count==1);
 // Production key polling, with synthetic hardware levels (not a reimplementation).
 b.connected=true;ui.access_=terminal::Access::Registered;ui.active_=ui.queued_=ui.finished_=ManagerUI::Job::None;ui.pending_valid_=false;
 ui.index_.count=3;ui.voice_view_=false;ui.screen_=ManagerUI::Screen::Store;ui.selected_=0;
 const auto tick=[&](BoardButton key,bool down,int64_t elapsed){now_us+=elapsed;b.levels[int(key)]=down;ui.poll_buttons();};
 tick(BoardButton::Down,true,100000);tick(BoardButton::Down,false,100000);assert(ui.selected_==1);
 tick(BoardButton::Down,true,100000);tick(BoardButton::Down,true,610000);assert(ui.screen_==ManagerUI::Screen::Navigation);
 tick(BoardButton::Down,true,900000);assert(ui.screen_==ManagerUI::Screen::Navigation);
 tick(BoardButton::Down,false,100000);assert(ui.screen_==ManagerUI::Screen::Navigation);ui.back();ui.queued_=ManagerUI::Job::None;
 tick(BoardButton::Ok,true,100000);tick(BoardButton::Ok,true,610000);assert(voice.Conversing());
 tick(BoardButton::Ok,true,1000000);assert(voice.Conversing());tick(BoardButton::Ok,false,100000);assert(voice.Conversing());
 tick(BoardButton::Ok,true,100000);tick(BoardButton::Ok,true,610000);assert(!voice.Conversing());tick(BoardButton::Ok,false,100000);
 // Single-key native drivers synthesize a Down edge after the short-click delay.
 b.touch=true;b.hint="Click: next; double-click: open; hold: return";ui.index_.count=3;ui.voice_view_=false;ui.screen_=ManagerUI::Screen::Store;ui.selected_=1;
 tick(BoardButton::Ok,true,100000);tick(BoardButton::Ok,false,100000);b.edges[int(BoardButton::Down)]=true;
 tick(BoardButton::Ok,false,360000);assert(ui.selected_==2);tick(BoardButton::Ok,false,100000);assert(ui.selected_==2);
 tick(BoardButton::Ok,true,100000);tick(BoardButton::Ok,false,100000);tick(BoardButton::Ok,true,100000);tick(BoardButton::Ok,false,100000);
 assert(ui.screen_==ManagerUI::Screen::App);
 ui.reading_=true;ui.reading_offset_=1;
 tick(BoardButton::Ok,true,100000);tick(BoardButton::Ok,false,100000);tick(BoardButton::Ok,true,100000);tick(BoardButton::Ok,false,100000);
 assert(!ui.reading_&&ui.screen_==ManagerUI::Screen::App);

 // The dedicated touch target starts and stops voice with one tap. A swipe
 // over the target only scrolls the current list.
 b.touch=true;ui.screen_=ManagerUI::Screen::Store;ui.selected_=1;
 const auto touch_tick=[&](bool down,int64_t elapsed,bool inside=true){
  now_us+=elapsed;
  ui.voice_pointer(true,{inside?80:5,75,down});
 };
 touch_tick(true,30000);touch_tick(false,30000);touch_tick(false,360000);
 assert(ui.selected_==1&&ui.screen_==ManagerUI::Screen::Store);
 touch_tick(true,30000);touch_tick(true,620000);assert(!voice.Conversing());
 touch_tick(false,30000);
 ui.handle_pointer({base_ui::PointerAction::Tap,80,75});assert(voice.Conversing());
 ui.handle_pointer({base_ui::PointerAction::Tap,80,75});
 assert(!voice.Conversing());
 touch_tick(true,30000);touch_tick(true,30000,false);touch_tick(false,400000,false);
 assert(ui.screen_==ManagerUI::Screen::Store);
 ui.selected_=ui.scroll_=0;ui.index_.count=3;
 ui.handle_pointer({base_ui::PointerAction::Next});
 assert(ui.selected_==1&&ui.screen_==ManagerUI::Screen::Store&&!voice.Conversing());
 b.touch=false;

 // Small touch panels use the local list for recovery and current installation.
 {
  b.display_width=b.display_height=240;b.touch=b.connected=true;
  ManagerUI small(&m);small.worker_mutex_=(void*)1;small.access_=terminal::Access::Registered;
  small.navigate(ManagerUI::Screen::Installed);
  small.handle_pointer({base_ui::PointerAction::Tap,145,7});
  assert(small.screen_==ManagerUI::Screen::Installed&&!small.view_switch_label());
  small.select_column(terminal::Column::System);
  small.pending_valid_=true;
  assert(small.screen_==ManagerUI::Screen::Installed);
  small.selected_=small.item_count()-2;
  assert(small.action(small.selected_)==ManagerUI::Action::Transfer);
  small.choose();
  assert(small.screen_==ManagerUI::Screen::Transfer);
  b.touch=false;b.display_width=b.display_height=320;
 }
 // The ten-page profiles share column ordering and app detail.
 {
  b.hint="Turn: choose; press knob: open; hold knob: return";
  b.display_width=b.display_height=412;b.touch=true;b.physical_columns=false;
  ManagerUI watcher(&m);watcher.navigate(ManagerUI::Screen::Installed);
  assert(!watcher.local_only()&&watcher.view_switch_label());
  watcher.open_navigation();assert(watcher.screen_==ManagerUI::Screen::Navigation);
  b.touch=false;watcher.navigate(ManagerUI::Screen::Installed);
  assert(watcher.local_only()&&!watcher.view_switch_label());
  watcher.open_navigation();assert(watcher.screen_==ManagerUI::Screen::Installed);
  b.display_width=b.display_height=320;b.physical_columns=true;
 }
 {
  b.connected=true;
  for(const char *hint:{"Up/down: choose; confirm: open; hold confirm: return",
                        "Click: next; double-click: open; hold: return",
                        "Turn: choose; press: open"}){
   b.hint=hint;
   b.touch=strcmp(hint,"Up/down: choose; confirm: open; hold confirm: return")!=0;
   ManagerUI menu(&m);menu.worker_mutex_=(void*)1;menu.access_=terminal::Access::Registered;
   menu.refresh_installed();menu.navigate(ManagerUI::Screen::Installed);
   assert(menu.action(menu.selected_)==ManagerUI::Action::App);
   const int entries=b.touch&&!menu.single_key()?10:11;
   strcpy(menu.status_,"Removed");
   menu.open_navigation();assert(menu.item_count()==entries);
   menu.redraw();assert(base_ui::selected_status.empty());
   menu.back();menu.redraw();assert(base_ui::header_status=="Removed");
   menu.open_navigation();
   for(int n=0;n<10;++n){
    char title[128],subtitle[128];menu.item_text(n,title,sizeof(title),subtitle,sizeof(subtitle));
    assert(menu.action(n)==ManagerUI::Action::Navigation&&!strcmp(title,terminal::column_title(terminal::Column(n))));
   }
   if(entries==11)assert(menu.action(10)==ManagerUI::Action::Back);
   menu.pending_valid_=true;assert(menu.item_count()==entries);
   menu.pending_valid_=false;menu.selected_=int(terminal::Column::Latest);menu.choose();
   assert(menu.screen_==ManagerUI::Screen::Store&&menu.column_==terminal::Column::Latest);
   try{menu.work();}catch(const Stop&){}
   assert(manifest_url.find("&column=latest")!=std::string::npos&&manifest_url.find("category=")==std::string::npos);
   menu.finished_=ManagerUI::Job::None;
   menu.index_.count=2;strcpy(menu.index_.apps[0].id,"xiaozhi");strcpy(menu.index_.apps[0].name,"App name from Hub");
   strcpy(menu.index_.apps[1].id,"candidate");strcpy(menu.index_.apps[1].sha256,"digest");
   for(int col=int(terminal::Column::Mine);col<int(terminal::Column::System);++col){
    menu.column_=terminal::Column(col);
    menu.navigate(ManagerUI::Screen::Store);
    assert(menu.selected_==0&&menu.item_count()==2&&menu.action(0)==ManagerUI::Action::App&&menu.action(1)==ManagerUI::Action::App);
    char title[128],subtitle[128];menu.item_text(0,title,sizeof(title),subtitle,sizeof(subtitle));
    assert(!strcmp(title,"App name from Hub"));
   }
   strcpy(menu.index_.apps[1].description,"Candidate full summary");menu.status_[0]=0;
   menu.selected_=0;menu.redraw();assert(base_ui::selected_status.empty());
   ++menu.selected_;menu.redraw();assert(base_ui::selected_status.empty());menu.choose();
   assert(menu.screen_==ManagerUI::Screen::App&&menu.action(menu.selected_)==ManagerUI::Action::Install&&menu.queued_==ManagerUI::Job::None);
   menu.redraw();assert(base_ui::detail_action=="Install app"&&base_ui::detail_body=="Candidate full summary");
   for(int n=0;n<menu.item_count();++n)assert(menu.action(n)!=ManagerUI::Action::Remove&&menu.action(n)!=ManagerUI::Action::Open);
   if(b.touch){
    menu.handle_pointer({base_ui::PointerAction::Tap,50,40});
    assert(menu.reading_&&menu.queued_==ManagerUI::Job::None);
    menu.back();
    const int first=menu.first_action();
    const auto box=base_ui::action_box(base_ui::layout(b),2-first,menu.item_count()-first);
    menu.handle_pointer({base_ui::PointerAction::Tap,box.x+box.w/2,box.y+box.h/2});
   }else menu.choose();
   assert(menu.screen_==ManagerUI::Screen::Transfer&&menu.queued_==ManagerUI::Job::Install);
  }
  b.touch=false;
  for(const char* hint:{"Click: next; double-click: open; hold: return","Turn: choose; press: open"}){
   b.hint=hint;
   ManagerUI menu(&m);menu.worker_mutex_=(void*)1;menu.access_=terminal::Access::Registered;
   menu.column_=terminal::Column::Mine;menu.index_.count=2;menu.navigate(ManagerUI::Screen::Store);
   menu.selected_=1;
   auto hold=[&]{
    b.levels[int(BoardButton::Ok)]=true;
    now_us+=100000;menu.poll_buttons();
    now_us+=650000;menu.poll_buttons();
    b.levels[int(BoardButton::Ok)]=false;
    now_us+=100000;menu.poll_buttons();
   };
   const auto screen=menu.screen_;
   hold();
   assert(voice.Conversing()&&menu.screen_==screen&&menu.selected_==1);
   hold();
   assert(!voice.Conversing()&&menu.screen_==screen&&menu.selected_==1);
  }
  ManagerUI search(&m);search.worker_mutex_=(void*)1;search.access_=terminal::Access::Registered;
  search.screen_=ManagerUI::Screen::Store;search.voice_view_=true;search.voice_.epoch=17;
  strcpy(search.voice_.filter,R"({"category":"games","subcategory":"arcade"})");
  search.fetch_page(2,true);
  try{search.work();}catch(const Stop&){}
  assert(search_filter==search.voice_.filter&&search.request_epoch_==17);
 }

 // Final columns are independent lazy scopes. No cloud data is fetched for
 // system information; the permanent home remains the local inventory.
 b.hint="Up/down: choose; confirm: open; hold confirm: return";
 ManagerUI columns(&m);columns.worker_mutex_=(void*)1;columns.access_=terminal::Access::Registered;columns.network_was_up_=true;columns.auto_checked_=true;
 for(int n=1;n<9;n++) {columns.queued_=ManagerUI::Job::None;columns.select_column(terminal::Column(n));assert(columns.screen_==ManagerUI::Screen::Store);assert(columns.queued_==ManagerUI::Job::Catalog&&columns.request_column_==terminal::Column(n));assert(!columns.total_known_&&columns.index_.count==0);}
 columns.queued_=ManagerUI::Job::None;columns.select_column(terminal::Column::System);assert(columns.queued_==ManagerUI::Job::None&&columns.screen_==ManagerUI::Screen::Info);
 columns.select_column(terminal::Column::Mine);const auto old_generation=columns.request_generation_;
 columns.select_column(terminal::Column::Latest);columns.queued_=ManagerUI::Job::None;columns.finished_=ManagerUI::Job::Catalog;columns.reply_ok_=true;columns.request_generation_=old_generation;
 columns.reply_index_.reset(new ManifestIndex{});columns.reply_index_->count=1;strcpy(columns.reply_index_->apps[0].id,"late-private-response");columns.background_tick();
 assert(columns.column_==terminal::Column::Latest&&columns.index_.count==0&&columns.catalog_needed_);
 columns.catalog_needed_=false;columns.fetch_page(1,true);columns.queued_=ManagerUI::Job::None;columns.finished_=ManagerUI::Job::Catalog;columns.reply_ok_=true;columns.reply_index_.reset(new ManifestIndex{});
 auto &batch=*columns.reply_index_;batch.count=8;batch.page=1;batch.total=19;batch.has_more=true;batch.epoch=8;
 for(int n=0;n<8;n++)snprintf(batch.apps[n].id,sizeof(batch.apps[n].id),"first-%d",n);
 columns.background_tick();assert(columns.page_==1&&columns.index_.total==19&&columns.total_known_);
 columns.selected_=7;columns.move(1);assert(columns.request_page_==2&&columns.page_==1&&columns.selected_==7); // old content remains while loading
 columns.queued_=ManagerUI::Job::None;columns.finished_=ManagerUI::Job::Catalog;columns.reply_ok_=false;columns.background_tick();assert(columns.page_==1&&columns.selected_==7);
 columns.move(1);columns.queued_=ManagerUI::Job::None;columns.finished_=ManagerUI::Job::Catalog;columns.reply_ok_=true;columns.reply_index_.reset(new ManifestIndex{});columns.reply_index_->page=2;columns.reply_index_->count=8;columns.reply_index_->total=19;columns.reply_index_->epoch=8;columns.reply_index_->has_more=true;
 columns.background_tick();assert(columns.page_==2&&columns.selected_==0);
 columns.redraw();
 assert(base_ui::list_total==19&&base_ui::list_app_rows==8&&base_ui::list_position==int(columns.catalog_page_size()+1));
 columns.move(-1);assert(columns.page_==1&&columns.selected_==7&&!strcmp(columns.index_.apps[7].id,"first-7"));
 columns.redraw();
 assert(base_ui::list_total==19&&base_ui::list_position==8);
 {
  ManagerUI ranks(&m);
  ranks.worker_mutex_=(void*)1;ranks.access_=terminal::Access::Registered;
  ranks.network_was_up_=true;ranks.auto_checked_=true;
  ranks.select_column(terminal::Column::Curated);
  ranks.queued_=ManagerUI::Job::None;
  ranks.index_.page=ranks.page_=2;ranks.index_.epoch=10;ranks.index_.count=3;
  strcpy(ranks.index_.apps[0].id,"withdrawn");
  strcpy(ranks.index_.apps[1].id,"keep-focus");
  strcpy(ranks.index_.apps[2].id,"another");
  ranks.selected_=1;ranks.adjacent_[0].page=1;ranks.adjacent_[1].page=3;
  const auto expire=[&]{
   ranks.queued_=ManagerUI::Job::None;ranks.finished_=ManagerUI::Job::Catalog;ranks.reply_ok_=false;
   catalog_changed=true;ranks.background_tick();catalog_changed=false;
   assert(ranks.catalog_needed_&&ranks.catalog_refreshing_&&ranks.desired_page_==2);
   assert(!ranks.index_.epoch&&!ranks.adjacent_[0].page&&!ranks.adjacent_[1].page);
   ranks.refresh_list();
   assert(ranks.request_page_==2&&!ranks.request_epoch_&&ranks.selected_==1);
  };
  const auto reply=[&](unsigned page,unsigned total,std::initializer_list<const char*> ids){
   ranks.queued_=ManagerUI::Job::None;ranks.finished_=ManagerUI::Job::Catalog;ranks.reply_ok_=true;
   ranks.reply_index_.reset(new ManifestIndex{});ranks.reply_index_->page=page;
   ranks.reply_index_->total=total;ranks.reply_index_->epoch=11;
   for(auto id:ids)strcpy(ranks.reply_index_->apps[ranks.reply_index_->count++].id,id);
   ranks.background_tick();
  };
  expire();reply(2,12,{"replacement","another","keep-focus"});
  assert(ranks.page_==2&&ranks.selected_==2&&!ranks.adjacent_[0].page&&!ranks.adjacent_[1].page);
  ranks.selected_=1;expire();reply(2,1,{});
  assert(ranks.catalog_needed_&&ranks.desired_page_==1&&ranks.page_==2&&ranks.selected_==1);
  ranks.refresh_list();assert(ranks.request_page_==1&&!ranks.request_epoch_);
  reply(1,1,{"replacement"});
  assert(ranks.page_==1&&ranks.selected_==0&&!ranks.catalog_refreshing_&&ranks.index_.count==1);
 }
 // A detail/reader is a child of temporary search, not a new search scope.
 columns.voice_view_=true;columns.voice_.count=1;columns.voice_.total=23;columns.voice_.revision=5;strcpy(columns.voice_.entries[0].id,"found");strcpy(columns.voice_.entries[0].name,"Found");columns.result_origin_selected_=4;columns.selected_=0;
 columns.choose();assert(columns.screen_==ManagerUI::Screen::App&&columns.selected_==2&&columns.voice_view_);
 columns.back();assert(columns.screen_==ManagerUI::Screen::Store&&columns.voice_view_&&columns.selected_==0);
 auto gen=columns.view_generation_;columns.back();assert(!columns.voice_view_&&columns.selected_==4&&columns.column_==terminal::Column::Latest&&columns.view_generation_>gen);
 // Accepted tasks cannot be replaced by a different application; completing
 // in the background never steals a reader or an unrelated selected column.
 columns.pending_valid_=true;strcpy(columns.pending_.id,"accepted");strcpy(columns.pending_.version,"1");strcpy(columns.pending_.sha256,"abc");
 ManifestApp other{};strcpy(other.id,"other");columns.queued_=columns.active_=ManagerUI::Job::None;columns.install(other);
 assert(!strcmp(columns.pending_.id,"accepted")&&columns.screen_==ManagerUI::Screen::Transfer&&columns.queued_==ManagerUI::Job::None);
 columns.select_column(terminal::Column::System);columns.queued_=ManagerUI::Job::None;columns.finished_=ManagerUI::Job::Install;columns.reply_ok_=true;columns.background_tick();
 assert(columns.screen_==ManagerUI::Screen::Info&&columns.column_==terminal::Column::System&&columns.completed_valid_&&!columns.pending_valid_);
 {
  ManagerUI recovery(&m);
  recovery.worker_mutex_=(void*)1;
  recovery.network_was_up_=recovery.auto_checked_=true;
  recovery.access_=terminal::Access::Registered;
  recovery.navigate(ManagerUI::Screen::Info);
  recovery.active_=ManagerUI::Job::Install;
  const int configured=b.network_configurations;
  recovery.request_network();
  assert(recovery.network_after_job_);
  recovery.back();
  recovery.active_=ManagerUI::Job::None;
  recovery.background_tick();
  assert(!recovery.network_after_job_&&b.network_configurations==configured&&
         recovery.screen_==ManagerUI::Screen::Info);
  recovery.active_=ManagerUI::Job::Install;
  recovery.request_network();
  recovery.background_tick();
  assert(recovery.network_after_job_&&b.network_configurations==configured);
  recovery.active_=ManagerUI::Job::None;
  recovery.background_tick();
  assert(!recovery.network_after_job_&&b.network_configurations==configured+1&&
         !strcmp(recovery.status_,"Network setup closed"));
  recovery.background_tick();
  assert(b.network_configurations==configured+1&&recovery.screen_==ManagerUI::Screen::Info);
  recovery.pending_valid_=true;
  strcpy(recovery.pending_.id,"accepted");
  recovery.install_task_={1,1,InstallPhase::Space,false};
  recovery.background_tick();
  assert(recovery.queued_==ManagerUI::Job::None);
  recovery.resume_install_=true;
  recovery.install_task_.device=2;
  recovery.background_tick();
  assert(recovery.install_binding_changed_&&recovery.queued_==ManagerUI::Job::None);
  recovery.resume_install_=true;
  recovery.install_task_.phase=InstallPhase::Cancelling;
  b.connected=false;
  recovery.background_tick();
  assert(recovery.queued_==ManagerUI::Job::Cancel&&recovery.cancel_pending_);
  recovery.screen_=ManagerUI::Screen::Transfer;
  assert(recovery.item_count()==2&&recovery.action(1)==ManagerUI::Action::Back);
  recovery.finished_=ManagerUI::Job::Cancel;recovery.queued_=ManagerUI::Job::None;
  recovery.reply_ok_=false;recovery.background_tick();
  assert(!recovery.cancel_pending_&&recovery.action(1)==ManagerUI::Action::Cancel);
  b.connected=true;
 }
 // Reopening a conversation restores a bounded results batch, without moving
 // the visible detail reader or its scroll position.
 columns.voice_view_=true;columns.screen_=ManagerUI::Screen::App;columns.reading_=true;columns.reading_offset_=2;
 voice.active_=voice.automatic_=true;voice.state_=VoiceSnapshot{};voice.state_.changed=100;voice.state_.generation=columns.view_generation_;voice.state_.results_changed=100;voice.state_.revision=10;voice.state_.restored=true;
 columns.voice_tick();assert(columns.screen_==ManagerUI::Screen::App&&columns.reading_&&columns.reading_offset_==2);
 voice.Close();b.connected=false;
 columns.voice_tick();assert(columns.screen_==ManagerUI::Screen::App&&columns.reading_&&columns.reading_offset_==2);
 b.connected=true;voice.active_=voice.automatic_=true;
 voice.state_.changed++;voice.state_.results_changed++;voice.state_.restored=true;
 columns.voice_tick();assert(columns.screen_==ManagerUI::Screen::App&&columns.reading_&&columns.reading_offset_==2);
 columns.open_navigation(); // Details and the reader are outside the column selector's scope.
 assert(columns.screen_==ManagerUI::Screen::App&&columns.reading_&&columns.reading_offset_==2);
 columns.reading_=false;columns.screen_=ManagerUI::Screen::Store;columns.completed_valid_=false;
 columns.result_origin_selected_=3;columns.pending_valid_=true;
 strcpy(columns.pending_.id,"accepted");columns.install_task_={1,1,InstallPhase::Waiting,false};
 columns.leave_results();
 assert(!columns.voice_view_&&columns.selected_==3&&columns.pending_valid_&&
        !strcmp(columns.pending_.id,"accepted")&&columns.install_task_.phase==InstallPhase::Waiting);
 columns.pending_valid_=false;
 columns.select_column(terminal::Column::Latest);
 // Starting conversation does not navigate or replace the visible column.
 voice.active_=voice.automatic_=false;columns.voice_edge(voice_input::Edge::Begin);assert(voice.Conversing()&&columns.column_==terminal::Column::Latest&&!columns.voice_view_);

}
''')
   binary=p/'test';compiler=os.environ.get('CXX') or shutil.which('c++')
   subprocess.run([compiler,'-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-g','-DXIAOKE_WIFI_STARTUP_SINGLE=1','-I'+str(p),'-I'+str(ROOT/'main/ui'),'-I'+str(ROOT/'main'),'-I'+str(ROOT/'main/manifest'),'-I'+str(ROOT/'main/app_manager'),'-I'+str(ROOT/'main/network'),*library_flags('cjson','cjson'),str(p/'manager.cpp'),str(p/'test.cc'),'-o',str(binary)],check=True)
   subprocess.run([str(binary)],check=True)
   # The same production poller also runs against two-key and dedicated-back
   # build profiles, including BOOT physically mapped to the old Back input.
   prefix=(p/'test.cc').read_text().split('int main(){')[0]
   (p/'keys.cc').write_text(prefix+r'''
int main(){
 auto &b=Board::GetInstance();b.connected=true;
 registry.count=1;strcpy(registry.apps[0].id,"local");
 AppManager manager;ManagerUI ui(&manager);ui.worker_mutex_=(void*)1;ui.access_=terminal::Access::Registered;
 ui.index_.count=3;for(int i=0;i<3;i++){snprintf(ui.index_.apps[i].id,64,"app%d",i);strcpy(ui.index_.apps[i].name,"App");}
 ui.screen_=ManagerUI::Screen::Store;ui.refresh_installed();
 constexpr bool swap=(XIAOKE_DEDICATED_BACK||XIAOKE_SELECTION_BACK)&&sizeof(XIAOKE_BACK_KEY_NAME)>1;
 const auto primary=swap?BoardButton::Back:BoardButton::Ok;
 const auto secondary=swap?BoardButton::Ok:BoardButton::Back;
 const auto tick=[&](BoardButton key,bool down,int64_t elapsed){now_us+=elapsed;b.levels[int(key)]=down;ui.poll_buttons();};
 if(XIAOKE_SELECTION_BACK){
  b.hint="Next: choose; confirm: open; hold confirm: return";
  tick(secondary,true,100000);tick(secondary,false,100000);assert(ui.selected_==1);
  tick(secondary,true,100000);tick(secondary,true,610000);assert(ui.screen_==ManagerUI::Screen::Navigation);
  tick(secondary,true,1000000);assert(ui.screen_==ManagerUI::Screen::Navigation);tick(secondary,false,100000);
  ui.screen_=ManagerUI::Screen::Store;ui.selected_=0;
 }else{
  b.edges[int(BoardButton::Down)]=true;tick(BoardButton::Down,true,100000);assert(ui.selected_==1);
  tick(BoardButton::Down,false,100000);
 }
 tick(primary,true,100000);tick(primary,false,100000);tick(primary,false,360000);assert(ui.screen_==ManagerUI::Screen::App);
 if(XIAOKE_SELECTION_BACK){
  tick(primary,true,100000);tick(primary,false,100000);tick(primary,true,100000);tick(primary,false,100000);
  assert(ui.screen_==ManagerUI::Screen::Store);
 }else{
  tick(secondary,true,100000);tick(secondary,false,100000);assert(ui.screen_==ManagerUI::Screen::Store);
  tick(secondary,true,100000);tick(secondary,true,610000);assert(ui.screen_==ManagerUI::Screen::Navigation);
  tick(secondary,false,100000);
 }
 // In a two-key detail or reader, long selector browses the current
 // view instead of opening a column chooser. Four-key arrows repeat without
 // trusting the BSP to generate repeat edges.
 if(XIAOKE_SELECTION_BACK){
  ui.screen_=ManagerUI::Screen::App;ui.selected_=0;
  strcpy(ui.detail_.description,"Application summary");
  tick(secondary,true,100000);tick(secondary,true,610000);tick(secondary,false,100000);assert(ui.screen_==ManagerUI::Screen::App&&ui.selected_==1);
  ui.reading_=true;ui.reading_offset_=0;tick(secondary,true,100000);tick(secondary,true,610000);tick(secondary,false,100000);assert(ui.reading_&&ui.reading_offset_==1);ui.reading_=false;
 }else{
  ui.screen_=ManagerUI::Screen::Store;ui.index_.count=8;ui.selected_=0;
  tick(BoardButton::Down,true,100000);assert(ui.selected_==1);tick(BoardButton::Down,true,419999);assert(ui.selected_==1);
  tick(BoardButton::Down,true,1);assert(ui.selected_==2);tick(BoardButton::Down,true,110000);assert(ui.selected_==3);tick(BoardButton::Down,false,100000);
 }
 tick(primary,true,100000);tick(primary,true,610000);assert(VoiceClient::Instance().Conversing());
 tick(primary,true,1000000);assert(VoiceClient::Instance().Conversing());tick(primary,false,100000);
 tick(primary,true,100000);tick(primary,true,610000);assert(!VoiceClient::Instance().Conversing());tick(primary,false,100000);
}
''')
   for dedicated,selection,confirm,back in [(0,1,'BOOT',''),(0,1,'','BOOT'),(1,0,'BOOT',''),(1,0,'','BOOT')]:
    with self.subTest(dedicated=dedicated,selection=selection,confirm=confirm,back=back):
     subprocess.run([compiler,'-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
      '-DXIAOKE_DEDICATED_BACK='+str(dedicated),'-DXIAOKE_SELECTION_BACK='+str(selection),
      '-DXIAOKE_CONFIRM_KEY_NAME="'+confirm+'"','-DXIAOKE_BACK_KEY_NAME="'+back+'"',
      '-I'+str(p),'-I'+str(ROOT/'main/ui'),'-I'+str(ROOT/'main'),'-I'+str(ROOT/'main/manifest'),
      '-I'+str(ROOT/'main/app_manager'),'-I'+str(ROOT/'main/network'),*library_flags('cjson','cjson'),str(p/'manager.cpp'),str(p/'keys.cc'),'-o',str(binary)],check=True)
     subprocess.run([str(binary)],check=True)


   (p/'three.cc').write_text(prefix+r''' 
int main(){
 auto &b=Board::GetInstance();b.connected=true;
 AppManager m;ManagerUI ui(&m);ui.worker_mutex_=(void*)1;ui.access_=terminal::Access::Registered;ui.network_was_up_=true;
 ui.screen_=ManagerUI::Screen::Store;ui.column_=terminal::Column::Latest;ui.index_.count=3;ui.selected_=1;
 const auto tick=[&](BoardButton key,bool down,int64_t elapsed){now_us+=elapsed;b.levels[int(key)]=down;ui.poll_buttons();};
 // BOOT is mapped to the BSP Back slot; the former confirm slot supplies the
 // missing direction. No input is counted twice or configured over another bus.
 tick(BoardButton::Ok,true,100000);tick(BoardButton::Ok,false,100000);assert(ui.selected_==1+XIAOKE_BACK_DIRECTION);
 tick(BoardButton::Ok,true,100000);tick(BoardButton::Ok,true,610000);
 assert(ui.screen_==ManagerUI::Screen::Navigation&&ui.column_==terminal::Column::Latest);
 tick(BoardButton::Ok,true,900000);assert(ui.screen_==ManagerUI::Screen::Navigation);tick(BoardButton::Ok,false,100000);
 ui.screen_=ManagerUI::Screen::App;ui.selected_=2;auto column=ui.column_;
 tick(BoardButton::Ok,true,100000);tick(BoardButton::Ok,true,610000);assert(ui.column_==column);tick(BoardButton::Ok,false,100000);
 tick(BoardButton::Back,true,100000);tick(BoardButton::Back,true,610000);assert(VoiceClient::Instance().Conversing());
 tick(BoardButton::Back,true,1000000);assert(VoiceClient::Instance().Conversing());tick(BoardButton::Back,false,100000);
 tick(BoardButton::Back,true,100000);tick(BoardButton::Back,true,610000);assert(!VoiceClient::Instance().Conversing());tick(BoardButton::Back,false,100000);
}
''')
   for direction in [-1,1]:
    subprocess.run([compiler,'-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
      '-DXIAOKE_BACK_DIRECTION='+str(direction),'-DXIAOKE_DEDICATED_BACK=1','-DXIAOKE_BACK_KEY_NAME="BOOT"',
      '-I'+str(p),'-I'+str(ROOT/'main/ui'),'-I'+str(ROOT/'main'),'-I'+str(ROOT/'main/manifest'),
      '-I'+str(ROOT/'main/app_manager'),'-I'+str(ROOT/'main/network'),*library_flags('cjson','cjson'),str(p/'manager.cpp'),str(p/'three.cc'),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)

   # Use the same board-specific defines as the firmware, then exercise the
   # production input paths with timestamped physical and touch events.
   bindings = {
    'esp32-c6-lcd-0.85': ('double', 'voice'),
    'atk-dnesp32s3-box0': ('hold',),
    'yunliao-s3': ('triple',),
    'lc-s3-wifi-1.54tft': ('runtime hold',),
    'zectrix-s3-epaper-4.2': ('directions',),
    'taiji-pi-s3': ('touch',),
    'freenove-esp32s3-display-2.8-lcd': ('touch hold',),
    'jiuchuan-s3': ('aux triple',),
    'esp32s3-korvo2-v3': ('SET',),
    'esp32-s3-rgb-matrix': ('no voice setup',),
   }
   cmake_source = (ROOT/'main/CMakeLists.txt').read_text()
   wifi_defines = cmake_source[
    cmake_source.index('file(READ "${WIFI_GESTURES_FILE}"'):
    cmake_source.index('file(GLOB BOARD_SRCS')]
   cmake_test = p/'wifi_defines.cmake'
   cmake_test.write_text(
    'cmake_minimum_required(VERSION 3.20)\n'
    f'set(WIFI_GESTURES_FILE "{ROOT / "catalog/wifi-startup-gestures.json"}")\n'
    f'foreach(BASE_BOARD_NAME {" ".join(bindings)})\n'
    'set(BOARD_COMPILE_DEFINITIONS "")\n' + wifi_defines +
    'file(APPEND "${CMAKE_CURRENT_LIST_DIR}/wifi-flags.tsv" '
    '"${BASE_BOARD_NAME}\\t${BOARD_COMPILE_DEFINITIONS}\\n")\nendforeach()\n')
   subprocess.run(['cmake', '-P', str(cmake_test)], check=True)
   wifi_flags = dict(line.split('\t', 1) for line in (p/'wifi-flags.tsv').read_text().splitlines())
   button_names = json.loads((ROOT/'catalog/button-names.json').read_text())['boards']
   (p/'wifi_keys.cc').write_text(prefix+r'''
int main(int argc, char **argv) {
  assert(argc==2);
  const std::string test=argv[1];
  auto &board=Board::GetInstance();
  AppManager manager;
  ManagerUI ui(&manager);
  ui.worker_mutex_=(void*)1;
  ui.refresh_installed();
  wifi_connecting=true;

  const auto level=[&](BoardButton key,bool down,int64_t elapsed) {
    now_us+=elapsed;
    board.levels[int(key)]=down;
    ui.poll_buttons();
  };
  const auto click=[&](BoardButton key) {
    level(key,true,40000);
    level(key,false,40000);
  };
  auto &requests=startup_wifi_requests;

  if (test=="double") {
    click(BoardButton::Ok);
    level(BoardButton::Ok,false,350000);
    assert(requests==0&&!ui.network_after_job_);
    ui.navigate(ManagerUI::Screen::Installed);
    click(BoardButton::Ok);
    click(BoardButton::Ok);
    assert(requests==1&&!ui.network_after_job_);
    wifi_connecting=false;
    click(BoardButton::Ok);
    click(BoardButton::Ok);
    assert(requests==1&&!ui.network_after_job_);
  } else if (test=="hold"||test=="runtime hold") {
    if (test=="runtime hold") {
      // The upstream BOOT owns both startup selection and runtime reset.
      click(BoardButton::Ok);
      level(BoardButton::Ok,false,350000);
      assert(requests==1);
      wifi_connecting=false;
    }
    const auto before=requests;
    level(BoardButton::Ok,true,40000);
    level(BoardButton::Ok,true,599999);
    assert(requests==before&&!ui.network_after_job_);
    level(BoardButton::Ok,true,1);
    assert(requests==before+int(test=="hold"));
    assert(ui.network_after_job_==(test=="runtime hold"));
    level(BoardButton::Ok,false,40000);
    assert(requests==before+int(test=="hold"));
  } else if (test=="triple"||test=="aux triple") {
    const auto key=test=="triple"?BoardButton::Ok:BoardButton::Left;
    click(key);
    click(key);
    level(key,false,350000);
    assert(requests==0&&!ui.network_after_job_);
    click(key);
    click(key);
    click(key);
    assert(requests==1&&!ui.network_after_job_);
    wifi_connecting=false;
    ui.access_=terminal::Access::Checking;
    click(key);
    click(key);
    click(key);
    assert(requests==1&&!ui.network_after_job_);
    ui.access_=terminal::Access::Offline;
    click(key);
    click(key);
    click(key);
    assert(requests==1&&ui.network_after_job_);
  } else if (test=="directions") {
    click(BoardButton::Up);
    assert(requests==1&&!ui.network_after_job_);
    click(BoardButton::Down);
    assert(requests==2&&!ui.network_after_job_);
    wifi_connecting=false;
    click(BoardButton::Down);
    assert(requests==2&&!ui.network_after_job_);
  } else if (test=="touch") {
    board.touch=true;
    ui.handle_pointer({base_ui::PointerAction::Tap,0,0,500000});
    assert(requests==0&&!ui.network_after_job_);
    ui.handle_pointer({base_ui::PointerAction::Tap,0,0,499999});
    assert(requests==1&&!ui.network_after_job_);
  } else if (test=="touch hold") {
    board.touch=true;
    wifi_connecting=false;
    const auto touch=[&](int64_t length) {
      auto down=ui.pointer_.Update({4,4,true},now_us,true);
      assert(down.action==base_ui::PointerAction::None);
      now_us+=length;
      ui.handle_pointer(ui.pointer_.Update({4,4,false},now_us,true));
    };
    touch(3000000);
    assert(!ui.network_after_job_);
    touch(3000001);
    assert(ui.network_after_job_);
  } else if (test=="SET") {
    board.startup_wifi_gesture=true;
    ui.poll_buttons();
    assert(requests==1&&!ui.network_after_job_);
    click(BoardButton::Back);
    assert(requests==2&&!ui.network_after_job_);
    wifi_connecting=false;
    board.startup_wifi_gesture=true;
    ui.poll_buttons();
    assert(requests==2&&!ui.network_after_job_);
    click(BoardButton::Back);
    assert(requests==2&&ui.network_after_job_);
  } else if (test=="voice"||test=="no voice setup") {
    board.connected=true;
    ui.access_=terminal::Access::Registered;
    VoiceClient::Instance().ToggleConversation();
    next_voice_action="network";
    ui.voice_tick();
    assert(ui.network_after_job_==(test=="voice"));
  } else {
    assert(false);
  }
}
''')
   for board, cases in bindings.items():
    with self.subTest(board=board):
     button = button_names[board]
     policy_flags = ['-D'+flag for flag in wifi_flags[board].split(';') if flag]
     if button['dedicated_back']:
      policy_flags.append('-DXIAOKE_DEDICATED_BACK=1')
     if button['selection_back']:
      policy_flags.append('-DXIAOKE_SELECTION_BACK=1')
     if button['back_direction']:
      policy_flags.append(f'-DXIAOKE_BACK_DIRECTION={button["back_direction"]}')
     for role in ('confirm','back'):
      policy_flags.append(f'-DXIAOKE_{role.upper()}_KEY_NAME="{button["labels"][role]}"')
     subprocess.run([
      compiler, '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
      *policy_flags, '-I'+str(p), '-I'+str(ROOT/'main/ui'), '-I'+str(ROOT/'main'),
      '-I'+str(ROOT/'main/manifest'), '-I'+str(ROOT/'main/app_manager'), '-I'+str(ROOT/'main/network'),
      *library_flags('cjson','cjson'), str(p/'manager.cpp'), str(p/'wifi_keys.cc'), '-o', str(binary),
     ],check=True)
     for case in cases:
      subprocess.run([str(binary), case],check=True)

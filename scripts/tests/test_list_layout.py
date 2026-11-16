"""Render production menus/messages on all published board surfaces."""
from pathlib import Path
import json,os,shlex,subprocess,tempfile,unittest
ROOT=Path(__file__).resolve().parents[2]
class ListLayoutTest(unittest.TestCase):
 def test_all_boards_utf8_row_bounds_and_vertical_centers(self):
  adapters=json.loads((ROOT/'main/boards/adapters.json').read_text());cases=[]
  for v in json.loads((ROOT/'catalog/base-boards.json').read_text())['variants']:
   port=json.loads((ROOT/'main/boards'/adapters[v['name']]['directory']/'port.json').read_text());screen={**port['screen'],**port.get('screen_variants',{}).get(v['name'],{})}
   cases.append('Surface{'+','.join(map(str,[screen['width'],screen['height'],int(screen.get('round',False)),int('touch'in port['controls'].get('navigation',[])),screen.get('safe_inset_px',0),int(screen['driver'] not in {'ssd1681','epaper','uc-like-native-2683'})]))+'}')
  self.assertEqual(len(cases),len(adapters))
  statuses=[]
  for locale in ('zh-CN','en','ja'):
   strings=json.loads((ROOT/'i18n/locales'/f'{locale}.json').read_text())['ui']
   statuses.append(strings['Downloading / verifying'])
   for stage in ('Verify package','Writing app'):
    statuses.extend(f'{strings[stage]} {percent}%' for percent in (0,42,100))
  with tempfile.TemporaryDirectory()as folder:
   p=Path(folder)
   (p/'i18n_strings.h').write_text('#pragma once\ninline const char* i18n_text(const char*s){return s;}\ninline const char* i18n_compact(const char*s){return s;}\n')
   (p/'esp_timer.h').write_text('#pragma once\n#include <cstdint>\ninline int64_t test_time=0;\ninline int64_t esp_timer_get_time(){return test_time;}\n')
   (p/'board.h').write_text(r'''#pragma once
#include <cassert>
#include <tuple>
#include <string>
#include <vector>
#include "heading.hpp"
#include "text_metrics.hpp"
struct Draw {int x,y,width,height;std::string text;};
struct Shape {int x,y,width,height;unsigned color;};
struct BoardPointer {int x=0,y=0;bool down=false;};
class Board{public:
 static Board&GetInstance(){static Board b;return b;}
 const char*name()const{return "test";}
 const char*PrimaryControlLabel()const{return nullptr;}
 const char*NextControlLabel()const{return nullptr;}
 int w=160,h=80,inset=0;bool pointer=false,round=false,animated=true;std::string hint="上下键选择；确认键打开；长按确认返回";std::vector<Draw>draws;
 std::vector<Shape> rects,rounded,rings;
 int DisplayWidth()const{return w;}int DisplayHeight()const{return h;}
 bool RoundDisplay()const{return round;}bool HasPointer()const{return pointer;}
 bool HasPhysicalColumnGesture()const{return true;}
 int DisplaySafeInset()const{return inset;}bool MonochromeDisplay()const{return h<=64;}
 bool AllowsTextAnimation()const{return animated;}
 const char*PhysicalNavigationHint()const{return hint.c_str();}
 void DisplayClear(unsigned){draws.clear();rects.clear();rounded.clear();rings.clear();}void DisplayFlush(){}
 void DisplayRect(int x,int y,int w,int h,unsigned c){rects.push_back({x,y,w,h,c});}
 void DisplayRoundedRect(int x,int y,int w,int h,int,unsigned c,unsigned){rounded.push_back({x,y,w,h,c});}
 void DisplayProgressRing(int x,int y,int d,int,unsigned c,unsigned,unsigned){rings.push_back({x,y,d,d,c});}
 void DisplayFlushRows(int,int){}
 void DisplayHeading(int x,int y,const char*t,unsigned,unsigned,int size){
  if(!*t)return;
  int width=0;for(const char*p=t;*p;)width+=heading_font::advance(text_metrics::next(p),size);
  const int height=heading_font::height(size);
  assert(x>=0&&x+width<=w&&y>=0&&y+height<=h);
  draws.push_back({x,y,width,height,t});
 }
 void DisplayTextClipped(int x,int y,const char*t,unsigned,int left,int right,int top=0,int bottom=0x7fffffff){
  (void)top;(void)bottom;
  int glyph=text_metrics::height(t),width=text_metrics::width(t);
  int start=std::max(x,left),end=std::min(x+width,right);assert(start>=0&&end<=w&&y>=0&&y+glyph<=h);
  if(start<end)draws.push_back({start,y,end-start,glyph,t});
 }
 void DisplayText(int x,int y,const char*t,unsigned,int scale){
  if(!*t)return;int glyph=text_metrics::height(t),width=text_metrics::width(t);
  assert(x>=0&&x+width*scale<=w);assert(y>=0&&y+glyph*scale<=h);
  draws.push_back({x,y,width*scale,glyph*scale,t});
 }
};
''')
   code=r'''
#include "list_renderer.hpp"
#include "pointer_gestures.hpp"
#include "wifi_keyboard_view.hpp"
struct Surface{int w,h,round,pointer,inset;int animated=1;};
void check(const Board&b){for(size_t i=1;i<b.draws.size();++i)if(b.h<=80&&b.draws[i-1].x+b.draws[i-1].width>b.draws[i].x&&b.draws[i].x+b.draws[i].width>b.draws[i-1].x)assert(b.draws[i-1].y+b.draws[i-1].height<=b.draws[i].y);}
void gaps(const Board& b,int x,int top,int height,bool app=false){
 std::vector<Draw> lines;for(auto d:b.draws)if(d.x==x&&d.y>=top&&d.y+d.height<=top+height)lines.push_back(d);
 assert(!lines.empty());int previous=top,minimum=height,maximum=0;
 if(app)for(size_t i=1;i<lines.size();++i)if(lines[i].height<12){
  lines[i].y-=(12-lines[i].height)/2;lines[i].height=12;
 }
 for(auto d:lines){int gap=d.y-previous;assert(gap>=0);minimum=std::min(minimum,gap);maximum=std::max(maximum,gap);previous=d.y+d.height;}
 int tail=top+height-previous;
 if(app && lines.size()>=2){int outer=lines[0].y-top,inner=lines[1].y-lines[0].y-lines[0].height;assert(abs(outer-tail)<=1);assert(inner<=3);for(size_t i=2;i<lines.size();++i)assert(lines[i].y-lines[i-1].y-lines[i-1].height==2);return;}
 minimum=std::min(minimum,tail);maximum=std::max(maximum,tail);assert(maximum-minimum<=1);
}
int main(){
 for (const bool saved : {false, true}) {
  Board b;b.w=240;b.h=135;
  cardputer_setup::Setup setup;
  const auto contains=[&](const char *part) {
   return std::any_of(b.draws.begin(),b.draws.end(),[&](const auto& d){return d.text.find(part)!=std::string::npos;});
  };
  const auto draw=[&](const auto& networks,bool complete=true,bool failed=false){
   base_ui::reset_text_pages();
   cardputer_setup::Draw(b,setup,networks,complete,failed,"Xiaozhi-1234","Connect your phone");
  };
  std::vector<cardputer_setup::Network> networks;
  draw(networks);
  assert(contains("Xiaozhi-1234")&&contains("192.168.4.1")&&contains("W scans"));
  setup.page=saved?cardputer_setup::Page::Saved:cardputer_setup::Page::Scan;
  if(!saved){draw(networks,false);assert(contains("Scanning Wi-Fi"));}
  draw(networks);
  assert(contains("No Wi-Fi networks"));
  networks={{"Network one",true},{"Network two",false},{"Network three",true},
            {"Network four",true},{"End of list",true}};
  setup.selected=4;
  draw(networks);
  assert(contains("End of list")&&!contains("Network one")&&!contains("Delete: return"));
  assert(contains(saved?"Del":"W"));
  assert(std::count_if(b.rounded.begin(),b.rounded.end(),[&](const auto& rect){
   return rect.color==base_ui::display_palette(b).selected;
  })==1);
  setup.ssid="Selected network";
  setup.password="never draw this";
  for(auto page:{cardputer_setup::Page::Manual,cardputer_setup::Page::Password,
                cardputer_setup::Page::Connecting,cardputer_setup::Page::Failed,
                cardputer_setup::Page::Success}){
   setup.page=page;
   draw(networks);
   assert(contains("Selected network")&&!contains("never draw this"));
   if(setup.Editing())assert(contains("****"));
   if(page==cardputer_setup::Page::Failed){
    assert(contains("Connection failed"));
    draw(networks,true,true);
    assert(contains("Cannot save network"));
   }
  }
 }
 for(const auto& [w,h,top] : {std::tuple{320,240,60}, {480,320,60}, {1024,600,76}}){
  Board b;b.w=w;b.h=h;b.pointer=true;
  const auto t=base_ui::layout(b).type();
  for(const char* status : {"Offline: installed apps","Listening...","Thinking...","Speaking...","Removed"}){
   const auto l=base_ui::catalog_layout(base_ui::layout(b),b,false,status,true);
   const auto first=l.item_box(0,3,false,true);
   assert(first.y==top);
   assert(base_ui::list_heading_height(l.height,t.title,t.gap)+t.gap+
          base_ui::styled_height(t.caption)<=first.y);
  }
 }
 for(const auto& [w,h,height] : {std::tuple{128,64,18}, {128,128,16}, {160,80,16},
                                 {240,135,16}, {320,172,36}, {400,300,52}}){
  Board b;b.w=w;b.h=h;
  for(const char* status : {static_cast<const char*>(nullptr),"Offline"}){
   const auto l=base_ui::catalog_layout(base_ui::layout(b),b,false,status,true);
   const auto first=l.item_box(0,3,b.MonochromeDisplay(),false);
   assert(first.height==height);
   for(int i=0;i<l.capacity();++i){
    const auto card=l.item_box(i,l.capacity(),b.MonochromeDisplay(),false);
    assert(card.height==height);
    assert(l.row_at(card.x+card.width/2,card.y+card.height/2,0,l.capacity(),b.MonochromeDisplay(),false)==i);
   }
  }
 }
 for(const auto& [w,h,round,gap] : {std::tuple{320,480,false,6}, {368,448,false,12},
                                   {466,466,true,6}, {480,480,true,6},
                                   {800,800,true,16}, {1024,600,false,16}}){
  Board b;b.w=w;b.h=h;b.round=round;b.pointer=true;
  const auto l=base_ui::layout(b);
  const auto check_gap=[expected_gap=gap](const auto& first,const auto& second){
   assert(first.y==second.y&&first.height==second.height);
   assert(second.x-first.x-first.width==expected_gap);
  };
  check_gap(base_ui::action_box(l,0,2,true),base_ui::action_box(l,1,2,true));
  check_gap(base_ui::remove_action_box(l,0),base_ui::remove_action_box(l,1));
 }
 for(const auto& surface : {Surface{135,240,0,0,0}, Surface{172,640,0,1,0},
                           Surface{466,466,1,0,56}}){
  Board b;b.w=surface.w;b.h=surface.h;b.round=surface.round;b.pointer=surface.pointer;b.inset=surface.inset;
  const auto l=base_ui::catalog_layout(base_ui::layout(b),b,false,nullptr,true);
  const auto heading=surface.round?22:16;
  base_ui::render(b,"小壳","",0,3,0,[](int,base_ui::Row*r){strcpy(r->title,"离线时钟");},
                  false,3,true,1,true,nullptr,false,nullptr,&l);
  assert(b.draws.front().text=="小壳"&&b.draws.front().height==heading_font::height(heading));
  if(surface.round){
   assert(l.columns==2&&l.type().body==16&&l.type().caption==14);
   const auto first=l.item_box(0,3,false,false),next=l.item_box(1,3,false,false),below=l.item_box(2,3,false,false);
   assert(first.y==next.y&&first.x==below.x&&first.width==below.width);
  }
 }
 {Board b;b.w=b.h=466;b.round=true;b.inset=56;
  const auto l=base_ui::catalog_layout(base_ui::layout(b),b,false,nullptr,true);
  base_ui::render(b,"小壳","",0,2,0,[](int i,base_ui::Row*r){
   strcpy(r->title,i==0?"暂无已安装应用":"连接Wi-Fi");
   r->placeholder=i==0;r->interactive=i!=0;
  },false,0,true,0,true,nullptr,false,nullptr,&l);
  const auto caption=std::find_if(b.draws.begin(),b.draws.end(),
      [](const Draw& d){return d.text=="暂无已安装应用";});
  assert(caption!=b.draws.end()&&caption->height==heading_font::height(16));
 }
 {const auto l=base_ui::layout(128,128,false,false);
  const auto box=base_ui::action_box(l,0,3);
  assert(box.y==102&&box.height==24);
 }
 {Board b;b.w=b.h=64;
  const auto l=base_ui::layout(b);
  base_ui::ActionLabel actions[]={{"重试"},{"取消"},{"清理"},{"返回"}};
  const auto box=[&](int i){return base_ui::action_box(l,i,4);};
  assert(box(0).y==box(1).y&&box(2).y==box(3).y&&box(0).y+box(0).height<box(2).y);
  const int size=base_ui::action_row_caption(actions,4,l.type().caption,box);
  assert(size==12);
  for(int i=0;i<4;++i){
   const auto fit=base_ui::action_label_fit(box(i),actions[i].text,size);
   assert(fit.fits&&!strcmp(fit.text,actions[i].text));
  }
 }
 for(int height:{128,160}){
  Board b;b.w=128;b.h=height;
  const auto l=base_ui::catalog_layout(base_ui::layout(b),b,false,height==160?"离线可用":nullptr,true);
  const auto first=l.item_box(0,l.capacity(),false,false);
  assert(first.x==2&&first.y==(height==128?18:32)&&first.height==(height==128?16:30));
 }
 {Board b;b.w=240;b.h=240;
  base_ui::ActionLabel actions[]={{"连接Wi-Fi"}};
  const int preferred=base_ui::styled_width(actions[0].text,14);
  const base_ui::Box box{25,100,preferred+2,32};
  assert(base_ui::action_row_caption(actions,1,14,[&](int){return box;})==14);
  base_ui::draw_action(b,box,actions[0],true,false,base_ui::display_palette(b),false,14);
  const auto& label=b.draws.back();
  assert(label.text==actions[0].text&&label.x>=box.x&&label.x+label.width<=box.x+box.width);
  assert(label.y>=box.y&&label.y+label.height<=box.y+box.height);
 }
 {Board b;b.w=b.h=64;
  const auto l=base_ui::catalog_layout(base_ui::layout(b),b,false,"离线可用");
  assert(l.capacity()==2);
  const auto first=l.cell(0),second=l.cell(1);
  assert(first.x==2&&first.y==18&&first.width==60&&first.height-l.row_gap==18);
  assert(second.x==2&&second.y==38&&second.width==60);
  assert(l.row_at(12,second.y,0,3,false,false)==1);
  assert(l.row_at(12,36,0,3,false,false)==-1);
  const auto final_card=l.card_box(0,1);
  assert(final_card.x==2&&final_card.y==18&&final_card.height==16);
  base_ui::render(b,"小壳","",0,3,0,[](int i,base_ui::Row*r){
    strcpy(r->title,i==0?"小智 AI":"贪吃蛇");strcpy(r->subtitle,"摘要");r->selected=i==0;
  },false,3,true,1,true,nullptr,false,"离线可用",&l);
  assert(b.draws.size()==3&&b.draws[0].text=="离线可用"&&b.draws[1].text=="小智 AI"&&b.draws[2].text=="贪吃蛇");
  for(const auto& data : {std::tuple<int,int,int,const char*>{2,2,1,""},
                         {8,9,1,"1/5"}, {1,9,9,"5/5"}}){
   const auto [count,hub_total,position,page]=data;
   base_ui::render(b,"Mine","",0,count,0,[](int index,base_ui::Row*r){
     strcpy(r->title,index?"Clock":"Client");r->selected=index==0;
   },false,hub_total,true,position,true,nullptr,false,nullptr,&l,8);
   assert(b.draws.size()==size_t(1+std::min(count,l.capacity())+(*page!=0)));
   if(*page)assert(b.draws[1].text==page);
  }
 }
 {Board b;b.w=240;b.h=240;b.pointer=true;
  const auto l=base_ui::catalog_layout(base_ui::layout(b),b,true,nullptr);
  assert(l.columns==3&&l.cell(0).x==8&&l.cell(0).y==30&&l.cell(0).width==69);
  const auto offline=base_ui::catalog_layout(base_ui::layout(b),b,false,"Offline",true);
  const auto menu=base_ui::touch_menu_box(offline,"Views");
  assert(menu.y+menu.height<offline.y+offline.items.header);
  assert(menu.contains(menu.x,menu.y)&&!menu.contains(menu.x,menu.y+menu.height));
 }
 {Board b;b.w=800;b.h=480;
  const auto l=base_ui::catalog_layout(base_ui::layout(b),b,false,nullptr,true);
  assert(l.columns>=2&&l.capacity()>2*l.columns);
  base_ui::render(b,"Home","",0,2*l.columns,0,[&](int i,base_ui::Row*r){
   if(i<l.columns){strcpy(r->title,"App");return;}
   if(i==2*l.columns-1){strcpy(r->title,"Back");return;}
   strcpy(r->title,"Registration");strcpy(r->subtitle,"Registered");r->interactive=false;
  },false,-1,true,-1,true,nullptr,false,nullptr,&l);
  const auto fields=l.card_box(l.columns,2*l.columns);
  const auto back=l.card_box(2*l.columns-1,2*l.columns);
  assert(fields.y==back.y);
  for(const auto& d:b.draws)if(d.text=="Registration"||d.text=="Registered"||d.text=="Back")
   assert(d.y>=fields.y&&d.y+d.height<=fields.y+fields.height);
 }
 for(int side : {160,240,360,466}) {
  Board b;b.w=b.h=side;b.pointer=true;b.round=true;
  const auto online=base_ui::catalog_layout(base_ui::layout(b),b,false,nullptr,true,true);
  const auto offline=base_ui::catalog_layout(base_ui::layout(b),b,false,"Offline",true,false);
  const auto empty=base_ui::catalog_layout(base_ui::layout(b),b,false,nullptr,true,false);
  const auto height=online.item_box(0,online.capacity(),false,true).height;
  for(const auto& view : {online,offline,empty}) {
   for(int i=0;i<view.capacity();++i) {
    const auto card=view.item_box(i,view.capacity(),false,true);
    assert(card.height==height);
    assert(view.row_at(card.x+card.width/2,card.y+card.height/2,0,view.capacity(),false,true)==i);
   }
  }
 }
 for(bool animated:{false,true}){
  Board b;b.w=animated?64:296;b.h=animated?64:128;b.animated=animated;
  const char* notice=animated?nullptr:"Offline. Open installed apps or return to network setup to connect again.";
  const auto l=base_ui::catalog_layout(base_ui::layout(b),b,false,notice,true);
  base_ui::render(b,"小壳","",0,2,0,[](int i,base_ui::Row*r){
   strcpy(r->title,i==0?"基座版本":"网络");
   strcpy(r->subtitle,i==0?"2.5.3":"已连接");
   r->interactive=false;r->selected=i==0;
  },false,0,true,0,true,nullptr,false,notice,&l);
  if(animated){
   bool version=false,network=false;
   for(const auto& line:base_ui::line_marquees){
    version|=std::string(line.text)=="基座版本: 2.5.3";
    network|=std::string(line.text)=="网络: 已连接";
   }
   assert(version&&network);
   test_time+=10000000;
   assert(base_ui::animate_footer(b));
  }else{
   bool version=false,network=false;
   std::string shown_notice;
   for(const auto& draw:b.draws){
    version|=draw.text=="2.5.3";network|=draw.text=="已连接";
    if(draw.y>=16&&draw.y+draw.height<=l.items.header)shown_notice+=draw.text;
   }
   assert(version&&network&&shown_notice==notice);
  }
 }
 {Board b;b.w=b.h=160;b.round=true;
  const auto l=base_ui::catalog_layout(base_ui::layout(b),b,false,nullptr,true);
  base_ui::render(b,"小壳","",0,2,0,[](int i,base_ui::Row*r){
   strcpy(r->title,i==0?"暂无已安装应用":"返回");
   r->interactive=i!=0;r->placeholder=i==0;
  },false,0,true,0,true,nullptr,false,nullptr,&l);
  bool centered=false;
  for(const auto& draw:b.draws)if(draw.text=="暂无已安装应用")
   centered=abs(2*draw.x+draw.width-b.w)<=1;
  assert(centered);
 }
 {Board b;b.w=128;b.h=32;
  const auto l=base_ui::catalog_layout(base_ui::layout(b),b,false,nullptr);
  assert(l.capacity()==1&&l.cell(0).y==16);
  base_ui::render(b,"小壳","",1,3,1,[](int,base_ui::Row*r){
    strcpy(r->title,"贪吃蛇");r->selected=true;
  },false,3,true,2,true,nullptr,false,nullptr,&l);
  bool page=false,app=false;
  for(const auto& draw:b.draws){page|=draw.text=="2/3";app|=draw.text=="贪吃蛇"&&draw.y>=16;}
  assert(page&&app);
 }
 {Board b;b.w=800;b.h=480;b.pointer=true;
  const auto l=base_ui::layout(b);
  const auto first=base_ui::action_box(l,0,3,true,true);
  assert(first.x==486&&first.y==84&&first.width==94&&first.height==48);
 }
 {Board b;b.w=1024;b.h=600;b.pointer=true;
  const auto l=base_ui::layout(b);
  const auto first=base_ui::action_box(l,0,2,true);
  const auto back=base_ui::action_box(l,1,2,true);
  assert(first.x==16&&first.y==544&&first.width==488&&first.height==48);
  assert(back.x==520&&back.y==first.y&&back.width==first.width&&back.height==first.height);
  const auto wide=base_ui::action_box(l,0,4,true,true);
  assert(wide.x==621&&wide.y==84&&wide.width==85&&wide.height==48);
 }
 for(int h:{32,64}){
  const auto l=base_ui::layout(h==32?128:64,h,false,false);
  const auto first=base_ui::action_box(l,0,2),last=base_ui::action_box(l,1,2);
  assert(first.x==2&&last.x+last.width==l.width-2);
  assert(first.y==(h==32?16:46)&&first.y==last.y);
  assert(last.x-first.x-first.width==(h==32?1:2));
 }
 {Board b;b.w=b.h=128;
  base_ui::ActionLabel buttons[2];
  strcpy(buttons[0].text,"检查登记");strcpy(buttons[1].text,"返回");
  base_ui::render_actions(b,"登记设备","123456","社区 → 我的设备 → 添加设备",
                          "检查登记中…",buttons,2,0,false,false,nullptr,-1,
                          nullptr,0,false,nullptr,false,nullptr,
                          nullptr,false,true);
  std::string shown;
  for(const auto& draw:b.draws)shown+=draw.text;
  assert(shown.find("123456")!=std::string::npos&&shown.find("添加设备")!=std::string::npos);
 }
 {Board b;b.w=b.h=240;b.round=true;
  const auto l=base_ui::layout(b);
  const auto first=base_ui::action_box(l,0,2),last=base_ui::action_box(l,1,2);
  assert(first.x==38&&last.x+last.width==202);
  assert(first.y==178&&first.y==last.y&&first.height==24);
  base_ui::ActionLabel buttons[]={{"Retry"},{"Cancel"}};
  base_ui::render_actions(b,"Register","123456",nullptr,nullptr,buttons,2,0,false);
  bool code=false;
  for(const auto& d:b.draws) {
   if(d.text==b.hint)assert(d.y>=first.y+first.height);
   if(d.text=="123456")code=d.y+d.height<=first.y;
  }
  assert(code);
 }
 {Board b;b.w=480;b.h=320;b.pointer=true;
  base_ui::InfoField fields[]={{"Base","2.5.3"},{"Network","Connected"}};
  base_ui::ActionLabel actions[]={{"Back"}};
  base_ui::render_actions(b,"System information",nullptr,nullptr,nullptr,actions,1,-1,
                          false,false,nullptr,-1,fields,2);
  int values=0;
  for(const auto& d:b.draws)if(d.text=="2.5.3"||d.text=="Connected"){
   assert(d.height==heading_font::height(16));
   ++values;
  }
  assert(values==2);
 }
 for(const int w:{320,480}){
  Board b;b.w=w;b.h=w==320?240:320;
  const auto l=base_ui::layout(b);
  base_ui::ActionLabel actions[]={{"重试下载"},{"取消安装"},{"选择清理应用"},{"返回"}};
  const int size=base_ui::action_row_caption(actions,4,l.type().caption,
         [&](int i){return base_ui::action_box(l,i,4);});
  assert(w==320?size<=12:size==l.type().caption);
  for(int i=0;i<4;++i)assert(base_ui::action_label_fit(base_ui::action_box(l,i,4),actions[i].text,size).fits);
  base_ui::render_actions(b,"安装暂停","App",nullptr,nullptr,actions,4,0,false);
  int labels=0;
  for(const auto& d:b.draws)for(const auto& action:actions)if(d.text==action.text){
   assert(d.height==(size==12?text_metrics::height(action.text):heading_font::height(size)));
   ++labels;
  }
  assert(labels==4);
 }
 for(const int w:{480,800}){
  Board b;b.w=w;b.h=w==480?320:480;b.pointer=true;
  const auto l=base_ui::layout(b);
  base_ui::ActionLabel actions[]={{"Open"},{"Remove"}};
  const auto link=base_ui::detail_reader_box(l,2,"v2.5.3",false,true,"Details");
  base_ui::render_actions(b,"Client","v2.5.3","Summary",nullptr,actions,2,-1,false,
                          true,nullptr,-1,nullptr,0,false,nullptr,false,
                          nullptr,"Details",true);
  bool rendered=false;
  for(const auto& d:b.draws)if(d.text=="Details") {
   rendered=link.contains(d.x,d.y)&&link.contains(d.x+d.width-1,d.y+d.height-1);
   assert(d.height==heading_font::height(l.type().caption));
  }
  assert(rendered);
  base_ui::render_actions(b,"Register","123456","Community",nullptr,actions,2,0,false,
                          false,nullptr,-1,nullptr,0,false,nullptr,false,
                          nullptr,nullptr,false,true);
  bool code=false,guide=false;
  for(const auto& d:b.draws) {
   if(d.text=="123456") {
    code=true;
    assert(d.height==heading_font::height(l.type().title));
    assert(abs(2*d.x+d.width-b.w)<=1);
   }
   if(d.text=="Community")guide=code&&d.height==heading_font::height(l.type().body);
  }
  assert(code&&guide);
 }
 for(auto s:{__SURFACES__}){
  Board b;b.w=s.w;b.h=s.h;b.round=s.round;b.pointer=s.pointer;b.inset=s.inset;b.animated=s.animated;
  auto l=base_ui::layout(b);assert(l.items.header+l.items.count*l.items.row+l.items.footer==l.height);
  if (b.pointer) {
   using base_ui::PointerAction;
   const auto back=base_ui::message_back_box(l);
   const int right=back.x+back.width,bottom=back.y+back.height;
   const int mid_x=back.x+back.width/2,mid_y=back.y+back.height/2;
   assert(back.width>0&&back.height>0);
   assert(base_ui::provisioning_back({PointerAction::Back,0,0},back));
   assert(!base_ui::provisioning_back({PointerAction::Next,mid_x,mid_y},back));
   assert(!base_ui::provisioning_back({PointerAction::Settings,mid_x,mid_y},back));
   for(const auto &point:{std::pair{back.x,mid_y},{right-1,mid_y},{mid_x,back.y},{mid_x,bottom-1}})
    assert(base_ui::provisioning_back({PointerAction::Tap,point.first,point.second},back));
   for(const auto &point:{std::pair{back.x-1,mid_y},{right,mid_y},{mid_x,back.y-1},{mid_x,bottom}})
    assert(!base_ui::provisioning_back({PointerAction::Tap,point.first,point.second},back));
   const int pages=base_ui::wifi_setup(b,"XiaoKe-1234","Connect your phone","",true,0,false);
   for(int part=0;part<pages;++part){
    base_ui::wifi_setup(b,"XiaoKe-1234","Connect your phone","",true,part,true);
    auto label=std::find_if(b.draws.begin(),b.draws.end(),[](const Draw &draw){return draw.text=="BACK";});
    assert(label!=b.draws.end());
    assert(back.contains(label->x,label->y));
    assert(back.contains(label->x+label->width-1,label->y+label->height-1));
   }
  }
  for(bool navigation:{false,true})for(bool notice:{false,true}){
   const auto catalog=base_ui::catalog_layout(l,b,navigation,notice ? "Offline" : nullptr);
   assert(catalog.items.footer>=0);
  }
  for(int i=0;i<l.capacity();++i){
   auto cell=l.item_box(i,l.capacity(),b.MonochromeDisplay(),b.pointer);
   assert(l.row_at(cell.x,cell.y,2,l.capacity()+2,b.MonochromeDisplay(),b.pointer)==i+2);
   assert(l.row_at(cell.x+cell.width-1,cell.y+cell.height-1,2,l.capacity()+2,b.MonochromeDisplay(),b.pointer)==i+2);
  }
  for(int focus:{0,1}){
   base_ui::ActionLabel buttons[]={{"Retry"},{"Cancel"}};
   base_ui::render_actions(b,"Installing","App",nullptr,"42%",buttons,2,focus,false,false,nullptr,42);
   check(b);
   int appearances=0;
   for(const auto &d:b.draws)if(d.text.find("42%")!=std::string::npos)++appearances;
   assert(appearances==1);
   if(!b.rings.empty()){
    assert(b.rings.size()==1);
    const auto ring=b.rings.front();
    assert(abs(2*ring.x+ring.width-(2*l.x+l.width))<=1);
    assert(ring.y>=l.y+l.items.header);
    for(const auto& d:b.draws)if(d.text=="App"||d.text=="42%"){
     if(d.text=="App")assert(d.y>=ring.y+ring.height);
     else assert(d.y>=ring.y&&d.y+d.height<=ring.y+ring.height);
      assert(d.y+d.height<=base_ui::action_box(l,0,2,b.pointer&&b.round).y);
     assert(abs(2*d.x+d.width-(2*l.x+l.width))<=1);
    }
   }
   for(int i=0;i<2;++i){
    const bool footer=b.pointer&&b.round;
    auto box=base_ui::action_box(l,i,2,footer);
    assert(box.y==base_ui::action_box(l,1-i,2,footer).y);
    assert(!box.contains(base_ui::action_box(l,1-i,2,footer).x,box.y));
    bool shown=false;for(auto&d:b.draws)if(d.text==buttons[i].text)shown|=box.contains(d.x,d.y);
    if(!shown)fprintf(stderr,"Missing action %s on %dx%d in a %dx%d box\n",buttons[i].text,s.w,s.h,box.width,box.height);
    assert(shown);
   }
   for(const char* phase:{__STATUSES__}){
    base_ui::render_actions(b,"Installing","Element Atlas",nullptr,phase,buttons,2,focus,false);
    check(b);
   }
  }
  for(const char*name:{"Xiaozhi","中文应用","日本語アプリ"}){
   b.hint=std::string(name)=="Xiaozhi"?"Up/down: choose; confirm: open; hold confirm: return":std::string(name)=="日本語アプリ"?"上下で選択、決定で開く、確認キーを長押しして戻る":"上下键选择；确认键打开；长按确认返回";
   l=base_ui::layout(b);std::string expected_hint=base_ui::navigation_hint(b,false);
   base_ui::render(b,"小壳","",0,8,0,[&](int,base_ui::Row*r){snprintf(r->title,sizeof(r->title),"%s",name);snprintf(r->subtitle,sizeof(r->subtitle),"v2.5.3 / 已安装");r->selected=true;});check(b);
   const bool cards=l.draws_cards(b.MonochromeDisplay());
   const auto row=cards?l.item_box(0,8,b.MonochromeDisplay(),b.pointer):l.cell(0);
   gaps(b,row.x+(cards?l.spacing():5),row.y+(cards?0:1),row.height-(cards?0:2),true);
   if(!b.animated){std::string shown;for(auto &d:b.draws)if(d.y>=l.y+l.height-l.items.footer)shown+=d.text;assert(shown==expected_hint);assert(!base_ui::animate_footer(b));}
   for(int frame=0;frame<64;++frame){
    b.draws.clear();test_time+=100000;base_ui::animate_footer(b);
    for(auto &d:b.draws){assert(d.x>=l.x&&d.x+d.width<=l.x+l.width);assert(d.y>=l.y&&d.y+d.height<=l.y+l.height);}
   }
   base_ui::message(b,"连接Wi-Fi","连接中…","","","");check(b);
   base_ui::message(b,"网络设置","XiaoKe-1234","192.168.4.1","请用手机连接热点","返回：离线使用");check(b);
   for(const char*label:{"打开","安装应用","移除"}){
    base_ui::ActionLabel button;
    strcpy(button.text,label);
    base_ui::render_actions(b,name,nullptr,"应用简介与版本信息","",&button,1,0,false,true,b.HasPointer()&&l.width>=96?"收藏":nullptr);check(b);
    bool body=false,action=false;
    for(auto&d:b.draws){body|=d.text.find("应用简介")!=std::string::npos;action|=d.text==label;}
    assert((body||l.height<=40)&&action);
   }
  }
 }
 {
  Board b;b.w=480;b.h=320;b.pointer=true;
  const auto l=base_ui::layout(b);
  const auto box=base_ui::action_box(l,0,1,b.pointer);
  const auto colors=base_ui::palette(false);
  base_ui::ActionLabel button{"Remove",base_ui::ActionStyle::Destructive};
  base_ui::draw_action(b,box,button,true,false,colors,false,l.type().caption);
  assert(b.rounded.size()==1&&b.rounded[0].color==base_ui::rgb565(0xe9152d));
  for(const auto& shape:b.rects)assert(shape.color!=colors.on_primary);
  b.DisplayClear(colors.background);
  button.style=base_ui::ActionStyle::Primary;
  base_ui::draw_action(b,box,button,false,false,colors,true,l.type().caption);
  assert(b.rounded.size()==1&&b.rounded[0].color==colors.primary);
  b.DisplayClear(colors.background);
  button.style=base_ui::ActionStyle::Cancel;
  base_ui::draw_action(b,box,button,true,false,colors,false,l.type().caption);
  assert(b.rounded.size()==1&&b.rounded[0].color==colors.primary);
  base_ui::render_actions(b,"Installing","App",nullptr,"Downloading",&button,1,0,
                          false,false,nullptr,-1,nullptr,0,true);
  assert(b.rings.size()==1);
  const auto ring=b.rings.front();
  assert(2*ring.x+ring.width==2*l.x+l.width);
  const auto type=l.type();
  const int copy=base_ui::styled_height(type.body)+base_ui::styled_height(type.caption)+3*type.gap;
  assert(abs(2*ring.y+ring.height+copy-(box.y+l.y+l.items.header))<=1);
 }
 {Board b;b.w=320;b.h=480;
  for(int height:{8,18,26,46,60,100})for(int page=0;page<5;++page){
   test_time=page*2000000LL;b.draws.clear();
   const base_ui::TextLine rows[]={{"ASCII",0xffff},{"中文English",0xffff},{"日本語",0xffff}};
   if(base_ui::text_group(b,0,3,300,height,rows))gaps(b,0,3,height);else assert(b.draws.empty());
   b.draws.clear();const base_ui::TextLine empty[]={{"",0xffff},{"Xiaozhi",0xffff},{nullptr,0xffff}};
   assert(base_ui::text_group(b,0,3,300,height,empty));gaps(b,0,3,height);
  }
 }
 {Board b;b.w=240;b.h=320;const char*description="A longer application summary wraps over several lines, keeps its preview static, and preserves this end-marker.";
  base_ui::render(b,"Small shell","",0,1,0,[&](int,base_ui::Row*r){strcpy(r->title,"Example");strcpy(r->subtitle,description);r->selected=true;});
  auto l=base_ui::layout(b);int descriptions=0;bool ellipsis=false;
  for(auto&d:b.draws)if(d.y>=l.items.header && d.y<l.items.header+l.items.row){if(d.text!="Example"){++descriptions;ellipsis|=d.text.size()>=3&&d.text.substr(d.text.size()-3)=="...";}}
  assert(descriptions==2 && ellipsis);gaps(b,l.x+3*l.spacing(),l.y+l.items.header+2,l.items.row-4,true);
  for(auto&m:base_ui::line_marquees)assert(m.y<l.items.header || m.y>=l.items.header+l.items.row);
  bool end_visible=false;
  for(int offset=0;offset<=base_ui::reading_limit(b,description);++offset){base_ui::read_text(b,"Example",description,offset);for(auto&d:b.draws)if(d.text.find("end-marker")!=std::string::npos)end_visible=true;}
  assert(end_visible);b.animated=false;base_ui::read_text(b,"Example",description,0);assert(!base_ui::animate_footer(b));
 }
 {Board b;b.w=160;b.h=240;b.pointer=true;
  base_ui::read_text(b,"App","Description",0,false);bool up=false,mic=false;for(auto&d:b.draws){up|=d.text=="UP";mic|=d.text=="HOLD MIC";}assert(!up&&!mic);
  base_ui::read_text(b,"App","Description",0,true);mic=false;for(auto&d:b.draws)mic|=d.text=="HOLD MIC";assert(mic);
 }
 {
  for(int round:{0,1}) {
   Board b;b.w=round?360:241;b.h=round?360:320;b.pointer=true;b.round=round;
   auto l=base_ui::layout(b);
   assert(base_ui::touch_toolbar(l));
   const auto back=base_ui::touch_back_box(l);
   const auto menu=base_ui::touch_menu_box(l);
   const auto header=l.span(l.y,l.items.header);
   assert(back.contains(header.x,l.y)&&menu.contains(header.x+header.width-1,l.y));
   assert(!back.contains(menu.x,menu.y));
   const auto list=base_ui::catalog_layout(l,b,false,nullptr,true,true);
   const auto mic=base_ui::touch_list_voice_box(list);
   assert(mic.y>=list.y+list.height-list.items.footer);
   for(bool voice:{false,true}){
    const auto current=base_ui::catalog_layout(l,b,false,nullptr,true,voice);
    base_ui::render(b,"Apps","",0,1,0,[](int,base_ui::Row*r){strcpy(r->title,"Test app");},
                    voice,1,true,1,true,"Views",false,nullptr,&current);
    int shown=0;
    for(const auto& d:b.draws){
     assert(d.text!="UP"&&d.text!="DOWN"&&d.text!="Confirm"&&d.text!="BACK");
     if(d.text=="Voice apps")shown+=mic.contains(d.x,d.y);
    }
    assert(shown==int(voice));
   }
   base_ui::read_text(b,"App","Description",0,true);
   int voice=0;
   const auto voice_box=base_ui::touch_voice_box(l);
   for(const auto &d:b.draws) {
    assert(d.text!="BOOT"&&d.text!="UP"&&d.text!="DOWN");
    if(d.text!="HOLD MIC")continue;
    ++voice;
    assert(voice_box.contains(d.x,d.y));
   }
   assert(voice==1);
   base_ui::ActionLabel options[]={{"Keep app",base_ui::ActionStyle::Cancel},
                                   {"Confirm remove",base_ui::ActionStyle::ConfirmRemove}};
   base_ui::render_remove_dialog(b,"Remove","App","Please wait",options,-1);
   bool waiting=false;
   for(const auto& d:b.draws) waiting|=d.text=="Please wait";
   assert(waiting);
   for(int i=0;i<2;++i){
    const auto box=base_ui::remove_action_box(l,i);
    assert(base_ui::remove_dialog(l).contains(box.x,box.y));
    bool shown=false;for(const auto& d:b.draws)
     if(d.text==options[i].text)shown=box.contains(d.x,d.y);
    assert(shown);
   }
  }
 }
 {Board b;b.w=b.h=240;b.round=b.pointer=true;
  const auto l=base_ui::layout(b);
  assert(l.y==24&&l.height==192&&l.capacity()==3);
  const auto top=l.span(l.y,l.items.header);
  assert(top.width>=132&&l.cell(0).width>=180);
  for(int i=1;i<l.capacity();++i)
   assert(l.cell(i).x==l.cell(0).x&&l.cell(i).width==l.cell(0).width);
  assert(base_ui::touch_menu_box(l).contains(top.x+top.width-1,top.y));
  const auto footer=base_ui::compact_footer_slot(l,2);
  assert(footer.y+footer.height==206&&footer.width>=46);
  for(int i=0;i<2;++i){
   const auto slot=base_ui::compact_footer_slot(l,i);
   assert(slot.y==footer.y&&slot.height==footer.height);
  }
  base_ui::draw_touch_footer(b,l,true,l.type().caption);
  assert(b.rounded.size()==1);
  assert(b.rounded[0].height==footer.height);
  assert(b.draws.size()==1&&b.draws[0].text=="HOLD MIC");
  const auto voice=base_ui::touch_voice_box(l);
  assert(voice.contains(b.draws[0].x,b.draws[0].y));
  assert(l.row_at(0,l.cell(0).y,0,3,false,true)==-1);
  for(int i=0;i<4;++i){
   const auto a=base_ui::action_box(l,i,4);
   const auto band=l.span(a.y,a.height);
   assert(band.contains(a.x,a.y)&&band.contains(a.x+a.width-1,a.y+a.height-1));
  }
 }
 {Board b;b.w=b.h=466;b.round=b.pointer=true;
  const auto l=base_ui::layout(b);
  assert(l.type().caption>12);
  base_ui::draw_touch_footer(b,l,true,12);
  assert(b.draws.size()==1&&b.draws[0].text=="HOLD MIC");
  assert(b.draws[0].height==text_metrics::height("HOLD MIC"));
 }
 {Board b;b.w=172;b.h=640;b.pointer=true;
  const auto l=base_ui::layout(b);
  const auto voice=base_ui::touch_voice_box(l);
  const auto back=base_ui::message_back_box(l);
  assert(voice.width>0&&voice.y>=l.y+l.height-l.items.footer);
  base_ui::message(b,"Network","Access point","192.168.4.1","Connect your phone","",true);
  bool shown=false;for(auto&d:b.draws)if(d.text=="BACK")shown=back.contains(d.x,d.y);
  assert(shown&&!back.contains(l.x,back.y));
 }
 {Board b;b.w=480;b.h=320;b.pointer=true;
  const auto l=base_ui::layout(b);
  assert(base_ui::wifi_setup(b,"XiaoKe-1234","Connect your phone","",true)==1);
  int native_values=0;
  for(const auto& draw:b.draws)if(draw.text=="XiaoKe-1234"||draw.text=="192.168.4.1"){
   assert(draw.height==heading_font::height(l.type().body));
   ++native_values;
  }
  assert(native_values==2);
  b.w=b.h=64;b.pointer=false;
  int pages=base_ui::wifi_setup(b,"XiaoKe-1234","Connect your phone","",true,0,false);
  assert(pages>1);
  std::string values;
  for(int i=0;i<pages;++i){
   assert(base_ui::wifi_setup(b,"XiaoKe-1234","Connect your phone","",true,i)==pages);
   for(const auto& draw:b.draws)if(draw.text!="WIFI SETUP"&&draw.text!="BACK"&&draw.y>=14&&draw.y<44)
    values+=draw.text;
  }
  assert(values.find("XiaoKe-1234")!=std::string::npos&&values.find("192.168.4.1")!=std::string::npos);
 }
 {Board b;b.w=480;b.h=320;b.pointer=true;
  const auto l=base_ui::layout(b);
  for(bool loading:{false,true}){
   base_ui::render(b,"Apps","",0,1,0,[](int,base_ui::Row*r){
     strcpy(r->title,"No apps");r->interactive=false;
   },false,0,true,0,true,"MENU",loading);
   const auto activity=base_ui::activity;
   assert(activity.visible==loading);
   int matches=0;
   for(const auto& d:b.draws)if(d.text=="No apps"){
    ++matches;
    assert(abs(2*d.x+d.width-b.w)<=1);
    if(loading) assert(d.y>=activity.y+base_ui::ActivityIndicator::size);
    else assert(abs(2*d.y+d.height-(2*l.items.header+l.items.row*l.items.count))<=1);
   }
   assert(matches==1);
   test_time+=125000;
   assert(base_ui::animate_footer(b)==loading);
  }
  b.animated=false;
  base_ui::render(b,"Apps","",0,1,0,[](int,base_ui::Row*r){
    strcpy(r->title,"Loading");r->interactive=false;
  },false,0,true,0,true,"MENU",true);
  assert(!base_ui::activity.visible);
 }
 {Board b;b.w=160;b.h=80;
  for(const auto& pair:{std::pair<int,int>{0,0},{1,1},{137,9},{-2,-1}}){
   base_ui::render(b,"小壳","",0,1,0,[&](int,base_ui::Row*r){strcpy(r->title,"App");},false,pair.first,false,pair.second);
   const std::string expected=pair.first==-2?"-/-":pair.first==0?"0/0":std::to_string(pair.second)+"/"+std::to_string(pair.first);
   bool found=false;for(auto&d:b.draws)if(d.text==expected&&d.y<16)found=true;assert(found==(pair.first>0));
  }
 }
 for(auto surface:{Surface{128,32,0,0,0},Surface{128,40,0,0,0},Surface{128,64,0,0,0},Surface{160,80,0,0,0}}){
  Board b;b.w=surface.w;b.h=surface.h;
  for(const char*text:{"1/8","ASCII only","中文English","日本語"}){
   for(int height:{12,14,16,24}){
    for(int page=0;page<8;++page){test_time=page*2000000LL;b.draws.clear();base_ui::text_in(b,0,0,24,height,text,0xffff);
     if(!b.draws.empty()){auto d=b.draws[0];assert(d.y==(height-d.height)/2);}
    }
   }
  }
 }
}
'''
   (p/'test.cc').write_text(code.replace('__SURFACES__',','.join(cases)).replace(
    '__STATUSES__',','.join(json.dumps(phase,ensure_ascii=False) for phase in statuses)))
   compile=subprocess.run(shlex.split(os.environ.get('CXX','c++'))+['-std=c++17','-Wall','-Wextra','-Werror','-I'+str(p),'-I'+str(ROOT/'main/ui'),'-I'+str(ROOT/'main/boards/common'),'-I'+str(ROOT/'main/boards/m5stack/cardputer-adv'),str(p/'test.cc'),'-o',str(p/'test')],capture_output=True,text=True)
   self.assertEqual(compile.returncode,0,compile.stderr);subprocess.run([str(p/'test')],check=True)

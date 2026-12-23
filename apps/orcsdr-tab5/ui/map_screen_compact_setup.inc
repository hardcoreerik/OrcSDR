// 480x480 view of the setup wizard's Wi-Fi and location pages (CoreP4X). To be included by setup_ui.cpp inside its
// anonymous namespace. A tap is translated to the matching control of the 1280x720 page, so touch() there stays the only
// place that decides what a control does.

using cui::Rect;
using ui::RedrawGuard;
using ui::Signature;
namespace layout=map_screen::layout;
namespace paint=map_screen::paint;

struct CompactControl {
  Rect r;
  char label[48];
  const char* detail;   // a small note under the label, or nullptr
  bool primary;
  int16_t wide_x,wide_y;
};
constexpr size_t kMaxControls=12;
EXT_RAM_BSS_ATTR CompactControl g_controls[kMaxControls];
size_t g_control_count=0;
RedrawGuard g_control_guard[kMaxControls],g_text_guard[7];
uint32_t g_drawn_epoch=0,g_drawn_view=0;
EXT_RAM_BSS_ATTR rf_db::StateInfo g_states[64];
EXT_RAM_BSS_ATTR rf_db::CountyInfo g_counties[260];

void add_control(const Rect& r,const char* label,int wide_x,int wide_y,bool primary=false,const char* detail=nullptr) {
  if(g_control_count>=kMaxControls)return;
  auto& c=g_controls[g_control_count++];
  c.r=r;c.detail=detail;c.primary=primary;c.wide_x=static_cast<int16_t>(wide_x);c.wide_y=static_cast<int16_t>(wide_y);
  strlcpy(c.label,label,sizeof(c.label));
}
int area_pages() {
  const size_t total=g_view==View::area_state?rf_db::list_states(g_states,64):rf_db::list_counties(g_pick_state,g_counties,260);
  const int pages=std::max(1,static_cast<int>((total+7)/8));
  g_area_page=std::clamp(g_area_page,0,pages-1);
  for(int i=0;i<8;++i) {
    const size_t index=static_cast<size_t>(g_area_page)*8+static_cast<size_t>(i);
    if(index>=total)break;
    char label[48];
    if(g_view==View::area_state)std::snprintf(label,sizeof(label),"%s - %.28s",g_states[index].abbr,g_states[index].name);
    else strlcpy(label,g_counties[index].name,sizeof(label));
    add_control(layout::setup_area(i),label,(i%2?656:32)+100,200+(i/2)*84+36);
  }
  return pages;
}
// The controls of the page on show, with the centre of the same control on the 1280x720 page.
void build_controls(Page page,int* pages) {
  g_control_count=0;*pages=0;
  if(page==Page::network) {
    g_scroll=std::clamp(g_scroll,0,std::max(0,static_cast<int>(g_state.count)-3));
    for(int row=0;row<3&&g_scroll+row<g_state.count;++row)
      add_control(layout::setup_network(row),g_state.networks[g_scroll+row].ssid,300,276+row*88);
    add_control(layout::setup_network_button(0),g_state.scanning?"SCANNING...":"SCAN",150,560);
    add_control(layout::setup_network_button(1),"UP",360,560);
    add_control(layout::setup_network_button(2),"DOWN",540,560);
  } else if(g_view==View::methods) {
    add_control(layout::setup_method(0),"USE NETWORK\nLOCATION",300,280,false,"Approximate area; internet required");
    add_control(layout::setup_method(1),"SEARCH ZIP /\nADDRESS",950,280,false,"Find your town, postcode or street");
    add_control(layout::setup_method(2),"CHOOSE ON MAP",300,410,false,"Pan and zoom; works offline");
    add_control(layout::setup_method(3),"ENTER\nCOORDINATES",950,410,false,"Latitude and longitude in degrees");
    add_control(layout::setup_area_method(0),"US STATE / COUNTY\n(OFFLINE)",300,528);
    if(g_state.state_fips!=0||g_state.location_set)
      add_control(layout::setup_area_method(1),"AUTO-POPULATE\nLOCAL PRESETS",950,528,true);
  } else if(g_view==View::area_state||g_view==View::area_county) {
    *pages=area_pages();
    add_control(layout::kAreaPrev,"PREV",140,580);
    add_control(layout::kAreaNext,"NEXT",380,580);
    if(g_view==View::area_county)add_control(layout::kWholeState,"WHOLE STATE",680,580,true);
  } else if(g_view==View::coordinates) {
    add_control(layout::kEnterCoordinates,"ENTER COORDINATES",300,300);
    if(g_coordinates_ready)add_control(layout::kConfirm,"SAVE LOCATION",960,560,true);
  } else if(g_state.lookup_ready&&g_lookup_allowed)add_control(layout::kConfirm,"USE THIS LOCATION",960,560,true);
}
void paint_control(const CompactControl& c,bool pressed) {
  const uint16_t color=c.primary?green:cyan;
  if(!c.detail) {
    paint::button(M5.Display,c.r,c.label,color,pressed,strchr(c.label,'\n')?cui::kSmall:cui::kBody);
    return;
  }
  paint::button(M5.Display,c.r,"",color,pressed);
  Rect r{c.r.x+10,c.r.y+7,c.r.w-20,c.r.h-10};
  const char* second=strchr(c.label,'\n');
  char first[48];strlcpy(first,c.label,sizeof(first));
  if(second)first[second-c.label]=0;
  cui::text(first,r.x,r.y+9,color,cui::kBody,middle_left);
  if(second)cui::text(second+1,r.x,r.y+30,color,cui::kBody,middle_left);
  const int used=second?44:24;
  paint::flow(M5.Display,c.detail,{r.x,r.y+used,r.w,r.h-used},ink,cui::kSmall,14);
}
// Wrapped text in its own rect, repainted only when it changes.
void text_block(int slot,const char* value,const Rect& r,uint16_t color=ink,const cui::Font* font=cui::kSmall,
                int line_h=paint::kSmallLine) {
  if(!g_text_guard[slot].changed(Signature().add(value).add(color)))return;
  cui::clear(r,bg);paint::flow(M5.Display,value,r,color,font,line_h);
}
void show_saving() {
  paint::button(M5.Display,layout::kConfirm,"SAVING...",green,true,cui::kBody);
  for(auto& guard:g_control_guard)guard.invalidate();
}
void draw_network_status() {
  char line[200];
  if(g_state.connected)std::snprintf(line,sizeof(line),"Connected: %s. Continue when ready. %s",g_state.ssid,g_state.message);
  else std::snprintf(line,sizeof(line),"%s Enter its password here. You stay inside setup. %s",
      g_state.connecting?"Connecting...":"Select a network.",g_state.message);
  text_block(2,line,layout::kNetworkStatus,g_state.connected?green:ink);
  if(!g_state.count)
    text_block(3,g_state.scanning?"Scanning networks...":"Tap SCAN to find networks.",layout::setup_network(0),ink,cui::kBody,22);
}
void draw_compact(Page page) {
  const bool input=g_input!=Input::none;
  int pages=0;
  if(!input)build_controls(page,&pages);
  // A control that comes or goes (scan results, AUTO-POPULATE) changes the layout, a new value does not.
  const uint32_t view=Signature().add(static_cast<int>(page)).add(static_cast<int>(g_view)).add(input)
      .add(input?text_editor::generation():uint64_t{g_control_count}).value();
  const bool fresh=view!=g_drawn_view||g_drawn_epoch!=paint::g_panel_epoch;
  g_drawn_view=view;g_drawn_epoch=paint::g_panel_epoch;
  if(input) {if(fresh)text_editor::draw();return;}   // the editor repaints its own field and keys
  if(fresh) {
    cui::clear(layout::kSetupContent,bg);
    for(auto& guard:g_control_guard)guard.invalidate();
    for(auto& guard:g_text_guard)guard.invalidate();
  }
  char title[64],hint[96]{};
  if(page==Page::network) {
    strlcpy(title,"Connect to Wi-Fi",sizeof(title));
    strlcpy(hint,"Optional: connect for address search and map downloads.",sizeof(hint));
    draw_network_status();
  } else if(g_view==View::methods) {
    strlcpy(title,"Set receiver location",sizeof(title));
    strlcpy(hint,"Choose a method. Confirm the result to save.",sizeof(hint));
    char line[160];
    if(g_autopop_msg[0])strlcpy(line,g_autopop_msg,sizeof(line));
    else if(g_state.area_label[0]&&g_state.location_set)
      std::snprintf(line,sizeof(line),"Area: %s (%.4f, %.4f)",g_state.area_label,g_state.latitude_e7/1e7,g_state.longitude_e7/1e7);
    else if(g_state.area_label[0])std::snprintf(line,sizeof(line),"Area: %s",g_state.area_label);
    else if(g_state.location_set)std::snprintf(line,sizeof(line),"Saved: %.6f, %.6f",g_state.latitude_e7/1e7,g_state.longitude_e7/1e7);
    else strlcpy(line,"Location not set. You may skip this step.",sizeof(line));
    text_block(2,line,layout::kMethodStatus,g_state.location_set||g_state.state_fips!=0?green:ink);
  } else if(pages) {
    if(g_view==View::area_state)strlcpy(title,"Select US State / Territory (Offline)",sizeof(title));
    else std::snprintf(title,sizeof(title),"Select County in %s (Offline)",g_pick_state_abbr[0]?g_pick_state_abbr:"US");
    char line[32];std::snprintf(line,sizeof(line),"Page %d / %d",g_area_page+1,pages);
    Rect r=layout::kAreaPage;r.x+=16;r.w-=16;r.y+=18;r.h=16;
    text_block(2,line,r);
  } else if(g_view==View::coordinates) {
    strlcpy(title,"Enter your coordinates",sizeof(title));
    strlcpy(hint,"Decimal degrees. South and west use minus (-).",sizeof(hint));
    char line[128]{};
    if(g_coordinates_ready)
      std::snprintf(line,sizeof(line),"Latitude: %.6f",g_latitude/1e7);
    Rect r=layout::kReview;r.h=36;text_block(2,line,r,ink,cui::kTitle,32);
    if(g_coordinates_ready)std::snprintf(line,sizeof(line),"Longitude: %.6f",g_longitude/1e7);
    r.y+=40;text_block(3,line,r,ink,cui::kTitle,32);
    r.y+=48;text_block(4,g_coordinates_ready?"Review this point, then save.":"",r,ink,cui::kBody,24);
  } else {
    strlcpy(title,"Confirm receiver location",sizeof(title));
    const bool ready=g_state.lookup_ready&&g_lookup_allowed;
    char line[96]{};
    if(ready)std::snprintf(line,sizeof(line),"%.6f, %.6f",g_state.lookup_latitude_e7/1e7,g_state.lookup_longitude_e7/1e7);
    text_block(2,g_state.lookup_busy?"Looking up location...":g_state.lookup_message, layout::kLookupMessage,ink,cui::kBody,23);
    text_block(3,ready?g_state.lookup_label:"",layout::kLookupLabel,ink,cui::kBody,23);
    text_block(4,line,layout::kLookupPoint,ink,cui::kTitle,30);
    text_block(5,ready?"Review this point before saving.":"Go Back for another method or retry.", layout::kLookupNext,ink,cui::kBody,24);
  }
  text_block(0,title,layout::kSetupTitle,ink,cui::kBody,22);
  // The state page has no hint: its first row of buttons starts there.
  if(!pages)text_block(1,hint,layout::kSetupHint);
  for(size_t i=0;i<g_control_count;++i) {
    const auto& c=g_controls[i];
    focus_nav::note(c.r.x,c.r.y,c.r.w,c.r.h);
    if(g_control_guard[i].changed(Signature().add(c.label).add(c.primary).add(c.r.x).add(c.r.y)))paint_control(c,false);
  }
  text_block(6,g_error,layout::kSetupError,TFT_ORANGE);
}
// Shows the tap, then returns the matching point of the 1280x720 page (off every control when nothing was hit).
void to_wide(Page page,int* x,int* y) {
  int pages=0;
  build_controls(page,&pages);
  for(size_t i=0;i<g_control_count;++i)if(g_controls[i].r.contains(*x,*y)) {
    paint_control(g_controls[i],true);g_control_guard[i].invalidate();
    *x=g_controls[i].wide_x;*y=g_controls[i].wide_y;return;
  }
  *x=*y=-1;
}

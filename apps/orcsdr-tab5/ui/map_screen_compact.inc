// 480x480 view of the MAPS screen (CoreP4X). Included by map_screen.cpp inside its anonymous namespace; that file owns
// the state, the wizard flow and every action, so only drawing and touch positions differ from the 1280x720 screen.

using cui::Rect;
using ui::RedrawGuard;
using ui::Signature;

enum Slot {
  s_title, s_cancel, s_head, s_up, s_down, s_list_mode, s_row, s_row_last = s_row + 3, s_action,
  s_action_last = s_action + 3, s_message, s_bar, s_latitude, s_longitude, s_use, s_hint, s_back, s_skip, s_continue,
  s_quick, s_body, s_value, s_key, s_key_last = s_key + 11, s_count
};
RedrawGuard g_guards[s_count];
focus_nav::Rect g_focus_drawn;
M5Canvas* g_frame=nullptr;          // the map and its overlays, pushed in one go so that the controls do not flicker
bool g_frame_failed=false;
EXT_RAM_BSS_ATTR char g_credit[192];
bool g_bar_shown=false;
constexpr char kNoBasemap[]="No basemap installed. Pan or enter coordinates to choose a location.";
const char* g_map_note=nullptr;     // the text shown in place of a map

void invalidate_guards() {for(auto& guard:g_guards)guard.invalidate();}
void release_frame() {
  if(g_frame) {g_frame->deleteSprite();delete g_frame;g_frame=nullptr;}
  g_frame_failed=false;
}
// Another screen has the panel: everything is painted again when MAPS returns.
void left_compact() {
  if(!g_layout_valid&&!g_frame)return;
  g_layout_valid=false;g_map_visible=false;g_focus_drawn={};release_frame();
}
void erase_focus() {
  const auto& r=g_focus_drawn;
  if(r.w)M5.Display.drawRect(r.x-2,r.y-2,r.w+4,r.h+4,kBg);
  g_focus_drawn={};
  focus_nav::Rect next;if(focus_nav::focused(&next))g_focus_drawn=next;
}
// An empty label removes the button.
void control_button(int slot,const Rect& r,const char* label,uint16_t color=kAccent,bool selected=false,
                    const cui::Font* font=cui::kSmall) {
  if(label[0])focus_nav::note(r.x,r.y,r.w,r.h);
  if(!g_guards[slot].changed(Signature().add(label).add(color).add(selected)))return;
  if(label[0])paint::button(M5.Display,r,label,color,selected,font);
  else cui::clear(r,kBg);
}
// Immediate feedback for a tap; the next draw() restores the button.
void press(int slot,const Rect& r,const char* label,uint16_t color=kAccent,const cui::Font* font=cui::kSmall) {
  paint::button(M5.Display,r,label,color,true,font);
  g_guards[slot].invalidate();g_dirty=true;
}
bool in_setup() {return g_mode==Mode::setup;}
bool picking() {return location_step()&&!(in_setup()&&g_location_menu);}
void show_saving() {
  if(picking())press(s_use,layout::use_location(in_setup()),"SAVING...",kGreen,cui::kBody);
}
void show_clearing() {press(s_action+1,layout::list_action(1,in_setup()),"CLEARING...");}

// ---- Header ----
void draw_header() {
  const char* steps[]={"1 / 5 WELCOME","2 / 5 WI-FI","3 / 5 LOCATION","4 / 5 MAPS","5 / 5 READY"};
  const char* step=steps[static_cast<int>(g_flow.step)];
  const bool own_input=g_edit||(in_setup()&&setup_ui::input_active());   // the keypad has its own CANCEL
  control_button(s_cancel,layout::kCancel,own_input?"":maps_step()&&g_download_view?"BACK":"CANCEL",kAccent,false,cui::kBody);
  if(!g_guards[s_title].changed(Signature().add(in_setup()).add(step).add(picking()).add(g_setup_paused)))return;
  cui::clear(layout::kTitle,kBg);
  if(!in_setup()) {
    cui::text(picking()?"LOCATION":"LOCAL MAPS",layout::kTitle.x,layout::kTitle.cy(),kAccent,cui::kTitle,middle_left);
    return;
  }
  audio_header::draw_badge();
  cui::text(picking()?"SETUP: LOCATION":"ORCSDR SETUP",60,9,kInk,cui::kSmall,middle_left);
  cui::text(step,60,24,kAccent,cui::kBody,middle_left);
  if(g_setup_paused)cui::text("Reception paused during setup.",60,40,kInk,cui::kSmall,middle_left);
}

// ---- Installed maps and downloads: the same page, a list with four actions ----
void draw_list_head(const char* title,const char* hint) {
  control_button(s_up,layout::kListUp,"UP");
  control_button(s_down,layout::kListDown,"DOWN");
  if(!g_guards[s_head].changed(Signature().add(title).add(hint)))return;
  const Rect r=layout::kListHead;
  cui::clear(r,kBg);
  cui::text(title,r.x,r.y+8,kInk,cui::kBody,middle_left);
  paint::flow(M5.Display,hint,{r.x,r.y+19,r.w,r.h-19},kInk,cui::kSmall,14);
}
void clear_row(int row) {
  if(g_guards[s_row+row].changed(Signature().add("empty")))cui::clear(layout::list_row(row),kBg);
}
void draw_row(int row,bool selected,const char* title,const char* mark,uint16_t mark_color,const char* detail,
              const char* right) {
  const Rect r=layout::list_row(row);
  focus_nav::note(r.x,r.y,r.w,r.h);
  if(!g_guards[s_row+row].changed(Signature().add(selected).add(title).add(mark).add(detail).add(right)))return;
  paint::button(M5.Display,r,"",selected?kGreen:kAccent);
  M5.Display.setFont(cui::kSmall);M5.Display.setTextSize(1);
  const int right_x=r.x+r.w-10,mark_w=mark[0]?M5.Display.textWidth(mark)+10:0,right_w=M5.Display.textWidth(right)+10;
  M5.Display.setFont(nullptr);
  cui::text_fit(title,r.x+10,r.y+19,r.w-20-mark_w,selected?kGreen:kAccent,cui::kBody,middle_left);
  if(mark[0])cui::text(mark,right_x,r.y+19,mark_color,cui::kSmall,middle_right);
  cui::text_fit(detail,r.x+10,r.y+42,r.w-20-right_w,kInk,cui::kSmall,middle_left);
  cui::text(right,right_x,r.y+42,kInk,cui::kSmall,middle_right);
}
// Tells a cleared list area from the details page, so that switching repaints the whole area once.
void list_area_mode(int mode) {
  if(!g_guards[s_list_mode].changed(Signature().add(mode)))return;
  cui::clear(layout::list_area(in_setup()),kBg);cui::clear(layout::list_message(in_setup()),kBg);
  for(int i=s_row;i<=s_row_last;++i)g_guards[i].invalidate();
  g_guards[s_message].invalidate();g_guards[s_bar].invalidate();g_guards[s_body].invalidate();
}
void draw_details() {
  const auto& pack=g_packs.packs[g_index];
  const Rect list=layout::list_area(in_setup()),message=layout::list_message(in_setup());
  const char* identity=pack.kind==maps::Kind::legacy?"Legacy ORCMAP1 format (unsupported)":pack.identity;
  if(!g_guards[s_body].changed(Signature().add(pack.title).add(pack.region).add(pack.status).add(pack.credit).add(identity)))return;
  const int bottom=message.y+message.h-paint::kSmallLine;
  cui::clear({list.x,list.y,list.w,message.y+message.h-list.y},kBg);
  int y=paint::flow(M5.Display,pack.title,{list.x,list.y,list.w,44},kInk,cui::kBody,22)+4;
  for(const char* value:{static_cast<const char*>(pack.region),static_cast<const char*>(pack.status),
                         static_cast<const char*>(pack.credit),identity})
    y=paint::flow(M5.Display,value,{list.x,y,list.w,bottom-4-y},kInk)+4;
  cui::text("Metadata/size checked; archive hash not verified.",list.x,bottom+7,kInk,cui::kSmall,middle_left);
}
void draw_inventory() {
  (void)maps::snapshot(&g_packs);
  const bool setup=in_setup();
  const int rows=visible_rows(),count=g_packs.count;
  g_index=std::clamp(g_index,0,std::max(0,count-1));
  g_scroll=std::clamp(g_scroll,0,std::max(0,count-rows));
  draw_list_head("Choose an offline map",g_packs.sd?"Maps on this device and SD card":"No SD card - built-in maps only");
  const bool details=g_details&&count;
  list_area_mode(details?1:0);
  if(details)draw_details();
  else {
    const auto location=receiver_location::snapshot();
    for(int row=0;row<rows;++row) {
      const int index=g_scroll+row;
      if(index>=count) {
        if(row||g_packs.loaded)clear_row(row);
        else if(g_guards[s_row].changed(Signature().add("scanning"))) {
          cui::clear(layout::list_row(0),kBg);
          cui::text("Scanning maps...",layout::list_row(0).x,layout::list_row(0).cy(),kInk,cui::kBody,middle_left);
        }
        continue;
      }
      const auto& pack=g_packs.packs[index];
      const char* detail=pack.kind==maps::Kind::firmware?"World overview - broad coverage, limited detail":
          pack.kind==maps::Kind::legacy?"Older format - install a PMTiles map":pack.region;
      const bool chosen=!std::strcmp(location.map_pack,pack.identity);
      char zoom[24];std::snprintf(zoom,sizeof(zoom),"zoom %u-%u",pack.min_zoom,pack.max_zoom);
      // Both marks can apply (the chosen map's card was changed): then the detail line carries the first.
      char both[112];std::snprintf(both,sizeof(both),"SELECTED | %s",detail);
      draw_row(row,index==g_index,pack.title,!pack.usable?"UNAVAILABLE":chosen?"SELECTED":"",
          pack.usable?kGreen:TFT_ORANGE,!pack.usable&&chosen?both:detail,zoom);
    }
    const bool incomplete=g_packs.overflow||g_packs.out_of_memory;
    const bool manual=!g_downloads.message[0]&&!g_downloads.busy&&!incomplete;
    const bool failed=g_downloads.phase==maps::downloads::Phase::failed;
    if(g_guards[s_message].changed(Signature().add(incomplete).add(manual).add(failed).add(g_message).add(g_downloads.message))) {
      Rect r=layout::list_message(setup);
      cui::clear(r,kBg);
      const auto line=[&](const char* value,uint16_t color) {
        const int y=paint::flow(M5.Display,value,r,color);r.h-=y-r.y;r.y=y;
      };
      line(g_message,TFT_ORANGE);
      if(incomplete)line("Some maps could not be listed. Rescan to retry.",TFT_ORANGE);
      line(g_downloads.message,failed?TFT_ORANGE:kInk);
      if(manual) {
        line("Manual SD: copy matching .pmtiles + .manifest.json to /orcmaps/.",kInk);
        line("Files + checksum: github.com/hardcoreerik/OrcMaps/releases",kInk);
      }
    }
  }
  control_button(s_action,layout::list_action(0,setup),"RESCAN");
  control_button(s_action+1,layout::list_action(1,setup),"DETAILS",kAccent,details);
  control_button(s_action+2,layout::list_action(2,setup),"GET MAPS",kGreen);
  control_button(s_action+3,layout::list_action(3,setup),count&&g_packs.packs[g_index].usable?"USE THIS\nMAP":"",kGreen);
}
void draw_downloads() {
  (void)maps::downloads::snapshot(&g_downloads);
  const bool setup=in_setup();
  const int rows=visible_rows(),count=g_downloads.count;
  g_download_index=std::clamp(g_download_index,0,std::max(0,count-1));
  g_download_scroll=std::clamp(g_download_scroll,0,std::max(0,count-rows));
  draw_list_head("Get offline maps",download_hint());
  list_area_mode(2);
  const bool checking=g_downloads.phase==maps::downloads::Phase::checking;
  for(int row=0;row<rows;++row) {
    const int index=g_download_scroll+row;
    maps::downloads::Entry pack;
    if(!row&&(checking||!count)) {
      if(g_guards[s_row].changed(Signature().add(checking).add("notice"))) {
        const Rect r=layout::list_row(0);
        cui::clear(r,kBg);
        cui::text(checking?"Checking catalog...":"No catalog maps to show yet.",r.x+10,r.cy(),kInk,cui::kBody,middle_left);
      }
    } else if(index<count&&maps::downloads::entry(index,&pack)) {
      char size[24],right[48],detail[160];
      download_size(pack.bytes,size,sizeof(size));
      std::snprintf(right,sizeof(right),"%s | z%u-%u",size,pack.min_zoom,pack.max_zoom);
      std::snprintf(detail,sizeof(detail),"%s | %s",pack.region,pack.product);
      draw_row(row,index==g_download_index,pack.title,pack.installed?"[INSTALLED]":pack.recommended?"[RECOMMENDED]":"",
          kInk,detail,right);
    } else clear_row(row);
  }
  maps::downloads::Entry pack;
  const bool installed=maps::downloads::entry(g_download_index,&pack)&&pack.installed,busy=download_busy();
  control_button(s_action,layout::list_action(0,setup),"INSTALLED");
  control_button(s_action+1,layout::list_action(1,setup),
      maps::downloads::can_reset(g_downloads)?"RESET\nSTUCK":busy?"":"CHECK\nCATALOG");
  control_button(s_action+2,layout::list_action(2,setup),busy||installed?"":"DOWNLOAD/\nRESUME",
      maps::downloads::can_install(g_downloads,g_download_index)?kGreen:kAccent);
  control_button(s_action+3,layout::list_action(3,setup),
      busy?"STOP\nTRANSFER":maps::downloads::can_retry(g_downloads)?"RETRY\nLAST":"");
  draw_download_progress();
}
void draw_download_progress() {
  using P=maps::downloads::Phase;
  const bool verifying=g_downloads.phase==P::verifying,moving=verifying||g_downloads.phase==P::downloading;
  char status[120]{};
  download_status(status,sizeof(status));
  const bool failed=g_downloads.phase==P::failed;
  const Rect box=layout::list_message(in_setup());
  if(g_guards[s_message].changed(Signature().add(status).add(g_message).add(failed).add(moving))) {
    Rect r=moving?layout::progress_text(in_setup()):box;
    cui::clear(r,kBg);
    // A reason why a tap did nothing comes first: it is the answer to that tap.
    const int y=paint::flow(M5.Display,g_message,r,TFT_ORANGE);
    paint::flow(M5.Display,status,{r.x,y,r.w,r.h-(y-r.y)},failed?TFT_ORANGE:kInk);
  }
  const auto used=verifying?g_downloads.verified_bytes:g_downloads.completed_bytes;
  const auto total=verifying?g_downloads.verify_total_bytes:g_downloads.total_bytes;
  const Rect bar=layout::progress_bar(in_setup());
  const int inner=bar.w-4;
  int from=0,to=0;
  if(verifying&&!total) {from=static_cast<int>((millis()/40)%(inner-80));to=from+80;}
  else if(total)to=static_cast<int>(inner*std::min(1.0,static_cast<double>(used)/total));
  const bool shown=g_bar_shown;
  g_bar_shown=moving;
  if(!g_guards[s_bar].changed(Signature().add(moving).add(from).add(to))||!moving)return;   // the text cleared an old bar
  if(!shown) {   // the text of a moment ago may reach into this strip
    const int top=layout::progress_text(in_setup()).y+layout::progress_text(in_setup()).h;
    cui::clear({box.x,top,box.w,box.y+box.h-top},kBg);
  }
  M5.Display.drawRect(bar.x,bar.y,bar.w,bar.h,kAccent);
  const auto part=[&](int a,int b,uint16_t color) {if(b>a)M5.Display.fillRect(bar.x+2+a,bar.y+2,b-a,bar.h-4,color);};
  part(0,from,kBg);part(from,to,verifying&&!total?kAccent:kGreen);part(to,inner,kBg);
}

// ---- Location picker ----
void draw_map() {
  g_last_map_revision=maps::revision();
  if(!g_frame&&!g_frame_failed) {
    g_frame=new(std::nothrow) M5Canvas(&M5.Display);
    if(g_frame) {g_frame->setPsram(true);g_frame->setColorDepth(16);}
    if(!g_frame||!g_frame->createSprite(kMapW,kMapH)) {release_frame();g_frame_failed=true;}
    else g_frame->fillScreen(kBg);
  }
  lgfx::LovyanGFX* const target=g_frame?static_cast<lgfx::LovyanGFX*>(g_frame):&M5.Display;
  const int ox=g_frame?0:kMapX,oy=g_frame?0:kMapY;
  const auto place=[&](const Rect& r) {return Rect{r.x-kMapX+ox,r.y-kMapY+oy,r.w,r.h};};
  const auto finish_frame=[&] {if(g_frame)g_frame->pushSprite(kMapX,kMapY);};
  const auto note=[&](const char* value) {
    if(!g_frame&&g_map_note==value)return;
    g_map_note=value;target->fillRect(ox,oy,kMapW,kMapH,kBg);target->drawRect(ox,oy,kMapW,kMapH,0x2945);
    paint::flow(*target,value,place(layout::kMapText),kInk,cui::kBody,22);
  };
  const char* blocked=!g_picker_ready?"Map camera unavailable. Enter a valid coordinate or cancel.":
      std::abs(static_cast<int64_t>(g_lat))>850511287?
      "Polar latitude: no Mercator basemap. The entered E7 coordinate is retained.":nullptr;
  if(blocked) {g_map_visible=false;note(blocked);finish_frame();return;}
  const bool labels=maps::preferences::labels(maps::preferences::Consumer::picker);
  const auto location=receiver_location::snapshot();maps::FrameInfo info;
  const auto state=maps::draw(g_picker.View(),*target,ox,oy,&info,location.map_pack,labels);
  const bool updating=state==maps::Frame::pending&&g_map_visible;
  if(state==maps::Frame::ready) {
    g_map_visible=true;g_map_note=nullptr;std::snprintf(g_credit,sizeof(g_credit),"%s",info.credit);
  } else if(!updating) {
    g_map_visible=false;
    // Without a basemap every pan asks again: keep the answer on screen instead of alternating with "Loading".
    note(state==maps::Frame::pending&&g_map_note!=kNoBasemap?"Loading offline map...":kNoBasemap);
  }
  if(g_map_visible) {   // attribution, over whatever the map or its moving preview painted
    Rect r=place(layout::kMap);r.x+=8;r.w-=16;r.h-=4;
    const int height=paint::flow(*target,g_credit,{r.x,r.y,r.w,60},kInk,cui::kSmall,14,false)-r.y;
    r.y+=r.h-height;r.h=height;
    if(height)target->fillRect(r.x-4,r.y-2,r.w+8,r.h+4,kBg);
    paint::flow(*target,g_credit,r,kInk,cui::kSmall,14);
  }
  if(updating) {
    const Rect r=place(layout::kUpdating);
    target->fillRect(r.x,r.y,r.w,r.h,kBg);paint::flow(*target,"Updating map...",{r.x+26,r.y+3,r.w-26,17},kInk);
  }
  const int cx=ox+kMapW/2,cy=oy+kMapH/2;
  target->drawLine(cx-14,cy,cx+14,cy,kAccent);target->drawLine(cx,cy-14,cx,cy+14,kAccent);
  paint::button(*target,place(layout::kLabels),labels?"LABELS ON":"LABELS OFF");
  paint::button(*target,place(layout::kZoomIn),"+",kAccent,false,cui::kTitle);
  paint::button(*target,place(layout::kZoomOut),"-",kAccent,false,cui::kTitle);
  paint::button(*target,place(layout::kPanUp),"^",kAccent,false,cui::kTitle);
  paint::button(*target,place(layout::kPanLeft),"<",kAccent,false,cui::kTitle);
  paint::button(*target,place(layout::kPanRight),">",kAccent,false,cui::kTitle);
  paint::button(*target,place(layout::kPanDown),"v",kAccent,false,cui::kTitle);
  finish_frame();
}
void draw_picker() {
  char value[64];
  std::snprintf(value,sizeof(value),"LAT E7 %ld",static_cast<long>(g_lat));
  control_button(s_latitude,layout::kLatitude,value,kAccent,false,cui::kBody);
  std::snprintf(value,sizeof(value),"LON E7 %ld",static_cast<long>(g_lon));
  control_button(s_longitude,layout::kLongitude,value,kAccent,false,cui::kBody);
  for(const Rect& r:{layout::kLabels,layout::kZoomIn,layout::kZoomOut,layout::kPanUp,layout::kPanLeft,layout::kPanRight,
                     layout::kPanDown})focus_nav::note(r.x,r.y,r.w,r.h);
  if(g_guards[s_hint].changed(Signature().add(g_has_proposal).add(g_message))) {
    Rect r=layout::kHint;
    cui::clear(r,kBg);
    const int y=paint::flow(M5.Display,g_message,r,TFT_ORANGE);r.h-=y-r.y;r.y=y;
    if(!g_message[0]) {
      paint::flow(M5.Display,g_has_proposal?"Center = location. USE LOCATION saves.":"Choose a point, then USE LOCATION.",r,kInk);
      r.y+=paint::kSmallLine;r.h-=paint::kSmallLine;
    }
    paint::flow(M5.Display,"Pan: arrows/drag/tap. Zoom: +/-.",r,kInk);
  }
  control_button(s_use,layout::use_location(in_setup()),"USE LOCATION",kGreen,false,cui::kBody);
  draw_map();
}
void draw_edit() {
  if(g_guards[s_body].changed(Signature().add(g_edit))) {
    const Rect r=layout::kEditTitle;
    cui::text(g_edit==1?"LATITUDE E7":"LONGITUDE E7",r.x,r.y+12,kInk,cui::kBody,middle_left);
    cui::text(g_edit==1?"(-900000000 to 900000000)":"(-1800000000 to 1800000000)",r.x,r.y+34,kInk,cui::kBody,middle_left);
  }
  if(g_guards[s_value].changed(Signature().add(g_entry))) {
    const Rect r=layout::kEditValue;
    M5.Display.fillRect(r.x,r.y,r.w,r.h,kPanel);M5.Display.drawRect(r.x,r.y,r.w,r.h,kAccent);
    cui::text(g_entry,r.x+12,r.cy(),kAccent,cui::kTitle,middle_left);
  }
  if(g_guards[s_message].changed(Signature().add(g_message))) {
    cui::clear(layout::kEditError,kBg);paint::flow(M5.Display,g_message,layout::kEditError,TFT_ORANGE);
  }
  for(int i=0;i<12;++i) {
    const char label[2]{kEditKeys[i],0};
    control_button(s_key+i,layout::edit_key(i),label,kAccent,false,cui::kTitle);
  }
  control_button(s_back,layout::kEditCancel,"CANCEL FIELD",kAccent,false,cui::kBody);
  control_button(s_use,layout::kEditSave,"SAVE FIELD",kGreen,false,cui::kBody);
}

// ---- Wizard ----
void draw_setup_text(const char* title,const char* body) {
  if(!g_guards[s_body].changed(Signature().add(title)))return;
  cui::text(title,layout::X,90,kInk,cui::kTitle,middle_left);
  paint::flow(M5.Display,body,{layout::X,124,layout::W,100},kInk,cui::kBody,24);
}
void draw_setup_nav() {
  if(g_flow.step!=setup::Step::welcome)
    control_button(s_back,picking()?layout::kPickerBack:layout::kBack,"BACK",kAccent,false,cui::kBody);
  if(picking())control_button(s_skip,layout::kSkip,"SKIP",kAccent,false,cui::kBody);
  else control_button(s_continue,layout::kContinue,g_flow.step==setup::Step::complete?"FINISH":"CONTINUE",kGreen,false,cui::kBody);
  if(picking()||maps_step())return;   // those pages show g_message themselves
  if(g_guards[s_message].changed(Signature().add(g_message))) {
    cui::clear(layout::kSetupMessage,kBg);paint::flow(M5.Display,g_message,layout::kSetupMessage,TFT_ORANGE);
  }
}

void draw_compact() {
  const uint32_t signature=layout_signature();
  if(!g_layout_valid||signature!=g_layout) {
    g_layout=signature;g_layout_valid=true;
    M5.Display.clearScrollRect();M5.Display.fillScreen(kBg);
    invalidate_guards();++paint::g_panel_epoch;
    g_map_visible=false;g_map_note=nullptr;g_focus_drawn={};
    if(!picking()||g_edit)release_frame();
  }
  const auto& old=g_focus_drawn;
  if(old.w) {M5.Display.drawRect(old.x-2,old.y-2,old.w+4,old.h+4,kBg);g_focus_drawn={};}
  focus_nav::clear();
  draw_header();
  if(in_setup()&&setup_ui::input_active())setup_ui::draw(maps_step()||location_step()?setup_ui::Page::location:setup_ui::Page::network);
  else if(g_edit)draw_edit();
  else {
    if(picking())draw_picker();
    else if(location_step())setup_ui::draw(setup_ui::Page::location);
    else if(maps_step()) {if(g_download_view)draw_downloads();else draw_inventory();}
    else if(g_flow.step==setup::Step::welcome) {
      draw_setup_text("Welcome to OrcSDR","Connect to Wi-Fi, set your location, then choose your offline maps. "
          "You can skip steps and return later.");
      control_button(s_quick,layout::kQuickStart,"QUICK START",kGreen,false,cui::kBody);
    } else if(g_flow.step==setup::Step::network)setup_ui::draw(setup_ui::Page::network);
    else draw_setup_text("Setup complete","Your location and map choices are saved.");
    if(in_setup())draw_setup_nav();
  }
  g_dirty=false;
}

// ---- Touch ----
void touch_picker(int x,int y) {
  const bool setup=in_setup();
  struct Overlay {Rect r;const char* label;Control action;int dx,dy;};
  static constexpr Overlay overlays[]={
      {layout::kZoomIn,"+",Control::zoom_in,0,0},{layout::kZoomOut,"-",Control::zoom_out,0,0},
      {layout::kPanUp,"^",Control::pan,0,-kPanStepY},{layout::kPanLeft,"<",Control::pan,-kPanStepX,0},
      {layout::kPanRight,">",Control::pan,kPanStepX,0},{layout::kPanDown,"v",Control::pan,0,kPanStepY}};
  for(const auto& item:overlays)if(item.r.contains(x,y)) {
    paint::button(M5.Display,item.r,item.label,kAccent,true,cui::kTitle);
    (void)control(item.action,item.dx,item.dy);g_dirty=true;g_map_note=g_frame?g_map_note:nullptr;return;   // also restores the button at a zoom limit
  }
  if(layout::kLabels.contains(x,y)) {paint::button(M5.Display,layout::kLabels,"LABELS",kAccent,true);toggle_labels();return;}
  if(layout::use_location(setup).contains(x,y))(void)control(Control::save);
}
void touch_edit(int x,int y) {
  if(layout::kEditSave.contains(x,y)) {press(s_use,layout::kEditSave,"SAVE FIELD",kGreen,cui::kBody);finish_edit();return;}
  if(layout::kEditCancel.contains(x,y)) {g_edit=0;g_message[0]=0;g_dirty=true;return;}
  for(int i=0;i<12;++i)if(layout::edit_key(i).contains(x,y)) {
    const char label[2]{kEditKeys[i],0};
    press(s_key+i,layout::edit_key(i),label,kAccent,cui::kTitle);edit_key(kEditKeys[i]);
  }
}
void touch_downloads(int x,int y) {
  const bool setup=in_setup();
  const auto action=[&](int i) {return layout::list_action(i,setup);};
  if(action(0).contains(x,y)) {close_download_view();return;}
  const int old_scroll=g_download_scroll,old_index=g_download_index,count=g_downloads.count;
  bool acted=false;
  if(layout::kListUp.contains(x,y)) {press(s_up,layout::kListUp,"UP");g_download_scroll=std::max(0,g_download_scroll-1);}
  else if(layout::kListDown.contains(x,y)) {
    press(s_down,layout::kListDown,"DOWN");
    g_download_scroll=std::min(std::max(0,count-visible_rows()),g_download_scroll+1);
  } else if(download_busy()) {
    if(action(3).contains(x,y)) {press(s_action+3,action(3),"STOP\nTRANSFER");maps::downloads::cancel();acted=true;}
  } else if(action(1).contains(x,y)) {
    if(!maps::downloads::can_reset(g_downloads))press(s_action+1,action(1),"CHECK\nCATALOG");
    acted=check_or_reset();
  } else if(action(3).contains(x,y)&&maps::downloads::can_retry(g_downloads)) {
    press(s_action+3,action(3),"RETRY\nLAST");(void)maps::downloads::retry();acted=true;
  } else if(action(2).contains(x,y)) {
    maps::downloads::Entry pack;
    if(!maps::downloads::entry(g_download_index,&pack)||!pack.installed)press(s_action+2,action(2),"DOWNLOAD/\nRESUME");
    acted=download_or_explain();
  }
  maps::downloads::Entry pack;
  for(int row=0;row<visible_rows();++row)
    if(layout::list_row(row).contains(x,y)&&g_download_scroll+row<count&&maps::downloads::entry(g_download_scroll+row,&pack))
      g_download_index=g_download_scroll+row;
  if(acted||old_scroll!=g_download_scroll||old_index!=g_download_index) {
    (void)maps::downloads::snapshot(&g_downloads);g_dirty=true;
  }
}
void touch_inventory(int x,int y) {
  const bool setup=in_setup();
  const auto action=[&](int i) {return layout::list_action(i,setup);};
  const int count=g_packs.count;
  if(g_details&&layout::list_area(setup).contains(x,y)) {g_details=false;g_dirty=true;return;}   // back to the list
  for(int row=0;row<visible_rows();++row)if(layout::list_row(row).contains(x,y)) {
    if(g_scroll+row<count)g_index=g_scroll+row;
    g_dirty=true;return;
  }
  if(layout::kListUp.contains(x,y)) {press(s_up,layout::kListUp,"UP");g_details=false;g_scroll=std::max(0,g_scroll-1);}
  else if(layout::kListDown.contains(x,y)) {
    press(s_down,layout::kListDown,"DOWN");g_details=false;
    g_scroll=std::min(std::max(0,count-visible_rows()),g_scroll+1);
  } else if(action(0).contains(x,y)) {press(s_action,action(0),"RESCAN");maps::rescan();g_packs.loaded=false;}
  else if(action(1).contains(x,y)) {press(s_action+1,action(1),"DETAILS");g_details=!g_details;}
  else if(action(2).contains(x,y)) {press(s_action+2,action(2),"GET MAPS",kGreen);open_download_view();}
  else if(action(3).contains(x,y)&&count&&g_hooks.pack) {
    if(g_packs.packs[std::clamp(g_index,0,count-1)].usable)press(s_action+3,action(3),"USE THIS\nMAP",kGreen);
    use_selected_map();
  }
}
void touch_compact(int x,int y,bool new_press) {
  const bool setup=in_setup();
  if(maps_step()&&layout::list_area(setup).contains(x,y)) {
    bool scrolled=false;list_drag(y,new_press,40,&scrolled);
    if(scrolled)return;
  }
  if(setup&&new_press&&(setup_ui::input_active()||((g_flow.step==setup::Step::network||(location_step()&&g_location_menu))&&
      layout::kSetupContent.contains(x,y)))) {setup_touch(x,y);return;}
  if(g_edit) {if(new_press)touch_edit(x,y);return;}
  if(picking()) {
    if(new_press) {
      g_drag=false;
      if(layout::kLatitude.contains(x,y)) {begin_edit(1);return;}
      if(layout::kLongitude.contains(x,y)) {begin_edit(2);return;}
      // Overlay controls take precedence over panning the map underneath.
      for(const Rect& r:{layout::kZoomIn,layout::kZoomOut,layout::kPanUp,layout::kPanLeft,layout::kPanRight,layout::kPanDown,
                         layout::kLabels,layout::use_location(setup)})
        if(r.contains(x,y)) {touch_picker(x,y);return;}
    }
    if(layout::kMap.contains(x,y)) {map_touch(x,y,new_press);return;}
  }
  if(!new_press)return;
  if(layout::kCancel.contains(x,y)) {
    press(s_cancel,layout::kCancel,maps_step()&&g_download_view?"BACK":"CANCEL",kAccent,cui::kBody);cancel();return;
  }
  if(setup) {
    const Rect back=picking()?layout::kPickerBack:layout::kBack;
    if(g_flow.step!=setup::Step::welcome&&back.contains(x,y)) {
      press(s_back,back,"BACK",kAccent,cui::kBody);(void)control(Control::back);return;
    }
    if(picking()?layout::kSkip.contains(x,y):layout::kContinue.contains(x,y)) {
      if(picking())press(s_skip,layout::kSkip,"SKIP",kAccent,cui::kBody);
      else press(s_continue,layout::kContinue,g_flow.step==setup::Step::complete?"FINISH":"CONTINUE",kGreen,cui::kBody);
      (void)control(g_flow.step==setup::Step::complete?Control::finish:Control::next);return;
    }
    if(g_flow.step==setup::Step::welcome&&layout::kQuickStart.contains(x,y)) {
      press(s_quick,layout::kQuickStart,"QUICK START",kGreen,cui::kBody);(void)control(Control::quick_start);return;
    }
  }
  if(maps_step()) {if(g_download_view)touch_downloads(x,y);else touch_inventory(x,y);}
}

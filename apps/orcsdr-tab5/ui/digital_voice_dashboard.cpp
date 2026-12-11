#include "digital_voice_dashboard.hpp"
#include "../core/freq_match.hpp"
#include "digital_voice_dashboard_paint.hpp"
#include "digital_voice_live_common.hpp"
#include "dashboard_info_button.hpp"
#include "dv_bandplan.hpp"
#include "dv_p25p2.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

namespace orcsdr::digital_voice_ui {
namespace {
using layout::Rect;
using namespace paint;
using live_common::ModeInfo;using live_common::scan_is_running;using live_common::scan_mode_info;using live_common::rf_trace;
// The bottom tab bar, in the order of the work: DISCOVER finds what is here, SCAN listens for calls on it, then the rest.
constexpr const char* kTabs[]={"DISCOVER","SCAN","LIVE","LAST HEARD","SYSTEMS","SIGNAL","SETUP"};
constexpr View kTabView[]={View::discover,View::explore,View::live,View::last_heard,View::systems,View::signal,View::setup};
static_assert(sizeof(kTabs)/sizeof(kTabs[0]) == layout::kTabCount && sizeof(kTabView)/sizeof(kTabView[0]) == layout::kTabCount);

void number(char (&out)[36],uint32_t n) {std::snprintf(out,sizeof(out),"%lu",static_cast<unsigned long>(n));}
// Draw one widget with diff painting: only the calls that changed since its last paint reach the screen. When its structure changed
// (a different number of calls) it is drawn once more in full.
enum Slot : unsigned {kSlotVoice=16,kSlotPage=0,kSlotSysFrame=1,kSlotSysTail=2,kSlotSysRow=3,kSlotSysFacts=7,kSlotDiscFrame=8,kSlotDiscProgress=9,kSlotDiscResult=10,kSlotDiscButtons=11,kSlotDiscRow=12};
template<class F> void widget(Paint& p,unsigned id,uint16_t bg,F fn) {
  p.use(id,bg);fn();
  if(p.done()) {p.use(id,bg);fn();p.done();}
}
// The protocol's area code, shown with the same widget for every protocol: DMR colour code, NXDN RAN (RAN 0 is valid).
void area_text(char (&out)[16],Protocol pr,uint8_t cc,bool ccv,uint8_t ran,bool ranv) {
  out[0]=0;
  if(pr==Protocol::dmr&&ccv)std::snprintf(out,sizeof(out),"CC%u",static_cast<unsigned>(cc));
  else if((pr==Protocol::nxdn48||pr==Protocol::nxdn96)&&ranv)std::snprintf(out,sizeof(out),"RAN %u",static_cast<unsigned>(ran));
}
void call_identity(Paint& p,const Snapshot& s,Rect card,int x,int y) {
  char v[36]{};
  p.title("CALL / IDENTITY",x,y,card);
  if (s.protocol == Protocol::ysf && trusted_identity(s)) {          // System Fusion identifies stations by callsign, not number
    p.fact("SOURCE",s.ysf_source[0]?s.ysf_source:"UNKNOWN",x,y+52,card,s.ysf_source[0]?kGreen:kAmber);
    p.fact("DESTINATION",s.ysf_destination[0]?s.ysf_destination:"UNKNOWN",x,y+92,card,s.ysf_destination[0]?kGreen:kAmber);
    p.fact("CALL TYPE","UNKNOWN",x,y+132,card);
    return;
  }
  if (s.protocol == Protocol::dstar && trusted_identity(s) && s.dstar_header_valid) {   // D-STAR: callsigns from the radio header
    p.fact("SOURCE",s.dstar_my[0]?s.dstar_my:"UNKNOWN",x,y+52,card,s.dstar_my[0]?kGreen:kAmber);
    p.fact("DESTINATION",s.dstar_ur[0]?s.dstar_ur:"UNKNOWN",x,y+92,card,s.dstar_ur[0]?kGreen:kAmber);
    p.fact("CALL TYPE","UNKNOWN",x,y+132,card);
    return;
  }
  if (!trusted_identity(s) || !s.has_source) {
    p.fact("SOURCE","UNKNOWN",x,y+52,card,kAmber);
  } else {
    number(v,s.source_id);p.fact("SOURCE",v,x,y+52,card,kGreen);
  }
  if (!trusted_identity(s) || !s.has_destination) {
    p.fact("DEST / TG","UNKNOWN",x,y+92,card,kAmber);
  } else {
    number(v,s.destination_id);
    if(s.destination_label[0]){char w[64];std::snprintf(w,sizeof(w),"%s %.14s",v,s.destination_label);p.fact(s.group_call?"TALKGROUP":"DESTINATION",w,x,y+92,card,kGreen);}
    else p.fact(s.group_call?"TALKGROUP":"DESTINATION",v,x,y+92,card,kGreen);
  }
  p.fact("CALL TYPE",(!trusted_identity(s)||!s.has_destination)?"UNKNOWN":s.group_call?"GROUP":"PRIVATE",x,y+132,card);
}
void protocol_facts(Paint& p,const Snapshot& s,Rect card,int x,int y) {
  char v[36]{};
  p.title("PROTOCOL FIELDS",x,y,card);
  if (s.protocol == Protocol::dmr) {
    if(s.colour_code_valid){std::snprintf(v,sizeof(v),"%u",s.colour_code);p.fact("COLOR CODE",v,x,y+52,card,kGreen);}
    else p.fact("COLOR CODE","UNKNOWN",x,y+52,card,kAmber);
    if(s.timeslot_valid && (s.timeslot==1||s.timeslot==2)){
      std::snprintf(v,sizeof(v),"TS%u",s.timeslot);p.fact("TIME SLOT",v,x,y+92,card,kGreen);
    } else p.fact("TIME SLOT","UNKNOWN",x,y+92,card,kAmber);
  } else if (s.protocol==Protocol::p25_phase1 || s.protocol==Protocol::p25_phase2) {
    if (s.nac_valid){std::snprintf(v,sizeof(v),"%03X",s.nac);p.fact("NAC",v,x,y+52,card,kGreen);}
    else p.fact("NAC","UNKNOWN",x,y+52,card,kAmber);
    if(s.protocol==Protocol::p25_phase2)p.fact("PHASE II",dv_p25p2::kLiveAudio?"CLEAR VOICE ONLY":"VOICE UNSUPPORTED",x,y+92,card,dv_p25p2::kLiveAudio?kGreen:kAmber);
  } else if (s.protocol==Protocol::nxdn48 || s.protocol==Protocol::nxdn96) {
    const bool ran=s.ran_valid && s.evidence>=Evidence::integrity_valid;
    if(ran){std::snprintf(v,sizeof(v),"%u",s.ran);p.fact("RAN",v,x,y+52,card,kGreen);}
    else p.fact("RAN","UNKNOWN",x,y+52,card,kAmber);
    p.fact("CHANNEL",s.nxdn.channel_valid && s.evidence>=Evidence::integrity_valid?
           nxdn_channel_name(s.nxdn.channel):"UNKNOWN",x,y+92,card,kAmber);
    p.fact("SYSTEM",s.nxdn.topology_valid && s.evidence>=Evidence::integrity_valid?
           nxdn_topology_name(s.nxdn.topology):"UNKNOWN",x,y+132,card,kAmber);
    if(s.nxdn.channel_number_valid && s.evidence>=Evidence::integrity_valid) {
      std::snprintf(v,sizeof(v),"%u",s.nxdn.channel_number);
      p.fact("CHANNEL #",v,x,y+172,card,kGreen);
    }
  } else if(s.protocol==Protocol::dstar) {
    p.fact("MY CALL",s.dstar_header_valid&&s.dstar_my[0]?s.dstar_my:"UNKNOWN",x,y+52,card,s.dstar_header_valid&&s.dstar_my[0]?kGreen:kAmber);
    p.fact("UR CALL",s.dstar_header_valid&&s.dstar_ur[0]?s.dstar_ur:"UNKNOWN",x,y+92,card,s.dstar_header_valid&&s.dstar_ur[0]?kGreen:kAmber);
  } else if (s.protocol==Protocol::ysf) {
    if (s.ysf_fich_valid){std::snprintf(v,sizeof(v),"%08lX",static_cast<unsigned long>(s.ysf_fich_raw));p.fact("FICH RAW",v,x,y+52,card,kGreen);}
    else p.fact("FICH RAW","UNKNOWN",x,y+52,card,kAmber);
    p.fact("CALLSIGN",s.ysf_source[0]?s.ysf_source:"NOT RECEIVED",x,y+92,card,s.ysf_source[0]?kGreen:kAmber);
  } else {
    p.fact("MODE","NOT VERIFIED",x,y+52,card,kAmber);
  }
}
constexpr Rect kInfoButton{info_button::kX,info_button::kY,info_button::kW,info_button::kH};   // in the header, the same place on every dashboard
constexpr Rect kMatchButton{1130,114,126,34};        // context strip: look this frequency up
constexpr Rect kStripFreq{380,114,520,34};           // SIGNAL: the tuned frequency in the context strip; tapping it opens the direct-tune number pad
void context(Paint& p,const Snapshot& s,Density mode,bool info,View view,bool match) {
  const Rect r{layout::kContext.x,layout::kContext.y,kMatchButton.x-10-layout::kContext.x,layout::kContext.h};   // the strip ends before MATCH
  p.fillRoundRect(r.x,r.y,r.w,r.h,6,kPanel);
  p.drawRoundRect(r.x,r.y,r.w,r.h,6,kEdge);
  p.text("DIGITAL VOICE  /  RECEIVE ONLY",r.x+14,r.y+r.h/2,kCyan,2,r);
  if(view==View::signal) {                  // SIGNAL names the frequency it is looking at, large, where the density label sits on the other screens
    uint32_t hz=0;
    char f[32];
    if(live_common::tuned_frequency(s,&hz)&&(scan_is_running(s)||s.follow_active||s.discover_running||s.has_frequency)) std::snprintf(f,sizeof(f),"%lu.%06lu MHz",static_cast<unsigned long>(hz/1000000u),static_cast<unsigned long>(hz%1000000u));
    else std::snprintf(f,sizeof(f),"-- MHz");
    p.text(f,r.x+410,r.y+r.h/2,hz?kWhite:kMuted,3,r);
    p.text("TAP TO TUNE",r.x+700,r.y+r.h/2,kMuted,2,r);
  } else {
    p.text(mode==Density::discovery_first?"DISCOVERY FIRST":"ANALYSIS FIRST",r.x+540,r.y+r.h/2,kGreen,2,r);
  }
  p.text(origin_name(s.origin),r.x+864,r.y+r.h/2,
         s.origin==Origin::live?kWhite:kAmber,2,r);
  p.button("MATCH",kMatchButton,true,match);
  info_button::draw(p.g,info);              // the help card for this screen: the standard header (i)
}
void nav(Paint& p,const UiState& state) {
  p.fillRect(0,642,1280,78,kBg);
  for(int i=0;i<layout::kTabCount;++i)
    p.button(kTabs[i],layout::tab(i),true,state.view==kTabView[i]||(i==4&&state.view==View::follow));
}
// ---- Voice audio panel (LIVE page). Retained widget: repainted alone, inside its own rectangle, when audio_revision moves.
Rect voice_rect(Density d) {
  const auto a=layout::kBasicHero,b=layout::kAdvancedFacts;
  return d==Density::discovery_first?Rect{a.x+12,a.y+372,a.w-24,100}:Rect{b.x+12,b.y+330,b.w-24,100};
}
constexpr int kListenBtnW=96,kListenBtnStep=100;
Rect listen_button(Rect r,int i) {return {r.x+r.w-4*kListenBtnStep+i*kListenBtnStep,r.y+8,kListenBtnW,40};}
uint16_t phase_color(VoicePhase ph) {
  switch(ph) {
    case VoicePhase::decoding:return kGreen;
    case VoicePhase::silence_frame:case VoicePhase::buffering:case VoicePhase::acquiring:case VoicePhase::call_ended:return kCyan;
    case VoicePhase::degraded:case VoicePhase::privacy_unknown:case VoicePhase::muted:return kAmber;
    case VoicePhase::protected_voice:return kRed;
    case VoicePhase::listening:return kWhite;
    default:return kMuted;
  }
}
void voice_panel_body(Paint& p,const Snapshot& s,Density d) {
  const Rect r=voice_rect(d);
  const VoiceAudioView& v=s.voice;
  p.fillRect(r.x,r.y,r.w,r.h,kPanel);
  p.drawFastHLine(r.x+6,r.y-2,r.w-12,kEdge);
  p.text(voice_phase_name(v.phase),r.x+8,r.y+28,phase_color(v.phase),2,r);
  char t[80];
  if(v.active_slot&&v.phase!=VoicePhase::protected_voice&&v.source_id)
    std::snprintf(t,sizeof(t),"SLOT %u  %lu>%lu  %s",static_cast<unsigned>(v.active_slot),static_cast<unsigned long>(v.source_id),
                  static_cast<unsigned long>(v.destination_id),v.group_call?"GROUP":"PRIVATE");
  else if(v.privacy_ts1==2||v.privacy_ts2==2)std::snprintf(t,sizeof(t),"AUDIO WITHHELD - NO DECODE");
  else std::snprintf(t,sizeof(t),"%s  SLOT1 %s  SLOT2 %s",listen_mode_name(v.listen),v.privacy_ts1==1?"CLEAR":"-",v.privacy_ts2==1?"CLEAR":"-");
  p.label(t,r.x+8,r.y+58,r);
  std::snprintf(t,sizeof(t),"SP %lu SIL %lu ERR %lu BUF %ums",static_cast<unsigned long>(v.speech_frames),
                static_cast<unsigned long>(v.silence_frames),static_cast<unsigned long>(v.error_frames),static_cast<unsigned>(v.buffered_ms));
  p.label(t,r.x+8,r.y+86,r);
  for(int i=0;i<4;++i) {
    const bool sel=static_cast<int>(v.listen)==i;
    p.button(i==0?"AUTO":i==1?"SLOT 1":i==2?"SLOT 2":"MUTE",listen_button(r,i),v.available,sel);
  }
  // 8-segment level meter under the buttons (coarse: one repaint per segment change at most)
  // Right-aligned and narrow: the two text lines on its left use the rest of the panel in either density.
  const int bx=r.x+r.w-8*18,by=r.y+62;
  for(int i=0;i<8;++i)
    p.fillRect(bx+i*18,by,14,26,i<v.level?(i<6?kGreen:kAmber):kEdge);
}
// The voice panel has its own slot: the page's calls never shift when the panel's phase makes more or fewer calls.
void voice_panel(Paint& p,const Snapshot& s,Density d) {
  Paint::Saved outer;p.save(outer);
  widget(p,kSlotVoice,kPanel,[&]{voice_panel_body(p,s,d);});
  p.restore(outer);
}
[[maybe_unused]] void live_discovery(Paint& p,const Snapshot& s) {
  const auto a=layout::kBasicHero,b=layout::kBasicFacts;
  p.card(a);p.card(b);
  p.title("CURRENT ACTIVITY",a.x+20,a.y+32,a);
  p.text(protocol_name(s.protocol),a.x+20,a.y+79,kCyan,3,a);
  p.label(integration_name(s.protocol),a.x+20,a.y+126,a);
  p.hr(a.x+18,a.y+160,a.w-36);
  call_identity(p,s,a,a.x+20,a.y+197);
  p.hr(a.x+18,a.y+368,a.w-36);
  voice_panel(p,s,Density::discovery_first);

  protocol_facts(p,s,b,b.x+18,b.y+32);
  p.hr(b.x+18,b.y+218,b.w-36);
  p.label("ENC / PRIVACY",b.x+18,b.y+271,b);
  p.text(s.encryption_known?(s.is_encrypted?"ENCRYPTED":"CLEAR FLAG"):
         "UNKNOWN",b.x+18,b.y+310,
         s.encryption_known?(s.is_encrypted?kRed:kGreen):kAmber,2,b);
  p.label("No inference from missing bits",b.x+18,b.y+416,b);   // must fit the 426 px panel at 12 px per character
}
void live_analysis(Paint& p,const Snapshot& s) {
  const auto a=layout::kAdvancedMain,b=layout::kAdvancedFacts;
  p.card(a);p.card(b);
  call_identity(p,s,a,a.x+18,a.y+32);
  p.hr(a.x+18,a.y+203,a.w-36);
  p.fact("PROTOCOL",protocol_name(s.protocol),a.x+18,a.y+245,a);
  p.fact("VOICE",voice_phase_name(s.voice.phase),a.x+18,a.y+292,a,phase_color(s.voice.phase));
  p.fact("ENC",s.encryption_known?(s.is_encrypted?"ENCRYPTED":"CLEAR FLAG"):"UNKNOWN",
         a.x+18,a.y+339,a,s.encryption_known?(s.is_encrypted?kRed:kGreen):kAmber);
  p.label(origin_name(s.origin),a.x+18,a.y+426,a);
  protocol_facts(p,s,b,b.x+18,b.y+32);
  p.hr(b.x+18,b.y+215,b.w-36);
  p.title("INTEGRITY",b.x+18,b.y+252,b);
  p.fact("IDENTITY GATE",trusted_identity(s)?"PASSED":"NOT MET",b.x+18,b.y+302,b,
         trusted_identity(s)?kGreen:kAmber);
  voice_panel(p,s,Density::analysis_first);
}
Rect heard_listen_button(const Rect& b) {return {b.x+18,b.y+414,b.w-36,44};}
void last_heard(Paint& p,const Snapshot& s,Density mode,uint8_t offset,uint8_t selected) {
  const auto a=mode==Density::discovery_first?layout::kBasicHero:layout::kAdvancedMain;
  const auto b=mode==Density::discovery_first?layout::kBasicFacts:layout::kAdvancedFacts;
  p.card(a);p.card(b);
  p.title("LAST HEARD (CONFIRMED VOICE)",a.x+18,a.y+32,a);
  p.label("CLOCK   PROTOCOL   SOURCE   DESTINATION",a.x+18,a.y+68,a);
  if (!s.last_heard_available) {
    p.text("HISTORY NOT INTEGRATED",a.x+18,a.y+146,kAmber,2,a);
  } else if(s.history_count==0) {
    p.text("NO CONFIRMED VOICE HEARD",a.x+18,a.y+146,kMuted,2,a);
  } else {
    const size_t size=std::min<size_t>(s.history_count,kHistory);
    for(size_t row=0;row<6&&row+offset<size;++row) {
      const Heard& h=s.history[row+offset];
      int y=a.y+113+int(row)*52;
      char who[40],area[16],slot[8]{};
      if(h.evidence==Evidence::identity_valid&&h.has_source&&h.has_destination)
        std::snprintf(who,sizeof(who),"%lu>%lu",static_cast<unsigned long>(h.source_id),static_cast<unsigned long>(h.destination_id));
      else if(h.evidence==Evidence::identity_valid&&h.has_source)std::snprintf(who,sizeof(who),"%lu",static_cast<unsigned long>(h.source_id));
      else if((h.protocol==Protocol::ysf||h.protocol==Protocol::dstar)&&h.evidence==Evidence::identity_valid&&h.label[0])std::snprintf(who,sizeof(who),"%.10s",h.label);
      else std::snprintf(who,sizeof(who),"ID UNKNOWN");
      area_text(area,h.protocol,h.colour_code,h.colour_code_valid,h.ran,h.ran_valid);
      if(h.timeslot_valid&&(h.timeslot==1||h.timeslot==2))std::snprintf(slot,sizeof(slot),"TS%u",static_cast<unsigned>(h.timeslot));
      char v[96];std::snprintf(v,sizeof(v),"%s  %s  %s  %s %s",h.has_time?h.time_utc:"TIME ?",protocol_name(h.protocol),who,area,slot);
      if(row+offset==selected)p.fillRoundRect(a.x+12,y-17,a.w-24,40,4,kSelected);
      p.text(v,a.x+20,y,(h.evidence==Evidence::identity_valid)?kGreen:kMuted,2,a);
      p.hr(a.x+18,y+24,a.w-36);
    }
  }
  p.title("SELECTED EVENT",b.x+18,b.y+32,b);
  const char* footer="No guessed times / aliases / IDs";
  if(!s.last_heard_available||selected>=s.history_count) {
    p.label("SELECT AN OBSERVED EVENT",b.x+18,b.y+103,b);
  } else {
    const Heard& h=s.history[selected];
    if(h.frequency_hz) {
      char hdr[48];
      std::snprintf(hdr,sizeof(hdr),"%s  %lu.%04lu MHz",protocol_name(h.protocol),
                    static_cast<unsigned long>(h.frequency_hz/1000000u),
                    static_cast<unsigned long>((h.frequency_hz%1000000u)/100u));
      p.text(hdr,b.x+18,b.y+105,kWhite,2,b);
    } else {
      p.text(protocol_name(h.protocol),b.x+18,b.y+105,kWhite,2,b);
    }
    p.fact("ORIGIN",origin_name(h.origin),b.x+18,b.y+153,b,kAmber);
    char v[36];
    if(h.evidence==Evidence::identity_valid && h.has_source) {
      number(v,h.source_id);p.fact("SOURCE",v,b.x+18,b.y+206,b,kGreen);
    } else if((h.protocol==Protocol::ysf||h.protocol==Protocol::dstar)&&h.evidence==Evidence::identity_valid&&h.label[0]) p.fact("SOURCE",h.label,b.x+18,b.y+206,b,kGreen);
    else p.fact("SOURCE","UNKNOWN",b.x+18,b.y+206,b,kAmber);
    if(h.evidence==Evidence::identity_valid && h.has_destination) {
      number(v,h.destination_id);
      if(h.label[0]){char w[64];std::snprintf(w,sizeof(w),"%s %.14s",v,h.label);p.fact("DEST",w,b.x+18,b.y+252,b,kGreen);}
      else p.fact("DEST",v,b.x+18,b.y+252,b,kGreen);
    } else p.fact("DEST","UNKNOWN",b.x+18,b.y+252,b,kAmber);
    p.fact("EVIDENCE",evidence_name(h.evidence),b.x+18,b.y+301,b);
    char area[16];area_text(area,h.protocol,h.colour_code,h.colour_code_valid,h.ran,h.ran_valid);
    if(area[0]&&h.evidence>=Evidence::integrity_valid) {
      char slot[48];
      if(h.timeslot_valid&&(h.timeslot==1||h.timeslot==2))
        std::snprintf(slot,sizeof(slot),"%s  TS%u  %s",area,static_cast<unsigned>(h.timeslot),h.has_destination?(h.group_call?"GROUP":"PRIVATE"):"");
      else std::snprintf(slot,sizeof(slot),"%s",area);
      p.fact(h.protocol==Protocol::dmr?"COLOUR":"AREA",slot,b.x+18,b.y+352,b,kGreen);
    }
    if(h.picked[0]){char mine[48];std::snprintf(mine,sizeof(mine),"MY: %s",h.picked);p.text(mine,b.x+18,b.y+389,kCyan,2,b);}   // one line: a labelled fact cut the name short
    if(can_listen(h)) {
      footer="";                       // the button takes that space; drawn (empty) first so the old text is cleared under it
      p.label(footer,b.x+18,b.y+421,b);
      char go[32];
      std::snprintf(go,sizeof(go),"LISTEN %lu.%04lu MHz",static_cast<unsigned long>(h.frequency_hz/1000000u),
                    static_cast<unsigned long>((h.frequency_hz%1000000u)/100u));
      p.button(go,heard_listen_button(b),s.can_follow);
    }
  }
  if(s.history_count>6 && s.last_heard_available) {
    p.button("PREV",{a.x+18,a.y+418,94,42},offset>0);
    p.button("NEXT",{a.x+124,a.y+418,94,42},static_cast<size_t>(offset)+6<s.history_count);
  }
  if(footer[0])p.label(footer,b.x+18,b.y+421,b);
}
unsigned list_total(const Snapshot& s) {return s.db_systems>s.systems_hidden?s.db_systems-s.systems_hidden:0u;}
Rect sys_filter_btn(const Rect& a) {return {a.x+a.w-390,a.y+10,184,42};}
Rect sys_sort_btn(const Rect& a) {return {a.x+a.w-198,a.y+10,184,42};}
unsigned sys_count(const Snapshot& s) {
  return s.systems_available?std::min<unsigned>(s.observed_system_count,kObservedSystems):0;
}
uint32_t fnv_bytes(uint32_t h,const void* d,size_t n) {
  const auto* b=static_cast<const uint8_t*>(d);
  for(size_t i=0;i<n;++i){h^=b[i];h*=16777619u;}
  return h;
}
template<class T> uint32_t fnv_val(uint32_t h,const T& v) {return fnv_bytes(h,&v,sizeof(v));}
// What one Systems row shows, as a number: the row is repainted only when this changes (no page repaint on a bare revision).
uint32_t sys_row_sig(const ObservedSystem& y,bool selected) {
  uint32_t h=2166136261u;
  h=fnv_val(h,y.protocol);h=fnv_val(h,y.evidence);h=fnv_val(h,y.colour_code);h=fnv_val(h,y.colour_code_valid);
  h=fnv_val(h,y.ran);h=fnv_val(h,y.ran_valid);h=fnv_val(h,y.topology);h=fnv_val(h,y.topology_valid);
  for(const char c:y.picked)h=fnv_val(h,c);
  h=fnv_val(h,y.has_frequency);h=fnv_val(h,y.frequency_hz);h=fnv_val(h,y.talkgroup_count);
  h=fnv_val(h,y.subscriber_count);h=fnv_val(h,y.heard_count);h=fnv_bytes(h,y.last_time,sizeof(y.last_time));
  h=fnv_val(h,y.role_flags);h=fnv_val(h,y.has_sys);h=fnv_val(h,y.net_id);h=fnv_val(h,y.site_id);
  h=fnv_val(h,y.network_sites);h=fnv_val(h,y.suspected_ghost);
  h=fnv_val(h,y.group_site_n);for(unsigned k=0;k<ObservedSystem::kSiteSlots;++k)h=fnv_val(h,y.group_site_hz[k]);
  h=fnv_val(h,y.top_talkgroup_n);if(y.top_talkgroup_n)h=fnv_val(h,y.top_talkgroups[0]);
  return fnv_val(h,selected);
}
// What the right-hand panel shows (database totals, the selected system's talkgroups and units, the save button).
uint32_t sys_facts_sig(const Snapshot& s,const UiState& u,unsigned count) {
  uint32_t h=2166136261u;
  h=fnv_val(h,s.evidence);h=fnv_val(h,s.db_available);h=fnv_val(h,s.db_systems);h=fnv_val(h,s.db_talkgroups);
  h=fnv_val(h,s.db_subscribers);h=fnv_val(h,s.can_save_channel);h=fnv_val(h,s.can_follow);h=fnv_val(h,count);
  if(count) {
    const auto& y=s.observed_systems[std::min<unsigned>(u.selected_system,count-1)];
    h=fnv_val(h,y.talkgroup_count);h=fnv_val(h,y.subscriber_count);h=fnv_val(h,y.top_talkgroup_n);h=fnv_val(h,y.top_subscriber_n);
    h=fnv_val(h,y.role_flags);h=fnv_val(h,y.has_sys);h=fnv_val(h,y.net_id);h=fnv_val(h,y.site_id);h=fnv_val(h,y.suspected_ghost);
    h=fnv_val(h,y.network_sites);h=fnv_val(h,y.group_site_n);
    for(unsigned i=0;i<kTopIds;++i){h=fnv_val(h,y.top_talkgroups[i]);h=fnv_val(h,y.top_subscribers[i]);}
    for(unsigned k=0;k<ObservedSystem::kSiteSlots;++k)h=fnv_val(h,y.group_site_hz[k]);
  }
  return h;
}
void systems_row(Paint& p,const Snapshot& s,const UiState& u,Rect a,unsigned i) {
  const auto& sys=s.observed_systems[i];
  const int yy=a.y+93+static_cast<int>(i)*76;
  p.fillRoundRect(a.x+11,yy-17,a.w-22,70,4,i==u.selected_system?kSelected:kPanel);   // this row only, painted over itself
  p.text(protocol_name(sys.protocol),a.x+18,yy,
         sys.suspected_ghost?kAmber:(sys.evidence>=Evidence::integrity_valid?kGreen:kAmber),2,a);
  const bool verified=sys.evidence>=Evidence::integrity_valid;
  char area[16];area_text(area,sys.protocol,sys.colour_code,sys.colour_code_valid,sys.ran,sys.ran_valid);
  if(area[0]&&verified)p.text(area,a.x+210,yy,kWhite,2,a);
  if(sys.picked[0]) {
    char mine[48];std::snprintf(mine,sizeof(mine),"MY: %s",sys.picked);
    p.text(mine,a.x+(area[0]&&verified?320:210),yy,kCyan,2,Rect{a.x,a.y,a.w-108,a.h});
  } else if(sys.has_sys&&verified) {
    char net[36];
    if(sys.network_sites>1) std::snprintf(net,sizeof(net),"NET %u (%u SITES)",static_cast<unsigned>(sys.net_id),static_cast<unsigned>(sys.network_sites));
    else std::snprintf(net,sizeof(net),"NET %u S%u",static_cast<unsigned>(sys.net_id),static_cast<unsigned>(sys.site_id));
    p.text(net,a.x+320,yy,kCyan,2,a);
  } else if(sys.network_sites>1&&verified) {
    char net[24];
    std::snprintf(net,sizeof(net),"(%u SITES)",static_cast<unsigned>(sys.network_sites));
    p.text(net,a.x+320,yy,kCyan,2,a);
  } else if(sys.topology_valid&&verified) {
    p.label(nxdn_topology_name(sys.topology),a.x+(area[0]&&verified?320:210),yy,a);
  } else if(!(area[0]&&verified)) {
    p.label("SYSTEM TYPE UNKNOWN",a.x+210,yy,a);
  }
  const bool rv=(sys.role_flags&2u)!=0,rc=(sys.role_flags&1u)!=0,rd=(sys.role_flags&4u)!=0;
  const char* rtag=sys.suspected_ghost?"GHOST?":(rv&&rc)?"MIXED":rv?"VOICE":rc?"CTRL":rd?"DATA":"";
  if(rtag[0]) {
    const uint16_t rcol=sys.suspected_ghost?kAmber:rv?kGreen:rc?kCyan:kWhite;
    p.text(rtag,a.x+a.w-96,yy,rcol,2,a);
  }
  char val[160];
  if(sys.has_frequency) {
    if(sys.talkgroup_count==1&&sys.top_talkgroup_n>=1) {
      std::snprintf(val,sizeof(val),"%lu.%06lu MHz  TG %lu  %u UNITS  HEARD %lu%s%s",
          static_cast<unsigned long>(sys.frequency_hz/1000000),static_cast<unsigned long>(sys.frequency_hz%1000000),
          static_cast<unsigned long>(sys.top_talkgroups[0]),static_cast<unsigned>(sys.subscriber_count),
          static_cast<unsigned long>(sys.heard_count),sys.last_time[0]?"  ":"",sys.last_time);
    } else {
      std::snprintf(val,sizeof(val),"%lu.%06lu MHz  %u TG  %u UNITS  HEARD %lu%s%s",
          static_cast<unsigned long>(sys.frequency_hz/1000000),static_cast<unsigned long>(sys.frequency_hz%1000000),
          static_cast<unsigned>(sys.talkgroup_count),static_cast<unsigned>(sys.subscriber_count),
          static_cast<unsigned long>(sys.heard_count),sys.last_time[0]?"  ":"",sys.last_time);
    }
  } else std::snprintf(val,sizeof(val),"FREQUENCY UNKNOWN");
  p.label(val,a.x+18,yy+31,a);
  p.hr(a.x+18,yy+51,a.w-36);
}
void systems_facts(Paint& p,const Snapshot& s,const UiState& u,Rect b,unsigned count) {
  constexpr int kDx=140;   // value column: wide enough for "INTEGRITY VALIDATED" and "10 SYS  3 TG  5 U" inside the panel
  p.fillRect(b.x+10,b.y+90,b.w-20,300,kPanel);
  p.fact("RF LOCK",evidence_name(s.evidence),b.x+18,b.y+110,b,kWhite,kDx);
  if(s.db_available) {
    char t[40];std::snprintf(t,sizeof(t),"%u SYS  %u TG  %u U",static_cast<unsigned>(s.db_systems),
                             static_cast<unsigned>(s.db_talkgroups),static_cast<unsigned>(s.db_subscribers));
    p.fact("DATABASE",t,b.x+18,b.y+156,b,kGreen,kDx);
  } else p.fact("DATABASE","NOT AVAILABLE",b.x+18,b.y+156,b,kAmber,kDx);
  if(count) {
    const auto& sys=s.observed_systems[std::min<unsigned>(u.selected_system,count-1)];
    char t[24],ids[64];
    std::snprintf(t,sizeof(t),"%u",static_cast<unsigned>(sys.talkgroup_count));
    p.fact("TALKGROUPS",t,b.x+18,b.y+202,b,sys.talkgroup_count?kGreen:kMuted,kDx);
    ids[0]=0;
    for(unsigned i=0;i<sys.top_talkgroup_n&&i<kTopIds;++i){
      char one[16];std::snprintf(one,sizeof(one),"%s%lu",i?"  ":"",static_cast<unsigned long>(sys.top_talkgroups[i]));
      std::strncat(ids,one,sizeof(ids)-std::strlen(ids)-1);}
    if(ids[0])p.label(ids,b.x+18,b.y+228,b);
    std::snprintf(t,sizeof(t),"%u",static_cast<unsigned>(sys.subscriber_count));
    p.fact("UNITS",t,b.x+18,b.y+266,b,sys.subscriber_count?kGreen:kMuted,kDx);
    ids[0]=0;
    for(unsigned i=0;i<sys.top_subscriber_n&&i<kTopIds;++i){
      char one[16];std::snprintf(one,sizeof(one),"%s%lu",i?"  ":"",static_cast<unsigned long>(sys.top_subscribers[i]));
      std::strncat(ids,one,sizeof(ids)-std::strlen(ids)-1);}
    if(ids[0])p.label(ids,b.x+18,b.y+292,b);
    if(sys.network_sites>1&&sys.group_site_n>0) {
      char sites[72]{};
      const unsigned show_n=std::min<unsigned>(sys.group_site_n,2u);
      for(unsigned k=0;k<show_n;++k) {
        char one[24];
        const char rc=(sys.group_site_role[k]&2u)?'V':(sys.group_site_role[k]&1u)?'C':' ';
        std::snprintf(one,sizeof(one),"%s%lu.%04lu%c",k?" ":"",
            static_cast<unsigned long>(sys.group_site_hz[k]/1000000u),
            static_cast<unsigned long>((sys.group_site_hz[k]%1000000u)/100u),rc==' '?' ':rc);
        std::strncat(sites,one,sizeof(sites)-std::strlen(sites)-1);
      }
      if(sys.network_sites>show_n) {
        char more[12];std::snprintf(more,sizeof(more)," +%u",static_cast<unsigned>(sys.network_sites-show_n));
        std::strncat(sites,more,sizeof(sites)-std::strlen(sites)-1);
      }
      p.fact("SITES",sites,b.x+18,b.y+312,b,kCyan,72);
    }
  }
  p.button("SAVE CHANNEL",{b.x+18,b.y+334,242,48},s.can_save_channel);
  p.button("FOLLOW",{b.x+270,b.y+334,138,48},s.can_follow&&count>0&&s.observed_systems[std::min<unsigned>(u.selected_system,count-1)].has_frequency);
}
void systems(Paint& p,const Snapshot& s,const UiState& u) {
  const auto mode=u.density;
  const auto a=mode==Density::discovery_first?layout::kBasicHero:layout::kAdvancedMain;
  const auto b=mode==Density::discovery_first?layout::kBasicFacts:layout::kAdvancedFacts;
  const unsigned count=sys_count(s);
  widget(p,kSlotSysFrame,kBg,[&]{
    p.card(a);p.card(b);
    p.title("OBSERVED SYSTEMS",a.x+18,a.y+32,a);
    char f[24],o[24];
    std::snprintf(f,sizeof(f),"SHOW: %s",system_filter_name(u.system_filter));
    std::snprintf(o,sizeof(o),"SORT: %s",system_sort_name(u.system_sort));
    p.button(f,sys_filter_btn(a),s.systems_available,u.system_filter!=0);
    p.button(o,sys_sort_btn(a),s.systems_available);
  });
  const auto rows=[&]{
    for(unsigned i=0;i<kObservedSystems;++i) {
      if(i<count) widget(p,kSlotSysRow+i,kPanel,[&]{systems_row(p,s,u,a,i);});
      else if(p.diff&&p.diff->used[kSlotSysRow+i]) {          // a row that went away: clear it, forget it
        p.g.fillRect(a.x+11,a.y+93+static_cast<int>(i)*76-17,a.w-22,70,kPanel);p.diff->reset_slot(kSlotSysRow+i);
      }
    }
  };
  // The empty-list line shares its pixels with the first row. With no rows it goes after them (clearing a row that went away
  // covers it); with rows it goes first, so that erasing the old message cannot cut into a row just drawn.
  if(!count) rows();
  widget(p,kSlotSysTail,kPanel,[&]{
  // Always drawn, empty when there are rows.
  p.text(!s.systems_available?"SYSTEM LEARNING NOT INTEGRATED":count?"":s.systems_hidden?"NO SYSTEMS MATCH THIS FILTER":"NO SYSTEMS OBSERVED",
         a.x+18,a.y+117,s.systems_available?kMuted:kAmber,2,a);
  if(s.systems_available && s.db_systems>kObservedSystems) {
    const unsigned first=u.system_offset;
    p.button("PREV",{a.x+18,a.y+384,94,40},first>0);
    p.button("NEXT",{a.x+124,a.y+384,94,40},static_cast<size_t>(first)+kObservedSystems<list_total(s));
    char r[40];std::snprintf(r,sizeof(r),"%u-%u OF %u",count?first+1:0u,first+count,list_total(s));
    p.label(r,a.x+236,a.y+404,a);
  }
  p.label("Directory matches never become RF evidence",a.x+18,a.y+432,a);
  p.title("SAVE / DISCOVERY",b.x+18,b.y+32,b);
  p.label("No guessed repeater locations",b.x+18,b.y+422,b);
  });
  if(count) rows();
  widget(p,kSlotSysFacts,kPanel,[&]{systems_facts(p,s,u,b,count);});
}
uint32_t sys_shape(const Snapshot& s,const UiState& u,unsigned n) {
  uint32_t h=2166136261u;
  h=fnv_val(h,n);h=fnv_val(h,s.systems_available);h=fnv_val(h,u.system_offset);h=fnv_val(h,s.db_systems);
  h=fnv_val(h,s.systems_hidden);h=fnv_val(h,u.system_filter);h=fnv_val(h,u.system_sort);
  return h;
}
void systems_sigs(const Snapshot& s,const UiState& u,uint32_t* rows,uint32_t& facts,uint32_t& shape) {
  const unsigned n=sys_count(s);
  shape=sys_shape(s,u,n);
  for(unsigned i=0;i<kObservedSystems;++i) rows[i]=i<n?sys_row_sig(s.observed_systems[i],i==u.selected_system):0;
  facts=sys_facts_sig(s,u,n);
}
// Systems page after the first paint: repaint only the rows and the right panel whose content changed.
void systems_update(Paint& p,const Snapshot& s,const UiState& u,uint32_t* rows,uint32_t& facts,uint32_t& shape) {
  const unsigned n=sys_count(s);
  const uint32_t now_shape=sys_shape(s,u,n);
  if(now_shape!=shape) {   // rows appeared or went away: the structure changed, repaint the page once
    systems(p,s,u);
    systems_sigs(s,u,rows,facts,shape);
    return;
  }
  const auto a=u.density==Density::discovery_first?layout::kBasicHero:layout::kAdvancedMain;
  const auto b=u.density==Density::discovery_first?layout::kBasicFacts:layout::kAdvancedFacts;
  for(unsigned i=0;i<n;++i) {
    const uint32_t sig=sys_row_sig(s.observed_systems[i],i==u.selected_system);
    if(sig!=rows[i]) {widget(p,kSlotSysRow+i,kPanel,[&]{systems_row(p,s,u,a,i);});rows[i]=sig;}
  }
  const uint32_t fs=sys_facts_sig(s,u,n);
  if(fs!=facts) {widget(p,kSlotSysFacts,kPanel,[&]{systems_facts(p,s,u,b,n);});facts=fs;}
}
// ---- DISCOVER page (reached from SCAN): direct band toggles, progress, newest systems, SAVE TO LIST ----
struct DiscGeom {Rect a,b,all_btn,none_btn,prog,result,start,save,back,up,down;};
DiscGeom disc_geom(Density d) {
  DiscGeom g{};
  g.a=d==Density::discovery_first?layout::kBasicHero:layout::kAdvancedMain;
  g.b=d==Density::discovery_first?layout::kBasicFacts:layout::kAdvancedFacts;
  g.all_btn={g.a.x+g.a.w-204,g.a.y+10,90,34};
  g.none_btn={g.a.x+g.a.w-106,g.a.y+10,92,34};
  g.prog={g.a.x+14,g.a.y+208,g.a.w-28,156};
  g.result={g.a.x+14,g.a.y+368,g.a.w-28,38};
  g.start={g.a.x+14,g.a.y+414,240,50};
  g.save={g.a.x+264,g.a.y+414,200,50};
  g.back={g.a.x+474,g.a.y+414,122,50};
  g.up={g.b.x+g.b.w-146,g.b.y+8,66,40};
  g.down={g.b.x+g.b.w-74,g.b.y+8,66,40};
  return g;
}
Rect disc_band_btn(const DiscGeom& g,unsigned idx) {
  const int gap=6;
  const int bw=(g.a.w-28-gap*2)/3;
  const int col=static_cast<int>(idx%3),row=static_cast<int>(idx/3);
  return {g.a.x+14+col*(bw+gap),g.a.y+50+row*39,bw,36};   // four rows above the progress panel
}
void disc_mhz(char (&out)[32],uint32_t hz) {
  std::snprintf(out,sizeof(out),"%lu.%06lu MHz",static_cast<unsigned long>(hz/1000000u),static_cast<unsigned long>(hz%1000000u));
}
void disc_mhz_short(char (&out)[32],uint32_t hz) {
  std::snprintf(out,sizeof(out),"%lu.%04lu MHz",static_cast<unsigned long>(hz/1000000u),static_cast<unsigned long>((hz%1000000u)/100u));
}
bool disc_can_save(const Snapshot& s) {return !s.discover_running && s.discover_found>0 && s.can_save_channel;}
Rect disc_mode_btn(const DiscGeom& g,unsigned idx) {
  const int gap=8;
  const int bw=(g.prog.w-12-gap*2)/3;
  return {g.prog.x+6+static_cast<int>(idx)*(bw+gap),g.prog.y+36,bw,74};
}
void disc_progress(Paint& p,const Snapshot& s,const UiState& u,const DiscGeom& g) {
  const Rect r=g.prog;
  p.fillRect(r.x,r.y,r.w,r.h,kPanel);
  const bool run=s.discover_running;
  if(!run&&u.discover_pick_mode) {
    p.text("CHOOSE DISCOVERY MODE",r.x+6,r.y+16,kCyan,2,r);
    const unsigned mins_full=s.band_minutes?s.band_minutes:1u;
    const unsigned mins_fast=std::max(1u,(mins_full+29u)/30u);
    const unsigned mins_deep=std::max(2u,(mins_full+9u)/10u);
    char b0[32],b1[32],b2[32];
    std::snprintf(b0,sizeof(b0),"FAST (~%um)",mins_fast);
    std::snprintf(b1,sizeof(b1),"DEEP (~%um)",mins_deep);
    std::snprintf(b2,sizeof(b2),"FULL (~%um)",mins_full);
    p.button(b0,disc_mode_btn(g,0),true,false);
    p.button(b1,disc_mode_btn(g,1),true,false);
    p.button(b2,disc_mode_btn(g,2),true,false);
    p.label("FAST: wideband   DEEP: peak+avg 6.25k   FULL: every ch",r.x+6,r.y+134,r);
    return;
  }
  const bool sv=run&&s.discover_phase==1;
  const bool dec=run&&s.discover_phase==2;
  const char* mtag=s.discover_mode==1?"FAST":s.discover_mode==2?"DEEP":s.discover_mode==3?"FULL":"";
  char hdr[40];
  if(run&&s.discover_paused) std::snprintf(hdr,sizeof(hdr),"PAUSED (%s)",mtag);
  else if(sv&&mtag[0]) std::snprintf(hdr,sizeof(hdr),"SURVEYING (%s)",mtag);
  else if(dec&&mtag[0]) std::snprintf(hdr,sizeof(hdr),"DECODING (%s)",mtag);
  else if(run&&mtag[0]) std::snprintf(hdr,sizeof(hdr),"DISCOVERING (%s)",mtag);
  else std::snprintf(hdr,sizeof(hdr),"%s",sv?"SURVEYING":dec?"DECODING":run?"DISCOVERING":"READY");
  p.text(hdr,r.x+6,r.y+18,run?kCyan:kWhite,3,r);
  char f[48];
  if(sv&&s.survey_center_hz){char m[32];disc_mhz(m,s.survey_center_hz);std::snprintf(f,sizeof(f),"NOW  %s",m);}
  else if(run&&s.scan.current_frequency_valid){char m[32];disc_mhz(m,s.scan.current_frequency_hz);std::snprintf(f,sizeof(f),"NOW  %s",m);}
  else std::snprintf(f,sizeof(f),run?"NOW  TUNING":"NOW  -");
  p.text(f,r.x+6,r.y+54,kWhite,3,r);
  const Rect bar{r.x+6,r.y+80,r.w-12,18};
  p.fillRect(bar.x,bar.y,bar.w,bar.h,kEdge);
  const long num=sv?static_cast<long>(s.survey_done):(run&&s.scan.planned)?static_cast<long>(s.scan.channel_index):0;
  const long den=sv?static_cast<long>(s.survey_total):static_cast<long>(s.scan.planned);
  // Done part and rest are both painted, so a bar that goes back (a new stage or pass) does not keep its old length.
  const int done=num>0&&den>0?static_cast<int>(std::min<long>(num*(bar.w-2)/den,bar.w-2)):0;
  p.fillRect(bar.x+1,bar.y+1,done,bar.h-2,kCyan);
  p.fillRect(bar.x+1+done,bar.y+1,bar.w-2-done,bar.h-2,kBg);
  char t[96];
  if(sv)std::snprintf(t,sizeof(t),"WINDOW %u / %u   %u.%02u MS/S   PASS %u",static_cast<unsigned>(s.survey_done),static_cast<unsigned>(s.survey_total),
                      static_cast<unsigned>(s.survey_rate_khz/1000u),static_cast<unsigned>((s.survey_rate_khz%1000u)/10u),static_cast<unsigned>(s.survey_passes+1));
  else if(dec)std::snprintf(t,sizeof(t),"CH %u / %u OF THE OCCUPIED   PASS %u",static_cast<unsigned>(s.scan.channel_index),static_cast<unsigned>(s.scan.planned),static_cast<unsigned>(s.survey_passes));
  else if(run&&s.scan.planned)std::snprintf(t,sizeof(t),"CH %u / %u   PASS %u   PLAIN SWEEP",static_cast<unsigned>(s.scan.channel_index),static_cast<unsigned>(s.scan.planned),static_cast<unsigned>(s.scan.passes));
  else std::snprintf(t,sizeof(t),"%u CH IN THE PICKED BANDS",static_cast<unsigned>(s.band_channels));
  p.text(t,r.x+6,r.y+114,run?kWhite:kMuted,2,r);
  if(sv||dec)std::snprintf(t,sizeof(t),"SIG %u  FOUND %u (V:%u C:%u)  CAND %u  NGH %u",static_cast<unsigned>(s.survey_hot),static_cast<unsigned>(s.discover_found),
                           static_cast<unsigned>(s.discover_voice),static_cast<unsigned>(s.discover_ctrl),
                           static_cast<unsigned>(s.discover_candidates),static_cast<unsigned>(s.discover_neighbors));
  else std::snprintf(t,sizeof(t),"FOUND %u (V:%u C:%u)  CANDIDATES %u  NGH %u",static_cast<unsigned>(s.discover_found),
                     static_cast<unsigned>(s.discover_voice),static_cast<unsigned>(s.discover_ctrl),
                     static_cast<unsigned>(s.discover_candidates),static_cast<unsigned>(s.discover_neighbors));
  p.text(t,r.x+6,r.y+140,s.discover_found?kGreen:kMuted,2,r);
}
void disc_result(Paint& p,const Snapshot& s,const DiscGeom& g) {
  const Rect r=g.result;
  p.fillRect(r.x,r.y,r.w,r.h,kPanel);
  char t[96];
  if(s.band_mask==0)p.text("NO BANDS PICKED: TAP BANDS ABOVE",r.x+6,r.y+r.h/2,kAmber,2,r);
  else if(s.discover_saved||s.discover_skipped) {
    std::snprintf(t,sizeof(t),"SAVED %u TO LIST%s",static_cast<unsigned>(s.discover_saved),s.discover_skipped?"   LIST FULL: SOME SKIPPED":"");
    p.text(t,r.x+6,r.y+r.h/2,s.discover_skipped?kAmber:kGreen,2,r);
  } else p.label("A channel counts as found after 3 sightings",r.x+6,r.y+r.h/2,r);
}
void disc_buttons(Paint& p,const Snapshot& s,const UiState& u,const DiscGeom& g) {
  const bool run=s.discover_running;
  if(!run&&u.discover_pick_mode) p.button("CANCEL",g.start,true,false);
  else p.button(run?"STOP DISCOVERY":"START DISCOVERY",g.start,run||s.discover_can_start);
  if(run) p.button(s.discover_paused?"RESUME":"PAUSE",g.save,true,s.discover_paused);
  else p.button("SAVE TO LIST",g.save,disc_can_save(s));
  p.button("BACK",g.back,true);
}
void disc_row(Paint& p,const Snapshot& s,const DiscGeom& g,unsigned i) {
  const Rect rr{g.b.x+10,g.b.y+54+static_cast<int>(i)*102,g.b.w-20,96};
  p.fillRoundRect(rr.x,rr.y,rr.w,rr.h,6,kPanel);
  p.drawRoundRect(rr.x,rr.y,rr.w,rr.h,6,kEdge);
  if(!s.systems_available||i>=sys_count(s)) {
    if(i==0)p.text("NO SYSTEMS YET",rr.x+12,rr.y+rr.h/2,kMuted,3,rr);
    return;
  }
  const auto& sys=s.observed_systems[i];
  const bool verified=sys.evidence>=Evidence::integrity_valid;
  char area[16];area_text(area,sys.protocol,sys.colour_code,sys.colour_code_valid,sys.ran,sys.ran_valid);
  char t[64];
  const char* unknown=sys.protocol==Protocol::dmr?"CC?":(sys.protocol==Protocol::nxdn48||sys.protocol==Protocol::nxdn96)?"RAN?":"";
  std::snprintf(t,sizeof(t),"%s  %s",protocol_name(sys.protocol),(area[0]&&verified)?area:unknown);
  p.text(t,rr.x+12,rr.y+22,verified?kGreen:kAmber,3,rr);
  if(sys.has_frequency){
    char m[32];disc_mhz_short(m,sys.frequency_hz);
    p.text(m,rr.x+12,rr.y+56,kWhite,3,rr);
    std::snprintf(t,sizeof(t),"HEARD %lu",static_cast<unsigned long>(sys.heard_count));
    p.label(t,rr.x+12,rr.y+82,rr);
  } else {
    p.text("FREQUENCY UNKNOWN",rr.x+12,rr.y+56,kMuted,2,rr);
  }
}
uint32_t disc_frame_sig(const Snapshot& s,const UiState& u) {
  uint32_t h=2166136261u;
  h=fnv_val(h,s.band_mask);h=fnv_val(h,s.band_channels);h=fnv_val(h,s.band_minutes);
  h=fnv_val(h,s.discover_running);h=fnv_val(h,u.disc_offset>0);
  h=fnv_val(h,static_cast<size_t>(u.disc_offset)+kObservedSystems<s.db_systems);
  return h;
}
uint32_t disc_progress_sig(const Snapshot& s,const UiState& u) {
  uint32_t h=2166136261u;
  h=fnv_val(h,s.discover_running);h=fnv_val(h,s.discover_mode);h=fnv_val(h,u.discover_pick_mode);h=fnv_val(h,s.discover_paused);
  h=fnv_val(h,s.scan.current_frequency_valid);h=fnv_val(h,s.scan.current_frequency_hz);
  h=fnv_val(h,s.scan.channel_index);h=fnv_val(h,s.scan.planned);h=fnv_val(h,s.scan.passes);
  h=fnv_val(h,s.discover_found);h=fnv_val(h,s.discover_candidates);
  h=fnv_val(h,s.discover_voice);h=fnv_val(h,s.discover_ctrl);h=fnv_val(h,s.discover_neighbors);
  h=fnv_val(h,s.discover_phase);h=fnv_val(h,s.survey_done);h=fnv_val(h,s.survey_total);h=fnv_val(h,s.survey_hot);
  h=fnv_val(h,s.survey_passes);h=fnv_val(h,s.survey_rate_khz);h=fnv_val(h,s.survey_center_hz);
  return h;
}
uint32_t disc_button_sig(const Snapshot& s,const UiState& u) {
  uint32_t h=2166136261u;
  h=fnv_val(h,s.discover_running);h=fnv_val(h,s.discover_can_start);h=fnv_val(h,disc_can_save(s));
  h=fnv_val(h,u.discover_pick_mode);h=fnv_val(h,s.discover_paused);
  h=fnv_val(h,s.discover_saved);h=fnv_val(h,s.discover_skipped);h=fnv_val(h,s.band_mask);
  return h;
}
void discover(Paint& p,const Snapshot& s,const UiState& u) {
  const DiscGeom g=disc_geom(u.density);
  const bool can_pick=!s.discover_running;
  const uint16_t all_mask=static_cast<uint16_t>((1u<<dv::kBandPresetCount)-1u);
  widget(p,kSlotDiscFrame,kBg,[&]{
    p.card(g.a);p.card(g.b);
    p.text("DISCOVER SYSTEMS",g.a.x+18,g.a.y+27,kCyan,3,g.a);
    p.button("ALL",g.all_btn,can_pick,(s.band_mask&all_mask)==all_mask);
    p.button("NONE",g.none_btn,can_pick,s.band_mask==0);
    for(unsigned i=0;i<dv::kBandPresetCount;++i) {
      const bool on=((s.band_mask>>i)&1U)!=0;
      p.button(dv::kBandPresets[i].label,disc_band_btn(g,i),can_pick,on);
    }
    p.text("NEWEST SYSTEMS",g.b.x+18,g.b.y+27,kCyan,3,g.b);
    p.button("UP",g.up,u.disc_offset>0);
    p.button("DOWN",g.down,static_cast<size_t>(u.disc_offset)+kObservedSystems<s.db_systems);
  });
  widget(p,kSlotDiscProgress,kPanel,[&]{disc_progress(p,s,u,g);});
  widget(p,kSlotDiscResult,kPanel,[&]{disc_result(p,s,g);});
  widget(p,kSlotDiscButtons,kBg,[&]{disc_buttons(p,s,u,g);});
  for(unsigned i=0;i<kObservedSystems;++i)widget(p,kSlotDiscRow+i,kPanel,[&]{disc_row(p,s,g,i);});
}
void discover_sigs(const Snapshot& s,const UiState& u,uint32_t* sig) {
  sig[0]=disc_frame_sig(s,u);sig[1]=disc_progress_sig(s,u);sig[2]=disc_button_sig(s,u);
  const unsigned n=sys_count(s);
  for(unsigned i=0;i<kObservedSystems;++i)sig[3+i]=i<n?sys_row_sig(s.observed_systems[i],false):0;
}
void discover_update(Paint& p,const Snapshot& s,const UiState& u,uint32_t* sig) {
  uint32_t now[7];discover_sigs(s,u,now);
  if(now[0]!=sig[0]) {discover(p,s,u);std::memcpy(sig,now,sizeof(now));return;}   // the band list changed: repaint the page once
  const DiscGeom g=disc_geom(u.density);
  if(now[1]!=sig[1]) {widget(p,kSlotDiscProgress,kPanel,[&]{disc_progress(p,s,u,g);});sig[1]=now[1];}
  if(now[2]!=sig[2]) {widget(p,kSlotDiscResult,kPanel,[&]{disc_result(p,s,g);});widget(p,kSlotDiscButtons,kBg,[&]{disc_buttons(p,s,u,g);});sig[2]=now[2];}
  for(unsigned i=0;i<kObservedSystems;++i)
    if(now[3+i]!=sig[3+i]) {widget(p,kSlotDiscRow+i,kPanel,[&]{disc_row(p,s,g,i);});sig[3+i]=now[3+i];}
}
// ---- FOLLOW: one channel, in plain words. Reached from SYSTEMS; BACK returns there and the scan resumes. ----
constexpr Rect kFollowListen[4]={{38,568,150,46},{198,568,150,46},{358,568,150,46},{518,568,150,46}};
Rect follow_back_button() {return {layout::kBasicFacts.x+18,layout::kBasicFacts.y+410,180,48};}
Rect follow_record_button() {return {layout::kBasicFacts.x+208,layout::kBasicFacts.y+410,200,48};}
void follow_mhz(char (&out)[32],uint32_t hz) {
  std::snprintf(out,sizeof(out),"%lu.%04lu MHz",static_cast<unsigned long>(hz/1000000u),static_cast<unsigned long>((hz%1000000u)/100u));
}
void follow_page(Paint& p,const Snapshot& s,const UiState&) {
  const Rect a=layout::kBasicHero,b=layout::kBasicFacts;
  const VoiceAudioView& v=s.voice;
  p.card(a);p.card(b);
  // What the radio is doing, in words a DMR user already knows.
  const bool on_air=v.available&&(v.phase==VoicePhase::decoding||v.phase==VoicePhase::acquiring||v.phase==VoicePhase::buffering||
                                  v.phase==VoicePhase::degraded||v.phase==VoicePhase::silence_frame);
  const char* status="Listening - no call right now";uint16_t sc=kWhite;
  if(!s.follow_active){status="Not following a channel";sc=kMuted;}
  else if(s.follow_lost){status="Receiver lost - check the USB cable. Trying again...";sc=kAmber;}
  else if(v.phase==VoicePhase::protected_voice){status="Encrypted call - we can't play it";sc=kRed;}
  else if(on_air){status="Call in progress";sc=kGreen;}
  else if(v.phase==VoicePhase::call_ended){status="Call ended - waiting for a reply";sc=kCyan;}
  else if((s.live_role_flags&1u)!=0u&&(s.live_role_flags&2u)==0u){status="CONTROL CH - WAITING FOR VOICE";sc=kCyan;}
  p.title(s.follow_active?"FOLLOWING":"FOLLOW",a.x+18,a.y+32,a);
  char t[64];
  if(s.follow_active&&s.follow_frequency_hz) {char m[32];follow_mhz(m,s.follow_frequency_hz);std::snprintf(t,sizeof(t),"%s",m);}
  else std::snprintf(t,sizeof(t),"-");
  p.text(t,a.x+18,a.y+84,kWhite,4,a);
  if(s.follow_active) {
    if(s.follow_protocol==Protocol::dmr&&s.live_has_sys&&s.follow_area_valid)
      std::snprintf(t,sizeof(t),"DMR T3 NET %u SITE %u   CC %u",static_cast<unsigned>(s.live_net_id),static_cast<unsigned>(s.live_site_id),static_cast<unsigned>(s.follow_area));
    else if(s.follow_protocol==Protocol::dmr&&s.follow_area_valid) std::snprintf(t,sizeof(t),"DMR   Colour Code %u",static_cast<unsigned>(s.follow_area));
    else if((s.follow_protocol==Protocol::nxdn48||s.follow_protocol==Protocol::nxdn96)&&s.follow_area_valid)
      std::snprintf(t,sizeof(t),"%s   RAN %u",protocol_name(s.follow_protocol),static_cast<unsigned>(s.follow_area));
    else std::snprintf(t,sizeof(t),"%s",protocol_name(s.follow_protocol));
    p.label(t,a.x+18,a.y+130,a);
  }
  p.text(status,a.x+18,a.y+176,sc,3,a);
  p.hr(a.x+18,a.y+206,a.w-36);
  // The call: only what the radio verified. Nothing is guessed, so an unknown stays a dash.
  if(s.follow_active&&(on_air||v.phase==VoicePhase::call_ended)&&v.source_id) {
    char x[24];
    std::snprintf(x,sizeof(x),"%lu",static_cast<unsigned long>(v.destination_id));
    p.fact(v.group_call?"TALKGROUP":"TO RADIO",x,a.x+18,a.y+226,a,kGreen,170);
    std::snprintf(x,sizeof(x),"%lu",static_cast<unsigned long>(v.source_id));
    p.fact("FROM RADIO",x,a.x+18,a.y+256,a,kWhite,170);
    std::snprintf(x,sizeof(x),"%s%s%u",v.group_call?"Group call":"Private call",v.active_slot?"   Slot ":"",static_cast<unsigned>(v.active_slot));
    p.label(x,a.x+400,a.y+226,a);
  } else {
    p.label("TALKGROUP",a.x+18,a.y+226,a);p.text("-",a.x+188,a.y+226,kMuted,2,a);
    p.label("FROM RADIO",a.x+18,a.y+256,a);p.text("-",a.x+188,a.y+256,kMuted,2,a);
  }
  // Activity: the receiver's own RF level over the last 8 seconds. It moves even when nobody is talking, so you can see it is working.
  const Rect tr{a.x+18,a.y+292,a.w-36,76};
  const bool signal=rf_trace(p,s,tr,s.follow_active);
  p.label(s.follow_active?(signal?"Signal found":"Quiet right now"):"",a.x+18,a.y+388,a);
  p.label("RF level, last 6 s (real data)",a.x+400,a.y+388,a);
  for(int i=0;i<4;++i) {
    const bool sel=static_cast<int>(v.listen)==i;
    p.button(i==0?"AUTO":i==1?"SLOT 1":i==2?"SLOT 2":"MUTE",kFollowListen[i],v.available,sel);
  }
  p.title("YOU ARE FOLLOWING ONE CHANNEL",b.x+18,b.y+32,b);
  p.label("The scan is paused here.",b.x+18,b.y+84,b);
  p.label("Volume: use the speaker icon",b.x+18,b.y+130,b);
  p.label("at the top of the screen.",b.x+18,b.y+160,b);
  p.label("Press BACK to start",b.x+18,b.y+216,b);
  p.label("scanning again.",b.x+18,b.y+246,b);
  std::snprintf(t,sizeof(t),"Recording calls: %s",s.can_save_speech?(s.save_speech?"ON":"OFF"):"NOT AVAILABLE");
  p.text(t,b.x+18,b.y+330,s.save_speech?kGreen:kMuted,2,b);
  p.button("BACK",follow_back_button(),true);
  p.button(s.save_speech?"RECORD: ON":"RECORD: OFF",follow_record_button(),s.can_save_speech,s.save_speech);
}
// SIGNAL is drawn by signal_service() (digital_voice_signal_view.hpp), not as a page.
// The four P25 settings sit in the right column of the receive card, left of the band picker card (never over it).
Rect p25_button(Rect a,Rect b,unsigned i) {return {a.x+408,a.y+52+static_cast<int>(i)*54,b.x-(a.x+408)-14,44};}
Rect band_button(Rect b,unsigned i) {return {b.x+14+static_cast<int>(i%2)*206,b.y+56+static_cast<int>(i/2)*46,198,40};}
// SETUP keeps one layout in both densities: its two button columns do not fit the narrower ANALYSIS cards.
void setup(Paint& p,const Snapshot& s,Density mode) {
  const auto a=layout::kBasicHero,b=layout::kBasicFacts;
  p.card(a);p.card(b);
  p.title("RECEIVE CONTROLS",a.x+18,a.y+32,a);
  p.fact("FREQUENCY","SCAN / TUNE",a.x+18,a.y+102,a);
  p.fact("PROTOCOL","BY SCAN ENTRY",a.x+18,a.y+155,a);
  {
    static const char* const kDwell[]={"15 S","30 S","60 S","120 S","NEVER"};
    char t[40];std::snprintf(t,sizeof(t),"P25 CONTROL DWELL: %s",kDwell[s.p25_dwell_index<5?s.p25_dwell_index:1]);
    p.button(t,{a.x+18,a.y+208,370,44},true);
  }
  {
    char t[64];
    if(s.p25_system[0])std::snprintf(t,sizeof(t),"P25: %.28s",s.p25_system);else std::snprintf(t,sizeof(t),"P25 SYSTEM: NONE");
    p.button(t,{a.x+18,a.y+262,246,44},s.p25_system[0]!=0);
    p.button("IMP",{a.x+268,a.y+262,58,44},true);
    p.button(s.p25_delete_armed?"SURE?":"DEL",{a.x+330,a.y+262,58,44},s.p25_system[0]!=0,s.p25_delete_armed);
  }
  {
    char t[48];
    const char* pn=s.monitor_proto==1?"DMR":s.monitor_proto==2?"NXDN48":s.monitor_proto==3?"NXDN96":"ALL";
    if(!s.can_scan)std::snprintf(t,sizeof(t),"MONITOR: NOT CONNECTED");
    else std::snprintf(t,sizeof(t),"MONITOR: %s (%u)",pn,static_cast<unsigned>(s.monitor_entries));
    p.button(t,{a.x+18,a.y+322,370,44},s.can_scan,s.monitor_selected);
  }
  p.label("Tap to cycle; START on SCAN",a.x+18,a.y+440,a);
  p.button(mode==Density::discovery_first?"DENSITY: DISCOVERY":"DENSITY: ANALYSIS",
           {a.x+18,a.y+376,370,44},true);
  {
    char t[48];
    if(!s.can_save_speech)std::snprintf(t,sizeof(t),"SAVE DMR SPEECH: N/A");
    else if(s.save_speech)std::snprintf(t,sizeof(t),"SAVE DMR SPEECH: ON (%u)",static_cast<unsigned>(s.speech_files));
    else std::snprintf(t,sizeof(t),"SAVE DMR SPEECH: OFF");
    p.button(t,{a.x+408,a.y+322,376,44},s.can_save_speech,s.save_speech);
  }
  {
    char t[48];
    if(!s.can_save_speech)std::snprintf(t,sizeof(t),"SAVE DMR IQ (DEV): N/A");
    else if(s.save_iq)std::snprintf(t,sizeof(t),"SAVE DMR IQ (DEV): ON (%u)",static_cast<unsigned>(s.iq_files));
    else std::snprintf(t,sizeof(t),"SAVE DMR IQ (DEV): OFF");
    p.button(t,{a.x+408,a.y+376,376,44},s.can_save_speech,s.save_iq);
  }
  {
    char t[48];
    if(!s.can_save_speech)std::snprintf(t,sizeof(t),"LOG DATA: N/A");
    else if(s.save_log)std::snprintf(t,sizeof(t),"LOG DATA: ON (%lu)",static_cast<unsigned long>(s.log_lines));
    else std::snprintf(t,sizeof(t),"LOG DATA: OFF");
    p.button(t,{a.x+408,a.y+268,376,44},s.can_save_speech,s.save_log);
  }
  {
    char t[48];
    p.button("P25 ADD CHANNELS",p25_button(a,b,0),true);
    p.button(s.p25_follow?"P25 FOLLOW: ON":"P25 FOLLOW: OFF",p25_button(a,b,1),true,s.p25_follow);
    p.button(s.p25_skip_encrypted?"P25 SKIP ENC: ON":"P25 SKIP ENC: OFF",p25_button(a,b,2),true,s.p25_skip_encrypted);
    std::snprintf(t,sizeof(t),"P25 DEMOD: %s",s.p25_modulation==1?"C4FM":s.p25_modulation==2?"CQPSK":"AUTO");
    p.button(t,p25_button(a,b,3),true,s.p25_modulation!=0);
  }
  p.label("Speech: decoded clear calls only",a.x+408,a.y+440,a);
  p.title("SCAN BANDS (MY BANDS)",b.x+18,b.y+32,b);
  for(unsigned i=0;i<dv::kBandPresetCount;++i)
    p.button(dv::kBandPresets[i].label,band_button(b,i),true,(s.band_mask>>i)&1U);
  {
    char t[64];
    std::snprintf(t,sizeof(t),"%u CH  ~%u MIN PER PASS",static_cast<unsigned>(s.band_channels),static_cast<unsigned>(s.band_minutes));
    p.label(t,b.x+18,b.y+346,b);
    p.label("SCAN > PLAN > MY BANDS",b.x+18,b.y+384,b);
  }
  p.text("RX ONLY  /  NO TX",b.x+18,b.y+420,kCyan,2,b);
}
// ---- The (i) help card: what the current screen is for, in plain words. One short page per view. ----
struct InfoText {const char* title;const char* lines[10];};
const InfoText& info_text(View v) {
  static const InfoText kScan={"SCAN",{
    "The scanner steps through channels and listens for digital voice (DMR and NXDN).",
    "MONITOR visits the systems DISCOVERY already found. SAVED LIST visits channels you saved.",
    "SWEEP tries every channel in the bands you picked. The DISCOVER button finds new systems.",
    "START begins scanning. HOLD stays on the channel you hear; press it again to go on.",
    "SKIP moves to the next channel. PLAN < > chooses what the scan visits.",
    "The coloured badge at the top always says which kind of scan is running.",
    "The strip shows the receiver's real signal level, so you can see it is working.",
    "A channel is only called a system after its data passes its own checks.",nullptr,nullptr}};
  static const InfoText kLive={"LIVE",{
    "This is the radio monitor: what you are listening to right now.",
    "NOW LISTENING: the frequency, system type, colour code or RAN, and who is talking.",
    "The coloured word says what the scan is doing: MONITOR, HOLD, DISCOVERY, SWEEP or FOLLOWING.",
    "The graphs and diagnostics show real receiver data. A dash means it is not measured.",
    "DECODER STATUS lights the system type the receiver verified. It is not a selector.",
    "HOLD stays on a channel, SKIP moves on, UNFOLLOW leaves a channel you followed.",
    "RECORD VOICE saves clear calls. AUDIO, FILTER, TUNE and OPTIONS open popups.",
    "Volume is the speaker icon at the top. The (i) at the top closes this card.",nullptr,nullptr}};
  static const InfoText kHeard={"LAST HEARD",{
    "Persistent list of confirmed voice calls heard on the radio, newest first.",
    "Saved to the SD card (/orcsdr/dv_last_heard.tsv) so it survives reboots.",
    "Control channels and data-only bursts are excluded; only decoded voice enters.",
    "CC is the DMR colour code and TS the time slot. Two numbers like 4106011>6011885",
    "are the sending radio and the talkgroup or radio it called.",
    "Tap a row to see its frequency and details. PREV and NEXT page older calls.",
    "LISTEN stays on that call's frequency and shows it on LIVE. You hear it when it next talks.",nullptr,nullptr,nullptr}};
  static const InfoText kSystems={"SYSTEMS",{
    "Systems found and verified. SHOW filters by protocol; SORT orders best, newest, heard or frequency.",
    "TG and UNITS count the talkgroups and radios seen on it. The time is the last time it was heard.",
    "Tap a system to select it. SAVE CHANNEL adds it to your saved list.",
    "FOLLOW stays on that one channel and shows it on LIVE. UNFOLLOW there returns to the scan.",
    "Directory matches are never treated as radio evidence.",nullptr,nullptr,nullptr,nullptr,nullptr}};
  static const InfoText kSignal={"SIGNAL",{
    "Health numbers for the receiver and the decoder.",
    "SYNC EVENTS and INTEGRITY FRAMES count what the decoder verified.",
    "FEC CORRECTIONS and CRC FAILURES show how noisy the signal is.",
    "IQ DISCONTINUITY counts samples the receiver lost. It should stay at zero.",
    "RF LEVEL is relative to the receiver and is not calibrated.",nullptr,nullptr,nullptr,nullptr,nullptr}};
  static const InfoText kSetup={"SETUP",{
    "Choose the bands to scan, the screen density, and what the scan visits.",
    "MONITOR cycles the protocol filter (all, DMR, NXDN48, NXDN96). START it on the SCAN screen.",
    "SAVE DMR SPEECH saves each clear call as a sound file on the SD card.",
    "LOG DATA saves every verified event, with the raw data bytes, as text lines on the SD card.",
    "SAVE DMR IQ (DEV) keeps raw radio samples around calls. It is large: leave it off.",
    "Third-party calls stay on your card. Nothing is sent anywhere.",nullptr,nullptr,nullptr,nullptr}};
  static const InfoText kDiscover={"DISCOVER",{
    "Discovery looks for digital voice systems you have not found yet.",
    "It first surveys your bands quickly to spot busy channels, then decodes those channels.",
    "A channel counts as found after 3 sightings. One or two are only candidates.",
    "SAVE TO LIST adds what was found to your saved list. MONITOR then visits it.",
    "PAUSE holds discovery where it is; RESUME carries on. UP and DOWN page the newest systems.",
    "BACK returns to the scan.",nullptr,nullptr,nullptr,nullptr}};
  static const InfoText kFollow={"FOLLOW",{
    "FOLLOW stays on one channel so you can listen to it without the scan moving on.",
    "The frequency, system type and what is on the air are shown in plain words.",
    "The strip shows the receiver's real signal level. A bright bar is a signal.",
    "AUTO, SLOT 1, SLOT 2 and MUTE choose what you hear. RECORD saves calls to the SD card.",
    "BACK returns to the systems list and the scan that was running carries on.",nullptr,nullptr,nullptr,nullptr,nullptr}};
  switch(v) {
    case View::explore:return kScan;
    case View::live:return kLive;
    case View::last_heard:return kHeard;
    case View::systems:return kSystems;
    case View::signal:return kSignal;
    case View::discover:return kDiscover;
    case View::follow:return kFollow;
    default:return kSetup;
  }
}
constexpr Rect kInfoClose{1050,570,170,44};
// USE beside each MATCH result: keeps that row's name for this channel and its system.
constexpr Rect use_button(int row) {return {layout::kContent.x+layout::kContent.w-130,layout::kContent.y+106+row*54,106,44};}
void info_page(Paint& p,const UiState& u) {
  const Rect a=layout::kContent;
  const InfoText& t=info_text(u.view);
  p.card(a);
  char title[48];std::snprintf(title,sizeof(title),"ABOUT THIS SCREEN: %s",t.title);
  p.title(title,a.x+24,a.y+34,a);
  p.hr(a.x+24,a.y+56,a.w-48);
  for(int i=0;i<10&&t.lines[i];++i) p.text(t.lines[i],a.x+24,a.y+92+i*38,kWhite,2,a);
  p.button("CLOSE",kInfoClose,true);
}
void match_page(Paint& p,const UiState& u) {
  const Rect a=layout::kContent;
  p.card(a);
  const freq_match::Report* r=u.match_report;
  if(!r) {
    p.text("Not enough memory to search.",a.x+24,a.y+34,kAmber,3,a);
  } else {
    const bool good=r->confidence==freq_match::Confidence::confirmed||r->confidence==freq_match::Confidence::likely;
    p.text(r->title,a.x+24,a.y+28,good?kGreen:kAmber,3,a);
    p.text(r->summary,a.x+24,a.y+62,kMuted,2,a);
    p.hr(a.x+24,a.y+84,a.w-48);
    for(int i=0;i<r->row_count;++i) {
      const Rect text{a.x,a.y,use_button(i).x-a.x-12,a.h};     // keep clear of USE
      p.text(r->rows[i].name,a.x+24,a.y+110+i*54,kWhite,3,text);
      p.text(r->rows[i].detail,a.x+24,a.y+136+i*54,kMuted,2,text);
      p.button(u.match_used==i+1?"USED":"USE",use_button(i),true,u.match_used==i+1);
    }
    const Rect left{a.x,a.y,kInfoClose.x-a.x-12,a.h};        // keep clear of CLOSE
    for(int i=0;i<r->adjacent_count;++i) p.text(r->adjacent[i],a.x+24,a.y+392+i*24,kMuted,2,left);
    p.text(r->searched,a.x+24,a.y+450,kCyan,2,left);
  }
  p.button("CLOSE",kInfoClose,true);
}
void page(Paint& p,const Snapshot& s,const UiState& u) {
  if(u.info_open) {info_page(p,u);return;}
  if(u.match_open) {match_page(p,u);return;}
  switch(u.view) {
    case View::explore:break;   // the SCAN view is retained widgets (ScanView), never repainted as a page
    case View::live:
      if(u.density!=Density::discovery_first)live_analysis(p,s);   // the default density is the LIVE monitor (live_service), not a page
      break;
    case View::last_heard:last_heard(p,s,u.density,u.history_offset,u.selected_history);break;
    case View::systems:systems(p,s,u);break;
    case View::discover:discover(p,s,u);break;
    case View::follow:follow_page(p,s,u);break;
    case View::signal:break;   // signal_service()
    case View::setup:setup(p,s,u.density);break;
    default:break;
  }
}
} // namespace

void Dashboard::PageBuffers::release() {valid=false;}
bool Dashboard::SignalBuf::ensure() {
  if(g) return true;
#if defined(ESP_PLATFORM)
  void* m=heap_caps_calloc(1,sizeof(signal_view::Plots),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
  void* m=std::calloc(1,sizeof(signal_view::Plots));
#endif
  if(!m) return false;
  g=new(m) signal_view::Plots();
  if(!g->ensure()) {release();return false;}
  return true;
}
void Dashboard::SignalBuf::release() {
  if(!g) return;
  g->release();
  g->~Plots();
#if defined(ESP_PLATFORM)
  heap_caps_free(g);
#else
  std::free(g);
#endif
  g=nullptr;
}
// The SIGNAL screen. Its chips and measurement panels are retained widgets (their own diff slots, repainted only when what they show changed);
// the selected analysis (spectrum + waterfall, discriminator, symbols, I/Q) is drawn straight to the display when a new frame arrives.
void Dashboard::signal_service(lgfx::LovyanGFX& display,const Snapshot& s,const UiState& state,bool entry) {
  using namespace signal_view;
  static live_monitor::PlotData* none=nullptr;
  const live_monitor::PlotData* pdp=plot_;
  if(!pdp) {
    if(!none) none=new live_monitor::PlotData();
    pdp=none;
  }
  const live_monitor::PlotData& pd=*pdp;
  const uint32_t t=millis();
  if(entry) sig_ready_=false;
  const bool first=!sig_ready_;
  const bool plots_ok=plots_.ensure();
  const bool spec_ok=live_monitor::spectrum_ok(pd)&&pd.channel_hz!=0;
  // On the tick a new channel's first spectrum arrives the graphs repaint; the panels wait one tick.
  const bool graphs_first=!first&&plots_ok&&plots_.g->relabel_pending(pd);
  const bool due=first||(!graphs_first&&static_cast<uint32_t>(t-sig_ms_)>=120u);
  bool force=first;
  if(plots_ok&&first) plots_.g->reset();
  if(due) {
    sig_ms_=t;
    Paint p{display};
    if(pb_.ensure_diff()) p.diff=&pb_.diff;
    for(unsigned id=0;id<kPanelCount;++id) {
      uint32_t sg=2166136261u;
      {Paint dry{display,&sg};panel(dry,s,pd,state,spec_ok,id);}
      if(first) {if(p.diff&&p.diff->h)p.diff->reset_slot(1+id);}
      else if(sg==sig_sig_[id]) continue;
      sig_sig_[id]=sg;
      widget(p,1+id,kPanel,[&]{panel(p,s,pd,state,spec_ok,id);});
      if(id==kFrame) force=true;                                     // the cards were painted: the graphs go over them again
    }
  }
  if(plots_ok) plots_.g->draw(display,s,pd,force);
  sig_ready_=true;
}
bool Dashboard::GraphBuf::ensure() {
  if(g) return true;
#if defined(ESP_PLATFORM)
  void* m=heap_caps_calloc(1,sizeof(live_monitor::Graphs),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
  void* m=std::calloc(1,sizeof(live_monitor::Graphs));
#endif
  if(!m) return false;
  g=new(m) live_monitor::Graphs();
  return true;
}
void Dashboard::GraphBuf::release() {
  if(!g) return;
  g->~Graphs();
#if defined(ESP_PLATFORM)
  heap_caps_free(g);
#else
  std::free(g);
#endif
  g=nullptr;
}
// The LIVE monitor. Each of its panels is a retained widget (its own diff slot): a dry run folds what it would draw into a signature, and only a
// panel whose signature moved is drawn, and then only the calls that changed. The graphs draw directly and only when a new frame arrived.
void Dashboard::live_service(lgfx::LovyanGFX& display,const Snapshot& s,const UiState& state,bool entry) {
  using namespace live_monitor;
  const uint32_t t=millis();
  if(entry) live_ready_=false;
  const bool first=!live_ready_;
  PlotData none{};
  const PlotData& pd=plot_?*plot_:none;
  const bool popup_moved=state.popup!=live_popup_;
  const bool panels_due=first||popup_moved||static_cast<uint32_t>(t-live_ms_)>=120u;
  const bool graphs_ok=graphs_.ensure();
  const bool ok=spectrum_ok(pd);
  bool force_graphs=first;
  Paint p{display};
  if(pb_.ensure_diff()) p.diff=&pb_.diff;
  if(panels_due) {
    live_ms_=t;
    auto forget=[&](unsigned id) {live_sig_[id]=0;if(p.diff&&p.diff->h)p.diff->reset_slot(1+id);};
    if(first) {
      for(unsigned id=0;id<kPanelCount;++id) forget(id);
      if(graphs_ok) graphs_.g->reset();
      live_popup_=0;live_trace_ok_=ok;
      if(!ok) display.fillRect(trace.x,trace.y,trace.w,trace.h,kBg);
    }
    if(state.popup!=live_popup_) {
      display.fillRect(popup_area.x,popup_area.y,popup_area.w,popup_area.h,kBg);          // the popup replaces the whole right-hand column
      forget(kPopup);
      if(state.popup==0) {forget(kDiagnostics);forget(kDecoder);forget(kControls);force_graphs=true;}
      live_popup_=state.popup;
    }
    if(ok!=live_trace_ok_) {
      if(!ok) display.fillRect(trace.x,trace.y,trace.w,trace.h,kBg);
      forget(kRfFallback);live_trace_ok_=ok;force_graphs=true;
    }
    for(unsigned id=0;id<kPanelCount;++id) {
      if(id==kRfFallback&&ok) continue;                                   // a real spectrum owns that area
      if(id==kPopup&&state.popup==0) continue;
      if(state.popup!=0&&(id==kDiagnostics||id==kDecoder||id==kControls)) continue;   // hidden behind the popup
      uint32_t sg=2166136261u;
      {Paint dry{display,&sg};panel(dry,s,pd,state,id);}
      if(!first&&sg==live_sig_[id]) continue;
      live_sig_[id]=sg;
      widget(p,1+id,id==kRfFallback?kBg:kPanel,[&]{panel(p,s,pd,state,id);});
      if(id==kSpectrumCard) force_graphs=true;                           // the card is drawn first, the graphs over it
    }
  }
  if(graphs_ok) graphs_.g->draw(display,s,pd,force_graphs,state.popup==0);
  live_ready_=true;
}
bool Dashboard::PageBuffers::ensure_diff() {
  if(diff.h) return true;
  const uint16_t cap=static_cast<uint16_t>(paint::kSlots*paint::kSlotOps);
#if defined(ESP_PLATFORM)
  auto mem=[](size_t n)->void* {return heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);};
#else
  auto mem=[](size_t n)->void* {return std::malloc(n);};
#endif
  auto* h=static_cast<uint32_t*>(mem(cap*sizeof(uint32_t)));
  auto* w=static_cast<uint16_t*>(mem(cap*sizeof(uint16_t)));
  auto* xs=static_cast<int16_t*>(mem(cap*sizeof(int16_t)));
  auto* ys=static_cast<int16_t*>(mem(cap*sizeof(int16_t)));
  if(!h||!w||!xs||!ys) {std::free(h);std::free(w);std::free(xs);std::free(ys);return false;}
  diff.h=h;diff.w=w;diff.xs=xs;diff.ys=ys;diff.cap=cap;diff.reset();
  return true;
}
void Dashboard::PageBuffers::free_diff() {
  std::free(diff.h);std::free(diff.w);std::free(diff.xs);std::free(diff.ys);
  diff=paint::Diff{};
}
// Pages other than SCAN and SYSTEMS: a dry run of the page folds everything it would draw into a signature. A revision that
// changed nothing this page shows (a scan stage tick, a counter on another page) repaints nothing at all; a real change repaints
// the page. (An off-screen sprite with a changed-band push was tried first: on the Tab5 it cost 70 to 180 ms per repaint and
// 1.8 s for the first one, so it was dropped.)
void Dashboard::present_page(lgfx::LovyanGFX& display,const Snapshot& s,const UiState& state) {
  uint32_t sig=2166136261u;
  {
    Paint dry{display,&sig};
    page(dry,s,state);
  }
  if(pb_.valid && sig==pb_.sig) return;
  Paint p{display};
  if(pb_.ensure_diff()) p.diff=&pb_.diff;               // the page repaints only what changed since it was last drawn
  widget(p,kSlotPage,kBg,[&]{page(p,s,state);});
  pb_.sig=sig;
  pb_.valid=true;
}

bool Dashboard::present(lgfx::LovyanGFX& display,const Snapshot& s,
                        const UiState& state,bool owns_screen,bool overlay_open) {
  const bool entry=!ready_||last_state_.view!=state.view||last_state_.density!=state.density||last_state_.info_open!=state.info_open||last_state_.keypad_open!=state.keypad_open||last_state_.match_open!=state.match_open||last_state_.match_report!=state.match_report;
  const bool drew=present_main(display,s,state,owns_screen,overlay_open);
  if(drew&&ready_&&state.view==View::live&&state.density==Density::discovery_first&&!state.info_open&&!state.match_open&&!state.keypad_open)live_service(display,s,state,entry);
  if(drew&&ready_&&state.view==View::signal&&!state.info_open&&!state.match_open&&!state.keypad_open)signal_service(display,s,state,entry);
  return drew;
}
bool Dashboard::present_main(lgfx::LovyanGFX& display,const Snapshot& s,
                             const UiState& state,bool owns_screen,bool overlay_open) {
  if(!owns_screen||overlay_open||state.view>=View::count)return false;
  if(state.keypad_open) {                      // the shared direct-tune number pad covers the screen below the header: drawn once, edited by the keypad itself
    if(!keypad_drawn_||!last_state_.keypad_open) {
      if(keypad_&&keypad_->draw) keypad_->draw("ENTER FREQUENCY","24 - 1766","MHz",state.keypad_entry);
      keypad_drawn_=true;
    }
    last_state_=state;ready_=true;
    return true;
  }
  keypad_drawn_=false;
  const bool monitor=(state.view==View::live&&state.density==Density::discovery_first)||state.view==View::signal;   // drawn by live_service() / signal_service(), not as a page
  const bool entry = !ready_ || last_state_.view!=state.view || last_state_.density!=state.density || last_state_.info_open!=state.info_open || last_state_.keypad_open!=state.keypad_open || last_state_.match_open!=state.match_open || last_state_.match_report!=state.match_report;
  // A page other than SCAN whose only news is a faster-than-readable value change (a heard counter, a level) repaints at most every 250 ms.
  // Anything the user did (a view, a selection, a page) changes the UI state and is drawn at once.
  if(!entry && state.view!=View::explore && old_.revision!=s.revision && last_state_.match_used==state.match_used &&
     last_state_.history_offset==state.history_offset && last_state_.selected_history==state.selected_history &&
     last_state_.selected_scan_hit==state.selected_scan_hit && last_state_.selected_system==state.selected_system &&
     last_state_.system_offset==state.system_offset && last_state_.discover_pick_mode==state.discover_pick_mode &&
     last_state_.system_filter==state.system_filter && last_state_.system_sort==state.system_sort && last_state_.disc_offset==state.disc_offset &&
     static_cast<uint32_t>(millis()-last_paint_ms_)<(state.view==View::follow?60u:250u)) return true;   // FOLLOW animates: about 16 a second
  if(!entry && old_.revision==s.revision && last_state_.match_used==state.match_used &&
     last_state_.history_offset==state.history_offset && last_state_.selected_history==state.selected_history &&
     last_state_.selected_scan_hit==state.selected_scan_hit && last_state_.selected_system==state.selected_system &&
     last_state_.system_offset==state.system_offset && last_state_.discover_pick_mode==state.discover_pick_mode &&
     last_state_.system_filter==state.system_filter && last_state_.system_sort==state.system_sort && last_state_.disc_offset==state.disc_offset) {
    if(old_.audio_revision!=s.audio_revision) {
      if(static_cast<uint32_t>(millis()-last_paint_ms_)<120u) return true;   // a fast counter or level: at most about 8 repaints a second
      last_paint_ms_=millis();
      // Only the voice panel changed: the LIVE page repaints, and its diff painting draws only that panel's changed values.
      if(state.view==View::live&&!monitor) present_page(display,s,state);
      old_.voice=s.voice;old_.audio_revision=s.audio_revision;
    }
    return true; // idle means zero drawing
  }
  Paint p{display};
  if(pb_.ensure_diff()) p.diff=&pb_.diff;       // every widget below draws only what changed since it was last drawn
  if(entry) {
    // Screen owner already painted shared audio/header chrome. Never touch y < 104.
    display.fillRect(0,104,1280,616,kBg);
    nav(p,state);
    scan_.reset();
    sys_ready_=false;
    disc_ready_=false;
    pb_.valid=false;                // the screen was just cleared: the next page push covers everything
    pb_.diff.reset();               // ... and nothing that was drawn before is on it any more
  }
  // The context strip shows only the origin and the density: repaint it when one of those changed, not on every revision.
  uint32_t ctx=static_cast<uint32_t>(s.origin)|(static_cast<uint32_t>(state.density)<<8)|0x10000u|(state.info_open?0x20000u:0u)|(state.match_open?0x80000u:0u);
  if(state.view==View::signal) {uint32_t hz=0;live_common::tuned_frequency(s,&hz);ctx=(ctx^(hz*2654435761u))|0x40000u;}   // the strip shows the frequency on SIGNAL
  if(entry||ctx!=ctx_sig_) {context(p,s,state.density,state.info_open,state.view,state.match_open);ctx_sig_=ctx;}
  if(state.info_open||state.match_open) {
    present_page(display,s,state);                         // help card or match report: one static page, diff painted like the others
  } else if(state.view==View::explore) {
    if(entry)scan_.enter(display,s,state);
    else scan_.update(display,s,state);          // changed widgets only, each inside its own rectangle
  } else if(state.view==View::discover && disc_ready_) {
    discover_update(p,s,state,disc_sig_);                               // changed parts only
  } else if(state.view==View::systems && sys_ready_) {
    systems_update(p,s,state,sys_row_sig_,sys_facts_sig_,sys_shape_);   // changed rows / panel only
  } else if(monitor) {
    // retained panels: live_service() paints them right after this call
  } else {
    if(state.view==View::systems||state.view==View::discover) page(p,s,state);   // first paint; later changes go through systems_update() / discover_update()
    else present_page(display,s,state);              // Live, Last Heard, Signal, Setup: only when what they show changes
    if(state.view==View::systems) {systems_sigs(s,state,sys_row_sig_,sys_facts_sig_,sys_shape_);sys_ready_=true;}
    if(state.view==View::discover) {discover_sigs(s,state,disc_sig_);disc_ready_=true;}
  }
  last_state_=state;
  old_=s;
  ready_=true;
  last_paint_ms_=millis();
  return true;
}
Action Dashboard::handle_touch(int32_t x,int32_t y,const Snapshot& s,
                               const UiState& state) const {
  if (!ready_)return {};
  for (int i=0;i<layout::kTabCount;++i)
    if(layout::tab(i).contains(x,y))return {ActionKind::switch_view,static_cast<uint8_t>(kTabView[i])};
  if(kInfoButton.contains(x,y))return {ActionKind::toggle_info,0};
  if(state.info_open)return kInfoClose.contains(x,y)?Action{ActionKind::toggle_info,0}:Action{};     // while the help card is open only it, the tabs and (i) react
  if(state.keypad_open)return {};                                                                    // the number pad is handled by the Surface
  if(kMatchButton.contains(x,y))return {ActionKind::toggle_match,0};
  if(state.match_open) {
    const int rows=state.match_report?state.match_report->row_count:0;
    for(int i=0;i<rows;++i) if(use_button(i).contains(x,y))return {ActionKind::use_match,static_cast<uint8_t>(i)};
    return kInfoClose.contains(x,y)?Action{ActionKind::toggle_match,0}:Action{};
  }
  if(state.view==View::signal&&kStripFreq.contains(x,y))return {ActionKind::open_keypad,0};          // tap the frequency: direct tune
  if(state.view==View::explore)return scan_.touch(x,y,s,state);
  if(state.view==View::live&&state.density==Density::discovery_first)return live_monitor::touch(x,y,s,state.popup);
  if(state.view==View::signal)return {};                                   // SIGNAL has no controls: it follows what the receiver does
  if(state.view==View::live&&s.voice.available) {
    const Rect vr=voice_rect(state.density);
    for(int i=0;i<4;++i)
      if(listen_button(vr,i).contains(x,y))return {ActionKind::set_listen,static_cast<uint8_t>(i)};
  }
  if(state.view==View::systems) {
    const auto b=state.density==Density::discovery_first?layout::kBasicFacts:layout::kAdvancedFacts;
    if(Rect{b.x+18,b.y+334,242,48}.contains(x,y)&&s.can_save_channel)
      return {ActionKind::save_channel};
    if(Rect{b.x+270,b.y+334,138,48}.contains(x,y)&&s.can_follow&&s.observed_system_count>0&&state.selected_system<s.observed_system_count&&
       s.observed_systems[state.selected_system].has_frequency)
      return {ActionKind::follow_system,state.selected_system};
  }
  if(state.view==View::follow) {
    if(follow_back_button().contains(x,y))return {ActionKind::follow_stop,0};
    if(s.can_save_speech&&follow_record_button().contains(x,y))return {ActionKind::toggle_save_speech,0};
    if(s.voice.available)
      for(int i=0;i<4;++i)
        if(kFollowListen[i].contains(x,y))return {ActionKind::set_listen,static_cast<uint8_t>(i)};
    return {};
  }
  if(state.view==View::setup) {
    const auto a=layout::kBasicHero,b=layout::kBasicFacts;   // same rectangles setup() draws in
    if(Rect{a.x+18,a.y+376,370,44}.contains(x,y))return {ActionKind::toggle_density};
    if(s.can_scan&&Rect{a.x+18,a.y+322,370,44}.contains(x,y))return {ActionKind::monitor_filter};
    {
      if(Rect{a.x+18,a.y+208,370,44}.contains(x,y))return {ActionKind::cycle_p25_dwell};
      if(s.p25_system[0]&&Rect{a.x+18,a.y+262,246,44}.contains(x,y))return {ActionKind::next_p25_system};
      if(Rect{a.x+268,a.y+262,58,44}.contains(x,y))return {ActionKind::import_p25_profile};
      if(s.p25_system[0]&&Rect{a.x+330,a.y+262,58,44}.contains(x,y))return {ActionKind::delete_p25_profile};
      if(p25_button(a,b,0).contains(x,y))return {ActionKind::import_p25_channels};
      if(p25_button(a,b,1).contains(x,y))return {ActionKind::toggle_p25_follow};
      if(p25_button(a,b,2).contains(x,y))return {ActionKind::toggle_p25_skip_encrypted};
      if(p25_button(a,b,3).contains(x,y))return {ActionKind::cycle_p25_modulation};
    }
    if(s.can_save_speech&&Rect{a.x+408,a.y+268,376,44}.contains(x,y))return {ActionKind::toggle_log_data};
    if(s.can_save_speech&&Rect{a.x+408,a.y+322,376,44}.contains(x,y))return {ActionKind::toggle_save_speech};
    if(s.can_save_speech&&Rect{a.x+408,a.y+376,376,44}.contains(x,y))return {ActionKind::toggle_save_iq};
    {
      for(unsigned i=0;i<dv::kBandPresetCount;++i)
        if(band_button(b,i).contains(x,y))return {ActionKind::toggle_band,static_cast<uint8_t>(i)};
    }
  }
  if(state.view==View::discover) {
    const DiscGeom g=disc_geom(state.density);
    if(!s.discover_running) {
      if(g.all_btn.contains(x,y)) return {ActionKind::toggle_band,kBandToggleAll};
      if(g.none_btn.contains(x,y)) return {ActionKind::toggle_band,kBandToggleNone};
      for(unsigned i=0;i<dv::kBandPresetCount;++i)
        if(disc_band_btn(g,i).contains(x,y)) return {ActionKind::toggle_band,static_cast<uint8_t>(i)};
    }
    if(g.up.contains(x,y)&&state.disc_offset>0) return {ActionKind::page_discover,0};
    if(g.down.contains(x,y)&&static_cast<size_t>(state.disc_offset)+kObservedSystems<s.db_systems) return {ActionKind::page_discover,1};
    if(!s.discover_running&&state.discover_pick_mode) {
      for(unsigned m=0;m<3;++m)
        if(disc_mode_btn(g,m).contains(x,y)&&s.discover_can_start)
          return {ActionKind::discover_start,static_cast<uint8_t>(m+1)};
      if(g.start.contains(x,y)) return {ActionKind::toggle_discover_picker,0};
      if(g.back.contains(x,y)) return {ActionKind::close_discover,0};
      return {};
    }
    if(g.start.contains(x,y)&&(s.discover_running||s.discover_can_start)) {
      if(s.discover_running) return {ActionKind::discover_stop,0};
      return {ActionKind::toggle_discover_picker,1};
    }
    if(g.save.contains(x,y)&&s.discover_running)return {ActionKind::discover_pause,0};
    if(g.save.contains(x,y)&&disc_can_save(s))return {ActionKind::discover_save,0};
    if(g.back.contains(x,y))return {ActionKind::close_discover,0};
    return {};
  }
  if(state.view==View::systems && s.systems_available) {
    const auto a=state.density==Density::discovery_first?layout::kBasicHero:layout::kAdvancedMain;
    if(sys_filter_btn(a).contains(x,y))return {ActionKind::cycle_system_filter,0};
    if(sys_sort_btn(a).contains(x,y))return {ActionKind::cycle_system_sort,0};
    if(list_total(s)>kObservedSystems) {
      if(Rect{a.x+18,a.y+384,94,40}.contains(x,y) && state.system_offset>0)
        return {ActionKind::page_systems,0};
      if(Rect{a.x+124,a.y+384,94,40}.contains(x,y) &&
         static_cast<size_t>(state.system_offset)+kObservedSystems<list_total(s))
        return {ActionKind::page_systems,1};
    }
    const unsigned n=std::min<unsigned>(s.observed_system_count,kObservedSystems);
    for(unsigned i=0;i<n;++i)
      if(Rect{a.x+12,a.y+66+static_cast<int>(i)*76,a.w-24,68}.contains(x,y))
        return {ActionKind::select_system,static_cast<uint8_t>(i)};
  }
  if(state.view==View::last_heard && s.last_heard_available) {
    const Rect a=state.density==Density::discovery_first?layout::kBasicHero:layout::kAdvancedMain;
    const Rect b=state.density==Density::discovery_first?layout::kBasicFacts:layout::kAdvancedFacts;
    if(heard_listen_button(b).contains(x,y) && s.can_follow && state.selected_history<s.history_count &&
       state.selected_history<kHistory && can_listen(s.history[state.selected_history]))
      return {ActionKind::follow_history,state.selected_history};
    if (s.history_count>6) {
      if(Rect{a.x+18,a.y+418,94,42}.contains(x,y) && state.history_offset>0)
        return {ActionKind::page_history,0};
      if(Rect{a.x+124,a.y+418,94,42}.contains(x,y) &&
         static_cast<size_t>(state.history_offset)+6<s.history_count)
        return {ActionKind::page_history,1};
    }
    for(int i=0;i<6;++i) {
      if(static_cast<int>(state.history_offset)+i>=s.history_count)break;
      if(Rect{a.x+12,a.y+96+i*52,a.w-24,46}.contains(x,y))
        return {ActionKind::selected_history,static_cast<uint8_t>(state.history_offset+i)};
    }
  }
  return {};
}
} // namespace orcsdr::digital_voice_ui

#include "digital_voice_dashboard_surface.hpp"
#include "screen_controller.hpp"
#include "digital_voice_dashboard_demo.hpp"
#include "../../apps/orcsdr-tab5/core/freq_match.hpp"
#ifdef NDEBUG
#undef NDEBUG // Conformance assertions are always active, including Release.
#endif
#include <cassert>
#include <cstdio>
using namespace orcsdr::digital_voice_ui;
// Test double for the real ScreenController ownership query: only the Digital
// Voice id can be owned, and only while the test says the controller granted it.
// Ownership enforcement in Surface stays live; the real controller pulls in the
// whole app, so it is not linked into this host suite.
namespace orcsdr::screens {
bool g_owns=false;
bool owns(Id id){ return id==Id::digital_voice && g_owns; }
}
namespace {int headers=0;void header(){++headers;}
int g_pad_result=0;int g_pad_draws=0;const char* g_pad_text="";
void pad_draw(const char*,const char*,const char*,const char*){++g_pad_draws;}
int pad_touch(int,int,char* entry,size_t n){std::snprintf(entry,n,"%s",g_pad_text);return g_pad_result;}
const KeypadOps g_pad{pad_draw,pad_touch};}
int main(){
  lgfx::LovyanGFX display;
  Surface ui;
  auto s=demo::make(demo::Case::disconnected);
  ui.enter();host_stub::reset();
  assert(!ui.draw(display,s,false,header));
  assert(!ui.active() && headers==0 && host_stub::calls.empty());
  orcsdr::screens::g_owns=true;
  assert(!ui.draw(display,s,true,header) && headers==0);
  assert(ui.draw(display,s,false,header) && headers==1 && ui.active());
  assert(ui.draw(display,s,false,header) && headers==1); // no redrawing header on ticks
  assert(ui.touch(30,675,s,true).kind==ActionKind::none); // overlays own touch
  assert(ui.touch(35,100,s,false).kind==ActionKind::none); // header owned by app
  assert(ui.touch(460,675,s,false).kind==ActionKind::none); // local LIVE navigation
  assert(ui.state().view==View::live);
  assert(ui.update(display,s,false));
  assert(ui.touch(1160,678,s,false).kind==ActionKind::none); // switch to SETUP
  assert(ui.state().view==View::setup);
  assert(ui.update(display,s,false));
  assert(ui.touch(90,555,s,false).kind==ActionKind::none);
  assert(ui.state().density==Density::analysis_first);
  auto scan=s;scan.can_scan=true;scan.receiver=Receiver::ready;
  assert(ui.touch(280,675,s,false).kind==ActionKind::none);
  assert(ui.state().view==View::explore);
  assert(ui.update(display,scan,false));
  assert(ui.touch(60,550,scan,false).kind==ActionKind::scan); // returned, no IO performed
  orcsdr::screens::g_owns=false;
  assert(!ui.update(display,scan,false));
  assert(ui.touch(60,550,scan,false).kind==ActionKind::none);
  // MATCH (context strip): the tap goes to the app, which searches and hands the report back. The report page is painted once,
  // value ticks do not repaint it, and CLOSE or a tab returns to the view.
  {
    orcsdr::screens::g_owns=true;ui.enter();
    auto ms=demo::make(demo::Case::disconnected);ms.revision=20;
    assert(ui.draw(display,ms,false,header));
    const Action open=ui.touch(1190,130,ms,false);
    assert(open.kind==ActionKind::toggle_match&&ui.state().match_open);
    static orcsdr::freq_match::Report report{};
    report.confidence=orcsdr::freq_match::Confidence::likely;
    std::snprintf(report.title,sizeof(report.title),"154.20500 MHz   LIKELY");
    std::snprintf(report.rows[0].name,sizeof(report.rows[0].name),"EXAMPLE FIRE");
    report.row_count=1;
    ui.set_match(&report);
    ms.revision=21;host_stub::reset();assert(ui.update(display,ms,false));
    assert(host_stub::contains("EXAMPLE FIRE")&&host_stub::contains("154.20500 MHz   LIKELY")&&host_stub::contains("CLOSE"));
    const size_t drawn=host_stub::calls.size();
    for(uint32_t r=22;r<40;++r) {ms.revision=r;assert(ui.update(display,ms,false));}
    assert(host_stub::calls.size()==drawn);                                  // nothing repaints while the report is unchanged
    // USE keeps the report open, reaches the app with the row, and only the button changes.
    const Action use=ui.touch(1180,285,ms,false);
    assert(use.kind==ActionKind::use_match&&use.value==0&&ui.state().match_open);
    assert(ui.touch(1180,340,ms,false).kind==ActionKind::none);             // no second row, no second button
    ui.set_match_used(1);
    host_stub::reset();assert(ui.update(display,ms,false));
    assert(host_stub::contains("USED")&&!host_stub::contains("EXAMPLE FIRE")&&!host_stub::contains("CLOSE"));
    assert(ui.touch(1100,590,ms,false).kind==ActionKind::none&&!ui.state().match_open);   // CLOSE
    assert(ui.touch(1190,130,ms,false).kind==ActionKind::toggle_match);
    assert(ui.touch(30,675,ms,false).kind==ActionKind::none&&!ui.state().match_open);     // a tab leaves the report
  }
  // Direct tune: tap the frequency, the shared number pad opens, a typed frequency comes back as a tune action, an impossible one keeps the pad open,
  // CANCEL closes it. The receiver owner (not the surface) starts the tuning.
  {
    orcsdr::screens::g_owns=true;ui.enter();ui.set_keypad(&g_pad);
    auto ks=demo::make(demo::Case::disconnected);ks.revision=40;ks.follow_active=true;ks.follow_frequency_hz=463400000;ks.can_scan=true;ks.receiver=Receiver::receiving;
    assert(ui.draw(display,ks,false,header));
    assert(ui.touch(500,130,ks,false).kind==ActionKind::none&&ui.state().view==View::explore);              // SCAN: not the frequency
    // SIGNAL tab (tab 5): the frequency is in the strip, large
    assert(ui.touch(990,675,ks,false).kind==ActionKind::none&&ui.state().view==View::signal);
    ks.revision=41;host_stub::reset();assert(ui.update(display,ks,false));
    assert(host_stub::contains("463.400000 MHz")&&host_stub::contains("TAP TO TUNE")&&!host_stub::contains("DISCOVERY FIRST")&&!host_stub::contains("ANALYSIS FIRST"));
    assert(ui.touch(500,130,ks,false).kind==ActionKind::none&&ui.state().keypad_open);                       // tapping the frequency opens the pad (UI only)
    g_pad_draws=0;ks.revision=42;assert(ui.update(display,ks,false)&&g_pad_draws==1);
    ks.revision=43;assert(ui.update(display,ks,false)&&g_pad_draws==1);                                        // drawn once, the pad repaints its own field
    g_pad_result=1;g_pad_text="463.";assert(ui.touch(300,300,ks,false).kind==ActionKind::none&&ui.state().keypad_open);   // a key
    g_pad_result=3;g_pad_text="5.0";assert(ui.touch(700,660,ks,false).kind==ActionKind::none&&ui.state().keypad_open&&ui.state().keypad_entry[0]==0);   // 5 MHz is not tunable here
    g_pad_text="2000";assert(ui.touch(700,660,ks,false).kind==ActionKind::none&&ui.state().keypad_open);
    g_pad_text="154.6";const Action tune=ui.touch(700,660,ks,false);
    assert(tune.kind==ActionKind::tune_frequency&&tune.arg==154600000&&!ui.state().keypad_open&&ui.state().view==View::signal);     // SIGNAL stays on SIGNAL
    g_pad_draws=0;ks.revision=44;host_stub::reset();assert(ui.update(display,ks,false)&&g_pad_draws==0&&host_stub::contains("SIGNAL SUMMARY"));   // the screen is back
    assert(ui.touch(500,130,ks,false).kind==ActionKind::none&&ui.state().keypad_open);
    g_pad_result=2;assert(ui.touch(300,660,ks,false).kind==ActionKind::none&&!ui.state().keypad_open);        // CANCEL
    // LIVE: the big frequency opens the pad too, and a tune from SCAN moves to LIVE
    assert(ui.touch(460,675,ks,false).kind==ActionKind::none&&ui.state().view==View::live);
    ks.revision=45;assert(ui.update(display,ks,false));
    assert(ui.touch(100,220,ks,false).kind==ActionKind::none&&ui.state().keypad_open);
    g_pad_result=3;g_pad_text="463.4";assert(ui.touch(700,660,ks,false).arg==463400000);
    assert(ui.touch(280,675,ks,false).kind==ActionKind::none&&ui.state().view==View::explore);
    ks.revision=46;assert(ui.update(display,ks,false));
    assert(ui.touch(100,290,ks,false).kind==ActionKind::none&&ui.state().keypad_open);                         // SCAN: the frequency is tappable
    g_pad_text="462.5625";const Action t2=ui.touch(700,660,ks,false);
    assert(t2.kind==ActionKind::tune_frequency&&t2.arg==462562500&&ui.state().view==View::live);             // a typed frequency from SCAN lands on LIVE
    ui.leave();orcsdr::screens::g_owns=false;
  }
  ui.leave();assert(!ui.active());
  std::puts("PASS ScreenController owner, shared header, overlay, navigation and scan dispatch");
}

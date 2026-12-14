"""Exercise real FM tab routing, station and health drawing on a recording display.
Only out-of-scope functions (header, other views and icons) are stubbed.
"""

import pathlib
import shutil
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
ui = root / "apps/orcsdr-tab5/ui"
src = (ui / "fm_dashboard.cpp").read_text(encoding="utf8")


def section(start, end):
    i = src.index(start)
    return src[i : src.index(end, i)]


# Extend a copy of the existing recording mock, never firmware includes.
mock = (root / "tests/pocsag_dashboard_render/mock/M5Unified.h").read_text()
mock = mock.replace("middle_right };", "middle_right, top_left };").replace(
    "void clearScrollRect()",
    "bool drawPng(const uint8_t*,unsigned,int,int,int,int,int,int,float,float){return true;} "
    "bool drawJpg(const uint8_t*,unsigned,int,int,int,int,int,int,float,float){return true;} "
    "void setClipRect(int,int,int,int) {} void clearClipRect() {} void clearScrollRect()",
)
code = r"""
#include "M5Unified.h"
#include "fm_dashboard.hpp"
#include "redraw_guard.hpp"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#define strlcpy(d,s,n) snprintf(d,n,"%s",s)
#define strlcat(d,s,n) snprintf(d+strlen(d),n-strlen(d),"%s",s)
namespace orcsdr::fm {
#ifdef ORC_HD_DASH
namespace hd_clip {const char* status();}
#endif
Snapshot g_snapshot;
View g_view=View::listen;
bool g_keypad=false;
void draw_tab_icon(View,int,int,uint16_t) {}
void draw_listen_static() {}
void draw_listen_dynamic() {}
void draw_settings_static() {}
void draw_settings_dynamic() {}
void draw_spectrum_static() {}
void draw_spectrum_dynamic() {}
void draw_keypad() {}
void draw() { M5.Display.fillScreen(0); }
"""
code += section("constexpr uint16_t kBg", "constexpr uint32_t kFmMinHz")
code += section("void text(", "void button(")
code += section("void draw_tabs(", "void draw_segment_meter(")
code += section("ui::RedrawGuard station_info", "void draw_settings_static(")
code += r"""
#ifdef ORC_HD_DASH
namespace hd_clip {
struct Info {const char *name="KRVM", *title="Live Title",*artist="Live Artist",*album="Test";unsigned services=3,art_revision=0,guide_services=4,packet_services=0;bool station_logo=false;};
Info current{};
Info info(){return current;}
struct Artwork { const uint8_t *bytes;unsigned size,width,height;bool png;};
unsigned acquired=0,released=0;
Artwork acquire_art(unsigned revision){
    static uint8_t data{};
    if(!revision)return {};
    ++acquired;return {&data,1,320,240,revision==1};
}
void release_art(Artwork& a){if(a.bytes)++released;}
unsigned frequency(){return 91900000;}
bool pending(){return true;}
const char* status(){return "HD1 LIVE";}
void cancel(){}
}
void draw_radio_icon(int,int,uint16_t) {}
int key_paints=0;
void button(int,int,int,int,const char*,uint16_t,bool){++key_paints;}
#endif
"""
code += section("#ifdef ORC_HD_DASH\nui::RedrawGuard hd_fields", "uint16_t waterfall_color(")
code += "#ifdef ORC_HD_DASH\n" + section("const char* artwork_status(unsigned revision){", "#endif") + "#endif\n"
code += (
    "Action tab(int x,int y){\n"
    + section("  if (y >= kTabsY)", "  if (g_view == View::listen ||")
    + " return {}; }\n"
)
code += r"""
}
int main(){
  using namespace orcsdr::fm;
  g_snapshot.running=true;
  g_snapshot.effective_sps=g_snapshot.target_sps=2560000;
  strcpy(g_snapshot.program_service,"KZEL");
#ifdef ORC_HD_DASH
  g_snapshot.frequency_hz=91900000;
  g_snapshot.sound_enabled=true;
  tab(955,675);
  assert(host::drew("Detected HD1 HD2 HD3"));
  assert(host::drew("Live Artist") && host::drew("NOW PLAYING"));
  assert(tab(80,555).value==1 && tab(550,555).value==2);
  assert(tab(1020,555).value==0);
  // Additional advertised services remain informational until a packet table arrives.
  hd_clip::current.packet_services=0xff;
  draw_dynamic();
  for(unsigned i=0;i<9;++i){
    const auto key=tab(24+(2*i+1)*1232/18,555);
    assert(key.kind==ActionKind::hd_action && key.value==(i==8?0:i+1));
  }
  g_snapshot.hd_requested=4;
  draw_dynamic();
  host::reset();
  key_paints=0;
  g_snapshot.hd_requested=5;
  draw_dynamic();
  assert(key_paints==2 && host::direct.empty());
  g_snapshot.hd_requested=0;
  hd_clip::current.packet_services=0x95;
  draw_dynamic();
  assert(tab(390,555).value==3 && tab(640,555).value==5 && tab(880,555).value==8);
  hd_clip::current.packet_services=0;
  draw_dynamic();
  assert(!host::full_clears);
  host::reset();
  draw_dynamic();
  assert(host::direct.empty());
  hd_clip::current.art_revision=1;
  draw_dynamic();
  hd_clip::current.title="Next title";
  draw_dynamic();
  assert(hd_clip::acquired==1 && hd_clip::released==1);
  assert(std::string(artwork_status(1))=="drawn");
  assert(std::string(artwork_status(2))=="pending");
  hd_clip::current.art_revision=2;
  hd_clip::current.station_logo=true;
  draw_dynamic();
  assert(host::drew("STATION LOGO"));
  host::reset();
  draw_dynamic();
  assert(host::direct.empty());
  hd_clip::current.station_logo=false;
  assert(hd_clip::acquired==2 && hd_clip::released==2);
  assert(std::string(artwork_status(2))=="drawn");
  assert(std::string(artwork_status(0))=="none");
  hd_clip::current.art_revision=0;
  draw_dynamic();
  assert(host::drew("No image received") && !host::full_clears);
  g_snapshot.sound_enabled=false;
  draw_dynamic();
  assert(host::drew("Sound muted") && !host::full_clears);
  host::reset();
#endif
  tab(540,675);
  assert(host::drew("KZEL") && host::drew("Searching"));
  for (auto c: host::direct) assert(c.y>=132);
  assert(!host::full_clears);
  host::reset();
  draw_dynamic(); draw_dynamic();
  assert(host::direct.empty());
  g_snapshot.rds_locked=true;
  draw_dynamic();
  assert(host::drew("Locked") && !host::drew("KZEL"));
  host::reset();
  tab(785,675);
  assert(host::drew("2560.0 kS/s") && host::drew("DSP MAX TIME"));
  int tabs=0;
  for(auto c: host::direct){
    assert(c.y>=132);
    if(c.y>=630 && c.text) ++tabs;
  }
  assert(tabs==2 && !host::full_clears);
  host::reset();
  tab(785,675);
  draw_dynamic(); draw_dynamic();
  assert(host::direct.empty());
  g_snapshot.dsp_percent=84;
  draw_dynamic();
  assert(host::drew("84%") && !host::drew("DSP MAX TIME"));
  for(auto c: host::direct) assert(c.y>=290 && c.y<460);
  host::reset();
  tab(540,675); tab(785,675);
  assert(host::drew("KZEL / FM / MONO") && host::drew("84%") && !host::full_clears);
  host::reset();
  host::now_ms+=1000;
  g_snapshot.dsp_percent=12;
  draw_dynamic();
  assert(host::drew("12%") && !host::full_clears);
  assert(history.bars[58]==84 && history.bars[59]==12);
  host::now_ms+=61000;
  draw_dynamic();
  assert(history.bars[58]==0 && history.bars[59]==12);
#ifdef ORC_HD_DASH
  host::reset();
  g_snapshot.hd_active=true;
  g_snapshot.hd_requested=2;
  g_snapshot.hd_speaker=1;
  g_snapshot.decode_seq=1;
  g_snapshot.decode_ms=1318;
  g_snapshot.hd_buffer=8;
  draw_dynamic();
  assert(host::drew("HD DECODE TIME") && host::drew("1318 ms"));
  assert(host::drew("HD1") && host::drew("HD2") && host::drew("8 / 14"));
  assert(!host::full_clears && !history.bars[58] && history.bars[59]==71);
  host::reset();
  draw_dynamic();
  assert(host::direct.empty());
  g_snapshot.hd_buffer=7;
  draw_dynamic();
  assert(host::drew("7 / 14"));
  for(auto c:host::direct)assert(c.x>=808 && c.y>=290 && c.y<349);
  host::now_ms+=2000;
  draw_dynamic();
  assert(history.bars[57]==71 && !history.bars[59]);
  host::reset();
  host::now_ms+=1100;
  draw_dynamic();
  assert(host::drew("--"));
  g_snapshot.decode_seq++;
  g_snapshot.decode_ms=1487;
  draw_dynamic();
  assert(history.bars[59]==81);
  g_snapshot.frequency_hz+=200000;
  g_snapshot.decode_seq=0;
  draw_dynamic();
  for(auto v:history.bars)assert(!v);
  assert(!host::full_clears);
#endif
  printf("PASS: FM tab changes, live lock, bounded updates, idle ticks and re-entry. Guards: %zu bytes\n",
    sizeof(health_fields)+sizeof(station_info)*3);
}
"""
with tempfile.TemporaryDirectory() as folder:
    path = pathlib.Path(folder)
    (path / "M5Unified.h").write_text(mock, encoding="utf8")
    (path / "render.cpp").write_text(code, encoding="utf8")
    if shutil.which("cl"):
        build = [
            "cl",
            "/nologo",
            "/EHsc",
            "/utf-8",
            "/std:c++17",
            "/I" + str(ui),
            "render.cpp",
        ]
    else:
        build = ["c++", "-std=c++17", "-I" + str(ui), "render.cpp", "-o", "render.exe"]
    for extra in ([], ["/DORC_HD_DASH" if shutil.which("cl") else "-DORC_HD_DASH"]):
        subprocess.run(build + extra, cwd=folder, check=True)
        subprocess.run([str(path / "render.exe")], cwd=folder, check=True)

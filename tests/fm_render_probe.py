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
    "void setClipRect(int,int,int,int) {} void clearClipRect() {} void clearScrollRect()",
)
code = r"""
#include "M5Unified.h"
#include "fm_dashboard.hpp"
#include "redraw_guard.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#define strlcpy(d,s,n) snprintf(d,n,"%s",s)
#define strlcat(d,s,n) snprintf(d+strlen(d),n-strlen(d),"%s",s)
namespace orcsdr::fm {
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
struct Info {const char *name="KRVM", *title="Live Title",*artist="Live Artist",*album="Test";unsigned services=3;};
Info info(){return {};}
unsigned frequency(){return 91900000;}
bool pending(){return true;}
const char* status(){return "HD1 LIVE";}
void cancel(){}
}
void draw_radio_icon(int,int,uint16_t) {}
void button(int,int,int,int,const char*,uint16_t,bool){}
#endif
"""
code += section("#ifdef ORC_HD_DASH\nui::RedrawGuard hd_fields", "uint16_t waterfall_color(")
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
  assert(host::drew("Live Artist") && host::drew("NOW PLAYING"));
  assert(tab(80,555).value==1 && tab(550,555).value==2);
  assert(tab(1020,555).value==4);
  assert(!host::full_clears);
  host::reset();
  draw_dynamic();
  assert(host::direct.empty());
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
  assert(host::drew("2560.0 / 2560.0") && host::drew("DSP MAX TIME"));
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
  for(auto c: host::direct) assert(c.y>=414 && c.y<630);
  host::reset();
  tab(540,675); tab(785,675);
  assert(host::drew("KZEL") && host::drew("84%") && !host::full_clears);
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

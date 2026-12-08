"""Compile the actual Home footer code that runs while the MATCH report is open, with a recording stand-in.
Usage: python tools/test_home_match_footer.py OUTPUT_DIR
Tests only that repaint path; physical display acceptance is separate.
"""
import pathlib, re, subprocess, sys

root = pathlib.Path(__file__).resolve().parents[1]
out = pathlib.Path(sys.argv[1]).resolve()
out.mkdir(parents=True, exist_ok=True)
home = (root / "apps/orcsdr-tab5/ui/home_dashboard.cpp").read_text(errors="replace")


def function(name):
    m = re.search(r"^void " + name + r"\([^{};]*\)\s*\{", home, re.M)
    assert m, name
    end, depth = m.end(), 1
    while depth:
        depth += (home[end] == "{") - (home[end] == "}")
        end += 1
    return home[m.start():end]


# The report path of update() must go through the function under test.
assert re.search(r"if \(match_open\) \{[^}]*repaint_around_match\(", home), "update() no longer uses repaint_around_match"

code = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
struct Snapshot { bool driver_ready = true; char receiver[12] = "RTL V4"; uint32_t effective_sps = 2400000,
                  filter_bandwidth_hz = 12000; float relative_dbfs = -40.0f; } current;
struct Area { int x, y, w, h; };
std::vector<Area> areas;
std::vector<std::string> texts;
int header_draws = 0, gain_draws = 0, bias_draws = 0, write_depth = 0;
struct DisplayStub {
  void startWrite() { ++write_depth; }
  void endWrite() { --write_depth; }
  void fillRect(int x, int y, int w, int h, int) { areas.push_back({x, y, w, h}); }
} ;
struct { DisplayStub Display; } M5;
constexpr int kPanel = 1, kGreen = 2, kDim = 3, TFT_ORANGE = 4, TFT_LIGHTGREY = 5;
void footer_text(const char* value, int, int) { texts.push_back(value); }
void draw_header_status() { ++header_draws; }
void draw_footer_gain() { ++gain_draws; }
void draw_footer_bias() { ++bias_draws; }
'''
for name in ("draw_footer_receiver", "draw_footer_sample", "draw_footer_bandwidth", "draw_footer_level",
             "repaint_around_match"):
    code += function(name) + "\n"
code += r'''
bool shows(const char* wanted) {
  return std::find(texts.begin(), texts.end(), wanted) != texts.end();
}
// Nothing may be cleared above the footer: that is where the report is.
bool only_footer() {
  for (const Area& a : areas)
    if (a.y < 654 || a.w >= 1280) return false;
  return true;
}
int main() {
  // The receiver goes away, comes back, and goes again while the report stays open.
  for (int round = 0; round < 3; ++round) {
    texts.clear();
    current.driver_ready = round % 2;
    std::strcpy(current.receiver, round % 2 ? "RTL V4" : "NO SDR");
    repaint_around_match(false, true, false, false, false, false);
    CHECK(shows(current.receiver));
  }
  CHECK(header_draws == 3 && gain_draws == 3 && bias_draws == 3);
  texts.clear();
  current.effective_sps = 1024000;
  current.filter_bandwidth_hz = 200000;
  current.relative_dbfs = -22.0f;
  repaint_around_match(false, false, true, true, true, false);
  CHECK(shows("1.024 MSPS") && shows("BW 200 kHz") && shows("-22 dBFS"));
  CHECK(header_draws == 3 && gain_draws == 3);
  // Ticks with nothing new draw nothing.
  const size_t drawn = areas.size() + texts.size();
  for (int i = 0; i < 20; ++i) repaint_around_match(false, false, false, false, false, false);
  CHECK(areas.size() + texts.size() == drawn);
  repaint_around_match(true, false, false, false, false, true);
  CHECK(header_draws == 4 && gain_draws == 4 && bias_draws == 4);
  CHECK(only_footer() && write_depth == 0);
  std::puts("PASS Home under MATCH: footer values follow the receiver, nothing over the report, zero full-screen clears");
}
'''
(out / "test.cpp").write_text(code)
(out / "CMakeLists.txt").write_text(
    "cmake_minimum_required(VERSION 3.16)\nproject(home_match_footer LANGUAGES CXX)\n"
    "add_executable(home_match_footer test.cpp)\ntarget_compile_features(home_match_footer PRIVATE cxx_std_17)\n")
subprocess.run(["cmake", "-S", str(out), "-B", str(out / "build")], check=True, stdout=subprocess.DEVNULL)
subprocess.run(["cmake", "--build", str(out / "build"), "--config", "Debug"], check=True, stdout=subprocess.DEVNULL)
exe = out / "build/Debug/home_match_footer.exe" if sys.platform == "win32" else out / "build/home_match_footer"
subprocess.run([str(exe)], check=True)

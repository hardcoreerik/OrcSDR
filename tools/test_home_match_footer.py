"""Compile the actual Home update, MATCH dismissal and footer code, with a recording stand-in.
Usage: python tools/test_home_match_footer.py OUTPUT_DIR
Tests those paths only; physical display acceptance is separate.
"""
import pathlib, re, subprocess, sys

root = pathlib.Path(__file__).resolve().parents[1]
out = pathlib.Path(sys.argv[1]).resolve()
out.mkdir(parents=True, exist_ok=True)
home = (root / "apps/orcsdr-tab5/ui/home_dashboard.cpp").read_text(errors="replace")


def function(signature):
    m = re.search(r"^" + signature + r"[^{};]*\{", home, re.M)
    assert m, signature
    end, depth = m.end(), 1
    while depth:
        depth += (home[end] == "{") - (home[end] == "}")
        end += 1
    return home[m.start():end]


def constants(first):
    m = re.search(r"^constexpr int " + first + r" =[^;]*;", home, re.M)
    assert m, first
    return m[0] + "\n"


# The tap that dismisses the report, taken as written from tap_action().
dismiss = re.search(r"^  if \(match_open\) \{   // any other tap closes the report\n(.*?)^  \}$", home, re.M | re.S)
assert dismiss, "tap_action() no longer dismisses the report here"

code = r'''
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
struct Snapshot {
  bool driver_ready = true, tuner_out_of_range = false, step_adjustable = true;
  char receiver[12] = "RTL V4", mode[12] = "FM", db_match[8] = "";
  uint32_t revision = 0, tuner_revision = 0, audio_revision = 0, status_revision = 0;
  uint32_t effective_sps = 2400000, filter_bandwidth_hz = 12000, span_hz = 0, step_hz = 0;
  float relative_dbfs = -40.0f;
} current;
struct Area { int x, y, w, h; };
std::vector<Area> areas;
std::vector<std::string> texts;
std::map<int, std::string> footer;   // what each footer position shows now
int full_clears = 0, header_draws = 0, gain_draws = 0, bias_draws = 0, write_depth = 0;
struct DisplayStub {
  void startWrite() { ++write_depth; }
  void endWrite() { --write_depth; }
  void fillRect(int x, int y, int w, int h, int) { areas.push_back({x, y, w, h}); }
  void drawRect(int, int, int, int, int) {}
  void fillScreen(int) { ++full_clears; }
  int size = 1;
  void setTextSize(int s) { size = s; }
  int textWidth(const char* s) { return static_cast<int>(std::strlen(s)) * 6 * size; }
};
struct { DisplayStub Display; } M5;
constexpr int kPanel = 1, kGreen = 2, kDim = 3, TFT_ORANGE = 4, TFT_LIGHTGREY = 5, kCyan = 6, TFT_BLACK = 0;
bool shown = true, browser = false, keypad = false, match_open = false, gain_popup = false, filter_popup = false,
     mode_popup = false, bias_popup = false, g_px_valid = false, spectrum_ceiling_valid = false;
void footer_text(const char* value, int x, int) { texts.push_back(value); footer[x] = value; }
void draw_header_status() { ++header_draws; }
void draw_footer_gain() { ++gain_draws; }
void draw_footer_bias() { ++bias_draws; }
bool gain_changed(const Snapshot&, const Snapshot&) { return false; }
void frame(int, int, int, int, int, int) {}
std::map<std::string, int> drawn_size;   // text size each string was last drawn with
void text(const char* value, int, int, int, int size = 2, int = 0) { drawn_size[value] = size; }
constexpr int TFT_YELLOW = 7, middle_center = 0;
void draw_band_label() {} void draw_match_button() {} void draw_idle_spectrum() {}
void draw_waterfall_tuner_state(bool = false) {} void draw_frequency() {}
void draw_tuning_controls() {} void draw_step_size_controls() {} void draw_filter_panel() {} void draw_gain_panel() {}
void draw_gain_popup() {} void draw_filter_popup() {} void draw_mode_popup() {} void draw_bias_popup() {}
void draw_match() {} void draw_footer() {}
struct Action {};
'''
code += "".join(constants(name) for name in ("kReadoutY", "kModeX", "kMainX", "kPlotX", "kSpectrumY", "kWaterfallY", "kPopShift", "kPopX"))
for signature in (r"void draw_mode_chip\(", r"void draw_footer_receiver\(", r"void draw_footer_sample\(", r"void draw_footer_bandwidth\(",
                  r"void draw_footer_level\(", r"void repaint_around_match\(", r"void draw_receiver_chrome\(",
                  r"bool popup_open\(", r"void close_popup\(", r"void update\("):
    code += function(signature) + "\n"
code += "Action tap_to_dismiss() {\n" + dismiss[1] + "  return {};\n}\n"
code += r'''
static_assert(kMainY + kMainH <= 654, "the report must not reach the footer");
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
  // MODE chip through update() and re-entry: long names shrink, short ones stay large, unchanged ticks draw nothing.
  {
    const auto chip_fills = [] {
      return std::count_if(areas.begin(), areas.end(), [](const Area& a) { return a.x == kModeX && a.w == kModeW; });
    };
    const auto size_of = [](const char* mode) { return std::strlen(mode) > 7 ? 1 : 2; };
    current = Snapshot{};
    for (const char* mode : {"POCSAG1200", "AM", "POCSAG1200", "FM"}) {
      Snapshot next = current;
      ++next.revision;
      ++next.tuner_revision;
      std::snprintf(next.mode, sizeof(next.mode), "%.*s", static_cast<int>(sizeof(next.mode)) - 1, mode);
      areas.clear();
      drawn_size.clear();
      update(next);
      CHECK(chip_fills() == 1 && drawn_size.count(mode) && drawn_size[mode] == size_of(mode));
      for (int tick = 0; tick < 3; ++tick) {   // same snapshot again, then a new one with nothing changed
        areas.clear();
        drawn_size.clear();
        update(next);
        ++next.revision;
        update(next);
        CHECK(chip_fills() == 0 && !drawn_size.count(mode));
      }
      for (int entry = 0; entry < 2; ++entry) {   // leaving and coming back repaints the chrome
        shown = false;
        areas.clear();
        drawn_size.clear();
        ++next.revision;
        update(next);
        CHECK(areas.empty() && drawn_size.empty());
        shown = true;
        draw_receiver_chrome();
        CHECK(chip_fills() == 1 && drawn_size.count(mode) && drawn_size[mode] == size_of(mode));
      }
      CHECK(full_clears == 0 && write_depth == 0);
    }
    current = Snapshot{};
    areas.clear();
  }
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

  // Through update(): the receiver is unplugged under the report, then the report is dismissed. The footer must
  // already say so, with no further update and no screen clear. Both ways of closing it.
  for (int way = 0; way < 2; ++way) {
    current = Snapshot{};
    footer.clear();
    match_open = true;
    Snapshot unplugged = current;
    unplugged.revision = 1;
    unplugged.driver_ready = false;
    std::strcpy(unplugged.receiver, "NO SDR");
    unplugged.effective_sps = 0;
    areas.clear();
    update(unplugged);
    CHECK(match_open && only_footer());
    CHECK(footer[98] == "NO SDR");
    const std::string sample = footer[278];
    areas.clear();
    if (way == 0) tap_to_dismiss(); else close_popup();
    CHECK(!match_open && footer[98] == "NO SDR" && footer[278] == sample);
    for (const Area& a : areas) CHECK(a.y + a.h <= 654);   // dismissal does not clear the footer
    CHECK(full_clears == 0 && write_depth == 0);
  }
  std::puts("PASS Home under MATCH: footer follows the receiver and is current after dismissal, zero full-screen clears");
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

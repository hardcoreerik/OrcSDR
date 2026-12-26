// Host test for the CoreP4X 480x480 FT8 dashboard: geometry and the information text's paragraphs (no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/ft8_compact_layout_tests.cpp
#include "ft8_compact_layout.hpp"
#include "ft8_info_reflow.hpp"
#include "ft8_info_text.cpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

using orcsdr::cui::Rect;
using namespace orcsdr::ft8::layout;

// Everything shown together sits between the header and the tab bar and nothing overlaps; targets are at least 44 px.
static void check(const char* page, std::vector<Rect> targets, std::vector<Rect> regions, bool strip = true) {
  if (strip) {
    targets.insert(targets.end(), {kStripClock, kInfo});
    regions.push_back(kStripDial);
  }
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (size_t i = 0; i < targets.size(); ++i) {
    const Rect& a = targets[i];
    if (a.x < 0 || a.x + a.w > 480 || a.y < orcsdr::cui::kHeaderH || a.y + a.h > orcsdr::cui::kTabsY) {
      std::printf("%s: %d,%d %dx%d is outside the content area\n", page, a.x, a.y, a.w, a.h);
      assert(false);
    }
    for (size_t j = i + 1; j < targets.size(); ++j)
      if (a.intersects(targets[j])) {
        std::printf("%s: %d,%d %dx%d overlaps %d,%d\n", page, a.x, a.y, a.w, a.h, targets[j].x, targets[j].y);
        assert(false);
      }
  }
}
static bool inside(const Rect& outer, const Rect& r) {
  return r.x >= outer.x && r.y >= outer.y && r.x + r.w <= outer.x + outer.w && r.y + r.h <= outer.y + outer.h;
}
template <typename F>
static std::vector<Rect> many(int count, F rect) {
  std::vector<Rect> out;
  for (int i = 0; i < count; ++i) out.push_back(rect(i));
  return out;
}
static std::vector<Rect> join(std::vector<Rect> a, std::initializer_list<Rect> b) {
  a.insert(a.end(), b);
  return a;
}

int main() {
  check("live", {kDial, kMode, kGain}, {kLiveInfo, kWaterfallCard, kTimer, kLatest});
  assert(inside(kWaterfallCard, kPicture) && inside(kWaterfallCard, kFreeMemory) && kFreeMemory.h >= 44);
  assert(inside(kTimer, kSlotDial) && inside(kTimer, kTimerStatus) && !kSlotDial.intersects(kTimerStatus));
  for (int i = 0; i < kLatestRows; ++i) assert(inside(kLatest, latest_row(i)));
  assert(audio_x(200, 200, 3000) == 0 && audio_x(3000, 200, 3000) == kPicture.w - 1);

  check("decodes", join(many(kDecodeRows, decode_row), {kNewer, kOlder, kClear}),
        join(many(5, decode_chip), {kDecodeHeader, kPageText}));
  check("map", {kMapWorld, kMapRecent, kMapLabels}, {kMapTitle, kWorld, kMapCredit, kMapStatus});
  check("recent grids", {kMapWorld, kMapRecent, kMapLabels}, join(many(kListCells, list_cell), {kListTitle}));
  check("hunter", join(many(12, hunt_band), {kHuntFast, kHuntDecode, kHuntStop, kHuntBest}), {kHuntStatus});
  check("heard", join(many(kListCells, list_cell), {kHeardStations, kHeardConditions}), {kListTitle});
  check("conditions", {kHeardStations, kHeardConditions}, {kConditions});
  for (int i = 0; i < 8; ++i) assert(inside(kConditions, sector_row(i)));
  std::vector<Rect> setup = join(many(3, family), {kExpert});
  for (int i = 0; i < 5; ++i) setup.push_back(submode(i));
  std::vector<Rect> facts = join(many(4, fact_row), {setup_status(0), setup_status(1), kSetupTitle});
  check("setup", setup, facts);

  check("mode popup", many(3, mode_pick), {});
  for (int i = 0; i < 3; ++i) assert(inside(kModePanel, mode_pick(i)));
  check("station popup", {kStationClose}, many(7, station_row));
  for (int i = 0; i < 7; ++i) assert(inside(kStationPanel, station_row(i)));
  assert(inside(kStationPanel, kStationClose));
  check("info", {kInfoPrev, kInfoNext, kInfoClose}, {}, false);
  assert(info_line_y(kInfoLines - 1) + 9 < kInfoPrev.y && inside(kFullPanel, kInfoButtons));
  check("gain", {kGainAuto, kGainManual, kGainRtlAgc, kGainClose, kGainMinus, kGainBar, kGainPlus},
        {kGainReadout, kGainLevel, kGainMeter, kGainAdvice, kGainHelp}, false);
  assert(gain_step_at(kGainBar.x, 29) == 0 && gain_step_at(479, 29) == 28 && gain_step_at(100, 0) == 0);
  std::vector<Rect> tune = join(many(12, tune_key), {kTuneMinus, kTunePlus, kTuneMinus10, kTunePlus10, kTuneEnter,
                                                     kTuneAuto, kTuneClose});
  for (int i = 0; i < 6; ++i) tune.push_back(tune_step(i));
  check("tune", tune, {kTuneReadout, kTuneMessage, kTuneEntry, kTuneHint}, false);
  for (const Rect& r : tune) assert(inside(kFullPanel, r));

  // Paragraphs keep every word of every topic, in order, and keep labelled entries apart.
  using namespace orcsdr::ft8::info;
  const auto words = [](const std::string& text) {
    std::string out;
    for (char c : text)
      if (c != ' ' && c != ':') out += c;   // a label's column gap may become a colon
    return out;
  };
  for (int t = 0; t < static_cast<int>(Topic::count); ++t) {
    const Page p = page(static_cast<Topic>(t));
    std::string source, flowed;
    for (size_t i = 0; i < p.line_count; ++i) source += p.lines[i];
    for (size_t line = 0; line < p.line_count;) {
      char text[640];
      const size_t next = paragraph(p, line, text, sizeof(text));
      assert(next > line && std::strlen(text) + 1 < sizeof(text));
      flowed += text;
      line = next;
    }
    assert(words(source) == words(flowed));
  }
  assert(starts_paragraph("DT      how early") && starts_paragraph("SNR     signal strength") && starts_paragraph("GAIN: tap it"));
  assert(starts_paragraph("  QUIET    nothing there"));
  assert(!starts_paragraph("        available (JS8") && !starts_paragraph("is a signal. The") && !starts_paragraph("EN82, which"));
  std::puts("ft8_compact_layout_tests OK");
}

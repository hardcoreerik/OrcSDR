// Host test for the CoreP4X 480x480 Dead Air geometry (pure header, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/dead_air_compact_layout_tests.cpp
#include "dead_air_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using orcsdr::cui::Rect;
using namespace orcsdr::dead_air::layout;

// Everything shown together sits between the header and the tab bar without overlapping; targets are at least 44 px.
static void check(const char* page, std::vector<Rect> targets, const std::vector<Rect>& regions, int top = orcsdr::cui::kHeaderH) {
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (size_t i = 0; i < targets.size(); ++i) {
    const Rect& a = targets[i];
    if (a.w <= 0 || a.h <= 0 || a.x < 0 || a.x + a.w > 480 || a.y < top || a.y + a.h > orcsdr::cui::kTabsY) {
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
template <class F>
static std::vector<Rect> list(int n, F f) {
  std::vector<Rect> out;
  for (int i = 0; i < n; ++i) out.push_back(f(i));
  return out;
}
static std::vector<Rect> operator+(std::vector<Rect> a, const std::vector<Rect>& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}

int main() {
  using V = std::vector<Rect>;
  assert(orcsdr::cui::tab(0, kPages).w >= orcsdr::cui::kMinTarget);
  // Header additions: clear of the battery and RTL-TCP row (y 27 on), the BIAS badge (x 240 on) and each other.
  assert(kInfoTap.w >= 44 && kInfoTap.h >= 44 && inside(kInfoTap, kInfoIcon));
  assert(!kMic.intersects(kInfoTap) && !kMic.intersects(kBeacon));
  for (const Rect& r : {kInfoIcon, kMic, kBeacon}) assert(r.y + r.h <= 27 && r.x + r.w <= 240);

  check("overview", list(2, [](int i) { return cell(kOverviewButtons, i, 2); }), {kInvest, kLive, kLatest, kEnvCard, kMicStrip});
  assert(inside(kInvest, kOrb) && inside(kLive, kStrip));
  for (int i = 0; i < 4; ++i) assert(inside(kLatest, latest_row(i)));

  check("spectrum", list(7, tune_cell) + V{kMapChip, kPlot, kWaterfall, kSweepStart, kSweepPreset, kSweepDwell},
        {kFrequency, kSettled, kPlotTitle, kPeak, kLegend, kLegendTicks, kTuneLabel, kModeLabel, kSweepLabel, kSweepInfo,
         kSpectrumNote});
  check("audio", {}, {kAudioTitle, kAudioPlot, kAnalysis, kSource});
  for (int i = 0; i < 3; ++i) assert(inside(kAnalysis, audio_row(i)));

  check("environment", list(3, window_button) + V{kChartTouch},
        list(4, reading_cell) + V{kEnvTitle, kEnvState, kChartAxis, kCursorText, env_note(0), env_note(1)});
  for (int i = 0; i < 3; ++i) {
    assert(inside(kChartTouch, chart_title(i)) && inside(kChartTouch, chart(i)) && !chart(i).intersects(chart_title(i)));
    if (i) assert(!chart(i - 1).intersects(chart_title(i)));
  }

  check("events", list(kEventRows, event_row) + list(4, [](int i) { return cell(kEventNav, i, 4); }), {kEventTitle, kEventState});
  check("event detail", list(3, [](int i) { return cell(kDetailButtons, i, 3); }) + V{kClose},
        list(6, detail_line) + V{kFrameTitle, kFrameSub, kDetailClip});
  check("detection", list(3, [](int i) { return cell(kSensitivity, i, 3); }) + V{kClose, kMark, kControlRun, kChime},
        list(4, detect_line) + V{kFrameTitle, kFrameSub, kSensLabel});

  check("review clips", list(4, clip_row) + list(2, [](int i) { return cell(kReviewTabs, i, 2); }) +
        list(2, [](int i) { return cell(kClipButtons, i, 2); }), list(3, clip_line) + V{kReplayState, kReplayNote});
  check("review archive", list(2, [](int i) { return cell(kReviewTabs, i, 2); }), {kLogCard, kClipCard, kMicCard});
  assert(inside(kClipCard, kClipSwitch) && inside(kMicCard, kMicSwitch) && kClipSwitch.h >= 44 && kMicSwitch.h >= 44);

  check("scrub", {kClose, kScrubTouch, kScrubPlay}, list(6, scrub_line) + V{kFrameTitle, kFrameSub, kScrubTicks, kScrubPlayNote});
  assert(inside(kScrubTouch, kScrubRf) && inside(kScrubTouch, kScrubAudio) && !kScrubRf.intersects(kScrubAudio));
  check("control", {kClose, kControlButton}, list(16, [](int i) { return control_cell(i / 4, i % 4); }) +
        V{kFrameTitle, kFrameSub, kControlText, kControlState, kControlTime, kControlBar, kControlNote, kControlMeasured,
          kControlAdvice, kControlButtonNote});
  check("session", {kClose}, list(9, session_name) + list(9, session_value) + V{kFrameTitle, kFrameSub, kSessionNote});
  check("veil", list(3, [](int i) { return cell(kVeilRow, i, 3); }) + V{kClose, kVeilToggle},
        list(6, veil_line) + V{kVeilTitle, kVeilSub, kVeilStream, kVeilMeasured, kVeilSymbolic, kVeilNote});
  for (const Rect& card : {kVeilMeasured, kVeilSymbolic})
    for (int i = 0; i < 4; ++i)
      assert(inside(card, veil_name(card, i)) && inside(card, veil_value(card, i)) && !veil_name(card, i).intersects(veil_value(card, i)));
  assert(inside(kVeilSymbolic, kVeilRune));

  check("help", list(4, [](int i) { return cell(kInfoButtons, i, 4); }), list(kInfoLines, info_line) + V{kInfoTitle});
  std::puts("dead_air_compact_layout_tests OK");
}

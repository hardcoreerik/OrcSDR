// Host test for the CoreP4X 480x480 dashboard geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/compact_ui_layout_tests.cpp
#include "am_compact_layout.hpp"
#include "fm_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <vector>

using orcsdr::cui::Rect;

// Every rect sits between the header and the tab bar and none overlap; touch targets are at least 44 px.
static void check(const char* page, std::vector<Rect> targets, std::initializer_list<Rect> regions) {
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions);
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

int main() {
  using namespace orcsdr::cui;
  for (int count : {4, 5, 6}) {
    for (int i = 0; i < count; ++i) {
      assert(tab(i, count).inside_screen() && tab(i, count).w >= kMinTarget);
      assert(tab_at(tab(i, count).cx(), tab(i, count).cy(), count) == i);
    }
    assert(tab_at(479, 479, count) == count - 1);
    assert(tab_at(240, kTabsY - 1, count) == -1);
  }
  {
    using namespace orcsdr::fm::layout;
    std::vector<Rect> listen{kPreset, kFrequency, kListenGain.mode, kListenGain.touch()};
    for (int i = 0; i < 5; ++i) listen.push_back(cell(kListenButtons, i, 5));
    check("fm.listen", listen, {kLevel, kStation, kRadioText, kRunning, kStereo, kVuLeft, kVuRight});
    check("fm.spectrum", {kPlot, kWaterfall, kSpanDown, kSpanUp, kSpectrumGain.mode, kSpectrumGain.touch()},
          {kSpecFrequency, kSpecFilter, kSpecStereo, kSpecRds, kSpecIq, kSpecLeft, kSpecRight, kSpanValue});
    check("fm.rds", {}, {kNow, rds_row(0), rds_row(1), rds_row(2), rds_row(3), kStatusRow, kAudioBars});
    std::vector<Rect> health;
    for (int i = 0; i < 12; ++i) health.push_back(health_cell(i));
    check("fm.health", health, {kHealthResult});
    check("fm.settings", {kSound, kVolDown, kVolUp, kStep, kBwDown, kBwUp, kGraphics, kRecording, kScanPresets, kDevice,
                          kHome, kSettingsGain.mode, kSettingsGain.touch()}, {});
    assert(kListenGain.step_at(0, 29) == 0 && kListenGain.step_at(479, 29) == 28 && kListenGain.step_at(200, 0) == -1);
  }
  {
    using namespace orcsdr::am::layout;
    std::vector<Rect> listen{kFrequency, kListenGain.mode, kListenGain.touch(), kPageDown, kPageUp, kSaveCurrent};
    for (int i = 0; i < 4; ++i) listen.push_back(cell(kTuneRow, i, 4));
    for (int i = 0; i < 6; ++i) listen.push_back(preset_rect(i));
    check("am.listen", listen, {kMatch, kTuning, kMeter, kLevelText, kPageText});
    std::vector<Rect> finder{kScan, kPlan, kDiscard, kSaveSelected};
    for (int i = 0; i < 6; ++i) finder.push_back(result_rect(i));
    check("am.finder", finder, {kFinderHint});
    check("am.spectrum", {kPlot, kWaterfall, kFilterTouch, kSpanDown, kSpanUp, kSpectrumGain.mode, kSpectrumGain.touch()},
          {kSpecFrequency, kSpecInfo, kFilterText, kSpanValue});
    check("am.settings", {kSound, kVolDown, kVolUp, kStep, kGraphics, kRecord, kDevice, kHome, kSettingsGain.mode,
                          kSettingsGain.touch()}, {kStatus});
    check("am.dialog", {dialog_button(0), dialog_button(1), dialog_button(2)}, {});
    for (int i = 0; i < 3; ++i) assert(kDialog.contains(dialog_button(i).cx(), dialog_button(i).cy()));
  }
  std::puts("compact_ui_layout_tests OK");
}

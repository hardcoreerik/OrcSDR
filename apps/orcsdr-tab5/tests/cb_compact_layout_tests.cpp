// Host test for the CoreP4X 480x480 CB dashboard geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/cb_compact_layout_tests.cpp
#include "cb_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using namespace orcsdr::cb;
using namespace orcsdr::cb::layout;

// Everything shown together sits between the header and the tabs without overlapping; targets are at least 44 px.
static void check(const char* page, std::vector<Rect> targets, const std::vector<Rect>& regions) {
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

static bool within(const Rect& a, const Rect& b) {
  return a.x >= b.x && a.y >= b.y && a.x + a.w <= b.x + b.w && a.y + a.h <= b.y + b.h;
}

int main() {
  for (int i = 0; i < kTabCount; ++i) {   // the shared handler divides x by kTabW: it must agree with the drawn tabs
    const Rect tab = orcsdr::cui::tab(i, kTabCount);
    assert(tab.x == i * kTabW && tab.w == kTabW && tab.y == kTabsY);
  }
  {
    std::vector<Rect> controls;
    for (int i = 0; i < 12; ++i) {
      controls.push_back(control_rect(i));
      assert(within(control_rect(i), kControlCard));
    }
    const std::vector<Rect> card{kChannelText, kStateBadge, kFrequencyText, kModeText, kNote, kOnAir, kMeterMarks,
                                 kMeter, kLevelText, kSquelchText};
    for (const Rect& r : card) assert(within(r, kNowCard));
    std::vector<Rect> regions = card;
    regions.push_back(kStripTitle);
    regions.push_back(kStripThreshold);
    // The 40 bars are one continuous surface, like a plot: a slot is a full target high but only 22 px wide.
    for (size_t channel = 0; channel < kChannelCount; ++channel) {
      const Rect touch = bar_touch(channel);
      assert(touch.w >= kMinBarW && touch.h >= orcsdr::cui::kMinTarget && within(touch, kStrip));
      assert(within(bar_slot(channel), touch) && within(bar_label(channel), touch));
      regions.push_back(touch);
    }
    check("cb.listen", controls, regions);
  }
  check("cb.spectrum", {{kSpectrumX, kSpectrumY, kSpectrumW, kSpectrumH},
                        {kSpectrumX, kWaterfallY, kSpectrumW, kWaterfallH}, kSpecDown, kSpecUp},
        {kSpecTitle, kSpecHint, kSpecChannel, {kSpectrumX, kAxisY, kSpectrumW, kAxisH}});
  {
    std::vector<Rect> targets{kLogPrev, kLogNext, kLogClear};
    for (int row = 0; row < kLogRows; ++row) {
      targets.push_back(log_row(row));
      assert(within(log_row(row), kLogBody));
    }
    check("cb.activity", targets, {kLogPage, kLogTitle, kOnAirList});
    check("cb.activity.empty", {kLogPrev, kLogNext, kLogClear}, {kLogPage, kLogTitle, kOnAirList, kLogBody});
  }
  {
    std::vector<Rect> targets{kLockClear, kLockSsb};
    for (size_t channel = 0; channel < kChannelCount; ++channel) targets.push_back(grid_cell(channel));
    check("cb.channels", targets, {kListTitle, kListInfo});
  }
  {
    std::vector<Rect> targets, regions;
    for (int row = 0; row < kSetupRows; ++row) {
      targets.push_back(setup_value_rect(row));
      if (!setup_cycles(row)) {
        targets.push_back(setup_rect(kSetupMinus, row));
        targets.push_back(setup_rect(kSetupPlus, row));
      }
      regions.push_back(setup_rect(kSetupText, row));
      assert(within(setup_value_rect(row), setup_row(row)) && within(setup_rect(kSetupText, row), setup_row(row)));
    }
    check("cb.setup", targets, regions);
  }
  std::puts("cb compact layout: ok");
  return 0;
}

#pragma once
// Pure 480x480 geometry of the CB dashboard's five tabs (host-tested). The names shared with the 1280x720 layout in
// cb_dashboard.cpp mean the same thing there, so both boards use one set of touch handlers and one self-check.
#include "cb_scanner.hpp"
#include "compact_ui_layout.hpp"

namespace orcsdr::cb::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

constexpr int kTabCount = 5;
constexpr int kTabsY = cui::kTabsY;
constexpr int kTabW = 480 / kTabCount;

// LISTEN: now-playing card, twelve controls, and the 40 channels as two rows of 20 bars.
constexpr Rect kNowCard{X, 52, W, 104};
constexpr Rect kChannelText{20, 55, 128, 38};
constexpr Rect kStateBadge{150, 58, 134, 28};
constexpr Rect kFrequencyText{288, 54, 172, 22};
constexpr Rect kModeText{288, 76, 172, 19};
constexpr Rect kNote{20, 95, 220, 14}, kOnAir{244, 95, 216, 14};
constexpr Rect kMeterMarks{20, 109, 440, 13};
constexpr Rect kMeter{20, 122, 440, 12};
constexpr Rect kLevelText{20, 137, 220, 15}, kSquelchText{244, 137, 216, 15};
constexpr Rect kControlCard{X, 160, W, 140};
constexpr Rect control_rect(int i) { return cell({X, 160 + (i / 4) * 48, W, 44}, i % 4, 4, 4); }
constexpr Rect kStrip{X, 304, W, 110};
constexpr Rect kStripTitle{X + 6, 306, 250, 13}, kStripThreshold{X + 258, 306, W - 264, 13};
constexpr int kBarsPerRow = 20;
constexpr int kBarH = 33;
constexpr int kBarLabelH = 13;
constexpr int kMinBarW = 22;
constexpr Rect bar_slot(size_t channel) {
  const int column = static_cast<int>(channel % kBarsPerRow), row = static_cast<int>(channel / kBarsPerRow);
  const int x0 = kStrip.x + 4 + column * (kStrip.w - 8) / kBarsPerRow;
  const int x1 = kStrip.x + 4 + (column + 1) * (kStrip.w - 8) / kBarsPerRow;
  return {x0, 320 + row * 46, x1 - x0, kBarH};
}
constexpr Rect bar_label(size_t channel) {
  const Rect slot = bar_slot(channel);
  return {slot.x, slot.y + slot.h, slot.w, kBarLabelH};
}
constexpr Rect bar_touch(size_t channel) {   // the bar and its number
  const Rect slot = bar_slot(channel);
  return {slot.x, slot.y, slot.w, kBarH + kBarLabelH};
}

// SPECTRUM: the whole band is always in view, so a channel is about 10 px wide; the bottom row corrects a near miss.
constexpr Rect kSpecTitle{X, 52, W, 18}, kSpecHint{X, 70, W, 16};
constexpr int kSpectrumX = X;
constexpr int kSpectrumW = W;
constexpr int kSpectrumY = 88;
constexpr int kSpectrumH = 118;
constexpr int kAxisY = kSpectrumY + kSpectrumH;
constexpr int kAxisH = 30;
constexpr int kWaterfallY = kAxisY + kAxisH + 2;
constexpr int kWaterfallH = 126;
constexpr Rect kSpecDown{X, 368, 100, 44}, kSpecChannel{X + 106, 368, W - 212, 44}, kSpecUp{X + W - 100, 368, 100, 44};

// ACTIVITY
constexpr int kLogRows = 6;
constexpr Rect kLogPrev{X, 52, 48, 44}, kLogPage{62, 52, 44, 44}, kLogNext{108, 52, 48, 44};
constexpr Rect kLogTitle{162, 52, 160, 44}, kLogClear{328, 52, 140, 44};
constexpr Rect kOnAirList{X, 98, W, 20};
constexpr Rect kLogBody{X, 120, W, 294};
constexpr Rect log_row(int row) { return {X, 120 + row * 49, W, 47}; }

// CHANNELS
constexpr int kGridCols = 8;
constexpr Rect kListTitle{X, 52, W, 20}, kListInfo{X, 72, W, 16};
constexpr Rect kLockClear = cell({X, 90, W, 44}, 0, 2), kLockSsb = cell({X, 90, W, 44}, 1, 2);
constexpr Rect grid_cell(size_t channel) {
  return {X + static_cast<int>(channel % kGridCols) * 57, 138 + static_cast<int>(channel / kGridCols) * 55, 55, 53};
}

// SETUP: name and help on the left, minus / value / plus on the right. Rows that cycle use the full width as one button.
constexpr int kSetupRows = 8;
constexpr Rect kSetupMinus{276, 0, 44, 44}, kSetupValue{322, 0, 98, 44}, kSetupPlus{422, 0, 44, 44};
constexpr Rect setup_row(int row) { return {X, 52 + row * 45, W, 44}; }
constexpr Rect kSetupText{18, 0, 252, 44};
constexpr Rect setup_rect(const Rect& base, int row) { return {base.x, setup_row(row).y + base.y, base.w, base.h}; }
constexpr bool setup_cycles(int row) { return row == 0 || row >= 5; }
constexpr Rect setup_value_rect(int row) {
  return setup_rect(setup_cycles(row) ? Rect{kSetupMinus.x, 0, kSetupPlus.x + kSetupPlus.w - kSetupMinus.x, 44}
                                      : kSetupValue, row);
}

}  // namespace orcsdr::cb::layout

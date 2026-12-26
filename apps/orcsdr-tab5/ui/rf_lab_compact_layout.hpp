#pragma once
// Pure 480x480 geometry of the RF Lab screens (host-tested).
#include "compact_ui_layout.hpp"

namespace orcsdr::rf_lab::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

// The Tab5's CONTROLS page is two tabs here: CONTROLS (tuning) and RECEIVER (switches, driver and capabilities).
enum Tab : int { kLiveTab, kControlsTab, kReceiverTab, kMeasureTab, kRecordsTab, kTabCount };

// Header: RF Lab has its own, because BACK restores the entry settings (the shared Home button would not).
constexpr Rect kBack{X, 2, 84, 44};
constexpr Rect kTitle{106, 2, 214, 26}, kSubtitle{106, 29, 214, 16};
constexpr Rect kChip{328, 4, 140, 40};

// Results of a tap, on every tab except LIVE (nothing to tap there).
constexpr Rect kMessage{X, 366, W, 46};

// LIVE
constexpr Rect kPlot{X, 52, W, 112}, kWaterfall{X, 168, W, 84};
constexpr int kMetricCount = 10;
// The left column is wider: it holds the peak frequency and the DC offset.
constexpr Rect metric_rect(int i) { return {i % 2 ? X + 268 : X, 256 + (i / 2) * 32, i % 2 ? W - 268 : 266, 30}; }

// CONTROLS and RECEIVER: rows with the reading on the left and one or two buttons on the right.
constexpr int kRowH = 55, kButtonsW = 190;
constexpr Rect button_area(const Rect& row) { return {row.x + row.w - kButtonsW - 4, row.y + 4, kButtonsW, row.h - 8}; }
constexpr Rect row_button(const Rect& row, int i) { return cell(button_area(row), i, 2); }
constexpr Rect row_text(const Rect& row, int line) {   // 0 name, 1 value, 2 detail
  return {row.x + 8, row.y + (line == 0 ? 3 : line == 1 ? 17 : 38), row.w - kButtonsW - 18, line == 1 ? 20 : 14};
}
constexpr Rect kControlsNote{X, 52, W, 16};
constexpr int kControlRows = 5;    // frequency, rate, tuner bandwidth, ppm, gain
constexpr Rect control_row(int i) { return {X, 70 + i * 59, W, kRowH}; }
constexpr int kReceiverRows = 3;   // RTL AGC, bias tee, exit behaviour
constexpr Rect receiver_row(int i) { return {X, 52 + i * 59, W, kRowH}; }
constexpr Rect kInfo{X, 229, W, 133};
constexpr int kInfoLines = 7;
constexpr Rect info_line(int i) { return {X + 8, 233 + i * 18, W - 16, 16}; }

// MEASURE
constexpr Rect kMeasureTitle{X, 52, W, 28}, kMeasureHint{X, 82, W, 16};
constexpr Rect measure_button(int i) { return cell({X, 104 + (i / 2) * 56, W, 50}, i % 2, 2); }
constexpr Rect kRunState{X, 220, W, 22}, kRunNote{X, 244, W, 22};
constexpr Rect reference_line(int i) { return {X, 272 + i * 23, W, 22}; }
constexpr Rect kRecipes{X, 344, W, 16};

// RECORDS
constexpr Rect kRecordsTitle{X, 52, W, 28}, kStorage{X, 82, W, 22};
constexpr Rect kRecordsPath{X, 108, W, 16}, kRecordsHint{X, 128, W, 16};
constexpr int kRecordRows = 8;
constexpr Rect record_row(int i) { return {X, 152 + i * 26, W, 24}; }

}  // namespace orcsdr::rf_lab::layout

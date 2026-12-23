#pragma once
// Pure 480x480 geometry of the Shortwave dashboard's five tabs (host-tested).
#include "compact_ui_layout.hpp"

namespace orcsdr::shortwave::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;
constexpr int kTabCount = 5;

// LIVE
constexpr Rect kFrequencyMinus{X, 50, 52, 50}, kFrequencyEntry{X + 58, 50, W - 116, 50}, kFrequencyPlus{X + W - 52, 50, 52, 50};
constexpr Rect kStep{X, 103, 104, 44};
constexpr Rect kFilterDown{X + 110, 103, 48, 44};     // the SSB clarifier's "-" in USB and LSB
constexpr Rect kFilterValue{X + 164, 103, 132, 44};
constexpr Rect kFilterUp{X + 302, 103, 48, 44};       // the clarifier's "+"
constexpr Rect kMode{X + 356, 103, W - 356, 44};
constexpr Rect kTools{X, 150, W, 44};
constexpr Rect kClean = cell(kTools, 0, 6), kBoost = cell(kTools, 1, 6), kNoiseReduction = cell(kTools, 2, 6);
constexpr Rect kNotch = cell(kTools, 3, 6), kSquelch = cell(kTools, 4, 6), kTuner = cell(kTools, 5, 6);
constexpr Rect kStatus{X, 195, W, 16};
struct Scope {
  Rect plot, scale, waterfall;
};
// The scope gives up some height while the TUNER drawer is open, as it gives up width on the 1280x720 screen.
constexpr Scope scope(bool drawer_open) {
  return drawer_open ? Scope{{X, 254, W, 62}, {X, 316, W, 14}, {X, 331, W, 35}}
                     : Scope{{X, 212, W, 86}, {X, 298, W, 15}, {X, 314, W, 52}};
}
constexpr Rect kZoomIn{X, 369, 130, 44}, kSpan{X + 136, 369, W - 272, 44}, kZoomOut{X + W - 130, 369, 130, 44};

// The TUNER drawer covers the two control rows and the status line.
constexpr Rect kDrawer{X, 103, W, 148};
constexpr Rect kRoute{X + 8, 106, W - 16, 14};
constexpr Rect kDrawerButtons{X + 8, 122, W - 16, 44};
constexpr Rect kTunerAgc = cell(kDrawerButtons, 0, 3), kRtlAgc = cell(kDrawerButtons, 1, 3);
constexpr Rect kDrawerClose = cell(kDrawerButtons, 2, 3);
constexpr Rect kGainLabel{X + 8, 168, 80, 14}, kDrawerLevel{X + 92, 168, 180, 14}, kGainValue{X + 276, 168, W - 284, 14};
constexpr Rect kGainArea{X + 8, 183, W - 16, 66};     // slider and hints, or why there is no gain control
constexpr Rect kGainTrack{X + 22, 192, W - 44, 12};
constexpr Rect kGainTouch{X + 4, 176, W - 8, 44};
constexpr int drawer_line_y(int i) { return 189 + i * 13; }   // up to five lines of small text in kGainArea

// Shared by the four list pages
constexpr Rect kSubtitle{X, 50, W, 16}, kStorage{X, 67, W, 14};

// ON AIR
constexpr int kOnAirRows = 6;
constexpr Rect on_air_row(int i) { return {X, 86 + i * 55, W, 50}; }
constexpr Rect kOnAirList{X, 86, W, 328};
constexpr Rect kOnAirEmpty{X, 120, W, 180};

// HUNT
constexpr int kHuntResults = 6;
constexpr Rect kBandDown{X, 70, 52, 48}, kBand{X + 58, 70, W - 116, 48}, kBandUp{X + W - 52, 70, 52, 48};
constexpr Rect kStart{X, 124, 200, 48}, kCancel{X + 206, 124, 150, 48}, kProgress{X + 362, 124, W - 362, 48};
constexpr Rect result_rect(int i) { return cell({X, 178 + (i / 2) * 79, W, 74}, i % 2, 2, 8); }
constexpr Rect kHuntList{X, 178, W, 236};
constexpr Rect kHuntEmpty{X, 190, W, 180};

// MEMORY and LOGBOOK
constexpr int kRowsPerPage = 5;
constexpr Rect kPageDown{X, 84, 48, 44}, kPageText{X + 52, 84, 92, 44}, kPageUp{X + 148, 84, 48, 44};
constexpr Rect kSaveCurrent{X + 202, 84, W - 202, 44};
constexpr Rect kLogCurrent = cell(kSaveCurrent, 0, 2), kExport = cell(kSaveCurrent, 1, 2);
constexpr Rect list_row(int i) { return {X, 132 + i * 57, W, 52}; }
constexpr Rect row_delete(int i) { return {X + W - 72, list_row(i).y, 72, 52}; }
constexpr Rect row_edit(int i) { return {X + W - 128, list_row(i).y, 50, 52}; }
constexpr Rect row_favorite(int i) { return {X + W - 184, list_row(i).y, 50, 52}; }
constexpr Rect memory_text(int i) { return {X, list_row(i).y, W - 190, 52}; }
constexpr Rect log_text(int i) { return {X, list_row(i).y, W - 134, 52}; }
constexpr Rect kList{X, 132, W, 282};
constexpr Rect kListEmpty{X, 160, W, 180};

constexpr size_t page_count(size_t entries) { return entries ? (entries + kRowsPerPage - 1) / kRowsPerPage : 1; }

// Gain steps are spread evenly along the track; the ends are the first and the last step.
constexpr size_t gain_step_at(int x, size_t steps) {
  if (steps < 2) return 0;
  const int offset = x <= kGainTrack.x ? 0 : x >= kGainTrack.x + kGainTrack.w ? kGainTrack.w : x - kGainTrack.x;
  return (static_cast<size_t>(offset) * (steps - 1) + kGainTrack.w / 2) / kGainTrack.w;
}

// Filter edge distance from the centre line, in pixels.
constexpr int filter_half_px(uint32_t bandwidth_hz, uint32_t span_hz) {
  const int64_t half = static_cast<int64_t>(bandwidth_hz) * W / (2 * static_cast<int64_t>(span_hz ? span_hz : 1u));
  return static_cast<int>(half < 3 ? 3 : half > W / 2 - 2 ? W / 2 - 2 : half);
}
// Dragging an edge moves it by what the finger moved, so grabbing it slightly off the line does not jump.
constexpr uint32_t dragged_bandwidth(uint32_t start_hz, int outward_px, uint32_t span_hz) {
  const int64_t hz = static_cast<int64_t>(start_hz) + 2 * static_cast<int64_t>(outward_px) * (span_hz ? span_hz : 1u) / W;
  return static_cast<uint32_t>((hz < 3000 ? 3000 : hz > 30000 ? 30000 : hz) / 1000 * 1000);
}

}  // namespace orcsdr::shortwave::layout

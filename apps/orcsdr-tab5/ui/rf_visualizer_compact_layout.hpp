#pragma once
// Pure 480x480 geometry and pixel arithmetic of the Visualizer (host-tested). No M5GFX or ESP-IDF headers.
// Full-screen view: a title strip, the plot canvas and a bottom strip. The control bar (HUD) replaces the text in the two
// strips, so it never covers the plot; the chooser covers the plot, and the control drawer its lower part.
#include "compact_ui_layout.hpp"

#include <algorithm>

namespace orcsdr::visualizer::layout {

using cui::Rect;
using cui::cell;

constexpr int kViews = 12;

constexpr Rect kTop{0, 0, 480, 48};
constexpr Rect kCanvas{0, 50, 480, 380};        // composed off screen and pushed whole
constexpr int kPlotW = kCanvas.w;
constexpr int kAxisH = 20;
constexpr int kPlotH = kCanvas.h - kAxisH;      // the axis labels are below the plot, in the same canvas
constexpr Rect kPlot{kCanvas.x, kCanvas.y, kPlotW, kPlotH};   // on the screen
constexpr Rect kBottom{0, 432, 480, 48};

// Title strip without the control bar
constexpr Rect kTopHandle{190, 2, 100, 5};
constexpr Rect kNumber{6, 8, 42, 34};
constexpr Rect kTitle{56, 8, 312, 34};
constexpr Rect kState{372, 8, 102, 34};
// Bottom strip without the control bar
constexpr Rect kBottomHandle{190, 473, 100, 5};
constexpr Rect kStatus1{8, 433, 464, 18};
constexpr Rect kStatus2{8, 452, 464, 18};

// Control bar
constexpr Rect kBack{4, 2, 76, 44}, kPrev{84, 2, 50, 44}, kName{138, 2, 284, 44}, kNext{426, 2, 50, 44};
constexpr Rect kFreeze{4, 434, 84, 44}, kControls{92, 434, 104, 44}, kLock{200, 434, 84, 44}, kSpan{288, 434, 68, 44};
constexpr Rect kFps{360, 434, 116, 44};

// A short message over the top of the plot
constexpr Rect kToast{20, 54, 440, 40};
constexpr int kToastBottom = 96;                // the plot is drawn below this line while a message shows
constexpr Rect kSourceBox{40, 130, 400, 64};    // stays visible above an open drawer

// Chooser: all twelve views, over the plot
constexpr Rect chooser_cell(int i) { return {8 + (i % 2) * 234, 54 + (i / 2) * 62, 230, 58}; }

// Drawer: four pages and CLOSE, then four control rows
constexpr Rect kDrawer{0, 214, 480, 266};
constexpr int kDrawerRows = 4;
constexpr Rect drawer_tab(int i) { return cell({4, 220, 472, 46}, i, 5, 4); }   // 4 = CLOSE
constexpr Rect drawer_row(int i) { return {4, 272 + i * 52, 404, 48}; }
constexpr Rect row_label(int i) { return {8, drawer_row(i).y, 134, 48}; }
constexpr Rect row_minus(int i) { return {146, drawer_row(i).y, 48, 48}; }
constexpr Rect row_value(int i) { return {198, drawer_row(i).y, 158, 48}; }
constexpr Rect row_plus(int i) { return {360, drawer_row(i).y, 48, 48}; }
constexpr Rect row_action(int i) { return {146, drawer_row(i).y, 262, 48}; }
constexpr Rect kScrollUp{416, 272, 60, 74}, kScrollText{416, 350, 60, 48}, kScrollDown{416, 402, 60, 74};
constexpr int scroll_max(int count) { return std::max(0, count - kDrawerRows); }
constexpr int scroll_step(int first, int count, int direction) {   // one row stays in view for context
  return std::clamp(first + direction * (kDrawerRows - 1), 0, scroll_max(count));
}
// Presets page
constexpr Rect quick_preset(int i) { return cell({4, 272, 472, 48}, i, 3, 4); }
constexpr Rect preset_slot(int i) { return cell({4, 324 + (i / 2) * 52, 472, 48}, i % 2, 2, 4); }
constexpr Rect kRename{4, 428, 472, 48};

// Channelized tiles: at most four across, so the level still fits in a tile
struct Grid { int cols, rows; };
constexpr Grid channel_grid(int count) {
  const int cols = count <= 4 ? 2 : 4;
  return {cols, (count + cols - 1) / cols};
}
constexpr Rect channel_tile(int index, int count) {   // inside the canvas
  const Grid g = channel_grid(count);
  const int w = kPlotW / g.cols, h = kPlotH / g.rows;
  return {(index % g.cols) * w, (index / g.cols) * h, w, h};
}
constexpr int channel_at(int px, int py, int count) {
  for (int i = 0; i < count; ++i)
    if (channel_tile(i, count).contains(px, py)) return i;
  return -1;
}

// Occupancy page, inside the canvas
constexpr Rect kHeat{0, 0, kPlotW, 170};
constexpr int kOccCaptionY = 183, kOccPercentY = 200, kOccRowH = 14;
constexpr int kOccBarsY = 224, kOccBarsH = 94, kOccNumberY = 328;

// Offset from the centre frequency under a plot column.
constexpr int64_t offset_hz(int px, uint32_t span_hz) {
  return static_cast<int64_t>(px) * span_hz / kPlotW - static_cast<int64_t>(span_hz / 2);
}
// Same, for a tap inside a channelizer tile: each tile shows its own slice of the span.
constexpr int64_t tile_offset_hz(int px, int index, int count, uint32_t span_hz) {
  const Rect t = channel_tile(index, count);
  return static_cast<int64_t>(index) * span_hz / count +
         static_cast<int64_t>(px - t.x) * span_hz / count / t.w - static_cast<int64_t>(span_hz / 2);
}
constexpr uint32_t tuned_hz(uint32_t center_hz, int64_t offset) {
  return static_cast<uint32_t>(std::max<int64_t>(1, static_cast<int64_t>(center_hz) + offset));
}

// The transform covers the whole sample rate; the page shows `span_hz` of it around the centre.
struct Crop { size_t first, count; };
constexpr bool full_span(uint32_t span_hz, uint32_t rate_sps) {
  return rate_sps == 0 || span_hz == 0 || static_cast<uint64_t>(span_hz) * 100 >= static_cast<uint64_t>(rate_sps) * 98;
}
constexpr Crop crop_bins(size_t bins, uint32_t span_hz, uint32_t rate_sps) {
  if (bins < 16 || full_span(span_hz, rate_sps)) return {0, bins};
  const size_t wanted = static_cast<size_t>(static_cast<uint64_t>(bins) * span_hz / rate_sps);
  const size_t half = std::max<size_t>(4, wanted / 2);
  return {bins / 2 - half, half * 2};
}

// Whole pixels the audio picture must move for `elapsed_ms`; 0 while less than one is due. *used_ms is the time they
// stand for, so the remainder carries over and the picture keeps its true speed on this narrow plot.
constexpr int audio_pixels(uint32_t elapsed_ms, uint32_t span_s, uint32_t* used_ms) {
  const uint32_t span_ms = std::max<uint32_t>(1, span_s) * 1000u;
  const uint32_t pixels = static_cast<uint32_t>(std::min<uint64_t>(
      static_cast<uint64_t>(elapsed_ms) * kPlotW / span_ms, kPlotW));
  *used_ms = pixels == kPlotW ? elapsed_ms : (pixels * span_ms + kPlotW - 1) / kPlotW;
  return static_cast<int>(pixels);
}

// Gestures (Tab5 distances scaled to this panel)
constexpr int kTapSlop = 20, kDoubleTapSlop = 40, kSwipe = 60, kSwipeUp = 24;

}  // namespace orcsdr::visualizer::layout

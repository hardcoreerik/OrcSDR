// Host test for the CoreP4X 480x480 Visualizer geometry (pure header, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/rf_visualizer_compact_layout_tests.cpp
#include "rf_visualizer_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using namespace orcsdr::visualizer::layout;

static void check(const char* page, std::vector<Rect> targets, const std::vector<Rect>& regions, const Rect& area) {
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (size_t i = 0; i < targets.size(); ++i) {
    const Rect& a = targets[i];
    if (!a.inside_screen() || a.x < area.x || a.y < area.y || a.x + a.w > area.x + area.w || a.y + a.h > area.y + area.h) {
      std::printf("%s: %d,%d %dx%d is outside its area\n", page, a.x, a.y, a.w, a.h);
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
  check("strips", {kTop, kCanvas, kBottom}, {}, {0, 0, 480, 480});
  check("title", {}, {kTopHandle, kNumber, kTitle, kState}, kTop);
  check("status", {}, {kBottomHandle, kStatus1, kStatus2}, kBottom);
  check("bar.top", {kBack, kPrev, kName, kNext}, {}, kTop);
  check("bar.bottom", {kFreeze, kControls, kLock, kSpan}, {kFps}, kBottom);
  std::vector<Rect> cells;
  for (int i = 0; i < kViews; ++i) cells.push_back(chooser_cell(i));
  check("chooser", cells, {}, kCanvas);

  std::vector<Rect> tabs, rows{kScrollUp, kScrollDown}, labels{kScrollText}, presets{kRename};
  for (int i = 0; i < 5; ++i) tabs.push_back(drawer_tab(i));
  for (int i = 0; i < kDrawerRows; ++i) {
    rows.push_back(row_minus(i));
    rows.push_back(row_value(i));
    rows.push_back(row_plus(i));
    labels.push_back(row_label(i));
    assert(row_action(i).x == row_minus(i).x && row_action(i).x + row_action(i).w == row_plus(i).x + row_plus(i).w);
  }
  for (int i = 0; i < 3; ++i) presets.push_back(quick_preset(i));
  for (int i = 0; i < 4; ++i) presets.push_back(preset_slot(i));
  rows.insert(rows.end(), tabs.begin(), tabs.end());
  presets.insert(presets.end(), tabs.begin(), tabs.end());
  check("drawer.controls", rows, labels, kDrawer);
  check("drawer.presets", presets, {}, kDrawer);
  check("message", {}, {kToast, kSourceBox}, {0, kCanvas.y, 480, kDrawer.y - kCanvas.y});
  assert(kToast.y + kToast.h <= kToastBottom && kToastBottom <= kSourceBox.y);

  // Every row can be reached, and stepping stops at both ends.
  assert(scroll_max(3) == 0 && scroll_max(18) == 14);
  int first = 0;
  for (int i = 0; i < 10; ++i) first = scroll_step(first, 18, 1);
  assert(first + kDrawerRows == 18 && scroll_step(0, 18, -1) == 0 && scroll_step(0, 3, 1) == 0);

  for (int count : {2, 4, 8, 16}) {
    std::vector<Rect> tiles;
    for (int i = 0; i < count; ++i) {
      tiles.push_back(channel_tile(i, count));
      assert(channel_at(tiles[i].cx(), tiles[i].cy(), count) == i);
      // The left edge of tile i is the start of slice i; its middle is the middle of the slice.
      assert(tile_offset_hz(tiles[i].x, i, count, 960000) == static_cast<int64_t>(i) * 960000 / count - 480000);
      assert(tile_offset_hz(tiles[i].cx(), i, count, 960000) == (2 * i + 1) * 480000ll / count - 480000);
    }
    check("channels", tiles, {}, {0, 0, kPlotW, kPlotH});
  }
  assert(channel_at(0, kPlotH, 8) == -1);
  for (int bands : {4, 8, 16, 32}) assert(kPlotW % bands == 0);
  assert(kHeat.h < kOccCaptionY - 6 && kOccPercentY + kOccRowH + 7 <= kOccBarsY);
  assert(kOccBarsY + kOccBarsH < kOccNumberY - 6 && kOccNumberY + kOccRowH + 6 <= kPlotH);

  assert(offset_hz(0, 960000) == -480000 && offset_hz(kPlotW / 2, 960000) == 0);
  assert(tuned_hz(100000000, -480000) == 99520000u && tuned_hz(1000, -5000) == 1u);

  assert(crop_bins(1024, 960000, 960000).count == 1024 && crop_bins(1024, 960000, 959000).count == 1024);
  assert(crop_bins(1024, 960000, 0).count == 1024 && crop_bins(1024, 2400000, 960000).count == 1024);
  assert(crop_bins(1024, 480000, 960000).first == 256 && crop_bins(1024, 480000, 960000).count == 512);
  assert(crop_bins(1024, 1000, 2400000).count == 8);

  uint32_t used = 0;
  assert(audio_pixels(33, 10, &used) == 1 && used == 21);
  assert(audio_pixels(33, 60, &used) == 0 && used == 0);
  assert(audio_pixels(100000, 5, &used) == kPlotW && used == 100000);
  uint32_t drawn = 0, last = 0;   // ten seconds of 33 ms frames move the picture by its whole width
  for (uint32_t now = 33; now <= 10000; now += 33) {
    drawn += audio_pixels(now - last, 10, &used);
    last += used;
  }
  assert(drawn >= kPlotW - 8 && drawn <= kPlotW);
  std::puts("rf_visualizer_compact_layout_tests OK");
}

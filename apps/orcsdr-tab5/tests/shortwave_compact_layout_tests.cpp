// Host test for the CoreP4X 480x480 Shortwave geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/shortwave_compact_layout_tests.cpp
#include "shortwave_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <vector>

using orcsdr::cui::Rect;

// Everything shown together sits between the header and the tab bar without overlaps; touch targets are at least 44 px.
static void check(const char* page, std::vector<Rect> rects, std::initializer_list<Rect> regions) {
  bool ok = true;
  for (const Rect& r : rects)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      ok = false;
    }
  rects.insert(rects.end(), regions);
  for (size_t i = 0; i < rects.size(); ++i) {
    const Rect& a = rects[i];
    if (a.x < 0 || a.x + a.w > 480 || a.y < orcsdr::cui::kHeaderH || a.y + a.h > orcsdr::cui::kTabsY) {
      std::printf("%s: %d,%d %dx%d is outside the content area\n", page, a.x, a.y, a.w, a.h);
      ok = false;
    }
    for (size_t j = i + 1; j < rects.size(); ++j)
      if (a.intersects(rects[j])) {
        std::printf("%s: %d,%d %dx%d overlaps %d,%d\n", page, a.x, a.y, a.w, a.h, rects[j].x, rects[j].y);
        ok = false;
      }
  }
  assert(ok);
}

static bool inside(const Rect& outer, const Rect& r) {
  return r.x >= outer.x && r.y >= outer.y && r.x + r.w <= outer.x + outer.w && r.y + r.h <= outer.y + outer.h;
}

int main() {
  using namespace orcsdr::shortwave::layout;
  const Scope wide = scope(false), narrow = scope(true);
  check("live", {kFrequencyMinus, kFrequencyEntry, kFrequencyPlus, kStep, kFilterDown, kFilterValue, kFilterUp, kMode,
                 kClean, kBoost, kNoiseReduction, kNotch, kSquelch, kTuner, wide.plot, wide.waterfall, kZoomIn, kZoomOut},
        {kStatus, wide.scale, kSpan});
  check("live.drawer", {kFrequencyMinus, kFrequencyEntry, kFrequencyPlus, kDrawer, narrow.plot, kZoomIn, kZoomOut},
        {narrow.scale, narrow.waterfall, kSpan});
  check("drawer", {kTunerAgc, kRtlAgc, kDrawerClose}, {kRoute, kGainLabel, kDrawerLevel, kGainValue, kGainArea});
  check("drawer.touch", {kTunerAgc, kRtlAgc, kDrawerClose, kGainTouch}, {});
  for (const Rect& r : {kRoute, kDrawerButtons, kGainLabel, kDrawerLevel, kGainValue, kGainArea, kGainTouch})
    assert(inside(kDrawer, r));
  assert(inside(kGainArea, kGainTrack) && inside(kGainTouch, kGainTrack));
  assert(drawer_line_y(4) + 7 <= kGainArea.y + kGainArea.h);
  assert(drawer_line_y(2) - 7 >= kGainTrack.y + kGainTrack.h + 3);   // clear of the knob
  // The drawer hides exactly the two control rows and the status line.
  for (const Rect& r : {kStep, kMode, kClean, kTuner, kStatus}) assert(inside(kDrawer, r));

  std::vector<Rect> rows;
  for (int i = 0; i < kOnAirRows; ++i) {
    rows.push_back(on_air_row(i));
    assert(inside(kOnAirList, on_air_row(i)));
  }
  check("on air", rows, {kSubtitle, kStorage});
  check("on air empty", {}, {kSubtitle, kStorage, kOnAirEmpty});
  assert(inside(kOnAirList, kOnAirEmpty));

  std::vector<Rect> hunt{kBandDown, kBand, kBandUp, kStart, kCancel};
  check("hunt empty", hunt, {kSubtitle, kProgress, kHuntEmpty});
  assert(inside(kHuntList, kHuntEmpty));
  for (int i = 0; i < kHuntResults; ++i) {
    hunt.push_back(result_rect(i));
    assert(inside(kHuntList, result_rect(i)));
  }
  check("hunt", hunt, {kSubtitle, kProgress});

  std::vector<Rect> memory{kPageDown, kPageUp, kSaveCurrent}, log{kPageDown, kPageUp, kLogCurrent, kExport};
  check("memory empty", memory, {kSubtitle, kStorage, kPageText, kListEmpty});
  check("logbook empty", log, {kSubtitle, kStorage, kPageText, kListEmpty});
  assert(inside(kList, kListEmpty));
  for (int i = 0; i < kRowsPerPage; ++i) {
    for (const Rect& r : {memory_text(i), row_favorite(i), row_edit(i), row_delete(i)}) memory.push_back(r);
    for (const Rect& r : {log_text(i), row_edit(i), row_delete(i)}) log.push_back(r);
    for (const Rect& r : {memory_text(i), log_text(i), row_favorite(i), row_edit(i), row_delete(i)})
      assert(inside(list_row(i), r));
    assert(inside(kList, list_row(i)));
  }
  check("memory", memory, {kSubtitle, kStorage, kPageText});
  check("logbook", log, {kSubtitle, kStorage, kPageText});

  assert(page_count(0) == 1 && page_count(5) == 1 && page_count(6) == 2 && page_count(128) == 26);
  assert(gain_step_at(0, 29) == 0 && gain_step_at(479, 29) == 28 && gain_step_at(240, 3) == 1);
  assert(gain_step_at(240, 0) == 0 && gain_step_at(479, 1) == 0);
  assert(filter_half_px(6000, 480000) == 3 && filter_half_px(9000, 480000) == 4);
  assert(filter_half_px(30000, 0) == W / 2 - 2);
  assert(dragged_bandwidth(9000, 0, 480000) == 9000 && dragged_bandwidth(9000, 1, 480000) == 11000);
  assert(dragged_bandwidth(9000, -400, 480000) == 3000 && dragged_bandwidth(9000, 400, 480000) == 30000);
  assert(dragged_bandwidth(6000, 4, 120000) == 8000);
  std::puts("shortwave_compact_layout_tests OK");
}

// Host test for the CoreP4X 480x480 RF Lab geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/rf_lab_compact_layout_tests.cpp
#include "rf_lab_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using orcsdr::cui::Rect;

// Every rect sits inside top..bottom and none overlap; touch targets are at least 44 px both ways.
static void check(const char* page, std::vector<Rect> targets, const std::vector<Rect>& regions, int top, int bottom) {
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (size_t i = 0; i < targets.size(); ++i) {
    const Rect& a = targets[i];
    if (a.w <= 0 || a.h <= 0 || a.x < 0 || a.x + a.w > 480 || a.y < top || a.y + a.h > bottom) {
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

static bool holds(const Rect& outer, const Rect& r) {
  return r.x >= outer.x && r.y >= outer.y && r.x + r.w <= outer.x + outer.w && r.y + r.h <= outer.y + outer.h;
}

int main() {
  using namespace orcsdr::rf_lab::layout;
  constexpr int kTop = orcsdr::cui::kContentY, kBottom = orcsdr::cui::kContentBottom;
  check("header", {kBack}, {kTitle, kSubtitle, kChip}, 0, orcsdr::cui::kHeaderH);

  for (int i = 0; i < kTabCount; ++i) {
    const Rect r = orcsdr::cui::tab(i, kTabCount);
    assert(r.inside_screen() && r.w >= orcsdr::cui::kMinTarget);
    assert(orcsdr::cui::tab_at(r.cx(), r.cy(), kTabCount) == i);
  }

  std::vector<Rect> live{kPlot, kWaterfall};
  for (int i = 0; i < kMetricCount; ++i) live.push_back(metric_rect(i));
  check("live", {}, live, kTop, kBottom);

  const auto rows = [&](const char* page, int count, Rect (*row)(int), std::vector<Rect> regions) {
    std::vector<Rect> targets;
    for (int i = 0; i < count; ++i) {
      const Rect r = row(i);
      for (int b = 0; b < 2; ++b) {
        targets.push_back(row_button(r, b));
        assert(holds(button_area(r), row_button(r, b)));
      }
      assert(holds(r, button_area(r)));
      for (int text = 0; text < 3; ++text) {
        assert(holds(r, row_text(r, text)));
        regions.push_back(row_text(r, text));
      }
    }
    regions.push_back(kMessage);
    check(page, targets, regions, kTop, kBottom);
  };
  rows("controls", kControlRows, [](int i) { return control_row(i); }, {kControlsNote});
  rows("receiver", kReceiverRows, [](int i) { return receiver_row(i); }, {kInfo});
  std::vector<Rect> info;
  for (int i = 0; i < kInfoLines; ++i) {
    info.push_back(info_line(i));
    assert(holds(kInfo, info_line(i)));
  }
  check("receiver.info", {}, info, kTop, kBottom);

  std::vector<Rect> buttons;
  for (int i = 0; i < 4; ++i) buttons.push_back(measure_button(i));
  check("measure", buttons, {kMeasureTitle, kMeasureHint, kRunState, kRunNote, reference_line(0), reference_line(1),
                             reference_line(2), kRecipes, kMessage}, kTop, kBottom);

  std::vector<Rect> records{kRecordsTitle, kStorage, kRecordsPath, kRecordsHint, kMessage};
  for (int i = 0; i < kRecordRows; ++i) records.push_back(record_row(i));
  check("records", {}, records, kTop, kBottom);
  std::puts("rf_lab_compact_layout_tests OK");
}

// Host test for the CoreP4X 480x480 ACARS geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/acars_compact_layout_tests.cpp
#include "acars_compact_layout.hpp"
#include "acars_dashboard_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using orcsdr::cui::Rect;
namespace tab5 = orcsdr::acars_ui::layout;

// Everything shown together stays between the header and the tab bar without overlap; touch targets are at least 44 px.
static void check(const char* page, std::vector<Rect> targets, std::vector<Rect> regions) {
  using namespace orcsdr::acars_compact_layout;
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (const Rect& r : targets) assert(r.y >= kPageY);
  targets.push_back(kContextState);
  targets.push_back(kContextTune);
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

static bool inside(const Rect& a, const Rect& b) {
  return a.x >= b.x && a.y >= b.y && a.x + a.w <= b.x + b.w && a.y + a.h <= b.y + b.h;
}

int main() {
  using namespace orcsdr::acars_compact_layout;
  const std::vector<Rect> buttons{foot(0), foot(1), foot(2)};
  auto with_buttons = [&](std::vector<Rect> more) {
    more.insert(more.end(), buttons.begin(), buttons.end());
    return more;
  };
  std::vector<Rect> rows, recent{kBack}, channels{kRegion, kChannelToggle, kStepDown, kStepUp, kCustomClear}, tiles, filters, setup;
  for (int i = 0; i < static_cast<int>(kRows); ++i) {
    rows.push_back(row(i));
    recent.push_back(recent_row(i));
    assert(inside(row(i), kList) && inside(recent_row(i), kRecentList));
    filters.push_back(filter(i));
  }
  for (int i = 0; i < tab5::kChRows; ++i) channels.push_back(channel(i));
  for (int i = 0; i < tab5::kActTiles; ++i) tiles.push_back(tile(i));
  for (int i = 0; i < tab5::kSetupItems; ++i) setup.push_back(setup_item(i));
  assert(tab5::kArFilterCount + 1 == static_cast<int>(filters.size()));      // five filters and CLEAR

  check("list", with_buttons(rows), {kHead});                                // LIVE, AIRCRAFT, ARCHIVE
  check("live.status", buttons, {kLiveStatus, kLiveNotice});
  check("aircraft.recent", recent, {kRecentTitle, kRecentNote});
  check("channels", channels, {kCustomValue});
  check("channels.status", {kRegion, kChannelToggle}, {kChannelStatus, kChannelNotes});
  check("activity.counters", {activity_page(0), activity_page(1)}, tiles);
  check("activity.summary", {activity_page(0), activity_page(1)}, {kSummary, kSignal});
  check("archive.filters", with_buttons(filters), {kHead, kFilterResult});
  check("setup", setup, {});
  const std::vector<Rect> detail{detail_button(0), detail_button(1), detail_button(2),
                                 detail_page(0),   detail_page(1),   detail_page(2)};
  check("detail", detail, {kDetailTitle, kDetailBody});
  std::vector<Rect> raw = detail;
  raw.push_back(kRawUp);
  raw.push_back(kRawDown);
  check("detail.raw", raw, {kDetailTitle, kRawTitle, kRawText});
  for (const Rect& r : {kRawTitle, kRawUp, kRawDown, kRawText}) assert(inside(r, kDetailBody));
  // The controller wraps and scrolls the raw text for the Tab5's columns and lines: both must fit here.
  assert(kRawText.w >= tab5::kDetailCols * kRawColumnW && kRawText.h >= tab5::kDetailLines * kRawLineH);
  std::puts("acars_compact_layout_tests OK");
}

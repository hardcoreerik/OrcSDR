// Host test for the CoreP4X 480x480 pager dashboard geometry (pure header, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/pocsag_compact_layout_tests.cpp
#include "pocsag_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using namespace orcsdr::pocsag::layout;

// Every rect sits between the header and the tab bar and none overlap; touch targets are at least 44 px both ways.
static void check(const char* page, std::vector<Rect> targets, const std::vector<Rect>& regions = {}, bool strip = true) {
  if (strip) targets.insert(targets.end(), {kModePill, kFreqBox, kStripScan, kInfoBtn});
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (size_t i = 0; i < targets.size(); ++i) {
    const Rect& a = targets[i];
    if (a.x < 12 || a.x + a.w > 468 || a.y < orcsdr::cui::kHeaderH || a.y + a.h > orcsdr::cui::kContentBottom) {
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

template <class Fn> static std::vector<Rect> rects(int count, Fn fn, std::vector<Rect> more = {}) {
  for (int i = 0; i < count; ++i) more.push_back(fn(i));
  return more;
}
static bool within(const Rect& outer, const Rect& r) {
  return r.x >= outer.x && r.y >= outer.y && r.x + r.w <= outer.x + outer.w && r.y + r.h <= outer.y + outer.h;
}

int main() {
  const std::vector<Rect> segments = rects(4, segment);
  check("live.pages", segments, {kHero, kFeed});
  check("live.receiver", segments, {kStatus, kFec});
  check("live.watch", rects(8, watch_chip, rects(4, segment, {kWatchEdit})), {kWatchTitle});
  check("live.scan", rects(3, scan_mode, rects(2, scan_more, segments)), {kScanTitle, kScanNote});
  check("pages.list", rects(4, pages_tool, rects(kPagesRowsPerPage, list_row, {kNavPrev, kNavCenter, kNavNext})));
  check("pages.filter", rects(kPagesFilterCount, filter_button, {kBack}), {kSubTitle});
  check("reader", rects(5, read_tab, {kBack, kReadBody, kProfPrev, kProfile, kProfNext, kProfReset}), {kReadMeta});
  check("channels.list", rects(kChanRowsPerPage, star_box, rects(kChanRowsPerPage, chan_text,
        {kChanScan, kChanBurst, kChanOptions, kNavPrev, kNavNext})), {kNavCenter});
  check("channels.options", rects(3, option_top, rects(kScopeCount, scope_button, rects(4, chan_filter, rects(2, option_more)))),
        {kScopeLabel, kShowLabel, kOptionStatus});
  check("channels.detail", rects(6, chan_action), {kChanFacts, kChanNotes, kChanSaves});
  check("capcodes.list", rects(kCapRowsPerPage, cap_row, {kCapPrev, kCapFreq, kCapNext}), {kCapLabel});
  check("capcodes.detail", rects(3, cap_action, {kBack, kCapMute, kCapView}), {kSubTitle, kCapFacts, kCapLatest});
  check("signal.symbols", rects(4, segment, {kCodewords}), {kTrace, kLattice});
  check("signal.status", segments, {kDecoder, kHealth});
  check("signal.pages", rects(kSgRows, sig_row, segments));
  check("signal.setup", rects(4, sig_baud, rects(4, sig_polarity, segments)));
  check("activity", rects(4, kpi), {kTypes, kTop});
  check("guide", rects(3, guide_button), {kGuideText});
  check("keypad.home_vfo", {kHomeVfo}, {}, false);
  // The moving marks stay inside their cards.
  assert(within(kTrace, {kTraceX - 3, kTraceY - 1, kTraceW + 6, kTraceH + 2}));
  assert(within(kTrace, {kTagX, kTagY, kTagW, 24}) && kTagY + 24 < kTraceY);
  assert(within(kLattice, {kLatX, kLatY, kLatSide, kLatSide}));
  assert(within(kCodewords, {kStripX, kStripY, 64 * kStripBarW, kStripH}));
  for (int i = 0; i < kFeedRows; ++i) assert(within(kFeed, feed_row(i)));
  assert(kPage.w * kPage.h <= static_cast<int>(kLargestCardPixels));
  std::puts("pocsag compact layout OK");
}

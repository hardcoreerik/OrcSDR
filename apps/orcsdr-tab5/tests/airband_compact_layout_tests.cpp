// Host test for the CoreP4X 480x480 Airband geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/airband_compact_layout_tests.cpp
#include "airband_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using orcsdr::cui::Rect;

static bool inside(const Rect& a, const Rect& b) {
  return a.x >= b.x && a.y >= b.y && a.x + a.w <= b.x + b.w && a.y + a.h <= b.y + b.h;
}

// Everything sits between the header and the tab bar and nothing overlaps; touch targets are at least 44 px.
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

int main() {
  using namespace orcsdr::airband::layout;
  {
    std::vector<Rect> targets;
    for (int i = 0; i < 9; ++i) targets.push_back(control(i % 3, i / 3));
    for (int i = 0; i < 5; ++i) targets.push_back(gain_cell(i));
    check("listen", targets, {kNowCard, kStatus, kGainNote});
    const std::vector<Rect> now{kNowFrequency, kNowState, kNowMode, kNowLabel, kMeter, kMeterText};
    check("listen.now", {}, now);
    for (const Rect& r : now) assert(inside(r, kNowCard));
    assert(!kSettingsLine.intersects(kBandLine) && inside(kSettingsLine, kStatus) && inside(kBandLine, kStatus));
  }
  {
    std::vector<Rect> targets;
    for (int i = 0; i < kBankRows; ++i) targets.push_back(bank_row(i));
    check("scan", targets, {kPageTitle, kPageSubtitle, kScanCard, kBankTitle});
    check("scan.card", {kScanButton}, {kScanState, kScanTarget, kScanSettings});
    for (const Rect& r : {kScanButton, kScanState, kScanTarget, kScanSettings}) assert(inside(r, kScanCard));
  }
  {
    std::vector<Rect> targets{kListAction0, kListAction1, kPagePrevious, kPageNext};
    for (int i = 0; i < kListRows; ++i) {
      targets.push_back(list_row(i));
      assert(inside(list_row(i), kListArea));
    }
    check("lists", targets, {kPageTitle, kPageSubtitle, kPageText});
    check("lists.empty", {kListAction0, kListAction1, kPagePrevious, kPageNext}, {kListArea, kPageText});
  }
  {
    std::vector<Rect> steppers, cycles, regions, rows;
    for (int i = 0; i < kSetupRows; ++i) {
      steppers.push_back(setup_minus(i));
      steppers.push_back(setup_value_rect(i));
      steppers.push_back(setup_plus(i));
      cycles.push_back(setup_cycle(i));
      regions.push_back(setup_text(i));
      rows.push_back(setup_row(i));
      for (const Rect& r : {setup_minus(i), setup_value_rect(i), setup_plus(i), setup_cycle(i), setup_text(i)})
        assert(inside(r, setup_row(i)));
    }
    check("setup.steppers", steppers, regions);
    check("setup.cycles", cycles, regions);
    check("setup.rows", rows, {});
  }
  {
    const Rect plot{kScopeX, kScopeSpecY, kScopeW, kScopeSpecH}, waterfall{kScopeX, kScopeWfY, kScopeW, kScopeWfH};
    std::vector<Rect> targets{plot, waterfall, kScopePaletteChip, kScopeSpeedChip};
    std::vector<Rect> regions{kScopeTitle, kScopeStatus, {kScopeX, kScopeAxisY, kScopeW, kScopeAxisH}};
    for (int i = 0; i < 5; ++i) {
      targets.push_back(scope_minus(i));
      targets.push_back(scope_plus(i));
      regions.push_back(scope_value(i));
    }
    for (int i = 0; i < 3; ++i) targets.push_back(scope_button(i));
    check("scope", targets, regions);
  }
  std::puts("airband_compact_layout_tests OK");
}

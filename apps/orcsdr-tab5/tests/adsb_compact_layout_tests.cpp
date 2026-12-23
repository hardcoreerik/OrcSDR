// Host test for the CoreP4X 480x480 ADS-B geometry and the map trails (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/adsb_compact_layout_tests.cpp
#include "adsb_compact_layout.hpp"
#include "adsb_trails.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using namespace orcsdr::adsb::layout;

static void inside(const char* page, const Rect& r, const Rect& outer) {
  if (r.x >= outer.x && r.y >= outer.y && r.x + r.w <= outer.x + outer.w && r.y + r.h <= outer.y + outer.h) return;
  std::printf("%s: %d,%d %dx%d is outside %d,%d %dx%d\n", page, r.x, r.y, r.w, r.h, outer.x, outer.y, outer.w, outer.h);
  assert(false);
}

// Everything is inside `area`, nothing overlaps, and touch targets are at least 44 px both ways.
static void check(const char* page, std::vector<Rect> targets, const std::vector<Rect>& regions, const Rect& area) {
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (size_t i = 0; i < targets.size(); ++i) {
    inside(page, targets[i], area);
    for (size_t j = i + 1; j < targets.size(); ++j)
      if (targets[i].intersects(targets[j])) {
        std::printf("%s: %d,%d overlaps %d,%d\n", page, targets[i].x, targets[i].y, targets[j].x, targets[j].y);
        assert(false);
      }
  }
}

int main() {
  using namespace orcsdr::cui;
  const Rect content{0, kHeaderH, 480, kTabsY - kHeaderH}, below_header{0, kHeaderH, 480, 480 - kHeaderH};

  std::vector<Rect> regions{kStatus, kSelectedLine, kLocation, kMap, kSignal, kPositions, kAltitudes};
  for (int i = 0; i < 5; ++i) regions.push_back(radar_stat(i));
  check("radar", {kLabels}, regions, content);
  check("radar.map", {kZoomIn, kZoomOut, kSetLocation}, {}, kMap);

  std::vector<Rect> targets{kListLock};
  for (int i = 0; i < 6; ++i) targets.push_back(list_row(i));
  check("list", targets, {kListHead, kSummary}, content);

  regions = {kCallsign, kOwner, kType, kTargetSignal};
  for (int i = 0; i < 3; ++i) regions.push_back(identity(i));
  for (int i = 0; i < 9; ++i) regions.push_back(metric(i));
  check("target", {kTargetLock, kTargetAtc, kShowOnMap}, regions, content);

  regions.clear();
  for (int i = 0; i < 3; ++i) regions.push_back(chart(i));
  for (int i = 0; i < 5; ++i) regions.push_back(stat(i));
  for (int i = 0; i < 4; ++i) regions.push_back(data_card(i));
  check("stats", {}, regions, content);

  regions.clear();
  for (int i = 0; i < 4; ++i) regions.push_back(setup_card(i));
  check("settings", {kLatitude, kLongitude, kRange, kGain.mode, kGain.touch(), kExit}, regions, content);
  assert(!kGainText.intersects(kGain.mode) && kGainText.y + kGainText.h < kGain.slider.y - 3);
  for (int i = 0; i < 4; ++i) check("settings.card", {setup_button(i)}, {}, setup_card(i));

  targets = {kEditCancel, kEditSave};
  for (int i = 0; i < kKeyCount; ++i) targets.push_back(key(i));
  check("edit", targets, {kEditTitle, kEditValue}, below_header);

  using orcsdr::adsb::Trails;
  static Trails trails;
  assert(trails.find(1) == nullptr);
  trails.record(1, 0, 0);
  trails.record(1, 100, 100);                      // too close: not a new point
  assert(trails.find(1)->count == 1);
  for (int i = 1; i <= 60; ++i) trails.record(1, i * Trails::kMinStepE7, 0);
  assert(trails.find(1)->count == Trails::kPoints);
  assert(trails.find(1)->at(Trails::kPoints - 1).latitude_e7 == 60 * Trails::kMinStepE7);
  assert(trails.find(1)->at(0).latitude_e7 == 13 * Trails::kMinStepE7);
  for (uint32_t id = 2; id <= 7; ++id) trails.record(id, 0, 0);
  assert(trails.find(6) != nullptr && trails.find(7) == nullptr);   // full: the seventh has no trail
  const uint32_t kept[] = {2, 7};
  trails.keep_only(kept, 2);
  assert(trails.find(1) == nullptr && trails.find(2) != nullptr);
  trails.record(7, 5, 5);
  assert(trails.find(7)->count == 1 && trails.find(7)->at(0).latitude_e7 == 5);
  trails.clear();
  assert(trails.find(7) == nullptr);
  std::puts("ADSB_COMPACT_LAYOUT_PASS");
}

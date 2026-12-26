// Host test for the CoreP4X 480x480 MAPS screen geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/map_screen_compact_layout_tests.cpp
#include "map_screen_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using namespace orcsdr::map_screen::layout;

// Everything shown together stays on the panel and apart; touch targets are at least 44 px both ways.
static void check(const char* page, std::vector<Rect> targets, const std::vector<Rect>& regions) {
  targets.push_back(kCancel);
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.push_back(kTitle);
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (size_t i = 0; i < targets.size(); ++i) {
    const Rect& a = targets[i];
    if (!a.inside_screen()) {
      std::printf("%s: %d,%d %dx%d is off the panel\n", page, a.x, a.y, a.w, a.h);
      assert(false);
    }
    for (size_t j = i + 1; j < targets.size(); ++j)
      if (a.intersects(targets[j])) {
        std::printf("%s: %d,%d %dx%d overlaps %d,%d\n", page, a.x, a.y, a.w, a.h, targets[j].x, targets[j].y);
        assert(false);
      }
  }
}

static bool within(const Rect& in, const Rect& out) {
  return in.x >= out.x && in.y >= out.y && in.x + in.w <= out.x + out.w && in.y + in.h <= out.y + out.h;
}

int main() {
  for (bool setup : {false, true}) {
    std::vector<Rect> list{kListUp, kListDown};
    for (int i = 0; i < list_rows(setup); ++i) {
      list.push_back(list_row(i));
      assert(within(list_row(i), list_area(setup)));
    }
    for (int i = 0; i < 4; ++i) list.push_back(list_action(i, setup));
    if (setup) list.insert(list.end(), {kBack, kContinue});
    check(setup ? "setup maps" : "maps", list, {kListHead, list_message(setup)});
    assert(within(progress_text(setup), list_message(setup)) && within(progress_bar(setup), list_message(setup)));
    assert(!progress_text(setup).intersects(progress_bar(setup)));

    std::vector<Rect> picker{kLatitude, kLongitude, kMap, use_location(setup)};
    if (setup) picker.insert(picker.end(), {kPickerBack, kSkip});
    check(setup ? "setup picker" : "picker", picker, {kHint});
  }
  const std::vector<Rect> overlays{kPanUp, kPanLeft, kPanRight, kPanDown, kLabels, kZoomIn, kZoomOut};
  check("map overlays", overlays, {kUpdating, kMapText});
  for (const Rect& r : overlays) assert(within(r, kMap));
  assert(within(kUpdating, kMap) && within(kMapText, kMap));
  for (const Rect& r : overlays) assert(!r.contains(kMap.cx(), kMap.cy()));   // the crosshair stays clear

  std::vector<Rect> edit{kEditCancel, kEditSave};
  for (int i = 0; i < 12; ++i) edit.push_back(edit_key(i));
  check("edit", edit, {kEditTitle, kEditValue, kEditError});

  check("welcome", {kQuickStart, kContinue}, {kSetupMessage});
  std::vector<Rect> methods{kBack, kContinue, setup_area_method(0), setup_area_method(1)};
  for (int i = 0; i < 4; ++i) methods.push_back(setup_method(i));
  check("methods", methods, {kSetupTitle, kSetupHint, kMethodStatus, kSetupError, kSetupMessage});
  std::vector<Rect> area{kBack, kContinue, kAreaPrev, kAreaNext, kWholeState};
  for (int i = 0; i < 8; ++i) area.push_back(setup_area(i));
  check("state/county", area, {kSetupTitle, kAreaPage, kSetupError, kSetupMessage});
  std::vector<Rect> network{kBack, kContinue};
  for (int i = 0; i < 3; ++i) {
    network.push_back(setup_network(i));
    network.push_back(setup_network_button(i));
  }
  check("network", network, {kSetupTitle, kSetupHint, kNetworkStatus, kSetupError, kSetupMessage});
  check("coordinates", {kBack, kContinue, kEnterCoordinates, kConfirm},
        {kSetupTitle, kSetupHint, kReview, kSetupError, kSetupMessage});
  check("lookup", {kBack, kContinue, kConfirm},
        {kSetupTitle, kSetupHint, kLookupMessage, kLookupLabel, kLookupPoint, kLookupNext, kSetupError, kSetupMessage});
  for (const Rect& r : {kSetupTitle, kSetupError, kConfirm, kNetworkStatus, kWholeState}) assert(within(r, kSetupContent));
  std::puts("map_screen_compact_layout_tests OK");
}

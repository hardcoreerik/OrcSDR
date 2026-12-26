// Host test for the CoreP4X 480x480 Settings geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/settings_compact_layout_tests.cpp
#include "settings_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using namespace orcsdr::settings::layout;

// Everything shown together is inside the panel, below the header, and overlaps nothing; targets are at least 44 px.
static void check(const char* page, std::vector<Rect> targets, const std::vector<Rect>& regions, bool pager = true) {
  if (pager) targets.insert(targets.end(), {kBack, kPrev, kNext, kClose});
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions.begin(), regions.end());
  targets.insert(targets.end(), {kHeading, kStatus});
  if (pager) targets.push_back(kPageText);
  for (size_t i = 0; i < targets.size(); ++i) {
    const Rect& a = targets[i];
    const bool in_bar = a.y >= kBarY;
    if (a.x < 0 || a.x + a.w > 480 || a.y < orcsdr::cui::kHeaderH || a.y + a.h > (in_bar ? 480 : Bottom)) {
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

template <typename F>
static void add(std::vector<Rect>& out, F rect, int count) {
  for (int i = 0; i < count; ++i) out.push_back(rect(i));
}
static void add_controls(std::vector<Rect>& out, const Rect& row, int width, int count) {
  for (int i = 0; i < count; ++i) out.push_back(control(row, width, i, count));
}

int main() {
  std::vector<Rect> t, r;
  add(t, section, 10);
  t.push_back(kClose);
  check("list", t, {}, false);

  t.clear();
  for (int i = 0; i < 3; ++i) t.push_back(cell(kNetButtons, i, 3));
  add_controls(t, kNetBoot, kRtlControls, 1);
  add_controls(t, kNetAntenna, kRtlControls, 1);
  check("connectivity", t, {kNetStatus, kNetMessage, setting_text(kNetBoot, kRtlControls),
                            setting_text(kNetAntenna, kRtlControls), kNetHint});
  t = {kFoundScan};
  add(t, found, 6);
  check("connectivity.available", t, {kFoundTitle});
  t.clear();
  r = {kSavedTitle};
  add(r, saved, 4);
  for (int i = 0; i < 4; ++i) add(t, [i](int n) { return saved_button(i, n); }, 4);
  check("connectivity.saved", t, r);
  r.clear();
  add(r, notice, 6);
  check("connectivity.c6", {}, r);

  r = {kFwNoteA, kFwNoteB, kFwNoteC};
  add(r, pair, 4);
  check("firmware", {kFwButton}, r);

  t = {kLatitude, kLongitude, kLocMap, kLocApply};
  add(t, loc_method, 3);
  check("location", t, {kLocName, kLocArea, kLocMessage});
  check("location.data", {}, {kPackLabel, kPackName, kLocDb, kCreditMaps, kCreditRf});

  check("maps", {kCatalogCheck, kLocalMaps}, {kCatalog, kPackCount, kCatalogMessage, kCatalogNote});
  t.clear();
  r.clear();
  add(r, pack, 5);
  for (int i = 0; i < 5; ++i) add(t, [i](int n) { return pack_button(i, n); }, 2);
  check("maps.packs", t, r);

  t.clear();
  r.clear();
  for (int i = 0; i < 5; ++i) {
    add_controls(t, display(i), kDisplayControls, i % 2 ? 1 : 2);
    r.push_back(setting_text(display(i), kDisplayControls));
  }
  check("display", t, r);

  r = {kRadioNote, kRemoteStatus};
  add(r, radio, 6);
  check("radio", {cell(kRadioToggles, 0, 2), cell(kRadioToggles, 1, 2), kOpenRtl}, r);
  r = {kUsbState, kUsbNote};
  add(r, radio, 5);
  check("radio.safe_mode", {kUsbRetry}, r);

  t.clear();
  r.clear();
  for (int i = 0; i < 7; ++i) {
    const int width = i == 3 ? kPpmControls : kRtlControls;
    add_controls(t, rtl(i), width, i == 3 ? 4 : 1);
    r.push_back(setting_text(rtl(i), width));
  }
  check("rtl_tcp", t, r);
  r.clear();
  add(r, pair, 6);
  check("rtl_tcp.live / storage", {}, r);

  t.clear();
  add_controls(t, rtl(0), kRtlControls, 1);
  check("companion", t, {setting_text(rtl(0), kRtlControls), rtl(1), rtl(2), kWebNote, kBluetooth});
  check("companion.dial", {cell(kDialButtons, 0, 2), cell(kDialButtons, 1, 2), kDialBoot},
        {kDialName, kDialState, kDialError, kDialNote});

  r = {kClockNote};
  add(r, line, 7);
  check("system", {kSetClock}, r);
  r = {pair(0), kForgetNote, kSystemCredit};
  add(r, system_line, 3);
  check("system.build", {kRunSetup, kForget}, r);

  t = {kEntry, bar(0, 2), bar(1, 2)};
  add(t, key, 13);
  check("coordinate", t, {kEntryNote}, false);

  t = {kAreaAll};
  add(t, area, 8);
  check("area", t, {});

  t = {kOffsetMinus, kOffsetPlus, bar(0, 3), bar(1, 3), bar(2, 3)};
  add(t, clock_plus, 5);
  add(t, clock_minus, 5);
  r = {kOffsetName, kOffsetValue, kClockUtc, kClockHint};
  add(r, clock_name, 5);
  add(r, clock_value, 5);
  check("clock", t, r, false);
  std::puts("settings_compact_layout_tests OK");
}

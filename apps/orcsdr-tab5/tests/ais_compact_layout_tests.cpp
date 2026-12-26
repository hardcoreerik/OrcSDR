// Host test for the 480x480 AIS dashboard geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/ais_compact_layout_tests.cpp
#include "ais_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using orcsdr::cui::Rect;

// Everything sits between the header and `bottom`, nothing shown together overlaps, touch targets are at least 44 px.
static void check(const char* page, std::vector<Rect> targets, const std::vector<Rect>& regions,
                  int bottom = orcsdr::cui::kTabsY) {
  const size_t touch = targets.size();
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (size_t i = 0; i < targets.size(); ++i) {
    const Rect& a = targets[i];
    const bool small = i < touch && (a.w < orcsdr::cui::kMinTarget || a.h < orcsdr::cui::kMinTarget);
    if (small || a.x < 0 || a.x + a.w > 480 || a.y < orcsdr::cui::kHeaderH || a.y + a.h > bottom) {
      std::printf("%s: %d,%d %dx%d is too small or outside\n", page, a.x, a.y, a.w, a.h);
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
  using namespace orcsdr::ais_ui_compact::layout;
  for (int i = 0; i < kTabCount; ++i) {
    const Rect t = orcsdr::cui::tab(i, kTabCount);
    assert(t.inside_screen() && t.w >= orcsdr::cui::kMinTarget);
    assert(orcsdr::cui::tab_at(t.cx(), t.cy(), kTabCount) == i);
  }

  const auto map_targets = [](const MapLayout& l) {
    return std::vector<Rect>{l.nearer, l.wider, l.expand, l.map, l.card};
  };
  check("map", map_targets(kMapPage), {kContext, kMapPage.range, kMapPage.counts, kMapCrc});
  check("map full", map_targets(kMapFull), {kMapFull.range, kMapFull.counts}, 480);

  std::vector<Rect> list{kUp, kDown, kListButton};
  for (int i = 0; i < kRows; ++i) {
    list.push_back(row(i));
    assert(row_at(row(i).cx(), row(i).cy()) == i);
    assert(kList.contains(row(i).x, row(i).y + row(i).h - 1));
    assert(row(i).contains(row_age(i).x, row_age(i).y) &&
           row(i).contains(row_age(i).x + row_age(i).w - 1, row_age(i).y + row_age(i).h - 1));
  }
  check("list", list, {kContext, kPosition});
  assert(row_at(240, 71) == -1 && row_at(240, kUp.y) == -1);

  std::vector<Rect> rows{kContext, kDetailTitle};
  for (int i = 0; i < kDetailRows; ++i) rows.push_back(detail_row(i));
  check("detail", {kBack, kDetailButton}, rows);
  check("message", {kBack}, {kContext, kDetailTitle, detail_row(0), detail_row(1), kSummary, kRawTitle, kRaw, kRawNote});
  assert(kRaw.h / kRawLineH * kRawColumns >= 263);   // the whole bounded packet (Message::raw_hex) fits

  std::vector<Rect> signal{kContext, kSignalNote};
  for (int i = 0; i < 2; ++i) signal.insert(signal.end(), {plot_title(i), plot(i)});
  for (int i = 0; i < kSignalRows; ++i) signal.push_back(signal_row(i));
  check("signal", {}, signal);

  std::vector<Rect> setup, notes{kContext};
  for (int i = 0; i < kSetupCells; ++i) setup.push_back(setup_cell(i));
  for (int i = 0; i < kSetupNotes; ++i) notes.push_back(setup_note(i));
  check("setup", setup, notes);
  std::puts("ais_compact_layout_tests OK");
}

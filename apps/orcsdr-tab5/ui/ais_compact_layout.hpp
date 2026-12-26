#pragma once
// Pure 480x480 geometry of the AIS dashboard (host-tested). No M5GFX or ESP-IDF headers.
#include "compact_ui_layout.hpp"

namespace orcsdr::ais_ui_compact::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

constexpr int kTabCount = 7;              // the seven pages of the 1280x720 screen
constexpr Rect kContext{X, 50, W, 18};    // page name and note, or the replayed-data warning

// LIVE MAP, inside the page and as a full-screen map (which also covers the tab bar).
struct MapLayout {
  Rect nearer, range, wider, expand, counts, map, card;
};
constexpr MapLayout kMapPage{{12, 72, 48, 44},   {64, 72, 76, 44},    {144, 72, 48, 44},  {200, 72, 100, 44},
                             {308, 72, 160, 44}, {12, 120, 456, 216}, {12, 360, 456, 54}};
constexpr MapLayout kMapFull{{12, 52, 48, 44},   {64, 52, 76, 44},   {144, 52, 48, 44},  {200, 52, 100, 44},
                             {308, 52, 160, 44}, {0, 100, 480, 324}, {12, 426, 456, 52}};
constexpr Rect kMapCrc{X, 338, W, 20};

// TARGETS, MESSAGES, PROTOCOL and EVENTS lists: two-line rows, then one row of buttons.
constexpr int kRows = 6;
constexpr Rect row(int i) { return {X, 72 + i * 48, W, 48}; }
constexpr Rect row_age(int i) { return {X + W - 80, row(i).y + 3, 76, 22}; }
constexpr Rect kList{X, 72, W, kRows * 48};
constexpr Rect kUp{X, 366, 84, 48}, kDown{X + 90, 366, 84, 48}, kPosition{X + 180, 366, 110, 48};
constexpr Rect kListButton{X + 296, 366, 160, 48};
constexpr int row_at(int x, int y) {
  for (int i = 0; i < kRows; ++i)
    if (row(i).contains(x, y)) return i;
  return -1;
}

// Detail pages opened from a row.
constexpr Rect kDetailTitle{X, 72, W, 30};
constexpr int kDetailRows = 10, kDetailValueX = X + 136;
constexpr Rect detail_row(int i) { return {X, 104 + i * 25, W, 25}; }
constexpr Rect kSummary{X, 154, W, 50}, kRawTitle{X, 206, W, 18}, kRaw{X, 226, W, 114}, kRawNote{X, 342, W, 18};
constexpr int kRawLineH = 19, kRawColumns = 48;
constexpr Rect kBack{X, 366, 150, 48}, kDetailButton{X + 158, 366, W - 158, 48};

// SIGNAL
constexpr Rect plot_title(int i) { return {X, 72 + i * 82, W, 16}; }
constexpr Rect plot(int i) { return {X, 90 + i * 82, W, 60}; }
constexpr int kSignalRows = 7;
constexpr Rect signal_row(int i) { return {X, 238 + i * 22, W, 22}; }
constexpr Rect kSignalNote{X, 394, W, 18};

// SETUP: receiver settings in the left column, data and storage in the right one.
constexpr int kSetupCells = 8;
constexpr Rect setup_cell(int i) { return cell({X, 72 + (i / 2) * 58, W, 54}, i % 2, 2); }
constexpr int kSetupNotes = 5;
constexpr Rect setup_note(int i) { return {X, 306 + i * 21, W, 20}; }

}  // namespace orcsdr::ais_ui_compact::layout

#pragma once
// Pure 480x480 geometry of the ADS-B dashboard's five tabs (host-tested).
#include "compact_ui_layout.hpp"

namespace orcsdr::adsb::layout {

using cui::GainLayout;
using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

// RADAR. The zoom buttons and the location button sit on the map.
constexpr Rect kStatus{X, 52, 212, 18}, kSelectedLine{X + 220, 52, W - 220, 18};
constexpr Rect kLocation{X, 71, W, 16};
constexpr Rect kMap{X, 90, W, 214};
constexpr Rect kZoomIn{X + W - 56, 98, 48, 48}, kZoomOut{X + W - 56, 154, 48, 48};
constexpr Rect kSetLocation{X + 78, 212, 300, 48};
constexpr Rect radar_stat(int i) { return cell({X, 308, W, 42}, i, 5, 4); }
constexpr Rect kLabels{X, 356, 100, 56};
constexpr Rect kSignal{X + 106, 356, 98, 56}, kPositions{X + 212, 356, 118, 56}, kAltitudes{X + 336, 356, 120, 56};

// LIST: six aircraft (all the receiver publishes) over the selected one.
constexpr Rect kListHead{X, 52, W, 18};
constexpr Rect list_row(int i) { return {X, 72 + i * 45, W, 44}; }
constexpr int kColCall = X + 32, kColAltitude = X + 174, kColSpeed = X + 280, kColRange = X + 372;
constexpr Rect kSummary{X, 344, W - 104, 70}, kListLock{X + W - 98, 354, 98, 50};

// TARGET
constexpr Rect kCallsign{X, 50, W - 104, 28}, kOwner{X, 80, W - 104, 18}, kTargetLock{X + W - 98, 52, 98, 46};
constexpr Rect identity(int i) { return cell({X, 101, W, 36}, i, 3); }
constexpr Rect kType{X, 139, W, 18};
constexpr Rect metric(int i) { return cell({X, 160 + (i / 3) * 58, W, 54}, i % 3, 3); }
constexpr Rect kTargetSignal{X, 336, W, 24};
constexpr Rect kTargetAtc{X, 364, 272, 50}, kShowOnMap{X + 280, 364, W - 280, 50};

// STATS
constexpr Rect chart(int i) { return cell({X, 52, W, 112}, i, 3); }
constexpr Rect stat(int i) {
  return i < 3 ? cell({X, 168, W, 40}, i, 3) : cell({X, 212, W, 40}, i - 3, 2);
}
constexpr Rect data_card(int i) { return cell({X, 257 + (i / 2) * 80, W, 76}, i % 2, 2); }

// SETTINGS
constexpr Rect kLatitude = cell({X, 52, W, 48}, 0, 2), kLongitude = cell({X, 52, W, 48}, 1, 2);
constexpr Rect kRange{X, 104, 112, 50};
constexpr GainLayout kGain{{X + 118, 104, 92, 50}, {X + 228, 130, W - 242, 12}};
constexpr Rect kGainText{X + 218, 104, W - 218, 14};
constexpr Rect setup_card(int i) { return cell({X, 158 + (i / 2) * 104, W, 100}, i % 2, 2); }
constexpr Rect setup_button(int i) {
  const Rect r = setup_card(i);
  return {r.x + 6, r.y + 51, r.w - 12, 44};
}
constexpr Rect kExit{X, 366, W, 48};

// Coordinate entry: covers the tabs, as every other keypad does.
constexpr Rect kEditTitle{X, 52, W, 28}, kEditValue{X, 82, W, 48};
constexpr int kKeyCount = 13;
constexpr Rect key(int i) { return cell({X, 136 + (i / 4) * 64, W, 58}, i % 4, 4); }
constexpr Rect kEditCancel = cell({X, 400, W, 68}, 0, 2), kEditSave = cell({X, 400, W, 68}, 1, 2);

}  // namespace orcsdr::adsb::layout

#pragma once
// Pure 480x480 geometry of the MAPS screen: installed maps, downloads, location picker and the setup wizard
// (host-tested). This screen owns the whole panel, as on the Tab5: its header holds CANCEL instead of Home,
// speaker and Settings.
#include "compact_ui_layout.hpp"

namespace orcsdr::map_screen::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

// Header, on every page
constexpr Rect kTitle{X, 2, 340, 44};
constexpr Rect kCancel{360, 2, 108, 44};

// INSTALLED and GET MAPS. The wizard keeps its BACK/CONTINUE row at the bottom, so its list is one row shorter.
constexpr Rect kListHead{X, 52, 336, 50};
constexpr Rect kListUp{360, 52, 51, 48}, kListDown{417, 52, 51, 48};
constexpr int list_rows(bool setup) { return setup ? 3 : 4; }
constexpr Rect list_row(int i) { return {X, 104 + i * 62, W, 58}; }
constexpr Rect list_area(bool setup) { return {X, 104, W, list_rows(setup) * 62 - 4}; }
constexpr Rect list_message(bool setup) { return {X, setup ? 292 : 354, W, setup ? 70 : 68}; }
constexpr Rect list_action(int i, bool setup) { return cell({X, setup ? 366 : 426, W, 48}, i, 4); }
constexpr Rect progress_text(bool setup) {
  const Rect r = list_message(setup);
  return {r.x, r.y, r.w, r.h - 16};
}
constexpr Rect progress_bar(bool setup) {
  const Rect r = list_message(setup);
  return {r.x, r.y + r.h - 12, r.w, 10};
}

// Location picker
constexpr Rect kLatitude = cell({X, 52, W, 44}, 0, 2), kLongitude = cell({X, 52, W, 44}, 1, 2);
constexpr Rect kMap{0, 100, 480, 282};
constexpr Rect kPanUp{54, 106, 44, 44}, kPanLeft{6, 154, 44, 44}, kPanRight{102, 154, 44, 44}, kPanDown{54, 202, 44, 44};
constexpr Rect kLabels{316, 106, 106, 44}, kZoomIn{428, 106, 46, 44}, kZoomOut{428, 154, 46, 44};
constexpr Rect kUpdating{152, 116, 158, 20};
constexpr Rect kMapText{12, 256, 456, 60};
constexpr Rect kHint{X, 385, W, 32};
constexpr Rect use_location(bool setup) { return setup ? Rect{204, 420, 264, 56} : Rect{X, 420, W, 56}; }

// Coordinate keypad
constexpr Rect kEditTitle{X, 54, W, 46};
constexpr Rect kEditValue{X, 104, W, 44};
constexpr Rect kEditError{X, 152, W, 30};
constexpr Rect edit_key(int i) { return cell({X, 186 + (i / 3) * 57, W, 52}, i % 3, 3); }
constexpr Rect kEditCancel = cell({X, 420, W, 56}, 0, 2), kEditSave = cell({X, 420, W, 56}, 1, 2);

// Wizard
constexpr Rect kSetupContent{X, 52, W, 334};
constexpr Rect kSetupMessage{X, 388, W, 30};
constexpr Rect kBack{X, 420, 120, 56}, kPickerBack{X, 420, 90, 56}, kSkip{108, 420, 90, 56};
constexpr Rect kContinue{248, 420, 220, 56};
constexpr Rect kQuickStart{X, 250, 220, 56};

// Wizard pages drawn by setup_ui (Wi-Fi and location methods)
constexpr Rect kSetupTitle{X, 52, W, 24}, kSetupHint{X, 77, W, 15};
constexpr Rect kSetupError{X, 356, W, 30};
constexpr Rect setup_method(int i) { return cell({X, 96 + (i / 2) * 88, W, 84}, i % 2, 2); }
constexpr Rect setup_area_method(int i) { return cell({X, 272, W, 48}, i, 2); }
constexpr Rect kMethodStatus{X, 324, W, 30};
constexpr Rect setup_area(int i) { return cell({X, 80 + (i / 2) * 54, W, 50}, i % 2, 2); }
constexpr Rect kAreaPrev{X, 300, 80, 50}, kAreaNext{98, 300, 80, 50}, kAreaPage{184, 300, 122, 50};
constexpr Rect kWholeState{312, 300, 156, 50};
constexpr Rect setup_network(int i) { return {X, 96 + i * 53, W, 49}; }
constexpr Rect setup_network_button(int i) { return cell({X, 258, W, 48}, i, 3); }
constexpr Rect kNetworkStatus{X, 309, W, 46};
constexpr Rect kLookupMessage{X, 96, W, 48}, kLookupLabel{X, 148, W, 48}, kLookupPoint{X, 202, W, 34};
constexpr Rect kLookupNext{X, 244, W, 26};
constexpr Rect kEnterCoordinates{X, 100, W, 52};
constexpr Rect kReview{X, 160, W, 130};
constexpr Rect kConfirm{X, 298, W, 54};

}  // namespace orcsdr::map_screen::layout

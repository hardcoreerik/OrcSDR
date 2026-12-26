#pragma once
// Pure 480x480 geometry of the Settings screen: a section list, one or more pages per section, and the coordinate,
// US-area and clock editors (host-tested). A bar of buttons takes the place of the tab bar.
#include "compact_ui_layout.hpp"

namespace orcsdr::settings::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth, Y = 82, Bottom = cui::kContentBottom;

constexpr Rect kHeading{X, 50, 244, 28}, kStatus{X + 248, 50, W - 248, 28};

// Bottom bar
constexpr int kBarY = 422, kBarH = 54;
constexpr Rect kBack{X, kBarY, 104, kBarH}, kPrev{X + 110, kBarY, 56, kBarH}, kPageText{X + 170, kBarY + 17, 116, 20};
constexpr Rect kNext{X + 290, kBarY, 56, kBarH}, kClose{X + 352, kBarY, 104, kBarH};
constexpr Rect bar(int i, int count) { return cell({X, kBarY, W, kBarH}, i, count); }

// Rows shared by several pages
constexpr Rect section(int i) { return cell({X, Y + (i / 2) * 66, W, 62}, i % 2, 2); }   // 10
constexpr Rect line(int i) { return {X, Y + i * 34, W, 32}; }                             // label left, value right
constexpr Rect pair(int i) { return {X, Y + i * 46, W, 44}; }                             // label over value
// A setting: its text on the left, `count` buttons in the right-hand `controls` pixels.
constexpr Rect setting_text(const Rect& row, int controls) { return {row.x, row.y, row.w - controls - 8, row.h}; }
constexpr Rect control(const Rect& row, int controls, int i, int count) {
  return cell({row.x + row.w - controls, row.y, controls, row.h}, i, count, 4);
}

// CONNECTIVITY: status and switches, available networks, saved networks
constexpr Rect kNetStatus{X, Y, W, 44}, kNetMessage{X, 128, W, 32}, kNetButtons{X, 164, W, 50};
constexpr Rect kNetBoot{X, 222, W, 50}, kNetAntenna{X, 278, W, 50}, kNetHint{X, 336, W, 34};
constexpr Rect kFoundTitle{X, Y, 300, 44}, kFoundScan{X + 306, Y, W - 306, 44};
constexpr Rect found(int i) { return {X, 130 + i * 47, W, 44}; }                          // 6
constexpr Rect kSavedTitle{X, Y, W, 18};
constexpr Rect saved(int i) { return {X, 102 + i * 78, W, 24}; }                          // 4
constexpr Rect saved_button(int i, int n) { return cell({X, 127 + i * 78, W, 48}, n, 4); }
constexpr Rect notice(int i) { return {X, 90 + i * 50, W, 46}; }                          // the C6 needs attention

// FIRMWARE & UPDATES, below four pairs
constexpr Rect kFwNoteA{X, 268, W, 18}, kFwNoteB{X, 288, W, 34}, kFwButton{X, 326, W, 48}, kFwNoteC{X, 378, W, 34};

// RECEIVER LOCATION
constexpr Rect kLocName{X, Y, W, 44};
constexpr Rect kLatitude = cell({X, 130, W, 50}, 0, 2), kLongitude = cell({X, 130, W, 50}, 1, 2);
constexpr Rect kLocMap{X, 184, W, 48}, kLocArea{X, 236, W, 30};
constexpr Rect loc_method(int i) { return cell({X, 270, W, 48}, i, 3); }
constexpr Rect kLocApply{X, 322, W, 48}, kLocMessage{X, 374, W, 38};
constexpr Rect kPackLabel{X, Y, W, 18}, kPackName{X, 102, W, 66};
constexpr Rect kLocDb{X, 176, W, 34}, kCreditMaps{X, 300, W, 34}, kCreditRf{X, 340, W, 34};

// DATA & MAPS: the catalog, then five packs a page
constexpr Rect kCatalog{X, Y, W, 44}, kPackCount{X, 130, W, 32}, kCatalogCheck{X, 170, W, 52};
constexpr Rect kCatalogMessage{X, 228, W, 50}, kLocalMaps{X, 286, W, 52}, kCatalogNote{X, 346, W, 34};
constexpr Rect pack(int i) { return {X, Y + i * 67, 270, 64}; }                           // 5
constexpr Rect pack_button(int i, int n) { return cell({X + 276, Y + i * 67, W - 276, 64}, n, 2); }

// DISPLAY & AUDIO
constexpr Rect display(int i) { return {X, Y + i * 66, W, 60}; }                          // 5
constexpr int kDisplayControls = 156;

// RADIO DEFAULTS
constexpr Rect radio(int i) { return {X, Y + i * 30, W, 28}; }                            // 6
constexpr Rect kRadioToggles{X, 264, W, 48}, kRadioNote{X, 316, W, 34}, kOpenRtl{X, 352, W, 44};
constexpr Rect kRemoteStatus{X, 398, W, 16};
constexpr Rect kUsbState{X, 234, W, 44}, kUsbNote{X, 284, W, 18}, kUsbRetry{X, 308, W, 52};

// RTL_TCP
constexpr Rect rtl(int i) { return {X, Y + i * 47, W, 44}; }                              // 7
constexpr int kRtlControls = 140, kPpmControls = 188;

// ACCESSORIES & COMPANION
constexpr Rect kWebNote{X, 224, W, 34}, kBluetooth{X, 264, W, 44};
constexpr Rect kDialName{X, Y, W, 44}, kDialState{X, 130, W, 62}, kDialError{X, 196, W, 34};
constexpr Rect kDialButtons{X, 234, W, 50}, kDialBoot{X, 290, W, 48}, kDialNote{X, 346, W, 34};

// SYSTEM
constexpr Rect kSetClock{X, 324, W, 48}, kClockNote{X, 378, W, 34};
constexpr Rect system_line(int i) { return {X, 130 + i * 34, W, 32}; }                    // 3
constexpr Rect kRunSetup{X, 238, W, 50}, kForget{X, 294, W, 50}, kForgetNote{X, 348, W, 32}, kSystemCredit{X, 382, W, 32};

// Latitude / longitude keypad: 13 keys, four to a row
constexpr Rect kEntry{X, Y, W, 50}, kEntryNote{X, 376, W, 34};
constexpr Rect key(int i) { return cell({X, 140 + (i / 4) * 58, W, 54}, i % 4, 4); }

// US state and county picker: eight a page
constexpr Rect area(int i) { return cell({X, Y + (i / 2) * 62, W, 58}, i % 2, 2); }
constexpr Rect kAreaAll{X, 334, W, 50};

// Clock editor
constexpr Rect clock_name(int i) { return cell({X, 82, W, 16}, i, 5); }
constexpr Rect clock_plus(int i) { return cell({X, 100, W, 48}, i, 5); }
constexpr Rect clock_value(int i) { return cell({X, 150, W, 36}, i, 5); }
constexpr Rect clock_minus(int i) { return cell({X, 188, W, 48}, i, 5); }
constexpr Rect kOffsetName{X, 242, W, 16}, kOffsetMinus{X, 262, 90, 48}, kOffsetValue{X + 94, 262, W - 188, 48};
constexpr Rect kOffsetPlus{X + W - 90, 262, 90, 48}, kClockUtc{X, 318, W, 20}, kClockHint{X, 344, W, 34};

}  // namespace orcsdr::settings::layout

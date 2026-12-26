#pragma once
// Pure 480x480 geometry of the Airband dashboard's six tabs (host-tested).
#include "compact_ui_layout.hpp"

namespace orcsdr::airband::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

// LISTEN
constexpr Rect kNowCard{X, 52, W, 114};
constexpr Rect kNowFrequency{X + 8, 56, 316, 50}, kNowState{X + 328, 58, 120, 22}, kNowMode{X + 328, 82, 120, 22};
constexpr Rect kNowLabel{X + 8, 107, W - 16, 17};
constexpr Rect kMeter{X + 8, 126, W - 16, 16}, kMeterText{X + 8, 143, W - 16, 20};
constexpr Rect control(int col, int row) { return cell({X, 170 + row * 48, W, 44}, col, 3); }
constexpr Rect kStatus{X, 312, W, 42};                // counters, settings, data state: three 14 px lines
constexpr Rect kSettingsLine{X, 326, 250, 14}, kBandLine{X + 256, 326, W - 256, 14};   // the second of them
constexpr Rect kGainNote{X, 355, W, 14};
constexpr Rect gain_cell(int i) { return cell({X, 370, W, 44}, i, 5); }   // tuner AGC, -, value, +, RTL AGC

// Title and subtitle of SCAN, AIRPORTS and ACTIVITY
constexpr Rect kPageTitle{X, 50, W, 21}, kPageSubtitle{X, 72, W, 15};

// SCAN
constexpr int kBankRows = 5;
constexpr Rect kScanCard{X, 90, W, 68};
constexpr Rect kScanState{X + 8, 93, 300, 21}, kScanTarget{X + 8, 115, 300, 21}, kScanSettings{X + 8, 138, 300, 16};
constexpr Rect kScanButton{X + 314, 102, 134, 44};
constexpr Rect kBankTitle{X, 161, W, 15};
constexpr Rect bank_row(int i) { return {X, 178 + i * 47, W, 44}; }

// AIRPORTS and ACTIVITY: two action buttons, a pager, then two-line rows
constexpr int kListRows = 6;
constexpr Rect kListAction0{X, 90, 142, 44}, kListAction1{X + 148, 90, 142, 44};
constexpr Rect kPagePrevious{X + 296, 90, 44, 44}, kPageText{X + 344, 90, 64, 44}, kPageNext{X + 412, 90, 44, 44};
constexpr Rect list_row(int i) { return {X, 138 + i * 46, W, 44}; }
constexpr Rect kListArea{X, 138, W, 276};             // an empty state covers all the rows

// SETUP
constexpr int kSetupRows = 7;
constexpr Rect setup_row(int i) { return {X, 52 + i * 51, W, 48}; }
constexpr Rect setup_text(int i) { return {X + 8, setup_row(i).y, 264, 48}; }
constexpr Rect setup_minus(int i) { return {X + 278, setup_row(i).y + 2, 44, 44}; }
constexpr Rect setup_value_rect(int i) { return {X + 326, setup_row(i).y + 2, 78, 44}; }
constexpr Rect setup_plus(int i) { return {X + 408, setup_row(i).y + 2, 44, 44}; }
constexpr Rect setup_cycle(int i) { return {X + 278, setup_row(i).y + 2, 174, 44}; }

// SCOPE. The kScope* names are the ones the shared trace, waterfall and filter-line code uses on both boards.
constexpr Rect kScopeTitle{X, 50, 254, 26}, kScopeStatus{X, 78, 254, 18};
constexpr Rect kScopePaletteChip{X + 260, 52, 95, 44}, kScopeSpeedChip{X + 361, 52, 95, 44};
constexpr int kScopeX = X, kScopeW = W;
constexpr int kScopeSpecY = 100, kScopeSpecH = 84;
constexpr int kScopeAxisY = 184, kScopeAxisH = 16;
constexpr int kScopeWfY = 200, kScopeWfH = 68;
constexpr int kScopeGrab = 16;                        // the wide 26 px would swallow the neighbouring 25 kHz channel
// Channel, span / gain, squelch / filter and the AGC, SCAN, 121.5 buttons
constexpr Rect scope_group(int i) { return cell({X, 272 + (i / 2) * 48, W, 44}, i % 2, 2); }
constexpr Rect scope_minus(int i) { return {scope_group(i).x, scope_group(i).y, 44, 44}; }
constexpr Rect scope_plus(int i) { return {scope_group(i).x + scope_group(i).w - 44, scope_group(i).y, 44, 44}; }
constexpr Rect scope_value(int i) { return {scope_group(i).x + 48, scope_group(i).y, scope_group(i).w - 96, 44}; }
constexpr Rect scope_button(int i) { return cell(scope_group(5), i, 3); }   // tuner AGC, scan, guard

}  // namespace orcsdr::airband::layout

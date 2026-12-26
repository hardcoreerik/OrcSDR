#pragma once
// Pure 480x480 geometry of the Digital Voice dashboard's seven tabs, sub-pages and dialogs (host-tested).
#include "compact_ui_layout.hpp"

namespace orcsdr::digital_voice_ui::compact {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;
constexpr int kTabCount = 7;
constexpr int kBandCount = 12;      // checked against dv::kBandPresetCount where both are visible
constexpr int kListRows = 4;        // scan signals and systems a page
constexpr int kHeardRows = 6;

// Context strip, on every page: title or tuned frequency (tap: number pad), MATCH and the (i) help button.
constexpr Rect kStrip{X, 52, 308, 44};
constexpr Rect kStripMain{X, 52, 308, 26}, kStripSub{X, 80, 308, 15};
constexpr Rect kMatch{326, 52, 92, 44}, kInfo{424, 52, 44, 44};

// SCAN: mode and status, one of four bodies, two rows of controls.
constexpr Rect kScanMode{X, 100, 212, 22}, kScanState{X + 216, 100, W - 216, 22};
constexpr Rect kScanStage{X, 123, 284, 20}, kScanReceiver{X + 288, 123, W - 288, 20};
constexpr Rect kPlan{X, 145, 300, 16}, kPass{X + 304, 145, W - 304, 16};
constexpr Rect kBar{X, 163, W, 9};
constexpr Rect count_cell(int i) {                                           // VERIFIED, SYNC, NEW, PASSES
  constexpr int x[5] = {0, 130, 238, 340, W + 6};
  return {X + x[i], 175, x[i + 1] - x[i] - 6, 20};
}
constexpr Rect kLadder{X, 198, W, 24};
constexpr Rect kScanTrace{X, 226, 448, 92};
constexpr Rect picker_line(int i) { return {X, 145 + i * 20, W, 20}; }      // six lines
constexpr Rect kPickerRow{X, 268, W, 50};                                   // PREV, NEXT, DONE
constexpr Rect hit_row(int i) { return {X, 144 + i * 44, W, 44}; }
constexpr Rect detail_line(int i) { return {X, 145 + i * 20, W, 20}; }      // six lines
constexpr Rect kDetailBack{X, 270, W, 48};
constexpr Rect kStart{X, 322, 180, 44}, kHold{X + 186, 322, 132, 44}, kSkip{X + 324, 322, 132, 44};
constexpr Rect scan_button(int i) {                                          // SAVE, TYPE, DISCOVER, SIGNALS
  constexpr int x[5] = {0, 88, 176, 306, W + 6};
  return {X + x[i], 370, x[i + 1] - x[i] - 6, 44};
}

// LIVE monitor
constexpr Rect kNow{X, 100, W, 118};
constexpr Rect kNowMode{X + 10, 104, 210, 20}, kNowProtocol{X + 226, 104, 220, 20};
constexpr Rect kNowArea{X + 10, 125, 210, 20}, kNowSlot{X + 226, 125, 220, 20};
constexpr Rect kNowSource{X + 10, 146, 176, 20}, kNowDest{X + 190, 146, 256, 20};
constexpr Rect kNowHintTitle{X + 10, 167, 436, 14}, kNowHint{X + 10, 181, 436, 14};
constexpr Rect kNowPhase{X + 10, 196, 270, 19}, kNowState{X + 284, 196, 162, 19};
constexpr Rect kChips{X, 222, W, 20};
constexpr Rect kMid{X, 246, W, 120};                                        // tap: graphs or diagnostics
constexpr Rect kMidCaption{X, 246, 330, 14}, kMidHint{X + 334, 246, W - 334, 14};
constexpr Rect kLiveTrace{X, 262, W, 50}, kLiveWaterfall{X, 314, W, 52};
constexpr Rect diag_line(int i) { return {X, 262 + i * 17, 236, 17}; }      // six lines
constexpr Rect kLiveSymbols{X + 244, 262, W - 244, 104};
constexpr Rect kLiveHold{X, 370, 76, 44}, kLiveSkip{X + 81, 370, 48, 44}, kLiveRecord{X + 134, 370, 64, 44};
constexpr Rect kLiveAudio{X + 203, 370, 60, 44}, kLiveFilter{X + 268, 370, 60, 44}, kLiveTune{X + 333, 370, 52, 44};
constexpr Rect kLiveOptions{X + 390, 370, 66, 44};
constexpr Rect kPopup{X, 222, W, 192};                                      // covers the chips, the graphs and the controls
constexpr Rect kPopupTitle{X + 10, 226, W - 20, 18};
constexpr Rect popup_row(int i) { return {X + 8, 246 + i * 47, W - 16, 44}; }  // two rows
constexpr Rect popup_note(int i) { return {X + 10, 292 + i * 15, W - 20, 15}; }  // five lines; the lower two stay free under row 1
constexpr Rect kPopupClose{X + 8, 368, W - 16, 44};

// LIVE, analysis density
constexpr Rect fact_cell(int i) { return {X + (i % 2) * 230, 100 + (i / 2) * 34, 226, 34}; }   // twelve cells
constexpr Rect kVoicePhase{X, 308, 290, 20}, kVoiceMeter{X + 296, 310, 160, 16};
constexpr Rect kVoiceCall{X, 330, W, 16}, kVoiceCounters{X, 348, W, 16};
constexpr Rect kListenRow{X, 368, W, 46};

// DISCOVER
constexpr Rect kProgress{X, 100, W, 102};
constexpr Rect kProgressTitle{X, 100, W, 22}, kProgressNow{X, 123, W, 26}, kProgressBar{X, 151, W, 11};
constexpr Rect kProgressText{X, 165, W, 18}, kProgressCounts{X, 185, W, 16};
constexpr Rect kModeRow{X, 125, W, 50}, kModeNote{X, 182, W, 16};
constexpr Rect kBandsButton{X, 206, 150, 44}, kResult{X + 158, 206, W - 158, 44};
constexpr Rect kNewestTitle{X, 254, 390, 15};
constexpr Rect newest_row(int i) { return {X, 270 + i * 24, 392, 24}; }
constexpr Rect kNewestUp{X + 400, 254, 56, 54}, kNewestDown{X + 400, 312, 56, 54};
constexpr Rect kDiscStart{X, 370, 200, 44}, kDiscSave{X + 206, 370, 144, 44}, kDiscBack{X + 356, 370, 100, 44};
// The band picker, shared with SETUP: a row of three buttons over four rows of three bands.
constexpr Rect kTopRow{X, 100, W, 44};
constexpr Rect band_rect(int i) { return cell({X, 148 + (i / 3) * 48, W, 44}, i % 3, 3); }
constexpr Rect kBandsNote{X, 344, W, 18}, kBandsNote2{X, 364, W, 16}, kBandsNote3{X, 384, W, 16};

// LAST HEARD
constexpr Rect heard_row(int i) { return {X, 100 + i * 44, W, 44}; }
constexpr Rect kPageRow{X, 368, W, 46};                                     // PREV, range, NEXT
constexpr Rect heard_line(int i) { return {X, 100 + i * 25, W, 25}; }       // eight lines
constexpr Rect kHeardListen{X, 312, W, 48}, kBack{X, 366, W, 48};

// SYSTEMS
constexpr Rect system_row(int i) { return {X, 148 + i * 51, W, 51}; }
constexpr Rect kSystemsNote{X, 353, W, 15};
constexpr Rect kSystemsPrev{X, 370, 76, 44}, kSystemsRange{X + 80, 370, 124, 44}, kSystemsNext{X + 208, 370, 76, 44};
constexpr Rect kSystemsDetails{X + 292, 370, W - 292, 44};
constexpr Rect kSystemHead{X, 100, W, 51};
constexpr Rect system_line(int i) { return {X, 156 + i * 26, W, 26}; }      // five lines
constexpr Rect kSystemNote{X, 290, W, 16};
constexpr Rect kSystemActions{X, 312, W, 48};                               // SAVE CHANNEL, FOLLOW

// SIGNAL
constexpr Rect kSigHeader{X, 99, W, 14};
constexpr Rect kSigAxis{X, 116, 30, 78};
constexpr Rect kSigTrace{44, 116, 424, 78}, kSigLabels{X, 196, W, 14}, kSigWaterfall{44, 212, 424, 68};
constexpr Rect kSigPane{X, 284, W, 130};                                    // tap: plots or numbers
constexpr Rect small_card(int i) { return cell(kSigPane, i, 3); }
constexpr Rect small_plot(int i) { return {small_card(i).x + 3, small_card(i).y + 18, small_card(i).w - 6, 94}; }
constexpr Rect number_line(int column, int i) { return {X + column * 230, 284 + i * 14, 226, 14}; }   // title and eight lines

// SETUP: GENERAL, P25, BANDS
constexpr Rect setup_row(int i) { return {X, 148 + i * 48, W, 44}; }        // five rows
constexpr Rect setup_note(int i) { return {X, 386 + i * 14, W, 14}; }       // two lines

// Dialogs over the whole content area: help and the MATCH report.
constexpr Rect kInfoTitle{X, 56, W, 24};
constexpr int kInfoEntries = 4;                                             // help lines a page
constexpr Rect info_entry(int i) { return {X, 88 + i * 68, W, 66}; }
constexpr Rect kDialogRow{X, 368, W, 46};                                   // MORE, CLOSE
constexpr Rect kMatchTitle{X, 52, W, 40}, kMatchSummary{X, 93, W, 28};
constexpr Rect match_row(int i) { return {X, 124 + i * 48, W - 78, 46}; }   // five rows
constexpr Rect match_use(int i) { return {X + W - 72, 124 + i * 48, 72, 46}; }
constexpr Rect match_note(int i) { return {X, 60 + i * 96, W, 92}; }        // two neighbours and what was searched

}  // namespace orcsdr::digital_voice_ui::compact

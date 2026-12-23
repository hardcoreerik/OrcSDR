#pragma once
// Pure 480x480 geometry of the FT8 / FT4 / JS8 dashboard: drawing and touch both use it (host-tested by
// tests/ft8_compact_layout_tests.cpp).
#include "compact_ui_layout.hpp"

namespace orcsdr::ft8::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

// Shown on every tab: what the 1280x720 header carries (dial, UTC clock, information button).
constexpr Rect kStripDial{X, 50, 214, 44};
constexpr Rect kStripClock{232, 50, 184, 44};   // tap = time settings
constexpr Rect kInfo{424, 50, 44, 44};
constexpr int kPageY = 98;
constexpr Rect kTopRow{X, kPageY, W, 44};       // the first row of controls of a page

// LIVE
constexpr Rect kDial{X, kPageY, 186, 44};       // a button only while expert tuning is on
constexpr Rect kMode{204, kPageY, 126, 44};
constexpr Rect kGain{336, kPageY, 132, 44};
constexpr Rect kLiveInfo{X, 146, W, 20};        // decoder state and audio pass band
constexpr Rect kWaterfallCard{X, 170, 346, 148};
constexpr Rect kPicture{16, 189, 338, 104};     // one pixel row per waterfall row
constexpr int kPictureGridRow = 22;             // 44 rows of 2 px on the 1280x720 screen
constexpr Rect kFreeMemory{85, 268, 200, 44};   // the NOT ENOUGH MEMORY state's button
constexpr Rect kTimer{362, 170, 106, 148};
constexpr Rect kSlotDial{379, 189, 72, 72};
constexpr Rect kTimerStatus{364, 264, 102, 50};
constexpr Rect kLatest{X, 322, W, 92};
constexpr int kLatestRows = 3;
constexpr Rect latest_row(int i) { return {X + 4, 339 + i * 24, W - 8, 24}; }
constexpr int audio_x(int hz, int low, int high) {   // pixel column of an audio pitch inside kPicture
  const int x = (hz - low) * kPicture.w / (high - low);
  return x < 0 ? 0 : x >= kPicture.w ? kPicture.w - 1 : x;
}

// DECODES
constexpr Rect decode_chip(int i) {
  constexpr int left[6] = {0, 83, 166, 255, 368, W + 5}; // FARTHEST needs room for "SET LOCATION"
  return {X + left[i], kPageY, left[i + 1] - left[i] - 5, 32};
}   // readings only
constexpr Rect kDecodeHeader{X, 131, W, 14};
constexpr int kDecodeRows = 5;
constexpr Rect decode_row(int i) { return {X, 146 + i * 44, W, 44}; }
constexpr Rect kDecodeFooter{X, 370, W, 44};    // NEWER, page, OLDER, CLEAR
constexpr Rect kNewer = cell(kDecodeFooter, 0, 4), kPageText = cell(kDecodeFooter, 1, 4),
               kOlder = cell(kDecodeFooter, 2, 4), kClear = cell(kDecodeFooter, 3, 4);
// Columns of a decode's first line, relative to the row.
constexpr int kColUtc = 10, kColSnr = 82, kColDt = 118, kColDf = 160, kColType = 204, kColGrid = 246, kColDist = 308,
              kColBrg = 392;

// MAP: the world, or the list of recent grids beside it on the 1280x720 screen.
constexpr Rect kMapWorld = cell(kTopRow, 0, 3), kMapRecent = cell(kTopRow, 1, 3), kMapLabels = cell(kTopRow, 2, 3);
constexpr Rect kMapTitle{X, 144, W, 16};
constexpr Rect kWorld{X, 162, W, 224};
constexpr Rect kMapCredit{X, 387, W, 13};
constexpr Rect kMapStatus{X, 401, W, 13};

// Eight cells in two columns: stations heard, recent grids.
constexpr Rect kListTitle{X, 144, W, 18};
constexpr int kListCells = 8;
constexpr Rect kListArea{X, 164, W, 4 * 63 - 4};
constexpr Rect list_cell(int i) { return {X + (i % 2) * 231, 164 + (i / 2) * 63, 225, 59}; }

// HUNTER
constexpr Rect kHuntFast = cell(kTopRow, 0, 4), kHuntDecode = cell(kTopRow, 1, 4), kHuntStop = cell(kTopRow, 2, 4),
               kHuntBest = cell(kTopRow, 3, 4);
constexpr Rect kHuntStatus{X, 146, W, 30};
constexpr Rect hunt_band(int i) { return {X + (i % 3) * 154, 180 + (i / 3) * 59, 148, 55}; }

// HEARD
constexpr Rect kHeardStations = cell(kTopRow, 0, 2), kHeardConditions = cell(kTopRow, 1, 2);
constexpr Rect kConditions{X, 146, W, 268};
constexpr Rect sector_row(int i) { return {X + 8, 252 + i * 20, W - 16, 18}; }

// SETUP
constexpr Rect kSetupTitle{X, 97, W, 13};
constexpr Rect family(int i) { return cell({X, 112, W, 44}, i, 3); }
constexpr Rect submode(int i) { return cell({X, 160, W, 44}, i, 5); }
constexpr Rect kExpert{X, 208, W, 50};
constexpr Rect fact_row(int i) { return {X, 262 + i * 29, W, 28}; }
constexpr Rect setup_status(int i) { return cell({X, 380, W, 34}, i, 2); }

// Popups. GAIN, TUNE and the information page cover everything above the tabs; MODE and STATION leave the strip visible.
constexpr Rect kModePanel{X, 146, W, 128};
constexpr Rect mode_pick(int i) { return cell({X + 10, 180, W - 20, 56}, i, 3); }

constexpr Rect kStationPanel{X, 98, W, 316};
constexpr Rect station_row(int i) { return {X + 12, 146 + i * 30, W - 24, 28}; }
constexpr Rect kStationClose{308, 362, 150, 44};

constexpr Rect kFullPanel{X, 50, W, 364};
constexpr int kInfoLines = 12;
constexpr int info_line_y(int i) { return 98 + i * 22; }
constexpr Rect kInfoButtons{X + 8, 362, W - 16, 46};
constexpr Rect kInfoPrev = cell(kInfoButtons, 0, 3), kInfoNext = cell(kInfoButtons, 1, 3), kInfoClose = cell(kInfoButtons, 2, 3);

constexpr Rect kGainButtons{X + 8, 80, W - 16, 44};
constexpr Rect kGainAuto = cell(kGainButtons, 0, 4), kGainManual = cell(kGainButtons, 1, 4),
               kGainRtlAgc = cell(kGainButtons, 2, 4), kGainClose = cell(kGainButtons, 3, 4);
constexpr Rect kGainReadout{X + 8, 128, W - 16, 20};
constexpr Rect kGainMinus{X + 8, 152, 52, 52}, kGainBar{80, 152, 320, 52}, kGainPlus{408, 152, 52, 52};
constexpr Rect kGainLevel{X + 8, 210, W - 16, 44};
constexpr Rect kGainMeter{X + 8, 258, W - 16, 18};
constexpr Rect kGainAdvice{X + 8, 280, W - 16, 44};
constexpr Rect kGainHelp{X + 8, 328, W - 16, 80};
constexpr int gain_step_at(int x, int steps) {
  if (steps <= 0) return 0;
  const int step = (x - kGainBar.x) * steps / kGainBar.w;
  return step < 0 ? 0 : step >= steps ? steps - 1 : step;
}

constexpr Rect kTuneReadout{X + 8, 72, W - 16, 26};
constexpr Rect kTuneMessage{X + 8, 99, W - 16, 14};
constexpr Rect kTuneEntry{X + 8, 116, 212, 40};
constexpr Rect tune_key(int i) { return {X + 8 + (i % 3) * 72, 162 + (i / 3) * 50, 68, 46}; }
constexpr Rect tune_step(int i) { return {240 + (i % 3) * 74, 116 + (i / 3) * 48, 72, 44}; }
constexpr Rect kTuneMinus{240, 214, 107, 64}, kTunePlus{353, 214, 107, 64};
constexpr Rect kTuneMinus10{240, 284, 107, 44}, kTunePlus10{353, 284, 107, 44};
constexpr Rect kTuneHint{240, 330, 220, 30};
constexpr Rect kTuneButtons{X + 8, 364, W - 16, 46};
constexpr Rect kTuneEnter = cell(kTuneButtons, 0, 3), kTuneAuto = cell(kTuneButtons, 1, 3), kTuneClose = cell(kTuneButtons, 2, 3);

}  // namespace orcsdr::ft8::layout

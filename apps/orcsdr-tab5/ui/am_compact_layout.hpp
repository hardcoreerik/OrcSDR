#pragma once
// Pure 480x480 geometry of the AM dashboard's four tabs (host-tested).
#include "compact_ui_layout.hpp"

namespace orcsdr::am::layout {

using cui::GainLayout;
using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

// LISTEN
constexpr Rect kMatch{X, 50, W, 18};
constexpr Rect kFrequency{X, 70, 300, 52};
constexpr Rect kTuning{X + 306, 70, W - 306, 52};     // step over bandwidth
constexpr Rect kMeter{X, 126, 270, 16};
constexpr Rect kLevelText{X + 280, 124, W - 280, 20};
constexpr GainLayout kListenGain{{X, 148, 92, 44}, {X + 112, 172, W - 126, 12}};
constexpr Rect kTuneRow{X, 198, W, 48};               // TUNE-, TUNE+, STEP, DIRECT
constexpr Rect preset_rect(int i) { return cell({X, 252 + (i / 3) * 54, W, 48}, i % 3, 3); }
constexpr Rect kPageDown{X, 362, 48, 50}, kPageText{X + 52, 362, 130, 50}, kPageUp{X + 186, 362, 48, 50};
constexpr Rect kSaveCurrent{X + 242, 362, W - 242, 50};

// FINDER
constexpr Rect kScan{X, 52, 270, 50}, kPlan{X + 278, 52, W - 278, 50};
constexpr Rect result_rect(int i) { return cell({X, 110 + (i / 2) * 78, W, 72}, i % 2, 2); }
constexpr int kResultCheckW = 56;                     // the left end toggles, the rest tunes
constexpr Rect kFinderHint{X, 342, W, 18};
constexpr Rect kDiscard = cell({X, 364, W, 48}, 0, 2), kSaveSelected = cell({X, 364, W, 48}, 1, 2);

// SPECTRUM
constexpr Rect kSpecFrequency{X, 50, 200, 28}, kSpecInfo{X + 204, 50, W - 204, 28};
constexpr Rect kPlot{X, 82, W, 118}, kWaterfall{X, 204, W, 100};
constexpr Rect kFilterText{X, 316, 118, 30};
constexpr Rect kFilterTrack{X + 136, 325, W - 150, 12};
constexpr Rect kFilterTouch{X + 124, 308, W - 124, 48};
constexpr Rect kSpanDown{X, 364, 46, 48}, kSpanValue{X + 50, 364, 92, 48}, kSpanUp{X + 146, 364, 46, 48};
constexpr GainLayout kSpectrumGain{{X + 206, 366, 80, 44}, {X + 304, 390, W - 318, 12}};

// SETTINGS
constexpr Rect row(int i) { return {X, 52 + i * 60, W, 54}; }
constexpr Rect kSound = cell(row(0), 0, 3), kVolDown = cell(row(0), 1, 3), kVolUp = cell(row(0), 2, 3);
constexpr Rect kStep = cell(row(1), 0, 2), kGraphics = cell(row(1), 1, 2);
constexpr Rect kRecord = row(2);
constexpr Rect kDevice = cell(row(3), 0, 2), kHome = cell(row(3), 1, 2);
constexpr Rect kStatus{X, 296, W, 44};
constexpr GainLayout kSettingsGain{{X, 350, 100, 54}, {X + 122, 382, W - 136, 14}};

// Dialogs
constexpr Rect kDialog{X, 130, W, 190};
constexpr Rect dialog_button(int i) { return cell({X + 12, 250, W - 24, 56}, i, 3); }

}  // namespace orcsdr::am::layout

#pragma once
// Pure 480x480 geometry of the FM dashboard's five tabs: drawing and touch both use it (host-tested).
#include "compact_ui_layout.hpp"

namespace orcsdr::fm::layout {

using cui::GainLayout;
using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

// LISTEN
constexpr Rect kPreset{X, 52, 150, 64};
constexpr Rect kLevel{X + 158, 52, W - 158, 64};
constexpr Rect kFrequency{X, 122, W, 60};
constexpr Rect kStation{X, 184, W, 30};
constexpr Rect kRadioText{X, 216, W, 46};
constexpr Rect kRunning{X, 268, 92, 28};
constexpr Rect kStereo{X + 98, 268, 78, 28};
constexpr Rect kVuLeft{X + 204, 268, W - 204, 12};
constexpr Rect kVuRight{X + 204, 284, W - 204, 12};
constexpr GainLayout kListenGain{{X, 304, 88, 44}, {X + 108, 328, W - 122, 12}};
constexpr Rect kListenButtons{X, 356, W, 56};   // SEEK- STEP- ENTER STEP+ SEEK+

// SPECTRUM
constexpr Rect kSpecFrequency{X, 50, 200, 30};
constexpr Rect kSpecFilter{X + 204, 50, W - 204, 30};
constexpr Rect kSpecStereo{X, 84, 74, 24};
constexpr Rect kSpecRds{X + 80, 84, 74, 24};
constexpr Rect kSpecIq{X + 160, 84, 60, 24};
constexpr Rect kSpecLeft{X + 246, 84, W - 246, 10};
constexpr Rect kSpecRight{X + 246, 98, W - 246, 10};
constexpr Rect kPlot{X, 114, W, 122};
constexpr Rect kWaterfall{X, 240, W, 118};
constexpr Rect kSpanDown{X, 364, 46, 48};
constexpr Rect kSpanValue{X + 50, 364, 92, 48};
constexpr Rect kSpanUp{X + 146, 364, 46, 48};
constexpr GainLayout kSpectrumGain{{X + 206, 366, 80, 44}, {X + 304, 390, W - 318, 12}};

// STATION / RDS
constexpr Rect kNow{X, 52, W, 44};
constexpr Rect rds_row(int i) {   // PS, RT, PI, PTY; RadioText gets two lines
  constexpr int y[] = {102, 144, 206, 248};
  return {X, y[i], W, i == 1 ? 58 : 38};
}
constexpr Rect kStatusRow{X, 292, W, 60};      // stereo, pilot, decoder
constexpr Rect kAudioBars{X, 358, W, 54};

// RF HEALTH: eleven readings and the overall verdict in two columns, then the last error.
constexpr Rect health_cell(int i) { return cell({X, 52 + (i / 2) * 52, W, 48}, i % 2, 2, 8); }
constexpr Rect kHealthResult{X, 52 + 6 * 52, W, 48};

// SETTINGS
constexpr Rect settings_row(int i) { return {X, 52 + i * 60, W, 54}; }
constexpr Rect kSound = cell(settings_row(0), 0, 3), kVolDown = cell(settings_row(0), 1, 3), kVolUp = cell(settings_row(0), 2, 3);
constexpr Rect kStep = cell(settings_row(1), 0, 3), kBwDown = cell(settings_row(1), 1, 3), kBwUp = cell(settings_row(1), 2, 3);
constexpr Rect kGraphics = cell(settings_row(2), 0, 2), kRecording = cell(settings_row(2), 1, 2);
constexpr Rect kScanPresets = settings_row(3);
constexpr Rect kDevice = cell(settings_row(4), 0, 2), kHome = cell(settings_row(4), 1, 2);
constexpr GainLayout kSettingsGain{{X, 356, 100, 50}, {X + 122, 384, W - 136, 14}};

}  // namespace orcsdr::fm::layout

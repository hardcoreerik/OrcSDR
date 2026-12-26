#pragma once
// Pure 480x480 geometry of the Dead Air dashboard: six tabs, their sub-pages, the overlays and the help page. Drawing and
// touch both use it (host-tested by tests/dead_air_compact_layout_tests.cpp).
#include "compact_ui_layout.hpp"

namespace orcsdr::dead_air::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;
constexpr int kPages = 6;

// HEADER: the shared one, plus what the 1280x720 header adds. The battery and the RTL-TCP tag use the row below these.
constexpr Rect kInfoTap{0, 0, 176, 48};      // badge and title open the help page
constexpr Rect kInfoIcon{156, 5, 19, 19};
constexpr Rect kMic{177, 5, 33, 18};
constexpr Rect kBeacon{212, 2, 24, 24};      // the small orb
constexpr Rect kMicStrip{0, 48, 480, 2};

// OVERVIEW
constexpr Rect kInvest{X, 52, W, 98};
constexpr Rect kOrb{372, 56, 90, 90};
constexpr Rect kOverviewButtons{X, 154, W, 44};     // SESSION, VEIL-26
constexpr Rect kLive{X, 202, W, 94};
constexpr Rect kStrip{X + 6, 240, W - 12, 52};
constexpr Rect kLatest{X, 300, W, 76};
constexpr Rect latest_row(int i) { return {X + 10, 317 + i * 14, W - 20, 14}; }
constexpr Rect kEnvCard{X, 380, W, 34};

// SPECTRUM
constexpr Rect kFrequency{X, 50, 206, 24}, kSettled{X + 212, 50, 170, 24};
constexpr Rect kMapChip{X + W - 62, 50, 62, 44};
constexpr Rect kPlotTitle{X, 78, 150, 16}, kPeak{X + 154, 78, 236, 16};
constexpr Rect kPlot{X, 96, W, 78}, kWaterfall{X, 177, W, 69};
constexpr Rect kLegend{X, 248, W, 6}, kLegendTicks{X, 255, W, 14};
constexpr Rect kTuneLabel{X, 270, 134, 14}, kModeLabel{X + 142, 270, W - 142, 14};
constexpr Rect kTuneRow{X, 285, W, 44};             // -STEP, +STEP, then the five demodulators
constexpr Rect tune_cell(int i) { return cell(kTuneRow, i, 7, 4); }
constexpr Rect kSweepLabel{X, 330, W, 13};
constexpr Rect kSweepStart{X, 344, 152, 44}, kSweepPreset{X + 158, 344, 158, 44}, kSweepDwell{X + 322, 344, W - 322, 44};
constexpr Rect kSweepInfo{X, 389, W, 13}, kSpectrumNote{X, 402, W, 12};

// AUDIO
constexpr Rect kAudioTitle{X, 52, W, 16};
constexpr Rect kAudioPlot{X, 70, W, 150};
constexpr Rect kAnalysis{X, 226, W, 106};
constexpr Rect audio_row(int i) { return {X + 10, 245 + i * 22, W - 20, 22}; }
constexpr Rect kSource{X, 336, W, 78};

// ENVIRONMENT
constexpr Rect kEnvTitle{X, 50, 264, 16}, kEnvState{X, 68, 264, 28};
constexpr Rect window_button(int i) { return {X + W - 176 + i * 60, 50, 56, 44}; }
constexpr Rect reading_cell(int i) { return cell({X, 98 + (i / 2) * 20, W, 18}, i % 2, 2); }
constexpr Rect chart_title(int i) { return {X, 138 + i * 70, W, 14}; }
constexpr Rect chart(int i) { return {X, 152 + i * 70, W, 52}; }
constexpr Rect kChartTouch{X, 138, W, 206};
constexpr Rect kChartAxis{X, 345, W, 14}, kCursorText{X, 360, W, 16};
constexpr Rect env_note(int i) { return {X, 380 + i * 16, W, 14}; }

// EVENTS: the list, with the detail and the detection panel as sub-pages
constexpr int kEventRows = 6;
constexpr Rect kEventTitle{X, 50, W, 15}, kEventState{X, 66, W, 14};
constexpr Rect event_row(int i) { return {X, 82 + i * 46, W, 44}; }
constexpr Rect kEventNav{X, 363, W, 50};            // NEWER, OLDER, MARK EVENT, DETECTION

// Sub-pages and overlays share this frame: title, second line, CLOSE or BACK.
constexpr Rect kClose{X + W - 92, 50, 92, 44};
constexpr Rect kFrameTitle{X, 50, 354, 24}, kFrameSub{X, 76, 354, 18};

constexpr Rect detail_line(int i) { return {X, 104 + i * 27, W, 24}; }          // event detail: up to six
constexpr Rect kDetailButtons{X, 280, W, 54};       // SCRUB, VIEW CLIP, VEIL-26
constexpr Rect kDetailClip{X, 344, W, 24};

constexpr Rect detect_line(int i) { return {X, 100 + i * 27, W, 25}; }
constexpr Rect kSensLabel{X, 212, W, 16};
constexpr Rect kSensitivity{X, 230, W, 54};
constexpr Rect kMark{X, 292, W, 54};
constexpr Rect kControlRun{X, 354, 270, 54}, kChime{X + 278, 354, W - 278, 54};

// REVIEW: evidence (the clips) and the session archive (the log, and the clip and microphone switches)
constexpr Rect kReviewTabs{X, 50, W, 44};
constexpr Rect clip_row(int i) { return {X, 100 + i * 46, W, 44}; }
constexpr Rect clip_line(int i) { return {X, 285 + i * 16, W, 15}; }
constexpr Rect kClipButtons{X, 336, W, 48};         // VERIFY SELECTED, PLAY SELECTED
constexpr Rect kReplayState{X, 386, W, 14}, kReplayNote{X, 401, W, 13};
constexpr Rect kLogCard{X, 100, W, 68};
constexpr Rect kClipCard{X, 174, W, 98}, kClipSwitch{X + 246, 196, W - 256, 46};
constexpr Rect kMicCard{X, 278, W, 116}, kMicSwitch{X + 246, 300, W - 256, 46};

// Overlays: SCRUB
constexpr Rect kScrubRf{X, 98, W, 80}, kScrubAudio{X, 182, W, 50};
constexpr Rect kScrubTouch{X, 98, W, 134};
constexpr Rect kScrubTicks{X, 234, W, 14};
constexpr Rect scrub_line(int i) { return {X, 251 + i * 17, W, 16}; }           // six lines
constexpr Rect kScrubPlay{X, 360, 200, 52}, kScrubPlayNote{X + 208, 360, W - 208, 52};

// CONTROL RUN
constexpr Rect kControlText{X, 98, W, 62};
constexpr Rect kControlState{X, 164, 220, 28}, kControlTime{X + 226, 164, W - 226, 28};
constexpr Rect kControlBar{X, 196, W, 14};
constexpr Rect control_cell(int row, int column) {  // row 0 is the heading
  return cell({X, 216 + row * 21, W, 20}, column, 4);
}
constexpr Rect kControlNote{X, 303, W, 15}, kControlMeasured{X, 319, W, 15};
constexpr Rect kControlAdvice{X, 336, W, 30};
constexpr Rect kControlButton{X, 369, 200, 45}, kControlButtonNote{X + 208, 369, W - 208, 45};

// SESSION CARD
constexpr Rect session_name(int i) { return {X, 100 + i * 27, 150, 25}; }
constexpr Rect session_value(int i) { return {X + 156, 100 + i * 27, W - 156, 25}; }
constexpr Rect kSessionNote{X, 352, W, 46};

// VEIL-26
constexpr Rect kVeilTitle{X, 50, 210, 24}, kVeilSub{X, 76, 210, 18};
constexpr Rect kVeilToggle{X + 214, 50, 142, 44};
constexpr Rect kVeilRow{X, 98, W, 44};              // INTENTION, ALPHABET and, for an event, LIVE STREAM
constexpr Rect kVeilStream{X, 146, W, 15};
constexpr Rect kVeilMeasured{X, 164, 212, 88}, kVeilSymbolic{X + 216, 164, 240, 88};
constexpr Rect veil_name(const Rect& card, int row) { return {card.x + 8, card.y + 20 + row * 16, card.x == X ? 57 : 72, 15}; }
constexpr Rect veil_value(const Rect& card, int row) {
  const Rect name = veil_name(card, row);
  return {name.x + name.w, name.y, card.w - name.w - 11, 15};
}
constexpr Rect kVeilRune{X + 424, 170, 26, 44};
constexpr Rect veil_line(int i) { return {X, 257 + i * 15, W, 14}; }            // six lines
constexpr Rect kVeilNote{X, 350, W, 62};

// HELP
constexpr int kInfoLines = 18;
constexpr Rect kInfoTitle{X, 54, W, 20};
constexpr Rect info_line(int i) { return {X, 78 + i * 15, W, 15}; }
constexpr Rect kInfoButtons{X, 362, W, 48};         // PREV, page number, NEXT, CLOSE

}  // namespace orcsdr::dead_air::layout

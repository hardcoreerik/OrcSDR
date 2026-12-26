#pragma once
// Pure 480x480 geometry of the SSTV dashboard's pages: drawing and touch both use it (host-tested).
#include "compact_ui_layout.hpp"

#include <cstddef>
#include <cstdint>

namespace orcsdr::sstv::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

// Status strip under the shared header, on every page: frequency and state (or the last notice), RTL and SD.
constexpr Rect kStatus{X, 50, 326, 22};
constexpr Rect kRtl{X + 332, 52, 60, 18};
constexpr Rect kSd{X + 396, 52, 60, 18};
constexpr Rect kButtons{X, 370, W, 44};        // the bottom row of every page that has one

// The largest rect with the picture's proportions centred in `area` (the whole picture always shows).
constexpr Rect fit(const Rect& area, int width, int height) {
  if (width <= 0 || height <= 0) return {area.x, area.y, 0, 0};
  int w = area.w, h = area.w * height / width;
  if (h > area.h) {
    h = area.h;
    w = area.h * width / height;
  }
  w = w < 1 ? 1 : w;
  h = h < 1 ? 1 : h;
  return {area.x + (area.w - w) / 2, area.y + (area.h - h) / 2, w, h};
}
constexpr Rect inset(const Rect& r, int by) { return {r.x + by, r.y + by, r.w - 2 * by, r.h - 2 * by}; }

// RECEIVE
constexpr Rect kPicture{X, 76, 308, 234};
constexpr int kInfoLine = 16;
constexpr Rect info_block(int i) {             // MODE, HEADER, IMAGE, AUDIO (label + 2), STATE (label + 1)
  return {X + 316, 76 + i * 3 * kInfoLine + 2, W - 316, (i == 4 ? 2 : 3) * kInfoLine};
}
constexpr Rect kHeadline{X, 314, W, 22};
constexpr Rect kProgress{X, 340, 274, 10};
constexpr Rect kRowText{X + 280, 337, W - 280, 16};
constexpr Rect kSync{X, 353, 334, 15};
constexpr Rect kEnlargeHint{X + 336, 353, W - 336, 15};

// IMAGES: the gallery, the details of one image, and the large picture
constexpr Rect kHeading{X, 76, W, 20};
constexpr Rect tile(int i) { return {X + (i % 2) * 231, 98 + (i / 2) * 134, 225, 130}; }
constexpr Rect tile_picture(const Rect& t) { return {t.x + 6, t.y + 8, 84, 63}; }
constexpr Rect tile_line(const Rect& t, int i) {   // four beside the picture, two under it
  return i < 4 ? Rect{t.x + 94, t.y + 7 + i * 17, t.w - 96, 16} : Rect{t.x + 8, t.y + 82 + (i - 4) * 20, t.w - 16, 16};
}
constexpr Rect kDetailPicture{X, 76, 244, 184};
constexpr Rect detail_line(int i) {            // eight beside the picture, the two longest under it
  return i < 8 ? Rect{X + 252, 76 + i * 28, W - 252, 22} : Rect{X, 264 + (i - 8) * 21, 244, 18};
}
constexpr int kDetailLines = 10;
constexpr Rect kFilename{X, 308, W, 12};
constexpr Rect kDetailNav{X, 322, W, 44};      // NEWER, OLDER, VIEW LARGE
constexpr Rect kLargePicture{X, 76, W, 272};
constexpr Rect kCaption{X, 350, W, 17};

// SIGNAL
constexpr Rect kMonitorTitle{X, 76, 170, 20};
constexpr Rect kMonitorValue{X + 174, 76, W - 174, 20};
constexpr Rect kMonitor{X, 98, W, 92};
constexpr int monitor_grid_y(int i) { return kMonitor.y + kMonitor.h * (2 * i + 1) / 10; }
constexpr int monitor_y(int tone_hz) {         // 600 Hz at the bottom, 2500 Hz at the top
  const int hz = tone_hz < 600 ? 600 : tone_hz > 2500 ? 2500 : tone_hz;
  return kMonitor.y + kMonitor.h - 2 - (hz - 600) * (kMonitor.h - 4) / 1900;
}
constexpr Rect kSyncTiming{X, 194, W, 16};
constexpr Rect kToneGuide{X, 212, W, 16};
constexpr Rect kDecoderTitle{X, 232, W, 18};
constexpr int kDecoderLines = 12;
constexpr Rect decoder_line(int i) { return {X + (i / 6) * 226, 254 + (i % 6) * 26, i < 6 ? 222 : 230, 20}; }

// TUNE
constexpr Rect kFreq{X, 76, 164, 44};
constexpr Rect kDown{X + 170, 76, 50, 44};
constexpr Rect kUp{X + 226, 76, 50, 44};
constexpr Rect kStep{X + 282, 76, 80, 44};
constexpr Rect kDemod{X + 368, 76, 88, 44};
constexpr Rect kRfTitle{X, 122, 216, 14};
constexpr Rect kRfSpan{X + 220, 122, W - 220, 14};
constexpr Rect kRf{X, 137, W, 86};             // frame; the plot is one pixel inside
constexpr int kPlotW = W - 2, kSpecH = 36, kFallH = 48, kRfH = kSpecH + kFallH;
constexpr Rect kAudioTitle{X, 225, 266, 14};
constexpr Rect kAudioLevel{X + 270, 225, W - 270, 14};
constexpr Rect kComb{X, 240, W, 50};           // frame in the receiver-state colour
constexpr int kCombH = 48;
constexpr Rect kRailLabels{X, 292, W, 14};
constexpr Rect kReadout{X, 307, W, 14};
constexpr Rect kGain{X, 322, 104, 44};
constexpr Rect kGainDown{X + 110, 322, 50, 44};
constexpr Rect kGainUp{X + 166, 322, 50, 44};
constexpr Rect kRails{X + 222, 322, 114, 44};
constexpr Rect kIf{X + 342, 322, 114, 44};
constexpr Rect kPreset{X, 370, 150, 44};
constexpr Rect kEnter{X + 156, 370, 130, 44};
constexpr Rect kApply{X + 292, 370, 164, 44};
constexpr uint16_t kRailHz[4] = {1200, 1500, 1900, 2300};
constexpr int audio_x(int hz, int low_hz, int high_hz) { return (hz - low_hz) * kPlotW / (high_hz - low_hz); }
// The 1200 and 1500 Hz rails are closer together than their labels are wide: the first label moves left.
constexpr int rail_label_x(int i, int low_hz, int high_hz) {
  return X + 1 + audio_x(kRailHz[i], low_hz, high_hz) - (i == 0 ? 20 : 0);
}
// Two history rows share one line of the comb, so 48 lines show all 96 rows. Pairs are fixed by sequence number: a new
// row never regroups the older ones, which would make them shimmer. Returns the pair's first row; the second is +1.
constexpr int64_t comb_row(uint32_t sequence, int y) {
  return sequence == 0 ? -1 : static_cast<int64_t>((sequence - 1) / 2) * 2 - 2 * y;
}

// The preset list opened from TUNE
constexpr int kPresetCount = 5;
constexpr Rect preset_row(int i) { return {X, 100 + i * 54, W, 48}; }

// SETUP
constexpr Rect kDetectTitle{X, 76, W, 14};
constexpr Rect kAuto{X, 92, 176, 46};
constexpr Rect kVisOnly{X + 182, 92, 140, 46};
constexpr Rect kManual{X + 328, 92, 128, 46};
constexpr Rect kModeTitle{X, 142, W, 14};
constexpr Rect kModeHint{X, 157, W, 14};
constexpr int kModeCount = 14;
constexpr Rect mode_button(int mode) {         // 1..14
  return cell({X, 173 + (mode - 1) / 5 * 48, W, 44}, (mode - 1) % 5, 5, 4);
}
constexpr Rect kStorageTitle{X, 318, 196, 14};
constexpr Rect kAutosave{X, 336, 196, 48};
constexpr Rect storage_line(int i) { return {X + 206, 334 + i * 18, W - 206, 16}; }
constexpr Rect kModesNote{X, 396, W, 16};

}  // namespace orcsdr::sstv::layout

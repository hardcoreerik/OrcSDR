#pragma once
// Pure 480x480 geometry of the Wi-Fi analysis dashboard's five tabs: drawing and touch both use it (host-tested).
#include "compact_ui_layout.hpp"

namespace orcsdr::rf24::layout {

using cui::Rect;
constexpr int X = cui::kLeft, W = cui::kWidth;
constexpr int kMaxAps = 16;
constexpr int kChannels = 14;

// Above every tab: what the 1280x720 header shows besides the shared buttons.
constexpr Rect kState{X, 52, W - 124, 44};
constexpr Rect kRescan{X + W - 116, 52, 116, 44};

// OVERVIEW
constexpr Rect kStatus{X, 100, 196, 122};
constexpr Rect kHistogram{X + 202, 100, W - 202, 122};
constexpr Rect kTop{X, 226, W, 188};
constexpr int kTopRows = 6;
constexpr Rect top_row(int i) { return {kTop.x + 6, kTop.y + 38 + i * 24, kTop.w - 12, 24}; }
struct Column { int x, w; };
constexpr Column kTopColumns[] = {{20, 138}, {164, 68}, {238, 20}, {264, 38}, {308, 88}, {402, 60}};
// `slot` counts only the channels that were seen, `seen` of them in all.
constexpr Rect histogram_bar(int slot, int seen) {
  const int room = kHistogram.w - 16;
  const int pitch = seen <= 0 ? 32 : room / seen > 32 ? 32 : room / seen;
  return {kHistogram.x + 8 + slot * pitch, kHistogram.y + 28, pitch - 3, 74};
}

// CHANNELS: a row per access point over a channel grid, and the overlap estimate under the same channel positions.
constexpr Rect kLandscape{X, 100, W, 314};
constexpr Rect kPlot{156, 160, 306, 196};
constexpr Rect kPlotLabels{18, 160, 134, 196};
constexpr Rect kOverlapTitle{18, 360, 134, 38};
constexpr Rect kOverlapBars{156, 360, 306, 38};
constexpr int channel_x(int channel) { return kPlot.x + 10 + (channel - 1) * 22; }
// Few access points get taller rows; all 16 still fit.
constexpr int ap_pitch(int count) {
  const int pitch = count > 0 ? (kPlot.h - 4) / count : 18;
  return pitch > 18 ? 18 : pitch;
}
constexpr int ap_row_y(int i, int count) { return kPlot.y + 2 + i * ap_pitch(count); }

struct Footprint { int low, high; };
constexpr Footprint footprint(int channel, int secondary_offset) {
  return {channel - 2 - (secondary_offset < 0 ? 4 : 0), channel + 2 + (secondary_offset > 0 ? 4 : 0)};
}

// DEVICES
constexpr Rect kDevices{X, 100, W, 314};
constexpr int kDeviceRows = 5;
constexpr Rect device_row(int i) { return {kDevices.x + 6, 152 + i * 42, kDevices.w - 12, 41}; }
constexpr Rect kPrev{X + 8, 364, 110, 46};
constexpr Rect kNext{X + W - 118, 364, 110, 46};
constexpr Rect kPager{X + 126, 364, W - 252, 46};
constexpr int device_pages(int count) { return count <= 0 ? 1 : (count + kDeviceRows - 1) / kDeviceRows; }

// CSI and SETTINGS
constexpr Rect kInfo{X, 100, W, 314};
constexpr Rect kConnectivity{X + 78, 340, W - 156, 58};

}  // namespace orcsdr::rf24::layout

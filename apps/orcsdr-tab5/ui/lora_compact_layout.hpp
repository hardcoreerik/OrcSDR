#pragma once
// Pure 480x480 geometry of the LoRa dashboard's five tabs, its packet page and channel picker (host-tested).
#include "compact_ui_layout.hpp"

namespace orcsdr::lora::layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

// Every tab: the receiver state under the header, and four buttons above the tab bar.
constexpr int kActionCount = 4;
constexpr Rect status_cell(int i) { return cell({X, 50, W, 16}, i, 4); }
constexpr Rect action_rect(int i) { return cell({X, 370, W, 44}, i, kActionCount); }

// OVERVIEW
constexpr Rect kTitleRow{X, 68, 200, 16}, kSignal{X + 204, 68, W - 204, 16};
constexpr Rect kCenter{X, 86, 250, 22}, kModem{X + 254, 86, W - 254, 22};
constexpr Rect kAxis{X, 110, W, 14};
constexpr Rect kPlot{X, 126, W, 76}, kWaterfall{X, 204, W, 54};
constexpr Rect survey_row(int i) { return {X, 276 + i * 30, W, 30}; }

// OVERVIEW and RF HEALTH: the two latest packets
constexpr int kRecentRows = 2;
constexpr Rect kRecentTitle{X, 260, W, 14};
constexpr Rect recent_row(int i) { return {X, 276 + i * 46, W, 44}; }

// RF HEALTH
constexpr Rect metric_rect(int i) { return cell({X, 68 + (i / 3) * 42, W, 40}, i % 3, 3); }
constexpr Rect kHealthPlot{X, 154, W, 60}, kHealthWaterfall{X, 216, W, 26};
constexpr Rect kCounters{X, 244, W, 14};

// NODES and TRAFFIC
constexpr Rect kListTitle{X, 68, 200, 16}, kListRange{X + 204, 68, W - 204, 16};
constexpr Rect kColumns{X, 86, W, 14};
constexpr int kNodeRows = 5;
constexpr Rect node_row(int i) { return {X, 102 + i * 44, W, 44}; }
constexpr int kHopsX = 236, kBatteryX = 282, kAgeX = 348, kSignalX = 404;
constexpr Rect kNodeUp{X, 324, 44, 44}, kNodeDown{X + W - 44, 324, 44, 44}, kNodeStrip{X + 48, 324, W - 96, 44};
constexpr Rect kNodeCard{X, 70, W, 296};
constexpr Rect kNodeName{X + 12, 78, W - 24, 36};
constexpr Rect node_line(int i) { return {X + 12, 120 + i * 34, W - 24, 32}; }
constexpr int kNodeLines = 7;
constexpr Rect traffic_row(int i) { return {X, 88 + i * 56, 404, 54}; }
constexpr Rect kTrafficUp{X + W - 44, 88, 44, 54}, kTrafficDown{X + W - 44, 312, 44, 54};

// One packet in full
constexpr Rect kEventCard{X, 70, W, 296};
constexpr int kEventLines = 7;
constexpr Rect event_line(int i) { return {X + 12, 76 + i * 26, W - 24, 26}; }
constexpr Rect kEventText{X + 12, 262, W - 24, 98};
constexpr Rect kBack{X, 370, W, 44};

// MAP
constexpr Rect kMap{X, 68, W, 238};
constexpr Rect kZoomIn{X + W - 54, 76, 46, 46}, kZoomOut{X + W - 54, 128, 46, 46};
constexpr int kMapCaptionH = 34;                      // attribution: up to three lines at this width
constexpr int kMapLines = 4;
constexpr Rect map_line(int i) { return {X, 308 + i * 15, W, 14}; }

// Channel picker
constexpr Rect kChannels{X, 84, W, 280};
constexpr Rect kChannelsTitle{X + 16, 92, 330, 48}, kClose{X + W - 104, 92, 96, 48};
constexpr Rect picker_prev(int row) { return {X + 12, 156 + row * 76, 72, 64}; }
constexpr Rect picker_next(int row) { return {X + W - 84, 156 + row * 76, 72, 64}; }
constexpr Rect picker_value(int row) { return {X + 90, 156 + row * 76, W - 180, 64}; }
constexpr Rect kChannelInfo{X + 12, 308, W - 24, 44};

}  // namespace orcsdr::lora::layout

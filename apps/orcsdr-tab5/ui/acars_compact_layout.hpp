#pragma once
// Pure 480x480 geometry of the ACARS dashboard's six tabs and the message detail page (host-tested).
#include "compact_ui_layout.hpp"

#include <cstddef>

namespace orcsdr::acars_compact_layout {

using cui::Rect;
using cui::cell;
constexpr int X = cui::kLeft, W = cui::kWidth;

// On every page: LIVE / DEMO and receiver state, then the requested frequency and tune state.
constexpr Rect kContextState{X, 50, W, 14}, kContextTune{X, 65, W, 13};
constexpr int kPageY = 80;                            // everything below the context lines belongs to the page

// LIVE, AIRCRAFT and ARCHIVE lists: a heading, six two-line rows, three buttons.
constexpr size_t kRows = 6;
constexpr Rect kHead{X, 80, W, 18};
constexpr Rect row(int i) { return {X, 100 + i * 44, W, 44}; }
constexpr Rect kList{X, 100, W, 264};
constexpr Rect foot(int i) { return cell({X, 368, W, 46}, i, 3); }

// LIVE > STATUS (shares the buttons)
constexpr Rect kLiveStatus{X, 80, W, 166}, kLiveNotice{X, 252, W, 110};

// AIRCRAFT > recent messages of one aircraft
constexpr Rect kBack{X, 80, 96, 44}, kRecentTitle{X + 104, 80, W - 104, 44};
constexpr Rect recent_row(int i) { return {X, 128 + i * 44, W, 44}; }
constexpr Rect kRecentList{X, 128, W, 264};
constexpr Rect kRecentNote{X, 396, W, 16};

// CHANNELS: the presets, or the requested channel's status
constexpr Rect kRegion{X, 80, 300, 44}, kChannelToggle{X + 306, 80, W - 306, 44};
constexpr Rect channel(int i) { return {X + (i % 2) * 231, 128 + (i / 2) * 59, 225, 55}; }
constexpr Rect kStepDown{X, 366, 76, 46}, kStepUp{X + 82, 366, 76, 46}, kCustomClear{X + 164, 366, 76, 46};
constexpr Rect kCustomValue{X + 250, 366, W - 250, 46};
constexpr Rect kChannelStatus{X, 128, W, 186}, kChannelNotes{X, 320, W, 94};

// ACTIVITY: counters, or the decode summary
constexpr Rect activity_page(int i) { return cell({X, 80, W, 44}, i, 2); }
constexpr Rect tile(int i) { return {X + (i % 2) * 231, 128 + (i / 2) * 72, 225, 68}; }
constexpr Rect kSummary{X, 128, W, 150}, kSignal{X, 284, W, 130};

// ARCHIVE > FILTERS (shares the buttons): five filters and CLEAR
constexpr Rect filter(int i) { return {X + (i % 2) * 231, 104 + (i / 2) * 68, 225, 62}; }
constexpr Rect kFilterResult{X, 312, W, 44};

// SETUP: the Tab5's two columns of five
constexpr Rect setup_item(int i) { return {X + (i / 5) * 231, 80 + (i % 5) * 67, 225, 64}; }

// Message detail: BACK / OLDER / NEWER, then one of DECODED, RAW TEXT, FIELDS
constexpr Rect detail_button(int i) { return cell({X, 80, W, 44}, i, 3); }
constexpr Rect kDetailTitle{X, 127, W, 16};
constexpr Rect detail_page(int i) { return cell({X, 146, W, 44}, i, 3); }
constexpr Rect kDetailBody{4, 194, 472, 220};
constexpr Rect kRawTitle{X, 198, 336, 44}, kRawUp{X + 344, 198, 52, 44}, kRawDown{X + 404, 198, 52, 44};
constexpr int kRawColumnW = 8, kRawLineH = 20;        // the 8x16 font shows the Tab5's 57 columns in exactly W pixels
constexpr Rect kRawText{X, 248, W, 8 * kRawLineH};

}  // namespace orcsdr::acars_compact_layout

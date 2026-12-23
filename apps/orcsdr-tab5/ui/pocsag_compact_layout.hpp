#pragma once
// Pure 480x480 geometry of the pager (POCSAG/FLEX) dashboard. No M5GFX or ESP-IDF headers (host-tested).
#include "compact_ui_layout.hpp"

namespace orcsdr::pocsag::layout {

using cui::cell;
using cui::Rect;

// Names the shared dashboard code uses on both boards.
constexpr int kHeaderH = cui::kHeaderH;
constexpr int kFeedRows = 3;          // earlier pages on LIVE
constexpr int kSgRows = 5;            // session pages on SIGNAL
constexpr int kPagesRowsPerPage = 4, kPagesFilterCount = 6;
constexpr int kCapRowsPerPage = 5;
constexpr int kChanRowsPerPage = 4, kScopeCount = 7;

// Everything between the header and the tabs is composed as one picture when a page opens.
constexpr Rect kPage{0, cui::kHeaderH, 480, cui::kTabsY - cui::kHeaderH};
constexpr size_t kLargestCardPixels = static_cast<size_t>(kPage.w) * static_cast<size_t>(kPage.h);

// The receiver strip, on every tab: mode (opens CHANNELS), frequency (opens the numpad), SCAN/STOP and the guide.
constexpr Rect kStrip{12, 50, 456, 46};
constexpr Rect kModePill{12, 50, 88, 46}, kFreqBox{106, 50, 216, 46}, kStripScan{328, 50, 86, 46}, kInfoBtn{420, 50, 48, 46};

constexpr Rect kBody{12, 102, 456, 312};
constexpr Rect kSegments{12, 102, 456, 44};      // the four sub-pages of LIVE and of SIGNAL
constexpr Rect segment(int i) { return cell(kSegments, i, 4); }
constexpr Rect kSub{12, 152, 456, 262};

// LIVE
constexpr Rect kHero{12, 152, 456, 128}, kFeed{12, 286, 456, 128};
constexpr Rect feed_row(int i) { return {20, kFeed.y + 22 + i * 35, 440, 34}; }
constexpr Rect kStatus{12, 152, 456, 178}, kFec{12, 336, 456, 78};
constexpr Rect kWatchTitle{12, 152, 356, 44}, kWatchEdit{378, 152, 90, 44};
constexpr Rect watch_chip(int i) { return {12 + (i % 2) * 231, 202 + (i / 2) * 53, 225, 50}; }
constexpr Rect kScanTitle{12, 152, 456, 24}, kScanNote{12, 246, 456, 28};
constexpr Rect kScanModes{12, 180, 456, 64}, kScanMore{12, 278, 456, 64};
constexpr Rect scan_mode(int i) { return cell(kScanModes, i, 3); }   // SINGLE, WATCH, DISCOVER/STOP
constexpr Rect scan_more(int i) { return cell(kScanMore, i, 2); }    // MULTI, CHANNELS

// Lists: a tool row, two-line rows and a paging row.
constexpr Rect kTools{12, 102, 456, 44};
constexpr Rect list_row(int i) { return {12, 150 + i * 54, 456, 50}; }
constexpr Rect kNavPrev{12, 370, 72, 44}, kNavCenter{90, 370, 300, 44}, kNavNext{396, 370, 72, 44};

// PAGES
constexpr Rect pages_tool(int i) { return cell(kTools, i, 4); }      // filter, AUTO, SAVE SD, CLEAR
constexpr Rect kBack{12, 102, 96, 44}, kSubTitle{114, 102, 354, 44};
constexpr Rect filter_button(int i) { return {12 + (i % 2) * 231, 160 + (i / 2) * 74, 225, 64}; }

// The page reader (MESSAGE DETAILS)
constexpr Rect kReadMeta{114, 102, 354, 44};
constexpr Rect kReadTabs{12, 150, 456, 44};
constexpr Rect read_tab(int i) { return cell(kReadTabs, i, 5); }
constexpr Rect kReadBody{12, 198, 456, 168};
constexpr Rect kProfPrev{12, 370, 46, 44}, kProfile{64, 370, 268, 44}, kProfNext{338, 370, 46, 44}, kProfReset{390, 370, 78, 44};

// CHANNELS
constexpr Rect kChanScan{12, 102, 110, 44}, kChanBurst{128, 102, 116, 44}, kChanOptions{250, 102, 218, 44};
constexpr Rect star_box(int row) { return {12, list_row(row).y, 52, 50}; }
constexpr Rect chan_text(int row) { return {64, list_row(row).y, 404, 50}; }
constexpr Rect option_top(int i) { return cell({12, 102, 456, 44}, i, 3); }        // DONE, SAVE SD, dwell
constexpr Rect kScopeLabel{12, 148, 456, 16}, kShowLabel{12, 262, 456, 16};
constexpr Rect scope_button(int i) { return cell({12, 166 + (i / 4) * 48, 456, 44}, i % 4, 4); }
constexpr Rect chan_filter(int i) { return cell({12, 280, 456, 44}, i, 4); }
constexpr Rect option_more(int i) { return cell({12, 330, 456, 44}, i, 2); }       // FCC services, sort
constexpr Rect kOptionStatus{12, 380, 456, 34};
constexpr Rect kChanFacts{12, 102, 456, 144}, kChanNotes{12, 250, 456, 40}, kChanSaves{12, 294, 456, 20};
constexpr Rect chan_action(int i) { return cell({12, 318 + (i / 3) * 50, 456, 46}, i % 3, 3); }

// CAPCODES
constexpr Rect cap_row(int i) { return {12, 102 + i * 53, 456, 49}; }
constexpr Rect kCapPrev{12, 370, 60, 44}, kCapFreq{78, 370, 130, 44}, kCapLabel{214, 370, 188, 44}, kCapNext{408, 370, 60, 44};
constexpr Rect kCapFacts{12, 150, 456, 94};
constexpr Rect cap_action(int i) { return cell({12, 248, 456, 46}, i, 3); }        // ALIAS, GROUP, WATCH
constexpr Rect kCapMute{12, 300, 148, 46}, kCapView{166, 300, 302, 46};
constexpr Rect kCapLatest{12, 350, 456, 64};

// SIGNAL
constexpr Rect kTrace{12, 152, 456, 104}, kLattice{12, 262, 160, 152}, kCodewords{178, 262, 290, 152};
constexpr int kTraceX = 24, kTraceY = 182, kTraceW = 432, kTraceH = 68;
constexpr int kLatSide = 112, kLatX = 36, kLatY = 292;
constexpr int kStripX = 195, kStripY = 296, kStripH = 104, kStripBarW = 4;
constexpr int kTagW = 134, kTagX = 330, kTagY = 154;
constexpr Rect kDecoder{12, 152, 456, 128}, kHealth{12, 286, 456, 128};
constexpr Rect sig_row(int i) { return {12, 176 + i * 47, 456, 46}; }
constexpr Rect sig_baud(int i) { return cell({12, 176, 456, 56}, i, 4); }
constexpr Rect sig_polarity(int i) { return cell({12, 262, 456, 56}, i, 4); }      // AUTO, NORM, INV, then the character set

// Activity, over the whole body
constexpr Rect kpi(int i) { return {12 + (i % 2) * 231, 102 + (i / 2) * 50, 225, 46}; }
constexpr Rect kTypes{12, 204, 456, 78}, kTop{12, 286, 456, 128};

// Guide
constexpr Rect kGuideText{12, 102, 456, 262};
constexpr Rect guide_button(int i) { return cell({12, 370, 456, 44}, i, 3); }      // PREV, NEXT, CLOSE

// "USE HOME VFO", at the right end of the numpad's entry field while that is empty.
constexpr Rect kHomeVfo{324, 90, 136, 44};

}  // namespace orcsdr::pocsag::layout

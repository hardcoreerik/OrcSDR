// Host test for the CoreP4X 480x480 Digital Voice geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/digital_voice_compact_layout_tests.cpp
#include "digital_voice_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using orcsdr::cui::Rect;
using Rects = std::vector<Rect>;

static bool inside(const Rect& a, const Rect& b) {
  return a.x >= b.x && a.y >= b.y && a.x + a.w <= b.x + b.w && a.y + a.h <= b.y + b.h;
}
// Everything shown together sits between the header and the tab bar and nothing overlaps; targets are at least 44 px.
static void check(const char* page, Rects targets, const Rects& regions) {
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (size_t i = 0; i < targets.size(); ++i) {
    const Rect& a = targets[i];
    if (a.w <= 0 || a.h <= 0 || a.x < 0 || a.x + a.w > 480 || a.y < orcsdr::cui::kHeaderH || a.y + a.h > orcsdr::cui::kTabsY) {
      std::printf("%s: %d,%d %dx%d is outside the content area\n", page, a.x, a.y, a.w, a.h);
      assert(false);
    }
    for (size_t j = i + 1; j < targets.size(); ++j)
      if (a.intersects(targets[j])) {
        std::printf("%s: %d,%d %dx%d overlaps %d,%d\n", page, a.x, a.y, a.w, a.h, targets[j].x, targets[j].y);
        assert(false);
      }
  }
}
static void within(const char* page, const Rect& card, const Rects& parts) {
  for (const Rect& r : parts)
    if (!inside(r, card)) {
      std::printf("%s: %d,%d %dx%d leaves its card\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
}
static Rects operator+(Rects a, const Rects& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}
template <class F>
static Rects many(int n, F f) {
  Rects out;
  for (int i = 0; i < n; ++i) out.push_back(f(i));
  return out;
}

int main() {
  using namespace orcsdr::digital_voice_ui::compact;
  using orcsdr::cui::tab;
  using orcsdr::cui::tab_at;
  const auto cells = [](Rect row, int n) { return many(n, [=](int i) { return cell(row, i, n); }); };
  for (int i = 0; i < kTabCount; ++i) {
    assert(tab(i, kTabCount).inside_screen() && tab(i, kTabCount).w >= orcsdr::cui::kMinTarget);
    assert(tab_at(tab(i, kTabCount).cx(), tab(i, kTabCount).cy(), kTabCount) == i);
  }
  const Rects strip{kStrip, kMatch, kInfo};
  within("strip", kStrip, {kStripMain, kStripSub});
  assert(!kStripMain.intersects(kStripSub));

  const Rects scan = strip + Rects{kStart, kHold, kSkip} + many(4, scan_button);
  const Rects scan_head{kScanMode, kScanState, kScanStage, kScanReceiver};
  check("scan.status", scan, scan_head + Rects{kPlan, kPass, kBar, kLadder, kScanTrace} + many(4, count_cell));
  check("scan.picker", scan + cells(kPickerRow, 3), scan_head + many(6, picker_line));
  check("scan.signals", scan + many(kListRows, hit_row), scan_head);
  check("scan.detail", scan + Rects{kDetailBack}, scan_head + many(6, detail_line));

  const Rects live{kLiveHold, kLiveSkip, kLiveRecord, kLiveAudio, kLiveFilter, kLiveTune, kLiveOptions};
  check("live", strip + live + Rects{kMid}, {kNow, kChips});
  const Rects now{kNowMode, kNowProtocol, kNowArea, kNowSlot, kNowSource, kNowDest, kNowHintTitle, kNowHint, kNowPhase, kNowState};
  check("live.card", {}, now);
  within("live.card", kNow, now);
  const Rects graphs{kMidCaption, kMidHint, kLiveTrace, kLiveWaterfall};
  const Rects numbers = Rects{kMidCaption, kMidHint, kLiveSymbols} + many(6, diag_line);
  check("live.graphs", {}, graphs);
  check("live.numbers", {}, numbers);
  within("live.mid", kMid, graphs + numbers);
  const Rects buttons = cells(popup_row(0), 4) + Rects{kPopupClose};
  check("live.popup", strip + Rects{kPopup}, {kNow});
  check("live.popup.notes", buttons, Rects{kPopupTitle} + many(5, popup_note));
  check("live.popup.rows", {popup_row(0), popup_row(1), kPopupClose}, {kPopupTitle, popup_note(3), popup_note(4)});
  within("live.popup", kPopup, buttons + Rects{kPopupTitle, popup_row(1)} + many(5, popup_note));
  check("live.analysis", strip + cells(kListenRow, 4),
        many(12, fact_cell) + Rects{kVoicePhase, kVoiceMeter, kVoiceCall, kVoiceCounters});

  const Rects discover = strip + Rects{kDiscStart, kDiscSave, kDiscBack};
  const Rects newest = Rects{kResult, kNewestTitle} + many(kListRows, newest_row);
  check("discover", discover + Rects{kBandsButton, kNewestUp, kNewestDown},
        newest + Rects{kProgressTitle, kProgressNow, kProgressBar, kProgressText, kProgressCounts});
  check("discover.mode", discover + Rects{kBandsButton, kNewestUp, kNewestDown} + cells(kModeRow, 3),
        newest + Rects{kProgressTitle, kModeNote});
  check("discover.bands", discover + cells(kTopRow, 3) + many(kBandCount, band_rect), {kBandsNote});

  check("heard", strip + many(kHeardRows, heard_row) + cells(kPageRow, 3), {});
  check("heard.detail", strip + Rects{kHeardListen, kBack}, many(8, heard_line));
  check("systems", strip + cells(kTopRow, 2) + many(kListRows, system_row) + Rects{kSystemsPrev, kSystemsNext, kSystemsDetails},
        {kSystemsNote, kSystemsRange});
  check("systems.detail", strip + cells(kSystemActions, 2) + Rects{kBack}, many(5, system_line) + Rects{kSystemHead, kSystemNote});

  check("signal", strip + Rects{kSigPane}, {kSigHeader, kSigAxis, kSigTrace, kSigLabels, kSigWaterfall});
  for (int i = 0; i < 3; ++i) within("signal.plots", small_card(i), {small_plot(i)});
  const Rects lines = many(9, [](int i) { return number_line(0, i); }) + many(9, [](int i) { return number_line(1, i); });
  check("signal.numbers", {}, lines);
  within("signal.numbers", kSigPane, lines);

  const Rects setup = strip + cells(kTopRow, 3);
  check("setup.general", setup + many(5, setup_row), many(2, setup_note));
  check("setup.p25", setup + Rects{setup_row(0), setup_row(4)} + cells(setup_row(1), 2) + cells(setup_row(2), 2) +
                         cells(setup_row(3), 2), many(2, setup_note));
  check("setup.bands", setup + many(kBandCount, band_rect), {kBandsNote, kBandsNote2, kBandsNote3});

  check("info", cells(kDialogRow, 2), Rects{kInfoTitle} + many(kInfoEntries, info_entry));
  check("match", cells(kDialogRow, 2) + many(5, match_use), Rects{kMatchTitle, kMatchSummary} + many(5, match_row));
  check("match.notes", cells(kDialogRow, 2), many(3, match_note));
  std::puts("digital_voice_compact_layout_tests passed");
}

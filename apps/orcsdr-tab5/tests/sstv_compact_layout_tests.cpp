// Host test for the CoreP4X 480x480 SSTV dashboard geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/sstv_compact_layout_tests.cpp
#include "sstv_audio_scope.hpp"
#include "sstv_compact_layout.hpp"
#include "sstv_receiver.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <iterator>
#include <vector>

using orcsdr::cui::Rect;
using namespace orcsdr::sstv::layout;

// Every rect sits between the header and the tab bar and none overlap; touch targets are at least 44 px. The status
// strip is on every page, so it is always part of the check.
static void check(const char* page, std::vector<Rect> targets, std::vector<Rect> regions) {
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  std::vector<Rect> all = targets;
  all.insert(all.end(), regions.begin(), regions.end());
  all.insert(all.end(), {kStatus, kRtl, kSd});
  for (size_t i = 0; i < all.size(); ++i) {
    const Rect& a = all[i];
    if (a.x < 0 || a.x + a.w > 480 || a.y < orcsdr::cui::kHeaderH || a.y + a.h > orcsdr::cui::kTabsY || a.w <= 0 || a.h <= 0) {
      std::printf("%s: %d,%d %dx%d is outside the content area\n", page, a.x, a.y, a.w, a.h);
      assert(false);
    }
    for (size_t j = i + 1; j < all.size(); ++j)
      if (a.intersects(all[j])) {
        std::printf("%s: %d,%d %dx%d overlaps %d,%d\n", page, a.x, a.y, a.w, a.h, all[j].x, all[j].y);
        assert(false);
      }
  }
}

static bool within(const Rect& outer, const Rect& r) {
  return r.x >= outer.x && r.y >= outer.y && r.x + r.w <= outer.x + outer.w && r.y + r.h <= outer.y + outer.h;
}

int main() {
  {
    std::vector<Rect> regions{kHeadline, kProgress, kRowText, kSync, kEnlargeHint};
    for (int i = 0; i < 5; ++i) regions.push_back(info_block(i));
    check("receive", {kPicture, cell(kButtons, 0, 2), cell(kButtons, 1, 2)}, regions);
  }
  {
    std::vector<Rect> targets{cell(kButtons, 0, 2), cell(kButtons, 1, 2)};
    for (int i = 0; i < 4; ++i) targets.push_back(tile(i));
    check("gallery", targets, {kHeading});
    const Rect t = tile(3);
    std::vector<Rect> inside{tile_picture(t)};
    for (int i = 0; i < 6; ++i) inside.push_back(tile_line(t, i));
    check("tile", {}, inside);
    for (const Rect& r : inside) assert(within(inset(t, 1), r));
    std::vector<Rect> lines{kFilename};
    for (int i = 0; i < kDetailLines; ++i) lines.push_back(detail_line(i));
    std::vector<Rect> buttons{kDetailPicture, cell(kButtons, 0, 2), cell(kButtons, 1, 2)};
    for (int i = 0; i < 3; ++i) buttons.push_back(cell(kDetailNav, i, 3));
    check("detail", buttons, lines);
    std::vector<Rect> large{kLargePicture};
    for (int i = 0; i < 4; ++i) large.push_back(cell(kButtons, i, 4));
    check("large", large, {kCaption});
  }
  {
    std::vector<Rect> regions{kMonitorTitle, kMonitorValue, kMonitor, kSyncTiming, kToneGuide, kDecoderTitle};
    for (int i = 0; i < kDecoderLines; ++i) regions.push_back(decoder_line(i));
    check("signal", {}, regions);
    for (int hz : {0, 600, 1200, 2300, 2500, 9000})
      assert(monitor_y(hz) > kMonitor.y && monitor_y(hz) < kMonitor.y + kMonitor.h - 1);
    assert(monitor_y(2300) < monitor_y(1200));
    for (int i = 0; i < 5; ++i) assert(monitor_grid_y(i) > kMonitor.y && monitor_grid_y(i) < kMonitor.y + kMonitor.h);
  }
  {
    check("tune", {kFreq, kDown, kUp, kStep, kDemod, kRf, kGain, kGainDown, kGainUp, kRails, kIf, kPreset, kEnter, kApply},
          {kRfTitle, kRfSpan, kAudioTitle, kAudioLevel, kComb, kRailLabels, kReadout});
    assert(kRfH == kRf.h - 2 && kCombH == kComb.h - 2);
    using namespace orcsdr::sstv_audio_scope;
    int previous = X;
    for (int i = 0; i < 4; ++i) {
      const int x = audio_x(kRailHz[i], kLowHz, kHighHz);
      assert(x > 0 && x < kPlotW);
      const int label = rail_label_x(i, kLowHz, kHighHz);
      assert(label - 42 >= previous && label + 42 <= X + W);   // labels are up to 84 px wide
      previous = label + 42;
    }
    // Every history row is shown, none older than the history, and a new row leaves the existing pairs alone.
    static_assert(kCombH * 2 == static_cast<int>(kRows));
    assert(comb_row(0, 0) < 0 && comb_row(1, 0) == 0 && comb_row(1, 1) < 0 && comb_row(2, 0) == 0 && comb_row(3, 0) == 2);
    for (uint32_t seq : {96u, 97u, 1000u, 1001u}) {
      assert(comb_row(seq, 0) + 2 >= static_cast<int64_t>(seq));
      assert(comb_row(seq, kCombH - 1) >= static_cast<int64_t>(seq) - static_cast<int64_t>(kRows));
    }
  }
  {
    std::vector<Rect> targets{kButtons};
    for (int i = 0; i < kPresetCount; ++i) targets.push_back(preset_row(i));
    check("presets", targets, {kHeading});
    static_assert(std::size(orcsdr::sstv::kProfiles) == kPresetCount);
  }
  {
    std::vector<Rect> targets{kAuto, kVisOnly, kManual, kAutosave};
    for (int i = 1; i <= kModeCount; ++i) targets.push_back(mode_button(i));
    check("setup", targets, {kDetectTitle, kModeTitle, kModeHint, kStorageTitle, storage_line(0), storage_line(1),
                             storage_line(2), kModesNote});
  }
  // Every SSTV picture size keeps its proportions inside every picture area.
  for (const Rect& area : {inset(kPicture, 2), inset(kDetailPicture, 2), inset(kLargePicture, 2), tile_picture(tile(0))})
    for (const auto& size : {std::pair{320, 240}, {320, 256}, {512, 400}, {640, 496}, {800, 616}}) {
      const Rect r = fit(area, size.first, size.second);
      assert(within(area, r));
      assert(r.w == area.w || r.h == area.h);
      const double wanted = static_cast<double>(size.first) / size.second, got = static_cast<double>(r.w) / r.h;
      assert(got / wanted > 0.97 && got / wanted < 1.03);
    }
  assert(fit(kPicture, 0, 0).w == 0);
  std::puts("sstv_compact_layout_tests OK");
}

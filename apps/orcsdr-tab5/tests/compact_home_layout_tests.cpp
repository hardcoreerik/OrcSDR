// Host test for the CoreP4X compact-home geometry (pure header, no M5GFX).
// Build: g++ -std=c++17 -O1 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui
//          apps/orcsdr-tab5/tests/compact_home_layout_tests.cpp -o /tmp/compact_home_layout_tests
#include "compact_home_layout.hpp"

#include <cassert>
#include <cstdio>
#include <initializer_list>

using namespace orcsdr::compact_layout;

int main() {
  const Page pages[] = {Page::receiver, Page::dashboards, Page::pending,
                        Page::keypad, Page::bias_confirm, Page::data};
  for (Page page : pages) {
    Rect rects[24];
    const size_t n = collect_rects(page, rects, 24);
    assert(n > 0 && n <= 24);
    for (size_t i = 0; i < n; ++i) {
      assert(rects[i].inside_screen());
      assert(rects[i].w >= kMinTarget && rects[i].h >= kMinTarget);
      for (size_t j = i + 1; j < n; ++j) assert(!rects[i].intersects(rects[j]));
      // Centre of every interactive rect hit-tests to something.
      assert(tap_target(page, rects[i].cx(), rects[i].cy()) != Target::none);
    }
  }
  // Static regions stay on-panel and clear of the header/bottom bar.
  assert(kHeader.inside_screen() && kHeader.h <= 48);
  assert(kSpectrum.inside_screen() && kWaterfall.inside_screen());
  assert(!kSpectrum.intersects(kHeader));
  assert(!kWaterfall.intersects(kFreqReadout));
  assert(kBiasChip.inside_screen() && kBiasChip.h >= kMinTarget);
  assert(tap_target(Page::receiver, kBiasChip.cx(), kBiasChip.cy()) ==
         Target::bias_open);
  assert(tap_target(Page::receiver, 240, kFreqReadout.cy()) ==
         Target::freq_readout);
  assert(tap_target(Page::receiver, tune_button(0).cx(), tune_button(0).cy()) ==
         Target::span_down);
  assert(tap_target(Page::receiver, tune_button(3).cx(), tune_button(3).cy()) ==
         Target::span_up);
  assert(tap_target(Page::receiver, kDashboardsBtn.cx(), kDashboardsBtn.cy()) ==
         Target::dashboards_open);
  assert(tap_target(Page::receiver, 2, 2) == Target::none);
  // Tapping the spectrum or waterfall tunes to that column.
  for (const Rect plot : {kSpectrum, kWaterfall})
    assert(tap_target(Page::receiver, plot.cx(), plot.cy()) == Target::plot_tune);
  assert(plot_frequency(kSpectrum.cx(), 100000000u, 2400000u) == 100000000u);
  assert(plot_frequency(kSpectrum.x, 100000000u, 2400000u) == 98800000u);
  assert(plot_frequency(kSpectrum.x, 500000u, 2400000u) == 0u);
  assert(tap_target(Page::receiver, kHomeBtn.cx(), kHomeBtn.cy()) ==
         Target::home_button);
  assert(tap_target(Page::receiver, kSettingsBtn.cx(), kSettingsBtn.cy()) ==
         Target::settings_open);
  assert(tap_target(Page::receiver, kSpeakerBtn.cx(), kSpeakerBtn.cy()) ==
         Target::speaker);
  // Waterfall palette and speed share the bottom row.
  assert(kPaletteBtn.y == kGainBtn.y && kSpeedBtn.y == kGainBtn.y);
  assert(tap_target(Page::receiver, kPaletteBtn.cx(), kPaletteBtn.cy()) ==
         Target::waterfall_palette);
  assert(tap_target(Page::receiver, kSpeedBtn.cx(), kSpeedBtn.cy()) ==
         Target::waterfall_speed);
  // Tile launcher: 8 tiles/page, 22-entry registry = 3 pages.
  assert(tile_page_count(22) == 3);
  assert(tile_page_count(8) == 1);
  assert(tile_page_count(0) == 1);
  assert(tile_at(tile(0).cx(), tile(0).cy()) == 0);
  assert(tile_at(tile(7).cx(), tile(7).cy()) == 7);
  assert(tile(0).w >= 200 && tile(0).h >= 64);  // big tiles, not list rows
  assert(tap_target(Page::dashboards, kLauncherNextBtn.cx(),
                    kLauncherNextBtn.cy()) == Target::launcher_next);
  assert(tap_target(Page::dashboards, kLauncherBackBtn.cx(),
                    kLauncherBackBtn.cy()) == Target::launcher_back);
  // Keypad grid complete: 12 keys, corners map to first/last.
  assert(keypad_key_at(keypad_key(0).cx(), keypad_key(0).cy()) == 0);
  assert(keypad_key_at(keypad_key(11).cx(), keypad_key(11).cy()) == 11);
  assert(tap_target(Page::keypad, kKeypadTuneBtn.cx(), kKeypadTuneBtn.cy()) ==
         Target::keypad_tune);
  assert(tap_target(Page::keypad, kKeypadUnitBtn.cx(), kKeypadUnitBtn.cy()) ==
         Target::keypad_unit);
  assert(kKeypadHeader.h <= 48 && kLauncherHeader.h <= 48);
  assert(tap_target(Page::pending, kPendingBackBtn.cx(), kPendingBackBtn.cy()) ==
         Target::pending_back);
  assert(tap_target(Page::bias_confirm, kBiasOnBtn.cx(), kBiasOnBtn.cy()) ==
         Target::bias_confirm_on);
  std::printf("compact_home_layout_tests PASS\n");
  return 0;
}

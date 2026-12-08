#pragma once
// Draws a "match frequencies" report in a box. Painted once when opened, so it never flickers.

#include <M5GFX.h>

#include "../core/freq_match.hpp"

namespace orcsdr::freq_match_view {

// Needs w >= 700 and h >= 440. report == nullptr says the search could not run.
void draw(lgfx::LovyanGFX& gfx, int x, int y, int w, int h, const freq_match::Report* report);
// The box shown while the search runs.
void draw_searching(lgfx::LovyanGFX& gfx, int x, int y, int w, int h);

}  // namespace orcsdr::freq_match_view

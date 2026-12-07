#pragma once
// Satellite dashboard renderer (M5GFX). Paints the area below the shared OrcSDR header onto any
// lgfx::LovyanGFX target: on the Tab5 that is a PSRAM M5Canvas pushed to M5.Display (see satellite_app.cpp);
// on a host it is an LGFX_Sprite written out as PNG by tools/render_satellite_screens.cpp. Drawing only: the
// renderer reads the model and the controller and never changes them.
#include <cstddef>
#include <cstdint>

#include "satellite_layout.hpp"
#include "satellite_model.hpp"
#include "satellite_ui.hpp"

namespace lgfx { inline namespace v1 { class LovyanGFX; } }

namespace orcsdr::satellite_dashboard {

// Top of the painted region: the context strip starts at y=110, two pixels of margin above it.
constexpr int kRegionY = satellite_ui::layout::kContext.y - 2;
constexpr int kRegionH = satellite_ui::layout::kScreenH - kRegionY;

enum class FetchState : uint8_t { idle, busy, ok, failed, too_soon, no_wifi };

struct Frame {
  const satellite::Model* model = nullptr;
  const satellite_ui::Controller* ui = nullptr;
  int32_t utc_offset_minutes = 0;   // local time for the timeline and lists; 0 = UTC
  bool receiver_ready = false;      // an RTL-SDR is attached
  bool sd_available = false;
  FetchState fetch = FetchState::idle;
  char fetch_note[64] = {};         // last element-update result in plain words
  // MAP basemap: native RGB565 pixels, layout::kMapImage.w x .h, equirectangular (longitude -180..180 left to
  // right, latitude 90..-90 top to bottom). Null draws the plain grid. basemap_note is the credit or the status.
  const uint16_t* basemap = nullptr;
  char basemap_note[96] = {};
};

// Paints the whole region (context strip, page, tabs). `origin_y` is the screen row that is pixel row 0 of
// `target` (kRegionY for a region canvas, 0 when painting a full-screen target).
void paint(lgfx::LovyanGFX& target, int origin_y, const Frame& frame);

// Rectangles on `view` that change every second (countdowns, live geometry, spectrum). The app pushes only
// these on a clock tick and the whole region when anything else changes.
size_t live_rects(satellite_ui::View view, satellite_ui::layout::Rect* out, size_t capacity);

// Waterfall palette, 0..255 -> RGB565.
uint16_t waterfall_color(uint8_t level);

}  // namespace orcsdr::satellite_dashboard

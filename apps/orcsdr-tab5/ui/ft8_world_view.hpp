#pragma once
// The FT8 world map's off-screen frame: one OrcMaps Mercator world remapped to an equirectangular picture with the
// grid, the decoded stations and the receiver on top. Shared by both dashboards; each owns one WorldView of its size
// and draws its own captions. Header-only: each board compiles exactly one of the two dashboards.
#include "ft8_dashboard.hpp"
#include "ft8_map_source.hpp"
#include "ft8_world_projection.hpp"
#include "memory_reclaim.hpp"

#include <M5Unified.h>
#include <esp_attr.h>

#include <algorithm>
#include <cstdio>

namespace orcsdr::ft8 {

constexpr int kWorldMaxWidth = 824;
// Typed native RGB565 rows preserve color independently of destination byte-swap settings. PSRAM scratch instead of
// per-pixel driver calls.
EXT_RAM_BSS_ATTR static uint16_t g_world_source_row[world_map::kMercatorSide];
EXT_RAM_BSS_ATTR static lgfx::rgb565_t g_world_output_row[kWorldMaxWidth];

// Station/Ring/Arm: radius of a decoded station, of the receiver's ring and half the length of its cross.
template <int Width, int Height, int Station, int Ring, int Arm>
class WorldView {
  static_assert(Width <= kWorldMaxWidth);

 public:
  constexpr static uint32_t kMemoryRetryMs = 2000;
  constexpr static uint16_t kPanel = 0x0841, kGrid = 0x2945, kGreen = 0x6fe8, kYellow = 0xff24;

  // True when a retained map should be polled again: a new worker revision, or a retry after low memory.
  bool due(uint32_t now) const {
    const uint32_t revision = map_source::revision();
    if (pending_ && revision == poll_revision_ && static_cast<uint32_t>(now - poll_ms_) < 250) return false;
    return revision != revision_seen_ || (memory_retry_ && static_cast<uint32_t>(now - memory_attempt_ms_) >= kMemoryRetryMs);
  }

  // Allocates the canvases if needed and asks the worker for the world. False while the frame is still being prepared.
  bool poll(bool labels, uint32_t now) {
    labels_ = labels;
    const bool memory_due = !memory_attempted_ || static_cast<uint32_t>(now - memory_attempt_ms_) >= kMemoryRetryMs;
    if (memory_due && (memory_retry_ || !frame_ready_ || !world_ready_)) {
      // Holders protect live captures themselves. Retry busy holders later,
      // without requiring navigation, a decoder restart or a worker revision.
      memory_reclaim::reclaim_all(nullptr, 0, nullptr);
      memory_attempted_ = true;
      memory_attempt_ms_ = now;
      if (!frame_ready_) frame_ready_ = make(frame_, Width, Height);
      if (!world_ready_) world_ready_ = make(world_, world_map::kMercatorSide, world_map::kMercatorSide);
      if (!frame_ready_ || !world_ready_) {
        // A partial pair cannot display geography; return it before retrying.
        frame_.deleteSprite();
        world_.deleteSprite();
        frame_ready_ = world_ready_ = false;
      }
    }
    // Observe the worker generation BEFORE draw: a publication racing draw()
    // must remain visible to the next tick, not be marked as already painted.
    const auto observed_revision = map_source::revision();
    map_source::Result result{};
    if (frame_ready_ && world_ready_) result = map_source::draw(world_, labels);
    result.low_memory |= !frame_ready_ || !world_ready_;
    memory_retry_ = result.low_memory;
    pending_ = result.state == map_source::State::pending;
    ready_ = result.state == map_source::State::ready && frame_ready_ && world_ready_;
    if (ready_) std::snprintf(attribution_, sizeof(attribution_), "%s", result.credit[0] ? result.credit : "Made with Natural Earth");
    poll_ms_ = now;
    poll_revision_ = observed_revision;
    // A published revision may still be locked. Do not consume it until draw
    // observes ready/unavailable, so the unchanged revision is retried next tick.
    if (!pending_) revision_seen_ = observed_revision;
    return !pending_;
  }

  // Composes the frame from the last poll and shows it with its top-left corner at (left, top).
  void show(const Snapshot& s, int left, int top) {
    if (ready_) {
      compose(frame_, s, 0, 0, true);
      composed_ = true;
      composed_labels_ = labels_;
    } else if (!composed_ && frame_ready_) {
      // A truthful grid-only frame is safe while the worker is busy or unavailable.
      compose(frame_, s, 0, 0, false);
    }
    if (frame_ready_) frame_.pushSprite(left, top);
    else compose(M5.Display, s, left, top, false);   // sprite allocation failure: no stale map/coordinate mismatch
  }

  bool frame_ready() const { return frame_ready_; }   // an off-screen frame already covers the map rectangle
  // The caption describes actual coverage, not a fictional polar basemap.
  const char* credit() const { return composed_ ? attribution_ : "No geography available"; }
  const char* status() const {
    return ready_ ? "ORCMAPS WORLD"
           : composed_ ? (pending_ && labels_ != composed_labels_ ? "APPLYING LABELS" : "LAST MAP FRAME")
           : memory_retry_ ? "LOW MEMORY - GRID ONLY"
           : pending_ ? "LOADING WORLD" : "NO BASEMAP - GRID ONLY";
  }
  // The receiver's position inside the picture, as composed. The "YOU" caption is drawn on the display next to it.
  bool you(int* x, int* y) const {
    *x = you_x_;
    *y = you_y_;
    return you_valid_;
  }
  void release() {   // never retain a map frame across an exit/re-entry
    frame_.deleteSprite();
    world_.deleteSprite();
    frame_ready_ = world_ready_ = ready_ = composed_ = false;
    memory_retry_ = memory_attempted_ = false;
    attribution_[0] = 0;
    you_valid_ = false;
  }

 private:
  static bool make(M5Canvas& canvas, int w, int h) {
    canvas.setPsram(true);
    canvas.setColorDepth(16);
    return canvas.createSprite(w, h) != nullptr;
  }

  void compose(lgfx::LovyanGFX& d, const Snapshot& s, int left, int top, bool basemap) {
    d.fillRect(left, top, Width, Height, kPanel);
    if (basemap) {
      // One geographic revolution: latitude comes from the output row centre,
      // OrcMaps' Mercator scale from the fixed source square. No invented polar coastlines.
      const bool swap = world_.getSwapBytes();
      world_.setSwapBytes(true);
      int previous_source_y = -1;
      for (int row = 0; row < Height; ++row) {
        int ignored = 0, src_y = 0;
        if (!world_map::source_pixel(0, row, Width, Height, &ignored, &src_y)) continue;
        if (src_y != previous_source_y) {
          world_.readRect(0, src_y, world_map::kMercatorSide, 1, g_world_source_row);
          previous_source_y = src_y;
          for (int col = 0; col < Width; ++col)
            g_world_output_row[col].raw = g_world_source_row[((2 * col + 1) * world_map::kMercatorSide) / (2 * Width)];
        }
        d.pushImage(left, top + row, Width, 1, g_world_output_row);
      }
      world_.setSwapBytes(swap);
    }
    d.drawRect(left, top, Width, Height, kGrid);
    for (int lon = -180; lon < 180; lon += 30) {
      int x = 0, y = 0;
      if (world_map::project(0, lon, Width, Height, &x, &y)) d.drawFastVLine(left + x, top, Height, kGrid);
    }
    for (int lat = -90; lat <= 90; lat += 30) {
      int x = 0, y = 0;
      if (world_map::project(lat, 0, Width, Height, &x, &y)) d.drawFastHLine(left, top + y, Width, kGrid);
    }
    const size_t count = std::min(s.decode_count, kDecodeCapacity);
    for (size_t i = 0; i < count; ++i) {
      const Decode& dec = s.decodes[i];
      if (!maidenhead_valid(dec.grid)) continue;
      GeoPoint station{};
      if (!maidenhead_center(dec.grid, &station)) continue;
      int x = 0, y = 0;
      if (!world_map::project(station.latitude, station.longitude, Width, Height, &x, &y)) continue;
      d.fillCircle(left + x, top + y, Station, dec.kind == DecodeKind::cq ? kGreen : kYellow);
    }
    // Capture the label anchor with the same snapshot as the composed pixels.
    // Do not recompute from a newer receiver snapshot over a retained old frame.
    you_valid_ = s.station_known &&
                 world_map::project(s.station_latitude, s.station_longitude, Width, Height, &you_x_, &you_y_);
    if (you_valid_) {
      const int x = left + you_x_, y = top + you_y_;
      d.drawCircle(x, y, Ring, TFT_WHITE);
      d.drawFastHLine(x - Arm, y, 2 * Arm, TFT_WHITE);
      d.drawFastVLine(x, y - Arm, 2 * Arm, TFT_WHITE);
    }
  }

  M5Canvas frame_{&M5.Display};   // the completed, overlay-composited whole-world frame
  M5Canvas world_{&M5.Display};   // one OrcMaps Mercator world; NEVER sampled while pending
  bool frame_ready_ = false, world_ready_ = false, ready_ = false;
  bool composed_ = false, composed_labels_ = true, labels_ = true;
  bool pending_ = false, memory_retry_ = false, memory_attempted_ = false, you_valid_ = false;
  uint32_t revision_seen_ = 0, poll_ms_ = 0, poll_revision_ = 0, memory_attempt_ms_ = 0;
  int you_x_ = 0, you_y_ = 0;
  char attribution_[192]{};
};

}  // namespace orcsdr::ft8

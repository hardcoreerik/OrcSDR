#pragma once
// CoreP4X (480x480) renderer of the ACARS dashboard: the entry points acars_app drives. Same model and controller as the
// 1280x720 screen (acars_dashboard); only drawing, paging and the tap positions differ. UI task only.
#include "acars_dashboard.hpp"

namespace orcsdr::acars_dashboard_compact {
using acars_dashboard::HeaderHook;
using acars_dashboard::PaintStats;
void install(acars_ui::Model* model, acars_ui::Controller* controller, HeaderHook header_controls);
void set_overlay_probe(bool (*overlay_open)());
void enter();
void leave();
void draw();
void update(uint32_t now_ms);
bool active();
PaintStats paint_stats();
// A tap below the shared header. Returns what the shared Controller decided (a tune request must reach the receiver).
acars_ui::Action touch(int32_t x, int32_t y);
}  // namespace orcsdr::acars_dashboard_compact

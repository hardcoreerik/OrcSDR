#pragma once
// CoreP4X (480x480) stand-in for the ACARS dashboard renderer: the entry points acars_app drives, drawn as the
// generic compact data page. UI task only.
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
// A tap on the compact page; true when it was the Home button.
bool touch(int32_t x, int32_t y, uint32_t now_ms);
}  // namespace orcsdr::acars_dashboard_compact

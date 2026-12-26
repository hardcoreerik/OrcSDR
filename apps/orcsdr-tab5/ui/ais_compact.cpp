// 480x480 AIS dashboard (CoreP4X). The seven pages of ais_dashboard.cpp; a row opens its inspector as a page of its own.
// The pages are in ais_compact_map.inc, ais_compact_lists.inc and ais_compact_info.inc.
#include "ext_ram_object.hpp"
#include "ais_compact.hpp"

#include "ais_compact_layout.hpp"
#include "ais_dashboard_text.hpp"
#include "ais_map_policy.hpp"
#include "compact_ui.hpp"
#include "map_view.hpp"
#include "redraw_guard.hpp"
#include "screen_controller.hpp"

#include <esp_attr.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace orcsdr::ais_ui_compact {
namespace {

using namespace cui;
using namespace layout;
using ais_ui::Event;
using ais_ui::IdentityKind;
using ais_ui::Message;
using ais_ui::Station;
using ais_ui::Target;
using ui::RedrawGuard;
using ui::Signature;

constexpr uint16_t kSelectedRow = 0x1062;
constexpr const char* kTabNames[kTabCount] = {"MAP", "TARGETS", "MSGS", "TYPES", "SIGNAL", "EVENTS", "SETUP"};

// What covers the page: a full-screen map, or the inspector of the row that was tapped.
enum class Sub : uint8_t { none, full_map, target, message, type, event, about_events };
enum class TargetFilter : uint8_t { all, vessels, aids, other, count };

const Snapshot* g_snap = nullptr;   // owned by ais_app until leave()
bool g_active = false;
View g_view = View::map;
Sub g_sub = Sub::none;
int g_battery = -1;
RedrawGuard g_guard[32];
audio_header::Control g_audio_control;

struct Selection {
  bool valid = false;
  IdentityKind kind = IdentityKind::mmsi;
  uint32_t id = 0;
  bool is(const Target& t) const { return valid && kind == t.identity_kind && id == ais_ui::map_target_id(t); }
};
Selection g_selected, g_anchor;
Selection g_row_target[kRows];        // the station each drawn row shows
int g_offset[static_cast<int>(View::count)]{};
TargetFilter g_target_filter = TargetFilter::all;
bool g_only_type = false;             // MESSAGES shows only type g_protocol
uint8_t g_protocol = 1;
bool g_target_from_map = false;       // BACK returns to the page the inspector was opened from
bool g_setup_tapped = false;
EXT_RAM_BSS_ATTR Message g_message;   // the inspected packet: a copy, because the journal moves on underneath it
EXT_RAM_BSS_ATTR Event g_event;       // likewise the inspected event
uint32_t g_inspect_ms = 0;            // when that copy was taken

int target_count() { return std::min<int>(g_snap->target_count, ais_ui::kTargets); }
int message_count() { return std::min<int>(g_snap->message_count, ais_ui::kMessages); }
int event_count() { return std::min<int>(g_snap->event_count, ais_ui::kEvents); }
int& offset() { return g_offset[static_cast<int>(g_view)]; }

const Target* selected_target() {
  for (int i = 0; i < target_count(); ++i)
    if (g_selected.is(g_snap->targets[i])) return &g_snap->targets[i];
  return nullptr;   // never another station's fields after the selected one disappears
}

// One off-screen picture in PSRAM, shared by the map and the signal plots (never shown together).
M5Canvas* g_canvas = nullptr;
bool g_canvas_failed = false;

void release_canvas() {
  if (g_canvas == nullptr) return;
  g_canvas->deleteSprite();
  delete g_canvas;
  g_canvas = nullptr;
}

M5Canvas* canvas(int w, int h) {
  if (g_canvas != nullptr && g_canvas->width() == w && g_canvas->height() == h) return g_canvas;
  release_canvas();
  if (g_canvas_failed) return nullptr;
  g_canvas = new (std::nothrow) M5Canvas(&M5.Display);
  if (g_canvas != nullptr) {
    g_canvas->setColorDepth(16);
    g_canvas->setPsram(true);
    if (g_canvas->createSprite(w, h) != nullptr) return g_canvas;
  }
  release_canvas();
  g_canvas_failed = true;   // tried again when a page is opened
  return nullptr;
}

void draw_context(RedrawGuard& guard, const char* name, const char* note) {
  const bool replay = g_snap->test_replay;
  if (!guard.changed(Signature().add(replay))) return;
  clear(kContext);
  text(name, X, kContext.cy(), kGreen, kSmall, middle_left);
  text_fit(replay ? "TEST REPLAY DATA - NOT LIVE RF" : note, X + 90, kContext.cy(), W - 90, replay ? kOrange : kMuted,
           kSmall);
}

// A detail line: the name once, the value whenever it changes.
void detail(int index, RedrawGuard& guard, const char* key, const char* value, uint16_t color = TFT_WHITE) {
  if (!guard.changed(Signature().add(value).add(color))) return;
  const Rect r = detail_row(index);
  text(key, r.x, r.cy(), kMuted, kSmall, middle_left);
  clear({kDetailValueX, r.y, r.x + r.w - kDetailValueX, r.h});
  text_fit(value, kDetailValueX, r.cy(), r.x + r.w - kDetailValueX, color);
}

void draw_page();
void draw_dynamic();

void open_sub(Sub sub) {
  g_sub = sub;
  draw_page();
}

void open_view(View view) {
  g_view = view;
  g_sub = Sub::none;
  g_setup_tapped = false;
  draw_page();
}

Action select_target(const Selection& target, bool from_map, bool inspect) {
  g_selected = target;
  g_target_from_map = from_map;
  if (inspect) {
    g_view = View::targets;
    open_sub(Sub::target);
  } else {
    draw_dynamic();
  }
  return {ActionKind::target_selected, target.id, target.kind};
}

#include "ais_compact_map.inc"
#include "ais_compact_lists.inc"
#include "ais_compact_info.inc"

void draw_dynamic() {
  switch (g_sub) {
    case Sub::full_map: draw_map(kMapFull); return;
    case Sub::target: draw_target_detail(); return;
    case Sub::message: draw_message_detail(); return;
    case Sub::type: draw_type_detail(); return;
    case Sub::event: draw_event_detail(); return;
    case Sub::about_events: draw_context(g_guard[0], "EVENTS", "Event classification"); return;
    case Sub::none: break;
  }
  switch (g_view) {
    case View::map: draw_map(kMapPage); break;
    case View::targets: draw_targets(); break;
    case View::messages: draw_messages(); break;
    case View::protocol: draw_protocol(); break;
    case View::signal: draw_signal(); break;
    case View::events: draw_events(); break;
    case View::setup: draw_setup(); break;
    default: break;
  }
}

void draw_page() {
  M5.Display.clearScrollRect();
  clear({0, kHeaderH, 480, 480 - kHeaderH});
  for (auto& guard : g_guard) guard.invalidate();
  g_canvas_failed = false;
  g_map_drawn = false;
  if (g_sub != Sub::full_map) tabs(kTabNames, kTabCount, static_cast<int>(g_view));
  if (g_sub == Sub::full_map) draw_map_static(kMapFull);
  else if (g_sub == Sub::none && g_view == View::map) draw_map_static(kMapPage);
  else if (g_sub == Sub::none && g_view == View::signal) draw_signal_static();
  else if (g_sub == Sub::about_events) draw_about_events();
  if (g_sub != Sub::none && g_sub != Sub::full_map) button(kBack, "< BACK");
  draw_dynamic();
}

}  // namespace

bool enter(const Snapshot& snapshot) {
  if (!screens::is_active(screens::Id::ais)) return false;
  g_snap = &snapshot;
  g_active = true;
  g_view = View::map;
  g_sub = Sub::none;
  g_selected = g_anchor = {};
  std::fill(std::begin(g_offset), std::end(g_offset), 0);
  g_target_filter = TargetFilter::all;
  g_only_type = g_setup_tapped = g_target_from_map = false;
  g_protocol = 1;
  g_message = {};
  g_range_nm = 25;
  g_map_pending = false;
  g_battery = snapshot.battery_percent;
  audio_header::reset(g_audio_control);
  // AIS is data only: the speaker shows "off" until the application's header hook draws the real sound state.
  dashboard_header("AIS", g_audio_control, 0, false, g_battery);
  draw_page();
  return true;
}

void update(const Snapshot& snapshot) {
  if (!g_active || !screens::owns(screens::Id::ais)) return;
  g_snap = &snapshot;
  if (g_battery != snapshot.battery_percent) {
    g_battery = snapshot.battery_percent;
    audio_header::draw_battery(g_battery);
  }
  draw_dynamic();
}

void leave() {
  if (g_active) M5.Display.clearScrollRect();
  g_active = false;
  g_snap = nullptr;
  release_canvas();
}

bool active() { return g_active; }
bool map_settled() { return !g_active || !g_map_pending; }
View view() { return g_view; }
uint8_t protocol_type() { return g_protocol; }

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active || !screens::owns(screens::Id::ais)) return {};
  if (audio_header::home_hit(x, y)) return {ActionKind::close};
  if (audio_header::settings_hit(x, y)) return {ActionKind::open_settings};
  if (g_sub == Sub::full_map) return touch_map(kMapFull, x, y);
  if (const int next = tab_at(x, y, kTabCount); next >= 0) {
    if (next != static_cast<int>(g_view) || g_sub != Sub::none) open_view(static_cast<View>(next));
    return {};
  }
  if (g_sub != Sub::none) {
    touch_detail(x, y);
    return {};
  }
  switch (g_view) {
    case View::map: return touch_map(kMapPage, x, y);
    case View::signal: return {};
    case View::setup: return touch_setup(x, y);
    default: return touch_list(x, y);
  }
}

}  // namespace orcsdr::ais_ui_compact

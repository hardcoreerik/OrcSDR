// CoreP4X (480x480) FT8 / FT4 / JS8 dashboard: the same six tabs, readings, controls and popups as ft8_dashboard.cpp
// (1280x720) behind the same API, laid out by ft8_compact_layout.hpp. What the screen says comes from
// ft8_view_model.hpp and the map picture from ft8_world_view.hpp, both shared with the 1280x720 screen.
#include "ft8_dashboard.hpp"

#include "compact_ui.hpp"
#include "dashboard_audio_control.hpp"
#include "focus_nav.hpp"
#include "ft8_compact_layout.hpp"
#include "ft8_info_reflow.hpp"
#include "ft8_tuning.hpp"
#include "ft8_view_model.hpp"
#include "ft8_world_view.hpp"
#include "map_preferences.hpp"
#include "redraw_guard.hpp"

#include <M5Unified.h>
#include <esp_attr.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace orcsdr::ft8 {
namespace {

using namespace cui;
using namespace layout;
using namespace view;
using ui::RedrawGuard;
using ui::Signature;

constexpr int kTabCount = static_cast<int>(Tab::count);
constexpr const char* kTabNames[kTabCount] = {"LIVE", "DECODES", "MAP", "HUNTER", "HEARD", "SETUP"};
constexpr uint16_t kSelected = 0x1264, kStripe = 0x0821;

// The snapshot carries every decode (about 8 KB), so it lives in PSRAM; enter() constructs it.
EXT_RAM_BSS_ATTR alignas(Snapshot) uint8_t g_snapshot_storage[sizeof(Snapshot)];
Snapshot& g_snapshot = *reinterpret_cast<Snapshot*>(g_snapshot_storage);
uint32_t g_decodes_rev = 0;   // counts changes of the decode list, so guards need not hash it

bool g_active = false;
Tab g_tab = Tab::live;
bool g_second_page = false;   // MAP: recent grids. HEARD: conditions.
size_t g_decode_page = 0;
void (*g_header_hook)() = nullptr;
HeardLookup g_heard_lookup = nullptr;

enum class Overlay : uint8_t { none, tune, info, mode, station, gain };
Overlay g_overlay = Overlay::none;
char g_tune_entry[12] = "";
size_t g_tune_step = tuning::kDefaultStepIndex;
uint32_t g_tune_target = 0;      // the dial the panel last asked for; resynced to the receiver's dial when that changes
bool g_tune_invalid = false;     // the last TUNE did not parse or was out of range
size_t g_info_page = 0;
HeardInfo g_station{};

// One guard per widget; all invalidated when the content area is drawn.
RedrawGuard g_strip_dial, g_strip_clock, g_strip_time, g_strip_info;
RedrawGuard g_guard[24];

void invalidate_guards() {
  for (RedrawGuard* g : {&g_strip_dial, &g_strip_clock, &g_strip_time, &g_strip_info}) g->invalidate();
  for (RedrawGuard& g : g_guard) g.invalidate();
}

const Font* fitting_font(const char* value, int width) {   // 18 px when it fits, otherwise 12 px
  M5.Display.setFont(kBody);
  M5.Display.setTextSize(1);
  const bool fits = M5.Display.textWidth(value) <= width;
  M5.Display.setFont(nullptr);
  return fits ? kBody : kSmall;
}

void control(const Rect& r, const char* title, bool selected = false, bool enabled = true, const Font* font = kSmall) {
  if (enabled) focus_nav::note(r.x, r.y, r.w, r.h);
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, selected ? kSelected : cui::kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, !enabled ? TFT_DARKGREY : selected ? kGreen : kCyan);
  text_fit(title, r.cx(), r.cy(), r.w - 6, !enabled ? kMuted : selected ? kGreen : TFT_WHITE, font, middle_center);
}

// The immediate answer to a tap: a bright outline that the control's next repaint covers.
void press(const Rect& r, RedrawGuard& owner) {
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, kYellow);
  owner.invalidate();
}

void frame(const Rect& r, uint16_t border = kGrid) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, cui::kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, border);
}

// A titled reading. `border` is cyan when the chip is also a button.
void chip(const Rect& r, const char* title, const char* value, uint16_t color, uint16_t border = kGrid) {
  frame(r, border);
  if (border == kCyan) focus_nav::note(r.x, r.y, r.w, r.h);
  text_fit(title, r.cx(), r.y + (r.h >= 44 ? 12 : 9), r.w - 8, kCyan, kSmall, middle_center);
  text_fit(value, r.cx(), r.y + (r.h >= 44 ? 30 : 22), r.w - 4, color, fitting_font(value, r.w - 8), middle_center);
}

// Word-wraps left-aligned text and hands each line to `emit(line, index)`; returns the number of lines.
template <typename Emit>
int wrap_left(const char* value, int width, int max_lines, const Font* font, Emit emit) {
  int count = 0;
  const char* p = value;
  while (*p && count < max_lines) {
    char line[96];
    size_t used = 0, end = 0;   // `end`: the longest run of whole words that fits
    M5.Display.setFont(font);
    M5.Display.setTextSize(1);
    while (p[used] && used + 1 < sizeof(line)) {
      size_t next = used;
      while (p[next] == ' ' && next + 1 < sizeof(line)) ++next;
      while (p[next] && p[next] != ' ' && next + 1 < sizeof(line)) ++next;
      std::memcpy(line, p, next);
      line[next] = '\0';
      if (end != 0 && M5.Display.textWidth(line) > width) break;
      end = used = next;
    }
    std::memcpy(line, p, end);
    line[end] = '\0';
    M5.Display.setFont(nullptr);
    emit(line, count++);
    p += end;
    while (*p == ' ') ++p;
  }
  return count;
}
void text_left(const char* value, const Rect& r, int line_h, uint16_t color, const Font* font) {
  wrap_left(value, r.w, r.h / line_h, font,
            [&](const char* line, int i) { text(line, r.x, r.y + line_h / 2 + i * line_h, color, font, middle_left); });
}

uint32_t shown_dial_hz() {   // the receiver's dial, or the band table's before it is known; 0 = no table for this mode
  if (g_snapshot.dial_hz != 0) return g_snapshot.dial_hz;
  return mode_has_band_table(g_snapshot.mode) ? mode_dial_hz(g_snapshot.selected_band, g_snapshot.mode) : 0;
}

void clock_chip(char* title, size_t title_size, char* value, size_t value_size) {
  clock_sync::chip_text(clock_level(g_snapshot), g_snapshot.clock_sync_age_s, title, title_size, value, value_size);
}
uint16_t clock_color() {
  const auto level = clock_level(g_snapshot);
  return level == clock_sync::Level::synced || level == clock_sync::Level::signal ? kGreen
         : level == clock_sync::Level::syncing ? kCyan : kOrange;
}

// ---- Header and strip ----
void draw_header() {
  clear({0, 0, 480, kHeaderH});
  audio_header::draw_brand(family_title(g_snapshot.mode));
  if (g_header_hook != nullptr) g_header_hook();
}

// The 1280x720 header's readings (dial, UTC, information button) plus the CLOCK chip its Live and Decodes tabs repeat.
void draw_strip() {
  char value[40];
  if (g_strip_dial.changed(Signature().add(static_cast<uint8_t>(g_snapshot.mode)).add(g_snapshot.selected_band)
                               .add(g_snapshot.dial_hz).add(g_snapshot.dial_custom))) {
    clear(kStripDial);
    const BandPreset* preset = band(g_snapshot.selected_band);
    if (preset && mode_has_band_table(g_snapshot.mode))
      std::snprintf(value, sizeof(value), "%s  %.6f MHz", g_snapshot.dial_custom ? "CUSTOM" : preset->label,
                    static_cast<double>(shown_dial_hz()) / 1e6);
    else std::snprintf(value, sizeof(value), preset ? "BAND TABLE PENDING" : "BAND --");
    text_fit(value, kStripDial.x, kStripDial.y + 13, kStripDial.w, kCyan, fitting_font(value, kStripDial.w));
    text("RECEIVE ONLY", kStripDial.x, kStripDial.y + 34, kMuted, kSmall, middle_left);
  }
  if (g_strip_clock.changed(Signature().add(clock_chip_key(g_snapshot)).add(g_snapshot.clock_valid))) {
    char title[40]{}, state[24]{};
    clock_chip(title, sizeof(title), state, sizeof(state));
    frame(kStripClock, kCyan);
    focus_nav::note(kStripClock.x, kStripClock.y, kStripClock.w, kStripClock.h);
    std::snprintf(value, sizeof(value), "CLOCK %s", state);
    text_fit(value, kStripClock.cx(), kStripClock.y + 33, kStripClock.w - 8, clock_color(), kSmall, middle_center);
    g_strip_time.invalidate();
  }
  const bool known = g_snapshot.clock_valid && g_snapshot.utc_ms != 0;
  if (g_strip_time.changed(Signature().add(known ? g_snapshot.utc_ms / 1000u : 0u))) {
    char utc[24] = "--:--:--";
    if (known) format_utc(utc, sizeof(utc), static_cast<uint32_t>(g_snapshot.utc_ms / 1000u));
    std::snprintf(value, sizeof(value), "UTC %s", utc);
    // Drawn over its own background: the digits are all the same width, so a new second never blanks the clock.
    M5.Display.setFont(kBody);
    M5.Display.setTextSize(1);
    M5.Display.setTextDatum(middle_center);
    M5.Display.setTextColor(known ? kGreen : kOrange, cui::kPanel);
    M5.Display.drawString(value, kStripClock.cx(), kStripClock.y + 14);
    M5.Display.setFont(nullptr);
  }
  if (g_strip_info.changed(Signature().add(true))) control(kInfo, "i", false, true, kTitle);
}

void draw_page();                // the open tab's changed widgets
void draw_page_static();         // what a tab draws once
void draw_overlay();             // the open popup's changed widgets
void draw_overlay_static();
bool overlay_covers_strip() {
  return g_overlay == Overlay::tune || g_overlay == Overlay::info || g_overlay == Overlay::gain;
}

void refresh() {
  M5.Display.startWrite();
  if (!overlay_covers_strip()) draw_strip();
  if (g_overlay == Overlay::none) draw_page();
  else draw_overlay();
  M5.Display.endWrite();
}

void draw_content() {   // entry, tab change, popup opened or closed
  M5.Display.clearScrollRect();
  clear({0, kHeaderH, 480, kTabsY - kHeaderH});
  invalidate_guards();
  draw_page_static();
  refresh();
}

void draw_tabs() {
  tabs(kTabNames, kTabCount, static_cast<int>(g_tab));
  for (int i = 0; i < kTabCount; ++i) {
    const Rect r = cui::tab(i, kTabCount);
    focus_nav::note(r.x, r.y, r.w, r.h);
  }
}

void open_overlay(Overlay which) {
  g_overlay = which;
  for (RedrawGuard& g : g_guard) g.invalidate();
  draw_overlay_static();
  refresh();
}
void close_overlay() {
  if (g_overlay == Overlay::none) return;
  g_overlay = Overlay::none;
  draw_content();
}
void show_tab(Tab next) {
  g_overlay = Overlay::none;
  g_tab = next;
  g_decode_page = 0;
  g_second_page = false;
  draw_content();
  draw_tabs();
}

void open_station_popup(const char* callsign) {
  if (g_heard_lookup == nullptr || callsign == nullptr || callsign[0] == 0) return;
  HeardInfo info{};
  if (!g_heard_lookup(callsign, &info)) return;
  if (g_overlay != Overlay::none) close_overlay();   // the popup is smaller than the panel it replaces
  g_station = info;
  open_overlay(Overlay::station);
}

void open_gain();
void open_tune();
void open_info();
Action touch_overlay(int x, int y);

#include "ft8_live_compact.inc"
#include "ft8_lists_compact.inc"
#include "ft8_pages_compact.inc"
#include "ft8_popups_compact.inc"

void draw_page_static() {
  if (g_tab == Tab::live) live_static();
  else if (g_tab == Tab::setup) setup_static();
  else if (g_tab == Tab::decodes) decodes_static();
}

void draw_page() {
  switch (g_tab) {
    case Tab::live: draw_live(); break;
    case Tab::decodes: draw_decodes(); break;
    case Tab::map: draw_map(); break;
    case Tab::hunter: draw_hunter(); break;
    case Tab::heard: draw_heard(); break;
    case Tab::setup: draw_setup(); break;
    case Tab::count: break;
  }
}

Action touch_page(int x, int y) {
  switch (g_tab) {
    case Tab::live: return touch_live(x, y);
    case Tab::decodes: return touch_decodes(x, y);
    case Tab::map: return touch_map(x, y);
    case Tab::hunter: return touch_hunter(x, y);
    case Tab::heard: return touch_heard(x, y);
    case Tab::setup: return touch_setup(x, y);
    case Tab::count: break;
  }
  return {};
}

void take(const Snapshot& value) {
  if (value.decode_count != g_snapshot.decode_count ||
      std::memcmp(value.decodes, g_snapshot.decodes, std::min(value.decode_count, kDecodeCapacity) * sizeof(Decode)) != 0)
    ++g_decodes_rev;
  const int16_t previous = g_snapshot.battery_percent;
  g_snapshot = value;
  g_snapshot.decode_count = std::min(g_snapshot.decode_count, kDecodeCapacity);
  g_snapshot.selected_band = std::min(g_snapshot.selected_band, band_count() - 1);
  // The battery gauge is noisy and can read -1 now and then: ignore invalid readings and changes under 2 percent.
  const int16_t reading = g_snapshot.battery_percent;
  if (reading < 0 || reading > 100 || (previous >= 0 && std::abs(reading - previous) < 2))
    g_snapshot.battery_percent = previous;
}

}  // namespace

void enter(const Snapshot& snapshot_value) {
  new (g_snapshot_storage) Snapshot();
  take(snapshot_value);
  g_active = true;
  std::printf("ORC_FT8_UI FULL_SCREEN compact\n");
  M5.Display.clearScrollRect();
  M5.Display.fillScreen(kBg);
  draw_header();
  show_tab(Tab::live);
}

// Incremental: each widget repaints only when what it shows changed, so the screen never flashes.
void update(const Snapshot& snapshot_value) {
  if (!g_active) return;
  const DigitalMode mode = g_snapshot.mode;
  const int16_t battery = g_snapshot.battery_percent;
  const uint32_t dial = g_snapshot.dial_hz;
  take(snapshot_value);
  if (dial != g_snapshot.dial_hz) g_tune_target = g_snapshot.dial_hz;
  if (mode != g_snapshot.mode) draw_header();
  else if (battery != g_snapshot.battery_percent) audio_header::draw_battery(g_snapshot.battery_percent);
  const size_t pages = (g_snapshot.decode_count + kDecodeRows - 1) / kDecodeRows;
  g_decode_page = std::min(g_decode_page, pages ? pages - 1 : 0);
  refresh();
}

void draw() {
  if (!g_active) return;
  M5.Display.fillScreen(kBg);
  draw_header();
  draw_content();
  if (g_overlay != Overlay::none) {
    draw_overlay_static();
    refresh();
  }
  draw_tabs();
}

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return {};
  if (const int next = tab_at(x, y, kTabCount); next >= 0) {   // also closes any popup
    show_tab(static_cast<Tab>(next));
    return {};
  }
  if (!overlay_covers_strip() && kInfo.contains(x, y)) {   // works on every tab
    close_overlay();
    open_info();
    return {};
  }
  if (g_overlay != Overlay::none) return touch_overlay(x, y);
  if (kStripClock.contains(x, y)) {
    press(kStripClock, g_strip_clock);
    return {ActionKind::open_clock, 0};
  }
  return y >= kPageY ? touch_page(x, y) : Action{};
}

void leave() {
  if (g_active) M5.Display.clearScrollRect();
  g_active = false;
  g_overlay = Overlay::none;
  g_world.release();
}

bool active() { return g_active; }
Tab tab() { return g_tab; }
uint32_t tune_step_hz() { return tuning::kStepsHz[g_tune_step]; }
const Snapshot& snapshot() { return g_snapshot; }
void set_header_hook(void (*draw_controls)()) { g_header_hook = draw_controls; }
void set_heard_lookup(HeardLookup lookup) { g_heard_lookup = lookup; }

void select_tab(Tab next) {
  if (g_active && next < Tab::count && next != g_tab) show_tab(next);
}

bool open_decode_item(size_t one_based) {
  if (!g_active || one_based == 0 || (g_tab != Tab::decodes && g_tab != Tab::map && g_tab != Tab::heard)) return false;
  const Decode* d = decode_newest(g_snapshot, one_based - 1);
  if (d == nullptr || !d->callsign[0]) return false;
  open_station_popup(d->callsign);
  return g_overlay == Overlay::station;
}

// Called from the main loop between full updates: new waterfall rows arrive without waiting for the next snapshot.
void pump_waterfall(uint32_t sequence) {
  if (!g_active || g_overlay != Overlay::none || g_tab != Tab::live || live_state() < LiveState::listening) return;
  g_snapshot.wf_sequence = sequence;
  paced_waterfall_step();
}

bool dashboard_self_check() {
  return kTabCount == 6 && band_count() >= 10 && band_count() <= 12 && kAudioLowHz < kAudioHighHz &&
         orcsdr::ft8::self_check() && hunter_self_check() && kTunePlus10.y + kTunePlus10.h < kTuneClose.y;
}

}  // namespace orcsdr::ft8

// Dead Air for the CoreP4X 480x480 panel: the same tabs, readings, controls, overlays and help as dead_air_dashboard.cpp
// (1280x720) behind the same API, laid out by dead_air_compact_layout.hpp. Every number comes from the app's Snapshot and
// event journal. The view is split over this file (state, widgets, touch) and three parts it includes:
//   dead_air_scope_compact.inc     Spectrum, band map, Audio, the orb
//   dead_air_pages_compact.inc     Overview, Environment, Events, Review
//   dead_air_overlays_compact.inc  scrub, control run, session card, VEIL-26, help
#include "dead_air_dashboard.hpp"

#include "compact_ui.hpp"
#include "dashboard_audio_control.hpp"
#include "dead_air_bandplan.hpp"
#include "dead_air_compact_layout.hpp"
#include "dead_air_envhistory.hpp"
#include "dead_air_format.hpp"
#include "dead_air_fx.hpp"
#include "dead_air_info.hpp"
#include "dead_air_palette.hpp"
#include "dead_air_sweep.hpp"
#include "redraw_guard.hpp"
#include "screen_controller.hpp"

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace orcsdr::dead_air {
namespace {

using namespace layout;
using cui::Font;
using cui::kBody;
using cui::kSmall;
using cui::kTitle;
using cui::tab_at;
using ui::RedrawGuard;
using ui::Signature;

// The 1280x720 screen's colours.
constexpr uint16_t kBg = TFT_BLACK, kPanel = 0x0841, kEdge = 0x2945, kGreen = 0x07e0, kCyan = 0x2e7f, kViolet = 0xa15f,
                   kMuted = 0x8c71, kYellow = 0xffe0, kRed = 0xf800, kOrange = 0xfd20;
constexpr const char* kTabNames[kPages] = {"Overview", "Spectrum", "Audio", "Environ.", "Events", "Review"};
static_assert(static_cast<int>(Page::count) == kPages);

constexpr size_t kGuards = 96, kLiveGuards = 8;
constexpr uint32_t kPressMs = 150;

// What the 1280x720 page shows side by side and this panel shows one at a time.
enum class Sub : uint8_t { none, event_detail, detection, archive };

struct Work {   // PSRAM, allocated on the first entry
  Snapshot snap;
  RedrawGuard guard[kGuards];       // one per widget, in drawing order
  RedrawGuard live[kLiveGuards];    // widgets the live spectrum and audio frames own
  uint16_t lut[viz::kLutSize];
  viz::Trail trail;
  uint16_t row[W];
  char entry[400];                  // one help entry while it is wrapped
  int16_t xs[kTracePoints], ys[kTracePoints], ts[kTracePoints];
};
Work* g = nullptr;
EventModel* g_events = nullptr;
M5Canvas* g_plot = nullptr;         // PSRAM, W x kAudioPlot.h: every chart is composed here and pushed in one piece
M5Canvas* g_orb = nullptr;
M5Canvas* g_beacon = nullptr;
Fx g_fx;
PaintStats g_stats{};

bool g_active = false;
Page g_page = Page::overview;
Overlay g_overlay = Overlay::none;
Sub g_sub = Sub::none;
bool g_info_open = false;
size_t g_info_page = 0, g_info_pages = 1;
bool g_map_pref = true;             // show the sweep's band map instead of the live waterfall, when a map exists
bool g_prev_sweeping = false;
int g_scrub_cursor = -1;            // sample the owner tapped in the scrub view (-1 = the event itself)
int g_env_window = -1;              // -1: the smallest window that holds everything recorded so far
int g_env_cursor = -1, g_env_cursor_win = -1;
bool g_ev_has_sel = false;
uint32_t g_ev_sel_seq = 0, g_ev_total = 0;
size_t g_ev_offset = 0;

bool g_full = false;                // this paint also draws the static parts
size_t g_slot = 0;                  // next widget guard
uint32_t g_structure = 0;           // which widgets the page consists of; a change repaints the page
bool g_stale = false;               // an update arrived while the volume tray owned the screen
Rect g_press{};                     // the button being shown as pressed
uint32_t g_press_ms = 0;
bool g_fx_dirty = true;
uint32_t g_fx_last_ms = 0;
uint32_t g_row_ms = 0, g_frame_ms = 0, g_epoch = 0, g_peak_ms = 0, g_audio_ms = 0;
bool g_have_epoch = false, g_was_live = false;
int g_audio_state = -1;             // 0 = notice shown, 1 = live envelope drawn

bool may_paint() {   // also false while the volume tray is open over the page
  return g_active && g != nullptr && screens::owns(screens::Id::dead_air) && screens::may_draw(screens::Id::dead_air);
}
uint32_t elapsed_us(int64_t since) { return static_cast<uint32_t>(esp_timer_get_time() - since); }
uint16_t plot_bg() { return viz::rgb565(6, 3, 18); }
uint16_t plot_grid() { return viz::rgb565(34, 18, 66); }

// ---- Widgets: each is repainted only when what it shows changed ----
bool changed(const Signature& s) {
  if (g_slot >= kGuards) return true;
  if (!g->guard[g_slot++].changed(s)) return false;
  ++g_stats.rects;
  return true;
}
Signature sig(const Rect& r) { return Signature().add(r.x).add(r.y).add(r.w).add(r.h); }
int tenths(float v) { return std::isfinite(v) ? static_cast<int>(std::lround(v * 10.0f)) : INT32_MIN; }

int text_width(const char* value, const Font* font) {
  M5.Display.setFont(font);
  M5.Display.setTextSize(1);
  const int w = M5.Display.textWidth(value);
  M5.Display.setFont(nullptr);
  return w;
}
const Font* fitting(const char* value, int width, const Font* font) {   // a smaller font rather than a value cut short
  if (font == kTitle && text_width(value, font) > width) font = kBody;
  return font == kSmall || text_width(value, font) <= width ? font : kSmall;
}
void put_text(const Rect& r, const char* value, uint16_t color, const Font* font, uint16_t bg, textdatum_t datum) {
  cui::clear(r, bg);
  if (!value[0]) return;
  const int x = datum == middle_left ? r.x : datum == middle_right ? r.x + r.w : r.cx();
  cui::text_fit(value, x, r.cy(), r.w, color, fitting(value, r.w, font), datum);
}
void line(const Rect& r, const char* value, uint16_t color = TFT_WHITE, const Font* font = kSmall, uint16_t bg = kBg,
          textdatum_t datum = middle_left) {
  if (changed(sig(r).add(value).add(color))) put_text(r, value, color, font, bg, datum);
}
// Left-aligned word wrap; `line_h` apart, as many lines as the rect holds.
void paragraph(const Rect& r, const char* value, uint16_t color, int line_h = 15, const Font* font = kSmall) {
  if (!changed(sig(r).add(value).add(color))) return;
  cui::clear(r);
  const char* p = value;
  for (int y = r.y; *p && y + line_h <= r.y + r.h; y += line_h) {
    while (*p == ' ') ++p;
    char out[128];
    size_t take = 0;
    for (size_t n = 0; n + 1 < sizeof(out); ++n) {
      if (p[n] == '\0' || p[n] == ' ') {
        memcpy(out, p, n);
        out[n] = '\0';
        if (take && text_width(out, font) > r.w) break;
        take = n;
        if (p[n] == '\0') break;
      }
    }
    if (take == 0) take = std::min(strlen(p), sizeof(out) - 1);
    memcpy(out, p, take);
    out[take] = '\0';
    cui::text_fit(out, r.x, y + line_h / 2, r.w, color, font);
    p += take;
  }
}
void box(const Rect& r, uint16_t border = kEdge) {   // static: drawn with the page
  if (!g_full) return;
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, border);
}
bool pressed(const Rect& r) { return g_press.w != 0 && g_press.x == r.x && g_press.y == r.y && g_press.w == r.w; }
void draw_button(const Rect& r, const char* title, const char* value, uint16_t accent, bool enabled, uint16_t text_color,
                 bool down) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, down ? 0x1264 : kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, enabled ? accent : kEdge);
  if (down) M5.Display.drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 7, accent);
  const uint16_t color = enabled ? text_color : kMuted;
  if (value) {
    cui::text_fit(title, r.cx(), r.y + 13, r.w - 10, kMuted, kSmall, middle_center);
    cui::text_fit(value, r.cx(), r.y + r.h - 15, r.w - 10, color, fitting(value, r.w - 10, kBody), middle_center);
  } else {
    cui::text_fit(title, r.cx(), r.cy(), r.w - 6, color, fitting(title, r.w - 10, kBody), middle_center);
  }
}
// `value` makes it a two-line button: a name over the current setting.
void button(const Rect& r, const char* title, uint16_t accent, bool enabled = true, const char* value = nullptr,
            uint16_t text_color = TFT_WHITE) {
  const bool down = pressed(r);
  if (changed(sig(r).add(title).add(value).add(accent).add(enabled).add(text_color).add(down)))
    draw_button(r, title, value, accent, enabled, text_color, down);
}
bool tapped(const Rect& r, int x, int y) {
  if (!r.contains(x, y)) return false;
  g_press = r;
  g_press_ms = millis();
  return true;
}

// ---- Charts: composed off-screen, pushed as one image ----
M5Canvas* make_canvas(int w, int h) {
  M5Canvas* c = new (std::nothrow) M5Canvas(&M5.Display);
  if (c == nullptr) return nullptr;
  c->setColorDepth(16);
  c->setPsram(true);
  if (!c->createSprite(w, h)) {
    delete c;
    return nullptr;
  }
  return c;
}
M5Canvas* begin_plot(const Rect& r) {   // nullptr without memory: the chart keeps its frame and its text
  if (g_plot == nullptr) return nullptr;
  g_plot->fillRect(0, 0, r.w, r.h, plot_bg());
  return g_plot;
}
void push_plot(const Rect& r) {
  g_plot->drawRect(0, 0, r.w, r.h, plot_grid());
  M5.Display.setClipRect(r.x, r.y, r.w, r.h);
  g_plot->pushSprite(r.x, r.y);
  M5.Display.clearClipRect();
  g_stats.pixels += static_cast<uint32_t>(r.w * r.h);
}
void plot_text(M5Canvas& c, const char* value, int x, int y, uint16_t color, textdatum_t datum = middle_left) {
  c.setFont(kSmall);
  c.setTextSize(1);
  c.setTextDatum(datum);
  c.setTextColor(color);
  c.drawString(value, x, y);
}
void dashed_hline(M5Canvas& c, int x, int y, int w, uint16_t color) {
  for (int i = 0; i < w; i += 10) c.drawFastHLine(x + i, y, std::min(5, w - i), color);
}

// ---- Shared by several pages ----
const char* sensitivity_name(Sensitivity s) {
  return s == Sensitivity::quiet ? "QUIET" : s == Sensitivity::sensitive ? "SENSITIVE" : "STANDARD";
}
const char* recorder_text(RecorderState state) {
  switch (state) {
    case RecorderState::starting: return "STARTING";
    case RecorderState::active: return "SAVING TO SD";
    case RecorderState::failed: return "SD FAILED";
    case RecorderState::stopped: return "STOPPED";
    default: return "NO SD / OFF";
  }
}
uint16_t recorder_color(RecorderState state) {
  switch (state) {
    case RecorderState::active: return kGreen;
    case RecorderState::starting: return kYellow;
    case RecorderState::failed: return kRed;
    default: return kMuted;
  }
}
// "NAME  value" with the 1280x720 rules: "--" unless the reading is current, and STALE beside it when it is old.
void reading(const Rect& r, const char* name, const Reading& value, const char* format, int name_w, uint16_t bg,
             const Font* font = kBody) {
  char out[32] = "--";
  const Status state = reading_status(value);
  if (state == Status::current) snprintf(out, sizeof(out), format, static_cast<double>(value.value));
  else if (state == Status::stale) strlcpy(out, "-- STALE", sizeof(out));
  line({r.x, r.y, name_w, r.h}, name, kMuted, kSmall, bg);
  line({r.x + name_w, r.y, r.w - name_w, r.h}, out,
       state == Status::current ? TFT_WHITE : state == Status::stale ? kYellow : kMuted, font, bg);
}
// "  FM broadcast (typical)" after a frequency, or nothing when no receiver was tuned. Allocations differ by country.
const char* band_suffix(uint32_t hz, char* out, size_t capacity) {
  out[0] = 0;
  if (hz) snprintf(out, capacity, "  %s%s", band_name(hz), band_for(hz) ? " (typical)" : "");
  return out;
}
const Event* ev_find(uint32_t sequence) {
  for (size_t i = 0; g_events && i < g_events->count(); ++i) {
    const Event* e = g_events->newest(i);
    if (e && e->sequence == sequence) return e;
  }
  return nullptr;
}
bool event_has_clip(uint32_t sequence) {
  for (uint8_t i = 0; i < g->snap.clip_event_seq_count && i < 16; ++i)
    if (g->snap.clip_event_seqs[i] == sequence) return true;
  return false;
}
// Index into the snapshot's clip list of a clip that covers this event; a radio clip is preferred to a microphone one.
int clip_for_event(uint32_t sequence) {
  int found = -1;
  for (uint8_t i = 0; i < g->snap.clip_count && i < kClipInfoCount; ++i) {
    const ClipInfo& c = g->snap.clips[i];
    for (uint8_t k = 0; k < c.seq_count && k < kClipInfoSeqs; ++k) {
      if (c.event_seqs[k] != sequence) continue;
      if (!c.mic) return i;
      if (found < 0) found = i;
    }
  }
  return found;
}
void frame(const char* title, const char* second, const char* close = "CLOSE") {   // sub-pages and overlays
  line(kFrameTitle, title, kCyan, kBody);
  line(kFrameSub, second, kMuted);
  button(kClose, close, kCyan);
}
void sanitize_snapshot() {
  Snapshot& s = g->snap;
  if (!s.environment_sensor_attached) {   // a disconnected module may leave cached readings: never render those live
    s.temperature_c = {};
    s.humidity_rh = {};
    s.pressure_hpa = {};
  }
  if (!s.receiver_ready) {
    s.rf_level_dbfs = {};
    s.spectrum_valid = false;
  }
  if (!s.audio_available) {
    s.audio_level_dbfs = {};
    s.audio_envelope_valid = false;
  }
}

// Defined with paint() below; the parts use them from their touch handlers.
void go(Page page, Overlay overlay = Overlay::none, Sub sub = Sub::none);
void paint_again();
Action close_overlay();

#include "dead_air_scope_compact.inc"
#include "dead_air_pages_compact.inc"
#include "dead_air_overlays_compact.inc"

// ---- Painting ----
// The set of widgets on screen. Values repaint in place; a change here clears the content and draws the page again.
uint32_t structure() {
  const Snapshot& s = g->snap;
  Signature k;
  k.add(static_cast<uint8_t>(g_page)).add(static_cast<uint8_t>(g_overlay)).add(static_cast<uint8_t>(g_sub)).add(g_info_open);
  if (g_info_open) return k.add(g_info_page).value();
  switch (g_overlay) {
    case Overlay::scrub: return k.add(s.scrub.found).value();
    case Overlay::veil:
      return k.add(s.veil.inspect_seq != 0).add(veil_frame().valid).add(static_cast<uint8_t>(s.veil.alphabet)).value();
    case Overlay::none: break;
    default: return k.value();
  }
  if (g_page == Page::spectrum) k.add(s.map.count > 0).add(map_shown());
  if (g_page == Page::review) k.add(s.clip_count);
  if (g_page == Page::events) {
    const Event* e = g_sub == Sub::event_detail ? ev_detail() : nullptr;
    k.add(g_events ? g_events->count() : 0).add(e ? static_cast<int>(e->kind) : -1);
  }
  return k.value();
}

// Header extras: the help mark beside the title and the state of the optional microphone, blank while it is off.
void header_extras() {
  const uint8_t m = g->snap.mic_state;
  if (changed(Signature().add(g_info_open))) {
    const uint16_t color = g_info_open ? kGreen : kCyan;
    M5.Display.fillCircle(kInfoIcon.cx(), kInfoIcon.cy(), 9, kPanel);
    M5.Display.drawCircle(kInfoIcon.cx(), kInfoIcon.cy(), 9, color);
    cui::text("i", kInfoIcon.cx() + 1, kInfoIcon.cy(), color, kSmall);
  }
  if (changed(Signature().add(m))) {   // red filled: listening; yellow outline: paused (speaker on); red outline: failed
    const uint16_t color = m == 2 ? kYellow : kRed;
    cui::clear(kMic);
    cui::clear(kMicStrip, m ? color : kBg);
    if (m) {
      if (m == 1) M5.Display.fillRoundRect(kMic.x, kMic.y, kMic.w, kMic.h, 5, color);
      M5.Display.drawRoundRect(kMic.x, kMic.y, kMic.w, kMic.h, 5, color);
      cui::text(m == 3 ? "MIC!" : "MIC", kMic.cx(), kMic.cy(), m == 1 ? TFT_WHITE : color, kSmall);
    }
  }
}

void paint(bool full = false) {
  const int64_t started = esp_timer_get_time();
  if (g_page == Page::events) ev_sync();
  if (g_env_cursor >= 0 && g_env_cursor_win != env_window_index()) g_env_cursor = -1;   // it named another moment
  const uint32_t structure_now = structure();
  g_full = full || structure_now != g_structure;
  g_structure = structure_now;
  g_slot = 0;
  g_stats.rects = g_stats.pixels = 0;
  M5.Display.startWrite();
  if (g_full) {
    M5.Display.clearScrollRect();
    cui::clear({0, cui::kHeaderH, 480, cui::kTabsY - cui::kHeaderH});
    for (auto& guard : g->guard) guard.invalidate();
    for (auto& guard : g->live) guard.invalidate();
    g_audio_state = -1;
    g_peak_ms = g_audio_ms = 0;
    g_fx_dirty = true;
    ++g_stats.whole_pushes;
  } else {
    ++g_stats.partial_pushes;
  }
  header_extras();
  if (changed(Signature().add(static_cast<uint8_t>(g_page)))) cui::tabs(kTabNames, kPages, static_cast<int>(g_page));
  if (g_info_open) help();
  else if (g_overlay == Overlay::scrub) scrub();
  else if (g_overlay == Overlay::control) control();
  else if (g_overlay == Overlay::session) session();
  else if (g_overlay == Overlay::veil) veil();
  else
    switch (g_page) {
      case Page::overview: overview(); break;
      case Page::spectrum: spectrum(); break;
      case Page::audio: audio(); break;
      case Page::environment: environment(); break;
      case Page::events: events(); break;
      case Page::review: review(); break;
      default: break;
    }
  M5.Display.endWrite();
  g_stats.push_us = elapsed_us(started);
  g_stats.push_us_max = std::max(g_stats.push_us_max, g_stats.push_us);
}

void chrome() {
  M5.Display.clearScrollRect();
  // The volume tray belongs to main.cpp, which draws it over any dashboard; here it is always closed.
  cui::dashboard_header("DEAD AIR", audio_header::Control{}, 0, g->snap.sound_enabled, g->snap.battery_percent);
}

void paint_again() { paint(); }

void go(Page page, Overlay overlay, Sub sub) {   // another view replaces this one
  g_page = page;
  g_overlay = overlay;
  g_sub = sub;
  g_scrub_cursor = -1;
  g_press = {};
  paint(true);
}
Action close_overlay() {
  const Overlay closed = g_overlay;
  go(g_page, Overlay::none, g_sub);
  if (closed == Overlay::scrub) return {ActionKind::scrub_close, 0};
  if (closed == Overlay::veil) return {ActionKind::veil_close, 0};
  return {};
}

void help_touch(int x, int y) {
  if (tapped(cell(kInfoButtons, 0, 4), x, y)) {
    if (g_info_page > 0) --g_info_page;
  } else if (tapped(cell(kInfoButtons, 2, 4), x, y)) {
    if (g_info_page + 1 < g_info_pages) ++g_info_page;
  } else if (cell(kInfoButtons, 3, 4).contains(x, y) || y >= cui::kTabsY || y < cui::kHeaderH) {
    g_info_open = false;
    g_press = {};
    paint(true);
  }
}

Action touch(int x, int y, uint32_t now_ms) {
  if (audio_header::home_hit(x, y)) return {ActionKind::close};
  if (kInfoTap.contains(x, y)) {   // works on every tab and toggles the help
    g_info_open = !g_info_open;
    g_info_page = 0;
    g_press = {};
    paint(true);
    return {};
  }
  if (g_info_open) {
    help_touch(x, y);
    return {};
  }
  if (audio_header::mute_hit(x, y)) return {ActionKind::toggle_mute};
  if (audio_header::settings_hit(x, y)) return {ActionKind::open_settings};
  if (const int next = tab_at(x, y, kPages); next >= 0) {
    // A tap on the current page's tab dismisses the open overlay, like its CLOSE button, or the open sub-page.
    if (next != static_cast<int>(g_page)) go(static_cast<Page>(next));
    else if (g_overlay != Overlay::none) return close_overlay();
    else if (g_sub != Sub::none) go(g_page);
    return {};
  }
  if (g_overlay != Overlay::none) return overlay_touch(x, y);   // nothing under an overlay can be tapped
  switch (g_page) {
    case Page::overview: return overview_touch(x, y);
    case Page::spectrum: return spectrum_touch(x, y);
    case Page::environment: environment_touch(x, y); return {};
    case Page::events: return events_touch(x, y, now_ms);
    case Page::review: return review_touch(x, y);
    default: return {};
  }
}

void release(M5Canvas*& c) {
  if (c == nullptr) return;
  c->deleteSprite();
  delete c;
  c = nullptr;
}

}  // namespace

void attach_events(EventModel* events) { g_events = events; }

void enter(const Snapshot& snapshot) {
  if (!screens::is_active(screens::Id::dead_air)) return;
  if (g == nullptr) {
    void* memory = heap_caps_malloc(sizeof(Work), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == nullptr) return;
    g = new (memory) Work();
    viz::build_lut(g->lut);
  }
  if (g_plot == nullptr) g_plot = make_canvas(W, kAudioPlot.h);
  if (g_orb == nullptr) g_orb = make_canvas(kOrb.w, kOrb.h);
  if (g_beacon == nullptr) g_beacon = make_canvas(kBeacon.w, kBeacon.h);
  g->snap = snapshot;
  sanitize_snapshot();
  g_page = Page::overview;
  g_overlay = Overlay::none;
  g_sub = Sub::none;
  g_info_open = false;
  g_scrub_cursor = g_env_window = g_env_cursor = g_env_cursor_win = -1;
  g_map_pref = true;
  g_prev_sweeping = g_have_epoch = g_was_live = g_stale = false;
  g_row_ms = g_frame_ms = 0;
  g->trail.reset();
  g_press = {};
  g_fx.reset();
  ev_reset();
  g_active = true;
  chrome();
  paint(true);
}

void update(const Snapshot& snapshot) {
  if (!g_active || g == nullptr || !screens::owns(screens::Id::dead_air) || snapshot.revision == g->snap.revision) return;
  const int battery = g->snap.battery_percent;
  const bool sound = g->snap.sound_enabled;
  const uint8_t mic = g->snap.mic_state;
  g->snap = snapshot;
  sanitize_snapshot();
  const bool live = g->snap.receiver_ready && g->snap.spectrum_valid;
  const bool lost = g_was_live && !live;
  g_was_live = live;
  if (g->snap.sweeping && !g_prev_sweeping) g_map_pref = true;   // a new sweep shows its map as it fills in
  g_prev_sweeping = g->snap.sweeping;
  if (!may_paint()) {
    g_stale = true;   // the volume tray is open: painted when it closes
    return;
  }
  cui::dashboard_header_update(battery, snapshot.battery_percent, sound, snapshot.sound_enabled);
  if (mic != snapshot.mic_state) g_fx_dirty = true;
  paint();
  if (lost && spectrum_visible()) idle_trace();   // the trace goes, the waterfall history stays
}

void leave() {
  if (g_active) M5.Display.clearScrollRect();
  g_active = false;
  g_info_open = false;
  g_overlay = Overlay::none;
  release(g_plot);
  release(g_orb);
  release(g_beacon);
}

bool active() { return g_active; }
PaintStats paint_stats() { return g_stats; }
Page page() { return g_page; }
Overlay overlay() { return g_overlay; }

void fx_event(const Event& event, uint32_t now_ms) {
  FxKind kind = FxKind::none;
  if (event.kind == Kind::rf_rise) kind = FxKind::rf;
  else if (event.kind == Kind::audio_burst) kind = FxKind::audio;
  else if (event.kind == Kind::manual_marker) kind = FxKind::mark;
  g_fx.trigger(kind, event.value - event.reference, event.sequence, now_ms);
}
void fx_idle(bool live, float proximity) {
  if (g_fx.live() != live) g_fx_dirty = true;   // losing the receiver dims the orb even when nothing else changed
  g_fx.set_idle(live, proximity);
}

// Runs on every UI tick, so it also ends a button's pressed look and catches up after the volume tray closed.
bool draw_fx(uint32_t now_ms) {
  if (!may_paint()) return false;
  const bool released = g_press.w != 0 && now_ms - g_press_ms >= kPressMs;
  if (released) g_press = {};
  if (g_stale) {   // the header too: the battery or the speaker may have changed meanwhile
    g_stale = false;
    chrome();
    paint(true);
  } else if (released) {
    paint();
  }
  return draw_orbs(now_ms);
}

bool draw_spectrum_frame(const float* dbfs, size_t count, uint32_t epoch, uint32_t now_ms) {
  if (!may_paint() || !spectrum_visible() || dbfs == nullptr || count < 2) return false;
  const int64_t started = esp_timer_get_time();
  live_spectrum(dbfs, std::min(count, kTracePoints), epoch, now_ms);
  g_stats.frame_us = elapsed_us(started);
  g_stats.frame_us_max = std::max(g_stats.frame_us_max, g_stats.frame_us);
  ++g_stats.frames;
  return true;
}

bool draw_audio_frame(const AudioView& view, uint32_t now_ms) {
  if (!may_paint() || g_info_open || g_page != Page::audio || g_overlay != Overlay::none) return false;
  const int64_t started = esp_timer_get_time();
  live_audio(view, now_ms);
  g_stats.frame_us = elapsed_us(started);
  g_stats.frame_us_max = std::max(g_stats.frame_us_max, g_stats.frame_us);
  ++g_stats.frames;
  return true;
}

Action handle_touch(int32_t x, int32_t y, uint32_t now_ms) {
  if (!may_paint()) return {};
  const Action action = touch(x, y, now_ms);
  if (g_press.w != 0) paint();   // show the press at once; draw_fx() releases it
  return action;
}

bool self_check() {
  return static_cast<int>(Page::count) == kPages && kFrameTitle.x + kFrameTitle.w <= kClose.x &&
         event_row(kEventRows - 1).y + event_row(0).h <= kEventNav.y && kEventNav.y + kEventNav.h <= cui::kTabsY &&
         kBeacon.x + kBeacon.w <= 240 && info_line(kInfoLines - 1).y + info_line(0).h <= kInfoButtons.y;
}

}  // namespace orcsdr::dead_air

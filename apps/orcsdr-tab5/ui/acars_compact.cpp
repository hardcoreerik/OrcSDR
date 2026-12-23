// 480x480 ACARS dashboard (CoreP4X). The model and the Controller are the 1280x720 screen's own: a tap here is handed to
// Controller::touch() at the matching Tab5 control, so there is one set of rules. This file keeps only what a smaller panel
// adds: which sub-page is open and which part of a list is on screen.
#include "acars_compact_view.hpp"

#include <M5Unified.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "acars_compact_layout.hpp"
#include "acars_demo_data.hpp"
#include "acars_interpret.hpp"
#include "compact_ui.hpp"
#include "dashboard_audio_control.hpp"
#include "redraw_guard.hpp"

namespace orcsdr::acars_dashboard_compact {
namespace {

using namespace acars_ui;
using namespace acars_compact_layout;
namespace tab5 = acars_ui::layout;
using cui::kBody;
using cui::kSmall;
using cui::kTitle;
using ui::RedrawGuard;
using ui::Signature;

// The ACARS dashboard's own colours (acars_dashboard.cpp).
constexpr uint16_t kBg = TFT_BLACK, kPanel = 0x0861, kSelected = 0x08a4, kBorder = 0x2350, kCyan = 0x04ff, kGreen = 0x6fe8,
                   kAmber = 0xfd20, kRed = 0xf800, kMuted = 0x9cf3, kDim = 0x4a69;

Model* g_model = nullptr;
Controller* g_ui = nullptr;
HeaderHook g_header = nullptr;
bool (*g_overlay_open)() = nullptr;
bool g_active = false;

enum DetailPage : uint8_t { decoded_page, raw_page, fields_page };
struct Pages {
  bool live_status = false;       // LIVE: status cards instead of the list
  bool recent = false;            // AIRCRAFT: the selected aircraft's messages
  bool channel_status = false;    // CHANNELS: the requested channel instead of the presets
  bool summary = false;           // ACTIVITY: decode summary instead of the counters
  bool filters = false;           // ARCHIVE: filters instead of the list
  size_t live_row = 0;            // first row shown of the snapshot's message window (it holds more than fit)
  size_t aircraft_row = 0;
  size_t archive_offset = 0;
  DetailPage detail = decoded_page;
};
Pages g_pages;
bool g_dirty = false;             // a sub-page or list position changed: not visible in the model's or controller's revision
uint32_t g_drawn_ui = 0, g_drawn_snapshot = 0, g_drawn_bits = 0, g_last_draw_ms = 0, g_drawn_page = 0;
PaintStats g_paint{};

// ---- guarded widgets. Every page calls the same widgets in the same order for as long as page_key() is unchanged, so the
// call order identifies a widget; a new key clears the page and invalidates them all.
constexpr size_t kSlots = 40;
RedrawGuard g_guards[kSlots];
RedrawGuard g_context_guards[2], g_tabs_guard;
size_t g_slot = 0;

bool due(const Signature& signature) {
  const size_t slot = g_slot++;
  if (slot < kSlots && !g_guards[slot].changed(signature)) return false;
  ++g_paint.rects;
  return true;
}

void card(const Rect& r, uint16_t border = kBorder) {
  if (!due(Signature().add(border))) return;
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 10, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 10, border);
}

int text_width(const char* value, const cui::Font* font) {
  M5.Display.setFont(font);
  M5.Display.setTextSize(1);
  const int width = M5.Display.textWidth(value);
  M5.Display.setFont(nullptr);
  return width;
}

// The larger of the body and small fonts that shows `value` whole in `width`.
const cui::Font* font_for(const char* value, int width) { return text_width(value, kBody) <= width ? kBody : kSmall; }

void button(const Rect& r, const char* label, bool selected = false, bool enabled = true) {
  if (!due(Signature().add(label).add(selected).add(enabled))) return;
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, selected ? kSelected : kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, enabled ? (selected ? kGreen : kCyan) : kDim);
  cui::text_fit(label, r.cx(), r.cy(), r.w - 10, enabled ? (selected ? kGreen : TFT_WHITE) : kMuted,
                font_for(label, r.w - 10), middle_center);
}

void line(const Rect& r, const char* value, uint16_t color, const cui::Font* font = kBody, textdatum_t datum = middle_left,
          uint16_t background = kBg) {
  if (!due(Signature().add(value).add(color))) return;
  cui::clear(r, background);
  const int x = datum == middle_left ? r.x : datum == middle_right ? r.x + r.w : r.cx();
  cui::text_fit(value, x, r.cy(), r.w, color, font, datum);
}

// A name on the left and its value on the right, on a card.
void pair(const Rect& r, const char* name, const char* value, uint16_t color = TFT_WHITE) {
  if (!due(Signature().add(value).add(color))) return;
  cui::clear(r, kPanel);
  cui::text(name, r.x, r.cy(), kMuted, kSmall, middle_left);
  const int room = r.w - text_width(name, kSmall) - 10;
  cui::text_fit(value, r.x + r.w, r.cy(), room, color, font_for(value, room), middle_right);
}

// Word-wrapped, left-aligned text. Returns the lines used; the caller has cleared the area.
int paragraph(const char* s, int x, int y, int width, int line_h, int max_lines, uint16_t color, const cui::Font* font) {
  int used = 0;
  while (*s == ' ') ++s;
  while (*s && used < max_lines) {
    char out[96];
    size_t n = 0, space = 0;
    M5.Display.setFont(font);
    M5.Display.setTextSize(1);
    for (; s[n] && n + 1 < sizeof(out); ++n) {
      out[n] = s[n];
      out[n + 1] = '\0';
      if (M5.Display.textWidth(out) > width) break;
      if (s[n] == ' ') space = n;
    }
    M5.Display.setFont(nullptr);
    if (s[n] && space) n = space;
    n = std::max<size_t>(n, 1);
    const bool last = used + 1 == max_lines;
    if (last) std::snprintf(out, sizeof(out), "%s", s);        // text_fit ends it in ".." when text is left over
    else out[n] = '\0';
    cui::text_fit(out, x, y + used * line_h, width, color, font);
    ++used;
    s += n;
    while (*s == ' ') ++s;
  }
  return used;
}

// ---- formatting, worded as on the 1280x720 screen
void fmt_mhz(char* out, size_t n, uint32_t hz) {
  std::snprintf(out, n, "%u.%03u", static_cast<unsigned>(hz / 1000000u), static_cast<unsigned>((hz / 1000u) % 1000u));
}

void fmt_time(char* out, size_t n, bool valid, uint32_t utc, uint32_t uptime_ms) {
  const uint32_t s = uptime_ms / 1000u;
  if (valid)
    std::snprintf(out, n, "%02u:%02u:%02u", static_cast<unsigned>((utc / 3600u) % 24u),
                  static_cast<unsigned>((utc / 60u) % 60u), static_cast<unsigned>(utc % 60u));
  else
    std::snprintf(out, n, "+%u:%02u", static_cast<unsigned>(std::min<uint32_t>(s / 60u, 9999u)), static_cast<unsigned>(s % 60u));
}

const char* receiver_text(ReceiverState s) {
  switch (s) {
    case ReceiverState::disconnected: return "RECEIVER FEED NOT CONNECTED";
    case ReceiverState::unavailable: return "RECEIVER UNAVAILABLE";
    case ReceiverState::paused: return "RECEIVER PAUSED";
    case ReceiverState::running: return "RECEIVER RUNNING";
    default: return "RECEIVER ERROR";
  }
}
const char* receiver_short(ReceiverState s) {
  return s == ReceiverState::disconnected ? "NOT CONNECTED" : receiver_text(s) + sizeof("RECEIVER");
}
uint16_t receiver_color(ReceiverState s) {
  return s == ReceiverState::running ? kGreen : s == ReceiverState::error ? kRed : s == ReceiverState::paused ? kAmber : kMuted;
}
const char* tune_text(const Snapshot& s) {
  switch (s.tune) {
    case TuneStatus::pending: return "TUNE REQUEST PENDING";
    case TuneStatus::tuned: return "TUNED";
    case TuneStatus::failed: return "TUNE FAILED";
    default: return "NOT TUNED - NO RECEIVER RUNTIME";
  }
}

// Taps the matching control of the 1280x720 screen: the Controller decides what it does.
Action press(const tab5::Rect& r) { return g_ui->touch(r.x + r.w / 2, r.y + r.h / 2, *g_model); }

// ---- lists
struct MessageColumns {
  bool tail = true, flight = true, frequency = true, crc_ok = true;
  bool interpreted = true;        // the second line may show the interpreted summary instead of the raw text
};

// Line 1: time, tail, flight, label, MHz, integrity. Line 2: the summary (cyan) or the text as received.
void message_row(const Rect& r, int index, const MessageRecord* m, bool highlight, const MessageColumns& show) {
  Signature signature;
  if (m) signature.add(m->seq).add(static_cast<int>(m->source)).add(highlight);
  if (!due(signature)) return;
  if (!m) { cui::clear(r); return; }
  cui::clear({r.x, r.y + 1, r.w, r.h - 2}, index % 2 ? kPanel : kBg);
  const bool fix = m->integrity == Integrity::crc_corrected && highlight;
  if (fix) M5.Display.fillRect(r.x, r.y + 2, 4, r.h - 4, kAmber);
  const int y1 = r.y + 13, y2 = r.y + 32;
  char value[24];
  fmt_time(value, sizeof(value), m->time_valid, m->utc_epoch, m->uptime_ms);
  cui::text(value, r.x + 8, y1, m->time_valid ? TFT_WHITE : kMuted, kSmall, middle_left);
  const char* tail = m->tail[0] ? m->tail : "UNKNOWN";
  if (show.tail) cui::text_fit(tail, r.x + 80, y1, 92, m->tail[0] ? kCyan : kMuted, font_for(tail, 92));
  if (show.flight) cui::text_fit(m->flight[0] ? m->flight : "--", r.x + 176, y1, 84, m->flight[0] ? TFT_WHITE : kMuted);
  cui::text_fit(m->label[0] ? m->label : "--", r.x + (show.tail ? 264 : 80), y1, 40, TFT_WHITE);
  if (show.frequency) {
    fmt_mhz(value, sizeof(value), m->frequency_hz);
    cui::text(m->frequency_hz ? value : "--", r.x + 312, y1, kMuted, kSmall, middle_left);
  }
  if (fix) std::snprintf(value, sizeof(value), "FIX %u", m->corrected_bits);
  if (fix || show.crc_ok) cui::text(fix ? value : "CRC OK", r.x + r.w - 6, y1, fix ? kAmber : kGreen, kSmall, middle_right);
  Interpretation interp;
  const bool summary = show.interpreted && !m->has_interpretation && interpret(*m, interp) &&
                       (interp.decoded || !m->has_text) && interp.summary[0];
  cui::text_fit(summary ? interp.summary : m->has_text ? m->preview : "(no text)", r.x + 8, y2, r.w - 16,
                summary ? kCyan : m->has_text && show.interpreted ? TFT_WHITE : kMuted);
}

// Text in the middle of an empty list.
void empty_list(const Rect& r, const char* title, const char* detail, uint16_t color = TFT_WHITE) {
  if (!due(Signature().add(title).add(detail))) return;
  cui::clear(r);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 10, kBorder);
  cui::text_wrapped(title, r.cx(), r.y + 90, r.w - 30, 28, 2, color, kTitle);
  cui::text_wrapped(detail, r.cx(), r.y + 150, r.w - 30, 24, 5, kMuted, kBody);
}

// The snapshot holds a window of a longer list, and the panel shows kRows of that window.
size_t first_shown(size_t* row, size_t held) { return *row = std::min(*row, held > kRows ? held - kRows : 0); }

void move_list(size_t* row, bool older, bool aircraft) {
  const Snapshot& s = g_model->snapshot();
  const size_t offset = aircraft ? s.aircraft_offset : s.message_offset;
  const size_t total = aircraft ? s.aircraft_total : s.matching_count;
  const int at = static_cast<int>(offset + *row), last = total > kRows ? static_cast<int>(total - kRows) : 0;
  const int target = std::clamp(at + (older ? 1 : -1) * static_cast<int>(kRows), 0, last);
  if (target == at) return;
  const int rows = target - static_cast<int>(offset);
  (void)(aircraft ? g_model->scroll_aircraft(rows) : g_model->scroll_messages(rows));
  const Snapshot& now = g_model->snapshot();
  *row = static_cast<size_t>(target) - (aircraft ? now.aircraft_offset : now.message_offset);
  g_dirty = true;
}

#include "acars_compact_lists.inc"    // LIVE, AIRCRAFT, ARCHIVE and the message detail page
#include "acars_compact_status.inc"   // CHANNELS, ACTIVITY, SETUP

// ---- page
void draw_context(const Snapshot& s) {
  const bool demo = s.source == SourceKind::demo;
  if (g_context_guards[0].changed(Signature().add(demo).add(static_cast<int>(s.receiver)))) {
    const Rect& r = kContextState;
    cui::clear(r);
    const int chip = demo ? 84 : 44;
    M5.Display.fillRoundRect(r.x, r.y, chip, r.h, 4, demo ? kAmber : kPanel);
    cui::text(demo ? "DEMO DATA" : "LIVE", r.x + chip / 2, r.cy(),
              demo ? kBg : s.receiver == ReceiverState::running ? kGreen : kMuted, kSmall);
    if (demo) cui::text("SYNTHETIC - NOT RF", r.x + chip + 8, r.cy(), kAmber, kSmall, middle_left);
    cui::text(receiver_text(s.receiver), r.x + r.w, r.cy(), receiver_color(s.receiver), kSmall, middle_right);
  }
  char mhz[16], value[96];
  fmt_mhz(mhz, sizeof(mhz), s.requested_hz);
  const char* custom = s.custom_active ? " (CUSTOM)" : "";
  std::snprintf(value, sizeof(value), "REQUESTED %s MHz%s  -  %s", mhz, custom, tune_text(s));
  if (!g_context_guards[1].changed(Signature().add(value))) return;
  if (text_width(value, kSmall) > kContextTune.w)
    std::snprintf(value, sizeof(value), "REQ %s MHz%s - %s", mhz, custom, tune_text(s));
  cui::clear(kContextTune);
  cui::text_fit(value, kContextTune.x, kContextTune.cy(), kContextTune.w, s.tune == TuneStatus::tuned ? kGreen : kCyan, kSmall);
}

void draw_tabs() {
  static constexpr const char* names[tab5::kTabCount] = {"LIVE", "AIRCRAFT", "CHANNELS", "ACTIVITY", "ARCHIVE", "SETUP"};
  const int selected = static_cast<int>(g_ui->view());
  if (g_tabs_guard.changed(Signature().add(selected))) cui::tabs(names, tab5::kTabCount, selected);
}

// Everything that decides which widgets a page has. While it is unchanged a page only updates values.
uint32_t page_key(const Snapshot& s) {
  if (g_ui->detail_open()) return 0x100u + g_pages.detail;
  const uint32_t view = static_cast<uint32_t>(g_ui->view());
  switch (g_ui->view()) {
    case View::live: return view | (g_pages.live_status ? 0x10u : s.message_count ? 0x20u : 0u);
    case View::aircraft: {
      const MessageRecord* one;
      if (g_pages.recent) return view | (g_model->aircraft_messages(g_ui->selected_tail(), &one, 1) ? 0x10u : 0x30u);
      return view | (s.aircraft_count ? 0x20u : 0u);
    }
    case View::channels: return view | (g_pages.channel_status ? 0x10u : 0u);
    case View::activity: return view | (g_pages.summary ? 0x10u : 0u);
    case View::archive: return view | (g_pages.filters ? 0x10u : archive_total() ? 0x20u : 0u);
    default: return view;
  }
}

void paint(bool whole) {
  const Snapshot& s = g_model->snapshot();
  const uint32_t started = micros();
  const uint32_t key = page_key(s);
  const bool new_page = whole || key != g_drawn_page;
  if (whole) {
    M5.Display.clearClipRect();
    M5.Display.clearScrollRect();
    cui::clear({0, 0, 480, 480});
    audio_header::draw_brand("ACARS");
    if (g_header != nullptr) g_header();
    for (RedrawGuard& g : g_context_guards) g.invalidate();
    g_tabs_guard.invalidate();
  } else if (new_page) {
    cui::clear({0, kPageY, 480, cui::kTabsY - kPageY});
  }
  if (new_page)
    for (RedrawGuard& g : g_guards) g.invalidate();
  g_slot = 0;
  g_paint.rects = 0;
  draw_context(s);
  if (g_ui->detail_open()) {
    draw_detail(s);
  } else {
    switch (g_ui->view()) {
      case View::live: draw_live(s); break;
      case View::aircraft: draw_aircraft(s); break;
      case View::channels: draw_channels(s); break;
      case View::activity: draw_activity(s); break;
      case View::archive: draw_archive(s); break;
      case View::setup: draw_setup(s); break;
      default: break;
    }
  }
  draw_tabs();
  g_drawn_page = key;
  g_drawn_ui = g_ui->revision();
  g_drawn_snapshot = s.revision;
  g_drawn_bits = s.stats.bits;
  g_dirty = false;
  ++g_paint.frames;
  ++(new_page ? g_paint.whole_pushes : g_paint.partial_pushes);
  g_paint.compose_us = micros() - started;
  g_paint.compose_us_max = std::max(g_paint.compose_us_max, g_paint.compose_us);
}

Action route_touch(int x, int y) {
  const int tab = cui::tab_at(x, y, tab5::kTabCount);
  if (tab >= 0) {
    g_pages.live_status = g_pages.recent = g_pages.channel_status = g_pages.summary = g_pages.filters = false;
    return press(tab5::tab(tab));
  }
  if (g_ui->detail_open()) return touch_detail(x, y);
  switch (g_ui->view()) {
    case View::live: return touch_live(x, y);
    case View::aircraft: return touch_aircraft(x, y);
    case View::channels: return touch_channels(x, y);
    case View::activity: return touch_activity(x, y);
    case View::archive: return touch_archive(x, y);
    case View::setup: return touch_setup(x, y);
    default: return {};
  }
}

}  // namespace

void install(Model* model, Controller* controller, HeaderHook header_controls) {
  g_model = model;
  g_ui = controller;
  g_header = header_controls;
  g_pages = Pages{};        // acars_app resets the Controller at the same time
}

void set_overlay_probe(bool (*overlay_open)()) { g_overlay_open = overlay_open; }

void enter() {
  if (!g_model || !g_ui) return;
  g_active = true;
  paint(true);
}

void leave() {
  if (g_active) M5.Display.clearScrollRect();
  g_active = false;
  M5.Display.setFont(nullptr);
}

void draw() {
  if (g_active) paint(true);
}

void update(uint32_t now_ms) {
  if (!g_active || !g_model || !g_ui) return;
  const Snapshot& s = g_model->snapshot();
  const bool ui_changed = g_dirty || g_drawn_ui != g_ui->revision();
  // The demodulated-bit counter moves constantly without a new revision: refresh the counters at most once a second.
  const bool bits_stale = g_ui->view() == View::activity && !g_ui->detail_open() && s.stats_available &&
                          s.stats.bits != g_drawn_bits && now_ms - g_last_draw_ms >= 1000;
  if (!ui_changed && g_drawn_snapshot == s.revision && !bits_stale) return;
  if (g_overlay_open != nullptr && g_overlay_open()) return;       // painted once the volume tray is closed
  if (!ui_changed && now_ms - g_last_draw_ms < 250) return;        // data-only change: throttle
  g_last_draw_ms = now_ms;
  paint(false);
}

bool active() { return g_active; }
PaintStats paint_stats() { return g_paint; }

Action touch(int32_t x, int32_t y) {
  if (!g_active || !g_model || !g_ui || y < cui::kHeaderH) return {};
  const bool detail_was_open = g_ui->detail_open();
  const Action action = route_touch(static_cast<int>(x), static_cast<int>(y));
  if (g_ui->detail_open() && !detail_was_open) g_pages.detail = decoded_page;
  return action;
}

}  // namespace orcsdr::acars_dashboard_compact

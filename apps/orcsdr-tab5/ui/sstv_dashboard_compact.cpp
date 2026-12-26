// SSTV dashboard for the CoreP4X 480x480 panel: the same five tabs, readings and controls as sstv_dashboard.cpp
// (1280x720) behind the same API, laid out by sstv_compact_layout.hpp. What does not fit beside its neighbours has a
// page of its own: the picture enlarged, one gallery image's details, and the preset list.
//   sstv_images_compact.inc   picture painting, RECEIVE, IMAGES
//   sstv_tune_compact.inc     TUNE
#include "sstv_dashboard.hpp"

#include "bias_confirm.hpp"
#include "compact_ui.hpp"
#include "freq_keypad.hpp"
#include "redraw_guard.hpp"
#include "sstv_archive.hpp"
#include "sstv_audio_scope.hpp"
#include "sstv_auto_detect.hpp"
#include "sstv_compact_layout.hpp"
#include "sstv_status.hpp"
#include "sstv_tune.hpp"
#include "time_service.hpp"

#include <M5Unified.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace orcsdr::sstv {
namespace {

using namespace cui;
using namespace layout;
using ui::RedrawGuard;
using ui::Signature;
namespace arc = orcsdr::sstv_archive;
using orcsdr::sstv_settings::Detection;

constexpr int kTabCount = static_cast<int>(Page::count);
constexpr const char* kTabNames[kTabCount] = {"RECEIVE", "IMAGES", "SIGNAL", "TUNE", "SETUP"};
constexpr uint32_t kDynamicMs = 500, kHeaderMs = 10000, kNoticeMs = 4500, kFlashMs = 160;

// A page opened from a tab that covers its content; the tab bar stays and closes it.
enum class Sub : uint8_t { none, detail, large, presets };

UiSnapshot g_ui{};
bool g_active = false;
Page g_page = Page::receive;
Sub g_sub = Sub::none;
bool g_keypad = false;
char g_entry[14]{};
uint8_t g_profile = 1;
char g_notice[84]{};
uint32_t g_notice_until = 0;
uint32_t g_dynamic_ms = 0, g_header_ms = 0;
bool g_refresh = false;          // something the user should see at once changed: do not wait for the next tick
void (*g_header_hook)() = nullptr;
RedrawGuard g_guard[40];         // one per widget of the open page; all invalidated when the page is drawn
RedrawGuard g_strip[3];          // the status strip
UiStats g_stats{};

// Measures one screen update (display latency for bench diagnostics).
struct DrawTimer {
  int64_t started = esp_timer_get_time();
  ~DrawTimer() {
    const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - started);
    g_stats.draw_us_last = us;
    g_stats.draw_us_max = std::max(g_stats.draw_us_max, us);
    ++g_stats.draws;
  }
};

void draw_page();
bool due(uint32_t now, uint32_t at) { return static_cast<int32_t>(now - at) >= 0; }
unsigned long ul(uint32_t value) { return value; }

// One line of text in its own rect, repainted only when the words or the colour change.
void line(RedrawGuard& guard, const Rect& r, const char* value, uint16_t color, const Font* font = kSmall,
          textdatum_t datum = middle_left, uint16_t background = kBg) {
  if (!guard.changed(Signature().add(value).add(color))) return;
  clear(r, background);
  const int x = datum == middle_left ? r.x : datum == middle_right ? r.x + r.w : r.cx();
  text_fit(value, x, r.cy(), r.w, color, font, datum);
}

// A button with a small label over its value.
void chip(RedrawGuard& guard, const Rect& r, const char* label, const char* value, uint16_t value_color, bool selected,
          bool enabled, const Font* font = kSmall) {
  if (!guard.changed(Signature().add(label).add(value).add(value_color).add(selected).add(enabled))) return;
  button(r, "", !enabled ? TFT_DARKGREY : selected ? kGreen : kCyan, selected);
  text_fit(label, r.cx(), r.y + 13, r.w - 4, kMuted, kSmall, middle_center);
  text_fit(value, r.cx(), r.y + r.h - 14, r.w - 8, value_color, font, middle_center);
}

// Tap feedback for buttons whose own look does not change: a bright border for a moment.
Rect g_flash{};
uint32_t g_flash_until = 0;
void flash_border(uint16_t color) {
  M5.Display.drawRoundRect(g_flash.x, g_flash.y, g_flash.w, g_flash.h, 8, color);
  M5.Display.drawRoundRect(g_flash.x + 1, g_flash.y + 1, g_flash.w - 2, g_flash.h - 2, 7, color == kCyan ? kPanel : color);
}
void end_flash() {
  if (g_flash.w) flash_border(kCyan);
  g_flash = {};
}
Action flash(const Rect& r, Action action) {
  end_flash();
  g_flash = r;
  g_flash_until = millis() + kFlashMs;
  flash_border(kGreen);
  return action;
}

uint16_t tone_color(sstv_status::Tone tone) {
  switch (tone) {
    case sstv_status::Tone::good: return kGreen;
    case sstv_status::Tone::warn: return kOrange;
    case sstv_status::Tone::info: return kCyan;
    default: return kMuted;
  }
}

void open_page(Page page, Sub sub = Sub::none) {
  g_page = page;
  g_sub = sub;
  g_keypad = false;
  draw_page();
}

void open_keypad() {
  g_entry[0] = '\0';
  g_keypad = true;
  g_flash = {};
  M5.Display.startWrite();
  freq_keypad::draw(kHeaderH, kBg, "ENTER SSTV FREQUENCY", "0.100 - 1700", "MHz", g_entry);
  M5.Display.endWrite();
}

// The line the 1280x720 header carries: frequency and receiver state, or a message from the last action.
void draw_status() {
  char value[64];
  const Metrics m = metrics();
  if (g_notice[0] && !due(millis(), g_notice_until)) {
    line(g_strip[0], kStatus, g_notice, kOrange);
  } else {
    g_notice[0] = '\0';
    const char* state = g_ui.streaming ? state_name(m.state) : "RECEIVER IDLE";
    if (g_strip[0].changed(Signature().add(g_ui.frequency_hz).add(state).add(m.receiving))) {
      const uint16_t color = m.receiving ? kGreen : kCyan;
      clear(kStatus);
      snprintf(value, sizeof(value), "%.5f MHz", g_ui.frequency_hz / 1e6);
      text(value, kStatus.x, kStatus.cy(), color, kBody, middle_left);
      text_fit(state, kStatus.x + 172, kStatus.cy(), kStatus.w - 172, color, kSmall);
    }
  }
  line(g_strip[1], kRtl, g_ui.receiver_ready ? "RTL OK" : "NO RTL", g_ui.receiver_ready ? kGreen : kOrange, kSmall,
       middle_right);
  line(g_strip[2], kSd, g_ui.sd_ready ? "SD OK" : "NO SD", g_ui.sd_ready ? kGreen : kOrange, kSmall, middle_right);
}

#include "sstv_images_compact.inc"
#include "sstv_tune_compact.inc"

// ---------------------------------------------------------------- SIGNAL
int g_tone_y = -1;               // where the tone line was last drawn
void draw_signal_static() {
  text("AUDIO TONE MONITOR", kMonitorTitle.x, kMonitorTitle.cy(), kCyan, kSmall, middle_left);
  M5.Display.drawRect(kMonitor.x, kMonitor.y, kMonitor.w, kMonitor.h, kGrid);
  for (int i = 0; i < 5; ++i) M5.Display.drawFastHLine(kMonitor.x + 1, monitor_grid_y(i), kMonitor.w - 2, kGrid);
  text_fit("Tone guide: 1200 sync / 1500 black / 1900 middle / 2300 white", kToneGuide.x, kToneGuide.cy(), kToneGuide.w,
           kMuted, kSmall);
  M5.Display.drawFastHLine(X, kDecoderTitle.y - 2, W, kGrid);
  text("DECODER", kDecoderTitle.x, kDecoderTitle.cy(), kCyan, kSmall, middle_left);
  g_tone_y = -1;
}

// Moves the tone line without clearing the plot: the old line becomes background or grid again.
void draw_tone(const Metrics& m) {
  const int y = monitor_y(static_cast<int>(std::clamp(m.tone_hz, 0.0f, 9999.0f)));
  if (!g_guard[0].changed(Signature().add(y).add(m.signal))) return;
  if (g_tone_y >= 0) {
    bool grid = false;
    for (int i = 0; i < 5; ++i) grid |= monitor_grid_y(i) == g_tone_y;
    M5.Display.drawFastHLine(kMonitor.x + 1, g_tone_y, kMonitor.w - 2, grid ? kGrid : kBg);
  }
  M5.Display.drawFastHLine(kMonitor.x + 1, y, kMonitor.w - 2, m.signal ? kCyan : kMuted);
  g_tone_y = y;
}

void draw_signal_dynamic() {
  const Metrics m = metrics();
  char b[96];
  draw_tone(m);
  snprintf(b, sizeof(b), "%.0f Hz LIVE   LEVEL %.0f%%", static_cast<double>(m.tone_hz), static_cast<double>(m.audio_peak * 100.f));
  line(g_guard[1], kMonitorValue, b, m.signal ? kGreen : kMuted, kBody, middle_right);
  snprintf(b, sizeof(b), "SYNC PULSE %.1f ms  EVERY %.1f ms  LINE ERROR %.1f ms", static_cast<double>(m.sync_pulse_ms),
           static_cast<double>(m.sync_interval_ms), static_cast<double>(m.line_error_ms));
  line(g_guard[2], kSyncTiming, b, TFT_WHITE);

  int row = 0;
  const auto emit = [&](uint16_t color) {
    line(g_guard[3 + row], decoder_line(row), b, color);
    ++row;
  };
  snprintf(b, sizeof(b), "STATE  %s", state_name(m.state));
  emit(TFT_WHITE);
  snprintf(b, sizeof(b), "VIS OK %lu BAD %lu LAST %u", ul(m.good_vis), ul(m.bad_vis), static_cast<unsigned>(m.vis));
  emit(kMuted);
  auto_detect::Ranked top[3];
  const size_t shown = auto_detect::ranked(top, 3);
  for (size_t i = 0; i < 3; ++i) {
    b[0] = '\0';
    if (i < shown)
      snprintf(b, sizeof(b), "CAND %u  %s  %u", static_cast<unsigned>(i + 1), mode_name(top[i].mode),
               static_cast<unsigned>(top[i].score));
    else if (i == 0)
      strlcpy(b, "CANDIDATES  NONE YET", sizeof(b));
    emit(i == 0 && shown ? kGreen : kMuted);
  }
  snprintf(b, sizeof(b), "MISSED LINES %u (THIS IMAGE)", static_cast<unsigned>(m.session_sync_missed));
  emit(m.session_sync_missed ? kOrange : kMuted);
  snprintf(b, sizeof(b), "RING OVERRUNS %lu GAPS %lu", ul(m.audio_overruns), ul(m.audio_gaps));
  emit(m.audio_overruns ? kOrange : kMuted);
  snprintf(b, sizeof(b), "DECODE ms AVG %.1f MAX %.1f", m.service_us_avg / 1000.0, m.service_us_max / 1000.0);
  emit(kMuted);
  snprintf(b, sizeof(b), "CPU %u%% RING MAX %u/4096", static_cast<unsigned>(m.service_cpu_pct),
           static_cast<unsigned>(m.ring_fill_max));
  emit(kMuted);
  snprintf(b, sizeof(b), "IMAGES %lu  PSRAM %lu KB", ul(m.frames_alive), ul(m.frame_bytes / 1024u));
  emit(kMuted);
  const auto s = arc::stats();
  snprintf(b, sizeof(b), "SD ms  LAST %lu  MAX %lu", ul(s.last_write_ms), ul(s.max_write_ms));
  emit(kMuted);
  snprintf(b, sizeof(b), "SD  %lu SAVED  %lu FAILED", ul(s.saved), ul(s.failed));
  emit(s.failed ? kOrange : kMuted);
}

// ---------------------------------------------------------------- SETUP
void draw_setup_static() {
  text("DETECTION", kDetectTitle.x, kDetectTitle.cy(), kCyan, kSmall, middle_left);
  text("MANUAL MODE  (VIS FILTER)", kModeTitle.x, kModeTitle.cy(), kCyan, kSmall, middle_left);
  text_fit("Needs a VIS header that names this mode. No VIS, no image.", kModeHint.x, kModeHint.cy(), kModeHint.w,
           kMuted, kSmall);
  text("STORAGE", kStorageTitle.x, kStorageTitle.cy(), kCyan, kSmall, middle_left);
  text_fit("14 modes, full colour (Robot, Martin, Scottie, PD)", kModesNote.x, kModesNote.cy(), kModesNote.w, kMuted, kSmall);
}

void draw_setup_dynamic() {
  const auto& s = g_ui.settings;
  const auto detect = [&](int guard, const Rect& r, Detection value, const char* title, const char* detail) {
    const bool on = s.detection == value;
    if (!g_guard[guard].changed(Signature().add(on).add(detail))) return;
    button(r, "", on ? kGreen : kCyan, on);
    text_fit(title, r.cx(), r.y + 15, r.w - 4, on ? kGreen : TFT_WHITE, kBody, middle_center);
    text_fit(detail, r.cx(), r.y + 34, r.w - 6, on ? kGreen : kMuted, kSmall, middle_center);
  };
  detect(0, kAuto, Detection::automatic, "AUTO (DEFAULT)", "VIS + SYNC RECOVERY");
  detect(1, kVisOnly, Detection::vis_only, "VIS ONLY", "NO SYNC FALLBACK");
  detect(2, kManual, Detection::manual, "MANUAL", mode_name(s.manual_mode));
  for (int i = 1; i <= kModeCount; ++i) {
    const bool on = s.detection == Detection::manual && static_cast<int>(s.manual_mode) == i;
    if (g_guard[2 + i].changed(Signature().add(on)))
      button(mode_button(i), mode_name(static_cast<Mode>(i)), on ? kGreen : kCyan, on, kSmall);
  }
  chip(g_guard[17], kAutosave, "AUTO-SAVE TO SD", s.autosave ? "ON" : "OFF", s.autosave ? kGreen : TFT_WHITE, s.autosave,
       true, kBody);
  const auto st = arc::stats();
  char b[96];
  line(g_guard[18], storage_line(0), g_ui.sd_ready ? "SD card mounted" : "No SD - images stay in memory",
       g_ui.sd_ready ? kGreen : kOrange);
  snprintf(b, sizeof(b), "Saved %lu Waiting %lu Failed %lu", ul(st.saved), ul(st.pending), ul(st.failed));
  line(g_guard[19], storage_line(1), b, kMuted);
  const bool problem = st.last_error != arc::Error::none;
  if (problem) snprintf(b, sizeof(b), "Last problem: %s", arc::error_name(st.last_error));
  else strlcpy(b, "/orcsdr/sstv/index.csv (schema v2)", sizeof(b));
  line(g_guard[20], storage_line(2), b, problem ? kOrange : kMuted);
}

Action touch_setup(int32_t x, int32_t y) {
  for (int i = 1; i <= kModeCount; ++i)
    if (mode_button(i).contains(x, y)) return {ActionKind::select_mode, i};
  if (kAuto.contains(x, y)) return {ActionKind::set_detection, static_cast<int32_t>(Detection::automatic)};
  if (kVisOnly.contains(x, y)) return {ActionKind::set_detection, static_cast<int32_t>(Detection::vis_only)};
  if (kManual.contains(x, y)) return {ActionKind::select_mode, static_cast<int32_t>(g_ui.settings.manual_mode)};
  if (kAutosave.contains(x, y)) return {ActionKind::toggle_autosave, 0};
  return {};
}

// ---------------------------------------------------------------- page control
void draw_dynamic() {
  switch (g_page) {
    case Page::receive: g_sub == Sub::large ? draw_large_dynamic() : draw_receive_dynamic(); break;
    case Page::gallery:
      if (g_sub == Sub::large) draw_large_dynamic();
      else if (g_sub == Sub::detail) draw_detail_dynamic();
      else draw_gallery_dynamic();
      break;
    case Page::analyzer: draw_signal_dynamic(); break;
    case Page::tune: g_sub == Sub::presets ? draw_presets_dynamic() : draw_tune_dynamic(); break;
    case Page::setup: draw_setup_dynamic(); break;
    default: break;
  }
}

// Everything between the header and the bottom edge: a tab, a sub-page or the keypad was opened or closed.
void draw_page() {
  if (!g_active) return;
  DrawTimer timer;
  for (auto& guard : g_guard) guard.invalidate();
  for (auto& guard : g_strip) guard.invalidate();
  g_flash = {};
  g_painter = {};
  M5.Display.startWrite();
  clear({0, kHeaderH, 480, kTabsY - kHeaderH});
  switch (g_page) {
    case Page::receive: g_sub == Sub::large ? draw_large_static() : draw_receive_static(); break;
    case Page::gallery:
      if (g_sub == Sub::large) draw_large_static();
      else if (g_sub == Sub::detail) draw_detail_static();
      else draw_gallery_static();
      break;
    case Page::analyzer: draw_signal_static(); break;
    case Page::tune: g_sub == Sub::presets ? draw_presets_static() : draw_tune_static(); break;
    case Page::setup: draw_setup_static(); break;
    default: break;
  }
  draw_status();
  draw_dynamic();
  tabs(kTabNames, kTabCount, static_cast<int>(g_page));
  M5.Display.endWrite();
  g_dynamic_ms = millis();
  g_refresh = false;
}

void draw_header() {
  audio_header::draw_brand("SSTV RX ONLY");
  if (g_header_hook != nullptr) g_header_hook();
  g_header_ms = millis();
}

bool settings_differ(const sstv_settings::Settings& a, const sstv_settings::Settings& b) {
  return a.detection != b.detection || a.manual_mode != b.manual_mode || a.autosave != b.autosave;
}

Action touch_keypad(int32_t x, int32_t y) {
  const auto result = freq_keypad::handle_touch(x, y, g_entry, sizeof(g_entry));
  if (result == freq_keypad::Result::cancelled) open_page(Page::tune);
  if (result != freq_keypad::Result::submitted) return {};
  uint32_t hz = 0;
  if (sstv_tune::parse_entry(g_entry, &hz)) {
    open_page(Page::tune);
    return {ActionKind::tune_hz, static_cast<int32_t>(hz)};
  }
  g_entry[0] = '\0';               // refused (out of range or malformed): start over
  freq_keypad::show_entry(g_entry);
  freq_keypad::show_title("USE 0.100 - 1700 MHz", TFT_RED);
  return {};
}

}  // namespace

void set_header_hook(void (*draw_controls)()) { g_header_hook = draw_controls; }

void ui_enter(const UiSnapshot& snapshot) {
  g_ui = snapshot;
  g_active = true;
  M5.Display.clearScrollRect();
  M5.Display.startWrite();
  clear({0, 0, 480, kHeaderH});
  draw_header();
  M5.Display.endWrite();
  open_page(Page::receive);
}

void ui_leave() {
  g_active = false;
  g_keypad = false;
  g_sub = Sub::none;
  g_flash = {};
  free_tune_buffers();
}

bool ui_active() { return g_active; }

void ui_update(const UiSnapshot& snapshot) {
  if (!g_active) return;
  if (g_ui.frequency_hz != snapshot.frequency_hz) {
    reset_rf();                    // the waterfall history belongs to the old frequency
    g_refresh = true;
  }
  if (settings_differ(g_ui.settings, snapshot.settings) || g_ui.sd_ready != snapshot.sd_ready ||
      g_ui.tune != snapshot.tune || g_ui.streaming != snapshot.streaming || g_ui.receiver_ready != snapshot.receiver_ready)
    g_refresh = true;
  g_ui = snapshot;
  // The keypad owns the screen; the bias question restores the pixels it covered, so nothing may change under it.
  if (g_keypad || bias_confirm::active()) return;
  if (follow_gallery()) return;    // the image a sub-page showed is gone: back on the gallery, already drawn
  DrawTimer timer;
  const uint32_t now = millis();
  M5.Display.startWrite();
  if (g_flash.w && due(now, g_flash_until)) end_flash();
  update_picture();
  update_comb(now);
  if (g_refresh || now - g_dynamic_ms >= kDynamicMs) {
    g_refresh = false;
    g_dynamic_ms = now;
    draw_status();
    draw_dynamic();
  }
  if (now - g_header_ms >= kHeaderMs) {   // battery and the BIAS badge; sound changes are drawn by the application
    clear({bias_confirm::kBadgeX, bias_confirm::kBadgeY, bias_confirm::kBadgeW, bias_confirm::kBadgeH});
    if (g_header_hook != nullptr) g_header_hook();
    g_header_ms = now;
  }
  M5.Display.endWrite();
}

UiStats ui_stats() { return g_stats; }
Page ui_page() { return g_page; }
uint8_t ui_profile() { return g_profile; }
// These only store the value: the next ui_update() repaints the widgets that show it.
void ui_set_profile(uint8_t index) {
  g_profile = index;
  g_refresh = true;
}
void ui_set_tune(const TuneView& tune) {
  g_refresh |= g_ui.tune != tune;
  g_ui.tune = tune;
}
void ui_set_settings(const sstv_settings::Settings& settings) {
  g_ui.settings = settings;
  g_refresh = true;
}
void ui_notice(const char* message) {
  strlcpy(g_notice, message ? message : "", sizeof(g_notice));
  g_notice_until = millis() + kNoticeMs;
  g_refresh = true;
}

bool ui_wants_spectrum() { return tune_visible() && g_tune != nullptr; }

// One row of the RF display: the spectrum trace on top and the waterfall history below it.
void ui_feed_spectrum(const float* levels, size_t bins, uint32_t) {
  if (!ui_wants_spectrum() || bias_confirm::active() || !levels || bins < 64) return;
  const auto column_level = [&](int x) {   // the strongest bin under each pixel
    const size_t first = static_cast<size_t>(x) * bins / kPlotW;
    const size_t last = std::max(first + 1, static_cast<size_t>(x + 1) * bins / kPlotW);
    return *std::max_element(levels + first, levels + std::min(last, bins));
  };
  float sum = 0;
  for (int x = 0; x < kPlotW; ++x) sum += column_level(x);
  // The noise floor follows the average level (a few dB under it); the plot shows 42 dB above that.
  const float floor_now = sum / kPlotW - 3.f;
  g_rf_floor = g_rf_floor_known ? 0.92f * g_rf_floor + 0.08f * floor_now : floor_now;
  g_rf_floor_known = true;
  for (int x = 0; x < kPlotW; ++x)
    g_tune->columns[x] = static_cast<uint8_t>(std::clamp((column_level(x) - g_rf_floor) * (255.f / 42.f), 0.f, 255.f));
  g_fall_top = (g_fall_top + kFallH - 1) % kFallH;
  memcpy(g_tune->fall + static_cast<size_t>(g_fall_top) * kPlotW, g_tune->columns, kPlotW);
  g_rf_have = true;
  M5.Display.startWrite();
  compose_rf();
  push_rf();
  M5.Display.endWrite();
}

Action ui_touch(int32_t x, int32_t y) {
  if (!g_active) return {};
  if (g_keypad) return touch_keypad(x, y);
  if (const int next = tab_at(x, y, kTabCount); next >= 0) {
    if (next != static_cast<int>(g_page) || g_sub != Sub::none) open_page(static_cast<Page>(next));
    return {};
  }
  if (g_sub == Sub::large) return touch_large(x, y);
  if (g_sub == Sub::detail) return touch_detail(x, y);
  if (g_sub == Sub::presets) return touch_presets(x, y);
  switch (g_page) {
    case Page::receive: return touch_receive(x, y);
    case Page::gallery: return touch_gallery(x, y);
    case Page::tune: return touch_tune(x, y);
    case Page::setup: return touch_setup(x, y);
    default: return {};
  }
}

}  // namespace orcsdr::sstv

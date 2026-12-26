// CoreP4X compact home: alternate orcsdr::home implementation for 480x480,
// swapped in by CMake (ORCSDR_BOARD=corep4x) instead of home_dashboard.cpp.
// Same Snapshot in / Action out contract; no receiver logic lives here.
// Pages: receiver, dashboard tile launcher (8/page), compact-pending,
// keypad, bias confirm. Accent = Orc badge neon green #70F020
// (Erik corrections 2026-12-21); badge image on every header/splash.
// Partial repaint only: page transitions redraw, value updates paint their
// own region (docs/UI_RENDERING_STANDARD.md).

#include "home_dashboard.hpp"

#if ORCSDR_BOARD_COREP4X
#include "board_corep4x.hpp"
#endif
#include "compact_home_layout.hpp"
#include "dashboard_audio_control.hpp"
#include "orc_badge.hpp"
#include "plot_cadence.hpp"
#include "spectrum_resample.hpp"
#include "waterfall_style.hpp"

#include <M5Unified.h>
#include <esp_attr.h>
#include <esp_timer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace orcsdr::home {
namespace {

using namespace compact_layout;

// Compact theme: badge neon green #70F020 on dark navy (rgb565).
constexpr uint16_t kAccent = 0x7784;     // #70F020
constexpr uint16_t kAccentDark = 0x0941; // deep green fill (TUNE)
constexpr uint16_t kBg = 0x0062;         // #050D16
constexpr uint16_t kPanel = 0x08C5;      // #0D1B2A
constexpr uint16_t kDim = 0x2A4B;        // slate border
constexpr uint16_t kMuted = 0x8D71;      // grey-blue secondary text
constexpr uint16_t kPeakColor = 0xFD20;  // orange peak/center marker
constexpr uint32_t kSpanSteps[] = {120000, 240000, 480000, 960000,
                                   1200000, 2400000, 2560000};

Snapshot current{};
bool shown = false;
Page page = Page::receiver;
size_t list_page = 0;
bool keypad_unit_mhz = true;
char pending_title[48] = "";
char keypad_entry[16] = "";
bool keypad_error = false;
uint32_t last_spectrum_ms = 0;
EXT_RAM_BSS_ATTR plot::WaterfallClock waterfall_clock;
struct PlotStats {
  uint32_t started_ms = 0, frames = 0, draw_us = 0, draw_max_us = 0;
  uint32_t raster_us = 0, push_us = 0, waterfall_us = 0;
};
EXT_RAM_BSS_ATTR PlotStats plot_stats;
EXT_RAM_BSS_ATTR plot::FrameIntervals frame_intervals;
EXT_RAM_BSS_ATTR float g_px_smooth[kContentW]{};
EXT_RAM_BSS_ATTR float g_px_peak[kContentW]{};
bool g_px_valid = false;
uint32_t g_px_frequency_hz = 0, g_px_span_hz = 0;
size_t g_px_first_bin = 0, g_px_visible_bins = 0;
M5Canvas* g_trace = nullptr;

void text(const char* value, int x, int y, uint16_t color,
          const lgfx::GFXfont* font, textdatum_t datum = middle_center) {
  M5.Display.setFont(font);
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(datum);
  M5.Display.setTextColor(color, kBg);
  M5.Display.drawString(value, x, y);
  M5.Display.setFont(nullptr);
}

void button(const Rect& r, const char* label, bool pressed = false,
            uint16_t accent = kDim) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 10, pressed ? accent : kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 10, accent);
  text(label, r.cx(), r.cy(), pressed ? kBg : TFT_WHITE,
       &fonts::DejaVu18);
}

void format_freq(char* out, size_t size, uint32_t hz) {
  snprintf(out, size, "%u.%06u", static_cast<unsigned>(hz / 1000000),
           static_cast<unsigned>(hz % 1000000));
}

void draw_header() {
  // Stops short of the header buttons so a clock tick never repaints them.
  M5.Display.fillRect(kHeader.x, kHeader.y, kHomeBtn.x - 4 - kHeader.x, kHeader.h, kBg);
  badge::draw(kHeader.x, kHeader.y + 2, 40);
  text("OrcSDR", kHeader.x + 52, kHeader.y + 16, TFT_WHITE,
       &fonts::DejaVu24, middle_left);
#if ORCSDR_BOARD_COREP4X
  constexpr const char* kBoardName = "CoreP4X";
  const bool eth = board_corep4x::ethernet_connected();
#else
  constexpr const char* kBoardName = "P4 LCD-4B";
  const bool eth = false;   // no Ethernet jack on this board
#endif
  text(kBoardName, kHeader.x + 52, kHeader.y + 36, kMuted, &fonts::DejaVu18,
       middle_left);
  char right[48];
  const char* net = eth ? "ETH" : current.wifi_connected ? "Wi-Fi" : "no net";
  if (current.battery_percent >= 0)
    snprintf(right, sizeof(right), "%s  %d%%", net,
             static_cast<int>(current.battery_percent));
  else
    snprintf(right, sizeof(right), "%s", net);
  // Two short lines: the Home, speaker and settings buttons own the right end.
  const uint16_t color = eth || current.wifi_connected ? kAccent : kMuted;
  text(current.clock, kHomeBtn.x - 8, kHeader.y + 12, color,
       &fonts::DejaVu18, middle_right);
  text(right, kHomeBtn.x - 8, kHeader.y + 34, color, &fonts::DejaVu18,
       middle_right);
}

void draw_header_buttons() {
  audio_header::draw_home_button();
  audio_header::draw_mute_button(current.sound_enabled);
  audio_header::draw_settings_button();
}

void draw_status() {
  M5.Display.fillRect(kStatusLine.x, kStatusLine.y, kStatusLine.w,
                      kStatusLine.h, kBg);
  char line[96];
  const char* ready = current.link_state[0] ? current.link_state
                      : current.driver_ready ? "READY"
                                             : "NOT READY";
  snprintf(line, sizeof(line), "%s %s", current.receiver, ready);
  text(line, kStatusLine.x, kStatusLine.y + 11,
       current.driver_ready ? kAccent : TFT_ORANGE, &fonts::DejaVu18,
       middle_left);
  if (current.effective_sps > 0) {
    snprintf(line, sizeof(line), "%.1f Msps",
             current.effective_sps / 1000000.0);
    text(line, kStatusLine.x + kStatusLine.w, kStatusLine.y + 11, kMuted,
         &fonts::DejaVu18, middle_right);
  }
  char gain[24];
  if (!current.gain_available)
    snprintf(gain, sizeof(gain), "gain --");
  else if (current.gain_auto)
    snprintf(gain, sizeof(gain), "gain AUTO");
  else
    snprintf(gain, sizeof(gain), "gain %.1f dB",
             current.gain_tenth_db / 10.0);
  snprintf(line, sizeof(line), "%s  %s  %.0f dBFS  %s", current.band,
           current.mode, static_cast<double>(current.relative_dbfs), gain);
  text(line, kStatusLine.x, kStatusLine.y + 33, TFT_WHITE, &fonts::DejaVu18,
       middle_left);
}

void draw_freq() {
  M5.Display.fillRect(kFreqReadout.x, kFreqReadout.y, kFreqReadout.w,
                      kFreqReadout.h, kBg);
  char line[32];
  text("STEP", kFreqReadout.x, kFreqReadout.y + 10, kMuted,
       &fonts::DejaVu18, middle_left);
  if (current.step_hz >= 1000)
    snprintf(line, sizeof(line), "%.3g kHz", current.step_hz / 1000.0);
  else
    snprintf(line, sizeof(line), "%u Hz",
             static_cast<unsigned>(current.step_hz));
  text(line, kFreqReadout.x, kFreqReadout.y + 28, TFT_WHITE,
       &fonts::DejaVu18, middle_left);
  char freq[24];
  format_freq(freq, sizeof(freq), current.frequency_hz);
  text(freq, kFreqReadout.cx() - 12, kFreqReadout.y + 24, TFT_WHITE,
       &fonts::DejaVu40);
  // After the frequency: above 1 GHz its text box reaches over this line.
  snprintf(line, sizeof(line), "SPAN %.3g MHz", current.span_hz / 1000000.0);
  text(line, kFreqReadout.x, kFreqReadout.y + 46, kMuted, &fonts::DejaVu12,
       middle_left);
  text("MHz", kFreqReadout.cx() - 12, kFreqReadout.y + 48, kMuted,
       &fonts::DejaVu18);
  if (current.bias_available) {
    button(kBiasChip, current.bias_on ? "BIAS ON" : "BIAS",
           current.bias_on, TFT_RED);
  } else if (current.mode[0]) {
    M5.Display.fillRoundRect(kModePill.x, kModePill.y, kModePill.w,
                             kModePill.h, 10, kPanel);
    M5.Display.drawRoundRect(kModePill.x, kModePill.y, kModePill.w,
                             kModePill.h, 10, kAccent);
    text(current.mode, kModePill.cx(), kModePill.cy(), kAccent,
         &fonts::DejaVu24);
  }
}

uint32_t tune_pressed_ms = 0;  // when a tune button was drawn pressed; 0 = none is

void draw_tune_row() {
  tune_pressed_ms = 0;
  button(tune_button(0), "<< SPAN", false, kAccent);
  button(tune_button(1), "< STEP", false, kAccent);
  button(tune_button(2), "STEP >", false, kAccent);
  button(tune_button(3), "SPAN >>", false, kAccent);
}

// Waterfall palette and speed: each button shows the current choice.
void draw_waterfall_buttons() {
  constexpr auto screen = waterfall_style::Screen::home;
  button(kPaletteBtn, waterfall_style::palette_name(waterfall_style::palette(screen)));
  button(kSpeedBtn, waterfall_style::speed_name(waterfall_style::speed(screen)));
}

void draw_bottom_bar() {
  button(kDashboardsBtn, "Dashboards", false, kAccent);
  char gain[24];
  if (!current.gain_available)
    snprintf(gain, sizeof(gain), "Gain --");
  else if (current.gain_auto)
    snprintf(gain, sizeof(gain), "Gain AUTO");
  else
    snprintf(gain, sizeof(gain), "Gain %.1f",
             current.gain_tenth_db / 10.0);
  button(kGainBtn, gain);
  draw_waterfall_buttons();
}

void draw_plot_frames() {
  M5.Display.drawRect(kSpectrum.x, kSpectrum.y, kSpectrum.w, kSpectrum.h,
                      kDim);
  M5.Display.drawRect(kWaterfall.x, kWaterfall.y, kWaterfall.w,
                      kWaterfall.h, kDim);
  if (!current.receiving) {
    text(current.driver_ready ? "Not receiving" : "RTL-SDR not detected",
         kSpectrum.cx(), kSpectrum.cy(), TFT_LIGHTGREY, &fonts::DejaVu18);
  }
}

void draw_receiver() {
  M5.Display.fillScreen(kBg);
  draw_header();
  draw_header_buttons();
  draw_status();
  draw_plot_frames();
  draw_freq();
  draw_tune_row();
  draw_bottom_bar();
  g_px_valid = false;
}

// Launcher order: Erik's page 1 first, then remaining registry order.
size_t launcher_order(size_t* out, size_t capacity) {
  static constexpr dashboards::Id kFirst[] = {
      dashboards::Id::fm,      dashboards::Id::am,
      dashboards::Id::shortwave, dashboards::Id::airband,
      dashboards::Id::weather, dashboards::Id::cb,
      dashboards::Id::marine,  dashboards::Id::adsb};
  size_t n = 0;
  const auto push = [&](size_t index) {
    if (n < capacity) out[n] = index;
    ++n;
  };
  for (dashboards::Id id : kFirst)
    for (size_t i = 0; i < dashboards::count(); ++i)
      if (dashboards::descriptor(i)->id == id) push(i);
  for (size_t i = 0; i < dashboards::count(); ++i) {
    bool preferred = false;
    for (dashboards::Id id : kFirst)
      preferred = preferred || dashboards::descriptor(i)->id == id;
    if (!preferred) push(i);
  }
  return n;
}

void draw_dashboards() {
  M5.Display.fillScreen(kBg);
  badge::draw(kLauncherHeader.x, kLauncherHeader.y + 2, 40);
  text("Dashboards", kLauncherHeader.x + 52, kLauncherHeader.cy(),
       TFT_WHITE, &fonts::DejaVu24, middle_left);
  size_t order[32];
  const size_t total = launcher_order(order, 32);
  const size_t pages = static_cast<size_t>(
      tile_page_count(static_cast<int>(total)));
  if (list_page >= pages) list_page = pages - 1;
  char page_label[24];
  snprintf(page_label, sizeof(page_label), "%u / %u",
           static_cast<unsigned>(list_page + 1),
           static_cast<unsigned>(pages));
  text(page_label, kLauncherHeader.x + kLauncherHeader.w,
       kLauncherHeader.cy(), kMuted, &fonts::DejaVu24, middle_right);
  for (int i = 0; i < kTilesPerPage; ++i) {
    const size_t index = list_page * kTilesPerPage + i;
    const Rect r = tile(i);
    if (index >= total) continue;
    const auto* entry = dashboards::descriptor(order[index]);
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 12, kPanel);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 12,
                             i == 0 ? kAccent : kDim);
    text(entry->title, r.x + 16, r.y + 26, TFT_WHITE, &fonts::DejaVu24,
         middle_left);
    M5.Display.setClipRect(r.x + 16, r.y + 44, r.w - 48, 24);   // long subtitles stop before the arrow
    text(entry->subtitle, r.x + 16, r.y + 56, kMuted, &fonts::DejaVu12,
         middle_left);
    M5.Display.clearClipRect();
    text(">", r.x + r.w - 20, r.cy(), kAccent, &fonts::DejaVu24);
  }
  for (size_t i = 0; i < pages; ++i) {
    const int cx = 240 + (static_cast<int>(i) -
                          static_cast<int>(pages - 1) / 2) * 18 -
                   (pages % 2 == 0 ? 9 : 0);
    M5.Display.fillCircle(cx, 392, 5, i == list_page ? kAccent : kDim);
  }
  button(kLauncherBackBtn, "< Home", false, kAccent);
  button(kLauncherPrevBtn, "Prev");
  button(kLauncherNextBtn, "Next >", false, kAccent);
}

void draw_pending() {
  M5.Display.fillScreen(kBg);
  badge::draw(240 - 32, 16, 64);
  text(pending_title, kPendingTitle.cx(), kPendingTitle.cy(), TFT_WHITE,
       &fonts::DejaVu24);
  text("Compact layout pending", 240, kPendingBody.y + 24, TFT_ORANGE,
       &fonts::DejaVu24);
  text("This dashboard has not been reflowed", 240, kPendingBody.y + 64,
       TFT_LIGHTGREY, &fonts::DejaVu18);
  text("for 480x480 yet. The receiver keeps running.", 240,
       kPendingBody.y + 92, TFT_LIGHTGREY, &fonts::DejaVu18);
  button(kPendingBackBtn, "Back");
}

void draw_keypad() {
  M5.Display.fillScreen(kBg);
  badge::draw(kKeypadHeader.x, kKeypadHeader.y + 2, 40);
  text("Tune", kKeypadHeader.x + 52, kKeypadHeader.cy(), TFT_WHITE,
       &fonts::DejaVu24, middle_left);
  if (current.band[0])
    text(current.band, kKeypadHeader.x + kKeypadHeader.w,
         kKeypadHeader.cy(), kMuted, &fonts::DejaVu24, middle_right);
  M5.Display.fillRoundRect(kKeypadReadout.x, kKeypadReadout.y,
                           kKeypadReadout.w, kKeypadReadout.h, 12, kPanel);
  M5.Display.drawRoundRect(kKeypadReadout.x, kKeypadReadout.y,
                           kKeypadReadout.w, kKeypadReadout.h, 12,
                           keypad_error ? TFT_RED : kAccent);
  text(keypad_entry[0] ? keypad_entry : "0", kKeypadReadout.cx(),
       kKeypadReadout.y + 28, keypad_error ? TFT_RED : TFT_WHITE,
       &fonts::DejaVu40);
  char hint[48];
  snprintf(hint, sizeof(hint), "%s - tap digits, then Tune",
           keypad_unit_mhz ? "MHz" : "kHz");
  text(hint, kKeypadReadout.cx(), kKeypadReadout.y + 58, kMuted,
       &fonts::DejaVu18);
  static constexpr const char* kKeys[12] = {"1", "2", "3", "4", "5", "6",
                                            "7", "8", "9", ".", "0", "<X"};
  for (int i = 0; i < 12; ++i)
    button(keypad_key(i), kKeys[i], false, i == 11 ? kAccent : kDim);
  button(kKeypadCancelBtn, "Cancel");
  button(kKeypadUnitBtn, keypad_unit_mhz ? "MHz" : "kHz", false, kAccent);
  M5.Display.fillRoundRect(kKeypadTuneBtn.x, kKeypadTuneBtn.y,
                           kKeypadTuneBtn.w, kKeypadTuneBtn.h, 10,
                           kAccentDark);
  M5.Display.drawRoundRect(kKeypadTuneBtn.x, kKeypadTuneBtn.y,
                           kKeypadTuneBtn.w, kKeypadTuneBtn.h, 10, kAccent);
  text("TUNE", kKeypadTuneBtn.cx(), kKeypadTuneBtn.cy(), kAccent,
       &fonts::DejaVu24);
}

void draw_bias_confirm() {
  M5.Display.fillScreen(kBg);
  badge::draw(kMargin, 8, 40);
  text("Antenna bias power", kBiasTitle.cx(), kBiasTitle.cy(), TFT_WHITE,
       &fonts::DejaVu24);
  text("Bias tee puts DC on the antenna port.", 240, kBiasBody.y + 24,
       TFT_LIGHTGREY, &fonts::DejaVu18);
  text("Only enable it for an active antenna", 240, kBiasBody.y + 52,
       TFT_LIGHTGREY, &fonts::DejaVu18);
  text("that expects power.", 240, kBiasBody.y + 80, TFT_LIGHTGREY,
       &fonts::DejaVu18);
  button(kBiasOnBtn, "Bias ON", current.bias_on, TFT_RED);
  button(kBiasOffBtn, "Bias OFF", !current.bias_on, kAccent);
  button(kBiasCancelBtn, "Cancel");
}

void draw_page() {
  M5.Display.clearScrollRect();
  switch (page) {
    case Page::receiver: draw_receiver(); break;
    case Page::dashboards: draw_dashboards(); break;
    case Page::pending: draw_pending(); break;
    case Page::data: break;   // retired: every dashboard has its own screen
    case Page::keypad: draw_keypad(); break;
    case Page::bias_confirm: draw_bias_confirm(); break;
  }
}

void set_page(Page next) {
  page = next;
  if (shown) draw_page();
}

uint16_t waterfall_color(float normalized) {
  return waterfall_style::color565(waterfall_style::Screen::home, normalized);
}

}  // namespace

uint32_t step_span(uint32_t span_hz, int direction) {
  if (direction < 0) {
    for (auto it = std::rbegin(kSpanSteps); it != std::rend(kSpanSteps); ++it)
      if (*it < span_hz) return *it;
    return kSpanSteps[0];
  }
  for (uint32_t step : kSpanSteps)
    if (step > span_hz) return step;
  return kSpanSteps[std::size(kSpanSteps) - 1];
}

void enter(const Snapshot& snapshot) {
  current = snapshot;
  shown = true;
  page = Page::receiver;
  plot_stats.started_ms = millis();
  draw_page();
}

void leave() {
  shown = false;
  M5.Display.clearScrollRect();
  if (g_trace != nullptr) {
    g_trace->deleteSprite();
    delete g_trace;
    g_trace = nullptr;
  }
}

void draw() {
  if (shown) draw_page();
}

void update(const Snapshot& snapshot) {
  const Snapshot previous = current;
  current = snapshot;
  if (!shown || page != Page::receiver) return;
  if (tune_pressed_ms != 0 && millis() - tune_pressed_ms >= 150) draw_tune_row();
  // Revision-gated partial repaint: only the region whose value changed.
  if (snapshot.status_revision != previous.status_revision) {
    draw_header();
    draw_status();
  }
  if (snapshot.tuner_revision != previous.tuner_revision) draw_freq();
  if (snapshot.audio_revision != previous.audio_revision ||
      snapshot.gain_tenth_db != previous.gain_tenth_db ||
      snapshot.gain_auto != previous.gain_auto ||
      snapshot.gain_available != previous.gain_available ||
      snapshot.bias_on != previous.bias_on)
    draw_bottom_bar();
  if (snapshot.bias_on != previous.bias_on ||
      snapshot.bias_available != previous.bias_available)
    draw_freq();
}

void draw_spectrum(const float* levels, size_t first_bin, size_t visible_bins,
                   float floor, bool audio_stressed) {
  if (!shown || page != Page::receiver || current.tuner_out_of_range ||
      levels == nullptr || visible_bins < 2)
    return;
  const uint32_t now = millis();
  const uint32_t interval = audio_stressed ? 333 : plot::kSpectrumIntervalMs;
  if (now - last_spectrum_ms < interval) return;
  const uint32_t interval_ms = last_spectrum_ms ? now - last_spectrum_ms : 100;
  const uint32_t elapsed_ms = std::min<uint32_t>(interval_ms, 333);
  last_spectrum_ms = now;
  const int64_t draw_started_us = esp_timer_get_time();
  constexpr int w = kSpectrum.w - 2;
  constexpr int h = kSpectrum.h - 2;
  const bool same_view = g_px_valid &&
                         g_px_frequency_hz == current.frequency_hz &&
                         g_px_span_hz == current.span_hz &&
                         g_px_first_bin == first_bin &&
                         g_px_visible_bins == visible_bins;
  g_px_valid = true;
  g_px_frequency_hz = current.frequency_hz;
  g_px_span_hz = current.span_hz;
  g_px_first_bin = first_bin;
  g_px_visible_bins = visible_bins;
  const float smooth_keep = std::pow(0.6f, elapsed_ms / 100.0f);
  for (int x = 0; x < w; ++x) {
    const float level = spectrum::peak_for_pixel(
        levels, first_bin, visible_bins, static_cast<size_t>(x), w);
    g_px_smooth[x] = same_view
                         ? smooth_keep * g_px_smooth[x] +
                               (1.0f - smooth_keep) * level
                         : level;
    g_px_peak[x] =
        same_view ? std::max(level, g_px_peak[x] - 0.4f * elapsed_ms / 100.0f)
                  : level;
  }
  if (g_trace == nullptr) g_trace = new M5Canvas(&M5.Display);
  if (g_trace->width() != w || g_trace->height() != h) {
    g_trace->deleteSprite();
    if (!g_trace->createSprite(w, h)) return;  // leave frame; no stale scroll
  }
  g_trace->fillSprite(kBg);
  for (int i = 1; i < 5; ++i) {
    g_trace->drawFastHLine(0, i * h / 5, w, kDim);
    g_trace->drawFastVLine(i * w / 5, 0, h, kDim);
  }
  float strongest = floor;
  for (int x = 0; x < w; ++x) strongest = std::max(strongest, g_px_smooth[x]);
  const float range_db = std::max(30.0f, strongest + 5.0f - floor);
  const int base = h - 2;
  int px = 0, py = base;
  for (int x = 0; x < w; ++x) {
    const float norm =
        std::clamp((g_px_smooth[x] - floor) / range_db, 0.0f, 1.0f);
    const float held =
        std::clamp((g_px_peak[x] - floor) / range_db, 0.0f, 1.0f);
    const int y = base - static_cast<int>(norm * (h - 6));
    g_trace->drawPixel(x, base - static_cast<int>(held * (h - 6)),
                       kPeakColor);
    if (x) g_trace->drawLine(px, py, x, y, kAccent);
    px = x;
    py = y;
  }
  g_trace->drawFastVLine(w / 2, 0, h, kPeakColor);
  const int64_t push_started_us = esp_timer_get_time();
  plot_stats.raster_us =
      static_cast<uint32_t>(push_started_us - draw_started_us);
  g_trace->pushSprite(kSpectrum.x + 1, kSpectrum.y + 1);
  const int64_t waterfall_started_us = esp_timer_get_time();
  plot_stats.push_us =
      static_cast<uint32_t>(waterfall_started_us - push_started_us);

  // 10 rows per 100 ms at NORMAL, scaled by the chosen speed as on the Tab5 Home.
  const unsigned rows = waterfall_clock.rows(
      now, 5 * waterfall_style::rows_per_frame(waterfall_style::Screen::home));
  if (rows != 0) {
    const int waterfall_h = kWaterfall.h - 2;
    M5.Display.startWrite();
    M5.Display.setScrollRect(kWaterfall.x + 1, kWaterfall.y + 1,
                             kWaterfall.w - 2, waterfall_h, kBg);
    M5.Display.scroll(0, -static_cast<int>(rows));
    float sum = 0.0f;
    for (int x = 0; x < w; ++x) sum += g_px_smooth[x];
    const float wf_floor = waterfall_style::compact_floor(sum / w, floor);
    for (int x0 = 0; x0 < w; x0 += 2) {
      const int width = std::min(2, w - x0);
      const float level =
          width > 1 ? std::max(g_px_smooth[x0], g_px_smooth[x0 + 1])
                    : g_px_smooth[x0];
      const float norm =
          std::clamp((level - wf_floor) / waterfall_style::kCompactRangeDb, 0.0f, 1.0f);
      M5.Display.fillRect(kWaterfall.x + 1 + x0,
                          kWaterfall.y + 1 + waterfall_h -
                              static_cast<int>(rows),
                          width, static_cast<int>(rows),
                          waterfall_color(norm));
    }
    M5.Display.endWrite();
  }
  plot_stats.waterfall_us =
      static_cast<uint32_t>(esp_timer_get_time() - waterfall_started_us);
  plot_stats.draw_us =
      static_cast<uint32_t>(esp_timer_get_time() - draw_started_us);
  plot_stats.draw_max_us = std::max(plot_stats.draw_max_us, plot_stats.draw_us);
  ++plot_stats.frames;
  if (plot_stats.frames > 1) frame_intervals.add(interval_ms);
}

Action handle_touch(int32_t x, int32_t y, bool pressed) {
  if (!shown || !pressed) return {};
  const Target target = tap_target(page, x, y);
  switch (target) {
    case Target::none: return {};
    case Target::waterfall_palette:
      waterfall_style::next_palette(waterfall_style::Screen::home);
      draw_waterfall_buttons();
      return {};
    case Target::waterfall_speed:
      waterfall_style::next_speed(waterfall_style::Screen::home);
      draw_waterfall_buttons();
      return {};
    case Target::freq_readout:
      keypad_entry[0] = '\0';
      keypad_error = false;
      set_page(Page::keypad);
      return {};
    case Target::span_down:
      button(tune_button(0), "<< SPAN", true, kAccent);
      tune_pressed_ms = millis() | 1u;
      return {ActionKind::span_down};
    case Target::step_down:
      button(tune_button(1), "< STEP", true, kAccent);
      tune_pressed_ms = millis() | 1u;
      return {ActionKind::step_down};
    case Target::step_up:
      button(tune_button(2), "STEP >", true, kAccent);
      tune_pressed_ms = millis() | 1u;
      return {ActionKind::step_up};
    case Target::span_up:
      button(tune_button(3), "SPAN >>", true, kAccent);
      tune_pressed_ms = millis() | 1u;
      return {ActionKind::span_up};
    case Target::dashboards_open:
      button(kDashboardsBtn, "Dashboards", true, kAccent);
      list_page = 0;
      set_page(Page::dashboards);
      return {};
    case Target::gain_cycle: {
      button(kGainBtn, "Gain", true);
      if (!current.gain_available) return {};
      if (current.gain_auto && current.gain_step_count > 0)
        return {ActionKind::gain_tenth_db, dashboards::Id::count,
                static_cast<uint32_t>(std::max<int>(
                    0, current.gain_steps_tenth_db[0]))};
      // Next manual step above the current gain, else back to AUTO.
      for (int i = 0; i < current.gain_step_count; ++i) {
        if (current.gain_steps_tenth_db[i] > current.gain_tenth_db)
          return {ActionKind::gain_tenth_db, dashboards::Id::count,
                  static_cast<uint32_t>(std::max<int>(
                      0, current.gain_steps_tenth_db[i]))};
      }
      return {ActionKind::gain_auto};
    }
    case Target::settings_open:
      return {ActionKind::open_device_settings};
    case Target::speaker: return {};
    case Target::plot_tune: {   // as on the Tab5 Home: the frequency under the finger
      const int64_t hz = static_cast<int64_t>(current.frequency_hz) +
                         static_cast<int64_t>(x - kSpectrum.cx()) * current.span_hz / kSpectrum.w;
      return {ActionKind::tune_frequency, dashboards::Id::count,
              hz > 0 ? static_cast<uint32_t>(hz) : 0};
    }
    case Target::home_button:   // already Home: just repaint it
      draw_page();
      return {};
    case Target::bias_open:
      if (current.bias_available) set_page(Page::bias_confirm);
      return {};
    case Target::tile: {
      const int slot = tile_at(x, y);
      size_t order[32];
      const size_t total = launcher_order(order, 32);
      const size_t index =
          list_page * kTilesPerPage + static_cast<size_t>(slot);
      if (index >= total) return {};
      const auto* entry = dashboards::descriptor(order[index]);
      if (entry == nullptr) return {};
      // Intercepted by the open_dashboard gate -> compact-pending page.
      return {ActionKind::open_dashboard, entry->id};
    }
    case Target::launcher_prev:
      if (list_page > 0) --list_page;
      draw_dashboards();
      return {};
    case Target::launcher_next: {
      const size_t pages = static_cast<size_t>(
          tile_page_count(static_cast<int>(dashboards::count())));
      if (list_page + 1 < pages) ++list_page;
      draw_dashboards();
      return {};
    }
    case Target::data_home:
    case Target::data_page:
    case Target::data_action0:
    case Target::data_action1:
    case Target::data_action2:
      return {};
    case Target::launcher_back:
    case Target::pending_back:
      set_page(Page::receiver);
      return {};
    case Target::keypad_digit: {
      const int key = keypad_key_at(x, y);
      static constexpr char kChars[12] = {'1', '2', '3', '4', '5', '6',
                                          '7', '8', '9', '.', '0', '\0'};
      const size_t len = strlen(keypad_entry);
      if (key == 11) {
        if (len > 0) keypad_entry[len - 1] = '\0';
      } else if (len + 1 < sizeof(keypad_entry)) {
        // One decimal point only.
        if (kChars[key] != '.' || strchr(keypad_entry, '.') == nullptr) {
          keypad_entry[len] = kChars[key];
          keypad_entry[len + 1] = '\0';
        }
      }
      keypad_error = false;
      draw_keypad();
      return {};
    }
    case Target::keypad_unit:
      keypad_unit_mhz = !keypad_unit_mhz;
      keypad_error = false;
      draw_keypad();
      return {};
    case Target::keypad_cancel:
      set_page(Page::receiver);
      return {};
    case Target::keypad_tune: {
      char* end = nullptr;
      const double entered = strtod(keypad_entry, &end);
      const double hz_d = entered * (keypad_unit_mhz ? 1000000.0 : 1000.0);
      const uint32_t hz = static_cast<uint32_t>(hz_d + 0.5);
      if (end == keypad_entry || hz < current.tune_min_hz ||
          hz > current.tune_max_hz) {
        keypad_error = true;
        draw_keypad();
        return {};
      }
      set_page(Page::receiver);
      return {ActionKind::tune_frequency, dashboards::Id::count, hz};
    }
    case Target::bias_confirm_on:
      set_page(Page::receiver);
      return {ActionKind::bias_set, dashboards::Id::count, 1};
    case Target::bias_confirm_off:
      set_page(Page::receiver);
      return {ActionKind::bias_set, dashboards::Id::count, 0};
    case Target::bias_cancel:
      set_page(Page::receiver);
      return {};
  }
  return {};
}

bool active() { return shown; }
bool popup_open() { return shown && page == Page::bias_confirm; }
bool header_audio() { return shown && page == Page::receiver; }
void open_bias_popup() {
  if (shown && current.bias_available) set_page(Page::bias_confirm);
}
int32_t list_scroll_px() { return 0; }
void close_popup() {
  if (shown && page != Page::receiver) set_page(Page::receiver);
}
bool browser_active() { return shown && page != Page::receiver; }
bool keypad_open() { return shown && page == Page::keypad; }

bool self_check() {
  Rect rects[24];
  for (Page p : {Page::receiver, Page::dashboards, Page::pending,
                 Page::keypad, Page::bias_confirm, Page::data}) {
    const size_t n = collect_rects(p, rects, 24);
    if (n == 0 || n > 24) return false;
    for (size_t i = 0; i < n; ++i) {
      if (!rects[i].inside_screen() || rects[i].w < kMinTarget ||
          rects[i].h < kMinTarget)
        return false;
      for (size_t j = i + 1; j < n; ++j)
        if (rects[i].intersects(rects[j])) return false;
    }
  }
  return step_span(960000, 1) == 1200000 && step_span(960000, -1) == 480000 &&
         tile_page_count(22) == 3;
}

void plot_status(char* output, size_t size) {
  snprintf(output, size,
           "HOME_PLOT active=%d cadence_ms=%lu elapsed_ms=%lu frames=%lu "
           "draw_us=%lu draw_max_us=%lu raster_us=%lu push_us=%lu "
           "waterfall_us=%lu p50_ms=%lu p95_ms=%lu window=%u",
           shown, static_cast<unsigned long>(plot::kSpectrumIntervalMs),
           static_cast<unsigned long>(millis() - plot_stats.started_ms),
           static_cast<unsigned long>(plot_stats.frames),
           static_cast<unsigned long>(plot_stats.draw_us),
           static_cast<unsigned long>(plot_stats.draw_max_us),
           static_cast<unsigned long>(plot_stats.raster_us),
           static_cast<unsigned long>(plot_stats.push_us),
           static_cast<unsigned long>(plot_stats.waterfall_us),
           static_cast<unsigned long>(frame_intervals.percentile(50)),
           static_cast<unsigned long>(frame_intervals.percentile(95)),
           frame_intervals.count);
}

void show_compact_pending(dashboards::Id id) {
  const auto* entry = dashboards::find(id);
  show_compact_pending_title(entry != nullptr ? entry->title : "Dashboard");
}

void show_compact_pending_title(const char* title) {
  strlcpy(pending_title, title != nullptr ? title : "Dashboard",
          sizeof(pending_title));
  shown = true;
  set_page(Page::pending);
}

}  // namespace orcsdr::home

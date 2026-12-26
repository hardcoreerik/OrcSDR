// RF Lab for the CoreP4X 480x480 panel: the pages, readings, controls, runs, records and RTL_LAB commands of rf_lab.cpp
// (1280x720) behind the same API. rf_lab_compact_layout.hpp holds the geometry, rf_lab_session_compact.inc the runs and
// storage, rf_lab_commands_compact.inc the serial commands; this file only draws and handles touch.
#include "ext_ram_object.hpp"
#include "rf_lab.hpp"

#include "compact_ui.hpp"
#include "orcsdr_sha256_compat.hpp"
#include "plot_cadence.hpp"
#include "redraw_guard.hpp"
#include "rf_analysis.hpp"
#include "rf_lab_compact_layout.hpp"
#include "spectrum_resample.hpp"

#include <M5Unified.h>
#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_rtl_sdr.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>

namespace orcsdr::rf_lab {
namespace {

using namespace layout;
using cui::Font;
using cui::kBody;
using cui::kCyan;
using cui::kGreen;
using cui::kGrid;
using cui::kMuted;
using cui::kPanel;
using cui::kSmall;
using ui::RedrawGuard;
using ui::Signature;

constexpr uint16_t kBg = TFT_BLACK;
constexpr int kScreenW = 480, kScreenH = 480;
constexpr size_t kScreenPixels = static_cast<size_t>(kScreenW) * kScreenH;

#include "rf_lab_session_compact.inc"

constexpr const char* kTabNames[kTabCount] = {"LIVE", "CONTROLS", "RECEIVER", "MEASURE", "RECORDS"};
constexpr uint32_t kValuesIntervalMs = 100;
constexpr int kBackButton = 100, kNoButton = -1;

bool g_receiver_tab = false;      // which half of Page::controls is shown
bool g_layout_dirty = true;       // another page: clear and draw everything
int g_pressed_button = kNoButton; // drawn as pressed
bool g_wait_release = false;      // the finger that opened RF Lab is still down
uint32_t g_last_values_ms = 0;
RedrawGuard g_header_guard, g_back_guard, g_message_guard;
EXT_RAM_BSS_ATTR RedrawGuard g_text_guard[24], g_button_guard[8], g_metric_guard[kMetricCount];

// Spectrum, waterfall and one reading are composed off screen (PSRAM, about 190 KB, freed on leave) and pushed whole.
M5Canvas *g_waterfall = nullptr, *g_spectrum = nullptr, *g_metric = nullptr;
EXT_RAM_BSS_ATTR plot::WaterfallClock g_waterfall_clock;

int current_tab() {
  switch (g_page) {
    case Page::live: return kLiveTab;
    case Page::controls: return g_receiver_tab ? kReceiverTab : kControlsTab;
    case Page::measurements: return kMeasureTab;
    case Page::records: return kRecordsTab;
  }
  return kLiveTab;
}

void select_page(Page page, bool receiver_tab = false) {
  g_page = page;
  g_receiver_tab = receiver_tab;
  g_layout_dirty = true;
}

// ---- Widgets ----

// One text line that repaints only when its text or colour changes. Every page numbers its lines from 0.
void line(int slot, const Rect& r, const char* value, uint16_t color = TFT_WHITE, const Font* font = kBody,
          uint16_t background = kBg) {
  if (!g_text_guard[slot].changed(Signature().add(value).add(color))) return;
  cui::clear(r, background);
  cui::text_fit(value, r.x, r.cy(), r.w, color, font);
}

struct Button {
  Rect r;
  const char* label;
  uint16_t color;   // kMuted: this receiver cannot do it
};

void draw_button(RedrawGuard& guard, const Button& b, bool pressed) {
  if (!guard.changed(Signature().add(b.label).add(b.color).add(pressed))) return;
  M5.Display.fillRoundRect(b.r.x, b.r.y, b.r.w, b.r.h, 8, pressed ? b.color : kPanel);
  M5.Display.drawRoundRect(b.r.x, b.r.y, b.r.w, b.r.h, 8, b.color);
  cui::text(b.label, b.r.cx(), b.r.cy(), pressed ? kBg : b.color, kBody);
}

enum ControlButton : int { kFreqDown, kFreqUp, kNextRate, kNextBw, kPpmDown, kPpmUp, kGainMode, kGainUp };
enum ReceiverButton : int { kAgc, kBias, kKeep };
enum MeasureButton : int { kSnapshot, kRun, kMarker, kStop };

// The buttons of the open tab, in the order of the enums above. Drawing and touch both use this list.
int page_buttons(const Runtime& r, Button (&out)[8]) {
  const auto allow = [&](uint32_t capability) { return r.capabilities & capability ? kCyan : kMuted; };
  int n = 0;
  switch (current_tab()) {
    case kControlsTab: {
      const bool automatic = r.gain_mode == GainMode::automatic;
      out[n++] = {row_button(control_row(0), 0), "-100k", allow(ESP_RTL_SDR_CAP_RETUNE)};
      out[n++] = {row_button(control_row(0), 1), "+100k", allow(ESP_RTL_SDR_CAP_RETUNE)};
      out[n++] = {button_area(control_row(1)), "NEXT RATE", allow(ESP_RTL_SDR_CAP_CONTINUOUS_RATE)};
      out[n++] = {button_area(control_row(2)), "NEXT BW", bandwidth_selectable(r) ? kCyan : kMuted};
      out[n++] = {row_button(control_row(3), 0), "-1", allow(ESP_RTL_SDR_CAP_FREQ_CORRECTION)};
      out[n++] = {row_button(control_row(3), 1), "+1", allow(ESP_RTL_SDR_CAP_FREQ_CORRECTION)};
      out[n++] = {row_button(control_row(4), 0), automatic ? "MANUAL" : "AUTO",
                  allow(automatic ? ESP_RTL_SDR_CAP_GAIN : ESP_RTL_SDR_CAP_GAIN_AUTO)};
      out[n++] = {row_button(control_row(4), 1), "+ GAIN", allow(ESP_RTL_SDR_CAP_GAIN)};
      break;
    }
    case kReceiverTab:
      out[n++] = {button_area(receiver_row(0)), r.rtl_agc ? "TURN OFF" : "TURN ON", allow(ESP_RTL_SDR_CAP_RTL_AGC)};
      out[n++] = {button_area(receiver_row(1)), r.bias_tee ? "BIAS OFF" : "BIAS ON",
                  !(r.capabilities & ESP_RTL_SDR_CAP_BIAS_TEE) ? kMuted : r.bias_tee ? static_cast<uint16_t>(TFT_RED)
                                                                                    : static_cast<uint16_t>(TFT_ORANGE)};
      out[n++] = {button_area(receiver_row(2)), g_keep_settings ? "RESTORE ON EXIT" : "KEEP SETTINGS", kCyan};
      break;
    case kMeasureTab:
      out[n++] = {measure_button(0), "SNAPSHOT", kCyan};
      out[n++] = {measure_button(1), "RUN 10 SEC", kCyan};
      out[n++] = {measure_button(2), "ADD MARKER", kCyan};
      out[n++] = {measure_button(3), "STOP", kCyan};
      break;
    default: break;
  }
  return n;
}

int button_at(int x, int y) {
  if (kBack.contains(x, y)) return kBackButton;
  Button buttons[8];
  const int count = page_buttons(runtime(), buttons);
  for (int i = 0; i < count; ++i)
    if (buttons[i].r.contains(x, y)) return i;
  return kNoButton;
}

// ---- Header and messages ----

void draw_header(const Runtime& r) {
  draw_button(g_back_guard, {kBack, "BACK", kCyan}, g_pressed_button == kBackButton);
  if (!g_header_guard.changed(Signature().add(r.bias_tee).add(r.source_available))) return;
  const uint16_t color = r.bias_tee ? TFT_RED : r.source_available ? kGreen : TFT_ORANGE;
  M5.Display.fillRoundRect(kChip.x, kChip.y, kChip.w, kChip.h, 8, r.bias_tee ? color : kPanel);
  M5.Display.drawRoundRect(kChip.x, kChip.y, kChip.w, kChip.h, 8, color);
  cui::text(r.bias_tee ? "BIAS ON" : r.source_available ? "SOURCE LIVE" : "NO SOURCE", kChip.cx(), kChip.cy(),
            r.bias_tee ? TFT_WHITE : color, r.bias_tee ? cui::kTitle : kBody);
}

void draw_message(uint32_t now_ms) {
  if (g_message_until_ms && static_cast<int32_t>(g_message_until_ms - now_ms) <= 0) {
    g_message_until_ms = 0;
    g_message[0] = '\0';
  }
  if (g_page == Page::live || !g_message_guard.changed(Signature().add(g_message))) return;
  cui::clear(kMessage);
  if (!g_message[0]) return;
  M5.Display.fillRoundRect(kMessage.x, kMessage.y, kMessage.w, kMessage.h, 7, kPanel);
  M5.Display.drawRoundRect(kMessage.x, kMessage.y, kMessage.w, kMessage.h, 7, TFT_ORANGE);
  const size_t length = strlen(g_message);   // 40 characters fit on one 18 px line, 60 on two; longer needs 12 px
  cui::text_wrapped(g_message, kMessage.cx(), length <= 40 ? kMessage.cy() : kMessage.y + 13, kMessage.w - 12, 20, 2,
                    TFT_ORANGE, length <= 60 ? kBody : kSmall);
}

// ---- LIVE ----

uint16_t waterfall_color(float db, float floor) {
  const float level = std::clamp((db - floor) / 65.0f, 0.0f, 1.0f);
  if (level < 0.25f) return M5.Display.color565(0, 0, static_cast<uint8_t>(level * 600));
  if (level < 0.5f) return M5.Display.color565(0, static_cast<uint8_t>((level - .25f) * 900), 255);
  if (level < 0.75f) return M5.Display.color565(static_cast<uint8_t>((level - .5f) * 900), 255,
                                                static_cast<uint8_t>((.75f - level) * 900));
  return M5.Display.color565(255, static_cast<uint8_t>((1.0f - level) * 900), 0);
}

float plot_floor() { return std::clamp(g_snapshot.noise - 15.0f, -140.0f, -45.0f); }

// The source-lost banner is part of the sprite, so it never flashes over the trace.
void draw_spectrum(const Runtime& r) {
  if (g_spectrum == nullptr) return;
  const int w = kPlot.w - 2, h = kPlot.h - 2;
  g_spectrum->fillScreen(kBg);
  for (int i = 1; i < 8; ++i) g_spectrum->drawFastVLine(i * w / 8, 0, h, kGrid);
  for (int i = 1; i < 5; ++i) g_spectrum->drawFastHLine(0, i * h / 5, w, kGrid);
  if (g_snapshot.bins) {
    const float floor = plot_floor();
    int px = 0, py = h - 2;
    for (int x = 0; x < w; ++x) {
      const float level = spectrum::peak_for_pixel(g_snapshot.live, 0, g_snapshot.bins, x, w);
      const int y = h - 2 - static_cast<int>(std::clamp((level - floor) / 75.0f, 0.0f, 1.0f) * (h - 8));
      if (x) g_spectrum->drawLine(px, py, x, y, kCyan);
      px = x;
      py = y;
    }
  }
  g_spectrum->setFont(kSmall);
  g_spectrum->setTextSize(1);
  g_spectrum->setTextDatum(top_left);
  g_spectrum->setTextColor(kCyan);
  g_spectrum->drawString("SPECTRUM", 6, 4);
  if (r.db_match[0]) {
    char match[sizeof(r.db_match) + 2];
    strlcpy(match, r.db_match, sizeof(match));
    for (size_t n = strlen(match); n && g_spectrum->textWidth(match) > w - 100;) {
      match[--n] = '\0';
      strlcpy(match + n, "..", sizeof(match) - n);
    }
    g_spectrum->setTextDatum(top_right);
    g_spectrum->setTextColor(kGreen);
    g_spectrum->drawString(match, w - 6, 4);
  }
  if (!r.source_available) {
    g_spectrum->fillRect(40, h / 2 - 20, w - 80, 40, 0x2104);
    g_spectrum->setFont(kBody);
    g_spectrum->setTextDatum(middle_center);
    g_spectrum->setTextColor(TFT_ORANGE);
    g_spectrum->drawString("SOURCE LOST - PAUSED", w / 2, h / 2);
  }
  g_spectrum->pushSprite(kPlot.x + 1, kPlot.y + 1);
}

void advance_waterfall() {
  const int w = kWaterfall.w - 2, h = kWaterfall.h - 2;
  const int rows = g_waterfall_clock.rows(millis(), 2);
  if (g_waterfall == nullptr || !rows || !g_snapshot.bins) return;
  const float floor = plot_floor();
  g_waterfall->setScrollRect(0, 0, w, h, kBg);
  g_waterfall->scroll(0, -rows);
  for (int x = 0; x < w; ++x)
    g_waterfall->drawFastVLine(x, h - rows, rows,
                              waterfall_color(spectrum::peak_for_pixel(g_snapshot.live, 0, g_snapshot.bins, x, w), floor));
  g_waterfall->pushSprite(kWaterfall.x + 1, kWaterfall.y + 1);
}

void metric(int i, const char* label, const char* value, uint16_t color = TFT_WHITE) {
  if (!g_metric_guard[i].changed(Signature().add(label).add(value).add(color))) return;
  const Rect r = metric_rect(i);
  const auto paint = [&](lgfx::LovyanGFX& g, int x, int y) {
    g.fillRect(x, y, r.w, r.h, kPanel);
    g.setTextSize(1);
    g.setFont(kSmall);
    g.setTextDatum(middle_left);
    g.setTextColor(TFT_LIGHTGREY);
    g.drawString(label, x + 6, y + r.h / 2);
    const int room = r.w - g.textWidth(label) - 20;
    g.setFont(kBody);
    if (g.textWidth(value) > room) g.setFont(kSmall);
    g.setTextDatum(middle_right);
    g.setTextColor(color);
    g.drawString(value, x + r.w - 6, y + r.h / 2);
    g.setFont(nullptr);
  };
  if (g_metric != nullptr) {
    paint(*g_metric, 0, 0);
    M5.Display.setClipRect(r.x, r.y, r.w, r.h);   // the sprite is as wide as the left column
    g_metric->pushSprite(r.x, r.y);
    M5.Display.clearClipRect();
  } else {
    paint(M5.Display, r.x, r.y);
  }
}

void draw_metrics() {
  const rf_analysis::Snapshot& s = g_snapshot;
  if (!s.bins) return;
  char value[48];
  const auto format = [&](const char* pattern, double number) {
    snprintf(value, sizeof(value), pattern, number);
    return value;
  };
  metric(0, "PEAK FREQ", format("%.6f MHz", s.strongest_frequency_hz / 1.0e6), kGreen);
  metric(1, "PEAK", format("%.1f dBFS", s.strongest));
  metric(2, "NOISE FLOOR", format("%.1f dBFS", s.noise));
  metric(3, "SNR", format("%.1f dB", s.snr_db), kCyan);
  if (g_reference.calibrated)
    metric(4, "REF-EST POWER", format("~%.1f dBm", s.channel_power_dbfs + g_reference.dbm_offset), kGreen);
  else
    metric(4, "CHANNEL POWER", format("%.1f dBFS", s.channel_power_dbfs));
  metric(5, "99% OBW", format("%.1f kHz", s.occupied_bandwidth_hz / 1000.0));
  metric(6, "FREQ ERROR", format("%+.0f Hz", s.strongest_offset_hz));
  metric(7, "CLIPPING", format("%.2f %%", s.clipping_percent), s.clipping_percent > 0.1f ? TFT_RED : kGreen);
  snprintf(value, sizeof(value), "I %+.3f  Q %+.3f", static_cast<double>(s.dc_i), static_cast<double>(s.dc_q));
  metric(8, "DC OFFSET", value);
  metric(9, "IQ BALANCE", format("%+.2f dB", s.iq_imbalance_db));
}

void draw_live_static(const Runtime& r) {
  M5.Display.drawRect(kPlot.x, kPlot.y, kPlot.w, kPlot.h, kGrid);
  M5.Display.drawRect(kWaterfall.x, kWaterfall.y, kWaterfall.w, kWaterfall.h, kGrid);
  for (int i = 0; i < kMetricCount; ++i) cui::clear(metric_rect(i), kPanel);
  draw_spectrum(r);
  if (g_waterfall != nullptr) g_waterfall->pushSprite(kWaterfall.x + 1, kWaterfall.y + 1);
  draw_metrics();
}

// ---- The other tabs: every reading is a guarded line, so these run on each refresh ----

// Name, value and detail at the left of a control row; uses text slots 3 * row .. 3 * row + 2.
void control_text(int row, const Rect& r, const char* name, const char* value, const char* detail = "",
                  uint16_t color = TFT_WHITE, uint16_t detail_color = kMuted) {
  line(3 * row, row_text(r, 0), name, TFT_LIGHTGREY, kSmall, kPanel);
  line(3 * row + 1, row_text(r, 1), value, color, kBody, kPanel);
  line(3 * row + 2, row_text(r, 2), detail, detail_color, kSmall, kPanel);
}

void draw_controls(const Runtime& r) {
  char value[48], detail[64];
  snprintf(value, sizeof(value), "%.6f MHz", r.frequency_hz / 1.0e6);
  control_text(0, control_row(0), "Frequency", value);
  snprintf(value, sizeof(value), "%.3f MSPS", r.sample_rate_sps / 1.0e6);
  control_text(1, control_row(1), "Sample rate", value);
  char requested[16], applied[16];
  bandwidth_label(r.tuner_bandwidth_requested_hz, requested, sizeof(requested));
  bandwidth_label(r.tuner_bandwidth_applied_hz, applied, sizeof(applied));
  if (!(r.capabilities & ESP_RTL_SDR_CAP_TUNER_BANDWIDTH)) {
    control_text(2, control_row(2), "Tuner BW", "--", "not supported by this receiver");
  } else if (!bandwidth_selectable(r)) {
    control_text(2, control_row(2), "Tuner BW", applied, "needs 2.4 MS/s on a tuner route");
  } else {
    const bool pending = r.tuner_bandwidth_requested_hz != r.tuner_bandwidth_applied_hz;
    snprintf(value, sizeof(value), "applied %s", applied);
    snprintf(detail, sizeof(detail), "requested %s%s", requested, pending ? "  PENDING" : "");
    control_text(2, control_row(2), "Tuner BW", value, detail, TFT_WHITE, pending ? TFT_ORANGE : kMuted);
  }
  snprintf(value, sizeof(value), "%+d", r.ppm);
  control_text(3, control_row(3), "PPM correction", value);
  snprintf(value, sizeof(value), "%s  %.1f dB", r.gain_mode == GainMode::automatic ? "AUTO" : "MANUAL",
           r.gain_tenth_db / 10.0);
  control_text(4, control_row(4), "Tuner gain", value);
  line(15, kControlsNote, "Controls show accepted requests and software shadows.", TFT_ORANGE, kSmall);
}

void draw_receiver(const Runtime& r) {
  control_text(0, receiver_row(0), "RTL digital AGC", r.rtl_agc ? "ON" : "OFF", "", r.rtl_agc ? kGreen : TFT_WHITE);
  control_text(1, receiver_row(1), "Bias tee", r.bias_tee ? "ON" : "OFF", r.bias_tee ? "software shadow" : "",
               r.bias_tee ? TFT_RED : TFT_WHITE);
  control_text(2, receiver_row(2), "Exit behavior", g_keep_settings ? "KEEP SETTINGS" : "RESTORE ENTRY STATE", "",
               g_keep_settings ? kGreen : kCyan);
  const auto yes = [&](uint32_t capability) { return r.capabilities & capability ? "yes" : "no"; };
  char value[96];
  snprintf(value, sizeof(value), "Driver %s   Passport %s", r.driver_version, yes(ESP_RTL_SDR_CAP_PASSPORT));
  line(9, info_line(0), value, kMuted, kSmall, kPanel);
  line(10, info_line(1), r.device, kMuted, kSmall, kPanel);
  snprintf(value, sizeof(value), "Health %s", r.health);
  line(15, info_line(2), value, kMuted, kSmall, kPanel);
  snprintf(value, sizeof(value), "Gain %s  Auto %s  AGC %s  Bias %s  BW %s", yes(ESP_RTL_SDR_CAP_GAIN),
           yes(ESP_RTL_SDR_CAP_GAIN_AUTO), yes(ESP_RTL_SDR_CAP_RTL_AGC), yes(ESP_RTL_SDR_CAP_BIAS_TEE),
           yes(ESP_RTL_SDR_CAP_TUNER_BANDWIDTH));
  line(11, info_line(3), value, kMuted, kSmall, kPanel);
  const char* hf[2] = {"HF: none; tuning below 24 MHz is unavailable", "on this receiver."};
  if (r.capabilities & ESP_RTL_SDR_CAP_HF_UPCONVERTER) {
    hf[0] = "HF: below 28.8 MHz via the board's upconverter route";
    hf[1] = "(RF + 28.8 MHz).";
  } else if (r.capabilities & ESP_RTL_SDR_CAP_DIRECT_SAMPLING) {
    hf[0] = "HF: below 24 MHz via direct sampling (Q branch);";
    hf[1] = "no tuner BW there.";
  }
  line(12, info_line(4), hf[0], kMuted, kSmall, kPanel);
  line(13, info_line(5), hf[1], kMuted, kSmall, kPanel);
  line(14, info_line(6), "Unsafe: raw EP0, EEPROM, test mode, bias GPIO.", kMuted, kSmall, kPanel);
}

void draw_measurements() {
  char value[64];
  line(0, kMeasureTitle, "MEASUREMENT SESSION", kCyan, cui::kTitle);
  line(1, kMeasureHint, "Snapshots and timed 5 Hz runs use the live shared analyzer.", TFT_WHITE, kSmall);
  const bool busy = g_save_busy.load(std::memory_order_acquire) || g_save_pending.load(std::memory_order_acquire);
  if (g_run_active) {
    snprintf(value, sizeof(value), "Run %s  readings=%u", g_run_duration_ms ? "TIMED" : "MANUAL",
             static_cast<unsigned>(g_reading_count));
    line(2, kRunState, value, g_run_paused ? TFT_ORANGE : kGreen);
  } else {
    line(2, kRunState, busy ? "Saving session to SD..." :
         !g_save_finished.load(std::memory_order_acquire) ? "No active run" :
         g_save_ok.load(std::memory_order_acquire) ? "Last save complete" : "Last save FAILED",
         busy ? kCyan : TFT_WHITE);
  }
  line(3, kRunNote, g_run_active && g_run_paused ? "PAUSED: SOURCE LOST" : "", TFT_ORANGE);
  if (g_reference.configured) {
    const uint16_t color = g_reference.calibrated ? kGreen : kCyan;
    snprintf(value, sizeof(value), "Reference %.6f MHz", g_reference.frequency_hz / 1.0e6);
    line(4, reference_line(0), value, color);
    snprintf(value, sizeof(value), "%.1f dBm  path %.1f dB", static_cast<double>(g_reference.source_dbm),
             static_cast<double>(g_reference.path_loss_db));
    line(5, reference_line(1), value, color);
    line(6, reference_line(2), g_reference.calibrated ? "ESTIMATED dBm ENABLED" : "", color);
  } else {
    line(4, reference_line(0), "Reference source: not configured;", TFT_ORANGE);
    line(5, reference_line(1), "measurements are dBFS.", TFT_ORANGE);
    line(6, reference_line(2), "");
  }
  line(7, kRecipes, "Guided recipes are available through RTL_LAB RECIPE LIST.", kCyan, kSmall);
}

void draw_records() {
  line(0, kRecordsTitle, "RF LAB RECORDS", kCyan, cui::kTitle);
  line(1, kStorage, g_filesystem ? "SD storage ready" : "SD storage unavailable", g_filesystem ? kGreen : TFT_ORANGE);
  line(2, kRecordsPath, "Completed sessions: /orcsdr/rf_lab/<session>/", TFT_WHITE, kSmall);
  line(3, kRecordsHint, "Use RTL_LAB RECORDS LIST or the SD export commands.", kMuted, kSmall);
  for (int i = 0; i < static_cast<int>(g_recent_count); ++i) {
    char value[80];
    snprintf(value, sizeof(value), "%.31s  %.31s", g_recent_ids[i], g_recent_results[i]);
    line(4 + i, record_row(i), value, i == 0 ? kGreen : TFT_WHITE, kSmall);
  }
}

// Everything but LIVE's plots. Safe to call at any time: only widgets whose inputs changed are painted.
void draw_values(uint32_t now_ms) {
  const Runtime r = runtime();
  draw_header(r);
  switch (current_tab()) {
    case kControlsTab: draw_controls(r); break;
    case kReceiverTab: draw_receiver(r); break;
    case kMeasureTab: draw_measurements(); break;
    case kRecordsTab: draw_records(); break;
    default: break;
  }
  Button buttons[8];
  const int count = page_buttons(r, buttons);
  for (int i = 0; i < count; ++i) draw_button(g_button_guard[i], buttons[i], i == g_pressed_button);
  draw_message(now_ms);
  g_last_values_ms = now_ms;
  g_dirty = false;
}

void row_panel(const Rect& r) { M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel); }

void draw_page(uint32_t now_ms) {
  M5.Display.clearScrollRect();
  M5.Display.fillScreen(kBg);
  g_header_guard.invalidate();
  g_back_guard.invalidate();
  g_message_guard.invalidate();
  for (auto& guard : g_text_guard) guard.invalidate();
  for (auto& guard : g_button_guard) guard.invalidate();
  for (auto& guard : g_metric_guard) guard.invalidate();
  g_layout_dirty = false;
  cui::text("RF LAB", layout::kTitle.x, layout::kTitle.cy(), kGreen, cui::kTitle, middle_left);
  cui::text("LIVE RECEIVER TEST BENCH", kSubtitle.x, kSubtitle.cy(), kCyan, kSmall, middle_left);
  const int tab = current_tab();
  if (tab == kLiveTab) draw_live_static(runtime());
  for (int i = 0; tab == kControlsTab && i < kControlRows; ++i) row_panel(control_row(i));
  for (int i = 0; tab == kReceiverTab && i < kReceiverRows; ++i) row_panel(receiver_row(i));
  if (tab == kReceiverTab) row_panel(kInfo);
  cui::tabs(kTabNames, kTabCount, tab);
  draw_values(now_ms);
}

// ---- Touch ----

void tap_control(int button, const Runtime& r) {
  const int64_t hz = r.frequency_hz;
  switch (button) {
    case kFreqDown:
    case kFreqUp:
      if (has_cap(ESP_RTL_SDR_CAP_RETUNE))
        queue(ActionKind::tune_hz, static_cast<int32_t>(std::clamp<int64_t>(
            hz + (button == kFreqUp ? 100000 : -100000), ESP_RTL_SDR_FREQ_MIN_HZ, ESP_RTL_SDR_FREQ_MAX_HZ)));
      break;
    case kNextRate:
      if (has_cap(ESP_RTL_SDR_CAP_CONTINUOUS_RATE))
        queue(ActionKind::sample_rate_sps, static_cast<int32_t>(next_rate(r.sample_rate_sps)));
      break;
    case kNextBw:
      if (bandwidth_selectable(r)) queue(ActionKind::tuner_bandwidth_hz, static_cast<int32_t>(next_bandwidth(r)));
      break;
    case kPpmDown:
    case kPpmUp:
      if (has_cap(ESP_RTL_SDR_CAP_FREQ_CORRECTION))
        queue(ActionKind::ppm, std::clamp<int>(r.ppm + (button == kPpmUp ? 1 : -1), ESP_RTL_SDR_PPM_MIN,
                                               ESP_RTL_SDR_PPM_MAX));
      break;
    case kGainMode: {
      const bool automatic = r.gain_mode == GainMode::automatic;
      if (has_cap(automatic ? ESP_RTL_SDR_CAP_GAIN : ESP_RTL_SDR_CAP_GAIN_AUTO))
        queue(ActionKind::gain_mode, automatic ? 1 : 0);
      break;
    }
    case kGainUp:
      if (has_cap(ESP_RTL_SDR_CAP_GAIN)) queue(ActionKind::gain_tenth_db, next_gain(r));
      break;
    default: break;
  }
}

void tap_receiver(int button, const Runtime& r) {
  if (button == kAgc && has_cap(ESP_RTL_SDR_CAP_RTL_AGC)) {
    queue(ActionKind::rtl_agc, r.rtl_agc ? 0 : 1);
  } else if (button == kBias && has_cap(ESP_RTL_SDR_CAP_BIAS_TEE)) {
    if (r.bias_tee) {
      queue(ActionKind::bias_tee, 0);
    } else if (!g_bias_ack) {
      g_bias_ack = true;
      message(generic_blog_v3(r)
                  ? "V3/V3c ID is generic: bias circuit not guaranteed. No DC-short loads. HOLD 2 s"
                  : "Disconnect DC-short loads, then HOLD BIAS ON for 2 seconds");
    }
  } else if (button == kKeep) {
    g_keep_settings = !g_keep_settings;
  }
}

void tap_measurement(int button) {
  if (button == kSnapshot) {
    message(snapshot_session(nullptr) ? "Snapshot queued for SD" : "Snapshot unavailable");
  } else if (button == kRun) {
    message(start_run(10) ? "10 second run started" : "Run unavailable");
  } else if (button == kMarker && g_run_active && g_reading_count < kMaxReadings) {
    g_readings[g_reading_count++] = make_reading(millis(), "TOUCH MARKER", true);
    message("Marker recorded");
  } else if (button == kStop) {
    message(finish_run(g_run_paused ? "INCONCLUSIVE_SOURCE_LOST" : "RECORDED") ? "Run queued for SD"
                                                                              : "No active run");
  }
}

void handle_tap(int x, int y) {
  if (const int tab = cui::tab_at(x, y, kTabCount); tab >= 0) {
    static constexpr Page pages[kTabCount] = {Page::live, Page::controls, Page::controls, Page::measurements,
                                              Page::records};
    if (tab != current_tab()) select_page(pages[tab], tab == kReceiverTab);
    return;
  }
  const int button = button_at(x, y);
  if (button == kNoButton) return;
  if (button == kBackButton) {
    request_close();
    return;
  }
  const int tab = current_tab();
  if (tab == kControlsTab) tap_control(button, runtime());
  else if (tab == kReceiverTab) tap_receiver(button, runtime());
  else if (tab == kMeasureTab) tap_measurement(button);
  g_dirty = true;
}

rf_analysis::Config analysis_config(const Runtime& r) {
  rf_analysis::Config config{};
  config.center_hz = r.frequency_hz;
  config.span_hz = r.sample_rate_sps ? r.sample_rate_sps : 960000;
  config.sample_rate_sps = config.span_hz;
  config.measurement_bandwidth_hz = config.span_hz;
  config.fft_size = 2048;
  config.interval_ms = 33;
  return config;
}

void free_canvas(M5Canvas*& canvas) {
  if (canvas == nullptr) return;
  canvas->~M5Canvas();   // frees the pixels too
  heap_caps_free(canvas);
  canvas = nullptr;
}

// The canvas objects live in PSRAM as well: three static ones would take 1 KB of internal RAM on every boot.
void make_canvas(M5Canvas*& canvas, int w, int h) {
  if (canvas != nullptr) return;
  void* memory = heap_caps_malloc(sizeof(M5Canvas), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (memory == nullptr) return;
  canvas = new (memory) M5Canvas(&M5.Display);
  canvas->setPsram(true);
  canvas->setColorDepth(16);
  if (canvas->createSprite(w, h) == nullptr) free_canvas(canvas);
  else canvas->fillScreen(kBg);
}

}  // namespace

bool initialize(storage::FileSystem* filesystem) {
  // Once only: initialize() runs again when the SD card mounts, possibly
  // mid-session. In place, so there is no 24 KB stack temporary.
  static bool snapshot_defaults = false;
  if (!snapshot_defaults) {
    new (&g_snapshot) rf_analysis::Snapshot{};
    snapshot_defaults = true;
  }
  g_filesystem = filesystem;
  if (!rf_analysis::initialize()) return false;
  if (!g_save_task &&
      xTaskCreatePinnedToCoreWithCaps(save_worker, "rf_lab_save", 12288, nullptr, 1,
                                     &g_save_task, 1,
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
    return false;
  return true;
}

void set_runtime(const Runtime& value) {
  const Runtime previous = runtime();
  // Hotswap safety: a bias acknowledgement belongs to the receiver it was
  // given for. Any change of receiver (disconnect, different dongle or
  // profile) cancels it, on screen and over serial.
  if (previous.source_available != value.source_available ||
      previous.capabilities != value.capabilities ||
      strcmp(previous.device, value.device) != 0) {
    g_bias_ack = false;
    g_bias_cli_ack_until_ms = 0;
  }
  portENTER_CRITICAL(&g_runtime_mux);
  g_runtime = value;
  portEXIT_CRITICAL(&g_runtime_mux);
  invalidate_calibration_if_needed(value);
  if (active() && (previous.frequency_hz != value.frequency_hz ||
                   previous.sample_rate_sps != value.sample_rate_sps))
    rf_analysis::set_config(analysis_config(value));
}

bool enter(uint8_t origin_screen_value, uint8_t origin_tab_value) {
  make_canvas(g_waterfall, kWaterfall.w - 2, kWaterfall.h - 2);
  if (g_waterfall == nullptr) return false;
  make_canvas(g_spectrum, kPlot.w - 2, kPlot.h - 2);
  make_canvas(g_metric, metric_rect(0).w, metric_rect(0).h);
  g_origin_screen = origin_screen_value;
  g_origin_tab = origin_tab_value;
  g_initial = runtime();
  g_keep_settings = false;
  g_bias_ack = false;
  g_pressed = false;
  g_wait_release = true;
  g_pressed_button = kNoButton;
  g_last_revision = 0;
  g_waterfall_clock.reset(millis());
  g_source_state_known = false;
  g_loss_revision = 0;
  select_page(Page::live);
  g_active.store(true, std::memory_order_release);
  rf_analysis::set_config(analysis_config(g_initial));
  rf_analysis::set_enabled(true);
  draw_page(millis());
  return true;
}

void leave() {
  g_active.store(false, std::memory_order_release);
  rf_analysis::set_enabled(false);
  free_canvas(g_waterfall);
  free_canvas(g_spectrum);
  free_canvas(g_metric);
  M5.Display.clearScrollRect();
}

bool active() { return g_active.load(std::memory_order_acquire); }
void repaint() { g_layout_dirty = true; }
uint8_t origin_screen() { return g_origin_screen; }
uint8_t origin_tab() { return g_origin_tab; }
Page page() { return g_page; }

void service_ui(uint32_t now_ms) {
  if (!active()) return;
  const Runtime r = runtime();
  if (!g_source_state_known || r.source_available != g_last_source_available) {
    g_source_state_known = true;
    g_last_source_available = r.source_available;
    if (!r.source_available) g_loss_revision = g_snapshot.revision;
    g_dirty = true;
    if (g_page == Page::live && !g_layout_dirty) draw_spectrum(r);   // the source-lost banner appears or goes
  }
  service_run(r, now_ms);
  if (g_layout_dirty) draw_page(now_ms);
  else if (g_dirty || now_ms - g_last_values_ms >= kValuesIntervalMs) draw_values(now_ms);
  if (now_ms - g_last_draw_ms >= plot::kSpectrumIntervalMs && rf_analysis::copy_snapshot(&g_snapshot) &&
      g_snapshot.revision != g_last_revision) {
    g_last_draw_ms = now_ms;
    g_last_revision = g_snapshot.revision;
    if (g_page == Page::live) {
      draw_spectrum(r);
      advance_waterfall();
      draw_metrics();
    }
  }
  service_reconnect_recipe(r, now_ms);
}

void handle_touch(int32_t x, int32_t y, bool pressed, uint32_t now_ms) {
  if (!active()) return;
  if (g_wait_release) {
    g_wait_release = pressed;
    return;
  }
  const Runtime r = runtime();
  if (pressed && !g_pressed) {
    g_pressed = true;
    g_press_x = x;
    g_press_y = y;
    g_press_ms = now_ms;
    g_bias_hold_fired = false;
    g_pressed_button = button_at(x, y);
    if (g_pressed_button != kNoButton) draw_values(now_ms);
    return;
  }
  const Rect bias = button_area(receiver_row(1));
  if (pressed && current_tab() == kReceiverTab && bias.contains(x, y) && bias.contains(g_press_x, g_press_y) &&
      g_bias_ack && !r.bias_tee && (r.capabilities & ESP_RTL_SDR_CAP_BIAS_TEE) && !g_bias_hold_fired) {
    const uint32_t held = now_ms - g_press_ms;
    M5.Display.fillRect(bias.x + 8, bias.y + bias.h - 7, std::min(held, kBiasHoldMs) * (bias.w - 16) / kBiasHoldMs, 4,
                        TFT_RED);
    if (held >= kBiasHoldMs) {
      g_bias_hold_fired = true;
      g_bias_ack = false;
      queue(ActionKind::bias_tee, 1);
      message("BIAS ON request accepted by OrcSDR queue");
    }
    return;
  }
  if (pressed || !g_pressed) return;
  const bool tap = std::abs(x - g_press_x) < 18 && std::abs(y - g_press_y) < 18 &&
                   now_ms - g_press_ms < 700 && !g_bias_hold_fired;
  g_pressed = false;
  if (g_pressed_button != kNoButton) {   // before the action: a snapshot saves the screen without a pressed button
    g_pressed_button = kNoButton;
    draw_values(now_ms);
  }
  if (tap) handle_tap(x, y);
}

bool take_action(Action* action) {
  if (!action || g_action_read == g_action_write) return false;
  *action = g_actions[g_action_read];
  g_action_read = (g_action_read + 1) % kActionCapacity;
  return true;
}

#include "rf_lab_commands_compact.inc"

bool self_check() {
  if (next_rate(256000) != 960000 || next_rate(2560000) != 3200000 ||
      next_rate(3200000) != 256000 ||
      !safe_note("bounded note") || safe_note("comma,is_not_csv_safe") ||
      safe_note("quote\"is_not_json_safe")) return false;
  Page parsed{};
  // Static: two Runtimes are about 700 bytes of the caller's stack.
  ORCSDR_EXT_RAM_OBJECT(Runtime, a);
  ORCSDR_EXT_RAM_OBJECT(Runtime, b);
  a = Runtime{};
  b = Runtime{};
  a.frequency_hz = b.frequency_hz = 100000000;
  a.sample_rate_sps = b.sample_rate_sps = 960000;
  a.gain_mode = b.gain_mode = GainMode::manual;
  a.gain_tenth_db = b.gain_tenth_db = 297;
  a.gain_count = 3;
  a.gain_ladder[0] = 0; a.gain_ladder[1] = 297; a.gain_ladder[2] = 496;
  if (next_gain(a) != 496) return false;
  if (!bias_voltage_pass(0.0f, 4.5f, 0.1f) ||
      bias_voltage_pass(0.3f, 4.5f, 0.0f) ||
      bias_voltage_pass(0.0f, 3.9f, 0.0f)) return false;
  if (!same_calibration_state(a, b)) return false;
  b.ppm = 1;
  return !same_calibration_state(a, b) && parse_page("measurements", &parsed) &&
         parsed == Page::measurements && kMessage.y + kMessage.h < cui::kTabsY &&
         cui::tab_at(cui::tab(kRecordsTab, kTabCount).cx(), cui::kTabsY, kTabCount) == kRecordsTab &&
         sizeof(g_pending_marker) == 48 &&
         rf_analysis::self_check();
}

}  // namespace orcsdr::rf_lab

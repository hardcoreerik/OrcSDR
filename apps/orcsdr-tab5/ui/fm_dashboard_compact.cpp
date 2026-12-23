// FM dashboard for the CoreP4X 480x480 panel: the same five tabs, readings and controls as fm_dashboard.cpp
// (1280x720) behind the same API, laid out by fm_compact_layout.hpp.
#include "fm_dashboard.hpp"

#include "compact_ui.hpp"
#include "dashboard_audio_control.hpp"
#include "fm_compact_layout.hpp"
#include "fm_config.hpp"
#include "freq_keypad.hpp"
#include "redraw_guard.hpp"
#include "scope_canvas.hpp"
#include "spectrum_resample.hpp"
#include "waterfall_style.hpp"

#include <M5Unified.h>
#include <esp_attr.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orcsdr::fm {
namespace {

using namespace cui;
using namespace layout;
using ui::RedrawGuard;
using ui::Signature;

constexpr int kTabCount = static_cast<int>(View::count);
constexpr const char* kTabNames[kTabCount] = {"LISTEN", "SPECTRUM", "RDS", "HEALTH", "SETTINGS"};
constexpr int kPlotW = kPlot.w, kPlotH = kPlot.h;

Snapshot g_snapshot{};
View g_view = View::listen;
bool g_active = false;
bool g_keypad = false;
audio_header::Control g_audio_control{};
char g_entry[12]{};
uint32_t g_last_dynamic_ms = 0;
RedrawGuard g_guard[20];   // one per widget of the open tab; all invalidated when the tab is drawn
EXT_RAM_BSS_ATTR uint16_t g_waterfall_row[kPlotW]{};
EXT_RAM_BSS_ATTR float g_peak_hold_db[kPlotW]{};

const char* or_dash(const char* value) { return value[0] ? value : "-"; }
bool clipping() { return g_snapshot.clipping_percent > 0.1f; }

const GainLayout* gain_layout() {
  switch (g_view) {
    case View::listen: return &kListenGain;
    case View::spectrum: return &kSpectrumGain;
    case View::settings: return &kSettingsGain;
    default: return nullptr;
  }
}

void draw_gain(RedrawGuard& guard, uint16_t background) {
  if (guard.changed(Signature().add(g_snapshot.gain_auto).add(g_snapshot.gain_auto_selecting)
                        .add(g_snapshot.gain_tenth_db)
                        .add(clipping() ? static_cast<int>(g_snapshot.clipping_percent * 100.0f) : -1)))
    gain_row(*gain_layout(), {g_snapshot.gain_auto, g_snapshot.gain_auto_selecting, g_snapshot.gain_tenth_db,
                              g_snapshot.clipping_percent}, background);
}

// Stereo VU: instant attack, smooth release and a peak-hold marker. The levels are pre-AGC programme levels
// (typically +11 to +15, peaks to +29), so the range is -10..+20 as on the 1280x720 screen.
constexpr float kVuFloorDb = -10.0f, kVuTopDb = 20.0f, kVuReleaseDbPerS = 20.0f;
constexpr uint32_t kVuPeakHoldMs = 1000, kVuFrameMs = 33;
constexpr int kVuSegments = 24;

struct VuChannel {
  float level_db = -90.0f, peak_db = -90.0f;
  uint32_t peak_ms = 0;
  int drawn_lit = -1, drawn_peak = -2;
};
VuChannel g_vu[2];
uint32_t g_vu_ms = 0;

int vu_lit(float db) {
  return static_cast<int>(lroundf(std::clamp((db - kVuFloorDb) / (kVuTopDb - kVuFloorDb), 0.0f, 1.0f) * kVuSegments));
}

void vu_step(VuChannel& c, float input_db, uint32_t now, float dt_s) {
  const float fall = kVuReleaseDbPerS * dt_s;
  c.level_db = std::max(input_db, c.level_db - fall);
  if (c.level_db >= c.peak_db) {
    c.peak_db = c.level_db;
    c.peak_ms = now;
  } else if (now - c.peak_ms > kVuPeakHoldMs) {
    c.peak_db = std::max(c.level_db, c.peak_db - fall);
  }
}

void draw_vu(VuChannel& c, const Rect& r) {
  const int lit = vu_lit(c.level_db), peak = vu_lit(c.peak_db) - 1;
  if (lit == c.drawn_lit && peak == c.drawn_peak) return;
  const int w = r.w / kVuSegments;
  for (int i = 0; i < kVuSegments; ++i) {
    const uint16_t zone = i >= kVuSegments - 3 ? TFT_RED : i >= kVuSegments - 8 ? kYellow : kGreen;
    M5.Display.fillRect(r.x + i * w, r.y, w - 2, r.h, i < lit || i == peak ? zone : kGrid);
  }
  c.drawn_lit = lit;
  c.drawn_peak = peak;
}

// Runs on its own 30 fps tick so the meters follow the programme; used by LISTEN and SPECTRUM.
void service_vu(uint32_t now) {
  const bool listen = g_view == View::listen;
  if ((!listen && g_view != View::spectrum) || now - g_vu_ms < kVuFrameMs) return;
  const float dt_s = std::min(0.2f, (now - g_vu_ms) / 1000.0f);
  g_vu_ms = now;
  vu_step(g_vu[0], g_snapshot.left_dbfs, now, dt_s);
  vu_step(g_vu[1], g_snapshot.right_dbfs, now, dt_s);
  M5.Display.startWrite();
  draw_vu(g_vu[0], listen ? kVuLeft : kSpecLeft);
  draw_vu(g_vu[1], listen ? kVuRight : kSpecRight);
  M5.Display.endWrite();
}

void vu_labels(const Rect& left, const Rect& right) {
  text("L", left.x - 10, left.cy(), TFT_WHITE, kSmall);
  text("R", right.x - 10, right.cy(), TFT_WHITE, kSmall);
}

// ---- LISTEN ----
void draw_listen_static() {
  card(kPreset);
  text("PRESET", kPreset.x + 12, kPreset.y + 14, kCyan, kSmall, middle_left);
  card(kLevel);
  text("RELATIVE LEVEL", kLevel.x + 12, kLevel.y + 14, kCyan, kSmall, middle_left);
  vu_labels(kVuLeft, kVuRight);
  static constexpr const char* names[] = {"SEEK -", "STEP -", "ENTER", "STEP +", "SEEK +"};
  for (int i = 0; i < 5; ++i) button(cell(kListenButtons, i, 5), names[i], kCyan, i == 2);
}

void draw_listen_dynamic() {
  char value[32];
  if (g_guard[0].changed(Signature().add(g_snapshot.preset_index).add(g_snapshot.preset_count != 0))) {
    clear({kPreset.x + 10, kPreset.y + 24, kPreset.w - 20, 34}, kPanel);
    snprintf(value, sizeof(value), "%02u", g_snapshot.preset_index);
    text(value, kPreset.x + 12, kPreset.y + 42, TFT_WHITE, kTitle, middle_left);
    text(g_snapshot.preset_count ? "SAVE *" : "SAVE +", kPreset.x + kPreset.w - 12, kPreset.y + 42, kGreen, kSmall,
         middle_right);
  }
  const int lit = static_cast<int>(std::clamp((g_snapshot.relative_dbfs + 40.0f) / 40.0f, 0.0f, 1.0f) * 20);
  if (g_guard[1].changed(Signature().add(lit)))
    meter({kLevel.x + 12, kLevel.y + 30, kLevel.w - 24, 22}, g_snapshot.relative_dbfs, -40.0f, 0.0f, 20);
  const int percent = std::clamp(static_cast<int>(lroundf((g_snapshot.relative_dbfs + 90.0f) / 0.9f)), 0, 100);
  if (g_guard[2].changed(Signature().add(percent))) {
    clear({kLevel.x + kLevel.w - 70, kLevel.y + 5, 58, 18}, kPanel);
    snprintf(value, sizeof(value), "%d%%", percent);
    text(value, kLevel.x + kLevel.w - 12, kLevel.y + 14, kGreen, kSmall, middle_right);
  }
  if (g_guard[3].changed(Signature().add(g_snapshot.frequency_hz))) {
    clear(kFrequency);
    snprintf(value, sizeof(value), "%.1f", g_snapshot.frequency_hz / 1e6);
    text(value, 220, kFrequency.cy(), TFT_WHITE, kHuge);
    text("MHz", 330, kFrequency.cy() + 10, TFT_WHITE, kTitle, middle_left);
  }
  const char* station = g_snapshot.program_service[0] ? g_snapshot.program_service : or_dash(g_snapshot.db_match);
  if (g_guard[4].changed(Signature().add(station))) {
    clear(kStation);
    text_fit(station, 240, kStation.cy(), kStation.w, g_snapshot.program_service[0] ? TFT_WHITE : kCyan,
             g_snapshot.program_service[0] ? kTitle : kBody, middle_center);
  }
  const char* rt = g_snapshot.radio_text[0] ? g_snapshot.radio_text
                   : g_snapshot.db_match[0] ? g_snapshot.db_match : "RDS text unavailable";
  if (g_guard[5].changed(Signature().add(rt))) {
    clear(kRadioText);
    text_wrapped(rt, 240, kRadioText.y + 11, kRadioText.w, 22, 2, TFT_WHITE, kBody);
  }
  if (g_guard[6].changed(Signature().add(g_snapshot.running)))
    pill(kRunning, g_snapshot.running ? "RUNNING" : "STOPPED", true, g_snapshot.running ? kGreen : TFT_RED);
  if (g_guard[7].changed(Signature().add(g_snapshot.stereo)))
    pill(kStereo, g_snapshot.stereo ? "STEREO" : "MONO", g_snapshot.stereo, kGreen);
  draw_gain(g_guard[8], kBg);
}

// ---- SPECTRUM ----
void draw_spectrum_static() {
  vu_labels(kSpecLeft, kSpecRight);
  M5.Display.drawRect(kPlot.x, kPlot.y, kPlot.w, kPlot.h, kGrid);
  M5.Display.drawRect(kWaterfall.x, kWaterfall.y, kWaterfall.w, kWaterfall.h, kCyan);
  M5.Display.setScrollRect(kWaterfall.x + 1, kWaterfall.y + 1, kWaterfall.w - 2, kWaterfall.h - 2, kBg);
  button(kSpanDown, "-", kCyan, false, kTitle);
  button(kSpanUp, "+", kCyan, false, kTitle);
}

void draw_spectrum_dynamic() {
  char value[32];
  if (g_guard[0].changed(Signature().add(g_snapshot.frequency_hz))) {
    clear(kSpecFrequency);
    snprintf(value, sizeof(value), "%.1f MHz", g_snapshot.frequency_hz / 1e6);
    text(value, kSpecFrequency.x, kSpecFrequency.cy(), TFT_WHITE, kTitle, middle_left);
  }
  if (g_guard[1].changed(Signature().add(g_snapshot.filter_bandwidth_hz))) {
    clear(kSpecFilter);
    snprintf(value, sizeof(value), "FILTER %lu kHz", static_cast<unsigned long>(g_snapshot.filter_bandwidth_hz / 1000));
    text(value, kSpecFilter.x + kSpecFilter.w, kSpecFilter.cy(), kGreen, kBody, middle_right);
  }
  if (g_guard[2].changed(Signature().add(g_snapshot.stereo)))
    pill(kSpecStereo, g_snapshot.stereo ? "STEREO" : "MONO", g_snapshot.stereo, kGreen);
  if (g_guard[3].changed(Signature().add(g_snapshot.rds_locked).add(g_snapshot.rds_carrier)))
    pill(kSpecRds, g_snapshot.rds_locked ? "RDS" : g_snapshot.rds_carrier ? "RDS..." : "NO RDS",
         g_snapshot.rds_locked, kCyan);
  // The IQ level as a pill that fills with the level, red and labelled CLIP when the IQ is overloading.
  const int inner = kSpecIq.w - 2;
  const int fill = clipping() ? inner
      : static_cast<int>(std::clamp((g_snapshot.relative_dbfs + 40.0f) / 40.0f, 0.0f, 1.0f) * inner);
  if (g_guard[4].changed(Signature().add(fill).add(clipping()))) {
    M5.Display.fillRoundRect(kSpecIq.x, kSpecIq.y, kSpecIq.w, kSpecIq.h, 6, kGrid);
    if (fill > 0) M5.Display.fillRect(kSpecIq.x + 1, kSpecIq.y + 1, fill, kSpecIq.h - 2, clipping() ? TFT_RED : 0x0480);
    M5.Display.drawRoundRect(kSpecIq.x, kSpecIq.y, kSpecIq.w, kSpecIq.h, 6, clipping() ? TFT_RED : kMuted);
    text(clipping() ? "CLIP" : "IQ", kSpecIq.cx(), kSpecIq.cy(), TFT_WHITE, kSmall);
  }
  if (g_guard[5].changed(Signature().add(g_snapshot.span_hz))) {
    clear(kSpanValue);
    text("SPAN", kSpanValue.cx(), kSpanValue.y + 13, kCyan, kSmall);
    snprintf(value, sizeof(value), "%.2f M", g_snapshot.span_hz / 1e6);
    text(value, kSpanValue.cx(), kSpanValue.y + 33, TFT_WHITE, kBody);
  }
  draw_gain(g_guard[6], kBg);
}

// ---- STATION / RDS ----
constexpr const char* kRdsTags[] = {"PS", "RT", "PI", "PTY"};
constexpr const char* kStatusNames[] = {"STEREO", "PILOT", "DECODER"};

void draw_station_static() {
  for (int i = 0; i < 4; ++i) {
    const Rect r = rds_row(i);
    card(r);
    text(kRdsTags[i], r.x + 32, r.cy(), kCyan, kBody);
    M5.Display.drawFastVLine(r.x + 64, r.y + 6, r.h - 12, kGrid);
  }
  for (int i = 0; i < 3; ++i) {
    const Rect r = cell(kStatusRow, i, 3);
    card(r);
    text(kStatusNames[i], r.cx(), r.y + 16, kCyan, kSmall);
  }
}

void draw_station_dynamic() {
  char value[40];
  if (g_guard[0].changed(Signature().add(g_snapshot.frequency_hz).add(g_snapshot.program_service))) {
    clear(kNow);
    snprintf(value, sizeof(value), "%.1f MHz", g_snapshot.frequency_hz / 1e6);
    text(value, kNow.x, kNow.cy(), TFT_WHITE, kTitle, middle_left);
    text_fit(or_dash(g_snapshot.program_service), kNow.x + kNow.w, kNow.cy(), 270, TFT_WHITE, kTitle, middle_right);
  }
  const char* values[] = {g_snapshot.program_service, g_snapshot.radio_text, g_snapshot.pi_code, g_snapshot.program_type};
  for (int i = 0; i < 4; ++i) {
    if (!g_guard[1 + i].changed(Signature().add(values[i]))) continue;
    const Rect r = rds_row(i);
    clear({r.x + 68, r.y + 4, r.w - 76, r.h - 8}, kPanel);
    if (i == 1 && values[i][0])
      text_wrapped(values[i], r.x + 68 + (r.w - 76) / 2, r.y + 18, r.w - 84, 22, 2, TFT_WHITE, kBody);
    else
      text_fit(i == 1 ? "Waiting for RadioText" : or_dash(values[i]), r.x + 76, r.cy(), r.w - 88,
               values[i][0] ? TFT_WHITE : kMuted, kBody);
  }
  const bool on[] = {g_snapshot.stereo, g_snapshot.rds_carrier, g_snapshot.rds_locked};
  const char* status[] = {on[0] ? "Stereo" : "Mono", on[1] ? "Present" : "Searching", on[2] ? "Locked" : "Searching"};
  for (int i = 0; i < 3; ++i) {
    if (!g_guard[5 + i].changed(Signature().add(on[i]))) continue;
    const Rect r = cell(kStatusRow, i, 3);
    clear({r.x + 6, r.y + 27, r.w - 12, 26}, kPanel);
    text(status[i], r.cx(), r.y + 40, on[i] ? kGreen : kMuted, kBody);
  }
  // Programme-level bars, as on the wide screen's NOW PLAYING card.
  const int height = static_cast<int>(std::clamp((g_snapshot.left_dbfs + 40.0f) / 40.0f, 0.0f, 1.0f) * 42);
  if (g_guard[8].changed(Signature().add(height))) {
    constexpr int bars = 24, pitch = kAudioBars.w / bars;
    M5.Display.startWrite();
    for (int i = 0; i < bars; ++i) {
      const int h = 6 + static_cast<int>((sinf(i * 1.7f) * 0.5f + 0.5f) * height);
      const int x = kAudioBars.x + i * pitch, base = kAudioBars.y + kAudioBars.h;
      M5.Display.fillRect(x, kAudioBars.y, pitch - 5, kAudioBars.h - h, kBg);
      M5.Display.fillRect(x, base - h, pitch - 5, h, i < bars * 8 / 11 ? kGreen : kGrid);
    }
    M5.Display.endWrite();
  }
}

// ---- RF HEALTH ----
void draw_health_dynamic() {
  static constexpr const char* titles[12] = {
      "FREQUENCY", "STATUS", "STATION", "EFFECTIVE SAMPLE RATE", "USB OVERRUNS", "CONSUMER DROPS",
      "AUDIO UNDERRUNS", "DSP MAX TIME", "AUDIO RING PRESSURE", "WI-FI STATE", "DRIVER STATE", "OVERALL"};
  const Snapshot& s = g_snapshot;
  char v[12][40];
  snprintf(v[0], sizeof(v[0]), "%.1f MHz", s.frequency_hz / 1e6);
  strlcpy(v[1], s.running ? "RUNNING" : "STOPPED", sizeof(v[1]));
  strlcpy(v[2], or_dash(s.program_service), sizeof(v[2]));
  snprintf(v[3], sizeof(v[3]), "%.0f / %.0f kS/s", s.effective_sps / 1e3, s.target_sps / 1e3);
  snprintf(v[4], sizeof(v[4]), "%lu", static_cast<unsigned long>(s.usb_overruns));
  snprintf(v[5], sizeof(v[5]), "%lu", static_cast<unsigned long>(s.consumer_drops));
  snprintf(v[6], sizeof(v[6]), "%lu", static_cast<unsigned long>(s.audio_underruns));
  snprintf(v[7], sizeof(v[7]), "%lu%%", static_cast<unsigned long>(s.dsp_percent));
  if (s.audio_ring_pressure_percent >= 0)
    snprintf(v[8], sizeof(v[8]), "%ld%%", static_cast<long>(s.audio_ring_pressure_percent));
  else strlcpy(v[8], "N/A", sizeof(v[8]));
  strlcpy(v[9], s.wifi_connected ? "Connected" : "Offline", sizeof(v[9]));
  strlcpy(v[10], s.driver_ready ? "Ready" : "Waiting", sizeof(v[10]));
  bool good[12] = {s.running, s.running, s.rds_locked,
                   static_cast<uint64_t>(s.effective_sps) * 100 >= static_cast<uint64_t>(s.target_sps) * 95,
                   s.usb_overruns == 0, s.consumer_drops == 0, s.audio_underruns == 0, s.dsp_percent < 80,
                   s.audio_ring_pressure_percent < 80, true, s.driver_ready, false};
  good[11] = good[3] && good[4] && good[5] && good[6] && good[7] && good[10];
  strlcpy(v[11], good[11] ? "GOOD" : "CHECK", sizeof(v[11]));
  for (int i = 0; i < 12; ++i) {
    if (!g_guard[i].changed(Signature().add(v[i]).add(good[i]))) continue;
    const Rect r = health_cell(i);
    card(r);
    text(titles[i], r.x + 10, r.y + 13, kCyan, kSmall, middle_left);
    text_fit(v[i], r.x + 10, r.y + 33, r.w - 40, good[i] ? kGreen : kYellow, kBody);
    M5.Display.fillCircle(r.x + r.w - 16, r.y + 33, 6, good[i] ? kGreen : kYellow);
  }
  const char* detail = s.last_error[0] ? s.last_error
                       : !s.driver_ready ? "RTL-SDR waiting"
                       : s.consumer_drops ? "IQ consumer drops recorded"
                       : s.usb_overruns ? "USB overruns recorded" : "No driver error";
  if (g_guard[12].changed(Signature().add(detail))) {
    card(kHealthResult);
    text("LAST ERROR", kHealthResult.x + 10, kHealthResult.y + 13, kCyan, kSmall, middle_left);
    text_fit(detail, kHealthResult.x + 10, kHealthResult.y + 33, kHealthResult.w - 20, TFT_WHITE, kBody);
  }
}

// ---- SETTINGS ----
void draw_settings_static() {
  button(kVolDown, "VOL -");
  button(kVolUp, "VOL +");
  button(kBwDown, "BW -");
  button(kBwUp, "BW +");
  button(kDevice, "DEVICE SETTINGS");
  button(kHome, "HOME", kGreen, true);
}

void draw_settings_dynamic() {
  char value[40];
  const Snapshot& s = g_snapshot;
  if (g_guard[0].changed(Signature().add(s.sound_enabled)))
    button(kSound, s.sound_enabled ? "SOUND ON" : "SOUND OFF", s.sound_enabled ? kGreen : TFT_RED, true);
  if (g_guard[1].changed(Signature().add(s.step_hz))) {
    snprintf(value, sizeof(value), "STEP %luk", static_cast<unsigned long>(s.step_hz / 1000));
    button(kStep, value);
  }
  if (g_guard[2].changed(Signature().add(s.graphics_enabled)))
    button(kGraphics, s.graphics_enabled ? "GRAPHICS ON" : "GRAPHICS OFF", s.graphics_enabled ? kGreen : TFT_RED, true);
  if (g_guard[3].changed(Signature().add(s.recording)))
    button(kRecording, s.recording ? "STOP RECORDING" : "RECORD", TFT_RED, s.recording);
  if (g_guard[4].changed(Signature().add(s.preset_scanning)))
    button(kScanPresets, s.preset_scanning ? "SCANNING - TAP TO STOP" : "SCAN / REBUILD PRESETS",
           s.preset_scanning ? kYellow : kCyan, s.preset_scanning);
  draw_gain(g_guard[5], kBg);
}

void draw_content_static() {
  M5.Display.clearScrollRect();
  M5.Display.fillRect(0, kHeaderH, 480, 480 - kHeaderH, kBg);
  for (auto& guard : g_guard) guard.invalidate();
  for (auto& channel : g_vu) channel.drawn_lit = channel.drawn_peak = -2;
  if (g_keypad) {
    freq_keypad::draw(kHeaderH, kBg, "ENTER FM FREQUENCY", "76.0 - 108.0", "MHz", g_entry);
    return;
  }
  switch (g_view) {
    case View::listen: draw_listen_static(); break;
    case View::spectrum: draw_spectrum_static(); break;
    case View::station_rds: draw_station_static(); break;
    case View::settings: draw_settings_static(); break;
    default: break;
  }
  tabs(kTabNames, kTabCount, static_cast<int>(g_view));
}

void draw_dynamic() {
  if (g_keypad) return;
  switch (g_view) {
    case View::listen: draw_listen_dynamic(); break;
    case View::spectrum: draw_spectrum_dynamic(); break;
    case View::station_rds: draw_station_dynamic(); break;
    case View::rf_health: draw_health_dynamic(); break;
    case View::settings: draw_settings_dynamic(); break;
    default: break;
  }
}

void draw_content() {
  draw_content_static();
  draw_dynamic();
}

void draw_header() {
  M5.Display.fillRect(0, 0, 480, kHeaderH, kBg);
  audio_header::draw_brand("FM RADIO");
  audio_header::draw(g_audio_control, g_snapshot.volume, g_snapshot.sound_enabled, g_snapshot.battery_percent);
  audio_header::draw_home_button();
  audio_header::draw_mute_button(g_snapshot.sound_enabled);
  audio_header::draw_settings_button();
}

void set_keypad(bool open) {
  g_keypad = open;
  g_entry[0] = '\0';
  draw_content();
}

// SMART -> MANUAL holds the gain SMART chose, so the level does not jump.
Action gain_mode_toggle() {
  if (g_snapshot.gain_auto)
    return {ActionKind::gain_tenth_db, static_cast<uint32_t>(std::max(0, g_snapshot.gain_tenth_db))};
  return {ActionKind::gain_auto};
}

Action keypad_touch(int32_t x, int32_t y) {
  const auto result = freq_keypad::handle_touch(x, y, g_entry, sizeof(g_entry));
  if (result == freq_keypad::Result::cancelled) set_keypad(false);
  if (result != freq_keypad::Result::submitted) return {};
  char* end = nullptr;
  const double mhz = strtod(g_entry, &end);
  if (end == g_entry || *end != '\0' || mhz < fmconfig::kMinFrequencyHz / 1e6 || mhz > fmconfig::kMaxFrequencyHz / 1e6) {
    freq_keypad::show_title("USE 76.0 - 108.0 MHz", TFT_RED);
    return {};
  }
  set_keypad(false);
  return {ActionKind::tune_hz, static_cast<uint32_t>(llround(mhz * 1e6))};
}

scope::FrameStats g_scope_stats;
scope::Trace g_scope_trace;
constexpr float kPeakHoldFallDbPerFrame = 0.25f;   // about 5 dB a second at 20 frames a second
constexpr float kPeakHoldEmptyDb = -200.0f;
uint32_t g_peak_frequency_hz = 0, g_peak_span_hz = 0, g_last_spectrum_frame_ms = 0;

}  // namespace

void enter(const Snapshot& snapshot) {
  g_snapshot = snapshot;
  g_view = View::listen;
  g_active = true;
  g_keypad = false;
  audio_header::reset(g_audio_control);
  g_entry[0] = '\0';
  draw();
}

void leave() {
  if (g_active) M5.Display.clearScrollRect();
  g_active = false;
}

void draw() {
  if (!g_active) return;
  draw_header();
  draw_content();
}

void update(const Snapshot& snapshot) {
  if (!g_active) return;
  const bool battery_changed = snapshot.battery_percent != g_snapshot.battery_percent;
  const bool sound_changed = snapshot.sound_enabled != g_snapshot.sound_enabled;
  g_snapshot = snapshot;
  const uint32_t now = millis();
  if (battery_changed) audio_header::draw_battery(g_snapshot.battery_percent);
  if (sound_changed) audio_header::draw_mute_button(g_snapshot.sound_enabled);
  if (g_keypad) return;
  service_vu(now);
  if (now - g_last_dynamic_ms < 150) return;
  g_last_dynamic_ms = now;
  draw_dynamic();
}

void draw_spectrum(const float* levels, size_t first_bin, size_t visible_bins, float floor) {
  if (!spectrum_active() || levels == nullptr || visible_bins < 2) return;
  const uint32_t started_ms = millis();
  constexpr int w = kPlotW - 2, h = kPlotH - 2;
  M5Canvas* canvas = g_scope_trace.begin(w, h, kBg);
  if (canvas == nullptr) return;
  for (int i = 1; i < 4; ++i) {
    canvas->drawFastVLine(i * kPlotW / 4 - 1, 0, h, kGrid);
    canvas->drawFastHLine(0, i * kPlotH / 4 - 1, w, kGrid);
  }
  // Held peaks only fall while this view draws, and a new frequency or span moves every bin: start over then.
  const uint32_t since = started_ms - g_last_spectrum_frame_ms;
  const float fall = kPeakHoldFallDbPerFrame * (g_last_spectrum_frame_ms ? std::min<uint32_t>(since, 200) : 50) / 50.0f;
  if ((g_last_spectrum_frame_ms && since > 1000u) || g_last_spectrum_frame_ms == 0 ||
      g_peak_frequency_hz != g_snapshot.frequency_hz || g_peak_span_hz != g_snapshot.span_hz) {
    g_peak_frequency_hz = g_snapshot.frequency_hz;
    g_peak_span_hz = g_snapshot.span_hz;
    std::fill(std::begin(g_peak_hold_db), std::end(g_peak_hold_db), kPeakHoldEmptyDb);
  }
  g_last_spectrum_frame_ms = started_ms;
  int px = 0, py = h - 1;
  for (int i = 0; i < kPlotW; ++i) {
    const float level = spectrum::peak_for_pixel(levels, first_bin, visible_bins, i, kPlotW);
    const float normalized = std::clamp((level - floor) / 48.0f, 0.0f, 1.0f);
    const int x = i - 1, y = h - 1 - static_cast<int>(normalized * (h - 2));
    g_peak_hold_db[i] = std::max(level, g_peak_hold_db[i] - fall);
    const float held = std::clamp((g_peak_hold_db[i] - floor) / 48.0f, 0.0f, 1.0f);
    if (x >= 0 && x < w) {
      canvas->drawPixel(x, h - 1 - static_cast<int>(held * (h - 2)), kOrange);
      canvas->drawLine(px, py, x, y, kGreen);
    }
    px = x;
    py = y;
    g_waterfall_row[i] = waterfall_style::color565(waterfall_style::Screen::fm, normalized);
  }
  const int center = kPlotW / 2 - 1;
  const uint32_t span = g_snapshot.span_hz ? g_snapshot.span_hz : 1u;
  const int half = std::clamp(static_cast<int>(static_cast<uint64_t>(g_snapshot.filter_bandwidth_hz) * kPlotW /
                                               (2ull * span)), 3, kPlotW / 2 - 2);
  for (int x : {center, center - half, center + half}) canvas->drawFastVLine(x, 0, h, kCyan);
  scope::draw_style_chips(canvas, w, waterfall_style::Screen::fm);
  canvas->pushSprite(kPlot.x + 1, kPlot.y + 1);
  scope::scroll_waterfall(kWaterfall.x + 1, kWaterfall.y + kWaterfall.h - 2, kWaterfall.w - 2, g_waterfall_row + 1,
                          waterfall_style::rows_due(waterfall_style::Screen::fm, millis()));
  g_scope_stats.frame_done(started_ms);
}

uint32_t spectrum_fps() { return g_scope_stats.fps(); }
uint32_t spectrum_draw_ms() { return g_scope_stats.draw_ms(); }

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return {};
  if (g_keypad) return keypad_touch(x, y);
  if (const int next = tab_at(x, y, kTabCount); next >= 0) {
    if (next != static_cast<int>(g_view)) {
      g_view = static_cast<View>(next);
      draw_content();
    }
    return {};
  }
  if (const GainLayout* gain = gain_layout(); gain != nullptr && gain->mode.contains(x, y)) return gain_mode_toggle();
  if (g_view == View::listen) {
    if (kPreset.contains(x, y)) return {ActionKind::save_preset};
    if (kFrequency.contains(x, y) || cell(kListenButtons, 2, 5).contains(x, y)) {
      set_keypad(true);
      return {};
    }
    constexpr ActionKind kinds[] = {ActionKind::seek_down, ActionKind::step_down, ActionKind::none, ActionKind::step_up,
                                    ActionKind::seek_up};
    for (int i = 0; i < 5; ++i)
      if (cell(kListenButtons, i, 5).contains(x, y)) return {kinds[i]};
  } else if (g_view == View::spectrum) {
    if (scope::style_chip_tap(x, y, kPlot.x + 1, kPlot.y + 1, kPlot.w - 2, waterfall_style::Screen::fm)) return {};
    if (kSpanDown.contains(x, y)) return {ActionKind::span_down};
    if (kSpanUp.contains(x, y)) return {ActionKind::span_up};
    if (kPlot.contains(x, y) || kWaterfall.contains(x, y)) {
      const int64_t hz = static_cast<int64_t>(g_snapshot.frequency_hz) +
                         static_cast<int64_t>(x - kPlot.cx()) * g_snapshot.span_hz / kPlot.w;
      return {ActionKind::tune_hz, static_cast<uint32_t>(std::clamp<int64_t>(hz, fmconfig::kMinFrequencyHz,
                                                                             fmconfig::kMaxFrequencyHz))};
    }
  } else if (g_view == View::settings) {
    static constexpr struct { Rect r; ActionKind kind; } targets[] = {
        {kSound, ActionKind::sound_toggle}, {kVolDown, ActionKind::volume_down}, {kVolUp, ActionKind::volume_up},
        {kStep, ActionKind::step_cycle}, {kBwDown, ActionKind::filter_down}, {kBwUp, ActionKind::filter_up},
        {kGraphics, ActionKind::graphics_toggle}, {kRecording, ActionKind::recording_toggle},
        {kScanPresets, ActionKind::scan_presets}, {kDevice, ActionKind::open_device_settings},
        {kHome, ActionKind::exit_to_browse}};
    for (const auto& target : targets)
      if (target.r.contains(x, y)) return {target.kind};
  }
  return {};
}

Action handle_gain_drag(int32_t x, int32_t y) {
  const GainLayout* gain = g_active && !g_keypad ? gain_layout() : nullptr;
  if (gain == nullptr || g_snapshot.gain_step_count == 0 || !gain->touch().contains(x, y)) return {};
  const int value = g_snapshot.gain_steps_tenth_db[gain->step_at(x, g_snapshot.gain_step_count)];
  if (!g_snapshot.gain_auto && value == g_snapshot.gain_tenth_db) return {};
  return {ActionKind::gain_tenth_db, static_cast<uint32_t>(value)};
}

bool active() { return g_active; }
bool keypad_open() { return g_active && g_keypad; }

void begin_frequency_entry() {
  if (g_active && !g_keypad && g_view == View::listen) set_keypad(true);
}

bool spectrum_active() { return g_active && !g_keypad && g_view == View::spectrum; }
View view() { return g_view; }

void show_documentation_view(View requested, const Snapshot& snapshot, bool show_volume_tray,
                             bool show_frequency_keypad) {
  if (requested >= View::count) return;
  g_snapshot = snapshot;
  g_view = requested;
  g_active = true;
  g_keypad = show_frequency_keypad;
  g_entry[0] = '\0';
  audio_header::reset(g_audio_control);
  if (show_volume_tray) {
    g_audio_control.expanded = true;
    g_audio_control.hide_at_ms = UINT32_MAX;
  }
  draw();
}

bool self_check() { return freq_keypad::self_check() && audio_header::self_check(); }

}  // namespace orcsdr::fm

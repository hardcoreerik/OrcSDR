// CoreP4X (480x480) RF Lab: replaces rf_lab.cpp in the corep4x build with the same public entry points (rf_lab.hpp),
// drawn as the generic compact data page. It shows the receiver's runtime figures and offers the three controls a bench
// check needs: sample rate, gain and the RTL2832 AGC. The app validates every action exactly as for the wide RF Lab.
// Measurement and record pages, and the serial RTL_LAB commands, are not available at this size.
#include "rf_lab.hpp"

#include "compact_dash.hpp"

#include <esp_timer.h>

#include <cstdio>
#include <cstring>

namespace orcsdr::rf_lab {
namespace {

using compact_dash::Row;
using compact_dash::View;

constexpr uint16_t kGreen = 0x7784, kOrange = 0xFD20, kMuted = 0x8D71, kWhite = 0xFFFF;
constexpr uint32_t kRates[] = {960000, 1440000, 2400000, 2560000};
constexpr size_t kQueue = 4;

Runtime g_run{};
bool g_active = false;
uint8_t g_origin = 0, g_origin_tab = 0;
Action g_queue[kQueue]{};
size_t g_head = 0, g_count = 0;

uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void push(ActionKind kind, int32_t value) {
  if (g_count >= kQueue) return;
  g_queue[(g_head + g_count) % kQueue] = Action{kind, value};
  ++g_count;
}

void fill(View& v) {
  strlcpy(v.title, "RF Lab", sizeof(v.title));
  strlcpy(v.action[0], "Rate", sizeof(v.action[0]));
  strlcpy(v.action[1], "Gain", sizeof(v.action[1]));
  strlcpy(v.action[2], g_run.rtl_agc ? "AGC:ON" : "AGC:OFF", sizeof(v.action[2]));
  strlcpy(v.empty_text, "", sizeof(v.empty_text));
  strlcpy(v.chip, g_run.source_available ? "SOURCE OK" : "NO SOURCE", sizeof(v.chip));
  v.chip_color = g_run.source_available ? kGreen : kOrange;
  snprintf(v.stat[0], sizeof(v.stat[0]), "%lu.%06lu MHz   %lu ksps", static_cast<unsigned long>(g_run.frequency_hz / 1000000),
           static_cast<unsigned long>(g_run.frequency_hz % 1000000), static_cast<unsigned long>(g_run.sample_rate_sps / 1000));
  if (g_run.gain_mode == GainMode::manual)
    snprintf(v.stat[1], sizeof(v.stat[1]), "Gain %d.%d dB manual   %+d ppm", g_run.gain_tenth_db / 10,
             g_run.gain_tenth_db < 0 ? -(g_run.gain_tenth_db % 10) : g_run.gain_tenth_db % 10, g_run.ppm);
  else
    snprintf(v.stat[1], sizeof(v.stat[1]), "Gain automatic   %+d ppm", g_run.ppm);
  snprintf(v.stat[2], sizeof(v.stat[2]), "Overruns %lu   drops %lu   %lu ksps in", static_cast<unsigned long>(g_run.usb_overruns),
           static_cast<unsigned long>(g_run.consumer_drops), static_cast<unsigned long>(g_run.effective_sps / 1000));
  auto row = [&](const char* main, const char* sub, uint16_t color) {
    if (v.row_count >= compact_dash::kMaxRows) return;
    Row& r = v.rows[v.row_count++];
    strlcpy(r.main, main, sizeof(r.main));
    strlcpy(r.sub, sub, sizeof(r.sub));
    r.color = color;
  };
  row("Device", g_run.device[0] ? g_run.device : "-", kWhite);
  row("Driver", g_run.driver_version[0] ? g_run.driver_version : "-", kWhite);
  row("Health", g_run.health[0] ? g_run.health : "-", kGreen);
  if (g_run.db_match[0]) row("Database match", g_run.db_match, kMuted);
  char bw[40];
  snprintf(bw, sizeof(bw), "%lu kHz asked, %lu kHz applied", static_cast<unsigned long>(g_run.tuner_bandwidth_requested_hz / 1000),
           static_cast<unsigned long>(g_run.tuner_bandwidth_applied_hz / 1000));
  row("Tuner bandwidth", bw, kWhite);
  row("Bias tee", g_run.bias_tee ? "ON" : "OFF", g_run.bias_tee ? kOrange : kMuted);
  row("SD card", g_run.sd_writable ? "writable" : "not writable", kMuted);
}

void action(int index) {
  if (index == 0) {
    uint32_t next = kRates[0];
    for (uint32_t rate : kRates)
      if (rate > g_run.sample_rate_sps) { next = rate; break; }
    push(ActionKind::sample_rate_sps, static_cast<int32_t>(next));
  } else if (index == 1) {
    if (g_run.gain_count == 0) return;
    if (g_run.gain_mode == GainMode::automatic) {
      push(ActionKind::gain_mode, 1);
      push(ActionKind::gain_tenth_db, g_run.gain_ladder[0]);
      return;
    }
    for (uint8_t i = 0; i < g_run.gain_count; ++i) {
      if (g_run.gain_ladder[i] > g_run.gain_tenth_db) {
        push(ActionKind::gain_tenth_db, g_run.gain_ladder[i]);
        return;
      }
    }
    push(ActionKind::gain_mode, 0);   // past the top step: back to automatic
  } else if (index == 2) {
    push(ActionKind::rtl_agc, g_run.rtl_agc ? 0 : 1);
  }
}

}  // namespace

bool initialize(storage::FileSystem*) { return true; }
void set_runtime(const Runtime& runtime) {
  g_run = runtime;
  if (g_active) compact_dash::refresh(now_ms());
}

bool enter(uint8_t origin_screen, uint8_t origin_tab) {
  g_origin = origin_screen;
  g_origin_tab = origin_tab;
  g_head = g_count = 0;
  compact_dash::register_provider({dashboards::Id::rf_lab, fill, action, nullptr});
  if (!compact_dash::open(dashboards::Id::rf_lab)) return false;
  g_active = true;
  compact_dash::draw_full();
  return true;
}

void leave() {
  if (!g_active) return;
  g_active = false;
  compact_dash::close();
}

bool active() { return g_active; }
uint8_t origin_screen() { return g_origin; }
uint8_t origin_tab() { return g_origin_tab; }
Page page() { return Page::live; }
void service_ui(uint32_t now) {
  if (g_active) compact_dash::refresh(now);
}

void handle_touch(int32_t x, int32_t y, bool pressed, uint32_t now) {
  static bool was_pressed = false;
  const bool edge = pressed && !was_pressed;
  was_pressed = pressed;
  if (!g_active || !edge) return;
  if (compact_dash::touch(x, y, now) == compact_dash::TouchResult::home) push(ActionKind::close, 0);
}

bool take_action(Action* out) {
  if (g_count == 0 || out == nullptr) return false;
  *out = g_queue[g_head];
  g_head = (g_head + 1) % kQueue;
  --g_count;
  return true;
}

bool process_command(const char*, char*, size_t) { return false; }
bool self_check() { return true; }

}  // namespace orcsdr::rf_lab

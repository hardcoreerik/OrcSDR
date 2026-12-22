// CoreP4X (480x480) Wi-Fi analysis: replaces rf24_dashboard.cpp in the corep4x build with the same public entry points
// (rf24_dashboard.hpp), drawn as the generic compact data page: the access points the last scan found, strongest first
// as the app supplies them. Channels, devices and CSI pages are not drawn at this size.
#include "rf24_dashboard.hpp"

#include "compact_dash.hpp"

#include <esp_timer.h>

#include <cstdio>
#include <cstring>

namespace orcsdr::rf24 {
namespace {

using compact_dash::Row;
using compact_dash::View;

constexpr uint16_t kGreen = 0x7784, kOrange = 0xFD20, kMuted = 0x8D71, kWhite = 0xFFFF;

Snapshot g_snap{};
bool g_active = false;
Action g_pending{};

uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void fill(View& v) {
  strlcpy(v.title, "Wi-Fi analysis", sizeof(v.title));
  strlcpy(v.action[0], "Rescan", sizeof(v.action[0]));
  strlcpy(v.action[1], g_snap.sound_enabled ? "Mute" : "Unmute", sizeof(v.action[1]));
  strlcpy(v.empty_text, "No networks found yet...", sizeof(v.empty_text));
  strlcpy(v.chip, g_snap.scanning ? "SCANNING" : (g_snap.ready ? "READY" : "NO WI-FI"), sizeof(v.chip));
  v.chip_color = g_snap.ready ? kGreen : kMuted;
  snprintf(v.stat[0], sizeof(v.stat[0]), "%u networks (%u seen)", static_cast<unsigned>(g_snap.access_point_count),
           static_cast<unsigned>(g_snap.total_access_point_count));
  if (g_snap.scan_complete)
    snprintf(v.stat[1], sizeof(v.stat[1]), "Scan %u s ago, took %u ms", static_cast<unsigned>(g_snap.scan_age_seconds),
             static_cast<unsigned>(g_snap.scan_duration_ms));
  else
    strlcpy(v.stat[1], "No completed scan yet", sizeof(v.stat[1]));
  strlcpy(v.stat[2], g_snap.message, sizeof(v.stat[2]));
  for (uint8_t i = 0; i < g_snap.access_point_count && v.row_count < compact_dash::kMaxRows; ++i) {
    const AccessPoint& ap = g_snap.access_points[i];
    Row& r = v.rows[v.row_count++];
    snprintf(r.main, sizeof(r.main), "%.30s", ap.ssid[0] ? ap.ssid : "(hidden)");
    snprintf(r.sub, sizeof(r.sub), "ch %u  %d dBm  %.12s  %.18s", static_cast<unsigned>(ap.channel),
             static_cast<int>(ap.rssi), ap.phy, ap.security);
    r.color = ap.rssi > -60 ? kGreen : (ap.rssi > -75 ? kWhite : kMuted);
  }
}

void action(int index) {
  if (index == 0) g_pending = Action{ActionKind::rescan};
  else if (index == 1) g_pending = Action{ActionKind::toggle_mute};
}

}  // namespace

void enter(const Snapshot& snapshot) {
  g_snap = snapshot;
  compact_dash::register_provider({dashboards::Id::wifi_analysis, fill, action, nullptr});
  if (!compact_dash::open(dashboards::Id::wifi_analysis)) return;
  g_active = true;
  compact_dash::draw_full();
}

void update(const Snapshot& snapshot) {
  g_snap = snapshot;
  if (g_active) compact_dash::refresh(now_ms());
}

void update_header(const Snapshot&) {}
bool select_page(uint8_t page, const Snapshot&) { return page == 0; }

void leave() {
  if (!g_active) return;
  g_active = false;
  compact_dash::close();
}

bool active() { return g_active; }

Action handle_touch(int32_t x, int32_t y, const Snapshot&) {
  g_pending = Action{};
  if (!g_active) return {};
  if (compact_dash::touch(x, y, now_ms()) == compact_dash::TouchResult::home) return Action{ActionKind::close};
  const Action out = g_pending;
  g_pending = Action{};
  return out;
}

bool self_check() { return true; }

}  // namespace orcsdr::rf24

// Wi-Fi analysis for the CoreP4X 480x480 panel: the same five tabs, readings and controls as rf24_dashboard.cpp
// (1280x720) behind the same API, laid out by rf24_compact_layout.hpp.
#include "rf24_dashboard.hpp"

#include "compact_ui.hpp"
#include "dashboard_audio_control.hpp"
#include "redraw_guard.hpp"
#include "rf24_compact_layout.hpp"

#include <M5Unified.h>

#include <algorithm>
#include <cstdio>

namespace orcsdr::rf24 {
namespace {

using namespace cui;
using namespace layout;
using ui::RedrawGuard;
using ui::Signature;

static_assert(kMaxAps == kAccessPointCapacity);

constexpr int kTabCount = static_cast<int>(Page::count);
constexpr const char* kTabNames[kTabCount] = {"OVERVIEW", "CHANNELS", "DEVICES", "CSI", "SETTINGS"};

Page g_page = Page::overview;
int g_device_page = 0;
bool g_active = false;
bool g_sound = false;
int32_t g_battery = -1;
uint32_t g_revision = 0;
RedrawGuard g_state_guard, g_rescan_guard;
RedrawGuard g_guard[8];   // one per widget of the open tab; all invalidated when the tab is drawn

const char* ssid_of(const AccessPoint& ap) { return ap.ssid[0] ? ap.ssid : "<hidden>"; }
uint16_t signal_color(int16_t rssi) { return rssi >= -60 ? kGreen : rssi >= -75 ? kYellow : kMuted; }
uint16_t security_color(const AccessPoint& ap) { return ap.secure ? kGreen : TFT_RED; }
int ap_count(const Snapshot& s) { return std::min<int>(s.access_point_count, kAccessPointCapacity); }
Footprint footprint_of(const AccessPoint& ap) { return footprint(ap.channel, ap.secondary_channel_offset); }

void bssid(const AccessPoint& ap, char* out, size_t size) {
  snprintf(out, size, "%02X:%02X:%02X", ap.bssid[3], ap.bssid[4], ap.bssid[5]);
}

void sign_ap(Signature& signature, const AccessPoint& ap) {
  signature.add(ap.ssid).add(ap.bssid[3]).add(ap.bssid[4]).add(ap.bssid[5]).add(ap.rssi).add(ap.channel)
      .add(ap.secondary_channel_offset).add(ap.security).add(ap.phy).add(ap.secure);
}

Signature sign_all(const Snapshot& s) {
  Signature signature;
  signature.add(ap_count(s));
  for (int i = 0; i < ap_count(s); ++i) sign_ap(signature, s.access_points[i]);
  return signature;
}

// ---- Above every tab: receiver state, scan age, counts and RESCAN ----
void draw_rescan(const Snapshot& s, bool pressed) {
  const uint16_t color = s.scanning ? kMuted : kGreen;
  button(kRescan, "", color, pressed);
  text(s.scanning ? "SCANNING" : "RESCAN", kRescan.cx(), kRescan.cy(), color, kSmall);
}

void draw_state(const Snapshot& s) {
  if (g_state_guard.changed(Signature().add(s.ready).add(s.scanning).add(s.scan_complete).add(s.scan_age_seconds)
                                .add(s.scan_duration_ms).add(s.total_access_point_count).add(s.access_point_count))) {
    char value[64];
    clear(kState);
    text(s.ready ? "READY" : "OFFLINE", kState.x + 4, kState.y + 12, s.scanning ? kYellow : s.ready ? kGreen : TFT_RED,
         kSmall, middle_left);
    snprintf(value, sizeof(value), "FOUND %u / SHOWING %u", s.total_access_point_count, s.access_point_count);
    text(value, kState.x + kState.w - 6, kState.y + 12, kCyan, kSmall, middle_right);
    if (s.scanning) snprintf(value, sizeof(value), "SCAN IN PROGRESS");
    else if (s.scan_complete)
      snprintf(value, sizeof(value), "LAST SCAN %us AGO  |  %ums", s.scan_age_seconds, s.scan_duration_ms);
    else snprintf(value, sizeof(value), "NO COMPLETED SCAN");
    text(value, kState.x + 4, kState.y + 32, kMuted, kSmall, middle_left);
  }
  if (g_rescan_guard.changed(Signature().add(s.scanning))) draw_rescan(s, false);
}

// ---- OVERVIEW ----
void draw_overview_static() {
  card(kStatus);
  text("SCAN STATUS", kStatus.x + 10, kStatus.y + 14, kCyan, kSmall, middle_left);
  text("STRONGEST OBSERVED", kStatus.x + 10, kStatus.y + 74, kMuted, kSmall, middle_left);
  card(kHistogram);
  text("AP OBSERVATIONS BY CHANNEL", kHistogram.x + 10, kHistogram.y + 14, kCyan, kSmall, middle_left);
  card(kTop);
  text("TOP OBSERVED ACCESS POINTS", kTop.x + 10, kTop.y + 13, kCyan, kSmall, middle_left);
  static constexpr const char* names[] = {"SSID", "BSSID", "CH", "dBm", "SECURITY", "PHY"};
  for (int i = 0; i < 6; ++i) text(names[i], kTopColumns[i].x, kTop.y + 29, kMuted, kSmall, middle_left);
}

void draw_histogram(const Snapshot& s) {
  uint8_t counts[kChannels + 1]{};
  int seen = 0;
  for (int i = 0; i < ap_count(s); ++i) {
    const uint8_t channel = s.access_points[i].channel;
    if (channel > 0 && channel <= kChannels && counts[channel]++ == 0) ++seen;
  }
  clear({kHistogram.x + 4, kHistogram.y + 24, kHistogram.w - 8, kHistogram.h - 28}, kPanel);
  int slot = 0;
  for (int channel = 1; channel <= kChannels; ++channel) {
    if (!counts[channel]) continue;
    const Rect r = histogram_bar(slot++, seen);
    char label[4];
    snprintf(label, sizeof(label), "%d", channel);
    M5.Display.drawRect(r.x, r.y, r.w, r.h, kMuted);
    const int height = std::min(r.h - 4, counts[channel] * 12);
    M5.Display.fillRect(r.x + 2, r.y + r.h - 2 - height, r.w - 4, height, kGreen);
    text(label, r.cx(), r.y + r.h + 9, kMuted, kSmall);
  }
}

void draw_overview(const Snapshot& s) {
  const int count = ap_count(s);
  int secured = 0;
  for (int i = 0; i < count; ++i) secured += s.access_points[i].secure;
  const char* strongest = count ? ssid_of(s.access_points[0]) : "--";
  char value[48];
  if (g_guard[0].changed(Signature().add(s.total_access_point_count).add(count).add(secured).add(strongest))) {
    const int x = kStatus.x + 10, w = kStatus.w - 20;
    clear({x, kStatus.y + 23, w, 42}, kPanel);
    clear({x, kStatus.y + 82, w, 36}, kPanel);
    snprintf(value, sizeof(value), "%u FOUND", s.total_access_point_count);
    text(value, x, kStatus.y + 36, kGreen, kTitle, middle_left);
    snprintf(value, sizeof(value), "STRONGEST %d OF %u", count, s.total_access_point_count);
    text_fit(value, x, kStatus.y + 57, w, kMuted, kSmall);
    text_fit(strongest, x, kStatus.y + 92, w, TFT_WHITE, kBody);
    snprintf(value, sizeof(value), "%d SECURED / %d OPEN", secured, count - secured);
    text_fit(value, x, kStatus.y + 110, w, kMuted, kSmall);
  }
  Signature channels;
  for (int i = 0; i < count; ++i) channels.add(s.access_points[i].channel);
  if (g_guard[1].changed(channels.add(count))) draw_histogram(s);
  for (int i = 0; i < kTopRows; ++i) {
    Signature signature;
    signature.add(i < count);
    if (i < count) sign_ap(signature, s.access_points[i]);
    if (!g_guard[2 + i].changed(signature)) continue;
    const Rect r = top_row(i);
    clear(r, kPanel);
    if (i >= count) continue;
    const AccessPoint& ap = s.access_points[i];
    const auto field = [&](int column, const char* v, uint16_t color) {
      text_fit(v, kTopColumns[column].x, r.cy(), kTopColumns[column].w, color, kSmall);
    };
    field(0, ssid_of(ap), TFT_WHITE);
    bssid(ap, value, sizeof(value));
    field(1, value, kMuted);
    snprintf(value, sizeof(value), "%u", ap.channel);
    field(2, value, kCyan);
    snprintf(value, sizeof(value), "%d", ap.rssi);
    field(3, value, signal_color(ap.rssi));
    field(4, ap.security, security_color(ap));
    field(5, ap.phy, kMuted);
  }
}

// ---- CHANNELS ----
void draw_channels_static() {
  card(kLandscape);
  text("CHANNEL LANDSCAPE", kLandscape.x + 10, 111, kCyan, kSmall, middle_left);
  text_wrapped("Observed AP channel footprints from scan beacons, not RF power, airtime, or occupancy.", 240, 125,
               W - 20, 13, 2, kMuted, kSmall);
  for (int channel = 1; channel <= kChannels; ++channel) {
    char label[4];
    snprintf(label, sizeof(label), "%d", channel);
    text(label, channel_x(channel), 152, kCyan, kSmall);
  }
  text("AP-FOOTPRINT", kOverlapTitle.x, kOverlapTitle.y + 7, kCyan, kSmall, middle_left);
  text("OVERLAP", kOverlapTitle.x, kOverlapTitle.y + 20, kCyan, kSmall, middle_left);
  text("ESTIMATE", kOverlapTitle.x, kOverlapTitle.y + 33, kCyan, kSmall, middle_left);
  text("Higher = more/stronger AP footprints; not channel utilization.", 240, 405, kMuted, kSmall);
}

void draw_channels(const Snapshot& s) {
  if (!g_guard[0].changed(sign_all(s))) return;
  const int count = ap_count(s);
  clear(kPlotLabels, kPanel);
  clear(kPlot, kPanel);
  clear(kOverlapBars, kPanel);
  M5.Display.drawRect(kPlot.x, kPlot.y, kPlot.w, kPlot.h, kMuted);
  for (int channel = 1; channel <= kChannels; ++channel)
    M5.Display.drawFastVLine(channel_x(channel), kPlot.y + 1, kPlot.h - 2, kGrid);
  uint16_t overlap[kChannels + 1]{};
  uint16_t max_overlap = 1;
  for (int i = 0; i < count; ++i) {
    const AccessPoint& ap = s.access_points[i];
    const Footprint f = footprint_of(ap);
    for (int channel = std::max(1, f.low); channel <= std::min(kChannels, f.high); ++channel) {
      overlap[channel] += static_cast<uint16_t>(std::max(1, (ap.rssi + 100) / 8));
      max_overlap = std::max(max_overlap, overlap[channel]);
    }
    if (ap.channel == 0 || ap.channel > kChannels) continue;
    const int left = channel_x(std::max(1, f.low)), right = channel_x(std::min(kChannels, f.high));
    const int pitch = ap_pitch(count), y = ap_row_y(i, count);
    const uint16_t color = signal_color(ap.rssi);
    char rssi[8];
    snprintf(rssi, sizeof(rssi), "%d", ap.rssi);
    text_fit(ssid_of(ap), kPlotLabels.x, y + pitch / 2, kPlotLabels.w - 40, color, kSmall);
    text(rssi, kPlotLabels.x + kPlotLabels.w - 2, y + pitch / 2, color, kSmall, middle_right);
    M5.Display.fillRoundRect(left, y + 2, std::max(4, right - left), pitch - 4, 3, color);
    M5.Display.drawFastVLine(channel_x(ap.channel), y + 1, pitch - 2, TFT_WHITE);
  }
  for (int channel = 1; channel <= kChannels; ++channel) {
    const int height = overlap[channel] * kOverlapBars.h / max_overlap;
    const uint16_t color = overlap[channel] * 3 > max_overlap * 2 ? TFT_RED
                           : overlap[channel] * 3 > max_overlap   ? kYellow
                                                                  : kGreen;
    M5.Display.fillRect(channel_x(channel) - 8, kOverlapBars.y + kOverlapBars.h - height, 16, height, color);
  }
}

// ---- DEVICES ----
void draw_devices_static() {
  card(kDevices);
  text("OBSERVED ACCESS POINTS", kDevices.x + 10, 111, kCyan, kSmall, middle_left);
  text_wrapped("Station discovery requires separately proven promiscuous capture.", 240, 127, W - 20, 14, 2, kMuted,
               kSmall);
}

void draw_device_row(const Rect& r, const AccessPoint& ap) {
  char value[24], detail[32];
  const int top = r.y + 12, bottom = r.y + 31;
  M5.Display.drawFastHLine(r.x, r.y, r.w, kGrid);
  text_fit(ssid_of(ap), r.x + 6, top, r.w - 122, TFT_WHITE, kBody);
  snprintf(value, sizeof(value), "%d dBm", ap.rssi);
  text(value, r.x + r.w - 6, top, signal_color(ap.rssi), kBody, middle_right);
  bssid(ap, value, sizeof(value));
  snprintf(detail, sizeof(detail), "BSSID %s", value);
  text(detail, r.x + 6, bottom, kMuted, kSmall, middle_left);
  snprintf(value, sizeof(value), "CH %u", ap.channel);
  text(value, r.x + 132, bottom, kCyan, kSmall, middle_left);
  text_fit(ap.security, r.x + 184, bottom, 96, security_color(ap), kSmall);
  snprintf(detail, sizeof(detail), "PHY %s / HT%d", ap.phy, ap.secondary_channel_offset ? 40 : 20);
  text(detail, r.x + r.w - 6, bottom, kMuted, kSmall, middle_right);
}

void draw_devices(const Snapshot& s) {
  const int count = ap_count(s), pages = device_pages(count);
  g_device_page = std::clamp(g_device_page, 0, pages - 1);
  const int first = g_device_page * kDeviceRows;
  for (int i = 0; i < kDeviceRows; ++i) {
    const bool used = first + i < count;
    Signature signature;
    signature.add(used);
    if (used) sign_ap(signature, s.access_points[first + i]);
    if (!g_guard[i].changed(signature)) continue;
    clear(device_row(i), kPanel);
    if (used) draw_device_row(device_row(i), s.access_points[first + i]);
  }
  if (g_guard[kDeviceRows].changed(Signature().add(g_device_page).add(count))) {
    char value[24];
    button(kPrev, "PREV", g_device_page > 0 ? kCyan : kGrid);
    button(kNext, "NEXT", g_device_page + 1 < pages ? kCyan : kGrid);
    clear(kPager, kPanel);
    snprintf(value, sizeof(value), "%d-%d of %d", count ? first + 1 : 0, std::min(count, first + kDeviceRows), count);
    text(value, kPager.cx(), kPager.cy(), TFT_WHITE, kBody);
  }
}

// ---- CSI and SETTINGS: fixed text, as on the 1280x720 screen ----
void draw_csi() {
  card(kInfo);
  M5.Display.drawRoundRect(kInfo.x, kInfo.y, kInfo.w, kInfo.h, 10, kYellow);
  text("CSI / EXPERIMENTAL", 240, 126, kYellow, kTitle);
  text_wrapped("CSI is unavailable in Real Survey v1.", 240, 170, W - 32, 28, 2, TFT_WHITE, kTitle);
  text_wrapped("Next proof: stock ESP-Hosted 3.0.6 remote CSI APIs, bounded callback queue, "
               "and measured hardware callbacks with controlled traffic.", 240, 236, W - 32, 24, 4, kMuted, kBody);
  text_wrapped("No CSI, motion, presence, or spectrum values are shown until that proof exists.", 240, 350, W - 32, 24,
               2, kYellow, kBody);
}

void draw_settings() {
  card(kInfo);
  text("ANALYZER SETTINGS", 240, 126, kCyan, kTitle);
  text_wrapped("Real Survey v1 uses existing Connectivity settings.", 240, 176, W - 32, 28, 2, TFT_WHITE, kTitle);
  text_wrapped("Wi-Fi power, saved profiles, and antenna selection remain in Global Settings.", 240, 250, W - 32, 24, 3,
               kMuted, kBody);
  button(kConnectivity, "OPEN CONNECTIVITY", kGreen, true);
}

// Repaints the widgets of the open tab whose inputs changed.
void draw_dynamic(const Snapshot& s) {
  M5.Display.startWrite();
  draw_state(s);
  switch (g_page) {
    case Page::overview: draw_overview(s); break;
    case Page::channels: draw_channels(s); break;
    case Page::devices: draw_devices(s); break;
    default: break;
  }
  M5.Display.endWrite();
}

void draw_page(const Snapshot& s) {
  for (RedrawGuard& guard : g_guard) guard.invalidate();
  M5.Display.clearScrollRect();
  clear({0, kStatus.y - 2, 480, kTabsY - kStatus.y + 2});
  tabs(kTabNames, kTabCount, static_cast<int>(g_page));
  switch (g_page) {
    case Page::overview: draw_overview_static(); break;
    case Page::channels: draw_channels_static(); break;
    case Page::devices: draw_devices_static(); break;
    case Page::csi: draw_csi(); break;
    case Page::settings: draw_settings(); break;
    default: break;
  }
  draw_dynamic(s);
}

void draw_header_changes(const Snapshot& s) {
  // The battery is read once per scan or Wi-Fi change, as on the 1280x720 screen, not on every refresh.
  const int32_t battery = s.revision == g_revision ? g_battery : M5.Power.getBatteryLevel();
  g_revision = s.revision;
  dashboard_header_update(g_battery, battery, g_sound, s.sound_enabled);
  g_battery = battery;
  g_sound = s.sound_enabled;
}

}  // namespace

void enter(const Snapshot& snapshot) {
  g_page = Page::overview;
  g_device_page = 0;
  g_active = true;
  g_revision = snapshot.revision;
  g_sound = snapshot.sound_enabled;
  g_battery = M5.Power.getBatteryLevel();
  M5.Display.clearScrollRect();
  M5.Display.fillScreen(kBg);
  dashboard_header("2.4G ANALYZER", audio_header::Control{}, 0, g_sound, g_battery);
  g_state_guard.invalidate();
  g_rescan_guard.invalidate();
  draw_page(snapshot);
}

void update(const Snapshot& snapshot) {
  if (!g_active) return;
  draw_header_changes(snapshot);
  draw_dynamic(snapshot);
}

void update_header(const Snapshot& snapshot) {
  if (!g_active) return;
  draw_header_changes(snapshot);
  draw_state(snapshot);
}

bool select_page(uint8_t page, const Snapshot& snapshot) {
  if (!g_active || page >= kTabCount) return false;
  g_page = static_cast<Page>(page);
  draw_page(snapshot);
  return true;
}

void leave() {
  if (g_active) M5.Display.clearScrollRect();
  g_active = false;
}

bool active() { return g_active; }

Action handle_touch(int32_t x, int32_t y, const Snapshot& snapshot) {
  if (!g_active) return {};
  if (audio_header::home_hit(x, y)) return {ActionKind::close};
  if (audio_header::mute_hit(x, y)) return {ActionKind::toggle_mute};
  if (audio_header::visualizer_hit(x, y)) return {ActionKind::open_visualizer};
  if (audio_header::settings_hit(x, y)) return {ActionKind::open_settings};
  if (const int next = tab_at(x, y, kTabCount); next >= 0) {
    if (next != static_cast<int>(g_page)) select_page(static_cast<uint8_t>(next), snapshot);
    return {};
  }
  if (kRescan.contains(x, y)) {
    if (snapshot.scanning) return {};
    draw_rescan(snapshot, true);
    if (!snapshot.ready) {   // with Wi-Fi off no scan starts and no update follows: do not leave the button lit
      M5.delay(80);
      draw_rescan(snapshot, false);
    }
    g_rescan_guard.invalidate();
    return {ActionKind::rescan};
  }
  if (g_page == Page::settings && kConnectivity.contains(x, y)) {
    button(kConnectivity, "OPEN CONNECTIVITY", TFT_WHITE, true);
    return {ActionKind::open_settings};
  }
  if (g_page == Page::devices && (kPrev.contains(x, y) || kNext.contains(x, y))) {
    const int next = g_device_page + (kNext.contains(x, y) ? 1 : -1);
    if (next >= 0 && next < device_pages(ap_count(snapshot))) {
      g_device_page = next;
      draw_dynamic(snapshot);
    }
  }
  return {};
}

bool self_check() {
  const Footprint ht40 = footprint(6, 4);
  return kAccessPointCapacity == 16 && kTabCount == 5 && ht40.low == 4 && ht40.high == 12 &&
         tab_at(1, kTabsY, kTabCount) == static_cast<int>(Page::overview) &&
         tab_at(479, kTabsY, kTabCount) == static_cast<int>(Page::settings) &&
         tab_at(240, kTabsY - 1, kTabCount) == -1 && static_cast<uint8_t>(ActionKind::open_visualizer) == 5;
}

}  // namespace orcsdr::rf24

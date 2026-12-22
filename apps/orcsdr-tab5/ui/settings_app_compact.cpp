// CoreP4X (480x480) Settings: replaces settings_app.cpp in the corep4x build with the same public entry points
// (settings_app.hpp), drawn as the generic compact data page. Four pages (Wi-Fi, Display, Receiver, System) cycle with
// the third footer button; the other two buttons act on the page. Anything that needs a keyboard (a new Wi-Fi password,
// a typed address) is not offered here: saved networks reconnect with one tap, the rest uses the web console.
#include "settings_app.hpp"

#include "compact_dash.hpp"
#include "compact_keyboard.hpp"

#include <esp_timer.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>

namespace orcsdr::settings {
namespace {

using compact_dash::Row;
using compact_dash::View;

constexpr uint16_t kGreen = 0x7784, kOrange = 0xFD20, kMuted = 0x8D71, kWhite = 0xFFFF;

State* g_state = nullptr;
bool g_active = false;
uint8_t g_page = 0;          // 0 Wi-Fi, 1 Display, 2 Receiver, 3 Location, 4 System
uint8_t g_target = 0;        // Wi-Fi Pick cursor: saved networks first, then scanned unsaved ones, then "scan again"
char g_join_ssid[33]{};      // network the keyboard is collecting a password for
bool g_join_pending = false; // credentials are ready for take_wifi_credentials()
char g_join_password[64]{};
bool g_keyboard_for_location = false;   // the keyboard is collecting a location query, not a Wi-Fi password
bool g_query_pending = false;
char g_query[64]{};
Action g_pending{};

uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void row(View& v, const char* main, const char* sub, uint16_t color = kWhite) {
  if (v.row_count >= compact_dash::kMaxRows) return;
  Row& r = v.rows[v.row_count++];
  strlcpy(r.main, main, sizeof(r.main));
  strlcpy(r.sub, sub, sizeof(r.sub));
  r.color = color;
}

// Join targets: saved networks (0..saved), then scanned networks that are not saved, then one "scan again" slot.
size_t unsaved_count(const State& s) {
  size_t n = 0;
  for (uint8_t i = 0; i < s.network_count && i < 6; ++i)
    if (!s.networks[i].saved) ++n;
  return n;
}
const WifiNetwork* unsaved_at(const State& s, size_t k) {
  for (uint8_t i = 0; i < s.network_count && i < 6; ++i)
    if (!s.networks[i].saved && k-- == 0) return &s.networks[i];
  return nullptr;
}
size_t target_count(const State& s) { return std::min<size_t>(s.saved_network_count, 4) + unsaved_count(s) + 1; }

void fill_wifi(View& v, const State& s) {
  strlcpy(v.title, "Settings: Wi-Fi", sizeof(v.title));
  strlcpy(v.action[0], "Pick", sizeof(v.action[0]));
  strlcpy(v.action[1], s.wifi_scanning ? "Scanning" : "Join", sizeof(v.action[1]));
  strlcpy(v.chip, s.wifi_connected ? "CONNECTED" : (s.wifi_connecting ? "JOINING" : "OFFLINE"), sizeof(v.chip));
  v.chip_color = s.wifi_connected ? kGreen : kMuted;
  snprintf(v.stat[0], sizeof(v.stat[0]), "%s", s.wifi_connected ? s.wifi_ssid : "Not connected");
  snprintf(v.stat[1], sizeof(v.stat[1]), "IP %s   %d dBm", s.wifi_connected ? s.wifi_ip : "-", static_cast<int>(s.wifi_rssi));
  const size_t saved = std::min<size_t>(s.saved_network_count, 4);
  const size_t total = target_count(s);
  const size_t t = g_target < total ? g_target : 0;
  if (t < saved) snprintf(v.stat[2], sizeof(v.stat[2]), "Join: %.30s (saved)", s.profiles[t].ssid);
  else if (const WifiNetwork* n = unsaved_at(s, t - saved)) snprintf(v.stat[2], sizeof(v.stat[2]), "Join: %.30s%s", n->ssid, n->secure ? " (password)" : " (open)");
  else strlcpy(v.stat[2], s.wifi_message[0] ? s.wifi_message : "Join: scan for networks again", sizeof(v.stat[2]));
  for (uint8_t i = 0; i < saved; ++i)
    row(v, s.profiles[i].ssid, t == i ? "saved   <- target" : "saved", s.profiles[i].connected ? kGreen : kWhite);
  size_t k = 0;
  for (uint8_t i = 0; i < s.network_count && i < 6; ++i) {
    if (s.networks[i].saved) continue;
    char sub[48];
    snprintf(sub, sizeof(sub), "%d dBm  %s%s", static_cast<int>(s.networks[i].rssi), s.networks[i].secure ? "secured" : "open",
             t == saved + k ? "   <- target" : "");
    row(v, s.networks[i].ssid, sub, kMuted);
    ++k;
  }
}

void fill_display(View& v, const State& s) {
  strlcpy(v.title, "Settings: Display", sizeof(v.title));
  strlcpy(v.action[0], "Bright", sizeof(v.action[0]));
  strlcpy(v.action[1], "Volume", sizeof(v.action[1]));
  snprintf(v.stat[0], sizeof(v.stat[0]), "Brightness %u / 255", static_cast<unsigned>(s.brightness));
  snprintf(v.stat[1], sizeof(v.stat[1]), "Volume %u / 255   sound %s", static_cast<unsigned>(s.volume),
           s.sound_default ? "ON" : "OFF");
  if (s.screen_timeout_sec) snprintf(v.stat[2], sizeof(v.stat[2]), "Screen off after %u s", static_cast<unsigned>(s.screen_timeout_sec));
  else strlcpy(v.stat[2], "Screen stays on", sizeof(v.stat[2]));
  strlcpy(v.chip, "DISPLAY", sizeof(v.chip));
  row(v, "Bright", "steps the backlight; wraps at the top");
  row(v, "Volume", "steps the speaker volume; steps down, then off, then loud");
}

void fill_receiver(View& v, const State& s) {
  strlcpy(v.title, "Settings: Receiver", sizeof(v.title));
  strlcpy(v.action[0], "Source", sizeof(v.action[0]));
  strlcpy(v.action[1], s.auto_start_reception ? "Auto:ON" : "Auto:OFF", sizeof(v.action[1]));
  strlcpy(v.chip, "RECEIVER", sizeof(v.chip));
  const char* source = s.receiver_source == 1 ? "Local USB" : (s.receiver_source == 2 ? "Remote rtl_tcp" : "Automatic");
  snprintf(v.stat[0], sizeof(v.stat[0]), "Source: %s", source);
  strlcpy(v.stat[1], "Remote: ", sizeof(v.stat[1]));
  strlcat(v.stat[1], s.remote_server[0] ? s.remote_server : "not set", sizeof(v.stat[1]));
  snprintf(v.stat[2], sizeof(v.stat[2]), "%s", s.remote_status[0] ? s.remote_status : "No remote link");
  row(v, "Start reception at boot", s.auto_start_reception ? "ON" : "OFF");
  if (s.location_configured) {
    char sub[48];
    snprintf(sub, sizeof(sub), "%.4f, %.4f", static_cast<double>(s.latitude_e7) / 1e7, static_cast<double>(s.longitude_e7) / 1e7);
    row(v, s.location_label[0] ? s.location_label : "Location", sub);
  } else {
    row(v, "Location", "not set (Next page: Location)", kOrange);
  }
  row(v, "Default band", s.default_band[0] ? s.default_band : "-");
  char fm[24];
  snprintf(fm, sizeof(fm), "%lu.%03lu MHz", static_cast<unsigned long>(s.fm_frequency_hz / 1000000),
           static_cast<unsigned long>((s.fm_frequency_hz % 1000000) / 1000));
  row(v, "FM start frequency", fm);
}

void fill_location(View& v, const State& s) {
  strlcpy(v.title, "Settings: Location", sizeof(v.title));
  strlcpy(v.action[0], "Find", sizeof(v.action[0]));
  strlcpy(v.action[1], "Use", sizeof(v.action[1]));
  strlcpy(v.chip, "LOCATION", sizeof(v.chip));
  if (s.location_configured)
    snprintf(v.stat[0], sizeof(v.stat[0]), "Set: %.4f, %.4f", static_cast<double>(s.latitude_e7) / 1e7,
             static_cast<double>(s.longitude_e7) / 1e7);
  else
    strlcpy(v.stat[0], "Location not set", sizeof(v.stat[0]));
  if (s.ip_location_busy) strlcpy(v.stat[1], "Looking up...", sizeof(v.stat[1]));
  else if (s.ip_location_ready) snprintf(v.stat[1], sizeof(v.stat[1]), "Found: %.30s", s.ip_location_label);
  else snprintf(v.stat[1], sizeof(v.stat[1]), "%s", s.ip_location_message[0] ? s.ip_location_message : "Find, then Use");
  strlcpy(v.stat[2], "city, address or lat,lon; blank = network", sizeof(v.stat[2]));
  if (s.location_configured) row(v, s.location_label[0] ? s.location_label : "Current location", "used for ADS-B range and maps");
  if (s.ip_location_ready) {
    char sub[48];
    snprintf(sub, sizeof(sub), "%.4f, %.4f", static_cast<double>(s.ip_latitude_e7) / 1e7, static_cast<double>(s.ip_longitude_e7) / 1e7);
    row(v, s.ip_location_label[0] ? s.ip_location_label : "Found", sub, kGreen);
  }
}

void fill_system(View& v, const State& s) {
  strlcpy(v.title, "Settings: System", sizeof(v.title));
  strlcpy(v.action[0], "Sync NTP", sizeof(v.action[0]));
  strlcpy(v.action[1], s.wifi_power_enabled ? "WiFi:ON" : "WiFi:OFF", sizeof(v.action[1]));
  strlcpy(v.chip, s.sd_ready ? "SD READY" : "NO SD", sizeof(v.chip));
  v.chip_color = s.sd_ready ? kGreen : kOrange;
  snprintf(v.stat[0], sizeof(v.stat[0]), "%s", s.build_identity);
  snprintf(v.stat[1], sizeof(v.stat[1]), "Up %lu h %lu min", static_cast<unsigned long>(s.uptime_seconds / 3600),
           static_cast<unsigned long>((s.uptime_seconds / 60) % 60));
  snprintf(v.stat[2], sizeof(v.stat[2]), "%s", s.rtc_valid ? s.rtc_local : "Clock not set");
  char sub[48];
  if (s.battery_level >= 0) {
    snprintf(sub, sizeof(sub), "%ld %%   %d mV   %s", static_cast<long>(s.battery_level), static_cast<int>(s.battery_mv), s.charging_state);
    row(v, "Battery", sub);
  }
  if (s.sd_ready) {
    snprintf(sub, sizeof(sub), "%llu MB free of %llu MB", static_cast<unsigned long long>(s.sd_free_bytes >> 20),
             static_cast<unsigned long long>(s.sd_total_bytes >> 20));
    row(v, "SD card", sub);
  }
  row(v, "Web console", s.web_console_listening ? s.web_console_url : (s.web_console_enabled ? "starting" : "off"));
  snprintf(sub, sizeof(sub), "%s", s.ntp_state == 1 ? "syncing" : s.ntp_state == 2 ? "done" : s.ntp_state == 3 ? "failed" : "idle");
  row(v, "Network time", sub);
  row(v, "UTC offset", s.utc_offset_minutes % 60 == 0 ? "whole hours (change from the web console)" : "minutes");
}

void fill(View& v) {
  strlcpy(v.empty_text, "Nothing to show", sizeof(v.empty_text));
  strlcpy(v.action[2], "Next", sizeof(v.action[2]));
  if (g_state == nullptr) {
    strlcpy(v.chip, "STARTING", sizeof(v.chip));
    return;
  }
  const State& s = *g_state;
  switch (g_page) {
    case 0: fill_wifi(v, s); break;
    case 1: fill_display(v, s); break;
    case 2: fill_receiver(v, s); break;
    case 3: fill_location(v, s); break;
    default: fill_system(v, s); break;
  }
}

void next_page() { g_page = static_cast<uint8_t>((g_page + 1) % 5); }

void action(int index) {
  if (g_state == nullptr) return;
  State& s = *g_state;
  if (index == 2) {   // the last button always moves to the next page
    next_page();
    compact_dash::draw_full();
    return;
  }
  switch (g_page) {
    case 0: {
      const size_t total = target_count(s);
      const size_t saved = std::min<size_t>(s.saved_network_count, 4);
      if (index == 0) {
        g_target = static_cast<uint8_t>((g_target + 1) % total);
      } else if (g_target < saved) {
        g_pending = Action{ActionKind::connect_saved_wifi, g_target, 0};
      } else if (const WifiNetwork* n = unsaved_at(s, g_target - saved)) {
        strlcpy(g_join_ssid, n->ssid, sizeof(g_join_ssid));
        if (n->secure) {
          char title[48];
          snprintf(title, sizeof(title), "Password for %.28s", n->ssid);
          compact_keyboard::open(title, true);
          compact_keyboard::draw();
        } else {   // an open network needs no password
          strlcpy(g_join_password, "", sizeof(g_join_password));
          g_join_pending = true;
          g_pending = Action{ActionKind::connect_wifi, 0, 0};
        }
      } else {
        g_pending = Action{ActionKind::scan_wifi, 0, 0};
      }
      break;
    }
    case 1:
      if (index == 0) {
        s.brightness = s.brightness >= 240 ? 32 : static_cast<uint8_t>(s.brightness + 32);
        g_pending = Action{ActionKind::brightness_changed, s.brightness, 0};
      } else {
        // 224 -> 160 -> 96 -> 32 -> sound off -> back on at 224.
        if (!s.sound_default) {
          s.sound_default = true;
          s.volume = 224;
          g_pending = Action{ActionKind::volume_changed, s.volume, 0};   // main turns sound back on with the volume
        } else if (s.volume <= 32) {
          s.sound_default = false;
          g_pending = Action{ActionKind::sound_changed, 0, 0};
        } else {
          s.volume = s.volume > 64 ? static_cast<uint8_t>(s.volume - 64) : 32;
          g_pending = Action{ActionKind::volume_changed, s.volume, 0};
        }
      }
      break;
    case 2:
      if (index == 0) {
        const uint8_t next = static_cast<uint8_t>((s.receiver_source + 1) % 3);
        s.receiver_source = next;
        g_pending = Action{ActionKind::receiver_source_changed, next, 0};
      } else {
        s.auto_start_reception = !s.auto_start_reception;
        g_pending = Action{ActionKind::auto_start_changed, s.auto_start_reception ? 1 : 0, 0};
      }
      break;
    case 3:
      if (index == 0) {
        g_keyboard_for_location = true;
        compact_keyboard::open("Location", false, "Find");
        compact_keyboard::draw();
      } else {
        g_pending = Action{ActionKind::location_ip_confirm, 0, 0};
      }
      break;
    default:
      if (index == 0) {
        g_pending = Action{ActionKind::clock_ntp_sync, 0, 0};
      } else {
        s.wifi_power_enabled = !s.wifi_power_enabled;
        g_pending = Action{ActionKind::wifi_power_changed, s.wifi_power_enabled ? 1 : 0, 0};
      }
      break;
  }
}

void begin(Section section) {
  g_page = section == Section::display_audio ? 1 : (section == Section::radio_defaults || section == Section::rtl_tcp) ? 2
           : section == Section::connectivity ? 0 : section == Section::location_adsb ? 3 : 4;
  compact_dash::register_provider({dashboards::Id::settings, fill, action, nullptr});
  if (compact_dash::open(dashboards::Id::settings)) {
    g_active = true;
    compact_dash::draw_full();
  }
}

}  // namespace

void enter(const State& state, Section section) {
  if (g_state == nullptr) g_state = new (std::nothrow) State();
  if (g_state == nullptr) return;
  *g_state = state;
  begin(section);
}

void leave() {
  compact_keyboard::close();
  compact_keyboard::wipe();
  g_active = false;
  compact_dash::close();
}

void draw() {
  if (!g_active) return;
  if (compact_keyboard::active()) compact_keyboard::draw();
  else compact_dash::draw_full();
}

void update(const State& state) {
  if (g_state == nullptr) return;
  // Keep the values this page just changed: the app confirms them in its next state.
  *g_state = state;
  if (g_active && !compact_keyboard::active()) compact_dash::refresh(now_ms());
}

Action begin_location_method(int) { return {}; }
bool begin_clock_edit() { return false; }

Action handle_touch(int32_t x, int32_t y) {
  g_pending = Action{};
  if (!g_active) return {};
  if (compact_keyboard::active()) {
    switch (compact_keyboard::touch(x, y)) {
      case compact_keyboard::Result::done:
        if (g_keyboard_for_location) {
          g_keyboard_for_location = false;
          strlcpy(g_query, compact_keyboard::text(), sizeof(g_query));
          compact_keyboard::wipe();
          g_query_pending = g_query[0] != '\0';
          compact_dash::draw_full();
          return Action{g_query_pending ? ActionKind::location_query_lookup : ActionKind::location_ip_lookup, 0, 0};
        }
        strlcpy(g_join_password, compact_keyboard::text(), sizeof(g_join_password));
        compact_keyboard::wipe();
        g_join_pending = true;
        compact_dash::draw_full();
        return Action{ActionKind::connect_wifi, 0, 0};
      case compact_keyboard::Result::cancel:
        g_keyboard_for_location = false;
        compact_dash::draw_full();
        return {};
      default:
        return {};
    }
  }
  const compact_dash::TouchResult result = compact_dash::touch(x, y, now_ms());
  if (result == compact_dash::TouchResult::home) return {ActionKind::close, 0, 0};
  const Action out = g_pending;
  g_pending = Action{};
  return out;
}

bool active() { return g_active; }

const State& state() {
  static const State empty{};
  return g_state != nullptr ? *g_state : empty;
}

Section section() {
  switch (g_page) {
    case 0: return Section::connectivity;
    case 1: return Section::display_audio;
    case 2: return Section::radio_defaults;
    case 3: return Section::location_adsb;
    default: return Section::system;
  }
}

void show_documentation_section(Section section, const State& state, bool) { enter(state, section); }
bool take_wifi_credentials(char* ssid, size_t ssid_size, char* password, size_t password_size) {
  if (!g_join_pending || ssid == nullptr || password == nullptr || ssid_size == 0 || password_size == 0) return false;
  strlcpy(ssid, g_join_ssid, ssid_size);
  strlcpy(password, g_join_password, password_size);
  memset(g_join_password, 0, sizeof(g_join_password));
  g_join_pending = false;
  return true;
}
bool take_location_query(char* query, size_t query_size) {
  if (!g_query_pending || query == nullptr || query_size == 0) return false;
  strlcpy(query, g_query, query_size);
  g_query_pending = false;
  return true;
}
bool take_remote_server(char*, size_t) { return false; }
bool self_check() { return true; }

}  // namespace orcsdr::settings

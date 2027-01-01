#include "ext_ram_object.hpp"
#include "focus_nav.hpp"
#include "settings_app.hpp"
#include "map_catalog_paging.hpp"

#include "clock_settings.hpp"
#include "dashboard_audio_control.hpp"
#include "rf_database.hpp"
#include "text_editor.hpp"

#include <M5Unified.h>
#include <esp_attr.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orcsdr::settings {
namespace {

constexpr uint16_t kBg = 0x0841;
constexpr uint16_t kPanel = 0x1082;
constexpr uint16_t kBlue = 0x04ff;
constexpr uint16_t kGreen = 0x6fe8;
constexpr uint16_t kMuted = 0x9cf3;
constexpr int kHeaderH = 100;
constexpr int kRailW = 286;
constexpr int kRailY = 106;
constexpr int kRailRowH = 62;
constexpr int kRailVisible = 8;                       // page selector rows on screen; the rest scroll under the UP / DOWN buttons
constexpr int kRailArrowY = kRailY + kRailVisible * kRailRowH + 6;
constexpr uint8_t kSettingsMinTextSize = 2;
constexpr uint16_t kTimeouts[] = {0, 30, 60, 120, 300};
constexpr const char* kLabels[] = {
    "CONNECTIVITY", "FIRMWARE & UPDATES", "RECEIVER LOCATION", "DATA & MAPS", "DISPLAY & AUDIO",
    "RADIO DEFAULTS", "RTL_TCP", "STORAGE", "ACCESSORIES & COMPANION", "SYSTEM"};

static_assert(static_cast<uint8_t>(Section::count) == std::size(kLabels));

enum class EditField : uint8_t { none, latitude, longitude };
enum class WifiEdit : uint8_t { none, ssid, password };

ORCSDR_EXT_RAM_OBJECT(State, g_state);
Section g_section = Section::connectivity;
int g_rail_top = 0;                                   // first page-selector row shown
EditField g_edit = EditField::none;
bool g_active = false;
bool g_latitude_set = false;
bool g_longitude_set = false;
char g_entry[20]{};
WifiEdit g_wifi_edit = WifiEdit::none;
bool g_wifi_shift = false;
bool g_wifi_symbols = false;
bool g_wifi_show_password = false;
char g_wifi_edit_ssid[33]{};
char g_wifi_edit_password[64]{};
char g_wifi_request_ssid[33]{};
char g_wifi_request_password[64]{};
bool g_wifi_request_pending = false;
bool g_location_edit = false;
// The clock editor (Settings > System > SET CLOCK): local date and time fields plus the UTC offset.
bool g_clock_edit = false;
bool g_clock_dirty = false;                 // a date or time field was touched, so re-derive nothing from the RTC
clock_settings::LocalTime g_clock_local;
int32_t g_clock_offset = 0;
bool g_ntp_tapped = false;                  // SYNC NTP was tapped and the new state has not arrived yet
bool g_location_request_pending = false;
char g_location_query[64]{};
// The shared full-width text editor can also edit the remote rtl_tcp server.
bool g_remote_target = false;
bool g_remote_request_pending = false;
char g_remote_pending[72]{};
map_catalog_paging::Cursor g_catalog_cursor;

bool hit(int x, int y, int bx, int by, int bw, int bh) {
  return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

void text(const char* value, int x, int y, uint16_t color, uint8_t size = 2,
          textdatum_t datum = middle_left) {
  M5.Display.setTextDatum(datum);
  M5.Display.setTextSize(std::max(size, kSettingsMinTextSize));
  M5.Display.setTextColor(color);
  M5.Display.drawString(value, x, y);
}

void button(const char* label, int x, int y, int w, int h, uint16_t fill) {
  orcsdr::focus_nav::note(x, y, w, h);
  M5.Display.fillRoundRect(x, y, w, h, 8, fill);
  M5.Display.drawRoundRect(x, y, w, h, 8, TFT_LIGHTGREY);
  M5.Display.setTextDatum(middle_center);
  const uint8_t size = label && std::strlen(label) * 18 <= static_cast<size_t>(w - 16) ? 3 : 2;
  M5.Display.setTextSize(size);
  M5.Display.setTextColor(TFT_WHITE, fill);
  M5.Display.drawString(label, x + w / 2, y + h / 2);
}

void sized_button(const char* label, int x, int y, int w, int h, uint16_t fill, uint8_t text_size) {
  orcsdr::focus_nav::note(x, y, w, h);
  M5.Display.fillRoundRect(x, y, w, h, 8, fill);
  M5.Display.drawRoundRect(x, y, w, h, 8, TFT_LIGHTGREY);
  M5.Display.setTextDatum(middle_center);
  M5.Display.setTextSize(text_size);
  M5.Display.setTextColor(TFT_WHITE, fill);
  M5.Display.drawString(label, x + w / 2, y + h / 2);
}

void value_row(const char* label, const char* value, int y,
               uint16_t color = TFT_WHITE) {
  text(label, 330, y, kMuted, 2);
  text(value, 1218, y, color, 2, middle_right);
  M5.Display.drawFastHLine(330, y + 31, 888, 0x2945);
}

void draw_header() {
  M5.Display.fillRect(0, 0, 1280, kHeaderH, TFT_BLACK);
  audio_header::draw_brand("SETTINGS");
  char status[96];
  if (g_state.wifi_connected)
    snprintf(status, sizeof(status), "%s  %s", g_state.wifi_ssid, g_state.wifi_ip);
  else
    strlcpy(status, !g_state.wifi_power_enabled ? "Wi-Fi powered off"
                    : g_state.wifi_connecting ? "Wi-Fi connecting"
                    : g_state.wifi_scanning ? "Wi-Fi scanning" : "Wi-Fi offline",
            sizeof(status));
  text(status, 690, 36, g_state.wifi_connected ? kGreen : kMuted, 2, middle_right);
  button("CLOSE", 720, 13, 126, 46, TFT_MAROON);
  audio_header::draw_battery(g_state.battery_level);
  audio_header::draw_mute_button(g_state.sound_default);
  audio_header::draw_visualizer_button(false);
  audio_header::draw_settings_button();
}

void ensure_rail_visible() {
  const int selected = static_cast<int>(g_section);
  const int count = static_cast<int>(Section::count);
  if (selected < g_rail_top) g_rail_top = selected;
  if (selected >= g_rail_top + kRailVisible) g_rail_top = selected - kRailVisible + 1;
  if (g_rail_top > count - kRailVisible) g_rail_top = count - kRailVisible;
  if (g_rail_top < 0) g_rail_top = 0;
}

void draw_rail() {
  M5.Display.fillRect(0, kHeaderH, kRailW, 720 - kHeaderH, TFT_BLACK);
  for (uint8_t row = 0; row < kRailVisible && g_rail_top + row < static_cast<int>(Section::count); ++row) {
    const uint8_t i = static_cast<uint8_t>(g_rail_top + row);
    const int y = kRailY + row * kRailRowH;
    const bool selected = static_cast<uint8_t>(g_section) == i;
    const uint16_t fill = selected ? TFT_DARKCYAN : 0x1082;
    M5.Display.fillRoundRect(12, y, kRailW - 24, kRailRowH - 8, 7, fill);
    M5.Display.setTextDatum(middle_left);
    M5.Display.setTextSize(2);
    M5.Display.setTextColor(selected ? TFT_WHITE : kMuted, fill);
    M5.Display.drawString(kLabels[i], 30, y + (kRailRowH - 8) / 2);
  }
  if (static_cast<int>(Section::count) > kRailVisible) {   // more pages than rows: scroll buttons
    button("UP", 12, kRailArrowY, 124, 46, g_rail_top > 0 ? TFT_DARKCYAN : 0x1082);
    button("DOWN", 148, kRailArrowY, 124, 46,
           g_rail_top + kRailVisible < static_cast<int>(Section::count) ? TFT_DARKCYAN : 0x1082);
  }
}

void draw_connectivity() {
  text("CONNECTIVITY", 330, 115, kBlue, 3);
  if (g_state.wifi_hosted_update_required) {
    M5.Display.fillRoundRect(330, 145, 888, 448, 12, 0x3104);
    M5.Display.drawRoundRect(330, 145, 888, 448, 12, TFT_ORANGE);
    text("WIRELESS COPROCESSOR NEEDS ATTENTION", 370, 195, TFT_ORANGE, 3);
    text("OrcSDR radio reception remains available.", 370, 242, TFT_WHITE, 2);
    text("Wi-Fi could not start with this C6 firmware. Tested: 2.12.6 and 3.0.6.", 370, 278, kMuted, 2);
    char versions[80];
    snprintf(versions, sizeof(versions), "P4: %s     C6: %s",
             g_state.wifi_hosted_host_version, g_state.wifi_hosted_c6_version);
    text(versions, 370, 333, TFT_WHITE, 2);
    text("Open Firmware & Updates to update the reachable C6.", 370, 395, kBlue, 2);
    text("SDR reception remains available while Wi-Fi is unavailable.", 370, 442, kMuted, 2);
    text("An unreachable C6 requires the recovery procedure.", 370, 486, kMuted, 2);
    return;
  }
  char value[96];
  const char* status = !g_state.wifi_power_enabled ? "POWERED OFF"
                       : g_state.wifi_connected ? "CONNECTED"
                       : g_state.wifi_connecting ? "CONNECTING"
                                                : "OFFLINE";
  const uint16_t status_color = !g_state.wifi_power_enabled ? TFT_ORANGE
                                : g_state.wifi_connected ? kGreen
                                : g_state.wifi_connecting ? TFT_YELLOW
                                                         : TFT_ORANGE;
  snprintf(value, sizeof(value), "%s  %s  %s", status,
           g_state.wifi_ssid[0] ? g_state.wifi_ssid : "--",
           g_state.wifi_connected ? g_state.wifi_ip : "");
  text(value, 330, 150, status_color,
       std::strlen(value) * 18 <= 888 ? 3 : 2);
  if (g_state.wifi_message[0]) text(g_state.wifi_message, 330, 178, kMuted, 2);
  button(g_state.wifi_scanning ? "SCANNING..." : "SCAN", 330, 198, 280, 48,
         g_state.wifi_scanning ? TFT_DARKGREY : TFT_DARKCYAN);
  button("ADD HIDDEN", 634, 198, 280, 48, TFT_NAVY);
  button(g_state.wifi_power_enabled ? "POWER OFF" : "POWER ON", 938, 198, 280, 48,
         g_state.wifi_power_enabled ? TFT_MAROON : TFT_DARKGREEN);
  text("CONNECT ON BOOT", 330, 286, kMuted, 3);
  button(g_state.wifi_start_at_boot ? "ON" : "OFF", 930, 262, 288, 48,
         g_state.wifi_start_at_boot ? TFT_DARKGREEN : TFT_DARKGREY);
  text("WI-FI ANTENNA", 330, 350, kMuted, 3);
  button(g_state.wifi_external_antenna ? "EXTERNAL (MMCX)" : "INTERNAL",
         930, 326, 288, 48,
         g_state.wifi_external_antenna ? TFT_DARKGREEN : TFT_NAVY);

  text("SAVED NETWORKS (PRIORITY ORDER)", 330, 390, kBlue, 2);
  for (uint8_t i = 0; i < g_state.saved_network_count && i < 4; ++i) {
    const int y = 410 + i * 44;
    snprintf(value, sizeof(value), "%u  %.24s%s", i + 1, g_state.profiles[i].ssid,
             g_state.profiles[i].connected ? "  CONNECTED" : "");
    text(value, 340, y + 20, g_state.profiles[i].connected ? kGreen : TFT_WHITE, 2);
    button("CONNECT", 674, y, 144, 36, TFT_DARKCYAN);
    button("UP", 830, y, 88, 36, i ? TFT_NAVY : TFT_DARKGREY);
    button("DOWN", 930, y, 106, 36,
           i + 1 < g_state.saved_network_count ? TFT_NAVY : TFT_DARKGREY);
    button("FORGET", 1048, y, 170, 36, TFT_MAROON);
  }
  if (g_state.saved_network_count == 0)
    text("NO SAVED NETWORKS", 340, 414, kMuted, 2);

  text("AVAILABLE NETWORKS", 330, 602, kBlue, 2);
  const uint8_t shown = std::min<uint8_t>(g_state.network_count, 6);
  for (uint8_t i = 0; i < shown; ++i) {
    const int x = 330 + (i % 2) * 428;
    const int y = 624 + (i / 2) * 30;
    snprintf(value, sizeof(value), "%.18s  %d%s%s", g_state.networks[i].ssid,
             g_state.networks[i].rssi, g_state.networks[i].secure ? "  LOCK" : "  OPEN",
             g_state.networks[i].saved ? "  SAVED" : "");
    button(value, x, y, 418, 28,
           g_state.networks[i].saved ? 0x2945 : TFT_DARKCYAN);
  }
}

void draw_firmware_updates() {
  text("FIRMWARE & UPDATES", 330, 115, kBlue, 3);
  char versions[96];
  snprintf(versions, sizeof(versions), "P4 HOST: %s", g_state.wifi_hosted_host_version);
  value_row("HOSTED HOST", versions, 165);
  snprintf(versions, sizeof(versions), "C6: %s   TESTED: 2.12.6, 3.0.6", g_state.wifi_hosted_c6_version);
  value_row("WIRELESS COPROCESSOR", versions, 220,
            (strcmp(g_state.wifi_c6_update_state, "current") == 0 ||
             strcmp(g_state.wifi_c6_update_state, "optional") == 0) ? kGreen : TFT_ORANGE);
  value_row("UPDATE IMAGE", g_state.wifi_c6_image_embedded ? "EMBEDDED IN THIS ORCSDR BUILD" : "NOT INCLUDED", 275,
            g_state.wifi_c6_image_embedded ? kGreen : TFT_ORANGE);
  char status[96];
  snprintf(status, sizeof(status), "%s  %u%%  %s", g_state.wifi_c6_update_state,
           static_cast<unsigned>(g_state.wifi_c6_update_percent), g_state.wifi_c6_update_stage);
  value_row("STATUS", status, 330,
            strcmp(g_state.wifi_c6_update_state, "failed") == 0 ? TFT_ORANGE : TFT_WHITE);
  if (strcmp(g_state.wifi_c6_update_state, "updating") == 0) {
    M5.Display.drawRect(330, 385, 760, 32, TFT_LIGHTGREY);
    M5.Display.fillRect(332, 387, 756 * g_state.wifi_c6_update_percent / 100, 28, kBlue);
    text("Keep OrcSDR powered on. SDR and audio remain active.", 330, 455, kMuted, 2);
  } else if (strcmp(g_state.wifi_c6_update_state, "ready") == 0) {
    text("The C6 is reachable but does not match this OrcSDR build.", 330, 405, TFT_WHITE, 2);
    button("UPDATE C6 TO 3.0.6", 330, 445, 360, 58, TFT_DARKGREEN);
    text("This sends the embedded image over the internal SDIO link and restarts OrcSDR.",
         330, 545, kMuted, 1);
  } else if (strcmp(g_state.wifi_c6_update_state, "optional") == 0) {
    text("No update is needed. Updating to 3.0.6 is optional.", 330, 385, kGreen, 2);
    text("M5 Launcher's Wi-Fi and OTA need a 2.x C6. Update only if you do not use Launcher.", 330, 412, TFT_ORANGE, 2);
    button("UPDATE C6 TO 3.0.6 (OPTIONAL)", 330, 445, 440, 58, TFT_DARKGREEN);
    text("This sends the embedded image over the internal SDIO link and restarts OrcSDR.",
         330, 545, kMuted, 1);
  } else if (strcmp(g_state.wifi_c6_update_state, "current") == 0) {
    text("C6 firmware is supported. OrcDial wireless support can be installed here.", 330, 410, kGreen, 2);
    if (g_state.wifi_c6_image_embedded)
      button("INSTALL ORCDIAL SUPPORT", 330, 445, 390, 58, TFT_DARKGREEN);
  } else if (strcmp(g_state.wifi_c6_update_state, "unreachable") == 0) {
    text("The C6 cannot establish Hosted transport.", 330, 405, TFT_ORANGE, 2);
    text("Use the documented recovery procedure; do not retry automatically.", 330, 450, kMuted, 2);
  } else {
    text("Update is unavailable in this build or after a failed attempt.", 330, 405, TFT_ORANGE, 2);
    text("Restart OrcSDR before retrying. Use recovery only if the C6 is unreachable.", 330, 450, kMuted, 2);
  }
}

static uint8_t g_area_edit = 0;  // 0=none, 1=state, 2=county
static int g_area_page = 0;
static uint8_t g_area_pick_state = 0;
static char g_area_pick_abbr[3]{};

bool location_has_unapplied_lookup() {
  return g_state.ip_location_ready &&
         (!g_state.location_configured ||
          g_state.latitude_e7 != g_state.ip_latitude_e7 ||
          g_state.longitude_e7 != g_state.ip_longitude_e7);
}

void draw_area_editor() {
  M5.Display.fillRect(kRailW, kHeaderH, 1280 - kRailW, 720 - kHeaderH, kBg);
  static EXT_RAM_BSS_ATTR rf_db::StateInfo states[64];
  static EXT_RAM_BSS_ATTR rf_db::CountyInfo counties[260];
  if (g_area_edit == 1) {
    const size_t total = rf_db::list_states(states, 64);
    const int pages = std::max(1, static_cast<int>((total + 7) / 8));
    g_area_page = std::clamp(g_area_page, 0, pages - 1);
    text("PICK US STATE / TERRITORY", 330, 112, kBlue, 3);
    for (int r = 0; r < 8; ++r) {
      const size_t idx = static_cast<size_t>(g_area_page) * 8 + static_cast<size_t>(r);
      if (idx >= total) break;
      const int bx = (r % 2 == 0) ? 330 : 784;
      const int by = 175 + (r / 2) * 90;
      char lbl[36];
      snprintf(lbl, sizeof(lbl), "%s - %.24s", states[idx].abbr, states[idx].name);
      button(lbl, bx, by, 434, 74, TFT_NAVY);
    }
    button("PREV", 330, 560, 180, 58, TFT_DARKGREY);
    button("NEXT", 528, 560, 180, 58, TFT_DARKGREY);
    button("OUTSIDE US / OFF", 722, 560, 264, 58, TFT_DARKGREY);
    button("CANCEL", 1000, 560, 218, 58, TFT_MAROON);
  } else {
    const size_t total = rf_db::list_counties(g_area_pick_state, counties, 260);
    const int pages = std::max(1, static_cast<int>((total + 7) / 8));
    g_area_page = std::clamp(g_area_page, 0, pages - 1);
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "PICK COUNTY IN %s", g_area_pick_abbr[0] ? g_area_pick_abbr : "US");
    text(hdr, 330, 112, kBlue, 3);
    for (int r = 0; r < 8; ++r) {
      const size_t idx = static_cast<size_t>(g_area_page) * 8 + static_cast<size_t>(r);
      if (idx >= total) break;
      const int bx = (r % 2 == 0) ? 330 : 784;
      const int by = 175 + (r / 2) * 90;
      button(counties[idx].name, bx, by, 434, 74, TFT_NAVY);
    }
    button("PREV", 330, 560, 160, 58, TFT_DARKGREY);
    button("NEXT", 504, 560, 160, 58, TFT_DARKGREY);
    button("WHOLE STATE", 680, 560, 260, 58, TFT_DARKGREEN);
    button("CANCEL", 960, 560, 258, 58, TFT_MAROON);
  }
}

void draw_location();

Action handle_area_editor(int x, int y) {
  static EXT_RAM_BSS_ATTR rf_db::StateInfo states[64];
  static EXT_RAM_BSS_ATTR rf_db::CountyInfo counties[260];
  if (g_area_edit == 1) {
    const size_t total = rf_db::list_states(states, 64);
    const int pages = std::max(1, static_cast<int>((total + 7) / 8));
    if (hit(x, y, 1000, 560, 218, 58)) { g_area_edit = 0; draw_location(); return {}; }
    if (hit(x, y, 722, 560, 264, 58)) {
      g_area_edit = 0;
      draw_location();
      return {ActionKind::location_area_changed, 0, 0u};
    }
    if (hit(x, y, 330, 560, 180, 58) && g_area_page > 0) { --g_area_page; draw_area_editor(); return {}; }
    if (hit(x, y, 528, 560, 180, 58) && g_area_page + 1 < pages) { ++g_area_page; draw_area_editor(); return {}; }
    for (int r = 0; r < 8; ++r) {
      const size_t idx = static_cast<size_t>(g_area_page) * 8 + static_cast<size_t>(r);
      if (idx >= total) break;
      const int bx = (r % 2 == 0) ? 330 : 784;
      const int by = 175 + (r / 2) * 90;
      if (hit(x, y, bx, by, 434, 74)) {
        g_area_pick_state = states[idx].state_fips;
        strlcpy(g_area_pick_abbr, states[idx].abbr, sizeof(g_area_pick_abbr));
        g_area_page = 0;
        g_area_edit = 2;
        draw_area_editor();
        return {};
      }
    }
    return {};
  }
  const size_t total = rf_db::list_counties(g_area_pick_state, counties, 260);
  const int pages = std::max(1, static_cast<int>((total + 7) / 8));
  if (hit(x, y, 960, 560, 258, 58)) { g_area_edit = 0; draw_location(); return {}; }
  if (hit(x, y, 330, 560, 160, 58) && g_area_page > 0) { --g_area_page; draw_area_editor(); return {}; }
  if (hit(x, y, 504, 560, 160, 58) && g_area_page + 1 < pages) { ++g_area_page; draw_area_editor(); return {}; }
  if (hit(x, y, 680, 560, 260, 58)) {
    g_area_edit = 0;
    draw_location();
    return {ActionKind::location_area_changed, static_cast<int32_t>(g_area_pick_state), 0u};
  }
  for (int r = 0; r < 8; ++r) {
    const size_t idx = static_cast<size_t>(g_area_page) * 8 + static_cast<size_t>(r);
    if (idx >= total) break;
    const int bx = (r % 2 == 0) ? 330 : 784;
    const int by = 175 + (r / 2) * 90;
    if (hit(x, y, bx, by, 434, 74)) {
      g_area_edit = 0;
      draw_location();
      return {ActionKind::location_area_changed, static_cast<int32_t>(g_area_pick_state), counties[idx].county_fips};
    }
  }
  return {};
}

void draw_location() {
  text("RECEIVER LOCATION", 330, 115, kBlue, 3);
  char value[48];
  // A name is optional. An unnamed saved coordinate is still a configured
  // location; never substitute the independently selected map-pack identity.
  value_row("LOCATION", !g_state.location_configured ? "NOT SET" :
            g_state.location_label[0] ? g_state.location_label : "SAVED LOCATION",
            154);
  snprintf(value, sizeof(value), g_state.location_configured ? "%.7f" : "NOT SET",
           g_state.latitude_e7 / 10000000.0);
  text("RECEIVER LATITUDE", 330, 209, kMuted, 2);
  button(value, 820, 192, 398, 50, TFT_NAVY);
  snprintf(value, sizeof(value), g_state.location_configured ? "%.7f" : "NOT SET",
           g_state.longitude_e7 / 10000000.0);
  text("RECEIVER LONGITUDE", 330, 271, kMuted, 2);
  button(value, 820, 254, 398, 50, TFT_NAVY);
  button("CHOOSE LOCATION ON MAP",330,336,888,58,TFT_DARKGREEN);
  // Stored identities can be full manifest paths. Keep the 24 px display value
  // inside the content column without altering the selected pack identity.
  char pack_summary[43];
  const char* pack=g_state.map_pack[0] ? g_state.map_pack : "NOT INSTALLED";
  if(std::strlen(pack)>42) {
    size_t prefix=39;
    while(prefix && (static_cast<unsigned char>(pack[prefix])&0xc0)==0x80)--prefix;
    std::memcpy(pack_summary,pack,prefix);
    std::memcpy(pack_summary+prefix,"...",4);
  } else std::snprintf(pack_summary,sizeof(pack_summary),"%s",pack);
  value_row("MAP PACK", pack_summary, 418);
  value_row("DATABASE AREA", g_state.area_label[0] ? g_state.area_label : "NOT SET", 456,
            g_state.area_label[0] ? TFT_WHITE : TFT_ORANGE);
  sized_button(g_state.ip_location_busy ? "LOOKING UP..." : "ZIP / ADDRESS",
               330, 496, 286, 50, g_state.ip_location_busy ? TFT_DARKGREY : TFT_DARKCYAN, 2);
  sized_button("IP LOCATION", 631, 496, 286, 50,
               g_state.ip_location_busy ? TFT_DARKGREY : TFT_NAVY, 2);
  sized_button("PICK US AREA", 932, 496, 286, 50, TFT_DARKCYAN, 2);
  if (location_has_unapplied_lookup()) {
    char apply_lbl[48];
    if (g_state.ip_location_label[0])
      snprintf(apply_lbl, sizeof(apply_lbl), "APPLY: %.34s", g_state.ip_location_label);
    else
      snprintf(apply_lbl, sizeof(apply_lbl), "APPLY LOOKUP RESULT");
    sized_button(apply_lbl, 330, 560, 888, 46, TFT_DARKGREEN, 2);
    // The database status (such as a failed auto-fill) stays visible under the button.
    if (g_state.db_status[0]) text(g_state.db_status, 330, 624, kGreen, 2, middle_left);
  } else if (g_state.ip_location_busy && g_state.ip_location_message[0]) {
    text(g_state.ip_location_message, 330, 582, kBlue, 2, middle_left);
  } else if (g_state.db_status[0]) {
    text(g_state.db_status, 330, 582, kGreen, 2, middle_left);
  } else if (g_state.ip_location_message[0]) {
    text(g_state.ip_location_message, 330, 582, kMuted, 2, middle_left);
  }
  text("Address search data (c) OpenStreetMap contributors", 330, 646, kMuted, 2);
  text("RF DB: FCC ULS/LMS (Public Domain, 17 USC 105) | US Census 2020", 330, 678, kMuted, 2);
}

void draw_data_maps() {
  text("DATA & MAPS", 330, 115, kBlue, 3);
  char catalog[112], catalog_action[32];
  snprintf(catalog, sizeof(catalog), "%s%s", g_state.catalog_ready ? "SIGNED CATALOG " : "NO CATALOG ",
           g_state.catalog_date[0] ? g_state.catalog_date : "CHECK MANUALLY");
  text(catalog, 330, 153, g_state.catalog_ready ? kGreen : kMuted, 2);
  snprintf(catalog_action, sizeof(catalog_action), g_state.catalog_busy ? "WORKING %u%%" : "CHECK FOR UPDATES",
           static_cast<unsigned>(g_state.catalog_progress_percent));
  button(catalog_action, 940, 126, 278, 48,
         g_state.catalog_busy ? TFT_DARKGREY : TFT_DARKCYAN);
  if (g_state.catalog_message[0]) text(g_state.catalog_message, 330, 180, kMuted, 2);

  // The signed catalog may contain more than the five historical built-ins.
  // Page by nonempty pack IDs; touch actions retain the catalog's original
  // slot index (including gaps), never a page-relative row index.
  const size_t pages = orcsdr::map_catalog_paging::page_count(g_state.catalog_packs);
  if (g_catalog_cursor.page >= pages) g_catalog_cursor.page = static_cast<uint8_t>(pages - 1);
  char page_title[32];
  snprintf(page_title, sizeof(page_title), "PAGE %u / %u",
           static_cast<unsigned>(g_catalog_cursor.page + 1), static_cast<unsigned>(pages));
  text(page_title, 650, 115, kMuted, 2);
  button("PREV", 650, 137, 120, 42, g_catalog_cursor.page > 0 ? TFT_NAVY : TFT_DARKGREY);
  button("NEXT", 787, 137, 120, 42,
         g_catalog_cursor.page + 1 < pages ? TFT_NAVY : TFT_DARKGREY);

  const size_t pack_count = orcsdr::map_catalog_paging::entry_count(g_state.catalog_packs);
  if (pack_count == 0) text("NO PACK ENTRIES. CHECK CATALOG.", 350, 290, kMuted, 2);
  for (size_t row = 0; row < orcsdr::map_catalog_paging::kRowsPerPage; ++row) {
    const int pack_index = orcsdr::map_catalog_paging::index_for_row(
        g_state.catalog_packs, g_catalog_cursor.page, row);
    if (pack_index < 0) continue;
    const auto& pack = g_state.catalog_packs[pack_index];
    const int y = 185 + static_cast<int>(row) * 96;
    M5.Display.fillRoundRect(330, y, 888, 88, 8, kPanel);
    M5.Display.drawRoundRect(330, y, 888, 88, 8, kBlue);
    text(pack.title[0] ? pack.title : "DATA PACK", 350, y + 24, kBlue, 3);
    char detail[96];
    snprintf(detail, sizeof(detail), "v%s  source %s  %.1f + %.1f MB",
             pack.version[0] ? pack.version : "--", pack.source_date[0] ? pack.source_date : "--",
             pack.runtime_bytes / 1048576.0, pack.archive_bytes / 1048576.0);
    text(detail, 350, y + 47, TFT_WHITE, 1);
    text(pack.status[0] ? pack.status : "CHECK CATALOG", 350, y + 70,
         pack.installed ? kGreen : kMuted, 1);
    const char* install = pack.installed ? (pack.update_available ? "UPDATE" : "REINSTALL") : "INSTALL";
    button(install, 930, y + 14, 132, 42,
           g_state.catalog_busy || !g_state.catalog_ready ? TFT_DARKGREY : TFT_DARKCYAN);
    button(g_catalog_cursor.armed == pack_index ? "CONFIRM" : "REMOVE", 1072, y + 14, 126, 42,
           pack.installed && !g_state.catalog_busy ? TFT_MAROON : TFT_DARKGREY);
  }
  text("Manual only. Reception pauses and resumes after downloads.", 330, 688, TFT_LIGHTGREY, 1);
  button("LOCAL MAPS",1000,665,218,36,TFT_NAVY);
}

void draw_display_audio() {
  text("DISPLAY & AUDIO", 330, 115, kBlue, 3);
  char value[32];
  snprintf(value, sizeof(value), "%u / 255", g_state.brightness);
  text("BRIGHTNESS", 330, 170, kMuted, 3);
  text(value, 880, 170, TFT_WHITE, 3, middle_right);
  button("-", 930, 144, 134, 52, TFT_DARKGREY);
  button("+", 1084, 144, 134, 52, TFT_DARKCYAN);
  M5.Display.drawFastHLine(330, 210, 888, 0x2945);
  snprintf(value, sizeof(value), g_state.screen_timeout_sec ? "%u SEC" : "NEVER",
           g_state.screen_timeout_sec);
  text("SCREEN TIMEOUT", 330, 270, kMuted, 3);
  text(value, 880, 270, TFT_WHITE, 3, middle_right);
  button("CHANGE", 930, 244, 288, 52, TFT_DARKCYAN);
  M5.Display.drawFastHLine(330, 310, 888, 0x2945);
  snprintf(value, sizeof(value), "%u / 255", g_state.volume);
  text("MASTER VOLUME", 330, 370, kMuted, 3);
  text(value, 880, 370, TFT_WHITE, 3, middle_right);
  button("-", 930, 344, 134, 52, TFT_DARKGREY);
  button("+", 1084, 344, 134, 52, TFT_DARKCYAN);
  M5.Display.drawFastHLine(330, 410, 888, 0x2945);
  text("DEFAULT SOUND", 330, 470, kMuted, 3);
  text(g_state.sound_default ? "ON" : "OFF", 880, 470,
       g_state.sound_default ? kGreen : kMuted, 3, middle_right);
  button(g_state.sound_default ? "ON" : "OFF", 930, 444, 288, 52,
         g_state.sound_default ? TFT_DARKGREEN : TFT_DARKGREY);
  M5.Display.drawFastHLine(330, 510, 888, 0x2945);
  text("SCREEN ORIENTATION", 330, 570, kMuted, 3);
  text(g_state.rotation == 3 ? "LANDSCAPE 180" : "LANDSCAPE", 880, 570,
       TFT_WHITE, 3, middle_right);
  button("ROTATE", 930, 544, 288, 52, TFT_DARKCYAN);
  M5.Display.drawFastHLine(330, 610, 888, 0x2945);
}

void draw_radio_defaults() {
  text("RADIO DEFAULTS", 330, 115, kBlue, 3);
  char value[40];
  value_row("STARTUP DESTINATION", "LAST RADIO", 175);
  value_row("AUTO-START RECEPTION", g_state.auto_start_reception ? "ON" : "OFF", 225);
  value_row("LAST / DEFAULT BAND", g_state.default_band, 275);
  snprintf(value, sizeof(value), "%.3f MHz", g_state.fm_frequency_hz / 1000000.0);
  value_row("FM FREQUENCY", value, 325);
  value_row("GRAPHICS DEFAULT", g_state.graphics_default ? "ON" : "OFF", 375);
  if (g_state.rtl_usb_safe_mode) {
    value_row("USB RECEIVER", "SAFE MODE AFTER REPEATED CRASHES", 425, TFT_ORANGE);
    text("Unplug the RTL-SDR before retrying.", 330, 480, TFT_LIGHTGREY, 2);
    button("UNPLUGGED - RETRY", 330, 515, 280, 50, TFT_MAROON);
  } else {
    value_row("GAIN / BIAS-TEE", "HOME, AM, FM / RF LAB", 425, kMuted);
    button("TOGGLE AUTO-START", 330, 500, 260, 50, TFT_DARKCYAN);
    button("TOGGLE GRAPHICS", 620, 500, 240, 50, TFT_DARKCYAN);
    text("RECEIVER SOURCE, REMOTE SERVER AND RATE ARE ON THE RTL_TCP PAGE", 330, 600, kMuted, 2);
    button("OPEN RTL_TCP SETTINGS", 330, 625, 420, 50, TFT_DARKCYAN);
    if (g_state.remote_status[0]) text(g_state.remote_status, 780, 650, kGreen, 2);
  }
}

// ---- RTL_TCP page -------------------------------------------------------------------------------------------------
// Everything a person sets for a remote rtl_tcp receiver, in one place. Rows at kRtRow0 + n * kRtRowH; the buttons share a column.
constexpr int kRtRow0 = 180;
constexpr int kRtRowH = 48;
int rt_y(int row) { return kRtRow0 + row * kRtRowH; }

void rt_row(const char* label, const char* value, int row, uint16_t color = TFT_WHITE) {
  text(label, 330, rt_y(row), kMuted, 2);
  text(value, 900, rt_y(row), color, 2, middle_right);
}

void draw_rtl_tcp() {
  text("RTL_TCP", 330, 115, kBlue, 3);
  static const char* const kSourceNames[] = {"AUTOMATIC", "LOCAL USB", "REMOTE RTL_TCP"};
  static const char* const kCapNames[] = {"AUTO (UP TO 1.44 MS/s)", "MAX 0.96 MS/s", "0.24 MS/s ONLY"};
  static const char* const kDirectNames[] = {"OFF", "I BRANCH", "Q BRANCH"};
  char value[64];

  rt_row("RECEIVER SOURCE", kSourceNames[g_state.receiver_source < 3 ? g_state.receiver_source : 0], 0);
  button("CHANGE", 930, rt_y(0) - 23, 288, 46, TFT_DARKCYAN);

  rt_row("SERVER", g_state.remote_server[0] ? g_state.remote_server : "NOT SET", 1,
         g_state.remote_server[0] ? TFT_WHITE : kMuted);
  button("EDIT", 930, rt_y(1) - 23, 288, 46, TFT_DARKCYAN);

  rt_row("SAMPLE RATE", kCapNames[g_state.rt_rate_cap < 3 ? g_state.rt_rate_cap : 0], 2);
  button("CHANGE", 930, rt_y(2) - 23, 288, 46, TFT_DARKCYAN);

  if (g_state.rt_ppm_set) snprintf(value, sizeof(value), "%+d PPM", static_cast<int>(g_state.rt_ppm));
  else snprintf(value, sizeof(value), "SERVER DEFAULT");
  rt_row("FREQUENCY CORRECTION", value, 3, g_state.rt_ppm_set ? TFT_WHITE : kMuted);
  button("-10", 930, rt_y(3) - 23, 69, 46, TFT_DARKCYAN);
  button("-1", 1003, rt_y(3) - 23, 69, 46, TFT_DARKCYAN);
  button("+1", 1076, rt_y(3) - 23, 69, 46, TFT_DARKCYAN);
  button("+10", 1149, rt_y(3) - 23, 69, 46, TFT_DARKCYAN);

  rt_row("DIRECT SAMPLING", g_state.rt_direct_set ? kDirectNames[g_state.rt_direct < 3 ? g_state.rt_direct : 0] : "SERVER DEFAULT", 4,
         g_state.rt_direct_set ? TFT_WHITE : kMuted);
  button("CHANGE", 930, rt_y(4) - 23, 288, 46, TFT_DARKCYAN);

  rt_row("OFFSET TUNING", g_state.rt_offset_set ? (g_state.rt_offset_on ? "ON" : "OFF") : "SERVER DEFAULT", 5,
         g_state.rt_offset_set ? TFT_WHITE : kMuted);
  button("TOGGLE", 930, rt_y(5) - 23, 288, 46, TFT_DARKCYAN);

  text("BIAS TEE", 330, rt_y(6), kMuted, 2);
  text("NEVER SENT TO A REMOTE SERVER", 1218, rt_y(6), kMuted, 2, middle_right);   // powering an antenna at the far end is a decision made there

  rt_row("KEEP WI-FI ALIVE", g_state.rt_wifi_keep ? "ON: EVERY 5 MIN" : "OFF", 7, g_state.rt_wifi_keep ? TFT_WHITE : kMuted);
  button("TOGGLE", 930, rt_y(7) - 23, 288, 46, TFT_DARKCYAN);

  M5.Display.drawFastHLine(330, rt_y(7) + 28, 888, 0x2945);
  const bool live = g_state.rt_state[0] != '\0';
  if (live && g_state.rt_link_pct > 0) snprintf(value, sizeof(value), "%s, LINK %u%%", g_state.rt_state, static_cast<unsigned>(g_state.rt_link_pct));
  else snprintf(value, sizeof(value), "%s", live ? g_state.rt_state : "NOT RUNNING");
  text("CONNECTION", 330, 570, kMuted, 2);
  text(value, 1218, 570, live && g_state.rt_link_pct >= 85 ? kGreen : TFT_WHITE, 2, middle_right);
  if (g_state.rt_tuner[0])
    snprintf(value, sizeof(value), "%s, %u GAIN STEPS, %.2f MS/s", g_state.rt_tuner,
             static_cast<unsigned>(g_state.rt_gain_steps), g_state.rt_rate_sps / 1000000.0);
  else snprintf(value, sizeof(value), "NO SERVER GREETING YET");
  text("SERVER REPORTS", 330, 606, kMuted, 2);
  text(value, 1218, 606, TFT_WHITE, 2, middle_right);
  snprintf(value, sizeof(value), "%.1f GB IN, %.1f%% LOST, %u RECONNECTS", g_state.rt_received_mb / 1000.0,
           g_state.rt_lost_permille / 10.0, static_cast<unsigned>(g_state.rt_reconnects));
  text("TRAFFIC", 330, 642, kMuted, 2);
  text(value, 1218, 642, TFT_WHITE, 2, middle_right);
  if (g_state.rt_reason[0]) {
    snprintf(value, sizeof(value), "LAST: %s", g_state.rt_reason);
    text(value, 330, 678, TFT_ORANGE, 2);
  }
}

void draw_storage() {
  text("STORAGE", 330, 115, kBlue, 3);
  char value[48];
  value_row("SD HEALTH", g_state.sd_ready ? "READY" : "NOT MOUNTED", 175,
            g_state.sd_ready ? kGreen : TFT_ORANGE);
  snprintf(value, sizeof(value), "%.1f / %.1f GB FREE",
           g_state.sd_free_bytes / 1073741824.0, g_state.sd_total_bytes / 1073741824.0);
  value_row("CAPACITY", g_state.sd_ready ? value : "--", 225);
  value_row("DATABASES", "CALCULATING ON DEMAND", 275, kMuted);
  value_row("MAPS", "CALCULATING ON DEMAND", 325, kMuted);
  value_row("RECORDINGS / LOGS", "CALCULATING ON DEMAND", 375, kMuted);
  text("Targeted deletion requires hold and confirmation; partitioning stays in M5Launcher.",
       330, 470, TFT_LIGHTGREY, 2);
}

static bool accessory_forget_confirmation=false;
void draw_companion() {
  text("ACCESSORIES & COMPANION", 330, 115, kBlue, 3);
  value_row("WEB CONSOLE", g_state.web_console_enabled ? "ON" : "OFF", 175,
            g_state.web_console_enabled ? kGreen : kMuted);
  button(g_state.web_console_enabled ? "DISABLE" : "ENABLE", 960, 150, 170, 48,
         g_state.web_console_enabled ? TFT_MAROON : TFT_DARKGREEN);
  value_row("URL",
            g_state.web_console_listening && g_state.web_console_url[0]
                ? g_state.web_console_url
                : "OFFLINE",
            225, g_state.web_console_listening ? kGreen : kMuted);
  value_row("LOCAL DISCOVERY",
            g_state.web_console_listening ? "orcsdr.local" : "NOT ENABLED", 275,
            g_state.web_console_listening ? kGreen : kMuted);
  text("LAN console is read-only; no passwords, location, or device control.",330,315,kMuted,2);
  value_row("BLUETOOTH", g_state.companion_supported ? "AVAILABLE" : "FEASIBILITY PENDING",
            375, kMuted);
#if ORCSDR_ORCDIAL
  text("ORCDIAL ACCESSORY",330,420,kBlue,3);
  char info[96];snprintf(info,sizeof info,"OrcDial  %s  |  %s",g_state.orcdial_identity,g_state.orcdial_upgrade?"PAIRING UPGRADE REQUIRED":g_state.orcdial_paired?"TRUSTED":"NOT PAIRED");
  text(info,330,460,g_state.orcdial_paired?kGreen:TFT_LIGHTGREY,2);
  if(accessory_forget_confirmation) {
    text("Forget this Dial and require new pairing?",330,505,TFT_LIGHTGREY,2);
    button("CANCEL",330,540,280,48,TFT_DARKCYAN);
    button("FORGET & RE-PAIR",640,540,330,48,TFT_MAROON);
  }else if(g_state.orcdial_verifying) {
    snprintf(info,sizeof info,"COMPARE ON BOTH DEVICES: %06lu",(unsigned long)g_state.orcdial_code);
    text(info,330,502,kBlue,3);
    button("CODES MATCH",330,540,280,48,TFT_DARKGREEN);
    button("CANCEL PAIRING",640,540,330,48,TFT_MAROON);
  }else {
    snprintf(info,sizeof info,"Connection: %s",g_state.orcdial_connection);text(info,330,505,TFT_LIGHTGREY,2);
    button(!strcmp(g_state.orcdial_failure,"Storage failed")?"RETRY FORGET":g_state.orcdial_pairing?"CANCEL PAIRING":g_state.orcdial_connected?"DISCONNECT":g_state.orcdial_paired?"CONNECT":"PAIR",330,540,280,48,TFT_DARKCYAN);
    if(g_state.orcdial_paired || !strcmp(g_state.orcdial_failure,"Storage failed"))button("FORGET & RE-PAIR",640,540,330,48,TFT_MAROON);
  }
  if(strcmp(g_state.orcdial_failure,"None")) {
    text(!strcmp(g_state.orcdial_failure,"Storage failed")?"STORAGE FAILED: trust may return after restart. Retry Forget.":g_state.orcdial_failure,330,660,TFT_RED,2);
  }
  if(g_state.orcdial_paired)button(g_state.orcdial_boot_connect?"BOOT CONNECT: ON":"BOOT CONNECT: OFF",640,606,330,48,TFT_DARKCYAN);
  text("Pair once; trust survives updates. Confirm the same code on both devices.",330,690,TFT_LIGHTGREY,2);
#endif

}

void draw_system_power() {
  M5.Display.fillRect(330, 160, 890, 200, kBg);
  char value[48];
  if (g_state.battery_mv >= 0 && g_state.battery_level >= 0) {
    snprintf(value, sizeof(value), "%d mV  /  %ld%%", g_state.battery_mv,
             static_cast<long>(g_state.battery_level));
  } else if (g_state.battery_mv >= 0) {   // a voltage but no percentage: no cell connected
    snprintf(value, sizeof(value), "%d mV  /  --", g_state.battery_mv);
  } else {
    strlcpy(value, "UNAVAILABLE", sizeof(value));
  }
  value_row("BATTERY RAIL", value, 175, g_state.battery_mv >= 0 ? kGreen : TFT_ORANGE);
  value_row("CHARGE STATE", g_state.charging_state[0] ? g_state.charging_state : "UNKNOWN", 225);
  snprintf(value, sizeof(value), "%ld mA (RAW)",
           static_cast<long>(g_state.battery_current_ma));
  value_row("BATTERY CURRENT", value, 275);
  if (g_state.vbus_mv >= 0)
    snprintf(value, sizeof(value), "%d mV", g_state.vbus_mv);
  else
    strlcpy(value, "NOT EXPOSED", sizeof(value));
  value_row("USB / VBUS", value, 325, g_state.vbus_mv >= 0 ? kGreen : kMuted);
}

// FORGET COMPUTER: clears the serial pairing key, so a lost key file never needs a full flash erase. Touching the
// screen twice is the proof that someone is at the device; any other tap disarms it.
constexpr int kForgetX = 460, kForgetY = 100, kForgetW = 230, kForgetH = 46;
static bool g_forget_computer_armed = false;

void draw_system() {
  text("SYSTEM", 330, 115, kBlue, 3);
  button("SET CLOCK", 1000, 100, 218, 46, TFT_DARKCYAN);
  button("RUN SETUP",720,100,240,46,TFT_NAVY);
  button(g_forget_computer_armed ? "TAP TO CONFIRM" : "FORGET COMPUTER", kForgetX, kForgetY, kForgetW, kForgetH,
         !g_state.host_paired ? TFT_DARKGREY : g_forget_computer_armed ? TFT_RED : TFT_MAROON);
  char value[48];
  draw_system_power();
  const bool local_known = g_state.rtc_valid && g_state.rtc_local[0];
  value_row("LOCAL TIME", local_known ? g_state.rtc_local : "TIME NOT SET", 375, local_known ? kGreen : TFT_ORANGE);
  value_row("UTC TIME", g_state.rtc_valid ? g_state.rtc_utc : "TIME NOT SET",
            415, g_state.rtc_valid ? kGreen : TFT_ORANGE);
  clock_settings::format_offset(value, sizeof(value), g_state.utc_offset_minutes);
  value_row("TIME ZONE", value, 455);
  value_row("BUILD", g_state.build_identity, 495);
  snprintf(value, sizeof(value), "%lu SEC", static_cast<unsigned long>(g_state.uptime_seconds));
  value_row("UPTIME", value, 535);
  value_row("NETWORK", g_state.wifi_connected ? "CONNECTED" : "OFFLINE", 575);
  value_row("SD", g_state.sd_ready ? "READY" : "UNAVAILABLE", 615);
  if (g_forget_computer_armed) {
    text("Forget the paired computer's key? Any computer can then pair again.", 330, 660, TFT_ORANGE, 2);
    return;
  }
  text(g_state.rtc_valid ?
#if ORCSDR_PLAIN_BOARD
         "No clock chip: the time is fetched over Wi-Fi after each restart."
#else
         "The hardware clock holds UTC; the time zone is only an offset."
#endif
                         : "Tap SET CLOCK, or USB: python tools/sync_tab5_rtc.py COMx",
       330, 654, g_state.rtc_valid ? TFT_LIGHTGREY : TFT_ORANGE, 2);
  text("RF DB: FCC ULS/LMS (Public Domain, 17 USC 105) | US Census 2020",
       330, 686, kMuted, 2);
}

void draw_content();

// ---- Clock editor ---------------------------------------------------------------------------------------------
constexpr int kClockColumnX = 360, kClockColumnPitch = 172, kClockButtonW = 150, kClockButtonH = 54;
constexpr int kClockPlusY = 178, kClockMinusY = 290;
constexpr int kOffsetMinusX = 760, kOffsetPlusX = 1100, kOffsetValueX = 985, kOffsetY = 372, kOffsetButtonW = 110,
              kOffsetButtonH = 56;
constexpr int kClockActionY = 530, kClockActionW = 260, kClockActionH = 58;
constexpr int kNtpX = 360, kCancelX = 640, kSaveX = 920;

void clock_load_fields() {
  g_clock_offset = g_state.utc_offset_minutes;
  clock_settings::LocalTime local;
  if (g_state.rtc_valid && clock_settings::utc_to_local(g_state.rtc_epoch, g_clock_offset, &local))
    g_clock_local = local;
  else
    g_clock_local = clock_settings::LocalTime{};
}

void draw_clock_editor() {
  M5.Display.fillRect(kRailW, kHeaderH, 1280 - kRailW, 720 - kHeaderH, kBg);
  text("SET CLOCK", 330, 112, kBlue, 3);
  static constexpr const char* kNames[] = {"YEAR", "MONTH", "DAY", "HOUR", "MIN"};
  const int values[] = {g_clock_local.year, g_clock_local.month, g_clock_local.day, g_clock_local.hour,
                        g_clock_local.minute};
  char value[40];
  for (int i = 0; i < 5; ++i) {
    const int x = kClockColumnX + i * kClockColumnPitch;
    text(kNames[i], x + kClockButtonW / 2, 160, kMuted, 2, middle_center);
    button("+", x, kClockPlusY, kClockButtonW, kClockButtonH, TFT_DARKCYAN);
    snprintf(value, sizeof(value), i == 0 ? "%04d" : "%02d", values[i]);
    text(value, x + kClockButtonW / 2, 262, TFT_WHITE, 4, middle_center);
    button("-", x, kClockMinusY, kClockButtonW, kClockButtonH, TFT_DARKGREY);
  }
  text("UTC OFFSET (TIME ZONE)", 360, 400, kMuted, 2);
  button("-", kOffsetMinusX, kOffsetY, kOffsetButtonW, kOffsetButtonH, TFT_DARKGREY);
  clock_settings::format_offset(value, sizeof(value), g_clock_offset);
  text(value, kOffsetValueX, 400, kGreen, 3, middle_center);
  button("+", kOffsetPlusX, kOffsetY, kOffsetButtonW, kOffsetButtonH, TFT_DARKCYAN);
  uint32_t utc = 0;
  if (clock_settings::local_to_utc(g_clock_local, g_clock_offset, &utc)) {
    char stamp[24]{};
    clock_settings::format_local(stamp, sizeof(stamp), utc, 0);
    snprintf(value, sizeof(value), "SETS UTC  %sZ", stamp);
    text(value, 360, 468, TFT_LIGHTGREY, 2);
  } else {
    text("OUT OF RANGE (2024 - 2099 UTC)", 360, 468, TFT_ORANGE, 2);
  }
  const char* note = g_state.ntp_state == 1 ? "Contacting the time server..."
                     : g_state.ntp_state == 2 ? "Clock set from the network."
                     : g_state.ntp_state == 3 ? "Network time failed; set it by hand."
                     : g_state.wifi_connected ? "Wi-Fi is connected: SYNC NTP can set the clock (optional)."
                                              : "No Wi-Fi needed: set the time by hand.";
  text(note, 360, 500, g_state.ntp_state == 3 ? TFT_ORANGE : kMuted, 2);
  const bool ntp_ready = g_state.wifi_connected && g_state.ntp_state != 1 && !g_ntp_tapped;
  button("SYNC NTP", kNtpX, kClockActionY, kClockActionW, kClockActionH, ntp_ready ? TFT_DARKCYAN : TFT_DARKGREY);
  button("CANCEL", kCancelX, kClockActionY, kClockActionW, kClockActionH, TFT_MAROON);
  button("SAVE", kSaveX, kClockActionY, kClockActionW, kClockActionH, TFT_DARKGREEN);
}

void start_clock_edit() {
  g_clock_edit = true;
  g_clock_dirty = false;
  clock_load_fields();
  g_ntp_tapped = false;
  draw_clock_editor();
}

Action handle_clock_editor(int x, int y) {
  using clock_settings::Field;
  static constexpr Field kFields[] = {Field::year, Field::month, Field::day, Field::hour, Field::minute};
  for (int i = 0; i < 5; ++i) {
    const int column = kClockColumnX + i * kClockColumnPitch;
    const bool plus = hit(x, y, column, kClockPlusY, kClockButtonW, kClockButtonH);
    const bool minus = hit(x, y, column, kClockMinusY, kClockButtonW, kClockButtonH);
    if (plus || minus) {
      g_clock_local = clock_settings::adjust(g_clock_local, kFields[i], plus ? 1 : -1);
      g_clock_dirty = true;
      draw_clock_editor();
      return {};
    }
  }
  const bool offset_minus = hit(x, y, kOffsetMinusX, kOffsetY, kOffsetButtonW, kOffsetButtonH);
  const bool offset_plus = hit(x, y, kOffsetPlusX, kOffsetY, kOffsetButtonW, kOffsetButtonH);
  if (offset_minus || offset_plus) {
    const int32_t next = clock_settings::step_offset(g_clock_offset, offset_plus ? 1 : -1);
    if (next == g_clock_offset) return {};
    g_clock_offset = next;   // nothing is stored until SAVE
    // If only the zone is being changed the RTC is already right: show the same instant in the new zone.
    clock_settings::LocalTime local;
    if (!g_clock_dirty && g_state.rtc_valid && clock_settings::utc_to_local(g_state.rtc_epoch, next, &local))
      g_clock_local = local;
    draw_clock_editor();
    return {};
  }
  if (hit(x, y, kNtpX, kClockActionY, kClockActionW, kClockActionH))
  {
    if (!g_state.wifi_connected || g_state.ntp_state == 1 || g_ntp_tapped) return {};
    g_ntp_tapped = true;   // one request per tap, even before the new state is reported
    return {ActionKind::clock_ntp_sync, 0};
  }
  if (hit(x, y, kCancelX, kClockActionY, kClockActionW, kClockActionH)) {
    g_clock_edit = false;   // nothing was stored, so there is nothing to undo
    draw_content();
    return {};
  }
  if (hit(x, y, kSaveX, kClockActionY, kClockActionW, kClockActionH)) {
    if (!g_clock_dirty && g_state.rtc_valid) {   // only the zone can have changed; the RTC is already right
      g_clock_edit = false;
      draw_content();
      return g_clock_offset != g_state.utc_offset_minutes ? Action{ActionKind::clock_offset_changed, g_clock_offset}
                                                           : Action{};
    }
    uint32_t utc = 0;
    if (!clock_settings::local_to_utc(g_clock_local, g_clock_offset, &utc)) return {};
    g_clock_edit = false;
    draw_content();
    return {ActionKind::clock_set_utc, g_clock_offset, utc};
  }
  return {};
}

void draw_content() {
  if (g_clock_edit) {
    draw_clock_editor();
    return;
  }
  M5.Display.fillRect(kRailW, kHeaderH, 1280 - kRailW, 720 - kHeaderH, kBg);
  switch (g_section) {
    case Section::connectivity: draw_connectivity(); break;
    case Section::firmware_updates: draw_firmware_updates(); break;
    case Section::location_adsb: draw_location(); break;
    case Section::data_maps: draw_data_maps(); break;
    case Section::display_audio: draw_display_audio(); break;
    case Section::radio_defaults: draw_radio_defaults(); break;
    case Section::rtl_tcp: draw_rtl_tcp(); break;
    case Section::storage: draw_storage(); break;
    case Section::companion: draw_companion(); break;
    case Section::system: draw_system(); break;
    default: break;
  }
}

void start_edit(EditField field) {
  g_edit = field;
  const int32_t value = field == EditField::latitude ? g_state.latitude_e7
                                                     : g_state.longitude_e7;
  snprintf(g_entry, sizeof(g_entry), "%.7f", value / 10000000.0);
}

void draw_keypad() {
  M5.Display.fillRect(kRailW, kHeaderH, 1280 - kRailW, 720 - kHeaderH, kBg);
  text(g_edit == EditField::latitude ? "EDIT LATITUDE" : "EDIT LONGITUDE",
       330, 112, kBlue, 3);
  button(g_entry[0] ? g_entry : "0", 360, 150, 820, 58, TFT_NAVY);
  static constexpr const char* keys[] = {"1", "2", "3", "4", "5", "6", "7",
                                          "8", "9", "-", "0", ".", "BACK"};
  for (int i = 0; i < 13; ++i) {
    const int col = i % 4, row = i / 4;
    button(keys[i], 360 + col * 205, 235 + row * 68, 185, 54, TFT_DARKGREY);
  }
  button("CANCEL", 360, 515, 385, 58, TFT_MAROON);
  button("SAVE", 795, 515, 385, 58, TFT_DARKGREEN);
}

void begin_wifi_edit(WifiEdit edit, const char* ssid = nullptr) {
  g_wifi_edit = edit;
  g_wifi_shift = false;
  g_wifi_symbols = false;
  g_wifi_show_password = false;
  if (ssid) strlcpy(g_wifi_edit_ssid, ssid, sizeof(g_wifi_edit_ssid));
  else g_wifi_edit_ssid[0] = '\0';
  g_wifi_edit_password[0] = '\0';
  text_editor::begin(edit == WifiEdit::ssid ? "HIDDEN NETWORK SSID" : "WI-FI PASSWORD",
                     edit == WifiEdit::ssid ? g_wifi_edit_ssid : g_wifi_edit_password,
                     edit == WifiEdit::ssid ? sizeof(g_wifi_edit_ssid) - 1
                                            : sizeof(g_wifi_edit_password) - 1,
                     edit == WifiEdit::password, edit == WifiEdit::ssid ? "NEXT" : "CONNECT");
}

const char* wifi_key_row(int row) {
  static constexpr const char* kNormal[] = {
      "1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
  static constexpr const char* kShift[] = {
      "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
  static constexpr const char* kSymbols[] = {
      "!@#$%^&*()", "-_=+[]{}\\|", ";:'\",.<>?/`~", ""};
  return g_wifi_symbols ? kSymbols[row] : (g_wifi_shift ? kShift[row] : kNormal[row]);
}

void draw_wifi_keyboard() {
  if (!text_editor::active())
    text_editor::begin(g_wifi_edit == WifiEdit::ssid ? "HIDDEN NETWORK SSID" : "WI-FI PASSWORD",
                       g_wifi_edit == WifiEdit::ssid ? g_wifi_edit_ssid : g_wifi_edit_password,
                       g_wifi_edit == WifiEdit::ssid ? sizeof(g_wifi_edit_ssid) - 1
                                                      : sizeof(g_wifi_edit_password) - 1,
                       g_wifi_edit == WifiEdit::password,
                       g_wifi_edit == WifiEdit::ssid ? "NEXT" : "CONNECT");
  text_editor::draw();
}

Action queue_wifi_request(const char* ssid, const char* password) {
  if (!ssid || !ssid[0]) return {};
  strlcpy(g_wifi_request_ssid, ssid, sizeof(g_wifi_request_ssid));
  strlcpy(g_wifi_request_password, password ? password : "",
          sizeof(g_wifi_request_password));
  memset(g_wifi_edit_password, 0, sizeof(g_wifi_edit_password));
  g_wifi_request_pending = true;
  g_wifi_edit = WifiEdit::none;
  draw_content();
  return {ActionKind::connect_wifi, 0};
}

Action handle_wifi_keyboard(int x, int y) {
  const auto result = text_editor::handle_touch(x, y);
  char* entry = g_wifi_edit == WifiEdit::ssid ? g_wifi_edit_ssid : g_wifi_edit_password;
  const size_t capacity = g_wifi_edit == WifiEdit::ssid ? sizeof(g_wifi_edit_ssid)
                                                        : sizeof(g_wifi_edit_password);
  strlcpy(entry, text_editor::value(), capacity);
  if (result == text_editor::Result::cancelled) {
    memset(g_wifi_edit_password, 0, sizeof(g_wifi_edit_password));
    g_wifi_edit = WifiEdit::none;
    draw_content();
    return {};
  }
  if (result == text_editor::Result::accepted) {
    if (g_wifi_edit == WifiEdit::ssid) {
      if (!g_wifi_edit_ssid[0]) return {};
      g_wifi_edit = WifiEdit::password;
      text_editor::begin("WI-FI PASSWORD", g_wifi_edit_password,
                         sizeof(g_wifi_edit_password) - 1, true, "CONNECT");
      draw_wifi_keyboard();
      return {};
    }
    return queue_wifi_request(g_wifi_edit_ssid, g_wifi_edit_password);
  }
  return {};
}

bool accept_location_query();

Action handle_location_keyboard(int x, int y) {
  const auto result = text_editor::handle_touch(x, y);
  if (!g_remote_target) strlcpy(g_location_query, text_editor::value(), sizeof(g_location_query));
  if (result == text_editor::Result::cancelled) {
    g_location_edit = false;
    g_remote_target = false;
    draw_content();
  } else if (result == text_editor::Result::accepted && g_remote_target) {
    g_location_edit = false;
    g_remote_target = false;
    strlcpy(g_remote_pending, text_editor::value(), sizeof(g_remote_pending));
    g_remote_request_pending = g_remote_pending[0] != '\0';
    draw_content();
    if (!g_remote_request_pending) return {};
    return {ActionKind::remote_server_changed, 0};
  } else if (result == text_editor::Result::accepted) {
    const bool queued = accept_location_query();
    draw_content();
    if (!queued) return {};
    return {ActionKind::location_query_lookup, 0};
  }
  return {};
}

bool accept_location_query() {
  g_location_edit = false;
  if (!g_location_query[0]) return false;
  g_location_request_pending = true;
  return true;
}

bool valid_coordinate(EditField field, double value) {
  return std::isfinite(value) &&
         (field == EditField::latitude ? value >= -90.0 && value <= 90.0
                                       : value >= -180.0 && value <= 180.0);
}

Action handle_keypad(int x, int y) {
  if (hit(x, y, 360, 515, 385, 58)) {
    g_edit = EditField::none;
    draw_content();
    return {};
  }
  if (hit(x, y, 795, 515, 385, 58)) {
    char* end = nullptr;
    const double value = strtod(g_entry, &end);
    if (end != g_entry && *end == '\0' && valid_coordinate(g_edit, value)) {
      const int32_t e7 = static_cast<int32_t>(llround(value * 10000000.0));
      if (g_edit == EditField::latitude) {
        g_state.latitude_e7 = e7;
        g_latitude_set = true;
      } else {
        g_state.longitude_e7 = e7;
        g_longitude_set = true;
      }
      g_state.location_configured = g_latitude_set && g_longitude_set;
      g_edit = EditField::none;
      draw_content();
      return {ActionKind::location_changed, 0};
    }
    return {};
  }
  static constexpr char keys[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9',
                                   '-', '0', '.', '\b'};
  for (int i = 0; i < 13; ++i) {
    const int col = i % 4, row = i / 4;
    if (!hit(x, y, 360 + col * 205, 235 + row * 68, 185, 54)) continue;
    const size_t length = strlen(g_entry);
    if (keys[i] == '\b') {
      if (length) g_entry[length - 1] = '\0';
    } else if (length + 1 < sizeof(g_entry)) {
      g_entry[length] = keys[i];
      g_entry[length + 1] = '\0';
    }
    draw_keypad();
    return {};
  }
  return {};
}

template <typename T, size_t N>
T next_value(T current, const T (&values)[N]) {
  size_t index = 0;
  while (index < N && values[index] != current) ++index;
  return values[(index + 1) % N];
}

}  // namespace

void enter(const State& state_value, Section section) {
  g_state = state_value;
  g_section = section;
  g_edit = EditField::none;
  g_wifi_edit = WifiEdit::none;
  g_location_edit = false;
  g_remote_target = false;
  g_clock_edit = false;
  g_forget_computer_armed = false;
  g_catalog_cursor.armed = -1;
  g_catalog_cursor.page = 0;
  g_active = true;
  g_latitude_set = state_value.location_configured;
  g_longitude_set = state_value.location_configured;
  draw();
}

void leave() {
  accessory_forget_confirmation=false;
  g_forget_computer_armed = false;
  g_active = false;
  g_edit = EditField::none;
  g_wifi_edit = WifiEdit::none;
  g_location_edit = false;
  g_remote_target = false;
  g_clock_edit = false;
}

void draw() {
  M5.Display.setFont(nullptr);
  M5.Display.setTextSize(1);
  M5.Display.fillScreen(kBg);
  ensure_rail_visible();   // opening on a page that is below the fold scrolls the selector to it
  draw_header();
  draw_rail();
  draw_content();
}

void update(const State& state_value) {
  const bool header_changed = g_state.wifi_power_enabled != state_value.wifi_power_enabled ||
                              g_state.wifi_start_at_boot != state_value.wifi_start_at_boot ||
                              g_state.wifi_external_antenna != state_value.wifi_external_antenna ||
                              g_state.wifi_connected != state_value.wifi_connected ||
                              g_state.wifi_connecting != state_value.wifi_connecting ||
                              g_state.wifi_scanning != state_value.wifi_scanning ||
                              g_state.sound_default != state_value.sound_default ||
                              strcmp(g_state.wifi_ssid, state_value.wifi_ssid) != 0 ||
                              strcmp(g_state.wifi_ip, state_value.wifi_ip) != 0;
  const bool page_changed = g_section == Section::connectivity &&
                            (g_state.wifi_power_enabled != state_value.wifi_power_enabled ||
                             g_state.wifi_start_at_boot != state_value.wifi_start_at_boot ||
                             g_state.wifi_external_antenna != state_value.wifi_external_antenna ||
                             g_state.wifi_scanning != state_value.wifi_scanning ||
                             g_state.wifi_connecting != state_value.wifi_connecting ||
                             g_state.wifi_hosted_update_required != state_value.wifi_hosted_update_required ||
                             g_state.network_count != state_value.network_count ||
                             g_state.saved_network_count != state_value.saved_network_count ||
                             g_state.wifi_rssi != state_value.wifi_rssi ||
                             memcmp(g_state.networks, state_value.networks,
                                    sizeof(g_state.networks)) != 0 ||
                             strcmp(g_state.wifi_message, state_value.wifi_message) != 0 ||
                             strcmp(g_state.wifi_hosted_host_version,
                                    state_value.wifi_hosted_host_version) != 0 ||
                             strcmp(g_state.wifi_hosted_c6_version,
                                    state_value.wifi_hosted_c6_version) != 0 ||
                             memcmp(g_state.profiles, state_value.profiles,
                                    sizeof(g_state.profiles)) != 0);
  const bool firmware_changed = g_section == Section::firmware_updates &&
      (g_state.wifi_hosted_transport_ready != state_value.wifi_hosted_transport_ready ||
       g_state.wifi_c6_image_embedded != state_value.wifi_c6_image_embedded ||
       g_state.wifi_c6_update_percent != state_value.wifi_c6_update_percent ||
       strcmp(g_state.wifi_hosted_host_version, state_value.wifi_hosted_host_version) != 0 ||
       strcmp(g_state.wifi_hosted_c6_version, state_value.wifi_hosted_c6_version) != 0 ||
       strcmp(g_state.wifi_c6_update_state, state_value.wifi_c6_update_state) != 0 ||
       strcmp(g_state.wifi_c6_update_stage, state_value.wifi_c6_update_stage) != 0);
  const bool power_changed = g_section == Section::system &&
                             (g_state.battery_level != state_value.battery_level ||
                              g_state.battery_mv != state_value.battery_mv ||
                              g_state.battery_current_ma != state_value.battery_current_ma ||
                              g_state.vbus_mv != state_value.vbus_mv ||
                              strcmp(g_state.charging_state, state_value.charging_state) != 0);
  const bool clock_changed = g_section == Section::system &&
                             (g_state.rtc_valid != state_value.rtc_valid ||
                              strcmp(g_state.rtc_utc, state_value.rtc_utc) != 0 ||
                              strcmp(g_state.rtc_local, state_value.rtc_local) != 0 ||
                              g_state.utc_offset_minutes != state_value.utc_offset_minutes ||
                              g_state.host_paired != state_value.host_paired);
  // Paired or forgotten from elsewhere (serial PAIR) while armed: start over rather than confirm a stale question.
  if (g_state.host_paired != state_value.host_paired) g_forget_computer_armed = false;
  const bool ntp_changed = g_state.ntp_state != state_value.ntp_state;
  if (ntp_changed) g_ntp_tapped = false;
  const bool rtc_flipped = g_state.rtc_valid != state_value.rtc_valid;
  const bool catalog_inventory_changed =
      (g_state.catalog_ready != state_value.catalog_ready || g_state.catalog_busy != state_value.catalog_busy ||
       g_state.catalog_progress_percent != state_value.catalog_progress_percent ||
       strcmp(g_state.catalog_message, state_value.catalog_message) != 0 ||
       strcmp(g_state.catalog_date, state_value.catalog_date) != 0 ||
       memcmp(g_state.catalog_packs, state_value.catalog_packs, sizeof(g_state.catalog_packs)) != 0);
  const bool catalog_changed = g_section == Section::data_maps && catalog_inventory_changed;
  const bool location_changed = g_section == Section::location_adsb &&
      (g_state.location_configured != state_value.location_configured ||
       g_state.latitude_e7 != state_value.latitude_e7 ||
       g_state.longitude_e7 != state_value.longitude_e7 ||
       strcmp(g_state.location_label,state_value.location_label) != 0 ||
       strcmp(g_state.map_pack,state_value.map_pack) != 0 ||
       g_state.ip_location_busy != state_value.ip_location_busy ||
       g_state.ip_location_ready != state_value.ip_location_ready ||
       g_state.ip_latitude_e7 != state_value.ip_latitude_e7 ||
       g_state.ip_longitude_e7 != state_value.ip_longitude_e7 ||
       strcmp(g_state.ip_location_label, state_value.ip_location_label) != 0 ||
       strcmp(g_state.ip_location_message, state_value.ip_location_message) != 0 ||
       g_state.area_state_fips != state_value.area_state_fips ||
       g_state.area_county_fips != state_value.area_county_fips ||
       strcmp(g_state.area_label, state_value.area_label) != 0 ||
       strcmp(g_state.db_status, state_value.db_status) != 0);
  const bool companion_changed = g_section == Section::companion &&
      (g_state.web_console_enabled != state_value.web_console_enabled ||
       g_state.web_console_listening != state_value.web_console_listening ||
       strcmp(g_state.web_console_url, state_value.web_console_url) != 0 ||
       g_state.orcdial_pairing != state_value.orcdial_pairing ||
       g_state.orcdial_connected != state_value.orcdial_connected ||
       g_state.orcdial_verifying != state_value.orcdial_verifying ||
       g_state.orcdial_boot_connect != state_value.orcdial_boot_connect ||
       g_state.orcdial_upgrade != state_value.orcdial_upgrade ||
       g_state.orcdial_code != state_value.orcdial_code ||
       strcmp(g_state.orcdial_connection,state_value.orcdial_connection) ||
       strcmp(g_state.orcdial_failure,state_value.orcdial_failure) ||
       g_state.orcdial_paired != state_value.orcdial_paired ||
       g_state.orcdial_bridge_ready != state_value.orcdial_bridge_ready);
  const bool remote_changed = g_section == Section::radio_defaults &&
      (g_state.receiver_source != state_value.receiver_source ||
       strcmp(g_state.remote_server, state_value.remote_server) != 0 ||
       strcmp(g_state.remote_status, state_value.remote_status) != 0);
  const bool rtl_tcp_changed = g_section == Section::rtl_tcp &&
      (g_state.receiver_source != state_value.receiver_source ||
       strcmp(g_state.remote_server, state_value.remote_server) != 0 ||
       g_state.rt_rate_cap != state_value.rt_rate_cap || g_state.rt_ppm != state_value.rt_ppm ||
       g_state.rt_ppm_set != state_value.rt_ppm_set || g_state.rt_direct != state_value.rt_direct ||
       g_state.rt_direct_set != state_value.rt_direct_set || g_state.rt_offset_set != state_value.rt_offset_set ||
       g_state.rt_offset_on != state_value.rt_offset_on || g_state.rt_wifi_keep != state_value.rt_wifi_keep || strcmp(g_state.rt_state, state_value.rt_state) != 0 ||
       strcmp(g_state.rt_reason, state_value.rt_reason) != 0 || g_state.rt_link_pct != state_value.rt_link_pct ||
       g_state.rt_rate_sps != state_value.rt_rate_sps || strcmp(g_state.rt_tuner, state_value.rt_tuner) != 0 ||
       g_state.rt_gain_steps != state_value.rt_gain_steps || g_state.rt_received_mb != state_value.rt_received_mb ||
       g_state.rt_lost_permille != state_value.rt_lost_permille || g_state.rt_reconnects != state_value.rt_reconnects);
  if (catalog_inventory_changed) g_catalog_cursor.catalog_changed(state_value.catalog_packs);
  g_state = state_value;
  if(g_edit==EditField::none&&g_state.location_configured)g_latitude_set=g_longitude_set=true;
  if (g_clock_edit) {
    // Keep the editor live: a finished NTP sync or a newly valid RTC refreshes untouched fields.
    if (!g_clock_dirty && ((ntp_changed && g_state.ntp_state == 2) || rtc_flipped)) clock_load_fields();
    if (ntp_changed || rtc_flipped || header_changed) draw_clock_editor();   // header_changed includes a Wi-Fi change
    if (header_changed) draw_header();
    return;
  }
  if (header_changed) draw_header();
  if (page_changed && g_edit == EditField::none && g_wifi_edit == WifiEdit::none && !g_location_edit)
    draw_content();
  if (firmware_changed && g_edit == EditField::none && g_wifi_edit == WifiEdit::none)
    draw_content();
  if (power_changed && g_edit == EditField::none && g_wifi_edit == WifiEdit::none)
    draw_system_power();
  if (clock_changed && g_edit == EditField::none && g_wifi_edit == WifiEdit::none)
    draw_content();
  if (catalog_changed && g_edit == EditField::none && g_wifi_edit == WifiEdit::none)
    draw_content();
  if (location_changed && g_edit == EditField::none && g_wifi_edit == WifiEdit::none && !g_location_edit)
    draw_content();
  if (companion_changed && g_edit == EditField::none && g_wifi_edit == WifiEdit::none)
    draw_content();
  if ((remote_changed || rtl_tcp_changed) && g_edit == EditField::none && g_wifi_edit == WifiEdit::none && !g_location_edit)
    draw_content();
}

bool begin_clock_edit() {
  if(!g_active||g_section!=Section::system)return false;
  start_clock_edit();return true;
}
Action begin_location_method(int method) {
  if(method==0)return {ActionKind::location_ip_lookup,0};
  if(method==1) {
    g_location_edit=true;
    text_editor::begin("ZIP CODE OR ADDRESS",g_location_query,sizeof(g_location_query)-1,false,"LOOK UP");
    text_editor::draw();
  } else if(method==2) {start_edit(EditField::latitude);draw_keypad();}
  return {};
}

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return {};
  // The full-width text editor covers the header strip (y >= 72) and rail; repaint both once it closes.
  if (g_location_edit) {
    const Action action = handle_location_keyboard(x, y);
    if (!g_location_edit) {
      draw_header();
      draw_rail();
    }
    return action;
  }
  if (g_wifi_edit != WifiEdit::none) {
    const Action action = handle_wifi_keyboard(x, y);
    if (g_wifi_edit == WifiEdit::none) {
      draw_header();
      draw_rail();
    }
    return action;
  }
  if (g_edit != EditField::none) return handle_keypad(x, y);
  if (g_area_edit != 0) {
    if (hit(x, y, 720, 13, 126, 46)) { g_area_edit = 0; g_active = false; return {ActionKind::close, 0}; }
    if (x < kRailW && y >= kRailY) { g_area_edit = 0; }
    else return handle_area_editor(x, y);
  }
  if (g_clock_edit) {
    if (hit(x, y, 720, 13, 126, 46)) {   // CLOSE
      g_clock_edit = false;
      g_active = false;
      return {ActionKind::close, 0};
    }
    if (x < kRailW && y >= kRailY) g_clock_edit = false;   // leaving through the rail abandons the edit
    else return handle_clock_editor(x, y);
  }
  if (hit(x, y, 720, 13, 126, 46)) {
    g_active = false;
    return {ActionKind::close, 0};
  }
  if (x < kRailW && y >= kRailY) {
    if (static_cast<int>(Section::count) > kRailVisible && y >= kRailArrowY) {
      const int before = g_rail_top;
      if (x < 142) g_rail_top = std::max(0, g_rail_top - 1);
      else g_rail_top = std::min(static_cast<int>(Section::count) - kRailVisible, g_rail_top + 1);
      if (g_rail_top != before) draw_rail();
      return {};
    }
    const int index = g_rail_top + (y - kRailY) / kRailRowH;
    if ((y - kRailY) / kRailRowH < kRailVisible && index >= 0 && index < static_cast<int>(Section::count)) {
      g_section = static_cast<Section>(index);
      g_forget_computer_armed = false;
      draw_rail();
      draw_content();
    }
    return {};
  }
  if (g_section == Section::system && g_forget_computer_armed) {
    g_forget_computer_armed = false;
    if (hit(x, y, kForgetX, kForgetY, kForgetW, kForgetH)) return {ActionKind::forget_paired_computer, 0};
    draw_content();   // any other tap cancels and is not passed on
    return {};
  }
  if (g_section == Section::system && hit(x, y, kForgetX, kForgetY, kForgetW, kForgetH)) {
    if (g_state.host_paired) {
      g_forget_computer_armed = true;
      draw_content();
    }
    return {};
  }
  if (g_section == Section::system && hit(x, y, 1000, 100, 218, 46)) {
    start_clock_edit();
    return {};
  }
  if(g_section==Section::system&&hit(x,y,720,100,240,46))return {ActionKind::run_setup,0};
#if ORCSDR_ORCDIAL
  if(g_section==Section::companion) {
    if(hit(x,y,330,540,280,48)) {
      if(accessory_forget_confirmation){accessory_forget_confirmation=false;draw_content();return {};}
      if(g_state.orcdial_verifying)return {ActionKind::orcdial_confirm,int32_t(g_state.orcdial_code)};
      if(!strcmp(g_state.orcdial_failure,"Storage failed"))return {ActionKind::orcdial_forget,0};
      return {g_state.orcdial_pairing?ActionKind::orcdial_cancel:g_state.orcdial_connected?ActionKind::orcdial_disconnect:g_state.orcdial_paired?ActionKind::orcdial_connect:ActionKind::orcdial_pair,0};
    }
    if(hit(x,y,640,540,330,48)) {
      if(accessory_forget_confirmation){accessory_forget_confirmation=false;return {ActionKind::orcdial_forget,1};}
      if(g_state.orcdial_verifying)return {ActionKind::orcdial_cancel,0};
      if(g_state.orcdial_paired || !strcmp(g_state.orcdial_failure,"Storage failed")){accessory_forget_confirmation=true;draw_content();}return {};
    }
    if(g_state.orcdial_paired&&hit(x,y,640,606,330,48))return {ActionKind::orcdial_boot,g_state.orcdial_boot_connect?0:1};
  }
#endif
  if (g_section == Section::connectivity) {
    if (g_state.wifi_hosted_update_required) return {};
    if (hit(x, y, 938, 198, 280, 48))
      return {ActionKind::wifi_power_changed, g_state.wifi_power_enabled ? 0 : 1};
    if (hit(x, y, 930, 262, 288, 48))
      return {ActionKind::wifi_start_at_boot_changed, g_state.wifi_start_at_boot ? 0 : 1};
    if (hit(x, y, 930, 326, 288, 48))
      return {ActionKind::wifi_antenna_changed, g_state.wifi_external_antenna ? 0 : 1};
    if (!g_state.wifi_power_enabled) return {};
    if (hit(x, y, 330, 198, 280, 48) && !g_state.wifi_scanning)
      return {ActionKind::scan_wifi, 0};
    if (hit(x, y, 634, 198, 280, 48)) {
      begin_wifi_edit(WifiEdit::ssid);
      draw_wifi_keyboard();
      return {};
    }
    for (uint8_t i = 0; i < g_state.saved_network_count && i < 4; ++i) {
      const int row_y = 410 + i * 44;
      if (hit(x, y, 674, row_y, 144, 36))
        return {ActionKind::connect_saved_wifi, i};
      if (i && hit(x, y, 830, row_y, 88, 36))
        return {ActionKind::move_wifi_up, i};
      if (i + 1 < g_state.saved_network_count && hit(x, y, 930, row_y, 106, 36))
        return {ActionKind::move_wifi_down, i};
      if (hit(x, y, 1048, row_y, 170, 36))
        return {ActionKind::forget_wifi, i};
    }
    for (uint8_t i = 0; i < std::min<uint8_t>(g_state.network_count, 6); ++i) {
      const int row_x = 330 + (i % 2) * 428;
      const int row_y = 624 + (i / 2) * 30;
      if (!hit(x, y, row_x, row_y, 418, 28)) continue;
      if (g_state.networks[i].saved) {
        for (uint8_t saved = 0; saved < g_state.saved_network_count; ++saved)
          if (strcmp(g_state.networks[i].ssid, g_state.profiles[saved].ssid) == 0)
            return {ActionKind::connect_saved_wifi, saved};
        return {};
      }
      if (!g_state.networks[i].secure)
        return queue_wifi_request(g_state.networks[i].ssid, "");
      begin_wifi_edit(WifiEdit::password, g_state.networks[i].ssid);
      draw_wifi_keyboard();
      return {};
    }
  } else if (g_section == Section::location_adsb) {
    if(hit(x,y,330,336,888,58))return {ActionKind::open_location_picker,0};
    if (hit(x, y, 820, 192, 398, 50)) { start_edit(EditField::latitude); draw_keypad(); }
    else if (hit(x, y, 820, 254, 398, 50)) { start_edit(EditField::longitude); draw_keypad(); }
    if (hit(x, y, 330, 496, 286, 50) && !g_state.ip_location_busy) {
      g_location_edit = true;
      text_editor::begin("ZIP CODE OR ADDRESS", g_location_query,
                         sizeof(g_location_query) - 1, false, "LOOK UP");
      text_editor::draw();
      return {};
    }
    if (hit(x, y, 631, 496, 286, 50) && !g_state.ip_location_busy)
      return {ActionKind::location_ip_lookup, 0};
    if (hit(x, y, 932, 496, 286, 50)) {
      g_area_page = 0;
      g_area_edit = 1;
      draw_area_editor();
      return {};
    }
    if (location_has_unapplied_lookup() && hit(x, y, 330, 560, 888, 46)) {
      g_state.latitude_e7 = g_state.ip_latitude_e7; g_state.longitude_e7 = g_state.ip_longitude_e7;
      strlcpy(g_state.location_label, g_state.ip_location_label, sizeof(g_state.location_label));
      g_state.location_configured = true; g_latitude_set = g_longitude_set = true;
      draw_content();
      return {ActionKind::location_ip_confirm, 0};
    }
  } else if (g_section == Section::data_maps) {
    if(hit(x,y,1000,665,218,36))return {ActionKind::open_local_maps,0};
    if (hit(x, y, 940, 126, 278, 48) && !g_state.catalog_busy)
      return {ActionKind::catalog_check, 0};
    const size_t pages = orcsdr::map_catalog_paging::page_count(g_state.catalog_packs);
    if (hit(x, y, 650, 137, 120, 42) && g_catalog_cursor.page > 0) {
      (void)g_catalog_cursor.turn(g_state.catalog_packs, -1);
      draw_content();
      return {};
    }
    if (hit(x, y, 787, 137, 120, 42) && g_catalog_cursor.page + 1 < pages) {
      (void)g_catalog_cursor.turn(g_state.catalog_packs, 1);
      draw_content();
      return {};
    }
    for (size_t row = 0; row < orcsdr::map_catalog_paging::kRowsPerPage; ++row) {
      const int pack_index = orcsdr::map_catalog_paging::index_for_row(
          g_state.catalog_packs, g_catalog_cursor.page, row);
      if (pack_index < 0) continue;
      const int row_y = 185 + static_cast<int>(row) * 96;
      if (hit(x, y, 930, row_y + 14, 132, 42)) {
        const int selected = g_catalog_cursor.install(g_state.catalog_packs, row,
                                                     g_state.catalog_ready, g_state.catalog_busy);
        if (selected >= 0) return {ActionKind::catalog_install, selected};
      }
      if (hit(x, y, 1072, row_y + 14, 126, 42) &&
          g_state.catalog_packs[pack_index].installed && !g_state.catalog_busy) {
        const int selected = g_catalog_cursor.remove(g_state.catalog_packs, row, g_state.catalog_busy);
        if (selected >= 0) return {ActionKind::catalog_remove, selected};
        draw_content();
        return {};
      }
    }
  } else if (g_section == Section::display_audio) {
    if (hit(x, y, 930, 144, 134, 52) || hit(x, y, 1084, 144, 134, 52)) {
      const int delta = x < 1074 ? -16 : 16;
      g_state.brightness = static_cast<uint8_t>(std::clamp<int>(g_state.brightness + delta, 16, 255));
      draw_content();
      return {ActionKind::brightness_changed, g_state.brightness};
    }
    if (hit(x, y, 930, 244, 288, 52)) {
      g_state.screen_timeout_sec = next_value(g_state.screen_timeout_sec, kTimeouts);
      draw_content();
      return {ActionKind::timeout_changed, g_state.screen_timeout_sec};
    }
    if (hit(x, y, 930, 344, 134, 52) || hit(x, y, 1084, 344, 134, 52)) {
      const int delta = x < 1074 ? -16 : 16;
      g_state.volume = static_cast<uint8_t>(std::clamp<int>(g_state.volume + delta, 0, 255));
      draw_content();
      return {ActionKind::volume_changed, g_state.volume};
    }
    if (hit(x, y, 930, 444, 288, 52)) {
      g_state.sound_default = !g_state.sound_default;
      draw_content();
      return {ActionKind::sound_changed, g_state.sound_default};
    }
    if (hit(x, y, 930, 544, 288, 52)) {
      g_state.rotation = g_state.rotation == 3 ? 1 : 3;
      return {ActionKind::rotation_changed, g_state.rotation};
    }
  } else if (g_section == Section::radio_defaults) {
    if (g_state.rtl_usb_safe_mode) {
      if (hit(x, y, 330, 515, 280, 50))
        return {ActionKind::rtl_usb_safe_mode_reset, 0};
      return {};
    }
    if (hit(x, y, 330, 500, 260, 50)) {
      g_state.auto_start_reception = !g_state.auto_start_reception;
      draw_content();
      return {ActionKind::auto_start_changed, g_state.auto_start_reception};
    }
    if (hit(x, y, 620, 500, 240, 50)) {
      g_state.graphics_default = !g_state.graphics_default;
      draw_content();
      return {ActionKind::graphics_changed, g_state.graphics_default};
    }
    if (hit(x, y, 330, 625, 420, 50)) {
      g_section = Section::rtl_tcp;
      ensure_rail_visible();
      draw_rail();
      draw_content();
      return {};
    }
  } else if (g_section == Section::rtl_tcp) {
    if (hit(x, y, 930, rt_y(0) - 23, 288, 46)) {
      g_state.receiver_source = static_cast<uint8_t>((g_state.receiver_source + 1) % 3);
      draw_content();
      return {ActionKind::receiver_source_changed, g_state.receiver_source};
    }
    if (hit(x, y, 930, rt_y(1) - 23, 288, 46)) {
      g_location_edit = true;   // the shared full-width text editor, aimed at the server
      g_remote_target = true;
      text_editor::begin("REMOTE RTL_TCP SERVER", g_state.remote_server,
                         sizeof(g_state.remote_server) - 1, false, "SAVE");
      text_editor::draw();
      return {};
    }
    if (hit(x, y, 930, rt_y(2) - 23, 288, 46)) {
      g_state.rt_rate_cap = static_cast<uint8_t>((g_state.rt_rate_cap + 1) % 3);
      draw_content();
      return {ActionKind::rtl_rate_cap_changed, g_state.rt_rate_cap};
    }
    static const int kPpmStep[] = {-10, -1, 1, 10};
    for (int b = 0; b < 4; ++b) {
      if (!hit(x, y, 930 + b * 73, rt_y(3) - 23, 69, 46)) continue;
      const int next = std::clamp<int>((g_state.rt_ppm_set ? g_state.rt_ppm : 0) + kPpmStep[b], -1000, 1000);
      g_state.rt_ppm = static_cast<int16_t>(next);
      g_state.rt_ppm_set = true;
      draw_content();
      return {ActionKind::rtl_ppm_changed, next};
    }
    if (hit(x, y, 930, rt_y(4) - 23, 288, 46)) {
      g_state.rt_direct = static_cast<uint8_t>(g_state.rt_direct_set ? (g_state.rt_direct + 1) % 3 : 1);
      g_state.rt_direct_set = true;
      draw_content();
      return {ActionKind::rtl_direct_changed, g_state.rt_direct};
    }
    if (hit(x, y, 930, rt_y(5) - 23, 288, 46)) {
      g_state.rt_offset_on = g_state.rt_offset_set ? !g_state.rt_offset_on : true;
      g_state.rt_offset_set = true;
      draw_content();
      return {ActionKind::rtl_offset_changed, g_state.rt_offset_on ? 1 : 0};
    }
    if (hit(x, y, 930, rt_y(7) - 23, 288, 46)) {
      g_state.rt_wifi_keep = !g_state.rt_wifi_keep;
      draw_content();
      return {ActionKind::rtl_wifi_keepalive_changed, g_state.rt_wifi_keep ? 1 : 0};
    }
  } else if (g_section == Section::companion) {
    if (hit(x, y, 960, 150, 170, 48))
      return {ActionKind::web_console_changed, g_state.web_console_enabled ? 0 : 1};
  }
  if (g_section == Section::firmware_updates) {
    if ((strcmp(g_state.wifi_c6_update_state, "ready") == 0 ||
         strcmp(g_state.wifi_c6_update_state, "optional") == 0) &&
        hit(x, y, 330, 445, 360, 58)) return {ActionKind::c6_update_confirm, 0};
    if (strcmp(g_state.wifi_c6_update_state, "current") == 0 &&
        g_state.wifi_c6_image_embedded && hit(x, y, 330, 445, 390, 58))
      return {ActionKind::orcdial_c6_update, 0};
    return {};
  }
  return {};
}

bool active() { return g_active; }
const State& state() { return g_state; }
Section section() { return g_section; }

void show_documentation_section(Section section, const State& state_value,
                                bool show_wifi_keyboard) {
  if (section >= Section::count) return;
  g_state = state_value;
  g_section = section;
  g_edit = EditField::none;
  g_wifi_edit = WifiEdit::none;
  g_location_edit = false;
  g_remote_target = false;
  g_clock_edit = false;
  g_active = true;
  if (show_wifi_keyboard) {
    begin_wifi_edit(WifiEdit::password, "Demo Network");
    strlcpy(g_wifi_edit_password, "example-password",
            sizeof(g_wifi_edit_password));
  }
  draw();
  if (show_wifi_keyboard) draw_wifi_keyboard();
}

bool take_wifi_credentials(char* ssid, size_t ssid_size,
                           char* password, size_t password_size) {
  if (!g_wifi_request_pending || !ssid || !password || ssid_size == 0 ||
      password_size == 0) return false;
  strlcpy(ssid, g_wifi_request_ssid, ssid_size);
  strlcpy(password, g_wifi_request_password, password_size);
  memset(g_wifi_request_password, 0, sizeof(g_wifi_request_password));
  g_wifi_request_ssid[0] = '\0';
  g_wifi_request_pending = false;
  return true;
}

bool take_remote_server(char* server, size_t server_size) {
  if (!g_remote_request_pending || !server || server_size == 0) return false;
  strlcpy(server, g_remote_pending, server_size);
  g_remote_request_pending = false;
  return server[0] != '\0';
}

bool take_location_query(char* query, size_t query_size) {
  if (!g_location_request_pending || !query || query_size == 0) return false;
  strlcpy(query, g_location_query, query_size);
  g_location_request_pending = false;
  return query[0] != '\0';
}

bool self_check() {
  if (!valid_coordinate(EditField::latitude, 90.0) ||
      valid_coordinate(EditField::latitude, 90.00001) ||
      !valid_coordinate(EditField::longitude, -180.0) ||
      valid_coordinate(EditField::longitude, -180.00001)) return false;
  if (next_value<uint16_t>(0, kTimeouts) != 30) return false;
  if (strlen(wifi_key_row(0)) != 10 || strlen(wifi_key_row(2)) != 9) return false;
  const bool saved_symbols = g_wifi_symbols;
  g_wifi_symbols = true;
  const bool symbols_ok = strchr(wifi_key_row(1), '\\') &&
                          strchr(wifi_key_row(2), '~');
  g_wifi_symbols = saved_symbols;
  char ssid[33]{}, password[64]{};
  strlcpy(g_wifi_request_ssid, "SELF-CHECK", sizeof(g_wifi_request_ssid));
  strlcpy(g_wifi_request_password, "not-a-real-password",
          sizeof(g_wifi_request_password));
  g_wifi_request_pending = true;
  const bool handoff_ok = take_wifi_credentials(
      ssid, sizeof(ssid), password, sizeof(password));
  const bool credentials_ok = handoff_ok && strcmp(ssid, "SELF-CHECK") == 0 &&
                              strcmp(password, "not-a-real-password") == 0 &&
                              g_wifi_request_password[0] == '\0';
  memset(password, 0, sizeof(password));
  const bool saved_location_edit = g_location_edit;
  const bool saved_location_pending = g_location_request_pending;
  char saved_location_query[sizeof(g_location_query)]{};
  strlcpy(saved_location_query, g_location_query, sizeof(saved_location_query));
  g_location_edit = true;
  g_location_request_pending = false;
  g_location_query[0] = '\0';
  const bool empty_location_ok = !accept_location_query() && !g_location_edit &&
                                 !g_location_request_pending;
  strlcpy(g_location_query, "97401", sizeof(g_location_query));
  const bool location_queued = accept_location_query();
  char query[64]{};
  const bool location_ok = location_queued && take_location_query(query, sizeof(query)) &&
                           strcmp(query, "97401") == 0;
  g_location_edit = saved_location_edit;
  g_location_request_pending = saved_location_pending;
  strlcpy(g_location_query, saved_location_query, sizeof(g_location_query));
  // Catalog now exposes all 16 slots. Keep the self-check's full-state
  // backup in PSRAM, not on the main task's constrained stack.
  ORCSDR_EXT_RAM_OBJECT(State, saved_state);
  saved_state = g_state;
  const Section saved_section = g_section;
  const bool saved_active = g_active;
  g_active = true;
  g_section = Section::firmware_updates;
  strlcpy(g_state.wifi_c6_update_state, "ready", sizeof(g_state.wifi_c6_update_state));
  const bool c6_ready_routes = handle_touch(331, 446).kind == ActionKind::c6_update_confirm;
  strlcpy(g_state.wifi_c6_update_state, "optional", sizeof(g_state.wifi_c6_update_state));
  const bool c6_optional_routes = handle_touch(331, 446).kind == ActionKind::c6_update_confirm;
  strlcpy(g_state.wifi_c6_update_state, "current", sizeof(g_state.wifi_c6_update_state));
  g_state.wifi_c6_image_embedded = true;
  const bool c6_current_routes = handle_touch(331, 446).kind == ActionKind::orcdial_c6_update;
  g_section = Section::companion;
#if ORCSDR_ORCDIAL
  const bool accessory_routes = handle_touch(450, 560).kind == ActionKind::orcdial_pair;
#else
  const bool accessory_routes = handle_touch(950, 425).kind == ActionKind::none;
#endif
  g_section = Section::connectivity;
  g_state.wifi_hosted_update_required = false;
  const bool wifi_boot_routes = handle_touch(950, 286).kind == ActionKind::wifi_start_at_boot_changed;
  const bool wifi_antenna_routes = handle_touch(950, 350).kind == ActionKind::wifi_antenna_changed;
  const bool wifi_gap_clear = handle_touch(950, 318).kind == ActionKind::none;
  g_section = Section::radio_defaults;
  g_state.rtl_usb_safe_mode = true;
  const bool usb_recovery_routes =
      handle_touch(331, 516).kind == ActionKind::rtl_usb_safe_mode_reset;
  g_state = saved_state;
  g_section = saved_section;
  g_active = saved_active;
  if (!symbols_ok || !credentials_ok || !empty_location_ok || !location_ok ||
      !c6_ready_routes || !c6_optional_routes || !c6_current_routes || !usb_recovery_routes ||
      !accessory_routes || !wifi_boot_routes || !wifi_antenna_routes || !wifi_gap_clear) return false;
  return true;
}

}  // namespace orcsdr::settings

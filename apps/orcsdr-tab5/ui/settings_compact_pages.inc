// The pages of the 480x480 Settings screen. Included by settings_app_compact.cpp. Each build_* function lists what the
// page shows as items (rectangle, text, command); drawing, change detection and touch all read that one list, so a
// button can never be drawn in one place and answer in another.

namespace {

int page_count(Section section) {
  switch (section) {
    case Section::connectivity: return g_state.wifi_hosted_update_required ? 1 : 3;
    case Section::data_maps: return 1 + static_cast<int>(map_catalog_paging::page_count(g_state.catalog_packs));
    case Section::companion: return ORCSDR_ORCDIAL ? 2 : 1;
    case Section::location_adsb:
    case Section::rtl_tcp:
    case Section::system: return 2;
    default: return 1;
  }
}

bool location_has_unapplied_lookup() {
  return g_state.ip_location_ready &&
         (!g_state.location_configured || g_state.latitude_e7 != g_state.ip_latitude_e7 ||
          g_state.longitude_e7 != g_state.ip_longitude_e7);
}

// A setting with one button on the right.
void setting(const Rect& row, int controls, const char* label, const char* value, uint16_t color, const char* title,
             Cmd cmd, uint16_t button_color = kCyan, bool enabled = true) {
  add(Kind::pair, setting_text(row, controls), label, value, color);
  button(control(row, controls, 0, 1), title, cmd, 0, button_color, enabled);
}
void minus_plus(const Rect& row, const char* label, const char* value, Cmd cmd) {
  add(Kind::pair, setting_text(row, kDisplayControls), label, value, TFT_WHITE);
  button(control(row, kDisplayControls, 0, 2), "-", cmd, -1);
  button(control(row, kDisplayControls, 1, 2), "+", cmd, 1);
}

// ---- CONNECTIVITY ----
void build_connectivity() {
  char value[120];
  const State& s = g_state;
  if (s.wifi_hosted_update_required) {
    add(Kind::note, notice(0), "", "WIRELESS COPROCESSOR NEEDS ATTENTION", kOrange);
    add(Kind::note, notice(1), "", "OrcSDR radio reception remains available while Wi-Fi is unavailable.", TFT_WHITE);
    add(Kind::note, notice(2), "", "Wi-Fi could not start with this C6 firmware. Tested: 2.12.6 and 3.0.6.", kMuted);
    snprintf(value, sizeof(value), "P4: %s     C6: %s", s.wifi_hosted_host_version, s.wifi_hosted_c6_version);
    add(Kind::note, notice(3), "", value, TFT_WHITE);
    add(Kind::note, notice(4), "", "Open Firmware & Updates to update the reachable C6.", kCyan);
    add(Kind::note, notice(5), "", "An unreachable C6 requires the recovery procedure.", kMuted);
    return;
  }
  const bool on = s.wifi_power_enabled;
  if (g_page == 0) {
    const char* status = !on ? "POWERED OFF" : s.wifi_connected ? "CONNECTED" : s.wifi_connecting ? "CONNECTING" : "OFFLINE";
    const uint16_t color = !on ? kOrange : s.wifi_connected ? kGreen : s.wifi_connecting ? kYellow : kOrange;
    if (s.wifi_connected)
      snprintf(value, sizeof(value), "%s  %s  %d dBm", s.wifi_ssid[0] ? s.wifi_ssid : "--", s.wifi_ip, s.wifi_rssi);
    else
      snprintf(value, sizeof(value), "%s  %s", status, s.wifi_ssid[0] ? s.wifi_ssid : "--");
    add(Kind::pair, kNetStatus, status, value, color);
    add(Kind::note, kNetMessage, "", s.wifi_message, kMuted);
    button(cell(kNetButtons, 0, 3), s.wifi_scanning ? "SCANNING..." : "SCAN", Cmd::wifi_scan, 0, kCyan, on && !s.wifi_scanning);
    button(cell(kNetButtons, 1, 3), "ADD HIDDEN", Cmd::wifi_hidden, 0, kCyan, on);
    button(cell(kNetButtons, 2, 3), on ? "POWER OFF" : "POWER ON", Cmd::wifi_power, 0, on ? TFT_RED : kGreen);
    setting(kNetBoot, kRtlControls, "CONNECT ON BOOT", s.wifi_start_at_boot ? "ON" : "OFF",
            s.wifi_start_at_boot ? kGreen : TFT_WHITE, s.wifi_start_at_boot ? "TURN OFF" : "TURN ON", Cmd::wifi_boot);
#if ORCSDR_BOARD_COREP4X
    // The add-on module has one fixed antenna: there is no switch to drive.
    setting(kNetAntenna, kRtlControls, "WI-FI ANTENNA", "FIXED (NO SWITCH)", kMuted, "NOT AVAILABLE", Cmd::none, kMuted, false);
#else
    setting(kNetAntenna, kRtlControls, "WI-FI ANTENNA", s.wifi_external_antenna ? "EXTERNAL (MMCX)" : "INTERNAL", TFT_WHITE,
            "CHANGE", Cmd::wifi_antenna);
#endif
    snprintf(value, sizeof(value), "Page 2: available networks (%u found). Page 3: saved networks (%u of 4).",
             s.network_count, s.saved_network_count);
    add(Kind::note, kNetHint, "", value, kMuted);
  } else if (g_page == 1) {
    add(Kind::heading, kFoundTitle, "AVAILABLE NETWORKS");
    button(kFoundScan, s.wifi_scanning ? "SCANNING..." : "SCAN", Cmd::wifi_scan, 0, kCyan, on && !s.wifi_scanning);
    const int shown = std::min<int>(s.network_count, 6);
    for (int i = 0; i < shown; ++i) {
      const WifiNetwork& n = s.networks[i];
      snprintf(value, sizeof(value), "%d %s%s", n.rssi, n.secure ? "LOCK" : "OPEN", n.saved ? " SAVED" : "");
      Item& item = button(found(i), n.ssid, Cmd::net_join, i, n.saved ? kGreen : kCyan, on);
      item.kind = Kind::choice;
      strlcpy(item.value, value, sizeof(item.value));
    }
    if (shown == 0)
      add(Kind::note, found(0), "", !on ? "Wi-Fi is powered off." : s.wifi_scanning ? "Scanning..." : "No networks found yet. Tap SCAN.",
          kMuted);
  } else {
    add(Kind::heading, kSavedTitle, "SAVED NETWORKS (PRIORITY ORDER)");
    const int shown = std::min<int>(s.saved_network_count, 4);
    for (int i = 0; i < shown; ++i) {
      snprintf(value, sizeof(value), "%d  %s%s", i + 1, s.profiles[i].ssid, s.profiles[i].connected ? "  CONNECTED" : "");
      add(Kind::text, saved(i), "", value, s.profiles[i].connected ? kGreen : TFT_WHITE);
      button(saved_button(i, 0), "CONNECT", Cmd::saved_connect, i, kCyan, on);
      button(saved_button(i, 1), "UP", Cmd::saved_up, i, kCyan, on && i > 0);
      button(saved_button(i, 2), "DOWN", Cmd::saved_down, i, kCyan, on && i + 1 < shown);
      button(saved_button(i, 3), "FORGET", Cmd::saved_forget, i, TFT_RED, on);
    }
    if (shown == 0) add(Kind::note, saved(0), "", "NO SAVED NETWORKS", kMuted);
  }
}

// ---- FIRMWARE & UPDATES ----
void build_firmware() {
  char value[120];
  const State& s = g_state;
  const auto state_is = [&](const char* name) { return strcmp(s.wifi_c6_update_state, name) == 0; };
  snprintf(value, sizeof(value), "P4 HOST: %s", s.wifi_hosted_host_version);
  add(Kind::pair, pair(0), "HOSTED HOST", value, TFT_WHITE);
  snprintf(value, sizeof(value), "C6: %s   TESTED: 2.12.6, 3.0.6", s.wifi_hosted_c6_version);
  add(Kind::pair, pair(1), "WIRELESS COPROCESSOR", value, state_is("current") || state_is("optional") ? kGreen : kOrange);
  add(Kind::pair, pair(2), "UPDATE IMAGE", s.wifi_c6_image_embedded ? "EMBEDDED IN THIS ORCSDR BUILD" : "NOT INCLUDED",
      s.wifi_c6_image_embedded ? kGreen : kOrange);
  snprintf(value, sizeof(value), "%s  %u%%  %s", s.wifi_c6_update_state, static_cast<unsigned>(s.wifi_c6_update_percent),
           s.wifi_c6_update_stage);
  add(Kind::pair, pair(3), "STATUS", value, state_is("failed") ? kOrange : TFT_WHITE);
  constexpr const char* kSends = "This sends the embedded image over the internal SDIO link and restarts OrcSDR.";
  if (state_is("updating")) {
    add(Kind::progress, kFwNoteA, "", "", kCyan).arg = s.wifi_c6_update_percent;
    add(Kind::note, kFwNoteB, "", "Keep OrcSDR powered on. SDR and audio remain active.", kMuted);
  } else if (state_is("ready")) {
    add(Kind::note, kFwNoteB, "", "The C6 is reachable but does not match this OrcSDR build.", TFT_WHITE);
    button(kFwButton, "UPDATE C6 TO 3.0.6", Cmd::c6_update, 0, kGreen);
    add(Kind::note, kFwNoteC, "", kSends, kMuted);
  } else if (state_is("optional")) {
    add(Kind::note, kFwNoteA, "", "No update is needed. Updating to 3.0.6 is optional.", kGreen);
    add(Kind::note, kFwNoteB, "", "M5 Launcher's Wi-Fi and OTA need a 2.x C6. Update only if you do not use Launcher.", kOrange);
    button(kFwButton, "UPDATE C6 TO 3.0.6 (OPTIONAL)", Cmd::c6_update, 0, kGreen);
    add(Kind::note, kFwNoteC, "", kSends, kMuted);
  } else if (state_is("current")) {
    add(Kind::note, kFwNoteB, "", "C6 firmware is supported. OrcDial wireless support can be installed here.", kGreen);
    if (s.wifi_c6_image_embedded) button(kFwButton, "INSTALL ORCDIAL SUPPORT", Cmd::c6_dial, 0, kGreen);
  } else if (state_is("unreachable")) {
    add(Kind::note, kFwNoteB, "", "The C6 cannot establish Hosted transport.", kOrange);
    add(Kind::note, kFwNoteC, "", "Use the documented recovery procedure; do not retry automatically.", kMuted);
  } else {
    add(Kind::note, kFwNoteB, "", "Update is unavailable in this build or after a failed attempt.", kOrange);
    add(Kind::note, kFwNoteC, "", "Restart OrcSDR before retrying. Use recovery only if the C6 is unreachable.", kMuted);
  }
}

// ---- RECEIVER LOCATION ----
void coordinate_item(const Rect& r, const char* label, int32_t e7, bool set, Cmd cmd) {
  Item& item = button(r, label, cmd);
  item.kind = Kind::field;
  if (set) snprintf(item.value, sizeof(item.value), "%.7f", e7 / 10000000.0);
  else strlcpy(item.value, "NOT SET", sizeof(item.value));
}

void build_location() {
  char value[120];
  const State& s = g_state;
  if (g_page == 0) {
    // An unnamed saved coordinate is still a configured location; never substitute the map pack's name.
    add(Kind::pair, kLocName, "LOCATION",
        !s.location_configured ? "NOT SET" : s.location_label[0] ? s.location_label : "SAVED LOCATION", TFT_WHITE);
    coordinate_item(kLatitude, "RECEIVER LATITUDE", s.latitude_e7, s.location_configured || g_latitude_set, Cmd::loc_latitude);
    coordinate_item(kLongitude, "RECEIVER LONGITUDE", s.longitude_e7, s.location_configured || g_longitude_set, Cmd::loc_longitude);
    button(kLocMap, "CHOOSE LOCATION ON MAP", Cmd::loc_map, 0, kGreen);
    add(Kind::line, kLocArea, "DATABASE AREA", s.area_label[0] ? s.area_label : "NOT SET", s.area_label[0] ? TFT_WHITE : kOrange);
    button(loc_method(0), s.ip_location_busy ? "LOOKING UP..." : "ZIP / ADDRESS", Cmd::loc_query, 0, kCyan, !s.ip_location_busy);
    button(loc_method(1), "IP LOCATION", Cmd::loc_ip, 0, kCyan, !s.ip_location_busy);
    button(loc_method(2), "PICK US AREA", Cmd::loc_area);
    const bool apply = location_has_unapplied_lookup();
    if (apply) {
      if (s.ip_location_label[0]) snprintf(value, sizeof(value), "APPLY: %.34s", s.ip_location_label);
      else strlcpy(value, "APPLY LOOKUP RESULT", sizeof(value));
      button(kLocApply, value, Cmd::loc_apply, 0, kGreen);
    } else {
      add(Kind::note, kLocApply, "",
          !s.location_configured && g_latitude_set != g_longitude_set
              ? (g_latitude_set ? "Latitude entered. Now set the longitude." : "Longitude entered. Now set the latitude.")
              : "ZIP / ADDRESS also takes typed coordinates, such as 44.05, -123.09.",
          kMuted);
    }
    if (s.ip_location_busy && s.ip_location_message[0]) add(Kind::note, kLocMessage, "", s.ip_location_message, kCyan);
    else if (s.db_status[0]) add(Kind::note, kLocMessage, "", s.db_status, kGreen);
    else add(Kind::note, kLocMessage, "", s.ip_location_message, kMuted);
    return;
  }
  add(Kind::heading, kPackLabel, "MAP PACK");
  add(Kind::note, kPackName, "", s.map_pack[0] ? s.map_pack : "NOT INSTALLED", TFT_WHITE);
  add(Kind::note, kLocDb, "", s.db_status, kGreen);
  add(Kind::note, kCreditMaps, "", "Address search data (c) OpenStreetMap contributors", kMuted);
  add(Kind::note, kCreditRf, "", "RF DB: FCC ULS/LMS (Public Domain, 17 USC 105) | US Census 2020", kMuted);
}

// ---- DATA & MAPS ----
void build_data_maps() {
  char value[120];
  const State& s = g_state;
  if (g_page == 0) {
    snprintf(value, sizeof(value), "%s%s", s.catalog_ready ? "SIGNED CATALOG " : "NO CATALOG ",
             s.catalog_date[0] ? s.catalog_date : "CHECK MANUALLY");
    add(Kind::pair, kCatalog, "CATALOG", value, s.catalog_ready ? kGreen : kMuted);
    const unsigned count = static_cast<unsigned>(map_catalog_paging::entry_count(s.catalog_packs));
    if (count) snprintf(value, sizeof(value), "%u, from page 2", count);
    else strlcpy(value, "NONE. CHECK CATALOG.", sizeof(value));
    add(Kind::line, kPackCount, "PACK ENTRIES", value, count ? TFT_WHITE : kMuted);
    snprintf(value, sizeof(value), "WORKING %u%%", static_cast<unsigned>(s.catalog_progress_percent));
    button(kCatalogCheck, s.catalog_busy ? value : "CHECK FOR UPDATES", Cmd::catalog_check, 0, kCyan, !s.catalog_busy);
    add(Kind::note, kCatalogMessage, "", s.catalog_message, kMuted);
    button(kLocalMaps, "LOCAL MAPS", Cmd::local_maps);
    add(Kind::note, kCatalogNote, "", "Manual only. Reception pauses and resumes after downloads.", kMuted);
    return;
  }
  const size_t page = static_cast<size_t>(g_page - 1);
  if (map_catalog_paging::entry_count(s.catalog_packs) == 0)
    add(Kind::note, pack(0), "", "NO PACK ENTRIES. CHECK CATALOG.", kMuted);
  for (int i = 0; i < static_cast<int>(map_catalog_paging::kRowsPerPage); ++i) {
    const int index = map_catalog_paging::index_for_row(s.catalog_packs, page, static_cast<size_t>(i));
    if (index < 0) continue;
    const CatalogPackView& p = s.catalog_packs[index];
    snprintf(value, sizeof(value), "v%s  source %s\n%.1f + %.1f MB\n%s", p.version[0] ? p.version : "--",
             p.source_date[0] ? p.source_date : "--", p.runtime_bytes / 1048576.0, p.archive_bytes / 1048576.0,
             p.status[0] ? p.status : "CHECK CATALOG");
    add(Kind::pack, pack(i), p.title[0] ? p.title : "DATA PACK", value, p.installed ? kGreen : kMuted);
    button(pack_button(i, 0), p.installed ? (p.update_available ? "UPDATE" : "REINSTALL") : "INSTALL", Cmd::catalog_install, i,
           kCyan, s.catalog_ready && !s.catalog_busy);
    const bool armed = g_catalog_cursor.armed == index;
    button(pack_button(i, 1), armed ? "CONFIRM" : "REMOVE", Cmd::catalog_remove, i, TFT_RED, p.installed && !s.catalog_busy)
        .selected = armed;
  }
}

// ---- DISPLAY & AUDIO ----
void build_display_audio() {
  char value[40];
  const State& s = g_state;
  snprintf(value, sizeof(value), "%u / 255", s.brightness);
  minus_plus(display(0), "BRIGHTNESS", value, Cmd::brightness);
  if (s.screen_timeout_sec) snprintf(value, sizeof(value), "%u SEC", s.screen_timeout_sec);
  else strlcpy(value, "NEVER", sizeof(value));
  setting(display(1), kDisplayControls, "SCREEN TIMEOUT", value, TFT_WHITE, "CHANGE", Cmd::timeout);
  snprintf(value, sizeof(value), "%u / 255", s.volume);
  minus_plus(display(2), "MASTER VOLUME", value, Cmd::volume);
  setting(display(3), kDisplayControls, "DEFAULT SOUND", s.sound_default ? "ON" : "OFF", s.sound_default ? kGreen : kMuted,
          s.sound_default ? "TURN OFF" : "TURN ON", Cmd::sound, s.sound_default ? kCyan : kGreen);
  setting(display(4), kDisplayControls, "SCREEN ORIENTATION", (const char*[]){"0 DEG", "90 DEG", "180 DEG", "270 DEG", "AUTO"}[s.rotation % 5], TFT_WHITE, "ROTATE",
          Cmd::rotate);
}

// ---- RADIO DEFAULTS ----
void build_radio_defaults() {
  char value[40];
  const State& s = g_state;
  add(Kind::line, radio(0), "STARTUP DESTINATION", "LAST RADIO", TFT_WHITE);
  add(Kind::line, radio(1), "AUTO-START RECEPTION", s.auto_start_reception ? "ON" : "OFF", TFT_WHITE);
  add(Kind::line, radio(2), "LAST / DEFAULT BAND", s.default_band, TFT_WHITE);
  snprintf(value, sizeof(value), "%.3f MHz", s.fm_frequency_hz / 1000000.0);
  add(Kind::line, radio(3), "FM FREQUENCY", value, TFT_WHITE);
  add(Kind::line, radio(4), "GRAPHICS DEFAULT", s.graphics_default ? "ON" : "OFF", TFT_WHITE);
  if (s.rtl_usb_safe_mode) {
    add(Kind::pair, kUsbState, "USB RECEIVER", "SAFE MODE AFTER REPEATED CRASHES", kOrange);
    add(Kind::note, kUsbNote, "", "Unplug the RTL-SDR before retrying.", TFT_WHITE);
    button(kUsbRetry, "UNPLUGGED - RETRY", Cmd::usb_retry, 0, TFT_RED);
    return;
  }
  add(Kind::line, radio(5), "GAIN / BIAS-TEE", "HOME, AM, FM / RF LAB", kMuted);
  button(cell(kRadioToggles, 0, 2), "TOGGLE AUTO-START", Cmd::auto_start);
  button(cell(kRadioToggles, 1, 2), "TOGGLE GRAPHICS", Cmd::graphics);
  add(Kind::note, kRadioNote, "", "RECEIVER SOURCE, REMOTE SERVER AND RATE ARE ON THE RTL_TCP PAGE", kMuted);
  button(kOpenRtl, "OPEN RTL_TCP SETTINGS", Cmd::open_rtl_tcp);
  add(Kind::note, kRemoteStatus, "", s.remote_status, kGreen);
}

// ---- RTL_TCP ----
void build_rtl_tcp() {
  static constexpr const char* kSources[] = {"AUTOMATIC", "LOCAL USB", "REMOTE RTL_TCP"};
  static constexpr const char* kCaps[] = {"AUTO (UP TO 1.44 MS/s)", "MAX 0.96 MS/s", "0.24 MS/s ONLY"};
  static constexpr const char* kDirect[] = {"OFF", "I BRANCH", "Q BRANCH"};
  static constexpr const char* kPpmLabels[] = {"-10", "-1", "+1", "+10"};
  static constexpr int kPpmSteps[] = {-10, -1, 1, 10};
  char value[120];
  const State& s = g_state;
  const char* server = s.remote_server[0] ? s.remote_server : "NOT SET";
  const uint16_t server_color = s.remote_server[0] ? TFT_WHITE : kMuted;
  if (g_page == 0) {
    setting(rtl(0), kRtlControls, "RECEIVER SOURCE", kSources[s.receiver_source < 3 ? s.receiver_source : 0], TFT_WHITE, "CHANGE",
            Cmd::rt_source);
    setting(rtl(1), kRtlControls, "SERVER", server, server_color, "EDIT", Cmd::rt_server);
    setting(rtl(2), kRtlControls, "SAMPLE RATE", kCaps[s.rt_rate_cap < 3 ? s.rt_rate_cap : 0], TFT_WHITE, "CHANGE", Cmd::rt_rate);
    if (s.rt_ppm_set) snprintf(value, sizeof(value), "%+d PPM", static_cast<int>(s.rt_ppm));
    else strlcpy(value, "SERVER DEFAULT", sizeof(value));
    add(Kind::pair, setting_text(rtl(3), kPpmControls), "FREQUENCY CORRECTION", value, s.rt_ppm_set ? TFT_WHITE : kMuted);
    for (int i = 0; i < 4; ++i) button(control(rtl(3), kPpmControls, i, 4), kPpmLabels[i], Cmd::rt_ppm, kPpmSteps[i]);
    setting(rtl(4), kRtlControls, "DIRECT SAMPLING", s.rt_direct_set ? kDirect[s.rt_direct < 3 ? s.rt_direct : 0] : "SERVER DEFAULT",
            s.rt_direct_set ? TFT_WHITE : kMuted, "CHANGE", Cmd::rt_direct);
    setting(rtl(5), kRtlControls, "OFFSET TUNING", s.rt_offset_set ? (s.rt_offset_on ? "ON" : "OFF") : "SERVER DEFAULT",
            s.rt_offset_set ? TFT_WHITE : kMuted, "TOGGLE", Cmd::rt_offset);
    setting(rtl(6), kRtlControls, "KEEP WI-FI ALIVE", s.rt_wifi_keep ? "ON: EVERY 5 MIN" : "OFF", s.rt_wifi_keep ? TFT_WHITE : kMuted,
            "TOGGLE", Cmd::rt_keepalive);
    return;
  }
  const bool live = s.rt_state[0] != '\0';
  if (live && s.rt_link_pct > 0) snprintf(value, sizeof(value), "%s, LINK %u%%", s.rt_state, static_cast<unsigned>(s.rt_link_pct));
  else strlcpy(value, live ? s.rt_state : "NOT RUNNING", sizeof(value));
  add(Kind::pair, pair(0), "CONNECTION", value, live && s.rt_link_pct >= 85 ? kGreen : TFT_WHITE);
  if (s.rt_tuner[0])
    snprintf(value, sizeof(value), "%s, %u GAIN STEPS, %.2f MS/s", s.rt_tuner, static_cast<unsigned>(s.rt_gain_steps),
             s.rt_rate_sps / 1000000.0);
  else strlcpy(value, "NO SERVER GREETING YET", sizeof(value));
  add(Kind::pair, pair(1), "SERVER REPORTS", value, TFT_WHITE);
  snprintf(value, sizeof(value), "%.1f GB IN, %.1f%% LOST, %u RECONNECTS", s.rt_received_mb / 1000.0, s.rt_lost_permille / 10.0,
           static_cast<unsigned>(s.rt_reconnects));
  add(Kind::pair, pair(2), "TRAFFIC", value, TFT_WHITE);
  snprintf(value, sizeof(value), "LAST: %s", s.rt_reason);
  add(Kind::pair, pair(3), "WHY IT ENDED", s.rt_reason[0] ? value : "--", s.rt_reason[0] ? kOrange : kMuted);
  add(Kind::pair, pair(4), "SERVER", server, server_color);
  // Powering an antenna at the far end is a decision made there.
  add(Kind::pair, pair(5), "BIAS TEE", "NEVER SENT TO A REMOTE SERVER", kMuted);
}

// ---- STORAGE ----
void build_storage() {
  char value[48];
  const State& s = g_state;
  add(Kind::pair, pair(0), "SD HEALTH", s.sd_ready ? "READY" : "NOT MOUNTED", s.sd_ready ? kGreen : kOrange);
  snprintf(value, sizeof(value), "%.1f / %.1f GB FREE", s.sd_free_bytes / 1073741824.0, s.sd_total_bytes / 1073741824.0);
  add(Kind::pair, pair(1), "CAPACITY", s.sd_ready ? value : "--", TFT_WHITE);
  add(Kind::pair, pair(2), "DATABASES", "CALCULATING ON DEMAND", kMuted);
  add(Kind::pair, pair(3), "MAPS", "CALCULATING ON DEMAND", kMuted);
  add(Kind::pair, pair(4), "RECORDINGS / LOGS", "CALCULATING ON DEMAND", kMuted);
  add(Kind::note, pair(5), "", "Targeted deletion requires hold and confirmation; partitioning stays in M5Launcher.", kMuted);
}

// ---- ACCESSORIES & COMPANION ----
void build_dial() {
#if ORCSDR_ORCDIAL
  char value[96];
  const State& s = g_state;
  const bool storage_failed = strcmp(s.orcdial_failure, "Storage failed") == 0;
  snprintf(value, sizeof(value), "OrcDial  %s  |  %s", s.orcdial_identity,
           s.orcdial_upgrade ? "PAIRING UPGRADE REQUIRED" : s.orcdial_paired ? "TRUSTED" : "NOT PAIRED");
  add(Kind::pair, kDialName, "ORCDIAL ACCESSORY", value, s.orcdial_paired ? kGreen : TFT_WHITE);
  if (g_dial_forget_armed) {
    add(Kind::note, kDialState, "", "Forget this Dial and require new pairing?", kOrange);
    button(cell(kDialButtons, 0, 2), "CANCEL", Cmd::dial_main);
    button(cell(kDialButtons, 1, 2), "FORGET & RE-PAIR", Cmd::dial_other, 0, TFT_RED).selected = true;
  } else if (s.orcdial_verifying) {
    snprintf(value, sizeof(value), "%06lu", static_cast<unsigned long>(s.orcdial_code));
    add(Kind::big, kDialState, "COMPARE ON BOTH DEVICES", value, kCyan);
    button(cell(kDialButtons, 0, 2), "CODES MATCH", Cmd::dial_main, 0, kGreen);
    button(cell(kDialButtons, 1, 2), "CANCEL PAIRING", Cmd::dial_other, 0, TFT_RED);
  } else {
    snprintf(value, sizeof(value), "Connection: %s", s.orcdial_connection);
    add(Kind::note, kDialState, "", value, TFT_WHITE);
    button(cell(kDialButtons, 0, 2),
           storage_failed ? "RETRY FORGET" : s.orcdial_pairing ? "CANCEL PAIRING" : s.orcdial_connected ? "DISCONNECT"
                                                                                   : s.orcdial_paired ? "CONNECT" : "PAIR",
           Cmd::dial_main);
    if (s.orcdial_paired || storage_failed) button(cell(kDialButtons, 1, 2), "FORGET & RE-PAIR", Cmd::dial_other, 0, TFT_RED);
  }
  if (strcmp(s.orcdial_failure, "None"))
    add(Kind::note, kDialError, "",
        storage_failed ? "STORAGE FAILED: trust may return after restart. Retry Forget." : s.orcdial_failure, TFT_RED);
  if (s.orcdial_paired) button(kDialBoot, s.orcdial_boot_connect ? "BOOT CONNECT: ON" : "BOOT CONNECT: OFF", Cmd::dial_boot);
  add(Kind::note, kDialNote, "", "Pair once; trust survives updates. Confirm the same code on both devices.", kMuted);
#endif
}

void build_companion() {
  if (g_page == 1) {
    build_dial();
    return;
  }
  const State& s = g_state;
  setting(rtl(0), kRtlControls, "WEB CONSOLE", s.web_console_enabled ? "ON" : "OFF", s.web_console_enabled ? kGreen : kMuted,
          s.web_console_enabled ? "DISABLE" : "ENABLE", Cmd::web_console, s.web_console_enabled ? TFT_RED : kGreen);
  add(Kind::pair, rtl(1), "URL", s.web_console_listening && s.web_console_url[0] ? s.web_console_url : "OFFLINE",
      s.web_console_listening ? kGreen : kMuted);
  add(Kind::pair, rtl(2), "LOCAL DISCOVERY", s.web_console_listening ? "orcsdr.local" : "NOT ENABLED",
      s.web_console_listening ? kGreen : kMuted);
  add(Kind::note, kWebNote, "", "LAN console is read-only; no passwords, location, or device control.", kMuted);
  add(Kind::pair, kBluetooth, "BLUETOOTH", s.companion_supported ? "AVAILABLE" : "FEASIBILITY PENDING", kMuted);
}

// ---- SYSTEM ----
void build_system() {
  char value[48];
  const State& s = g_state;
  if (g_page == 0) {
    if (s.battery_mv >= 0) snprintf(value, sizeof(value), "%d mV / %ld%%", s.battery_mv, static_cast<long>(s.battery_level));
    else strlcpy(value, "UNAVAILABLE", sizeof(value));
    add(Kind::line, line(0), "BATTERY RAIL", value, s.battery_mv >= 0 ? kGreen : kOrange);
    add(Kind::line, line(1), "CHARGE STATE", s.charging_state[0] ? s.charging_state : "UNKNOWN", TFT_WHITE);
    snprintf(value, sizeof(value), "%ld mA (RAW)", static_cast<long>(s.battery_current_ma));
    add(Kind::line, line(2), "BATTERY CURRENT", value, TFT_WHITE);
    if (s.vbus_mv >= 0) snprintf(value, sizeof(value), "%d mV", s.vbus_mv);
    else strlcpy(value, "NOT EXPOSED", sizeof(value));
    add(Kind::line, line(3), "USB / VBUS", value, s.vbus_mv >= 0 ? kGreen : kMuted);
    const bool local_known = s.rtc_valid && s.rtc_local[0];
    add(Kind::line, line(4), "LOCAL TIME", local_known ? s.rtc_local : "TIME NOT SET", local_known ? kGreen : kOrange);
    add(Kind::line, line(5), "UTC TIME", s.rtc_valid ? s.rtc_utc : "TIME NOT SET", s.rtc_valid ? kGreen : kOrange);
    clock_settings::format_offset(value, sizeof(value), s.utc_offset_minutes);
    add(Kind::line, line(6), "TIME ZONE", value, TFT_WHITE);
    button(kSetClock, "SET CLOCK", Cmd::set_clock);
    add(Kind::note, kClockNote, "",
        s.rtc_valid ? "The hardware clock holds UTC; the time zone is only an offset."
                    : "Tap SET CLOCK, or USB: python tools/sync_tab5_rtc.py COMx",
        s.rtc_valid ? kMuted : kOrange);
    return;
  }
  add(Kind::pair, pair(0), "BUILD", s.build_identity, TFT_WHITE);
  snprintf(value, sizeof(value), "%lu SEC", static_cast<unsigned long>(s.uptime_seconds));
  add(Kind::line, system_line(0), "UPTIME", value, TFT_WHITE);
  add(Kind::line, system_line(1), "NETWORK", s.wifi_connected ? "CONNECTED" : "OFFLINE", TFT_WHITE);
  add(Kind::line, system_line(2), "SD", s.sd_ready ? "READY" : "UNAVAILABLE", TFT_WHITE);
  button(kRunSetup, "RUN SETUP", Cmd::run_setup);
  button(kForget, g_forget_computer_armed ? "TAP TO CONFIRM" : "FORGET COMPUTER", Cmd::forget_computer, 0, TFT_RED, s.host_paired)
      .selected = g_forget_computer_armed;
  add(Kind::note, kForgetNote, "",
      g_forget_computer_armed ? "Forget the paired computer's key? Any computer can then pair again."
      : s.host_paired         ? "A computer is paired for serial commands."
                              : "No computer is paired.",
      g_forget_computer_armed ? kOrange : kMuted);
  add(Kind::note, kSystemCredit, "", "RF DB: FCC ULS/LMS (Public Domain, 17 USC 105) | US Census 2020", kMuted);
}

// ---- Editors ----
constexpr const char* kKeyLabels[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "-", "0", ".", "BACK"};

void build_coordinate() {
  add(Kind::field, kEntry, g_edit_latitude ? "DEGREES, SOUTH IS MINUS" : "DEGREES, WEST IS MINUS", g_entry[0] ? g_entry : "0", kCyan);
  for (int i = 0; i < 13; ++i) button(key(i), kKeyLabels[i], Cmd::key, i);
  if (g_entry_invalid)
    add(Kind::note, kEntryNote, "", g_edit_latitude ? "Latitude must be between -90 and 90." : "Longitude must be between -180 and 180.",
        kOrange);
  button(bar(0, 2), "CANCEL", Cmd::editor_cancel, 0, TFT_RED);
  button(bar(1, 2), "SAVE", Cmd::key_save, 0, kGreen);
}

int area_pages() { return std::max(1, static_cast<int>((g_area_total + kAreaRows - 1) / kAreaRows)); }

void build_area() {
  char label[40];
  const bool states = g_mode == Mode::area_state;
  g_area_page = std::clamp(g_area_page, 0, area_pages() - 1);
  for (int i = 0; i < kAreaRows; ++i) {
    const size_t index = static_cast<size_t>(g_area_page * kAreaRows + i);
    if (index >= g_area_total) break;
    if (states) snprintf(label, sizeof(label), "%s - %.24s", g_area_states[index].abbr, g_area_states[index].name);
    else strlcpy(label, g_area_counties[index].name, sizeof(label));
    button(area(i), label, Cmd::area_pick, i);
  }
  button(kAreaAll, states ? "OUTSIDE US / OFF" : "WHOLE STATE", Cmd::area_all, 0, states ? kCyan : kGreen);
}

void build_clock() {
  static constexpr const char* kNames[] = {"YEAR", "MONTH", "DAY", "HOUR", "MIN"};
  const int values[] = {g_clock_local.year, g_clock_local.month, g_clock_local.day, g_clock_local.hour, g_clock_local.minute};
  char value[48];
  for (int i = 0; i < 5; ++i) {
    add(Kind::note, clock_name(i), "", kNames[i], kMuted);
    button(clock_plus(i), "+", Cmd::clock_field, i * 2 + 1);
    snprintf(value, sizeof(value), i == 0 ? "%04d" : "%02d", values[i]);
    add(Kind::number, clock_value(i), "", value, TFT_WHITE);
    button(clock_minus(i), "-", Cmd::clock_field, i * 2);
  }
  add(Kind::note, kOffsetName, "", "UTC OFFSET (TIME ZONE)", kMuted);
  button(kOffsetMinus, "-", Cmd::clock_offset, -1);
  clock_settings::format_offset(value, sizeof(value), g_clock_offset);
  add(Kind::number, kOffsetValue, "", value, kGreen);
  button(kOffsetPlus, "+", Cmd::clock_offset, 1);
  uint32_t utc = 0;
  if (clock_settings::local_to_utc(g_clock_local, g_clock_offset, &utc)) {
    char stamp[24]{};
    clock_settings::format_local(stamp, sizeof(stamp), utc, 0);
    snprintf(value, sizeof(value), "SETS UTC  %sZ", stamp);
    add(Kind::note, kClockUtc, "", value, TFT_WHITE);
  } else {
    add(Kind::note, kClockUtc, "", "OUT OF RANGE (2024 - 2099 UTC)", kOrange);
  }
  const uint8_t ntp = g_state.ntp_state;
  add(Kind::note, kClockHint, "",
      ntp == 1   ? "Contacting the time server..."
      : ntp == 2 ? "Clock set from the network."
      : ntp == 3 ? "Network time failed; set it by hand."
      : g_state.wifi_connected ? "Wi-Fi is connected: SYNC NTP can set the clock (optional)."
                               : "No Wi-Fi needed: set the time by hand.",
      ntp == 3 ? kOrange : kMuted);
  button(bar(0, 3), "SYNC NTP", Cmd::clock_ntp, 0, kCyan, g_state.wifi_connected && ntp != 1 && !g_ntp_tapped);
  button(bar(1, 3), "CANCEL", Cmd::editor_cancel, 0, TFT_RED);
  button(bar(2, 3), "SAVE", Cmd::clock_save, 0, kGreen);
}

// ---- The page as a whole ----
void build() {
  g_item_count = 0;
  char title[48], status[64];
  int pages = 0, page = 0;
  switch (g_mode) {
    case Mode::list: strlcpy(title, "ALL SECTIONS", sizeof(title)); break;
    case Mode::coordinate: strlcpy(title, g_edit_latitude ? "EDIT LATITUDE" : "EDIT LONGITUDE", sizeof(title)); break;
    case Mode::area_state: strlcpy(title, "PICK US STATE / TERRITORY", sizeof(title)); break;
    case Mode::area_county: snprintf(title, sizeof(title), "PICK COUNTY IN %s", g_area_abbr[0] ? g_area_abbr : "US"); break;
    case Mode::clock: strlcpy(title, "SET CLOCK", sizeof(title)); break;
    default: strlcpy(title, kLabels[static_cast<int>(g_section)], sizeof(title)); break;
  }
  add(Kind::heading, kHeading, title);
  const State& s = g_state;
  if (s.catalog_busy && g_section == Section::data_maps)
    snprintf(status, sizeof(status), "WORKING %u%%", static_cast<unsigned>(s.catalog_progress_percent));
  else if (s.wifi_connected) snprintf(status, sizeof(status), "%s\n%s", s.wifi_ssid, s.wifi_ip);
  else
    strlcpy(status, !s.wifi_power_enabled ? "Wi-Fi powered off" : s.wifi_connecting ? "Wi-Fi connecting"
                    : s.wifi_scanning     ? "Wi-Fi scanning" : "Wi-Fi offline", sizeof(status));
  add(Kind::status, kStatus, "", status, s.wifi_connected ? kGreen : kMuted);

  switch (g_mode) {
    case Mode::list:
      for (int i = 0; i < kSections; ++i)
        button(section(i), kLabels[i], Cmd::open_section, i).selected = i == static_cast<int>(g_section);
      button(kClose, "CLOSE", Cmd::close, 0, TFT_RED);
      return;
    case Mode::coordinate: build_coordinate(); return;
    case Mode::clock: build_clock(); return;
    case Mode::area_state:
    case Mode::area_county:
      build_area();
      pages = area_pages();
      page = g_area_page;
      button(kBack, "CANCEL", Cmd::editor_cancel, 0, TFT_RED);
      break;
    case Mode::page:
      pages = page_count(g_section);
      page = g_page = std::clamp(g_page, 0, pages - 1);
      switch (g_section) {
        case Section::connectivity: build_connectivity(); break;
        case Section::firmware_updates: build_firmware(); break;
        case Section::location_adsb: build_location(); break;
        case Section::data_maps: build_data_maps(); break;
        case Section::display_audio: build_display_audio(); break;
        case Section::radio_defaults: build_radio_defaults(); break;
        case Section::rtl_tcp: build_rtl_tcp(); break;
        case Section::storage: build_storage(); break;
        case Section::companion: build_companion(); break;
        case Section::system: build_system(); break;
        default: break;
      }
      button(kBack, "SECTIONS", Cmd::sections);
      break;
  }
  if (pages > 1) {
    char text[24];
    snprintf(text, sizeof(text), "PAGE %d / %d", page + 1, pages);
    button(kPrev, "<", Cmd::turn, -1, kCyan, page > 0);
    add(Kind::note, kPageText, "", text, kCyan);
    button(kNext, ">", Cmd::turn, 1, kCyan, page + 1 < pages);
  }
  button(kClose, "CLOSE", Cmd::close, 0, TFT_RED);
}

}  // namespace

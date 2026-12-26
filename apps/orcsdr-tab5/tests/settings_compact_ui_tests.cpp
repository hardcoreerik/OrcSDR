// Runs the CoreP4X 480x480 Settings screen on a PC: every section and page, the editors, what each tap asks the
// application to do, and that new values repaint only their own rows. Build and run from apps/orcsdr-tab5:
//   g++ -std=c++20 -DORCSDR_COMPACT_UI=1 -DORCSDR_BOARD_COREP4X=1 -DORCSDR_ORCDIAL=1 -Itests/settings_compact_stub
//     -Itests/maps/ui_stubs -Imanaged_components/m5stack__m5gfx/src/lgfx/Fonts/Custom -Iui -Icore
//     tests/settings_compact_ui_tests.cpp tests/rf_database_ui_stub.cpp ui/settings_app_compact.cpp ui/compact_ui.cpp
//     ui/text_editor.cpp ui/keyboard_input.cpp ui/clock_settings.cpp ui/waterfall_style.cpp -o /tmp/t && /tmp/t [folder]
// With a folder, each page is also written there as a PPM picture.
#include "dashboard_audio_control.hpp"
#include "settings_app.hpp"
#include "settings_compact_layout.hpp"
#include "text_editor.hpp"

#include <M5Unified.h>

#undef NDEBUG
#include <cassert>

using namespace orcsdr;
using namespace orcsdr::settings;
using namespace orcsdr::settings::layout;
using K = ActionKind;

namespace orcsdr::audio_header {
void reset(Control& control) { control = {}; }
void draw_brand(const char* title) { M5.Display.setFont(&fonts::DejaVu18); M5.Display.setTextDatum(middle_left); M5.Display.setTextColor(TFT_WHITE); M5.Display.drawString(title, 58, 15); }
void draw_battery(int32_t) {}
void draw(const Control&, uint8_t, bool, int32_t) {}
static bool in(int32_t x, int32_t y, int left) { return x >= left && x < left + 54 && y >= 2 && y < 46; }
void draw_home_button() { M5.Display.drawRect(300, 2, 54, 44, TFT_WHITE); }
void draw_mute_button(bool) { M5.Display.drawRect(360, 2, 54, 44, TFT_WHITE); }
void draw_settings_button() { M5.Display.drawRect(420, 2, 54, 44, TFT_WHITE); }
bool home_hit(int32_t x, int32_t y) { return in(x, y, 300); }
bool settings_hit(int32_t x, int32_t y) { return in(x, y, 420); }
}  // namespace orcsdr::audio_header

static std::string g_folder;
static void picture(const std::string& name) {
  if (!g_folder.empty()) M5.Display.save(g_folder + "/" + name + ".ppm");
}
static bool visible(const char* part) {
  for (const auto& s : M5.Display.strings)
    if (s.find(part) != std::string::npos) return true;
  return false;
}
static Action tap(const Rect& r) {
  test_millis += 1000;
  M5.Display.strings.clear();
  return handle_touch(r.cx(), r.cy());
}
static void expect(const Rect& r, K kind, int value = 0) {
  const Action a = tap(r);
  if (a.kind != kind || a.value != value) {
    std::printf("tap %d,%d gave %d/%d, expected %d/%d\n", r.cx(), r.cy(), int(a.kind), int(a.value), int(kind), value);
    std::abort();
  }
}
static void type(const char* text) {   // through the physical-keyboard path
  for (; *text; ++text) {
    keyboard_input::Key key{};
    key.ch = *text;
    text_editor::handle_key(key);
  }
}
static Action finish_editor(bool accept) {
  int x = 0, y = 0;
  accept ? text_editor::accept_point(&x, &y) : text_editor::cancel_point(&x, &y);
  M5.Display.strings.clear();
  return handle_touch(x, y);
}

static State full_state() {
  State s;
  s.wifi_connected = true;
  strlcpy(s.wifi_ssid, "Workshop Network 5G", sizeof(s.wifi_ssid));
  strlcpy(s.wifi_ip, "192.168.100.215", sizeof(s.wifi_ip));
  strlcpy(s.wifi_message, "Wi-Fi will connect to priority network at boot", sizeof(s.wifi_message));
  s.wifi_rssi = -57;
  for (int i = 0; i < 6; ++i) {
    snprintf(s.networks[i].ssid, sizeof(s.networks[i].ssid), i == 2 ? "A network name of 32 characters!" : "Network %d", i);
    s.networks[i].rssi = static_cast<int16_t>(-40 - i * 9);
    s.networks[i].secure = i != 3;
  }
  s.network_count = 6;
  s.networks[0].saved = true;
  for (int i = 0; i < 4; ++i) snprintf(s.profiles[i].ssid, sizeof(s.profiles[i].ssid), "Network %d", 3 - i);
  s.profiles[0].connected = true;
  s.saved_network_count = 4;
  strlcpy(s.wifi_hosted_host_version, "3.0.6", 16);
  strlcpy(s.wifi_hosted_c6_version, "2.12.6", 16);
  strlcpy(s.wifi_c6_update_state, "optional", 20);
  strlcpy(s.wifi_c6_update_stage, "waiting", 24);
  s.wifi_c6_image_embedded = true;
  s.location_configured = true;
  s.latitude_e7 = 440521234;
  s.longitude_e7 = -1230867890;
  strlcpy(s.location_label, "Eugene, Lane County, Oregon", 40);
  strlcpy(s.map_pack, "/sdcard/orcsdr/maps/packs/us-oregon-detailed-2026-10/manifest.json", 256);
  strlcpy(s.area_label, "Lane, OR", 40);
  strlcpy(s.db_status, "Added 24 local presets from the FCC database", 64);
  strlcpy(s.default_band, "FM", 16);
  s.fm_frequency_hz = 96100000;
  strlcpy(s.remote_server, "receiver.workshop.example:1234", 72);
  strlcpy(s.remote_status, "REMOTE: BEHIND REAL TIME", 32);
  strlcpy(s.rt_state, "STREAMING", 24);
  strlcpy(s.rt_reason, "server closed", 28);
  strlcpy(s.rt_tuner, "R828D", 20);
  s.rt_link_pct = 95; s.rt_gain_steps = 29; s.rt_rate_sps = 1440000; s.rt_received_mb = 12300; s.rt_reconnects = 3;
  s.sd_ready = true;
  s.sd_total_bytes = 64ull << 30; s.sd_free_bytes = 41ull << 30;
  s.host_paired = true;
  s.catalog_ready = true;
  strlcpy(s.catalog_date, "2026-12-01", 16);
  strlcpy(s.catalog_message, "Catalog verified. 7 packs are available.", 80);
  for (int i = 0; i < 7; ++i) {
    auto& p = s.catalog_packs[i * 2];   // sparse slots, as after a removed entry
    snprintf(p.id, sizeof(p.id), "pack%d", i);
    snprintf(p.title, sizeof(p.title), "United States detail %d", i);
    strlcpy(p.version, "2026.10.1", 16);
    strlcpy(p.source_date, "2026-10-01", 16);
    strlcpy(p.status, i % 2 ? "INSTALLED" : "AVAILABLE", 24);
    p.runtime_bytes = 312345678; p.archive_bytes = 212345678;
    p.installed = i % 2 != 0;
  }
  s.web_console_enabled = s.web_console_listening = true;
  strlcpy(s.web_console_url, "http://192.168.100.215:8080/", 48);
  strlcpy(s.orcdial_identity, "A1B2-C3D4", 16);
  strlcpy(s.orcdial_connection, "Connected", 32);
  strlcpy(s.orcdial_failure, "None", 32);
  s.orcdial_paired = s.orcdial_connected = true;
  s.battery_mv = 8123; s.battery_level = 78; s.battery_current_ma = -412;
  strlcpy(s.charging_state, "DISCHARGING", 16);
  strlcpy(s.build_identity, "nightly 2e80dc7 2026-12-22", 40);
  s.uptime_seconds = 4321;
  s.rtc_valid = true;
  s.rtc_epoch = 1797980400;
  strlcpy(s.rtc_utc, "2026-12-22 19:00:00", 24);
  strlcpy(s.rtc_local, "2026-12-22 11:00:00", 24);
  s.utc_offset_minutes = -480;
  return s;
}

int main(int argc, char** argv) {
  if (argc > 1) g_folder = argv[1];
  const auto drawn_before = M5.Display.strings.size();
  assert(self_check());
  assert(M5.Display.strings.size() == drawn_before && M5.Display.region_clears == 0);   // checks draw nothing

  State s = full_state();
  // The section list opens every section, and every page draws inside the panel.
  enter(s, Section::connectivity);
  tap(kBack);
  assert(visible("ALL SECTIONS"));
  picture("00_list");
  for (int i = 0; i < static_cast<int>(Section::count); ++i) {
    enter(s, Section::connectivity);
    tap(kBack);
    tap(section(i));
    assert(orcsdr::settings::section() == static_cast<Section>(i));
    for (int page = 0; page < 5; ++page) {
      picture("s" + std::to_string(i) + "_p" + std::to_string(page));
      tap(kNext);
      if (M5.Display.strings.empty()) break;   // no further page
    }
  }

  // Wi-Fi
  enter(s, Section::connectivity);
  expect(cell(kNetButtons, 2, 3), K::wifi_power_changed, 0);
  expect(control(kNetBoot, kRtlControls, 0, 1), K::wifi_start_at_boot_changed, 1);
  expect(control(kNetAntenna, kRtlControls, 0, 1), K::none);   // fixed antenna on this board
  expect(cell(kNetButtons, 0, 3), K::scan_wifi);
  assert(visible("AVAILABLE NETWORKS"));
  expect(found(0), K::connect_saved_wifi, 3);
  char ssid[33]{}, password[64]{};
  expect(found(3), K::connect_wifi);
  assert(take_wifi_credentials(ssid, 33, password, 64) && !strcmp(ssid, "Network 3") && !password[0]);
  expect(found(1), K::none);
  assert(text_editor::active() && text_editor::masked());
  picture("edit_password");
  type("secret");
  assert(!visible("secret"));
  assert(finish_editor(true).kind == K::connect_wifi && !text_editor::value()[0]);
  assert(take_wifi_credentials(ssid, 33, password, 64) && !strcmp(ssid, "Network 1") && !strcmp(password, "secret"));
  assert(!take_wifi_credentials(ssid, 33, password, 64));
  tap(kPrev);
  expect(cell(kNetButtons, 1, 3), K::none);
  assert(finish_editor(true).kind == K::none && text_editor::active());   // an empty name asks again
  type("hid");
  assert(finish_editor(true).kind == K::none && text_editor::masked());
  assert(finish_editor(false).kind == K::none && !text_editor::active() && visible("CONNECTIVITY"));
  assert(!take_wifi_credentials(ssid, 33, password, 64));
  tap(kNext);
  tap(kNext);
  expect(saved_button(1, 0), K::connect_saved_wifi, 1);
  expect(saved_button(0, 1), K::none);
  expect(saved_button(1, 1), K::move_wifi_up, 1);
  expect(saved_button(1, 2), K::move_wifi_down, 1);
  expect(saved_button(3, 2), K::none);
  expect(saved_button(3, 3), K::forget_wifi, 3);

  // Values repaint without a page clear; an unchanged state repaints nothing.
  enter(s, Section::system);
  test_millis += 1000;
  update(s);
  int clears = M5.Display.region_clears;
  update(s);
  assert(M5.Display.region_clears == clears);
  const int page_clears = M5.Display.page_clears;
  for (int i = 0; i < 5; ++i) {
    snprintf(s.rtc_utc, sizeof(s.rtc_utc), "2026-12-22 19:00:0%d", i + 1);
    M5.Display.strings.clear();
    clears = M5.Display.region_clears;
    update(s);
    assert(visible(s.rtc_utc) && M5.Display.region_clears == clears + 1);
  }
  assert(M5.Display.page_clears == page_clears);

  // Clock
  expect(kSetClock, K::none);
  picture("edit_clock");
  tap(kOffsetPlus);
  Action a = tap(bar(2, 3));
  assert(a.kind == K::clock_offset_changed && a.value == -465);
  tap(kSetClock);
  tap(clock_plus(4));
  a = tap(bar(2, 3));
  assert(a.kind == K::clock_set_utc && a.value == -480 && a.utc == 1797980400 + 60);
  tap(kSetClock);
  expect(bar(0, 3), K::clock_ntp_sync);
  expect(bar(0, 3), K::none);   // one request per tap
  tap(bar(1, 3));
  assert(visible("SYSTEM") && begin_clock_edit());
  tap(bar(1, 3));

  // Forgetting the paired computer
  tap(kNext);
  expect(kForget, K::none);
  picture("forget_armed");
  expect(kRunSetup, K::none);
  expect(kRunSetup, K::run_setup);
  expect(kForget, K::none);
  expect(kForget, K::forget_paired_computer);

  // Location: typed coordinates, lookup, area
  enter(s, Section::location_adsb);
  expect(kLocMap, K::open_location_picker);
  expect(loc_method(1), K::location_ip_lookup);
  tap(loc_method(0));
  type("10.5, -20");
  assert(finish_editor(true).kind == K::location_query_lookup);
  char query[64]{};
  assert(take_location_query(query, 64) && !strcmp(query, "10.5, -20"));
  s.ip_location_ready = true;
  s.ip_latitude_e7 = 105000000; s.ip_longitude_e7 = -200000000;
  strlcpy(s.ip_location_label, "10.50000, -20.00000", 40);
  update(s);
  picture("location_apply");
  expect(kLocApply, K::location_ip_confirm);
  assert(settings::state().latitude_e7 == 105000000);
  tap(loc_method(2));
  picture("edit_state");
  tap(area(0));
  picture("edit_county");
  a = tap(area(0));
  assert(a.kind == K::location_area_changed && a.value == 41 && a.utc == 41039);
  tap(loc_method(2));
  a = tap(kAreaAll);
  assert(a.kind == K::location_area_changed && a.value == 0 && a.utc == 0);
  // The first half of a new location survives updates until the second half arrives.
  State blank;
  enter(blank, Section::location_adsb);
  tap(kLatitude);
  tap(key(3)); tap(key(3));
  expect(bar(1, 2), K::none);
  update(blank);
  assert(settings::state().latitude_e7 == 440000000);
  tap(kLongitude);
  picture("edit_longitude");
  tap(key(9)); tap(key(8)); tap(key(8)); tap(key(8));
  expect(bar(1, 2), K::none);
  assert(visible("between -180 and 180"));
  tap(key(12));
  expect(bar(1, 2), K::location_changed);
  assert(settings::state().location_configured && settings::state().latitude_e7 == 440000000 &&
         settings::state().longitude_e7 == -990000000);

  // Maps: actions carry the catalog slot, and removing takes two taps
  enter(s, Section::data_maps);
  expect(kLocalMaps, K::open_local_maps);
  expect(kCatalogCheck, K::catalog_check);
  tap(kNext);
  expect(pack_button(1, 0), K::catalog_install, 2);
  expect(pack_button(0, 1), K::none);
  expect(pack_button(1, 1), K::none);
  assert(visible("CONFIRM"));
  expect(pack_button(1, 1), K::catalog_remove, 2);
  tap(kNext);
  expect(pack_button(1, 0), K::catalog_install, 12);

  // Display and audio
  enter(s, Section::display_audio);
  expect(control(display(0), kDisplayControls, 0, 2), K::brightness_changed, 164);
  expect(control(display(1), kDisplayControls, 0, 1), K::timeout_changed, 30);
  expect(control(display(2), kDisplayControls, 1, 2), K::volume_changed, 144);
  expect(control(display(3), kDisplayControls, 0, 1), K::sound_changed, 0);
  expect(control(display(4), kDisplayControls, 0, 1), K::rotation_changed, 4);   // 270 degrees -> AUTO

  // Radio defaults and rtl_tcp
  enter(s, Section::radio_defaults);
  expect(cell(kRadioToggles, 0, 2), K::auto_start_changed, 0);
  expect(cell(kRadioToggles, 1, 2), K::graphics_changed, 0);
  tap(kOpenRtl);
  assert(section() == Section::rtl_tcp);
  expect(control(rtl(0), kRtlControls, 0, 1), K::receiver_source_changed, 1);
  tap(control(rtl(1), kRtlControls, 0, 1));
  assert(!strcmp(text_editor::value(), s.remote_server));
  type("5");
  assert(finish_editor(true).kind == K::remote_server_changed);
  char server[72]{};
  assert(take_remote_server(server, 72) && !strcmp(server, "receiver.workshop.example:12345"));
  expect(control(rtl(2), kRtlControls, 0, 1), K::rtl_rate_cap_changed, 1);
  expect(control(rtl(3), kPpmControls, 0, 4), K::rtl_ppm_changed, -10);
  expect(control(rtl(3), kPpmControls, 2, 4), K::rtl_ppm_changed, -9);
  expect(control(rtl(4), kRtlControls, 0, 1), K::rtl_direct_changed, 1);
  expect(control(rtl(5), kRtlControls, 0, 1), K::rtl_offset_changed, 1);
  expect(control(rtl(6), kRtlControls, 0, 1), K::rtl_wifi_keepalive_changed, 1);

  // Companion
  enter(s, Section::companion);
  expect(control(rtl(0), kRtlControls, 0, 1), K::web_console_changed, 0);
  tap(kNext);
  expect(kDialBoot, K::orcdial_boot, 1);
  expect(cell(kDialButtons, 0, 2), K::orcdial_disconnect);
  expect(cell(kDialButtons, 1, 2), K::none);
  picture("dial_forget");
  expect(cell(kDialButtons, 1, 2), K::orcdial_forget, 1);
  s.orcdial_paired = s.orcdial_connected = false;
  s.orcdial_verifying = true;
  s.orcdial_code = 12345;
  update(s);
  picture("dial_verify");
  expect(cell(kDialButtons, 0, 2), K::orcdial_confirm, 12345);

  // States a healthy device does not show
  s.wifi_hosted_update_required = s.rtl_usb_safe_mode = true;
  enter(s, Section::connectivity);
  picture("c6_attention");
  enter(s, Section::radio_defaults);
  picture("usb_safe_mode");
  expect(kUsbRetry, K::rtl_usb_safe_mode_reset);
  for (const char* name : {"current", "ready", "updating", "unreachable", "failed"}) {
    strlcpy(s.wifi_c6_update_state, name, sizeof(s.wifi_c6_update_state));
    s.wifi_c6_update_percent = 45;
    enter(s, Section::firmware_updates);
    picture(std::string("c6_") + name);
  }

  // Header: the gear returns to the list, Home and CLOSE leave
  handle_touch(440, 20);
  assert(M5.Display.outside == 0);
  expect(kClose, K::close);
  assert(!active());
  enter(s, Section::storage);
  assert(handle_touch(320, 20).kind == K::close);
  show_documentation_section(Section::connectivity, s, true);
  assert(text_editor::masked());
  leave();
  assert(!text_editor::active() && !active());
  std::puts("settings_compact_ui_tests OK");
}

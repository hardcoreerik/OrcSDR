// CoreP4X (480x480) Settings: replaces settings_app.cpp in the corep4x build with the same entry points and the same
// actions. Every section of the 1280x720 screen is here: a section list, then one or more pages per section with
// SECTIONS, page turning and CLOSE along the bottom. Text is typed in the shared text_editor.
// settings_compact_pages.inc lists what each page shows; settings_compact_layout.hpp holds the geometry.
#include "ext_ram_object.hpp"
#include "settings_app.hpp"

#include "clock_settings.hpp"
#include "compact_ui.hpp"
#include "map_catalog_paging.hpp"
#include "redraw_guard.hpp"
#include "rf_database.hpp"
#include "settings_compact_layout.hpp"
#include "text_editor.hpp"

#include <M5Unified.h>
#include <esp_attr.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

#ifndef ORCSDR_ORCDIAL
#define ORCSDR_ORCDIAL 0
#endif

namespace orcsdr::settings {
namespace {

using namespace cui;
using namespace layout;

constexpr int kSections = static_cast<int>(Section::count);
constexpr const char* kLabels[] = {
    "CONNECTIVITY", "FIRMWARE & UPDATES", "RECEIVER LOCATION", "DATA & MAPS", "DISPLAY & AUDIO",
    "RADIO DEFAULTS", "RTL_TCP", "STORAGE", "ACCESSORIES & COMPANION", "SYSTEM"};
static_assert(kSections == static_cast<int>(std::size(kLabels)));
constexpr uint16_t kTimeouts[] = {0, 30, 60, 120, 300};
constexpr int kAreaRows = 8;
constexpr uint32_t kPressShownMs = 150;

enum class Mode : uint8_t { list, page, coordinate, area_state, area_county, clock };
enum class Edit : uint8_t { none, wifi_ssid, wifi_password, location, remote_server };   // the open text_editor
enum class Kind : uint8_t { heading, status, line, pair, note, text, number, big, progress, pack, button, choice, field };
enum class Cmd : uint8_t {
  none, close, sections, open_section, turn, editor_cancel,
  wifi_scan, wifi_hidden, wifi_power, wifi_boot, wifi_antenna, net_join, saved_connect, saved_up, saved_down, saved_forget,
  c6_update, c6_dial,
  loc_latitude, loc_longitude, loc_map, loc_query, loc_ip, loc_area, loc_apply, key, key_save, area_pick, area_all,
  catalog_check, catalog_install, catalog_remove, local_maps,
  brightness, timeout, volume, sound, rotate,
  auto_start, graphics, open_rtl_tcp, usb_retry,
  rt_source, rt_server, rt_rate, rt_ppm, rt_direct, rt_offset, rt_keepalive,
  web_console, dial_main, dial_other, dial_boot,
  set_clock, run_setup, forget_computer, clock_field, clock_offset, clock_ntp, clock_save
};

// One thing on the page. Zero-initialised: the array lives in PSRAM.
struct Item {
  Rect r;
  Kind kind;
  Cmd cmd;
  bool enabled, selected;
  uint16_t color;
  int16_t arg;
  char label[48];
  char value[120];
};
constexpr int kMaxItems = 48;

ORCSDR_EXT_RAM_OBJECT(State, g_state);
EXT_RAM_BSS_ATTR Item g_items[kMaxItems];
EXT_RAM_BSS_ATTR ui::RedrawGuard g_guard[kMaxItems];
int g_item_count = 0;
uint32_t g_layout_signature = 0;
int g_pressed_item = -1;                    // drawn highlighted for a moment after the tap
uint32_t g_pressed_ms = 0;

bool g_active = false;
Section g_section = Section::connectivity;
Mode g_mode = Mode::page;
int g_page = 0;
Edit g_edit = Edit::none;
audio_header::Control g_audio_control;      // the volume tray itself belongs to the application

char g_wifi_edit_ssid[33]{};
char g_wifi_request_ssid[33]{};
char g_wifi_request_password[64]{};
bool g_wifi_request_pending = false;
char g_location_query[64]{};
bool g_location_request_pending = false;
char g_remote_pending[72]{};
bool g_remote_request_pending = false;

// Latitude / longitude keypad. A coordinate typed while its partner is still missing stays here, because the
// application only keeps complete locations.
bool g_edit_latitude = true;
bool g_latitude_set = false, g_longitude_set = false;
bool g_entry_invalid = false;
char g_entry[20]{};

// US area picker, read once when it opens.
EXT_RAM_BSS_ATTR rf_db::StateInfo g_area_states[64];
EXT_RAM_BSS_ATTR rf_db::CountyInfo g_area_counties[260];
size_t g_area_total = 0;
int g_area_page = 0;
uint8_t g_area_state = 0;
char g_area_abbr[3]{};

bool g_clock_dirty = false;                 // a date or time field was touched, so re-derive nothing from the RTC
clock_settings::LocalTime g_clock_local;
int32_t g_clock_offset = 0;
bool g_ntp_tapped = false;                  // SYNC NTP was tapped and the new state has not arrived yet

map_catalog_paging::Cursor g_catalog_cursor;
bool g_forget_computer_armed = false;       // the second tap proves that someone is at the device
bool g_dial_forget_armed = false;

Item& add(Kind kind, const Rect& r, const char* label, const char* value = "", uint16_t color = kCyan) {
  Item& item = g_items[std::min(g_item_count, kMaxItems - 1)];
  if (g_item_count < kMaxItems) ++g_item_count;
  item.r = r;
  item.kind = kind;
  item.cmd = Cmd::none;
  item.enabled = true;
  item.selected = false;
  item.color = color;
  item.arg = 0;
  strlcpy(item.label, label ? label : "", sizeof(item.label));
  strlcpy(item.value, value ? value : "", sizeof(item.value));
  return item;
}
Item& button(const Rect& r, const char* title, Cmd cmd, int arg = 0, uint16_t color = kCyan, bool enabled = true) {
  Item& item = add(Kind::button, r, title, "", color);
  item.cmd = cmd;
  item.arg = static_cast<int16_t>(arg);
  item.enabled = enabled;
  return item;
}

}  // namespace
}  // namespace orcsdr::settings

namespace orcsdr::settings {
#include "settings_compact_pages.inc"

namespace {

// ---- Drawing ----
bool fits(const char* value, const Font* font, int width) {
  M5.Display.setFont(font);
  M5.Display.setTextSize(1);
  const bool ok = M5.Display.textWidth(value) <= width;
  M5.Display.setFont(nullptr);
  return ok;
}
// The largest of the two reading sizes in which `value` fits.
const Font* font_for(const char* value, int width) { return fits(value, kBody, width) ? kBody : kSmall; }

void draw_button_title(const Item& item, uint16_t color) {
  const Rect& r = item.r;
  const int width = r.w - 10;
  if (fits(item.label, kBody, width)) text(item.label, r.cx(), r.cy(), color, kBody);
  else if (r.h >= 56 && strchr(item.label, ' ')) text_wrapped(item.label, r.cx(), r.cy() - 11, width, 22, 2, color, kBody);
  else if (fits(item.label, kSmall, width) || !strchr(item.label, ' ')) text_fit(item.label, r.cx(), r.cy(), width, color, kSmall, middle_center);
  else text_wrapped(item.label, r.cx(), r.cy() - 8, width, 16, 2, color, kSmall);
}

void draw_item(const Item& item, bool pressed) {
  const Rect& r = item.r;
  const bool target = item.kind == Kind::button || item.kind == Kind::choice || item.kind == Kind::field;
  const uint16_t frame = item.enabled ? item.color : kGrid;
  const uint16_t ink = !item.enabled ? kMuted : (item.selected || pressed) && item.color != TFT_RED ? item.color : TFT_WHITE;
  if (target) cui::button(r, "", frame, item.selected || pressed);
  else if (item.kind != Kind::pack) clear(r);
  switch (item.kind) {
    case Kind::heading: text_fit(item.label, r.x, r.cy(), r.w, kCyan, font_for(item.label, r.w)); break;
    case Kind::status: {   // one line, or the network name over its address
      char name[40];
      strlcpy(name, item.value, sizeof(name));
      char* address = strchr(name, '\n');
      if (address) *address = '\0';
      text_fit(name, r.x + r.w, address ? r.y + 7 : r.cy(), r.w, item.color, kSmall, middle_right);
      if (address) text_fit(strchr(item.value, '\n') + 1, r.x + r.w, r.y + 21, r.w, item.color, kSmall, middle_right);
      break;
    }
    case Kind::text: text_fit(item.value, r.x, r.cy(), r.w, item.color, font_for(item.value, r.w)); break;
    case Kind::line: {
      M5.Display.setFont(kSmall);
      M5.Display.setTextSize(1);
      const int room = r.w - M5.Display.textWidth(item.label) - 12;
      text(item.label, r.x, r.cy(), kMuted, kSmall, middle_left);
      text_fit(item.value, r.x + r.w, r.cy(), room, item.color, font_for(item.value, room), middle_right);
      M5.Display.drawFastHLine(r.x, r.y + r.h - 1, r.w, kGrid);
      break;
    }
    case Kind::pair:
      text(item.label, r.x, r.cy() - 12, kMuted, kSmall, middle_left);
      text_fit(item.value, r.x, r.cy() + 9, r.w, item.color, font_for(item.value, r.w));
      M5.Display.drawFastHLine(r.x, r.y + r.h - 1, r.w, kGrid);
      break;
    case Kind::note:
      if (r.h >= 18 && fits(item.value, kBody, r.w)) text(item.value, r.cx(), r.y + (r.h < 40 ? r.h / 2 : 14), item.color, kBody);
      else text_wrapped(item.value, r.cx(), r.y + 8, r.w, 16, std::max(1, r.h / 16), item.color, kSmall);
      break;
    case Kind::number: text(item.value, r.cx(), r.cy(), item.color, kTitle); break;
    case Kind::big:
      text(item.label, r.cx(), r.y + 9, kMuted, kSmall);
      text(item.value, r.cx(), r.y + 40, item.color, kLarge);
      break;
    case Kind::progress:
      M5.Display.drawRect(r.x, r.y, r.w, r.h, kMuted);
      M5.Display.fillRect(r.x + 2, r.y + 2, (r.w - 4) * std::clamp<int>(item.arg, 0, 100) / 100, r.h - 4, item.color);
      break;
    case Kind::pack: {
      M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
      M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, kCyan);
      text_fit(item.label, r.x + 8, r.y + 12, r.w - 16, kCyan, font_for(item.label, r.w - 16));
      char lines[sizeof(item.value)];
      strlcpy(lines, item.value, sizeof(lines));
      char* p = lines;
      for (int i = 0; i < 3 && p; ++i) {
        char* end = strchr(p, '\n');
        if (end) *end++ = '\0';
        text_fit(p, r.x + 8, r.y + 27 + i * 14, r.w - 16, i == 2 ? item.color : TFT_WHITE, kSmall);
        p = end;
      }
      break;
    }
    case Kind::button: draw_button_title(item, ink); break;
    case Kind::choice: {
      M5.Display.setFont(kSmall);
      M5.Display.setTextSize(1);
      const int width = M5.Display.textWidth(item.value);
      text(item.value, r.x + r.w - 10, r.cy(), item.enabled ? item.color : kMuted, kSmall, middle_right);
      const int room = r.w - width - 32;
      text_fit(item.label, r.x + 10, r.cy(), room, ink, font_for(item.label, room));
      break;
    }
    case Kind::field:
      text(item.label, r.cx(), r.y + 13, kMuted, kSmall);
      text_fit(item.value, r.cx(), r.y + 34, r.w - 12, ink, font_for(item.value, r.w - 12), middle_center);
      break;
  }
}

// Repaints what changed. A different arrangement of items (another page, a list that grew) clears the page first;
// new values only touch their own rectangle.
void refresh(bool full = false) {
  if (!g_active || g_edit != Edit::none) return;
  build();
  ui::Signature arrangement;
  for (int i = 0; i < g_item_count; ++i) {
    const Item& item = g_items[i];
    arrangement.add(static_cast<uint8_t>(item.kind)).add(item.r.x).add(item.r.y).add(item.r.w).add(item.r.h);
  }
  if (full || arrangement.value() != g_layout_signature) {
    g_layout_signature = arrangement.value();
    g_pressed_item = -1;
    M5.Display.clearScrollRect();
    clear({0, kHeaderH, 480, 480 - kHeaderH});
    for (auto& guard : g_guard) guard.invalidate();
  }
  if (g_pressed_item >= 0 && millis() - g_pressed_ms >= kPressShownMs) g_pressed_item = -1;
  for (int i = 0; i < g_item_count; ++i) {
    const Item& item = g_items[i];
    const bool pressed = i == g_pressed_item;
    if (g_guard[i].changed(ui::Signature().add(item.color).add(item.enabled).add(item.selected).add(pressed)
                               .add(item.kind == Kind::progress ? item.arg : 0).add(item.label).add(item.value)))
      draw_item(item, pressed);
  }
}

void draw_header() {
  dashboard_header("SETTINGS", g_audio_control, g_state.volume, g_state.sound_default, g_state.battery_level);
}

// ---- Navigation ----
void disarm() {
  g_forget_computer_armed = g_dial_forget_armed = false;
  g_catalog_cursor.armed = -1;
}
void show(Mode mode, int page = 0) {
  disarm();
  g_mode = mode;
  g_page = page;
  g_catalog_cursor.page = page > 0 ? static_cast<size_t>(page - 1) : 0;
  refresh(true);
}
void show_section(Section section) {
  g_section = section;
  show(Mode::page);
}

// ---- Text entry ----
void open_editor(Edit edit, const char* title, const char* initial, size_t maximum, bool masked, const char* accept) {
  g_edit = edit;
  text_editor::begin(title, initial, maximum, masked, accept);
  if (g_active) text_editor::draw();
}
void open_password_editor() {
  char title[32];
  snprintf(title, sizeof(title), "PASSWORD: %.20s", g_wifi_edit_ssid);
  open_editor(Edit::wifi_password, title, "", sizeof(g_wifi_request_password) - 1, true, "CONNECT");
}
// Closes the editor and forgets what was typed: it may have been a password.
void close_editor() {
  if (g_edit == Edit::none) return;
  g_edit = Edit::none;
  text_editor::begin("", "", 0, false, "");
  text_editor::close();
}

Action queue_wifi_request(const char* ssid, const char* password) {
  if (!ssid || !ssid[0]) return {};
  strlcpy(g_wifi_request_ssid, ssid, sizeof(g_wifi_request_ssid));
  strlcpy(g_wifi_request_password, password ? password : "", sizeof(g_wifi_request_password));
  g_wifi_request_pending = true;
  return {ActionKind::connect_wifi, 0};
}
bool accept_location_query() {
  if (!g_location_query[0]) return false;
  g_location_request_pending = true;
  return true;
}

Action handle_editor(int x, int y) {
  const auto result = text_editor::handle_touch(x, y);
  if (result != text_editor::Result::accepted && result != text_editor::Result::cancelled) return {};
  const bool accepted = result == text_editor::Result::accepted;
  Action action{};
  switch (g_edit) {
    case Edit::wifi_ssid:
      if (!accepted) break;
      strlcpy(g_wifi_edit_ssid, text_editor::value(), sizeof(g_wifi_edit_ssid));
      if (g_wifi_edit_ssid[0]) open_password_editor();
      else open_editor(Edit::wifi_ssid, "HIDDEN NETWORK SSID", "", sizeof(g_wifi_edit_ssid) - 1, false, "NEXT");
      return {};
    case Edit::wifi_password:
      if (accepted) action = queue_wifi_request(g_wifi_edit_ssid, text_editor::value());
      break;
    case Edit::location:
      strlcpy(g_location_query, text_editor::value(), sizeof(g_location_query));
      if (accepted && accept_location_query()) action = {ActionKind::location_query_lookup, 0};
      break;
    case Edit::remote_server:
      if (!accepted) break;
      strlcpy(g_remote_pending, text_editor::value(), sizeof(g_remote_pending));
      g_remote_request_pending = g_remote_pending[0] != '\0';
      if (g_remote_request_pending) action = {ActionKind::remote_server_changed, 0};
      break;
    default: break;
  }
  close_editor();
  refresh(true);
  return action;
}

// ---- Coordinates ----
bool valid_coordinate(bool latitude, double value) {
  const double limit = latitude ? 90.0 : 180.0;
  return std::isfinite(value) && value >= -limit && value <= limit;
}
void start_coordinate(bool latitude) {
  g_edit_latitude = latitude;
  g_entry_invalid = false;
  g_entry[0] = '\0';
  if (g_state.location_configured || (latitude ? g_latitude_set : g_longitude_set))
    snprintf(g_entry, sizeof(g_entry), "%.7f", (latitude ? g_state.latitude_e7 : g_state.longitude_e7) / 10000000.0);
  show(Mode::coordinate);
}
void type_key(int index) {
  static constexpr char kKeys[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9', '-', '0', '.', '\b'};
  const size_t length = strlen(g_entry);
  g_entry_invalid = false;
  if (kKeys[index] == '\b') {
    if (length) g_entry[length - 1] = '\0';
  } else if (length + 1 < sizeof(g_entry)) {
    g_entry[length] = kKeys[index];
    g_entry[length + 1] = '\0';
  }
  refresh();
}
Action save_coordinate() {
  char* end = nullptr;
  const double value = strtod(g_entry, &end);
  if (end == g_entry || *end != '\0' || !valid_coordinate(g_edit_latitude, value)) {
    g_entry_invalid = true;
    refresh();
    return {};
  }
  (g_edit_latitude ? g_state.latitude_e7 : g_state.longitude_e7) = static_cast<int32_t>(llround(value * 10000000.0));
  (g_edit_latitude ? g_latitude_set : g_longitude_set) = true;
  g_state.location_configured = g_latitude_set && g_longitude_set;
  show(Mode::page);
  // Half a location is not saved; the page asks for the other half.
  return g_state.location_configured ? Action{ActionKind::location_changed, 0} : Action{};
}

// ---- US area ----
void open_area_states() {
  g_area_total = std::min<size_t>(rf_db::list_states(g_area_states, std::size(g_area_states)), std::size(g_area_states));
  g_area_page = 0;
  show(Mode::area_state);
}
Action pick_area(int row) {
  const size_t index = static_cast<size_t>(g_area_page * kAreaRows + row);
  if (index >= g_area_total) return {};
  if (g_mode == Mode::area_state) {
    g_area_state = g_area_states[index].state_fips;
    strlcpy(g_area_abbr, g_area_states[index].abbr, sizeof(g_area_abbr));
    g_area_total = std::min<size_t>(rf_db::list_counties(g_area_state, g_area_counties, std::size(g_area_counties)),
                                    std::size(g_area_counties));
    g_area_page = 0;
    show(Mode::area_county);
    return {};
  }
  show(Mode::page);
  return {ActionKind::location_area_changed, static_cast<int32_t>(g_area_state), g_area_counties[index].county_fips};
}

// ---- Clock ----
void clock_load_fields() {
  g_clock_offset = g_state.utc_offset_minutes;
  clock_settings::LocalTime local;
  const bool known = g_state.rtc_valid && clock_settings::utc_to_local(g_state.rtc_epoch, g_clock_offset, &local);
  g_clock_local = known ? local : clock_settings::LocalTime{};
}
void start_clock_edit() {
  g_clock_dirty = g_ntp_tapped = false;
  clock_load_fields();
  show(Mode::clock);
}
void step_clock_offset(int direction) {
  const int32_t next = clock_settings::step_offset(g_clock_offset, direction);
  if (next == g_clock_offset) return;
  g_clock_offset = next;   // nothing is stored until SAVE
  // If only the zone is being changed the RTC is already right: show the same instant in the new zone.
  clock_settings::LocalTime local;
  if (!g_clock_dirty && g_state.rtc_valid && clock_settings::utc_to_local(g_state.rtc_epoch, next, &local))
    g_clock_local = local;
}
Action save_clock() {
  if (!g_clock_dirty && g_state.rtc_valid) {   // only the zone can have changed; the RTC is already right
    show(Mode::page);
    return g_clock_offset != g_state.utc_offset_minutes ? Action{ActionKind::clock_offset_changed, g_clock_offset} : Action{};
  }
  uint32_t utc = 0;
  if (!clock_settings::local_to_utc(g_clock_local, g_clock_offset, &utc)) return {};
  show(Mode::page);
  return {ActionKind::clock_set_utc, g_clock_offset, utc};
}

// ---- Commands ----
Action join_network(int index) {
  const WifiNetwork& network = g_state.networks[index];
  if (network.saved) {
    for (int i = 0; i < std::min<int>(g_state.saved_network_count, 4); ++i)
      if (strcmp(network.ssid, g_state.profiles[i].ssid) == 0) return {ActionKind::connect_saved_wifi, i};
    return {};
  }
  if (!network.secure) return queue_wifi_request(network.ssid, "");
  strlcpy(g_wifi_edit_ssid, network.ssid, sizeof(g_wifi_edit_ssid));
  open_password_editor();
  return {};
}

Action dial_command(bool main) {
  const bool storage_failed = strcmp(g_state.orcdial_failure, "Storage failed") == 0;
  if (g_dial_forget_armed) {
    g_dial_forget_armed = false;
    return main ? Action{} : Action{ActionKind::orcdial_forget, 1};
  }
  if (g_state.orcdial_verifying)
    return main ? Action{ActionKind::orcdial_confirm, static_cast<int32_t>(g_state.orcdial_code)}
                : Action{ActionKind::orcdial_cancel, 0};
  if (!main) {
    g_dial_forget_armed = true;
    return {};
  }
  if (storage_failed) return {ActionKind::orcdial_forget, 0};
  return {g_state.orcdial_pairing     ? ActionKind::orcdial_cancel
          : g_state.orcdial_connected ? ActionKind::orcdial_disconnect
          : g_state.orcdial_paired    ? ActionKind::orcdial_connect
                                      : ActionKind::orcdial_pair,
          0};
}

uint8_t step_level(uint8_t level, int direction, int floor) {
  return static_cast<uint8_t>(std::clamp<int>(level + direction * 16, floor, 255));
}
uint16_t next_timeout(uint16_t current) {
  size_t i = 0;
  while (i < std::size(kTimeouts) && kTimeouts[i] != current) ++i;
  return kTimeouts[(i + 1) % std::size(kTimeouts)];
}

// Carries out a command. Changes the page's own state at once; the application confirms it with its next update().
Action run(Cmd cmd, int arg) {
  State& s = g_state;
  switch (cmd) {
    case Cmd::none: return {};
    case Cmd::close: g_active = false; close_editor(); return {ActionKind::close, 0};
    case Cmd::sections: show(Mode::list); return {};
    case Cmd::open_section: show_section(static_cast<Section>(arg)); return {};
    case Cmd::turn:
      if (g_mode == Mode::page) show(Mode::page, g_page + arg);
      else g_area_page += arg;
      return {};
    case Cmd::editor_cancel: show(Mode::page, g_page); return {};

    case Cmd::wifi_scan:
      if (g_page == 0) show(Mode::page, 1);   // where the results appear
      return {ActionKind::scan_wifi, 0};
    case Cmd::wifi_hidden:
      open_editor(Edit::wifi_ssid, "HIDDEN NETWORK SSID", "", sizeof(g_wifi_edit_ssid) - 1, false, "NEXT");
      return {};
    case Cmd::wifi_power: return {ActionKind::wifi_power_changed, s.wifi_power_enabled ? 0 : 1};
    case Cmd::wifi_boot: return {ActionKind::wifi_start_at_boot_changed, s.wifi_start_at_boot ? 0 : 1};
    case Cmd::wifi_antenna: return {ActionKind::wifi_antenna_changed, s.wifi_external_antenna ? 0 : 1};
    case Cmd::net_join: return join_network(arg);
    case Cmd::saved_connect: return {ActionKind::connect_saved_wifi, arg};
    case Cmd::saved_up: return {ActionKind::move_wifi_up, arg};
    case Cmd::saved_down: return {ActionKind::move_wifi_down, arg};
    case Cmd::saved_forget: return {ActionKind::forget_wifi, arg};

    case Cmd::c6_update: return {ActionKind::c6_update_confirm, 0};
    case Cmd::c6_dial: return {ActionKind::orcdial_c6_update, 0};

    case Cmd::loc_latitude: start_coordinate(true); return {};
    case Cmd::loc_longitude: start_coordinate(false); return {};
    case Cmd::loc_map: return {ActionKind::open_location_picker, 0};
    case Cmd::loc_query:
      open_editor(Edit::location, "ZIP, ADDRESS OR LAT,LON", g_location_query, sizeof(g_location_query) - 1, false, "LOOK UP");
      return {};
    case Cmd::loc_ip: return {ActionKind::location_ip_lookup, 0};
    case Cmd::loc_area: open_area_states(); return {};
    case Cmd::loc_apply:
      s.latitude_e7 = s.ip_latitude_e7;
      s.longitude_e7 = s.ip_longitude_e7;
      strlcpy(s.location_label, s.ip_location_label, sizeof(s.location_label));
      s.location_configured = g_latitude_set = g_longitude_set = true;
      return {ActionKind::location_ip_confirm, 0};
    case Cmd::key: type_key(arg); return {};
    case Cmd::key_save: return save_coordinate();
    case Cmd::area_pick: return pick_area(arg);
    case Cmd::area_all: {
      const int32_t fips = g_mode == Mode::area_state ? 0 : g_area_state;   // 0 = outside the US
      show(Mode::page);
      return {ActionKind::location_area_changed, fips, 0u};
    }

    case Cmd::catalog_check: return {ActionKind::catalog_check, 0};
    case Cmd::catalog_install: {
      const int index = g_catalog_cursor.install(s.catalog_packs, static_cast<size_t>(arg), s.catalog_ready, s.catalog_busy);
      return index >= 0 ? Action{ActionKind::catalog_install, index} : Action{};
    }
    case Cmd::catalog_remove: {   // the first tap arms, the second confirms
      const int index = g_catalog_cursor.remove(s.catalog_packs, static_cast<size_t>(arg), s.catalog_busy);
      return index >= 0 ? Action{ActionKind::catalog_remove, index} : Action{};
    }
    case Cmd::local_maps: return {ActionKind::open_local_maps, 0};

    case Cmd::brightness: s.brightness = step_level(s.brightness, arg, 16); return {ActionKind::brightness_changed, s.brightness};
    case Cmd::timeout: s.screen_timeout_sec = next_timeout(s.screen_timeout_sec); return {ActionKind::timeout_changed, s.screen_timeout_sec};
    case Cmd::volume: s.volume = step_level(s.volume, arg, 0); return {ActionKind::volume_changed, s.volume};
    case Cmd::sound: s.sound_default = !s.sound_default; return {ActionKind::sound_changed, s.sound_default};
    case Cmd::rotate: s.rotation = static_cast<uint8_t>((s.rotation + 1) % 5);   // 4 = follow the sensor
      return {ActionKind::rotation_changed, s.rotation};

    case Cmd::auto_start: s.auto_start_reception = !s.auto_start_reception; return {ActionKind::auto_start_changed, s.auto_start_reception};
    case Cmd::graphics: s.graphics_default = !s.graphics_default; return {ActionKind::graphics_changed, s.graphics_default};
    case Cmd::open_rtl_tcp: show_section(Section::rtl_tcp); return {};
    case Cmd::usb_retry: return {ActionKind::rtl_usb_safe_mode_reset, 0};

    case Cmd::rt_source: s.receiver_source = static_cast<uint8_t>((s.receiver_source + 1) % 3); return {ActionKind::receiver_source_changed, s.receiver_source};
    case Cmd::rt_server:
      open_editor(Edit::remote_server, "REMOTE RTL_TCP SERVER", s.remote_server, sizeof(s.remote_server) - 1, false, "SAVE");
      return {};
    case Cmd::rt_rate: s.rt_rate_cap = static_cast<uint8_t>((s.rt_rate_cap + 1) % 3); return {ActionKind::rtl_rate_cap_changed, s.rt_rate_cap};
    case Cmd::rt_ppm:
      s.rt_ppm = static_cast<int16_t>(std::clamp<int>((s.rt_ppm_set ? s.rt_ppm : 0) + arg, -1000, 1000));
      s.rt_ppm_set = true;
      return {ActionKind::rtl_ppm_changed, s.rt_ppm};
    case Cmd::rt_direct:
      s.rt_direct = static_cast<uint8_t>(s.rt_direct_set ? (s.rt_direct + 1) % 3 : 1);
      s.rt_direct_set = true;
      return {ActionKind::rtl_direct_changed, s.rt_direct};
    case Cmd::rt_offset:
      s.rt_offset_on = s.rt_offset_set ? !s.rt_offset_on : true;
      s.rt_offset_set = true;
      return {ActionKind::rtl_offset_changed, s.rt_offset_on ? 1 : 0};
    case Cmd::rt_keepalive: s.rt_wifi_keep = !s.rt_wifi_keep; return {ActionKind::rtl_wifi_keepalive_changed, s.rt_wifi_keep ? 1 : 0};

    case Cmd::web_console: return {ActionKind::web_console_changed, s.web_console_enabled ? 0 : 1};
    case Cmd::dial_main: return dial_command(true);
    case Cmd::dial_other: return dial_command(false);
    case Cmd::dial_boot: return {ActionKind::orcdial_boot, s.orcdial_boot_connect ? 0 : 1};

    case Cmd::set_clock: start_clock_edit(); return {};
    case Cmd::run_setup: return {ActionKind::run_setup, 0};
    case Cmd::forget_computer:
      g_forget_computer_armed = !g_forget_computer_armed;
      return g_forget_computer_armed ? Action{} : Action{ActionKind::forget_paired_computer, 0};
    case Cmd::clock_field: {
      using clock_settings::Field;
      static constexpr Field kFields[] = {Field::year, Field::month, Field::day, Field::hour, Field::minute};
      g_clock_local = clock_settings::adjust(g_clock_local, kFields[arg / 2], arg % 2 ? 1 : -1);
      g_clock_dirty = true;
      return {};
    }
    case Cmd::clock_offset: step_clock_offset(arg); return {};
    case Cmd::clock_ntp: g_ntp_tapped = true; return {ActionKind::clock_ntp_sync, 0};   // one request per tap
    case Cmd::clock_save: return save_clock();
  }
  return {};
}

int item_at(int x, int y) {
  for (int i = 0; i < g_item_count; ++i)
    if (g_items[i].cmd != Cmd::none && g_items[i].enabled && g_items[i].r.contains(x, y)) return i;
  return -1;
}

Action tap(int x, int y) {
  build();
  const int index = item_at(x, y);
  const Cmd cmd = index < 0 ? Cmd::none : g_items[index].cmd;
  const int arg = index < 0 ? 0 : g_items[index].arg;
  // While FORGET COMPUTER waits for its second tap, any other tap on the page cancels it and does nothing else.
  const bool leaves = cmd == Cmd::close || cmd == Cmd::sections || cmd == Cmd::turn;
  if (g_forget_computer_armed && cmd != Cmd::forget_computer && !leaves) {
    g_forget_computer_armed = false;
    refresh();
    return {};
  }
  if (index < 0) return {};
  if (g_active) {                           // the press shows before any slow work
    g_pressed_item = index;
    g_pressed_ms = millis();
    draw_item(g_items[index], true);
    g_guard[index].invalidate();
  }
  const Action action = run(cmd, arg);
  refresh();
  return action;
}

}  // namespace

void enter(const State& state_value, Section section) {
  close_editor();
  g_state = state_value;
  g_section = section < Section::count ? section : Section::connectivity;
  g_mode = Mode::page;
  g_page = 0;
  g_catalog_cursor = {};
  disarm();
  g_latitude_set = g_longitude_set = state_value.location_configured;
  audio_header::reset(g_audio_control);
  g_active = true;
  draw();
}

void leave() {
  close_editor();
  disarm();
  g_mode = Mode::page;
  g_active = false;
}

void draw() {
  if (!g_active) return;
  draw_header();
  if (g_edit != Edit::none) text_editor::draw();
  else refresh(true);
}

void update(const State& state_value) {
  // Paired or forgotten from elsewhere (serial PAIR) while armed: start over rather than confirm a stale question.
  if (g_state.host_paired != state_value.host_paired) g_forget_computer_armed = false;
  const bool ntp_changed = g_state.ntp_state != state_value.ntp_state;
  if (ntp_changed) g_ntp_tapped = false;
  const bool rtc_flipped = g_state.rtc_valid != state_value.rtc_valid;
  if (g_state.catalog_ready != state_value.catalog_ready || g_state.catalog_busy != state_value.catalog_busy ||
      strcmp(g_state.catalog_date, state_value.catalog_date) != 0 ||
      memcmp(g_state.catalog_packs, state_value.catalog_packs, sizeof(g_state.catalog_packs)) != 0)
    g_catalog_cursor.catalog_changed(state_value.catalog_packs);
  const int32_t battery = g_state.battery_level;
  const bool sound = g_state.sound_default;
  const int32_t latitude = g_state.latitude_e7, longitude = g_state.longitude_e7;
  g_state = state_value;
  if (g_state.location_configured) {
    g_latitude_set = g_longitude_set = true;
  } else {
    if (g_latitude_set) g_state.latitude_e7 = latitude;
    if (g_longitude_set) g_state.longitude_e7 = longitude;
  }
  // Keep the clock editor live: a finished NTP sync or a newly valid RTC refreshes untouched fields.
  if (g_mode == Mode::clock && !g_clock_dirty && ((ntp_changed && g_state.ntp_state == 2) || rtc_flipped)) clock_load_fields();
  if (!g_active) return;
  dashboard_header_update(battery, g_state.battery_level, sound, g_state.sound_default);
  refresh();
}

bool begin_clock_edit() {
  if (!g_active || g_section != Section::system) return false;
  start_clock_edit();
  return true;
}

Action begin_location_method(int method) {
  if (method == 0) return {ActionKind::location_ip_lookup, 0};
  if (method == 1) return run(Cmd::loc_query, 0);
  if (method == 2) return run(Cmd::loc_latitude, 0);
  return {};
}

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return {};
  if (y < kHeaderH) {
    if (audio_header::home_hit(x, y)) return run(Cmd::close, 0);
    if (audio_header::settings_hit(x, y) && (g_mode != Mode::list || g_edit != Edit::none)) {   // back to the section list
      close_editor();
      show(Mode::list);
    }
    return {};
  }
  return g_edit != Edit::none ? handle_editor(x, y) : tap(x, y);
}

bool active() { return g_active; }
const State& state() { return g_state; }
Section section() { return g_section; }

void show_documentation_section(Section section, const State& state_value, bool show_wifi_keyboard) {
  if (section >= Section::count) return;
  enter(state_value, section);
  if (!show_wifi_keyboard) return;
  strlcpy(g_wifi_edit_ssid, "Demo Network", sizeof(g_wifi_edit_ssid));
  open_password_editor();
}

bool take_wifi_credentials(char* ssid, size_t ssid_size, char* password, size_t password_size) {
  if (!g_wifi_request_pending || !ssid || !password || ssid_size == 0 || password_size == 0) return false;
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

// The same rules as the 1280x720 screen, checked without drawing: refresh() and the press highlight need g_active.
bool self_check() {
  if (!valid_coordinate(true, 90.0) || valid_coordinate(true, 90.00001) || !valid_coordinate(false, -180.0) ||
      valid_coordinate(false, -180.00001) || next_timeout(0) != 30 || next_timeout(300) != 0)
    return false;
  char ssid[33]{}, password[64]{}, query[64]{};
  bool ok = queue_wifi_request("SELF-CHECK", "not-a-real-password").kind == ActionKind::connect_wifi &&
            take_wifi_credentials(ssid, sizeof(ssid), password, sizeof(password)) && strcmp(ssid, "SELF-CHECK") == 0 &&
            strcmp(password, "not-a-real-password") == 0 && g_wifi_request_password[0] == '\0' &&
            queue_wifi_request("", "x").kind == ActionKind::none;
  g_location_query[0] = '\0';
  ok = ok && !accept_location_query() && !g_location_request_pending;
  strlcpy(g_location_query, "97401", sizeof(g_location_query));
  ok = ok && accept_location_query() && take_location_query(query, sizeof(query)) && strcmp(query, "97401") == 0;
  g_location_query[0] = '\0';

  ORCSDR_EXT_RAM_OBJECT(State, saved_state);
  saved_state = g_state;
  const Section saved_section = g_section;
  const Mode saved_mode = g_mode;
  const int saved_page = g_page;
  const bool saved_active = g_active;
  g_active = false;
  g_mode = Mode::page;
  const auto routes = [&](Section section, int page, const Rect& r, ActionKind kind) {
    g_section = section;
    g_mode = Mode::page;
    g_page = page;
    return tap(r.cx(), r.cy()).kind == kind;
  };
  const auto c6 = [&](const char* name) { strlcpy(g_state.wifi_c6_update_state, name, sizeof(g_state.wifi_c6_update_state)); };
  g_state.wifi_hosted_update_required = false;
  g_state.wifi_power_enabled = true;
  c6("ready");
  ok = ok && routes(Section::firmware_updates, 0, kFwButton, ActionKind::c6_update_confirm);
  c6("optional");
  ok = ok && routes(Section::firmware_updates, 0, kFwButton, ActionKind::c6_update_confirm);
  c6("current");
  g_state.wifi_c6_image_embedded = true;
  ok = ok && routes(Section::firmware_updates, 0, kFwButton, ActionKind::orcdial_c6_update);
  ok = ok && routes(Section::connectivity, 0, control(kNetBoot, kRtlControls, 0, 1), ActionKind::wifi_start_at_boot_changed);
#if ORCSDR_ORCDIAL
  g_state.orcdial_paired = g_state.orcdial_pairing = g_state.orcdial_connected = g_state.orcdial_verifying = false;
  g_state.orcdial_failure[0] = '\0';
  ok = ok && routes(Section::companion, 1, cell(kDialButtons, 0, 2), ActionKind::orcdial_pair);
#endif
  g_state.rtl_usb_safe_mode = true;
  ok = ok && routes(Section::radio_defaults, 0, kUsbRetry, ActionKind::rtl_usb_safe_mode_reset);
  // Forgetting the paired computer takes two taps, and any other tap cancels.
  g_state.host_paired = true;
  ok = ok && routes(Section::system, 1, kForget, ActionKind::none) && g_forget_computer_armed &&
       routes(Section::system, 1, kRunSetup, ActionKind::none) && !g_forget_computer_armed &&
       routes(Section::system, 1, kForget, ActionKind::none) &&
       routes(Section::system, 1, kForget, ActionKind::forget_paired_computer);
  // The longest page still fits the item table.
  g_mode = Mode::clock;
  build();
  ok = ok && g_item_count < kMaxItems;
  disarm();
  g_state = saved_state;
  g_section = saved_section;
  g_mode = saved_mode;
  g_page = saved_page;
  g_active = saved_active;
  return ok;
}

}  // namespace orcsdr::settings

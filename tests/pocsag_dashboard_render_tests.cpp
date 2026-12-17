// No-flicker regression for the POCSAG dashboard: on a live tick nothing in a changing region may be drawn straight on
// the display (that is what shows as flicker). Cards are composed off screen and copied over; the one exception is the
// codeword strip, whose two fills per bar never touch the same pixel twice.
//
// Build and run: bash tools/test-pocsag-dashboard-render.sh

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <M5Unified.h>

#include "dashboard_audio_control.hpp"
#include "focus_nav.hpp"
#include "freq_keypad.hpp"
#include "pocsag_dashboard.hpp"
#include "pocsag_home_vfo.hpp"
#include "screen_controller.hpp"
#include "text_editor.hpp"

namespace orcsdr::text_editor {
static bool g_stub_active = false;
static char g_stub_val[64] = {};
static Result g_stub_next = Result::none;
void begin(const char*, const char* initial, size_t, bool, const char*) {
  g_stub_active = true;
  std::snprintf(g_stub_val, sizeof(g_stub_val), "%s", initial ? initial : "");
  g_stub_next = Result::none;
}
bool active() { return g_stub_active; }
uint64_t generation() { return 1; }
const char* value() { return g_stub_val; }
void draw() {}
Result handle_touch(int, int) { return g_stub_next; }
keyboard_input::EditAction handle_key(const keyboard_input::Key&) { return keyboard_input::EditAction::none; }
bool masked() { return false; }
void accept_point(int*, int*) {}
void cancel_point(int*, int*) {}
void close() { g_stub_active = false; }
bool self_check() { return true; }
}  // namespace orcsdr::text_editor

namespace orcsdr::audio_header {
void draw_brand(const char*) {}
void draw_battery(int32_t) {}
void draw_home_button() {}
void draw_mute_button(bool) {}
void draw_visualizer_button(bool) {}
void draw_settings_button() {}
bool home_hit(int32_t, int32_t) { return false; }
bool settings_hit(int32_t, int32_t) { return false; }
bool self_check() { return true; }
}
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); std::exit(1); } } while (0)

using namespace orcsdr::pocsag;

namespace {
Snapshot make(uint32_t n) {
  Snapshot s{};
  s.revision = n;
  s.frequency_hz = 152007500;
  s.message_count = 2;
  for (size_t i = 0; i < s.message_count; ++i) {
    DisplayMessage& m = s.messages[i];
    m.capcode = 1000 + static_cast<uint32_t>(i);
    m.timestamp_ms = host::now_ms - 2000;
    std::snprintf(m.text, sizeof(m.text), "PAGE %u", static_cast<unsigned>(n));
    m.text_length = static_cast<uint16_t>(std::strlen(m.text));
    m.baud = 1200;
    m.type = MessageType::alpha;
  }
  s.identity_count = 1;
  s.identities[0].capcode = 1000;
  s.identities[0].hit_count = n;
  s.decoder_stats.messages_decoded = n;
  s.decoder_stats.messages_alpha = n;
  s.decoder_stats.codewords_total = 10 * n;
  s.decoder_stats.codewords_valid = 9 * n;
  s.decoder_stats.in_channel_ratio = 0.01f * static_cast<float>(n % 50);
  s.decoder_stats.soft_symbol_count = 32;
  s.decoder_stats.soft_symbol_write = n % 32;
  s.decoder_stats.soft_samples_total = 64 * n;
  for (size_t i = 0; i < 32; ++i) s.decoder_stats.soft_symbols[i] = (i + n) % 2 ? 0.7f : -0.7f;
  s.decoder_stats.fec_history_count = 5;
  s.decoder_stats.fec_history_write = (5 + n) % Stats::kFecHistoryCapacity;
  return s;
}

// A picture below the header and receiver row that carries `needle`: the change reached the tab's own cards.
bool content_shows(const std::string& needle) {
  for (const auto& p : host::pictures) {
    if (p.y < 158) continue;
    for (const auto& t : p.texts)
      if (t.find(needle) != std::string::npos) return true;
  }
  return false;
}

// A whole label on one of the content cards ("SE" must not match the "CHARSET" heading).
bool content_has(const std::string& value) {
  for (const auto& p : host::pictures) {
    if (p.y < 158) continue;
    for (const auto& t : p.texts)
      if (t == value) return true;
  }
  return false;
}

// The right-hand detail panel (where the forecast card lives), as opposed to the list rows.
bool panel_has(const std::string& value) {
  for (const auto& p : host::pictures) {
    if (p.x < 776 || p.y < 158) continue;
    for (const auto& t : p.texts)
      if (t == value) return true;
  }
  return false;
}

int panel_pictures() {
  int count = 0;
  for (const auto& p : host::pictures) count += p.x >= 776 && p.y >= 158;
  return count;
}

int content_pictures() {
  int count = 0;
  for (const auto& p : host::pictures) count += p.y >= 158;
  return count;
}

// Exactly this text in the picture whose top-left corner is given: the card that owns the value.
bool picture_has(int x, int y, const std::string& value) {
  for (const auto& p : host::pictures) {
    if (p.x != x || p.y != y) continue;
    for (const auto& t : p.texts)
      if (t == value) return true;
  }
  return false;
}

// The codeword strip of the Signal tab.
bool in_strip(const host::Call& c) { return !c.text && c.x >= 452 && c.x + c.w <= 882 && c.y >= 392 && c.y + c.h <= 464; }
}

int main() {
  namespace screens = orcsdr::screens;
  screens::begin_transition(screens::Id::pocsag, 0);
  screens::finish_transition();
  Settings settings;
  settings.frequency_hz = 152007500;
  settings.min_frequency_hz = 24000000;
  settings.max_frequency_hz = 1766000000;
  enter(settings);
  set_live_snapshot(make(1));
  static const char* names[] = {"live", "pages", "channels", "capcodes", "signal"};
  ChannelRow init_rows[2]{};
  init_rows[0].freq_hz = 152007500u;
  init_rows[0].tier = 3;
  init_rows[0].valid = 1;
  init_rows[0].messages = 1;
  set_channel_list(init_rows, 1, 1);
  for (int tab = 0; tab < 5; ++tab) {
    (void)handle_touch((tab * 1280) / 5 + 100, 683);
    host::now_ms += 1500;
    set_live_snapshot(make(2 + tab * 10));
    update();
    for (uint32_t tick = 1; tick <= 4; ++tick) {
      host::now_ms += 1100;
      const uint32_t n = 100 + static_cast<uint32_t>(tab) * 10 + tick;
      if (tab == 2) {
        init_rows[0].messages = n;
        set_channel_list(init_rows, 1, n);
      }
      set_live_snapshot(make(n));
      host::reset();
      update();
      CHECK(host::full_clears == 0);
      CHECK(host::pushes > 0);                                   // the change reached the screen
      // The value each tab has to bring up to date: a page's text, channel count, capcode hit count, or codeword total.
      char value[24];
      if (tab == 0 || tab == 1) std::snprintf(value, sizeof(value), "PAGE %u", static_cast<unsigned>(n));
      else if (tab == 2) std::snprintf(value, sizeof(value), "%u msgs", static_cast<unsigned>(n));
      else std::snprintf(value, sizeof(value), "%u", static_cast<unsigned>(tab == 4 ? 10 * n : n));
      CHECK(content_shows(value));
      for (const auto& c : host::direct) {
        if (tab == 4 && in_strip(c)) continue;
        std::printf("tab %s tick %u: drawn straight on the display: %s '%s' at %d,%d %dx%d\n", names[tab], tick,
                    c.text ? "text" : "shape", c.str.c_str(), c.x, c.y, c.w, c.h);
        return 1;
      }
    }
  }
  // A new revision carrying the same data repaints no card, and animation ticks without new samples paint nothing.
  for (int tab : {1, 2, 4}) {
    (void)handle_touch((tab * 1280) / 5 + 100, 683);
    Snapshot same = make(300);
    set_live_snapshot(same);
    host::now_ms += 1500;
    update();
    for (uint32_t tick = 1; tick <= 4; ++tick) {
      host::now_ms += 1100;
      ++same.revision;
      set_live_snapshot(same);
      host::reset();
      update();
      CHECK(host::full_clears == 0);
      CHECK(content_pictures() == 0);
      CHECK(host::direct.empty());
    }
  }
  // SIGNAL: each new reading repaints on its own, and only when it changes. The charset button does the same.
  {
    (void)handle_touch((4 * 1280) / 5 + 100, 683);
    Snapshot sig = make(560);
    sig.decoder_stats.detected_baud = 1200;
    host::now_ms += 1500;
    set_live_snapshot(sig);
    update();
    const auto step = [&](const char* shown) {
      ++sig.revision;
      host::now_ms += 1100;
      set_live_snapshot(sig);
      host::reset();
      update();
      CHECK(host::full_clears == 0 && content_shows(shown));
      ++sig.revision;
      host::now_ms += 1100;
      set_live_snapshot(sig);
      host::reset();
      update();
      CHECK(host::full_clears == 0 && content_pictures() == 0 && host::direct.empty());
    };
    sig.decoder_stats.frequency_offset_hz = 420.0f;
    step("+400 Hz");
    sig.decoder_stats.frequency_offset_hz = -1310.0f;
    step("-1300 Hz");
    sig.decoder_stats.addresses_dropped = 7;
    step("7");
    // Serial changes repaint the buttons with no new snapshot, as when reception is stopped.
    for (const char* label : {"DE", "SE", "US"}) {
      set_charset(label[0] == 'D' ? 2 : label[0] == 'S' ? 3 : 0);
      host::reset();
      update();
      CHECK(host::full_clears == 0 && content_has(label));
      host::reset();
      update();
      CHECK(content_pictures() == 0 && host::direct.empty());
    }
    set_baud(2400);
    set_polarity(2);
    host::reset();
    update();
    CHECK(content_pictures() > 0 && orcsdr::pocsag::settings().baud_bps == 2400);
    // A charset tap afterwards keeps what serial set.
    CHECK(handle_touch(1200, 608) == Action::settings_changed);
    CHECK(orcsdr::pocsag::settings().baud_bps == 2400 && static_cast<int>(orcsdr::pocsag::settings().polarity_mode) == 2 && orcsdr::pocsag::settings().charset == 1);
    set_baud(0);
    set_polarity(0);
    set_charset(0);
  }
  CHECK(interaction_check());
  // A tap on a Signal row that is still blank on screen selects nothing, even though a newer snapshot has an entry for it.
  {
    (void)handle_touch((4 * 1280) / 5 + 100, 683);
    host::now_ms += 1500;
    set_live_snapshot(make(604));
    update();
    Snapshot grown = make(704);
    grown.message_count = 3;
    grown.messages[2] = grown.messages[0];
    grown.messages[2].capcode = 3333;
    set_live_snapshot(grown);                                    // not painted yet
    host::reset();
    (void)handle_touch(100, 202 + 2 * 44 + 10);                  // the third row of the Signal list
    CHECK(host::pushes == 0 && host::direct.empty());
  }
  // The fifth page of the Signal list, tapped after a newer page has pushed it below the rows, is still the one shown.
  {
    (void)handle_touch((4 * 1280) / 5 + 100, 683);
    Snapshot five = make(800);
    five.message_count = 5;
    for (size_t i = 0; i < five.message_count; ++i) {
      five.messages[i] = five.messages[0];
      five.messages[i].capcode = 4000 + static_cast<uint32_t>(i);
    }
    host::now_ms += 1500;
    set_live_snapshot(five);
    update();
    Snapshot six = five;
    ++six.revision;
    six.message_count = 6;
    for (size_t i = 5; i > 0; --i) six.messages[i] = five.messages[i - 1];
    six.messages[0].capcode = 5000;
    set_live_snapshot(six);
    host::reset();
    (void)handle_touch(100, 202 + 4 * 44 + 10);
    CHECK(content_shows("CAPCODE 4004"));
  }
  // The documentation demo must not stay behind as the live snapshot.
  set_live_snapshot(make(321));
  load_demo_snapshot(152007500);
  enter(settings);
  leave();
  host::reset();
  enter(settings);
  CHECK(host::drew("321"));
  CHECK(!host::drew("STATION 4"));
  // Leaving gives the buffer back; entering again works and repaints the layout once.
  leave();
  host::reset();
  enter(settings);
  set_live_snapshot(make(500));
  CHECK(host::full_clears == 1);
  // An unset or out-of-band Home dial cannot inject a value in the shared keypad.
  for (const uint32_t unavailable : {0u, 7100000u, 2000000000u}) {
    leave();
    settings.home_vfo_frequency_hz = unavailable;
    enter(settings);
    set_live_snapshot(make(501));
    host::reset();
    CHECK(handle_touch(270, 120) == Action::none && keypad_open());
    CHECK(!host::drew("USE HOME VFO"));
    host::reset();
    CHECK(handle_touch(1150, 310) == Action::none && keypad_open());
    CHECK(host::direct.empty() && host::texts.empty());
  }
  leave();
  settings.home_vfo_frequency_hz = 152007501;
  enter(settings);
  auto scanning = make(502);
  scanning.scanning = true;
  set_live_snapshot(scanning);
  CHECK(handle_touch(270, 120) == Action::none && !keypad_open());
  set_live_snapshot(make(503));
  host::reset();
  CHECK(handle_touch(270, 120) == Action::none && keypad_open());
  CHECK(host::drew("USE HOME VFO"));
  const auto focus_count = orcsdr::focus_nav::count();
  orcsdr::focus_nav::focus_at(840, 666);
  // Normal prefill draws exactly the entry; it does not rebuild the keys or focus targets.
  for (int repeat = 0; repeat < 2; ++repeat) {
    host::reset();
    CHECK(handle_touch(1150, 310) == Action::none && keypad_open());
    CHECK(host::full_clears == 0 && host::pictures.empty() && host::direct.size() == 2);
    const auto& fill = host::direct[0];
    CHECK(!fill.text && fill.x == 250 && fill.y == 192 && fill.w == 780 && fill.h == 70);
    CHECK(host::direct[1].text && host::direct[1].str == "152.007501 MHz");
    CHECK(orcsdr::focus_nav::count() == focus_count);
    orcsdr::focus_nav::Rect focused{};
    CHECK(orcsdr::focus_nav::focused(&focused) && focused.x == 650 && focused.y == 630);
    CHECK(orcsdr::pocsag::settings().frequency_hz == 152007500);
  }
  // Force a validation error, then make sure prefill restores only the entry and title.
  int key_x = 0, key_y = 0;
  CHECK(orcsdr::freq_keypad::key_point('\b', &key_x, &key_y));
  for (int i = 0; i < 10; ++i) CHECK(handle_touch(key_x, key_y) == Action::none);
  CHECK(handle_touch(840, 666) == Action::none && keypad_open());
  CHECK(host::drew("USE 24.000"));
  host::reset();
  CHECK(handle_touch(1150, 310) == Action::none && keypad_open());
  CHECK(host::drew("152.007501 MHz") && host::drew("ENTER POCSAG FREQUENCY"));
  CHECK(host::full_clears == 0 && host::pictures.empty() && host::direct.size() == 4);
  CHECK(orcsdr::pocsag::settings().frequency_hz == 152007500);
  CHECK(handle_touch(840, 666) == Action::tune_requested && !keypad_open());
  CHECK(orcsdr::pocsag::settings().frequency_hz == 152007501);
  leave();
  // Storage failure leaves the current Home VFO usable, retries on the next
  // entry even if unchanged, and does not write once it is durably saved.
  HomeVfo vfo;
  vfo.load(152007500);
  unsigned attempts = 0;
  uint32_t attempted_hz = 0;
  bool writes_work = false;
  const auto save = [&](uint32_t hz) {
    ++attempts;
    attempted_hz = hz;
    return writes_work;
  };
  vfo.save_if_changed(save);
  CHECK(attempts == 0);
  vfo.capture(152007501, 24000000, 1766000000);
  CHECK(vfo.frequency_hz() == 152007501 && attempts == 0);
  vfo.save_if_changed(save);
  CHECK(attempts == 1 && attempted_hz == 152007501);
  CHECK(vfo.frequency_hz() == 152007501);
  vfo.capture(152007501, 24000000, 1766000000);
  writes_work = true;
  vfo.save_if_changed(save);
  CHECK(attempts == 2 && attempted_hz == 152007501);
  vfo.save_if_changed(save);
  CHECK(attempts == 2);
  writes_work = false;
  vfo.capture(152007502, 24000000, 1766000000);
  vfo.save_if_changed(save);
  CHECK(attempts == 3 && attempted_hz == 152007502);
  vfo.capture(7100000, 24000000, 1766000000);
  CHECK(vfo.frequency_hz() == 152007502);
  vfo.capture(152007503, 24000000, 1766000000);
  writes_work = true;
  vfo.save_if_changed(save);
  CHECK(attempts == 4 && attempted_hz == 152007503);

  // Local Channels & Multi-pass UI controls (no-flicker + hitboxes)
  {
    enter(settings);
    ChannelRow rows[2]{};
    rows[0].freq_hz = 931137500u;
    rows[0].tier = 3;
    rows[0].passes = 2;
    rows[0].valid = 5;
    rows[0].messages = 1;
    rows[0].peak_dbfs_x10 = -450;
    rows[0].peak_ratio_pct = 58;
    rows[0].in_watchlist = true;
    std::snprintf(rows[0].callsign, sizeof(rows[0].callsign), "KNKP219");
    std::snprintf(rows[0].label, sizeof(rows[0].label), "ARCH WIRELESS");
    rows[1].freq_hz = 152007500u;
    rows[1].tier = 0;
    std::snprintf(rows[1].label, sizeof(rows[1].label), "US VHF default");
    set_channel_list(rows, 2, 1);

    WatchlistChip chips[1]{};
    chips[0].freq_hz = 931137500u;
    chips[0].tier = 4;
    chips[0].ratio_pct = 62;
    std::snprintf(chips[0].callsign, sizeof(chips[0].callsign), "KNKP219");
    set_watchlist_chips(chips, 1, 1);

    Snapshot ch_snap = make(900);
    ch_snap.candidate_count = 2;
    ch_snap.verified_count = 1;
    ch_snap.watchlist_count = 1;
    ch_snap.watchlist_revision = 1;
    std::snprintf(ch_snap.scan_source, sizeof(ch_snap.scan_source), "Local DB + defaults");
    set_live_snapshot(ch_snap);
    host::now_ms += 1500;
    host::reset();
    update();
    CHECK(host::drew("MONITORING LIST (1 / 8 CH)"));
    CHECK(host::drew("SCAN & MONITOR"));

    // Identical watchlist + snapshot revision bump within same second must emit 0 pushes and 0 direct draws
    ch_snap.revision = 9001;
    set_live_snapshot(ch_snap);
    host::now_ms += 100;
    host::reset();
    update();
    CHECK(host::full_clears == 0);
    CHECK(host::pushes == 0);
    CHECK(host::direct.empty());

    // 3-mode switcher on LIVE: 1-CH (852+10, 524+16), WATCH (958+10, 524+16), MULTI (872, 606)
    CHECK(handle_touch(862, 540) == Action::mode_single_requested);
    CHECK(handle_touch(968, 540) == Action::mode_watchlist_requested);
    CHECK(handle_touch(872, 606) == Action::multipass_toggled);

    // Tapping populated watchlist chip 0 at (56, 550) tunes 1-CH to 931.1375 MHz
    CHECK(handle_touch(56, 550) == Action::tune_requested);
    CHECK(orcsdr::pocsag::settings().frequency_hz == 931137500u);

    // Tapping EDIT button at (734, 508) switches to CHANNELS tab
    host::reset();
    CHECK(handle_touch(734, 508) == Action::none);
    CHECK(view() == static_cast<uint8_t>(View::channels));
    CHECK(host::drew("CHANNELS & SCAN"));
    CHECK(handle_touch(100, 683) == Action::none);  // back to LIVE via tab bar

    // Receiver bar: SINGLE mode pill at (80, 128) opens CHANNELS; quick SCAN button at (924, 128) requests scan
    CHECK(host::drew("SINGLE"));
    CHECK(handle_touch(924, 128) == Action::scan_requested);
    host::reset();
    CHECK(handle_touch(80, 128) == Action::none);
    CHECK(view() == static_cast<uint8_t>(View::channels));
    CHECK(host::drew("CHANNELS & SCAN"));
    CHECK(handle_touch(100, 683) == Action::none);  // back to LIVE

    // Open CHANNELS tab via tab bar
    host::reset();
    CHECK(handle_touch((2 * 1280) / 5 + 100, 683) == Action::none);
    CHECK(host::drew("CHANNELS & SCAN"));
    CHECK(host::drew("KNKP219 - ARCH WIRELESS"));

    // Live update tick inside CHANNELS must be flicker-free (0 full clears, 0 direct draws)
    rows[0].messages = 2;
    set_channel_list(rows, 2, 2);
    ch_snap.revision = 901;
    set_live_snapshot(ch_snap);
    host::now_ms += 1100;
    host::reset();
    update();
    CHECK(host::full_clears == 0);
    CHECK(host::direct.empty());
    CHECK(host::pushes > 0);
    CHECK(content_shows("2 msgs"));

    // CHANNELS action bar: SCAN ALL (500..626), BURST 960k (634..770), Dwell (778..906), SAVE SD (914..1030)
    CHECK(handle_touch(550, 180) == Action::scan_requested);
    CHECK(handle_touch(700, 180) == Action::burst_watch_toggled);
    CHECK(handle_touch(840, 180) == Action::dwell_cycled);
    CHECK(handle_touch(960, 180) == Action::save_verified_requested);

    // Scope pill 454/462 UHF (index 3 -> x = 20 + 3*178 + 20 = 574, y = 221) and 931 MHz (index 4 -> x = 752)
    CHECK(handle_touch(574, 221) == Action::scope_changed);
    CHECK(selected_scope() == 3);
    CHECK(handle_touch(752, 221) == Action::scope_changed);
    CHECK(selected_scope() == 4);

    // Star toggle [*] on row 0 (x = 40, y = 302 + 13 = 315)
    CHECK(handle_touch(40, 315) == Action::watchlist_toggled);
    CHECK(toggled_watchlist_hz() == 931137500u);

    // Tap row 0 body (x = 200, y = 315) -> Channel Detail Popup -> RENAME (826, 438) -> text_editor -> channel_renamed
    CHECK(handle_touch(200, 315) == Action::none);
    CHECK(channel_detail_popup_hz() == 931137500u);
    CHECK(handle_touch(826, 438) == Action::none);
    CHECK(orcsdr::text_editor::g_stub_active);
    std::snprintf(orcsdr::text_editor::g_stub_val, sizeof(orcsdr::text_editor::g_stub_val), "County Hospital");
    orcsdr::text_editor::g_stub_next = orcsdr::text_editor::Result::accepted;
    CHECK(handle_touch(100, 100) == Action::channel_renamed);
    CHECK(edited_channel_hz() == 931137500u);
    CHECK(std::strcmp(edited_text(), "County Hospital") == 0);

    // TUNE / LISTEN in popup (270, 438) tunes to 931.1375 MHz
    CHECK(channel_detail_popup_hz() == 931137500u);
    CHECK(handle_touch(270, 438) == Action::tune_requested);
    CHECK(orcsdr::pocsag::settings().frequency_hz == 931137500u);
    leave();
  }

  // CAPCODES tab (index 3): THIS FREQ / ALL FREQS filter, ALIAS / GROUP / WATCH / MUTE / VIEW PAGES -> PAGES filter.
  {
    Settings settings{};
    settings.frequency_hz = 931862500u;
    settings.min_frequency_hz = 24000000;
    settings.max_frequency_hz = 1766000000;
    enter(settings);
    IdentitySummary caps[2]{};
    caps[0].frequency_hz = 931862500u;
    caps[0].capcode = 888111u;
    caps[0].hit_count = 5;
    caps[1].frequency_hz = 152007500u;
    caps[1].capcode = 999222u;
    caps[1].hit_count = 2;
    set_capcode_list(caps, 2, 1);
    Snapshot s = make(10);
    s.frequency_hz = 931862500u;
    set_live_snapshot(s);

    CHECK(handle_touch((3 * 1280) / 5 + 100, 683) == Action::none);  // CAPCODES tab
    CHECK(host::drew("CAPCODES (2)"));
    // Toggle THIS FREQ (x=420..584, y=168..202)
    CHECK(handle_touch(480, 185) == Action::none);
    CHECK(content_shows("CAPCODES (1)"));
    CHECK(handle_touch(480, 185) == Action::none);
    CHECK(content_shows("CAPCODES (2)"));
    // WATCH (x=1040..1236, y=386..426) & MUTE (x=636..826, y=436..476)
    CHECK(handle_touch(1100, 405) == Action::capcode_watch_toggled);
    CHECK(edited_capcode() == 888111u && edited_capcode_freq_hz() == 931862500u);
    CHECK(handle_touch(700, 455) == Action::capcode_mute_toggled);
    // VIEW PAGES (x=838..1236, y=436..476) jumps to PAGES with ID 888111 [X] filter pill
    CHECK(handle_touch(950, 455) == Action::none);
    CHECK(view() == static_cast<uint8_t>(View::pages));
    CHECK(host::drew("ID 888111 [X]"));
    leave();
  }

  // PAGES tab (2nd tab, index 1): 96-page history, 9-row pagination (< PREV / NEXT >), 2-tap CLEAR, and filters.
  {
    Settings settings{};
    settings.frequency_hz = 931862500;
    settings.min_frequency_hz = 24000000;
    settings.max_frequency_hz = 1766000000;
    enter(settings);
    DisplayMessage hist[15]{};
    for (size_t i = 0; i < 15; ++i) {
      hist[i].capcode = 7000 + static_cast<uint32_t>(i);
      hist[i].is_flex = (i % 2 == 0);
      hist[i].baud = hist[i].is_flex ? 3200 : 1200;
      hist[i].type = MessageType::alpha;
      hist[i].vector_type = orcsdr::pager_app::VectorType::flex_alpha;
      if (i % 3 == 0) {
        hist[i].app.transport = orcsdr::pager_app::TransportEncoding::armor64_0x30_lsb;
        hist[i].app.protocol = orcsdr::pager_app::AppProtocol::unknown_opaque;
        hist[i].app.format = orcsdr::pager_app::PayloadFormat::binary_block16;
        hist[i].app.security = orcsdr::pager_app::SecurityClass::opaque_app_data;
        hist[i].app.decoded_bytes = 64;
        hist[i].app.aligned16 = true;
      } else {
        hist[i].app.transport = orcsdr::pager_app::TransportEncoding::text_ascii7;
        hist[i].app.protocol = orcsdr::pager_app::AppProtocol::plain_text;
        hist[i].app.format = orcsdr::pager_app::PayloadFormat::readable_text;
        hist[i].app.security = orcsdr::pager_app::SecurityClass::plain_text;
      }
      std::snprintf(hist[i].text, sizeof(hist[i].text), "HIST %zu", i);
      hist[i].text_length = static_cast<uint16_t>(std::strlen(hist[i].text));
    }
    set_page_history(hist, 15, 42);
    (void)handle_touch((1 * 1280) / 5 + 100, 683);
    CHECK(content_shows("ALL PAGES (15)"));
    CHECK(content_shows("HIST 0"));
    CHECK(content_shows("ARMOR64-LSB / 64B (16B)"));
    // Large NEXT > button (x=614..744, y=578..620) moves to page 2 (row 9)
    (void)handle_touch(670, 599);
    CHECK(content_shows("HIST 9"));
    CHECK(content_shows("PAGE 2 / 2"));
    // Large < PREV button (x=36..166, y=578..620) moves back to page 1
    (void)handle_touch(100, 599);
    CHECK(content_shows("HIST 0"));
    // 6-pill bar: PLAIN (idx 1, x=34+120=154), ENCR (idx 2, x=34+240=274), FLEX (idx 3, x=34+360=394)
    (void)handle_touch(160, 220);
    CHECK(content_shows("ALL PAGES (10)"));
    (void)handle_touch(280, 220);
    CHECK(content_shows("ALL PAGES (5)"));
    (void)handle_touch(400, 220);
    CHECK(content_shows("ALL PAGES (8)"));
    // AUTO: ON/OFF toggle button at (374, 168, 118, 34)
    CHECK(content_shows("AUTO: ON"));
    CHECK(handle_touch(430, 185) == Action::autolog_toggled);
    Snapshot auto_off = make(42);
    auto_off.autolog_enabled = false;
    set_live_snapshot(auto_off);
    host::now_ms += 1100;
    update();
    CHECK(content_shows("AUTO: OFF"));
    // SAVE SD button at (500, 168, 124, 34)
    CHECK(handle_touch(550, 185) == Action::save_pages_requested);
    // 2-tap CLEAR button at (634, 168, 112, 34)
    CHECK(handle_touch(680, 185) == Action::none);
    CHECK(content_shows("CONFIRM?"));
    CHECK(handle_touch(680, 185) == Action::clear_pages_requested);
    Snapshot save_snap = make(43);
    std::snprintf(save_snap.save_status, sizeof(save_snap.save_status), "Saved 15 pages to SD");
    set_live_snapshot(save_snap);
    host::now_ms += 1100;
    update();
    CHECK(content_shows("Saved 15 pages to SD"));
    leave();
  }

  // Tapping a page row on PAGES updates the displayed frequency to match the highlighted page (without retuning).
  {
    Settings settings{};
    settings.frequency_hz = 152007500;
    enter(settings);
    set_live_snapshot(make(50));
    DisplayMessage hist[3]{};
    hist[0].capcode = 8101;
    hist[0].frequency_hz = 931862500u;
    hist[0].is_flex = true;
    hist[0].type = MessageType::alpha;
    std::snprintf(hist[0].text, sizeof(hist[0].text), "PAGE ZERO");
    hist[0].text_length = 9;
    hist[1].capcode = 8102;
    hist[1].frequency_hz = 929612500u;
    hist[1].is_flex = true;
    hist[1].type = MessageType::alpha;
    std::snprintf(hist[1].text, sizeof(hist[1].text), "PAGE ONE");
    hist[1].text_length = 8;
    set_page_history(hist, 2, 50);

    // Switch to PAGES tab (index 1) -> shows row 0 frequency 931.8625 MHz
    CHECK(handle_touch((1 * 1280) / 5 + 100, 683) == Action::none);
    CHECK(content_shows("931.8625 MHz"));

    // Tap row 1 (kPagesRowY0=248, kPagesRowPitch=36 -> row 1 y=284..320) -> updates to 929.6125 MHz, no retune
    CHECK(handle_touch(200, 296) == Action::none);
    CHECK(content_shows("929.6125 MHz"));
    CHECK(content_shows("PAGE ONE"));

    // Live update must preserve highlighted page's frequency on PAGES without direct M5.Display writes
    Snapshot next = make(51);
    next.frequency_hz = 152007500u;
    set_live_snapshot(next);
    host::now_ms += 1100;
    update();
    CHECK(content_shows("929.6125 MHz"));

    // Switching back to LIVE restores the receiver's live frequency
    CHECK(handle_touch(100, 683) == Action::none);
    CHECK(content_shows("152.0075 MHz"));
    leave();
  }

  // Tapping a page row on PAGES pins that exact message even when 10 new pages arrive ahead of it.
  {
    Settings settings{};
    settings.frequency_hz = 152007500;
    enter(settings);
    set_live_snapshot(make(50));
    DisplayMessage hist[12]{};
    hist[0].capcode = 8201;
    hist[0].timestamp_ms = 1000;
    hist[0].frequency_hz = 931862500u;
    hist[0].is_flex = true;
    hist[0].type = MessageType::alpha;
    std::snprintf(hist[0].text, sizeof(hist[0].text), "PINNED PAGE ALPHA");
    hist[0].text_length = 17;
    hist[1].capcode = 8202;
    hist[1].timestamp_ms = 900;
    hist[1].frequency_hz = 929612500u;
    hist[1].is_flex = true;
    hist[1].type = MessageType::alpha;
    std::snprintf(hist[1].text, sizeof(hist[1].text), "OTHER PAGE BETA");
    hist[1].text_length = 15;
    set_page_history(hist, 2, 1);

    // Switch to PAGES tab and tap row 0 -> pins PINNED PAGE ALPHA
    CHECK(handle_touch((1 * 1280) / 5 + 100, 683) == Action::none);
    CHECK(handle_touch(200, 260) == Action::none);
    CHECK(content_shows("PINNED PAGE ALPHA"));
    CHECK(content_shows("931.8625 MHz"));

    // Prepend 10 newer pages ahead of PINNED PAGE ALPHA (now at index 10 -> page 2 / 2)
    DisplayMessage hist2[12]{};
    for (int i = 0; i < 10; ++i) {
      hist2[i].capcode = static_cast<uint32_t>(9000 + i);
      hist2[i].timestamp_ms = static_cast<uint32_t>(2000 + (10 - i) * 10);
      hist2[i].frequency_hz = 929612500u;
      hist2[i].is_flex = true;
      hist2[i].type = MessageType::alpha;
      std::snprintf(hist2[i].text, sizeof(hist2[i].text), "NEW INCOMING %d", 9 - i);
      hist2[i].text_length = static_cast<uint16_t>(std::strlen(hist2[i].text));
    }
    hist2[10] = hist[0];
    hist2[11] = hist[1];
    set_page_history(hist2, 12, 2);
    host::now_ms += 1100;
    update();
    CHECK(content_shows("PINNED PAGE ALPHA"));
    CHECK(content_shows("PAGE 2 / 2"));
    CHECK(content_shows("931.8625 MHz"));

    // < PREV unpins and returns to page 1 (newest message)
    CHECK(handle_touch(100, 599) == Action::none);
    CHECK(content_shows("PAGE 1 / 2"));
    CHECK(content_shows("NEW INCOMING 9"));
    leave();
  }

  // SIGNAL non-blocking popups (Message Details + absorbed Activity) & header (i) 3-page info guide.
  {
    Settings settings{};
    settings.frequency_hz = 931862500;
    settings.min_frequency_hz = 24000000;
    settings.max_frequency_hz = 1766000000;
    enter(settings);
    set_live_snapshot(make(50));
    // Open SIGNAL tab (index 4)
    (void)handle_touch((4 * 1280) / 5 + 100, 683);
    // Tap MESSAGE DETAILS card (x=100, y=500) -> non-blocking FULL MESSAGE DETAILS popup
    host::reset();
    CHECK(handle_touch(100, 500) == Action::none);
    CHECK(content_shows("FULL MESSAGE DETAILS"));
    // Live tick while popup open: trace & lattice still animate via compose, zero direct draws (strip suppressed!)
    host::now_ms += 1100;
    set_live_snapshot(make(51));
    host::reset();
    update();
    CHECK(host::full_clears == 0);
    CHECK(host::direct.empty());
    CHECK(host::pushes > 0);
    // Tap popup to dismiss
    CHECK(handle_touch(400, 500) == Action::none);
    CHECK(!host::drew("FULL MESSAGE DETAILS"));

    // Tap RECENT CODEWORDS card (x=600, y=410) -> live Activity overlay
    host::reset();
    CHECK(handle_touch(600, 410) == Action::none);
    CHECK(content_shows("TOTAL MESSAGES"));
    CHECK(content_shows("MESSAGE TYPE DISTRIBUTION"));
    CHECK(content_shows("TOP CAPCODES"));
    host::now_ms += 1100;
    set_live_snapshot(make(52));
    host::reset();
    update();
    CHECK(host::full_clears == 0);
    CHECK(host::direct.empty());
    CHECK(picture_has(20, 158, "52"));
    // Tap Activity overlay to dismiss
    CHECK(handle_touch(600, 410) == Action::none);

    // Header (i) info button (x=804+10, y=16+10) -> 3-page guide
    host::reset();
    CHECK(handle_touch(814, 26) == Action::none);
    CHECK(host::drew("GUIDE (1/3)"));
    CHECK(handle_touch(350, 595) == Action::none);  // NEXT >
    CHECK(host::drew("GUIDE (2/3)"));
    CHECK(handle_touch(350, 595) == Action::none);  // NEXT >
    CHECK(host::drew("GUIDE (3/3)"));
    host::reset();
    CHECK(handle_touch(1050, 595) == Action::none); // CLOSE
    CHECK(!host::drew("GUIDE (3/3)"));
    leave();
  }

  // CHANNELS filter/sort bar, PAGING ONLY toggle, and non-flicker Channel Detail Popup.
  {
    Settings settings{};
    settings.frequency_hz = 931862500;
    settings.min_frequency_hz = 24000000;
    settings.max_frequency_hz = 1766000000;
    enter(settings);
    Snapshot s = make(60);
    s.paging_only = true;
    set_live_snapshot(s);

    ChannelRow rows[3]{};
    rows[0].freq_hz = 931862500;
    rows[0].badge = 2;  // PLAIN (verified)
    rows[0].protocol_mask = 2;
    rows[0].plain_messages = 4;
    rows[0].peak_ratio_pct = 72;
    std::snprintf(rows[0].callsign, sizeof(rows[0].callsign), "KNKP219");
    std::snprintf(rows[0].label, sizeof(rows[0].label), "Spok Hospital");
    std::snprintf(rows[0].service_code, sizeof(rows[0].service_code), "CD");

    rows[1].freq_hz = 152007500;
    rows[1].badge = 1;  // RF ONLY (active)
    rows[1].peak_ratio_pct = 45;
    std::snprintf(rows[1].label, sizeof(rows[1].label), "EMS Dispatch");
    std::snprintf(rows[1].service_code, sizeof(rows[1].service_code), "PW");

    rows[2].freq_hz = 454375000;
    rows[2].hidden = true;
    std::snprintf(rows[2].label, sizeof(rows[2].label), "Silke Voice");
    std::snprintf(rows[2].service_code, sizeof(rows[2].service_code), "CD");

    set_channel_list(rows, 3, 1);
    set_view(View::channels);
    CHECK(content_shows("931.8625 MHz"));
    CHECK(content_shows("152.0075 MHz"));
    CHECK(content_shows("PLAIN * FLEX"));
    CHECK(content_shows("4 msgs"));
    CHECK(content_shows("BURST 2.3M"));
    CHECK(content_shows("VERIFIED (1)"));
    CHECK(content_shows("HIDDEN (1)"));
    CHECK(content_shows("FCC: PAGING ONLY"));

    // Filter VERIFIED (x=150, y=260) -> row 0 unchanged (not redrawn), row 1 cleared (152.0075 gone)
    host::reset();
    CHECK(handle_touch(150, 260) == Action::none);
    CHECK(content_shows("1 ch (p.1/1)"));
    CHECK(!content_shows("152.0075 MHz"));

    // Filter HIDDEN (x=420, y=260) -> shows Silke Voice
    host::reset();
    CHECK(handle_touch(420, 260) == Action::none);
    CHECK(content_shows("Silke Voice"));

    // Back to ALL (x=60, y=260) and tap PAGING ONLY toggle (x=600, y=260)
    CHECK(handle_touch(60, 260) == Action::none);
    CHECK(handle_touch(600, 260) == Action::paging_only_toggled);

    // Cycle SORT (x=800, y=260)
    CHECK(handle_touch(800, 260) == Action::none);
    CHECK(content_shows("SORT: FREQ"));

    // Tap first channel row (x=300, y=315) -> opens Channel Detail Popup via compose (0 direct draws)
    host::reset();
    CHECK(handle_touch(300, 315) == Action::none);
    CHECK(content_shows("CHANNEL DETAILS"));
    CHECK(channel_detail_popup_hz() != 0);

    // Live tick while Channel Detail Popup open: zero direct draws, popup stays intact
    host::now_ms += 1100;
    Snapshot s2 = make(61);
    set_live_snapshot(s2);
    host::reset();
    update();
    CHECK(host::full_clears == 0);
    CHECK(host::direct.empty());

    // Popup buttons: +WATCHLIST (x=600, y=440), HIDE CHANNEL (x=600, y=500)
    CHECK(handle_touch(600, 440) == Action::watchlist_toggled);
    CHECK(handle_touch(600, 500) == Action::channel_hide_toggled);
    CHECK(channel_detail_popup_hz() == 0);
    leave();
  }

  // PAGES Inspector: raw-payload preservation across decryption, zero-flicker view/profile switching,
  // and expanded popup controls.
  {
    Settings settings{};
    settings.frequency_hz = 931862500;
    enter(settings);

    Snapshot s = make(70);
    s.message_count = 1;
    DisplayMessage& m = s.messages[0];
    m.is_flex = true;
    m.baud = 3200;
    m.type = MessageType::raw;
    m.vector_type = orcsdr::pager_app::VectorType::flex_binary;
    m.decrypted = true;
    m.payload_bit_len = 56;
    std::snprintf(m.text, sizeof(m.text), "DECRYPTED PREVIEW");
    m.text_length = static_cast<uint16_t>(std::strlen(m.text));
    std::snprintf(m.raw_text, sizeof(m.raw_text), "82A093FA967B5C");
    m.raw_text_length = static_cast<uint16_t>(std::strlen(m.raw_text));
    m.flex_binary_header.first = 0x018000u;
    m.flex_binary_header.second = 0x0AA080u;
    m.flex_binary_header.last = 0x018000u;
    m.flex_binary_header.fragment_checksum = orcsdr::flex::Integrity::passed;
    m.flex_binary_header.message_signature = orcsdr::flex::Integrity::passed;
    set_live_snapshot(s);
    set_page_history(&m, 1, 70);
    set_page_filter(0);

    // Switch to PAGES tab (tab index 1)
    CHECK(handle_touch((1 * 1280) / 5 + 100, 683) == Action::none);
    CHECK(view() == static_cast<uint8_t>(View::pages));
    CHECK(content_shows("DECRYPTED PREVIEW"));

    // Switch inspector profile to SHIFT-JIS via public API: must use preserved raw_text, zero direct draws
    host::reset();
    set_inspect_profile(orcsdr::pager_app::InspectProfile::shift_jis_ascii);
    CHECK(host::direct.empty() && host::full_clears == 0);
    CHECK(content_shows("U+3042"));

    // Switch inspector view to HEX and HDR via detail tab bar (y=350)
    host::reset();
    CHECK(handle_touch(790 + 92 + 10, 350) == Action::none);  // HEX tab
    CHECK(host::direct.empty() && host::full_clears == 0);
    CHECK(content_shows("82 A0 93 FA"));

    host::reset();
    CHECK(handle_touch(790 + 3 * 92 + 10, 350) == Action::none);  // HDR tab
    CHECK(host::direct.empty() && host::full_clears == 0);
    CHECK(content_shows("W1:018000"));

    // Reset inspector and open expanded popup by tapping detail header (x=900, y=200)
    reset_inspector();
    host::reset();
    CHECK(handle_touch(900, 200) == Action::none);
    CHECK(content_shows("FULL MESSAGE DETAILS"));
    CHECK(popup_mode() == 1);

    // While Settings owns the display, the serial setters keep their state and draw nothing.
    screens::begin_transition(screens::Id::settings, 1, true);
    screens::finish_transition();
    host::reset();
    set_inspect_view(InspectView::hex);
    set_inspect_profile(orcsdr::pager_app::InspectProfile::shift_jis_ascii);
    reset_inspector();
    CHECK(host::direct.empty() && host::pictures.empty() && host::full_clears == 0);
    CHECK(popup_mode() == 1);
    screens::begin_transition(screens::Id::pocsag, 2);
    screens::finish_transition();

    // Tapping HEX tab inside popup (x=20+20+116+10, y=236+122) stays open
    CHECK(handle_touch(20 + 20 + 116 + 10, 236 + 122) == Action::none);
    CHECK(popup_mode() == 1);
    CHECK(content_shows("82 A0 93 FA"));

    // Tapping CLOSE button (x=840, y=250) closes popup
    CHECK(handle_touch(840, 250) == Action::none);
    CHECK(popup_mode() == 0);

    leave();
  }

  // Weather station page (made-up record): labelled WEATHER, raw text kept in TEXT, forecast lines in APP.
  {
    Settings settings{};
    settings.frequency_hz = 929662500;
    reset_inspector();
    enter(settings);
    Snapshot s = make(71);
    s.message_count = 1;
    DisplayMessage& m = s.messages[0];
    m = DisplayMessage{};
    m.capcode = 1234567;
    m.is_flex = true;
    m.baud = 6400;
    m.type = MessageType::alpha;
    m.vector_type = orcsdr::pager_app::VectorType::flex_alpha;
    std::snprintf(m.text, sizeof(m.text), "~ab=%%PAbadabaebfb!\"#$?SAMPLE TOWN [07]");
    m.text_length = static_cast<uint16_t>(std::strlen(m.text));
    set_live_snapshot(s);
    set_page_history(&m, 1, 71);
    set_page_filter(0);
    CHECK(handle_touch((1 * 1280) / 5 + 100, 683) == Action::none);
    CHECK(content_shows("WEATHER"));
    CHECK(content_shows("WEATHER  SAMPLE TOWN"));   // the list row says what it is...
    CHECK(content_shows("HI 67  LO 62 F"));         // ...and today's high and low
    // A weather page opens on its forecast picture without a tap.
    CHECK(content_shows("Ghost Weather Network (Ambient Devices)"));
    CHECK(content_shows("SAMPLE TOWN"));
    CHECK(content_shows("NOW 45 F"));
    CHECK(content_shows("FRI"));
    CHECK(content_shows("67") && content_shows("62"));
    CHECK(content_shows("75") && content_shows("64"));
    CHECK(!content_shows("~ab=%PA"));

    // TEXT shows the raw page; the choice sticks until RST.
    host::reset();
    CHECK(handle_touch(790 + 10, 350) == Action::none);   // TEXT tab
    CHECK(host::direct.empty() && host::full_clears == 0);
    CHECK(content_shows("~ab=%PA"));
    CHECK(content_shows("Raw weather page (tap APP for forecast)"));
    CHECK(!content_shows("Ghost Weather Network (Ambient Devices)"));

    host::reset();
    CHECK(handle_touch(790 + 4 * 92 + 10, 350) == Action::none);  // APP tab
    CHECK(host::direct.empty() && host::full_clears == 0);
    CHECK(content_shows("Ghost Weather Network (Ambient Devices)"));

    // New forecasts arrive: the changed values show, nothing clears the screen, an unchanged tick repaints nothing new,
    // and a long town is clipped without losing the temperatures.
    static const char* const kTowns[3] = {"SAMPLE TOWN", "SAMPLE TOWN", "ABCDEFGHIJ ABCDEFGHIJ ABCDEFGHIJ ABCDEFGH"};
    std::string shapes_seen[3];
    for (int round = 0; round < 3; ++round) {
      const char hi = static_cast<char>('c' + round);   // 69, 71, 73 F
      static const char kFirstCondition[3] = {'!', '\'', '$'};   // clear, rain, overcast: today's icon changes too
      std::snprintf(m.text, sizeof(m.text), "~ab=%%PA%cadabaebfb%c\"#$?%s [07]", hi, kFirstCondition[round], kTowns[round]);
      m.text_length = static_cast<uint16_t>(std::strlen(m.text));
      m.timestamp_ms = static_cast<uint32_t>(5000 * (round + 1));   // a new page, as on the air
      s.revision += 1;
      set_live_snapshot(s);
      set_page_history(&m, 1, static_cast<uint32_t>(80 + round));
      host::now_ms += 1100;
      host::reset();
      update();
      CHECK(host::full_clears == 0);
      CHECK(panel_has(std::to_string(69 + 2 * round)));   // the forecast card itself repainted with the new high
      CHECK(panel_has("62"));
      shapes_seen[round] = host::shapes;   // the icons are lines and circles, not text
      CHECK(!shapes_seen[round].empty());
      CHECK(content_shows("HI " + std::to_string(69 + 2 * round) + "  LO 62 F"));   // and so did the list row
      host::now_ms += 1100;
      host::reset();
      update();   // unchanged: nothing is repainted
      CHECK(host::full_clears == 0);
      CHECK(panel_pictures() == 0);
      CHECK(host::shapes.empty());
    }
    // Only today's condition changed between these pages (clear, rain, overcast), so the icon shapes must differ.
    CHECK(shapes_seen[0] != shapes_seen[1] && shapes_seen[1] != shapes_seen[2] && shapes_seen[0] != shapes_seen[2]);

    // An explicit TEXT choice survives updates and leaving and re-entering the screen.
    CHECK(handle_touch(790 + 10, 350) == Action::none);   // TEXT tab
    host::reset();
    update();
    CHECK(host::full_clears == 0 && !content_shows("Ghost Weather Network"));
    // A newer forecast arrives while TEXT is selected: the raw text updates and the forecast card does not come back.
    std::snprintf(m.text, sizeof(m.text), "~ab=%%PAfadabaebfb!\"#$?SAMPLE TOWN [07]");
    m.text_length = static_cast<uint16_t>(std::strlen(m.text));
    m.timestamp_ms = 20000;
    s.revision += 1;
    set_live_snapshot(s);
    set_page_history(&m, 1, 85);
    host::now_ms += 1100;
    host::reset();
    update();
    CHECK(host::full_clears == 0);
    CHECK(content_shows("~ab=%PAf") && !content_shows("Ghost Weather Network") && !panel_has("NOW"));
    leave();
    enter(settings);
    set_live_snapshot(s);
    set_page_history(&m, 1, 90);
    CHECK(handle_touch((1 * 1280) / 5 + 100, 683) == Action::none);
    CHECK(content_shows("~ab=%PA") && !content_shows("Ghost Weather Network"));
    reset_inspector();

    // The same text on a POCSAG page is just an alphanumeric page.
    m.is_flex = false;
    set_live_snapshot(s);
    set_page_history(&m, 1, 73);
    host::reset();
    reset_inspector();
    CHECK(!content_shows("Ghost Weather Network"));
    CHECK(!content_shows("WEATHER"));
    CHECK(content_shows("~ab=%PA"));
    m.is_flex = true;

    // A page with decode errors is not read as weather.
    m.uncorrectable_words = 1;
    set_live_snapshot(s);
    set_page_history(&m, 1, 72);
    host::reset();
    reset_inspector();
    CHECK(!content_shows("Ghost Weather Network"));
    CHECK(content_shows("~ab=%PA"));
    leave();
  }

  std::puts("pocsag dashboard render and Home VFO save tests passed");
  return 0;
}

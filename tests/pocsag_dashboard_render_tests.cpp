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
#include "freq_keypad.hpp"
#include "pocsag_dashboard.hpp"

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
namespace orcsdr::freq_keypad {
void draw(int, uint16_t, const char*, const char*, const char*, const char*) {}
void show_title(const char*, uint16_t) {}
Result handle_touch(int32_t, int32_t, char*, size_t) { return Result::none; }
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

int content_pictures() {
  int count = 0;
  for (const auto& p : host::pictures) count += p.y >= 158;
  return count;
}

// The codeword strip of the Signal tab.
bool in_strip(const host::Call& c) { return !c.text && c.x >= 452 && c.x + c.w <= 882 && c.y >= 392 && c.y + c.h <= 464; }
}

int main() {
  Settings settings;
  settings.frequency_hz = 152007500;
  settings.min_frequency_hz = 24000000;
  settings.max_frequency_hz = 1766000000;
  enter(settings);
  set_live_snapshot(make(1));
  static const char* names[] = {"live", "ids", "signal", "activity", "session"};
  for (int tab = 0; tab < 5; ++tab) {
    (void)handle_touch(tab * 256 + 100, 683);
    host::now_ms += 1500;
    set_live_snapshot(make(2 + tab * 10));
    update();
    for (uint32_t tick = 1; tick <= 4; ++tick) {
      host::now_ms += 1100;
      const uint32_t n = 100 + static_cast<uint32_t>(tab) * 10 + tick;
      set_live_snapshot(make(n));
      host::reset();
      update();
      CHECK(host::full_clears == 0);
      CHECK(host::pushes > 0);                                   // the change reached the screen
      // The value each tab has to bring up to date: a page's text, a hit count, the codeword or message totals.
      char value[24];
      if (tab == 0 || tab == 4) std::snprintf(value, sizeof(value), "PAGE %u", static_cast<unsigned>(n));
      else std::snprintf(value, sizeof(value), "%u", static_cast<unsigned>(tab == 2 ? 10 * n : n));
      CHECK(content_shows(value));
      for (const auto& c : host::direct) {
        if (tab == 2 && in_strip(c)) continue;
        std::printf("tab %s tick %u: drawn straight on the display: %s '%s' at %d,%d %dx%d\n", names[tab], tick,
                    c.text ? "text" : "shape", c.str.c_str(), c.x, c.y, c.w, c.h);
        return 1;
      }
    }
  }
  // A new revision carrying the same data repaints no card, and animation ticks without new samples paint nothing.
  for (int tab : {2, 3, 4}) {
    (void)handle_touch(tab * 256 + 100, 683);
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
  CHECK(interaction_check());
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
  std::puts("pocsag dashboard render tests passed");
  return 0;
}

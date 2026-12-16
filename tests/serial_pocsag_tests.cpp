// Host test for the RTL_POCSAG command family (serial_pocsag.cpp). The expected replies are the strings the
// dispatcher in main.cpp used before the family moved.
// Build from the repository root with g++ -std=c++17 -Wall -Wextra -Werror -Iapps/orcsdr-tab5/ui:
// tests/serial_pocsag_tests.cpp and apps/orcsdr-tab5/ui/serial_pocsag.cpp
#include "serial_pocsag.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace orcsdr::serial_pocsag;

namespace {

int failures = 0;
#define CHECK(condition) \
  do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

// Every write and every device action is recorded in one list, in the order it happened, so the test pins both how
// the reply is split into writes and that the action comes before the reply:
// "W:" is one verbatim write (it carries its own '\n'), "L:" is a line written through println, "C:" is a hook call.
std::vector<std::string> g_log;
bool g_on_band = true;
uint32_t g_clamp_to = 0;   // 0: tune() returns what it was given

Hooks make_hooks() {
  Hooks hooks;
  hooks.write = [](const char* text) { g_log.push_back(std::string("W:") + text); };
  hooks.write_line = [](const char* text) { g_log.push_back(std::string("L:") + text); };
  hooks.print_status = [] { g_log.push_back("C:status"); };
  hooks.on_pocsag_band = []() -> bool { return g_on_band; };
  hooks.request_scan = [] { g_log.push_back("C:scan"); };
  hooks.request_scan_stop = [] { g_log.push_back("C:scan_stop"); };
  hooks.set_baud = [](uint16_t baud) { g_log.push_back("C:baud " + std::to_string(baud)); };
  hooks.set_polarity = [](uint8_t mode) { g_log.push_back("C:polarity " + std::to_string(mode)); };
  hooks.set_charset = [](const char* name, bool* saved) -> const char* {
    g_log.push_back(std::string("C:charset ") + name);
    *saved = std::string(name) != "german";
    if (std::string(name) == "german") return "GERMAN";
    return std::string(name) == "french" ? "FRENCH" : nullptr;
  };
  hooks.print_messages = [] { g_log.push_back("C:messages"); };
  hooks.tune = [](uint32_t hz) -> uint32_t {
    g_log.push_back("C:tune " + std::to_string(hz));
    return g_clamp_to != 0 ? g_clamp_to : hz;
  };
  hooks.set_mode = [](uint8_t m) { g_log.push_back("C:mode " + std::to_string(m)); };
  hooks.set_dwell = [](uint8_t d) { g_log.push_back("C:dwell " + std::to_string(d)); };
  hooks.set_scope = [](uint8_t s) -> size_t { g_log.push_back("C:scope " + std::to_string(s)); return 40; };
  hooks.print_channels = [] { g_log.push_back("C:channels"); };
  hooks.rename_channel = [](uint32_t hz, const char* lbl) -> bool {
    g_log.push_back("C:rename " + std::to_string(hz) + " " + lbl);
    return true;
  };
  hooks.watchlist_toggle = [](uint32_t hz) -> int {
    g_log.push_back("C:wl_toggle " + std::to_string(hz));
    return 1;
  };
  hooks.print_watchlist = [] { g_log.push_back("C:wl_list"); };
  hooks.save_channels = []() -> uint16_t { g_log.push_back("C:save_ch"); return 3; };
  hooks.print_capcodes = [](bool tf) { g_log.push_back(std::string("C:capcodes ") + (tf ? "1" : "0")); };
  hooks.set_capcode_alias = [](uint32_t hz, uint32_t cap, const char* a) -> bool {
    g_log.push_back("C:cap_alias " + std::to_string(hz) + " " + std::to_string(cap) + " " + a);
    return cap == 1234;
  };
  hooks.set_capcode_group = [](uint32_t hz, uint32_t cap, const char* g) -> bool {
    g_log.push_back("C:cap_group " + std::to_string(hz) + " " + std::to_string(cap) + " " + g);
    return cap == 1234;
  };
  hooks.set_capcode_watch = [](uint32_t hz, uint32_t cap, bool w) -> bool {
    g_log.push_back("C:cap_watch " + std::to_string(hz) + " " + std::to_string(cap) + " " + (w ? "1" : "0"));
    return cap == 1234;
  };
  hooks.set_capcode_mute = [](uint32_t hz, uint32_t cap, bool m) -> bool {
    g_log.push_back("C:cap_mute " + std::to_string(hz) + " " + std::to_string(cap) + " " + (m ? "1" : "0"));
    return cap == 1234;
  };
  hooks.save_pages = [] { g_log.push_back("C:save_pages"); };
  hooks.clear_pages = [] { g_log.push_back("C:clear_pages"); };
  hooks.set_view = [](uint8_t v) { g_log.push_back("C:view " + std::to_string(v)); };
  hooks.set_info = [](bool o, uint8_t p) { g_log.push_back("C:info " + std::to_string(o ? 1 : 0) + " " + std::to_string(p)); };
  hooks.set_popup = [](uint8_t p) { g_log.push_back("C:popup " + std::to_string(p)); };
  hooks.set_channel_filter = [](uint8_t f) { g_log.push_back("C:ch_filter " + std::to_string(f)); };
  hooks.set_channel_sort = [](uint8_t s) { g_log.push_back("C:ch_sort " + std::to_string(s)); };
  hooks.set_paging_only = [](bool p) -> size_t {
    g_log.push_back(std::string("C:paging_only ") + (p ? "1" : "0"));
    return 14;
  };
  hooks.hide_channel = [](uint32_t hz, bool h) -> bool {
    g_log.push_back("C:hide_ch " + std::to_string(hz) + " " + (h ? "1" : "0"));
    return hz == 454375000u;
  };
  hooks.set_channel_notes = [](uint32_t hz, const char* n) -> bool {
    g_log.push_back("C:ch_notes " + std::to_string(hz) + " " + n);
    return hz == 931862500u;
  };
  hooks.open_channel_detail = [](uint32_t hz) -> bool {
    g_log.push_back("C:ch_detail " + std::to_string(hz));
    return hz == 0 || hz == 931862500u;
  };
  hooks.print_appstats = []() { g_log.push_back("C:appstats"); };
  hooks.set_page_filter = [](uint8_t f) { g_log.push_back("C:page_filter " + std::to_string(f)); };
  hooks.select_page = [](size_t idx) -> bool {
    g_log.push_back("C:page_select " + std::to_string(idx));
    return idx < 5u;
  };
  hooks.set_page_view = [](uint8_t v) { g_log.push_back("C:page_view " + std::to_string(v)); };
  hooks.set_page_profile = [](const char* prof, const char** canon) -> bool {
    g_log.push_back(std::string("C:page_prof ") + (prof ? prof : ""));
    if (prof && std::string(prof) == "SHIFT-JIS") {
      if (canon) *canon = "SHIFT-JIS";
      return true;
    }
    return false;
  };
  hooks.reset_page_inspector = []() { g_log.push_back("C:page_reset"); };
  hooks.inspect_page = [](size_t idx, const char* prof) -> bool {
    g_log.push_back("C:page_inspect " + std::to_string(idx) + " " + (prof ? prof : "-"));
    return idx == 0;
  };
  hooks.print_autolog_status = []() { g_log.push_back("C:autolog_status"); };
  hooks.set_autolog_enabled = [](bool en) { g_log.push_back(std::string("C:autolog_en ") + (en ? "1" : "0")); return true; };
  hooks.set_autolog_batch = [](uint8_t b) { g_log.push_back("C:autolog_batch " + std::to_string(b)); return b != 26; };
  hooks.flush_autolog = []() -> bool {
    g_log.push_back("C:autolog_flush");
    return true;
  };
  hooks.print_burst_rate_status = []() { g_log.push_back("C:burst_rate_status"); };
  hooks.set_burst_rate = [](uint32_t r) { g_log.push_back("C:burst_rate " + std::to_string(r)); };
  return hooks;
}

void expect(int line, const std::vector<std::string>& expected) {
  if (g_log != expected) {
    ++failures;
    std::printf("FAIL line %d output:\n", line);
    for (size_t i = 0; i < g_log.size() || i < expected.size(); ++i) {
      std::printf("  got:  [%s]  want: [%s]\n", i < g_log.size() ? g_log[i].c_str() : "<nothing>",
                  i < expected.size() ? expected[i].c_str() : "<nothing>");
    }
  }
  g_log.clear();
}
#define EXPECT(...) expect(__LINE__, __VA_ARGS__)

}  // namespace

int main() {
  const Hooks hooks = make_hooks();

  // STATUS and APPSTATS need no authentication (aggregate counters only).
  CHECK(handle_command("RTL_POCSAG STATUS", false, hooks));
  EXPECT({"C:status"});
  CHECK(handle_command("RTL_POCSAG STATUS", true, hooks));
  EXPECT({"C:status"});
  CHECK(handle_command("RTL_POCSAG_APPSTATS", false, hooks));
  EXPECT({"C:appstats"});
  CHECK(handle_command("RTL_POCSAG_PAGE_FILTER OPAQ", true, hooks));
  EXPECT({"C:page_filter 2", "W:RTL_POCSAG_PAGE_FILTER_OK filter=OPAQ\n"});
  CHECK(handle_command("RTL_POCSAG_PAGE_SELECT 2", true, hooks));
  EXPECT({"C:page_select 2", "W:RTL_POCSAG_PAGE_SELECT_OK index=2\n"});
  CHECK(handle_command("RTL_POCSAG_PAGE_SELECT 99", true, hooks));
  EXPECT({"C:page_select 99", "L:RTL_POCSAG_PAGE_SELECT_INVALID out_of_range"});

  // Every other route has `authenticated` in its condition: without it the line is not this family's, nothing is
  // printed and nothing is done, so the rest of the dispatcher still sees the line.
  for (const char* line : {"RTL_POCSAG MESSAGES", "RTL_POCSAG_SCAN", "RTL_POCSAG_SCAN_STOP", "RTL_POCSAG_SET_BAUD 1200", "RTL_POCSAG_SET_BAUD x",
                           "RTL_POCSAG_SET_POLARITY AUTO", "RTL_POCSAG_SET_POLARITY x", "RTL_POCSAG_TUNE 152240000",
                           "RTL_POCSAG_TUNE x"}) {
    CHECK(!handle_command(line, false, hooks));
    CHECK(g_log.empty());
    g_log.clear();
  }

  // MESSAGES carries page content, so it needs authentication.
  CHECK(handle_command("RTL_POCSAG MESSAGES", true, hooks));
  EXPECT({"C:messages"});

  // SCAN: only on the POCSAG band.
  g_on_band = false;
  CHECK(handle_command("RTL_POCSAG_SCAN", true, hooks));
  EXPECT({"L:RTL_POCSAG_SCAN_INVALID POCSAG band only"});
  g_on_band = true;
  CHECK(handle_command("RTL_POCSAG_SCAN", true, hooks));
  EXPECT({"C:scan", "L:RTL_POCSAG_SCAN_QUEUED"});

  // SCAN_STOP does not look at the band.
  g_on_band = false;
  CHECK(handle_command("RTL_POCSAG_SCAN_STOP", true, hooks));
  EXPECT({"C:scan_stop", "L:RTL_POCSAG_SCAN_STOP_QUEUED"});
  g_on_band = true;

  // SET_BAUD: AUTO in any case (always echoed as AUTO), the three rates exactly as typed.
  CHECK(handle_command("RTL_POCSAG_SET_BAUD AUTO", true, hooks));
  EXPECT({"C:baud 0", "W:RTL_POCSAG_SET_BAUD_OK baud=AUTO\n"});
  CHECK(handle_command("RTL_POCSAG_SET_BAUD auto", true, hooks));
  EXPECT({"C:baud 0", "W:RTL_POCSAG_SET_BAUD_OK baud=AUTO\n"});
  CHECK(handle_command("RTL_POCSAG_SET_BAUD 512", true, hooks));
  EXPECT({"C:baud 512", "W:RTL_POCSAG_SET_BAUD_OK baud=512\n"});
  CHECK(handle_command("RTL_POCSAG_SET_BAUD 1200", true, hooks));
  EXPECT({"C:baud 1200", "W:RTL_POCSAG_SET_BAUD_OK baud=1200\n"});
  CHECK(handle_command("RTL_POCSAG_SET_BAUD 2400", true, hooks));
  EXPECT({"C:baud 2400", "W:RTL_POCSAG_SET_BAUD_OK baud=2400\n"});
  for (const char* bad : {"RTL_POCSAG_SET_BAUD ", "RTL_POCSAG_SET_BAUD 0", "RTL_POCSAG_SET_BAUD 600",
                          "RTL_POCSAG_SET_BAUD 1200 ", "RTL_POCSAG_SET_BAUD  1200", "RTL_POCSAG_SET_BAUD 01200",
                          "RTL_POCSAG_SET_BAUD AUTOX"}) {
    CHECK(handle_command(bad, true, hooks));
    EXPECT({"L:RTL_POCSAG_SET_BAUD_INVALID use AUTO|512|1200|2400"});
  }

  // SET_POLARITY: three words in any case, echoed in capitals.
  CHECK(handle_command("RTL_POCSAG_SET_POLARITY AUTO", true, hooks));
  EXPECT({"C:polarity 0", "W:RTL_POCSAG_SET_POLARITY_OK polarity=AUTO\n"});
  CHECK(handle_command("RTL_POCSAG_SET_POLARITY normal", true, hooks));
  EXPECT({"C:polarity 1", "W:RTL_POCSAG_SET_POLARITY_OK polarity=NORMAL\n"});
  CHECK(handle_command("RTL_POCSAG_SET_POLARITY Inverted", true, hooks));
  EXPECT({"C:polarity 2", "W:RTL_POCSAG_SET_POLARITY_OK polarity=INVERTED\n"});
  for (const char* bad : {"RTL_POCSAG_SET_POLARITY ", "RTL_POCSAG_SET_POLARITY 1", "RTL_POCSAG_SET_POLARITY NORMAL ",
                          "RTL_POCSAG_SET_POLARITY INVERT"}) {
    CHECK(handle_command(bad, true, hooks));
    EXPECT({"L:RTL_POCSAG_SET_POLARITY_INVALID use AUTO|NORMAL|INVERTED"});
  }

  // TUNE: a decimal number that is not zero; the reply shows the clamped frequency, not the one asked for.
  CHECK(handle_command("RTL_POCSAG_TUNE 152240000", true, hooks));
  EXPECT({"C:tune 152240000", "W:RTL_POCSAG_TUNE_OK frequency_hz=152240000\n"});
  g_clamp_to = 137000000;
  CHECK(handle_command("RTL_POCSAG_TUNE 5", true, hooks));
  EXPECT({"C:tune 5", "W:RTL_POCSAG_TUNE_OK frequency_hz=137000000\n"});
  g_clamp_to = 0;
  // strtoul rules are kept: leading spaces and trailing text are accepted.
  CHECK(handle_command("RTL_POCSAG_TUNE  929612500 Hz", true, hooks));
  EXPECT({"C:tune 929612500", "W:RTL_POCSAG_TUNE_OK frequency_hz=929612500\n"});
  for (const char* bad : {"RTL_POCSAG_TUNE ", "RTL_POCSAG_TUNE 0", "RTL_POCSAG_TUNE x", "RTL_POCSAG_TUNE 000",
                          "RTL_POCSAG_TUNE MHz"}) {
    CHECK(handle_command(bad, true, hooks));
    EXPECT({"L:RTL_POCSAG_TUNE_INVALID usage: RTL_POCSAG_TUNE <HZ>"});
  }

  CHECK(handle_command("RTL_POCSAG_SET_CHARSET french", true, hooks));
  EXPECT({"C:charset french", "W:RTL_POCSAG_SET_CHARSET_OK charset=FRENCH\n"});
  CHECK(handle_command("RTL_POCSAG_SET_CHARSET klingon", true, hooks));
  EXPECT({"C:charset klingon", "L:RTL_POCSAG_SET_CHARSET_INVALID use ASCII|FRENCH|GERMAN|SWEDISH|DANISH"});
  CHECK(!handle_command("RTL_POCSAG_SET_CHARSET french", false, hooks));
  CHECK(handle_command("RTL_POCSAG_SET_CHARSET german", true, hooks));
  EXPECT({"C:charset german", "W:RTL_POCSAG_SET_CHARSET_NOT_SAVED charset=GERMAN\n"});
  CHECK(handle_command("RTL_POCSAG_SET_CHARSET ", true, hooks));
  EXPECT({"C:charset ", "L:RTL_POCSAG_SET_CHARSET_INVALID use ASCII|FRENCH|GERMAN|SWEDISH|DANISH"});
  for (const char* near : {"RTL_POCSAG_SET_CHARSET", "RTL_POCSAG_SET_CHARSETXfrench"}) {
    CHECK(!handle_command(near, true, hooks));
    EXPECT({});
  }

  // Anything else is left to the dispatcher: exact matches stay exact, the prefixes need their trailing space.
  for (const char* other : {"RTL_POCSAG", "RTL_POCSAG ", "RTL_POCSAG STATUS ", "RTL_POCSAG STATUSX", "RTL_POCSAG_STATUS",
                            "rtl_pocsag status", "RTL_POCSAG_SCAN ", "RTL_POCSAG_SCAN_STOP ", "RTL_POCSAG_SCAN_START",
                            "RTL_POCSAG_SET_BAUD", "RTL_POCSAG_SET_POLARITY", "RTL_POCSAG_TUNE", "RTL_POCSAG_TUNE_152240000",
                            "RTL_PRESET_LIST", "RTL_PRESET_SCAN", ""}) {
    CHECK(!handle_command(other, true, hooks));
    CHECK(!handle_command(other, false, hooks));
  }
  CHECK(g_log.empty());

  {  // page text: the escape's own delimiter is escaped too, and a character is never cut in half
    char out[64];
    const size_t written = escape_text("a<22>\"\\\n", 8, out, sizeof(out));
    CHECK(written == std::string(out).size());
    CHECK(std::string(out) == "a<3c>22><22><5c><0a>");
    char tiny[6];
    CHECK(escape_text("ab\n", 3, tiny, sizeof(tiny)) == 2 && std::string(tiny) == "ab");
  }

  // New Milestone 1 & 2 serial routes: silent fall-through when unauthenticated.
  for (const char* line : {"RTL_POCSAG_MODE BURST", "RTL_POCSAG_SET_DWELL DEEP", "RTL_POCSAG_SCOPE 931",
                           "RTL_POCSAG_CHANNELS", "RTL_POCSAG_RENAME_CHANNEL 931862500 Hosp",
                           "RTL_POCSAG_WATCHLIST LIST", "RTL_POCSAG_SAVE_CHANNELS", "RTL_POCSAG_CAPCODES",
                           "RTL_POCSAG_CAPCODE_ALIAS 931862500 1234 A", "RTL_POCSAG_CLEAR_PAGES",
                           "RTL_POCSAG_VIEW CHANNELS", "RTL_POCSAG_INFO OPEN", "RTL_POCSAG_POPUP ACTIVITY"}) {
    CHECK(!handle_command(line, false, hooks));
    CHECK(g_log.empty());
    g_log.clear();
  }

  CHECK(handle_command("RTL_POCSAG_MODE burst", true, hooks));
  EXPECT({"C:mode 3", "W:RTL_POCSAG_MODE_OK mode=BURST\n"});
  CHECK(handle_command("RTL_POCSAG_MODE bad", true, hooks));
  EXPECT({"L:RTL_POCSAG_MODE_INVALID use SINGLE|WATCH|SCAN|BURST"});

  CHECK(handle_command("RTL_POCSAG_SET_DWELL ext", true, hooks));
  EXPECT({"C:dwell 3", "W:RTL_POCSAG_SET_DWELL_OK dwell=EXT dwell_ms=1800000\n"});
  CHECK(handle_command("RTL_POCSAG_SET_DWELL nope", true, hooks));
  EXPECT({"L:RTL_POCSAG_SET_DWELL_INVALID use FAST|PAT|DEEP|EXT"});

  CHECK(handle_command("RTL_POCSAG_SCOPE 931", true, hooks));
  EXPECT({"C:scope 4", "W:RTL_POCSAG_SCOPE_OK scope=931 count=40\n"});
  CHECK(handle_command("RTL_POCSAG_CHANNELS", true, hooks));
  EXPECT({"C:channels"});
  CHECK(handle_command("RTL_POCSAG_RENAME_CHANNEL 931862500 Spok Hosp", true, hooks));
  EXPECT({"C:rename 931862500 Spok Hosp", "W:RTL_POCSAG_RENAME_CHANNEL_OK freq_hz=931862500 label=\"Spok Hosp\"\n"});

  CHECK(handle_command("RTL_POCSAG_WATCHLIST LIST", true, hooks));
  EXPECT({"C:wl_list"});
  CHECK(handle_command("RTL_POCSAG_WATCHLIST TOGGLE 931862500", true, hooks));
  EXPECT({"C:wl_toggle 931862500", "W:RTL_POCSAG_WATCHLIST_OK freq_hz=931862500 count=1\n"});
  CHECK(handle_command("RTL_POCSAG_SAVE_CHANNELS", true, hooks));
  EXPECT({"C:save_ch", "W:RTL_POCSAG_SAVE_CHANNELS_OK verified=3\n"});

  CHECK(handle_command("RTL_POCSAG_CAPCODES THIS_FREQ", true, hooks));
  EXPECT({"C:capcodes 1"});
  CHECK(handle_command("RTL_POCSAG_CAPCODE_ALIAS 931862500 1234 Med", true, hooks));
  EXPECT({"C:cap_alias 931862500 1234 Med", "L:RTL_POCSAG_CAPCODE_OK"});
  CHECK(handle_command("RTL_POCSAG_CAPCODE_ALIAS 931862500 9999 Med", true, hooks));
  EXPECT({"C:cap_alias 931862500 9999 Med", "L:RTL_POCSAG_CAPCODE_NOT_FOUND"});
  CHECK(handle_command("RTL_POCSAG_CAPCODE_WATCH 931862500 1234 1", true, hooks));
  EXPECT({"C:cap_watch 931862500 1234 1", "L:RTL_POCSAG_CAPCODE_OK"});
  CHECK(handle_command("RTL_POCSAG_CAPCODE_MUTE 931862500 1234 1", true, hooks));
  EXPECT({"C:cap_mute 931862500 1234 1", "L:RTL_POCSAG_CAPCODE_OK"});

  CHECK(handle_command("RTL_POCSAG_SAVE_PAGES", true, hooks));
  EXPECT({"C:save_pages", "L:RTL_POCSAG_SAVE_PAGES_OK"});
  CHECK(handle_command("RTL_POCSAG_CLEAR_PAGES", true, hooks));
  EXPECT({"C:clear_pages", "L:RTL_POCSAG_CLEAR_PAGES_OK"});

  CHECK(handle_command("RTL_POCSAG_VIEW CHANNELS", true, hooks));
  EXPECT({"C:view 2", "W:RTL_POCSAG_VIEW_OK view=CHANNELS\n"});
  CHECK(handle_command("RTL_POCSAG_INFO 2", true, hooks));
  EXPECT({"C:info 1 1", "W:RTL_POCSAG_INFO_OK open=1 page=2\n"});
  CHECK(handle_command("RTL_POCSAG_POPUP ACTIVITY", true, hooks));
  EXPECT({"C:popup 2", "W:RTL_POCSAG_POPUP_OK popup=ACTIVITY\n"});

  // Channel filter/sort, paging_only, hide, notes, detail routes: silent when unauthenticated.
  for (const char* line : {"RTL_POCSAG_CHANNEL_FILTER VERIFIED", "RTL_POCSAG_CHANNEL_SORT FREQ",
                           "RTL_POCSAG_PAGING_ONLY 1", "RTL_POCSAG_HIDE_CHANNEL 454375000 1",
                           "RTL_POCSAG_CHANNEL_NOTES 931862500 Hosp", "RTL_POCSAG_CHANNEL_DETAIL 931862500"}) {
    CHECK(!handle_command(line, false, hooks));
    CHECK(g_log.empty());
    g_log.clear();
  }

  CHECK(handle_command("RTL_POCSAG_CHANNEL_FILTER verified", true, hooks));
  EXPECT({"C:ch_filter 1", "W:RTL_POCSAG_CHANNEL_FILTER_OK filter=VERIFIED\n"});
  CHECK(handle_command("RTL_POCSAG_CHANNEL_FILTER nope", true, hooks));
  EXPECT({"L:RTL_POCSAG_CHANNEL_FILTER_INVALID use ALL|VERIFIED|ACTIVE|HIDDEN"});

  CHECK(handle_command("RTL_POCSAG_CHANNEL_SORT rf", true, hooks));
  EXPECT({"C:ch_sort 2", "W:RTL_POCSAG_CHANNEL_SORT_OK sort=RF\n"});
  CHECK(handle_command("RTL_POCSAG_CHANNEL_SORT bad", true, hooks));
  EXPECT({"L:RTL_POCSAG_CHANNEL_SORT_INVALID use VERIFIED|FREQ|RF|LABEL"});

  CHECK(handle_command("RTL_POCSAG_PAGING_ONLY 1", true, hooks));
  EXPECT({"C:paging_only 1", "W:RTL_POCSAG_PAGING_ONLY_OK paging_only=1 count=14\n"});
  CHECK(handle_command("RTL_POCSAG_PAGING_ONLY maybe", true, hooks));
  EXPECT({"L:RTL_POCSAG_PAGING_ONLY_INVALID use 0|1"});

  CHECK(handle_command("RTL_POCSAG_HIDE_CHANNEL 454375000 1", true, hooks));
  EXPECT({"C:hide_ch 454375000 1", "W:RTL_POCSAG_HIDE_CHANNEL_OK freq_hz=454375000 hidden=1\n"});
  CHECK(handle_command("RTL_POCSAG_HIDE_CHANNEL 999999999 1", true, hooks));
  EXPECT({"C:hide_ch 999999999 1", "L:RTL_POCSAG_HIDE_CHANNEL_INVALID not_found"});

  CHECK(handle_command("RTL_POCSAG_CHANNEL_NOTES 931862500 Spok Hospital", true, hooks));
  EXPECT({"C:ch_notes 931862500 Spok Hospital", "W:RTL_POCSAG_CHANNEL_NOTES_OK freq_hz=931862500 notes=\"Spok Hospital\"\n"});
  CHECK(handle_command("RTL_POCSAG_CHANNEL_NOTES 931862500 CLEAR", true, hooks));
  EXPECT({"C:ch_notes 931862500 ", "W:RTL_POCSAG_CHANNEL_NOTES_OK freq_hz=931862500 notes=\"\"\n"});

  CHECK(handle_command("RTL_POCSAG_CHANNEL_DETAIL 931862500", true, hooks));
  EXPECT({"C:ch_detail 931862500", "W:RTL_POCSAG_CHANNEL_DETAIL_OK freq_hz=931862500\n"});
  CHECK(handle_command("RTL_POCSAG_CHANNEL_DETAIL CLOSE", true, hooks));
  EXPECT({"C:ch_detail 0", "L:RTL_POCSAG_CHANNEL_DETAIL_OK freq_hz=0"});

  for (const char* line : {"RTL_POCSAG_PAGE_VIEW HEX", "RTL_POCSAG_PAGE_PROFILE SHIFT-JIS",
                           "RTL_POCSAG_PAGE_RESET", "RTL_POCSAG_PAGE_INSPECT 0"}) {
    CHECK(!handle_command(line, false, hooks));
    CHECK(g_log.empty());
  }
  CHECK(handle_command("RTL_POCSAG_PAGE_VIEW HDR", true, hooks));
  EXPECT({"C:page_view 3", "W:RTL_POCSAG_PAGE_VIEW_OK view=HEADER\n"});
  CHECK(handle_command("RTL_POCSAG_PAGE_VIEW NOPE", true, hooks));
  EXPECT({"L:RTL_POCSAG_PAGE_VIEW_INVALID use TEXT|HEX|BITS|HEADER|APP"});

  CHECK(handle_command("RTL_POCSAG_PAGE_PROFILE SHIFT-JIS", true, hooks));
  EXPECT({"C:page_prof SHIFT-JIS", "W:RTL_POCSAG_PAGE_PROFILE_OK profile=SHIFT-JIS\n"});
  CHECK(handle_command("RTL_POCSAG_PAGE_PROFILE BAD", true, hooks));
  EXPECT({"C:page_prof BAD",
          "L:RTL_POCSAG_PAGE_PROFILE_INVALID use "
          "AUTO|RAW|ASCII-7|LATIN-1|WIN-1252|UTF-16LE|UTF-16BE|UCS-2LE|UCS-2BE|JIS0201|JIS0208|SHIFT-JIS|BASE64|ARMOR64"});

  CHECK(handle_command("RTL_POCSAG_PAGE_RESET", true, hooks));
  EXPECT({"C:page_reset", "L:RTL_POCSAG_PAGE_RESET_OK view=TEXT profile=AUTO"});

  CHECK(handle_command("RTL_POCSAG_PAGE_INSPECT 0 SHIFT-JIS", true, hooks));
  EXPECT({"C:page_inspect 0 SHIFT-JIS"});
  CHECK(handle_command("RTL_POCSAG_PAGE_INSPECT 99", true, hooks));
  EXPECT({"C:page_inspect 99 -", "L:RTL_POCSAG_PAGE_INSPECT_INVALID out_of_range_or_profile"});

  {
    const char utf8_in[] = "A\xE3\x81\x82\"B\x01";
    char esc[64]{};
    escape_utf8_text(utf8_in, sizeof(utf8_in) - 1, esc, sizeof(esc));
    CHECK(std::string(esc) == "A\xE3\x81\x82<22>B<01>");
  }

  for (const char* line : {"RTL_POCSAG_AUTOLOG", "RTL_POCSAG_AUTOLOG STATUS", "RTL_POCSAG_AUTOLOG ON",
                           "RTL_POCSAG_AUTOLOG OFF", "RTL_POCSAG_AUTOLOG FLUSH", "RTL_POCSAG_AUTOLOG BATCH 10"}) {
    CHECK(!handle_command(line, false, hooks));
    CHECK(g_log.empty());
    g_log.clear();
  }
  CHECK(handle_command("RTL_POCSAG_AUTOLOG", true, hooks));
  EXPECT({"C:autolog_status"});
  CHECK(handle_command("RTL_POCSAG_AUTOLOG STATUS", true, hooks));
  EXPECT({"C:autolog_status"});
  CHECK(handle_command("RTL_POCSAG_AUTOLOG ON", true, hooks));
  EXPECT({"C:autolog_en 1", "W:RTL_POCSAG_AUTOLOG_OK enabled=1\n"});
  CHECK(handle_command("RTL_POCSAG_AUTOLOG OFF", true, hooks));
  EXPECT({"C:autolog_en 0", "W:RTL_POCSAG_AUTOLOG_OK enabled=0\n"});
  CHECK(handle_command("RTL_POCSAG_AUTOLOG BATCH 25", true, hooks));
  EXPECT({"C:autolog_batch 25", "W:RTL_POCSAG_AUTOLOG_OK batch=25\n"});
  CHECK(handle_command("RTL_POCSAG_AUTOLOG BATCH 26", true, hooks));
  EXPECT({"C:autolog_batch 26", "W:RTL_POCSAG_AUTOLOG_OK batch=26 saved=0 until_reboot\n"});
  CHECK(handle_command("RTL_POCSAG_AUTOLOG BATCH 0", true, hooks));
  EXPECT({"L:RTL_POCSAG_AUTOLOG_INVALID usage: RTL_POCSAG_AUTOLOG STATUS|ON|OFF|FLUSH|BATCH <1..64>"});
  CHECK(handle_command("RTL_POCSAG_AUTOLOG BATCH 65", true, hooks));
  EXPECT({"L:RTL_POCSAG_AUTOLOG_INVALID usage: RTL_POCSAG_AUTOLOG STATUS|ON|OFF|FLUSH|BATCH <1..64>"});
  CHECK(handle_command("RTL_POCSAG_AUTOLOG FLUSH", true, hooks));
  EXPECT({"C:autolog_flush"});

  for (const char* line : {"RTL_POCSAG_BURST_RATE", "RTL_POCSAG_BURST_RATE STATUS",
                           "RTL_POCSAG_BURST_RATE 2304K", "RTL_POCSAG_BURST_RATE 3072K"}) {
    CHECK(!handle_command(line, false, hooks));
    CHECK(g_log.empty());
    g_log.clear();
  }
  CHECK(handle_command("RTL_POCSAG_BURST_RATE", true, hooks));
  EXPECT({"C:burst_rate_status"});
  CHECK(handle_command("RTL_POCSAG_BURST_RATE STATUS", true, hooks));
  EXPECT({"C:burst_rate_status"});
  CHECK(handle_command("RTL_POCSAG_BURST_RATE 3072K", true, hooks));
  EXPECT({"C:burst_rate 3072000", "L:RTL_POCSAG_BURST_RATE_OK rate=3072000"});
  CHECK(handle_command("RTL_POCSAG_BURST_RATE 2304000", true, hooks));
  EXPECT({"C:burst_rate 2304000", "L:RTL_POCSAG_BURST_RATE_OK rate=2304000"});
  CHECK(handle_command("RTL_POCSAG_BURST_RATE 999K", true, hooks));
  EXPECT({"L:RTL_POCSAG_BURST_RATE_INVALID usage: RTL_POCSAG_BURST_RATE STATUS|2304K|3072K"});

  if (failures == 0) {
    std::printf("PASS: RTL_POCSAG STATUS, SCAN, SCAN_STOP, SET_BAUD, SET_POLARITY and TUNE replies, silent "
                "unauthenticated fall-through, parse errors and call order\n");
  }
  return failures == 0 ? 0 : 1;
}

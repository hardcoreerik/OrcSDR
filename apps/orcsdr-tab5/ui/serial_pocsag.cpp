#include "serial_pocsag.hpp"

#include <strings.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orcsdr::serial_pocsag {

namespace {

// One formatted line, one write: what Serial.printf did for these replies.
void say(const Hooks& hooks, const char* format, ...) __attribute__((format(printf, 2, 3)));
void say(const Hooks& hooks, const char* format, ...) {
  char line[192];
  va_list args;
  va_start(args, format);
  const int length = vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  if (length > 0) hooks.write(line);
}

}  // namespace

size_t escape_text(const char* text, size_t length, char* out, size_t capacity) {
  if (capacity == 0) return 0;
  size_t n = 0;
  for (size_t i = 0; i < length; ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    const bool plain = c >= 32 && c < 127 && c != '"' && c != '\\' && c != '<';
    if (n + (plain ? 1u : 4u) >= capacity) break;
    if (plain) out[n++] = static_cast<char>(c);
    else n += static_cast<size_t>(snprintf(out + n, capacity - n, "<%02x>", c));
  }
  out[n] = 0;
  return n;
}

size_t escape_utf8_text(const char* text, size_t length, char* out, size_t capacity) {
  if (capacity == 0) return 0;
  size_t n = 0;
  for (size_t i = 0; i < length;) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c >= 0x80u) {
      size_t seq = 0;
      if ((c & 0xE0u) == 0xC0u && i + 1u < length &&
          (static_cast<unsigned char>(text[i + 1u]) & 0xC0u) == 0x80u) seq = 2;
      else if ((c & 0xF0u) == 0xE0u && i + 2u < length &&
               (static_cast<unsigned char>(text[i + 1u]) & 0xC0u) == 0x80u &&
               (static_cast<unsigned char>(text[i + 2u]) & 0xC0u) == 0x80u) seq = 3;
      else if ((c & 0xF8u) == 0xF0u && i + 3u < length &&
               (static_cast<unsigned char>(text[i + 1u]) & 0xC0u) == 0x80u &&
               (static_cast<unsigned char>(text[i + 2u]) & 0xC0u) == 0x80u &&
               (static_cast<unsigned char>(text[i + 3u]) & 0xC0u) == 0x80u) seq = 4;
      if (seq > 0) {
        if (n + seq >= capacity) break;
        memcpy(out + n, text + i, seq);
        n += seq;
        i += seq;
        continue;
      }
    }
    const bool plain = c >= 32 && c < 127 && c != '"' && c != '\\' && c != '<';
    if (n + (plain ? 1u : 4u) >= capacity) break;
    if (plain) out[n++] = static_cast<char>(c);
    else n += static_cast<size_t>(snprintf(out + n, capacity - n, "<%02x>", c));
    ++i;
  }
  out[n] = 0;
  return n;
}

bool handle_command(const char* command, bool authenticated, const Hooks& hooks) {
  if (strcmp(command, "RTL_POCSAG STATUS") == 0) {
    hooks.print_status();
    return true;
  }
  if (strcmp(command, "RTL_POCSAG MESSAGES") == 0 && authenticated) {
    hooks.print_messages();
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_SCAN") == 0 && authenticated) {
    if (!hooks.on_pocsag_band()) {
      hooks.write_line("RTL_POCSAG_SCAN_INVALID POCSAG band only");
      return true;
    }
    hooks.request_scan();
    hooks.write_line("RTL_POCSAG_SCAN_QUEUED");
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_SCAN_STOP") == 0 && authenticated) {
    hooks.request_scan_stop();
    hooks.write_line("RTL_POCSAG_SCAN_STOP_QUEUED");
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_SET_BAUD ", 20) == 0 && authenticated) {
    const char* arg = command + 20;
    uint16_t baud_bps;
    if (strcasecmp(arg, "AUTO") == 0) baud_bps = 0;
    else if (strcmp(arg, "512") == 0) baud_bps = 512;
    else if (strcmp(arg, "1200") == 0) baud_bps = 1200;
    else if (strcmp(arg, "2400") == 0) baud_bps = 2400;
    else {
      hooks.write_line("RTL_POCSAG_SET_BAUD_INVALID use AUTO|512|1200|2400");
      return true;
    }
    hooks.set_baud(baud_bps);
    say(hooks, "RTL_POCSAG_SET_BAUD_OK baud=%s\n", baud_bps == 0 ? "AUTO" : arg);
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_SET_POLARITY ", 24) == 0 && authenticated) {
    const char* arg = command + 24;
    uint8_t mode;
    if (strcasecmp(arg, "AUTO") == 0) mode = 0;
    else if (strcasecmp(arg, "NORMAL") == 0) mode = 1;
    else if (strcasecmp(arg, "INVERTED") == 0) mode = 2;
    else {
      hooks.write_line("RTL_POCSAG_SET_POLARITY_INVALID use AUTO|NORMAL|INVERTED");
      return true;
    }
    hooks.set_polarity(mode);
    say(hooks, "RTL_POCSAG_SET_POLARITY_OK polarity=%s\n",
        mode == 0 ? "AUTO" : mode == 1 ? "NORMAL" : "INVERTED");
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_SET_CHARSET ", 23) == 0 && authenticated) {
    bool saved = false;
    const char* applied = hooks.set_charset ? hooks.set_charset(command + 23, &saved) : nullptr;
    if (applied && saved) say(hooks, "RTL_POCSAG_SET_CHARSET_OK charset=%s\n", applied);
    else if (applied) say(hooks, "RTL_POCSAG_SET_CHARSET_NOT_SAVED charset=%s\n", applied);
    else hooks.write_line("RTL_POCSAG_SET_CHARSET_INVALID use ASCII|FRENCH|GERMAN|SWEDISH|DANISH");
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_TUNE ", 16) == 0 && authenticated) {
    char* end = nullptr;
    const unsigned long parsed = strtoul(command + 16, &end, 10);
    if (end == command + 16 || parsed == 0) {
      hooks.write_line("RTL_POCSAG_TUNE_INVALID usage: RTL_POCSAG_TUNE <HZ>");
      return true;
    }
    // The hook clamps to the band, records the result as POCSAG's own frequency (the dashboard header and the
    // discovery scan's restore target read it) and then queues the same band switch RTL_TUNE uses.
    const uint32_t clamped = hooks.tune(static_cast<uint32_t>(parsed));
    say(hooks, "RTL_POCSAG_TUNE_OK frequency_hz=%lu\n", static_cast<unsigned long>(clamped));
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_RELOAD_KEYS") == 0 && authenticated) {
    const size_t n = hooks.reload_keys ? hooks.reload_keys() : 0;
    say(hooks, "RTL_POCSAG_KEYS loaded=%u\n", static_cast<unsigned>(n));
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_MODE ", 16) == 0 && authenticated) {
    const char* arg = command + 16;
    uint8_t mode = 0;
    const char* canonical = nullptr;
    if (strcasecmp(arg, "SINGLE") == 0) { mode = 0; canonical = "SINGLE"; }
    else if (strcasecmp(arg, "WATCH") == 0) { mode = 1; canonical = "WATCH"; }
    else if (strcasecmp(arg, "SCAN") == 0) { mode = 2; canonical = "SCAN"; }
    else if (strcasecmp(arg, "BURST") == 0) { mode = 3; canonical = "BURST"; }
    else {
      hooks.write_line("RTL_POCSAG_MODE_INVALID use SINGLE|WATCH|SCAN|BURST");
      return true;
    }
    if (hooks.set_mode) hooks.set_mode(mode);
    say(hooks, "RTL_POCSAG_MODE_OK mode=%s\n", canonical);
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_SET_DWELL ", 21) == 0 && authenticated) {
    const char* arg = command + 21;
    uint8_t preset = 0;
    uint32_t ms = 6000u;
    const char* canonical = nullptr;
    if (strcasecmp(arg, "FAST") == 0) { preset = 0; ms = 6000u; canonical = "FAST"; }
    else if (strcasecmp(arg, "PAT") == 0 || strcasecmp(arg, "PATIENT") == 0) { preset = 1; ms = 30000u; canonical = "PAT"; }
    else if (strcasecmp(arg, "DEEP") == 0) { preset = 2; ms = 300000u; canonical = "DEEP"; }
    else if (strcasecmp(arg, "EXT") == 0 || strcasecmp(arg, "EXTREME") == 0) { preset = 3; ms = 1800000u; canonical = "EXT"; }
    else {
      hooks.write_line("RTL_POCSAG_SET_DWELL_INVALID use FAST|PAT|DEEP|EXT");
      return true;
    }
    if (hooks.set_dwell) hooks.set_dwell(preset);
    say(hooks, "RTL_POCSAG_SET_DWELL_OK dwell=%s dwell_ms=%lu\n", canonical, static_cast<unsigned long>(ms));
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_SCOPE ", 17) == 0 && authenticated) {
    const char* arg = command + 17;
    uint8_t scope = 0;
    const char* canonical = nullptr;
    if (strcasecmp(arg, "LOCAL_DB") == 0) { scope = 0; canonical = "LOCAL_DB"; }
    else if (strcasecmp(arg, "WATCHLIST") == 0) { scope = 1; canonical = "WATCHLIST"; }
    else if (strcasecmp(arg, "VHF") == 0) { scope = 2; canonical = "VHF"; }
    else if (strcasecmp(arg, "UHF") == 0) { scope = 3; canonical = "UHF"; }
    else if (strcmp(arg, "931") == 0) { scope = 4; canonical = "931"; }
    else if (strcmp(arg, "929") == 0) { scope = 5; canonical = "929"; }
    else if (strcasecmp(arg, "INTL") == 0) { scope = 6; canonical = "INTL"; }
    else {
      hooks.write_line("RTL_POCSAG_SCOPE_INVALID use LOCAL_DB|WATCHLIST|VHF|UHF|931|929|INTL");
      return true;
    }
    const size_t cnt = hooks.set_scope ? hooks.set_scope(scope) : 0;
    say(hooks, "RTL_POCSAG_SCOPE_OK scope=%s count=%u\n", canonical, static_cast<unsigned>(cnt));
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_CHANNELS") == 0 && authenticated) {
    if (hooks.print_channels) hooks.print_channels();
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_RENAME_CHANNEL ", 26) == 0 && authenticated) {
    char* end = nullptr;
    const unsigned long hz = strtoul(command + 26, &end, 10);
    if (end == command + 26 || hz < 1000000ul || *end != ' ') {
      hooks.write_line("RTL_POCSAG_RENAME_CHANNEL_INVALID usage: RTL_POCSAG_RENAME_CHANNEL <HZ> <LABEL>");
      return true;
    }
    const char* lbl = end + 1;
    while (*lbl == ' ') ++lbl;
    if (!lbl[0]) {
      hooks.write_line("RTL_POCSAG_RENAME_CHANNEL_INVALID usage: RTL_POCSAG_RENAME_CHANNEL <HZ> <LABEL>");
      return true;
    }
    const bool ok = hooks.rename_channel && hooks.rename_channel(static_cast<uint32_t>(hz), lbl);
    if (ok) {
      char esc[96]{};
      escape_text(lbl, strlen(lbl), esc, sizeof(esc));
      say(hooks, "RTL_POCSAG_RENAME_CHANNEL_OK freq_hz=%lu label=\"%s\"\n", hz, esc);
    } else {
      hooks.write_line("RTL_POCSAG_RENAME_CHANNEL_INVALID failed");
    }
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_WATCHLIST LIST") == 0 && authenticated) {
    if (hooks.print_watchlist) hooks.print_watchlist();
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_WATCHLIST TOGGLE ", 28) == 0 && authenticated) {
    char* end = nullptr;
    const unsigned long hz = strtoul(command + 28, &end, 10);
    if (end == command + 28 || hz < 1000000ul) {
      hooks.write_line("RTL_POCSAG_WATCHLIST_INVALID usage: RTL_POCSAG_WATCHLIST LIST|TOGGLE <HZ>");
      return true;
    }
    const int n = hooks.watchlist_toggle ? hooks.watchlist_toggle(static_cast<uint32_t>(hz)) : -1;
    if (n < 0) {
      hooks.write_line("RTL_POCSAG_WATCHLIST_FULL");
    } else {
      say(hooks, "RTL_POCSAG_WATCHLIST_OK freq_hz=%lu count=%d\n", hz, n);
    }
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_WATCHLIST", 20) == 0 &&
      (command[20] == '\0' || command[20] == ' ') && authenticated) {
    hooks.write_line("RTL_POCSAG_WATCHLIST_INVALID usage: RTL_POCSAG_WATCHLIST LIST|TOGGLE <HZ>");
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_SAVE_CHANNELS") == 0 && authenticated) {
    const uint16_t v = hooks.save_channels ? hooks.save_channels() : 0;
    say(hooks, "RTL_POCSAG_SAVE_CHANNELS_OK verified=%u\n", static_cast<unsigned>(v));
    return true;
  }
  if ((strcmp(command, "RTL_POCSAG_CAPCODES") == 0 ||
       strcmp(command, "RTL_POCSAG_CAPCODES ALL") == 0 ||
       strcmp(command, "RTL_POCSAG_CAPCODES THIS_FREQ") == 0) && authenticated) {
    const bool this_freq = (strcmp(command, "RTL_POCSAG_CAPCODES THIS_FREQ") == 0);
    if (hooks.print_capcodes) hooks.print_capcodes(this_freq);
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_CAPCODE_ALIAS ", 25) == 0 && authenticated) {
    char* end1 = nullptr;
    const unsigned long hz = strtoul(command + 25, &end1, 10);
    char* end2 = nullptr;
    const unsigned long cap = (end1 && *end1 == ' ') ? strtoul(end1 + 1, &end2, 10) : 0ul;
    if (cap == 0 || !end2 || *end2 != ' ') {
      hooks.write_line("RTL_POCSAG_CAPCODE_INVALID usage: RTL_POCSAG_CAPCODE_ALIAS <HZ> <CAPCODE> <ALIAS>");
      return true;
    }
    const char* txt = end2 + 1;
    while (*txt == ' ') ++txt;
    const bool ok = hooks.set_capcode_alias &&
                    hooks.set_capcode_alias(static_cast<uint32_t>(hz), static_cast<uint32_t>(cap), txt);
    hooks.write_line(ok ? "RTL_POCSAG_CAPCODE_OK" : "RTL_POCSAG_CAPCODE_NOT_FOUND");
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_CAPCODE_GROUP ", 25) == 0 && authenticated) {
    char* end1 = nullptr;
    const unsigned long hz = strtoul(command + 25, &end1, 10);
    char* end2 = nullptr;
    const unsigned long cap = (end1 && *end1 == ' ') ? strtoul(end1 + 1, &end2, 10) : 0ul;
    if (cap == 0 || !end2 || *end2 != ' ') {
      hooks.write_line("RTL_POCSAG_CAPCODE_INVALID usage: RTL_POCSAG_CAPCODE_GROUP <HZ> <CAPCODE> <GROUP>");
      return true;
    }
    const char* txt = end2 + 1;
    while (*txt == ' ') ++txt;
    const bool ok = hooks.set_capcode_group &&
                    hooks.set_capcode_group(static_cast<uint32_t>(hz), static_cast<uint32_t>(cap), txt);
    hooks.write_line(ok ? "RTL_POCSAG_CAPCODE_OK" : "RTL_POCSAG_CAPCODE_NOT_FOUND");
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_CAPCODE_WATCH ", 25) == 0 && authenticated) {
    unsigned long hz = 0, cap = 0;
    unsigned val = 2;
    if (sscanf(command + 25, "%lu %lu %u", &hz, &cap, &val) != 3 || cap == 0 || val > 1) {
      hooks.write_line("RTL_POCSAG_CAPCODE_INVALID usage: RTL_POCSAG_CAPCODE_WATCH <HZ> <CAPCODE> <0|1>");
      return true;
    }
    const bool ok = hooks.set_capcode_watch &&
                    hooks.set_capcode_watch(static_cast<uint32_t>(hz), static_cast<uint32_t>(cap), val != 0);
    hooks.write_line(ok ? "RTL_POCSAG_CAPCODE_OK" : "RTL_POCSAG_CAPCODE_NOT_FOUND");
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_CAPCODE_MUTE ", 24) == 0 && authenticated) {
    unsigned long hz = 0, cap = 0;
    unsigned val = 2;
    if (sscanf(command + 24, "%lu %lu %u", &hz, &cap, &val) != 3 || cap == 0 || val > 1) {
      hooks.write_line("RTL_POCSAG_CAPCODE_INVALID usage: RTL_POCSAG_CAPCODE_MUTE <HZ> <CAPCODE> <0|1>");
      return true;
    }
    const bool ok = hooks.set_capcode_mute &&
                    hooks.set_capcode_mute(static_cast<uint32_t>(hz), static_cast<uint32_t>(cap), val != 0);
    hooks.write_line(ok ? "RTL_POCSAG_CAPCODE_OK" : "RTL_POCSAG_CAPCODE_NOT_FOUND");
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_SAVE_PAGES") == 0 && authenticated) {
    if (hooks.save_pages) hooks.save_pages();
    hooks.write_line("RTL_POCSAG_SAVE_PAGES_OK");
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_CLEAR_PAGES") == 0 && authenticated) {
    if (hooks.clear_pages) hooks.clear_pages();
    hooks.write_line("RTL_POCSAG_CLEAR_PAGES_OK");
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_VIEW ", 16) == 0 && authenticated) {
    const char* arg = command + 16;
    uint8_t view = 0;
    const char* canonical = nullptr;
    if (strcasecmp(arg, "LIVE") == 0) { view = 0; canonical = "LIVE"; }
    else if (strcasecmp(arg, "PAGES") == 0) { view = 1; canonical = "PAGES"; }
    else if (strcasecmp(arg, "CHANNELS") == 0) { view = 2; canonical = "CHANNELS"; }
    else if (strcasecmp(arg, "CAPCODES") == 0) { view = 3; canonical = "CAPCODES"; }
    else if (strcasecmp(arg, "SIGNAL") == 0) { view = 4; canonical = "SIGNAL"; }
    else {
      hooks.write_line("RTL_POCSAG_VIEW_INVALID use LIVE|PAGES|CHANNELS|CAPCODES|SIGNAL");
      return true;
    }
    if (hooks.set_view) hooks.set_view(view);
    say(hooks, "RTL_POCSAG_VIEW_OK view=%s\n", canonical);
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_INFO ", 16) == 0 && authenticated) {
    const char* arg = command + 16;
    bool open = true;
    uint8_t page = 0;
    if (strcasecmp(arg, "OPEN") == 0 || strcmp(arg, "1") == 0) { open = true; page = 0; }
    else if (strcmp(arg, "2") == 0) { open = true; page = 1; }
    else if (strcmp(arg, "3") == 0) { open = true; page = 2; }
    else if (strcasecmp(arg, "CLOSE") == 0 || strcmp(arg, "0") == 0) { open = false; page = 0; }
    else {
      hooks.write_line("RTL_POCSAG_INFO_INVALID use OPEN|CLOSE|1|2|3");
      return true;
    }
    if (hooks.set_info) hooks.set_info(open, page);
    say(hooks, "RTL_POCSAG_INFO_OK open=%u page=%u\n", open ? 1u : 0u, static_cast<unsigned>(page + 1u));
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_POPUP ", 17) == 0 && authenticated) {
    const char* arg = command + 17;
    uint8_t mode = 0;
    const char* canonical = nullptr;
    if (strcasecmp(arg, "CLOSE") == 0 || strcasecmp(arg, "NONE") == 0) { mode = 0; canonical = "NONE"; }
    else if (strcasecmp(arg, "MESSAGE") == 0) { mode = 1; canonical = "MESSAGE"; }
    else if (strcasecmp(arg, "ACTIVITY") == 0) { mode = 2; canonical = "ACTIVITY"; }
    else {
      hooks.write_line("RTL_POCSAG_POPUP_INVALID use CLOSE|MESSAGE|ACTIVITY");
      return true;
    }
    if (hooks.set_popup) hooks.set_popup(mode);
    say(hooks, "RTL_POCSAG_POPUP_OK popup=%s\n", canonical);
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_CHANNEL_FILTER ", 26) == 0 && authenticated) {
    const char* arg = command + 26;
    uint8_t filter = 0;
    const char* canonical = nullptr;
    if (strcasecmp(arg, "ALL") == 0) { filter = 0; canonical = "ALL"; }
    else if (strcasecmp(arg, "VERIFIED") == 0) { filter = 1; canonical = "VERIFIED"; }
    else if (strcasecmp(arg, "ACTIVE") == 0) { filter = 2; canonical = "ACTIVE"; }
    else if (strcasecmp(arg, "HIDDEN") == 0) { filter = 3; canonical = "HIDDEN"; }
    else {
      hooks.write_line("RTL_POCSAG_CHANNEL_FILTER_INVALID use ALL|VERIFIED|ACTIVE|HIDDEN");
      return true;
    }
    if (hooks.set_channel_filter) hooks.set_channel_filter(filter);
    say(hooks, "RTL_POCSAG_CHANNEL_FILTER_OK filter=%s\n", canonical);
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_CHANNEL_SORT ", 24) == 0 && authenticated) {
    const char* arg = command + 24;
    uint8_t sort = 0;
    const char* canonical = nullptr;
    if (strcasecmp(arg, "VERIFIED") == 0) { sort = 0; canonical = "VERIFIED"; }
    else if (strcasecmp(arg, "FREQ") == 0) { sort = 1; canonical = "FREQ"; }
    else if (strcasecmp(arg, "RF") == 0) { sort = 2; canonical = "RF"; }
    else if (strcasecmp(arg, "LABEL") == 0) { sort = 3; canonical = "LABEL"; }
    else {
      hooks.write_line("RTL_POCSAG_CHANNEL_SORT_INVALID use VERIFIED|FREQ|RF|LABEL");
      return true;
    }
    if (hooks.set_channel_sort) hooks.set_channel_sort(sort);
    say(hooks, "RTL_POCSAG_CHANNEL_SORT_OK sort=%s\n", canonical);
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_PAGING_ONLY ", 23) == 0 && authenticated) {
    const char* arg = command + 23;
    bool val = false;
    if (strcmp(arg, "1") == 0 || strcasecmp(arg, "ON") == 0 || strcasecmp(arg, "TRUE") == 0) val = true;
    else if (strcmp(arg, "0") == 0 || strcasecmp(arg, "OFF") == 0 || strcasecmp(arg, "FALSE") == 0) val = false;
    else {
      hooks.write_line("RTL_POCSAG_PAGING_ONLY_INVALID use 0|1");
      return true;
    }
    const size_t cnt = hooks.set_paging_only ? hooks.set_paging_only(val) : 0;
    say(hooks, "RTL_POCSAG_PAGING_ONLY_OK paging_only=%u count=%u\n",
        val ? 1u : 0u, static_cast<unsigned>(cnt));
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_HIDE_CHANNEL ", 24) == 0 && authenticated) {
    unsigned long hz = 0;
    unsigned hidden = 2;
    if (sscanf(command + 24, "%lu %u", &hz, &hidden) != 2 || hz < 1000000ul || hidden > 1) {
      hooks.write_line("RTL_POCSAG_HIDE_CHANNEL_INVALID usage: RTL_POCSAG_HIDE_CHANNEL <HZ> <0|1>");
      return true;
    }
    const bool ok = hooks.hide_channel &&
                    hooks.hide_channel(static_cast<uint32_t>(hz), hidden != 0);
    if (ok) {
      say(hooks, "RTL_POCSAG_HIDE_CHANNEL_OK freq_hz=%lu hidden=%u\n", hz, hidden);
    } else {
      hooks.write_line("RTL_POCSAG_HIDE_CHANNEL_INVALID not_found");
    }
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_CHANNEL_NOTES ", 25) == 0 && authenticated) {
    char* end = nullptr;
    const unsigned long hz = strtoul(command + 25, &end, 10);
    if (end == command + 25 || hz < 1000000ul || *end != ' ') {
      hooks.write_line("RTL_POCSAG_CHANNEL_NOTES_INVALID usage: RTL_POCSAG_CHANNEL_NOTES <HZ> <NOTES|CLEAR>");
      return true;
    }
    const char* raw_notes = end + 1;
    while (*raw_notes == ' ') ++raw_notes;
    if (!raw_notes[0]) {
      hooks.write_line("RTL_POCSAG_CHANNEL_NOTES_INVALID usage: RTL_POCSAG_CHANNEL_NOTES <HZ> <NOTES|CLEAR>");
      return true;
    }
    const char* notes = (strcasecmp(raw_notes, "CLEAR") == 0) ? "" : raw_notes;
    const bool ok = hooks.set_channel_notes &&
                    hooks.set_channel_notes(static_cast<uint32_t>(hz), notes);
    if (ok) {
      char esc[96]{};
      escape_text(notes, strlen(notes), esc, sizeof(esc));
      say(hooks, "RTL_POCSAG_CHANNEL_NOTES_OK freq_hz=%lu notes=\"%s\"\n", hz, esc);
    } else {
      hooks.write_line("RTL_POCSAG_CHANNEL_NOTES_INVALID not_found");
    }
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_APPSTATS") == 0) {
    if (hooks.print_appstats) hooks.print_appstats();
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_PAGE_FILTER ", 23) == 0 && authenticated) {
    const char* arg = command + 23;
    uint8_t f = 0;
    const char* canonical = nullptr;
    if (strcasecmp(arg, "ALL") == 0) { f = 0; canonical = "ALL"; }
    else if (strcasecmp(arg, "PLAIN") == 0) { f = 1; canonical = "PLAIN"; }
    else if (strcasecmp(arg, "OPAQ") == 0) { f = 2; canonical = "OPAQ"; }
    else if (strcasecmp(arg, "FLEX") == 0) { f = 3; canonical = "FLEX"; }
    else if (strcasecmp(arg, "POC") == 0) { f = 4; canonical = "POC"; }
    else if (strcasecmp(arg, "NUM") == 0) { f = 5; canonical = "NUM"; }
    else {
      hooks.write_line("RTL_POCSAG_PAGE_FILTER_INVALID use ALL|PLAIN|OPAQ|FLEX|POC|NUM");
      return true;
    }
    if (hooks.set_page_filter) hooks.set_page_filter(f);
    say(hooks, "RTL_POCSAG_PAGE_FILTER_OK filter=%s\n", canonical);
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_PAGE_SELECT ", 23) == 0 && authenticated) {
    char* end = nullptr;
    const unsigned long idx = strtoul(command + 23, &end, 10);
    if (end == command + 23 || *end != '\0') {
      hooks.write_line("RTL_POCSAG_PAGE_SELECT_INVALID usage: RTL_POCSAG_PAGE_SELECT <INDEX>");
      return true;
    }
    const bool ok = hooks.select_page && hooks.select_page(static_cast<size_t>(idx));
    if (ok) {
      say(hooks, "RTL_POCSAG_PAGE_SELECT_OK index=%lu\n", idx);
    } else {
      hooks.write_line("RTL_POCSAG_PAGE_SELECT_INVALID out_of_range");
    }
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_PAGE_VIEW ", 21) == 0 && authenticated) {
    const char* arg = command + 21;
    uint8_t view = 0;
    const char* canonical = nullptr;
    if (strcasecmp(arg, "TEXT") == 0) { view = 0; canonical = "TEXT"; }
    else if (strcasecmp(arg, "HEX") == 0) { view = 1; canonical = "HEX"; }
    else if (strcasecmp(arg, "BITS") == 0) { view = 2; canonical = "BITS"; }
    else if (strcasecmp(arg, "HEADER") == 0 || strcasecmp(arg, "HDR") == 0) { view = 3; canonical = "HEADER"; }
    else if (strcasecmp(arg, "APP") == 0) { view = 4; canonical = "APP"; }
    else {
      hooks.write_line("RTL_POCSAG_PAGE_VIEW_INVALID use TEXT|HEX|BITS|HEADER|APP");
      return true;
    }
    if (hooks.set_page_view) hooks.set_page_view(view);
    say(hooks, "RTL_POCSAG_PAGE_VIEW_OK view=%s\n", canonical);
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_PAGE_PROFILE ", 24) == 0 && authenticated) {
    const char* arg = command + 24;
    while (*arg == ' ') ++arg;
    const char* canonical = nullptr;
    if (arg[0] && hooks.set_page_profile && hooks.set_page_profile(arg, &canonical)) {
      say(hooks, "RTL_POCSAG_PAGE_PROFILE_OK profile=%s\n", canonical ? canonical : arg);
    } else {
      hooks.write_line(
          "RTL_POCSAG_PAGE_PROFILE_INVALID use "
          "AUTO|RAW|ASCII-7|LATIN-1|WIN-1252|UTF-16LE|UTF-16BE|UCS-2LE|UCS-2BE|JIS0201|JIS0208|SHIFT-JIS|BASE64|ARMOR64");
    }
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_PAGE_RESET") == 0 && authenticated) {
    if (hooks.reset_page_inspector) hooks.reset_page_inspector();
    hooks.write_line("RTL_POCSAG_PAGE_RESET_OK view=TEXT profile=AUTO");
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_PAGE_INSPECT ", 24) == 0 && authenticated) {
    const char* arg = command + 24;
    char* end = nullptr;
    const unsigned long idx = strtoul(arg, &end, 10);
    if (end == arg || (*end != '\0' && *end != ' ')) {
      hooks.write_line("RTL_POCSAG_PAGE_INSPECT_INVALID usage: RTL_POCSAG_PAGE_INSPECT <INDEX> [PROFILE]");
      return true;
    }
    const char* profile = nullptr;
    if (*end == ' ') {
      profile = end + 1;
      while (*profile == ' ') ++profile;
      if (!profile[0]) profile = nullptr;
    }
    if (!hooks.inspect_page || !hooks.inspect_page(static_cast<size_t>(idx), profile)) {
      hooks.write_line("RTL_POCSAG_PAGE_INSPECT_INVALID out_of_range_or_profile");
    }
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_CHANNEL_DETAIL ", 26) == 0 && authenticated) {
    const char* arg = command + 26;
    if (strcasecmp(arg, "CLOSE") == 0 || strcmp(arg, "0") == 0) {
      if (hooks.open_channel_detail) hooks.open_channel_detail(0);
      hooks.write_line("RTL_POCSAG_CHANNEL_DETAIL_OK freq_hz=0");
      return true;
    }
    char* end = nullptr;
    const unsigned long hz = strtoul(arg, &end, 10);
    if (end == arg || hz < 1000000ul || *end != '\0') {
      hooks.write_line("RTL_POCSAG_CHANNEL_DETAIL_INVALID usage: RTL_POCSAG_CHANNEL_DETAIL <HZ|CLOSE>");
      return true;
    }
    const bool ok = hooks.open_channel_detail &&
                    hooks.open_channel_detail(static_cast<uint32_t>(hz));
    if (ok) {
      say(hooks, "RTL_POCSAG_CHANNEL_DETAIL_OK freq_hz=%lu\n", hz);
    } else {
      hooks.write_line("RTL_POCSAG_CHANNEL_DETAIL_INVALID not_found");
    }
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_AUTOLOG ", 19) == 0 && authenticated) {
    const char* arg = command + 19;
    while (*arg == ' ') ++arg;
    if (strcasecmp(arg, "STATUS") == 0) {
      if (hooks.print_autolog_status) hooks.print_autolog_status();
      return true;
    }
    if (strcasecmp(arg, "ON") == 0 || strcasecmp(arg, "OFF") == 0) {
      const bool enable = strcasecmp(arg, "ON") == 0;
      const bool saved = !hooks.set_autolog_enabled || hooks.set_autolog_enabled(enable);
      say(hooks, "RTL_POCSAG_AUTOLOG_OK enabled=%u%s\n", enable ? 1u : 0u, saved ? "" : " saved=0 until_reboot");
      return true;
    }
    if (strcasecmp(arg, "FLUSH") == 0) {
      const bool ok = hooks.flush_autolog && hooks.flush_autolog();
      if (!ok) hooks.write_line("RTL_POCSAG_AUTOLOG_FLUSH_ERR");
      return true;
    }
    if (strncasecmp(arg, "BATCH ", 6) == 0) {
      char* end = nullptr;
      const unsigned long b = strtoul(arg + 6, &end, 10);
      if (end == arg + 6 || *end != '\0' || b < 1ul || b > 64ul) {
        hooks.write_line("RTL_POCSAG_AUTOLOG_INVALID usage: RTL_POCSAG_AUTOLOG STATUS|ON|OFF|FLUSH|BATCH <1..64>");
        return true;
      }
      const bool saved = !hooks.set_autolog_batch || hooks.set_autolog_batch(static_cast<uint8_t>(b));
      say(hooks, "RTL_POCSAG_AUTOLOG_OK batch=%lu%s\n", b, saved ? "" : " saved=0 until_reboot");
      return true;
    }
    hooks.write_line("RTL_POCSAG_AUTOLOG_INVALID usage: RTL_POCSAG_AUTOLOG STATUS|ON|OFF|FLUSH|BATCH <1..64>");
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_AUTOLOG") == 0 && authenticated) {
    if (hooks.print_autolog_status) hooks.print_autolog_status();
    return true;
  }
  if (strncmp(command, "RTL_POCSAG_BURST_RATE ", 22) == 0 && authenticated) {
    const char* arg = command + 22;
    while (*arg == ' ') ++arg;
    if (strcasecmp(arg, "STATUS") == 0) {
      if (hooks.print_burst_rate_status) hooks.print_burst_rate_status();
      return true;
    }
    if (strcasecmp(arg, "2304K") == 0 || strcmp(arg, "2304000") == 0) {
      if (hooks.set_burst_rate) hooks.set_burst_rate(2304000u);
      hooks.write_line("RTL_POCSAG_BURST_RATE_OK rate=2304000");
      return true;
    }
    if (strcasecmp(arg, "3072K") == 0 || strcmp(arg, "3072000") == 0) {
      if (hooks.set_burst_rate) hooks.set_burst_rate(3072000u);
      hooks.write_line("RTL_POCSAG_BURST_RATE_OK rate=3072000");
      return true;
    }
    hooks.write_line("RTL_POCSAG_BURST_RATE_INVALID usage: RTL_POCSAG_BURST_RATE STATUS|2304K|3072K");
    return true;
  }
  if (strcmp(command, "RTL_POCSAG_BURST_RATE") == 0 && authenticated) {
    if (hooks.print_burst_rate_status) hooks.print_burst_rate_status();
    return true;
  }
  return false;
}

}  // namespace orcsdr::serial_pocsag

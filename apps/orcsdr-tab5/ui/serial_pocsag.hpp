#pragma once
// The RTL_POCSAG serial commands: STATUS, MESSAGES, SCAN, SCAN_STOP, SET_BAUD, SET_POLARITY and TUNE.
//
// A serial command family moved out of process_command() in main.cpp (see serial_help.hpp for the convention). The
// routes, their order, the authentication checks and every reply are the ones the dispatcher had. Everything the
// commands read from or do to the device goes through Hooks, so the family builds and is tested on the host; it
// keeps no state of its own.
//
// Every route except "RTL_POCSAG STATUS" (counters only, no page content) has `authenticated` in its own condition: an unauthenticated line does not
// match, prints nothing and is left to the rest of the dispatcher.
#include <cstddef>
#include <cstdint>

namespace orcsdr::serial_pocsag {

// Every pointer must be set.
struct Hooks {
  void (*write)(const char* text) = nullptr;        // prints the text as given, in one write (it ends in '\n')
  void (*write_line)(const char* text) = nullptr;   // prints the text, then the line ending (Serial.println)
  void (*print_status)() = nullptr;                 // the whole RTL_POCSAG STATUS reply
  bool (*on_pocsag_band)() = nullptr;               // the POCSAG band is the one on screen
  void (*request_scan)() = nullptr;                 // queues the discovery scan
  void (*request_scan_stop)() = nullptr;            // queues cancelling it
  void (*set_baud)(uint16_t baud_bps) = nullptr;    // 0 = AUTO; stores it and marks the configuration to be applied
  void (*set_polarity)(uint8_t mode) = nullptr;     // 0 = AUTO, 1 = NORMAL, 2 = INVERTED; same
  const char* (*set_charset)(const char* name, bool* saved) = nullptr;  // canonical name, or nullptr if unknown
  // Clamps to the POCSAG band, records it as the POCSAG frequency, queues the band switch; returns the clamped value.
  uint32_t (*tune)(uint32_t frequency_hz) = nullptr;
  void (*print_messages)() = nullptr;               // the whole RTL_POCSAG MESSAGES reply (decoded pages: authenticated)
  size_t (*reload_keys)() = nullptr;                // optional: reloads /orcsdr/pocsag_keys.cfg, returns loaded key count
  void (*set_mode)(uint8_t mode) = nullptr;         // 0=SINGLE, 1=WATCH, 2=SCAN, 3=BURST
  void (*set_dwell)(uint8_t preset) = nullptr;      // 0=FAST 6s, 1=PAT 30s, 2=DEEP 5m, 3=EXT 30m
  size_t (*set_scope)(uint8_t scope) = nullptr;     // 0..6, returns candidate count
  void (*print_channels)() = nullptr;
  bool (*rename_channel)(uint32_t freq_hz, const char* label) = nullptr;
  int (*watchlist_toggle)(uint32_t freq_hz) = nullptr;  // returns new count or -1 if full
  void (*print_watchlist)() = nullptr;
  uint16_t (*save_channels)() = nullptr;            // returns verified count
  void (*print_capcodes)(bool this_freq_only) = nullptr;
  bool (*set_capcode_alias)(uint32_t freq_hz, uint32_t capcode, const char* alias) = nullptr;
  bool (*set_capcode_group)(uint32_t freq_hz, uint32_t capcode, const char* group) = nullptr;
  bool (*set_capcode_watch)(uint32_t freq_hz, uint32_t capcode, bool watched) = nullptr;
  bool (*set_capcode_mute)(uint32_t freq_hz, uint32_t capcode, bool muted) = nullptr;
  void (*save_pages)() = nullptr;
  void (*clear_pages)() = nullptr;
  void (*set_view)(uint8_t view) = nullptr;
  void (*set_info)(bool open, uint8_t page) = nullptr;
  void (*set_popup)(uint8_t mode) = nullptr;
  void (*set_channel_filter)(uint8_t filter) = nullptr;
  void (*set_channel_sort)(uint8_t sort) = nullptr;
  size_t (*set_paging_only)(bool paging_only) = nullptr;
  bool (*hide_channel)(uint32_t freq_hz, bool hidden) = nullptr;
  bool (*set_channel_notes)(uint32_t freq_hz, const char* notes) = nullptr;
  bool (*open_channel_detail)(uint32_t freq_hz) = nullptr;
  void (*print_appstats)() = nullptr;
  void (*set_page_filter)(uint8_t filter) = nullptr;
  bool (*select_page)(size_t index) = nullptr;
  void (*set_page_view)(uint8_t view) = nullptr;
  bool (*set_page_profile)(const char* profile, const char** out_canonical) = nullptr;
  void (*reset_page_inspector)() = nullptr;
  bool (*inspect_page)(size_t index, const char* profile) = nullptr;
  void (*print_autolog_status)() = nullptr;
  bool (*set_autolog_enabled)(bool enabled) = nullptr;  // false: applied, but not saved past a reboot
  bool (*set_autolog_batch)(uint8_t batch) = nullptr;   // same
  bool (*flush_autolog)() = nullptr;
  void (*print_burst_rate_status)() = nullptr;
  void (*set_burst_rate)(uint32_t rate_sps) = nullptr;
};

// Page text as it appears between the quotes of an RTL_POCSAG_MESSAGE line: anything that is not printable ASCII, and
// the quote, backslash and '<' that would make the line ambiguous, as <hh>. Writes a NUL-terminated string of whole
// characters and returns its length.
size_t escape_text(const char* text, size_t length, char* out, size_t capacity);
// Same as escape_text, but preserves valid UTF-8 multibyte sequences (>= 0x80)
// so Japanese/Latin-1/UTF-16 profiles emit real UTF-8 on authenticated serial.
size_t escape_utf8_text(const char* text, size_t length, char* out, size_t capacity);

// Returns true when `command` (not null) was an RTL_POCSAG command that matched a route, whether it ran or replied
// with an error.
bool handle_command(const char* command, bool authenticated, const Hooks& hooks);

}  // namespace orcsdr::serial_pocsag

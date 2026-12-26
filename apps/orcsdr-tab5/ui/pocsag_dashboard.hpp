#pragma once

#include <cstddef>
#include <cstdint>

#include "pocsag_decoder_core.hpp"

// M5GFX-only POCSAG pager dashboard: consumes a bounded Snapshot, emits
// Action values, and never touches esp_rtl_sdr, SD, or decoder internals
// directly -- mirrors adsb_dashboard.hpp's enter/leave/draw/update/
// set_live_snapshot/handle_touch shape.
namespace orcsdr::pocsag {

struct Settings {
  uint32_t frequency_hz = 0;
  // 0 = AUTO; otherwise a manual override matching Baud's b512/b1200/b2400.
  uint16_t baud_bps = 0;
  // 0 = AUTO, 1 = NORMAL, 2 = INVERTED.
  uint8_t polarity_mode = 0;
  // pager_charset::Charset: national characters applied to pages received from now on.
  uint8_t charset = 0;
  // Range the frequency editor accepts (the receiver's tuning range); 0 = not set.
  uint32_t min_frequency_hz = 0;
  uint32_t max_frequency_hz = 0;
  uint32_t home_vfo_frequency_hz = 0;  // Last valid Home dial used before opening POCSAG.
};

// Matches the LIVE view's visible row count (draw_live() shows at most 12);
// deeper history belongs in the SD-backed archive (Phase 10.3), not a larger
// RAM-resident snapshot.
constexpr size_t kRecentMessageCapacity = 12;
constexpr size_t kPageHistoryCapacity = 96;

struct DisplayMessage {
  uint64_t timestamp_ms = 0;
  uint32_t frequency_hz = 0;
  uint32_t capcode = 0;
  uint8_t function = 0;
  MessageType type = MessageType::unknown;
  uint16_t baud = 0;
  bool inverted = false;
  bool is_flex = false;
  bool is_ermes = false;
  bool truncated = false;
  bool incomplete = false;       // transmission ended before the message did
  bool format_inferred = false;  // numeric/alpha chosen by looking at the payload
  bool encrypted = false;        // protocol-identified secure vector or documented cipher
  bool decrypted = false;        // decrypted via user-supplied /orcsdr/pocsag_keys.cfg
  uint8_t decrypt_status = 0;    // orcsdr::pocsag_keys::DecryptStatus
  bool decrypt_wildcard = false;
  pager_app::VectorType vector_type = pager_app::VectorType::unknown;
  pager_app::AppResult app{};
  orcsdr::flex::BinaryHeader flex_binary_header{};
  uint16_t payload_bit_len = 0;
  bool frag_gap = false;
  uint8_t duplicate_frags = 0;
  uint16_t corrected_bits = 0;
  uint16_t uncorrectable_words = 0;
  char text[kMaxMessageChars] = {};
  uint16_t text_length = 0;
  char raw_text[kMaxMessageChars] = {};
  uint16_t raw_text_length = 0;
  const char* original_text() const { return raw_text_length > 0 ? raw_text : text; }
  uint16_t original_length() const { return raw_text_length > 0 ? raw_text_length : text_length; }
};

// Matches the IDS view's visible row count. Read-only for now -- alias/
// group/watch/mute/notes editing is a separate, not-yet-implemented UI
// (phasing.md Phase 10.3).
constexpr size_t kIdentityCapacity = 12;
constexpr size_t kIdentityAliasLen = 20;
constexpr size_t kIdentityGroupLen = 12;

struct IdentitySummary {
  uint32_t frequency_hz = 0;
  uint32_t capcode = 0;
  char alias[kIdentityAliasLen] = {};
  char group[kIdentityGroupLen] = {};
  bool watched = false;
  bool muted = false;
  uint32_t hit_count = 0;
  uint64_t last_seen_ms = 0;
};

struct Snapshot {
  DisplayMessage messages[kRecentMessageCapacity]{};
  size_t message_count = 0;  // valid entries, index 0 = newest
  IdentitySummary identities[kIdentityCapacity]{};
  size_t identity_count = 0;
  Stats decoder_stats{};
  uint32_t revision = 0;
  bool receiving = false;

  // Authoritative current tuned frequency, refreshed on every publish --
  // NOT the Settings passed to enter(), which is only captured once and
  // goes stale the moment a scan (or any other retune) moves the radio.
  uint32_t frequency_hz = 0;

  // Channel-discovery scan progress (Phase 10.2 "FIND PAGERS"). While
  // scanning is true, the header shows scan progress instead of the normal
  // lock badge; scan_frequency_hz is whichever candidate is currently being
  // dwelled on.
  bool scanning = false;
  // Total configured candidates, including while idle. This makes it clear
  // which frequency profile FIND PAGERS will use before a scan starts.
  size_t candidate_count = 0;
  size_t scan_index = 0;
  size_t scan_count = 0;
  uint32_t scan_frequency_hz = 0;
  uint32_t scan_dwell_ms = 0;   // time on each channel; 0 = not stated
  bool scan_multipass = false;
  bool scan_holding = false;
  uint8_t monitor_mode = 0;    // 0=1-CH, 1=WATCHLIST, 2=DISCOVER
  uint8_t discover_scope = 0;  // 0..6 matching pocsag_verifier::DiscoverScope
  uint8_t watchlist_count = 0;
  uint8_t key_count = 0;
  uint16_t scan_pass = 0;
  uint16_t verified_count = 0;
  uint8_t dwell_preset = 0;
  bool burst_watch = false;
  uint32_t burst_center_hz = 0;
  uint32_t burst_ddc_hz = 0;
  uint32_t burst_rate_sps = 0;
  bool autolog_enabled = true;
  uint32_t channels_revision = 0;
  uint32_t watchlist_revision = 0;
  uint32_t capcodes_revision = 0;
  bool paging_only = true;
  char scan_source[36]{};
  char save_status[40]{};
  char db_match[48]{};
};

enum class ChannelFilter : uint8_t { all = 0, verified = 1, active = 2, hidden = 3, count = 4 };
enum class ChannelSort : uint8_t { verified = 0, freq = 1, rf = 2, label = 3, count = 4 };

constexpr size_t kChannelListCapacity = 64;
constexpr size_t kWatchlistDisplayCapacity = 8;
constexpr size_t kCapcodeListCapacity = 64;

struct WatchlistChip {
  uint32_t freq_hz = 0;
  uint8_t tier = 0;      // 0=unknown, 1=quiet, 2=rf, 3=sync, 4=pocsag
  uint8_t ratio_pct = 0;
  char callsign[12]{};
};

struct ChannelRow {
  uint32_t freq_hz = 0;
  uint8_t tier = 0;    // 0=QUIET, 1=RF ONLY, 2=WEAK, 3=VERIFIED
  uint8_t badge = 0;   // 0=QUIET, 1=RF ONLY, 2=PLAIN, 3=ENCRYPTED, 4=MIXED
  uint8_t protocol_mask = 0;  // bit0=POCSAG, bit1=FLEX
  uint8_t source = 0;
  uint8_t peak_ratio_pct = 0;
  bool in_watchlist = false;
  bool custom_label = false;
  bool hidden = false;
  uint16_t passes = 0;
  uint32_t valid = 0;
  uint32_t messages = 0;
  uint32_t plain_messages = 0;
  uint32_t encrypted_messages = 0;
  int16_t peak_dbfs_x10 = -1200;
  char callsign[12]{};
  char label[32]{};
  char service_code[8]{};
  char notes[48]{};
};

enum class View : uint8_t { live, pages, channels, capcodes, signal, count };
enum class InspectView : uint8_t { text = 0, hex, bits, header, app, count };

enum class Action : uint8_t {
  none,
  settings_changed,   // baud rate or polarity
  tune_requested,     // a frequency entered on the numpad (settings().frequency_hz)
  scan_requested,
  scan_cancelled,
  multipass_toggled,
  save_verified_requested,
  save_pages_requested,
  autolog_toggled,
  clear_pages_requested,
  mode_single_requested,
  mode_watchlist_requested,
  scope_changed,
  watchlist_toggled,
  dwell_cycled,
  burst_watch_toggled,
  channel_renamed,
  channel_notes_changed,
  channel_hide_toggled,
  paging_only_toggled,
  capcode_alias_changed,
  capcode_group_changed,
  capcode_watch_toggled,
  capcode_mute_toggled,
  exit,
};

void enter(const Settings& settings);
void leave();
void draw();
void update();
// How often the caller should hand over a fresh snapshot: faster while the Signal tab is animating.
uint32_t publish_interval_ms();
void set_live_snapshot(const Snapshot& snapshot);
const Snapshot* current_snapshot();   // null until the first publish (compact dashboard reads it)
void set_channel_list(const ChannelRow* rows, size_t count, uint32_t revision);
void set_watchlist_chips(const WatchlistChip* chips, size_t count, uint32_t revision);
void set_page_history(const DisplayMessage* pages, size_t count, uint32_t revision);
void set_capcode_list(const IdentitySummary* items, size_t count, uint32_t revision);
Action handle_touch(int32_t x, int32_t y);
const Settings& settings();
// Settings accepted elsewhere (serial): shown on the next update and kept by later touches.
void set_baud(uint16_t baud_bps);
void set_polarity(uint8_t mode);
void set_charset(uint8_t charset);
uint8_t selected_scope();
uint32_t toggled_watchlist_hz();
uint32_t edited_channel_hz();
uint32_t edited_capcode();
uint32_t edited_capcode_freq_hz();
const char* edited_text();
uint8_t view();
void set_view(View v);
void set_info_guide(bool open, uint8_t page);
void set_popup(uint8_t mode);
void set_channel_filter(ChannelFilter f);
ChannelFilter channel_filter();
void set_channel_sort(ChannelSort s);
ChannelSort channel_sort();
void set_channel_detail_popup(uint32_t freq_hz);
uint32_t channel_detail_popup_hz();
void set_page_filter(uint8_t filter);
bool select_page(size_t index);
void set_inspect_view(InspectView v);
InspectView inspect_view();
void set_inspect_profile(pager_app::InspectProfile p);
pager_app::InspectProfile inspect_profile();
void reset_inspector();
bool info_open();
uint8_t popup_mode();
bool active();
bool keypad_open();   // the frequency editor (shared numpad) is showing
// Fills the live snapshot with illustrative pages and counters for documentation screenshots (the UI
// documentation "demo" mode). Never called in normal operation; nothing in it was received.
void load_demo_snapshot(uint32_t frequency_hz);
bool self_check();
bool interaction_check();  // Explicit UI regression only; never called at boot.

}  // namespace orcsdr::pocsag

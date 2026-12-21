#pragma once

#include <cstddef>
#include <cstdint>

#include "rf_database.hpp"

namespace orcsdr::pocsag_verifier {

enum class CandidateSource : uint8_t {
  db_local = 0,
  db_nearby = 1,
  db_state = 2,
  scan_cfg = 3,
  us_default = 4,
};

enum class VerifyTier : uint8_t {
  quiet = 0,
  rf_only = 1,
  weak = 2,
  verified = 3,
};

enum class ChannelBadge : uint8_t {
  quiet = 0,
  rf_only = 1,
  plain = 2,
  encrypted = 3,
  mixed = 4,
};

constexpr uint8_t kProtoPocsag = 0x01;
constexpr uint8_t kProtoFlex = 0x02;
constexpr uint8_t kProtoErmes = 0x04;

enum class DwellPreset : uint8_t {
  fast_6s = 0,
  patient_30s = 1,
  deep_5m = 2,
  extreme_30m = 3,
  count = 4,
};

enum class MonitorMode : uint8_t {
  single = 0,
  watchlist = 1,
  discover = 2,
};

enum class DiscoverScope : uint8_t {
  local_db = 0,
  watchlist = 1,
  us_vhf = 2,
  us_uhf = 3,
  us_931 = 4,
  us_929 = 5,
  intl_amateur = 6,
  count = 7,
};

constexpr size_t kWatchlistCapacity = 8;
constexpr float kCarrierRatioThreshold = 0.30f;
constexpr uint32_t kFastProbeMinMs = 60;
constexpr uint32_t kFastProbeDwellMs = 150;
constexpr uint32_t kFastHoldInitialMs = 6000;
constexpr uint32_t kFastHoldExtendMs = 3000;
constexpr uint32_t kFastDiscoverHoldMaxMs = 15000;
constexpr uint32_t kFastFragHoldMaxMs = 20000;

struct Candidate {
  uint32_t freq_hz = 0;
  CandidateSource source = CandidateSource::us_default;
  bool in_watchlist = false;
  char callsign[12]{};
  char label[32]{};
  char service_code[8]{};
};

struct ChannelState {
  uint32_t freq_hz = 0;
  CandidateSource source = CandidateSource::us_default;
  bool in_watchlist = false;
  char callsign[12]{};
  char label[32]{};
  char service_code[8]{};
  char notes[48]{};
  uint16_t passes = 0;
  uint32_t valid = 0;
  uint32_t corrected = 0;
  uint32_t messages = 0;
  uint32_t plain_messages = 0;
  uint32_t encrypted_messages = 0;
  uint8_t protocol_mask = 0;
  bool custom_label = false;
  bool hidden = false;
  float peak_dbfs = -120.0f;
  float peak_in_channel_ratio = 0.0f;
};

uint32_t dwell_preset_ms(DwellPreset preset);
const char* dwell_preset_label(DwellPreset preset);
ChannelBadge classify_badge(uint32_t plain_messages, uint32_t encrypted_messages,
                            uint32_t valid, uint32_t corrected, float peak_in_channel_ratio);
const char* badge_label(ChannelBadge badge);

// Honest 4-tier verification using decoded POCSAG codewords and narrow
// in-channel energy ratio (never wideband AGC dBFS).
VerifyTier classify(uint32_t valid, uint32_t corrected, uint32_t messages,
                    float peak_in_channel_ratio);

const char* tier_label(VerifyTier tier);
const char* scope_label(DiscoverScope scope);

// FCC paging-service classification helpers to exclude voice/air-ground repeaters.
bool is_non_paging_service(const char* svc);
bool is_strict_paging_match(const rf_db::Match& m);
const char* service_code_desc(const char* svc);

// Builds a deduplicated, geography-respecting discovery list (Local DB mode).
size_t build_candidates(bool in_us, const rf_db::Match* db_matches, size_t db_count,
                        uint32_t user_county_fips, const uint32_t* cfg_freqs, size_t cfg_count,
                        const uint32_t* default_freqs, size_t default_count,
                        const rf_db::TunerRange& tuner, Candidate* out, size_t cap,
                        char* source_summary, size_t summary_cap,
                        bool paging_only = false);

// Builds a candidate list for any DiscoverScope, annotating DB callsigns/labels
// and marking channels present in watchlist_freqs.
size_t build_scope_candidates(DiscoverScope scope, bool in_us,
                              const rf_db::Match* db_matches, size_t db_count,
                              uint32_t user_county_fips,
                              const uint32_t* cfg_freqs, size_t cfg_count,
                              const uint32_t* default_freqs, size_t default_count,
                              const uint32_t* watchlist_freqs, size_t watchlist_count,
                              const rf_db::TunerRange& tuner, Candidate* out, size_t cap,
                              char* source_summary, size_t summary_cap,
                              bool paging_only = false);

// Watchlist management helpers (2.5 kHz frequency matching).
bool watchlist_contains(const uint32_t* wl, size_t count, uint32_t freq_hz);
bool watchlist_toggle(uint32_t* wl, size_t* count, size_t cap, uint32_t freq_hz);
size_t seed_default_watchlist(bool in_us, const rf_db::Match* db_matches, size_t db_count,
                              const uint32_t* cfg_freqs, size_t cfg_count,
                              const rf_db::TunerRange& tuner, uint32_t* wl_out,
                              size_t max_seed);
size_t format_watchlist_cfg(const uint32_t* wl, size_t count, char* out, size_t out_cap);

// Writes indices [0..count) sorted by VerifyTier desc, messages desc, valid desc,
// corrected desc, peak_in_channel_ratio desc, original index asc.
void rank_channels(const ChannelState* in, size_t count, size_t* out_order,
                   size_t* out_count, size_t cap);

// Prepends VERIFIED channels (with # callsign label comments) while preserving
// dwell_ms and existing non-duplicate user lines from existing_cfg.
size_t format_merged_scan_cfg(const ChannelState* channels, size_t count,
                              const char* existing_cfg, size_t existing_len,
                              uint32_t dwell_ms, char* out, size_t out_cap);

// Formats a single metadata-only CSV row (no message text or capcodes / PII).
size_t format_verified_csv_row(const ChannelState& ch, uint32_t timestamp_s,
                               const char* area_label, char* out, size_t out_cap);

// Metadata-only /orcsdr/pocsag_channels.csv persistence (custom labels, badges, protocols).
size_t format_channels_csv(const ChannelState* channels, size_t count, char* out, size_t out_cap);
size_t parse_channels_csv(const char* text, size_t len, ChannelState* out, size_t cap);
void merge_saved_channels(ChannelState* dst, size_t dst_count, const ChannelState* saved, size_t saved_count);

// Pure-math Wideband 960 kHz Burst Watch helpers.
struct WidebandBlock {
  uint32_t center_hz = 0;
  uint8_t member_indices[64]{};  // channel list indices; the builder takes at most 256 channels
  size_t member_count = 0;
};

// Listed channels closer than this to a block center are not watched (DC spike). Below 12.5 kHz so that the
// 12.5 kHz center shift leaves both neighbours on a 25 kHz raster watchable.
constexpr uint32_t kWidebandDcGuardHz = 12000u;
// Widest channel group for a sample rate such that every member stays inside the detector's usable bins.
uint32_t wideband_span_cap_hz(uint32_t rate_sps);

size_t build_wideband_blocks(const uint32_t* channels_hz, size_t count,
                             WidebandBlock* blocks_out, size_t max_blocks,
                             uint32_t max_span_hz = 1920000u);

uint32_t snap_paging_channel_hz(uint32_t raw_hz);

struct BurstHit {
  bool detected = false;
  bool unlisted = false;
  size_t channel_index = 0;
  uint32_t freq_hz = 0;
  float snr_db = 0.0f;
};

BurstHit detect_wideband_burst(const float* power_bins, size_t n_bins,
                               uint32_t sample_rate_sps,
                               const WidebandBlock& block,
                               const uint32_t* channels_hz, size_t channel_count,
                               float threshold_db = 9.0f,
                               bool allow_blind_discovery = false,
                               const uint32_t* excluded_hz = nullptr,
                               size_t excluded_count = 0);

// Carrier-triggered fast-retune state machine:
// probes each quiet channel for kFastProbeDwellMs (150 ms) and immediately promotes
// to a 6 s hold (+3 s extensions on valid/messages) when in_channel_ratio >= 0.30
// or POCSAG sync locks.
class FastScanner {
 public:
  struct StepAction {
    bool retune = false;
    uint32_t retune_hz = 0;
    bool record_sample = false;
    size_t sample_index = 0;
    uint32_t sample_hz = 0;
    bool pass_completed = false;
    uint16_t completed_pass = 0;
    bool finished = false;
  };

  void start(const uint32_t* channels_hz, size_t count, bool continuous,
             uint32_t max_hold_ms, uint32_t now_ms,
             uint32_t probe_dwell_ms = kFastProbeDwellMs);
  void stop();
  StepAction tick(uint32_t now_ms, float in_channel_ratio, bool locked,
                  uint32_t valid, uint32_t corrected, uint32_t messages,
                  bool frag_in_flight = false);

  bool active() const { return active_; }
  bool holding() const { return active_ && holding_; }
  size_t index() const { return index_; }
  size_t count() const { return count_; }
  uint16_t pass() const { return pass_; }
  uint32_t current_hz() const {
    return (active_ && index_ < count_) ? channels_[index_] : 0u;
  }

 private:
  static constexpr size_t kMaxChannels = 256;
  uint32_t channels_[kMaxChannels]{};
  size_t count_ = 0;
  size_t index_ = 0;
  uint16_t pass_ = 0;
  bool active_ = false;
  bool continuous_ = false;
  bool holding_ = false;
  uint32_t dwell_start_ms_ = 0;
  uint32_t hold_until_ms_ = 0;
  uint32_t max_hold_ms_ = 0;
  uint32_t max_hold_until_ms_ = 0;
  uint32_t probe_dwell_ms_ = kFastProbeDwellMs;
  uint32_t last_activity_count_ = 0;
  uint32_t frag_hold_until_ms_ = 0;
};

}  // namespace orcsdr::pocsag_verifier

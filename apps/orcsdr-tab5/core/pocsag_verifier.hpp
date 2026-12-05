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

struct Candidate {
  uint32_t freq_hz = 0;
  CandidateSource source = CandidateSource::us_default;
  char callsign[12]{};
  char label[32]{};
};

struct ChannelState {
  uint32_t freq_hz = 0;
  CandidateSource source = CandidateSource::us_default;
  char callsign[12]{};
  char label[32]{};
  uint16_t passes = 0;
  uint32_t valid = 0;
  uint32_t corrected = 0;
  uint32_t messages = 0;
  float peak_dbfs = -120.0f;
};

VerifyTier classify(uint32_t valid, uint32_t corrected, uint32_t messages, float peak_dbfs);

const char* tier_label(VerifyTier tier);

// Builds a deduplicated, geography-respecting discovery list.
// When in_us == true: merges local/nearby/statewide DB matches + scan_cfg + US defaults.
// When in_us == false: uses ONLY SD user systems (if any) + scan_cfg; falls back to
// default_freqs only when both are empty.
size_t build_candidates(bool in_us, const rf_db::Match* db_matches, size_t db_count,
                        uint32_t user_county_fips, const uint32_t* cfg_freqs, size_t cfg_count,
                        const uint32_t* default_freqs, size_t default_count,
                        const rf_db::TunerRange& tuner, Candidate* out, size_t cap,
                        char* source_summary, size_t summary_cap);

// Writes indices [0..count) sorted by VerifyTier desc, messages desc, valid desc,
// peak_dbfs desc, original index asc.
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

}  // namespace orcsdr::pocsag_verifier

#include "pocsag_verifier.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orcsdr::pocsag_verifier {
namespace {

bool freq_close(uint32_t a, uint32_t b) {
  const uint32_t diff = a > b ? (a - b) : (b - a);
  return diff <= 2500u;
}

void copy_str(char* dst, size_t cap, const char* src) {
  if (!dst || cap == 0) return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  std::snprintf(dst, cap, "%s", src);
}

void sanitize_csv_field(const char* src, char* dst, size_t cap) {
  if (!dst || cap == 0) return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t w = 0;
  for (size_t i = 0; src[i] != '\0' && w + 1 < cap; ++i) {
    char c = src[i];
    if (c == ',' || c == '\r' || c == '\n' || c == '"') c = ' ';
    dst[w++] = c;
  }
  dst[w] = '\0';
}

bool parse_cfg_line_freq_hz(const char* line, size_t len, uint32_t* out_hz) {
  if (!line || !out_hz) return false;
  size_t s = 0;
  while (s < len && (line[s] == ' ' || line[s] == '\t')) ++s;
  size_t e = s;
  while (e < len && line[e] != '#' && line[e] != ';' && line[e] != ' ' &&
         line[e] != '\t' && line[e] != '\r' && line[e] != '\n') {
    ++e;
  }
  if (e <= s) return false;
  char buf[32]{};
  if (e - s >= sizeof(buf)) return false;
  std::memcpy(buf, line + s, e - s);
  buf[e - s] = '\0';

  bool has_dot = false;
  for (size_t i = 0; buf[i]; ++i) {
    if (buf[i] == '.') {
      if (has_dot) return false;
      has_dot = true;
    } else if (buf[i] < '0' || buf[i] > '9') {
      return false;
    }
  }
  if (!has_dot) {
    char* end = nullptr;
    const unsigned long v = std::strtoul(buf, &end, 10);
    if (!end || *end != '\0' || v < 1000000ul) return false;
    *out_hz = static_cast<uint32_t>(v);
    return true;
  }
  char* end = nullptr;
  const double mhz = std::strtod(buf, &end);
  if (!end || *end != '\0' || mhz < 1.0 || mhz > 2000.0) return false;
  *out_hz = static_cast<uint32_t>(mhz * 1000000.0 + 0.5);
  return true;
}

}  // namespace

VerifyTier classify(uint32_t valid, uint32_t corrected, uint32_t messages, float peak_dbfs) {
  if (messages > 0 || valid >= 2) return VerifyTier::verified;
  if (valid == 1 || corrected > 0) return VerifyTier::weak;
  if (peak_dbfs > -55.0f) return VerifyTier::rf_only;
  return VerifyTier::quiet;
}

const char* tier_label(VerifyTier tier) {
  switch (tier) {
    case VerifyTier::verified: return "VERIFIED";
    case VerifyTier::weak: return "WEAK";
    case VerifyTier::rf_only: return "RF ONLY";
    default: return "QUIET";
  }
}

size_t build_candidates(bool in_us, const rf_db::Match* db_matches, size_t db_count,
                        uint32_t user_county_fips, const uint32_t* cfg_freqs, size_t cfg_count,
                        const uint32_t* default_freqs, size_t default_count,
                        const rf_db::TunerRange& tuner, Candidate* out, size_t cap,
                        char* source_summary, size_t summary_cap) {
  if (source_summary && summary_cap > 0) source_summary[0] = '\0';
  if (!out || cap == 0) return 0;

  size_t n = 0;
  bool used_db = false;
  bool used_cfg = false;
  bool used_defaults = false;

  auto add_candidate = [&](uint32_t hz, CandidateSource src, const char* callsign, const char* label) {
    if (hz == 0 || !tuner.allows(hz)) return false;
    for (size_t i = 0; i < n; ++i) {
      if (freq_close(out[i].freq_hz, hz)) return false;
    }
    if (n >= cap) return false;
    Candidate& c = out[n++];
    c = {};
    c.freq_hz = hz;
    c.source = src;
    copy_str(c.callsign, sizeof(c.callsign), callsign);
    copy_str(c.label, sizeof(c.label), label);
    return true;
  };

  // 1. DB matches (SD user systems always allowed; FCC DB only when in_us)
  if (db_matches && db_count > 0) {
    size_t state_added = 0;
    for (size_t i = 0; i < db_count && n < cap; ++i) {
      const rf_db::Match& m = db_matches[i];
      if (!in_us && m.source != rf_db::Source::sd_user_system) continue;
      CandidateSource src = CandidateSource::db_local;
      if (m.source != rf_db::Source::sd_user_system) {
        if (user_county_fips != 0 && m.county_fips == user_county_fips) {
          src = CandidateSource::db_local;
        } else if (i < 16) {
          src = CandidateSource::db_nearby;
        } else {
          src = CandidateSource::db_state;
          if (state_added >= 24) continue;
        }
      }
      const char* lbl = m.entity_name[0] ? m.entity_name : "FCC Paging";
      if (add_candidate(m.freq_hz, src, m.callsign, lbl)) {
        used_db = true;
        if (src == CandidateSource::db_state) ++state_added;
      }
    }
  }

  // 2. User /orcsdr/pocsag_scan.cfg entries
  if (cfg_freqs && cfg_count > 0) {
    for (size_t i = 0; i < cfg_count && n < cap; ++i) {
      if (add_candidate(cfg_freqs[i], CandidateSource::scan_cfg, "", "pocsag_scan.cfg")) {
        used_cfg = true;
      }
    }
  }

  // 3. Built-in US VHF paging defaults:
  //    - Inside US: always merge so users still catch standard national VHF pagers.
  //    - Outside US: ONLY if neither SD systems nor scan.cfg provided any channel.
  if (default_freqs && default_count > 0 && (in_us || n == 0)) {
    for (size_t i = 0; i < default_count && n < cap; ++i) {
      if (add_candidate(default_freqs[i], CandidateSource::us_default, "",
                        in_us ? "US VHF default" : "Default VHF")) {
        used_defaults = true;
      }
    }
  }

  if (source_summary && summary_cap > 0) {
    if (!in_us) {
      if (used_db && used_cfg) copy_str(source_summary, summary_cap, "SD sys + scan.cfg");
      else if (used_cfg) copy_str(source_summary, summary_cap, "pocsag_scan.cfg");
      else if (used_db) copy_str(source_summary, summary_cap, "SD systems");
      else copy_str(source_summary, summary_cap, "No scan.cfg (defaults)");
    } else {
      if (used_db && used_cfg) copy_str(source_summary, summary_cap, "Local DB + scan.cfg");
      else if (used_db) copy_str(source_summary, summary_cap, "Local DB + defaults");
      else if (used_cfg) copy_str(source_summary, summary_cap, "pocsag_scan.cfg");
      else if (used_defaults) copy_str(source_summary, summary_cap, "US VHF defaults");
      else copy_str(source_summary, summary_cap, "No channels");
    }
  }
  return n;
}

void rank_channels(const ChannelState* in, size_t count, size_t* out_order,
                   size_t* out_count, size_t cap) {
  if (out_count) *out_count = 0;
  if (!in || !out_order || !out_count || count == 0 || cap == 0) return;
  const size_t n = std::min(count, cap);
  for (size_t i = 0; i < n; ++i) out_order[i] = i;
  // Note: if count > cap, rank across all `count` by keeping a temp or sorting indices if count <= 256
  size_t idx[256]{};
  const size_t total = std::min<size_t>(count, 256);
  for (size_t i = 0; i < total; ++i) idx[i] = i;
  std::sort(idx, idx + total, [&](size_t a, size_t b) {
    const ChannelState& ca = in[a];
    const ChannelState& cb = in[b];
    const auto ta = static_cast<uint8_t>(classify(ca.valid, ca.corrected, ca.messages, ca.peak_dbfs));
    const auto tb = static_cast<uint8_t>(classify(cb.valid, cb.corrected, cb.messages, cb.peak_dbfs));
    if (ta != tb) return ta > tb;
    if (ca.messages != cb.messages) return ca.messages > cb.messages;
    if (ca.valid != cb.valid) return ca.valid > cb.valid;
    if (ca.corrected != cb.corrected) return ca.corrected > cb.corrected;
    if (ca.peak_dbfs != cb.peak_dbfs) return ca.peak_dbfs > cb.peak_dbfs;
    return a < b;
  });
  const size_t out_n = std::min(total, cap);
  for (size_t i = 0; i < out_n; ++i) out_order[i] = idx[i];
  *out_count = out_n;
}

size_t format_merged_scan_cfg(const ChannelState* channels, size_t count,
                              const char* existing_cfg, size_t existing_len,
                              uint32_t dwell_ms, char* out, size_t out_cap) {
  if (!out || out_cap == 0) return 0;
  size_t pos = 0;
  auto append = [&](const char* str) {
    if (!str || pos + 1 >= out_cap) return;
    const int n = std::snprintf(out + pos, out_cap - pos, "%s", str);
    if (n > 0) pos += std::min<size_t>(static_cast<size_t>(n), out_cap - 1 - pos);
  };

  uint32_t verified_freqs[64]{};
  size_t verified_n = 0;
  append("# OrcSDR POCSAG scan list\n");
  if (dwell_ms >= 1000u && dwell_ms <= 30000u) {
    char dbuf[32]{};
    std::snprintf(dbuf, sizeof(dbuf), "dwell_ms=%lu\n", static_cast<unsigned long>(dwell_ms));
    append(dbuf);
  }
  append("# VERIFIED local channels\n");
  if (channels) {
    for (size_t i = 0; i < count && verified_n < 64; ++i) {
      const ChannelState& c = channels[i];
      if (classify(c.valid, c.corrected, c.messages, c.peak_dbfs) != VerifyTier::verified) {
        continue;
      }
      bool dup = false;
      for (size_t k = 0; k < verified_n; ++k) {
        if (freq_close(verified_freqs[k], c.freq_hz)) { dup = true; break; }
      }
      if (dup) continue;
      verified_freqs[verified_n++] = c.freq_hz;
      char line[96]{};
      const char* cs = c.callsign[0] ? c.callsign : "VERIFIED";
      const char* lbl = c.label[0] ? c.label : "POCSAG";
      std::snprintf(line, sizeof(line), "%.4f  # %s %s (%lu msgs, %lu valid)\n",
                    static_cast<double>(c.freq_hz) / 1000000.0, cs, lbl,
                    static_cast<unsigned long>(c.messages), static_cast<unsigned long>(c.valid));
      append(line);
    }
  }

  if (existing_cfg && existing_len > 0) {
    append("# Preserved user entries\n");
    size_t i = 0;
    while (i < existing_len) {
      size_t line_end = i;
      while (line_end < existing_len && existing_cfg[line_end] != '\n') ++line_end;
      size_t trimmed_end = line_end;
      while (trimmed_end > i && existing_cfg[trimmed_end - 1] == '\r') --trimmed_end;
      const char* line = existing_cfg + i;
      const size_t llen = trimmed_end - i;
      i = (line_end < existing_len) ? (line_end + 1) : existing_len;
      if (llen == 0) continue;
      // Skip our own generated headers and dwell_ms (already emitted at top)
      if (std::strncmp(line, "# OrcSDR POCSAG scan list", 25) == 0 ||
          std::strncmp(line, "# VERIFIED local channels", 25) == 0 ||
          std::strncmp(line, "# Preserved user entries", 24) == 0 ||
          std::strncmp(line, "dwell_ms=", 9) == 0) {
        continue;
      }
      uint32_t parsed_hz = 0;
      if (parse_cfg_line_freq_hz(line, llen, &parsed_hz)) {
        bool dup = false;
        for (size_t k = 0; k < verified_n; ++k) {
          if (freq_close(verified_freqs[k], parsed_hz)) { dup = true; break; }
        }
        if (dup) continue;
      }
      if (pos + llen + 2 < out_cap) {
        std::memcpy(out + pos, line, llen);
        pos += llen;
        out[pos++] = '\n';
        out[pos] = '\0';
      }
    }
  }
  out[pos] = '\0';
  return pos;
}

size_t format_verified_csv_row(const ChannelState& ch, uint32_t timestamp_s,
                               const char* area_label, char* out, size_t out_cap) {
  if (!out || out_cap == 0) return 0;
  char cs[12]{}, lbl[32]{}, area[40]{};
  sanitize_csv_field(ch.callsign, cs, sizeof(cs));
  sanitize_csv_field(ch.label, lbl, sizeof(lbl));
  sanitize_csv_field(area_label ? area_label : "", area, sizeof(area));
  const VerifyTier tier = classify(ch.valid, ch.corrected, ch.messages, ch.peak_dbfs);
  const int n = std::snprintf(
      out, out_cap, "%lu,%.4f,%s,%s,%s,%s,%u,%lu,%lu,%lu,%.1f\n",
      static_cast<unsigned long>(timestamp_s),
      static_cast<double>(ch.freq_hz) / 1000000.0,
      tier_label(tier), cs, lbl, area,
      static_cast<unsigned>(ch.passes),
      static_cast<unsigned long>(ch.valid),
      static_cast<unsigned long>(ch.corrected),
      static_cast<unsigned long>(ch.messages),
      static_cast<double>(ch.peak_dbfs));
  if (n <= 0) {
    out[0] = '\0';
    return 0;
  }
  return std::min<size_t>(static_cast<size_t>(n), out_cap - 1);
}

}  // namespace orcsdr::pocsag_verifier

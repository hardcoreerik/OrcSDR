#include "pocsag_verifier.hpp"

#include <algorithm>
#include <cmath>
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
  const size_t n = std::min(std::strlen(src), cap - 1);
  std::memcpy(dst, src, n);
  dst[n] = '\0';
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

const rf_db::Match* find_db_match_for_freq(bool in_us, const rf_db::Match* db_matches,
                                           size_t db_count, uint32_t hz) {
  if (!db_matches || db_count == 0) return nullptr;
  for (size_t i = 0; i < db_count; ++i) {
    if (!in_us && db_matches[i].source != rf_db::Source::sd_user_system) continue;
    if (freq_close(db_matches[i].freq_hz, hz)) return &db_matches[i];
  }
  return nullptr;
}

void annotate_watchlist(Candidate* out, size_t n, const uint32_t* wl, size_t wl_count) {
  if (!out) return;
  for (size_t i = 0; i < n; ++i) {
    out[i].in_watchlist = watchlist_contains(wl, wl_count, out[i].freq_hz);
  }
}

}  // namespace

VerifyTier classify(uint32_t valid, uint32_t corrected, uint32_t messages,
                    float peak_in_channel_ratio) {
  if (messages > 0 || valid >= 2) return VerifyTier::verified;
  if (valid == 1 || corrected > 0) return VerifyTier::weak;
  if (peak_in_channel_ratio >= kCarrierRatioThreshold) return VerifyTier::rf_only;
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

const char* scope_label(DiscoverScope scope) {
  switch (scope) {
    case DiscoverScope::local_db: return "LOCAL DB";
    case DiscoverScope::watchlist: return "WATCHLIST";
    case DiscoverScope::us_vhf: return "152/158 VHF";
    case DiscoverScope::us_uhf: return "454/462 UHF";
    case DiscoverScope::us_931: return "931 MHz";
    case DiscoverScope::us_929: return "929 MHz";
    case DiscoverScope::intl_amateur: return "INTL/HAM";
    default: return "LOCAL DB";
  }
}

bool is_non_paging_service(const char* svc) {
  if (!svc || !svc[0]) return false;
  return std::strcmp(svc, "CG") == 0 || std::strcmp(svc, "YG") == 0 || std::strcmp(svc, "YW") == 0;
}

bool is_strict_paging_match(const rf_db::Match& m) {
  if (is_non_paging_service(m.service_code)) return false;
  if (m.source == rf_db::Source::sd_user_system) return true;
  if (std::strcmp(m.service_code, "CP") == 0 || std::strcmp(m.service_code, "CZ") == 0 ||
      std::strcmp(m.service_code, "GC") == 0 || std::strcmp(m.service_code, "GS") == 0 ||
      std::strcmp(m.service_code, "PW") == 0 || std::strcmp(m.service_code, "IK") == 0) {
    return true;
  }
  if (m.freq_hz >= 929000000u && m.freq_hz <= 932000000u) return true;
  if (freq_close(m.freq_hz, 152007500u) || freq_close(m.freq_hz, 157450000u) ||
      freq_close(m.freq_hz, 163250000u)) {
    return true;
  }
  return false;
}

const char* service_code_desc(const char* svc) {
  if (!svc || !svc[0]) return "Preset / User";
  if (std::strcmp(svc, "PW") == 0) return "Pub Safety Paging";
  if (std::strcmp(svc, "GS") == 0 || std::strcmp(svc, "GC") == 0) return "929 MHz Paging";
  if (std::strcmp(svc, "CP") == 0 || std::strcmp(svc, "CZ") == 0) return "Dedicated Paging";
  if (std::strcmp(svc, "IK") == 0) return "Commercial Paging";
  if (std::strcmp(svc, "CD") == 0) return "Part 22 Paging/Radio";
  if (std::strcmp(svc, "IG") == 0) return "Business On-Site";
  return svc;
}

bool watchlist_contains(const uint32_t* wl, size_t count, uint32_t freq_hz) {
  if (!wl || freq_hz == 0) return false;
  for (size_t i = 0; i < count; ++i) {
    if (freq_close(wl[i], freq_hz)) return true;
  }
  return false;
}

bool watchlist_toggle(uint32_t* wl, size_t* count, size_t cap, uint32_t freq_hz) {
  if (!wl || !count || cap == 0 || freq_hz == 0) return false;
  for (size_t i = 0; i < *count; ++i) {
    if (freq_close(wl[i], freq_hz)) {
      for (size_t j = i + 1; j < *count; ++j) wl[j - 1] = wl[j];
      --(*count);
      wl[*count] = 0;
      return true;
    }
  }
  if (*count >= cap) return false;
  wl[*count] = freq_hz;
  ++(*count);
  return true;
}

size_t seed_default_watchlist(bool in_us, const rf_db::Match* db_matches, size_t db_count,
                              const uint32_t* cfg_freqs, size_t cfg_count,
                              const rf_db::TunerRange& tuner, uint32_t* wl_out,
                              size_t max_seed) {
  if (!wl_out || max_seed == 0) return 0;
  size_t n = 0;
  auto push = [&](uint32_t hz) {
    if (n >= max_seed || hz == 0 || !tuner.allows(hz)) return;
    if (watchlist_contains(wl_out, n, hz)) return;
    wl_out[n++] = hz;
  };
  if (db_matches && db_count > 0) {
    for (int pass = 0; pass < 2 && n < max_seed; ++pass) {
      for (size_t i = 0; i < db_count && n < max_seed; ++i) {
        if (!in_us && db_matches[i].source != rf_db::Source::sd_user_system) continue;
        if (is_non_paging_service(db_matches[i].service_code)) continue;
        const bool strict = is_strict_paging_match(db_matches[i]);
        if ((pass == 0 && !strict) || (pass == 1 && strict)) continue;
        push(db_matches[i].freq_hz);
      }
    }
  }
  if (cfg_freqs && cfg_count > 0) {
    for (size_t i = 0; i < cfg_count && n < max_seed; ++i) {
      push(cfg_freqs[i]);
    }
  }
  return n;
}

size_t format_watchlist_cfg(const uint32_t* wl, size_t count, char* out, size_t out_cap) {
  if (!out || out_cap == 0) return 0;
  size_t pos = 0;
  const int hdr = std::snprintf(out, out_cap, "# OrcSDR POCSAG Watchlist\n");
  if (hdr > 0) pos = std::min<size_t>(static_cast<size_t>(hdr), out_cap - 1);
  if (wl) {
    for (size_t i = 0; i < count && pos + 16 < out_cap; ++i) {
      if (wl[i] == 0) continue;
      const int n = std::snprintf(out + pos, out_cap - pos, "%.4f\n",
                                  static_cast<double>(wl[i]) / 1000000.0);
      if (n > 0) pos += std::min<size_t>(static_cast<size_t>(n), out_cap - 1 - pos);
    }
  }
  out[pos] = '\0';
  return pos;
}

size_t build_candidates(bool in_us, const rf_db::Match* db_matches, size_t db_count,
                        uint32_t user_county_fips, const uint32_t* cfg_freqs, size_t cfg_count,
                        const uint32_t* default_freqs, size_t default_count,
                        const rf_db::TunerRange& tuner, Candidate* out, size_t cap,
                        char* source_summary, size_t summary_cap, bool paging_only) {
  if (source_summary && summary_cap > 0) source_summary[0] = '\0';
  if (!out || cap == 0) return 0;

  size_t n = 0;
  bool used_db = false;
  bool used_cfg = false;
  bool used_defaults = false;

  auto add_candidate = [&](uint32_t hz, CandidateSource src, const char* callsign,
                           const char* label, const char* svc) {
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
    copy_str(c.service_code, sizeof(c.service_code), svc);
    return true;
  };

  if (db_matches && db_count > 0) {
    size_t state_added = 0;
    for (size_t i = 0; i < db_count && n < cap; ++i) {
      const rf_db::Match& m = db_matches[i];
      if (!in_us && m.source != rf_db::Source::sd_user_system) continue;
      if (is_non_paging_service(m.service_code)) continue;
      if (paging_only && !is_strict_paging_match(m)) continue;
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
      if (add_candidate(m.freq_hz, src, m.callsign, lbl, m.service_code)) {
        used_db = true;
        if (src == CandidateSource::db_state) ++state_added;
      }
    }
  }

  if (cfg_freqs && cfg_count > 0) {
    for (size_t i = 0; i < cfg_count && n < cap; ++i) {
      if (add_candidate(cfg_freqs[i], CandidateSource::scan_cfg, "", "pocsag_scan.cfg", "")) {
        used_cfg = true;
      }
    }
  }

  if (in_us) {
    struct NatPreset { uint32_t hz; const char* svc; const char* label; };
    static constexpr NatPreset kNationwidePresets[] = {
        {929612500u, "GS", "Spok / USA Mobility 929"},
        {929662500u, "GS", "Spok / USA Mobility Nat"},
        {929937500u, "GS", "Spok / AMS Nationwide"},
        {931862500u, "CD", "Spok / Multi-Hospital"},
        {931887500u, "CD", "Nationwide 931 FLEX"},
        {931912500u, "CD", "Nationwide 931 FLEX"},
        {931937500u, "CD", "AMS / Nationwide 931"},
    };
    for (const auto& p : kNationwidePresets) {
      if (add_candidate(p.hz, CandidateSource::us_default, "", p.label, p.svc)) {
        used_defaults = true;
      }
    }
  }

  if (default_freqs && default_count > 0 && (in_us || n == 0)) {
    for (size_t i = 0; i < default_count && n < cap; ++i) {
      if (add_candidate(default_freqs[i], CandidateSource::us_default, "",
                        in_us ? "US VHF default" : "Default VHF", "")) {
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

size_t build_scope_candidates(DiscoverScope scope, bool in_us,
                              const rf_db::Match* db_matches, size_t db_count,
                              uint32_t user_county_fips,
                              const uint32_t* cfg_freqs, size_t cfg_count,
                              const uint32_t* default_freqs, size_t default_count,
                              const uint32_t* watchlist_freqs, size_t watchlist_count,
                              const rf_db::TunerRange& tuner, Candidate* out, size_t cap,
                              char* source_summary, size_t summary_cap, bool paging_only) {
  if (source_summary && summary_cap > 0) source_summary[0] = '\0';
  if (!out || cap == 0) return 0;

  if (scope == DiscoverScope::local_db) {
    const size_t n = build_candidates(in_us, db_matches, db_count, user_county_fips,
                                      cfg_freqs, cfg_count, default_freqs, default_count,
                                      tuner, out, cap, source_summary, summary_cap, paging_only);
    annotate_watchlist(out, n, watchlist_freqs, watchlist_count);
    return n;
  }

  size_t n = 0;
  auto push = [&](uint32_t hz, CandidateSource fallback_src, const char* fallback_lbl) {
    if (hz == 0 || !tuner.allows(hz) || n >= cap) return;
    for (size_t i = 0; i < n; ++i) {
      if (freq_close(out[i].freq_hz, hz)) return;
    }
    Candidate& c = out[n++];
    c = {};
    c.freq_hz = hz;
    const rf_db::Match* m = find_db_match_for_freq(in_us, db_matches, db_count, hz);
    if (m) {
      c.source = (user_county_fips != 0 && m->county_fips == user_county_fips)
                     ? CandidateSource::db_local
                     : CandidateSource::db_nearby;
      copy_str(c.callsign, sizeof(c.callsign), m->callsign);
      copy_str(c.label, sizeof(c.label), m->entity_name[0] ? m->entity_name : fallback_lbl);
      copy_str(c.service_code, sizeof(c.service_code), m->service_code);
    } else {
      c.source = fallback_src;
      copy_str(c.label, sizeof(c.label), fallback_lbl);
    }
  };

  if (scope == DiscoverScope::watchlist) {
    if (watchlist_freqs) {
      for (size_t i = 0; i < watchlist_count && n < cap; ++i) {
        push(watchlist_freqs[i], CandidateSource::scan_cfg, "Watchlist");
      }
    }
    copy_str(source_summary, summary_cap, "Watchlist");
  } else if (scope == DiscoverScope::us_vhf) {
    if (default_freqs) {
      for (size_t i = 0; i < default_count && n < cap; ++i) {
        push(default_freqs[i], CandidateSource::us_default, "US VHF paging");
      }
    }
    copy_str(source_summary, summary_cap, "152/158 MHz VHF");
  } else if (scope == DiscoverScope::us_uhf) {
    for (uint32_t ch = 0; ch < 8 && n < cap; ++ch) {
      push(462750000u + ch * 25000u, CandidateSource::us_default, "462 MHz UHF paging");
    }
    for (uint32_t ch = 0; ch < 26 && n < cap; ++ch) {
      push(454025000u + ch * 25000u, CandidateSource::us_default, "454 MHz UHF paging");
    }
    copy_str(source_summary, summary_cap, "454/462 UHF (34 ch)");
  } else if (scope == DiscoverScope::us_931 || scope == DiscoverScope::us_929) {
    const uint32_t base = (scope == DiscoverScope::us_931) ? 931012500u : 929012500u;
    const char* band_lbl = (scope == DiscoverScope::us_931) ? "931 MHz paging" : "929 MHz paging";
    for (uint32_t ch = 0; ch < 40 && n < cap; ++ch) {
      push(base + ch * 25000u, CandidateSource::us_default, band_lbl);
    }
    copy_str(source_summary, summary_cap, (scope == DiscoverScope::us_931) ? "931 MHz (40 ch)" : "929 MHz (40 ch)");
  } else if (scope == DiscoverScope::intl_amateur) {
    if (db_matches) {
      for (size_t i = 0; i < db_count && n < cap; ++i) {
        if (db_matches[i].source == rf_db::Source::sd_user_system) {
          push(db_matches[i].freq_hz, CandidateSource::scan_cfg,
               db_matches[i].entity_name[0] ? db_matches[i].entity_name : "SD system");
        }
      }
    }
    if (cfg_freqs) {
      for (size_t i = 0; i < cfg_count && n < cap; ++i) {
        push(cfg_freqs[i], CandidateSource::scan_cfg, "pocsag_scan.cfg");
      }
    }
    struct IntlPreset { uint32_t hz; const char* label; };
    static constexpr IntlPreset kIntlPresets[] = {
        {439987500u, "DAPNET EU/IARU"},
        {439950000u, "DAPNET Alt"},
        {153350000u, "UK Paging"},
        {466075000u, "EU UHF Paging"},
        {148812500u, "AU VHF Paging"},
    };
    for (const auto& p : kIntlPresets) {
      push(p.hz, CandidateSource::scan_cfg, p.label);
    }
    copy_str(source_summary, summary_cap, "Intl / DAPNET");
  }

  annotate_watchlist(out, n, watchlist_freqs, watchlist_count);
  return n;
}

void rank_channels(const ChannelState* in, size_t count, size_t* out_order,
                   size_t* out_count, size_t cap) {
  if (out_count) *out_count = 0;
  if (!in || !out_order || !out_count || count == 0 || cap == 0) return;
  size_t idx[256]{};
  const size_t total = std::min<size_t>(count, 256);
  for (size_t i = 0; i < total; ++i) idx[i] = i;
  std::sort(idx, idx + total, [&](size_t a, size_t b) {
    const ChannelState& ca = in[a];
    const ChannelState& cb = in[b];
    const auto ta = static_cast<uint8_t>(
        classify(ca.valid, ca.corrected, ca.messages, ca.peak_in_channel_ratio));
    const auto tb = static_cast<uint8_t>(
        classify(cb.valid, cb.corrected, cb.messages, cb.peak_in_channel_ratio));
    if (ta != tb) return ta > tb;
    if (ca.messages != cb.messages) return ca.messages > cb.messages;
    if (ca.valid != cb.valid) return ca.valid > cb.valid;
    if (ca.corrected != cb.corrected) return ca.corrected > cb.corrected;
    if (ca.peak_in_channel_ratio != cb.peak_in_channel_ratio) {
      return ca.peak_in_channel_ratio > cb.peak_in_channel_ratio;
    }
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
      if (classify(c.valid, c.corrected, c.messages, c.peak_in_channel_ratio) !=
          VerifyTier::verified) {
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
  const VerifyTier tier =
      classify(ch.valid, ch.corrected, ch.messages, ch.peak_in_channel_ratio);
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

uint32_t dwell_preset_ms(DwellPreset preset) {
  switch (preset) {
    case DwellPreset::patient_30s: return 30000u;
    case DwellPreset::deep_5m: return 300000u;
    case DwellPreset::extreme_30m: return 1800000u;
    default: return 6000u;
  }
}

const char* dwell_preset_label(DwellPreset preset) {
  switch (preset) {
    case DwellPreset::patient_30s: return "PAT 30s";
    case DwellPreset::deep_5m: return "DEEP 5m";
    case DwellPreset::extreme_30m: return "EXT 30m";
    default: return "FAST 6s";
  }
}

ChannelBadge classify_badge(uint32_t plain_messages, uint32_t encrypted_messages,
                            uint32_t valid, uint32_t corrected, float peak_in_channel_ratio) {
  if (plain_messages > 0 && encrypted_messages > 0) return ChannelBadge::mixed;
  if (plain_messages > 0) return ChannelBadge::plain;
  if (encrypted_messages > 0) return ChannelBadge::encrypted;
  if (valid >= 2 || (valid >= 1 && corrected >= 1)) return ChannelBadge::plain;
  if (peak_in_channel_ratio >= kCarrierRatioThreshold) return ChannelBadge::rf_only;
  return ChannelBadge::quiet;
}

const char* badge_label(ChannelBadge badge) {
  switch (badge) {
    case ChannelBadge::mixed: return "MIXED";
    case ChannelBadge::plain: return "PLAIN";
    case ChannelBadge::encrypted: return "ENCRYPTED";
    case ChannelBadge::rf_only: return "RF ONLY";
    default: return "QUIET";
  }
}

size_t format_channels_csv(const ChannelState* channels, size_t count, char* out, size_t out_cap) {
  if (!out || out_cap == 0) return 0;
  size_t pos = 0;
  const int hdr = std::snprintf(
      out, out_cap,
      "freq_hz,badge,proto,custom,passes,plain,enc,valid,peak_ratio_pct,peak_dbfs_x10,label,hidden,notes\n");
  if (hdr > 0) pos = std::min<size_t>(static_cast<size_t>(hdr), out_cap - 1);
  if (channels) {
    for (size_t i = 0; i < count && pos + 160 < out_cap; ++i) {
      const ChannelState& c = channels[i];
      if (c.freq_hz == 0) continue;
      if (!c.custom_label && !c.hidden && c.notes[0] == '\0' && c.passes == 0 &&
          c.valid == 0 && c.messages == 0 && c.plain_messages == 0 && c.encrypted_messages == 0) {
        continue;
      }
      const ChannelBadge badge = classify_badge(c.plain_messages, c.encrypted_messages, c.valid,
                                                c.corrected, c.peak_in_channel_ratio);
      char lbl[32]{};
      char notes[48]{};
      sanitize_csv_field(c.label, lbl, sizeof(lbl));
      sanitize_csv_field(c.notes, notes, sizeof(notes));
      const int ratio_pct = static_cast<int>(std::clamp(c.peak_in_channel_ratio, 0.0f, 1.0f) * 100.0f + 0.5f);
      const int dbfs_x10 = static_cast<int>(c.peak_dbfs * 10.0f + (c.peak_dbfs >= 0 ? 0.5f : -0.5f));
      const int n = std::snprintf(
          out + pos, out_cap - pos,
          "%lu,%u,%u,%u,%u,%lu,%lu,%lu,%d,%d,%s,%u,%s\n",
          static_cast<unsigned long>(c.freq_hz),
          static_cast<unsigned>(badge),
          static_cast<unsigned>(c.protocol_mask),
          c.custom_label ? 1u : 0u,
          static_cast<unsigned>(c.passes),
          static_cast<unsigned long>(c.plain_messages),
          static_cast<unsigned long>(c.encrypted_messages),
          static_cast<unsigned long>(c.valid),
          ratio_pct,
          dbfs_x10,
          lbl,
          c.hidden ? 1u : 0u,
          notes);
      if (n > 0) pos += std::min<size_t>(static_cast<size_t>(n), out_cap - 1 - pos);
    }
  }
  out[pos] = '\0';
  return pos;
}

size_t parse_channels_csv(const char* text, size_t len, ChannelState* out, size_t cap) {
  if (!text || !out || cap == 0) return 0;
  size_t count = 0;
  size_t i = 0;
  while (i < len && count < cap) {
    size_t line_end = i;
    while (line_end < len && text[line_end] != '\n') ++line_end;
    size_t trimmed = line_end;
    while (trimmed > i && text[trimmed - 1] == '\r') --trimmed;
    const char* line = text + i;
    const size_t llen = trimmed - i;
    i = (line_end < len) ? (line_end + 1) : len;
    if (llen == 0 || line[0] == '#' || std::strncmp(line, "freq_hz,", 8) == 0) continue;

    // Split up to 13 comma-separated fields cleanly into a bounded stack copy (v1=11 cols, v2=13 cols).
    char buf[240]{};
    const size_t blen = std::min(llen, sizeof(buf) - 1);
    std::memcpy(buf, line, blen);
    buf[blen] = '\0';
    const char* fields[13]{};
    size_t nf = 0;
    char* p = buf;
    fields[nf++] = p;
    while (*p && nf < 13) {
      if (*p == ',') {
        *p = '\0';
        fields[nf++] = p + 1;
      }
      ++p;
    }
    if (nf < 10) continue;
    const uint32_t hz = static_cast<uint32_t>(std::strtoul(fields[0], nullptr, 10));
    if (hz < 1000000u) continue;
    bool dup = false;
    for (size_t k = 0; k < count; ++k) {
      if (freq_close(out[k].freq_hz, hz)) { dup = true; break; }
    }
    if (dup) continue;
    ChannelState& c = out[count++];
    c = {};
    c.freq_hz = hz;
    c.protocol_mask = static_cast<uint8_t>(std::strtoul(fields[2], nullptr, 10));
    c.custom_label = std::strtoul(fields[3], nullptr, 10) != 0;
    c.passes = static_cast<uint16_t>(std::strtoul(fields[4], nullptr, 10));
    c.plain_messages = static_cast<uint32_t>(std::strtoul(fields[5], nullptr, 10));
    c.encrypted_messages = static_cast<uint32_t>(std::strtoul(fields[6], nullptr, 10));
    c.messages = c.plain_messages + c.encrypted_messages;
    c.valid = static_cast<uint32_t>(std::strtoul(fields[7], nullptr, 10));
    const unsigned long ratio_pct = std::strtoul(fields[8], nullptr, 10);
    c.peak_in_channel_ratio = std::clamp(static_cast<float>(ratio_pct) / 100.0f, 0.0f, 1.0f);
    const long dbfs_x10 = std::strtol(fields[9], nullptr, 10);
    c.peak_dbfs = static_cast<float>(dbfs_x10) / 10.0f;
    if (nf >= 11 && fields[10][0]) {
      copy_str(c.label, sizeof(c.label), fields[10]);
    }
    if (nf >= 12) {
      c.hidden = std::strtoul(fields[11], nullptr, 10) != 0;
    }
    if (nf >= 13 && fields[12][0]) {
      copy_str(c.notes, sizeof(c.notes), fields[12]);
    }
  }
  return count;
}

void merge_saved_channels(ChannelState* dst, size_t dst_count, const ChannelState* saved, size_t saved_count) {
  if (!dst || !saved) return;
  for (size_t i = 0; i < dst_count; ++i) {
    ChannelState& d = dst[i];
    for (size_t j = 0; j < saved_count; ++j) {
      const ChannelState& s = saved[j];
      if (!freq_close(d.freq_hz, s.freq_hz)) continue;
      if (s.custom_label && s.label[0]) {
        copy_str(d.label, sizeof(d.label), s.label);
        d.custom_label = true;
      }
      if (s.hidden) d.hidden = true;
      if (s.notes[0]) copy_str(d.notes, sizeof(d.notes), s.notes);
      if (s.service_code[0] && !d.service_code[0]) {
        copy_str(d.service_code, sizeof(d.service_code), s.service_code);
      }
      d.protocol_mask |= s.protocol_mask;
      d.passes = std::max(d.passes, s.passes);
      d.plain_messages = std::max(d.plain_messages, s.plain_messages);
      d.encrypted_messages = std::max(d.encrypted_messages, s.encrypted_messages);
      d.messages = std::max(d.messages, d.plain_messages + d.encrypted_messages);
      d.valid = std::max(d.valid, s.valid);
      if (s.peak_in_channel_ratio > d.peak_in_channel_ratio) {
        d.peak_in_channel_ratio = s.peak_in_channel_ratio;
      }
      if (s.peak_dbfs > d.peak_dbfs) d.peak_dbfs = s.peak_dbfs;
      break;
    }
  }
}

uint32_t wideband_span_cap_hz(uint32_t rate_sps) {
  // Twice the farthest offset whose whole search window fits detect_wideband_burst()'s usable bins.
  return rate_sps >= 2880000u ? 2800000u : 1900000u;
}

size_t build_wideband_blocks(const uint32_t* channels_hz, size_t count,
                             WidebandBlock* blocks_out, size_t max_blocks,
                             uint32_t max_span_hz) {
  if (!channels_hz || count == 0 || !blocks_out || max_blocks == 0) return 0;
  size_t idx[256]{};
  const size_t n = std::min<size_t>(count, 256);
  for (size_t i = 0; i < n; ++i) idx[i] = i;
  std::sort(idx, idx + n, [&](size_t a, size_t b) { return channels_hz[a] < channels_hz[b]; });

  const uint32_t span_cap = std::max<uint32_t>(200000u, max_span_hz);
  size_t nb = 0;
  size_t start = 0;
  while (start < n && nb < max_blocks) {
    const uint32_t min_hz = channels_hz[idx[start]];
    if (min_hz == 0) { ++start; continue; }
    size_t end = start + 1;
    while (end < n && (channels_hz[idx[end]] - min_hz) <= span_cap && (end - start) < 64) {
      ++end;
    }
    uint32_t center_hz = 0;
    // A center is good only if EVERY member is clear of DC and inside the usable bins. Try the middle, then nearby
    // 12.5 kHz steps; if none works, give the highest member to the next block. One member always succeeds.
    for (bool found = false;; --end) {
      const uint32_t mid_hz = min_hz + (channels_hz[idx[end - 1]] - min_hz) / 2u;
      for (const int32_t step : {0, 1, -1, 2, -2, 3, -3, 4, -4}) {
        center_hz = static_cast<uint32_t>(static_cast<int64_t>(mid_hz) + step * 12500);
        found = true;
        for (size_t k = start; k < end && found; ++k) {
          const uint32_t f = channels_hz[idx[k]];
          const uint32_t d = f > center_hz ? (f - center_hz) : (center_hz - f);
          found = d >= kWidebandDcGuardHz && d <= span_cap / 2u;
        }
        if (found) break;
      }
      if (found) break;
    }
    WidebandBlock& b = blocks_out[nb++];
    b = {};
    b.center_hz = center_hz;
    for (size_t k = start; k < end; ++k) b.member_indices[b.member_count++] = static_cast<uint8_t>(idx[k]);
    start = end;
  }
  return nb;
}

uint32_t snap_paging_channel_hz(uint32_t raw_hz) {
  if (raw_hz >= 928900000u && raw_hz <= 932100000u) {
    const int64_t k = std::llround(static_cast<double>(static_cast<int64_t>(raw_hz) - 929012500ll) / 25000.0);
    return static_cast<uint32_t>(929012500ll + k * 25000ll);
  }
  if (raw_hz >= 454000000u && raw_hz <= 463000000u) {
    const int64_t k = std::llround(static_cast<double>(raw_hz) / 25000.0);
    return static_cast<uint32_t>(k * 25000ll);
  }
  const int64_t k = std::llround(static_cast<double>(raw_hz) / 2500.0);
  return static_cast<uint32_t>(k * 2500ll);
}

BurstHit detect_wideband_burst(const float* power_bins, size_t n_bins,
                               uint32_t sample_rate_sps,
                               const WidebandBlock& block,
                               const uint32_t* channels_hz, size_t channel_count,
                               float threshold_db,
                               bool allow_blind_discovery,
                               const uint32_t* excluded_hz,
                               size_t excluded_count) {
  BurstHit hit{};
  if (!power_bins || n_bins < 64 || sample_rate_sps < 200000u ||
      block.member_count == 0 || !channels_hz) {
    return hit;
  }
  // Estimate noise floor using the 25th-percentile bin power across the usable central span
  // (83.3% below 2.88 MS/s, widening to 91.7% at 2.88-3.072 MS/s so outer 929/931 edges stay inside).
  const size_t span_lo = (sample_rate_sps >= 2880000u) ? (n_bins / 24) : (n_bins / 12);
  const size_t span_hi = n_bins - span_lo;
  float sorted_pw[256]{};
  size_t sample_n = 0;
  const size_t step = std::max<size_t>(1, (span_hi - span_lo) / 256);
  for (size_t b = span_lo; b < span_hi && sample_n < 256; b += step) {
    sorted_pw[sample_n++] = std::max(power_bins[b], 1e-12f);
  }
  if (sample_n == 0) return hit;
  std::sort(sorted_pw, sorted_pw + sample_n);
  const float noise_floor = std::max(sorted_pw[sample_n / 4], 1e-12f);

  const double hz_per_bin = static_cast<double>(sample_rate_sps) / static_cast<double>(n_bins);
  const int half_w = std::max(1, static_cast<int>(8000.0 / hz_per_bin + 0.5));
  auto is_excluded = [&](uint32_t hz) -> bool {
    if (!excluded_hz || excluded_count == 0) return false;
    for (size_t i = 0; i < excluded_count; ++i) {
      const uint32_t d = excluded_hz[i] > hz ? (excluded_hz[i] - hz) : (hz - excluded_hz[i]);
      if (d <= 10000u) return true;
    }
    return false;
  };

  for (size_t m = 0; m < block.member_count; ++m) {
    const size_t ch_idx = block.member_indices[m];
    if (ch_idx >= channel_count) continue;
    const uint32_t f_hz = channels_hz[ch_idx];
    if (is_excluded(f_hz)) continue;
    const int64_t offset_hz = static_cast<int64_t>(f_hz) - static_cast<int64_t>(block.center_hz);
    const int64_t abs_off = offset_hz < 0 ? -offset_hz : offset_hz;
    if (abs_off < static_cast<int64_t>(kWidebandDcGuardHz)) continue;
    const int center_bin = static_cast<int>(n_bins / 2) + static_cast<int>(static_cast<double>(offset_hz) / hz_per_bin);
    if (center_bin - half_w < static_cast<int>(span_lo) ||
        center_bin + half_w >= static_cast<int>(span_hi)) {
      continue;
    }
    float peak_pw = 0.0f;
    for (int b = center_bin - half_w; b <= center_bin + half_w; ++b) {
      peak_pw = std::max(peak_pw, power_bins[b]);
    }
    const float snr_db = 10.0f * log10f(std::max(peak_pw, 1e-12f) / noise_floor);
    if (snr_db >= threshold_db && (!hit.detected || snr_db > hit.snr_db)) {
      hit.detected = true;
      hit.unlisted = false;
      hit.channel_index = ch_idx;
      hit.freq_hz = f_hz;
      hit.snr_db = snr_db;
    }
  }

  if (allow_blind_discovery) {
    const int dc_guard_bins = std::max(2, static_cast<int>(18000.0 / hz_per_bin + 0.5));
    const int dc_bin = static_cast<int>(n_bins / 2);
    float best_blind_snr = 0.0f;
    uint32_t best_blind_hz = 0;
    const float blind_thresh = threshold_db + 2.0f;
    for (size_t b = span_lo; b < span_hi; ++b) {
      if (std::abs(static_cast<int>(b) - dc_bin) <= dc_guard_bins) continue;
      const float snr_db = 10.0f * log10f(std::max(power_bins[b], 1e-12f) / noise_floor);
      if (snr_db < blind_thresh) continue;
      const int64_t off_hz = static_cast<int64_t>(std::llround(
          (static_cast<double>(b) - static_cast<double>(dc_bin)) * hz_per_bin));
      const int64_t cand_signed = static_cast<int64_t>(block.center_hz) + off_hz;
      if (cand_signed <= 1000000) continue;
      const uint32_t snapped_hz = snap_paging_channel_hz(static_cast<uint32_t>(cand_signed));
      if (is_excluded(snapped_hz)) continue;
      bool in_listed = false;
      for (size_t i = 0; i < channel_count; ++i) {
        const uint32_t d = channels_hz[i] > snapped_hz ? (channels_hz[i] - snapped_hz)
                                                       : (snapped_hz - channels_hz[i]);
        if (d <= 10000u) { in_listed = true; break; }
      }
      if (in_listed) continue;
      if (snr_db > best_blind_snr) {
        best_blind_snr = snr_db;
        best_blind_hz = snapped_hz;
      }
    }
    if (best_blind_hz != 0 && (!hit.detected || best_blind_snr >= hit.snr_db + 3.0f)) {
      hit.detected = true;
      hit.unlisted = true;
      hit.channel_index = SIZE_MAX;
      hit.freq_hz = best_blind_hz;
      hit.snr_db = best_blind_snr;
    }
  }
  return hit;
}

void FastScanner::start(const uint32_t* channels_hz, size_t count, bool continuous,
                        uint32_t max_hold_ms, uint32_t now_ms,
                        uint32_t probe_dwell_ms) {
  stop();
  if (!channels_hz || count == 0) return;
  count_ = std::min(count, kMaxChannels);
  for (size_t i = 0; i < count_; ++i) channels_[i] = channels_hz[i];
  index_ = 0;
  pass_ = 1;
  active_ = true;
  continuous_ = continuous;
  holding_ = false;
  dwell_start_ms_ = now_ms;
  hold_until_ms_ = 0;
  max_hold_ms_ = max_hold_ms;
  max_hold_until_ms_ = 0;
  probe_dwell_ms_ = probe_dwell_ms > 0 ? probe_dwell_ms : kFastProbeDwellMs;
  last_activity_count_ = 0;
  frag_hold_until_ms_ = 0;
}

void FastScanner::stop() {
  active_ = false;
  holding_ = false;
  count_ = 0;
  index_ = 0;
  pass_ = 0;
  frag_hold_until_ms_ = 0;
}

FastScanner::StepAction FastScanner::tick(uint32_t now_ms, float in_channel_ratio, bool locked,
                                          uint32_t valid, uint32_t corrected, uint32_t messages,
                                          bool frag_in_flight) {
  StepAction act{};
  if (!active_ || count_ == 0) return act;

  const uint32_t activity = valid + messages;
  const bool carrier_present =
      (in_channel_ratio >= kCarrierRatioThreshold) || locked || valid > 0 || corrected > 0 ||
      messages > 0 || frag_in_flight;

  if (!holding_) {
    const uint32_t elapsed = now_ms - dwell_start_ms_;
    if (elapsed >= kFastProbeMinMs && carrier_present) {
      holding_ = true;
      hold_until_ms_ = now_ms + kFastHoldInitialMs;
      max_hold_until_ms_ = max_hold_ms_ ? (now_ms + max_hold_ms_) : 0u;
      if (max_hold_until_ms_ != 0 && static_cast<int32_t>(hold_until_ms_ - max_hold_until_ms_) > 0) {
        hold_until_ms_ = max_hold_until_ms_;
      }
      last_activity_count_ = activity;
      frag_hold_until_ms_ = frag_in_flight ? (now_ms + kFastFragHoldMaxMs) : 0u;
      return act;
    }
    if (elapsed < probe_dwell_ms_) {
      return act;
    }
  } else {
    if (activity > last_activity_count_) {
      last_activity_count_ = activity;
      uint32_t extended = now_ms + kFastHoldExtendMs;
      if (max_hold_until_ms_ != 0 && static_cast<int32_t>(extended - max_hold_until_ms_) > 0) {
        extended = max_hold_until_ms_;
      }
      if (static_cast<int32_t>(extended - hold_until_ms_) > 0) {
        hold_until_ms_ = extended;
      }
    }
    if (frag_in_flight) {
      if (frag_hold_until_ms_ == 0) frag_hold_until_ms_ = now_ms + kFastFragHoldMaxMs;
      if (static_cast<int32_t>(now_ms - frag_hold_until_ms_) < 0) {
        return act;
      }
    } else {
      frag_hold_until_ms_ = 0;
    }
    const bool hold_expired = static_cast<int32_t>(now_ms - hold_until_ms_) >= 0;
    const bool max_expired =
        max_hold_until_ms_ != 0 && static_cast<int32_t>(now_ms - max_hold_until_ms_) >= 0;
    if (!hold_expired && !max_expired) {
      return act;
    }
  }

  act.record_sample = true;
  act.sample_index = index_;
  act.sample_hz = channels_[index_];

  if (index_ + 1 < count_) {
    ++index_;
    holding_ = false;
    dwell_start_ms_ = now_ms;
    hold_until_ms_ = 0;
    max_hold_until_ms_ = 0;
    last_activity_count_ = 0;
    frag_hold_until_ms_ = 0;
    act.retune = true;
    act.retune_hz = channels_[index_];
    return act;
  }

  act.pass_completed = true;
  act.completed_pass = pass_;
  if (continuous_) {
    ++pass_;
    index_ = 0;
    holding_ = false;
    dwell_start_ms_ = now_ms;
    hold_until_ms_ = 0;
    max_hold_until_ms_ = 0;
    last_activity_count_ = 0;
    frag_hold_until_ms_ = 0;
    act.retune = true;
    act.retune_hz = channels_[0];
    return act;
  }

  active_ = false;
  holding_ = false;
  act.finished = true;
  return act;
}

}  // namespace orcsdr::pocsag_verifier

#pragma once
// Reader for sites.csv of a system folder (/orcsdr/systems/<id>/sites.csv, written by the web builder):
//   Supports BOTH:
//     4-column web-builder format: rfss,site,name,control_channel_hz
//     7-column legacy format:      site,name,rfss,nac,kind,frequency_hz,source (only kind=control is read)
// Host-portable, no allocation.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace orcsdr::dv_sites {

struct SiteEntry {
  uint8_t rfss = 0;
  uint8_t site = 0;
  char name[48]{};
  uint32_t control_channel_hz = 0;
};

namespace detail {
inline bool parse_u64(const char* s, size_t len, uint64_t* out) {
  if (!s || len == 0 || !out) return false;
  uint64_t v = 0;
  for (size_t k = 0; k < len; ++k) {
    if (s[k] < '0' || s[k] > '9') return false;
    v = v * 10 + static_cast<uint64_t>(s[k] - '0');
    if (v > 4000000000ull) return false;
  }
  *out = v;
  return true;
}
}  // namespace detail

// Fills out[] with up to cap control channel frequencies (Hz, 24 MHz to 1766 MHz), deduplicated.
inline size_t parse_sites(const char* text, size_t length, SiteEntry* out_entries, uint32_t* out_hz, size_t cap) {
  if (!text || length == 0 || cap == 0) return 0;
  size_t n = 0;
  size_t i = 0;
  enum class Schema : uint8_t { auto_detect, four_col, seven_col };
  Schema schema = Schema::auto_detect;

  while (i < length && n < cap) {
    size_t j = i;
    while (j < length && text[j] != '\n') ++j;
    size_t e = j;
    while (e > i && (text[e - 1] == '\r' || text[e - 1] == ' ' || text[e - 1] == '\t')) --e;
    const char* field[8]{};
    size_t flen[8]{};
    size_t nf = 0;
    size_t p = i;
    while (p <= e && nf < 8) {
      size_t s = p, q;
      if (p < e && text[p] == '"') {
        ++s;
        q = s;
        while (q < e && text[q] != '"') ++q;
        field[nf] = text + s; flen[nf] = q - s; ++nf;
        p = q < e ? q + 2 : e + 1;
      } else {
        q = p;
        while (q < e && text[q] != ',') ++q;
        field[nf] = text + s; flen[nf] = q - s; ++nf;
        p = q + 1;
      }
    }
    i = j + 1;
    if (nf < 4) continue;

    // Header detection
    if (schema == Schema::auto_detect) {
      if (nf >= 4 && flen[0] == 4 && std::strncmp(field[0], "rfss", 4) == 0 &&
          flen[3] == 18 && std::strncmp(field[3], "control_channel_hz", 18) == 0) {
        schema = Schema::four_col;
        continue;
      }
      if (nf >= 6 && flen[0] == 4 && std::strncmp(field[0], "site", 4) == 0) {
        schema = Schema::seven_col;
        continue;
      }
    }

    uint64_t hz = 0, rfss = 0, site = 0;
    const char* name_ptr = nullptr;
    size_t name_len = 0;
    const bool is_four = (schema == Schema::four_col) || (schema == Schema::auto_detect && nf == 4);
    if (is_four) {
      if (nf < 4) continue;
      if (!detail::parse_u64(field[3], flen[3], &hz)) continue;
      detail::parse_u64(field[0], flen[0], &rfss);
      detail::parse_u64(field[1], flen[1], &site);
      name_ptr = field[2]; name_len = flen[2];
    } else {
      if (nf < 6) continue;
      if (flen[4] != 7 || std::strncmp(field[4], "control", 7) != 0) continue;
      if (!detail::parse_u64(field[5], flen[5], &hz)) continue;
      detail::parse_u64(field[2], flen[2], &rfss);
      detail::parse_u64(field[0], flen[0], &site);
      name_ptr = field[1]; name_len = flen[1];
    }

    if (hz < 24000000ull || hz > 1766000000ull) continue;
    const uint32_t hz32 = static_cast<uint32_t>(hz);
    bool dup = false;
    for (size_t k = 0; k < n; ++k) {
      const uint32_t existing = out_hz ? out_hz[k] : out_entries[k].control_channel_hz;
      if (existing == hz32) { dup = true; break; }
    }
    if (dup) continue;
    if (out_hz) out_hz[n] = hz32;
    if (out_entries) {
      SiteEntry& se = out_entries[n];
      se.rfss = static_cast<uint8_t>(rfss <= 255 ? rfss : 0);
      se.site = static_cast<uint8_t>(site <= 255 ? site : 0);
      se.control_channel_hz = hz32;
      const size_t copy_n = name_len < sizeof(se.name) - 1 ? name_len : sizeof(se.name) - 1;
      if (name_ptr && copy_n > 0) std::memcpy(se.name, name_ptr, copy_n);
      se.name[copy_n] = '\0';
    }
    ++n;
  }
  return n;
}

inline size_t parse_control_frequencies(const char* text, size_t length, uint32_t* out, size_t cap) {
  return parse_sites(text, length, nullptr, out, cap);
}

}  // namespace orcsdr::dv_sites

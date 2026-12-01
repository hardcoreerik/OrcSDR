#pragma once
// Reader for the version 3 sites.csv of a system folder (/orcsdr/systems/<id>/sites.csv, written by the web builder):
//   header row, then   site,name,rfss,nac,kind,frequency_hz,source
// Only what the scanner needs is read: the control channel frequencies (kind = control), in file order, without duplicates. Host-portable, no allocation.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace orcsdr::dv_sites {

// Fills out[] with up to cap control channel frequencies (Hz, 24 MHz to 1766 MHz). Rows that do not parse, other kinds (voice) and a header row are skipped.
inline size_t parse_control_frequencies(const char* text, size_t length, uint32_t* out, size_t cap) {
  size_t n = 0;
  size_t i = 0;
  while (i < length && n < cap) {
    size_t j = i;
    while (j < length && text[j] != '\n') ++j;
    size_t e = j;
    while (e > i && (text[e - 1] == '\r' || text[e - 1] == ' ' || text[e - 1] == '\t')) --e;
    // split the row into fields (a quoted field may hold commas)
    const char* field[8];
    size_t flen[8];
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
    if (nf < 6) continue;
    if (flen[4] != 7 || std::strncmp(field[4], "control", 7) != 0) continue;           // kind
    uint64_t hz = 0;
    size_t digits = 0;
    for (size_t k = 0; k < flen[5]; ++k) {
      if (field[5][k] < '0' || field[5][k] > '9') { digits = 0; break; }
      hz = hz * 10 + static_cast<uint64_t>(field[5][k] - '0');
      ++digits;
      if (hz > 4000000000ull) { digits = 0; break; }
    }
    if (digits == 0 || hz < 24000000ull || hz > 1766000000ull) continue;
    bool dup = false;
    for (size_t k = 0; k < n; ++k) if (out[k] == static_cast<uint32_t>(hz)) dup = true;
    if (!dup) out[n++] = static_cast<uint32_t>(hz);
  }
  return n;
}

}  // namespace orcsdr::dv_sites

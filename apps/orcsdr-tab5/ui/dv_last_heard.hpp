#pragma once
// Persistent Last Heard list of confirmed digital voice calls.
// Pure C++17 (host-testable, no ESP-IDF/FreeRTOS headers, no heap allocation).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "digital_voice_dashboard_model.hpp"

namespace orcsdr::dv_last_heard {

using digital_voice_ui::Evidence;
using digital_voice_ui::Heard;
using digital_voice_ui::Origin;
using digital_voice_ui::Protocol;

constexpr const char* kStoragePath = "/orcsdr/dv_last_heard.tsv";
constexpr size_t kMaxSerializedBytes = 8192;

inline bool same_heard(const Heard& a, const Heard& b) noexcept {
  if (a.colour_code_valid && b.colour_code_valid && a.colour_code != b.colour_code) return false;
  if (a.timeslot_valid && b.timeslot_valid && a.timeslot != b.timeslot) return false;
  return a.protocol == b.protocol && a.frequency_hz == b.frequency_hz &&
         a.source_id == b.source_id && a.destination_id == b.destination_id &&
         a.has_source == b.has_source && a.has_destination == b.has_destination &&
         a.ran == b.ran && a.ran_valid == b.ran_valid &&
         (a.protocol != Protocol::ysf || !a.label[0] || !b.label[0] || std::strcmp(a.label, b.label) == 0) &&
         (a.protocol != Protocol::dstar || !a.label[0] || !b.label[0] || std::strcmp(a.label, b.label) == 0);
}

inline bool has_identity(const Heard& h) noexcept {
  if (h.evidence != Evidence::identity_valid) return false;
  if (h.has_source || h.has_destination) return true;
  return (h.protocol == Protocol::ysf || h.protocol == Protocol::dstar) && h.label[0] != '\0';
}

inline bool can_upgrade_unknown(const Heard& existing, const Heard& incoming) noexcept {
  if (has_identity(existing) || !has_identity(incoming)) return false;
  if (existing.protocol != incoming.protocol || existing.frequency_hz != incoming.frequency_hz) return false;
  if (existing.timeslot_valid && incoming.timeslot_valid && existing.timeslot != incoming.timeslot) return false;
  return true;
}

// Insert or refresh a confirmed-voice Heard row at index 0 (newest first).
// Preserves any previously known label/time if the refresh omits them.
inline bool upsert(Heard* rows, uint8_t& count, size_t cap, const Heard& incoming, bool allow_upgrade = false) noexcept {
  if (!rows || cap == 0 || incoming.protocol == Protocol::unknown || incoming.frequency_hz == 0) return false;
  if (count > cap) count = static_cast<uint8_t>(cap);
  size_t idx = cap;
  for (size_t i = 0; i < count; ++i) {
    if (same_heard(rows[i], incoming)) { idx = i; break; }
  }
  if (idx == cap && allow_upgrade && count > 0 && can_upgrade_unknown(rows[0], incoming)) {
    idx = 0;
  }
  Heard merged = incoming;
  if (idx < count) {
    const Heard& prev = rows[idx];
    if (!merged.label[0] && prev.label[0]) {
      std::snprintf(merged.label, sizeof(merged.label), "%s", prev.label);
    }
    if (!merged.has_time && prev.has_time) {
      merged.has_time = true;
      std::snprintf(merged.time_utc, sizeof(merged.time_utc), "%s", prev.time_utc);
    }
    if (!merged.colour_code_valid && prev.colour_code_valid) {
      merged.colour_code = prev.colour_code;
      merged.colour_code_valid = true;
    }
    if (!merged.ran_valid && prev.ran_valid) {
      merged.ran = prev.ran;
      merged.ran_valid = true;
    }
    if (!merged.timeslot_valid && prev.timeslot_valid) {
      merged.timeslot = prev.timeslot;
      merged.timeslot_valid = true;
    }
  } else {
    idx = count < cap ? count++ : cap - 1;
  }
  for (size_t i = idx; i > 0; --i) rows[i] = rows[i - 1];
  rows[0] = merged;
  return true;
}

inline void sanitize_field(const char* src, char* dst, size_t cap) noexcept {
  if (!dst || cap == 0) return;
  size_t w = 0;
  if (src) {
    for (size_t i = 0; src[i] != '\0' && w + 1 < cap; ++i) {
      const unsigned char c = static_cast<unsigned char>(src[i]);
      if (c == '\t' || c == '\r' || c == '\n') dst[w++] = ' ';
      else if (c >= 0x20 && c < 0x7f) dst[w++] = static_cast<char>(c);
    }
  }
  dst[w] = '\0';
}

// Versioned TSV format (one confirmed-voice row per line, newest first):
//   # dv_last_heard v1
//   proto\tevidence\torigin\tfreq_hz\tsrc\tdst\tflags\tcc\tslot\tran\ttime_utc\tlabel
// flags bitmask: 1=has_source, 2=has_destination, 4=has_time, 8=cc_valid, 16=slot_valid, 32=ran_valid, 64=group_call
inline size_t serialize(const Heard* rows, size_t count, char* out, size_t cap) noexcept {
  if (!out || cap < 32) return 0;
  int n = std::snprintf(out, cap, "# dv_last_heard v1\n");
  if (n <= 0 || static_cast<size_t>(n) >= cap) return 0;
  size_t w = static_cast<size_t>(n);
  for (size_t i = 0; i < count; ++i) {
    const Heard& h = rows[i];
    if (h.protocol == Protocol::unknown || h.frequency_hz == 0) continue;
    const unsigned flags = (h.has_source ? 1u : 0u) | (h.has_destination ? 2u : 0u) |
                           (h.has_time ? 4u : 0u) | (h.colour_code_valid ? 8u : 0u) |
                           (h.timeslot_valid ? 16u : 0u) | (h.ran_valid ? 32u : 0u) |
                           (h.group_call ? 64u : 0u);
    char tbuf[sizeof(h.time_utc)];
    char lbuf[sizeof(h.label)];
    sanitize_field(h.has_time ? h.time_utc : "", tbuf, sizeof(tbuf));
    sanitize_field(h.label, lbuf, sizeof(lbuf));
    const int line = std::snprintf(
        out + w, cap - w,
        "%u\t%u\t%u\t%lu\t%lu\t%lu\t%u\t%u\t%u\t%u\t%s\t%s\n",
        static_cast<unsigned>(h.protocol),
        static_cast<unsigned>(h.evidence),
        static_cast<unsigned>(h.origin),
        static_cast<unsigned long>(h.frequency_hz),
        static_cast<unsigned long>(h.source_id),
        static_cast<unsigned long>(h.destination_id),
        flags,
        static_cast<unsigned>(h.colour_code),
        static_cast<unsigned>(h.timeslot),
        static_cast<unsigned>(h.ran),
        tbuf,
        lbuf);
    if (line <= 0 || w + static_cast<size_t>(line) >= cap) break;
    w += static_cast<size_t>(line);
  }
  return w;
}

inline bool parse_u32(const char* s, uint32_t& out) noexcept {
  if (!s || !*s) return false;
  char* end = nullptr;
  const unsigned long v = std::strtoul(s, &end, 10);
  if (end == s || *end != '\0') return false;
  out = static_cast<uint32_t>(v);
  return true;
}

inline size_t deserialize(const char* in, size_t len, Heard* out, size_t cap) noexcept {
  if (!in || len == 0 || !out || cap == 0) return 0;
  size_t count = 0;
  size_t pos = 0;
  while (pos < len && count < cap) {
    size_t eol = pos;
    while (eol < len && in[eol] != '\n' && in[eol] != '\r') ++eol;
    const size_t line_len = eol - pos;
    const char* line = in + pos;
    pos = eol;
    while (pos < len && (in[pos] == '\n' || in[pos] == '\r')) ++pos;
    if (line_len == 0 || line[0] == '#') continue;

    char buf[192];
    if (line_len >= sizeof(buf)) continue;
    std::memcpy(buf, line, line_len);
    buf[line_len] = '\0';

    char* cols[12]{};
    size_t ncol = 0;
    char* cur = buf;
    while (ncol < 12) {
      cols[ncol++] = cur;
      char* tab = std::strchr(cur, '\t');
      if (!tab) break;
      *tab = '\0';
      cur = tab + 1;
    }
    if (ncol < 10) continue;

    uint32_t proto = 0, ev = 0, orig = 0, freq = 0, src = 0, dst = 0, flags = 0, cc = 0, slot = 0, ran = 0;
    if (!parse_u32(cols[0], proto) || !parse_u32(cols[1], ev) || !parse_u32(cols[2], orig) ||
        !parse_u32(cols[3], freq) || !parse_u32(cols[4], src) || !parse_u32(cols[5], dst) ||
        !parse_u32(cols[6], flags) || !parse_u32(cols[7], cc) || !parse_u32(cols[8], slot) ||
        !parse_u32(cols[9], ran)) continue;
    if (proto == 0 || proto > static_cast<uint32_t>(Protocol::nxdn96) || freq == 0) continue;
    if (ev > static_cast<uint32_t>(Evidence::identity_valid)) continue;
    if (orig > static_cast<uint32_t>(Origin::demo)) continue;

    Heard h{};
    h.protocol = static_cast<Protocol>(proto);
    h.evidence = static_cast<Evidence>(ev);
    h.origin = static_cast<Origin>(orig);
    h.frequency_hz = freq;
    h.source_id = src;
    h.destination_id = dst;
    h.has_source = (flags & 1u) != 0;
    h.has_destination = (flags & 2u) != 0;
    h.has_time = (flags & 4u) != 0;
    h.colour_code_valid = (flags & 8u) != 0;
    h.timeslot_valid = (flags & 16u) != 0;
    h.ran_valid = (flags & 32u) != 0;
    h.group_call = (flags & 64u) != 0;
    h.colour_code = static_cast<uint8_t>(cc & 0xffu);
    h.timeslot = static_cast<uint8_t>(slot & 0xffu);
    h.ran = static_cast<uint8_t>(ran & 0xffu);
    if (ncol >= 11 && cols[10] && cols[10][0] && h.has_time) {
      sanitize_field(cols[10], h.time_utc, sizeof(h.time_utc));
      h.has_time = h.time_utc[0] != '\0';
    } else {
      h.has_time = false;
    }
    if (ncol >= 12 && cols[11] && cols[11][0]) {
      sanitize_field(cols[11], h.label, sizeof(h.label));
    }
    out[count++] = h;
  }
  return count;
}

}  // namespace orcsdr::dv_last_heard

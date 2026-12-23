#pragma once
// What the FT8 / FT4 / JS8 dashboard says, independent of the panel it is drawn on: labels, colours, counts and
// choices taken from a Snapshot. Shared by ft8_dashboard.cpp (1280x720) and ft8_dashboard_compact.cpp (480x480).
// Header-only and free of display calls; each board compiles exactly one of those two files.
#include "clock_sync_status.hpp"
#include "ft8_conditions.hpp"
#include "ft8_dashboard.hpp"
#include "ft8_decoder_backend.hpp"
#include "ft8_info_text.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace orcsdr::ft8::view {

constexpr uint16_t kColorCyan = 0x2e7f, kColorGreen = 0x6fe8, kColorYellow = 0xff24, kColorAmber = 0xfd20,
                   kColorMuted = 0x8c71, kColorRed = 0xf800, kColorBlue = 0x041F;

// ---- Mode ----
// The family name shown in the header and on the tab title.
inline const char* family_title(DigitalMode mode) {
  if (mode == DigitalMode::ft4) return "FT4 RX";
  return mode_is_js8(mode) ? "JS8 RX" : "FT8 RX";
}
// Only these modes have a verified band table; the others must not show FT8's dial frequencies.
inline bool mode_has_band_table(DigitalMode mode) {
  return mode == DigitalMode::ft8 || mode == DigitalMode::ft4 || mode == DigitalMode::js8_normal;
}
// "15", "7.5", "10", "6", "30", "4"
inline void slot_seconds_text(char* out, size_t size, DigitalMode mode) {
  const uint32_t ms = slot_ms(mode);
  if (ms % 1000u == 0) std::snprintf(out, size, "%u", static_cast<unsigned>(ms / 1000u));
  else std::snprintf(out, size, "%.1f", static_cast<double>(ms) / 1000.0);
}
// A mode can be chosen only when the bound decoder reports it. While no decoder is bound the dashboard stays on its
// default FT8 and every other mode is unavailable; selecting a mode never makes it operational.
inline bool mode_available(const Snapshot& s, DigitalMode mode) {
  if (s.decoder_capabilities == 0) return mode == DigitalMode::ft8;
  return mode_supported(s.decoder_capabilities, mode);
}

// Mode selection is one button per family (FT8, FT4, JS8). JS8 has five submodes, shown only while JS8 is selected.
constexpr size_t kFamilyCount = 3;
constexpr size_t kJs8SubmodeCount = 5;   // Normal, Fast, 40, Slow, 60 (experimental)

inline size_t family_of(DigitalMode mode) { return mode == DigitalMode::ft8 ? 0 : mode == DigitalMode::ft4 ? 1 : 2; }
inline DigitalMode family_default(size_t family) {
  return family == 0 ? DigitalMode::ft8 : family == 1 ? DigitalMode::ft4 : DigitalMode::js8_normal;
}
inline const char* family_name(size_t family) { return family == 0 ? "FT8" : family == 1 ? "FT4" : "JS8CALL"; }
inline DigitalMode submode_mode(size_t index) {
  return static_cast<DigitalMode>(static_cast<size_t>(DigitalMode::js8_normal) + index);
}
inline const char* submode_label(size_t index) {
  static const char* const kNames[kJs8SubmodeCount] = {"NORMAL 15s", "FAST 10s", "40  6s", "SLOW 30s", "60 EXP"};
  return kNames[index];
}
inline bool family_available(const Snapshot& s, size_t family) {
  if (family != 2) return mode_available(s, family_default(family));
  for (size_t i = 0; i < kJs8SubmodeCount; ++i)
    if (mode_available(s, submode_mode(i))) return true;
  return false;
}
// The mode a family button selects: JS8 opens on its first available submode (Normal today).
inline DigitalMode family_target(const Snapshot& s, size_t family) {
  if (family == 2)
    for (size_t k = 0; k < kJs8SubmodeCount; ++k)
      if (mode_available(s, submode_mode(k))) return submode_mode(k);
  return family_default(family);
}

// What the selected standard is, as the decoder implements it (Setup tab).
struct StandardFacts {
  const char* signal;     // slot length, symbol count, tones
  const char* code;       // forward error correction and CRC
  const char* messages;   // what the decoder turns into text today
  const char* snr;        // where the SNR comes from
};
inline const StandardFacts& standard_facts(DigitalMode mode) {
  static const StandardFacts kFt8{"15 s slot  /  79 symbols  /  8 tones x 6.25 Hz  /  50 Hz wide", "LDPC(174,91) + CRC-14",
                                  "CQ, CALLS, GRIDS, REPORTS (CONTEST TYPES PENDING)", "ESTIMATED FROM THE SIGNAL"};
  static const StandardFacts kFt4{"7.5 s slot  /  105 symbols (with ramps)  /  4 tones x 20.83 Hz", "LDPC(174,91) + CRC-14",
                                  "CQ, CALLS, GRIDS, REPORTS (CONTEST TYPES PENDING)", "ESTIMATED FROM THE SIGNAL"};
  static const StandardFacts kJs8{"15 s slot  /  79 symbols  /  8 tones x 6.25 Hz  /  50 Hz wide", "LDPC(174,87) + CRC-12",
                                  "HEARTBEAT SNR REPLIES (OTHER FRAME TYPES PENDING)", "SENT BY THE STATION, NOT MEASURED"};
  return mode == DigitalMode::ft8 ? kFt8 : mode == DigitalMode::ft4 ? kFt4 : kJs8;
}
inline info::Topic info_topic(Tab tab, DigitalMode mode) {
  switch (tab) {
    case Tab::live: return info::Topic::live;
    case Tab::decodes: return info::Topic::decodes;
    case Tab::map: return info::Topic::map;
    case Tab::hunter: return info::Topic::hunter;
    case Tab::heard: return info::Topic::heard;
    default: break;
  }
  const size_t family = family_of(mode);
  return family == 0 ? info::Topic::setup_ft8 : family == 1 ? info::Topic::setup_ft4 : info::Topic::setup_js8;
}

// ---- Decoder and clock ----
inline const char* decoder_name(DecoderState state) {
  switch (state) {
    case DecoderState::unbound: return "UNBOUND";
    case DecoderState::armed: return "ARMED";
    case DecoderState::listening: return "LISTENING";
    case DecoderState::decoding: return "DECODING";
    case DecoderState::ready: return "READY";
    case DecoderState::error: return "ERROR";
    case DecoderState::no_memory: return "NO MEMORY";
  }
  return "UNBOUND";
}
inline uint16_t decoder_color(DecoderState state) {
  switch (state) {
    case DecoderState::armed:
    case DecoderState::listening:
    case DecoderState::ready: return kColorGreen;
    case DecoderState::decoding: return kColorYellow;
    case DecoderState::error: return kColorRed;
    case DecoderState::no_memory: return kColorRed;
    case DecoderState::unbound: return kColorAmber;
  }
  return kColorMuted;
}
inline bool has_holders(const Snapshot& v) { return v.mem_holders != nullptr && v.mem_holders[0] != 0; }
// The NOT ENOUGH MEMORY block prints free and needed memory in tenths of a MB (rounded, as %.1f does).
inline uint32_t tenths_mb(uint32_t bytes) {
  return static_cast<uint32_t>((static_cast<uint64_t>(bytes) * 10u + 524288u) >> 20);
}
inline clock_sync::Level clock_level(const Snapshot& v) { return static_cast<clock_sync::Level>(v.clock_sync_level); }
inline uint32_t clock_chip_key(const Snapshot& v) { return clock_sync::display_key(clock_level(v), v.clock_sync_age_s); }
// Leaves `out` alone for an unknown time.
inline void format_utc(char* out, size_t size, uint32_t epoch) {
  if (out == nullptr || size == 0 || epoch == 0) return;
  const time_t raw = static_cast<time_t>(epoch);
  tm value{};
  if (gmtime_r(&raw, &value) == nullptr) return;
  std::snprintf(out, size, "%02d:%02d:%02d", value.tm_hour, value.tm_min, value.tm_sec);
}
inline void format_utc_stamp(uint32_t epoch, char* out, size_t size) {
  if (epoch == 0) {
    std::snprintf(out, size, "--");
    return;
  }
  const time_t t = static_cast<time_t>(epoch);
  struct tm tm_utc{};
  gmtime_r(&t, &tm_utc);
  std::snprintf(out, size, "%04d-%02d-%02d  %02d:%02d UTC", tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
                tm_utc.tm_hour, tm_utc.tm_min);
}

// ---- Decodes ----
inline const Decode* decode_newest(const Snapshot& s, size_t offset) {
  if (offset >= s.decode_count || s.decode_count > kDecodeCapacity) return nullptr;
  return &s.decodes[s.decode_count - 1 - offset];
}
inline size_t unique_calls(const Snapshot& s) {
  size_t total = 0;
  const size_t n = std::min(s.decode_count, kDecodeCapacity);
  for (size_t i = 0; i < n; ++i) {
    if (!s.decodes[i].callsign[0]) continue;
    bool seen = false;
    for (size_t j = 0; j < i; ++j)
      if (std::strcmp(s.decodes[i].callsign, s.decodes[j].callsign) == 0) {
        seen = true;
        break;
      }
    if (!seen) ++total;
  }
  return total;
}
inline size_t cq_count(const Snapshot& s) {
  size_t total = 0;
  const size_t n = std::min(s.decode_count, kDecodeCapacity);
  for (size_t i = 0; i < n; ++i) total += s.decodes[i].kind == DecodeKind::cq;
  return total;
}
// Distance and bearing from the receiver to a decode's grid centre. False when the receiver position or the grid is unknown.
inline bool decode_geometry(const Snapshot& s, const Decode& d, float* km, float* bearing) {
  if (!s.station_known || !maidenhead_valid(d.grid)) return false;
  GeoPoint there{};
  if (!maidenhead_center(d.grid, &there)) return false;
  const GeoPoint here{s.station_latitude, s.station_longitude, 0};
  return distance_bearing(here, there, km, bearing);
}
// The farthest station with a known grid in this session, or false when nothing qualifies.
inline bool farthest_heard(const Snapshot& s, float* km, char* call, size_t call_size) {
  bool found = false;
  float best = 0.0f;
  for (size_t i = 0; i < s.decode_count; ++i) {
    float d_km = 0.0f, bearing = 0.0f;
    if (!decode_geometry(s, s.decodes[i], &d_km, &bearing) || d_km <= best) continue;
    best = d_km;
    found = true;
    std::snprintf(call, call_size, "%s", s.decodes[i].callsign);
  }
  *km = best;
  return found;
}
// The up-to-eight unique callsigns the Heard tab lists, newest first.
constexpr size_t kHeardRows = 8;
inline size_t heard_rows(const Snapshot& s, const Decode* out[kHeardRows]) {
  size_t count = 0;
  const size_t n = std::min(s.decode_count, kDecodeCapacity);
  for (size_t offset = 0; offset < n && count < kHeardRows; ++offset) {
    const Decode* d = decode_newest(s, offset);
    if (!d || !d->callsign[0]) continue;
    bool duplicate = false;
    for (size_t earlier = 0; earlier < count && !duplicate; ++earlier)
      duplicate = std::strcmp(out[earlier]->callsign, d->callsign) == 0;
    if (!duplicate) out[count++] = d;
  }
  return count;
}
// Heard-before colour bar: gold = a contact is logged, blue = heard on an earlier occasion, green = first time heard; 0 = no bar.
inline uint16_t heard_bar_color(const Decode& d) {
  return (d.flags & decode_flag_worked) ? kColorAmber
         : (d.flags & decode_flag_heard_before) ? kColorBlue
         : (d.flags & decode_flag_new_station) ? kColorGreen : 0;
}

// ---- Station popup ----
inline const char* station_status(const HeardInfo& i) {
  return i.worked ? "WORKED" : i.count > 1 ? "HEARD BEFORE" : "FIRST TIME HEARD";
}
inline uint16_t station_status_color(const HeardInfo& i) {
  return i.worked ? kColorAmber : i.count > 1 ? kColorCyan : kColorGreen;
}
inline void station_bands(const HeardInfo& i, char* out, size_t size) {   // "40m 20m", or empty
  out[0] = '\0';
  for (size_t n = 0; n < band_count() && n < 16; ++n)
    if (i.band_mask & (1u << n)) {
      const BandPreset* b = band(n);
      if (b && std::strlen(out) + std::strlen(b->label) + 2 < size) {
        if (out[0]) std::strcat(out, " ");
        std::strcat(out, b->label);
      }
    }
}
inline void station_modes(const HeardInfo& i, char* out) {   // "FT8 JS8", or empty; at most 12 bytes
  out[0] = '\0';
  for (uint8_t m = 0; m < 8; ++m)
    if ((i.mode_mask & (1u << m)) && valid_mode(m)) {
      const char* name = m == 0 ? "FT8" : m == 1 ? "FT4" : "JS8";
      if (!std::strstr(out, name)) {
        if (out[0]) std::strcat(out, " ");
        std::strcat(out, name);
      }
    }
}

// ---- Receiver gain ----
inline int gain_step_index(const Snapshot& s) {
  int best = 0;
  for (int i = 1; i < s.gain_step_count; ++i)
    if (std::abs(s.gain_steps_tenth_db[i] - s.gain_tenth_db) < std::abs(s.gain_steps_tenth_db[best] - s.gain_tenth_db)) best = i;
  return best;
}
inline Action manual_gain_at(const Snapshot& s, int index) {
  const int last = std::max(0, static_cast<int>(s.gain_step_count) - 1);
  index = std::clamp(index, 0, last);
  return {ActionKind::gain_manual, static_cast<uint32_t>(std::max<int>(0, s.gain_steps_tenth_db[index]))};
}
inline uint16_t gain_level_color(const Snapshot& s) {
  return s.iq_clip_pct >= 1.0f ? kColorRed : s.iq_clip_pct >= 0.1f ? kColorAmber : kColorGreen;
}
inline const char* gain_advice(const Snapshot& s) {
  return s.iq_clip_pct >= 1.0f ? "OVERLOADED: lower the gain or use AUTO. Clipping hides weak signals."
         : s.iq_clip_pct >= 0.1f ? "Close to overload: do not raise the gain any further."
         : s.iq_dbfs < -30.0f ? "Level is low: raise the gain to hear weak signals."
                              : "Level looks good.";
}

// ---- Hunter ----
inline bool hunter_active(const Snapshot& s) {
  const HunterPhase phase = s.hunter.phase;
  return phase == HunterPhase::tuning || phase == HunterPhase::waiting_slot || phase == HunterPhase::observing ||
         phase == HunterPhase::decoding;
}
inline uint16_t hunter_evidence_color(HunterEvidence evidence) {
  switch (evidence) {
    case HunterEvidence::quiet: return kColorMuted;
    case HunterEvidence::energy: return kColorYellow;
    case HunterEvidence::signature: return kColorCyan;
    case HunterEvidence::decoded: return kColorGreen;
  }
  return kColorMuted;
}

// A 256-entry palette (dark blue -> cyan -> green -> yellow -> red) for the waterfall, byte-swapped as pushImage takes it.
inline uint16_t waterfall_color(uint8_t v) {
  static uint16_t lut[256];
  static bool ready = false;
  if (!ready) {
    for (int i = 0; i < 256; ++i) {
      const float t = static_cast<float>(i) / 255.0f;
      float r, g, b;
      if (t < 0.25f) { r = 0.0f; g = t * 2.0f; b = 0.12f + t * 3.0f; }
      else if (t < 0.5f) { r = 0.0f; g = 0.5f + (t - 0.25f) * 2.0f; b = 0.87f - (t - 0.25f) * 3.4f; }
      else if (t < 0.75f) { r = (t - 0.5f) * 4.0f; g = 1.0f; b = 0.0f; }
      else { r = 1.0f; g = 1.0f - (t - 0.75f) * 4.0f; b = 0.0f; }
      auto clamp01 = [](float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); };
      const uint16_t R = static_cast<uint16_t>(clamp01(r) * 31.0f), G = static_cast<uint16_t>(clamp01(g) * 63.0f),
                     B = static_cast<uint16_t>(clamp01(b) * 31.0f);
      const uint16_t rgb = static_cast<uint16_t>((R << 11) | (G << 5) | B);
      lut[i] = static_cast<uint16_t>((rgb >> 8) | (rgb << 8));
    }
    ready = true;
  }
  return lut[v];
}

}  // namespace orcsdr::ft8::view

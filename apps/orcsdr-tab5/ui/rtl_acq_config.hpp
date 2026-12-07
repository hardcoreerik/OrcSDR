#pragma once
// Lab settings of the driver's acquisition path and their serial syntax, and the retune timing summary. Pure logic.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orcsdr::rtl_acq {

struct Config {
  uint32_t metadata = 0;          // 1: acquisition metadata; off until reception with it is verified. Costs speed
                                  // unless grace_ms and xfer_bytes are lowered with it (see the integration report)
  uint32_t grace_ms = 0;          // driver retune_drain_grace_ms; 0 = the driver's own 800 ms natural drain
  uint32_t guard_us = 10000;      // driver settling_guard_us; 0 = none. A lab value, not a measured settling time
  uint32_t xfer_bytes = 32768;    // USB bulk transfer size
  uint32_t xfer_count = 3;
  uint32_t interval_ms = 280;     // shortest time between two retunes applied by the receive session
};

inline bool valid(const Config& c) noexcept {
  return c.metadata <= 1 && c.grace_ms <= 800 && c.guard_us <= 1000000 && c.xfer_bytes >= 512 && c.xfer_bytes <= 32768 &&
         c.xfer_bytes % 512 == 0 && c.xfer_count >= 2 && c.xfer_count <= 8 && c.interval_ms <= 2000;
}

// "metadata=1 grace=5 guard=10000 bytes=4096 count=4 interval=50": any subset, in any order, onto base. False leaves out alone.
inline bool parse(const char* text, const Config& base, Config* out) noexcept {
  Config c = base;
  unsigned changed = 0;
  for (const char* p = text; *p != '\0';) {
    while (*p == ' ') ++p;
    if (*p == '\0') break;
    const char* eq = std::strchr(p, '=');
    if (!eq) return false;
    const size_t n = static_cast<size_t>(eq - p);
    uint32_t* field = nullptr;
    const auto is = [&](const char* name) { return std::strlen(name) == n && std::strncmp(p, name, n) == 0; };
    if (is("metadata")) field = &c.metadata;
    else if (is("grace")) field = &c.grace_ms;
    else if (is("guard")) field = &c.guard_us;
    else if (is("bytes")) field = &c.xfer_bytes;
    else if (is("count")) field = &c.xfer_count;
    else if (is("interval")) field = &c.interval_ms;
    else return false;
    if (eq[1] < '0' || eq[1] > '9') return false;
    char* end = nullptr;
    const unsigned long v = std::strtoul(eq + 1, &end, 10);
    if ((*end != ' ' && *end != '\0') || v > 1000000ul) return false;
    *field = static_cast<uint32_t>(v);
    ++changed;
    p = end;
  }
  if (changed == 0 || !valid(c)) return false;
  *out = c;
  return true;
}

inline void print(const char* tag, const Config& c, char* out, size_t capacity) noexcept {
  std::snprintf(out, capacity, "%s metadata=%lu grace=%lu guard=%lu bytes=%lu count=%lu interval=%lu", tag,
                static_cast<unsigned long>(c.metadata), static_cast<unsigned long>(c.grace_ms),
                static_cast<unsigned long>(c.guard_us), static_cast<unsigned long>(c.xfer_bytes),
                static_cast<unsigned long>(c.xfer_count), static_cast<unsigned long>(c.interval_ms));
}

// Retune phases in microseconds, in the order they happen. -1 = unavailable.
enum Phase : unsigned { kQueue, kDrain, kTuner, kFrontend, kFifo, kResume, kFirstIq, kGuardIq, kPhases };
constexpr const char* kPhaseNames[kPhases] = {"queue", "drain", "tuner", "frontend", "fifo", "resume_to_iq", "request_to_iq",
                                              "request_to_guard"};
struct Retune {
  int32_t us[kPhases];
  bool combined_bandwidth;
};

struct Spread { uint32_t n = 0; int32_t min = 0, median = 0, p95 = 0, p99 = 0, max = 0; };

// scratch needs room for count values.
inline Spread spread(const Retune* r, size_t count, unsigned phase, int32_t* scratch) noexcept {
  Spread s;
  for (size_t i = 0; i < count; ++i)
    if (r[i].us[phase] >= 0) scratch[s.n++] = r[i].us[phase];
  if (s.n == 0) return s;
  std::sort(scratch, scratch + s.n);
  const auto at = [&](uint32_t percent) { return scratch[(static_cast<uint64_t>(s.n - 1) * percent + 50) / 100]; };
  s.min = scratch[0];
  s.median = at(50);
  s.p95 = at(95);
  s.p99 = at(99);
  s.max = scratch[s.n - 1];
  return s;
}

}  // namespace orcsdr::rtl_acq

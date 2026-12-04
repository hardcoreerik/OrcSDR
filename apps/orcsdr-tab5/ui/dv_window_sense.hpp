#pragma once
// PROTOTYPE, not wired into the firmware: judge the energy of a range sweep's neighbouring channels from one tune.
// A 240 kS/s block holds about 14 channels of 12.5 kHz; the sweep today looks at one of them and retunes. Pure logic over
// the survey's FFT (dv_survey.hpp): the caller fills Work::cap with kFrames frames captured after the settle time.
// A channel's margin is over the 25th percentile of the same window's channels, so no absolute level or gain is assumed.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "dv_survey.hpp"

namespace orcsdr::dv_window {

constexpr uint32_t kRate = 240000;
constexpr int32_t kDcGuardHz = 12500;      // closer to the tuned centre than this: the tuner's spike
constexpr int32_t kEdgeHz = 100000;        // farther out: filter roll-off. ASSUMED, not measured on a dongle
constexpr int32_t kLowestOffsetHz = -90000;
constexpr size_t kMaxChannels = 40;        // 5 kHz raster across the usable span
constexpr size_t kMinForFloor = 6;

struct Verdict { size_t index; float margin_db; bool occupied; };

// The tune centre that puts channel `first_hz` near the lowest usable offset. A raster of 25 kHz or wider straddles the
// centre (no channel falls in the DC guard); a finer one puts one channel on the centre, which a later window covers.
inline uint32_t centre_for(uint32_t first_hz, uint32_t step_hz) noexcept {
  const uint32_t reach = static_cast<uint32_t>(-kLowestOffsetHz);
  const uint32_t half = step_hz / 2u >= static_cast<uint32_t>(kDcGuardHz) ? step_hz / 2u : 0u;
  const uint32_t below = reach >= half && step_hz ? (reach - half) / step_hz * step_hz + half : 0u;
  return first_hz + below;
}

// Judges every channel start + i * step (i < count) that falls in the usable part of a window tuned to `centre_hz`.
// Returns the number of verdicts; 0 when too few channels are visible to estimate a floor.
inline size_t judge(dv_survey::Work& w, uint32_t centre_hz, uint32_t start_hz, uint32_t step_hz, size_t count,
                    float margin_db, Verdict* out, size_t capacity) noexcept {
  if (step_hz == 0 || !out) return 0;
  dv_survey::analyze(w, dv_survey::kFrames);
  float level[kMaxChannels], sorted[kMaxChannels];
  size_t n = 0;
  const int64_t lowest = static_cast<int64_t>(centre_hz) - kEdgeHz - start_hz;
  size_t i = lowest > 0 ? static_cast<size_t>((lowest + step_hz - 1) / step_hz) : 0;
  for (; i < count && n < kMaxChannels && n < capacity; ++i) {
    const int64_t off = static_cast<int64_t>(start_hz) + static_cast<int64_t>(i) * step_hz - centre_hz;
    if (off > kEdgeHz) break;
    if (std::llabs(off) < kDcGuardHz) continue;
    level[n] = dv_survey::channel_db(w, kRate, static_cast<int32_t>(off));
    out[n].index = i;
    ++n;
  }
  if (n < kMinForFloor) return 0;
  std::copy_n(level, n, sorted);
  std::sort(sorted, sorted + n);
  const float floor_db = sorted[n / 4];
  for (size_t k = 0; k < n; ++k) {
    out[k].margin_db = level[k] - floor_db;
    out[k].occupied = out[k].margin_db >= margin_db;
  }
  return n;
}

// The tuned channel's margin over its own window, from the block that is already being decoded: the channel at
// `offset_hz` against the 25th percentile of the 12.5 kHz raster through it. Needs no learned floor and no list history,
// which a stored-channel (MONITOR) list cannot supply. Returns false when too few channels are visible.
inline bool own_margin_db(dv_survey::Work& w, int32_t offset_hz, float& margin_db) noexcept {
  constexpr int32_t kRaster = 12500;
  dv_survey::analyze(w, dv_survey::kFrames);
  float sorted[kMaxChannels];
  size_t n = 0;
  int32_t off = offset_hz;
  while (off - kRaster >= -kEdgeHz) off -= kRaster;
  for (; off <= kEdgeHz && n < kMaxChannels; off += kRaster)
    if (std::abs(off) >= kDcGuardHz) sorted[n++] = dv_survey::channel_db(w, kRate, off);
  if (n < kMinForFloor || std::abs(offset_hz) > kEdgeHz || std::abs(offset_hz) < kDcGuardHz) return false;
  std::sort(sorted, sorted + n);
  margin_db = dv_survey::channel_db(w, kRate, offset_hz) - sorted[n / 4];
  return true;
}

}  // namespace orcsdr::dv_window

#pragma once
// When Digital Voice may start using IQ again after a retune. Pure logic.
//
// On the Tab5 at 240 kS/s a running retune stops delivery: blocks still on the old centre arrive within about 17 ms of the
// request, then nothing until the first block on the new centre, 241 to 315 ms after the request, of which only the first
// 8.5 ms are unclean (docs/DV_SCAN_BENCHMARK.md). So the end of that pause is the signal that the new centre has arrived. It
// follows the retune itself, so a retune applied late is still waited for. Where no such pause is seen (a stream that was not
// running, another receiver that retunes without one, a very quick one) the fixed wait still applies, as before.
#include <cstddef>
#include <cstdint>

namespace orcsdr::dv_settle {

constexpr uint32_t kFixedMs = 600;      // the wait when no pause is seen
constexpr uint32_t kEarliestMs = 200;   // a pause ending sooner after the request is not taken for the retune's
constexpr uint32_t kPauseMs = 150;      // blocks come every 68 ms at 240 kS/s; this long without one is the pause
constexpr uint32_t kRunningMs = 150;    // the stream counts as running if a block came this soon before the request, or after it
constexpr unsigned kHeadParts = 8;      // the first 1/8 of the first block after the pause is dropped (the tuner still moving)

// now_ms: this block's arrival. tune_ms: the tune request. previous_ms: the block before this one, used or not (0 = none).
constexpr bool pause_ended(uint32_t now_ms, uint32_t tune_ms, uint32_t previous_ms) noexcept {
  if (previous_ms == 0 || now_ms - tune_ms < kEarliestMs) return false;
  if (static_cast<int32_t>(tune_ms - previous_ms) > static_cast<int32_t>(kRunningMs)) return false;
  return now_ms - previous_ms >= kPauseMs;
}

// Bytes of cu8 IQ to drop from the front of that block (a whole number of IQ pairs).
constexpr size_t head_bytes(size_t bytes) noexcept { return bytes / kHeadParts / 2 * 2; }

}  // namespace orcsdr::dv_settle

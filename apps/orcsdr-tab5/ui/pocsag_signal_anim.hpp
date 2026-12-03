#pragma once

// The moving baseline of the POCSAG Signal tab. Pure rules over the decoder's Stats, no drawing, so the host tests it.
// Everything shown is measured: while the decoder has no lock the dots are samples of the live discriminator and the
// short bars follow the channel energy and those samples. When the receiver delivers nothing, nothing moves.

#include <cstddef>
#include <cstdint>

#include "pocsag_decoder_core.hpp"

namespace orcsdr::pocsag {

constexpr uint32_t kSignalAnimationMs = 125;

// Codeword strip: oldest first. A byte below 0x80 is a codeword outcome (0 clean, 1 fixed, 2 bad); with the top bit set
// it is a noise-floor bar whose height is the low seven bits (1..127, of the strip's height).
struct CodewordStrip {
  static constexpr size_t kBars = Stats::kFecHistoryCapacity;
  static constexpr uint8_t kNoise = 0x80;

  uint8_t bar[kBars] = {};
  size_t count = 0;
  uint32_t seen_codewords = 0;
  uint32_t seen_samples = 0;
  bool primed = false;

  static uint8_t noise_bar(const Stats& s) {
    float ripple = 0.0f;
    if (s.soft_symbol_count) {
      ripple = s.soft_symbols[(s.soft_symbol_write + Stats::kSoftSymbolCapacity - 1) % Stats::kSoftSymbolCapacity];
      if (ripple < 0.0f) ripple = -ripple;
      if (ripple > 1.0f) ripple = 1.0f;
    }
    float energy = s.in_channel_ratio;
    if (!(energy > 0.0f)) energy = 0.0f;
    if (energy > 1.0f) energy = 1.0f;
    // Noise alone puts about 0.15 of the power in the channel: about a fifth of the strip, plus the samples' ripple.
    const float level = 8.0f + energy * 90.0f + ripple * 30.0f;
    return static_cast<uint8_t>(kNoise | static_cast<uint8_t>(level > 90.0f ? 90.0f : level));
  }

  void push(uint8_t value) {
    if (count == kBars) {
      for (size_t i = 1; i < kBars; ++i) bar[i - 1] = bar[i];
      --count;
    }
    bar[count++] = value;
  }

  // One animation tick. True when the strip changed.
  bool advance(const Stats& s) {
    if (s.codewords_total < seen_codewords) primed = false;   // the decoder restarted
    const bool new_samples = s.soft_samples_total != seen_samples;
    uint32_t fresh = primed ? s.codewords_total - seen_codewords : s.codewords_total;
    if (!primed) count = 0;
    primed = true;
    seen_codewords = s.codewords_total;
    seen_samples = s.soft_samples_total;
    if (fresh > s.fec_history_count) fresh = static_cast<uint32_t>(s.fec_history_count);
    for (uint32_t i = fresh; i > 0; --i)
      push(s.fec_history[(s.fec_history_write + Stats::kFecHistoryCapacity - i) % Stats::kFecHistoryCapacity]);
    if (fresh) return true;
    if (!new_samples || s.lock == LockState::locked) return false;
    push(noise_bar(s));
    return true;
  }
};

}  // namespace orcsdr::pocsag

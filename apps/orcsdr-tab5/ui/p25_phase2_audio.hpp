#pragma once

#include "p25_phase2_vch.hpp"

#include "orcsdr_vocoder.h"

namespace orcsdr::p25phase2::audio {

using Pcm8k = std::array<int16_t, 160>;  // 20 ms, mono.

// Bench synthesis only. Link with the orc_vocoder_params49 API from PR #279.
// These methods must run on the same serialized vocoder worker. This class
// never owns a speaker queue or determines whether a call is clear.
class Decoder {
 public:
  // Reset history at an epoch change or when a clear gate closes. Return true
  // if the caller must discard pending PCM from the previous clear context,
  // even when there is no next VCH to process.
  bool update_gate(uint32_t current_epoch, bool clear) noexcept;
  void reset() noexcept;

  // Set pcm to silence unless a fresh VCH is synthesized on the current
  // independently qualified clear epoch. Queue only while clear; use a new
  // epoch and discard pending VCH when privacy was revoked or uncertain.
  // Call update_gate explicitly on gate transitions; this also applies the
  // supplied snapshot. Caller rechecks gate+epoch before enqueuing PCM and
  // flushes the local-only sink on revocation/epoch changes and bench stop.
  bool process(const vch::Frame& frame, uint32_t frame_epoch,
               uint32_t current_epoch, bool clear, Pcm8k& pcm) noexcept;

 private:
  orc_vocoder vocoder_{};
  uint32_t epoch_ = 0;
  bool clear_ = false;
};

}  // namespace orcsdr::p25phase2::audio

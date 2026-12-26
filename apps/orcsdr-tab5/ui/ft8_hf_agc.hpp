#pragma once

namespace orcsdr::ft8 {

// Digital (RTL2832) AGC for weak-signal decoding on HF. A dongle that samples HF directly has no tuner gain, so the 8-bit stream carries the band only
// a bit or so above its floor. Measured on a CoreP4X with a Nooelec SMArt v5 on 20 m FT8 (three alternating 90 s rounds): 46 decodes with the digital
// AGC on against 26 with it off.
//
// While the decoder receives on such a band the AGC is turned on once; a user who switches it off again is left alone. When the decoder stops, or the
// band has tuner gain, the previous setting comes back.
class HfDigitalAgc {
 public:
  enum class Action : unsigned char { none, enable, disable };

  // decoder_active: the FT8/FT4/JS8 decoder is running. receiving: the receiver is streaming. needs_agc: this frequency has no tuner gain.
  Action step(bool decoder_active, bool receiving, bool needs_agc, bool agc_on) {
    if (!decoder_active || (receiving && !needs_agc)) {
      const bool restore = changed_ && agc_on;
      changed_ = applied_ = false;
      return restore ? Action::disable : Action::none;
    }
    if (!receiving) {
      applied_ = false;   // a restarted stream may come back without it
      return Action::none;
    }
    if (applied_) return Action::none;
    applied_ = true;
    if (agc_on) return Action::none;
    changed_ = true;
    return Action::enable;
  }

 private:
  bool applied_ = false;
  bool changed_ = false;
};

}  // namespace orcsdr::ft8

#include "p25_phase2_audio.hpp"

namespace orcsdr::p25phase2::audio {

bool Decoder::update_gate(uint32_t current_epoch, bool clear) noexcept {
  if (clear_ == clear && epoch_ == current_epoch) return false;
  const bool flush = clear_;
  if (clear_ || clear) orc_vocoder_reset(&vocoder_);
  epoch_ = current_epoch;
  clear_ = clear;
  return flush;
}

void Decoder::reset() noexcept {
  orc_vocoder_reset(&vocoder_);
  epoch_ = 0;
  clear_ = false;
}

bool Decoder::process(const vch::Frame& frame, uint32_t frame_epoch,
                      uint32_t current_epoch, bool clear, Pcm8k& pcm) noexcept {
  pcm.fill(0);
  update_gate(current_epoch, clear);
  if (!clear_ || frame_epoch != epoch_) return false;
  if ((frame.ambe.back() & 0x7fu) != 0u ||
      frame.corrected_c0 > 3u || frame.corrected_c1 > 3u) return false;

  std::array<uint8_t, 49> bits{};
  for (std::size_t i = 0; i < bits.size(); ++i) {
    bits[i] = static_cast<uint8_t>((frame.ambe[i / 8u] >> (7u - i % 8u)) & 1u);
  }
  // Existing codec uses doubt >3 for its predictor concealment. Pass measured
  // distance to C0/C1 candidates, not an estimate of all channel bit errors.
  const int doubt = frame.corrected_c0 + frame.corrected_c1;
  return orc_vocoder_params49(&vocoder_, bits.data(), doubt, pcm.data()) != 0;
}

}  // namespace orcsdr::p25phase2::audio

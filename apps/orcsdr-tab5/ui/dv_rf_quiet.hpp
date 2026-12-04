#pragma once
// The fast RF-gated skip's judgement: is the channel the scanner is sampling dead quiet? Pure logic over the radio and
// scanner status, with the rolling noise floors it compares against; the scanner decides what to do with the answer.
#include <cstdint>

#include "dv_radio.hpp"
#include "dv_scanner.hpp"

namespace orcsdr::dv {

class RfQuiet {
 public:
  // Plain range sweep: quiet means no more than this factor (6 dB) above the floor learned from the sweep itself. No
  // absolute level: on Tab5 recordings empty channels read 0.001 to 0.010 of full scale depending on band and gain.
  static constexpr float kSweepQuietRatio = 2.0f;
  static constexpr uint32_t kSweepWarmupVisits = 4;   // a new sweep or band listens this long, keeping the lowest level

  // monitor: MONITOR or group FOLLOW. sweep_allowed: no discovery phase is running (a wideband DISCOVER channel is already
  // known to be occupied and needs the full decoder rotation). Only plain range sweeps are judged outside monitor.
  bool judge(const ScanStatus& scan, const dv_radio::Status& radio, bool monitor, bool sweep_allowed) noexcept {
    // Only a block received on this channel counts. The radio discards blocks for longer after a tune than the scanner's
    // short settle, so judging the newest level there is left channels on an earlier channel's quiet, before they were heard.
    const uint32_t micro = radio.visit_level_micro;
    if (scan.state != ScanState::sampling || micro == 0u) return false;
    const bool idle = !radio.candidate && radio.verified_ms == 0u;
    if (monitor) {
      // A monitor list is mostly channels known to carry something, so its own members cannot supply a relative floor.
      const uint32_t level = micro / 1000u;
      if (level == 0u) return false;
      if (idle && level < 60u) learn_monitor(level);
      return level <= monitor_floor_q_ / kScale + 6u;
    }
    if (!sweep_allowed || scan.kind != PlanKind::range) return false;
    const float level = static_cast<float>(micro);
    const uint32_t hz = scan.frequency_hz;
    const uint32_t d_hz = (hz > sweep_floor_hz_) ? (hz - sweep_floor_hz_) : (sweep_floor_hz_ - hz);
    if (sweep_floor_hz_ == 0u || d_hz > 10000000u) {   // a new sweep or another band
      sweep_floor_ = 0.0f;
      sweep_visits_ = 0;
      sweep_floor_hz_ = hz;
    }
    // Learned once per visit (this is asked every few milliseconds), so a long listen on a busy channel cannot drag the
    // floor up to its own level. It falls quickly to a quieter channel and rises by at most 1/64 a visit.
    if (sweep_visits_ == 0u || (idle && scan.visited != learned_visit_)) {
      learned_visit_ = scan.visited;
      sweep_floor_hz_ = hz;
      ++sweep_visits_;
      if (sweep_floor_ == 0.0f || (sweep_visits_ <= kSweepWarmupVisits && level < sweep_floor_)) {
        sweep_floor_ = level;
      } else if (sweep_visits_ > kSweepWarmupVisits) {
        const float rise = sweep_floor_ / 64.0f;
        if (level < sweep_floor_) sweep_floor_ += (level - sweep_floor_) / 4.0f;
        else sweep_floor_ += level - sweep_floor_ < rise ? level - sweep_floor_ : rise;
      }
    }
    return sweep_visits_ > kSweepWarmupVisits && level <= sweep_floor_ * kSweepQuietRatio;
  }

 private:
  // The monitor floor is kept times 16: a whole-number average of 1/16 steps rounds down, so it could fall but never rise
  // unless a level was 16 or more above it.
  static constexpr uint32_t kScale = 16;
  void learn_monitor(uint32_t level) noexcept {
    monitor_floor_q_ = monitor_floor_q_ - monitor_floor_q_ / kScale + level;
    if (monitor_floor_q_ < 8u * kScale) monitor_floor_q_ = 8u * kScale;
  }
  uint32_t monitor_floor_q_ = 18 * kScale;   // rolling RF noise floor for MONITOR / group FOLLOW, level x1000 x16
  float sweep_floor_ = 0.0f;                 // learned floor of the plain range sweep, level x1000000; 0 = none yet
  uint32_t sweep_floor_hz_ = 0;              // where it was last learned; a jump of more than 10 MHz starts it again
  uint32_t sweep_visits_ = 0, learned_visit_ = 0;
};

}  // namespace orcsdr::dv

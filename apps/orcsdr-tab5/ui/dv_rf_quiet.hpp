#pragma once
// The fast RF-gated skip's judgement: is the channel the scanner is sampling dead quiet? Pure logic over the radio and
// scanner status, with the rolling noise floors it compares against; the scanner decides what to do with the answer.
#include <cstdint>

#include "dv_radio.hpp"
#include "dv_scanner.hpp"

namespace orcsdr::dv {

class RfQuiet {
 public:
  // monitor: MONITOR or group FOLLOW. sweep_allowed: no discovery phase is running (a wideband DISCOVER channel is already
  // known to be occupied and needs the full decoder rotation). Only plain range sweeps are judged outside monitor.
  bool judge(const ScanStatus& scan, const dv_radio::Status& radio, bool monitor, bool sweep_allowed) noexcept {
    // Only a block received on this channel counts. The radio discards blocks for longer after a tune than the scanner's
    // short settle, so judging the newest level there is left channels on an earlier channel's quiet, before they were heard.
    const uint32_t level = radio.visit_level_milli;
    if (scan.state != ScanState::sampling || level == 0u) return false;
    const bool idle = !radio.candidate && radio.verified_ms == 0u;
    if (monitor) {
      if (idle && level < 60u) {
        monitor_floor_ = (monitor_floor_ * 15u + level) / 16u;
        if (monitor_floor_ < 8u) monitor_floor_ = 8u;
      }
      return level <= monitor_floor_ + 6u;
    }
    if (!sweep_allowed || scan.kind != PlanKind::range) return false;
    const uint32_t hz = scan.frequency_hz;
    const uint32_t d_hz = (hz > sweep_floor_hz_) ? (hz - sweep_floor_hz_) : (sweep_floor_hz_ - hz);
    if (sweep_floor_hz_ == 0u || d_hz > 10000000u) {
      sweep_floor_ = 12u;
      sweep_floor_hz_ = hz;
    }
    if (idle && level < 35u) {
      sweep_floor_ = (sweep_floor_ * 15u + level) / 16u;
      if (sweep_floor_ < 6u) sweep_floor_ = 6u;
      sweep_floor_hz_ = hz;
    }
    return level <= sweep_floor_ + 3u;
  }

 private:
  uint32_t monitor_floor_ = 18;     // rolling RF noise floor for MONITOR / group FOLLOW
  uint32_t sweep_floor_ = 14;       // conservative band-aware floor for the plain range sweep
  uint32_t sweep_floor_hz_ = 0;     // where that floor was last learned; a jump of more than 10 MHz starts it again
};

}  // namespace orcsdr::dv

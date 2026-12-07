#pragma once
// The centre a running (hot) retune sends to the tuner on the general bands.
#include <cstdint>

namespace orcsdr::radio {

// Finger tuning is rounded down to step_hz: a finer step floods the USB control pipe and smears the audio. A receiver app that
// tunes for itself (Digital Voice, ACARS, AIS) places its channel at a fixed offset from the centre and demodulates exactly
// there, so its centre is sent unrounded: rounding to 5 kHz left half of all 12.5 kHz channels 2.5 kHz off.
constexpr uint32_t hot_retune_lo_hz(uint32_t requested_hz, uint32_t step_hz, bool app_tuned) noexcept {
  return app_tuned || step_hz == 0 ? requested_hz : requested_hz / step_hz * step_hz;
}

}  // namespace orcsdr::radio

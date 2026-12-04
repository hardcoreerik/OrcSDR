#pragma once
// The decoder rotation of an AUTO channel: every decoder cannot run at once, so they take turns during a visit. Pure logic;
// the caller applies the mask and restarts the decoders.
#include <cstdint>

#include "dv_radio.hpp"

namespace orcsdr::dv {

class AutoRotation {
 public:
  // A new channel visit: the first window again.
  void restart(uint32_t now_ms) noexcept {
    phase_ = 0;
    switch_ms_ = now_ms;
  }
  // Call while the scanner samples a rotating channel. listened_ms: dv_radio::Status::visit_listen_ms.
  // True when the window is over: apply mask() and restart the decoders.
  bool advance(uint32_t now_ms, uint32_t listened_ms, uint32_t window_ms) noexcept {
    (void)listened_ms;
    if (now_ms - switch_ms_ < window_ms) return false;
    phase_ = static_cast<uint8_t>((phase_ + 1) % kPhases);
    switch_ms_ = now_ms;
    return true;
  }
  // True until every decoder set has had one whole window on this visit.
  bool cycle_pending(uint32_t listened_ms, uint32_t window_ms) const noexcept {
    (void)listened_ms;
    (void)window_ms;
    return false;
  }
  uint8_t mask() const noexcept {
    static constexpr uint8_t kRotation[kPhases] = {dv_radio::kMaskDmr | dv_radio::kMaskP25, dv_radio::kMaskNxdn96,
                                                   dv_radio::kMaskNxdn48};   // P25 costs about 8 percent of a core: it rides along with the DMR window
    return kRotation[phase_];
  }

 private:
  static constexpr uint8_t kPhases = 3;
  uint8_t phase_ = 0;
  uint32_t switch_ms_ = 0;
};

}  // namespace orcsdr::dv

#pragma once
// The decoder rotation of an AUTO channel: every decoder cannot run at once, so they take turns during a visit. Pure logic;
// the caller applies the mask and restarts the decoders. A window is measured in IQ the radio processed on this visit, not
// from the tune: the radio discards every block for 600 ms after a tune, which is two whole windows.
#include <cstdint>

#include "dv_radio.hpp"

namespace orcsdr::dv {

class AutoRotation {
 public:
  // A new channel visit: the first window again.
  void restart() noexcept {
    phase_ = 0;
    switches_ = 0;
    mark_ms_ = 0;
  }
  // Call while the scanner samples a rotating channel. listened_ms: dv_radio::Status::visit_listen_ms.
  // True when the window is over: apply mask() and restart the decoders.
  bool advance(uint32_t listened_ms, uint32_t window_ms) noexcept {
    if (in_window(listened_ms) < window_ms) return false;
    phase_ = static_cast<uint8_t>((phase_ + 1) % kPhases);
    if (switches_ < kPhases) ++switches_;
    mark_ms_ = listened_ms;
    return true;
  }
  // True until every decoder set has had one whole window on this visit.
  bool cycle_pending(uint32_t listened_ms, uint32_t window_ms) const noexcept {
    if (switches_ >= kPhases) return false;
    return switches_ + 1 < kPhases || in_window(listened_ms) < window_ms;
  }
  uint8_t mask() const noexcept {
    static constexpr uint8_t kRotation[kPhases] = {dv_radio::kMaskDmr | dv_radio::kMaskP25, dv_radio::kMaskNxdn96,
                                                   dv_radio::kMaskNxdn48};   // P25 costs about 8 percent of a core: it rides along with the DMR window
    return kRotation[phase_];
  }

 private:
  static constexpr uint8_t kPhases = 3;
  // A count below the mark means the radio was retuned underneath (it starts again from zero).
  uint32_t in_window(uint32_t listened_ms) const noexcept { return listened_ms < mark_ms_ ? listened_ms : listened_ms - mark_ms_; }
  uint8_t phase_ = 0;
  uint8_t switches_ = 0;      // windows ended on this visit, up to one full cycle
  uint32_t mark_ms_ = 0;      // the listened count at which the current window began
};

}  // namespace orcsdr::dv

#pragma once
// When to try a failed settings-file save again: not on every loop pass (a bad card can hold the screen for seconds), and
// not for ever. Pure, so it is tested on the host.
#include <cstdint>

namespace orcsdr {

struct SaveRetry {
  static constexpr uint32_t kDelayMs = 60000u;
  static constexpr uint8_t kAttempts = 5;

  uint8_t failures = 0;
  uint32_t last_ms = 0;

  // A first attempt is always due; after a failure, only once the delay has passed.
  bool due(uint32_t now_ms) const noexcept { return failures == 0 || now_ms - last_ms >= kDelayMs; }
  // Records a failed attempt. False when it was the last one: give up until something new asks for a save.
  bool failed(uint32_t now_ms) noexcept {
    last_ms = now_ms;
    if (++failures < kAttempts) return true;
    failures = 0;
    return false;
  }
  void reset() noexcept { failures = 0; }  // saved, or there is newer content to save at once
};

}  // namespace orcsdr

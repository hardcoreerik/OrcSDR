#pragma once

// How often the pager's channel list is written to the card on its own. Pages arrive many times a second and each one
// updates a channel's counters, so without a limit the file is rewritten almost continuously. Saves the user asks for
// (rename, hide, SAVE SD) do not go through this.

#include <cstdint>

namespace orcsdr::pager_app {

constexpr uint32_t kChannelAutosaveIntervalMs = 60000;

class AutosaveThrottle {
 public:
  // True when a pending change should be written now. The first change after start is written at once.
  bool due(bool pending, uint32_t now_ms) {
    if (!pending) return false;
    if (saved_once_ && now_ms - last_ms_ < kChannelAutosaveIntervalMs) return false;
    saved_once_ = true;
    last_ms_ = now_ms;
    return true;
  }

 private:
  uint32_t last_ms_ = 0;
  bool saved_once_ = false;
};

}  // namespace orcsdr::pager_app

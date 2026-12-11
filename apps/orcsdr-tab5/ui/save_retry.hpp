#pragma once
// When to try a failed settings-file save again: not on every loop pass (a bad card can hold the screen for seconds), and
// not for ever. Pure, so it is tested on the host.
#include <cstdint>
#include <mutex>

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

// A copy of what has to be saved, taken when the save is asked for: a retry writes that copy, never the live data, which
// a later scan may have half rebuilt. put() may come from any task; take() and done() belong to the one that writes.
template <class T>
class PendingSave {
 public:
  void put(const T& value) {
    const std::lock_guard<std::mutex> hold(mutex_);
    next_ = value;
    fresh_ = true;
  }
  // True when a write should be attempted now, with what to write in `out`.
  bool take(uint32_t now_ms, T& out) {
    {
      const std::lock_guard<std::mutex> hold(mutex_);
      if (fresh_) {
        held_ = next_;
        fresh_ = false;
        pending_ = true;
        retry_.reset();
      }
    }
    if (!pending_ || !retry_.due(now_ms)) return false;
    out = held_;
    return true;
  }
  // Nothing left to write, including a copy handed over while the last write was running.
  bool idle() {
    const std::lock_guard<std::mutex> hold(mutex_);
    return !fresh_ && !pending_;
  }
  void done(bool saved, uint32_t now_ms) {
    if (saved) {
      retry_.reset();
      pending_ = false;
    } else {
      pending_ = retry_.failed(now_ms);
    }
  }

 private:
  std::mutex mutex_;
  T next_{};
  bool fresh_ = false;
  T held_{};  // from here down: the writing task only
  bool pending_ = false;
  SaveRetry retry_;
};

}  // namespace orcsdr

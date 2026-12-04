// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>

namespace orcsdr {

// Who may write the speaker batch. While another owner is exclusive the demodulators are turned away, and set(true, ...)
// returns only once any write that had already been let in has finished, so the new owner has the batch to itself.
class DemodAudioGate {
 public:
  bool enter() noexcept {                 // a demodulator before writing; pair a true result with leave()
    writers_.fetch_add(1);                // sequentially consistent with set(): one of the two sees the other
    if (!exclusive_.load()) return true;
    writers_.fetch_sub(1);
    return false;
  }
  void leave() noexcept { writers_.fetch_sub(1); }

  // wait() should pause about a millisecond. False if a writer was still inside after `limit` waits.
  template <class Wait>
  bool set(bool exclusive, Wait wait, int limit = 100) noexcept {
    exclusive_.store(exclusive);
    if (!exclusive) return true;
    for (int waited = 0; writers_.load() != 0; ++waited) {
      if (waited >= limit) return false;
      wait();
    }
    return true;
  }

 private:
  std::atomic<bool> exclusive_{false};
  std::atomic<unsigned> writers_{0};
};

}  // namespace orcsdr

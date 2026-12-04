// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>

namespace orcsdr {

// Who may write the speaker batch. While another owner is exclusive the demodulators are turned away. set(true, ...)
// waits for any write that had already been let in; the owner touches the batch only once owned() says that write has
// finished, also after a wait that gave up.
class DemodAudioGate {
 public:
  // on_owned runs once per exclusive take, as soon as the batch is the owner's: it drops what a demodulator left half full.
  explicit DemodAudioGate(void (*on_owned)() = nullptr) noexcept : on_owned_(on_owned) {}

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
    drained_.store(false);
    exclusive_.store(exclusive);
    if (!exclusive) return true;
    for (int waited = 0; !owned(); ++waited) {
      if (waited >= limit) return false;
      wait();
    }
    return true;
  }

  // For the exclusive owner, before it writes or resets the batch: true once every write let in earlier has left.
  bool owned() noexcept {
    if (!exclusive_.load()) return false;
    if (drained_.load()) return true;
    if (writers_.load() != 0) return false;
    drained_.store(true);                 // later entries are refused ones: they never touch the batch
    if (on_owned_) on_owned_();
    return true;
  }

 private:
  void (*on_owned_)();
  std::atomic<bool> exclusive_{false}, drained_{false};
  std::atomic<unsigned> writers_{0};
};

}  // namespace orcsdr

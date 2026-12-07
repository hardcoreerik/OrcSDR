#pragma once
// Which IQ blocks Digital Voice may use, decided from the driver's acquisition metadata instead of from timing. Pure logic.
//
// A block is used only if it says it is on the wanted centre, carries no configuration or transfer error and is past the
// driver's settling guard. A pause in delivery decides nothing. "Past the guard" is a software exclusion, not a proof that
// the tuner has settled (docs/DV_DRIVER_ACQUISITION_INTEGRATION.md). Streams without metadata (rtl_tcp, replay) are not
// judged here: the caller keeps the pause and fixed-wait rule of dv_settle.hpp for them.
#include <atomic>
#include <cstdint>

namespace orcsdr::dv_acq {

// The driver's flags, reduced to what the gate needs.
struct BlockInfo {
  bool valid = false;              // false: this block has no metadata
  uint64_t epoch = 0, generation = 0;
  uint32_t center_hz = 0;          // 0: the hardware configuration is uncertain
  bool error = false;              // failed control, USB error or disconnect reported with this block
  bool settling = false;           // inside the configured guard
  bool guard_passed = false;       // beyond it. Neither: no guard, or the driver cannot say
  bool loss = false;               // samples are missing before this block, inside the same epoch
};

struct Verdict {
  bool accept = false;
  bool discontinuity = false;      // accepted, but not a continuation of the last accepted block: reset the decoders
  bool landed = false;             // first accepted block since expect()
};

struct Counts {
  uint32_t accepted = 0, wrong_center = 0, uncertain = 0, errors = 0, settling = 0;
  uint32_t landings = 0, generations = 0, side_epochs = 0, losses = 0;
};

class Gate {
 public:
  // UI task: the centre the next usable block must be on (as the driver normalises it). Also re-arms "landed".
  void expect(uint32_t center_hz) noexcept {
    center_.store(center_hz, std::memory_order_release);
    wanted_.fetch_add(1, std::memory_order_acq_rel);
  }
  // True once a block has been accepted since the last expect().
  bool landed() const noexcept { return landed_.load(std::memory_order_acquire) == wanted_.load(std::memory_order_acquire); }
  uint32_t expected() const noexcept { return center_.load(std::memory_order_acquire); }

  // DSP task. guard_configured: a settling guard was asked of the driver.
  Verdict admit(const BlockInfo& b, bool guard_configured) noexcept {
    Verdict v;
    const uint32_t wanted = wanted_.load(std::memory_order_acquire);
    const uint32_t center = center_.load(std::memory_order_acquire);
    if (!b.valid) return v;
    const bool new_epoch = b.epoch != seen_epoch_;
    if (new_epoch) {
      if (seen_epoch_ != 0) {
        if (b.generation != seen_generation_) bump(counts_.generations);
        else bump(counts_.side_epochs);          // a control that moved nothing (gain, bandwidth): not a retune
      }
      seen_epoch_ = b.epoch;
      seen_generation_ = b.generation;
      unknown_blocks_ = 0;
    }
    if (b.loss) { bump(counts_.losses); broken_ = true; }
    if (b.center_hz == 0) { bump(counts_.uncertain); broken_ = true; return v; }
    if (b.error) { bump(counts_.errors); broken_ = true; return v; }
    if (b.center_hz != center) { bump(counts_.wrong_center); return v; }
    if (b.settling) { bump(counts_.settling); return v; }
    // A guard was asked for but the driver cannot classify the block (an error voided it for the rest of the epoch). The
    // first such block of an epoch is dropped; a whole block is longer than any sensible guard, so later ones are used.
    if (guard_configured && !b.guard_passed && unknown_blocks_++ == 0) { bump(counts_.settling); return v; }
    v.accept = true;
    v.discontinuity = broken_ || b.epoch != used_epoch_;
    v.landed = landed_.load(std::memory_order_relaxed) != wanted;
    broken_ = false;
    used_epoch_ = b.epoch;
    bump(counts_.accepted);
    if (v.landed) { bump(counts_.landings); landed_.store(wanted, std::memory_order_release); }
    return v;
  }

  Counts counts() const noexcept { return counts_; }              // a snapshot for reports; single writer
  uint64_t epoch() const noexcept { return seen_epoch_; }
  uint64_t generation() const noexcept { return seen_generation_; }
  void reset() noexcept {                                         // not while admit() runs
    center_ = 0; wanted_ = 0; landed_ = 0; seen_epoch_ = seen_generation_ = used_epoch_ = 0; unknown_blocks_ = 0;
    broken_ = false; counts_ = {};
  }

 private:
  static void bump(uint32_t& n) noexcept { ++n; }
  std::atomic<uint32_t> center_{0}, wanted_{0}, landed_{0};
  uint64_t seen_epoch_ = 0, seen_generation_ = 0, used_epoch_ = 0;
  uint32_t unknown_blocks_ = 0;
  bool broken_ = false;
  Counts counts_;
};

}  // namespace orcsdr::dv_acq

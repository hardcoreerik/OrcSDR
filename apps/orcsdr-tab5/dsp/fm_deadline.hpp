#pragma once
#include <atomic>
#include <cstdint>

namespace orcsdr::dsp {

// One DSP writer, any number of readers. Wall time spent processing each
// CU8 block relative to its own duration. This is not core utilization.
class FmDeadline {
 public:
  void reset() {
    rate_ = 0;
    peak_ = 0;
    published_.store(0, std::memory_order_relaxed);
  }

  void observe(uint32_t now_us, uint32_t elapsed_us, uint32_t bytes, uint32_t rate) {
    if (!rate || !bytes || (bytes & 1u)) return;
    if (rate != rate_ || now_us - last_us_ >= 1000000u) {
      reset();
      rate_ = rate;
      start_us_ = now_us;
    } else if (now_us - start_us_ >= 1000000u) {
      published_.store(peak_, std::memory_order_relaxed);
      peak_ = 0;
      start_us_ = now_us;
    }
    last_us_ = now_us;
    const uint64_t percent = (uint64_t{elapsed_us} * rate) / (uint64_t{bytes / 2} * 10000u);
    if (percent > peak_) peak_ = percent > 999u ? 999u : static_cast<uint32_t>(percent);
  }

  uint32_t percent() const { return published_.load(std::memory_order_relaxed); }

 private:
  uint32_t start_us_ = 0, last_us_ = 0, rate_ = 0, peak_ = 0;
  std::atomic<uint32_t> published_{0};
};

}  // namespace orcsdr::dsp

#pragma once

#include <cstdint>

namespace orcsdr::ft8 {

// The FT8 decoder wants the receiver at its own low rate. That rate is asked for when a band is chosen, and given up when the decoder stops: a visit
// to Settings, a dongle that was unplugged, a start that ran out of memory. The screen can bring the decoder back without a band being chosen, and it
// then listened to the full-rate stream: ten times the work, the speaker on, and on a slower board every slot refused for missing samples.
//
// This says when to choose the band again. It never does while something else holds the rate.
class RateKeeper {
 public:
  static constexpr uint32_t kSettleMs = 1000;   // a band choice in progress gets its rate within this time
  static constexpr uint32_t kRetryMs = 10000;

  // listening: the decoder runs, its screen is up, and the receiver streams. rate_held: someone has asked for a rate. low_rate: it already streams at
  // the decoder's rate, or cannot.
  bool step(bool listening, bool rate_held, bool low_rate, uint32_t now_ms) {
    if (!listening || rate_held || low_rate) {
      waiting_ = false;
      return false;
    }
    if (!waiting_) {
      waiting_ = true;
      due_ms_ = now_ms + kSettleMs;
      return false;
    }
    if (static_cast<int32_t>(now_ms - due_ms_) < 0) return false;
    due_ms_ = now_ms + kRetryMs;
    return true;
  }

 private:
  bool waiting_ = false;
  uint32_t due_ms_ = 0;
};

}  // namespace orcsdr::ft8

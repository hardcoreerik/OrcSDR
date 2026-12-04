#pragma once

#include <array>
#include <cstdint>

namespace p25::phase2 {

enum class IschKind : uint8_t { Invalid, Sync, Information };

struct Isch {
  IschKind kind = IschKind::Invalid;
  uint8_t bit_errors = 0;
  // The following fields apply to I-ISCH only.
  uint8_t index = 0;
  uint8_t lch = 0;
  uint8_t lch_type = 0;
  bool lch_flag = false;
  uint8_t ultraframe = 0;
};

// Forty on-air bits, first bit at bit 39. Accepts at most two corrected
// bits for either ISCH type (conservative RX policy, not the FEC limit).
Isch decode_isch(uint64_t word);

struct Burst {
  // 20 ISCH dibits (straddling the physical slot boundary) followed by
  // 160 contiguous dibits of the associated outbound slot's payload.
  std::array<uint8_t, 180> dibits{};
  uint8_t index = 0;  // Chronological 0..11 position in the superframe.
  uint8_t slot = 0;   // Physical 0/1 alternation, NOT the logical channel.
  uint8_t lch = 0;    // Outbound logical channel, inverted in slots 10/11.
  Isch isch{};
};

class Framer {
 public:
  void reset();
  bool locked() const { return index_ < 12; }

  // Input is one contiguous, polarity-normalized hard dibit at a time.
  // Retunes, timing/phase changes, and known input gaps require reset().
  // Invalid dibits (>3) also reset. 'out' is written only on true, after
  // the next ISCH corroborates cadence; a pending final burst is not emitted.
  bool push(uint8_t dibit, Burst& out);

 private:
  void begin(uint64_t header, const Isch& isch, uint8_t index);
  std::array<uint8_t, 180> dibits_{};
  uint64_t history_ = 0;
  Isch isch_{};
  unsigned offset_ = 0;
  uint8_t seen_ = 0;
  uint8_t index_ = 0xff;
};

}  // namespace p25::phase2

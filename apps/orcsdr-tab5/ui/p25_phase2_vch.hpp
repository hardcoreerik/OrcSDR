#pragma once

#include <array>
#include <cstdint>

namespace orcsdr::p25phase2::vch {

using Dibits = std::array<uint8_t, 36>;  // Annex H symbol order, first bit in bit 1.
using Bits = std::array<uint8_t, 72>;    // Same order, one byte per bit.
using Ambe49 = std::array<uint8_t, 7>;   // u0/u1/u2/u3, MSB-first; 7 low pad bits zero.

enum class Status : uint8_t { ok, invalid_input, uncorrectable_c0 };

struct Frame {
  Ambe49 ambe{};
  uint8_t corrected_c0 = 0;  // Includes the extended parity bit.
  uint8_t corrected_c1 = 0;
};

// Aligned, already PN44-descrambled VCH from a separately established clear call.
// The local C1 modulation is channel coding, not encryption. This primitive does
// not establish alignment, clear-call status, or intelligibility. On failure
// frame is cleared. On success the counts are distance to a candidate codeword,
// not estimates of all channel errors. C1 has no uncorrectable indication, and
// C2/C3 (25 bits) have no FEC. Five or more C0 errors can also miscorrect.
Status decode(const Dibits& dibits, Frame& frame) noexcept;
Status decode(const Bits& bits, Frame& frame) noexcept;

}  // namespace orcsdr::p25phase2::vch

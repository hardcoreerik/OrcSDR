// OrcSDR receive-only YSF frame payload: callsign data channel and V/D mode 2 voice parameters.
// SPDX-License-Identifier: AGPL-3.0-or-later
// Coding follows Yaesu, Amateur Radio Digital Specifications v1.02, sections 4.2 and 4.5.
#pragma once
#include "orcsdr_digital_voice_rx/ysf_frontend.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace orcsdr::digital_voice_rx::ysf {

inline constexpr std::size_t kLongDchBits = 360;  // header, terminator: 20 data bytes
inline constexpr std::size_t kShortDchBits = 200; // V/D mode 2: 10 data bytes
inline constexpr std::size_t kVchBits = 104;      // V/D mode 2 voice block
inline constexpr std::size_t kVoiceBits = 49;     // AMBE+2 2450 parameter bits
inline constexpr std::size_t kVoicePerFrame = 5;
inline constexpr std::size_t kCallsignBytes = 10;

// "Soft" bits, in on-air order: positive means 0, negative means 1, the
// magnitude is reliability. Plain hard bits are +1 / -1.

// False unless the CRC over the data channel holds. On success `out` receives
// 20 bytes (360 bits) or 10 bytes (200 bits) with the whitening removed.
[[nodiscard]] bool decode_dch(const float* soft, std::size_t bits, std::uint8_t* out) noexcept;

struct VoiceFrame {
    std::array<std::uint8_t, kVoiceBits> bits{}; // 0/1, vocoder parameter order
    std::uint8_t disagreements = 0;              // of 27 repeated bits whose copies differ
};

// One 104-bit V/D mode 2 voice block. The copies of the 27 repeated bits are
// combined by reliability. There is no CRC: this is not evidence of anything.
void decode_vd2_voice(const float* soft104, VoiceFrame& out) noexcept;

struct FramePayload {
    std::uint64_t sample_index = 0; // approximate IQ sample of the frame's first symbol
    bool fich_valid = false;
    Fich fich{};                    // this frame's FICH, or the last valid one when !fich_valid
    bool new_lock = false;          // first payload since the front end (re)acquired
    // Header and terminator: [0] destination+source, [1] downlink+uplink.
    // V/D mode 2: [0] holds the 10 bytes that this FICH frame number carries.
    std::array<bool, 2> data_valid{};
    std::array<std::array<std::uint8_t, 2 * kCallsignBytes>, 2> data{};
    std::uint8_t voice_count = 0;   // 5 for a V/D mode 2 communication frame
    std::array<VoiceFrame, kVoicePerFrame> voice{};
};

// Feed it every front-end symbol in order. Returns true at the end of a frame
// that has a valid FICH, or that has a matched sync and follows a valid V/D
// mode 2 communication frame in the same lock (voice only, so one bad FICH does
// not cut the speech).
class PayloadDecoder final {
public:
    void reset() noexcept;
    [[nodiscard]] bool push(const FrontendSymbol& symbol, FramePayload& out) noexcept;

private:
    std::array<float, 960> soft_{};
    std::array<std::uint8_t, kFichBits> fich_bits_{};
    std::uint64_t start_sample_ = 0;
    std::uint16_t expected_ = 0;
    bool collecting_ = false;
    bool have_fich_ = false;
    bool announce_ = true;
    std::uint8_t unconfirmed_ = 0; // frames since the last valid FICH
    Fich last_{};
};

// Callsigns gathered over one transmission. A field is empty until a CRC-valid
// block carried printable text for it.
struct Callsigns {
    std::array<char, kCallsignBytes + 1> destination{};
    std::array<char, kCallsignBytes + 1> source{};
    std::array<char, kCallsignBytes + 1> downlink{};
    std::array<char, kCallsignBytes + 1> uplink{};
    bool ended = false; // a terminator has been seen: these belong to a finished transmission
};
// Clears on a new lock, a header, or the first frame after a terminator, then fills from `payload`. True if a field changed.
bool update_callsigns(const FramePayload& payload, Callsigns& calls) noexcept;

} // namespace orcsdr::digital_voice_rx::ysf

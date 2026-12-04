// OrcSDR receive-only YSF frame payload.
// SPDX-License-Identifier: AGPL-3.0-or-later
// Coding follows Yaesu, Amateur Radio Digital Specifications v1.02, sections 4.2 and 4.5.
#include "orcsdr_digital_voice_rx/ysf_payload.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace orcsdr::digital_voice_rx::ysf {
namespace {
constexpr std::size_t kFrameSymbols = 480;
constexpr std::size_t kSyncSymbols = 20;
constexpr std::size_t kPayloadBit = 2 * (kSyncSymbols + kFichBits / 2); // first payload bit of a frame
constexpr std::size_t kLongSteps = kLongDchBits / 2;
constexpr std::uint8_t kMaxUnconfirmed = 4; // frames of voice carried past the last valid FICH

// PN(9,5) whitening, register S08..S00 starting at 111001001, restarted per unit.
class Whitening {
public:
    [[nodiscard]] unsigned next() noexcept {
        const unsigned out = state_ & 1U;
        state_ = (state_ >> 1U) | (((state_ ^ (state_ >> 4U)) & 1U) << 8U);
        return out;
    }
private:
    unsigned state_ = 0x1C9U;
};

std::uint16_t crc16(const std::uint8_t* bytes, std::size_t count) noexcept {
    std::uint16_t crc = 0;
    for (std::size_t i = 0; i < count; ++i) {
        crc ^= static_cast<std::uint16_t>(bytes[i] << 8U);
        for (int j = 0; j < 8; ++j)
            crc = static_cast<std::uint16_t>((crc << 1U) ^ ((crc & 0x8000U) ? 0x1021U : 0U));
    }
    return static_cast<std::uint16_t>(~crc);
}

unsigned odd(unsigned v) noexcept {
    unsigned n = 0;
    for (; v; v &= v - 1U) n ^= 1U;
    return n;
}

// Soft-decision Viterbi, K=5 rate 1/2, terminated by four zero bits.
void viterbi(const float* coded, std::size_t steps, std::uint8_t* decoded) noexcept {
    constexpr unsigned kStates = 16;
    std::array<float, kStates> metric{};
    std::array<float, kStates> next{};
    std::array<std::uint16_t, kLongSteps> history{}; // per step, which predecessor won, one bit per state
    metric.fill(1e9F);
    metric[0] = 0.0F;
    for (std::size_t i = 0; i < steps; ++i) {
        const float a = coded[2 * i], b = coded[2 * i + 1];
        std::uint16_t chosen = 0;
        for (unsigned state = 0; state < kStates; ++state) {
            const unsigned bit = state & 1U;
            float best = 0.0F;
            for (unsigned high = 0; high < 2; ++high) {
                const unsigned from = (state >> 1U) | (high << 3U);
                const unsigned reg = (from << 1U) | bit;
                // Cost of disagreeing with each received soft bit.
                const float cost = metric[from] + (odd(reg & 0b11001U) ? a : -a) + (odd(reg & 0b10111U) ? b : -b);
                if (high == 0 || cost < best) {
                    best = cost;
                    if (high) chosen = static_cast<std::uint16_t>(chosen | (1U << state));
                }
            }
            next[state] = best;
        }
        history[i] = chosen;
        metric = next;
    }
    unsigned state = 0;
    for (std::size_t i = steps; i-- > 0;) {
        decoded[i] = static_cast<std::uint8_t>(state & 1U);
        state = (state >> 1U) | (((history[i] >> state) & 1U) << 3U);
    }
}

bool printable(const std::uint8_t* text) noexcept {
    return std::all_of(text, text + kCallsignBytes, [](std::uint8_t c) { return c >= 0x20 && c <= 0x7E; });
}
bool take(const std::uint8_t* text, std::array<char, kCallsignBytes + 1>& field) noexcept {
    if (!printable(text) || std::all_of(text, text + kCallsignBytes, [](std::uint8_t c) { return c == ' '; })) return false;
    if (std::memcmp(field.data(), text, kCallsignBytes) == 0) return false;
    std::memcpy(field.data(), text, kCallsignBytes);
    field[kCallsignBytes] = '\0';
    return true;
}
} // namespace

bool decode_dch(const float* soft, std::size_t bits, std::uint8_t* out) noexcept {
    if (!soft || !out || (bits != kLongDchBits && bits != kShortDchBits)) return false;
    const std::size_t dibits = bits / 2, width = dibits / 20, steps = dibits;
    std::array<float, kLongDchBits> coded{};
    for (std::size_t i = 0; i < dibits; ++i) {
        const std::size_t source = (i % 20) * width + i / 20; // Figures 4-30 and 4-31
        coded[2 * source] = soft[2 * i];
        coded[2 * source + 1] = soft[2 * i + 1];
    }
    std::array<std::uint8_t, kLongSteps> decoded{};
    viterbi(coded.data(), steps, decoded.data());
    const std::size_t size = (steps - 4 - 16) / 8; // 20 or 10 data bytes, then the CRC
    std::array<std::uint8_t, 22> raw{};
    for (std::size_t i = 0; i < (size + 2) * 8; ++i)
        raw[i / 8] = static_cast<std::uint8_t>(raw[i / 8] | (decoded[i] << (7 - i % 8)));
    if (crc16(raw.data(), size) != static_cast<std::uint16_t>((raw[size] << 8U) | raw[size + 1])) return false;
    Whitening pn;
    for (std::size_t i = 0; i < size * 8; ++i)
        raw[i / 8] = static_cast<std::uint8_t>(raw[i / 8] ^ (pn.next() << (7 - i % 8)));
    std::memcpy(out, raw.data(), size);
    return true;
}

void decode_vd2_voice(const float* soft, VoiceFrame& out) noexcept {
    out = VoiceFrame{};
    if (!soft) return;
    std::array<float, kVchBits> plain{};
    for (std::size_t i = 0; i < kVchBits; ++i) plain[(i % 4) * 26 + i / 4] = soft[i]; // Figure 4-32
    Whitening pn;
    for (auto& value : plain)
        if (pn.next()) value = -value;
    for (std::size_t i = 0; i < 27; ++i) {
        const float a = plain[3 * i], b = plain[3 * i + 1], c = plain[3 * i + 2];
        out.bits[i] = a + b + c < 0.0F ? 1 : 0;
        if ((a < 0.0F) != (b < 0.0F) || (a < 0.0F) != (c < 0.0F)) ++out.disagreements;
    }
    for (std::size_t i = 27; i < kVoiceBits; ++i) out.bits[i] = plain[81 + i - 27] < 0.0F ? 1 : 0;
}

void PayloadDecoder::reset() noexcept { *this = PayloadDecoder{}; }

bool PayloadDecoder::push(const FrontendSymbol& symbol, FramePayload& out) noexcept {
    if (symbol.acquired) reset();
    if (symbol.frame_symbol == 0) {
        collecting_ = true;
        expected_ = 0;
        start_sample_ = symbol.sample_index;
    }
    if (!collecting_ || symbol.frame_symbol != expected_ || expected_ >= kFrameSymbols) {
        if (collecting_) have_fich_ = false; // symbols went missing
        collecting_ = false;
        return false;
    }
    const float magnitude = std::abs(symbol.level);
    soft_[2 * expected_] = std::clamp(symbol.level, -1.0F, 1.0F);
    soft_[2 * expected_ + 1] = std::clamp(2.0F - magnitude, -1.0F, 1.0F);
    if (expected_ >= kSyncSymbols && expected_ < kSyncSymbols + kFichBits / 2) { // FICH takes the front end's own decisions
        fich_bits_[2 * (expected_ - kSyncSymbols)] = static_cast<std::uint8_t>((symbol.dibit >> 1U) & 1U);
        fich_bits_[2 * (expected_ - kSyncSymbols) + 1] = static_cast<std::uint8_t>(symbol.dibit & 1U);
    }
    if (++expected_ != kFrameSymbols) return false;
    collecting_ = false;

    FramePayload frame{};
    frame.sample_index = start_sample_;
    frame.fich_valid = decode_fich(fich_bits_.data(), frame.fich);
    const float* payload = soft_.data() + kPayloadBit;
    if (frame.fich_valid) {
        have_fich_ = true;
        unconfirmed_ = 0;
        last_ = frame.fich;
    } else {
        if (!(have_fich_ && last_.frame_type == 1 && last_.data_type == 2)) return false;
        if (unconfirmed_ >= kMaxUnconfirmed) { // carried long enough: only a new valid FICH brings voice back
            have_fich_ = false;
            return false;
        }
        ++unconfirmed_; // every frame without a valid FICH ages the carried one, heard or not
        // Voice only from a frame whose sync matched: a coasting front end may be reading noise.
        if (!symbol.sync_matched) return false;
        frame.fich = last_;
    }
    if (frame.fich.frame_type == 0 || frame.fich.frame_type == 2) {
        // Header or terminator: two data channels alternate in 72-bit blocks.
        for (std::size_t channel = 0; channel < 2; ++channel) {
            std::array<float, kLongDchBits> dch{};
            for (std::size_t block = 0; block < 5; ++block)
                std::copy_n(payload + 144 * block + 72 * channel, 72, dch.data() + 72 * block);
            frame.data_valid[channel] = decode_dch(dch.data(), kLongDchBits, frame.data[channel].data());
        }
    } else if (frame.fich.frame_type == 1 && frame.fich.data_type == 2) {
        // V/D mode 2: 40 data-channel bits then a 104-bit voice block, five times.
        std::array<float, kShortDchBits> dch{};
        for (std::size_t block = 0; block < kVoicePerFrame; ++block) {
            std::copy_n(payload + 144 * block, 40, dch.data() + 40 * block);
            decode_vd2_voice(payload + 144 * block + 40, frame.voice[block]);
        }
        frame.voice_count = kVoicePerFrame;
        // Without this frame's FICH the frame number, so the field, is unknown.
        if (frame.fich_valid) frame.data_valid[0] = decode_dch(dch.data(), kShortDchBits, frame.data[0].data());
    }
    frame.new_lock = announce_;
    announce_ = false;
    out = frame;
    return true;
}

bool update_callsigns(const FramePayload& payload, Callsigns& calls) noexcept {
    const bool header = payload.fich_valid && payload.fich.frame_type == 0;
    const Callsigns before = calls;
    const bool terminator = payload.fich_valid && payload.fich.frame_type == 2;
    if (payload.new_lock || header || (calls.ended && !terminator)) calls = Callsigns{};
    if (terminator) calls.ended = true; // kept for the terminator; the next transmission starts empty
    const std::uint8_t frame_type = payload.fich.frame_type;
    if (frame_type == 0 || frame_type == 2) {
        if (payload.data_valid[0]) {
            take(payload.data[0].data(), calls.destination);
            take(payload.data[0].data() + kCallsignBytes, calls.source);
        }
        if (payload.data_valid[1]) {
            take(payload.data[1].data(), calls.downlink);
            take(payload.data[1].data() + kCallsignBytes, calls.uplink);
        }
    } else if (payload.data_valid[0] && payload.fich_valid) {
        // Table 4-4: frame numbers 0..3 carry destination, source, downlink, uplink.
        std::array<char, kCallsignBytes + 1>* fields[] = {&calls.destination, &calls.source, &calls.downlink, &calls.uplink};
        if (payload.fich.frame_number < 4) take(payload.data[0].data(), *fields[payload.fich.frame_number]);
    }
    return calls.destination != before.destination || calls.source != before.source || calls.downlink != before.downlink ||
           calls.uplink != before.uplink;
}
} // namespace orcsdr::digital_voice_rx::ysf

// Test-only transmit side of the YSF payload: data channel, V/D mode 2 voice block, whole frames.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "orcsdr_digital_voice_rx/ysf_payload.hpp"
#include "ysf_modulator.hpp"
#include <string>

namespace ysf_test {
using Bits = std::vector<std::uint8_t>;
namespace ysf = orcsdr::digital_voice_rx::ysf;

// PN(9,5) from a shift register, initial S08..S00 = 111001001.
inline Bits pn(std::size_t count) {
    unsigned reg = 0x1C9;
    Bits out;
    for (std::size_t i = 0; i < count; ++i) {
        out.push_back(reg & 1U);
        const unsigned feedback = (reg ^ (reg >> 4)) & 1U;
        reg = (reg >> 1) | (feedback << 8);
    }
    return out;
}
inline Bits encode_dch(const std::string& text, bool bad_crc = false) {
    std::vector<std::uint8_t> bytes(text.begin(), text.end());
    const auto white = pn(bytes.size() * 8);
    for (std::size_t i = 0; i < white.size(); ++i) bytes[i / 8] ^= static_cast<std::uint8_t>(white[i] << (7 - i % 8));
    std::uint16_t crc = ysf_oracle::ccitt_msb(bytes.data(), bytes.size());
    if (bad_crc) crc ^= 1;
    bytes.push_back(static_cast<std::uint8_t>(crc >> 8));
    bytes.push_back(static_cast<std::uint8_t>(crc));
    Bits plain;
    for (auto b : bytes)
        for (int j = 7; j >= 0; --j) plain.push_back((b >> j) & 1);
    plain.insert(plain.end(), 4, 0);
    Bits coded;
    unsigned memory = 0;
    for (auto bit : plain) {
        coded.push_back((bit ^ (memory >> 2) ^ (memory >> 3)) & 1);
        coded.push_back((bit ^ memory ^ (memory >> 1) ^ (memory >> 3)) & 1);
        memory = ((memory << 1) | bit) & 15;
    }
    const std::size_t dibits = coded.size() / 2, width = dibits / 20;
    Bits air(coded.size());
    std::size_t at = 0;
    for (std::size_t column = 0; column < width; ++column)
        for (std::size_t row = 0; row < 20; ++row) {
            const std::size_t source = row * width + column;
            air[at++] = coded[2 * source];
            air[at++] = coded[2 * source + 1];
        }
    return air;
}
inline Bits encode_voice(const Bits& params) {
    Bits s;
    for (int i = 0; i < 27; ++i) s.insert(s.end(), 3, params[i]);
    s.insert(s.end(), params.begin() + 27, params.end());
    s.push_back(0);
    const auto white = pn(104);
    for (int i = 0; i < 104; ++i) s[i] ^= white[i];
    Bits air;
    for (int column = 0; column < 26; ++column)
        for (int row = 0; row < 4; ++row) air.push_back(s[row * 26 + column]);
    return air;
}
inline std::vector<float> soft(const Bits& bits) {
    std::vector<float> out;
    for (auto b : bits) out.push_back(b ? -1.0F : 1.0F);
    return out;
}
inline Bits random_bits(std::mt19937& gen, std::size_t count) {
    Bits out;
    for (std::size_t i = 0; i < count; ++i) out.push_back(gen() & 1);
    return out;
}
inline Bits frame_head(unsigned fi, unsigned fn) {
    Bits bits;
    for (int i = 39; i >= 0; --i) bits.push_back((ysf::kFrameSync40 >> i) & 1U);
    const std::uint32_t info = (fi << 30) | (2U << 28) | (fn << 19) | (6U << 16) | (2U << 8);
    const auto fich = ysf_oracle::fich_encoded(info);
    bits.insert(bits.end(), fich.begin(), fich.end());
    return bits;
}
inline Bits long_frame(unsigned fi, const std::string& csd1, const std::string& csd2) {
    auto bits = frame_head(fi, 0);
    const auto a = encode_dch(csd1), b = encode_dch(csd2);
    for (int i = 0; i < 5; ++i) {
        bits.insert(bits.end(), a.begin() + 72 * i, a.begin() + 72 * (i + 1));
        bits.insert(bits.end(), b.begin() + 72 * i, b.begin() + 72 * (i + 1));
    }
    return bits;
}
inline Bits vd2_frame(unsigned fn, const std::string& field, const std::vector<Bits>& voice) {
    auto bits = frame_head(1, fn);
    const auto d = encode_dch(field);
    for (int i = 0; i < 5; ++i) {
        bits.insert(bits.end(), d.begin() + 40 * i, d.begin() + 40 * (i + 1));
        const auto v = encode_voice(voice[i]);
        bits.insert(bits.end(), v.begin(), v.end());
    }
    return bits;
}
} // namespace ysf_test

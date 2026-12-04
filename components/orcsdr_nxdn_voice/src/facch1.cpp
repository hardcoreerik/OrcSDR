// SPDX-License-Identifier: AGPL-3.0-or-later
#include "voice_gate.hpp"

namespace orcsdr::nxdn::voice {
namespace {
constexpr unsigned kInfinity = 10000;
unsigned parity(unsigned x) noexcept {
    x ^= x >> 4U;
    x ^= x >> 2U;
    x ^= x >> 1U;
    return x & 1U;
}
unsigned value(const uint8_t* bits, unsigned count) noexcept {
    unsigned result = 0;
    for (unsigned i = 0; i < count; ++i) result = (result << 1U) | bits[i];
    return result;
}
unsigned crc12(const uint8_t* bits) noexcept {
    unsigned reg = 0xfffU;
    for (unsigned i = 0; i < 80; ++i) {
        const auto feedback = ((reg >> 11U) ^ bits[i]) & 1U;
        reg = ((reg << 1U) & 0xfffU) ^ (feedback ? 0x80fU : 0U);
    }
    return reg;
}
} // namespace

bool facch(const uint8_t* wire, Payload& payload, uint8_t& distance) noexcept {
    if (!wire) return false;
    std::array<uint8_t, 144> ordered{};
    for (unsigned i = 0; i < ordered.size(); ++i) {
        if (wire[i] > 1) return false;
        ordered[(i % 9U) * 16U + i / 9U] = wire[i];
    }
    // Explicit erasure at every punctured position.
    std::array<int8_t, 192> code{};
    for (unsigned i = 0, j = 0; i < code.size(); ++i)
        code[i] = i % 4U == 1U ? -1 : static_cast<int8_t>(ordered[j++]);
    std::array<unsigned, 16> previous{}, current{};
    previous.fill(kInfinity);
    previous[0] = 0;
    std::array<std::array<uint8_t, 16>, 96> trace{};
    for (unsigned t = 0; t < trace.size(); ++t) {
        current.fill(kInfinity);
        for (unsigned state = 0; state < 16; ++state) {
            if (previous[state] == kInfinity) continue;
            for (unsigned bit = 0; bit < 2; ++bit) {
                const unsigned reg = (state << 1U) | bit;
                const unsigned next = reg & 15U;
                unsigned cost = previous[state];
                if (code[2*t] >= 0 && unsigned(code[2*t]) != parity(reg & 0x19U)) ++cost;
                if (code[2*t+1] >= 0 && unsigned(code[2*t+1]) != parity(reg & 0x17U)) ++cost;
                if (cost < current[next]) {
                    current[next] = cost;
                    trace[t][next] = static_cast<uint8_t>(state);
                }
            }
        }
        previous = current;
    }
    // Conservative historical cap: a severely repaired CRC match is not qualified.
    if (previous[0] > 8) return false;
    std::array<uint8_t, 96> decoded{};
    unsigned state = 0;
    for (unsigned t = decoded.size(); t-- > 0;) {
        decoded[t] = static_cast<uint8_t>(state & 1U);
        state = trace[t][state];
    }
    if (state || value(decoded.data()+92, 4) ||
        crc12(decoded.data()) != value(decoded.data()+80, 12)) return false;
    Payload result{};
    for (unsigned i = 0; i < result.size(); ++i)
        result[i] = static_cast<uint8_t>(value(decoded.data()+8*i, 8));
    payload = result;
    distance = static_cast<uint8_t>(previous[0]);
    return true;
}
} // namespace orcsdr::nxdn::voice

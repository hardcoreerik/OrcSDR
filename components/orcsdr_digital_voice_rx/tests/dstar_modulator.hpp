// Test-only D-STAR DV transmitter: header encoder, frame layout and GMSK.
// SPDX-License-Identifier: AGPL-3.0-or-later
// Written separately from the receiver, but both follow our own reading of the
// JARL standard: agreement is not on-air proof.
#pragma once
#include "orcsdr_digital_voice_rx/dstar_receiver.hpp"
#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <vector>

namespace dstar_test {
using namespace orcsdr::digital_voice_rx;
constexpr double kPi = 3.14159265358979323846;
using Bits = std::vector<std::uint8_t>;

inline void append(Bits& out, std::uint32_t value, unsigned count) { // first bit is the most significant
    for (unsigned i = count; i-- > 0;) out.push_back(static_cast<std::uint8_t>((value >> i) & 1U));
}

inline Bits header_bits(const std::string& my, const std::string& ur = "CQCQCQ", const std::string& rpt1 = "DIRECT",
                        const std::string& rpt2 = "DIRECT", const std::string& suffix = "ORC") {
    std::vector<std::uint8_t> raw(3, 0);
    auto field = [&raw](const std::string& s, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i) raw.push_back(static_cast<std::uint8_t>(i < s.size() ? s[i] : ' '));
    };
    field(rpt2, 8);
    field(rpt1, 8);
    field(ur, 8);
    field(my, 8);
    field(suffix, 4);
    std::uint16_t crc = 0xFFFF;
    for (std::uint8_t b : raw) {
        crc = static_cast<std::uint16_t>(crc ^ b);
        for (int i = 0; i < 8; ++i) crc = static_cast<std::uint16_t>((crc >> 1) ^ ((crc & 1) ? 0x8408 : 0));
    }
    crc = static_cast<std::uint16_t>(~crc);
    raw.push_back(static_cast<std::uint8_t>(crc & 255));
    raw.push_back(static_cast<std::uint8_t>(crc >> 8));
    Bits in;
    for (std::uint8_t b : raw)
        for (int i = 0; i < 8; ++i) in.push_back(static_cast<std::uint8_t>((b >> i) & 1));
    in.push_back(0);
    in.push_back(0);
    Bits coded;
    unsigned memory = 0;
    for (std::uint8_t b : in) {
        coded.push_back(static_cast<std::uint8_t>(b ^ (memory & 1) ^ ((memory >> 1) & 1)));
        coded.push_back(static_cast<std::uint8_t>(b ^ ((memory >> 1) & 1)));
        memory = ((memory << 1) | b) & 3;
    }
    Bits out;
    for (unsigned r = 0; r < 24; ++r)
        for (unsigned c = 0; c < 28; ++c)
            if (r + 24 * c < 660) out.push_back(coded[r + 24 * c]);
    unsigned s = 0x7F;
    for (unsigned i = 0; i < 660; ++i) {
        out[i] ^= static_cast<std::uint8_t>((s >> 6) & 1);
        s = ((s << 1) | (((s >> 6) ^ (s >> 3)) & 1)) & 0x7F;
    }
    return out;
}

struct Call {
    Bits bits;
    std::vector<Bits> frames; // 96 bits each
    std::size_t first_frame_bit = 0;
};

// Bit sync, frame sync, header, frames (data sync in every 21st), end pattern.
inline Call make_call(std::size_t frames, const std::string& my = "ORCTEST", std::uint32_t seed = 5) {
    Call call;
    std::mt19937 gen(seed);
    for (int i = 0; i < 32; ++i) append(call.bits, 2, 2);
    append(call.bits, dstar::kFrameSync15, 15);
    const Bits header = header_bits(my);
    call.bits.insert(call.bits.end(), header.begin(), header.end());
    call.first_frame_bit = call.bits.size();
    for (std::size_t n = 0; n < frames; ++n) {
        Bits frame;
        for (std::size_t i = 0; i < dstar::kVoiceFrameBits; ++i) frame.push_back(static_cast<std::uint8_t>(gen() & 1U));
        if (n % dstar::kFramesPerSync == 0) {
            frame.resize(dstar::kVoiceBitCount);
            append(frame, dstar::kDataSync24, 24);
        }
        call.bits.insert(call.bits.end(), frame.begin(), frame.end());
        call.frames.push_back(frame);
    }
    for (int i = 0; i < 16; ++i) append(call.bits, 2, 2);
    append(call.bits, dstar::kEndSync15, 15);
    call.bits.push_back(0);
    return call;
}

struct Params {
    double cfo_hz = 0.0;
    double amplitude = 1.0;
    double deviation_scale = 1.0;
    double ppm = 0.0;     // positive: transmitted bits are longer
    double shift = 0.0;   // fractional sample timing
    double snr_db = 1000.0; // in 12.5 kHz; >= 1000 means no noise
    std::uint32_t seed = 3;
    bool invert = false;
    std::size_t lead = 4800;
    std::size_t tail = 4800;
};

// GMSK, BT 0.5, +/-1200 Hz: bit 1 is the higher frequency.
inline std::vector<dstar::IQSample> modulate(const Bits& bits, const Params& p) {
    const double spacing = 10.0 * (1.0 + p.ppm * 1e-6);
    const double sigma_t = std::sqrt(std::log(2.0)) / (2.0 * kPi * 0.5) * 10.0;
    const auto body = static_cast<std::size_t>(std::ceil(static_cast<double>(bits.size()) * spacing));
    std::vector<double> hz(p.lead + body + p.tail, 0.0);
    for (std::size_t k = 0; k < bits.size(); ++k) {
        const double start = static_cast<double>(p.lead) + p.shift + static_cast<double>(k) * spacing;
        const double end = start + spacing;
        const long long first = static_cast<long long>(start) - 20, last = static_cast<long long>(end) + 21;
        for (long long n = std::max(0LL, first); n <= last && n < static_cast<long long>(hz.size()); ++n) {
            const double a = (static_cast<double>(n) - start) / (std::sqrt(2.0) * sigma_t);
            const double b = (static_cast<double>(n) - end) / (std::sqrt(2.0) * sigma_t);
            hz[static_cast<std::size_t>(n)] += (bits[k] ? 1200.0 : -1200.0) * p.deviation_scale * 0.5 * (std::erf(a) - std::erf(b));
        }
    }
    std::mt19937 gen(p.seed);
    std::normal_distribution<double> normal(0.0, 1.0);
    const double sigma = p.snr_db >= 1000.0 ? 0.0 : std::sqrt(48000.0 / (2.0 * 12500.0 * std::pow(10.0, p.snr_db / 10.0)));
    std::vector<dstar::IQSample> iq;
    iq.reserve(hz.size());
    double phase = 0.4;
    for (double f : hz) {
        phase = std::fmod(phase + 2.0 * kPi * ((p.invert ? -f : f) + p.cfo_hz) / 48000.0, 2.0 * kPi);
        double re = std::cos(phase), im = std::sin(phase);
        if (sigma > 0.0) { re += sigma * normal(gen); im += sigma * normal(gen); }
        iq.push_back({static_cast<float>(p.amplitude * re), static_cast<float>(p.amplitude * im)});
    }
    return iq;
}

inline std::vector<dstar::IQSample> noise_only(std::size_t count, double sigma, std::uint32_t seed) {
    std::mt19937 gen(seed);
    std::normal_distribution<float> normal(0.0F, static_cast<float>(sigma));
    std::vector<dstar::IQSample> iq(count);
    for (auto& x : iq) { x.re = normal(gen); x.im = normal(gen); }
    return iq;
}

} // namespace dstar_test

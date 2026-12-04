// Test-only YSF C4FM transmitter, receive harness and scoring.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "orcsdr_digital_voice_rx/metadata.hpp"
#include "orcsdr_digital_voice_rx/ysf_frontend.hpp"
#include "ysf_oracle.hpp"
#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

namespace ysf_test {
using namespace orcsdr::digital_voice_rx;
constexpr double kPi = 3.14159265358979323846;

struct Params {
    std::size_t frames = 10;
    double cfo_hz = 0.0;
    double amplitude = 1.0;
    double deviation_scale = 1.0;
    double ppm = 0.0;              // positive: transmitted symbols are longer
    double shift = 0.0;            // fractional sample timing
    double snr_db = 1000.0;        // in 12.5 kHz; >= 1000 means no noise
    std::uint32_t seed = 3;
    bool invert = false;
    bool full_raised_cosine = false;
    bool no_sync = false;
    double dc = 0.0;               // receiver DC offset, relative to the carrier
    double imbalance = 0.0;        // Q gain error and the same value as phase error (rad)
    double adjacent_db = -1000.0;  // second C4FM signal 12.5 kHz up; <= -1000 off
    std::size_t lead = 2400;       // unmodulated carrier before and after
    std::size_t tail = 960;
    const std::vector<std::vector<std::uint8_t>>* frame_bits = nullptr; // 960 bits each; replaces the built frames
};

struct Signal {
    Params params;
    std::vector<ysf::IQSample> iq;
    std::vector<std::uint8_t> dibits;
    std::vector<std::uint32_t> info;
};

// Unit-integral Nyquist pulses in symbol units, roll-off 0.2.
inline double root_raised_cosine(double t) {
    constexpr double a = 0.2;
    if (std::abs(t) < 1e-9) return 1.0 + a * (4.0 / kPi - 1.0);
    if (std::abs(std::abs(t) - 1.0 / (4 * a)) < 1e-9)
        return a / std::sqrt(2.0) * ((1 + 2 / kPi) * std::sin(kPi / (4 * a)) + (1 - 2 / kPi) * std::cos(kPi / (4 * a)));
    return (std::sin(kPi * t * (1 - a)) + 4 * a * t * std::cos(kPi * t * (1 + a))) / (kPi * t * (1 - 16 * a * a * t * t));
}
inline double raised_cosine(double t) {
    constexpr double a = 0.2;
    const double sinc = std::abs(t) < 1e-9 ? 1.0 : std::sin(kPi * t) / (kPi * t);
    const double d = 1.0 - 4 * a * a * t * t;
    if (std::abs(d) < 1e-9) return sinc * kPi / 4;
    return sinc * std::cos(kPi * a * t) / d;
}

inline double level_of(std::uint8_t dibit) {
    constexpr double levels[4] = {1.0, 3.0, -1.0, -3.0};
    return levels[dibit & 3];
}

inline Signal make(const Params& p) {
    Signal s;
    s.params = p;
    std::mt19937 gen(p.seed);
    std::uniform_int_distribution<int> coin(0, 1);
    if (p.frame_bits)
        for (const auto& bits : *p.frame_bits)
            for (std::size_t i = 0; i < bits.size(); i += 2)
                s.dibits.push_back(static_cast<std::uint8_t>((bits[i] << 1) | bits[i + 1]));
    for (std::size_t n = 0; !p.frame_bits && n < p.frames; ++n) {
        const std::uint32_t info = (1U << 30) | (2U << 28) | (3U << 16) |
                                   (static_cast<std::uint32_t>(n % 8) << 19) | (2U << 8) |
                                   static_cast<std::uint32_t>((n * 5 + p.seed) % 128);
        s.info.push_back(info);
        std::vector<std::uint8_t> bits;
        for (int i = 39; i >= 0; --i)
            bits.push_back(p.no_sync ? static_cast<std::uint8_t>(coin(gen))
                                     : static_cast<std::uint8_t>((ysf::kFrameSync40 >> i) & 1U));
        const auto fich = ysf_oracle::fich_encoded(info);
        bits.insert(bits.end(), fich.begin(), fich.end());
        while (bits.size() < ysf::kFrameBits) bits.push_back(static_cast<std::uint8_t>(coin(gen)));
        for (std::size_t i = 0; i < bits.size(); i += 2)
            s.dibits.push_back(static_cast<std::uint8_t>((bits[i] << 1) | bits[i + 1]));
    }
    const double spacing = 10.0 * (1.0 + p.ppm * 1e-6);
    const std::size_t body = static_cast<std::size_t>(std::ceil(static_cast<double>(s.dibits.size()) * spacing));
    std::vector<double> hz(p.lead + body + p.tail, 0.0);
    for (std::size_t k = 0; k < s.dibits.size(); ++k) {
        const double centre = static_cast<double>(p.lead) + p.shift + static_cast<double>(k) * spacing;
        const auto first = static_cast<long long>(centre) - 80, last = static_cast<long long>(centre) + 81;
        for (long long n = std::max(0LL, first); n <= last && n < static_cast<long long>(hz.size()); ++n) {
            const double t = (static_cast<double>(n) - centre) / spacing;
            const double g = p.full_raised_cosine ? raised_cosine(t) : root_raised_cosine(t);
            hz[static_cast<std::size_t>(n)] += 900.0 * p.deviation_scale * level_of(s.dibits[k]) * g;
        }
    }
    std::normal_distribution<double> normal(0.0, 1.0);
    const double sigma = p.snr_db >= 1000.0 ? 0.0 : std::sqrt(48000.0 / (2.0 * 12500.0 * std::pow(10.0, p.snr_db / 10.0)));
    double phase = 0.4, next_door = 0.0;
    unsigned other = 0;
    const double neighbour = p.adjacent_db <= -1000.0 ? 0.0 : std::pow(10.0, p.adjacent_db / 20.0);
    for (double f : hz) {
        phase = std::fmod(phase + 2.0 * kPi * (f + p.cfo_hz) / 48000.0, 2.0 * kPi);
        double re = std::cos(phase), im = std::sin(phase);
        if (sigma > 0.0) { re += sigma * normal(gen); im += sigma * normal(gen); }
        // Spectrum inversion of the whole received signal, offset included, then
        // restore the offset so cfo_hz is always what the receiver input sees.
        if (p.invert) {
            const double back = 2.0 * 2.0 * kPi * p.cfo_hz * static_cast<double>(s.iq.size() + 1) / 48000.0;
            const double c = std::cos(back), q = std::sin(back), x = re, y = -im;
            re = x * c - y * q;
            im = x * q + y * c;
        }
        if (neighbour > 0.0) {
            const auto n = static_cast<double>(s.iq.size());
            next_door += 2.0 * kPi * (12500.0 + 900.0 * level_of(static_cast<std::uint8_t>(other))) / 48000.0;
            if (static_cast<std::size_t>(n) % 10 == 0) other = static_cast<unsigned>(gen() & 3U);
            re += neighbour * std::cos(next_door);
            im += neighbour * std::sin(next_door);
        }
        im = (1.0 + p.imbalance) * (im * std::cos(p.imbalance) + re * std::sin(p.imbalance));
        re += p.dc;
        s.iq.push_back({static_cast<float>(p.amplitude * re), static_cast<float>(p.amplitude * im)});
    }
    return s;
}

inline std::vector<ysf::IQSample> noise_only(std::size_t count, double sigma, std::uint32_t seed) {
    std::mt19937 gen(seed);
    std::normal_distribution<float> normal(0.0F, static_cast<float>(sigma));
    std::vector<ysf::IQSample> iq(count);
    for (auto& x : iq) { x.re = normal(gen); x.im = normal(gen); }
    return iq;
}

struct Event { std::uint64_t sample; std::uint32_t raw; };

// The front end's bits into the unchanged hard-bit Scanner.
struct Collector {
    ysf::Scanner scanner;
    std::vector<ysf::FrontendSymbol> symbols;
    std::vector<std::uint64_t> bit_samples; // since the last acquisition
    std::vector<Event> events;
    ysf::FrameDecoder frames;
    std::vector<Event> framed;       // FICH taken at the front end's frame position
    std::size_t framed_coasting = 0; // of those, in frames whose sync was missed
    static void sink(const ysf::FrontendSymbol& s, void* user) noexcept {
        auto& c = *static_cast<Collector*>(user);
        c.symbols.push_back(s);
        ysf::FramedFich found{};
        if (c.frames.push(s, found)) {
            c.framed.push_back({found.sample_index, found.fich.raw});
            if (!found.sync_matched) ++c.framed_coasting;
        }
        if (s.acquired) { c.scanner.reset(); c.bit_samples.clear(); }
        for (int shift = 1; shift >= 0; --shift) {
            c.bit_samples.push_back(s.sample_index);
            ysf::Fich fich{};
            std::uint64_t at = 0;
            if (c.scanner.push(static_cast<std::uint8_t>((s.dibit >> shift) & 1U), fich, at))
                c.events.push_back({c.bit_samples[static_cast<std::size_t>(at)], fich.raw});
        }
    }
};

inline void feed(ysf::Frontend& fe, Collector& c, const std::vector<ysf::IQSample>& iq, std::size_t chunk) {
    // Sample indices restart with reset(); offset them for multi-signal runs.
    for (std::size_t pos = 0; pos < iq.size(); pos += chunk)
        REQUIRE(fe.feed(iq.data() + pos, std::min(chunk, iq.size() - pos), &Collector::sink, &c));
}

struct Result {
    std::vector<ysf::FrontendSymbol> symbols;
    ysf::FrontendStats stats;
    std::size_t frames_decoded = 0, false_events = 0, symbol_errors = 0, symbols_covered = 0;
    std::size_t framed_decoded = 0, framed_coasting = 0;
};

inline Result receive(const Signal& s, std::size_t chunk = 480) {
    ysf::Frontend fe;
    Collector c;
    feed(fe, c, s.iq, chunk);
    Result r;
    r.symbols = c.symbols;
    r.stats = fe.stats();
    const double spacing = 10.0 * (1.0 + s.params.ppm * 1e-6);
    const double origin = static_cast<double>(s.params.lead) + s.params.shift;
    std::vector<bool> seen(s.dibits.size(), false);
    for (const auto& x : c.symbols) {
        const auto k = std::llround((static_cast<double>(x.sample_index) - origin) / spacing);
        if (k < 0 || static_cast<std::size_t>(k) >= s.dibits.size() || seen[static_cast<std::size_t>(k)]) continue;
        seen[static_cast<std::size_t>(k)] = true;
        ++r.symbols_covered;
        if (x.dibit != s.dibits[static_cast<std::size_t>(k)]) ++r.symbol_errors;
    }
    // Each event must be the FICH that was sent in that frame, once per path.
    auto score = [&](const std::vector<Event>& events) {
        std::vector<bool> decoded(s.info.size(), false);
        std::size_t good = 0;
        for (const auto& e : events) {
            const auto n = std::llround((static_cast<double>(e.sample) - origin) / (480.0 * spacing));
            if (n < 0 || static_cast<std::size_t>(n) >= s.info.size() || e.raw != s.info[static_cast<std::size_t>(n)] ||
                decoded[static_cast<std::size_t>(n)]) {
                ++r.false_events;
                continue;
            }
            decoded[static_cast<std::size_t>(n)] = true;
            ++good;
        }
        return good;
    };
    r.frames_decoded = score(c.events);
    r.framed_decoded = score(c.framed);
    r.framed_coasting = c.framed_coasting;
    return r;
}

inline void print(const char* label, const Signal& s, const Result& r) {
    std::printf("%-18s cfo=%+6.0f ppm=%+4.0f shift=%.2f dev=%.2f amp=%g FICH=%zu/%zu framed=%zu false=%zu sym=%zu/%zu err=%zu locks=%llu "
                "est_cfo=%+.0f est_dev=%.0f period=%.5f\n",
                label, s.params.cfo_hz, s.params.ppm, s.params.shift, s.params.deviation_scale, s.params.amplitude,
                r.frames_decoded, s.info.size(), r.framed_decoded, r.false_events, r.symbols_covered, s.dibits.size(), r.symbol_errors,
                static_cast<unsigned long long>(r.stats.acquisitions), static_cast<double>(r.stats.carrier_offset_hz),
                static_cast<double>(r.stats.outer_deviation_hz), static_cast<double>(r.stats.symbol_period_samples));
}
} // namespace ysf_test

// Host tests: synthetic YSF C4FM IQ -> front end hard bits -> CRC-valid FICH.
// SPDX-License-Identifier: AGPL-3.0-or-later
// The modulator below is written separately from the receiver, but both follow
// our own reading of the Yaesu specification: agreement is not on-air proof.
#include "orcsdr_digital_voice_rx/metadata.hpp"
#include "orcsdr_digital_voice_rx/ysf_frontend.hpp"
#include "ysf_modulator.hpp"
#include <chrono>
#include <cstring>
#include <limits>

using namespace orcsdr::digital_voice_rx;
using namespace ysf_test;
namespace {

void require_clean(const char* label, const Signal& s, const Result& r) {
    print(label, s, r);
    REQUIRE(r.false_events == 0);
    REQUIRE(r.frames_decoded == s.info.size());
    REQUIRE(r.framed_decoded == s.info.size());
    REQUIRE(r.symbols_covered == s.dibits.size());
    REQUIRE(r.symbol_errors == 0);
}

void clean_and_timing_phase() {
    Params p;
    const auto s = make(p);
    const auto r = receive(s);
    require_clean("clean", s, r);
    REQUIRE(r.stats.acquisitions == 1 && !r.stats.inverted);
    REQUIRE(std::abs(r.stats.outer_deviation_hz - 2700.0F) < 200.0F);
    for (int tenth = 1; tenth < 10; ++tenth) {
        Params q;
        q.shift = tenth * 0.1;
        const auto t = make(q);
        require_clean("fraction", t, receive(t));
    }
}

void frequency_offset() {
    for (double cfo : {-3500.0, -3000.0, -2000.0, -750.0, 250.0, 1500.0, 3000.0, 3500.0}) {
        Params p;
        p.cfo_hz = cfo;
        p.shift = 0.37;
        const auto s = make(p);
        const auto r = receive(s);
        require_clean("offset", s, r);
        REQUIRE(std::abs(r.stats.carrier_offset_hz - static_cast<float>(cfo)) < 120.0F);
    }
}

void level_and_deviation() {
    for (double amplitude : {1.0e-25, 1.0e-4, 0.01, 1000.0}) {
        Params p;
        p.amplitude = amplitude;
        p.cfo_hz = 600.0;
        const auto s = make(p);
        require_clean("amplitude", s, receive(s));
    }
    for (double scale : {0.75, 0.85, 1.15, 1.3}) {
        Params p;
        p.deviation_scale = scale;
        const auto s = make(p);
        require_clean("deviation", s, receive(s));
    }
}

void polarity() {
    for (double cfo : {0.0, 1200.0, -2500.0}) {
        Params p;
        p.invert = true;
        p.cfo_hz = cfo;
        const auto s = make(p);
        const auto r = receive(s);
        require_clean("inverted", s, r);
        REQUIRE(r.stats.inverted);
        // The offset is reported as seen at the input.
        REQUIRE(std::abs(r.stats.carrier_offset_hz - static_cast<float>(cfo)) < 120.0F);
    }
}

void symbol_clock() {
    for (double ppm : {-200.0, -100.0, -30.0, 30.0, 100.0, 200.0}) {
        Params p;
        p.ppm = ppm;
        p.frames = 60; // 6 s: 200 ppm drifts more than five symbols
        p.shift = 0.5;
        p.cfo_hz = 400.0;
        const auto s = make(p);
        const auto r = receive(s);
        require_clean("clock", s, r);
        REQUIRE(r.stats.acquisitions == 1);
    }
}

void transmit_shaping() {
    // A transmitter that puts the whole raised cosine on air, so the receive
    // filter is not its matched half. Real radios' filters are not known here.
    Params p;
    p.full_raised_cosine = true;
    p.cfo_hz = 800.0;
    const auto s = make(p);
    const auto r = receive(s);
    print("raised-cosine tx", s, r);
    REQUIRE(r.false_events == 0 && r.frames_decoded == s.info.size() && r.framed_decoded == s.info.size());
}

void receiver_impairments() {
    Params p;
    p.dc = 0.2;
    p.imbalance = 0.08;
    p.cfo_hz = 1100.0;
    p.snr_db = 22.0;
    const auto s = make(p);
    const auto r = receive(s);
    print("dc + imbalance", s, r);
    REQUIRE(r.false_events == 0 && r.frames_decoded == s.info.size());
    // A neighbour 12.5 kHz up, relative to the wanted signal. Unshaped 4FSK, so
    // cruder (wider) than a real C4FM neighbour.
    for (double level : {-10.0, 0.0, 10.0, 20.0, 30.0}) {
        Params q;
        q.adjacent_db = level;
        q.snr_db = 25.0;
        const auto t = make(q);
        const auto u = receive(t);
        std::printf("adjacent +12.5 kHz %+3.0f dB FICH %zu/%zu SER=%.5f\n", level, u.frames_decoded, t.info.size(),
                    u.symbols_covered ? static_cast<double>(u.symbol_errors) / static_cast<double>(u.symbols_covered) : 1.0);
        REQUIRE(u.false_events == 0);
        if (level <= 0.0) REQUIRE(u.frames_decoded == t.info.size());
    }
}

void noise_sweep() {
    for (double snr : {20.0, 17.0, 15.0, 13.0, 12.0, 11.0, 10.0, 9.0, 8.0, 7.0, 6.0, 5.0}) {
        std::size_t decoded = 0, framed = 0, coasting = 0, sent = 0, errors = 0, covered = 0;
        for (std::uint32_t seed = 1; seed <= 5; ++seed) {
            Params p;
            p.frames = 20;
            p.snr_db = snr;
            p.seed = seed;
            p.cfo_hz = 900.0;
            p.ppm = 20.0;
            p.shift = 0.13 * seed;
            const auto s = make(p);
            const auto r = receive(s);
            REQUIRE(r.false_events == 0);
            decoded += r.frames_decoded;
            framed += r.framed_decoded;
            coasting += r.framed_coasting;
            sent += s.info.size();
            errors += r.symbol_errors;
            covered += r.symbols_covered;
        }
        std::printf("noise SNR(12.5kHz)=%4.1f dB FICH scanner %zu/%zu framed %zu/%zu (coasting %zu) SER=%.5f covered=%zu\n",
                    snr, decoded, sent, framed, sent, coasting,
                    covered ? static_cast<double>(errors) / static_cast<double>(covered) : 1.0, covered);
        REQUIRE(framed >= decoded);
        if (snr >= 12.0) REQUIRE(decoded == sent);
        if (snr >= 10.0) REQUIRE(decoded * 100 >= sent * 95);
        if (snr >= 7.0) REQUIRE(framed * 100 >= sent * 98);
        if (snr >= 6.0) REQUIRE(framed * 100 >= sent * 90);
    }
}

void chunk_invariance() {
    Params p;
    p.frames = 12;
    p.snr_db = 14.0;
    p.cfo_hz = -1100.0;
    p.ppm = 40.0;
    p.invert = true;
    const auto s = make(p);
    const auto whole = receive(s);
    REQUIRE(whole.frames_decoded >= 8);
    for (std::size_t chunk : {std::size_t{1}, std::size_t{7}, std::size_t{333}, std::size_t{4801}}) {
        const auto r = receive(s, chunk);
        REQUIRE(r.symbols.size() == whole.symbols.size());
        for (std::size_t i = 0; i < r.symbols.size(); ++i) {
            const auto& a = r.symbols[i];
            const auto& b = whole.symbols[i];
            REQUIRE(a.dibit == b.dibit && a.sample_index == b.sample_index && a.frame_symbol == b.frame_symbol);
            REQUIRE(a.acquired == b.acquired && a.sync_matched == b.sync_matched);
            REQUIRE(std::memcmp(&a.error_hz, &b.error_hz, sizeof(float)) == 0);
        }
        REQUIRE(r.frames_decoded == whole.frames_decoded && r.framed_decoded == whole.framed_decoded);
    }
    std::printf("chunk invariance ok symbols=%zu FICH=%zu\n", whole.symbols.size(), whole.frames_decoded);
}

void reacquisition() {
    // Two overs with noise between them: other offset, other polarity, other timing.
    Params p;
    p.cfo_hz = 1400.0;
    p.snr_db = 22.0;
    auto first = make(p);
    Params q;
    q.cfo_hz = -1700.0;
    q.invert = true;
    q.snr_db = 22.0;
    q.seed = 9;
    q.shift = 0.6;
    const auto second = make(q);
    for (std::size_t gap : {std::size_t{1234}, std::size_t{48000}}) {
        ysf::Frontend fe;
        Collector c;
        feed(fe, c, first.iq, 480);
        feed(fe, c, noise_only(gap, 0.7, 77), 480);
        const auto boundary = first.iq.size() + gap;
        feed(fe, c, second.iq, 480);
        std::size_t a = 0, b = 0;
        for (const auto& e : c.events) {
            if (e.sample < first.iq.size()) { REQUIRE(e.raw == first.info[a]); ++a; }
            else { REQUIRE(e.sample >= boundary && e.raw == second.info[b]); ++b; }
        }
        std::printf("reacquire gap=%zu first=%zu/%zu second=%zu/%zu acquisitions=%llu\n", gap, a, first.info.size(), b,
                    second.info.size(), static_cast<unsigned long long>(fe.stats().acquisitions));
        REQUIRE(a == first.info.size());
        REQUIRE(b + 1 >= second.info.size());
        std::size_t fa = 0, fb = 0;
        for (const auto& e : c.framed) {
            if (e.sample < first.iq.size()) { REQUIRE(e.raw == first.info[fa]); ++fa; }
            else { REQUIRE(e.sample >= boundary && e.raw == second.info[fb]); ++fb; }
        }
        REQUIRE(fa == first.info.size() && fb == second.info.size());
        // reset() returns to the same state as a new object.
        fe.reset();
        Collector again;
        feed(fe, again, first.iq, 480);
        const auto fresh = receive(first, 480);
        REQUIRE(again.symbols.size() == fresh.symbols.size() && again.events.size() == fresh.frames_decoded);
    }
}

void late_entry() {
    Params p;
    p.frames = 8;
    p.cfo_hz = 700.0;
    auto s = make(p);
    ysf::Frontend fe;
    Collector c;
    const std::size_t cut = p.lead + 1500; // inside the first frame's payload
    feed(fe, c, std::vector<ysf::IQSample>(s.iq.begin() + static_cast<std::ptrdiff_t>(cut), s.iq.end()), 480);
    REQUIRE(c.events.size() == s.info.size() - 1);
    for (std::size_t i = 0; i < c.events.size(); ++i) REQUIRE(c.events[i].raw == s.info[i + 1]);
    REQUIRE(c.framed.size() == s.info.size() - 1);
    for (std::size_t i = 0; i < c.framed.size(); ++i) REQUIRE(c.framed[i].raw == s.info[i + 1]);
    std::printf("late entry FICH=%zu/%zu\n", c.events.size(), s.info.size() - 1);
}

void no_events_from_noise() {
    auto quiet = [](const char* label, const std::vector<ysf::IQSample>& iq) {
        ysf::Frontend fe;
        Collector c;
        feed(fe, c, iq, 960);
        std::printf("negative %-18s seconds=%.0f locks=%llu symbols=%zu FICH=%zu framed=%zu\n", label,
                    static_cast<double>(iq.size()) / 48000.0,
                    static_cast<unsigned long long>(fe.stats().acquisitions), c.symbols.size(), c.events.size(),
                    c.framed.size());
        REQUIRE(c.events.empty() && c.framed.empty());
    };
    quiet("noise", noise_only(48000 * 120, 1.0, 5));
    quiet("weak noise", noise_only(48000 * 20, 1.0e-4, 6));
    quiet("zeros", std::vector<ysf::IQSample>(48000, ysf::IQSample{}));
    auto carrier = noise_only(48000 * 10, 0.02, 8);
    for (std::size_t i = 0; i < carrier.size(); ++i) {
        const double ph = 2.0 * kPi * 1234.0 * static_cast<double>(i) / 48000.0;
        carrier[i].re += static_cast<float>(std::cos(ph));
        carrier[i].im += static_cast<float>(std::sin(ph));
    }
    quiet("carrier", carrier);
    Params p;
    p.frames = 200; // 20 s of C4FM with random symbols where the sync should be
    p.no_sync = true;
    p.snr_db = 25.0;
    quiet("c4fm without sync", make(p).iq);
}

// The frame decoder alone, on symbols made from known dibits.
void frame_position() {
    Params p;
    p.frames = 1;
    const auto s = make(p);
    auto run = [&](std::size_t wrong_dibit, std::size_t dropped, std::uint32_t& raw) {
        ysf::FrameDecoder decoder;
        std::size_t found = 0;
        for (std::size_t i = 0; i < s.dibits.size(); ++i) {
            if (i == dropped) continue;
            ysf::FrontendSymbol x{};
            x.frame_symbol = static_cast<std::uint16_t>(i);
            x.sample_index = 1000 + 10 * i;
            x.dibit = static_cast<std::uint8_t>(i == wrong_dibit ? s.dibits[i] ^ 1U : s.dibits[i]);
            x.sync_matched = true;
            ysf::FramedFich out{};
            if (decoder.push(x, out)) {
                REQUIRE(i == 119 && out.sample_index == 1000 && out.sync_matched);
                raw = out.fich.raw;
                ++found;
            }
        }
        return found;
    };
    std::uint32_t raw = 0;
    constexpr std::size_t none = SIZE_MAX;
    REQUIRE(run(none, none, raw) == 1 && raw == s.info[0]);
    raw = 0;
    REQUIRE(run(0, none, raw) == 1 && raw == s.info[0]); // wrong sync dibit
    REQUIRE(run(none, 60, raw) == 0);                    // a missing symbol breaks the frame
    REQUIRE(run(none, 0, raw) == 0);                     // never saw the frame start
    std::puts("frame position ok");
}

void invalid_input() {
    ysf::Frontend fe;
    Collector c;
    REQUIRE(fe.feed(nullptr, 0, nullptr));
    REQUIRE(!fe.feed(nullptr, 4, nullptr));
    std::vector<ysf::IQSample> bad(16, ysf::IQSample{1.0F, 0.0F});
    bad[9].im = std::numeric_limits<float>::quiet_NaN();
    REQUIRE(!fe.feed(bad.data(), bad.size(), nullptr));
    bad[9].im = std::numeric_limits<float>::infinity();
    REQUIRE(!fe.feed(bad.data(), bad.size(), nullptr));
    REQUIRE(fe.stats().samples == 0);
    const auto s = make(Params{});
    REQUIRE(fe.feed(s.iq.data(), s.iq.size(), nullptr)); // a null sink only counts
    REQUIRE(fe.stats().symbols >= s.dibits.size());
    // Finite but enormous samples must not poison the filters with infinities.
    std::vector<ysf::IQSample> huge(4800, ysf::IQSample{3.0e38F, -3.0e38F});
    REQUIRE(fe.feed(huge.data(), huge.size(), nullptr));
    fe.reset();
    Collector after;
    feed(fe, after, s.iq, 480);
    REQUIRE(after.events.size() == s.info.size());
}

void host_timing() {
    Params p;
    p.frames = 100;
    p.snr_db = 20.0;
    const auto s = make(p);
    ysf::Frontend fe;
    const auto start = std::chrono::steady_clock::now();
    for (int n = 0; n < 3; ++n) REQUIRE(fe.feed(s.iq.data(), s.iq.size(), nullptr));
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const double signal = 3.0 * static_cast<double>(s.iq.size()) / 48000.0;
    std::printf("HOST timing (not ESP32-P4): %.0fx real time, %.1f ns/sample; sizeof(Frontend)=%zu bytes\n",
                signal / seconds, seconds * 1e9 / (signal * 48000.0), sizeof(ysf::Frontend));
}

} // namespace

int main() {
    static_assert(sizeof(ysf::Frontend) < 8192, "fixed memory budget");
    clean_and_timing_phase();
    frequency_offset();
    level_and_deviation();
    polarity();
    symbol_clock();
    transmit_shaping();
    receiver_impairments();
    noise_sweep();
    chunk_invariance();
    reacquisition();
    late_entry();
    frame_position();
    no_events_from_noise();
    invalid_input();
    host_timing();
    std::puts("YSF_FRONTEND_OK synthetic_iq_to_crc_valid_fich host_only_not_on_air");
    return 0;
}

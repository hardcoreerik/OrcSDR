// Host tests: synthetic D-STAR GMSK IQ -> radio header and on-air voice bits.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "dstar_modulator.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace orcsdr::digital_voice_rx;
using namespace dstar_test;

#define REQUIRE(x)                                                           \
    do {                                                                     \
        if (!(x)) {                                                          \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            std::exit(1);                                                    \
        }                                                                    \
    } while (0)

namespace {

struct Log {
    std::vector<dstar::Event> events;
    static void sink(const dstar::Event& e, void* user) noexcept { static_cast<Log*>(user)->events.push_back(e); }
    std::size_t count(dstar::EventKind kind) const {
        std::size_t n = 0;
        for (const auto& e : events) n += e.kind == kind ? 1U : 0U;
        return n;
    }
};

struct Result {
    Log log;
    dstar::Stats stats;
    std::size_t exact_frames = 0, voice_events = 0, voice_bit_errors = 0, misplaced = 0, max_weak = 0;
};

// Voice events are matched to sent frames by their time.
Result receive(const Call& call, const Params& p, const std::vector<dstar::IQSample>& iq, std::size_t chunk = 480) {
    dstar::Receiver rx;
    Result r;
    for (std::size_t pos = 0; pos < iq.size(); pos += chunk)
        REQUIRE(rx.feed(iq.data() + pos, std::min(chunk, iq.size() - pos), &Log::sink, &r.log));
    r.stats = rx.stats();
    const double spacing = 10.0 * (1.0 + p.ppm * 1e-6);
    const double origin = static_cast<double>(p.lead) + p.shift + static_cast<double>(call.first_frame_bit) * spacing;
    std::vector<bool> seen(call.frames.size(), false);
    for (const auto& e : r.log.events) {
        if (e.kind != dstar::EventKind::voice) continue;
        ++r.voice_events;
        const auto n = std::llround((static_cast<double>(e.sample_index) - origin) / (96.0 * spacing)) - 1;
        if (n < 0 || static_cast<std::size_t>(n) >= call.frames.size() || seen[static_cast<std::size_t>(n)] ||
            e.sequence != static_cast<std::size_t>(n) % dstar::kFramesPerSync) {
            ++r.misplaced;
            continue;
        }
        seen[static_cast<std::size_t>(n)] = true;
        std::size_t errors = 0;
        for (std::size_t i = 0; i < dstar::kVoiceBitCount; ++i) errors += e.voice[i] != call.frames[static_cast<std::size_t>(n)][i];
        for (std::size_t i = 0; i < dstar::kDataBitCount; ++i)
            errors += e.data[i] != call.frames[static_cast<std::size_t>(n)][dstar::kVoiceBitCount + i];
        r.voice_bit_errors += errors;
        r.exact_frames += errors == 0 ? 1U : 0U;
        r.max_weak = std::max<std::size_t>(r.max_weak, e.weak_bits);
    }
    return r;
}

void print(const char* label, const Result& r) {
    std::printf("%-14s headers=%u voice=%zu exact=%zu bit_err=%zu misplaced=%zu ends=%u losses=%u late=%u weak_max=%zu cfo=%+.0f dev=%.0f\n",
                label, r.stats.headers, r.voice_events, r.exact_frames, r.voice_bit_errors, r.misplaced, r.stats.ends, r.stats.losses,
                r.stats.late_entries, r.max_weak, static_cast<double>(r.stats.carrier_offset_hz),
                static_cast<double>(r.stats.deviation_hz));
}

void require_clean(const char* label, const Call& call, const Params& p, const Result& r) {
    (void)p;
    print(label, r);
    REQUIRE(r.stats.headers == 1 && r.log.count(dstar::EventKind::header) == 1);
    REQUIRE(r.voice_events == call.frames.size() && r.exact_frames == call.frames.size() && r.misplaced == 0);
    REQUIRE(r.stats.ends == 1 && r.log.count(dstar::EventKind::end) == 1 && r.stats.losses == 0);
    REQUIRE(r.log.events.front().kind == dstar::EventKind::header);
    REQUIRE(r.log.events.back().kind == dstar::EventKind::end);
    const auto& h = r.log.events.front().header;
    REQUIRE(std::strcmp(h.my.data(), "ORCTEST ") == 0 && std::strcmp(h.ur.data(), "CQCQCQ  ") == 0);
    REQUIRE(std::strcmp(h.rpt1.data(), "DIRECT  ") == 0 && std::strcmp(h.suffix.data(), "ORC ") == 0);
    for (const auto& e : r.log.events) REQUIRE(!e.late_entry);
}

void clean_signals() {
    const Call call = make_call(70);
    for (int tenth = 0; tenth < 10; ++tenth) {
        Params p;
        p.shift = tenth * 0.1;
        const auto r = receive(call, p, modulate(call.bits, p));
        require_clean("fraction", call, p, r);
        REQUIRE(std::abs(r.stats.carrier_offset_hz) < 100.0F && !r.stats.inverted);
        REQUIRE(r.max_weak <= 4);
    }
}

void offset_level_polarity_clock() {
    const Call call = make_call(100);
    for (double cfo : {-2500.0, -1200.0, -400.0, 400.0, 1200.0, 2500.0}) {
        Params p;
        p.cfo_hz = cfo;
        const auto r = receive(call, p, modulate(call.bits, p));
        require_clean("offset", call, p, r);
        REQUIRE(std::abs(r.stats.carrier_offset_hz - static_cast<float>(cfo)) < 150.0F);
    }
    for (double amplitude : {1.0e-25, 1.0e-4, 0.01, 1000.0}) {
        Params p;
        p.amplitude = amplitude;
        require_clean("amplitude", call, p, receive(call, p, modulate(call.bits, p)));
    }
    for (double scale : {0.75, 1.3}) {
        Params p;
        p.deviation_scale = scale;
        require_clean("deviation", call, p, receive(call, p, modulate(call.bits, p)));
    }
    for (double cfo : {0.0, 900.0}) {
        Params p;
        p.invert = true;
        p.cfo_hz = cfo;
        const auto r = receive(call, p, modulate(call.bits, p));
        require_clean("inverted", call, p, r);
        REQUIRE(r.stats.inverted);
    }
    const Call long_call = make_call(500); // 10 s
    for (double ppm : {-150.0, 150.0}) {
        Params p;
        p.ppm = ppm;
        require_clean("clock", long_call, p, receive(long_call, p, modulate(long_call.bits, p)));
    }
}

void noise_and_chunks() {
    const Call call = make_call(250);
    for (double snr : {20.0, 15.0, 12.0, 10.0, 8.0}) {
        Params p;
        p.snr_db = snr;
        p.cfo_hz = 700.0;
        const auto r = receive(call, p, modulate(call.bits, p));
        char label[16];
        std::snprintf(label, sizeof(label), "snr %.0f", snr);
        print(label, r);
        REQUIRE(r.misplaced == 0);
        if (snr >= 12.0) {
            REQUIRE(r.stats.headers == 1 && r.voice_events == call.frames.size() && r.stats.ends == 1);
            REQUIRE(r.voice_bit_errors <= (snr >= 15.0 ? 2U : 60U));
        }
    }
    Params p;
    p.snr_db = 14.0;
    const auto iq = modulate(call.bits, p);
    const auto whole = receive(call, p, iq, iq.size());
    for (std::size_t chunk : {1U, 7U, 480U, 4096U}) {
        const auto r = receive(call, p, iq, chunk);
        REQUIRE(r.log.events.size() == whole.log.events.size());
        for (std::size_t i = 0; i < r.log.events.size(); ++i)
            REQUIRE(r.log.events[i].sample_index == whole.log.events[i].sample_index && r.log.events[i].voice == whole.log.events[i].voice);
    }
}

void nothing_from_noise() {
    dstar::Receiver rx;
    Log log;
    for (std::uint32_t seed = 1; seed <= 6; ++seed) {
        const auto iq = noise_only(48000 * 10, 0.7, seed);
        REQUIRE(rx.feed(iq.data(), iq.size(), &Log::sink, &log));
    }
    std::printf("noise 60 s     events=%zu header_failures=%u\n", log.events.size(), rx.stats().header_failures);
    REQUIRE(log.events.empty());
}

void late_entry() {
    const Call call = make_call(110);
    Params p;
    const auto iq = modulate(call.bits, p);
    // Start listening in the middle of frame 3: header gone, first full data sync is in frame 21.
    const std::size_t skip = p.lead + (call.first_frame_bit + 3 * 96 + 40) * 10;
    Params q = p;
    const std::vector<dstar::IQSample> cut(iq.begin() + static_cast<std::ptrdiff_t>(skip), iq.end());
    dstar::Receiver rx;
    Log log;
    REQUIRE(rx.feed(cut.data(), cut.size(), &Log::sink, &log));
    std::size_t voice = 0, exact = 0;
    for (const auto& e : log.events) {
        if (e.kind != dstar::EventKind::voice) continue;
        REQUIRE(e.late_entry);
        const auto n = std::llround((static_cast<double>(e.sample_index + skip) - static_cast<double>(q.lead) -
                                     static_cast<double>(call.first_frame_bit) * 10.0) / 960.0) - 1;
        REQUIRE(n >= 0 && static_cast<std::size_t>(n) < call.frames.size());
        ++voice;
        exact += std::equal(e.voice.begin(), e.voice.end(), call.frames[static_cast<std::size_t>(n)].begin()) ? 1U : 0U;
    }
    std::printf("late entry     voice=%zu exact=%zu ends=%u\n", voice, exact, rx.stats().ends);
    // Confirmed by the second sync (frame 42); everything from there is delivered.
    REQUIRE(voice == call.frames.size() - 42 && exact == voice);
    REQUIRE(rx.stats().late_entries == 1 && rx.stats().ends == 1 && log.count(dstar::EventKind::header) == 0);
}

void carrier_lost_without_end() {
    const Call call = make_call(100);
    Params p;
    auto iq = modulate(call.bits, p);
    iq.resize(p.lead + (call.first_frame_bit + 50 * 96) * 10);
    const std::size_t dropped_at = iq.size();
    const auto after = noise_only(48000 * 3, 0.7, 9);
    iq.insert(iq.end(), after.begin(), after.end());
    const auto r = receive(call, p, iq);
    print("carrier lost", r);
    REQUIRE(r.stats.losses == 1 && r.log.count(dstar::EventKind::lost) == 1 && r.stats.ends == 0);
    std::size_t noise_frames = 0, noise_flagged = 0;
    for (const auto& e : r.log.events) {
        if (e.kind != dstar::EventKind::voice || e.sample_index <= dropped_at + 960) continue;
        ++noise_frames;
        noise_flagged += e.weak_bits > dstar::kWeakFrameLimit ? 1U : 0U;
    }
    std::printf("after the drop frames=%zu flagged=%zu\n", noise_frames, noise_flagged);
    REQUIRE(noise_frames <= 2 * dstar::kFramesPerSync + 1 && noise_flagged == noise_frames);
    REQUIRE(r.log.events.back().kind == dstar::EventKind::lost);
}

void two_calls_and_bad_input() {
    const Call first = make_call(30, "ORCTEST", 5), second = make_call(25, "SECOND", 6);
    Params p;
    p.tail = 9600;
    auto iq = modulate(first.bits, p);
    p.cfo_hz = -1500.0;
    const auto more = modulate(second.bits, p);
    iq.insert(iq.end(), more.begin(), more.end());
    dstar::Receiver rx;
    Log log;
    REQUIRE(rx.feed(iq.data(), iq.size(), &Log::sink, &log));
    REQUIRE(rx.stats().headers == 2 && rx.stats().ends == 2 && rx.stats().voice_frames == 55);
    dstar::IQSample bad[2] = {{1.0F, 0.0F}, {std::nanf(""), 0.0F}};
    REQUIRE(!rx.feed(bad, 2, &Log::sink, &log));
    REQUIRE(rx.feed(nullptr, 0, &Log::sink, &log));
    rx.reset();
    REQUIRE(rx.stats().samples == 0 && rx.stats().headers == 0);
    std::printf("object size    %zu bytes\n", sizeof(dstar::Receiver));
}

} // namespace

int main() {
    clean_signals();
    offset_level_polarity_clock();
    noise_and_chunks();
    nothing_from_noise();
    late_entry();
    carrier_lost_without_end();
    two_calls_and_bad_input();
    std::puts("D-STAR receiver tests passed");
    return 0;
}

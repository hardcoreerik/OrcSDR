// The existing 4-level front ends, unchanged, on the YSF test signals.
// SPDX-License-Identifier: AGPL-3.0-or-later
// Built only with -DORC_YSF_COMPARE=ON. A measurement, not a pass/fail gate.
#include "frontend.hpp"             // DMR D1
#include "orcsdr_nxdn/frontend.hpp" // NXDN
#include "ysf_modulator.hpp"
#include <chrono>
#include <set>

using namespace ysf_test;
namespace {
// NXDN emits every symbol and has no polarity detection: try both.
struct Both {
    ysf::Scanner normal, inverted;
    std::set<std::uint32_t> seen;
    static void sink(std::uint8_t dibit, void* user) noexcept {
        auto& b = *static_cast<Both*>(user);
        for (int which = 0; which < 2; ++which) {
            const auto d = static_cast<std::uint8_t>(which ? dibit ^ 2 : dibit);
            auto& scanner = which ? b.inverted : b.normal;
            for (int shift = 1; shift >= 0; --shift) {
                ysf::Fich fich{};
                std::uint64_t at = 0;
                if (scanner.push(static_cast<std::uint8_t>((d >> shift) & 1), fich, at)) b.seen.insert(fich.raw);
            }
        }
    }
};
void row(const char* label, const Params& p) {
    const auto s = make(p);
    const auto mine = receive(s);

    static orcsdr::nxdn::CompactFrontend nxdn{orcsdr::nxdn::Mode::nxdn96};
    nxdn.reset();
    std::vector<orcsdr::nxdn::IQSample> iq;
    for (const auto& x : s.iq) iq.push_back({x.re, x.im});
    Both both;
    REQUIRE(nxdn.feed(iq.data(), iq.size(), &Both::sink, &both));
    std::size_t good = 0;
    for (auto raw : s.info) good += both.seen.count(raw);

    orcsdr::dmr::d1::Frontend dmr;
    std::vector<orcsdr::dmr::d1::ComplexSample> diq;
    for (const auto& x : s.iq) diq.push_back({x.re, x.im});
    std::array<orcsdr::dmr::d1::Symbol, 256> out{};
    std::size_t symbols = 0;
    for (std::size_t pos = 0; pos < diq.size();) {
        const auto r = dmr.process(diq.data() + pos, std::min<std::size_t>(480, diq.size() - pos), out.data(), out.size());
        pos += r.consumed;
        symbols += r.produced;
    }
    // Raw values repeat after 8 frames or 128; the rows use 40 distinct ones.
    std::printf("| %-22s | %2zu/%zu | %2zu/%zu | %2zu/%zu | %zu |\n", label, mine.framed_decoded, s.info.size(),
                mine.frames_decoded, s.info.size(), good, s.info.size(), symbols);
}
} // namespace

int main() {
    Params base;
    base.frames = 40;
    std::puts("| case | front end, frame position | front end, Scanner | NXDN96, Scanner | DMR D1 symbols |");
    row("clean", base);
    for (double cfo : {1000.0, 2000.0, 3000.0, 3500.0}) {
        auto p = base; p.cfo_hz = cfo; char label[32]; std::snprintf(label, sizeof label, "offset %+.0f Hz", cfo);
        row(label, p);
    }
    { auto p = base; p.invert = true; row("inverted", p); }
    for (double scale : {0.75, 1.3}) {
        auto p = base; p.deviation_scale = scale; char label[32]; std::snprintf(label, sizeof label, "deviation x%.2f", scale);
        row(label, p);
    }
    for (double ppm : {-100.0, 100.0}) {
        auto p = base; p.ppm = ppm; char label[32]; std::snprintf(label, sizeof label, "clock %+.0f ppm", ppm);
        row(label, p);
    }
    for (double snr : {17.0, 14.0, 12.0, 10.0, 8.0}) {
        auto p = base; p.snr_db = snr; char label[32]; std::snprintf(label, sizeof label, "SNR %.0f dB", snr);
        row(label, p);
    }
    // What the Scanner's exact 40-bit sync costs, on the same front end bits.
    for (double snr : {8.0, 7.0, 6.0, 5.0}) {
        auto q = base;
        q.frames = 200;
        q.snr_db = snr;
        const auto r = receive(make(q));
        std::printf("SNR %.0f dB FICH by exact sync %zu/200, by frame position %zu/200 (coasting %zu), wrong %zu\n", snr,
                    r.frames_decoded, r.framed_decoded, r.framed_coasting, r.false_events);
    }
    // How often decode_fich() accepts random bits: the exposure of trying every frame.
    std::mt19937 gen(1234);
    std::array<std::uint8_t, ysf::kFichBits> noise{};
    constexpr unsigned tries = 1000000;
    unsigned accepted = 0;
    for (unsigned n = 0; n < tries; ++n) {
        for (auto& bit : noise) bit = static_cast<std::uint8_t>(gen() & 1U);
        ysf::Fich fich{};
        if (ysf::decode_fich(noise.data(), fich)) ++accepted;
    }
    std::printf("random bits accepted as FICH: %u of %u\n", accepted, tries);
    auto p = base;
    p.frames = 300;
    p.snr_db = 20.0;
    const auto s = make(p);
    std::vector<orcsdr::nxdn::IQSample> iq;
    for (const auto& x : s.iq) iq.push_back({x.re, x.im});
    ysf::Frontend mine;
    static orcsdr::nxdn::CompactFrontend other{orcsdr::nxdn::Mode::nxdn96};
    auto time = [&](auto&& work) {
        const auto start = std::chrono::steady_clock::now();
        work();
        return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() /
               static_cast<double>(s.iq.size());
    };
    const double a = time([&] { REQUIRE(mine.feed(s.iq.data(), s.iq.size(), nullptr)); });
    const double b = time([&] { REQUIRE(other.feed(iq.data(), iq.size(), nullptr)); });
    std::printf("HOST timing, ns/sample: this front end %.0f (%zu bytes), NXDN96 compact %.0f (%zu bytes)\n", a,
                sizeof mine, b, sizeof other);
    return 0;
}

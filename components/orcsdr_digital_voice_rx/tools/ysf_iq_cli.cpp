// Receive-only replay of 48 kS/s IQ through the YSF front end and FICH parser.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orcsdr_digital_voice_rx/metadata.hpp"
#include "orcsdr_digital_voice_rx/ysf_frontend.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

using namespace orcsdr::digital_voice_rx;
namespace {
struct Replay {
    ysf::Scanner scanner;
    std::FILE* bits = nullptr;
    std::array<std::uint64_t, ysf::kFrameBits> sample_of_bit{}; // recent bits
    std::uint64_t count = 0;                                    // since the last acquisition
    unsigned events = 0;
    static void symbol(const ysf::FrontendSymbol& s, void* user) noexcept {
        auto& r = *static_cast<Replay*>(user);
        if (s.acquired) { r.scanner.reset(); r.count = 0; }
        for (int shift = 1; shift >= 0; --shift) {
            const auto bit = static_cast<std::uint8_t>((s.dibit >> shift) & 1U);
            if (r.bits) std::fputc(bit, r.bits);
            r.sample_of_bit[r.count++ % r.sample_of_bit.size()] = s.sample_index;
            ysf::Fich f{};
            std::uint64_t at = 0;
            if (!r.scanner.push(bit, f, at)) continue;
            ++r.events;
            std::printf("{\"schema\":\"orcsdr-dv-rx-v1\",\"protocol\":\"ysf\",\"proof\":\"crc16_fec_valid\","
                        "\"sample_offset\":%llu,\"frame_type\":%u,\"call_mode\":%u,\"data_type\":%u,\"frame_number\":%u,"
                        "\"fich_raw\":%u}\n",
                        static_cast<unsigned long long>(r.sample_of_bit[at % r.sample_of_bit.size()]), f.frame_type,
                        f.call_mode, f.data_type, f.frame_number, f.raw);
        }
    }
};
} // namespace

int main(int argc, char** argv) {
    if (!(argc == 2 || (argc == 4 && std::strcmp(argv[2], "--bits-out") == 0))) {
        std::fprintf(stderr, "usage: orcsdr_ysf_iq_cli iq.cf32 [--bits-out hard-bits-01.bin]\n"
                             "Input: 48 kS/s complex baseband, interleaved little-endian float32 I,Q.\n");
        return 2;
    }
    std::FILE* in = std::fopen(argv[1], "rb");
    if (!in) { std::fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }
    Replay replay;
    if (argc == 4 && !(replay.bits = std::fopen(argv[3], "wb"))) {
        std::fprintf(stderr, "cannot write %s\n", argv[3]);
        std::fclose(in);
        return 2;
    }
    ysf::Frontend frontend;
    std::array<ysf::IQSample, 480> block{};
    static_assert(sizeof(ysf::IQSample) == 2 * sizeof(float), "interleaved CF32");
    int status = 0;
    for (;;) {
        const std::size_t bytes = std::fread(block.data(), 1, sizeof block, in);
        if (bytes % sizeof(ysf::IQSample) != 0) { std::fprintf(stderr, "truncated IQ sample\n"); status = 3; break; }
        if (!frontend.feed(block.data(), bytes / sizeof(ysf::IQSample), &Replay::symbol, &replay)) {
            std::fprintf(stderr, "non-finite IQ\n");
            status = 3;
            break;
        }
        if (bytes < sizeof block) break;
    }
    if (std::ferror(in)) status = 3;
    std::fclose(in);
    if (replay.bits && std::fclose(replay.bits) != 0) status = 3;
    const auto& s = frontend.stats();
    std::fprintf(stderr,
                 "samples=%llu symbols=%llu acquisitions=%llu losses=%llu inverted=%d carrier_offset_hz=%.0f "
                 "outer_deviation_hz=%.0f validated_metadata_events=%u\n",
                 static_cast<unsigned long long>(s.samples), static_cast<unsigned long long>(s.symbols),
                 static_cast<unsigned long long>(s.acquisitions), static_cast<unsigned long long>(s.losses),
                 s.inverted ? 1 : 0, static_cast<double>(s.carrier_offset_hz),
                 static_cast<double>(s.outer_deviation_hz), replay.events);
    return status;
}

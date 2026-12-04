// Receive-only replay of 48 kS/s IQ through the YSF front end and FICH parser.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orcsdr_digital_voice_rx/metadata.hpp"
#include "orcsdr_digital_voice_rx/ysf_frontend.hpp"
#include "orcsdr_digital_voice_rx/ysf_payload.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

using namespace orcsdr::digital_voice_rx;
namespace {
void print_text(const char* key, const char* text) {
    std::printf(",\"%s\":\"", key);
    for (; *text; ++text) {
        if (*text == '"' || *text == '\\') std::putchar('\\');
        std::putchar(*text);
    }
    std::putchar('"');
}
struct Replay {
    ysf::FrameDecoder frames;
    ysf::PayloadDecoder payload;
    ysf::Callsigns calls;
    std::FILE* bits = nullptr;
    std::FILE* voice = nullptr; // per 20 ms voice frame: 49 x 0/1, frame sample, index 0..4, disagreements, own FICH 1/0
    unsigned voice_frames = 0, carried_frames = 0;
    unsigned events = 0;
    static void symbol(const ysf::FrontendSymbol& s, void* user) noexcept {
        auto& r = *static_cast<Replay*>(user);
        if (r.bits)
            for (int shift = 1; shift >= 0; --shift) std::fputc((s.dibit >> shift) & 1, r.bits);
        ysf::FramePayload frame{};
        if (r.payload.push(s, frame)) {
            if (ysf::update_callsigns(frame, r.calls)) {
                std::printf("{\"schema\":\"orcsdr-dv-rx-v1\",\"protocol\":\"ysf\",\"proof\":\"crc16_valid_callsigns\","
                            "\"sample_offset\":%llu", static_cast<unsigned long long>(frame.sample_index));
                print_text("destination", r.calls.destination.data());
                print_text("source", r.calls.source.data());
                print_text("downlink", r.calls.downlink.data());
                print_text("uplink", r.calls.uplink.data());
                std::puts("}");
            }
            for (unsigned n = 0; n < frame.voice_count; ++n) {
                ++r.voice_frames;
                if (!frame.fich_valid) ++r.carried_frames;     // played on the last valid FICH, not this frame's own
                if (!r.voice) continue;
                for (auto bit : frame.voice[n].bits) std::fputc('0' + bit, r.voice);
                std::fprintf(r.voice, " %llu %u %u %u\n", static_cast<unsigned long long>(frame.sample_index), n,
                             static_cast<unsigned>(frame.voice[n].disagreements), frame.fich_valid ? 1U : 0U);
            }
        }
        ysf::FramedFich found{};
        if (r.frames.push(s, found)) {
            const ysf::Fich& f = found.fich;
            ++r.events;
            std::printf("{\"schema\":\"orcsdr-dv-rx-v1\",\"protocol\":\"ysf\",\"proof\":\"crc16_fec_valid\","
                        "\"sample_offset\":%llu,\"frame_type\":%u,\"call_mode\":%u,\"data_type\":%u,\"frame_number\":%u,"
                        "\"sync_matched\":%s,\"fich_raw\":%u}\n",
                        static_cast<unsigned long long>(found.sample_index), f.frame_type, f.call_mode, f.data_type,
                        f.frame_number, found.sync_matched ? "true" : "false", f.raw);
        }
    }
};
} // namespace

int main(int argc, char** argv) {
    const char* bits_path = nullptr;
    const char* voice_path = nullptr;
    bool usage = argc < 2 || argc % 2 != 0;
    for (int i = 2; !usage && i + 1 < argc; i += 2) {
        if (std::strcmp(argv[i], "--bits-out") == 0) bits_path = argv[i + 1];
        else if (std::strcmp(argv[i], "--voice-out") == 0) voice_path = argv[i + 1];
        else usage = true;
    }
    if (usage) {
        std::fprintf(stderr, "usage: orcsdr_ysf_iq_cli iq.cf32 [--bits-out hard-bits-01.bin] [--voice-out params49.txt]\n"
                             "Input: 48 kS/s complex baseband, interleaved little-endian float32 I,Q.\n");
        return 2;
    }
    std::FILE* in = std::fopen(argv[1], "rb");
    if (!in) { std::fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }
    static Replay replay;
    if (bits_path && !(replay.bits = std::fopen(bits_path, "wb"))) {
        std::fprintf(stderr, "cannot write %s\n", bits_path);
        std::fclose(in);
        return 2;
    }
    if (voice_path && !(replay.voice = std::fopen(voice_path, "w"))) {
        std::fprintf(stderr, "cannot write %s\n", voice_path);
        std::fclose(in);
        if (replay.bits) std::fclose(replay.bits);
        return 2;
    }
    ysf::Frontend frontend;
    std::array<ysf::IQSample, 480> block{};
    static_assert(sizeof(ysf::IQSample) == 2 * sizeof(float), "interleaved CF32");
    int status = 0;
    for (;;) {
        const std::size_t bytes = std::fread(block.data(), 1, sizeof block, in);
        if (!frontend.feed(block.data(), bytes / sizeof(ysf::IQSample), &Replay::symbol, &replay)) {
            std::fprintf(stderr, "non-finite IQ\n");
            status = 3;
            break;
        }
        if (bytes % sizeof(ysf::IQSample) != 0) { std::fprintf(stderr, "truncated IQ sample\n"); status = 3; break; }
        if (bytes < sizeof block) break;
    }
    if (std::ferror(in)) status = 3;
    std::fclose(in);
    for (std::FILE* out : {replay.bits, replay.voice}) {
        if (!out) continue;
        const bool failed = std::ferror(out) != 0;
        if (std::fclose(out) != 0 || failed) status = 3;
    }
    const auto& s = frontend.stats();
    std::fprintf(stderr,
                 "samples=%llu symbols=%llu acquisitions=%llu losses=%llu inverted=%d carrier_offset_hz=%.0f "
                 "outer_deviation_hz=%.0f validated_metadata_events=%u voice_frames=%u carried_voice_frames=%u\n",
                 static_cast<unsigned long long>(s.samples), static_cast<unsigned long long>(s.symbols),
                 static_cast<unsigned long long>(s.acquisitions), static_cast<unsigned long long>(s.losses),
                 s.inverted ? 1 : 0, static_cast<double>(s.carrier_offset_hz),
                 static_cast<double>(s.outer_deviation_hz), replay.events, replay.voice_frames, replay.carried_frames);
    return status;
}

// Offline D-STAR replay: complex float32 IQ at 48 kS/s -> header, voice frames.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
//   orcsdr_dstar_iq_cli input.cf32 [--frames-out file]
//
// --frames-out writes one line per voice frame: 96 characters of 0/1.
#include "orcsdr_digital_voice_rx/dstar_receiver.hpp"
#include <array>
#include <cstdio>
#include <cstring>

using namespace orcsdr::digital_voice_rx;

namespace {
void sink(const dstar::Event& e, void* user) noexcept {
    const auto at = static_cast<double>(e.sample_index) / 48000.0;
    if (e.kind == dstar::EventKind::header)
        std::printf("%.3f header my=\"%s\"/\"%s\" ur=\"%s\" rpt1=\"%s\" rpt2=\"%s\"\n", at, e.header.my.data(), e.header.suffix.data(),
                    e.header.ur.data(), e.header.rpt1.data(), e.header.rpt2.data());
    else if (e.kind != dstar::EventKind::voice)
        std::printf("%.3f %s\n", at, e.kind == dstar::EventKind::end ? "end" : "lost");
    auto* out = static_cast<std::FILE*>(user);
    if (e.kind != dstar::EventKind::voice || !out) return;
    for (auto b : e.voice) std::fputc('0' + b, out);
    for (auto b : e.data) std::fputc('0' + b, out);
    std::fputc('\n', out);
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && !(argc == 4 && std::strcmp(argv[2], "--frames-out") == 0)) {
        std::fputs("usage: orcsdr_dstar_iq_cli input.cf32 [--frames-out file]\n", stderr);
        return 2;
    }
    std::FILE* in = std::fopen(argv[1], "rb");
    std::FILE* out = argc == 4 ? std::fopen(argv[3], "w") : nullptr;
    if (!in || (argc == 4 && !out)) {
        std::fputs("cannot open file\n", stderr);
        return 2;
    }
    static dstar::Receiver receiver;
    std::array<dstar::IQSample, 4800> block{};
    bool ok = true;
    for (std::size_t n; ok && (n = std::fread(block.data(), sizeof(block[0]), block.size(), in)) > 0;)
        ok = receiver.feed(block.data(), n, sink, out);
    const auto& s = receiver.stats();
    std::fprintf(stderr, "samples=%llu headers=%u header_failures=%u late=%u voice=%u ends=%u losses=%u sync=%u/%u offset=%.0f Hz\n",
                 static_cast<unsigned long long>(s.samples), s.headers, s.header_failures, s.late_entries, s.voice_frames, s.ends,
                 s.losses, s.syncs_matched, s.syncs_matched + s.syncs_missed, static_cast<double>(s.carrier_offset_hz));
    std::fclose(in);
    if (out) std::fclose(out);
    return ok ? 0 : 1;
}

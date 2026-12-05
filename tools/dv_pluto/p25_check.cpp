// Host proof, no RF: runs the unchanged OrcSDR P25 receiver and IMBE adapter on a generated 48 kS/s baseband (raw complex64) and writes
// the decoded speech as 8 kHz s16. usage: p25_check <baseband.cf32> <speech.s16>
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <vector>
#include "p25_decoder_core.hpp"
#include "p25_voice.hpp"

namespace p25 = orcsdr::p25core;
static std::vector<p25::VoiceFrame> g_frames;
static bool sink(const p25::VoiceFrame& f, void*) { g_frames.push_back(f); return true; }

int main(int argc, char** argv) {
  if (argc != 3) { std::fprintf(stderr, "usage: %s baseband.cf32 speech.s16\n", argv[0]); return 2; }
  std::error_code ec;
  if (std::filesystem::equivalent(argv[1], argv[2], ec)) { std::fprintf(stderr, "the speech file is the baseband: refused\n"); return 2; }
  FILE* in = std::fopen(argv[1], "rb");
  if (!in) { std::fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }
  FILE* out = std::fopen(argv[2], "wb");
  if (!out) { std::fprintf(stderr, "cannot write %s\n", argv[2]); std::fclose(in); return 2; }
  p25::reset(0);
  p25::set_modulation(p25::Modulation::c4fm);   // the baseband is C4FM: auto detection would swallow the first speech
  orcsdr::p25voice::Decoder voice;
  float iq[960];
  size_t n, samples = 0;
  unsigned errors = 0, frames = 0;
  bool write_failed = false;
  while ((n = std::fread(iq, 2 * sizeof(float), 480, in)) > 0) {
    const uint32_t ms = static_cast<uint32_t>(samples / 48);
    p25::process_cu8(nullptr, 0, ms, sink, nullptr);
    for (size_t i = 0; i < n; ++i) p25::process_channel_iq(iq[2 * i] * 127.5f, iq[2 * i + 1] * 127.5f, ms);
    samples += n;
    for (const auto& f : g_frames) {
      int16_t pcm[160];
      orcsdr::p25voice::Result r;
      if (voice.process_8k(f, pcm, &r)) { if (std::fwrite(pcm, 2, 160, out) != 160) write_failed = true; ++frames; errors += r.errors; }
    }
    g_frames.clear();
  }
  const auto s = p25::snapshot();
  std::printf("nac=%03X sync=%u nid_good=%u nid_failed=%u ldus=%u voice_frames=%u imbe_errors=%u\n",
              s.nac, s.sync_words, s.nid_good, s.nid_failed, s.voice_ldus, frames, errors);
  const bool read_failed = std::ferror(in) != 0;
  std::fclose(in);
  if (std::fclose(out) != 0) write_failed = true;
  if (read_failed || write_failed) { std::fprintf(stderr, "%s failed\n", read_failed ? "reading the baseband" : "writing the speech"); return 3; }
  return frames ? 0 : 1;
}

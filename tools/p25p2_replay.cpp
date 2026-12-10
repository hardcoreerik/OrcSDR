// Replays recorded 48 kS/s complex float32 channel files through the Phase II receiver and call gate, and reports counts
// with their denominators. Never prints radio unit IDs. With -o, writes the audio the gate released, one WAV per input
// and logical channel; recordings of other people's calls stay out of the repository.
//
// usage: p25p2_replay <wacn hex> <system hex> <nac hex[,nac...]> [-o out_dir] file.f32 ...
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "p25p2_call.hpp"
extern "C" {
#include "orcsdr_vocoder.h"
}

using namespace orcsdr::p25p2;

namespace {

void write_wav(const std::string& path, const std::vector<int16_t>& audio) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) { std::fprintf(stderr, "cannot write %s\n", path.c_str()); return; }
  const uint32_t data = static_cast<uint32_t>(audio.size() * 2), riff = data + 36, rate = 8000, byte_rate = 16000, fmt = 16;
  const uint16_t pcm = 1, mono = 1, align = 2, width = 16;
  std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
  std::fwrite(&fmt, 4, 1, f); std::fwrite(&pcm, 2, 1, f); std::fwrite(&mono, 2, 1, f); std::fwrite(&rate, 4, 1, f);
  std::fwrite(&byte_rate, 4, 1, f); std::fwrite(&align, 2, 1, f); std::fwrite(&width, 2, 1, f);
  std::fwrite("data", 1, 4, f); std::fwrite(&data, 4, 1, f); std::fwrite(audio.data(), 2, audio.size(), f);
  std::fclose(f);
}

struct Totals {
  long slots = 0, expected = 0, duid_clean = 0, duid_fixed = 0, duid_bad = 0;
  long acch = 0, acch_ok = 0, voice_frames = 0, released = 0, vocoder_bad = 0, vocoder_fixed = 0;
};

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) { std::fprintf(stderr, "usage: %s wacn system nac[,nac] [-o dir] file.f32 ...\n", argv[0]); return 2; }
  const uint32_t wacn = static_cast<uint32_t>(std::strtoul(argv[1], nullptr, 16));
  const uint16_t system = static_cast<uint16_t>(std::strtoul(argv[2], nullptr, 16));
  std::vector<uint16_t> nacs;
  for (char* p = argv[3]; *p;) {
    nacs.push_back(static_cast<uint16_t>(std::strtoul(p, &p, 16)));
    if (*p == ',') ++p;
  }
  int first = 4;
  std::string out;
  if (std::strcmp(argv[first], "-o") == 0) { out = argv[first + 1]; first += 2; }

  static ReedSolomon rs;
  Totals total;
  std::vector<int16_t> everything;
  for (int a = first; a < argc; ++a) {
    FILE* f = std::fopen(argv[a], "rb");
    if (!f) { std::fprintf(stderr, "cannot read %s\n", argv[a]); return 1; }
    std::unique_ptr<Receiver> rx(new Receiver);
    rx->reset();
    std::vector<Slot> slots;
    float pair[2];
    while (std::fread(pair, 4, 2, f) == 2)
      if (rx->push(pair[0], pair[1])) slots.push_back(rx->framer.slot());
    std::fclose(f);
    const char* slash = std::strrchr(argv[a], '/');
    std::string name = slash ? slash + 1 : argv[a];
    if (name.size() > 4) name.resize(name.size() - 4);

    // The site is the identity under which scrambled messages check out.
    uint16_t nac = nacs[0];
    long best = -1;
    for (uint16_t candidate : nacs) {
      CallTracker probe[2];
      long hits = 0;
      for (int c = 0; c < 2; ++c) probe[c].start(wacn, system, candidate, static_cast<uint8_t>(c), 0);
      for (const Slot& s : slots)
        for (int c = 0; c < 2; ++c) hits += probe[c].push(s).has_message;
      if (hits > best) { best = hits; nac = candidate; }
    }

    Scrambler scrambler;
    scrambler.set(wacn, system, nac);
    CallTracker call[2];
    static orc_vocoder vocoder[2];
    std::vector<int16_t> audio[2];
    uint16_t group[2] = {0, 0};
    for (int c = 0; c < 2; ++c) {
      call[c].start(wacn, system, nac, static_cast<uint8_t>(c), 0);
      orc_vocoder_reset(&vocoder[c]);
    }
    Totals t;
    t.slots = static_cast<long>(slots.size());
    if (!slots.empty()) t.expected = static_cast<long>((slots.back().start_symbol - slots.front().start_symbol + 90) / 180) + 1;
    for (const Slot& s : slots) {
      if (!s.duid_valid) ++t.duid_bad;
      else if (s.duid_errors) ++t.duid_fixed;
      else ++t.duid_clean;
      const AcchType type = s.duid_valid ? acch_type(s.duid) : AcchType{};
      bool position_known = false;
      uint8_t position = 0;
      for (int c = 0; c < 2; ++c) {
        const CallResult r = call[c].push(s);
        position_known = r.positioned;
        position = r.position;
        if (call[c].talkgroup()) group[c] = call[c].talkgroup();
        if (r.voice_count || r.voice_withheld) t.voice_frames += s.duid == 0 ? 4 : 2;
        for (int k = 0; k < r.voice_count; ++k) {
          int16_t pcm[160];
          orc_vocoder_result result{};
          if (!orc_vocoder_dmr(&vocoder[c], r.voice[k], ORC_PRIVACY_CLEAR, pcm, &result)) ++t.vocoder_bad;
          t.vocoder_fixed += result.corrected;
          ++t.released;
          audio[c].insert(audio[c].end(), pcm, pcm + 160);
        }
      }
      if (type.kind != AcchKind::none && (!type.scrambled || position_known)) {
        ++t.acch;
        t.acch_ok += decode_acch(s, type.kind, type.scrambled, scrambler, position, rs).valid;
      }
    }
    std::printf("%s nac=%03X slots %ld/%ld | burst type clean %ld corrected %ld unreadable %ld | control %ld/%ld | "
                "voice released %ld of %ld frames, rejected %ld, bits corrected %ld",
                name.c_str(), nac, t.slots, t.expected, t.duid_clean, t.duid_fixed, t.duid_bad, t.acch_ok, t.acch,
                t.released, t.voice_frames, t.vocoder_bad, t.vocoder_fixed);
    for (int c = 0; c < 2; ++c) {
      if (audio[c].empty()) continue;
      std::printf(" | channel %d talkgroup %u %.1f s", c, group[c], static_cast<double>(audio[c].size()) / 8000.0);
      if (!out.empty()) {
        write_wav(out + "/" + name + "_ch" + std::to_string(c) + ".wav", audio[c]);
        everything.insert(everything.end(), audio[c].begin(), audio[c].end());
        everything.insert(everything.end(), 8000, 0);  // one second between calls
      }
    }
    std::printf("\n");
    total.slots += t.slots; total.expected += t.expected; total.duid_clean += t.duid_clean; total.duid_fixed += t.duid_fixed;
    total.duid_bad += t.duid_bad; total.acch += t.acch; total.acch_ok += t.acch_ok; total.voice_frames += t.voice_frames;
    total.released += t.released; total.vocoder_bad += t.vocoder_bad; total.vocoder_fixed += t.vocoder_fixed;
  }
  std::printf("TOTAL slots %ld/%ld | burst type clean %ld corrected %ld unreadable %ld | control %ld/%ld | "
              "voice released %ld of %ld frames, rejected %ld, bits corrected %ld\n",
              total.slots, total.expected, total.duid_clean, total.duid_fixed, total.duid_bad, total.acch_ok, total.acch,
              total.released, total.voice_frames, total.vocoder_bad, total.vocoder_fixed);
  if (!out.empty() && !everything.empty()) write_wav(out + "/all_calls.wav", everything);
}

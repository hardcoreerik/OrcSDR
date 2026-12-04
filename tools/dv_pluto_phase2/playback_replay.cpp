// Compare the receiver's verified AMBE49 words to the independent manifest,
// and optionally write LOCAL raw signed 16-bit / 8 kHz PCM for listening.
#include "p25_decoder_core.hpp"
#include "p25_phase2_audio.hpp"
#include "p25_phase2_cycle.hpp"

#include <array>
#include <cstdio>
#include <cstring>

namespace p2 = orcsdr::p25phase2;
namespace core = orcsdr::p25core;

struct Replay {
  p2::CycleReceiver receiver;
  p2::audio::Decoder vocoder;
  uint32_t epoch = 0;
  uint64_t binding = 0;
  uint8_t slot = 0;
  std::FILE* pcm = nullptr;
  bool write_error = false;
  size_t cycles = 0, words = 0, synthesized = 0;

  void bind() {
    const p2::payload::ScramblerIdentity id{0xbee12, 0x345, 0x678};
    if (!receiver.bind({++binding, id, slot == 0 ? 0x123451u : 0x123452u,
                        static_cast<uint16_t>(slot == 0 ? 0x2411 : 0x2422), slot}))
      write_error = true;
  }

  static void observe(const ::p25::phase2::Burst* burst, void* context) {
    auto& r = *static_cast<Replay*>(context);
    if (!burst) {
      r.receiver.loss();
      r.vocoder.update_gate(++r.epoch, false);
      r.bind();
      return;
    }
    p2::ClearVoiceCycle cycle{};
    const auto result = r.receiver.observe(*burst, cycle);
    if (result == p2::CycleReceiver::Result::revoked)
      r.vocoder.update_gate(++r.epoch, false);
    if (result != p2::CycleReceiver::Result::clear_cycle) return;
    ++r.cycles;
    for (const auto& frame : cycle.frames) {
      ++r.words;
      for (const auto byte : frame.ambe) std::printf("%02x", static_cast<unsigned>(byte));
      std::puts("");
      p2::audio::Pcm8k pcm{};
      if (r.vocoder.process(frame, r.epoch, r.epoch, true, pcm)) {
        ++r.synthesized;
        if (r.pcm && std::fwrite(pcm.data(), sizeof(pcm.front()), pcm.size(), r.pcm) != pcm.size())
          r.write_error = true;
      }
    }
  }
};

int main(int argc, char** argv) {
  if (argc < 4 || argc > 5 ||
      (std::strcmp(argv[1], "dibits") != 0 && std::strcmp(argv[1], "cs16") != 0) ||
      (std::strcmp(argv[3], "0") != 0 && std::strcmp(argv[3], "1") != 0)) return 2;
  auto* input = std::fopen(argv[2], "rb");
  if (!input) return 2;
  Replay r;
  r.slot = static_cast<uint8_t>(argv[3][0] - '0');
  if (argc == 5) {
    r.pcm = std::fopen(argv[4], "wb");
    if (!r.pcm) { std::fclose(input); return 2; }
  }
  r.bind();
  core::set_phase2_observer(Replay::observe, &r);
  core::set_phase2_acquisition(true, 0);
  uint32_t clock = 0;
  if (std::strcmp(argv[1], "dibits") == 0) {
    for (int c; (c = std::fgetc(input)) != EOF;)
      core::process_phase2_dibit(static_cast<uint8_t>(c), clock++ / 6u);
  } else {
    const auto sample = [](const uint8_t* bytes) {
      const int raw = bytes[0] + 256 * bytes[1];
      return static_cast<float>(raw >= 32768 ? raw - 65536 : raw) / 32768.0f;
    };
    std::array<uint8_t, 4> pair{};
    size_t got = 0;
    while ((got = std::fread(pair.data(), 1, pair.size(), input)) == pair.size())
      core::process_channel_iq(sample(pair.data()), sample(pair.data() + 2), clock++ / 48u);
    if (got != 0) r.write_error = true;
  }
  core::set_phase2_observer(nullptr, nullptr);
  core::set_phase2_acquisition(false, 0);
  if (std::ferror(input)) r.write_error = true;
  std::fclose(input);
  if (r.pcm && std::fclose(r.pcm)) r.write_error = true;
  std::fprintf(stderr, "slot=%u verified_cycles=%zu verified_words=%zu synthesized=%zu\n",
               r.slot, r.cycles, r.words, r.synthesized);
  return r.write_error ? 3 : 0;
}

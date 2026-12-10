// Phase II from slot to speaker: dv_p25p2 behind the real voice service. A confirmed-clear call must produce sound at the
// speaker hook; once permission is withdrawn nothing queued or synthesized may still come out. All data is generated.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "dv_p25p2.hpp"
#include "dv_voice_service.hpp"

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

#include "../p25p2_synth.hpp"

extern "C" {
extern const int golayGenerator[12];
}

using namespace p25p2_synth;
namespace p2 = orcsdr::dv_p25p2;
namespace svc = orcsdr::dv_voice_service;

namespace {

uint32_t g_now = 1000;
size_t g_loud = 0;  // non-silent samples that reached the speaker

void speaker(const int16_t* pcm, size_t n) {
  for (size_t i = 0; i < n; ++i) g_loud += pcm[i] > 200 || pcm[i] < -200;
}
uint32_t clock_ms() { return g_now; }

void run(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 5) { g_now += 5; svc::pump(); }
}

// A valid voiced AMBE+2 frame, laid into the four frame places of a 4V (two of a 2V) and scrambled.
void put_speech(Slot& slot, size_t frames, size_t position, const Scrambler& scrambler, uint32_t seed) {
  const size_t start[4] = {2, 76, 172, 246};
  for (size_t f = 0; f < frames; ++f) {
    uint8_t d[49] = {};
    const uint32_t pitch = 40 + (seed + f) % 20;  // a voiced pitch code, then loud gain and mid spectra
    for (int i = 0; i < 4; ++i) d[i] = (pitch >> (6 - i)) & 1u;
    for (int i = 0; i < 3; ++i) d[37 + i] = (pitch >> (2 - i)) & 1u;
    for (int i = 4; i < 37; ++i) d[i] = ((seed * 31 + f * 7 + i) % 5) < 2;
    for (int i = 8; i < 12; ++i) d[i] = 1;
    auto code23 = [](const uint8_t* data) {
      uint32_t word = 0, parity = 0;
      for (int i = 0; i < 12; ++i) {
        word = (word << 1) | data[i];
        if (data[i]) parity ^= static_cast<uint32_t>(golayGenerator[i]);
      }
      return (word << 11) | parity;
    };
    uint8_t string[72];
    size_t at = 0;
    const uint32_t c0 = code23(d);
    uint32_t ones = 0;
    for (uint32_t v = c0; v; v >>= 1) ones ^= v & 1u;
    const uint32_t c0_24 = (c0 << 1) | ones;
    for (int column = 23; column >= 0; --column) string[at++] = (c0_24 >> column) & 1u;
    uint32_t pr = 0;
    for (int i = 0; i < 12; ++i) pr = (pr << 1) | d[i];
    pr *= 16;
    const uint32_t c1 = code23(d + 12);
    for (int column = 22; column >= 0; --column) {
      pr = (173 * pr + 13849) % 65536;
      string[at++] = static_cast<uint8_t>(((c1 >> column) & 1u) ^ (pr >> 15));
    }
    for (int i = 24; i < 49; ++i) string[at++] = d[i];
    for (size_t i = 0; i < 72; ++i) {
      const size_t j = start[f] + i;
      put_bit(slot, j, static_cast<uint8_t>(string[18 * (i % 4) + i / 4] ^ scrambler.mask(position, j)));
    }
  }
}

struct Air {
  Scrambler scrambler;
  uint8_t clear_sync[63], secret_sync[63], mac[23];
  uint32_t index = 0;
  int position = 0;

  void step() {
    position += 2;
    index += 2;
    if (position >= 10) { position = 0; index += 2; }
    run(position == 0 ? 120 : 60);  // two slots on air (four across the pair at the end of a superframe)
  }
  void message() {
    p2::push_slot(acch_slot(AcchKind::facch, mac, position, index, scrambler));
    step();
  }
  void voice(bool four, int part, const uint8_t* sync) {
    Slot s = voice_slot(four, part, sync, position, index, scrambler);
    put_speech(s, four ? 4 : 2, static_cast<size_t>(position), scrambler, index);
    p2::push_slot(s);
    step();
  }
  void group(const uint8_t* sync) {
    for (int i = 0; i < 5; ++i) voice(i < 4, i, sync);
  }
  void call_start(uint8_t algorithm) {
    p2::arm({kWacn, kSystem, kNac, 4242, 0, 7});
    ptt(mac, algorithm, 4242);
    message();
    message();
  }
};

}  // namespace

int main() {
  svc::Hooks h;
  h.audio_out = speaker;
  h.now_ms = clock_ms;
  svc::install(h);
  CHECK(svc::start());
  svc::set_enabled(true);
  CHECK(p2::init());
  CHECK(p2::kLiveAudio);  // the shipped default

  static Air air;
  CHECK(air.scrambler.set(kWacn, kSystem, kNac));
  encode_sync(kAlgClear, 0, air.clear_sync);
  encode_sync(0x84, 1, air.secret_sync);

  // A confirmed-clear call is heard.
  air.call_start(kAlgClear);
  air.group(air.clear_sync);
  air.group(air.clear_sync);
  run(600);
  CHECK(p2::stats().released == 36 && p2::stats().dropped == 0);
  CHECK(g_loud > 4000);

  // An encrypted call is not.
  air.call_start(0x84);
  g_loud = 0;
  air.group(air.secret_sync);
  air.group(air.secret_sync);
  run(600);
  CHECK(g_loud == 0 && p2::activity().encrypted);

  // END_PTT: clear speech already released still plays out.
  air.call_start(kAlgClear);
  air.voice(true, 0, air.clear_sync);
  g_loud = 0;
  const auto gaps = svc::snapshot().engine.stats.underruns;
  const uint32_t ends = p2::talkspurts_ended();
  air.mac[0] = 2u << 5;
  p2::push_slot(acch_slot(AcchKind::facch, air.mac, air.position, air.index, air.scrambler));
  run(1000);
  CHECK(g_loud > 0 && p2::talkspurts_ended() == ends + 1);
  CHECK(svc::snapshot().engine.stats.underruns == gaps);  // silence after the call is not a gap

  // Disarm (the follower leaving the channel) does the same.
  air.call_start(kAlgClear);
  air.voice(true, 0, air.clear_sync);
  g_loud = 0;
  p2::disarm();
  run(600);
  CHECK(g_loud == 0);

  // Frames released under a permission that a retune has since withdrawn are never handed out.
  svc::stop();
  CHECK(svc::start());
  air.call_start(kAlgClear);
  Slot s = voice_slot(true, 0, air.clear_sync, air.position, air.index, air.scrambler);
  p2::push_slot(s);
  p2::reset();
  p2::VoiceMsg m;
  CHECK(!p2::pop_voice(&m));
  svc::stop();
  p2::release();
  std::printf("dv_p25p2_tests: all passed\n");
}

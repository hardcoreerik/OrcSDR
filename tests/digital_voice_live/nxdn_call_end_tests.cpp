// SPDX-License-Identifier: AGPL-3.0-or-later
// NXDN call end through the production channelizer, decoder, gate, voice queue and service. Synthetic IQ only.
// A matching release lets already qualified speech finish; everything else still discards it at once.
#include "dv_radio.hpp"
#include "dv_voice_audio.hpp"
#include "dv_voice_service.hpp"
#include <cmath>
#include <cstdio>
#include <vector>

std::vector<float> dv_test_nxdn_call_iq48(bool nxdn96, int ending, int then);

using namespace orcsdr;
namespace svc = dv_voice_service;
namespace {
int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
uint32_t g_now = 1000, g_svc_now = 5000;
size_t g_sink = 0;
// A speaker that, like the real one, still holds the last 50 ms it was given: only the discard hook can take that back.
constexpr size_t kSpeakerHeld = 2400, kSpeakerPerStep = 240;
size_t g_queued = 0, g_played = 0, g_discarded = 0, g_sink_seen = 0;
void speaker_step() {
  g_queued += g_sink - g_sink_seen;
  const bool fed = g_sink != g_sink_seen;
  g_sink_seen = g_sink;
  size_t out = fed ? (g_queued > kSpeakerHeld ? g_queued - kSpeakerHeld : 0) : (g_queued < kSpeakerPerStep ? g_queued : kSpeakerPerStep);
  g_queued -= out;
  g_played += out;
}

std::vector<uint8_t> to_cu8_240k(const std::vector<float>& x48) {   // channel at +60 kHz
  const size_t n = x48.size() / 2;
  std::vector<uint8_t> out; out.reserve(n * 10);
  for (size_t k = 0; k < n; ++k) {
    const size_t k1 = k + 1 < n ? k + 1 : k;
    for (int m = 0; m < 5; ++m) {
      const double a = 1.0 - m / 5.0, b = m / 5.0;
      const double re = x48[2 * k] * a + x48[2 * k1] * b, im = x48[2 * k + 1] * a + x48[2 * k1 + 1] * b;
      double ur, ui;
      switch ((k * 5 + m) & 3) { case 0: ur = re; ui = im; break; case 1: ur = -im; ui = re; break;
                                 case 2: ur = -re; ui = -im; break; default: ur = im; ui = -re; break; }
      out.push_back(static_cast<uint8_t>(std::lround(127.5 + 102.0 * ur)));
      out.push_back(static_cast<uint8_t>(std::lround(127.5 + 102.0 * ui)));
    }
  }
  return out;
}
struct Result { uint32_t qualified, fenced, calls, underruns; size_t sink; };
// retune_after_feed: change channel while the tail of a normally ended call is still buffered.
Result run(bool wide, int ending, int then, bool retune_after_feed = false) {
  CHECK(dv_radio::start() && svc::start());
  svc::set_listen(dv_voice::Listen::automatic);
  svc::set_buffer_ms(250);
  dv_radio::set_protocol_mask(wide ? dv_radio::kMaskNxdn96 : dv_radio::kMaskNxdn48);
  CHECK(dv_radio::tune_channel(915000000));
  g_now += 700;
  g_sink = 0;
  g_queued = g_played = g_discarded = g_sink_seen = 0;
  const auto q0 = dv_radio::nxdn_counts().qualified;
  const auto f0 = svc::nxdn_fenced_samples();
  const auto iq = to_cu8_240k(dv_test_nxdn_call_iq48(wide, ending, then));
  for (size_t off = 0; off < iq.size(); off += 2400) {       // 5 ms of IQ per service step: real time
    dv_radio::offer_iq(iq.data() + off, iq.size() - off < 2400 ? iq.size() - off : 2400, 240000);
    g_now += 5; g_svc_now += 5; svc::pump(); speaker_step();
  }
  const size_t before_retune = g_sink;
  if (retune_after_feed) {
    CHECK(g_queued > 0);                                     // speech of the old channel is waiting in the speaker
    CHECK(dv_radio::tune_channel(915012500));
    g_now += 5; g_svc_now += 5; svc::pump(); speaker_step();
    CHECK(g_queued == 0 && g_discarded > 0);
  }
  for (int i = 0; i < 600; ++i) { g_now += 5; g_svc_now += 5; svc::pump(); speaker_step(); }
  if (retune_after_feed) CHECK(g_sink == before_retune);
  CHECK(g_queued == 0 && g_played + g_discarded == g_sink);
  const auto s = svc::snapshot().engine.stats;
  const Result r{dv_radio::nxdn_counts().qualified - q0, svc::nxdn_fenced_samples() - f0,
                 static_cast<uint32_t>(s.calls), static_cast<uint32_t>(s.underruns), g_sink};
  std::printf("NXDN%d ending=%d then=%d retune=%d qualified=%u sink=%zu fenced=%u calls=%u underruns=%u\n", wide ? 96 : 48, ending,
              then, int(retune_after_feed), r.qualified, r.sink, r.fenced, r.calls, r.underruns);
  svc::stop();
  dv_radio::stop();
  return r;
}
}  // namespace

int main() {
  svc::Hooks h;
  h.audio_out = [](const int16_t*, size_t n) { g_sink += n; };
  h.audio_allowed = [] { return true; };
  h.discard_speaker_audio = [] { g_discarded += g_queued; g_queued = 0; };
  h.audio_path_ready = [] { return true; };
  h.set_exclusive = [](bool) {};
  h.now_ms = [] { return g_svc_now; };
  svc::install(h);
  dv_radio::Hooks rh;
  rh.device_ready = [] { return true; };
  rh.tune = [](uint32_t, uint32_t) { return true; };
  rh.release = [] {};
  rh.now_ms = [] { return g_now; };
  rh.micros = [] { return g_now * 1000u; };
  rh.lost_samples = [] { return uint64_t{0}; };
  dv_radio::install(rh);
  for (bool wide : {false, true}) {
    const auto clean = run(wide, 0, 0);                       // matching release: every qualified word reaches the speaker
    CHECK(clean.qualified >= 32 && clean.fenced == 0 && clean.sink == clean.qualified * 960u);
    CHECK(clean.underruns == 0 && g_discarded == 0 && g_played == clean.sink);
    const auto twice = run(wide, 0, 1);                       // the next call must not cut the previous tail
    CHECK(twice.qualified >= clean.qualified + 32 && twice.fenced == 0 && twice.sink == twice.qualified * 960u && twice.calls == 2);
    for (const auto& r : {run(wide, 1, 0), run(wide, 2, 0), run(wide, 3, 0), run(wide, 0, 2)}) {
      CHECK(r.qualified == clean.qualified && r.fenced > 0 && r.sink < r.qualified * 960u);   // mismatch, damage, protected: discard
    }
    const auto retuned = run(wide, 0, 0, true);               // retune still discards a draining tail
    CHECK(retuned.fenced > 0 && retuned.sink < retuned.qualified * 960u);
  }
  std::printf(g_fail ? "NXDN call end: %d FAILURES\n" : "PASS NXDN call end%.0d\n", g_fail);
  return g_fail ? 1 : 0;
}

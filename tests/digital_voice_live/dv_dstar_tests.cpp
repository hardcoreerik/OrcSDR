// D-STAR through the production Digital Voice receiver and voice service: synthetic 240 kS/s CU8 (channel 60 kHz above
// the centre) -> dv_radio -> dv_dstar -> events and voice -> dv_voice_service -> speaker samples. No RF; the transmit
// side follows the same reading of the standard as the receiver, so this proves wiring, not compatibility with a radio.
// The voice frames are random bits: they exercise timing and buffering, not speech.
#include "dstar_modulator.hpp"
#include "dv_dstar.hpp"
#include "dv_radio.hpp"
#include "dv_scanner.hpp"
#include "dv_voice_service.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

using namespace orcsdr;

#define REQUIRE(x)                                                           \
  do {                                                                       \
    if (!(x)) {                                                              \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);      \
      std::exit(1);                                                          \
    }                                                                        \
  } while (0)

namespace {
constexpr size_t kFrames = 70;
std::atomic<uint32_t> g_now{5000};                    // a hand-started decode worker reads it too
size_t g_speaker = 0;
uint32_t nowf() { return g_now; }
bool ready() { return true; }
bool tune(uint32_t, uint32_t) { return true; }
void release() {}
uint64_t lostf() { return 0; }
void sink(const int16_t*, size_t n) { g_speaker += n; }

// 48 kS/s channel samples to the receiver's 240 kS/s CU8 stream, channel at +60 kHz (exactly rate / 4).
std::vector<uint8_t> to_cu8(const std::vector<orcsdr::digital_voice_rx::dstar::IQSample>& iq) {
  std::vector<uint8_t> out;
  out.reserve(iq.size() * 10);
  size_t n = 0;
  for (size_t i = 0; i < iq.size(); ++i) {
    const auto a = iq[i], b = iq[i + 1 < iq.size() ? i + 1 : i];
    for (int k = 0; k < 5; ++k, ++n) {
      const float t = k / 5.0f, re = a.re + (b.re - a.re) * t, im = a.im + (b.im - a.im) * t;
      float x = re, y = im;
      switch (n & 3) {                       // times (+j)^n
        case 1: x = -im; y = re; break;
        case 2: x = -re; y = -im; break;
        case 3: x = im; y = -re; break;
        default: break;
      }
      for (float v : {x, y}) out.push_back(static_cast<uint8_t>(std::clamp(127.5f + 60.0f * v, 0.0f, 255.0f)));
    }
  }
  return out;
}

struct Fixture {
  dstar_test::Call call;
  std::vector<uint8_t> cu8;
};
Fixture make_fixture() {
  Fixture f;
  f.call = dstar_test::make_call(kFrames, "N0CALL");
  dstar_test::Params p;
  p.cfo_hz = 700.0;
  p.snr_db = 20.0;
  p.tail = 48000;                              // one second of carrier after the call
  f.cu8 = to_cu8(dstar_test::modulate(f.call.bits, p));
  return f;
}

dv_radio::Hooks radio_hooks() {
  dv_radio::Hooks h;
  h.device_ready = ready; h.tune = tune; h.release = release; h.now_ms = nowf; h.lost_samples = lostf;
  return h;
}

// Feeds the call in 20 ms blocks and calls step() after each.
template <class Step>
void run(const std::vector<uint8_t>& cu8, Step step) {
  constexpr size_t kBlock = 4800 * 2;
  for (size_t at = 0; at < cu8.size(); at += kBlock) {
    dv_radio::feed_replay(cu8.data() + at, std::min(kBlock, cu8.size() - at));
    g_now += 20;
    dv_radio::service();
    step();
  }
}

void test_events_and_voice_bits(const Fixture& f) {
  dv_radio::install(radio_hooks());
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskDstar);
  dv_radio::set_voice_queue_enabled(true);
  REQUIRE(dv_radio::begin_replay(915000000u));
  std::vector<dv_radio::Event> events;
  std::vector<dv_dstar::VoiceMsg> messages;
  run(f.cu8, [&] {
    dv_radio::Event e;
    while (dv_radio::pop_event(&e)) events.push_back(e);
    dv_dstar::VoiceMsg m;
    while (dv_dstar::pop_voice(&m)) messages.push_back(m);
    dv_radio::VoiceMsg drop;
    while (dv_radio::pop_voice(&drop)) {}
  });
  REQUIRE(events.size() >= 2 && events.size() < 8);     // the header, then a slow repeat: not one event per frame
  for (const auto& e : events) {
    REQUIRE(e.protocol == digital_voice_ui::Protocol::dstar && e.dstar_header_valid && !e.has_source && !e.has_destination);
    REQUIRE(e.evidence == digital_voice_ui::Evidence::identity_valid);
    REQUIRE(std::strcmp(e.dstar_my, "N0CALL") == 0 && std::strcmp(e.dstar_ur, "CQCQCQ") == 0);
    REQUIRE(std::strcmp(e.dstar_rpt1, "DIRECT") == 0 && std::strcmp(e.dstar_rpt2, "DIRECT") == 0);
  }
  size_t frame = 0, ends = 0;
  for (const auto& m : messages) {
    if (m.end) { ++ends; continue; }
    REQUIRE(frame < f.call.frames.size() && m.call == messages.front().call && !m.noisy);
    REQUIRE(std::memcmp(m.bits, f.call.frames[frame].data(), dv_dstar::kVoiceBits) == 0);
    ++frame;
  }
  REQUIRE(frame == kFrames && ends == 1);
  const auto s = dv_dstar::stats();
  REQUIRE(s.headers == 1 && s.ends == 1 && s.losses == 0 && s.voice_frames == kFrames && s.voice_dropped == 0);
  dv_radio::stop();
}

void test_other_modes_do_not_run_it(const Fixture& f) {
  dv_radio::install(radio_hooks());
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskAuto);
  dv_radio::set_voice_queue_enabled(true);
  REQUIRE(dv_radio::begin_replay(915000000u));
  unsigned events = 0;
  run(f.cu8, [&] {
    dv_radio::Event e;
    while (dv_radio::pop_event(&e)) events += e.protocol == digital_voice_ui::Protocol::dstar ? 1u : 0u;
  });
  REQUIRE(events == 0 && dv_dstar::stats().voice_frames == 0 && dv_dstar::stats().headers == 0);
  dv_radio::stop();
}

// Joined after the header: no event and nothing verified, but the receiver reports voice that holds a scan.
void test_late_entry(const Fixture& f) {
  dv_radio::install(radio_hooks());
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskDstar);
  dv_radio::set_voice_queue_enabled(true);
  REQUIRE(dv_radio::begin_replay(915000000u));
  const std::vector<uint8_t> late(f.cu8.begin() + 192000, f.cu8.end());     // from 0.4 s on
  unsigned events = 0, voice = 0;
  uint32_t voice_ms = 0;
  run(late, [&] {
    dv_radio::Event e;
    while (dv_radio::pop_event(&e)) ++events;
    dv_dstar::VoiceMsg m;
    while (dv_dstar::pop_voice(&m)) voice += !m.end;
    const auto s = dv_radio::status();
    REQUIRE(s.verified_ms == 0 && s.identity_ms == 0);
    if (s.voice_ms) { voice_ms = s.voice_ms; REQUIRE(s.candidate); }
  });
  REQUIRE(events == 0 && voice > 20 && voice_ms != 0 && dv_dstar::stats().late_entries == 1);
  dv_radio::stop();
}

// A reset drops what is queued without moving the consumer's position under it; later speech flows again.
void test_reset_drops_queued_voice(const Fixture& f) {
  dv_radio::install(radio_hooks());
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskDstar);
  dv_radio::set_voice_queue_enabled(true);
  REQUIRE(dv_radio::begin_replay(915000000u));
  run(f.cu8, [] {});                                         // nothing popped: the ring is full
  REQUIRE(dv_dstar::stats().voice_dropped > 0);
  dv_dstar::reset();
  dv_dstar::VoiceMsg m;
  REQUIRE(!dv_dstar::pop_voice(&m));
  REQUIRE(dv_radio::begin_replay(915000000u));
  unsigned voice = 0;
  run(f.cu8, [&] { while (dv_dstar::pop_voice(&m)) voice += !m.end; });
  REQUIRE(voice == kFrames);
  dv_radio::stop();
}

// A decode worker that the test starts by hand, so samples can be left queued across a retune.
void (*g_worker_fn)(void*) = nullptr;
void* g_worker_arg = nullptr;
std::thread g_worker;

void test_retune_leaves_old_results_behind(const Fixture& f, bool retune) {
  dv_radio::Hooks h = radio_hooks();
  h.spawn_worker = [](void (*fn)(void*), void* arg) { g_worker_fn = fn; g_worker_arg = arg; return true; };
  h.join_worker = [] { if (g_worker.joinable()) g_worker.join(); };
  h.sleep_ms = [](uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
  dv_radio::install(h);
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskDstar);
  dv_radio::set_voice_queue_enabled(true);
  REQUIRE(dv_radio::begin_replay(915000000u));
  const size_t queued = 288000;                              // 0.6 s: the header and some voice, all still undecoded
  for (size_t at = 0; at < queued; at += 9600) {
    dv_radio::feed_replay(f.cu8.data() + at, 9600);
    g_now += 20;
  }
  REQUIRE(dv_radio::status().ring_pending > 20000 && dv_radio::status().ring_drops == 0);
  if (retune) REQUIRE(dv_radio::tune_channel(916000000u));
  g_worker = std::thread(g_worker_fn, g_worker_arg);
  const auto drain = [] {
    for (int i = 0; i < 5000 && dv_radio::status().ring_pending; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    REQUIRE(dv_radio::status().ring_pending == 0);
  };
  drain();
  dv_radio::Event e;
  unsigned events = 0;
  while (dv_radio::pop_event(&e)) { ++events; REQUIRE(e.frequency_hz == 915000000u); }
  const auto s = dv_radio::status();
  if (!retune) {                                             // control: the same queued samples do report
    REQUIRE(events > 0 && s.verified_ms != 0 && s.candidate);
  } else {
    REQUIRE(events == 0 && s.verified_ms == 0 && s.identity_ms == 0 && s.voice_ms == 0 && !s.candidate);
    g_now += 700;                                            // past the settle time: the new channel reports as itself
    for (size_t at = 0; at < queued; at += 9600) {
      dv_radio::feed_replay(f.cu8.data() + at, 9600);
      g_now += 20;
      drain();
    }
    while (dv_radio::pop_event(&e)) { ++events; REQUIRE(e.frequency_hz == 916000000u && e.epoch == dv_radio::status().epoch); }
    REQUIRE(events > 0 && dv_radio::status().verified_ms != 0);
  }
  dv_radio::stop();
}

// A retune that lands while a block is being admitted: that block was received under the channel before it. The
// lost-samples hook runs inside admission, so it places the retune there deterministically.
bool g_retune_in_admission = false;
void test_retune_during_admission(const Fixture& f) {
  dv_radio::Hooks h = radio_hooks();
  h.lost_samples = []() -> uint64_t {
    if (g_retune_in_admission) {
      g_retune_in_admission = false;
      REQUIRE(dv_radio::tune_channel(917000000u));
    }
    return 0;
  };
  dv_radio::install(h);
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskDstar);
  REQUIRE(dv_radio::tune_channel(916000000u));
  g_now += 700;                                             // settled on 916
  g_retune_in_admission = true;
  dv_radio::offer_iq(f.cu8.data(), f.cu8.size(), 240000);   // the whole call in the one block that was admitted
  REQUIRE(!g_retune_in_admission);
  dv_radio::Event e;
  REQUIRE(!dv_radio::pop_event(&e));
  REQUIRE(dv_radio::status().verified_ms == 0 && !dv_radio::status().candidate);
  g_now += 700;                                             // the new channel's own block reports as itself
  dv_radio::offer_iq(f.cu8.data(), f.cu8.size(), 240000);
  unsigned events = 0;
  while (dv_radio::pop_event(&e)) { ++events; REQUIRE(e.frequency_hz == 917000000u && e.epoch == dv_radio::status().epoch); }
  REQUIRE(events > 0);
  dv_radio::stop();
}

void test_scanner_holds_for_unverified_voice() {
  dv::Scanner s;
  const uint32_t plan[] = {460000000u, 461000000u};
  REQUIRE(s.set_plan(plan, 2) && s.start(0));
  s.set_control_hold_max_ms(1000);
  dv::ScanInputs in;
  in.receiver_ready = true;
  REQUIRE(s.service(0, in).tune);
  s.retune_result(true, 0);
  s.service(700, in);
  in.voice_ms = 800;
  s.service(800, in);
  REQUIRE(s.status().state == dv::ScanState::holding);
  for (uint32_t t = 900; t <= 20000; t += 100) {             // voice goes on far past the control-only limit
    in.voice_ms = t;
    REQUIRE(!s.service(t, in).tune);
  }
  bool left = false;
  for (uint32_t t = 20100; t <= 90000 && !left; t += 100) left = s.service(t, in).tune;
  REQUIRE(left);                                             // and the scan moves on once it stops
}

void test_speaker(const Fixture& f) {
  namespace svc = dv_voice_service;
  svc::Hooks h;
  h.audio_out = sink;
  h.audio_allowed = [] { return true; };
  h.audio_path_ready = [] { return true; };
  h.now_ms = nowf;
  svc::install(h);
  dv_radio::install(radio_hooks());
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskDstar);
  REQUIRE(svc::start());
  REQUIRE(dv_radio::begin_replay(915000000u));
  run(f.cu8, [&] {
    for (int i = 0; i < 4; ++i) svc::pump();
    dv_radio::Event e;
    while (dv_radio::pop_event(&e)) {}
  });
  for (int i = 0; i < 200; ++i) { g_now += 5; svc::pump(); }
  // 70 voice frames of 20 ms at 48 kHz are 67,200 samples; the resampler may hold a few back.
  std::printf("speaker samples %zu\n", g_speaker);
  REQUIRE(g_speaker >= 65000 && g_speaker <= 69000);
  svc::stop();
  dv_radio::stop();
}
}  // namespace

int main() {
  const Fixture f = make_fixture();
  test_events_and_voice_bits(f);
  test_other_modes_do_not_run_it(f);
  test_late_entry(f);
  test_reset_drops_queued_voice(f);
  test_scanner_holds_for_unverified_voice();
  test_retune_leaves_old_results_behind(f, false);
  test_retune_leaves_old_results_behind(f, true);
  test_retune_during_admission(f);
  test_speaker(f);
  std::puts("D-STAR receiver wiring tests passed");
  return 0;
}

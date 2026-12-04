// System Fusion through the production Digital Voice receiver and voice service: synthetic 240 kS/s CU8 (channel 60 kHz
// above the centre) -> dv_radio -> dv_ysf -> events and voice -> dv_voice_service -> speaker samples. No RF; the transmit
// side follows the same specification text as the receiver, so this proves wiring, not compatibility with a radio.
#include "dv_radio.hpp"
#include "dv_voice_service.hpp"
#include "dv_ysf.hpp"
#include "ysf_payload_frames.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

using namespace orcsdr;
using ysf_test::Bits;

namespace {
uint32_t g_now = 5000;
size_t g_speaker = 0;
double g_speaker_square = 0;
uint32_t nowf() { return g_now; }
bool ready() { return true; }
bool tune(uint32_t, uint32_t) { return true; }
void release() {}
uint64_t lostf() { return 0; }
void sink(const int16_t* pcm, size_t n) {
  g_speaker += n;
  for (size_t i = 0; i < n; ++i) g_speaker_square += double(pcm[i]) * pcm[i];
}

// 48 kS/s channel samples to the receiver's 240 kS/s CU8 stream, channel at +60 kHz (exactly rate / 4).
std::vector<uint8_t> to_cu8(const std::vector<orcsdr::digital_voice_rx::ysf::IQSample>& iq) {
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

struct Call {
  std::vector<Bits> voice;
  std::vector<uint8_t> cu8;
};
Call make_call() {
  std::mt19937 gen(21);
  std::vector<Bits> frames;
  Call call;
  frames.push_back(ysf_test::long_frame(0, "**********N0CALL    ", "RPTDOWN   RPTUP     "));
  const char* fields[7] = {"**********", "N0CALL    ", "RPTDOWN   ", "RPTUP     ", "          ", "          ", "          "};
  for (unsigned n = 0; n < 14; ++n) {
    std::vector<Bits> voice;
    for (int i = 0; i < 5; ++i) voice.push_back(ysf_test::random_bits(gen, 49));
    call.voice.insert(call.voice.end(), voice.begin(), voice.end());
    frames.push_back(ysf_test::vd2_frame(n % 7, std::string(fields[n % 7], 10), voice));
  }
  frames.push_back(ysf_test::long_frame(2, "**********N0CALL    ", "RPTDOWN   RPTUP     "));
  ysf_test::Params p;
  p.frame_bits = &frames;
  p.cfo_hz = 700.0;
  p.snr_db = 20.0;
  p.lead = 4800;
  p.tail = 48000;                              // one second of carrier after the call
  call.cu8 = to_cu8(ysf_test::make(p).iq);
  return call;
}

dv_radio::Hooks radio_hooks() {
  dv_radio::Hooks h;
  h.device_ready = ready; h.tune = tune; h.release = release; h.now_ms = nowf; h.lost_samples = lostf;
  return h;
}

// Feeds the call in 20 ms blocks and calls step() after each.
template <class Step>
void run(const Call& call, Step step) {
  constexpr size_t kBlock = 4800 * 2;
  for (size_t at = 0; at < call.cu8.size(); at += kBlock) {
    dv_radio::feed_replay(call.cu8.data() + at, std::min(kBlock, call.cu8.size() - at));
    g_now += 20;
    dv_radio::service();
    step();
  }
}

void test_events_and_voice_bits(const Call& call) {
  dv_radio::install(radio_hooks());
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskYsf);
  dv_radio::set_voice_queue_enabled(true);
  REQUIRE(dv_radio::begin_replay(915000000u));
  std::vector<dv_radio::Event> events;
  std::vector<dv_ysf::VoiceMsg> messages;
  run(call, [&] {
    dv_radio::Event e;
    while (dv_radio::pop_event(&e)) events.push_back(e);
    dv_ysf::VoiceMsg m;
    while (dv_ysf::pop_voice(&m)) messages.push_back(m);
    dv_radio::VoiceMsg drop;
    while (dv_radio::pop_voice(&drop)) {}
  });
  REQUIRE(!events.empty() && events.size() < 12);     // rate limited: not one event per 100 ms frame
  bool named = false;
  for (const auto& e : events) {
    REQUIRE(e.protocol == digital_voice_ui::Protocol::ysf && e.ysf_fich_valid && !e.has_source && !e.has_destination);
    if (std::strcmp(e.ysf_source, "N0CALL") == 0 && std::strcmp(e.ysf_destination, "**********") == 0) {
      named = true;
      REQUIRE(e.evidence == digital_voice_ui::Evidence::identity_valid);
    }
  }
  REQUIRE(named);
  size_t frame = 0, ends = 0;
  for (const auto& m : messages) {
    if (m.end) { ++ends; REQUIRE(m.count == 0); continue; }
    REQUIRE(m.count == 5 && m.call == messages.front().call);
    for (unsigned i = 0; i < m.count; ++i, ++frame) {
      REQUIRE(frame < call.voice.size());
      REQUIRE(std::memcmp(m.bits[i], call.voice[frame].data(), 49) == 0);
    }
  }
  REQUIRE(frame == 70 && ends == 1);
  REQUIRE(dv_ysf::stats().voice_frames == 70 && dv_ysf::stats().voice_dropped == 0);
  dv_radio::stop();
}

// A second transmission whose header is missed, right after the first one's terminator, must not wear its callsigns.
void test_no_callsign_carried_over() {
  std::mt19937 gen(33);
  std::vector<Bits> frames;
  const auto voice = [&] {
    std::vector<Bits> v;
    for (int i = 0; i < 5; ++i) v.push_back(ysf_test::random_bits(gen, 49));
    return v;
  };
  frames.push_back(ysf_test::long_frame(0, "**********N0CALL    ", "RPTDOWN   RPTUP     "));
  for (unsigned n = 0; n < 4; ++n) frames.push_back(ysf_test::vd2_frame(n, n == 1 ? "N0CALL    " : "**********", voice()));
  frames.push_back(ysf_test::long_frame(2, "**********N0CALL    ", "RPTDOWN   RPTUP     "));
  for (unsigned n = 0; n < 8; ++n) frames.push_back(ysf_test::vd2_frame(4 + n % 3, "          ", voice()));   // no callsign fields
  ysf_test::Params p;
  p.frame_bits = &frames;
  p.snr_db = 20.0;
  p.lead = 4800;
  p.tail = 48000;
  Call call;
  call.cu8 = to_cu8(ysf_test::make(p).iq);
  dv_radio::install(radio_hooks());
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskYsf);
  REQUIRE(dv_radio::begin_replay(915000000u));
  bool ended = false;
  unsigned after = 0;
  run(call, [&] {
    dv_radio::Event e;
    while (dv_radio::pop_event(&e)) {
      const bool terminator = ((e.ysf_fich_raw >> 30) & 3u) == 2u;
      if (ended && !terminator) { ++after; REQUIRE(e.ysf_source[0] == 0 && e.evidence != digital_voice_ui::Evidence::identity_valid); }
      ended = ended || terminator;
    }
  });
  REQUIRE(ended && after > 0);
  dv_radio::stop();
}

void test_other_modes_do_not_run_it(const Call& call) {
  dv_radio::install(radio_hooks());
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskDmr);
  dv_radio::set_voice_queue_enabled(true);
  REQUIRE(dv_radio::begin_replay(915000000u));
  unsigned events = 0;
  run(call, [&] {
    dv_radio::Event e;
    while (dv_radio::pop_event(&e)) ++events;
  });
  REQUIRE(events == 0 && dv_ysf::stats().frames == 0);
  dv_radio::stop();
}

void test_speaker(const Call& call) {
  namespace svc = dv_voice_service;
  svc::Hooks h;
  h.audio_out = sink;
  h.audio_allowed = [] { return true; };
  h.audio_path_ready = [] { return true; };
  h.now_ms = nowf;
  svc::install(h);
  dv_radio::install(radio_hooks());
  REQUIRE(dv_radio::start());
  dv_radio::set_protocol_mask(dv_radio::kMaskYsf);
  REQUIRE(svc::start());
  REQUIRE(dv_radio::begin_replay(915000000u));
  run(call, [&] {
    for (int i = 0; i < 4; ++i) svc::pump();
    dv_radio::Event e;
    while (dv_radio::pop_event(&e)) {}
  });
  for (int i = 0; i < 200; ++i) { g_now += 5; svc::pump(); }
  // 70 voice frames of 20 ms at 48 kHz are 67,200 samples; the resampler may hold a few back.
  std::printf("speaker samples %zu, rms %.0f\n", g_speaker, g_speaker ? std::sqrt(g_speaker_square / g_speaker) : 0.0);
  REQUIRE(g_speaker >= 65000 && g_speaker <= 69000);
  REQUIRE(std::sqrt(g_speaker_square / g_speaker) > 100.0);
  svc::stop();
  dv_radio::stop();
}
}  // namespace

int main() {
  const Call call = make_call();
  test_events_and_voice_bits(call);
  test_no_callsign_carried_over();
  test_other_modes_do_not_run_it(call);
  test_speaker(call);
  std::puts("System Fusion receiver tests passed");
  return 0;
}

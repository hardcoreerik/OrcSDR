// Host tests for the Digital Voice live chain: channelizer, scanner state machine and the dv_radio attachment, driven
// with SYNTHETIC IQ only (DMR and NXDN generators from the decoder suites, upsampled to the 240 kS/s CU8 stream the Tab5 gets).
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <random>
#include <thread>
#include <vector>

#include "dv_auto_rotation.hpp"
#include "dv_channelizer.hpp"
#include "dv_radio.hpp"
#include "dv_rf_quiet.hpp"
#include "dv_scanner.hpp"

std::vector<float> dv_test_dmr_iq48();
std::vector<float> dv_test_nxdn_iq48(bool nxdn96, unsigned ran);

#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
using namespace orcsdr;

namespace {
uint32_t g_now = 1000;
uint64_t g_lost = 0;
bool g_ready = true, g_accept = true;
uint32_t g_tuned_center = 0, g_tune_calls = 0;
bool hk_ready() { return g_ready; }
bool hk_tune(uint32_t center, uint32_t rate) { ++g_tune_calls; g_tuned_center = center; return g_accept && rate == 240000; }
void hk_release() {}
uint32_t hk_now() { return g_now; }
uint32_t hk_us() { return g_now * 1000u; }
uint64_t hk_lost() { return g_lost; }

// 48 kS/s CF32 (interleaved) -> 240 kS/s CU8 with the channel at +60 kHz (inverse of the channelizer's mixer).
std::vector<uint8_t> to_cu8_240k(const std::vector<float>& x48, double amplitude = 0.8) {
  const size_t n = x48.size() / 2;
  std::vector<uint8_t> out;
  out.reserve(n * 5 * 2);
  for (size_t k = 0; k < n; ++k) {
    const size_t k1 = k + 1 < n ? k + 1 : k;
    for (int m = 0; m < 5; ++m) {
      const double a = 1.0 - m / 5.0, b = m / 5.0;
      const double re = x48[2 * k] * a + x48[2 * k1] * b, im = x48[2 * k + 1] * a + x48[2 * k1 + 1] * b;
      const size_t idx = k * 5 + static_cast<size_t>(m);
      double ur, ui;
      switch (idx & 3) { case 0: ur = re; ui = im; break; case 1: ur = -im; ui = re; break;
                         case 2: ur = -re; ui = -im; break; default: ur = im; ui = -re; break; }
      auto q = [&](double v) { double c = 127.5 + 127.5 * amplitude * v; return static_cast<uint8_t>(c < 0 ? 0 : c > 255 ? 255 : std::lround(c)); };
      out.push_back(q(ur)); out.push_back(q(ui));
    }
  }
  return out;
}

std::thread g_worker;
bool g_threaded = false;
bool hk_spawn(void (*fn)(void*), void* arg) { g_worker = std::thread(fn, arg); return true; }
void hk_join() { if (g_worker.joinable()) g_worker.join(); }
void hk_sleep(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

void install_hooks() {
  dv_radio::Hooks h;
  if (g_threaded) { h.spawn_worker = hk_spawn; h.join_worker = hk_join; h.sleep_ms = hk_sleep; }
  h.device_ready = hk_ready; h.tune = hk_tune; h.release = hk_release; h.now_ms = hk_now; h.micros = hk_us; h.lost_samples = hk_lost;
  dv_radio::install(h);
}
// Feed a stream in DSP-sized blocks, advancing the fake clock 8 ms per block (a 16 KB block at 240 kS/s ~ 34 ms; slower is safe).
void feed(const std::vector<uint8_t>& cu8, size_t block = 8192) {
  for (size_t off = 0; off < cu8.size(); off += block) {
    const size_t n = cu8.size() - off < block ? cu8.size() - off : block;
    dv_radio::offer_iq(cu8.data() + off, n, 240000);
    g_now += 8;
  }
}
void wait_drained() {   // threaded mode: let the worker finish what the DSP side queued
  for (int i = 0; i < 4000 && dv_radio::status().ring_pending != 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
}
std::vector<dv_radio::Event> drain() {
  std::vector<dv_radio::Event> v; dv_radio::Event e;
  while (dv_radio::pop_event(&e)) v.push_back(e);
  return v;
}

void test_channelizer_tone() {
  dv::Channelizer ch;
  // A tone at +60 kHz + 3 kHz must land at +3 kHz at 48 kS/s with ~unity gain; a tone 40 kHz off must be rejected.
  auto run = [&](double hz) {
    ch.reset();
    std::vector<uint8_t> cu8(2 * 24000);
    for (size_t n = 0; n < 24000; ++n) {
      const double ph = 2 * M_PI * hz * n / 240000.0;
      cu8[2 * n] = static_cast<uint8_t>(std::lround(127.5 + 100 * std::cos(ph)));
      cu8[2 * n + 1] = static_cast<uint8_t>(std::lround(127.5 + 100 * std::sin(ph)));
    }
    std::vector<dv::Iq48> out(24000 / 5 + 2);
    const size_t n = ch.process_cu8(cu8.data(), 24000, out.data(), out.size());
    CHECK(n == 4800);
    double p = 0; for (size_t i = 200; i < n; ++i) p += out[i].re * out[i].re + out[i].im * out[i].im;
    return std::sqrt(p / (n - 200));
  };
  const double in_band = run(63000);
  const double adj_12p5k = run(72500); // 12.5 kHz adjacent channel
  const double reject = run(100000);   // 40 kHz above the channel
  CHECK(in_band > 0.6 && in_band < 0.9);   // 100/127.5 = 0.784
  CHECK(adj_12p5k < in_band * 0.07);       // > 23 dB adjacent-channel rejection at +12.5 kHz
  CHECK(reject < in_band * 0.02);          // > 34 dB
}

void test_scanner() {
  CHECK(dv::Scanner::self_check());
  dv::Scanner s;
  const uint32_t plan[] = {460000000u, 461000000u, 462000000u};
  CHECK(s.set_plan(plan, 3));
  const uint32_t bad[] = {460000000u, 5u};
  CHECK(!s.set_plan(bad, 2));                       // validation: plan unchanged
  CHECK(s.plan_count() == 3);
  uint32_t t = 100;
  CHECK(s.start(t));
  dv::ScanInputs in; in.receiver_ready = true;
  auto st = s.service(t, in);
  CHECK(st.tune && st.tune_hz == plan[0]);
  s.retune_result(false, t);                         // refused twice -> third refusal fails
  st = s.service(t, in); CHECK(st.tune); s.retune_result(false, t);
  st = s.service(t, in); CHECK(st.tune); s.retune_result(false, t);
  CHECK(s.status().state == dv::ScanState::failed && s.status().fail == dv::FailReason::retune_refused);
  s.stop();
  // Normal pass with a dwell timeout (nothing verified): moves on, no hold.
  CHECK(s.start(t));
  st = s.service(t, in); CHECK(st.tune); s.retune_result(true, t);
  t += 700; s.service(t, in); CHECK(s.status().state == dv::ScanState::sampling);
  t += 1500; st = s.service(t, in);
  CHECK(s.status().index == 1 && s.status().holds == 0);
  // Verified activity holds, extends on newer frames, then releases after hold_ms.
  st = s.service(t, in); CHECK(st.tune && st.tune_hz == plan[1]); s.retune_result(true, t);
  t += 700; s.service(t, in);
  in.verified_ms = t + 100;
  t += 200; s.service(t, in); CHECK(s.status().state == dv::ScanState::holding && s.status().holds == 1);
  t += 3000; in.verified_ms = t; s.service(t, in); CHECK(s.status().state == dv::ScanState::holding);   // extended
  t += 3000; s.service(t, in); CHECK(s.status().state == dv::ScanState::holding);                        // still inside hold
  t += 2000; s.service(t, in); CHECK(s.status().index == 2);                                              // call ended -> next
  // Manual hold never leaves; skip does; pause freezes; receiver removal fails.
  in.verified_ms = 0;
  st = s.service(t, in); CHECK(st.tune); s.retune_result(true, t);
  t += 700; s.service(t, in);
  s.toggle_manual_hold(); t += 20000; s.service(t, in); CHECK(s.status().index == 2 && s.status().manual_hold);
  s.toggle_manual_hold(); s.skip(t); CHECK(s.status().index == 0 && s.status().passes == 1);
  st = s.service(t, in); CHECK(st.tune); s.retune_result(true, t);
  s.pause(); t += 60000; st = s.service(t, in); CHECK(!st.tune && s.status().state == dv::ScanState::paused);
  s.resume(t); CHECK(s.status().state == dv::ScanState::sampling);
  // Paused between asking for a channel and the tune's result: RESUME asks again instead of listening on the old channel.
  s.skip(t); st = s.service(t, in); CHECK(st.tune);
  const uint32_t asked = st.tune_hz;
  s.pause(); s.retune_result(true, t); CHECK(s.status().state == dv::ScanState::paused);
  s.resume(t); CHECK(s.status().state == dv::ScanState::tuning);
  st = s.service(t, in); CHECK(st.tune && st.tune_hz == asked); s.retune_result(true, t);
  in.receiver_ready = false; s.service(t, in);
  CHECK(s.status().state == dv::ScanState::failed && s.status().fail == dv::FailReason::receiver_removed);
}

void test_monitor_revisits() {
  uint32_t hz[16] = {100, 101, 102, 103, 104, 105};
  uint8_t mk[16] = {1, 2, 3, 4, 5, 6};
  const uint32_t voice[2] = {101, 999};
  size_t n = dv::add_revisits(hz, mk, 6, 16, voice, 2);      // 999 is not in the list: ignored
  CHECK(n == 7);
  CHECK(hz[1] == 101 && hz[5] == 101 && mk[5] == 2);        // second visit half a round (3) after the first, mask follows
  CHECK(hz[0] == 100 && hz[2] == 102 && hz[6] == 105);      // everything else keeps its order
  uint32_t h2[3] = {1, 2, 3}; uint8_t m2[3] = {1, 1, 1};
  CHECK(dv::add_revisits(h2, m2, 3, 3, voice, 2) == 3);     // no room: unchanged
  const uint32_t v3[1] = {3};
  uint32_t h3[8] = {1, 2, 3}; uint8_t m3[8] = {1, 1, 1};
  n = dv::add_revisits(h3, m3, 3, 8, v3, 1);
  CHECK(n == 4 && h3[3] == 3);                              // last entry: the revisit goes at the end
}

void test_control_demotion() {
  // Channel 0 is a control channel (released by the control-only rule every visit), channel 1 is quiet. After 2 control releases channel 0 is
  // visited only every 3rd round, and a call (hold that ends on its own) restores it.
  const uint32_t plan[3] = {460000000, 461000000, 462000000};
  dv::Scanner s; CHECK(s.set_plan(plan, 3)); s.set_control_hold_max_ms(1000); s.set_demote(2, 3);
  uint32_t t = 1000; dv::ScanInputs in; in.receiver_ready = true; CHECK(s.start(t));
  int visits0 = 0, rounds = 0; size_t last_idx = 99;
  for (int step = 0; step < 4000 && rounds < 9; ++step, t += 100) {
    auto st = s.service(t, in); if (st.tune) s.retune_result(true, t);
    const auto stat = s.status();
    if (stat.index != last_idx) { last_idx = stat.index; in.verified_ms = 0; if (last_idx == 0) ++visits0; if (last_idx == 2) ++rounds; }
    if (stat.index == 0 && (stat.state == dv::ScanState::sampling || stat.state == dv::ScanState::holding)) in.verified_ms = t;   // control traffic, never an identity
  }
  CHECK(rounds >= 9);
  CHECK(visits0 >= 4 && visits0 <= 6);                      // 9 rounds: 2 normal visits, then every 3rd round
  CHECK(s.demoted(0) && !s.demoted(1) && s.demote_skips() >= 4);
  // A call on the demoted channel (verified activity that stops by itself) restores it: it is visited every round again.
  {
    bool call_given = false; int visits_after = 0, rounds_after = 0; last_idx = 99;
    for (int step = 0; step < 6000 && rounds_after < 6; ++step, t += 100) {
      auto st = s.service(t, in); if (st.tune) s.retune_result(true, t);
      const auto stat = s.status();
      if (stat.index != last_idx) {
        last_idx = stat.index; in.verified_ms = 0; in.identity_ms = 0;
        if (last_idx == 0) { if (call_given) ++visits_after; }
        if (last_idx == 2) { if (call_given) ++rounds_after; }
      }
      if (stat.index == 0 && !call_given && (stat.state == dv::ScanState::sampling || stat.state == dv::ScanState::holding)) { in.verified_ms = t; in.identity_ms = t + 150; call_given = true; }   // one burst with an identity, then silence
    }
    CHECK(call_given && !s.demoted(0));
    CHECK(visits_after >= 5);                               // visited again nearly every round (the first visit after the call had already begun)
  }
  dv::Scanner off; CHECK(off.set_plan(plan, 3)); CHECK(off.demote_after() == 0 && !off.demoted(0));
}

void test_scanner_hold_time() {
  // A longer hold keeps the channel through a pause in a conversation; the default releases after 4 s. Limits are enforced.
  const uint32_t plan[2] = {460000000, 461000000};
  for (uint32_t hold : {4000u, 9000u}) {
    dv::Scanner s; CHECK(s.set_plan(plan, 2)); if (hold != 4000u) s.set_hold_ms(hold);
    CHECK(s.hold_ms() == hold);
    uint32_t t = 1000; dv::ScanInputs in; in.receiver_ready = true;
    CHECK(s.start(t));
    auto st = s.service(t, in); CHECK(st.tune); s.retune_result(true, t);
    t += 700; s.service(t, in);
    const uint32_t verified = t + 100; in.verified_ms = verified;
    t += 200; s.service(t, in); CHECK(s.status().state == dv::ScanState::holding);
    t = verified + 3900; s.service(t, in); CHECK(s.status().state == dv::ScanState::holding);          // inside either hold
    t = verified + 5000; s.service(t, in);
    CHECK((hold == 4000u) == (s.status().index == 1));                                                  // 4 s: moved on; 9 s: still holding
    if (hold == 9000u) { CHECK(s.status().state == dv::ScanState::holding); t = verified + 9100; s.service(t, in); CHECK(s.status().index == 1); }
  }
  dv::Scanner s; s.set_hold_ms(1); CHECK(s.hold_ms() == 500); s.set_hold_ms(1000000); CHECK(s.hold_ms() == 60000);
  s.set_control_hold_max_ms(1); CHECK(s.control_hold_max_ms() == 1000); s.set_control_hold_max_ms(1000000); CHECK(s.control_hold_max_ms() == 60000);
  // Control-only traffic (verified events renewed every second, never an identity) holds a channel until control_hold_max_ms, then the scan moves on.
  for (uint32_t cmax : {20000u, 6000u}) {
    dv::Scanner c; CHECK(c.set_plan(plan, 2)); c.set_control_hold_max_ms(cmax);
    uint32_t t = 1000; dv::ScanInputs in; in.receiver_ready = true;
    CHECK(c.start(t));
    auto st = c.service(t, in); CHECK(st.tune); c.retune_result(true, t);
    t += 700; c.service(t, in);
    const uint32_t begin = t;
    in.verified_ms = t + 50; t += 100; c.service(t, in); CHECK(c.status().state == dv::ScanState::holding);
    uint32_t left_at = 0;
    for (; t < begin + 25000 && !left_at; t += 1000) { in.verified_ms = t; c.service(t, in); if (c.status().index == 1) left_at = t - begin; }
    CHECK(left_at >= cmax && left_at <= cmax + 1500);                                   // released by the control-only rule, not earlier, not much later
    CHECK(c.status().control_releases == 1);
  }
  // List plans: a silent channel is left after dwell_ms (1.5 s) normally, after quick_ms (0.6 s) when quick_lists is on; a pending candidate is never cut short.
  for (int mode = 0; mode < 3; ++mode) {
    dv::Scanner q; CHECK(q.set_plan(plan, 2)); q.set_quick_lists(mode != 0); CHECK(q.quick_lists() == (mode != 0));
    uint32_t t = 1000; dv::ScanInputs in; in.receiver_ready = true; in.candidate = (mode == 2);
    CHECK(q.start(t)); q.service(t, in); q.retune_result(true, t); t += 700; q.service(t, in);
    const uint32_t begin = t; uint32_t left = 0;
    for (; t < begin + 4000 && !left; t += 100) { q.service(t, in); if (q.status().index == 1) left = t - begin; }
    if (mode == 0) CHECK(left >= 1500 && left <= 1700);
    if (mode == 1) CHECK(left >= 600 && left <= 800);
    if (mode == 2) CHECK(left >= 3000);
  }
  // Voice or identity evidence on the held channel overrides the control-only release: the hold continues.
  { dv::Scanner c; CHECK(c.set_plan(plan, 2)); c.set_control_hold_max_ms(6000);
    uint32_t t = 1000; dv::ScanInputs in; in.receiver_ready = true; CHECK(c.start(t));
    c.service(t, in); c.retune_result(true, t); t += 700; c.service(t, in);
    const uint32_t begin = t;
    in.verified_ms = t + 50; t += 100; c.service(t, in);
    for (; t < begin + 15000; t += 1000) { in.verified_ms = t; in.identity_ms = t; c.service(t, in); }
    CHECK(c.status().index == 0 && c.status().state == dv::ScanState::holding && c.status().control_releases == 0); }
}

void test_dmr_end_to_end() {
  install_hooks(); g_ready = true; g_accept = true; g_lost = 0; g_now = 1000;
  CHECK(dv_radio::start());
  CHECK(dv_radio::tune_channel(462562500u));
  CHECK(g_tuned_center == 462562500u - 60000u);
  const auto cu8 = to_cu8_240k(dv_test_dmr_iq48());
  // Blocks during settle are skipped, never decoded.
  dv_radio::offer_iq(cu8.data(), 8192, 240000);
  CHECK(dv_radio::status().settle_skipped == 1 && dv_radio::status().blocks == 0);
  g_now += 700;
  feed(cu8);
  auto ev = drain();
  const auto s = dv_radio::status();
  std::printf("dmr: blocks=%u events=%zu acq=%u id=%u max_us=%u\n", s.blocks, ev.size(), s.dmr_acquisitions, s.dmr_identities, s.max_block_us);
  CHECK(!ev.empty());
  bool saw_identity = false;
  for (const auto& e : ev) {
    CHECK(e.protocol == digital_voice_ui::Protocol::dmr);
    CHECK(e.frequency_hz == 462562500u);
    if (e.evidence == digital_voice_ui::Evidence::identity_valid) {
      saw_identity = true;
      CHECK(e.has_source && e.source_id == 3024109u && e.destination_id == 99u && e.colour_code == 1 && e.colour_code_valid);
    }
  }
  CHECK(saw_identity);
  CHECK(s.verified_ms != 0 && s.candidate);
  const auto sd = dv_radio::signal_diag();
  CHECK(sd.dmr_locked && !sd.disc_valid && sd.epoch == s.epoch);
  CHECK(sd.dev_valid && sd.dev_tenths_hz >= 17000 && sd.dev_tenths_hz <= 22000);
  CHECK(sd.snr_valid && sd.snr_tenths_db >= 150);
  CHECK(sd.ber_valid && sd.ber_tenths_pct <= 50);
  CHECK(sd.dmr_crc_failures == 0);
  CHECK(sd.symbols_valid && sd.symbol_count >= 16 && sd.symbol_count <= 96 && sd.symbol_extent_hz >= 2500);
  CHECK(sd.reference[0] > sd.reference[1] && sd.reference[1] > 0 &&
        sd.reference[2] == -sd.reference[1] && sd.reference[3] == -sd.reference[0]);
  // A discontinuity (lost samples upstream) resets decoders and bumps the epoch; nothing bridges across it.
  const uint32_t epoch = s.epoch;
  g_lost += 4096;
  dv_radio::offer_iq(cu8.data(), 8192, 240000);
  CHECK(dv_radio::status().loss_events == 1 && dv_radio::status().epoch == epoch + 1);
  const auto sd_after = dv_radio::signal_diag();
  CHECK(!sd_after.dev_valid && !sd_after.snr_valid && !sd_after.symbols_valid && sd_after.epoch == epoch + 1);
  // Another rate is refused, not resampled.
  dv_radio::offer_iq(cu8.data(), 8192, 250000);
  CHECK(dv_radio::status().wrong_rate_blocks == 1);
  dv_radio::stop();
}

void test_worker_matches_inline() {
  // The same synthetic DMR stream through the worker/ring path must give the same verified events as the inline path.
  size_t inline_events = 0;
  for (int pass = 0; pass < 2; ++pass) {
    g_threaded = pass == 1; install_hooks(); g_lost = 0; g_now = 30000;
    CHECK(dv_radio::start());
    CHECK(dv_radio::tune_channel(462562500u));
    g_now += 700;
    feed(to_cu8_240k(dv_test_dmr_iq48()));
    if (g_threaded) { wait_drained(); CHECK(dv_radio::status().worker); }
    const auto ev = drain();
    const auto s = dv_radio::status();
    std::printf("worker=%d events=%zu drops=%u ring_max=%u\n", g_threaded ? 1 : 0, ev.size(), s.ring_drops, s.ring_fill_max);
    CHECK(s.ring_drops == 0);
    if (!g_threaded) inline_events = ev.size(); else CHECK(ev.size() == inline_events && inline_events > 0);
    bool saw = false;
    for (const auto& e : ev) if (e.evidence == digital_voice_ui::Evidence::identity_valid) { saw = true; CHECK(e.source_id == 3024109u && e.destination_id == 99u); }
    CHECK(saw);
    // A discontinuity discards queued samples and resets the decoders without ever waiting.
    g_lost += 10; dv_radio::offer_iq(to_cu8_240k(dv_test_dmr_iq48()).data(), 8192, 240000);
    CHECK(dv_radio::status().loss_events == 1);
    dv_radio::stop();
    CHECK(!dv_radio::running());
  }
  g_threaded = false;
}

void test_nxdn_end_to_end(bool nxdn96) {
  install_hooks(); g_lost = 0; g_now = 5000;
  CHECK(dv_radio::start());
  CHECK(dv_radio::tune_channel(453775000u));
  g_now += 700;
  feed(to_cu8_240k(dv_test_nxdn_iq48(nxdn96, 0)));      // RAN 0 must be a valid decoded value
  auto ev = drain();
  const auto s = dv_radio::status();
  std::printf("nxdn%d: events=%zu n48_ok=%u n96_ok=%u frames48=%u frames96=%u max_us=%u\n", nxdn96 ? 96 : 48, ev.size(),
              s.nxdn48_sacch_valid, s.nxdn96_sacch_valid, s.nxdn48_frames, s.nxdn96_frames, s.max_block_us);
  size_t matching = 0;
  for (const auto& e : ev) {
    if (e.protocol == (nxdn96 ? digital_voice_ui::Protocol::nxdn96 : digital_voice_ui::Protocol::nxdn48)) {
      CHECK(e.ran_valid && e.ran == 0);
      CHECK(!e.has_source && !e.has_destination);        // no inferred identity
      CHECK(e.evidence == digital_voice_ui::Evidence::integrity_valid);
      ++matching;
    }
  }
  CHECK(matching >= 2);
  const auto sd_nx = dv_radio::signal_diag();
  CHECK(!sd_nx.dmr_locked && !sd_nx.dev_valid && !sd_nx.snr_valid && sd_nx.disc_valid && sd_nx.symbols_valid && !sd_nx.ber_valid && sd_nx.dmr_crc_failures == 0);
  dv_radio::stop();
}

void test_noise_no_false_identity() {
  install_hooks(); g_lost = 0; g_now = 9000;
  CHECK(dv_radio::start());
  CHECK(dv_radio::tune_channel(462562500u));
  g_now += 700;
  std::mt19937 rng(7);
  std::normal_distribution<float> n(0.f, 0.25f);
  std::vector<float> noise(2 * 48000 * 4);
  for (auto& v : noise) v = n(rng);
  feed(to_cu8_240k(noise, 0.9));
  CHECK(drain().empty());
  CHECK(dv_radio::status().dmr_identities == 0 && dv_radio::status().events == 0);
  const auto sd_nz = dv_radio::signal_diag();
  CHECK(!sd_nz.dmr_locked && !sd_nz.dev_valid && !sd_nz.snr_valid && sd_nz.disc_valid && sd_nz.symbols_valid && !sd_nz.ber_valid);
  dv_radio::stop();
}

void test_no_receiver_and_restart() {
  install_hooks(); g_now = 20000;
  CHECK(dv_radio::start());
  g_accept = false;
  CHECK(!dv_radio::tune_channel(462562500u));
  CHECK(dv_radio::status().tune_refused == 1);
  g_accept = true; g_ready = false;
  CHECK(dv_radio::status().link == dv_radio::Link::no_receiver);
  g_ready = true;
  dv_radio::stop();
  CHECK(dv_radio::status().link == dv_radio::Link::stopped);
  CHECK(dv_radio::start());          // clean restart after stop
  dv_radio::stop();
}

void test_single_channel_follow_no_pingpong() {
  const uint32_t ch[1] = {463400000u};
  dv::Scanner s;
  CHECK(s.set_plan(ch, 1));
  s.set_control_hold_max_ms(60000);
  uint32_t t = 1000;
  CHECK(s.start(t));
  dv::ScanInputs in;
  in.receiver_ready = true;
  auto st = s.service(t, in);
  CHECK(st.tune && st.tune_hz == ch[0]);
  s.retune_result(true, t);
  t += 700; s.service(t, in);
  CHECK(s.status().state == dv::ScanState::sampling);
  in.verified_ms = t + 100;
  t += 100; s.service(t, in);
  CHECK(s.status().state == dv::ScanState::holding && s.status().holds == 1);
  // Hold expires 4 s after verified_ms (at t=1800+4000=5800). Afterwards stale verified_ms must NOT re-trigger hold!
  for (int i = 0; i < 500; ++i) {
    t += 20;
    s.service(t, in);
  }
  const auto idle_st = s.status();
  CHECK(idle_st.state == dv::ScanState::sampling);
  CHECK(idle_st.holds == 1);
  CHECK(idle_st.passes >= 1 && idle_st.passes <= 6);
  CHECK(idle_st.visited == idle_st.passes);
  CHECK(idle_st.control_releases == 0);
  // A fresh verified event wakes holding cleanly.
  in.verified_ms = t + 10;
  t += 10;
  s.service(t, in);
  CHECK(s.status().state == dv::ScanState::holding && s.status().holds == 2);
}

void test_discover_quick_ms_and_control_ready() {
  const uint32_t plan[2] = {152157500u, 152685000u};
  dv::Scanner s;
  CHECK(s.set_plan(plan, 2));
  s.set_quick_lists(true);
  s.set_quick_ms(1250);
  CHECK(s.quick_ms() == 1250);
  uint32_t t = 1000;
  dv::ScanInputs in;
  in.receiver_ready = true;
  CHECK(s.start(t));
  CHECK(s.service(t, in).tune);
  s.retune_result(true, t);
  t += 700;
  s.service(t, in);
  CHECK(s.status().state == dv::ScanState::sampling);
  // Still sampling at 1200 ms so NXDN48's third 400 ms auto-rotation slot can run; skips by 1300 ms.
  t += 1200;
  s.service(t, in);
  CHECK(s.status().index == 0 && s.status().state == dv::ScanState::sampling);
  t += 100;
  s.service(t, in);
  CHECK(s.status().index == 1 && s.status().quick_skips == 1);
  // On channel 1, verified control-only event triggers hold, and control_only_ready releases it promptly.
  s.service(t, in);
  s.retune_result(true, t);
  t += 700;
  s.service(t, in);
  in.verified_ms = t + 50;
  t += 100;
  s.service(t, in);
  CHECK(s.status().state == dv::ScanState::holding);
  in.control_only_ready = true;
  t += 100;
  s.service(t, in);
  // Unlocked / noise IQ still produces a real live FM discriminator baseline (disc_valid=true) with no fake DMR lock.
  {
    install_hooks(); g_ready = true; g_accept = true; g_lost = 0; g_now = 1000;
    CHECK(dv_radio::start());
    CHECK(dv_radio::tune_channel(463400000u));
    g_now += 700;
    std::vector<uint8_t> noise(16384u * 2u);
    uint32_t rng = 0x12345678u;
    for (size_t i = 0; i < noise.size(); ++i) {
      rng = rng * 1664525u + 1013904223u;
      noise[i] = static_cast<uint8_t>(128 + static_cast<int8_t>((rng >> 24) % 31 - 15));
    }
    dv_radio::offer_iq(noise.data(), noise.size(), 240000);
    g_now += 150;
    dv_radio::offer_iq(noise.data(), noise.size(), 240000);
    const auto nd = dv_radio::signal_diag();
    CHECK(!nd.dmr_locked && nd.disc_valid && nd.symbols_valid && nd.symbol_count >= 16 && nd.disc_rms_tenths_hz > 0);
    dv_radio::stop();
  }
  CHECK(s.status().index == 0 && s.status().control_releases == 1);
  // Fast RF-gated MONITOR: 200 ms settle + 100 ms rf_quiet skip leaves a quiet channel in ~300 ms (~6 s for 20 channels).
  {
    dv::Scanner fm;
    const uint32_t mplan[2] = {152125000u, 462400000u};
    CHECK(fm.set_plan(mplan, 2));
    fm.set_settle_ms(200); fm.set_quick_lists(true); fm.set_quick_ms(600);
    uint32_t mt = 1000; dv::ScanInputs mi; mi.receiver_ready = true; mi.rf_quiet = true;
    CHECK(fm.start(mt));
    CHECK(fm.service(mt, mi).tune);
    fm.retune_result(true, mt);
    mt += 200; fm.service(mt, mi);
    CHECK(fm.status().state == dv::ScanState::sampling);
    mt += 100; fm.service(mt, mi);
    CHECK(fm.status().index == 1 && fm.status().quick_skips == 1);
  }
}
// The app's scan loop with the real radio, scanner and quiet judgement: a 34 ms IQ block (16 KB at 240 kS/s) from the
// tuned channel, the loop serviced every 10 ms. Quiet channels carry a few LSB of noise; `loud_hz` carries a strong one.
struct SweepRun {
  uint32_t visits = 0, unheard = 0, longest_ms = 0, shortest_ms = 0xffffffffu, total_ms = 0, passes = 0;
  uint32_t loud_visits = 0, loud_shortest_ms = 0xffffffffu, quiet_level = 0;
};
SweepRun run_sweep(dv::Scanner& scan, bool monitor, uint32_t run_ms, uint32_t loud_hz) {
  install_hooks(); g_ready = true; g_accept = true; g_lost = 0; g_now = 100000;
  CHECK(dv_radio::start());
  std::mt19937 rng(7);
  std::vector<uint8_t> quiet(16384), loud(16384);
  for (auto& v : quiet) v = static_cast<uint8_t>(125 + rng() % 6);
  for (size_t n = 0; n < loud.size() / 2; ++n) {   // a tone at the channel offset
    const double ph = 2 * M_PI * 61000.0 * static_cast<double>(n) / 240000.0;
    loud[2 * n] = static_cast<uint8_t>(std::lround(127.5 + 60 * std::cos(ph)));
    loud[2 * n + 1] = static_cast<uint8_t>(std::lround(127.5 + 60 * std::sin(ph)));
  }
  dv::RfQuiet judge;
  SweepRun r;
  dv::ScanInputs in;
  in.receiver_ready = true;
  CHECK(scan.start(g_now));
  uint32_t tuned_at = 0, blocks_at_tune = 0, hz = 0;
  const uint32_t from = g_now;
  while (g_now - from < run_ms) {
    ++g_now;
    if (g_now % 34 == 0 && hz != 0) {
      dv_radio::offer_iq((hz == loud_hz ? loud : quiet).data(), quiet.size(), 240000);
      const auto s = dv_radio::status();
      if (hz != loud_hz && s.blocks > blocks_at_tune) r.quiet_level = s.level_milli;
    }
    if (g_now % 10 != 0) continue;
    const auto rs = dv_radio::status();
    in.verified_ms = rs.verified_ms; in.identity_ms = rs.identity_ms; in.candidate = rs.candidate;
    in.rf_quiet = judge.judge(scan.status(), rs, monitor, true);
    const dv::ScanStep step = scan.service(g_now, in);
    if (!step.tune) continue;
    if (hz != 0) {
      const uint32_t ms = g_now - tuned_at;
      ++r.visits; r.total_ms += ms;
      if (rs.blocks == blocks_at_tune) ++r.unheard;
      if (ms > r.longest_ms && (monitor || r.visits > dv::RfQuiet::kSweepWarmupVisits)) r.longest_ms = ms;   // a new sweep listens while it learns
      if (ms < r.shortest_ms) r.shortest_ms = ms;
      if (hz == loud_hz) { ++r.loud_visits; if (ms < r.loud_shortest_ms) r.loud_shortest_ms = ms; }
    }
    const bool ok = dv_radio::tune_channel(step.tune_hz);
    scan.retune_result(ok, g_now);
    CHECK(ok);
    hz = step.tune_hz; tuned_at = g_now; blocks_at_tune = dv_radio::status().blocks;
  }
  r.passes = scan.status().passes;
  drain();
  dv_radio::stop();
  return r;
}

// A quiet channel may only be judged quiet from its own IQ: the radio discards every block for 600 ms after a tune, longer
// than the scanner's 250 ms (range) or 200 ms (MONITOR) settle, so the level on hand then belongs to an earlier channel.
void test_quiet_skip_needs_this_channels_iq() {
  constexpr uint32_t kBase = 915000000u, kStep = 25000u, kChannels = 8;
  for (const bool monitor : {false, true}) {
    for (const uint32_t loud_hz : {0u, kBase + 3 * kStep}) {
      dv::Scanner s;
      if (monitor) {
        uint32_t plan[kChannels];
        for (uint32_t i = 0; i < kChannels; ++i) plan[i] = kBase + i * kStep;
        CHECK(s.set_plan(plan, kChannels));
        s.set_settle_ms(200); s.set_quick_lists(true); s.set_quick_ms(600);   // as apply_plan_option() sets MONITOR
      } else {
        CHECK(s.set_range(kBase, kStep, kChannels));
        s.set_settle_ms(250); s.set_quick_ms(950);                            // as apply_plan_option() sets a range
      }
      s.set_dwell_ms(1500);
      const SweepRun r = run_sweep(s, monitor, 30000, loud_hz);
      std::printf("quiet skip (%s%s): level=%u visits=%u unheard=%u passes=%u per_channel_ms avg=%u min=%u max=%u loud_min=%u\n",
                  monitor ? "monitor" : "range", loud_hz ? ", one carrier" : ", all quiet", r.quiet_level, r.visits, r.unheard,
                  r.passes, r.visits ? r.total_ms / r.visits : 0, r.shortest_ms, r.longest_ms, r.loud_visits ? r.loud_shortest_ms : 0);
      CHECK(r.visits >= kChannels);
      CHECK(r.unheard == 0);                       // no channel is left before one of its blocks was processed
      CHECK(r.quiet_level > 0 && r.passes >= 3);
      // Still a fast skip: once the radio has settled (600 ms) the first block decides (34 ms) at the next service (10 ms).
      CHECK(r.total_ms / r.visits < 750);
      if (loud_hz) CHECK(r.loud_visits >= 3 && r.loud_shortest_ms >= (monitor ? 800u : 1200u));   // a carrier gets its listening time
      else CHECK(r.longest_ms < 750);
    }
  }
}

// ---- AUTO channels: what each decoder set is actually given, with the app's scan loop (real radio, scanner, quiet judgement
// and rotation). Two block sizes: 16 KB every 34 ms, and the 32 KB (68 ms) USB transfer the Tab5 configures. A block counts
// for the decoder mask in force when the radio processed it.
struct VisitFeed { uint32_t ms = 0, dmr_us = 0, n96_us = 0, n48_us = 0; };
struct AutoRun {
  std::vector<VisitFeed> carrier, quiet;   // finished visits
  VisitFeed open;                          // the visit still running at the end (a single-channel FOLLOW never leaves)
  VisitFeed first[3];                      // single channel: the first whole window of each decoder set, in rotation order
};
AutoRun run_auto(dv::Scanner& scan, uint32_t window_ms, uint32_t run_ms, uint32_t carrier_hz, size_t block_bytes, bool deliver = true) {
  const uint32_t block_us = static_cast<uint32_t>(block_bytes / 2 * 1000000ull / 240000u), block_ms = block_us / 1000u;
  install_hooks(); g_ready = true; g_accept = true; g_lost = 0; g_now = 200000;
  CHECK(dv_radio::start());
  std::mt19937 rng(7);
  std::vector<uint8_t> quiet(block_bytes), loud(block_bytes);
  for (auto& v : quiet) v = static_cast<uint8_t>(125 + rng() % 6);
  for (size_t n = 0; n < loud.size() / 2; ++n) {
    const double ph = 2 * M_PI * 61000.0 * static_cast<double>(n) / 240000.0;
    loud[2 * n] = static_cast<uint8_t>(std::lround(127.5 + 60 * std::cos(ph)));
    loud[2 * n + 1] = static_cast<uint8_t>(std::lround(127.5 + 60 * std::sin(ph)));
  }
  dv::RfQuiet judge;
  dv::AutoRotation rotation;
  AutoRun r;
  VisitFeed v;
  dv::ScanInputs in;
  in.receiver_ready = true;
  CHECK(scan.start(g_now));
  uint32_t tuned_at = 0, hz = 0, window = 0;
  const uint32_t from = g_now;
  while (g_now - from < run_ms) {
    ++g_now;
    if (deliver && g_now % block_ms == 0 && hz != 0) {
      const uint32_t before = dv_radio::status().blocks;
      const uint8_t mask = dv_radio::status().mask;
      dv_radio::offer_iq((hz == carrier_hz ? loud : quiet).data(), quiet.size(), 240000);
      if (dv_radio::status().blocks != before) {
        uint32_t VisitFeed::*slot = mask & dv_radio::kMaskNxdn96 ? &VisitFeed::n96_us : mask & dv_radio::kMaskNxdn48 ? &VisitFeed::n48_us : &VisitFeed::dmr_us;
        v.*slot += block_us;
        if (window < 3) r.first[window].*slot += block_us;
      }
    }
    if (g_now % 10 != 0) continue;
    const auto rs = dv_radio::status();
    in.verified_ms = rs.verified_ms; in.identity_ms = rs.identity_ms; in.candidate = rs.candidate;
    in.rf_quiet = judge.judge(scan.status(), rs, false, true);
    in.rotation_pending = rotation.cycle_pending(rs.visit_listen_ms, window_ms);
    const dv::ScanStep step = scan.service(g_now, in);
    if (step.tune) {
      if (hz != 0) { v.ms = g_now - tuned_at; (hz == carrier_hz ? r.carrier : r.quiet).push_back(v); }
      v = VisitFeed{};
      CHECK(dv_radio::tune_channel(step.tune_hz));
      scan.retune_result(true, g_now);
      hz = step.tune_hz; tuned_at = g_now;
      rotation.restart();
      dv_radio::set_protocol_mask(rotation.mask());
    }
    if (scan.status().state == dv::ScanState::sampling && rotation.advance(rs.visit_listen_ms, window_ms)) {
      ++window;
      dv_radio::set_protocol_mask(rotation.mask());
      dv_radio::request_decoder_reset();
    }
  }
  v.ms = g_now - tuned_at;
  r.open = v;
  drain();
  dv_radio::stop();
  return r;
}

void print_visit(const char* what, const VisitFeed& v) {
  std::printf("  %s: visit=%u ms, processed DMR+P25=%u NXDN96=%u NXDN48=%u ms\n", what, v.ms, v.dmr_us / 1000, v.n96_us / 1000, v.n48_us / 1000);
}

// Every AUTO visit to a channel with a signal that nothing verifies must give each decoder set a whole window of processed IQ.
// The radio discards blocks for 600 ms after a tune; a rotation timed from the tune spends its first two windows in that.
void test_auto_rotation_counts_processed_time() {
  constexpr uint32_t kBase = 450000000u, kStep = 12500u, kChannels = 4, kCarrier = kBase + 2 * kStep;
  struct Case { const char* name; bool range, quick_lists; uint32_t settle, quick, dwell, window; };
  const Case cases[] = {
      {"range sweep", true, false, 250, 950, 1500, 300},
      {"saved list, auto entries", false, false, 250, 600, 1500, 300},
      {"DISCOVER FAST batch", false, true, 250, 950, 1500, 300},
      {"DISCOVER DEEP batch", false, true, 250, 2450, 2600, 400},
      {"short quick list (MONITOR timing)", false, true, 200, 600, 1500, 300},
  };
  bool ok = true;
  for (const size_t block : {size_t{16384}, size_t{32768}}) for (const Case& c : cases) {
    dv::Scanner s;
    if (c.range) {
      CHECK(s.set_range(kBase, kStep, kChannels));
    } else {
      uint32_t plan[kChannels];
      for (uint32_t i = 0; i < kChannels; ++i) plan[i] = kBase + i * kStep;
      CHECK(s.set_plan(plan, kChannels));
    }
    s.set_settle_ms(c.settle); s.set_quick_lists(c.quick_lists); s.set_quick_ms(c.quick); s.set_dwell_ms(c.dwell);
    const AutoRun r = run_auto(s, c.window, 40000, kCarrier, block);
    CHECK(r.carrier.size() >= 3 && r.quiet.size() >= 9);
    std::printf("auto rotation (%s, %u KB blocks):\n", c.name, static_cast<unsigned>(block / 1024));
    print_visit("carrier", r.carrier[1]);
    print_visit("quiet  ", r.quiet[1]);
    const uint32_t need = c.window * 1000;
    for (const VisitFeed& v : r.carrier) ok = ok && v.dmr_us >= need && v.n96_us >= need && v.n48_us >= need;
    for (const VisitFeed& v : r.carrier) CHECK(v.ms <= c.settle + c.dwell + 20);   // never longer than the full dwell
    // The quiet skip is not slowed (only plain sweeps judge it here). A new sweep first listens to kSweepWarmupVisits
    // channels in full while it learns its floor; one of those is the carrier, so the others are the first quiet visits.
    if (c.range) for (size_t i = dv::RfQuiet::kSweepWarmupVisits - 1; i < r.quiet.size(); ++i) CHECK(r.quiet[i].ms < 750);
  }
  for (const size_t block : {size_t{16384}, size_t{32768}}) {   // a typed frequency under FOLLOW: one channel, no retune; the very first turn of each decoder set must be whole
    dv::Scanner s;
    const uint32_t plan[1] = {kCarrier};
    CHECK(s.set_plan(plan, 1));
    s.set_settle_ms(700); s.set_quick_lists(false); s.set_dwell_ms(1500);
    const AutoRun r = run_auto(s, 300, 6000, kCarrier, block);
    std::printf("auto rotation (single-channel FOLLOW, %u KB blocks), first turn of each: DMR+P25=%u NXDN96=%u NXDN48=%u ms\n",
                static_cast<unsigned>(block / 1024), r.first[0].dmr_us / 1000, r.first[1].n96_us / 1000, r.first[2].n48_us / 1000);
    ok = ok && r.first[0].dmr_us >= 300000 && r.first[1].n96_us >= 300000 && r.first[2].n48_us >= 300000;
  }
  {   // no IQ at all: the scan still moves on, at the full dwell at the latest
    dv::Scanner s;
    CHECK(s.set_range(kBase, kStep, kChannels));
    s.set_settle_ms(250); s.set_quick_ms(950); s.set_dwell_ms(1500);
    const AutoRun r = run_auto(s, 300, 20000, 0, 16384, false);
    CHECK(r.quiet.size() >= 8);
    for (const VisitFeed& v : r.quiet) CHECK(v.ms <= 1770);
  }
  CHECK(ok);   // each decoder set got a whole window of processed IQ
}

// The same, judged by the decoder: an NXDN96 signal on one channel of a range sweep must be decoded and hold the scan.
void test_auto_range_sweep_decodes(bool nxdn96) {
  constexpr uint32_t kBase = 453750000u, kStep = 12500u, kSignal = kBase + 2 * kStep;
  const auto signal = to_cu8_240k(dv_test_nxdn_iq48(nxdn96, 0));
  constexpr size_t kBlock = 32768;   // the Tab5's USB transfer
  std::vector<uint8_t> quiet(kBlock);
  std::mt19937 rng(7);
  for (auto& v : quiet) v = static_cast<uint8_t>(125 + rng() % 6);
  install_hooks(); g_ready = true; g_accept = true; g_lost = 0; g_now = 300000;
  CHECK(dv_radio::start());
  dv::Scanner scan;
  CHECK(scan.set_range(kBase, kStep, 4));
  scan.set_settle_ms(250); scan.set_quick_ms(950); scan.set_dwell_ms(1500);
  dv::RfQuiet judge;
  dv::AutoRotation rotation;
  dv::ScanInputs in;
  in.receiver_ready = true;
  CHECK(scan.start(g_now));
  uint32_t hz = 0, events = 0;
  size_t at = 0;
  const uint32_t from = g_now;
  while (g_now - from < 20000) {
    ++g_now;
    if (g_now % 68 == 0 && hz != 0) {
      if (hz == kSignal) {   // a continuous transmission: the stream goes on whatever the receiver does
        if (at + kBlock > signal.size()) at = 0;
        dv_radio::offer_iq(signal.data() + at, kBlock, 240000);
        at += kBlock;
      } else {
        dv_radio::offer_iq(quiet.data(), quiet.size(), 240000);
      }
    }
    if (g_now % 10 != 0) continue;
    const auto rs = dv_radio::status();
    in.verified_ms = rs.verified_ms; in.identity_ms = rs.identity_ms; in.candidate = rs.candidate;
    in.rf_quiet = judge.judge(scan.status(), rs, false, true);
    in.rotation_pending = rotation.cycle_pending(rs.visit_listen_ms, 300, rs.candidate_mask);
    const dv::ScanStep step = scan.service(g_now, in);
    if (step.tune) {
      CHECK(dv_radio::tune_channel(step.tune_hz));
      scan.retune_result(true, g_now);
      hz = step.tune_hz;
      rotation.restart();
      dv_radio::set_protocol_mask(rotation.mask());
    }
    if (scan.status().state == dv::ScanState::sampling && rotation.advance(rs.visit_listen_ms, 300, rs.candidate_mask)) {
      dv_radio::set_protocol_mask(rotation.mask());
      dv_radio::request_decoder_reset();
    }
    for (const auto& e : drain())
      if (e.protocol == (nxdn96 ? digital_voice_ui::Protocol::nxdn96 : digital_voice_ui::Protocol::nxdn48) && e.frequency_hz == kSignal) ++events;
  }
  std::printf("auto range sweep over an NXDN%s signal: events=%u holds=%u passes=%u\n", nxdn96 ? "96" : "48", events, scan.status().holds, scan.status().passes);
  dv_radio::stop();
  CHECK(events > 0 && scan.status().holds > 0);
}

void test_auto_rotation_bounded_sync_extension() {
  // 1. Without tentative sync, phase 0 rotates at window_ms (300 ms) with zero extensions.
  {
    dv::AutoRotation r;
    r.restart();
    CHECK(r.mask() == (dv_radio::kMaskDmr | dv_radio::kMaskP25));
    CHECK(!r.advance(0, 300, 0));     // first tick after restart is unread
    CHECK(!r.advance(299, 300, 0));
    CHECK(r.advance(300, 300, 0));
    CHECK(r.mask() == dv_radio::kMaskNxdn96);
    CHECK(r.extensions() == 0);
  }
  // 2. With tentative DMR sync, phase 0 stays active up to 300 + kSyncExtendMs (900 ms), then rotates cleanly;
  //    subsequent NXDN96 and NXDN48 turns do not inherit DMR's extension.
  {
    dv::AutoRotation r;
    r.restart();
    const uint8_t dmr_cand = dv_radio::kMaskDmr;
    CHECK(!r.advance(0, 300, dmr_cand));
    CHECK(!r.advance(300, 300, dmr_cand));
    CHECK(r.extensions() == 1);
    CHECK(r.mask() == (dv_radio::kMaskDmr | dv_radio::kMaskP25));
    CHECK(r.cycle_pending(600, 300, dmr_cand));
    CHECK(!r.advance(899, 300, dmr_cand));
    CHECK(r.advance(900, 300, dmr_cand));
    CHECK(r.extensions() == 1);
    CHECK(r.mask() == dv_radio::kMaskNxdn96);
    // NXDN96 has no candidate bit set, so it takes its normal 300 ms turn (900 -> 1200 ms).
    CHECK(!r.advance(1199, 300, dmr_cand));
    CHECK(r.advance(1200, 300, dmr_cand));
    CHECK(r.mask() == dv_radio::kMaskNxdn48);
    CHECK(!r.advance(1499, 300, dmr_cand));
    CHECK(r.advance(1500, 300, dmr_cand));
    CHECK(!r.cycle_pending(1500, 300, dmr_cand));
    CHECK(r.extensions() == 1);
  }
  // 3. Production dv_radio sets candidate_mask=kMaskDmr on DMR IQ and clears it on retune to a quiet channel.
  {
    g_threaded = false; install_hooks(); g_lost = 0; g_now = 10000;
    CHECK(dv_radio::start());
    CHECK(dv_radio::tune_channel(450000000u));
    dv_radio::set_protocol_mask(dv_radio::kMaskDmr | dv_radio::kMaskP25);
    const auto dmr_iq = to_cu8_240k(dv_test_dmr_iq48());
    g_now += 700;
    feed(dmr_iq);
    const auto rs_dmr = dv_radio::status();
    CHECK(rs_dmr.candidate && (rs_dmr.candidate_mask & dv_radio::kMaskDmr) != 0);
    // Retune to a silent channel: candidate and candidate_mask must clear immediately and stay clear on noise.
    CHECK(dv_radio::tune_channel(450012500u));
    const auto rs_after_tune = dv_radio::status();
    CHECK(!rs_after_tune.candidate && rs_after_tune.candidate_mask == 0);
    g_now += 700;
    std::vector<uint8_t> quiet(16384 * 8, 128u);
    feed(quiet);
    const auto rs_noise = dv_radio::status();
    CHECK(!rs_noise.candidate && rs_noise.candidate_mask == 0 && rs_noise.verified_ms == 0);
    dv_radio::stop();
  }
}
}  // namespace

int main() {
  test_channelizer_tone();
  test_scanner();
  test_scanner_hold_time();
  test_discover_quick_ms_and_control_ready();
  test_single_channel_follow_no_pingpong();
  test_monitor_revisits();
  test_control_demotion();
  test_dmr_end_to_end();
  test_worker_matches_inline();
  test_nxdn_end_to_end(false);
  test_nxdn_end_to_end(true);
  test_noise_no_false_identity();
  test_no_receiver_and_restart();
  test_quiet_skip_needs_this_channels_iq();
  test_auto_rotation_counts_processed_time();
  test_auto_rotation_bounded_sync_extension();
  test_auto_range_sweep_decodes(true);
  test_auto_range_sweep_decodes(false);
  std::puts("PASS digital voice live chain (synthetic IQ)");
  return 0;
}

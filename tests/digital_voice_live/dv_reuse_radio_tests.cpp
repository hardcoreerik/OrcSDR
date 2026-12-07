// Host test of window reuse end to end: the production radio, scanner, rotation and quiet rule sweeping a range over a
// continuous DMR signal, with and without reuse. The fake receiver delivers 32 KB blocks every 68 ms, stops delivering for
// 280 ms after a hardware retune (as measured on the Tab5), and puts the signal wherever it is relative to the tuned centre.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <vector>

#include "dv_auto_rotation.hpp"
#include "dv_radio.hpp"
#include "dv_rf_quiet.hpp"
#include "dv_scanner.hpp"

std::vector<float> dv_test_dmr_iq48();

using namespace orcsdr;

namespace {
uint32_t g_now = 1000, g_centre = 0, g_tunes = 0, g_pause_until = 0;
bool hk_ready() { return true; }
bool hk_tune(uint32_t centre, uint32_t) { g_centre = centre; ++g_tunes; g_pause_until = g_now + 280; return true; }
void hk_release() {}
uint32_t hk_now() { return g_now; }
uint32_t hk_us() { return g_now * 1000u; }
uint64_t hk_lost() { return 0; }

uint32_t g_skipped_dmr = 0, g_skipped_dmr_signal = 0;   // visits whose DMR turn ended in the tick that started them
constexpr size_t kPairs = 16384;

// The signal at offset_hz from the centre, 240 kS/s, repeating; made once per offset.
const std::vector<uint8_t>& stream(int32_t offset_hz) {
  static std::map<int32_t, std::vector<uint8_t>> made;
  auto& out = made[offset_hz];
  if (!out.empty()) return out;
  const std::vector<float> x = dv_test_dmr_iq48();
  const size_t n = x.size() / 2;
  std::mt19937 rng(7);
  std::normal_distribution<double> noise(0.0, 1.0);
  const bool near = std::abs(offset_hz) <= 110000;
  out.resize(n * 10);
  for (size_t i = 0; i < n * 5; ++i) {
    const size_t k = i / 5, k1 = k + 1 < n ? k + 1 : k;
    const double b = static_cast<double>(i % 5) / 5.0;
    const double re = x[2 * k] * (1 - b) + x[2 * k1] * b, im = x[2 * k + 1] * (1 - b) + x[2 * k1 + 1] * b;
    const double ph = 2.0 * M_PI * offset_hz * static_cast<double>(i % 240000) / 240000.0;
    const double a = near ? 0.6 * 127.5 : 0.0;
    const double u = a * (re * std::cos(ph) - im * std::sin(ph)) + noise(rng), v = a * (re * std::sin(ph) + im * std::cos(ph)) + noise(rng);
    out[2 * i] = static_cast<uint8_t>(std::fmin(255.0, std::fmax(0.0, std::round(127.5 + u))));
    out[2 * i + 1] = static_cast<uint8_t>(std::fmin(255.0, std::fmax(0.0, std::round(127.5 + v))));
  }
  return out;
}

struct Result { uint32_t holds, tunes, visits, signal_visits, signal_verified, signal_events, calls, caught, skipped; };

// call_ms 0: the signal is always on. Otherwise single calls of that length at random times, as catch_rate.py sends them.
Result sweep(bool reuse, uint32_t call_ms) {
  constexpr uint32_t kStart = 444950000u, kStep = 12500u, kSignal = 445000000u;
  dv_radio::Hooks h;
  h.device_ready = hk_ready; h.tune = hk_tune; h.release = hk_release; h.now_ms = hk_now; h.micros = hk_us; h.lost_samples = hk_lost;
  dv_radio::install(h);
  g_now = 1000; g_tunes = 0; g_pause_until = 0;
  if (!dv_radio::start()) std::exit(2);
  dv::Scanner scan;
  scan.set_range(kStart, kStep, 9);
  scan.set_settle_ms(250); scan.set_quick_ms(950); scan.set_dwell_ms(1500); scan.set_hold_ms(4000);
  dv::RfQuiet judge;
  dv::AutoRotation rotation;
  dv::ScanInputs in;
  in.receiver_ready = true;
  scan.start(g_now);
  Result r{};
  size_t at = 0;
  const uint32_t from = g_now;
  uint32_t last_visit = ~0u;
  bool verified_this_visit = false, holding = false;
  std::mt19937 rng(11);
  uint32_t call_from = from + 15000, call_holds = 0;
  bool on_air = call_ms == 0, judged = true;
  while (call_ms == 0 ? g_now - from < 120000 : r.calls < 40) {
    ++g_now;
    if (call_ms) {
      if (judged && scan.status().state != dv::ScanState::holding && g_now >= call_from) { on_air = true; judged = false; at = 0; call_from = g_now; call_holds = scan.status().holds; }
      if (on_air && g_now - call_from >= call_ms) on_air = false;
      if (!judged && g_now - call_from >= call_ms + 3000) {
        judged = true; ++r.calls; r.caught += scan.status().holds > call_holds ? 1 : 0;
        call_from = g_now + rng() % 7000;
      }
    }
    if (g_now % 68 == 0 && g_centre != 0 && g_now >= g_pause_until) {
      const auto& s = stream(on_air ? static_cast<int32_t>(static_cast<int64_t>(kSignal) - g_centre) : 200000);
      if (at + kPairs * 2 > s.size()) at = 0;
      dv_radio::offer_iq(s.data() + at, kPairs * 2, 240000);
      at += kPairs * 2;
    }
    if (g_now % 10 != 0) continue;
    const auto rs = dv_radio::status();
    in.verified_ms = rs.verified_ms; in.identity_ms = rs.identity_ms; in.candidate = rs.candidate;
    in.rf_quiet = judge.judge(scan.status(), rs, false, true);
    in.rotation_pending = rotation.cycle_pending(rs.visit_listen_ms, 300, rs.candidate_mask);
    const dv::ScanStatus before = scan.status();
    const dv::ScanStep step = scan.service(g_now, in);
    const dv::ScanStatus after = scan.status();
    if (before.frequency_hz == kSignal) {
      if (rs.verified_ms && !verified_this_visit) { verified_this_visit = true; ++r.signal_verified; }
      if (!holding && after.state == dv::ScanState::holding) holding = true;
    }
    if (step.tune) {
      dv_radio::tune_channel(step.tune_hz, reuse ? kStep : 0u);
      scan.retune_result(true, g_now, dv_radio::last_tune_reused());
      rotation.restart();
      dv_radio::set_protocol_mask(rotation.mask());
      verified_this_visit = holding = false;
      if (step.tune_hz == kSignal) ++r.signal_visits;
      last_visit = step.tune_hz;
    }
    if (scan.status().state == dv::ScanState::sampling && rotation.advance(rs.visit_listen_ms, 300, rs.candidate_mask)) {
      if (step.tune) { ++g_skipped_dmr; if (step.tune_hz == kSignal) ++g_skipped_dmr_signal; }
      dv_radio::set_protocol_mask(rotation.mask());
      dv_radio::request_decoder_reset();
    }
    dv_radio::Event e;
    while (dv_radio::pop_event(&e))
      if (e.frequency_hz == kSignal) ++r.signal_events;
  }
  (void)last_visit;
  std::printf("  decoder turns ended in the tick of the tune: %u (on the signal channel %u)%c", g_skipped_dmr, g_skipped_dmr_signal, 10);
  r.skipped = g_skipped_dmr;
  g_skipped_dmr = g_skipped_dmr_signal = 0;
  r.holds = scan.status().holds; r.visits = scan.status().visited; r.tunes = g_tunes;
  dv_radio::stop();
  std::printf("call=%u ms reuse=%d: calls=%u caught=%u visits=%u hardware tunes=%u visits to the signal=%u with a verified event=%u events=%u holds=%u\n", call_ms, reuse ? 1 : 0, r.calls, r.caught,
              r.visits, r.tunes, r.signal_visits, r.signal_verified, r.signal_events, r.holds);
  return r;
}
}  // namespace

int main() {
  const Result off = sweep(false, 0), on = sweep(true, 0);
  const Result off6 = sweep(false, 6360), on6 = sweep(true, 6360);
  // A continuous call is held either way, and reuse must not lose holds.
  const bool ok = off.skipped == 0 && on.skipped == 0 && off6.skipped == 0 && on6.skipped == 0 && off.holds >= 1 && on.holds >= 1 && on.tunes < off.tunes && off6.caught > 0 && on6.caught * 10 >= off6.caught * 9;
  std::printf(ok ? "ok\n" : "FAIL\n");
  return ok ? 0 : 1;
}

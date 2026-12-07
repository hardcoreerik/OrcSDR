// Host tests of the acquisition metadata path: which blocks the gate lets through, that the production radio never takes a
// delivery pause or an old-centre block for a finished retune when metadata is present, the scanner's landing wait, and the
// RTL_DV ACQ settings syntax.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "dv_acq_gate.hpp"
#include "dv_radio.hpp"
#include "dv_scanner.hpp"
#include "rtl_acq_config.hpp"

using namespace orcsdr;

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s%c", __LINE__, #x, 10); ++g_failures; } } while (0)

dv_acq::BlockInfo block(uint64_t epoch, uint64_t generation, uint32_t center, bool passed = true) {
  dv_acq::BlockInfo b;
  b.valid = true;
  b.epoch = epoch;
  b.generation = generation;
  b.center_hz = center;
  b.guard_passed = passed;
  b.settling = !passed;
  return b;
}

void gate_rules() {
  constexpr uint32_t kOld = 445000000u, kNew = 445100000u;
  dv_acq::Gate g;
  g.expect(kOld);
  CHECK(!g.admit(dv_acq::BlockInfo{}, true).accept);                 // no metadata: not judged here
  auto v = g.admit(block(1, 1, kOld), true);
  CHECK(v.accept && v.landed && v.discontinuity && g.landed());
  v = g.admit(block(1, 1, kOld), true);
  CHECK(v.accept && !v.landed && !v.discontinuity);

  g.expect(kNew);                                                    // retune asked
  CHECK(!g.landed());
  CHECK(!g.admit(block(1, 1, kOld), true).accept);                   // queued old-centre IQ, however late it comes
  CHECK(!g.admit(block(2, 2, kNew, false), true).accept);            // new centre, inside the guard
  CHECK(!g.landed());
  v = g.admit(block(2, 2, kNew), true);
  CHECK(v.accept && v.landed && v.discontinuity);
  CHECK(g.counts().wrong_center == 1 && g.counts().settling == 1 && g.counts().generations == 1);

  v = g.admit(block(3, 2, kNew), true);                              // a gain change: new epoch, same generation
  CHECK(v.accept && v.discontinuity && !v.landed);
  CHECK(g.counts().side_epochs == 1 && g.counts().generations == 1);

  auto failed = block(4, 3, 0);                                      // failed control: configuration uncertain
  failed.error = true;
  g.expect(kOld);
  CHECK(!g.admit(failed, true).accept && !g.landed());
  CHECK(g.counts().uncertain == 1);

  CHECK(g.admit(block(5, 4, kOld), true).accept);
  auto usb = block(5, 4, kOld);
  usb.error = true;
  CHECK(!g.admit(usb, true).accept);
  auto unknown = block(5, 4, kOld);                                  // the driver voids its guard after a USB error
  unknown.guard_passed = false;
  CHECK(!g.admit(unknown, true).accept);                             // one block dropped
  v = g.admit(unknown, true);
  CHECK(v.accept && v.discontinuity);
  auto lossy = block(5, 4, kOld);
  lossy.loss = true;
  v = g.admit(lossy, true);
  CHECK(v.accept && v.discontinuity && g.counts().losses == 1);

  dv_acq::Gate plain;                                                // no guard configured: unknown settling is usable
  plain.expect(kOld);
  auto none = block(1, 1, kOld);
  none.guard_passed = false;
  CHECK(plain.admit(none, false).accept);
}

uint32_t g_now = 1000, g_tunes = 0, g_centre = 0;
dv_acq::BlockInfo g_info;
bool g_have_info = true;
bool hk_ready() { return true; }
bool hk_tune(uint32_t centre, uint32_t) { g_centre = centre; ++g_tunes; return true; }
void hk_release() {}
uint32_t hk_now() { return g_now; }
uint32_t hk_us() { return g_now * 1000u; }
uint64_t hk_lost() { return 0; }
bool hk_info(dv_acq::BlockInfo* out) { if (!g_have_info) return false; *out = g_info; return true; }
bool hk_guard() { return true; }

void radio_with_metadata() {
  dv_radio::Hooks h;
  h.device_ready = hk_ready; h.tune = hk_tune; h.release = hk_release; h.now_ms = hk_now; h.micros = hk_us; h.lost_samples = hk_lost;
  h.block_info = hk_info; h.guard_configured = hk_guard;
  dv_radio::install(h);
  CHECK(dv_radio::start());
  const std::vector<uint8_t> iq(32768, 127);
  const auto offer = [&](uint32_t advance_ms) { g_now += advance_ms; dv_radio::offer_iq(iq.data(), iq.size(), 240000); };

  CHECK(dv_radio::tune_channel(445060000u));
  const uint32_t first = g_centre;
  g_info = block(1, 1, first);
  offer(5);
  CHECK(dv_radio::status().metadata && dv_radio::status().landed);
  offer(68);

  CHECK(dv_radio::tune_channel(446060000u));
  const uint32_t second = g_centre;
  CHECK(!dv_radio::status().landed);
  const uint32_t skipped = dv_radio::status().settle_skipped;
  offer(400);                                      // a 400 ms stall, then old-centre IQ: the pause rule would have taken it
  offer(68);
  offer(900);                                      // and long past the 600 ms fixed wait
  CHECK(!dv_radio::status().landed);
  CHECK(dv_radio::status().settle_skipped == skipped + 3);
  CHECK(dv_radio::status().visit_listen_ms == 0);

  g_info = block(2, 2, second, false);
  offer(5);
  CHECK(!dv_radio::status().landed && dv_radio::status().visit_listen_ms == 0);
  g_info = block(2, 2, second);
  offer(68);
  CHECK(dv_radio::status().landed && dv_radio::status().visit_listen_ms > 0);
  CHECK(dv_radio::acq_status().counts.wrong_center == 3 && dv_radio::acq_status().counts.landings == 2);

  // A channel inside the captured window: no retune, the current generation stays usable.
  const uint32_t tunes = g_tunes;
  CHECK(dv_radio::tune_channel(446572500u, 12500u));      // first window tune goes to hardware
  g_info = block(3, 3, g_centre);
  offer(68);
  CHECK(dv_radio::tune_channel(446585000u, 12500u));
  CHECK(g_tunes == tunes + 1 && dv_radio::last_tune_reused() && dv_radio::status().landed);
  offer(68);
  CHECK(dv_radio::status().visit_listen_ms > 0);

  // A sideband control (same generation, new epoch) resets decoders but is not a retune.
  const uint32_t side = dv_radio::acq_status().counts.side_epochs;
  g_info = block(4, 3, g_centre);
  offer(68);
  CHECK(dv_radio::acq_status().counts.side_epochs == side + 1 && dv_radio::status().landed);

  g_have_info = false;                             // a stream without metadata falls back to the timing rule
  CHECK(dv_radio::tune_channel(447060000u));
  offer(68);
  CHECK(!dv_radio::status().metadata);
  dv_radio::stop();
}

void scanner_landing() {
  dv::Scanner s;
  s.set_range(445000000u, 12500u, 4);
  s.set_settle_ms(250);
  s.set_quick_ms(950);
  dv::ScanInputs in;
  in.receiver_ready = true;
  in.landing_known = true;
  s.start(0);
  CHECK(s.service(0, in).tune);
  s.retune_result(true, 0);
  s.service(600, in);                              // past the fixed settle time, nothing has arrived
  CHECK(s.status().state == dv::ScanState::settling);
  in.landed = true;
  s.service(610, in);
  CHECK(s.status().state == dv::ScanState::sampling);

  dv::Scanner t;
  t.set_range(445000000u, 12500u, 4);
  in.landed = false;
  t.start(0);
  t.service(0, in);
  t.retune_result(true, 0);
  t.service(100, in);
  in.landed = true;
  t.service(110, in);                              // a quick landing is used at once, without the 250 ms
  CHECK(t.status().state == dv::ScanState::sampling);

  dv::Scanner u;
  u.set_range(445000000u, 12500u, 4);
  in.landed = false;
  u.start(0);
  u.service(0, in);
  u.retune_result(true, 0);
  u.service(dv::kLandingLimitMs - 1, in);
  CHECK(u.status().state == dv::ScanState::settling);
  u.service(dv::kLandingLimitMs, in);              // nothing ever came: the visit still ends
  CHECK(u.status().state == dv::ScanState::sampling);
}

void settings_syntax() {
  rtl_acq::Config base, c;
  CHECK(rtl_acq::valid(base));
  CHECK(rtl_acq::parse("grace=5 bytes=4096 count=4", base, &c));
  CHECK(c.grace_ms == 5 && c.xfer_bytes == 4096 && c.xfer_count == 4 && c.guard_us == base.guard_us && c.metadata == base.metadata);
  CHECK(rtl_acq::parse(" metadata=0 guard=0 interval=0 ", base, &c) && c.metadata == 0 && c.guard_us == 0 && c.interval_ms == 0);
  CHECK(rtl_acq::parse("metadata=1", base, &c) && c.metadata == 1);
  const char* bad[] = {"", "grace", "grace=", "grace=x", "grace=-1", "grace=801", "bytes=1000", "bytes=65536", "count=1",
                       "count=9", "guard=1000001", "what=1", "grace=5x"};
  for (const char* text : bad) {
    rtl_acq::Config before;
    before.grace_ms = 77;
    CHECK(!rtl_acq::parse(text, base, &before) && before.grace_ms == 77);
  }
  char line[200];
  rtl_acq::print("X", base, line, sizeof(line));
  CHECK(std::string(line) == "X metadata=0 grace=0 guard=10000 bytes=32768 count=3 interval=280");

  std::vector<rtl_acq::Retune> r(101);
  std::vector<int32_t> scratch(101);
  for (int i = 0; i <= 100; ++i) {
    for (int32_t& v : r[i].us) v = -1;
    r[i].us[rtl_acq::kDrain] = (100 - i) * 10;
  }
  const rtl_acq::Spread s = rtl_acq::spread(r.data(), r.size(), rtl_acq::kDrain, scratch.data());
  CHECK(s.n == 101 && s.min == 0 && s.median == 500 && s.p95 == 950 && s.p99 == 990 && s.max == 1000);
  CHECK(rtl_acq::spread(r.data(), r.size(), rtl_acq::kTuner, scratch.data()).n == 0);
}
}  // namespace

int main() {
  gate_rules();
  radio_with_metadata();
  scanner_landing();
  settings_syntax();
  std::printf(g_failures ? "FAIL %d%c" : "ok%.0d%c", g_failures, 10);
  return g_failures ? 1 : 0;
}

// Host test of window reuse: which channels a running window serves, the channelizer at any offset, and the scanner taking a
// channel it did not have to retune for. Also prints how many hardware retunes a sweep needs with and without it.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "dv_channelizer.hpp"
#include "dv_scanner.hpp"
#include "dv_window_reuse.hpp"

namespace reuse = orcsdr::dv_reuse;
namespace dv = orcsdr::dv;

namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

struct Out { float level; double hz; };

// A carrier at tone_hz from the tuned centre, through the channelizer set to offset_hz: the level and frequency that come out.
Out run(int32_t offset_hz, double tone_hz, bool set = true) {
  dv::Channelizer ch;
  if (set) ch.set_offset(offset_hz);
  ch.reset();
  constexpr size_t kPairs = 48000;
  std::vector<uint8_t> iq(kPairs * 2);
  const double w = 2.0 * 3.14159265358979323846 * tone_hz / dv::Channelizer::kInputRate;
  for (size_t n = 0; n < kPairs; ++n) {
    iq[2 * n] = static_cast<uint8_t>(std::lround(127.5 + 60.0 * std::cos(w * static_cast<double>(n))));
    iq[2 * n + 1] = static_cast<uint8_t>(std::lround(127.5 + 60.0 * std::sin(w * static_cast<double>(n))));
  }
  std::vector<dv::Iq48> out(kPairs / 5 + 2);
  const size_t got = ch.process_cu8(iq.data(), kPairs, out.data(), out.size());
  double re = 0, im = 0, power = 0;
  for (size_t i = 100; i < got; ++i) {
    re += out[i].re * out[i - 1].re + out[i].im * out[i - 1].im;
    im += out[i].im * out[i - 1].re - out[i].re * out[i - 1].im;
    power += out[i].re * out[i].re + out[i].im * out[i].im;
  }
  return {static_cast<float>(std::sqrt(power / static_cast<double>(got - 100))),
          std::atan2(im, re) * dv::Channelizer::kOutputRate / (2.0 * 3.14159265358979323846)};
}

// Hardware retunes for a rising sweep of `count` channels, as dv_radio decides them.
unsigned retunes(uint32_t start_hz, uint32_t step_hz, unsigned count) {
  uint32_t centre = 0;
  unsigned n = 0;
  for (unsigned i = 0; i < count; ++i) {
    const uint32_t hz = start_hz + i * step_hz;
    if (reuse::fits(centre, hz)) continue;
    centre = reuse::centre_above(hz, step_hz);
    ++n;
    CHECK(reuse::fits(centre, hz));      // a new window always serves the channel that asked for it
  }
  return n;
}

std::string said;
void write(const char* s) { said = s; }
}  // namespace

int main() {
  CHECK(!reuse::fits(0, 445000000u));
  CHECK(reuse::fits(445000000u, 445012500u) && reuse::fits(445000000u, 444910000u));
  CHECK(!reuse::fits(445000000u, 445000000u) && !reuse::fits(445000000u, 445006250u));   // the DC spike
  CHECK(!reuse::fits(445000000u, 445090001u) && !reuse::fits(445000000u, 444909999u));   // outside the measured window
  for (const uint32_t step : {5000u, 6250u, 12500u, 15000u, 25000u, 100000u, 200000u, 0u})
    CHECK(reuse::fits(reuse::centre_above(445000000u, step), 445000000u));
  CHECK(reuse::centre_above(445000000u, 12500u) == 445087500u);

  const Out at60 = run(60000, 61000.0, false), same = run(60000, 61000.0);
  CHECK(std::fabs(at60.hz - 1000.0) < 5.0 && at60.level == same.level);
  for (const int32_t off : {87500, 25000, 12500, -12500, -50000, -87500}) {
    const Out on = run(off, off + 1000.0);
    CHECK(std::fabs(on.hz - 1000.0) < 5.0);
    CHECK(std::fabs(on.level - at60.level) < 0.02f * at60.level);
    CHECK(run(off, off + 25000.0).level < 0.05f * on.level);          // the next channel but one is rejected
    CHECK(run(off, -off + 1000.0).level < 0.05f * on.level);          // and so is the mirror image
  }
  {
    dv::Channelizer ch;
    ch.set_offset(-25000);
    ch.reset();
    CHECK(ch.offset_hz() == -25000);
  }

  {
    dv::Scanner sc;
    CHECK(sc.set_range(445000000u, 12500u, 8));
    sc.set_settle_ms(250);
    CHECK(sc.start(1000));
    dv::ScanInputs in;
    in.receiver_ready = true;
    dv::ScanStep step = sc.service(1000, in);
    CHECK(step.tune);
    sc.retune_result(true, 1000);
    CHECK(sc.status().state == dv::ScanState::settling);
    uint32_t t = 1000;
    for (step = {}; !step.tune && t < 20000; t += 10) step = sc.service(t, in);
    CHECK(step.tune);
    sc.retune_result(true, t, true);
    CHECK(sc.status().state == dv::ScanState::sampling);              // nothing to settle
  }

  bool on = false, judge = false;
  reuse::command(" ON", on, judge, {3}, write);
  CHECK(on && !judge && said == "RTL_DV_REUSE enabled=1 judge=0 moves=3 skips=0 blocks=0 us_avg=0 us_max=0");
  reuse::command(" JUDGE", on, judge, {4, 5, 6, 7, 8}, write);
  CHECK(on && judge && said == "RTL_DV_REUSE enabled=1 judge=1 moves=4 skips=5 blocks=6 us_avg=7 us_max=8");
  reuse::command(" STATUS", on, judge, {}, write);
  CHECK(on && judge);
  reuse::command(" MAYBE", on, judge, {}, write);
  CHECK(on && judge && said.find("ERROR") != std::string::npos);
  reuse::command(" OFF", on, judge, {}, write);
  CHECK(!on && !judge);

  for (const uint32_t step : {6250u, 12500u, 25000u}) {
    const unsigned channels = 1000000u / step;                          // 1 MHz of spectrum
    const unsigned n = retunes(445000000u, step, channels);
    std::printf("sweep 1 MHz step %u Hz: %u channels, %u hardware retunes with window reuse (%u without)\n", static_cast<unsigned>(step), channels, n, channels);
    CHECK(n * 3 < channels);
  }
  std::printf(failures ? "%d failures\n" : "ok\n", failures);
  return failures ? 1 : 0;
}

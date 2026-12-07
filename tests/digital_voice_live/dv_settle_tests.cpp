// Host test of the two retune rules: when Digital Voice uses IQ again (dv_settle.hpp) and what centre a running retune sends
// (hot_retune_lo.hpp).
#include <cstdint>
#include <cstdio>
#include <vector>

#include "dv_settle.hpp"
#include "hot_retune_lo.hpp"

namespace settle = orcsdr::dv_settle;

namespace {
int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

// The radio's gate as dv_radio uses it: arrival times of blocks, one retune; returns the arrival of the first block used.
uint32_t first_used(uint32_t tune_ms, const std::vector<uint32_t>& arrivals) {
  uint32_t previous = 0;
  for (const uint32_t t : arrivals) {
    const uint32_t before = previous;
    previous = t;
    if (t < tune_ms) continue;
    if (t - tune_ms >= settle::kFixedMs || settle::pause_ended(t, tune_ms, before)) return t;
  }
  return 0;
}
}  // namespace

int main() {
  // As measured: one old-centre block just after the request, the pause, then the new centre.
  CHECK(first_used(10000, {9940, 10008, 10303, 10371}) == 10303);
  CHECK(first_used(10000, {9940, 10017, 10241, 10309}) == 10241);
  // No old block after the request: the pause is measured from the block before it.
  CHECK(first_used(10000, {9995, 10250, 10318}) == 10250);
  // The retune is applied late: old blocks keep coming, none of them is used, and the end of the real pause is.
  CHECK(first_used(10000, {9990, 10058, 10126, 10194, 10262, 10330, 10590, 10658}) == 10590);
  // No pause at all: the fixed wait, as before.
  {
    std::vector<uint32_t> steady;
    for (uint32_t t = 9990; t < 10800; t += 68) steady.push_back(t);
    const uint32_t used = first_used(10000, steady);
    CHECK(used >= 10600 && used < 10668);
  }
  // A stream that was not running when the tune was asked for (first start): the fixed wait.
  CHECK(first_used(10000, {10400, 10468, 10536, 10604}) == 10604);
  CHECK(first_used(10000, {5000, 10400, 10468, 10604}) == 10604);
  // A short hiccup too soon after the request is not the retune's pause.
  CHECK(!settle::pause_ended(10180, 10000, 9990));
  // The millisecond clock wrapping around changes nothing.
  CHECK(settle::pause_ended(100u, 0xffffff9cu, 0xffffff9du));
  CHECK(settle::head_bytes(32768) == 4096 && settle::head_bytes(30) % 2 == 0);

  using orcsdr::radio::hot_retune_lo_hz;
  CHECK(hot_retune_lo_hz(444952500u, 5000u, true) == 444952500u);    // 445.0125 MHz, 60 kHz down: kept exact
  CHECK(hot_retune_lo_hz(444952500u, 5000u, false) == 444950000u);   // finger tuning still rounds
  CHECK(hot_retune_lo_hz(444940000u, 5000u, false) == 444940000u);
  CHECK(hot_retune_lo_hz(131550123u, 0u, false) == 131550123u);
  std::printf(failures ? "%d failures\n" : "ok\n", failures);
  return failures ? 1 : 0;
}

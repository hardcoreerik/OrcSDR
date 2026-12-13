#include "fm_deadline.hpp"
#include <cassert>
#include <cstdio>

int main() {
  orcsdr::dsp::FmDeadline m;
  auto check = [&](uint32_t rate, uint32_t expected) {
    m.observe(0, 4000, 32768, rate);
    assert(m.percent() == 0);
    m.observe(500000, 100, 32768, rate);
    m.observe(1000000, 100, 32768, rate);
    assert(m.percent() == expected && m.percent() == expected);
  };
  check(960000, 23);
  check(2400000, 58);
  check(2560000, 62);
  // Smaller block has the tighter deadline despite less processing time.
  m.observe(1100000, 2000, 12800, 2560000);
  m.observe(1400000, 3000, 32768, 2560000);
  m.observe(1600000, 9999, 0, 2560000);
  m.observe(1700000, 9999, 3, 2560000);
  m.observe(1800000, 9999, 12800, 0);
  assert(m.percent() == 62);
  m.observe(2000000, 2500, 12800, 2560000);
  assert(m.percent() == 80);
  m.observe(2500000, 2, 12800, 2560000);
  m.observe(3000000, 1, 12800, 2560000);
  assert(m.percent() == 100);
  m.observe(4500000, 10, 12800, 2560000);
  assert(m.percent() == 0);
  m.reset();
  const uint32_t start = UINT32_MAX - 700000;
  m.observe(start, UINT32_MAX, 2, 2400000);
  m.observe(start + 500000u, 1, 32768, 2400000);
  m.observe(start + 1000000u, 1, 32768, 2400000);
  assert(m.percent() == 999);
  m.reset();
  assert(m.percent() == 0);
  std::printf("PASS: FM per-block deadlines, window isolation, reset and timer wrap (%zu bytes)\n", sizeof m);
}

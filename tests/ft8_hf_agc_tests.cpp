#include "ft8_hf_agc.hpp"

#include <cstdio>

using orcsdr::ft8::HfDigitalAgc;
using A = HfDigitalAgc::Action;

int main() {
  int failures = 0;
  const auto check = [&](bool ok, int line) { if (!ok) { std::fprintf(stderr, "FAIL line %d\n", line); ++failures; } };
  HfDigitalAgc a;
  check(a.step(true, true, true, false) == A::enable, __LINE__);
  check(a.step(true, true, true, true) == A::none, __LINE__);
  check(a.step(true, true, true, false) == A::none, __LINE__);      // the user switched it off: leave it
  check(a.step(true, false, true, false) == A::none, __LINE__);     // stream restarting
  check(a.step(true, true, true, false) == A::enable, __LINE__);    // and re-applied afterwards
  check(a.step(true, true, false, true) == A::disable, __LINE__);   // a band with tuner gain: restore
  check(a.step(true, true, true, false) == A::enable, __LINE__);
  check(a.step(false, true, true, true) == A::disable, __LINE__);   // decoder stopped: restore
  check(a.step(false, true, true, false) == A::none, __LINE__);
  HfDigitalAgc b;                                                    // already on by the user's choice: never switched off
  check(b.step(true, true, true, true) == A::none, __LINE__);
  check(b.step(false, true, true, true) == A::none, __LINE__);
  if (failures != 0) return 1;
  std::puts("ft8_hf_agc_tests: PASS");
  return 0;
}

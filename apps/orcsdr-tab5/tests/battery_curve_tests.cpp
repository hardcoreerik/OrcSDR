// Host test: g++ -std=c++17 -I ui tests/battery_curve_tests.cpp -o /tmp/t && /tmp/t
#include <cstdio>
#include <cstdlib>

#include "battery_curve.hpp"

using namespace orcsdr::battery_curve;

static void check(bool ok, const char* what) {
  if (!ok) { std::printf("FAIL %s\n", what); std::exit(1); }
}

int main() {
  check(percent(0) == -1 && percent(kMissingMv - 1) == -1, "no cell");
  check(percent(kMissingMv) == 0 && percent(3300) == 0, "empty");
  check(percent(3820) == 50, "half");
  check(percent(4150) == 100 && percent(4300) == 100, "full");
  int last = -1;
  for (int mv = 0; mv < 4400; ++mv) {
    const int p = percent(mv);
    check(p >= last && p <= 100, "never falls as the voltage rises");
    last = p;
  }
  Filter f;
  check(f.add(4000) == 4000, "first reading is used as it is");
  const int sag = f.add(3930);
  check(sag < 4000 && sag > 3980, "a load dip is softened");
  int settled = 0;
  for (int i = 0; i < 100; ++i) settled = f.add(3930);
  check(settled >= 3930 && settled <= 3938, "settles at the new voltage");
  check(f.add(100) == 100, "removing the cell shows at once");
  check(f.add(3900) == 3900, "connecting it shows at once");
  std::puts("PASS battery_curve_tests");
}

#include "../apps/orcsdr-tab5/ui/ft8_rate_keeper.hpp"

#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

int main() {
  using Keeper = orcsdr::ft8::RateKeeper;
  {   // back from Settings: the decoder runs on the full-rate stream and nobody asked for the low rate
    Keeper k;
    CHECK(!k.step(true, false, false, 100));
    CHECK(!k.step(true, false, false, 1099));
    CHECK(k.step(true, false, false, 1100));
    CHECK(!k.step(true, false, false, 1101));      // asked once
    CHECK(!k.step(true, true, false, 1500));       // the request is on its way
    CHECK(!k.step(true, true, true, 3000));        // and arrived
  }
  {   // a request that was refused is repeated, slowly
    Keeper k;
    (void)k.step(true, false, false, 0);
    CHECK(k.step(true, false, false, 1000));
    CHECK(!k.step(true, false, false, 10999));
    CHECK(k.step(true, false, false, 11000));
  }
  {   // never while another screen, a stopped receiver, another owner of the rate, or a dongle without the low rate
    Keeper k;
    for (uint32_t t = 0; t < 60000; t += 500) {
      CHECK(!k.step(false, false, false, t));
      CHECK(!k.step(true, true, false, t));
      CHECK(!k.step(true, false, true, t));
    }
  }
  {   // the millisecond counter wraps
    Keeper k;
    CHECK(!k.step(true, false, false, 0xFFFFFF00u));
    CHECK(!k.step(true, false, false, 0xFFFFFFF0u));
    CHECK(k.step(true, false, false, 0xFFFFFF00u + 1000u));
  }
  std::puts("ft8_rate_keeper_tests: PASS");
}

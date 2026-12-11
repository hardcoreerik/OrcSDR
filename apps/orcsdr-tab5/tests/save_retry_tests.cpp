#include <cassert>
#include <cstdio>

#include "save_retry.hpp"

int main() {
  orcsdr::SaveRetry r;
  assert(r.due(0));
  assert(r.failed(1000));
  assert(!r.due(1000) && !r.due(60999) && r.due(61000));
  // Gives up after the last attempt, and is ready for a new request.
  for (unsigned i = 2; i < orcsdr::SaveRetry::kAttempts; ++i) assert(r.failed(i * 60000u));
  assert(!r.failed(900000u));
  assert(r.due(900001u));
  // A newer save does not wait out an older failure.
  assert(r.failed(0));
  r.reset();
  assert(r.due(1));
  // The millisecond counter wrapping does not stall the retry.
  assert(r.failed(0xFFFFFF00u));
  assert(!r.due(0xFFFFFF10u) && r.due(0xFFFFFF00u + 60000u));
  // The retry writes what was asked for, not whatever the live data has become since.
  orcsdr::PendingSave<int> save;
  int live = 7, out = 0;
  assert(!save.take(0, out));
  save.put(live);
  live = 99;  // a new scan is rebuilding the list
  assert(save.take(0, out) && out == 7);
  save.done(false, 0);
  assert(!save.take(1000, out));
  assert(save.take(60000, out) && out == 7);
  save.done(false, 60000);
  // Newer content is written at once, without waiting out the old failure.
  save.put(8);
  assert(save.take(60001, out) && out == 8);
  save.done(true, 60001);
  assert(!save.take(200000, out));
  // A request that arrives while a write is running is not lost when that write succeeds.
  save.put(1);
  assert(save.take(300000, out) && out == 1);
  save.put(2);
  save.done(true, 300000);
  assert(save.take(300001, out) && out == 2);
  assert(!save.idle());
  save.done(true, 300001);
  assert(save.idle());
  save.put(3);
  assert(!save.idle());
  std::puts("save_retry PASS");
}

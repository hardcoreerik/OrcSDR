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
  std::puts("save_retry PASS");
}

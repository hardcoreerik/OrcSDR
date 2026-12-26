#include "auto_rotate.hpp"
#include <cstdio>
#undef NDEBUG
#include <cassert>

int main() {
  using namespace orcsdr::auto_rotate;
  assert(rotation_for(0, 1) == 0 && rotation_for(0, -1) == 2);
  assert(rotation_for(1, 0) == 1 && rotation_for(-1, 0) == 3);
  assert(rotation_for(0, 0) == -1);          // flat on the bench
  assert(rotation_for(0.7f, 0.7f) == -1);    // diagonal
  Filter f;
  uint8_t out = 9;
  assert(!f.step(0, -1, 1000, 0, &out));
  assert(!f.step(0, -1, 1500, 0, &out));
  assert(f.step(0, -1, 1600, 0, &out) && out == 2);
  assert(!f.step(0, -1, 3000, 2, &out));     // already there
  assert(!f.step(1, 0, 4000, 2, &out));
  assert(!f.step(0, 0, 4300, 2, &out));      // flat resets the wait
  assert(!f.step(1, 0, 4700, 2, &out));
  std::puts("auto_rotate_tests OK");
}

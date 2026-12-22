// Host test for the compact keyboard layout.
// Build: g++ -std=c++17 -DORCSDR_KEYBOARD_HOST_TEST -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/ui/compact_keyboard.cpp apps/orcsdr-tab5/tests/compact_keyboard_tests.cpp
#include "compact_keyboard.hpp"

#include <cassert>
#include <cstdio>

using orcsdr::compact_keyboard::key_char;

int main() {
  assert(key_char(0, 0, 0) == 'q' && key_char(0, 0, 9) == 'p');
  assert(key_char(0, 1, 8) == 'l' && key_char(0, 1, 9) == 0);
  assert(key_char(0, 2, 6) == 'm' && key_char(0, 2, 7) == 0);
  assert(key_char(1, 0, 0) == 'Q');
  assert(key_char(2, 0, 9) == '0' && key_char(2, 2, 9) == ')');
  assert(key_char(3, 0, 0) == 0 && key_char(0, 3, 0) == 0 && key_char(0, 0, -1) == 0);
  // Every layer offers the same number of keys per row, so no row runs wider than 10 keys.
  for (int layer = 0; layer < 3; ++layer)
    for (int row = 0; row < 3; ++row) assert(key_char(layer, row, 10) == 0);
  std::puts("compact_keyboard_tests PASS");
  return 0;
}

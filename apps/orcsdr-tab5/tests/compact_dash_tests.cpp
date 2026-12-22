// Host test for the CoreP4X compact data page: scroll clamping and the footer's touch targets.
// Build: g++ -std=c++17 -O1 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/compact_dash_tests.cpp
#include "compact_dash.hpp"
#include "compact_home_layout.hpp"

#include <cassert>
#include <cstdio>

int main() {
  using orcsdr::compact_dash::clamp_scroll;
  assert(clamp_scroll(0, 0, 5) == 0);
  assert(clamp_scroll(3, 4, 5) == 0);    // fewer rows than the window: never scrolls
  assert(clamp_scroll(9, 12, 5) == 7);   // clamped to the last full window
  assert(clamp_scroll(2, 12, 5) == 2);
  assert(clamp_scroll(7, 12, 5) == 7);

  using namespace orcsdr::compact_layout;
  const Target expected[] = {Target::data_home, Target::data_page, Target::data_action0, Target::data_action1,
                             Target::data_action2};
  for (int i = 0; i < 5; ++i) {
    const Rect r = data_button(i);
    assert(r.inside_screen());
    assert(tap_target(Page::data, r.cx(), r.cy()) == expected[i]);
  }
  std::puts("compact_dash_tests PASS");
  return 0;
}

// A block may only carry a frequency the tuner was really on when the block arrived.
#undef NDEBUG
#include <atomic>
#include <cassert>
#include <cstdio>
#include <thread>

#include "tune_stamp.hpp"

namespace ts = orcsdr::tune_stamp;

int main() {
  assert(ts::read().center_hz == 0 && ts::read().epoch != 0);   // nothing tuned yet

  ts::end(ts::begin(), 403000000);
  const auto first = ts::read();
  assert(first.center_hz == 403000000);

  auto change = ts::begin();
  assert(ts::read().center_hz == 0);   // unknown while the command runs
  ts::end(change, 404000000);
  assert(ts::read().center_hz == 404000000);

  ts::end(ts::begin(), 403000000);     // back again: same frequency, but not the same stay
  assert(ts::read().center_hz == first.center_hz && ts::read().epoch != first.epoch);

  ts::end(ts::begin(), 0);             // a failed command leaves the frequency unknown
  assert(ts::read().center_hz == 0);

  auto a = ts::begin(), b = ts::begin();   // overlapping commands, finished in either order
  ts::end(a, 1);
  assert(ts::read().center_hz == 0);
  ts::end(b, 2);
  assert(ts::read().center_hz == 0);
  a = ts::begin(), b = ts::begin();
  ts::end(b, 2);
  ts::end(a, 1);
  assert(ts::read().center_hz == 0);
  ts::end(ts::begin(), 5);
  assert(ts::read().center_hz == 5);

  ts::detail::epoch.store(0xFFFFFFFFu);    // the counter wraps past 0
  ts::end(ts::begin(), 7);
  assert(ts::read().epoch == 1 && ts::read().center_hz == 7);

  // One task tunes, one reads. The tuner moves only inside a command; what is read must be where the tuner was both
  // before and after reading, whenever no command came between.
  std::atomic<uint32_t> tuner{7};
  std::atomic<bool> stop{false};
  std::atomic<uint32_t> named{0};
  std::thread intake([&] {
    while (!stop.load()) {
      const auto before = ts::detail::epoch.load();
      const auto stamp = ts::read();
      const uint32_t real = tuner.load();
      if (ts::detail::epoch.load() != before || stamp.center_hz == 0) continue;
      assert(stamp.center_hz == real && stamp.epoch == before);
      named.fetch_add(1);
    }
  });
  for (uint32_t i = 0; i < 200000 || named.load() < 1000; ++i) {
    const auto c = ts::begin();
    tuner.store(1000 + i % 3);
    ts::end(c, 1000 + i % 3);
  }
  stop.store(true);
  intake.join();
  std::puts("PASS tune_stamp");
}

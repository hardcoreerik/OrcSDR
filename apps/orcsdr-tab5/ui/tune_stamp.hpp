#pragma once
// Which centre frequency the receiver is really on, for the task that takes in IQ blocks. Whoever commands the tuner
// brackets the command with begin() and end(); the intake task copies read() into each block. Consumers then judge a
// block by its own stamp and never read screen state from another task.
#include <atomic>
#include <cstdint>

namespace orcsdr::tune_stamp {

struct Stamp {
  uint32_t center_hz = 0;   // 0 = unknown: a command is running, failed, or overlapped another one
  uint32_t epoch = 0;       // new for every command, so leaving a frequency and coming back is visible; never 0
};
struct Change {
  uint32_t epoch;
  bool alone;
};
namespace detail {
inline std::atomic<uint32_t> center{0}, epoch{1}, running{0};
}

inline Change begin() {
  const bool alone = detail::running.fetch_add(1) == 0;
  uint32_t next = detail::epoch.fetch_add(1) + 1;
  if (next == 0) next = detail::epoch.fetch_add(1) + 1;
  detail::center.store(0);
  return {next, alone};
}
// center_hz is what the tuner accepted, 0 when the command failed. Of two overlapping commands nobody knows which one
// the tuner obeyed last, so neither names a frequency.
inline void end(const Change& change, uint32_t center_hz) {
  detail::center.store(change.alone && detail::epoch.load() == change.epoch ? center_hz : 0);
  detail::running.fetch_sub(1);
}
inline Stamp read() {
  const uint32_t epoch = detail::epoch.load();
  const bool busy = detail::running.load() != 0;
  const uint32_t center = detail::center.load();
  const bool steady = !busy && detail::running.load() == 0 && detail::epoch.load() == epoch;
  return {steady ? center : 0, epoch ? epoch : 1};
}

}  // namespace orcsdr::tune_stamp

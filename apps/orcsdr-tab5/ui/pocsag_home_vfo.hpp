#pragma once

#include <cstdint>

namespace orcsdr::pocsag {

// UI-owned state. Keep the shortcut usable in RAM even when NVS rejects a write.
class HomeVfo {
 public:
  void load(uint32_t hz) { current_hz_ = saved_hz_ = hz; }

  void capture(uint32_t hz, uint32_t minimum_hz, uint32_t maximum_hz) {
    if (hz != 0 && hz >= minimum_hz && hz <= maximum_hz) current_hz_ = hz;
  }

  uint32_t frequency_hz() const { return current_hz_; }

  // Call once after entering the dashboard, never from the periodic redraw.
  // A failed save remains pending for the next entry; a newer capture supersedes it.
  template <typename Save>
  void save_if_changed(Save save) {
    if (current_hz_ != saved_hz_ && save(current_hz_)) saved_hz_ = current_hz_;
  }

 private:
  uint32_t current_hz_ = 0;
  uint32_t saved_hz_ = 0;
};

}  // namespace orcsdr::pocsag

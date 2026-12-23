#include "auto_rotate_device.hpp"
#include <M5Unified.h>
#include <esp_log.h>

namespace orcsdr::auto_rotate {

bool poll(uint32_t now_ms, uint8_t current, uint8_t* out) {
  static Filter filter;
  static uint32_t last_ms = 0;
  static int reported = -2;
  static bool started = false;
  if (now_ms - last_ms < 100) return false;
  last_ms = now_ms;
  if (!started) {
    started = true;
    // The sensor sits on a rail the board support powers after M5.begin(), so it may need a second start.
    const bool ok = M5.Imu.isEnabled() || M5.Imu.begin(&M5.In_I2C, M5.getBoard());
    ESP_LOGI("rotate", "COREP4X_ROTATE sensor=%s", ok ? "ready" : "missing");
  }
  float x = 0, y = 0, z = 0;
  if (!M5.Imu.isEnabled() || !M5.Imu.getAccel(&x, &y, &z)) return false;
  const int seen = rotation_for(x, y);
  if (seen != reported) {   // one line per change of orientation
    reported = seen;
    ESP_LOGI("rotate", "COREP4X_ROTATE ax=%.2f ay=%.2f az=%.2f reads=%d shown=%u", x, y, z, seen, current);
  }
  return filter.step(x, y, now_ms, current, out);
}

}  // namespace orcsdr::auto_rotate

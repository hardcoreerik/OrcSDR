#include "auto_rotate_device.hpp"
#include <M5Unified.h>
#include <esp_log.h>

namespace orcsdr::auto_rotate {

namespace {
// The sensor sits on a rail the board support powers after M5.begin(), so it may need a second start.
bool imu_ready() { return M5.Imu.isEnabled() || M5.Imu.begin(&M5.In_I2C, M5.getBoard()); }
}  // namespace

uint8_t boot_rotation(uint8_t saved_mode) {
  if (saved_mode < kAutoMode) return saved_mode;
  if (!imu_ready()) return 0;
  for (int attempt = 0; attempt < 10; ++attempt) {   // the first samples after power-up can be empty
    M5.delay(10);
    float x = 0, y = 0, z = 0;
    if (!M5.Imu.getAccel(&x, &y, &z)) continue;
    const int seen = rotation_for(x, y);
    if (seen >= 0) return static_cast<uint8_t>(seen);
  }
  return 0;   // lying flat
}

bool poll(uint32_t now_ms, uint8_t current, uint8_t* out) {
  static Filter filter;
  static uint32_t last_ms = 0;
  static int reported = -2;
  static bool started = false;
  if (now_ms - last_ms < 100) return false;
  last_ms = now_ms;
  if (!started) {
    started = true;
    const bool ok = imu_ready();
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

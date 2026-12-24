#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <lgfx/v1/Touch.hpp>

// Silead GSL3680 capacitive touch controller. It has no flash: init() loads its program over I2C (about 0.6 s).
// The program is not distributed with OrcSDR (tools/extract-gsl3680-firmware.py); without it there is no touch.
namespace orcsdr {

class TouchGsl3680 : public lgfx::ITouch {
 public:
  static constexpr int kI2cAddress = 0x40;
  static constexpr size_t kMaxPoints = 5;

  // Rows of {register, little-endian 32-bit value}, 5 bytes each. Must outlive this object.
  void set_firmware(const uint8_t* rows, size_t bytes) {
    firmware_ = rows;
    firmware_bytes_ = bytes;
  }

  bool init() override;
  void wakeup() override {}
  void sleep() override {}
  uint_fast8_t getTouchRaw(lgfx::touch_point_t* points, uint_fast8_t count) override;
  bool ready() const { return _inited; }

 private:
  bool write(uint8_t reg, const uint8_t* data, size_t size);
  bool write8(uint8_t reg, uint8_t value) { return write(reg, &value, 1); }
  bool read(uint8_t reg, uint8_t* data, size_t size);
  bool reset_core();
  bool load_firmware();

  const uint8_t* firmware_ = nullptr;
  size_t firmware_bytes_ = 0;
  uint32_t last_read_ms_ = 0;
  uint8_t count_ = 0;
  std::array<lgfx::touch_point_t, kMaxPoints> points_{};
};

}  // namespace orcsdr

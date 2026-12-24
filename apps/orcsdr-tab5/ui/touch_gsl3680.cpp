#include "touch_gsl3680.hpp"

#include <algorithm>
#include <cstring>

#include <esp_log.h>
#include <lgfx/v1/platforms/common.hpp>

#include "gsl3680_report.hpp"

namespace orcsdr {
namespace {

constexpr char kTag[] = "touch_gsl3680";
constexpr uint8_t kRegReport = 0x80;
constexpr uint8_t kRegCheck = 0xB0;  // reads 5A 5A 5A 5A while the loaded program runs
constexpr uint8_t kRegPage = 0xF0;   // one byte; every other firmware row is a 32-bit word
constexpr size_t kRowBytes = 5;
constexpr uint32_t kReadIntervalMs = 8;

}  // namespace

bool TouchGsl3680::write(uint8_t reg, const uint8_t* data, size_t size) {
  uint8_t buffer[5] = {reg};
  if (size > sizeof(buffer) - 1) return false;
  std::memcpy(buffer + 1, data, size);
  return lgfx::i2c::transactionWrite(_cfg.i2c_port, _cfg.i2c_addr, buffer, size + 1, _cfg.freq).has_value();
}

bool TouchGsl3680::read(uint8_t reg, uint8_t* data, size_t size) {
  return lgfx::i2c::transactionWriteRead(_cfg.i2c_port, _cfg.i2c_addr, &reg, 1, data, size, _cfg.freq).has_value();
}

bool TouchGsl3680::reset_core() {
  static constexpr uint8_t kZero[4] = {};
  bool ok = write8(0xE0, 0x88);
  lgfx::delay(10);
  ok &= write8(0xE4, 0x04);
  lgfx::delay(10);
  ok &= write(0xBC, kZero, sizeof(kZero));
  lgfx::delay(10);
  return ok;
}

bool TouchGsl3680::load_firmware() {
  for (size_t at = 0; at + kRowBytes <= firmware_bytes_; at += kRowBytes) {
    const uint8_t* row = firmware_ + at;
    if (!write(row[0], row + 1, row[0] == kRegPage ? 1 : 4)) return false;
  }
  return true;
}

bool TouchGsl3680::init() {
  if (_inited) return true;
  if (firmware_ == nullptr || firmware_bytes_ < kRowBytes) {
    ESP_LOGW(kTag, "built without the touch firmware: touch is off (docs/GUITION_JC8012P4A1.md)");
    return false;
  }
  if (_cfg.pin_rst >= 0) {
    lgfx::pinMode(_cfg.pin_rst, lgfx::pin_mode_t::output);
    lgfx::gpio_lo(_cfg.pin_rst);
    lgfx::delay(20);
    lgfx::gpio_hi(_cfg.pin_rst);
    lgfx::delay(20);
  }
  if (!lgfx::i2c::init(_cfg.i2c_port, _cfg.pin_sda, _cfg.pin_scl).has_value()) return false;

  bool ok = write8(0x88, 0x01);
  lgfx::delay(5);
  ok &= write8(0xE4, 0x04);
  lgfx::delay(5);
  ok &= write8(0xE0, 0x00);
  lgfx::delay(20);
  ok = ok && reset_core() && load_firmware() && write8(0xE0, 0x00);
  lgfx::delay(10);
  ok = ok && reset_core() && write8(0xE0, 0x00);
  lgfx::delay(40);
  uint8_t check[4] = {};
  ok = ok && read(kRegCheck, check, sizeof(check));
  _inited = ok && std::all_of(check, check + 4, [](uint8_t b) { return b == 0x5A; });
  if (!_inited)
    ESP_LOGE(kTag, "touch controller did not start: bus %s, check %02x %02x %02x %02x", ok ? "ok" : "failed", check[0],
             check[1], check[2], check[3]);
  return _inited;
}

uint_fast8_t TouchGsl3680::getTouchRaw(lgfx::touch_point_t* points, uint_fast8_t count) {
  if (!_inited || count == 0) return 0;
  const uint32_t now = lgfx::millis();
  if (now - last_read_ms_ >= kReadIntervalMs) {
    last_read_ms_ = now;
    uint8_t report[gsl3680::report_bytes(kMaxPoints)] = {};
    gsl3680::Contact contacts[kMaxPoints];
    count_ = read(kRegReport, report, sizeof(report))
                 ? static_cast<uint8_t>(gsl3680::decode(report, kMaxPoints, contacts)) : 0;
    for (size_t i = 0; i < count_; ++i) {
      points_[i].x = static_cast<int16_t>(contacts[i].across);
      points_[i].y = static_cast<int16_t>(contacts[i].down);
      points_[i].size = 1;
      points_[i].id = static_cast<uint16_t>(i);
    }
  }
  const uint_fast8_t n = std::min<uint_fast8_t>(count, count_);
  std::copy_n(points_.begin(), n, points);
  return n;
}

}  // namespace orcsdr

#pragma once

#include <cstddef>
#include <cstdint>

// The GSL3680's touch report (register 0x80): a contact count, three unused bytes, then 4 bytes per contact.
// Portable, header only; tests/gsl3680_report_tests.cpp.
namespace orcsdr::gsl3680 {

constexpr size_t report_bytes(size_t contacts) { return 4 + contacts * 4; }

struct Contact {
  uint16_t across = 0;  // along the panel's short side
  uint16_t down = 0;    // along its long side
};

// Decodes up to `max` contacts; returns how many. A contact with flag bits set beside its first coordinate is not a touch.
inline size_t decode(const uint8_t* report, size_t max, Contact* out) {
  const size_t reported = report[0];
  if (reported > 10) return 0;  // not a report: the controller supports 10 contacts
  size_t found = 0;
  for (size_t i = 0; i < reported && i < max; ++i) {
    const uint8_t* p = report + 4 + i * 4;
    if (p[1] & 0xF0) continue;
    out[found].across = static_cast<uint16_t>(p[0] | (p[1] & 0x0F) << 8);
    out[found].down = static_cast<uint16_t>(p[2] | (p[3] & 0x0F) << 8);
    ++found;
  }
  return found;
}

}  // namespace orcsdr::gsl3680

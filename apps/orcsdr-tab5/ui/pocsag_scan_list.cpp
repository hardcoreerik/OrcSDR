#include "pocsag_scan_list.hpp"

#include <cstring>

namespace orcsdr::pocsag_scan_list {
namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }

void skip_blanks(const char*& p, const char* end) {
  while (p < end && (*p == ' ' || *p == '\t')) ++p;
}

// A frequency: a plain integer is Hz; a number with a decimal point is MHz (up to 6 decimals, exact).
bool parse_frequency(const char*& p, const char* end, uint64_t* hz) {
  if (p >= end || !is_digit(*p)) return false;
  uint64_t integer = 0;
  unsigned integer_digits = 0;
  while (p < end && is_digit(*p)) {
    if (++integer_digits > 10) return false;
    integer = integer * 10 + static_cast<uint64_t>(*p - '0');
    ++p;
  }
  if (p < end && *p == '.') {
    ++p;
    uint64_t fraction = 0;
    unsigned digits = 0;
    while (p < end && is_digit(*p)) {
      if (++digits > 6) return false;
      fraction = fraction * 10 + static_cast<uint64_t>(*p - '0');
      ++p;
    }
    if (digits == 0) return false;
    for (unsigned i = digits; i < 6; ++i) fraction *= 10;
    *hz = integer * 1000000u + fraction;
    return true;
  }
  *hz = integer;
  return true;
}

// A step: an integer in Hz, or a number in kHz with a 'k' suffix (12.5k).
bool parse_step(const char*& p, const char* end, uint64_t* hz) {
  if (p >= end || !is_digit(*p)) return false;
  uint64_t integer = 0;
  unsigned integer_digits = 0;
  while (p < end && is_digit(*p)) {
    if (++integer_digits > 9) return false;
    integer = integer * 10 + static_cast<uint64_t>(*p - '0');
    ++p;
  }
  uint64_t fraction = 0;
  unsigned digits = 0;
  bool decimal = false;
  if (p < end && *p == '.') {
    decimal = true;
    ++p;
    while (p < end && is_digit(*p)) {
      if (++digits > 3) return false;
      fraction = fraction * 10 + static_cast<uint64_t>(*p - '0');
      ++p;
    }
    if (digits == 0) return false;
  }
  if (p < end && (*p == 'k' || *p == 'K')) {
    ++p;
    for (unsigned i = digits; i < 3; ++i) fraction *= 10;
    *hz = integer * 1000u + fraction;
    return true;
  }
  if (decimal) return false;   // 12.5 alone is ambiguous: say 12.5k or 12500
  *hz = integer;
  return true;
}

bool starts_with_nocase(const char* p, const char* end, const char* key) {
  const size_t n = std::strlen(key);
  if (static_cast<size_t>(end - p) < n) return false;
  for (size_t i = 0; i < n; ++i) {
    char a = p[i], b = key[i];
    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}

struct Writer {
  uint32_t* out;
  size_t capacity;
  uint32_t min_hz, max_hz;
  Result* result;

  // Returns false once the output is full.
  bool add(uint64_t hz) {
    if (hz < min_hz || hz > max_hz) return true;   // out of the receiver's range: handled by the caller's count
    for (size_t i = 0; i < result->count; ++i)
      if (out[i] == hz) { ++result->duplicates; return true; }
    if (result->count >= capacity) { result->full = true; return false; }
    out[result->count++] = static_cast<uint32_t>(hz);
    return true;
  }
};

}  // namespace

size_t complete_lines(const char* text, size_t length) {
  while (length > 0 && text[length - 1] != '\n') --length;
  return length;
}

Result parse(const char* text, size_t length, uint32_t* out, size_t capacity, uint32_t min_hz, uint32_t max_hz) {
  Result result;
  if (!text || !out) return result;
  Writer writer{out, capacity, min_hz, max_hz, &result};
  const char* const text_end = text + length;
  const char* line = text;
  while (line < text_end) {   // read on after the list fills: a later dwell_ms line still applies
    const char* line_end = line;
    while (line_end < text_end && *line_end != '\n') ++line_end;
    const char* end = line_end;
    for (const char* c = line; c < line_end; ++c)
      if (*c == '#' || *c == ';') { end = c; break; }
    while (end > line && (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t')) --end;
    const char* p = line;
    skip_blanks(p, end);
    line = line_end < text_end ? line_end + 1 : text_end;
    if (p >= end) continue;

    if (starts_with_nocase(p, end, "dwell_ms")) {
      p += 8;
      skip_blanks(p, end);
      if (p < end && *p == '=') {
        ++p;
        skip_blanks(p, end);
        uint64_t value = 0;
        const char* q = p;
        while (q < end && is_digit(*q) && value < 1000000u) value = value * 10 + static_cast<uint64_t>(*q++ - '0');
        if (q == end && q != p && value >= kMinDwellMs && value <= kMaxDwellMs) {
          result.dwell_ms = static_cast<uint32_t>(value);
          continue;
        }
      }
      ++result.lines_rejected;
      continue;
    }

    uint64_t first = 0;
    if (!parse_frequency(p, end, &first)) { ++result.lines_rejected; continue; }
    skip_blanks(p, end);
    if (p == end) {
      if (first < min_hz || first > max_hz) { ++result.lines_rejected; continue; }
      writer.add(first);
      continue;
    }
    if (*p != '-') { ++result.lines_rejected; continue; }
    ++p;
    skip_blanks(p, end);
    uint64_t last = 0;
    if (!parse_frequency(p, end, &last)) { ++result.lines_rejected; continue; }
    skip_blanks(p, end);
    if (p >= end || *p != '/') { ++result.lines_rejected; continue; }
    ++p;
    skip_blanks(p, end);
    uint64_t step = 0;
    if (!parse_step(p, end, &step) || step < kMinStepHz) { ++result.lines_rejected; continue; }
    skip_blanks(p, end);
    if (p != end || last < first || first < min_hz || last > max_hz) { ++result.lines_rejected; continue; }
    for (uint64_t hz = first; hz <= last; hz += step)
      if (!writer.add(hz)) break;
  }
  return result;
}

}  // namespace orcsdr::pocsag_scan_list

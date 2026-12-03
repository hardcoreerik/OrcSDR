#pragma once
// Parser for /orcsdr/pocsag_scan.cfg, the SD-editable list of frequencies the POCSAG "FIND PAGERS" scan visits.
// Pure text-to-list logic (no SD, no FreeRTOS) so it is host-testable. One entry per line; '#' or ';' starts a comment.
//
//   152007500                  a frequency in Hz (a plain integer)
//   152.0075                   a frequency in MHz (anything with a decimal point)
//   931.0125-931.9875/25k      a range: first-last/step, every step between (inclusive). Step in Hz, or kHz with a 'k'.
//   dwell_ms=6000              milliseconds on each channel, 1000 to 30000 (default 4000)
//
// A paging band such as 931 MHz has 40 channels; the range form lets one line stand for all of them. Lines that cannot
// be read are counted and skipped, never turned into a different frequency (a MHz figure typed into an Hz-only parser
// used to become 152 Hz).
#include <cstddef>
#include <cstdint>

namespace orcsdr::pocsag_scan_list {

constexpr uint32_t kDefaultDwellMs = 4000;
constexpr uint32_t kMinDwellMs = 1000;
constexpr uint32_t kMaxDwellMs = 30000;
constexpr uint32_t kMinStepHz = 1000;

struct Result {
  size_t count = 0;            // frequencies written to the output
  size_t lines_rejected = 0;   // lines that could not be read, or whose frequency is outside the receiver's range
  size_t duplicates = 0;       // frequencies already in the list
  bool full = false;           // the output filled up; later entries were not added
  uint32_t dwell_ms = kDefaultDwellMs;
};

// Fills `out` from `read(to, count)`, which may return less than asked, until `size` bytes are in or a read makes no
// progress (zero, or an error value larger than what was asked for). Returns the bytes read.
template <typename Read>
size_t read_window(char* out, size_t size, Read&& read) {
  size_t got = 0;
  while (got < size) {
    const size_t n = static_cast<size_t>(read(out + got, size - got));
    if (n == 0 || n > size - got) break;
    got += n;
  }
  return got;
}

// The length of a file cut short at a read limit, up to its last complete line: a cut line must not be parsed, since
// "152.00" of "152.0075" is a different, valid frequency.
size_t complete_lines(const char* text, size_t length);

Result parse(const char* text, size_t length, uint32_t* out, size_t capacity, uint32_t min_hz, uint32_t max_hz);

}  // namespace orcsdr::pocsag_scan_list

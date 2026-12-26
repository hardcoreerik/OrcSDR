#pragma once
// Turns the (i) page's fixed 68-character lines into paragraphs, so a narrower panel can wrap them at its own width
// in a readable font. Pure text, host-tested by tests/ft8_compact_layout_tests.cpp.
#include "ft8_info_text.hpp"

#include <cstddef>

namespace orcsdr::ft8::info {

// True when `line` opens a new paragraph: a labelled entry ("DT      how early", "GAIN: tap it", "  QUIET  nothing")
// rather than the continuation of the sentence above it.
inline bool starts_paragraph(const char* line) {
  size_t i = 0;
  while (line[i] == ' ') ++i;
  if (i >= 8) return false;   // aligned under a label's text
  if (i > 0) return true;     // an indented list entry
  size_t letters = 0;
  while (line[i] >= 'A' && line[i] <= 'Z') ++i, ++letters;
  if (letters == 2) return line[i] == ' ' && line[i + 1] == ' ';   // a two-letter label is followed by a column gap
  return letters >= 3 && (line[i] == ' ' || line[i] == ':');
}

// Copies paragraph text starting at line `first` into `out` with runs of spaces reduced to one (the column gap after
// a label becomes ": ", since columns do not survive wrapping), and returns the index
// of the line after it. An empty source line gives an empty paragraph (a gap).
inline size_t paragraph(const Page& page, size_t first, char* out, size_t size) {
  size_t n = 0, line = first;
  if (size == 0) return first + 1;
  bool label = true;   // still inside the opening capitals
  do {
    if (n != 0 && n + 1 < size) out[n++] = ' ';
    for (const char* p = page.lines[line]; *p; ++p) {
      if (*p == ' ' && (n == 0 || out[n - 1] == ' ')) continue;
      if (label && *p == ' ') {
        if (p[1] == ' ' && n + 1 < size) out[n++] = ':';
        label = false;
      } else if (*p < 'A' || *p > 'Z') {
        label = false;
      }
      if (n + 1 < size) out[n++] = *p;
    }
    ++line;
  } while (page.lines[first][0] && line < page.line_count && page.lines[line][0] && !starts_paragraph(page.lines[line]));
  out[n] = '\0';
  return line;
}

}  // namespace orcsdr::ft8::info

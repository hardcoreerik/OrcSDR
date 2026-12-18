#pragma once

#include <M5Unified.h>

#include <cstddef>

// Fonts and helpers for page text with accented characters (UTF-8, Latin-1 range). Pure-ASCII text keeps the
// stock DejaVu fonts, so nothing else on screen changes. Host render tests have no LovyanGFX font types.
#if __has_include(<lgfx/v1/lgfx_fonts.hpp>)
#include "pocsag_latin1_fonts_data.h"
#define ORCSDR_HAS_LATIN1_FONTS 1
#endif

namespace orcsdr::pocsag {

inline bool needs_latin1(const char* text) {
  for (; text && *text; ++text)
    if (static_cast<unsigned char>(*text) >= 0x80) return true;
  return false;
}

// Bytes in the UTF-8 character that starts with this byte.
inline size_t utf8_char_bytes(char lead) {
  const unsigned char b = static_cast<unsigned char>(lead);
  return b < 0xC0 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
}

// Removes a character cut in half at the end of a truncated string; returns the new length.
inline size_t trim_partial_utf8(char* text, size_t length) {
  size_t start = length;
  while (start && (static_cast<unsigned char>(text[start - 1]) & 0xC0) == 0x80) --start;
  if (start && static_cast<unsigned char>(text[start - 1]) >= 0xC0 &&
      start - 1 + utf8_char_bytes(text[start - 1]) > length)
    length = start - 1;
  text[length] = '\0';
  return length;
}

// size: 1 = DejaVu18, 2 = DejaVu24, otherwise DejaVu40.
template <class Ink>
void set_text_font(Ink& ink, int size, const char* text) {
#ifdef ORCSDR_HAS_LATIN1_FONTS
  if (needs_latin1(text)) {
    ink.setFont(size == 1 ? &PocsagLatin1_18 : size == 2 ? &PocsagLatin1_24 : &PocsagLatin1_40);
    return;
  }
#else
  (void)text;
#endif
  if (size == 1) ink.setFont(&fonts::DejaVu18);
  else if (size == 2) ink.setFont(&fonts::DejaVu24);
  else ink.setFont(&fonts::DejaVu40);
}

}  // namespace orcsdr::pocsag

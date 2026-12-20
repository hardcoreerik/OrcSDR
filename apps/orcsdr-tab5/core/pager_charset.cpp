#include "pager_charset.hpp"

namespace orcsdr::pager_charset {
namespace {

// Positions that the national variants redefine, in ASCII order.
constexpr char kPositions[] = "#$@[\\]^`{|}~";
constexpr size_t kPositionCount = sizeof(kPositions) - 1;

// Latin-1 code points; 0 keeps the ASCII character.
constexpr uint8_t kVariants[static_cast<size_t>(Charset::count)][kPositionCount] = {
    // #    $     @     [     \     ]     ^     `     {     |     }     ~
    {0},
    // NF Z 62-010 (ISO-IR-69): £ à ° ç § µ é ù è ¨
    {0xA3, 0, 0xE0, 0xB0, 0xE7, 0xA7, 0, 0xB5, 0xE9, 0xF9, 0xE8, 0xA8},
    // DIN 66003 (ISO-IR-21): § Ä Ö Ü ä ö ü ß
    {0, 0, 0xA7, 0xC4, 0xD6, 0xDC, 0, 0, 0xE4, 0xF6, 0xFC, 0xDF},
    // SEN 850200 B (ISO-IR-10): ¤ Ä Ö Å ä ö å
    {0, 0xA4, 0, 0xC4, 0xD6, 0xC5, 0, 0, 0xE4, 0xF6, 0xE5, 0},
    // NS 4551 (ISO-IR-60): Æ Ø Å æ ø å
    {0, 0, 0, 0xC6, 0xD8, 0xC5, 0, 0, 0xE6, 0xF8, 0xE5, 0},
};

constexpr const char* kNames[static_cast<size_t>(Charset::count)] = {"ASCII", "FRENCH", "GERMAN", "SWEDISH",
                                                                    "DANISH"};

char upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }

}  // namespace

const char* name(Charset charset) {
  return charset < Charset::count ? kNames[static_cast<size_t>(charset)] : kNames[0];
}

bool parse(const char* text, Charset* out) {
  if (!text || !out) return false;
  for (size_t i = 0; i < static_cast<size_t>(Charset::count); ++i) {
    size_t j = 0;
    while (kNames[i][j] && upper(text[j]) == kNames[i][j]) ++j;
    if (!kNames[i][j] && !text[j]) {
      *out = static_cast<Charset>(i);
      return true;
    }
  }
  return false;
}

size_t to_utf8(Charset charset, const char* in, size_t len, char* out, size_t cap, bool* truncated) {
  if (truncated) *truncated = false;
  if (!out || cap == 0) return 0;
  if (charset >= Charset::count) charset = Charset::ascii;
  const uint8_t* table = kVariants[static_cast<size_t>(charset)];
  size_t w = 0;
  for (size_t i = 0; in && i < len; ++i) {
    const uint8_t c = static_cast<uint8_t>(in[i]);
    uint8_t mapped = 0;
    for (size_t p = 0; p < kPositionCount; ++p)
      if (kPositions[p] == static_cast<char>(c)) mapped = table[p];
    const size_t need = mapped ? 2 : 1;
    if (w + need >= cap) {
      if (truncated) *truncated = true;
      break;
    }
    if (mapped) {
      out[w++] = static_cast<char>(0xC0 | (mapped >> 6));
      out[w++] = static_cast<char>(0x80 | (mapped & 0x3F));
    } else {
      out[w++] = static_cast<char>(c);
    }
  }
  out[w] = '\0';
  return w;
}

}  // namespace orcsdr::pager_charset

#pragma once

#include <cstddef>
#include <cstdint>

// National 7-bit character variants (ISO 646) used by paging networks. POCSAG carries 7-bit text and does not say
// which variant the sender meant, so the user chooses. Output is UTF-8 limited to Latin-1 (U+0020..U+00FF).
namespace orcsdr::pager_charset {

enum class Charset : uint8_t { ascii, french, german, swedish, danish, count };

const char* name(Charset charset);  // "ASCII", "FRENCH", "GERMAN", "SWEDISH", "DANISH"
bool parse(const char* text, Charset* out);  // case-insensitive name()

// Converts len bytes of 7-bit text. Always NUL-terminates, never splits a character; returns the bytes written and
// sets *truncated when the output was too small. Bytes outside the national positions are copied unchanged.
size_t to_utf8(Charset charset, const char* in, size_t len, char* out, size_t cap, bool* truncated = nullptr);

}  // namespace orcsdr::pager_charset

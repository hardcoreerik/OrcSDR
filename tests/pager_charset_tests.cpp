#include <cassert>
#include <cstdio>
#include <cstring>

#include "pager_charset.hpp"

using namespace orcsdr::pager_charset;

int main() {
  char out[64];
  bool cut = true;
  const char* french = "R{union {t{ @ 14h ~ \\a |";
  to_utf8(Charset::french, "d{j} @ \\a o| #5", 15, out, sizeof(out), &cut);
  assert(!cut && std::strcmp(out, "d\xC3\xA9j\xC3\xA8 \xC3\xA0 \xC3\xA7"
                                  "a o\xC3\xB9 \xC2\xA3"
                                  "5") == 0);
  to_utf8(Charset::german, "[\\]{|}~", 7, out, sizeof(out));
  assert(std::strcmp(out, "\xC3\x84\xC3\x96\xC3\x9C\xC3\xA4\xC3\xB6\xC3\xBC\xC3\x9F") == 0);
  to_utf8(Charset::swedish, "{|}", 3, out, sizeof(out));
  assert(std::strcmp(out, "\xC3\xA4\xC3\xB6\xC3\xA5") == 0);
  to_utf8(Charset::danish, "{|}", 3, out, sizeof(out));
  assert(std::strcmp(out, "\xC3\xA6\xC3\xB8\xC3\xA5") == 0);

  // ASCII changes nothing.
  assert(to_utf8(Charset::ascii, french, std::strlen(french), out, sizeof(out)) == std::strlen(french));
  assert(std::strcmp(out, french) == 0);

  // A two-byte character that does not fit is dropped whole.
  assert(to_utf8(Charset::french, "a{", 2, out, 3, &cut) == 1 && cut && std::strcmp(out, "a") == 0);

  Charset c = Charset::ascii;
  assert(parse("french", &c) && c == Charset::french);
  assert(parse("DANISH", &c) && c == Charset::danish);
  assert(!parse("FRENCHX", &c) && !parse("FREN", &c) && !parse("", &c));
  std::puts("pager charset tests passed");
  return 0;
}

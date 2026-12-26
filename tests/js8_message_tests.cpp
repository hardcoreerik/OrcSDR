// JS8 frame rendering. The first four words are frames JS8Call 2.2.0 decoded from the 40 m capture sample-40m-180s-002 (real signals). The others are
// built from the documented bit layouts (not captured), so they check this parser against the layout description, not against the air.
#include "js8_codec.hpp"
#include "js8_message.hpp"

#include <cstdio>
#include <cstring>

namespace {
using namespace orcsdr::js8;

int failures = 0;

message::Rendered run(const char* word, uint8_t flags) {
  codec::Fields f;
  f.flags = flags;
  for (size_t i = 0; i < codec::kTextChars; ++i) {
    const unsigned v = static_cast<unsigned>(std::strchr(codec::kAlphabet, word[i]) - codec::kAlphabet);
    for (size_t b = 0; b < 6; ++b) f.payload[6 * i + b] = static_cast<uint8_t>((v >> (5 - b)) & 1u);
  }
  f.kind = static_cast<uint8_t>((f.payload[0] << 2) | (f.payload[1] << 1) | f.payload[2]);
  message::Rendered r;
  message::render(f, &r);
  return r;
}

void expect(const char* word, uint8_t flags, const char* text, const char* source, bool strict) {
  const message::Rendered r = run(word, flags);
  if (r.ok && std::strcmp(r.text, text) == 0 && std::strcmp(r.source, source) == 0 && r.strict == strict) return;
  std::fprintf(stderr, "FAIL %s: ok=%d text='%s' source='%s' strict=%d, wanted '%s' '%s' %d\n", word, r.ok, r.text, r.source, r.strict, text, source, strict);
  ++failures;
}

}  // namespace

int main() {
  for (const char* word : {"VkNetpm34FqP", "UvnVIpm34Fqg", "VkMibpm34FqA", "SJUiJJm34FqM"}) {
    const message::Rendered r = run(word, 3);
    std::printf("real %s -> %s\n", word, r.text);
    if (!r.ok || !r.strict || std::strstr(r.text, "HEARTBEAT SNR") == nullptr) ++failures;
  }
  expect("2Y-pe-ukukfO", 3, "KN4CRD: @HB HEARTBEAT EM73", "KN4CRD", true);
  expect("2Y-pe-ukvkfO", 3, "KN4CRD: @ALLCALL CQ CQ CQ EM73", "KN4CRD", true);
  expect("SN5-lUt13RaQ", 3, "KN4CRD: J1Y SNR -05", "KN4CRD", true);
  expect("XpFFx+++++++", 3, "HELLO", "", false);
  expect("SN5-lUt13RaQ", 4, "[compressed text]", "", false);   // data flag: the same bits are compressed text
  expect("s+++++++++++", 0, "[compressed text]", "", false);   // first bits 11: compressed text
  // A wrong codeword a retry once published (-18 dB synthetic slot, CRC matched): it renders, but must not count as trustworthy.
  if (run("KLqwEUmJkbw0", 0).strict) ++failures;
  if (!run("2Y-pe-ukvkfO", 3).cq || run("2Y-pe-ukukfO", 3).cq) ++failures;
  char call[12];
  if (!message::unpack_callsign(262177562u, call) || std::strcmp(call, "@ALLCALL") != 0) ++failures;
  if (failures != 0) return 1;
  std::puts("js8_message_tests: PASS");
  return 0;
}

#pragma once

#include <cstddef>
#include <cstdint>

namespace orcsdr::pocsag_verifier {

constexpr uint8_t kProtoPocsag = 0x01;
constexpr uint8_t kProtoFlex = 0x02;
constexpr uint8_t kProtoErmes = 0x04;

// Names every protocol recorded for a channel (a channel accumulates them across messages): short "F+P+E" style or
// long "FLEX+POCSAG+ERMES". A single short name is "FLEX", "POC" or "ERM". Empty mask: "" short, "Untested" long.
inline const char* protocol_mask_text(uint8_t mask, bool long_names, char* out, size_t cap) {
  size_t n = 0;
  auto put = [&](const char* s) {
    for (; *s && n + 1 < cap; ++s) out[n++] = *s;
  };
  const int count = ((mask & kProtoFlex) ? 1 : 0) + ((mask & kProtoPocsag) ? 1 : 0) + ((mask & kProtoErmes) ? 1 : 0);
  bool first = true;
  auto item = [&](uint8_t bit, const char* single_short, const char* multi_short, const char* long_name) {
    if (!(mask & bit)) return;
    if (!first) put("+");
    first = false;
    put(long_names ? long_name : (count == 1 ? single_short : multi_short));
  };
  if (cap == 0) return out;
  item(kProtoFlex, "FLEX", "F", "FLEX");
  item(kProtoPocsag, "POC", "P", "POCSAG");
  item(kProtoErmes, "ERM", "E", "ERMES");
  if (count == 0 && long_names) put("Untested");
  out[n] = '\0';
  return out;
}

}  // namespace orcsdr::pocsag_verifier

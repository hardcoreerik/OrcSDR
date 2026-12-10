// Checks that a Phase II voice frame goes into the existing AMBE+2 adapter bit for bit. The frame is built here from the
// layout rule (wire bit i is bit 18*(i%4) + i/4 of the string C0 C1 C2 C3, each from its highest column down) and not from
// the adapter's own tables; then each of the 72 wire bits is flipped in turn. All data is generated.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "p25p2_mac.hpp"
extern "C" {
#include "orcsdr_vocoder.h"
extern const int golayGenerator[12];
}

using namespace orcsdr::p25p2;

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {

uint32_t code23(const uint8_t* data) {  // 12 data bits, first bit highest
  uint32_t word = 0, parity = 0;
  for (int i = 0; i < 12; ++i) {
    word = (word << 1) | data[i];
    if (data[i]) parity ^= static_cast<uint32_t>(golayGenerator[i]);
  }
  return (word << 11) | parity;
}

uint8_t parity_of(uint32_t v) { uint8_t p = 0; while (v) { p ^= v & 1u; v >>= 1; } return p; }

// 49 parameter bits to the 72 wire bits. `owner[i]` says which code word wire bit i belongs to and, for the unprotected
// ones, which parameter bit it is.
struct Owner { int word; int parameter; };
void encode(const uint8_t* parameters, uint8_t wire[9], Owner* owner) {
  uint8_t string[72];
  Owner string_owner[72];
  size_t at = 0;
  const uint32_t c0 = code23(parameters);
  const uint32_t c0_24 = (c0 << 1) | parity_of(c0);
  for (int column = 23; column >= 0; --column, ++at) { string[at] = (c0_24 >> column) & 1u; string_owner[at] = {0, -1}; }
  uint32_t pr = 0;
  for (int i = 0; i < 12; ++i) pr = (pr << 1) | parameters[i];
  pr *= 16;
  const uint32_t c1 = code23(parameters + 12);
  for (int column = 22; column >= 0; --column, ++at) {
    pr = (173 * pr + 13849) % 65536;
    string[at] = static_cast<uint8_t>(((c1 >> column) & 1u) ^ (pr >> 15));
    string_owner[at] = {1, -1};
  }
  for (int i = 0; i < 11; ++i, ++at) { string[at] = parameters[24 + i]; string_owner[at] = {2, 24 + i}; }
  for (int i = 0; i < 14; ++i, ++at) { string[at] = parameters[35 + i]; string_owner[at] = {3, 35 + i}; }
  CHECK(at == 72);
  std::memset(wire, 0, 9);
  for (size_t i = 0; i < 72; ++i) {
    const size_t from = 18 * (i % 4) + i / 4;
    wire[i / 8] = static_cast<uint8_t>(wire[i / 8] | (string[from] << (7 - i % 8)));
    owner[i] = string_owner[from];
  }
}

void test_all_wire_bits() {
  uint32_t state = 7;
  for (int round = 0; round < 64; ++round) {
    uint8_t parameters[49], wire[9], got[49];
    Owner owner[72];
    for (uint8_t& p : parameters) { state = state * 1103515245u + 12345u; p = (state >> 20) & 1u; }
    encode(parameters, wire, owner);
    int corrected = -1, total = -1;
    CHECK(orc_vocoder_ambe72_parameters(wire, ORC_PRIVACY_CLEAR, got, &corrected, &total) == 1);
    CHECK(std::memcmp(got, parameters, 49) == 0 && corrected == 0);

    for (size_t i = 0; i < 72; ++i) {
      uint8_t flipped[9];
      std::memcpy(flipped, wire, 9);
      flipped[i / 8] ^= static_cast<uint8_t>(1u << (7 - i % 8));
      CHECK(orc_vocoder_ambe72_parameters(flipped, ORC_PRIVACY_CLEAR, got, &corrected, &total) == 1);
      uint8_t expected[49];
      std::memcpy(expected, parameters, 49);
      if (owner[i].parameter >= 0) expected[owner[i].parameter] ^= 1u;
      CHECK(std::memcmp(got, expected, 49) == 0);
      // The adapter reports C0 alone as `corrected` and both protected words as `total`.
      CHECK(corrected == (owner[i].word == 0 ? 1 : 0));
      CHECK(total == (owner[i].word < 2 ? 1 : 0));
    }
  }
}

// The four frames of a 4V burst come out of the slot in order, descrambled, and synthesize 160 samples each; nothing does
// without a clear verdict.
void test_slot_to_pcm() {
  static Scrambler scrambler;
  CHECK(scrambler.set(0x12345, 0x678, 0x9AB));
  Slot slot{};
  uint8_t sent[4][9];
  const size_t start[4] = {2, 76, 172, 246};
  const size_t position = 5;
  for (int f = 0; f < 4; ++f) {
    uint8_t parameters[49];
    Owner owner[72];
    for (int i = 0; i < 49; ++i) parameters[i] = static_cast<uint8_t>((i + f * 3) % 5 == 0);
    encode(parameters, sent[f], owner);
    for (size_t i = 0; i < 72; ++i) {
      const size_t j = start[f] + i;
      const uint8_t v = static_cast<uint8_t>(((sent[f][i / 8] >> (7 - i % 8)) & 1u) ^ scrambler.mask(position, j));
      const unsigned shift = j % 2 == 0 ? 1 : 0;
      slot.dibits[20 + j / 2] = static_cast<uint8_t>((slot.dibits[20 + j / 2] & ~(1u << shift)) | (v << shift));
    }
  }
  static orc_vocoder vocoder;
  orc_vocoder_reset(&vocoder);
  for (size_t f = 0; f < 4; ++f) {
    uint8_t wire[9];
    voice_frame(slot, scrambler, position, f, wire);
    CHECK(std::memcmp(wire, sent[f], 9) == 0);
    int16_t pcm[160];
    orc_vocoder_result result{};
    CHECK(orc_vocoder_dmr(&vocoder, wire, ORC_PRIVACY_CLEAR, pcm, &result) == 1 && result.corrected == 0);
    for (int16_t& s : pcm) s = 1;
    CHECK(orc_vocoder_dmr(&vocoder, wire, ORC_PRIVACY_UNKNOWN, pcm, &result) == 0);
    for (int16_t s : pcm) CHECK(s == 0);
  }
}

}  // namespace

int main() {
  test_all_wire_bits();
  test_slot_to_pcm();
  std::printf("p25p2_voice_tests: PASS\n");
}

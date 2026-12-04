#include "p25_phase2_audio.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

using orcsdr::p25phase2::audio::Decoder;
using orcsdr::p25phase2::audio::Pcm8k;
using orcsdr::p25phase2::vch::Frame;

#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); std::abort(); \
} } while (false)

namespace {

bool silent(const Pcm8k& pcm) {
  return std::all_of(pcm.begin(), pcm.end(), [](int16_t x) { return x == 0; });
}

// Input is the last independently validated synthetic VCH fixture,
// with output bit 48 set to exercise packing through the final byte.
const Frame kFrame{{0x67, 0x40, 0x71, 0x77, 0x51, 0x56, 0x80}, 2, 1};

}  // namespace

int main() {
  Decoder decoder;
  Pcm8k pcm{};
  pcm.fill(1);
  CHECK(!decoder.process(kFrame, 21, 21, false, pcm) && silent(pcm));
  CHECK(!decoder.update_gate(21, true));
  CHECK(!decoder.process(kFrame, 20, 21, true, pcm) && silent(pcm));

  // Compare against the pinned real codec fed a bit-string directly, not a
  // shared byte unpacker. Seed mbelib's rand for deterministic comparison.
  constexpr char unwrapped[] = "0110011101000000011100010111011101010001010101101";
  static_assert(sizeof(unwrapped) == 50, "Wrong AMBE bit count");
  std::array<uint8_t, 49> bits{};
  for (std::size_t i = 0; i < bits.size(); ++i) bits[i] = static_cast<uint8_t>(unwrapped[i] - '0');
  // Exact bit-order proof against the existing AMBE72 integration used by
  // DMR: YSF's params49 API and P25 use the same mbelib quantizer ordering.
  // The published oracle word is P25 Annex H order for the kFrame payload.
  constexpr char oracle_dibits[] = "113021121132303013201300330233312223";
  static_assert(sizeof(oracle_dibits) == 37, "Wrong channel dibit count");
  std::array<uint8_t, 9> wire{};
  for (std::size_t i = 0; i < 36; ++i) {
    wire[i / 4] |= static_cast<uint8_t>((oracle_dibits[i] - '0') << (6u - 2u * (i % 4u)));
  }
  std::array<uint8_t, 49> dmr_bits{};
  int corrected = -1;
  int distance = -1;
  CHECK(orc_vocoder_ambe72_parameters(wire.data(), ORC_PRIVACY_CLEAR, dmr_bits.data(),
                                     &corrected, &distance) == 1);
  CHECK(dmr_bits == bits && corrected == 0 && distance == 0);

  orc_vocoder reference{};
  orc_vocoder_reset(&reference);
  Pcm8k expected{};
  std::srand(1);
  CHECK(orc_vocoder_params49(&reference, bits.data(), 3, expected.data()) == 1);
  CHECK(!silent(expected));
  std::srand(1);
  CHECK(decoder.process(kFrame, 21, 21, true, pcm) && pcm == expected);

  CHECK(decoder.update_gate(22, true));  // Old queued PCM must be flushed.
  CHECK(!decoder.process(kFrame, 21, 22, true, pcm) && silent(pcm));
  std::srand(1);
  CHECK(decoder.process(kFrame, 22, 22, true, pcm) && pcm == expected);
  CHECK(decoder.update_gate(22, false));
  CHECK(!decoder.update_gate(22, false));
  CHECK(!decoder.process(kFrame, 22, 22, false, pcm) && silent(pcm));

  Frame malformed = kFrame;
  malformed.ambe.back() |= 1;
  CHECK(!decoder.process(malformed, 22, 22, true, pcm) && silent(pcm));
  malformed = kFrame;
  malformed.corrected_c1 = 4;
  CHECK(!decoder.process(malformed, 22, 22, true, pcm) && silent(pcm));

  decoder.reset();
  std::srand(1);
  CHECK(decoder.process(kFrame, 22, 22, true, pcm) && pcm == expected);
}

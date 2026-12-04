// Re-uses the NXDN host suite's synthetic frame builder (same TU trick). Synthetic IQ only.
#define main nxdn_decoder_test_main
#include "../../components/orcsdr_nxdn/tests/test_decoder.cpp"
#undef main
#include <cmath>
#include <vector>
std::vector<float> dv_test_nxdn_iq48(bool nxdn96, unsigned ran) {
  std::vector<std::uint8_t> dibits;
  for(unsigned i=0;i<120;++i)dibits.insert(dibits.end(),{1,1,3,3});
  for (unsigned i = 0; i < 8; i++) {
    auto f = make_frame(static_cast<std::uint8_t>(ran));
    std::uint16_t pn = 0xe4;
    for (unsigned k = 0; k < 182; ++k) {
      auto bit = pn & 1U;
      auto fb = ((pn >> 4U) ^ pn) & 1U;
      pn = static_cast<std::uint16_t>((pn >> 1U) | (fb << 8U));
      if (k >= 38 && bit) f[10 + k] ^= 2U;
    }
    dibits.insert(dibits.end(), f.begin(), f.end());
  }
  const auto iq=shaped_nxdn_iq(nxdn96?Mode::nxdn96:Mode::nxdn48,dibits);
  std::vector<float> out;
  out.reserve(iq.size()*2);
  for(const auto& sample:iq){out.push_back(sample.re);out.push_back(sample.im);}
  return out;
}

// One or two short synthetic clear EHR calls for the call-end tests: fixed fictional tokens and the public ETSI null
// codeword as speech. First-party encoder, so this proves decoder behaviour only, not interoperability.
namespace {
using Bits = std::vector<std::uint8_t>;
void put(Bits& b, unsigned value, unsigned count) { for (unsigned i = 0; i < count; ++i) b.push_back((value >> (count - 1 - i)) & 1U); }
Bits crc_bits(const Bits& data, unsigned width, unsigned poly) {
  unsigned r = (1U << width) - 1U;
  for (auto bit : data) { const unsigned fb = ((r >> (width - 1)) ^ bit) & 1U; r = (r << 1) & ((1U << width) - 1U); if (fb) r ^= poly; }
  Bits out; put(out, r, width); return out;
}
Bits code(Bits data, unsigned period, unsigned drop, unsigned rows, unsigned cols) {   // K=5 convolutional code, puncture, interleave
  put(data, 0, 4);
  unsigned reg = 0; Bits coded, kept;
  for (auto bit : data) { reg = ((reg << 1) | bit) & 31U; coded.push_back(ref_parity(reg & 0x19U)); coded.push_back(ref_parity(reg & 0x17U)); }
  for (unsigned i = 0; i < coded.size(); ++i) if (i % period != drop) kept.push_back(coded[i]);
  Bits out(rows * cols);
  for (unsigned i = 0; i < out.size(); ++i) out[i] = kept[(i % cols) * rows + i / cols];
  return out;
}
using Message = std::array<std::uint8_t, 10>;
Bits facch1(const Message& m, bool bad_crc) {
  Bits d; for (auto byte : m) put(d, byte, 8);
  auto crc = crc_bits(d, 12, 0x80f); if (bad_crc) crc.back() ^= 1U;
  d.insert(d.end(), crc.begin(), crc.end());
  return code(d, 4, 1, 16, 9);
}
void add_frame(Bits& dibits, const Bits& body, const Bits& fragment, unsigned structure, unsigned steal, unsigned function) {
  unsigned lich = (2U << 6) | (function << 4) | (steal << 2) | 2U;
  lich |= ref_parity(lich >> 4);
  Bits s; put(s, structure, 2); put(s, 1, 6); s.insert(s.end(), fragment.begin(), fragment.end());
  const auto crc = crc_bits(s, 6, 0x27); s.insert(s.end(), crc.begin(), crc.end());
  const auto sacch = code(s, 6, 5, 12, 5);
  Bits raw;
  for (unsigned i = 0; i < 8; ++i) raw.push_back((((lich >> (7 - i)) & 1U) << 1) | 1U);
  for (const Bits* part : {&sacch, &body}) for (std::size_t i = 0; i < part->size(); i += 2) raw.push_back(((*part)[i] << 1) | (*part)[i + 1]);
  unsigned pn = 0xe4;
  for (auto& d : raw) { d ^= static_cast<std::uint8_t>((pn & 1U) << 1); pn = (pn >> 1) | (((pn ^ (pn >> 4)) & 1U) << 8); }
  Bits sync; put(sync, 0xcdf59, 20);
  for (unsigned i = 0; i < 20; i += 2) dibits.push_back((sync[i] << 1) | sync[i + 1]);
  dibits.insert(dibits.end(), raw.begin(), raw.end());
}
void add_control(Bits& dibits, const Message& m, const Bits& fragment, unsigned structure, unsigned function, bool bad_crc = false) {
  auto body = facch1(m, bad_crc); const auto copy = body; body.insert(body.end(), copy.begin(), copy.end());
  add_frame(dibits, body, fragment, structure, 0, function);
}
void add_call(Bits& dibits, bool rate96, int ending) {
  for (unsigned i = 0; i < (rate96 ? 48U : 24U); ++i) dibits.insert(dibits.end(), {1, 1, 3, 3});
  const std::uint8_t option = rate96 ? 2 : 0;
  const Message call{1, 0, static_cast<std::uint8_t>(0x20 | option), 0, 1, 0, 2, 0, 0, 0};
  Bits message; for (unsigned i = 0; i < 9; ++i) put(message, call[i], 8);
  auto fragment = [&](unsigned part) { return Bits(message.begin() + 18 * part, message.begin() + 18 * (part + 1)); };
  const Bits none(18, 0);
  for (unsigned i = 0; i < (rate96 ? 4U : 3U); ++i) add_control(dibits, call, none, 0, 0);
  static const std::uint8_t null_word[9] = {0xac, 0xaa, 0x40, 0x20, 0x00, 0x44, 0x40, 0x80, 0x80};
  Bits voice; for (unsigned w = 0; w < 4; ++w) for (auto byte : null_word) put(voice, byte, 8);
  for (unsigned group = 0; group < 16; ++group) {          // 64 words
    if (rate96) {
      add_control(dibits, call, fragment((group * 2) % 4), 3 - (group * 2) % 4, 2);
      add_frame(dibits, voice, fragment((group * 2 + 1) % 4), 3 - (group * 2 + 1) % 4, 3, 2);
    } else {
      add_frame(dibits, voice, fragment(group % 4), 3 - group % 4, 3, 2);
    }
  }
  if (rate96) add_control(dibits, call, fragment(0), 3, 2);
  Message release{8, 0, 0x20, 0, 1, 0, 2, 0, 0, 0};
  if (ending == 1) release[4] = 9;                          // a release naming somebody else
  if (ending == 2) add_control(dibits, release, none, 0, 0, true);                 // damaged closing frame
  else if (ending == 3) { Message locked = call; locked[7] = 0x40; add_control(dibits, locked, none, 0, 0); }
  else add_control(dibits, release, none, 0, 0);
}
}  // namespace

// ending: 0 matching release, 1 mismatching release, 2 damaged release, 3 protected call message instead of release.
// then: 0 nothing, 1 a second clear call, 2 a protected call header.
std::vector<float> dv_test_nxdn_call_iq48(bool nxdn96, int ending, int then) {
  Bits dibits;
  add_call(dibits, nxdn96, ending);
  if (then == 1) add_call(dibits, nxdn96, 0);
  if (then == 2) {
    for (unsigned i = 0; i < 24; ++i) dibits.insert(dibits.end(), {1, 1, 3, 3});
    const Message locked{1, 0, static_cast<std::uint8_t>(0x20 | (nxdn96 ? 2 : 0)), 0, 3, 0, 4, 0x40, 0, 0};
    for (unsigned i = 0; i < 4; ++i) add_control(dibits, locked, Bits(18, 0), 0, 0);
  }
  const auto iq = shaped_nxdn_iq(nxdn96 ? Mode::nxdn96 : Mode::nxdn48, dibits);
  std::vector<float> out;
  out.reserve(iq.size() * 2);
  for (const auto& sample : iq) { out.push_back(sample.re); out.push_back(sample.im); }
  return out;
}

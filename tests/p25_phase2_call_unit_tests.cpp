#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "p25_phase2_cycle.hpp"

namespace {
using namespace orcsdr::p25phase2;
using call::BurstContext;
using call::ClearCallGate;
using call::State;
using payload::DibitBurst;

#define CHECK(expr) do { if (!(expr)) { \
  std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); std::exit(1); \
} } while (false)

constexpr payload::ScramblerIdentity kSystem{0xbee12, 0x345, 0x678};
constexpr call::Binding kBinding{1, kSystem, 0x123451, 0x2411, 0};
constexpr std::array<uint8_t, 29> kGenerator{
  01,026,055,065,012,051,067,043,012,026,035,027,015,075,055,
  042,067,050,045,056,061,042,051,011,053,007,024,013,034
};

uint8_t fixture_gf(uint8_t a, uint8_t b) {
  if (a == 0 || b == 0) return 0;
  std::array<uint8_t, 63> exps{};
  std::array<unsigned, 64> logs{};
  uint8_t p = 1;
  for (unsigned i = 0; i < exps.size(); ++i) {
    exps[i] = p;
    logs[p] = i;
    p = p >= 32 ? static_cast<uint8_t>((p << 1) ^ 67) : static_cast<uint8_t>(p << 1);
  }
  return exps[(logs[a] + logs[b]) % 63];
}

template <std::size_t Data>
auto fixture_rs(const std::array<uint8_t, Data>& src) {
  // Independently compute an encoder parity vector with a GF log/exp table
  // and the published BBAC-A Annex D polynomial, not the receiver's GF.
  std::array<uint8_t, Data + 28> code{};
  for (auto data : src) {
    const uint8_t feedback = data ^ code[Data];
    for (std::size_t k = 0; k < 27; ++k) {
      code[Data + k] = code[Data + k + 1] ^ fixture_gf(feedback, kGenerator[k + 1]);
    }
    code.back() = fixture_gf(feedback, kGenerator.back());
  }
  for (std::size_t i = 0; i < src.size(); ++i) code[i] = src[i];
  return code;
}

void put_duid(DibitBurst& burst, uint8_t v) {
  // TIA-102.BBAC-A Table 12: four basis codewords.
  constexpr std::array<uint8_t, 4> gen{0x17, 0x2e, 0x4b, 0x8d};
  uint8_t code = 0;
  for (unsigned i = 0; i < 4; ++i) if ((v >> i) & 1u) code ^= gen[i];
  burst[20] = code >> 6u;
  burst[57] = (code >> 4u) & 3u;
  burst[142] = (code >> 2u) & 3u;
  burst[179] = code & 3u;
}

void whiten(DibitBurst& b, uint8_t position, uint8_t kind) {
  // Independent bit-indexed PN44 from BBAC-1 Eq. 4; do not use RX function.
  std::array<uint8_t, 4320> pn{};
  for (unsigned i = 0; i < 44; ++i) pn[i] = (0xbee12345678ull >> (43 - i)) & 1u;
  for (std::size_t i = 0; i + 44 < pn.size(); ++i) {
    pn[i + 44] = pn[i] ^ pn[i+10] ^ pn[i+24] ^ pn[i+29] ^ pn[i+35] ^ pn[i+40];
  }
  for (std::size_t i = 21; i < 179; ++i) {
    if (i == 57 || i == 142 || (kind == 9 && i >= 89 && i < 110)) continue;
    const std::size_t n = 360u * position + 2u * (i - 10u);
    b[i] ^= static_cast<uint8_t>((pn[n] << 1u) | pn[n+1u]);
  }
}

template <std::size_t Octets>
DibitBurst control(uint8_t duid, uint8_t pos, uint8_t op, uint8_t algid = 0x80,
                   uint32_t source = kBinding.source, uint8_t offset = 0,
                   uint16_t color = 0x678, bool nested = false) {
  std::array<uint8_t, Octets> mac{};
  mac[0] = static_cast<uint8_t>((op << 5u) | (offset << 2u));
  if (op == 2) {
    mac[1] = static_cast<uint8_t>(color >> 8u);
    mac[2] = static_cast<uint8_t>(color);
  }
  if (op == 1) mac[10] = algid;
  if (op == 1 || op == 2) {
    mac[13] = static_cast<uint8_t>(source >> 16u);
    mac[14] = static_cast<uint8_t>(source >> 8u);
    mac[15] = static_cast<uint8_t>(source);
    mac[16] = static_cast<uint8_t>(kBinding.group >> 8u);
    mac[17] = static_cast<uint8_t>(kBinding.group);
  }
  if (nested) mac.back() = 1;

  // Direct binary long division independent of the receive shift register.
  std::array<uint8_t, Octets * 8 + 12> original{}, residue{};
  for (std::size_t i = 0; i < Octets * 8; ++i) original[i] = (mac[i/8] >> (7-i%8)) & 1u;
  residue = original;
  for (std::size_t i = 0; i < Octets * 8; ++i) {
    if (residue[i]) for (unsigned d : {12,11,7,4,2,1,0}) residue[i + 12 - d] ^= 1u;
  }
  for (std::size_t i = Octets * 8; i < original.size(); ++i) original[i] = residue[i] ^ 1u;
  std::array<uint8_t, (Octets * 8 + 12) / 6> data{};
  for (std::size_t i = 0; i < original.size(); ++i) {
    data[i/6] = static_cast<uint8_t>((data[i/6] << 1u) | original[i]);
  }
  const auto code = fixture_rs(data);
  DibitBurst out{};
  std::size_t n = 0;
  for (std::size_t i = 21; i < 179; ++i) {
    if (i == 57 || i == 142 || (Octets == 18 && i >= 89 && i < 110)) continue;
    out[i] = static_cast<uint8_t>((code[n/3] >> (4-2*(n%3))) & 3u);
    ++n;
  }
  CHECK(n == (Octets == 18 ? 135u : 156u));
  if (duid == 9 || duid == 3) whiten(out, pos, duid);
  put_duid(out, duid);
  return out;
}

DibitBurst voice(uint8_t pos, unsigned part, uint8_t algid = 0x80) {
  std::array<uint8_t, 16> ess{};
  ess[0] = algid >> 2u;
  ess[1] = static_cast<uint8_t>((algid & 3u) << 4u);
  const auto code = fixture_rs(ess);
  DibitBurst out{};
  const uint8_t kind = part == 4 ? 6 : 0;
  std::size_t n = 12 * part;
  for (std::size_t i = 94; i < (part == 4 ? 179u : 106u); ++i) {
    if (i == 142) continue;
    out[i] = static_cast<uint8_t>((code[n/3] >> (4-2*(n%3))) & 3u);
    ++n;
  }
  whiten(out, pos, kind);
  put_duid(out, kind);
  return out;
}

BurstContext ctx(uint64_t ordinal, uint8_t duid) {
  return {1, ordinal, static_cast<uint8_t>(ordinal % 12), 0, duid};
}

void start(ClearCallGate& gate) {
  CHECK(gate.bind(kBinding));
  CHECK(gate.observe(ctx(8, 15), control<18>(15, 8, 1)).state == State::awaiting_ess);
  CHECK(gate.observe(ctx(11, 3), control<21>(3, 11, 4)).state == State::awaiting_ess);
}

void first_four(ClearCallGate& gate, uint8_t algid = 0x80) {
  for (unsigned i = 0; i < 4; ++i) {
    auto e = gate.observe(ctx(12 + 2*i, 0), voice(static_cast<uint8_t>(2*i), i, algid));
    CHECK(e.state == State::awaiting_ess);
    CHECK(e.voice_ordinals[0] == 0);
  }
}

void test_clear_end() {
  ClearCallGate gate;
  start(gate);
  first_four(gate);
  const auto result = gate.observe(ctx(20, 6), voice(8, 4));
  const std::array<uint64_t, 5> expected{12, 14, 16, 18, 20};
  CHECK(result.state == State::verified_clear_cycle);
  CHECK(result.voice_ordinals == expected);
  CHECK(gate.observe(ctx(23, 12), control<21>(12, 11, 4)).state == State::awaiting_ess);
  CHECK(gate.observe(ctx(24, 15), control<18>(15, 0, 2)).state == State::ended);
  CHECK(gate.observe(ctx(26, 0), voice(2, 0)).state == State::idle);
}

void test_fail_closed() {
  {
    ClearCallGate g;
    CHECK(g.bind(kBinding));
    CHECK(g.observe(ctx(8, 15), control<18>(15, 8, 1, 0x81)).state == State::not_clear);
    CHECK(g.observe(ctx(11, 12), control<21>(12, 11, 4)).state == State::idle);
    CHECK(g.observe(ctx(12, 0), voice(0, 0)).state == State::idle);
  }
  {
    ClearCallGate g; start(g);
    auto bad_duid = voice(0, 0);
    bad_duid[20] ^= 1;
    CHECK(g.observe(ctx(12, 0), bad_duid).state == State::sequence_invalid);
  }
  {
    ClearCallGate g; start(g); first_four(g, 0x84);
    CHECK(g.observe(ctx(20, 6), voice(8, 4, 0x84)).state == State::not_clear);
  }
  {
    ClearCallGate g; start(g); first_four(g);
    auto b = voice(8, 4); b[99] ^= 1;
    CHECK(g.observe(ctx(20, 6), b).state == State::ess_invalid);
  }
  {
    ClearCallGate g; start(g);
    CHECK(g.observe(ctx(12, 6), voice(0, 4)).state == State::sequence_invalid);
  }
  {
    ClearCallGate g; start(g);
    CHECK(g.observe(ctx(14, 0), voice(2, 0)).state == State::discontinuity);
    CHECK(!g.bind(kBinding));
    auto binding = kBinding; ++binding.epoch;
    CHECK(g.bind(binding));
    CHECK(g.observe(ctx(14, 0), voice(2, 0)).state == State::discontinuity);
  }
  {
    ClearCallGate g; start(g);
    auto wrong = ctx(12, 0); wrong.logical_channel = 1;
    CHECK(g.observe(wrong, voice(0, 0)).state == State::discontinuity);
  }
  {
    ClearCallGate g; start(g); first_four(g);
    CHECK(g.observe(ctx(20, 6), voice(8, 4)).state == State::verified_clear_cycle);
    CHECK(g.observe(ctx(23, 3), control<21>(3, 11, 4, 0, 0, 0, 0, true)).state ==
          State::control_invalid);
    CHECK(g.observe(ctx(24, 0), voice(0, 0)).state == State::idle);
  }
  {
    ClearCallGate g; start(g);
    auto b = control<18>(15, 0, 1); b[22] ^= 2;
    CHECK(g.observe(ctx(12, 15), b).state == State::control_invalid);
    CHECK(g.observe(ctx(14, 0), voice(2, 0)).state == State::idle);
  }
  {
    ClearCallGate g; start(g);
    CHECK(g.observe(ctx(12, 15), control<18>(15, 0, 1, 0x80, 123u)).state ==
          State::mismatched);
  }
  {
    ClearCallGate g; start(g);
    CHECK(g.observe(ctx(12, 15), control<18>(15, 0, 2, 0, 123u)).state ==
          State::mismatched);
  }
  {
    ClearCallGate g; start(g);
    CHECK(g.observe(ctx(12, 15), control<18>(15, 0, 2, 0, kBinding.source, 0, 0x123)).state ==
          State::mismatched);
  }
  {
    ClearCallGate g; start(g);
    g.loss();
    CHECK(g.observe(ctx(12, 0), voice(0, 0)).state == State::discontinuity);
  }
  {
    ClearCallGate g; CHECK(g.bind(kBinding));
    CHECK(g.observe(ctx(8, 15), control<18>(15, 8, 1, 0x80, kBinding.source, 1)).state ==
          State::awaiting_ess);
    CHECK(g.observe(ctx(11, 12), control<21>(12, 11, 4)).state == State::awaiting_ess);
    // Offset=1 skips this first non-SACCH voice burst. It is not publishable.
    CHECK(g.observe(ctx(12, 6), voice(0, 4)).state == State::awaiting_ess);
    for (unsigned i=0; i<4; ++i) {
      CHECK(g.observe(ctx(14 + 2*i, 0), voice(static_cast<uint8_t>(2+2*i), i)).state ==
            State::awaiting_ess);
    }
    CHECK(g.observe(ctx(23, 3), control<21>(3, 11, 4)).state == State::awaiting_ess);
    CHECK(g.observe(ctx(24, 6), voice(0, 4)).state == State::verified_clear_cycle);
  }
}
void test_release_only_matching_cycle() {
  constexpr char kWord[] = "120032020302020102001010303030300020";
  constexpr vch::Ambe49 kExpected{0x20, 0x0e, 0x70, 0, 0x12, 0, 0};
  constexpr std::array<unsigned, 4> kOffsets{21, 58, 106, 143};
  for (bool encrypted : {false, true}) {
    for (bool gap : {false, true}) {
      CycleReceiver receiver;
      CHECK(receiver.bind(kBinding));
      ClearVoiceCycle output{};
      unsigned releases = 0;
      for (uint64_t ord = 8; ord <= 20; ++ord) {
        if (gap && ord == 15) continue;  // A missing *other-slot* burst also closes.
        ::p25::phase2::Burst b;
        b.index = static_cast<uint8_t>(ord % 12);
        b.lch = call::detail::lch_for(b.index);
        if (ord == 8) b.dibits = control<18>(15, 8, 1);
        if (ord == 11) b.dibits = control<21>(3, 11, 4);
        if (b.lch == 0 && ord >= 12) {
          const uint8_t part = static_cast<uint8_t>((ord - 12) / 2);
          const uint8_t duid = part == 4 ? 6 : 0;
          b.dibits = voice(b.index, part, encrypted ? 0x84 : 0x80);
          whiten(b.dibits, b.index, duid);
          for (unsigned j = 0; j < (part == 4 ? 2u : 4u); ++j) {
            for (unsigned i = 0; i < 36; ++i) b.dibits[kOffsets[j] + i] = kWord[i] - '0';
          }
          whiten(b.dibits, b.index, duid);
        }
        if (receiver.observe(b, output) != CycleReceiver::Result::clear_cycle) continue;
        CHECK(!gap && !encrypted && ord == 20);
        ++releases;
        for (const auto& word : output.frames) CHECK(word.ambe == kExpected);
      }
      CHECK(releases == (!encrypted && !gap ? 1u : 0u));
    }
  }
}
// Optional raw aligned-dibit replay of the independent speech generator's
// PTT/voice/ESS/END fixture, with verified SACCH MAC_ACTIVE in slots 10/11.
void test_external_speech(const char* filename) {
  std::ifstream file(filename, std::ios::binary);
  CHECK(file.good());
  std::array<ClearCallGate, 2> gates{};
  CHECK(gates[0].bind(kBinding));
  CHECK(gates[1].bind({1, kSystem, 0x123452, 0x2422, 1}));
  constexpr std::array<uint64_t, 5> expected_final{44, 45, 56, 57, 68};
  constexpr std::array<uint64_t, 2> expected_ends{61, 72};
  DibitBurst in{};
  std::size_t releases = 0;
  std::size_t ends = 0;
  uint64_t ord = 0;
  while (file.read(reinterpret_cast<char*>(in.data()), in.size())) {
    const auto pos = static_cast<uint8_t>(ord % 12);
    const auto lch = static_cast<uint8_t>((pos % 2) ^ (pos >= 10 ? 1 : 0));
    const auto duid = static_cast<uint8_t>((in[20] << 2u) | in[57]);
    const auto result = gates[lch].observe({1, ord, pos, lch, duid}, in);
    if (result.state == State::verified_clear_cycle) {
      CHECK(releases < expected_final.size());
      CHECK(ord == expected_final[releases++]);
      for (std::size_t i = 0; i < 5; ++i) CHECK(result.voice_ordinals[i] == ord - 8 + 2 * i);
    }
    if (result.state == State::ended) {
      CHECK(ends < expected_ends.size());
      CHECK(ord == expected_ends[ends++]);
    }
    ++ord;
  }
  CHECK(file.gcount() == 0 && ord == 108);
  CHECK(releases == expected_final.size());
  CHECK(ends == expected_ends.size());
  std::puts("Independent speech replay: 5 complete clear ESS cycles; 2 matching ends");
}
}  // namespace

int main(int argc, char** argv) {
  test_clear_end();
  test_fail_closed();
  test_release_only_matching_cycle();
  if (argc == 2) test_external_speech(argv[1]);
  std::puts("P25 Phase II clear-call gate: all checks passed");
}

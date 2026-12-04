#include "p25_phase2_framing.hpp"

#include <array>
#include <cstdlib>
#include <iostream>
#include <vector>

using namespace p25::phase2;

#define CHECK(expr) do { if (!(expr)) { \
  std::cerr << "line " << __LINE__ << ": " #expr "\n"; std::abort(); \
} } while (false)

namespace {
constexpr uint64_t kS = 0x575D57F7FFULL;
// TIA-102.BBAC-A §5.5 Fig. 19/21 and Table 15 hand-calculated vectors,
// in Fig. 20 order for VCH, FR=0 and ultraframe count 0.
constexpr std::array<uint64_t, 12> kHeaders{
    0x184229D461ULL, 0x1442F705EFULL, kS, kS,
    0x1146A44F13ULL, 0x1D467A9E9DULL, kS, kS,
    0x1A4A2E239EULL, 0x164AF0F210ULL, kS, kS};
constexpr std::array<uint8_t, 12> kLch{0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 0};

void send(Framer& f, std::vector<Burst>& v, uint8_t d) {
  Burst b;
  if (f.push(d, b)) v.push_back(b);
}

void window(Framer& f, std::vector<Burst>& v, uint64_t header,
            uint8_t payload = 0, unsigned payload_count = 160) {
  for (int shift = 38; shift >= 0; shift -= 2)
    send(f, v, static_cast<uint8_t>((header >> shift) & 3));
  for (unsigned i = 0; i < payload_count; ++i) send(f, v, payload);
}
}  // namespace

int main() {
  CHECK(decode_isch(kS).kind == IschKind::Sync);
  CHECK(decode_isch(kS ^ 3).bit_errors == 2);
  CHECK(decode_isch(kS ^ 7).kind == IschKind::Invalid);
  const auto f = decode_isch(0x14B3A28B47ULL ^ 0x100000001ULL);  // I-ISCH 0x027
  CHECK(f.kind == IschKind::Information && f.index == 1 && f.lch == 1 &&
        f.lch_type == 0 && f.lch_flag && f.ultraframe == 3 && f.bit_errors == 2);
  const auto lcch = decode_isch(0xB0D4B90CA3ULL);  // I-ISCH 0x184
  CHECK(lcch.kind == IschKind::Information && lcch.lch_type == 3 && lcch.lch_flag);
  CHECK(decode_isch(0x134EA3B8ECULL).kind == IschKind::Invalid);  // location 3
  CHECK(decode_isch(0x084D62C339ULL).kind == IschKind::Invalid);  // channel 2
  CHECK(decode_isch(0x9054E7E2B6ULL).kind == IschKind::Invalid);  // LCH type 2
  CHECK(decode_isch(0x38C2773A74ULL).kind == IschKind::Invalid);  // DCH with flag set
  CHECK(decode_isch(kS | (1ULL << 40)).kind == IschKind::Invalid);

  Framer receiver;
  std::vector<Burst> out;
  for (unsigned n = 0; n < 23; ++n) send(receiver, out, 2);
  for (unsigned n = 0; n < 7; ++n) window(receiver, out, kS);
  CHECK(!receiver.locked() && out.empty());  // sync is not slot evidence
  receiver.reset();
  for (unsigned n = 0; n < 23; ++n) send(receiver, out, 2);
  window(receiver, out, kS);  // previous superframe position 11
  CHECK(!receiver.locked() && out.empty());
  for (uint8_t i = 0; i < 12; ++i)
    window(receiver, out, kHeaders[i], static_cast<uint8_t>(i % 4));
  CHECK(receiver.locked() && out.size() == 11);
  window(receiver, out, kHeaders[0]);
  CHECK(out.size() == 12);
  for (uint8_t i = 0; i < 12; ++i) {
    CHECK(out[i].index == i && out[i].slot == i % 2 && out[i].lch == kLch[i]);
    CHECK(out[i].isch.kind == (kHeaders[i] == kS ? IschKind::Sync : IschKind::Information));
    for (unsigned j = 0; j < 20; ++j)
      CHECK(out[i].dibits[j] == ((kHeaders[i] >> (38 - 2*j)) & 3));
    for (unsigned j = 20; j < out[i].dibits.size(); ++j)
      CHECK(out[i].dibits[j] == i % 4);
  }

  for (unsigned n_symbols : {159u, 161u}) {
    receiver.reset();
    out.clear();
    window(receiver, out, kS);
    window(receiver, out, kHeaders[0], 0, n_symbols);
    window(receiver, out, kHeaders[1]);
    CHECK(!receiver.locked() && out.empty());  // never ship slipped payload
    window(receiver, out, kS);  // position 3
    window(receiver, out, kHeaders[4]);
    window(receiver, out, kHeaders[5]);
    CHECK(receiver.locked() && out.size() == 1 && out[0].index == 4);
  }

  receiver.reset();
  out.clear();
  window(receiver, out, kS);
  window(receiver, out, kHeaders[1]);  // I index 1 cannot follow S
  CHECK(!receiver.locked() && out.empty());
  window(receiver, out, kS);
  window(receiver, out, kHeaders[4]);
  window(receiver, out, kHeaders[9]);  // valid FEC, contradictory index
  CHECK(!receiver.locked() && out.empty());

  receiver.reset();
  out.clear();
  window(receiver, out, kS);
  window(receiver, out, kHeaders[8]);
  CHECK(receiver.locked());
  send(receiver, out, 0xFF);  // explicit invalid dibit destroys pending alignment
  window(receiver, out, kHeaders[9]);
  CHECK(!receiver.locked() && out.empty());
  std::cout << "P25 Phase II framing checks passed\n";
}

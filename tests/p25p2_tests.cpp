// Host tests for the Phase II message layer and call gate. Every signal here is generated; no recording is used.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "p25p2_call.hpp"

using namespace orcsdr::p25p2;

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {

constexpr uint32_t kWacn = 0x12345;
constexpr uint16_t kSystem = 0x678, kNac = 0x9AB;
uint32_t random_state = 99;
uint32_t random_value() { random_state = random_state * 1103515245u + 12345u; return random_state >> 16; }

// ---- an encoder independent of the decoder: polynomial division over GF(64) ----
uint8_t gf_mul(uint8_t a, uint8_t b) {
  uint8_t r = 0;
  while (b) {
    if (b & 1u) r ^= a;
    a = static_cast<uint8_t>(a << 1);
    if (a & 0x40u) a ^= 0x43u;
    b >>= 1;
  }
  return r;
}
void rs_encode(uint8_t* word) {  // word[0..34] information, word[35..62] receives parity
  uint8_t generator[29] = {1};
  uint8_t root = 1;
  for (int i = 1; i <= 28; ++i) {
    root = gf_mul(root, 2);
    for (int j = i; j > 0; --j) generator[j] ^= gf_mul(generator[j - 1], root);
  }
  uint8_t remainder[28] = {};
  for (int i = 0; i < 35; ++i) {
    const uint8_t factor = word[i] ^ remainder[0];
    std::memmove(remainder, remainder + 1, 27);
    remainder[27] = 0;
    for (int j = 0; j < 28; ++j) remainder[j] ^= gf_mul(factor, generator[j + 1]);
  }
  std::memcpy(word + 35, remainder, 28);
}

void put_bit(Slot& s, size_t j, uint8_t v) {
  const unsigned shift = j % 2 == 0 ? 1 : 0;
  uint8_t& d = s.dibits[20 + j / 2];
  d = static_cast<uint8_t>((d & ~(1u << shift)) | (v << shift));
}

Slot blank_slot(uint8_t duid, uint32_t index) {
  Slot s{};
  for (size_t i = 0; i < kSlotDibits; ++i) {
    s.dibits[i] = static_cast<uint8_t>(random_value() & 3u);
    s.soft_high[i] = s.soft_low[i] = 200;
  }
  s.duid = duid;
  s.duid_valid = true;
  s.start_symbol = 1000 + index * 180;
  return s;
}

// A FACCH or SACCH slot carrying `mac` (18 or 21 bytes), scrambled for `position` unless position is negative.
Slot acch_slot(AcchKind kind, const uint8_t* mac, int position, uint32_t index, const Scrambler& scrambler) {
  const bool facch = kind == AcchKind::facch;
  Slot s = blank_slot(static_cast<uint8_t>(position < 0 ? (facch ? 15 : 12) : (facch ? 9 : 3)), index);
  const size_t data_bits = facch ? 144 : 168;
  uint8_t bits[180] = {};
  for (size_t i = 0; i < data_bits; ++i) bits[i] = static_cast<uint8_t>((mac[i / 8] >> (7 - i % 8)) & 1u);
  const uint16_t crc = mac_crc(bits, data_bits, 12);
  for (size_t i = 0; i < 12; ++i) bits[data_bits + i] = static_cast<uint8_t>((crc >> (11 - i)) & 1u);
  uint8_t word[63] = {};
  const int first = facch ? 9 : 5, received = facch ? 45 : 52;
  for (size_t i = 0; i < data_bits + 12; ++i) word[first + i / 6] = static_cast<uint8_t>((word[first + i / 6] << 1) | bits[i]);
  rs_encode(word);
  static const int kFacch[][2] = {{2, 74}, {76, 138}, {180, 244}, {246, 318}};
  static const int kSacch[][2] = {{2, 74}, {76, 244}, {246, 318}};
  int bit = 0;
  for (int r = 0; r < (facch ? 4 : 3); ++r) {
    const int* range = facch ? kFacch[r] : kSacch[r];
    for (int j = range[0]; j < range[1]; ++j, ++bit) {
      uint8_t v = static_cast<uint8_t>((word[first + bit / 6] >> (5 - bit % 6)) & 1u);
      if (position >= 0) v ^= scrambler.mask(static_cast<size_t>(position), static_cast<size_t>(j));
      put_bit(s, static_cast<size_t>(j), v);
    }
  }
  CHECK(bit == received * 6);
  return s;
}

// A 4V or 2V of one voice group; `sync_word` is the group's encoded encryption sync (indexes 19..62).
Slot voice_slot(bool four, int part, const uint8_t* sync_word, int position, uint32_t index, const Scrambler& scrambler) {
  Slot s = blank_slot(four ? 0 : 6, index);
  auto put = [&](size_t j, uint8_t v) { put_bit(s, j, static_cast<uint8_t>(v ^ scrambler.mask(static_cast<size_t>(position), j))); };
  if (four) {
    for (size_t i = 0; i < 24; ++i) {
      const size_t at = static_cast<size_t>(part) * 24 + i;
      put(148 + i, static_cast<uint8_t>((sync_word[19 + at / 6] >> (5 - at % 6)) & 1u));
    }
  } else {
    size_t bit = 0;
    for (size_t j = 148; j < 318; ++j) {
      if (j == 244 || j == 245) continue;
      put(j, static_cast<uint8_t>((sync_word[35 + bit / 6] >> (5 - bit % 6)) & 1u));
      ++bit;
    }
  }
  return s;
}

void encode_sync(uint8_t algorithm, uint16_t key, uint8_t* word) {
  uint8_t bytes[12] = {algorithm, static_cast<uint8_t>(key >> 8), static_cast<uint8_t>(key), 1, 2, 3, 4, 5, 6, 7, 8, 9};
  std::memset(word, 0, 63);
  for (size_t i = 0; i < 96; ++i) word[19 + i / 6] = static_cast<uint8_t>((word[19 + i / 6] << 1) | ((bytes[i / 8] >> (7 - i % 8)) & 1u));
  rs_encode(word);
}

void ptt(uint8_t* mac, uint8_t algorithm, uint16_t group) {
  std::memset(mac, 0, 23);
  mac[0] = 1u << 5;
  mac[10] = algorithm;
  mac[15] = 7;
  mac[16] = static_cast<uint8_t>(group >> 8);
  mac[17] = static_cast<uint8_t>(group);
}

void test_scrambler_and_crc() {
  static Scrambler s;
  CHECK(!s.set(0, 0, 0));
  CHECK(s.set(kWacn, kSystem, kNac));
  const size_t positions[4] = {0, 1, 10, 11};
  const uint16_t expected[4] = {0x6789, 0xEC54, 0x1CB8, 0xE4CB};
  for (int i = 0; i < 4; ++i) {
    uint16_t got = 0;
    for (size_t j = 0; j < 16; ++j) got = static_cast<uint16_t>((got << 1) | s.mask(positions[i], j));
    CHECK(got == expected[i]);
  }
  uint8_t bits[168] = {};
  CHECK(mac_crc(bits, 144, 12) == 0xFFF);
  CHECK(mac_crc(bits, 164, 16) == 0xFFFF);
  bits[143] = 1;
  CHECK(mac_crc(bits, 144, 12) == 0x768);
  bits[143] = 0;
  bits[163] = 1;
  CHECK(mac_crc(bits, 164, 16) == 0xEFDE);
}

void test_reed_solomon_limits() {
  static ReedSolomon rs;
  for (int round = 0; round < 200; ++round) {
    uint8_t word[63] = {}, damaged[63];
    for (int i = 9; i < 35; ++i) word[i] = static_cast<uint8_t>(random_value() & 63u);
    rs_encode(word);
    std::memcpy(damaged, word, 63);
    uint8_t erasures[28];
    int count = 0;
    for (int i = 54; i < 63; ++i) { damaged[i] = 0; erasures[count++] = static_cast<uint8_t>(i); }  // punctured
    const int errors = round % 10;  // up to 9: 2*9 + 9 <= 28
    bool used[63] = {};
    for (int e = 0; e < errors; ++e) {
      int at;
      do at = 9 + static_cast<int>(random_value() % 45u); while (used[at]);
      used[at] = true;
      damaged[at] ^= static_cast<uint8_t>(1u + random_value() % 63u);
    }
    CHECK(rs.decode(damaged, erasures, count) == errors);
    CHECK(std::memcmp(damaged, word, 63) == 0);
  }
}

void test_messages_and_gate() {
  static Scrambler scrambler;
  CHECK(scrambler.set(kWacn, kSystem, kNac));
  uint8_t mac[23];
  uint8_t clear_sync[63], secret_sync[63];
  encode_sync(kAlgClear, 0, clear_sync);
  encode_sync(0x84, 0x1234, secret_sync);

  // Channel 0 occupies the even superframe positions 0..8.
  static CallTracker call;
  CHECK(call.start(kWacn, kSystem, kNac, 0, 0));
  uint32_t index = 0;
  int position = 0;
  auto next = [&] {  // advance to channel 0's next slot
    const int p = position;
    position += 2;
    index += 2;
    if (position >= 10) { position = 0; index += 2; }
    return p;
  };

  // Voice before any position or privacy evidence is withheld.
  uint32_t at = index;
  int p = next();
  CallResult r = call.push(voice_slot(true, 0, clear_sync, p, at, scrambler));
  CHECK(r.voice_count == 0 && !call.audible());

  // Two push-to-talk messages find the position; one alone does not open audio.
  ptt(mac, kAlgClear, 4242);
  at = index; p = next();
  r = call.push(acch_slot(AcchKind::facch, mac, p, at, scrambler));
  CHECK(r.positioned && r.position == p && r.has_message && r.message.talkgroup == 4242);
  CHECK(!call.audible());
  at = index; p = next();
  r = call.push(acch_slot(AcchKind::facch, mac, p, at, scrambler));
  CHECK(call.confirmed() && call.audible() && call.talkgroup() == 4242);

  // A whole clear group plays, 18 frames.
  int frames = 0;
  for (int i = 0; i < 5; ++i) {
    at = index; p = next();
    r = call.push(voice_slot(i < 4, i, clear_sync, p, at, scrambler));
    frames += r.voice_count;
  }
  CHECK(frames == 18 && call.audible());

  // The other channel's slots are never played.
  r = call.push(voice_slot(true, 0, clear_sync, p + 1, at + 1, scrambler));
  CHECK(r.channel == 1 && r.voice_count == 0 && !r.has_message);

  // The next group announces encryption: its own bursts still carry the previous verdict, the one after is silent.
  for (int i = 0; i < 5; ++i) { at = index; p = next(); call.push(voice_slot(i < 4, i, secret_sync, p, at, scrambler)); }
  CHECK(!call.audible());
  at = index; p = next();
  r = call.push(voice_slot(true, 0, secret_sync, p, at, scrambler));
  CHECK(r.voice_count == 0 && r.voice_withheld);

  // An encrypted push-to-talk keeps it shut; END_PTT then a clear one opens it again.
  ptt(mac, 0x84, 4242);
  at = index; p = next();
  call.push(acch_slot(AcchKind::facch, mac, p, at, scrambler));
  CHECK(!call.audible());
  ptt(mac, kAlgClear, 4242);
  at = index; p = next();
  call.push(acch_slot(AcchKind::facch, mac, p, at, scrambler));
  CHECK(call.audible());
  mac[0] = 2u << 5;
  at = index; p = next();
  call.push(acch_slot(AcchKind::facch, mac, p, at, scrambler));
  CHECK(!call.audible() && call.talkgroup() == 0);

  // A clear grant that is never followed by an encryption sync expires after one group.
  ptt(mac, kAlgClear, 4242);
  at = index; p = next();
  call.push(acch_slot(AcchKind::facch, mac, p, at, scrambler));
  frames = 0;
  for (int i = 0; i < 8; ++i) { at = index; p = next(); frames += call.push(voice_slot(true, i % 4, clear_sync, p, at, scrambler)).voice_count; }
  CHECK(frames == 20 && !call.audible());

  // Following one talkgroup, another's clear call stays silent. A break in the stream forgets everything.
  CHECK(call.start(kWacn, kSystem, kNac, 0, 1111));
  position = 0;
  index = 0;
  for (int i = 0; i < 3; ++i) { at = index; p = next(); call.push(acch_slot(AcchKind::facch, mac, p, at, scrambler)); }
  CHECK(call.confirmed() && !call.audible());
  call.discontinuity();
  CHECK(!call.confirmed() && call.talkgroup() == 0);

  // A message under the wrong system identity never passes.
  CHECK(call.start(kWacn, kSystem, kNac + 1, 0, 0));
  r = call.push(acch_slot(AcchKind::sacch, mac, 0, 0, scrambler));
  CHECK(!r.positioned && !r.has_message);
}

}  // namespace

int main() {
  test_scrambler_and_crc();
  test_reed_solomon_limits();
  test_messages_and_gate();
  std::printf("p25p2_tests: PASS\n");
}

// Host tests for the Phase II message layer and call gate. Every signal here is generated; no recording is used.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "p25p2_call.hpp"

using namespace orcsdr::p25p2;

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

#include "p25p2_synth.hpp"

using namespace p25p2_synth;

namespace {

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

// Brings a fresh tracker to an open clear call on channel 0; `position` and `index` end at channel 0's next slot.
struct Channel {
  CallTracker call;
  Scrambler scrambler;
  uint8_t clear_sync[63], secret_sync[63], mac[23];
  uint32_t index = 0;
  int position = 0;

  void open(uint16_t wanted = 0) {
    CHECK(scrambler.set(kWacn, kSystem, kNac));
    CHECK(call.start(kWacn, kSystem, kNac, 0, wanted));
    encode_sync(kAlgClear, 0, clear_sync);
    encode_sync(0x84, 0x1234, secret_sync);
    index = 0;
    position = 0;
    ptt(mac, kAlgClear, 4242);
    send_mac();
    send_mac();
  }
  void step() {
    position += 2;
    index += 2;
    if (position >= 10) { position = 0; index += 2; }
  }
  Slot mac_slot() { return acch_slot(AcchKind::facch, mac, position, index, scrambler); }
  Slot voice(bool four, int part, const uint8_t* sync) { return voice_slot(four, part, sync, position, index, scrambler); }
  CallResult send(const Slot& slot) {
    const CallResult r = call.push(slot);
    step();
    return r;
  }
  CallResult send_mac() { return send(mac_slot()); }
};

void test_withdrawal() {
  static Channel c;

  // Queued audio is stamped with an epoch. END_PTT closes the gate but lets what was released play out; an encrypted
  // call start and a retune move the epoch on so that it is dropped.
  c.open();
  CallResult r = c.send(c.voice(true, 0, c.clear_sync));
  CHECK(r.voice_count == 4 && r.epoch == c.call.epoch());
  c.mac[0] = 2u << 5;
  c.send_mac();
  CHECK(!c.call.audible() && r.epoch == c.call.epoch());
  CHECK(c.send(c.voice(true, 0, c.clear_sync)).voice_count == 0);
  c.open();
  r = c.send(c.voice(true, 0, c.clear_sync));
  ptt(c.mac, 0x84, 4242);
  c.send_mac();
  CHECK(!c.call.audible() && r.epoch != c.call.epoch());
  c.open();
  r = c.send(c.voice(true, 0, c.clear_sync));
  CHECK(c.call.start(kWacn, kSystem, kNac, 0, 0));
  CHECK(r.epoch != c.call.epoch() && !c.call.audible());

  // 720 ms of slots with nothing checked forgets the call.
  c.open();
  for (int i = 0; i < 14; ++i) { Slot s = c.voice(true, 0, c.clear_sync); s.duid_valid = false; c.send(s); }
  CHECK(!c.call.audible() && c.call.talkgroup() == 0 && !c.call.confirmed());

  // A grid that was placed again, a symbol slip, an uncorroborated grid, an old sync word and a sync word where none
  // belongs all close the gate.
  for (int fault = 0; fault < 5; ++fault) {
    c.open();
    CHECK(c.call.audible());
    if (fault == 4) while (c.position % 4 >= 2) c.send(c.voice(true, 0, c.clear_sync));
    Slot s = c.voice(true, 0, c.clear_sync);
    if (fault == 0) s.generation = 2;
    if (fault == 1) s.start_symbol += 40;
    if (fault == 2) s.corroborated = false;
    if (fault == 3) s.sync_age = 5;
    if (fault == 4) s.has_sync = true;
    r = c.send(s);
    CHECK(r.voice_count == 0 && !c.call.audible());
  }

  // Two sync words missing where they belong.
  c.open();
  int dropped = 0;
  while (dropped < 2) {
    Slot s = c.voice(true, 0, c.clear_sync);
    if (c.position % 4 >= 2) { s.has_sync = false; ++dropped; }
    c.send(s);
  }
  CHECK(!c.call.audible());

  // A message that checks out at another position replaces the held one, muted until confirmed again.
  c.open();
  r = c.call.push(acch_slot(AcchKind::facch, c.mac, (c.position + 4) % 12, c.index, c.scrambler));
  CHECK(r.positioned && r.position == (c.position + 4) % 12 && !c.call.audible());

  // A group message with the privacy bit set outranks a clear encryption sync.
  c.open();
  std::memset(c.mac, 0, sizeof(c.mac));
  c.mac[0] = 4u << 5;
  c.mac[1] = 0x01;
  c.mac[2] = 0x40;
  c.mac[3] = static_cast<uint8_t>(4242 >> 8);
  c.mac[4] = static_cast<uint8_t>(4242);
  c.send_mac();
  CHECK(!c.call.audible());
  for (int i = 0; i < 10; ++i) CHECK(c.send(c.voice(i % 5 < 4, i % 5, c.clear_sync)).voice_count == 0);

  // Encryption announced by one group is not undone by a clear-looking one later in the same talkspurt.
  c.open();
  for (int i = 0; i < 5; ++i) c.send(c.voice(i < 4, i, c.secret_sync));
  for (int i = 0; i < 5; ++i) c.send(c.voice(i < 4, i, c.clear_sync));
  CHECK(!c.call.audible());

  // Late entry: identity from a group message, then a whole clear group, then audio from the next group.
  c.open();
  c.mac[0] = 2u << 5;
  c.send_mac();
  std::memset(c.mac, 0, sizeof(c.mac));
  c.mac[0] = 4u << 5;
  c.mac[1] = 0x01;
  c.mac[3] = static_cast<uint8_t>(4242 >> 8);
  c.mac[4] = static_cast<uint8_t>(4242);
  c.send_mac();
  int frames = 0;
  for (int i = 0; i < 5; ++i) frames += c.send(c.voice(i < 4, i, c.clear_sync)).voice_count;
  CHECK(frames == 0 && c.call.audible());
  CHECK(c.send(c.voice(true, 0, c.clear_sync)).voice_count == 4);

  // A group with a fragment missing grants nothing.
  c.mac[0] = 2u << 5;
  c.send_mac();
  c.mac[0] = 4u << 5;
  c.send_mac();
  for (int i = 0; i < 5; ++i) {
    if (i == 1) { c.step(); continue; }
    c.send(c.voice(i < 4, i, c.clear_sync));
  }
  CHECK(!c.call.audible());
}

void test_soft_decisions() {
  // Burst type: two doubted bits are recovered, two confident wrong bits are not guessed at.
  for (uint8_t duid = 0; duid < 16; ++duid) {
    const uint8_t damaged = static_cast<uint8_t>(duid_codeword_of(duid) ^ 0x81u);
    uint8_t soft[8] = {5, 200, 200, 200, 200, 200, 200, 5};
    uint8_t got = 99, errors = 0;
    CHECK(!decode_duid(damaged, &got, &errors));
    CHECK(decode_duid_soft(damaged, soft, &got) && got == duid);
    std::memset(soft, 200, sizeof(soft));
    CHECK(!decode_duid_soft(damaged, soft, &got));
  }

  // Encryption sync: more wrong symbols than plain correction can take, all of them doubted.
  static Scrambler scrambler;
  static ReedSolomon rs;
  CHECK(scrambler.set(kWacn, kSystem, kNac));
  uint8_t clear_sync[63];
  encode_sync(kAlgClear, 0, clear_sync);
  EssCollector ess;
  EncryptionSync result;
  for (int part = 0; part < 5; ++part) {
    Slot s = voice_slot(part < 4, part, clear_sync, 0, static_cast<uint32_t>(part), scrambler);
    std::memset(s.soft_high, 200, sizeof(s.soft_high));
    std::memset(s.soft_low, 200, sizeof(s.soft_low));
    if (part < 4) { ess.add_4v(s, scrambler, 0); continue; }
    for (size_t symbol = 0; symbol < 18; ++symbol) {  // 18 > 14, the limit without erasures
      const size_t j = 148 + 6 * symbol;
      if (j >= 238) break;
      s.dibits[20 + j / 2] ^= 2u;
      s.soft_high[20 + j / 2] = 3;
    }
    result = ess.add_2v(s, scrambler, 0, rs);
  }
  CHECK(result.valid && result.algorithm == kAlgClear);

  // Noise must never read as a clear call.
  for (int trial = 0; trial < 3000; ++trial) {
    Slot s{};
    for (int part = 0; part < 5; ++part) {
      for (size_t d = 0; d < kSlotDibits; ++d) {
        s.dibits[d] = static_cast<uint8_t>(random_value() & 3u);
        s.soft_high[d] = static_cast<uint8_t>(random_value());
        s.soft_low[d] = static_cast<uint8_t>(random_value());
      }
      if (part < 4) ess.add_4v(s, scrambler, 0);
      else result = ess.add_2v(s, scrambler, 0, rs);
    }
    CHECK(!result.valid || result.algorithm != kAlgClear);
  }
}

}  // namespace

int main() {
  test_scrambler_and_crc();
  test_reed_solomon_limits();
  test_soft_decisions();
  test_messages_and_gate();
  test_withdrawal();
  std::printf("p25p2_tests: PASS\n");
}

#include "p25_phase2_framing.hpp"

namespace p25::phase2 {
namespace {

constexpr unsigned kIschDibits = 20;
constexpr uint64_t kIschMask = (1ULL << (2 * kIschDibits)) - 1;
constexpr uint8_t kUnknown = 0xff;
constexpr int kErrorLimit = 2;
// TIA-102.BBAC-A Table 11, converted using TIA-102.BBAB Table 1.
constexpr uint64_t kSync = 0x575D57F7FFULL;
// BBAC-A §5.5.2 Table 15, Figure 21 and Eq. (3), MSB first.
constexpr uint64_t kCoset = 0x184229D461ULL;
constexpr std::array<uint64_t, 9> kGenerator{
    0x8816CE36D7ULL, 0x201DFD4F64ULL, 0x100F4B1758ULL,
    0x0C00DED18EULL, 0x020807F7FFULL, 0x09048D9B72ULL,
    0x009DA3A171ULL, 0x0058CBAA4EULL, 0x00343D8597ULL};

constexpr auto codebook() {
  std::array<uint64_t, 512> words{};
  for (unsigned message = 0; message < words.size(); ++message) {
    uint64_t word = kCoset;
    for (unsigned row = 0; row < kGenerator.size(); ++row)
      if ((message & (0x100u >> row)) != 0) word ^= kGenerator[row];
    words[message] = word;
  }
  return words;
}

constexpr auto kInformationWords = codebook();

int distance(uint64_t a, uint64_t b) {
  const uint64_t x = a ^ b;
  return __builtin_popcount(static_cast<unsigned>(x)) +
         __builtin_popcount(static_cast<unsigned>(x >> 32));
}

bool is_sync(uint8_t index) {
  // BBAC-A §3.2 Figure 3, §5.5.1.5 Figure 20.
  return (index % 4u) >= 2;
}

uint8_t logical_channel(uint8_t index) {
  // BBAC-A §3.1.1, inverted outbound positions 10 and 11.
  return (index & 1u) ^ (index >= 10 ? 1u : 0u);
}

}  // namespace

Isch decode_isch(uint64_t word) {
  if ((word & ~kIschMask) != 0) return {};
  const int sync_errors = distance(word, kSync);
  if (sync_errors <= kErrorLimit)
    return {IschKind::Sync, static_cast<uint8_t>(sync_errors)};

  for (unsigned message = 0; message < kInformationWords.size(); ++message) {
    const int errors = distance(word, kInformationWords[message]);
    if (errors > kErrorLimit) continue;
    // The code has distance 16, so at radius two this is the unique
    // candidate. Reject reserved content rather than interpreting it.
    const uint8_t type = (message >> 7) & 3u;
    const uint8_t lch = (message >> 5) & 3u;
    const uint8_t location = (message >> 3) & 3u;
    const bool flag = (message & 4u) != 0;
    if (type == 2 || lch > 1 || location > 2 || (type == 1 && flag))
      return {};
    return {IschKind::Information, static_cast<uint8_t>(errors),
            static_cast<uint8_t>(4u * location + lch), lch, type, flag,
            static_cast<uint8_t>(message & 3u)};
  }
  return {};
}

void Framer::reset() {
  history_ = 0;
  isch_ = {};
  offset_ = 0;
  seen_ = 0;
  index_ = kUnknown;
}

void Framer::begin(uint64_t header, const Isch& isch, uint8_t index) {
  for (unsigned i = 0; i < kIschDibits; ++i)
    dibits_[i] = static_cast<uint8_t>((header >> (38 - 2 * i)) & 3u);
  offset_ = kIschDibits;
  isch_ = isch;
  index_ = index;
}

bool Framer::push(uint8_t dibit, Burst& out) {
  if (dibit > 3) {
    reset();
    return false;
  }
  history_ = ((history_ << 2) | dibit) & kIschMask;
  if (seen_ < kIschDibits) ++seen_;
  if (seen_ < kIschDibits) return false;

  if (offset_ == 0) {
    // Searching only for S-ISCH keeps the per-dibit path cheap.
    const int errors = distance(history_, kSync);
    if (errors <= kErrorLimit)
      begin(history_, {IschKind::Sync, static_cast<uint8_t>(errors)}, kUnknown);
    return false;
  }

  if (offset_ < dibits_.size()) {
    dibits_[offset_++] = dibit;
    return false;
  }
  if (++offset_ < dibits_.size() + kIschDibits) return false;

  const Isch next = decode_isch(history_);
  if (!locked()) {
    // S-ISCH establishes cadence, not the superframe origin. Require
    // a later I-ISCH in a position immediately following an S-ISCH.
    if (next.kind == IschKind::Information && (next.index & 1u) == 0) {
      begin(history_, next, next.index);
      return false;
    }
  } else {
    const uint8_t expected = (index_ + 1u) % 12u;
    const bool matches = is_sync(expected) ? next.kind == IschKind::Sync
        : next.kind == IschKind::Information && next.index == expected;
    if (matches) {
      out = {dibits_, index_, static_cast<uint8_t>(index_ & 1u),
             logical_channel(index_), isch_};
      begin(history_, next, expected);
      return true;
    }
  }

  // Drop the unconfirmed burst. An unexpected S-ISCH may seed a fresh
  // acquisition, but never inherit the previous superframe index.
  index_ = kUnknown;
  offset_ = 0;
  isch_ = {};
  if (next.kind == IschKind::Sync) begin(history_, next, kUnknown);
  return false;
}

}  // namespace p25::phase2

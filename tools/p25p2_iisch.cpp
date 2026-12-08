// I-ISCH words learned from our own recordings, and the test of that table on recordings it has never seen.
//
// A slot's position comes from the checksum method (CallTracker): the position at which a scrambled control message
// passes Reed-Solomon and CRC. `learn` writes down the 40-bit signalling word heard at each I-ISCH position.
// `verify` decodes every slot's word against that table alone (nearest word, at most 7 bits away, unique) and compares
// the result with the checksum position. Inputs are 48 kS/s complex float32 channel files.
//
// usage: p25p2_iisch learn  <wacn> <system> <nac[,nac]> <table.txt> file.f32 ...
//        p25p2_iisch verify <wacn> <system> <nac[,nac]> <table.txt> file.f32 ...
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

#include "p25p2_call.hpp"

using namespace orcsdr::p25p2;

namespace {

constexpr int kMaxDistance = 7;

struct Labelled {
  uint64_t word;
  int position;  // 0..11 from the checksum method
  bool sync;     // the framer read this slot's field as the S-ISCH sync word
};

int distance(uint64_t a, uint64_t b) { return __builtin_popcountll(a ^ b); }

// All slots of one file with their checksum positions. Empty when the file never positions.
std::vector<Labelled> label(const char* path, uint32_t wacn, uint16_t system, const std::vector<uint16_t>& nacs) {
  FILE* f = std::fopen(path, "rb");
  if (!f) { std::fprintf(stderr, "cannot read %s\n", path); std::exit(1); }
  std::unique_ptr<Receiver> rx(new Receiver);
  rx->reset();
  std::vector<Slot> slots;
  float pair[2];
  while (std::fread(pair, 4, 2, f) == 2)
    if (rx->push(pair[0], pair[1])) slots.push_back(rx->framer.slot());
  std::fclose(f);

  long best_hits = 0;
  std::map<size_t, int> best;  // slot index -> position, only where the tracker holds one
  for (uint16_t nac : nacs) {
    CallTracker call[2];
    for (int c = 0; c < 2; ++c) call[c].start(wacn, system, nac, static_cast<uint8_t>(c), 0);
    long hits = 0;
    std::map<size_t, int> seen;
    for (size_t i = 0; i < slots.size(); ++i)
      for (int c = 0; c < 2; ++c) {
        const CallResult r = call[c].push(slots[i]);
        hits += r.has_message;
        if (r.positioned) seen[i] = r.position;
      }
    if (hits > best_hits) { best_hits = hits; best = seen; }
  }
  std::vector<Labelled> out;
  if (best.empty()) return out;
  // Slots before and between confirmations take their position from the nearest confirmed slot on the same grid.
  for (size_t i = 0; i < slots.size(); ++i) {
    auto at = best.lower_bound(i);
    if (at == best.end()) --at;
    if (slots[at->first].generation != slots[i].generation) continue;
    const long steps = std::lround((static_cast<double>(slots[i].start_symbol) - static_cast<double>(slots[at->first].start_symbol)) / 180.0);
    Labelled l{0, static_cast<int>((((at->second + steps) % 12) + 12) % 12), slots[i].has_sync};
    for (int d = 0; d < 20; ++d) l.word = (l.word << 2) | slots[i].dibits[d];
    out.push_back(l);
  }
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 7) { std::fprintf(stderr, "usage: %s learn|verify wacn system nac[,nac] table.txt file.f32 ...\n", argv[0]); return 2; }
  const bool learn = std::strcmp(argv[1], "learn") == 0;
  const uint32_t wacn = static_cast<uint32_t>(std::strtoul(argv[2], nullptr, 16));
  const uint16_t system = static_cast<uint16_t>(std::strtoul(argv[3], nullptr, 16));
  std::vector<uint16_t> nacs;
  for (char* p = argv[4]; *p;) {
    nacs.push_back(static_cast<uint16_t>(std::strtoul(p, &p, 16)));
    if (*p == ',') ++p;
  }

  if (learn) {
    std::map<uint64_t, std::map<int, long>> heard;
    for (int a = 6; a < argc; ++a)
      for (const Labelled& l : label(argv[a], wacn, system, nacs))
        if (l.position % 4 < 2 && !l.sync) ++heard[l.word][l.position];
    std::map<uint64_t, int> table;
    for (const auto& w : heard) {
      long total = 0;
      for (const auto& p : w.second) total += p.second;
      if (total < 2) continue;  // a word heard once may be a damaged copy
      if (w.second.size() != 1) { std::fprintf(stderr, "word %010llX seen at two positions: not learned\n", static_cast<unsigned long long>(w.first)); continue; }
      table[w.first] = w.second.begin()->first;
    }
    FILE* f = std::fopen(argv[5], "w");
    if (!f) return 1;
    std::fprintf(f, "# I-ISCH words heard on our own recordings, with the superframe position each was heard at.\n");
    std::fprintf(f, "# Learned by tools/p25p2_iisch.cpp from positions proven by control-message checksums. No outside table used.\n");
    std::fprintf(f, "# word(40 bits, hex)  position(0..11)\n");
    int closest = 40;
    for (const auto& a : table) {
      std::fprintf(f, "%010llX %d\n", static_cast<unsigned long long>(a.first), a.second);
      for (const auto& b : table)
        if (a.first < b.first && distance(a.first, b.first) < closest) closest = distance(a.first, b.first);
    }
    std::fclose(f);
    std::printf("learned %zu words, closest pair %d bits apart\n", table.size(), closest);
    return 0;
  }

  std::vector<std::pair<uint64_t, int>> table;
  {
    FILE* f = std::fopen(argv[5], "r");
    if (!f) { std::fprintf(stderr, "cannot read table %s\n", argv[5]); return 1; }
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
      unsigned long long word = 0;
      int position = 0;
      if (line[0] != '#' && std::sscanf(line, "%llx %d", &word, &position) == 2) table.push_back({word, position});
    }
    std::fclose(f);
  }

  long slots = 0, iisch = 0, agree = 0, disagree = 0, unknown = 0, with_errors = 0, other = 0, false_accept = 0;
  int worst = 0;
  std::map<int, long> unknown_by_distance;  // bits away from the nearest table word
  for (int a = 6; a < argc; ++a) {
    const std::vector<Labelled> list = label(argv[a], wacn, system, nacs);
    long file_iisch = 0, file_agree = 0;
    for (const Labelled& l : list) {
      ++slots;
      int nearest = 41, second = 41, position = -1;
      for (const auto& entry : table) {
        const int d = distance(l.word, entry.first);
        if (d < nearest) { second = nearest; nearest = d; position = entry.second; }
        else if (d < second) second = d;
      }
      const bool decoded = nearest <= kMaxDistance && nearest < second;
      if (l.position % 4 < 2) {
        ++iisch; ++file_iisch;
        if (!decoded) { ++unknown; ++unknown_by_distance[nearest]; }
        else if (position == l.position) {
          ++agree; ++file_agree;
          if (nearest) ++with_errors;
          if (nearest > worst) worst = nearest;
        } else ++disagree;
      } else {
        ++other;
        false_accept += decoded;
      }
    }
    const char* slash = std::strrchr(argv[a], '/');
    std::printf("%s: positioned slots %zu, I-ISCH agree %ld of %ld\n", slash ? slash + 1 : argv[a], list.size(), file_agree, file_iisch);
  }
  std::printf("TOTAL table %zu words | positioned slots %ld | I-ISCH slots %ld: agree %ld, disagree %ld, not in table %ld "
              "(agreeing with bit errors %ld, most %d) | sync-position slots %ld, wrongly decoded %ld\n",
              table.size(), slots, iisch, agree, disagree, unknown, with_errors, worst, other, false_accept);
  std::printf("not in table, by bits from the nearest word:");
  for (const auto& u : unknown_by_distance) std::printf(" %d:%ld", u.first, u.second);
  std::printf("\n");
  return disagree || false_accept ? 1 : 0;
}

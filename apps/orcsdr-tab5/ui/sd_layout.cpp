#include "sd_layout.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>

namespace orcsdr::sd_layout {
namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }

// `#` is one or more digits, `@` three or more (a "%03u" sequence number), `*` one or more of anything; every other
// character stands for itself.
bool matches(const char* name, const char* pattern) {
  if (*pattern == '\0') return *name == '\0';
  if (*pattern == '#' || *pattern == '@') {
    const size_t least = *pattern == '@' ? 3 : 1;
    for (size_t n = 0; digit(name[n]); ++n)
      if (n + 1 >= least && matches(name + n + 1, pattern + 1)) return true;
    return false;
  }
  if (*pattern == '*') {
    for (size_t n = 0; name[n] != '\0'; ++n)
      if (matches(name + n + 1, pattern + 1)) return true;
    return false;
  }
  return *name == *pattern && matches(name + 1, pattern + 1);
}

// The names the writers give, whole.
struct Kind {
  const char* pattern;
  const char* folder;
};
constexpr Kind kKinds[] = {
    {"rec_@_*_#.wav", kRecordings},            // audio_rec: number, band, frequency
    {"dmr_#_ts#_#.wav", kRecordings},          // dv_speech_rec: time, slot, source
    {"dmr_n#_ts#_#.wav", kRecordings},         // the same without a clock
    {"cap_#_#kHz_#kSps_#.cu8", kCaptures},     // dv_capture segment
    {"cap_#_#kHz_#kSps.json", kCaptures},      // and its sidecar
    {"dviq_#_#.cu8", kCaptures},               // dv_iq_rec
    {"iq_@_#_sf#_bw#.orciq", kCaptures},       // LoRa IQ export
    {"iq_@_p25_#.orciq", kCaptures},           // P25 IQ export
    {"dv_log_#_#.jsonl", kLogs},
    {"dv_log_n#_#.jsonl", kLogs},
    {"dv_cand_#.csv", kLogs},
    {"lora_@.csv", kLogs},                     // LoRa packet export
};

}  // namespace

const char* folder_for(const char* name) {
  if (name == nullptr || strlen(name) >= 96) return nullptr;
  for (const Kind& kind : kKinds)
    if (matches(name, kind.pattern)) return kind.folder;
  return nullptr;
}

Move move_to_folder(const Ops& ops, const char* name) {
  const char* folder = folder_for(name);
  if (folder == nullptr || ops.make_dir == nullptr || ops.rename == nullptr) return Move::stays;
  char from[160], to[192];
  if (snprintf(from, sizeof(from), "%s/%s", kRoot, name) >= static_cast<int>(sizeof(from))) return Move::stays;
  const char* dot = strrchr(name, '.');  // folder_for() matched an extension
  const int stem = static_cast<int>(dot - name);
  if (ops.make_dir(folder, ops.context) != 0) return Move::failed;
  for (int copy = 1; copy <= 9; ++copy) {
    const int length = copy == 1 ? snprintf(to, sizeof(to), "%s/%s", folder, name)
                                 : snprintf(to, sizeof(to), "%s/%.*s-%d%s", folder, stem, name, copy, dot);
    if (length >= static_cast<int>(sizeof(to))) return Move::stays;
    const int error = ops.rename(from, to, ops.context);
    if (error == 0) return Move::moved;
    if (error != EEXIST) return Move::failed;
  }
  return Move::stays;
}

}  // namespace orcsdr::sd_layout

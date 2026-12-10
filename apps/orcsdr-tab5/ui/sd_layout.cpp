#include "sd_layout.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>

namespace orcsdr::sd_layout {
namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }

bool ends_with(const char* name, const char* suffix) {
  const size_t n = strlen(name), s = strlen(suffix);
  return n > s && strcmp(name + n - s, suffix) == 0;
}

// `name` starts with `prefix` followed by a digit.
bool numbered(const char* name, const char* prefix) {
  const size_t n = strlen(prefix);
  return strncmp(name, prefix, n) == 0 && digit(name[n]);
}

}  // namespace

const char* folder_for(const char* name) {
  if (name == nullptr) return nullptr;
  if (ends_with(name, ".wav")) {
    if (numbered(name, "rec_")) return kRecordings;
    if ((numbered(name, "dmr_") || numbered(name, "dmr_n")) && strstr(name, "_ts")) return kRecordings;
    return nullptr;
  }
  if (ends_with(name, ".cu8")) return numbered(name, "cap_") || numbered(name, "dviq_") ? kCaptures : nullptr;
  if (ends_with(name, ".orciq")) return numbered(name, "iq_") ? kCaptures : nullptr;
  if (ends_with(name, ".json")) return numbered(name, "cap_") ? kCaptures : nullptr;
  if (ends_with(name, ".jsonl")) return numbered(name, "dv_log_") || numbered(name, "dv_log_n") ? kLogs : nullptr;
  if (ends_with(name, ".csv")) return numbered(name, "lora_") || numbered(name, "dv_cand_") ? kLogs : nullptr;
  if (ends_with(name, ".bmp")) return kScreenshots;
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

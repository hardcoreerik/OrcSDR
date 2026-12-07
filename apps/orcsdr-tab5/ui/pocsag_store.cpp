#include "pocsag_store.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orcsdr::pocsag_store {
namespace {

bool freq_match(uint32_t a, uint32_t b) {
  if (a == 0 || b == 0) return a == b;
  const uint32_t diff = a > b ? (a - b) : (b - a);
  return diff <= 2500u;
}

void sanitize_csv(const char* src, char* dst, size_t cap) {
  if (!dst || cap == 0) return;
  if (!src) { dst[0] = '\0'; return; }
  size_t w = 0;
  for (size_t i = 0; src[i] && w + 1 < cap; ++i) {
    char c = src[i];
    if (c == ',' || c == '\r' || c == '\n' || c == '"') c = ' ';
    dst[w++] = c;
  }
  dst[w] = '\0';
}

void copy_field(char* dest, size_t dest_size, const char* src) {
  if (!dest || dest_size == 0) return;
  if (!src) {
    dest[0] = '\0';
    return;
  }
  std::strncpy(dest, src, dest_size - 1);
  dest[dest_size - 1] = '\0';
}

}  // namespace

void Table::reset() {
  for (auto& identity : identities_) identity = Identity{};
  count_ = 0;
}

int Table::find(uint32_t capcode) const {
  for (size_t i = 0; i < count_; ++i)
    if (identities_[i].capcode == capcode) return static_cast<int>(i);
  return -1;
}

int Table::find_freq(uint32_t freq_hz, uint32_t capcode) const {
  if (freq_hz == 0) return find(capcode);
  for (size_t i = 0; i < count_; ++i) {
    if (identities_[i].capcode == capcode && freq_match(identities_[i].frequency_hz, freq_hz)) {
      return static_cast<int>(i);
    }
  }
  // Fall back to any legacy freq_hz==0 entry for this capcode if present.
  for (size_t i = 0; i < count_; ++i) {
    if (identities_[i].capcode == capcode && identities_[i].frequency_hz == 0) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

const Identity* Table::at(size_t index) const {
  return index < count_ ? &identities_[index] : nullptr;
}

int Table::record_hit(uint32_t capcode, uint64_t now_ms) {
  return record_hit_freq(0, capcode, now_ms);
}

int Table::record_hit_freq(uint32_t freq_hz, uint32_t capcode, uint64_t now_ms) {
  const int existing = find_freq(freq_hz, capcode);
  if (existing >= 0) {
    Identity& identity = identities_[static_cast<size_t>(existing)];
    if (identity.frequency_hz == 0 && freq_hz != 0) identity.frequency_hz = freq_hz;
    identity.last_seen_ms = now_ms;
    ++identity.hit_count;
    return existing;
  }

  size_t slot;
  if (count_ < kMaxIdentities) {
    slot = count_++;
  } else {
    // Table full: evict the least-recently-seen unwatched record. If every
    // record is watched, refuse rather than silently dropping a watch.
    int oldest = -1;
    uint64_t oldest_seen = UINT64_MAX;
    for (size_t i = 0; i < kMaxIdentities; ++i) {
      if (identities_[i].watched) continue;
      if (identities_[i].last_seen_ms < oldest_seen) {
        oldest_seen = identities_[i].last_seen_ms;
        oldest = static_cast<int>(i);
      }
    }
    if (oldest < 0) return -1;
    slot = static_cast<size_t>(oldest);
  }

  identities_[slot] = Identity{};
  identities_[slot].frequency_hz = freq_hz;
  identities_[slot].capcode = capcode;
  identities_[slot].first_seen_ms = now_ms;
  identities_[slot].last_seen_ms = now_ms;
  identities_[slot].hit_count = 1;
  return static_cast<int>(slot);
}

bool Table::set_alias(uint32_t capcode, const char* alias) {
  const int index = find(capcode);
  if (index < 0) return false;
  copy_field(identities_[static_cast<size_t>(index)].alias, kAliasLen, alias);
  return true;
}

bool Table::set_group(uint32_t capcode, const char* group) {
  const int index = find(capcode);
  if (index < 0) return false;
  copy_field(identities_[static_cast<size_t>(index)].group, kGroupLen, group);
  return true;
}

bool Table::set_watched(uint32_t capcode, bool watched) {
  const int index = find(capcode);
  if (index < 0) return false;
  identities_[static_cast<size_t>(index)].watched = watched;
  return true;
}

bool Table::set_muted(uint32_t capcode, bool muted) {
  const int index = find(capcode);
  if (index < 0) return false;
  identities_[static_cast<size_t>(index)].muted = muted;
  return true;
}

bool Table::set_notes(uint32_t capcode, const char* notes) {
  const int index = find(capcode);
  if (index < 0) return false;
  copy_field(identities_[static_cast<size_t>(index)].notes, kNotesLen, notes);
  return true;
}

bool Table::set_alias_freq(uint32_t freq_hz, uint32_t capcode, const char* alias) {
  const int index = find_freq(freq_hz, capcode);
  if (index < 0) return false;
  copy_field(identities_[static_cast<size_t>(index)].alias, kAliasLen, alias);
  return true;
}

bool Table::set_group_freq(uint32_t freq_hz, uint32_t capcode, const char* group) {
  const int index = find_freq(freq_hz, capcode);
  if (index < 0) return false;
  copy_field(identities_[static_cast<size_t>(index)].group, kGroupLen, group);
  return true;
}

bool Table::set_watched_freq(uint32_t freq_hz, uint32_t capcode, bool watched) {
  const int index = find_freq(freq_hz, capcode);
  if (index < 0) return false;
  identities_[static_cast<size_t>(index)].watched = watched;
  return true;
}

bool Table::set_muted_freq(uint32_t freq_hz, uint32_t capcode, bool muted) {
  const int index = find_freq(freq_hz, capcode);
  if (index < 0) return false;
  identities_[static_cast<size_t>(index)].muted = muted;
  return true;
}

bool Table::is_muted(uint32_t freq_hz, uint32_t capcode) const {
  const int index = find_freq(freq_hz, capcode);
  return index >= 0 && identities_[static_cast<size_t>(index)].muted;
}

size_t Table::format_csv(char* out, size_t out_cap) const {
  if (!out || out_cap == 0) return 0;
  size_t pos = 0;
  const int hdr = std::snprintf(out, out_cap, "freq_hz,capcode,watched,muted,hits,alias,group\n");
  if (hdr > 0) pos = std::min<size_t>(static_cast<size_t>(hdr), out_cap - 1);
  for (size_t i = 0; i < count_ && pos + 80 < out_cap; ++i) {
    const Identity& id = identities_[i];
    if (id.capcode == 0) continue;
    char alias[kAliasLen]{}, group[kGroupLen]{};
    sanitize_csv(id.alias, alias, sizeof(alias));
    sanitize_csv(id.group, group, sizeof(group));
    const int n = std::snprintf(
        out + pos, out_cap - pos, "%lu,%lu,%u,%u,%lu,%s,%s\n",
        static_cast<unsigned long>(id.frequency_hz),
        static_cast<unsigned long>(id.capcode),
        id.watched ? 1u : 0u,
        id.muted ? 1u : 0u,
        static_cast<unsigned long>(id.hit_count),
        alias, group);
    if (n > 0) pos += std::min<size_t>(static_cast<size_t>(n), out_cap - 1 - pos);
  }
  out[pos] = '\0';
  return pos;
}

size_t Table::load_csv(const char* text, size_t len) {
  if (!text || len == 0) return 0;
  size_t loaded = 0;
  size_t i = 0;
  while (i < len && count_ < kMaxIdentities) {
    size_t line_end = i;
    while (line_end < len && text[line_end] != '\n') ++line_end;
    size_t trimmed = line_end;
    while (trimmed > i && text[trimmed - 1] == '\r') --trimmed;
    const char* line = text + i;
    const size_t llen = trimmed - i;
    i = (line_end < len) ? (line_end + 1) : len;
    if (llen == 0 || line[0] == '#' || std::strncmp(line, "freq_hz,", 8) == 0) continue;

    char buf[128]{};
    const size_t blen = std::min(llen, sizeof(buf) - 1);
    std::memcpy(buf, line, blen);
    buf[blen] = '\0';
    const char* fields[7]{};
    size_t nf = 0;
    char* p = buf;
    fields[nf++] = p;
    while (*p && nf < 7) {
      if (*p == ',') { *p = '\0'; fields[nf++] = p + 1; }
      ++p;
    }
    if (nf < 5) continue;
    const uint32_t freq_hz = static_cast<uint32_t>(std::strtoul(fields[0], nullptr, 10));
    const uint32_t capcode = static_cast<uint32_t>(std::strtoul(fields[1], nullptr, 10));
    if (capcode == 0) continue;
    if (find_freq(freq_hz, capcode) >= 0) continue;
    Identity id{};
    id.frequency_hz = freq_hz;
    id.capcode = capcode;
    id.watched = std::strtoul(fields[2], nullptr, 10) != 0;
    id.muted = std::strtoul(fields[3], nullptr, 10) != 0;
    id.hit_count = static_cast<uint32_t>(std::strtoul(fields[4], nullptr, 10));
    if (nf >= 6) copy_field(id.alias, kAliasLen, fields[5]);
    if (nf >= 7) copy_field(id.group, kGroupLen, fields[6]);
    if (restore(id)) ++loaded;
  }
  return loaded;
}

bool Table::restore(const Identity& identity) {
  if (count_ >= kMaxIdentities || find_freq(identity.frequency_hz, identity.capcode) >= 0) return false;
  identities_[count_++] = identity;
  return true;
}

bool Table::self_check() {
  Table table;
  if (table.record_hit(111, 1000) != 0) return false;
  if (table.record_hit(111, 2000) != 0) return false;  // same slot, bumps hits
  const Identity* first = table.at(0);
  if (!first || first->hit_count != 2 || first->last_seen_ms != 2000 ||
      first->first_seen_ms != 1000)
    return false;

  if (!table.set_alias(111, "FACILITIES")) return false;
  if (!table.set_group(111, "OPS")) return false;
  if (!table.set_watched(111, true)) return false;
  if (!table.set_notes(111, "Building maintenance pager")) return false;
  first = table.at(0);
  if (std::strcmp(first->alias, "FACILITIES") != 0) return false;
  if (std::strcmp(first->group, "OPS") != 0) return false;
  if (!first->watched) return false;

  // Unknown capcode edits must fail cleanly, not create a record.
  if (table.set_alias(999, "GHOST")) return false;
  if (table.count() != 1) return false;

  // Fill to capacity with distinct, unwatched capcodes.
  for (uint32_t i = 0; i < kMaxIdentities - 1; ++i) {
    if (table.record_hit(1000 + i, 3000 + i) < 0) return false;
  }
  if (table.count() != kMaxIdentities) return false;

  // Table is full; capcode 111 is watched so it must survive eviction, and
  // the least-recently-seen unwatched record (capcode 1000, seen at 3000)
  // must be the one evicted for a brand-new capcode.
  const int new_index = table.record_hit(5555, 99999);
  if (new_index < 0) return false;
  if (table.find(111) < 0) return false;   // watched record survived
  if (table.find(1000) >= 0) return false;  // oldest unwatched was evicted
  if (table.find(5555) < 0) return false;

  // restore() must reject duplicates and respect the capacity bound.
  Table restore_table;
  Identity saved{};
  saved.capcode = 42;
  if (!restore_table.restore(saved)) return false;
  if (restore_table.restore(saved)) return false;  // duplicate capcode

  return true;
}

}  // namespace orcsdr::pocsag_store

#include "dv_names.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

namespace orcsdr::dv_names {
namespace {

struct Entry {
  uint32_t id;
  char label[kLabelBytes];
};

Entry* g_table = nullptr;
size_t g_cap = 0, g_n = 0;
bool g_sorted = true;

void* alloc_bytes(size_t bytes) {
#if defined(ESP_PLATFORM)
  return heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  return std::calloc(1, bytes);
#endif
}
void free_bytes(void* p) {
#if defined(ESP_PLATFORM)
  heap_caps_free(p);
#else
  std::free(p);
#endif
}

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }

// Splits text into lines without copying; calls fn(line, len) for each non-empty line.
template <class F>
void each_line(const char* text, size_t length, F fn) {
  size_t i = 0;
  while (i < length) {
    size_t j = i;
    while (j < length && text[j] != '\n') ++j;
    size_t e = j;
    while (e > i && is_space(text[e - 1])) --e;
    size_t s = i;
    while (s < e && is_space(text[s])) ++s;
    if (e > s) fn(text + s, e - s);
    i = j + 1;
  }
}

bool parse_id(const char*& p, const char* end, uint32_t* out) {
  uint64_t v = 0;
  size_t digits = 0;
  while (p < end && *p >= '0' && *p <= '9') { v = v * 10 + static_cast<uint64_t>(*p - '0'); ++p; ++digits; if (v > 0xFFFFFFu) return false; }
  *out = static_cast<uint32_t>(v);
  return digits > 0;
}

}  // namespace

bool reserve(size_t entries) {
  if (entries > kMaxEntries) entries = kMaxEntries;
  if (entries <= g_cap) return true;
  Entry* t = static_cast<Entry*>(alloc_bytes(sizeof(Entry) * entries));
  if (!t) return false;
  if (g_table) { std::memcpy(t, g_table, sizeof(Entry) * g_n); free_bytes(g_table); }
  g_table = t;
  g_cap = entries;
  return true;
}

void clear() {
  free_bytes(g_table);
  g_table = nullptr;
  g_cap = g_n = 0;
  g_sorted = true;
}

void add(uint32_t id, const char* label, size_t label_len) {
  if (id == 0 || !label || label_len == 0 || g_n >= g_cap || !g_table) return;
  Entry& e = g_table[g_n++];
  e.id = id;
  size_t n = std::min(label_len, kLabelBytes - 1);
  size_t w = 0;
  for (size_t i = 0; i < n; ++i) {
    const unsigned char c = static_cast<unsigned char>(label[i]);
    e.label[w++] = (c >= 0x20 && c < 0x7f) ? static_cast<char>(c) : '?';    // ASCII only on the display font
  }
  e.label[w] = '\0';
  g_sorted = false;
}

void finalize() {
  if (g_n == 0 || !g_table) { g_sorted = true; return; }
  // Stable sort so that among equal ids the later row stays later, then keep the last of each run.
  std::stable_sort(g_table, g_table + g_n, [](const Entry& a, const Entry& b) { return a.id < b.id; });
  size_t w = 0;
  for (size_t i = 0; i < g_n; ++i) {
    if (i + 1 < g_n && g_table[i + 1].id == g_table[i].id) continue;
    if (w != i) g_table[w] = g_table[i];
    ++w;
  }
  g_n = w;
  g_sorted = true;
}

size_t count_lines(const char* text, size_t length) {
  size_t n = 0;
  each_line(text, length, [&](const char*, size_t) { ++n; });
  return n;
}

size_t parse_profile_cfg(const char* text, size_t length) {
  size_t added = 0;
  each_line(text, length, [&](const char* line, size_t len) {
    static const char kKey[] = "talkgroup=";
    if (len <= sizeof(kKey) - 1 || std::strncmp(line, kKey, sizeof(kKey) - 1) != 0) return;
    const char* p = line + sizeof(kKey) - 1;
    const char* end = line + len;
    uint32_t id = 0;
    if (!parse_id(p, end, &id) || p >= end || *p != ',') return;
    ++p;
    while (p < end && is_space(*p)) ++p;
    const size_t before = g_n;
    add(id, p, static_cast<size_t>(end - p));
    if (g_n != before) ++added;
  });
  return added;
}

size_t parse_talkgroup_csv(const char* text, size_t length) {
  size_t added = 0;
  each_line(text, length, [&](const char* line, size_t len) {
    if (line[0] == '#' || line[0] == ';') return;
    const char* p = line;
    const char* end = line + len;
    uint32_t id = 0;
    if (!parse_id(p, end, &id) || p >= end || *p != ',') return;      // the header row ("id,label,...") fails here and is skipped
    ++p;
    const char* lab = p;
    const char* e = p;
    if (lab < end && *lab == '"') {                                    // quoted label
      ++lab; e = lab;
      while (e < end && *e != '"') ++e;
    } else {
      while (e < end && *e != ',') ++e;
    }
    while (e > lab && is_space(e[-1])) --e;
    while (lab < e && is_space(*lab)) ++lab;
    const size_t before = g_n;
    add(id, lab, static_cast<size_t>(e - lab));
    if (g_n != before) ++added;
  });
  return added;
}

const char* find(uint32_t id) {
  if (!g_table || g_n == 0 || id == 0) return nullptr;
  if (!g_sorted) return nullptr;                                       // never search a half loaded table
  size_t lo = 0, hi = g_n;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    if (g_table[mid].id < id) lo = mid + 1; else hi = mid;
  }
  return lo < g_n && g_table[lo].id == id ? g_table[lo].label : nullptr;
}

size_t count() { return g_n; }

}  // namespace orcsdr::dv_names

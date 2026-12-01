#pragma once
// Talkgroup / contact names for the Digital Voice dashboard. Real data only: a name comes from a file the user put on the SD card (the
// `talkgroup=ID,Label` lines of a system profile, or a talkgroups.csv next to it). Nothing is invented; an id with no entry has no name.
// The table lives in PSRAM, is sorted by id and searched by bisection, so it scales to tens of thousands of entries (the P25 profile format
// itself only accepts 8 aliases; this reader has no such limit). Host-portable.
#include <cstddef>
#include <cstdint>

namespace orcsdr::dv_names {

constexpr size_t kLabelBytes = 32;       // 31 characters and the terminator
constexpr size_t kMaxEntries = 65536;

bool reserve(size_t entries);            // allocate room (PSRAM on the device); false when it cannot
void clear();                            // forget every name and free the table
void add(uint32_t id, const char* label, size_t label_len);   // later duplicates of an id replace earlier ones after finalize()
void finalize();                         // sort by id and drop duplicates (the last one added wins)
// Parsers: add every well formed row. They count lines first so reserve() can size the table. Return rows added.
size_t count_lines(const char* text, size_t length);
size_t parse_profile_cfg(const char* text, size_t length);   // lines "talkgroup=<id>,<label>"
size_t parse_talkgroup_csv(const char* text, size_t length); // rows "<id>,<label>[,<category>[,<flags>]]", an optional header row is skipped
const char* find(uint32_t id);           // the label or nullptr
size_t count();

}  // namespace orcsdr::dv_names

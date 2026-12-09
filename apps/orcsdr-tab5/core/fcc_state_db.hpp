#pragma once
// Per-state public safety licences shipped in the read-only `fccdb` flash partition
// (built by tools/fcc_database/build_state_db.py from the website database builder's data).
// Only one state's block is unpacked at a time, into PSRAM, and freed after the search.
// Host-portable: the storage is a read callback.
//
// Image: "OFDB", u16 version=2, u16 states, u32 source_date, u32 0;
//        per state 20 bytes: u8 state_fips, u8[3], u32 offset, u32 zlib_len, u32 raw_len, u32 crc32(raw).
// Block: u32 name_bytes, u32 groups; names, NUL terminated; then per group (one licensee and radio service):
//        varint name offset, char service[2], varint count, and per record, by rising frequency:
//        varint (delta of freq/1250 Hz) * 2 + has_rest, [varint rest Hz], varint county (3-digit, 0 = statewide).

#include <cstddef>
#include <cstdint>

namespace orcsdr::fcc_state_db {

using ReadFn = bool (*)(void* context, uint32_t offset, void* out, size_t length);

struct Record {
  uint32_t freq_hz = 0;
  uint32_t county_fips = 0;  // full 5-digit FIPS, 0 = statewide
  uint8_t state_fips = 0;
  char service[3]{};
  const char* name = "";     // valid only during the callback
};
using RecordFn = void (*)(void* context, const Record& record);

enum class Status : uint8_t { ok, no_database, state_missing, no_memory, damaged };

// Every record of one state with lo_hz <= frequency <= hi_hz, in no particular order.
Status scan_state(ReadFn read, void* read_context, uint8_t state_fips, uint32_t lo_hz, uint32_t hi_hz,
                  RecordFn on_record, void* record_context);

}  // namespace orcsdr::fcc_state_db

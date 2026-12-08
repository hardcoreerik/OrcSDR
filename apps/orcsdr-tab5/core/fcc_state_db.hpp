#pragma once
// Per-state FCC database shipped in the read-only `fccdb` flash partition
// (built by tools/fcc_database/build_state_db.py). Only one state's block is unpacked at a time,
// into PSRAM, and freed after the search. Host-portable: the storage is a read callback.
//
// Image: "OFDB", u16 version=1, u16 states, u32 source_date, u32 0;
//        per state 20 bytes: u8 state_fips, u8[3], u32 offset, u32 zlib_len, u32 raw_len, u32 crc32(raw).
// Block: u32 records, u32 licences, u32 name_bytes;
//        records, 10 bytes, sorted by frequency: u32 hz, u16 county (3-digit, 0 = statewide), u24 licence, u8 flags;
//        licences, 13 bytes: char callsign[8], char service[2], u24 name offset;
//        names, NUL terminated.

#include <cstddef>
#include <cstdint>

namespace orcsdr::fcc_state_db {

constexpr uint8_t kEmissionFm = 1, kEmissionP25 = 2, kEmissionDmr = 4, kEmissionNxdn = 8, kEmissionOther = 16;
constexpr uint8_t kStationBase = 32, kStationMobile = 64, kPaging = 128;

using ReadFn = bool (*)(void* context, uint32_t offset, void* out, size_t length);

struct Record {
  uint32_t freq_hz = 0;
  uint32_t county_fips = 0;  // full 5-digit FIPS, 0 = statewide
  uint8_t state_fips = 0;
  uint8_t flags = 0;
  char callsign[9]{};
  char service[3]{};
  const char* name = "";     // valid only during the callback
};
using RecordFn = void (*)(void* context, const Record& record);

enum class Status : uint8_t { ok, no_database, state_missing, no_memory, damaged };

// Every record of one state with lo_hz <= frequency <= hi_hz.
Status scan_state(ReadFn read, void* read_context, uint8_t state_fips, uint32_t lo_hz, uint32_t hi_hz,
                  RecordFn on_record, void* record_context);

}  // namespace orcsdr::fcc_state_db

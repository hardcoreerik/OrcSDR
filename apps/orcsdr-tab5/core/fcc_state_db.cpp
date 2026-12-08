#include "fcc_state_db.hpp"

#include <cstring>

#include "rf_database.hpp"

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#else
#include <cstdlib>
#endif

namespace orcsdr::fcc_state_db {
namespace {

constexpr size_t kMaxStates = 80;
constexpr uint32_t kMaxBlock = 4u * 1024u * 1024u;

uint32_t u32(const uint8_t* p) {
  return p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
// Little-endian base-128; false when the block ends early or the value does not fit 32 bits.
bool varint(const uint8_t*& p, const uint8_t* end, uint32_t& value) {
  value = 0;
  for (unsigned shift = 0; shift < 35 && p < end; shift += 7) {
    const uint8_t byte = *p++;
    if (shift == 28 && (byte & 0x70)) return false;
    value |= uint32_t(byte & 0x7F) << shift;
    if (!(byte & 0x80)) return true;
  }
  return false;
}

struct Buffer {
  uint8_t* data = nullptr;
  explicit Buffer(size_t n) {
#if defined(ESP_PLATFORM)
    data = static_cast<uint8_t*>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
    data = static_cast<uint8_t*>(std::malloc(n));
#endif
  }
  ~Buffer() {
#if defined(ESP_PLATFORM)
    heap_caps_free(data);
#else
    std::free(data);
#endif
  }
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;
};

}  // namespace

Status scan_state(ReadFn read, void* read_context, uint8_t state_fips, uint32_t lo_hz, uint32_t hi_hz,
                  RecordFn on_record, void* record_context) {
  if (!read || !on_record) return Status::no_database;
  uint8_t header[16];
  if (!read(read_context, 0, header, sizeof(header)) || std::memcmp(header, "OFDB", 4) != 0) return Status::no_database;
  const uint32_t version = header[4] | (header[5] << 8), states = header[6] | (header[7] << 8);
  if (version != 2 || states == 0 || states > kMaxStates) return Status::damaged;

  uint8_t entry[20];
  bool found = false;
  for (uint32_t i = 0; i < states && !found; ++i) {
    if (!read(read_context, 16 + 20 * i, entry, sizeof(entry))) return Status::damaged;
    found = entry[0] == state_fips;
  }
  if (!found) return Status::state_missing;
  const uint32_t offset = u32(entry + 4), zlen = u32(entry + 8), raw_len = u32(entry + 12), crc = u32(entry + 16);
  if (zlen == 0 || zlen > kMaxBlock || raw_len < 8 || raw_len > kMaxBlock) return Status::damaged;

  Buffer raw(raw_len);
  {
    Buffer packed(zlen);
    if (!raw.data || !packed.data) return Status::no_memory;
    if (!read(read_context, offset, packed.data, zlen)) return Status::damaged;
    bool out_of_memory = false;
    if (!rf_db::inflate_exact(packed.data, zlen, raw.data, raw_len, &out_of_memory))
      return out_of_memory ? Status::no_memory : Status::damaged;
  }
  if (rf_db::crc32(raw.data, raw_len) != crc) return Status::damaged;

  const uint32_t name_bytes = u32(raw.data), groups = u32(raw.data + 4);
  if (name_bytes == 0 || name_bytes > raw_len - 8 || raw.data[8 + name_bytes - 1] != 0) return Status::damaged;
  const char* pool = reinterpret_cast<const char*>(raw.data + 8);
  const uint8_t* p = raw.data + 8 + name_bytes;
  const uint8_t* const end = raw.data + raw_len;

  for (uint32_t g = 0; g < groups; ++g) {
    uint32_t name = 0, count = 0;
    if (!varint(p, end, name) || name >= name_bytes || end - p < 2) return Status::damaged;
    Record out{};
    std::memcpy(out.service, p, 2);
    p += 2;
    out.state_fips = state_fips;
    out.name = pool + name;
    if (!varint(p, end, count)) return Status::damaged;
    uint32_t units = 0;
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t step = 0, rest = 0, county = 0;
      if (!varint(p, end, step) || ((step & 1u) && !varint(p, end, rest)) || !varint(p, end, county))
        return Status::damaged;
      units += step >> 1;
      if (rest >= 1250 || county > 999 || units > 0xFFFFFFFFu / 1250u - 1u) return Status::damaged;
      out.freq_hz = units * 1250u + rest;
      if (out.freq_hz < lo_hz || out.freq_hz > hi_hz) continue;
      out.county_fips = county ? state_fips * 1000u + county : 0u;
      on_record(record_context, out);
    }
  }
  return p == end ? Status::ok : Status::damaged;
}

}  // namespace orcsdr::fcc_state_db

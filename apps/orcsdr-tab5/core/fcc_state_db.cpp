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
uint32_t u24(const uint8_t* p) { return p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16); }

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
  if (version != 1 || states == 0 || states > kMaxStates) return Status::damaged;

  uint8_t entry[20];
  bool found = false;
  for (uint32_t i = 0; i < states && !found; ++i) {
    if (!read(read_context, 16 + 20 * i, entry, sizeof(entry))) return Status::damaged;
    found = entry[0] == state_fips;
  }
  if (!found) return Status::state_missing;
  const uint32_t offset = u32(entry + 4), zlen = u32(entry + 8), raw_len = u32(entry + 12), crc = u32(entry + 16);
  if (zlen == 0 || zlen > kMaxBlock || raw_len < 12 || raw_len > kMaxBlock) return Status::damaged;

  Buffer raw(raw_len);
  {
    Buffer packed(zlen);
    if (!raw.data || !packed.data) return Status::no_memory;
    if (!read(read_context, offset, packed.data, zlen)) return Status::damaged;
    if (!rf_db::inflate_exact(packed.data, zlen, raw.data, raw_len)) return Status::damaged;
  }
  if (rf_db::crc32(raw.data, raw_len) != crc) return Status::damaged;

  const uint32_t records = u32(raw.data), licences = u32(raw.data + 4), names = u32(raw.data + 8);
  const uint64_t need = 12ull + 10ull * records + 13ull * licences + names;
  if (need != raw_len || names == 0 || raw.data[raw_len - 1] != 0) return Status::damaged;
  const uint8_t* rec = raw.data + 12;
  const uint8_t* lic = rec + 10ull * records;
  const char* pool = reinterpret_cast<const char*>(lic + 13ull * licences);

  // First record at or above lo_hz.
  uint32_t first = 0, last = records;
  while (first < last) {
    const uint32_t mid = first + (last - first) / 2;
    if (u32(rec + 10ull * mid) < lo_hz) first = mid + 1;
    else last = mid;
  }
  for (uint32_t i = first; i < records; ++i) {
    const uint8_t* r = rec + 10ull * i;
    Record out{};
    out.freq_hz = u32(r);
    if (out.freq_hz > hi_hz) break;
    const uint32_t county = r[4] | (r[5] << 8);
    const uint32_t licence = u24(r + 6);
    if (licence >= licences) return Status::damaged;
    const uint8_t* l = lic + 13ull * licence;
    const uint32_t name = u24(l + 10);
    if (name >= names) return Status::damaged;
    out.state_fips = state_fips;
    out.county_fips = county ? state_fips * 1000u + county : 0u;
    out.flags = r[9];
    std::memcpy(out.callsign, l, 8);
    std::memcpy(out.service, l + 8, 2);
    out.name = pool + name;
    on_record(record_context, out);
  }
  return Status::ok;
}

}  // namespace orcsdr::fcc_state_db

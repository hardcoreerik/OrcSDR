#pragma once

// Block-format SD-card FCC pack (/orcsdr/db/us_fcc.orpk, "ORPK" v1).
// The file stays on the card. PSRAM holds only a compact block index (first and last frequency,
// record count and a category mask: 11 bytes a block) and the service codes: about 10 KB for the 195k-record US
// pack. Records are read a block at a time into a per-query buffer that is freed after the query;
// frequency lookups also keep the last block they read (one block, allocated on first use), so a
// screen stepping through nearby frequencies does not wait on the card for each step.
// The county centroid table is not kept either: rf_database uses the built-in list's table when
// the two are identical, else reads the pack's table for the query (read_counties).
// Format: tools/fcc_database/sd_pack_format.py.
//
// Locking: a Pack is immutable after open() (bar a diagnostic counter, the stale flag, the block
// cache behind its own mutex, and the built-in match mark, which is set before the pack is
// published). A BlockReader belongs to one query and one
// thread; its SD reads take no lock, so callers must not hold the rf_db database mutex in load().

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "orcsdr_storage.hpp"

namespace orcsdr::rf_db::sd_pack {

constexpr const char* kPath = "/orcsdr/db/us_fcc.orpk";
// The old whole-file pack. Never loaded: it needed about 13 MB of PSRAM.
constexpr const char* kLegacyPath = "/orcsdr/db/us_fcc.ordb.z";

constexpr size_t kHeaderBytes = 64;
constexpr size_t kRecordBytes = 16;
constexpr size_t kIndexEntryBytes = 16;
constexpr size_t kCountyBytes = 12;  // u32 fips, i32 lat_e4, i32 lon_e4

struct Record {
  uint32_t freq_hz;
  uint32_t county_fips;
  uint8_t state_fips;
  uint8_t service_idx;
  uint8_t category;
  uint8_t mod_tag;
  uint16_t callsign_off;
  uint16_t entity_off;
};

// Category bits a filter can match; a block whose mask misses them all has no matching record.
inline uint8_t category_bit(uint8_t category) {
  return category < 8 ? static_cast<uint8_t>(1u << category) : 0xFFu;
}

// A decoded, verified block inside a BlockReader's buffer. Valid until the next load().
struct Block {
  size_t index = 0;
  size_t count = 0;
  const uint8_t* records = nullptr;
  const char* strings = nullptr;
  size_t string_bytes = 0;

  Record record(size_t i) const;
  const char* str(uint16_t off) const { return off < string_bytes ? strings + off : ""; }
  // First record with freq_hz >= f (count when none).
  size_t lower_bound(uint32_t f) const;
};

// The pack's county table, read from SD for one query (PSRAM, freed with the object).
class CountyTable {
 public:
  CountyTable() = default;
  ~CountyTable();
  CountyTable(const CountyTable&) = delete;
  CountyTable& operator=(const CountyTable&) = delete;
  size_t count() const { return count_; }
  uint32_t fips(size_t i) const;
  int32_t lat_e4(size_t i) const;
  int32_t lon_e4(size_t i) const;
  // Linear search in file order, as the old whole-file pack did.
  bool find(uint32_t county_fips, int32_t* lat_e4, int32_t* lon_e4) const;

 private:
  friend class Pack;
  uint8_t* data_ = nullptr;
  size_t count_ = 0;
};

class Pack {
 public:
  ~Pack();
  Pack(const Pack&) = delete;
  Pack& operator=(const Pack&) = delete;

  // Reads and checks the header, tables and index. On failure returns nullptr and sets *why to
  // a short reason ("missing", "open", "read", "magic", "version", "size", "cap", "crc",
  // "index", "memory").
  static std::shared_ptr<Pack> open(const orcsdr::storage::FileSystem& fs, const char* path,
                                    const char** why);

  // Distinct for every pack opened during this boot (memo keys).
  uint32_t serial() const { return serial_; }
  size_t record_count() const { return record_count_; }
  size_t block_count() const { return block_count_; }
  size_t block_bytes() const { return block_bytes_; }
  uint32_t source_date() const { return source_date_; }
  size_t service_count() const { return service_count_; }
  size_t county_count() const { return county_count_; }
  // PSRAM held by this pack while loaded (index and service codes).
  size_t ram_bytes() const;

  uint32_t first_freq(size_t b) const { return first_freq_[b]; }
  uint32_t last_freq(size_t b) const { return last_freq_[b]; }
  uint8_t category_mask(size_t b) const { return category_mask_[b]; }
  // First block whose last frequency is >= freq_hz (block_count() when none).
  size_t first_block_at_or_after(uint32_t freq_hz) const;
  // Empty string when idx is out of range.
  const char* service(uint8_t idx) const;

  // Reads the county table from SD into `out` (checked against the CRC taken at open).
  // Never call with the rf_db database mutex held.
  bool read_counties(CountyTable& out) const;

  // Set once, before publishing, when the pack's county table equals the built-in list's
  // (generation `builtin_generation`); 0 = not known to match.
  void set_builtin_county_match(uint32_t builtin_generation) { builtin_match_ = builtin_generation; }
  uint32_t builtin_county_match() const { return builtin_match_; }

  // Diagnostics: blocks found bad (CRC or structure) since open.
  uint32_t bad_blocks() const { return bad_blocks_.load(); }

  // True once a reader found the file on the card is no longer the one this index was built
  // from (replaced over USB, card swapped): its size or header changed. The pack must then be
  // opened again; until it is, every load() returns nullptr.
  bool stale() const { return stale_.load(); }
  // The card's file is known to have changed (an upload replaced it): drop this index.
  void mark_stale() { stale_.store(true); }

  // Closes the held file (before it is replaced or removed); the next read opens it again.
  void close_file() const;

  // PSRAM held by the one-block lookup cache (0 until a caching reader first fills it).
  size_t cache_bytes() const;

 private:
  friend class BlockReader;
  Pack() = default;
  // Reads len bytes at offset from the held file, opening and checking it first if needed.
  bool read(size_t offset, uint8_t* out, size_t len) const;

  orcsdr::storage::FileSystem fs_{};
  char path_[64]{};
  uint32_t serial_ = 0;
  size_t block_bytes_ = 0;
  size_t block_count_ = 0;
  size_t record_count_ = 0;
  size_t blocks_offset_ = 0;
  uint32_t source_date_ = 0;
  size_t service_count_ = 0;
  size_t county_count_ = 0;
  size_t counties_offset_ = 0;
  uint32_t counties_crc_ = 0;
  uint32_t builtin_match_ = 0;
  // One PSRAM allocation: services (8 B each) | first_freq | last_freq | record count | category_mask.
  uint8_t* mem_ = nullptr;
  size_t mem_bytes_ = 0;
  const char* services_ = nullptr;
  uint32_t* first_freq_ = nullptr;
  uint32_t* last_freq_ = nullptr;
  uint16_t* block_records_ = nullptr;  // records the index says each block holds
  uint8_t* category_mask_ = nullptr;
  std::atomic<uint32_t> bad_blocks_{0};
  mutable std::atomic<bool> stale_{false};
  size_t file_bytes_ = 0;
  uint8_t header_[kHeaderBytes]{};
  // Last block read by a caching reader, raw and already verified (block_bytes_ of PSRAM,
  // allocated on first use). Lets repeated nearby lookups skip the card entirely.
  struct BlockCache;
  std::unique_ptr<BlockCache> cache_;
};

// Reads blocks of one pack for one query, through the file the pack holds open (one of the SD
// driver's file handles while a pack is loaded). With use_cache, a block found in the pack's one-block
// cache is not read from the card, and each block read is stored there: for frequency lookups,
// which ask about nearby frequencies over and over. Scans leave the cache alone.
class BlockReader {
 public:
  explicit BlockReader(std::shared_ptr<Pack> pack, bool use_cache = false);
  ~BlockReader();
  BlockReader(const BlockReader&) = delete;
  BlockReader& operator=(const BlockReader&) = delete;

  // Loads, verifies and decodes block b. nullptr when unreadable, bad or stale (the block is
  // skipped; failed() then says so).
  const Block* load(size_t b);
  // True when any load() so far returned nullptr: the query's answer may be incomplete.
  bool failed() const { return failed_; }

 private:
  bool decode(size_t b);

  std::shared_ptr<Pack> pack_;
  bool use_cache_ = false;
  bool failed_ = false;
  uint8_t* buf_ = nullptr;
  Block block_{};
};

}  // namespace orcsdr::rf_db::sd_pack

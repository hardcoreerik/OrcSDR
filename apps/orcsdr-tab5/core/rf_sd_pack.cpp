#include "rf_sd_pack.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

namespace orcsdr::rf_db::sd_pack {
namespace {

constexpr uint16_t kVersion = 1;
constexpr size_t kServiceBytes = 8;
constexpr size_t kStateBytes = 4;
constexpr size_t kBlockHeadBytes = 4;
constexpr size_t kBlockCrcBytes = 4;
// Caps on what a header may ask for. The full US pack is 887 blocks of 8 KB with 3,234 counties.
constexpr size_t kMinBlockBytes = 1024;
constexpr size_t kMaxBlockBytes = 65536;
constexpr size_t kMaxBlocks = 16384;
constexpr size_t kMaxServices = 256;
constexpr size_t kMaxStates = 128;
constexpr size_t kMaxCounties = 4096;

void* psram_malloc(size_t bytes) {
  if (bytes == 0) return nullptr;
#if defined(ESP_PLATFORM)
  return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  return std::malloc(bytes);
#endif
}

void psram_free(void* p) {
  if (!p) return;
#if defined(ESP_PLATFORM)
  heap_caps_free(p);
#else
  std::free(p);
#endif
}

uint16_t rd_u16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t rd_u32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

constexpr std::array<uint32_t, 256> make_crc_table() {
  std::array<uint32_t, 256> t{};
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t c = i;
    for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    t[i] = c;
  }
  return t;
}
constexpr std::array<uint32_t, 256> kCrcTable = make_crc_table();

// zlib-compatible CRC-32, resumable: pass the previous result as `crc`.
uint32_t crc32_update(uint32_t crc, const uint8_t* data, size_t len) {
  crc ^= 0xFFFFFFFFu;
  for (size_t i = 0; i < len; ++i) crc = kCrcTable[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
  return crc ^ 0xFFFFFFFFu;
}

// Read-only, and kept open: orcsdr::storage gives it a PSRAM buffer instead of an internal one.
constexpr const char* kKeptOpenRead = "rk";

bool read_exact(orcsdr::storage::File& f, size_t offset, uint8_t* out, size_t len) {
  if (!f.seek(offset)) return false;
  size_t got = 0;
  while (got < len) {
    const size_t n = f.read(out + got, len - got);
    if (n == 0) return false;
    got += n;
  }
  return true;
}

bool fail(const char** why, const char* reason) {
  if (why) *why = reason;
  return false;
}

}  // namespace

struct Pack::BlockCache {
  std::mutex mutex;
  uint8_t* buf = nullptr;
  size_t index = 0;
  bool valid = false;
  std::mutex io;  // guards file
  File file;      // the pack, held open
  ~BlockCache() { psram_free(buf); }
};

Record Block::record(size_t i) const {
  const uint8_t* p = records + i * kRecordBytes;
  Record r{};
  r.freq_hz = rd_u32(p);
  r.county_fips = rd_u32(p + 4);
  r.state_fips = p[8];
  r.service_idx = p[9];
  r.category = p[10];
  r.mod_tag = p[11];
  r.callsign_off = rd_u16(p + 12);
  r.entity_off = rd_u16(p + 14);
  return r;
}

size_t Block::lower_bound(uint32_t f) const {
  size_t lo = 0, hi = count;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    if (rd_u32(records + mid * kRecordBytes) < f) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

CountyTable::~CountyTable() { psram_free(data_); }

uint32_t CountyTable::fips(size_t i) const { return rd_u32(data_ + i * kCountyBytes); }
int32_t CountyTable::lat_e4(size_t i) const { return static_cast<int32_t>(rd_u32(data_ + i * kCountyBytes + 4)); }
int32_t CountyTable::lon_e4(size_t i) const { return static_cast<int32_t>(rd_u32(data_ + i * kCountyBytes + 8)); }

bool CountyTable::find(uint32_t county_fips, int32_t* lat_e4_out, int32_t* lon_e4_out) const {
  if (county_fips == 0) return false;
  for (size_t i = 0; i < count_; ++i) {
    if (fips(i) == county_fips) {
      *lat_e4_out = lat_e4(i);
      *lon_e4_out = lon_e4(i);
      return true;
    }
  }
  return false;
}

Pack::~Pack() { psram_free(mem_); }

size_t Pack::cache_bytes() const {
  if (!cache_) return 0;
  std::lock_guard<std::mutex> lock(cache_->mutex);
  return cache_->buf ? block_bytes_ : 0;
}

std::shared_ptr<Pack> Pack::open(const orcsdr::storage::FileSystem& fs, const char* path,
                                 const char** why) {
  static std::atomic<uint32_t> next_serial{1};
  if (why) *why = "ok";
  if (!path) {
    fail(why, "missing");
    return nullptr;
  }
  // One lookup by name when the file is there (each walks the card's directories); only a
  // failure asks again whether it is missing.
  File f = fs.open(path, kKeptOpenRead);
  if (!f) {
    // Only a confirmed absence is "missing"; a card that cannot answer is an error to retry.
    fail(why, fs.status(path) == orcsdr::storage::EntryStatus::missing ? "missing" : "open");
    return nullptr;
  }
  const size_t file_size = f.size();
  uint8_t h[kHeaderBytes]{};
  if (file_size < kHeaderBytes || !read_exact(f, 0, h, kHeaderBytes)) {
    fail(why, "read");
    return nullptr;
  }
  if (std::memcmp(h, "ORPK", 4) != 0) {
    fail(why, "magic");
    return nullptr;
  }
  if (rd_u16(h + 4) != kVersion || rd_u16(h + 6) != kHeaderBytes) {
    fail(why, "version");
    return nullptr;
  }
  if (crc32_update(0, h, 60) != rd_u32(h + 60)) {
    fail(why, "crc");
    return nullptr;
  }
  const uint64_t block_bytes = rd_u32(h + 8);
  const uint64_t block_count = rd_u32(h + 12);
  const uint64_t record_count = rd_u32(h + 16);
  const uint32_t source_date = rd_u32(h + 20);
  const uint64_t svc_n = rd_u16(h + 24);
  const uint64_t state_n = rd_u16(h + 26);
  const uint64_t county_n = rd_u16(h + 28);
  const uint64_t tables_offset = rd_u32(h + 32);
  const uint64_t tables_bytes = rd_u32(h + 36);
  const uint64_t index_offset = rd_u32(h + 40);
  const uint64_t index_bytes = rd_u32(h + 44);
  const uint64_t blocks_offset = rd_u32(h + 48);
  const uint64_t file_bytes = rd_u32(h + 52);
  const uint32_t meta_crc = rd_u32(h + 56);

  if (block_bytes < kMinBlockBytes || block_bytes > kMaxBlockBytes || block_bytes % 512 != 0 ||
      block_count > kMaxBlocks || svc_n > kMaxServices || state_n > kMaxStates ||
      county_n > kMaxCounties) {
    fail(why, "cap");
    return nullptr;
  }
  // Every section exactly where the header says, in 64-bit so nothing can wrap.
  if (tables_offset != kHeaderBytes ||
      tables_bytes != svc_n * kServiceBytes + state_n * kStateBytes + county_n * kCountyBytes ||
      index_offset != tables_offset + tables_bytes ||
      index_bytes != block_count * kIndexEntryBytes ||
      blocks_offset < index_offset + index_bytes ||
      file_bytes != blocks_offset + block_count * block_bytes ||
      file_bytes != static_cast<uint64_t>(file_size)) {
    fail(why, "size");
    return nullptr;
  }

  std::shared_ptr<Pack> pack(new (std::nothrow) Pack());
  if (!pack) {
    fail(why, "memory");
    return nullptr;
  }
  // Resident: service codes and 9 bytes a block. Everything else is streamed through a 4 KB
  // buffer here and dropped once checked.
  pack->mem_bytes_ = svc_n * kServiceBytes + block_count * 11;
  pack->mem_ = static_cast<uint8_t*>(psram_malloc(pack->mem_bytes_ > 0 ? pack->mem_bytes_ : 1));
  constexpr size_t kChunk = 4092;  // a multiple of 12 (counties) and of 4 (index words)
  uint8_t* chunk = static_cast<uint8_t*>(psram_malloc(kChunk + 4));
  struct ChunkOwner {
    uint8_t* p;
    ~ChunkOwner() { psram_free(p); }
  } chunk_owner{chunk};
  if (!pack->mem_ || !chunk) {
    fail(why, "memory");
    return nullptr;
  }
  uint8_t* services = pack->mem_;
  pack->services_ = reinterpret_cast<const char*>(services);
  pack->first_freq_ = reinterpret_cast<uint32_t*>(pack->mem_ + svc_n * kServiceBytes);
  pack->last_freq_ = pack->first_freq_ + block_count;
  pack->block_records_ = reinterpret_cast<uint16_t*>(pack->last_freq_ + block_count);
  pack->category_mask_ = reinterpret_cast<uint8_t*>(pack->block_records_ + block_count);
  static_assert(kServiceBytes % 4 == 0, "index words stay aligned");

  // Services, states, counties: CRC everything; keep only the services.
  uint32_t crc = 0;
  if (svc_n > 0) {
    if (!read_exact(f, tables_offset, services, svc_n * kServiceBytes)) {
      fail(why, "read");
      return nullptr;
    }
    crc = crc32_update(crc, services, svc_n * kServiceBytes);
  }
  size_t pos = tables_offset + svc_n * kServiceBytes;
  for (size_t left = state_n * kStateBytes; left > 0;) {
    const size_t n = left < kChunk ? left : kChunk;
    if (!read_exact(f, pos, chunk, n)) {
      fail(why, "read");
      return nullptr;
    }
    crc = crc32_update(crc, chunk, n);
    pos += n;
    left -= n;
  }
  pack->counties_offset_ = pos;
  uint32_t county_crc = 0;
  for (size_t left = county_n * kCountyBytes; left > 0;) {
    const size_t n = left < kChunk ? left : kChunk;
    if (!read_exact(f, pos, chunk, n)) {
      fail(why, "read");
      return nullptr;
    }
    crc = crc32_update(crc, chunk, n);
    county_crc = crc32_update(county_crc, chunk, n);
    pos += n;
    left -= n;
  }

  // Index: every record once, in frequency order, in blocks that can hold them.
  const size_t max_per_block = (block_bytes - kBlockHeadBytes - kBlockCrcBytes) / kRecordBytes;
  uint64_t next_record = 0;
  uint32_t prev_last = 0;
  size_t b = 0;
  for (size_t left = index_bytes; left > 0;) {
    const size_t n = left < kChunk ? left : kChunk;  // kChunk is not a multiple of 16: see below
    const size_t whole = n - n % kIndexEntryBytes;
    if (!read_exact(f, pos, chunk, whole)) {
      fail(why, "read");
      return nullptr;
    }
    crc = crc32_update(crc, chunk, whole);
    for (size_t e = 0; e < whole; e += kIndexEntryBytes, ++b) {
      const uint8_t* p = chunk + e;
      const uint32_t first = rd_u32(p), last = rd_u32(p + 4), first_record = rd_u32(p + 8);
      const uint16_t count = rd_u16(p + 12);
      if (count == 0 || count > max_per_block || first_record != next_record || first > last ||
          first < prev_last) {
        fail(why, "index");
        return nullptr;
      }
      pack->first_freq_[b] = first;
      pack->last_freq_[b] = last;
      pack->block_records_[b] = count;
      pack->category_mask_[b] = p[14];
      next_record += count;
      prev_last = last;
    }
    pos += whole;
    left -= whole;
  }
  if (crc != meta_crc) {
    fail(why, "crc");
    return nullptr;
  }
  if (b != block_count || next_record != record_count) {
    fail(why, "index");
    return nullptr;
  }
  // A service code fills at most 7 characters, as in the old pack: always NUL-terminate it.
  for (size_t i = 0; i < svc_n; ++i) services[i * kServiceBytes + kServiceBytes - 1] = 0;

  pack->cache_.reset(new (std::nothrow) Pack::BlockCache());
  if (!pack->cache_) {
    fail(why, "memory");
    return nullptr;
  }
  pack->cache_->file = f;  // kept: later reads need no directory lookup
  std::memcpy(pack->header_, h, kHeaderBytes);
  pack->file_bytes_ = file_size;
  pack->serial_ = next_serial.fetch_add(1);
  pack->block_bytes_ = block_bytes;
  pack->block_count_ = block_count;
  pack->record_count_ = record_count;
  pack->blocks_offset_ = blocks_offset;
  pack->source_date_ = source_date;
  pack->service_count_ = svc_n;
  pack->county_count_ = county_n;
  pack->counties_crc_ = county_crc;
  std::snprintf(pack->path_, sizeof(pack->path_), "%s", path);
  return pack;
}

size_t Pack::ram_bytes() const { return mem_bytes_; }

size_t Pack::first_block_at_or_after(uint32_t freq_hz) const {
  return static_cast<size_t>(std::lower_bound(last_freq_, last_freq_ + block_count_, freq_hz) - last_freq_);
}

const char* Pack::service(uint8_t idx) const {
  if (idx >= service_count_) return "";
  return services_ + idx * kServiceBytes;
}

bool Pack::read_counties(CountyTable& out) const {
  psram_free(out.data_);
  out.data_ = nullptr;
  out.count_ = 0;
  const size_t bytes = county_count_ * kCountyBytes;
  if (bytes == 0) return true;
  uint8_t* data = static_cast<uint8_t*>(psram_malloc(bytes));
  if (!data) return false;
  if (!read(counties_offset_, data, bytes) || crc32_update(0, data, bytes) != counties_crc_) {
    psram_free(data);
    return false;
  }
  out.data_ = data;
  out.count_ = county_count_;
  return true;
}

BlockReader::BlockReader(std::shared_ptr<Pack> pack, bool use_cache)
    : pack_(std::move(pack)), use_cache_(use_cache) {}

BlockReader::~BlockReader() { psram_free(buf_); }

// Reads from the pack's file, which stays open between queries: finding it by name walks the
// card's directories, over a second on a card with a few hundred files, against a few
// milliseconds for a block. Uploads and removals over USB close it (rf_db::note_sd_file_changed).
// Opening checks it is still the file the index came from: same size, same header (whose CRCs
// cover the tables and the index, and whose content tag follows the blocks). A read that fails on
// the open handle (card remounted, SD fault) reopens once.
bool Pack::read(size_t offset, uint8_t* out, size_t len) const {
  std::lock_guard<std::mutex> lock(cache_->io);
  File& f = cache_->file;
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (stale_.load()) return false;
    if (!f) {
      f = fs_.open(path_, kKeptOpenRead);
      if (!f) return false;
      // A read error is an SD fault, not a new file: only a different size or a header that
      // reads back different marks the pack stale.
      uint8_t h[kHeaderBytes]{};
      const bool same_size = f.size() == file_bytes_;
      const bool read_ok = same_size && read_exact(f, 0, h, kHeaderBytes);
      if (!same_size || (read_ok && std::memcmp(h, header_, kHeaderBytes) != 0)) {
        stale_.store(true);
        f.close();
        return false;
      }
      if (!read_ok) {
        f.close();
        continue;
      }
    }
    if (read_exact(f, offset, out, len)) return true;
    f.close();
  }
  return false;
}

void Pack::close_file() const {
  if (!cache_) return;
  std::lock_guard<std::mutex> lock(cache_->io);
  cache_->file.close();
}

const Block* BlockReader::load(size_t b) {
  if (!pack_ || b >= pack_->block_count_) return nullptr;
  if (pack_->stale_.load()) {
    block_ = {};
    failed_ = true;
    return nullptr;
  }
  if (block_.records && block_.index == b) return &block_;
  block_ = {};
  if (!buf_) {
    buf_ = static_cast<uint8_t*>(psram_malloc(pack_->block_bytes_));
    if (!buf_) {
      failed_ = true;
      return nullptr;
    }
  }
  const size_t bytes = pack_->block_bytes_;
  Pack::BlockCache& cache = *pack_->cache_;
  if (use_cache_) {
    std::lock_guard<std::mutex> lock(cache.mutex);
    if (cache.valid && cache.index == b) {
      std::memcpy(buf_, cache.buf, bytes);
      if (decode(b)) return &block_;  // verified when stored; decode() checks it again anyway
      cache.valid = false;
    }
  }
  // A block that does not check out may mean the file changed under the open handle: reopen,
  // which compares the header, and read once more.
  const size_t offset = pack_->blocks_offset_ + b * bytes;
  bool ok = pack_->read(offset, buf_, bytes) && decode(b);
  if (!ok) {
    pack_->close_file();
    ok = pack_->read(offset, buf_, bytes) && decode(b);
    if (!ok && !pack_->stale_.load()) pack_->bad_blocks_.fetch_add(1);
  }
  if (!ok) {
    block_ = {};
    failed_ = true;
    return nullptr;
  }
  if (use_cache_) {
    std::lock_guard<std::mutex> lock(cache.mutex);
    if (!cache.buf) cache.buf = static_cast<uint8_t*>(psram_malloc(bytes));
    if (cache.buf) {
      std::memcpy(cache.buf, buf_, bytes);
      cache.index = b;
      cache.valid = true;
    }
  }
  return &block_;
}

bool BlockReader::decode(size_t b) {
  const size_t bytes = pack_->block_bytes_;
  if (crc32_update(0, buf_, bytes - kBlockCrcBytes) != rd_u32(buf_ + bytes - kBlockCrcBytes)) {
    return false;
  }
  const size_t count = rd_u16(buf_);
  const size_t str_bytes = rd_u16(buf_ + 2);
  if (count != pack_->block_records_[b] || count == 0 || kBlockHeadBytes + count * kRecordBytes + str_bytes > bytes - kBlockCrcBytes) {
    return false;
  }
  const uint8_t mask = pack_->category_mask_[b];
  Block blk{};
  blk.index = b;
  blk.count = count;
  blk.records = buf_ + kBlockHeadBytes;
  blk.strings = reinterpret_cast<const char*>(blk.records + count * kRecordBytes);
  blk.string_bytes = str_bytes;
  if (str_bytes > 0 && blk.strings[str_bytes - 1] != '\0') return false;
  uint32_t prev = 0;
  for (size_t i = 0; i < count; ++i) {
    const Record r = blk.record(i);
    if (r.freq_hz < prev || (i == 0 && r.freq_hz != pack_->first_freq_[b]) ||
        (i + 1 == count && r.freq_hz != pack_->last_freq_[b]) ||
        (pack_->service_count_ > 0 && r.service_idx >= pack_->service_count_) ||
        r.callsign_off >= str_bytes || r.entity_off >= str_bytes ||
        (category_bit(r.category) & mask) != category_bit(r.category)) {
      return false;
    }
    prev = r.freq_hz;
  }
  block_ = blk;
  return true;
}

}  // namespace orcsdr::rf_db::sd_pack

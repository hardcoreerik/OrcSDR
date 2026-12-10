#include "rf_database.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <strings.h>
#include <vector>

#include "dv_sites_csv.hpp"
#include "orcsdr_storage.hpp"
#include "p25_config.hpp"
#include "rf_sd_pack.hpp"

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

#if defined(ESP_PLATFORM)
extern const uint8_t _binary_orcsdr_us_fcc_ordb_z_start[];
extern const uint8_t _binary_orcsdr_us_fcc_ordb_z_end[];
#endif

namespace orcsdr::rf_db {
namespace {

void* psram_malloc(size_t bytes) {
  if (bytes == 0) return nullptr;
#if defined(ESP_PLATFORM)
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (p) return p;
#endif
  return std::malloc(bytes);
}

void psram_free(void* p) {
  if (!p) return;
#if defined(ESP_PLATFORM)
  heap_caps_free(p);
#else
  std::free(p);
#endif
}

template <typename T>
struct PsramVec {
  T* data = nullptr;
  size_t count = 0;
  size_t cap = 0;

  PsramVec() = default;
  ~PsramVec() { clear(); }
  PsramVec(const PsramVec&) = delete;
  PsramVec& operator=(const PsramVec&) = delete;
  PsramVec(PsramVec&& o) noexcept : data(o.data), count(o.count), cap(o.cap) {
    o.data = nullptr;
    o.count = 0;
    o.cap = 0;
  }
  PsramVec& operator=(PsramVec&& o) noexcept {
    if (this != &o) {
      clear();
      swap(o);
    }
    return *this;
  }

  void clear() {
    psram_free(data);
    data = nullptr;
    count = cap = 0;
  }

  bool reserve(size_t n) {
    if (n <= cap) return true;
    T* next = static_cast<T*>(psram_malloc(n * sizeof(T)));
    if (!next) return false;
    if (data && count > 0) std::memcpy(next, data, count * sizeof(T));
    psram_free(data);
    data = next;
    cap = n;
    return true;
  }

  bool push_back(const T& v) {
    if (count >= cap) {
      const size_t next_cap = cap == 0 ? 64 : cap * 2;
      if (!reserve(next_cap)) return false;
    }
    data[count++] = v;
    return true;
  }

  // Room for n elements, growing geometrically (never past limit) when the final size is unknown.
  bool grow_to(size_t n, size_t limit) {
    if (n <= cap) return true;
    size_t doubled = cap == 0 ? 64 : (cap > limit / 2 ? limit : cap * 2);
    if (doubled > limit) doubled = limit;
    return reserve(n > doubled ? n : doubled);
  }

  void swap(PsramVec& o) {
    std::swap(data, o.data);
    std::swap(count, o.count);
    std::swap(cap, o.cap);
  }

  T& operator[](size_t i) { return data[i]; }
  const T& operator[](size_t i) const { return data[i]; }
};

uint16_t rd_u16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t rd_u32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

int32_t rd_i32(const uint8_t* p) {
  return static_cast<int32_t>(rd_u32(p));
}

uint32_t crc32_ieee(const uint8_t* data, size_t len) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
  }
  return crc ^ 0xFFFFFFFFu;
}

// ---------------------------------------------------------------------------
// Self-contained RFC 1951 DEFLATE + zlib/gzip decompressor (zero external symbols)
// ---------------------------------------------------------------------------
struct BitReader {
  const uint8_t* src;
  size_t len;
  size_t byte_pos;
  uint32_t bit_buf;
  int bit_cnt;

  bool ensure(int n) {
    while (bit_cnt < n) {
      if (byte_pos >= len) return false;
      bit_buf |= static_cast<uint32_t>(src[byte_pos++]) << bit_cnt;
      bit_cnt += 8;
    }
    return true;
  }

  uint32_t peek(int n) { return bit_buf & ((1u << n) - 1u); }

  void drop(int n) {
    bit_buf >>= n;
    bit_cnt -= n;
  }

  bool read_bits(int n, uint32_t* out) {
    if (!ensure(n)) return false;
    *out = peek(n);
    drop(n);
    return true;
  }

  void align_byte() {
    const int rem = bit_cnt & 7;
    drop(rem);
  }
};

struct HuffTable {
  static constexpr int kMaxBits = 15;
  int counts[kMaxBits + 1]{};
  int symbols[288]{};

  bool build(const int* lengths, int num_syms) {
    std::memset(counts, 0, sizeof(counts));
    for (int i = 0; i < num_syms; ++i) {
      if (lengths[i] < 0 || lengths[i] > kMaxBits) return false;
      counts[lengths[i]]++;
    }
    if (counts[0] == num_syms) return true;
    int left = 1;
    for (int len = 1; len <= kMaxBits; ++len) {
      left <<= 1;
      left -= counts[len];
      if (left < 0) return false;
    }
    int offs[kMaxBits + 1]{};
    for (int len = 1; len < kMaxBits; ++len) {
      offs[len + 1] = offs[len] + counts[len];
    }
    for (int sym = 0; sym < num_syms; ++sym) {
      if (lengths[sym] != 0) {
        symbols[offs[lengths[sym]]++] = sym;
      }
    }
    return true;
  }

  bool decode(BitReader& br, int* out_sym) const {
    int code = 0;
    int first = 0;
    int index = 0;
    for (int len = 1; len <= kMaxBits; ++len) {
      uint32_t bit = 0;
      if (!br.read_bits(1, &bit)) return false;
      code |= static_cast<int>(bit);
      const int count = counts[len];
      if (code - count < first) {
        *out_sym = symbols[index + (code - first)];
        return true;
      }
      index += count;
      first += count;
      first <<= 1;
      code <<= 1;
    }
    return false;
  }
};

// Working tables for one inflate. Heap, not stack: together they are about 5 KB.
struct InflateScratch {
  HuffTable lit_tab, dist_tab, cl_tab;
  int lens[320];
};

struct InflateScratchOwner {
  InflateScratch* s = static_cast<InflateScratch*>(psram_malloc(sizeof(InflateScratch)));
  ~InflateScratchOwner() { psram_free(s); }
};

// Given the first kSizeProbeBytes of output, returns the exact total output size, or 0 when it
// cannot tell. Lets the decoder reserve its output once instead of growing it by doubling.
using OutputSizer = uint64_t (*)(const uint8_t* head, size_t len);
constexpr size_t kSizeProbeBytes = 32;

bool inflate_raw(const uint8_t* src, size_t src_len, PsramVec<uint8_t>& out, size_t max_out,
                 bool* out_of_memory = nullptr, OutputSizer sizer = nullptr) {
  const InflateScratchOwner scratch;
  if (!scratch.s) {
    if (out_of_memory) *out_of_memory = true;
    return false;
  }
  bool sized = sizer == nullptr || out.cap >= max_out;
  const auto probe_size = [&]() -> bool {
    if (sized || out.count < kSizeProbeBytes) return true;
    sized = true;
    // A header that lies is left for the parser to reject with its precise reason: only a
    // plausible size is reserved, and output past it still grows the buffer.
    const uint64_t exact = sizer(out.data, out.count);
    if (exact <= out.count || exact > max_out) return true;
    if (!out.reserve(static_cast<size_t>(exact))) {
      if (out_of_memory) *out_of_memory = true;
      return false;
    }
    return true;
  };
  HuffTable& lit_tab = scratch.s->lit_tab;
  HuffTable& dist_tab = scratch.s->dist_tab;
  HuffTable& cl_tab = scratch.s->cl_tab;
  int* const lens = scratch.s->lens;
  BitReader br{src, src_len, 0, 0, 0};
  static constexpr int kLenBase[29] = {
      3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
      35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  static constexpr int kLenExtra[29] = {
      0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
      3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static constexpr int kDistBase[30] = {
      1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
      257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  static constexpr int kDistExtra[30] = {
      0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
      7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
  static constexpr int kCodeOrder[19] = {
      16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

  uint32_t bfinal = 0;
  do {
    uint32_t btype = 0;
    if (!br.read_bits(1, &bfinal) || !br.read_bits(2, &btype)) return false;

    if (btype == 0) {
      br.align_byte();
      if (br.byte_pos + 4 > br.len) return false;
      const uint16_t len = rd_u16(br.src + br.byte_pos);
      const uint16_t nlen = rd_u16(br.src + br.byte_pos + 2);
      br.byte_pos += 4;
      if ((len ^ 0xFFFFu) != nlen) return false;
      if (br.byte_pos + len > br.len || out.count + len > max_out) return false;
      if (!out.grow_to(out.count + len, max_out)) return false;
      std::memcpy(out.data + out.count, br.src + br.byte_pos, len);
      out.count += len;
      br.byte_pos += len;
      if (!probe_size()) return false;
      continue;
    }

    if (btype == 1) {
      for (int i = 0; i <= 143; ++i) lens[i] = 8;
      for (int i = 144; i <= 255; ++i) lens[i] = 9;
      for (int i = 256; i <= 279; ++i) lens[i] = 7;
      for (int i = 280; i <= 287; ++i) lens[i] = 8;
      if (!lit_tab.build(lens, 288)) return false;
      for (int i = 0; i < 32; ++i) lens[i] = 5;
      if (!dist_tab.build(lens, 32)) return false;
    } else if (btype == 2) {
      uint32_t hlit = 0, hdist = 0, hclen = 0;
      if (!br.read_bits(5, &hlit) || !br.read_bits(5, &hdist) || !br.read_bits(4, &hclen)) return false;
      hlit += 257;
      hdist += 1;
      hclen += 4;
      if (hlit > 286 || hdist > 30) return false;

      int cl_lens[19]{};
      for (uint32_t i = 0; i < hclen; ++i) {
        uint32_t v = 0;
        if (!br.read_bits(3, &v)) return false;
        cl_lens[kCodeOrder[i]] = static_cast<int>(v);
      }
      if (!cl_tab.build(cl_lens, 19)) return false;

      const uint32_t total_codes = hlit + hdist;
      uint32_t idx = 0;
      while (idx < total_codes) {
        int sym = 0;
        if (!cl_tab.decode(br, &sym)) return false;
        if (sym < 16) {
          lens[idx++] = sym;
        } else {
          int rep = 0, val = 0;
          uint32_t extra = 0;
          if (sym == 16) {
            if (idx == 0 || !br.read_bits(2, &extra)) return false;
            val = lens[idx - 1];
            rep = 3 + static_cast<int>(extra);
          } else if (sym == 17) {
            if (!br.read_bits(3, &extra)) return false;
            rep = 3 + static_cast<int>(extra);
          } else {
            if (!br.read_bits(7, &extra)) return false;
            rep = 11 + static_cast<int>(extra);
          }
          if (idx + static_cast<uint32_t>(rep) > total_codes) return false;
          for (int k = 0; k < rep; ++k) lens[idx++] = val;
        }
      }
      if (!lit_tab.build(lens, static_cast<int>(hlit)) ||
          !dist_tab.build(lens + hlit, static_cast<int>(hdist))) {
        return false;
      }
    } else {
      return false;
    }

    while (true) {
      int sym = 0;
      if (!lit_tab.decode(br, &sym)) return false;
      if (sym < 256) {
        if (out.count >= max_out) return false;
        if (!out.grow_to(out.count + 1, max_out)) return false;
        out.data[out.count++] = static_cast<uint8_t>(sym);
        if (!probe_size()) return false;
      } else if (sym == 256) {
        break;
      } else {
        const int lidx = sym - 257;
        if (lidx < 0 || lidx >= 29) return false;
        uint32_t extra = 0;
        if (kLenExtra[lidx] > 0 && !br.read_bits(kLenExtra[lidx], &extra)) return false;
        const size_t match_len = static_cast<size_t>(kLenBase[lidx] + static_cast<int>(extra));

        int dsym = 0;
        if (!dist_tab.decode(br, &dsym) || dsym < 0 || dsym >= 30) return false;
        uint32_t dextra = 0;
        if (kDistExtra[dsym] > 0 && !br.read_bits(kDistExtra[dsym], &dextra)) return false;
        const size_t dist = static_cast<size_t>(kDistBase[dsym] + static_cast<int>(dextra));
        if (dist == 0 || dist > out.count || out.count + match_len > max_out) return false;
        if (!out.grow_to(out.count + match_len, max_out)) return false;
        for (size_t k = 0; k < match_len; ++k) {
          out.data[out.count] = out.data[out.count - dist];
          out.count++;
        }
        if (!probe_size()) return false;
      }
    }
  } while (!bfinal);
  return true;
}

bool decompress_zlib_or_gzip(const uint8_t* src, size_t len, PsramVec<uint8_t>& out, size_t max_out,
                             OutputSizer sizer = nullptr) {
  out.clear();
  if (!src || len < 6) return false;
  // GZIP (RFC 1952)
  if (src[0] == 0x1F && src[1] == 0x8B && src[2] == 0x08) {
    if (len < 18) return false;
    const uint8_t flg = src[3];
    size_t pos = 10;
    if (flg & 0x04) {
      if (pos + 2 > len) return false;
      pos += 2 + rd_u16(src + pos);
    }
    if (flg & 0x08) {
      while (pos < len && src[pos] != 0) ++pos;
      ++pos;
    }
    if (flg & 0x10) {
      while (pos < len && src[pos] != 0) ++pos;
      ++pos;
    }
    if (flg & 0x02) pos += 2;
    if (pos + 8 > len) return false;
    const size_t deflate_len = len - pos - 8;
    // The trailer's ISIZE is the exact output size of a single-member stream: reserve it once.
    // (A wrong ISIZE only costs a regrow; the stream itself decides the size.)
    const size_t isize = rd_u32(src + len - 4);
    if (isize > 0 && isize <= max_out && !out.reserve(isize)) return false;
    return inflate_raw(src + pos, deflate_len, out, max_out, nullptr, sizer);
  }
  // ZLIB (RFC 1950)
  if ((src[0] & 0x0F) == 0x08 && (((static_cast<uint16_t>(src[0]) << 8) | src[1]) % 31) == 0) {
    size_t pos = 2;
    if (src[1] & 0x20) pos += 4;
    if (pos + 4 > len) return false;
    return inflate_raw(src + pos, len - pos - 4, out, max_out, nullptr, sizer);
  }
  return false;
}

// ---------------------------------------------------------------------------
// In-PSRAM ORDB v1 tables
// ---------------------------------------------------------------------------
struct OrdbState {
  uint8_t state_fips;
  char abbr[3];
  uint32_t name_off;
};

struct OrdbCounty {
  uint32_t county_fips;
  int32_t lat_e4;
  int32_t lon_e4;
  uint32_t name_off;
};

struct OrdbRecord {
  uint32_t freq_hz;
  uint32_t county_fips;
  uint8_t state_fips;
  uint8_t service_idx;
  uint8_t category;
  uint8_t mod_tag;
  uint32_t callsign_off;
  uint32_t entity_off;
};

struct OrdbStore {
  PsramVec<uint8_t> raw;
  PsramVec<OrdbState> states;
  PsramVec<OrdbCounty> counties;
  PsramVec<OrdbRecord> records;
  const char* strings = nullptr;
  size_t string_bytes = 0;
  char services[256][8]{};
  size_t service_count = 0;
  uint32_t source_date = 0;
  bool loaded = false;

  void clear() {
    states.clear();
    counties.clear();
    records.clear();
    raw.clear();
    strings = nullptr;
    string_bytes = 0;
    service_count = 0;
    source_date = 0;
    loaded = false;
  }

  void swap(OrdbStore& o) {
    raw.swap(o.raw);
    states.swap(o.states);
    counties.swap(o.counties);
    records.swap(o.records);
    std::swap(strings, o.strings);
    std::swap(string_bytes, o.string_bytes);
    for (size_t i = 0; i < 256; ++i) {
      for (size_t j = 0; j < 8; ++j) std::swap(services[i][j], o.services[i][j]);
    }
    std::swap(service_count, o.service_count);
    std::swap(source_date, o.source_date);
    std::swap(loaded, o.loaded);
  }

  const char* str(uint32_t off) const {
    if (!strings || off >= string_bytes) return "";
    return strings + off;
  }
};

struct SdRecord {
  uint32_t freq_hz = 0;
  uint32_t county_fips = 0;
  uint8_t state_fips = 0;
  Category category = Category::lmr;
  ModTag mod_tag = ModTag::nfm;
  char callsign[12]{};
  char entity_name[44]{};
  char service_code[8]{};
  char system_id[32]{};
  uint16_t nac = 0;
};

// One entry of a website builder by_area file: only a county and a frequency, so it stays 8 bytes.
struct AreaFreq {
  uint32_t freq_hz;
  uint32_t county_fips;
};
constexpr size_t kMaxAreaFreqs = 65536;  // the largest state (TX) has about 53,000

// Guards every table below. SD I/O never happens while it is held: the SD pack's blocks are
// read with no lock and only then handed to code that takes it (see scan_pack).
std::mutex g_db_mutex;
OrdbStore g_builtin;
using PackPtr = std::shared_ptr<sd_pack::Pack>;
PackPtr g_sd_pack;  // block-format SD pack: index in PSRAM, records on the card
std::vector<SdRecord> g_sd_user;
PsramVec<AreaFreq> g_sd_area;
uint8_t g_sd_area_state = 0;
// A load can fail for lack of PSRAM as well as for bad data, so try a few times before giving up.
constexpr uint8_t kBuiltinLoadAttempts = 3;
uint8_t g_builtin_failures = 0;
// Bumped on every successful built-in load: the SD pack may use the built-in county table only
// while the list it was compared with is still the one loaded.
uint32_t g_builtin_generation = 0;
bool g_pack_county_sharing = true;  // tests switch it off to exercise the SD county table path
bool g_sd_pack_wanted = false;      // a pack was uploaded while none was loaded
bool g_sd_pack_rejected = false;    // a pack file is on the card but could not be used at load
bool g_sd_pack_deferred = false;    // left for load_deferred_sd_pack(): queries do not open it
uint32_t g_sd_file_generation = 0;  // bumped each time the app says the card's database files change
char g_deferred_area_abbr[3]{};     // by_area fallback to read if the deferred pack turns out unusable
std::atomic<const char*> g_ordb_error{"ok"};

bool ordb_fail(const char* why) {
  g_ordb_error.store(why);
  return false;
}

// Exact unpacked size of an ORDB v1 buffer from its header counts (0 when not ORDB v1).
uint64_t ordb_exact_size(const uint8_t* p, size_t n) {
  if (n < 32 || std::memcmp(p, "ORDB", 4) != 0 || rd_u16(p + 4) != 1) return 0;
  return 32ull + static_cast<uint64_t>(rd_u32(p + 24)) * 8ull +
         static_cast<uint64_t>(rd_u16(p + 8)) * 8ull + static_cast<uint64_t>(rd_u16(p + 10)) * 16ull +
         static_cast<uint64_t>(rd_u32(p + 12)) * 20ull + static_cast<uint64_t>(rd_u32(p + 16));
}

bool parse_ordb_buffer(OrdbStore& store) {
  if (store.raw.count < 32) return ordb_fail("size");
  const uint8_t* p = store.raw.data;
  if (std::memcmp(p, "ORDB", 4) != 0) return ordb_fail("magic");
  const uint16_t ver = rd_u16(p + 4);
  if (ver != 1) return ordb_fail("version");
  const uint16_t state_n = rd_u16(p + 8);
  const uint16_t county_n = rd_u16(p + 10);
  const uint32_t rec_n = rd_u32(p + 12);
  const uint32_t str_bytes = rd_u32(p + 16);
  const uint32_t src_date = rd_u32(p + 20);
  const uint32_t svc_n = rd_u32(p + 24);
  const uint32_t expected_crc = rd_u32(p + 28);

  // Exact-size check first, in 64-bit, from the uncapped header counts (no 32-bit wrap possible).
  const uint64_t need = 32ull +
                        static_cast<uint64_t>(svc_n) * 8ull +
                        static_cast<uint64_t>(state_n) * 8ull +
                        static_cast<uint64_t>(county_n) * 16ull +
                        static_cast<uint64_t>(rec_n) * 20ull +
                        static_cast<uint64_t>(str_bytes);
  if (need != static_cast<uint64_t>(store.raw.count)) return ordb_fail("size");
  if (svc_n > 256u || state_n > 128u || county_n > 4096u ||
      rec_n > 200000u || str_bytes > 4u * 1024u * 1024u) {
    return ordb_fail("cap");
  }
  if (crc32_ieee(p + 32, store.raw.count - 32) != expected_crc) return ordb_fail("crc");
  if ((state_n > 0 || county_n > 0 || rec_n > 0) && str_bytes == 0) return ordb_fail("strings");
  if (str_bytes > 0 && p[store.raw.count - 1] != '\0') return ordb_fail("strings");

  size_t off = 32;
  store.service_count = svc_n;
  for (size_t i = 0; i < svc_n; ++i) {
    std::memcpy(store.services[i], p + off, 8);
    store.services[i][7] = '\0';
    off += 8;
  }

  if (!store.states.reserve(state_n)) return ordb_fail("memory");
  store.states.count = state_n;
  for (size_t i = 0; i < state_n; ++i) {
    OrdbState& s = store.states[i];
    s.state_fips = p[off];
    s.abbr[0] = static_cast<char>(p[off + 1]);
    s.abbr[1] = static_cast<char>(p[off + 2]);
    s.abbr[2] = '\0';
    s.name_off = rd_u32(p + off + 4);
    if (s.name_off >= str_bytes) return ordb_fail("bounds");
    off += 8;
  }

  if (!store.counties.reserve(county_n)) return ordb_fail("memory");
  store.counties.count = county_n;
  for (size_t i = 0; i < county_n; ++i) {
    OrdbCounty& c = store.counties[i];
    c.county_fips = rd_u32(p + off);
    c.lat_e4 = rd_i32(p + off + 4);
    c.lon_e4 = rd_i32(p + off + 8);
    c.name_off = rd_u32(p + off + 12);
    if (c.name_off >= str_bytes) return ordb_fail("bounds");
    off += 16;
  }

  if (!store.records.reserve(rec_n)) return ordb_fail("memory");
  store.records.count = rec_n;
  uint32_t prev_freq = 0;
  for (size_t i = 0; i < rec_n; ++i) {
    OrdbRecord& r = store.records[i];
    r.freq_hz = rd_u32(p + off);
    if (i > 0 && r.freq_hz < prev_freq) return ordb_fail("order");
    prev_freq = r.freq_hz;
    r.county_fips = rd_u32(p + off + 4);
    r.state_fips = p[off + 8];
    r.service_idx = p[off + 9];
    if (svc_n > 0 && r.service_idx >= svc_n) return ordb_fail("bounds");
    r.category = p[off + 10];
    r.mod_tag = p[off + 11];
    r.callsign_off = rd_u32(p + off + 12);
    r.entity_off = rd_u32(p + off + 16);
    if (r.callsign_off >= str_bytes || r.entity_off >= str_bytes) return ordb_fail("bounds");
    off += 20;
  }

  store.strings = reinterpret_cast<const char*>(p + off);
  store.string_bytes = str_bytes;
  store.source_date = src_date;
  store.loaded = true;
  g_ordb_error.store("ok");
  return true;
}

bool category_matches_filter(Category cat, ServiceFilter filter) {
  switch (filter) {
    case ServiceFilter::all: return true;
    case ServiceFilter::public_safety:
      return cat == Category::ps_trunked || cat == Category::public_safety;
    case ServiceFilter::pocsag: return cat == Category::pocsag;
    case ServiceFilter::fm_broadcast: return cat == Category::fm_broadcast;
    case ServiceFilter::am_broadcast: return cat == Category::am_broadcast;
    case ServiceFilter::airband: return cat == Category::airband;
    case ServiceFilter::weather: return cat == Category::weather;
  }
  return true;
}

void fill_match_from_ordb(const OrdbStore& store, const OrdbRecord& r, Source src, Match* out) {
  *out = {};
  out->freq_hz = r.freq_hz;
  out->county_fips = r.county_fips;
  out->state_fips = r.state_fips;
  out->category = static_cast<Category>(r.category);
  out->mod_tag = static_cast<ModTag>(r.mod_tag);
  out->source = src;
  std::snprintf(out->callsign, sizeof(out->callsign), "%s", store.str(r.callsign_off));
  std::snprintf(out->entity_name, sizeof(out->entity_name), "%s", store.str(r.entity_off));
  if (r.service_idx < store.service_count) {
    std::snprintf(out->service_code, sizeof(out->service_code), "%s", store.services[r.service_idx]);
  }
}

void fill_match_from_sd(const SdRecord& r, Source src, Match* out) {
  *out = {};
  out->freq_hz = r.freq_hz;
  out->county_fips = r.county_fips;
  out->state_fips = r.state_fips;
  out->category = r.category;
  out->mod_tag = r.mod_tag;
  out->source = src;
  std::snprintf(out->callsign, sizeof(out->callsign), "%s", r.callsign);
  std::snprintf(out->entity_name, sizeof(out->entity_name), "%s", r.entity_name);
  std::snprintf(out->service_code, sizeof(out->service_code), "%s", r.service_code);
  std::snprintf(out->system_id, sizeof(out->system_id), "%s", r.system_id);
}

bool find_county_centroid(const OrdbStore& store, uint32_t county_fips,
                          int32_t* lat_e4, int32_t* lon_e4) {
  if (county_fips == 0) return false;
  for (size_t i = 0; i < store.counties.count; ++i) {
    if (store.counties[i].county_fips == county_fips) {
      *lat_e4 = store.counties[i].lat_e4;
      *lon_e4 = store.counties[i].lon_e4;
      return true;
    }
  }
  return false;
}

bool within_local_radius_km(int32_t lat1_e4, int32_t lon1_e4,
                            int32_t lat2_e4, int32_t lon2_e4, float max_km) {
  const float dlat_km = static_cast<float>(lat2_e4 - lat1_e4) * 0.011132f;
  const float lat1_rad = static_cast<float>(lat1_e4) * 1e-4f * 0.0174532925f;
  const float dlon_km = static_cast<float>(lon2_e4 - lon1_e4) * 0.011132f * std::cos(lat1_rad);
  return (dlat_km * dlat_km + dlon_km * dlon_km) <= (max_km * max_km);
}

int score_candidate(uint32_t rec_freq, uint8_t rec_sfips, uint32_t rec_cfips,
                    uint32_t target_freq, uint8_t state_fips, uint32_t county_fips) {
  int score = 0;
  if (county_fips != 0 && rec_cfips == county_fips) score += 10000;
  else if (state_fips != 0 && rec_sfips == state_fips) score += 5000;
  else if (rec_sfips == 0 && rec_cfips == 0) score += 2000;  // national (e.g., NOAA WX)
  const uint32_t diff = rec_freq > target_freq ? (rec_freq - target_freq) : (target_freq - rec_freq);
  score -= static_cast<int>(std::min<uint32_t>(diff, 4000u));
  return score;
}

bool lookup_in_ordb(const OrdbStore& store, Source src, uint32_t freq_hz,
                    uint8_t state_fips, uint32_t county_fips, uint32_t tol_hz, Match* out) {
  if (!store.loaded || store.records.count == 0) return false;
  const uint32_t lo_f = freq_hz > tol_hz ? freq_hz - tol_hz : 0u;
  const uint32_t hi_f = freq_hz <= UINT32_MAX - tol_hz ? freq_hz + tol_hz : UINT32_MAX;

  const OrdbRecord* begin = store.records.data;
  const OrdbRecord* end = store.records.data + store.records.count;
  const OrdbRecord* it = std::lower_bound(begin, end, lo_f,
      [](const OrdbRecord& r, uint32_t f) { return r.freq_hz < f; });

  int32_t user_lat_e4 = 0, user_lon_e4 = 0;
  const bool have_user_pos =
      (county_fips != 0) && find_county_centroid(store, county_fips, &user_lat_e4, &user_lon_e4);

  const OrdbRecord* best = nullptr;
  int best_score = -1000000;
  for (; it != end && it->freq_hz <= hi_f; ++it) {
    if (state_fips != 0 && it->state_fips != 0 && it->state_fips != state_fips) continue;
    if (have_user_pos && it->county_fips != 0 && it->county_fips != county_fips) {
      int32_t rec_lat_e4 = 0, rec_lon_e4 = 0;
      if (find_county_centroid(store, it->county_fips, &rec_lat_e4, &rec_lon_e4) &&
          !within_local_radius_km(user_lat_e4, user_lon_e4, rec_lat_e4, rec_lon_e4, 80.0f)) {
        continue;
      }
    }
    const int sc = score_candidate(it->freq_hz, it->state_fips, it->county_fips,
                                   freq_hz, state_fips, county_fips);
    if (!best || sc > best_score) {
      best = it;
      best_score = sc;
    }
  }
  if (!best) return false;
  fill_match_from_ordb(store, *best, src, out);
  return true;
}

bool lookup_in_sd_vec(const std::vector<SdRecord>& vec, Source src, uint32_t freq_hz,
                      uint8_t state_fips, uint32_t county_fips, uint32_t tol_hz, Match* out) {
  if (vec.empty()) return false;
  const uint32_t lo_f = freq_hz > tol_hz ? freq_hz - tol_hz : 0u;
  const uint32_t hi_f = freq_hz <= UINT32_MAX - tol_hz ? freq_hz + tol_hz : UINT32_MAX;
  auto it = std::lower_bound(vec.begin(), vec.end(), lo_f,
      [](const SdRecord& r, uint32_t f) { return r.freq_hz < f; });
  const SdRecord* best = nullptr;
  int best_score = -1000000;
  for (; it != vec.end() && it->freq_hz <= hi_f; ++it) {
    if (state_fips != 0 && it->state_fips != 0 && it->state_fips != state_fips) continue;
    const int sc = score_candidate(it->freq_hz, it->state_fips, it->county_fips,
                                   freq_hz, state_fips, county_fips);
    if (!best || sc > best_score) {
      best = &(*it);
      best_score = sc;
    }
  }
  if (!best) return false;
  fill_match_from_sd(*best, src, out);
  return true;
}

bool lookup_in_area(uint32_t freq_hz, uint8_t state_fips, uint32_t county_fips, uint32_t tol_hz, Match* out) {
  if (g_sd_area.count == 0 || (state_fips != 0 && state_fips != g_sd_area_state)) return false;
  const uint32_t lo_f = freq_hz > tol_hz ? freq_hz - tol_hz : 0u;
  const uint32_t hi_f = freq_hz <= UINT32_MAX - tol_hz ? freq_hz + tol_hz : UINT32_MAX;
  const AreaFreq* const end = g_sd_area.data + g_sd_area.count;
  const AreaFreq* it = std::lower_bound(static_cast<const AreaFreq*>(g_sd_area.data), end, lo_f,
      [](const AreaFreq& r, uint32_t f) { return r.freq_hz < f; });
  const AreaFreq* best = nullptr;
  int best_score = -1000000;
  for (; it != end && it->freq_hz <= hi_f; ++it) {
    const int sc = score_candidate(it->freq_hz, g_sd_area_state, it->county_fips, freq_hz, state_fips, county_fips);
    if (!best || sc > best_score) {
      best = it;
      best_score = sc;
    }
  }
  if (!best) return false;
  SdRecord rec{};
  rec.freq_hz = best->freq_hz;
  rec.state_fips = g_sd_area_state;
  rec.county_fips = best->county_fips;
  std::snprintf(rec.callsign, sizeof(rec.callsign), "SD-DB");
  std::snprintf(rec.entity_name, sizeof(rec.entity_name), "SD AREA PACK");
  for (size_t i = 0; i < g_builtin.states.count; ++i) {
    if (g_builtin.states[i].state_fips == g_sd_area_state) {
      std::snprintf(rec.entity_name, sizeof(rec.entity_name), "SD AREA PACK (%s)", g_builtin.states[i].abbr);
    }
  }
  std::snprintf(rec.service_code, sizeof(rec.service_code), "LMR");
  fill_match_from_sd(rec, Source::sd_db_pack, out);
  return true;
}

bool county_centroid_locked(uint32_t county_fips, int32_t* lat_e4, int32_t* lon_e4) {
  for (size_t i = 0; i < g_builtin.counties.count; ++i) {
    if (g_builtin.counties[i].county_fips == county_fips) {
      *lat_e4 = g_builtin.counties[i].lat_e4;
      *lon_e4 = g_builtin.counties[i].lon_e4;
      return true;
    }
  }
  return false;
}

uint8_t filter_category_mask(ServiceFilter filter) {
  const auto bit = [](Category c) { return sd_pack::category_bit(static_cast<uint8_t>(c)); };
  switch (filter) {
    case ServiceFilter::all: return 0xFF;
    case ServiceFilter::public_safety:
      return static_cast<uint8_t>(bit(Category::ps_trunked) | bit(Category::public_safety));
    case ServiceFilter::pocsag: return bit(Category::pocsag);
    case ServiceFilter::fm_broadcast: return bit(Category::fm_broadcast);
    case ServiceFilter::am_broadcast: return bit(Category::am_broadcast);
    case ServiceFilter::airband: return bit(Category::airband);
    case ServiceFilter::weather: return bit(Category::weather);
  }
  return 0xFF;
}

void fill_match_from_pack(const sd_pack::Pack& pack, const sd_pack::Block& blk, const sd_pack::Record& r,
                          Source src, Match* out) {
  *out = {};
  out->freq_hz = r.freq_hz;
  out->county_fips = r.county_fips;
  out->state_fips = r.state_fips;
  out->category = static_cast<Category>(r.category);
  out->mod_tag = static_cast<ModTag>(r.mod_tag);
  out->source = src;
  std::snprintf(out->callsign, sizeof(out->callsign), "%s", blk.str(r.callsign_off));
  std::snprintf(out->entity_name, sizeof(out->entity_name), "%s", blk.str(r.entity_off));
  if (r.service_idx < pack.service_count()) {
    std::snprintf(out->service_code, sizeof(out->service_code), "%s", pack.service(r.service_idx));
  }
}

PackPtr current_pack(bool* broken = nullptr);

// Visits the SD pack's blocks in file order, from the first that can hold lo_hz while a block's
// first frequency is <= hi_hz, skipping blocks with no record in cat_mask's categories.
// prepare(pack) runs first on each attempt, with no lock held, to build whatever depends on that
// pack (county centres, the best candidate so far); it returns whether on_block needs g_db_mutex.
// Each block is read from SD with no lock held, so the mutex is never held across SD I/O.
// If the file on the card turns out to have been replaced (the pack is stale), the new file is
// opened and scanned from the start: `pack` then points at it. That is only done while no block
// has been delivered, unless `restartable` says prepare() undoes what on_block built. on_block
// returns false to stop; use_cache lets lookups reuse the pack's last block. Callers must not hold
// g_db_mutex. Returns false when a wanted block could not be read or the new file could not be
// opened (`pack` is then null): the answer may be incomplete and must not be remembered.
template <typename Prepare, typename Fn>
bool scan_pack(PackPtr& pack, uint32_t lo_hz, uint32_t hi_hz, uint8_t cat_mask, bool use_cache,
               bool restartable, Prepare&& prepare, Fn&& on_block) {
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (!pack) return false;
    const bool lock_db = prepare(pack);
    bool delivered = false;
    sd_pack::BlockReader reader(pack, use_cache);
    for (size_t b = pack->first_block_at_or_after(lo_hz); b < pack->block_count(); ++b) {
      if (pack->first_freq(b) > hi_hz) break;
      if ((pack->category_mask(b) & cat_mask) == 0) continue;
      const sd_pack::Block* blk = reader.load(b);
      if (!blk) continue;
      delivered = true;
      if (lock_db) {
        std::lock_guard<std::mutex> lock(g_db_mutex);
        if (!on_block(*blk)) break;
      } else if (!on_block(*blk)) {
        break;
      }
    }
    if (!reader.failed()) return true;
    if (attempt > 0 || !pack->stale() || (delivered && !restartable)) return false;
    pack = current_pack();
  }
  return false;
}

// County centres for one query on the SD pack. When the pack's county table was found identical
// to the built-in list's at load, and that list is still the one loaded, the built-in table
// answers: the pack keeps no copy. Otherwise the pack's own table is read from SD for this query
// (about 39 KB of PSRAM, freed with the object). If that read fails, the built-in table answers
// instead: nearly every county is in both, so distance filtering still works. Construct without
// g_db_mutex held; find() needs g_db_mutex held when shared().
class PackCentroids {
 public:
  PackCentroids(const PackPtr& pack, bool needed) {
    if (!pack || !needed) return;
    {
      std::lock_guard<std::mutex> lock(g_db_mutex);
      shared_ = g_pack_county_sharing && g_builtin.loaded && pack->builtin_county_match() != 0 &&
                pack->builtin_county_match() == g_builtin_generation;
    }
    if (!shared_) {
      ok_ = pack->read_counties(table_);
      if (!ok_) shared_ = true;  // fall back to the built-in table
    }
  }
  // True when find() uses the built-in table (then it needs g_db_mutex held).
  bool shared() const { return shared_; }
  // False when the SD table could not be read and the built-in one stood in: the answer may
  // differ slightly from the pack's own, so it is not remembered.
  bool ok() const { return ok_; }
  bool find(uint32_t county_fips, int32_t* lat_e4, int32_t* lon_e4) const {
    return shared_ ? find_county_centroid(g_builtin, county_fips, lat_e4, lon_e4)
                   : table_.find(county_fips, lat_e4, lon_e4);
  }

 private:
  bool shared_ = false;
  bool ok_ = true;
  sd_pack::CountyTable table_;
};

// The SD pack's PSRAM-side state besides its index: the status line and a memo of the last few
// frequency lookups. Screens ask for the tuned frequency's label on every refresh; the memo
// answers those repeats without touching the card. Allocated in PSRAM on first use (internal RAM
// is kept free); guarded by g_db_mutex.
struct PackLookupMemo {
  uint32_t serial;  // 0 = empty
  uint32_t freq_hz, tol_hz, county_fips;
  uint8_t state_fips;
  bool found;
  Match match;
};
constexpr size_t kPackMemoSlots = 4;
struct SdPackState {
  char status[192];
  PackLookupMemo memo[kPackMemoSlots];
  size_t memo_next;
};
SdPackState* g_pack_state = nullptr;

SdPackState* pack_state_locked() {
  if (!g_pack_state) {
    void* mem = psram_malloc(sizeof(SdPackState));
    if (!mem) return nullptr;
    std::memset(mem, 0, sizeof(SdPackState));
    g_pack_state = static_cast<SdPackState*>(mem);
    std::snprintf(g_pack_state->status, sizeof(g_pack_state->status), "none");
  }
  return g_pack_state;
}

void clear_pack_memo_locked() {
  if (g_pack_state) {
    for (auto& slot : g_pack_state->memo) slot.serial = 0;
  }
}

// lookup_in_ordb over the SD pack: same filters, scores and first-best tie rule, in the same
// record order. Reads the one or two blocks that hold [freq - tol, freq + tol] (none when the
// same question was just asked).
bool lookup_in_pack(PackPtr pack, Source src, uint32_t freq_hz, uint8_t state_fips,
                    uint32_t county_fips, uint32_t tol_hz, Match* out) {
  if (!pack || pack->record_count() == 0) return false;
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    if (g_pack_state) {
      for (const auto& slot : g_pack_state->memo) {
        if (slot.serial == pack->serial() && slot.freq_hz == freq_hz && slot.tol_hz == tol_hz &&
            slot.county_fips == county_fips && slot.state_fips == state_fips) {
          if (slot.found) {
            *out = slot.match;
            out->source = src;
          }
          return slot.found;
        }
      }
    }
  }
  const uint32_t lo_f = freq_hz > tol_hz ? freq_hz - tol_hz : 0u;
  const uint32_t hi_f = freq_hz <= UINT32_MAX - tol_hz ? freq_hz + tol_hz : UINT32_MAX;
  std::optional<PackCentroids> centroids;
  int32_t user_lat_e4 = 0, user_lon_e4 = 0;
  bool have_user_pos = false;
  bool found = false;
  int best_score = -1000000;
  // Everything here belongs to one pack: a replaced file starts the question again.
  const auto prepare = [&](const PackPtr& p) {
    found = false;
    best_score = -1000000;
    have_user_pos = false;
    centroids.emplace(p, county_fips != 0);
    if (county_fips != 0) {
      if (centroids->shared()) {
        std::lock_guard<std::mutex> lock(g_db_mutex);
        have_user_pos = centroids->find(county_fips, &user_lat_e4, &user_lon_e4);
      } else {
        have_user_pos = centroids->find(county_fips, &user_lat_e4, &user_lon_e4);
      }
    }
    return centroids->shared();
  };
  const bool complete = scan_pack(pack, lo_f, hi_f, 0xFF, true, true, prepare, [&](const sd_pack::Block& blk) {
    for (size_t i = blk.lower_bound(lo_f); i < blk.count; ++i) {
      const sd_pack::Record r = blk.record(i);
      if (r.freq_hz > hi_f) return false;
      if (state_fips != 0 && r.state_fips != 0 && r.state_fips != state_fips) continue;
      if (have_user_pos && r.county_fips != 0 && r.county_fips != county_fips) {
        int32_t rec_lat_e4 = 0, rec_lon_e4 = 0;
        if (centroids->find(r.county_fips, &rec_lat_e4, &rec_lon_e4) &&
            !within_local_radius_km(user_lat_e4, user_lon_e4, rec_lat_e4, rec_lon_e4, 80.0f)) {
          continue;
        }
      }
      const int sc = score_candidate(r.freq_hz, r.state_fips, r.county_fips, freq_hz, state_fips, county_fips);
      if (!found || sc > best_score) {
        found = true;
        best_score = sc;
        fill_match_from_pack(*pack, blk, r, src, out);
      }
    }
    return true;
  });
  // Replaced during the scan (twice, or by a file that cannot be used): a candidate from a pack
  // that is gone is not an answer; the built-in list gives one.
  if (!pack || pack->stale()) return false;
  // Remember only a complete answer: a block that could not be read (SD busy, file replaced)
  // must not leave the frequency unnamed until the user retunes.
  if (complete && centroids->ok()) {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    if (SdPackState* st = pack_state_locked()) {
      PackLookupMemo& slot = st->memo[st->memo_next++ % kPackMemoSlots];
      slot.serial = pack->serial();
      slot.freq_hz = freq_hz;
      slot.tol_hz = tol_hz;
      slot.county_fips = county_fips;
      slot.state_fips = state_fips;
      slot.found = found;
      if (found) slot.match = *out;
    }
  }
  return found;
}

void log_sd_pack_status(const char* text) {
#if defined(ESP_PLATFORM)
  std::printf("[rf_db] SD pack: %s\n", text);
#else
  (void)text;
#endif
}

bool read_file_to_vec(orcsdr::storage::FileSystem& fs, const char* path,
                      PsramVec<uint8_t>& out, size_t max_bytes) {
  out.clear();
  if (!fs.exists(path)) return false;
  File f = fs.open(path, FILE_READ);
  if (!f) return false;
  const size_t sz = f.size();
  if (sz == 0 || sz > max_bytes) {
    f.close();
    return false;
  }
  if (!out.reserve(sz)) {
    f.close();
    return false;
  }
  size_t got = 0;
  while (got < sz) {
    const size_t n = f.read(out.data + got, sz - got);
    if (n == 0) break;
    got += n;
  }
  f.close();
  out.count = got;
  return got == sz;
}

bool ensure_builtin_loaded_locked() {
  if (g_builtin.loaded) return true;
  if (g_builtin_failures >= kBuiltinLoadAttempts) return false;
#if defined(ESP_PLATFORM)
  const size_t len = static_cast<size_t>(_binary_orcsdr_us_fcc_ordb_z_end - _binary_orcsdr_us_fcc_ordb_z_start);
  g_builtin.clear();
  if (!decompress_zlib_or_gzip(_binary_orcsdr_us_fcc_ordb_z_start, len, g_builtin.raw, 4u * 1024u * 1024u,
                               ordb_exact_size)) {
    g_builtin.clear();
    ++g_builtin_failures;
    ordb_fail("decompress");
    return false;
  }
  if (!parse_ordb_buffer(g_builtin)) {
    g_builtin.clear();
    ++g_builtin_failures;
    return false;
  }
  ++g_builtin_generation;
  return true;
#else
  return false;
#endif
}

bool find_area_names_locked(uint8_t state_fips, uint32_t county_fips, AreaInfo* out) {
  if (!out) return false;
  *out = {};
  ensure_builtin_loaded_locked();
  out->state_fips = state_fips;
  out->county_fips = county_fips;
  if (!g_builtin.loaded) return false;

  for (size_t i = 0; i < g_builtin.states.count; ++i) {
    if (g_builtin.states[i].state_fips == state_fips) {
      std::snprintf(out->state_abbr, sizeof(out->state_abbr), "%s", g_builtin.states[i].abbr);
      std::snprintf(out->state_name, sizeof(out->state_name), "%s", g_builtin.str(g_builtin.states[i].name_off));
      break;
    }
  }
  if (county_fips != 0) {
    for (size_t i = 0; i < g_builtin.counties.count; ++i) {
      if (g_builtin.counties[i].county_fips == county_fips) {
        std::snprintf(out->county_name, sizeof(out->county_name), "%s", g_builtin.str(g_builtin.counties[i].name_off));
        break;
      }
    }
  }
  if (out->county_name[0] && out->state_abbr[0]) {
    std::snprintf(out->label, sizeof(out->label), "%s, %s", out->county_name, out->state_abbr);
  } else if (out->state_name[0]) {
    std::snprintf(out->label, sizeof(out->label), "%s", out->state_name);
  }
  return out->state_abbr[0] != '\0';
}

}  // namespace

bool inflate_exact(const uint8_t* src, size_t src_len, uint8_t* out, size_t out_len, bool* out_of_memory) {
  if (out_of_memory) *out_of_memory = false;
  if (!src || !out || out_len == 0) return false;
  PsramVec<uint8_t> raw;
  // Reserve the final size first so the decoder never has to grow and copy.
  if (!raw.reserve(out_len)) {
    if (out_of_memory) *out_of_memory = true;
    return false;
  }
  if (src_len < 6 || (src[0] & 0x0F) != 0x08 || (src[1] & 0x20) != 0 ||
      ((static_cast<uint16_t>(src[0]) << 8) | src[1]) % 31 != 0) {
    return false;
  }
  if (!inflate_raw(src + 2, src_len - 6, raw, out_len, out_of_memory) || raw.count != out_len) return false;
  std::memcpy(out, raw.data, out_len);
  return true;
}

uint32_t crc32(const uint8_t* data, size_t len) { return crc32_ieee(data, len); }

bool init_builtin(const uint8_t* compressed_data, size_t compressed_len) {
  OrdbStore next;
  // 8 MB so host tests can load a full SD-size ORDB as the reference for SD pack parity checks.
  if (!decompress_zlib_or_gzip(compressed_data, compressed_len, next.raw, 8u * 1024u * 1024u,
                               ordb_exact_size)) {
    ordb_fail("decompress");
    return false;
  }
  if (!parse_ordb_buffer(next)) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_db_mutex);
  g_builtin.swap(next);
  g_builtin_failures = 0;
  ++g_builtin_generation;
  return true;
}

const char* last_ordb_error() { return g_ordb_error.load(); }

bool ensure_builtin_loaded() {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  return ensure_builtin_loaded_locked();
}

void shutdown() {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  g_builtin.clear();
  g_builtin_failures = 0;
  g_sd_pack.reset();
  g_sd_pack_wanted = false;
  g_sd_pack_rejected = false;
  g_sd_pack_deferred = false;
  if (g_pack_state) {
    psram_free(g_pack_state);
    g_pack_state = nullptr;
  }
  g_sd_user.clear();
  g_sd_area.clear();
  g_sd_area_state = 0;
}

namespace {

// Opens /orcsdr/db/us_fcc.orpk and reads its county table (for the comparison in
// publish_pack_locked), with no lock held. Writes the status line; nullptr when there is no
// usable pack.
PackPtr open_pack_from_card(const orcsdr::storage::FileSystem& fs, sd_pack::CountyTable& counties,
                            char* status, size_t cap, bool* unusable) {
  const char* why = "ok";
  PackPtr pack = sd_pack::Pack::open(fs, sd_pack::kPath, &why);
  if (pack && !pack->read_counties(counties)) {
    pack.reset();
    why = "read";
  }
  const bool missing = !pack && std::strcmp(why, "missing") == 0;
  *unusable = !pack && !missing;
  if (pack) {
    std::snprintf(status, cap, "%s: %u records in %u blocks, %u bytes PSRAM", sd_pack::kPath,
                  static_cast<unsigned>(pack->record_count()), static_cast<unsigned>(pack->block_count()),
                  static_cast<unsigned>(pack->ram_bytes()));
  } else if (!missing) {
    std::snprintf(status, cap, "%s rejected (%s), not used", sd_pack::kPath, why);
  } else if (fs.exists(sd_pack::kLegacyPath)) {
    std::snprintf(status, cap,
                  "%s is the old whole-file format and is ignored; convert it to us_fcc.orpk with "
                  "tools/fcc_database/sd_pack_format.py",
                  sd_pack::kLegacyPath);
  } else {
    std::snprintf(status, cap, "none");
  }
  return pack;
}

// Makes `next` the SD pack (the previous one is left in `next`, to be freed after the lock is
// released). Needs g_db_mutex held. If the pack's county table is the built-in list's (count,
// order, every centre), queries use the built-in table and the pack holds none; else they read
// the pack's table from SD.
void publish_pack_locked(PackPtr& next, const sd_pack::CountyTable& counties, char* status, size_t cap) {
  if (next) {
    ensure_builtin_loaded_locked();
    bool same = g_builtin.loaded && g_builtin.counties.count == counties.count();
    for (size_t i = 0; same && i < counties.count(); ++i) {
      const OrdbCounty& c = g_builtin.counties[i];
      same = c.county_fips == counties.fips(i) && c.lat_e4 == counties.lat_e4(i) && c.lon_e4 == counties.lon_e4(i);
    }
    if (same) next->set_builtin_county_match(g_builtin_generation);
    const size_t used = std::strlen(status);
    std::snprintf(status + used, cap - used, "; counties %s",
                  same ? "shared with the built-in list" : "read from SD per query");
  }
  g_sd_pack.swap(next);
  g_sd_pack_wanted = false;
  clear_pack_memo_locked();
  if (SdPackState* st = pack_state_locked()) {
    std::snprintf(st->status, sizeof(st->status), "%s", status);
  }
}

// The pack file on the card changed since `old` was loaded (sent over USB, card swapped), or a
// pack was uploaded while none was loaded (old is null): open it and publish it, unless another
// query already has. A removed file unloads the pack. A file that is there but cannot be used
// leaves things as they were, with the old index marked stale so it answers nothing, and the next
// query tries again. Returns the pack to use, or nullptr. Must be called without g_db_mutex.
PackPtr reopen_pack(const PackPtr& old, bool* broken, const char* what) {
  const orcsdr::storage::FileSystem fs{};
  char status[160]{};
  sd_pack::CountyTable counties;
  bool unusable = false;
  uint32_t generation = 0;
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    generation = g_sd_file_generation;
  }
  PackPtr next = open_pack_from_card(fs, counties, status, sizeof(status), &unusable);
  PackPtr current;
  bool changed = false;
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    if (g_sd_pack != old) {  // already reopened (or reloaded) by someone else
      if (g_sd_pack && !g_sd_pack->stale()) return g_sd_pack;
      if (broken) *broken = g_sd_pack != nullptr;
      return nullptr;
    }
    if (unusable) {
      SdPackState* st = pack_state_locked();
      changed = st && std::strcmp(st->status, status) != 0;
      if (changed) std::snprintf(st->status, sizeof(st->status), "%s", status);
      if (broken) *broken = true;
    } else {
      changed = old != nullptr || next != nullptr;
      publish_pack_locked(next, counties, status, sizeof(status));
      g_sd_pack_rejected = false;
      current = g_sd_pack;
      if (generation != g_sd_file_generation) {  // changed while it was being opened: look again
        if (g_sd_pack) g_sd_pack->mark_stale();
        else g_sd_pack_wanted = true;
        current.reset();
      }
    }
  }
  // `next` now holds the stale pack and frees it here, outside the lock.
  if (changed) {
    char line[200]{};
    std::snprintf(line, sizeof(line), "%s%s", what, status);
    log_sd_pack_status(line);
  }
  return current;
}

// The SD pack a query should use: the loaded one, reopened first if the card's file changed.
// *broken is set when there is a pack on the card that cannot be used right now.
PackPtr current_pack(bool* broken) {
  PackPtr pack;
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    pack = g_sd_pack;
    if (g_sd_pack_deferred) {  // the background load will bring it
      if (broken) *broken = true;
      return nullptr;
    }
    if (!pack && !g_sd_pack_wanted && g_sd_pack_rejected && broken) *broken = true;
    if (pack ? !pack->stale() : !g_sd_pack_wanted) return pack;
  }
  return reopen_pack(pack, broken, "file changed on the card: ");
}

// Reads one state's by_area rows from the card (no lock held).
void load_area_rows(orcsdr::storage::FileSystem& fs, const char* state_abbr, PsramVec<AreaFreq>& next_area) {
  char area_path[96]{};
  std::snprintf(area_path, sizeof(area_path), "/orcsdr/db/us/by_area/%s.json.gz", state_abbr);
  PsramVec<uint8_t> area_gz, area_raw;
  if (read_file_to_vec(fs, area_path, area_gz, 512u * 1024u) &&
      decompress_zlib_or_gzip(area_gz.data, area_gz.count, area_raw, 1024u * 1024u)) {
    const char* p = reinterpret_cast<const char*>(area_raw.data);
    const char* end = p + area_raw.count;
    uint32_t cur_fips = 0;
    while (p < end && next_area.count < kMaxAreaFreqs) {
      if (*p == '"') {
        ++p;
        const char* ks = p;
        while (p < end && *p != '"') ++p;
        const size_t klen = static_cast<size_t>(p - ks);
        if (klen == 5) {
          uint32_t f = 0;
          bool ok = true;
          for (size_t k = 0; k < 5; ++k) {
            if (ks[k] < '0' || ks[k] > '9') { ok = false; break; }
            f = f * 10 + static_cast<uint32_t>(ks[k] - '0');
          }
          cur_fips = ok ? f : 0;
        } else {
          cur_fips = 0;
        }
        if (p < end) ++p;
      } else if (*p >= '0' && *p <= '9' && cur_fips != 0) {
        uint64_t hz = 0;
        while (p < end && *p >= '0' && *p <= '9') {
          hz = hz * 10 + static_cast<uint64_t>(*p - '0');
          ++p;
        }
        if (hz >= 100000ull && hz <= 2500000000ull &&
            !next_area.push_back({static_cast<uint32_t>(hz), cur_fips})) {
          break;  // out of memory: keep what was read
        }
      } else {
        ++p;
      }
    }
    std::sort(next_area.data, next_area.data + next_area.count,
              [](const AreaFreq& a, const AreaFreq& b) { return a.freq_hz < b.freq_hz; });
  }
}

}  // namespace

void load_deferred_sd_pack() {
  uint32_t generation = 0;
  char abbr[3]{};
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    if (!g_sd_pack_deferred) return;
    generation = g_sd_file_generation;
    std::memcpy(abbr, g_deferred_area_abbr, sizeof(abbr));
  }
  (void)reopen_pack(nullptr, nullptr, "");  // opens with no lock held, then publishes
  bool no_pack = false;
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    no_pack = !g_sd_pack;
  }
  PsramVec<AreaFreq> area;
  if (no_pack && abbr[0] != '\0') {  // as a load at once does without a pack
    orcsdr::storage::FileSystem fs{};
    load_area_rows(fs, abbr, area);
  }
  std::lock_guard<std::mutex> lock(g_db_mutex);
  if (!g_sd_pack_deferred) return;  // reloaded meanwhile
  g_sd_pack_deferred = false;
  if (!g_sd_pack) g_sd_area.swap(area);
  // There but unusable: as after a load at once. Not if the file changed meanwhile: that retries.
  if (!g_sd_pack && g_sd_pack_wanted && generation == g_sd_file_generation) {
    g_sd_pack_wanted = false;
    g_sd_pack_rejected = true;
  }
}

bool load_sd_overlay(orcsdr::storage::FileSystem& fs, uint8_t active_state_fips, bool defer_pack) {
  std::vector<SdRecord> next_user;
  PackPtr next_pack;
  PsramVec<AreaFreq> next_area;

  // Snapshot active state abbreviation under brief lock before SD I/O
  char state_abbr[3]{};
  if (active_state_fips != 0) {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    ensure_builtin_loaded_locked();
    for (size_t i = 0; i < g_builtin.states.count; ++i) {
      if (g_builtin.states[i].state_fips == active_state_fips) {
        std::snprintf(state_abbr, sizeof(state_abbr), "%s", g_builtin.states[i].abbr);
        break;
      }
    }
  }

  // 1. Scan /orcsdr/systems/<id>/system.cfg (+ optional sites.csv)
  File root = fs.open("/orcsdr/systems", FILE_READ);
  if (root && root.isDirectory()) {
    while (next_user.size() < 2048) {
      File entry = root.openNextFile();
      if (!entry) break;
      if (!entry.isDirectory()) continue;
      const char* slash = std::strrchr(entry.name(), '/');
      const char* id = slash ? slash + 1 : entry.name();
      if (!orcsdr::p25config::valid_profile_id(id)) continue;

      char cfg_path[96]{};
      std::snprintf(cfg_path, sizeof(cfg_path), "/orcsdr/systems/%s/system.cfg", id);
      orcsdr::p25config::Config cfg{};
      char err[48]{};
      if (orcsdr::p25config::load(fs, cfg_path, &cfg, err, sizeof(err)) !=
          orcsdr::p25config::LoadResult::ok) {
        continue;
      }

      auto add_user_freq = [&](uint32_t hz) {
        for (const auto& existing : next_user) {
          if (existing.freq_hz == hz && std::strcmp(existing.system_id, id) == 0) return;
        }
        SdRecord rec{};
        rec.freq_hz = hz;
        rec.nac = cfg.nac;
        rec.state_fips = 0;  // user SD systems apply globally regardless of area
        rec.county_fips = 0;
        rec.category = cfg.protocol == orcsdr::p25config::Protocol::p25 ? Category::ps_trunked : Category::lmr;
        rec.mod_tag = cfg.protocol == orcsdr::p25config::Protocol::p25 ? ModTag::p25 : ModTag::nfm;
        std::snprintf(rec.callsign, sizeof(rec.callsign), "%s",
                      orcsdr::p25config::protocol_name(cfg.protocol));
        for (char* c = rec.callsign; *c; ++c) *c = static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
        std::snprintf(rec.entity_name, sizeof(rec.entity_name), "%.43s", cfg.system_name);
        std::snprintf(rec.service_code, sizeof(rec.service_code), "%.7s", rec.callsign);
        std::snprintf(rec.system_id, sizeof(rec.system_id), "%s", id);
        next_user.push_back(rec);
      };

      for (size_t i = 0; i < cfg.control_channel_count; ++i) {
        add_user_freq(cfg.control_channels_hz[i]);
      }

      // Also merge sites.csv control channels if present
      char sites_path[96]{};
      std::snprintf(sites_path, sizeof(sites_path), "/orcsdr/systems/%s/sites.csv", id);
      PsramVec<uint8_t> sites_buf;
      if (read_file_to_vec(fs, sites_path, sites_buf, 65536)) {
        uint32_t freqs[32]{};
        const size_t nf = orcsdr::dv_sites::parse_control_frequencies(
            reinterpret_cast<const char*>(sites_buf.data), sites_buf.count, freqs, 32);
        for (size_t i = 0; i < nf; ++i) add_user_freq(freqs[i]);
      }
      sites_buf.clear();
    }
  }
  std::sort(next_user.begin(), next_user.end(),
            [](const SdRecord& a, const SdRecord& b) { return a.freq_hz < b.freq_hz; });

  // 2. Optional block-format FCC pack /orcsdr/db/us_fcc.orpk. Only a compact block index (11 bytes a
  //    block, about 10 KB for the full US pack) is kept in PSRAM; records stay on the card.
  //    The old whole-file us_fcc.ordb.z needed about 13 MB of PSRAM and is never loaded.
  char pack_status[160]{};
  sd_pack::CountyTable pack_counties;  // compared with the built-in table on publish, then dropped
  // A file that is there but unusable is remembered, so area queries say their answer is partial.
  bool pack_unusable = false;
  if (defer_pack) {
    std::snprintf(pack_status, sizeof(pack_status), "loading in the background");
  } else {
    next_pack = open_pack_from_card(fs, pack_counties, pack_status, sizeof(pack_status), &pack_unusable);
  }

  // 3. Optional /orcsdr/db/us/by_area/<ST>.json.gz presence check (for future per-state SD expansion).
  //    With the pack deferred it is only read if the pack turns out to be unusable.
  if (!defer_pack && !next_pack && active_state_fips != 0 && state_abbr[0] != '\0') {
    load_area_rows(fs, state_abbr, next_area);
  }

  // Atomic swap under mutex
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    g_sd_user.swap(next_user);
    publish_pack_locked(next_pack, pack_counties, pack_status, sizeof(pack_status));  // old pack freed after unlock
    g_sd_pack_rejected = pack_unusable;
    g_sd_pack_deferred = defer_pack;
    if (defer_pack) g_sd_pack_wanted = true;
    std::memcpy(g_deferred_area_abbr, state_abbr, sizeof(g_deferred_area_abbr));
    g_sd_area.swap(next_area);
    g_sd_area_state = active_state_fips;
  }
  if (std::strcmp(pack_status, "none") != 0) log_sd_pack_status(pack_status);
  return true;
}

bool is_ready() {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  return g_builtin.loaded || g_sd_pack != nullptr || !g_sd_user.empty();
}
size_t builtin_record_count() {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  return g_builtin.records.count;
}
size_t sd_user_record_count() {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  return g_sd_user.size();
}
size_t sd_pack_record_count() {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  return g_sd_pack && !g_sd_pack->stale() ? g_sd_pack->record_count() : g_sd_area.count;
}

bool sd_pack_has_names() {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  return g_sd_pack != nullptr && !g_sd_pack->stale();
}

void note_sd_file_changed(const char* path) {
  if (!path || strncasecmp(path, "/orcsdr/db/", 11) != 0) return;  // FAT names ignore case
  PackPtr pack;
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    ++g_sd_file_generation;
    pack = g_sd_pack;
    if (pack) {
      pack->mark_stale();
    } else {
      g_sd_pack_wanted = true;
    }
    clear_pack_memo_locked();
  }
  if (pack) pack->close_file();  // outside the lock: a read in progress finishes first
}

size_t sd_pack_status(char* out, size_t cap) {
  if (!out || cap == 0) return 0;
  std::lock_guard<std::mutex> lock(g_db_mutex);
  std::snprintf(out, cap, "%s", g_pack_state ? g_pack_state->status : "none");
  return std::strlen(out);
}

size_t sd_pack_ram_bytes() {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  return g_sd_pack ? g_sd_pack->ram_bytes() + g_sd_pack->cache_bytes() + sizeof(SdPackState) : 0;
}

void set_sd_pack_county_sharing(bool enabled) {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  g_pack_county_sharing = enabled;
  clear_pack_memo_locked();
}

bool for_each_listing(uint32_t lo_hz, uint32_t hi_hz, void (*on_listing)(void*, const Listing&), void* context, bool* card_complete) {
  if (!on_listing || lo_hz > hi_hz) return false;
  // Called with g_db_mutex held.
  const auto place = [](Listing& item) {
    item.has_centroid = item.match.county_fips != 0 &&
                        county_centroid_locked(item.match.county_fips, &item.lat_e4, &item.lon_e4);
  };
  PackPtr pack;
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    ensure_builtin_loaded_locked();
    for (const SdRecord& r : g_sd_user) {
      if (r.freq_hz < lo_hz || r.freq_hz > hi_hz) continue;
      Listing item{};
      fill_match_from_sd(r, Source::sd_user_system, &item.match);
      item.nac = r.nac;
      on_listing(context, item);
    }
  }
  // SD pack blocks are read unlocked; each block's listings are then delivered under the lock.
  bool broken = false;
  pack = current_pack(&broken);
  bool read_all = !broken;
  if (pack) {
    read_all &= scan_pack(pack, lo_hz, hi_hz, 0xFF, false, false, [](const PackPtr&) { return true; },
              [&](const sd_pack::Block& blk) {
      for (size_t i = blk.lower_bound(lo_hz); i < blk.count; ++i) {
        const sd_pack::Record r = blk.record(i);
        if (r.freq_hz > hi_hz) return false;
        Listing item{};
        fill_match_from_pack(*pack, blk, r, Source::sd_db_pack, &item.match);
        place(item);
        on_listing(context, item);
      }
      return true;
    });
  }
  if (card_complete) *card_complete = read_all;
  std::lock_guard<std::mutex> lock(g_db_mutex);
  const auto scan = [&](const OrdbStore& store, Source source) {
    if (!store.loaded) return;
    const OrdbRecord* const end = store.records.data + store.records.count;
    const OrdbRecord* it = std::lower_bound(static_cast<const OrdbRecord*>(store.records.data), end, lo_hz,
        [](const OrdbRecord& r, uint32_t f) { return r.freq_hz < f; });
    for (; it != end && it->freq_hz <= hi_hz; ++it) {
      Listing item{};
      fill_match_from_ordb(store, *it, source, &item.match);
      place(item);
      on_listing(context, item);
    }
  };
  scan(g_builtin, Source::builtin_fcc);
  return g_builtin.loaded;
}

bool county_centroid(uint32_t county_fips, int32_t* lat_e4, int32_t* lon_e4) {
  if (!lat_e4 || !lon_e4) return false;
  std::lock_guard<std::mutex> lock(g_db_mutex);
  ensure_builtin_loaded_locked();
  return county_centroid_locked(county_fips, lat_e4, lon_e4);
}

size_t states_near(int32_t lat_e4, int32_t lon_e4, float radius_km, uint8_t* out, size_t cap) {
  if (!out || cap == 0) return 0;
  std::lock_guard<std::mutex> lock(g_db_mutex);
  ensure_builtin_loaded_locked();
  const float cos_lat = std::cos(static_cast<float>(lat_e4) * 1e-4f * 0.0174533f);
  size_t n = 0;
  for (size_t i = 0; i < g_builtin.counties.count && n < cap; ++i) {
    const auto& county = g_builtin.counties[i];
    const float dy = (county.lat_e4 - lat_e4) * 1e-4f * 111.2f;
    const float dx = (county.lon_e4 - lon_e4) * 1e-4f * 111.2f * cos_lat;
    if (dx * dx + dy * dy > radius_km * radius_km) continue;
    const uint8_t state = static_cast<uint8_t>(county.county_fips / 1000u);
    if (std::find(out, out + n, state) == out + n) out[n++] = state;
  }
  return n;
}

bool lookup_by_freq(uint32_t freq_hz, uint8_t state_fips, uint32_t county_fips,
                    uint32_t tolerance_hz, Match* out) {
  if (!out || freq_hz == 0) return false;
  PackPtr pack;
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    ensure_builtin_loaded_locked();
    if (lookup_in_sd_vec(g_sd_user, Source::sd_user_system, freq_hz, 0, 0, tolerance_hz, out)) {
      return true;
    }
  }
  // The SD pack lookup reads one or two blocks with no lock held. Without an area it cannot answer,
  // so the pack is not even (re)opened.
  if (state_fips != 0 || county_fips != 0) pack = current_pack();
  if ((state_fips != 0 || county_fips != 0) &&
      lookup_in_pack(pack, Source::sd_db_pack, freq_hz, state_fips, county_fips, tolerance_hz, out)) {
    return true;
  }
  std::lock_guard<std::mutex> lock(g_db_mutex);
  if (state_fips != 0 || county_fips != 0) {
    if (lookup_in_ordb(g_builtin, Source::builtin_fcc, freq_hz, state_fips, county_fips, tolerance_hz, out)) {
      return true;
    }
  }
  // A by_area row holds a county and a frequency but no name, so any named listing comes first.
  return lookup_in_area(freq_hz, state_fips, county_fips, tolerance_hz, out);
}

size_t query_by_area(uint8_t state_fips, uint32_t county_fips, ServiceFilter filter,
                     const TunerRange& tuner, Match* out, size_t cap,
                     bool include_out_of_range, bool* complete) {
  if (complete) *complete = true;
  if (!out || cap == 0) return 0;
  size_t n = 0;

  auto push_unique = [&](const Match& m) {
    if (n >= cap) return;
    if (!include_out_of_range && m.out_of_range) return;
    for (size_t i = 0; i < n; ++i) {
      if (out[i].freq_hz == m.freq_hz && std::strcmp(out[i].callsign, m.callsign) == 0) return;
    }
    out[n++] = m;
  };

  // 1. SD user systems first
  PackPtr pack;
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    ensure_builtin_loaded_locked();
    for (const auto& r : g_sd_user) {
      if (!category_matches_filter(r.category, filter)) continue;
      Match m{};
      fill_match_from_sd(r, Source::sd_user_system, &m);
      m.out_of_range = !tuner.allows(m.freq_hz);
      push_unique(m);
    }
  }
  bool broken = false;
  pack = current_pack(&broken);
  if (complete && broken) *complete = false;

  const auto record_in_area = [&](uint8_t rec_state, uint32_t rec_county, bool county_only) {
    if (county_only) return county_fips != 0 && rec_county == county_fips;
    return (state_fips == 0) || (rec_state == state_fips) || (rec_state == 0);
  };

  // 2. SD DB pack, block by block with no lock held; blocks without the filter's categories are
  //    not read at all.
  uint32_t first_serial = 0;  // the pack the first pass read; rows from two packs are not one answer
  const auto scan_sd = [&](bool county_only) {
    if (n >= cap || !pack) return;
    const bool read_all = scan_pack(pack, 0, UINT32_MAX, filter_category_mask(filter), false, false,
                                    [](const PackPtr&) { return false; }, [&](const sd_pack::Block& blk) {
      for (size_t i = 0; i < blk.count && n < cap; ++i) {
        const sd_pack::Record r = blk.record(i);
        if (!category_matches_filter(static_cast<Category>(r.category), filter)) continue;
        if (!record_in_area(r.state_fips, r.county_fips, county_only)) continue;
        Match m{};
        fill_match_from_pack(*pack, blk, r, Source::sd_db_pack, &m);
        m.out_of_range = !tuner.allows(m.freq_hz);
        push_unique(m);
      }
      return n < cap;
    });
    const uint32_t serial = pack ? pack->serial() : 0u;
    if (!first_serial) first_serial = serial;
    if (complete && (!read_all || serial != first_serial)) *complete = false;
  };

  // 3. Built-in FCC DB
  auto scan_ordb = [&](const OrdbStore& store, Source src, bool county_only) {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    if (!store.loaded) return;
    for (size_t i = 0; i < store.records.count && n < cap; ++i) {
      const OrdbRecord& r = store.records[i];
      if (!category_matches_filter(static_cast<Category>(r.category), filter)) continue;
      if (!record_in_area(r.state_fips, r.county_fips, county_only)) continue;
      Match m{};
      fill_match_from_ordb(store, r, src, &m);
      m.out_of_range = !tuner.allows(m.freq_hz);
      push_unique(m);
    }
  };

  if (state_fips == 0 && county_fips == 0) {
    return n;
  }

  if (county_fips != 0) {
    scan_sd(true);
    scan_ordb(g_builtin, Source::builtin_fcc, true);
  }
  scan_sd(false);
  scan_ordb(g_builtin, Source::builtin_fcc, false);

  return n;
}

size_t query_pocsag_nearby(uint8_t state_fips, uint32_t county_fips, float radius_km,
                           const TunerRange& tuner, Match* out, size_t cap) {
  if (!out || cap == 0) return 0;
  size_t n = 0;

  auto push_unique = [&](const Match& m) {
    if (n >= cap || m.out_of_range) return;
    for (size_t i = 0; i < n; ++i) {
      const uint32_t diff = out[i].freq_hz > m.freq_hz ? (out[i].freq_hz - m.freq_hz)
                                                       : (m.freq_hz - out[i].freq_hz);
      if (diff <= 2500u) return;
    }
    out[n++] = m;
  };

  PackPtr pack;
  int32_t user_lat_e4 = 0, user_lon_e4 = 0;
  bool have_user_pos = false;
  {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    ensure_builtin_loaded_locked();
    for (const auto& r : g_sd_user) {
      if (r.category != Category::pocsag) continue;
      Match m{};
      fill_match_from_sd(r, Source::sd_user_system, &m);
      m.out_of_range = !tuner.allows(m.freq_hz);
      push_unique(m);
    }
    if (state_fips == 0 && county_fips == 0) return n;
  }
  pack = current_pack();
  // Pass 1 (the only user of record centres) needs county_fips; read no table without it. Redone
  // if the pack file is replaced between passes.
  std::optional<PackCentroids> centroids;
  uint32_t centroids_serial = 0;
  const auto prepare_county = [&](const PackPtr& p) {
    const uint32_t serial = p ? p->serial() : 0u;
    if (centroids && serial == centroids_serial) return true;
    centroids_serial = serial;
    centroids.emplace(p, county_fips != 0);
    std::lock_guard<std::mutex> lock(g_db_mutex);
    have_user_pos = (county_fips != 0) &&
                    ((p && centroids->find(county_fips, &user_lat_e4, &user_lon_e4)) ||
                     find_county_centroid(g_builtin, county_fips, &user_lat_e4, &user_lon_e4));
    return true;  // on_block runs under the lock, whichever table answers
  };
  prepare_county(pack);

  // Pass 0: exact county, Pass 1: nearby counties (<= radius_km), Pass 2: statewide.
  // `centroid` finds a record's county centre: the record's own database first, then the
  // built-in one. Runs with g_db_mutex held.
  const auto keep = [&](int pass, uint8_t category, uint8_t rec_state, uint32_t rec_county,
                        auto&& centroid) {
    if (static_cast<Category>(category) != Category::pocsag) return false;
    if (pass == 0) return county_fips != 0 && rec_county == county_fips;
    if (pass == 1) {
      if (!have_user_pos || rec_county == 0 || rec_county == county_fips) return false;
      int32_t rec_lat_e4 = 0, rec_lon_e4 = 0;
      const bool found_c = centroid(rec_county, &rec_lat_e4, &rec_lon_e4) ||
                           find_county_centroid(g_builtin, rec_county, &rec_lat_e4, &rec_lon_e4);
      return found_c && within_local_radius_km(user_lat_e4, user_lon_e4, rec_lat_e4, rec_lon_e4, radius_km);
    }
    return rec_state == state_fips;
  };
  const auto pack_centroid = [&](uint32_t c, int32_t* lat, int32_t* lon) {
    return centroids->find(c, lat, lon);
  };
  const auto builtin_centroid = [&](uint32_t c, int32_t* lat, int32_t* lon) {
    return find_county_centroid(g_builtin, c, lat, lon);
  };

  // SD pack: only blocks holding POCSAG records are read, each with no lock held.
  const auto scan_sd = [&](int pass) {
    if (n >= cap || !pack) return;
    scan_pack(pack, 0, UINT32_MAX, sd_pack::category_bit(static_cast<uint8_t>(Category::pocsag)), false, false,
              prepare_county, [&](const sd_pack::Block& blk) {
                for (size_t i = 0; i < blk.count && n < cap; ++i) {
                  const sd_pack::Record r = blk.record(i);
                  if (!keep(pass, r.category, r.state_fips, r.county_fips, pack_centroid)) continue;
                  Match m{};
                  fill_match_from_pack(*pack, blk, r, Source::sd_db_pack, &m);
                  m.out_of_range = !tuner.allows(m.freq_hz);
                  push_unique(m);
                }
                return n < cap;
              });
  };
  const auto scan_builtin = [&](int pass) {
    std::lock_guard<std::mutex> lock(g_db_mutex);
    if (!g_builtin.loaded) return;
    for (size_t i = 0; i < g_builtin.records.count && n < cap; ++i) {
      const OrdbRecord& r = g_builtin.records[i];
      if (!keep(pass, r.category, r.state_fips, r.county_fips, builtin_centroid)) continue;
      Match m{};
      fill_match_from_ordb(g_builtin, r, Source::builtin_fcc, &m);
      m.out_of_range = !tuner.allows(m.freq_hz);
      push_unique(m);
    }
  };

  for (int pass = 0; pass < 3 && n < cap; ++pass) {
    if (pass == 1 && !have_user_pos) continue;
    scan_sd(pass);
    scan_builtin(pass);
  }
  return n;
}

bool nearest_county(int32_t lat_e7, int32_t lon_e7, AreaInfo* out) {
  if (!out) return false;
  std::lock_guard<std::mutex> lock(g_db_mutex);
  ensure_builtin_loaded_locked();
  if (!g_builtin.loaded || g_builtin.counties.count == 0) return false;

  const double lat = static_cast<double>(lat_e7) / 1e7;
  const double lon = static_cast<double>(lon_e7) / 1e7;
  const double cos_lat = std::cos(lat * 0.017453292519943295);

  constexpr double kMaxUsCountyDistanceKm = 200.0;
  const OrdbCounty* best = nullptr;
  double best_km2 = 1e18;
  for (size_t i = 0; i < g_builtin.counties.count; ++i) {
    const OrdbCounty& c = g_builtin.counties[i];
    const double clat = static_cast<double>(c.lat_e4) / 1e4;
    const double clon = static_cast<double>(c.lon_e4) / 1e4;
    const double dlat_km = (lat - clat) * 111.32;
    double dlon_deg = lon - clon;
    if (dlon_deg > 180.0) dlon_deg -= 360.0;
    else if (dlon_deg < -180.0) dlon_deg += 360.0;
    const double dlon_km = dlon_deg * 111.32 * cos_lat;
    const double km2 = dlat_km * dlat_km + dlon_km * dlon_km;
    if (km2 < best_km2) {
      best_km2 = km2;
      best = &c;
    }
  }
  if (!best || best_km2 > (kMaxUsCountyDistanceKm * kMaxUsCountyDistanceKm)) return false;
  const uint8_t sfips = static_cast<uint8_t>(best->county_fips / 1000u);
  return find_area_names_locked(sfips, best->county_fips, out);
}

size_t list_states(StateInfo* out, size_t cap) {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  ensure_builtin_loaded_locked();
  if (!out || cap == 0 || !g_builtin.loaded) return 0;
  const size_t n = std::min(cap, g_builtin.states.count);
  for (size_t i = 0; i < n; ++i) {
    out[i].state_fips = g_builtin.states[i].state_fips;
    std::snprintf(out[i].abbr, sizeof(out[i].abbr), "%s", g_builtin.states[i].abbr);
    std::snprintf(out[i].name, sizeof(out[i].name), "%s", g_builtin.str(g_builtin.states[i].name_off));
  }
  return n;
}

size_t list_counties(uint8_t state_fips, CountyInfo* out, size_t cap) {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  ensure_builtin_loaded_locked();
  if (!out || cap == 0 || !g_builtin.loaded) return 0;
  size_t n = 0;
  for (size_t i = 0; i < g_builtin.counties.count && n < cap; ++i) {
    const OrdbCounty& c = g_builtin.counties[i];
    if (static_cast<uint8_t>(c.county_fips / 1000u) != state_fips) continue;
    out[n].county_fips = c.county_fips;
    out[n].state_fips = state_fips;
    out[n].lat_e4 = c.lat_e4;
    out[n].lon_e4 = c.lon_e4;
    std::snprintf(out[n].name, sizeof(out[n].name), "%s", g_builtin.str(c.name_off));
    ++n;
  }
  return n;
}

bool find_state_by_abbr(const char* abbr, StateInfo* out) {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  ensure_builtin_loaded_locked();
  if (!abbr || !out || !g_builtin.loaded) return false;
  for (size_t i = 0; i < g_builtin.states.count; ++i) {
    if (std::strcmp(g_builtin.states[i].abbr, abbr) == 0) {
      out->state_fips = g_builtin.states[i].state_fips;
      std::snprintf(out->abbr, sizeof(out->abbr), "%s", g_builtin.states[i].abbr);
      std::snprintf(out->name, sizeof(out->name), "%s", g_builtin.str(g_builtin.states[i].name_off));
      return true;
    }
  }
  return false;
}

bool find_area_names(uint8_t state_fips, uint32_t county_fips, AreaInfo* out) {
  std::lock_guard<std::mutex> lock(g_db_mutex);
  return find_area_names_locked(state_fips, county_fips, out);
}

const char* category_label(Category cat) {
  switch (cat) {
    case Category::ps_trunked: return "P25 (SD)";
    case Category::public_safety: return "PUB SAFETY (FCC)";
    case Category::pocsag: return "POCSAG";
    case Category::fm_broadcast: return "FM BCAST";
    case Category::am_broadcast: return "AM BCAST";
    case Category::airband: return "AIRBAND";
    case Category::weather: return "NOAA WX";
    case Category::lmr: return "LMR";
  }
  return "RF";
}

const char* source_label(Source src) {
  switch (src) {
    case Source::sd_user_system: return "SD SYS";
    case Source::sd_db_pack: return "SD DB";
    case Source::builtin_fcc: return "FCC DB";
    case Source::none: return "NONE";
  }
  return "NONE";
}

const char* attribution_text() {
  return "FCC ULS & LMS (US Gov Public Domain, 17 U.S.C. 105; filtered for institutional licensees) | "
         "US Census 2020 County FIPS/Centroids (Public Domain)";
}

}  // namespace orcsdr::rf_db

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <filesystem>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "orcsdr_storage.hpp"
#include "p25_decoder_core.hpp"
#include "rf_database.hpp"

namespace {
std::string test_root;

std::string host_path(const char* path) {
  return test_root + (path ? path : "");
}
}  // namespace

namespace orcsdr::storage {

struct File::State {
  ~State() {
    if (stream) fclose(stream);
    if (directory) closedir(directory);
  }
  FILE* stream = nullptr;
  DIR* directory = nullptr;
  std::string path;
};

File::File(std::shared_ptr<State> state) : state_(std::move(state)) {}
File::operator bool() const { return state_ && (state_->stream || state_->directory); }
size_t File::read(uint8_t* data, size_t size) {
  return !state_ || !state_->stream ? 0 : fread(data, 1, size, state_->stream);
}
size_t File::read(char* data, size_t size) {
  return read(reinterpret_cast<uint8_t*>(data), size);
}
size_t File::readBytes(char* data, size_t size) { return read(data, size); }
size_t File::readBytesUntil(char delimiter, char* data, size_t size) {
  if (!state_ || !state_->stream) return 0;
  size_t count = 0;
  for (; count < size; ++count) {
    const int value = fgetc(state_->stream);
    if (value == EOF || value == delimiter) break;
    data[count] = static_cast<char>(value);
  }
  return count;
}
size_t File::write(const uint8_t* data, size_t size) {
  return !state_ || !state_->stream ? 0 : fwrite(data, 1, size, state_->stream);
}
size_t File::printf(const char* format, ...) {
  if (!state_ || !state_->stream) return 0;
  va_list args;
  va_start(args, format);
  const int result = vfprintf(state_->stream, format, args);
  va_end(args);
  return result > 0 ? static_cast<size_t>(result) : 0;
}
size_t File::print(const char* value) {
  return value ? write(reinterpret_cast<const uint8_t*>(value), strlen(value)) : 0;
}
bool File::available() const {
  if (!state_ || !state_->stream) return false;
  const long current = ftell(state_->stream);
  fseek(state_->stream, 0, SEEK_END);
  const long end = ftell(state_->stream);
  fseek(state_->stream, current, SEEK_SET);
  return current < end;
}
size_t File::size() const {
  if (!state_ || !state_->stream) return 0;
  const long current = ftell(state_->stream);
  fseek(state_->stream, 0, SEEK_END);
  const long end = ftell(state_->stream);
  fseek(state_->stream, current, SEEK_SET);
  return end > 0 ? static_cast<size_t>(end) : 0;
}
size_t File::position() const {
  return !state_ || !state_->stream ? 0 : static_cast<size_t>(ftell(state_->stream));
}
bool File::seek(size_t position) {
  return state_ && state_->stream &&
         fseek(state_->stream, static_cast<long>(position), SEEK_SET) == 0;
}
bool File::flush() { return !state_ || !state_->stream || fflush(state_->stream) == 0; }
bool File::close() {
  state_.reset();
  return true;
}
bool File::isDirectory() const { return state_ && state_->directory; }
const char* File::name() const { return state_ ? state_->path.c_str() : ""; }
uint64_t File::getLastWrite() const { return 0; }
File File::openNextFile() {
  if (!state_ || !state_->directory) return {};
  while (dirent* entry = readdir(state_->directory)) {
    if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
    return FileSystem{}.open((state_->path + "/" + entry->d_name).c_str());
  }
  return {};
}

File FileSystem::open(const char* path, const char* mode, bool) const {
  if (!path) return {};
  const std::string local = host_path(path);
  struct stat info {};
  auto state = std::make_shared<File::State>();
  state->path = path;
  if (stat(local.c_str(), &info) == 0 && S_ISDIR(info.st_mode))
    state->directory = opendir(local.c_str());
  else
    state->stream = fopen(local.c_str(), mode && mode[0] == 'w' ? "wb" : "rb");
  return File{std::move(state)};
}
bool FileSystem::exists(const char* path) const {
  return path && std::filesystem::exists(host_path(path));
}
EntryStatus FileSystem::status(const char* path) const {
  if (!path) return EntryStatus::error;
  const std::string local = host_path(path);
  if (!std::filesystem::exists(local)) return EntryStatus::missing;
  return std::filesystem::is_directory(local) ? EntryStatus::directory : EntryStatus::file;
}
bool FileSystem::mkdir(const char* path) const {
  return path && (std::filesystem::exists(host_path(path)) ||
                  std::filesystem::create_directories(host_path(path)));
}
bool FileSystem::remove(const char* path) const {
  return path && std::filesystem::remove(host_path(path));
}
bool FileSystem::rename(const char* from, const char* to) const {
  if (!from || !to) return false;
  std::error_code error;
  std::filesystem::rename(host_path(from), host_path(to), error);
  return !error;
}

}  // namespace orcsdr::storage

namespace orcsdr::p25core {
const char* modulation_name(Modulation m) {
  switch (m) {
    case Modulation::c4fm: return "c4fm";
    case Modulation::cqpsk: return "cqpsk";
    default: return "auto";
  }
}
}  // namespace orcsdr::p25core

namespace {

[[noreturn]] void fail(const char* expr, int line) {
  std::fprintf(stderr, "RF_DATABASE FAIL line=%d check=%s\n", line, expr);
  std::exit(1);
}
#define CHECK(expr) do { if (!(expr)) fail(#expr, __LINE__); } while (false)

uint32_t crc32_ieee(const uint8_t* data, size_t len) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) {
      crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
  }
  return crc ^ 0xFFFFFFFFu;
}

// Wrap plain text into a valid RFC 1952 gzip stream using stored (uncompressed) DEFLATE blocks.
std::vector<uint8_t> make_stored_gzip(const std::string& payload) {
  std::vector<uint8_t> out = {0x1f, 0x8b, 0x08, 0x00, 0, 0, 0, 0, 0x00, 0x03};
  // Single stored block (payload < 65535 bytes)
  const uint16_t len = static_cast<uint16_t>(payload.size());
  const uint16_t nlen = static_cast<uint16_t>(~len);
  out.push_back(0x01);  // BFINAL=1, BTYPE=00 (stored)
  out.push_back(static_cast<uint8_t>(len & 0xFF));
  out.push_back(static_cast<uint8_t>(len >> 8));
  out.push_back(static_cast<uint8_t>(nlen & 0xFF));
  out.push_back(static_cast<uint8_t>(nlen >> 8));
  out.insert(out.end(), payload.begin(), payload.end());
  const uint32_t crc = crc32_ieee(reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
  const uint32_t isize = static_cast<uint32_t>(payload.size());
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((crc >> (8 * i)) & 0xFF));
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((isize >> (8 * i)) & 0xFF));
  return out;
}

uint32_t adler32_rfc1950(const uint8_t* data, size_t len) {
  uint32_t a = 1u, b = 0u;
  for (size_t i = 0; i < len; ++i) {
    a = (a + data[i]) % 65521u;
    b = (b + a) % 65521u;
  }
  return (b << 16) | a;
}

std::vector<uint8_t> make_stored_zlib(const std::vector<uint8_t>& payload) {
  std::vector<uint8_t> out = {0x78, 0x01};
  const uint16_t len = static_cast<uint16_t>(payload.size());
  const uint16_t nlen = static_cast<uint16_t>(~len);
  out.push_back(0x01);  // BFINAL=1, BTYPE=00 (stored)
  out.push_back(static_cast<uint8_t>(len & 0xFF));
  out.push_back(static_cast<uint8_t>(len >> 8));
  out.push_back(static_cast<uint8_t>(nlen & 0xFF));
  out.push_back(static_cast<uint8_t>(nlen >> 8));
  out.insert(out.end(), payload.begin(), payload.end());
  const uint32_t adl = adler32_rfc1950(payload.data(), payload.size());
  out.push_back(static_cast<uint8_t>((adl >> 24) & 0xFF));
  out.push_back(static_cast<uint8_t>((adl >> 16) & 0xFF));
  out.push_back(static_cast<uint8_t>((adl >> 8) & 0xFF));
  out.push_back(static_cast<uint8_t>(adl & 0xFF));
  return out;
}

void put_u16(std::vector<uint8_t>& b, uint16_t v) {
  b.push_back(static_cast<uint8_t>(v & 0xFF));
  b.push_back(static_cast<uint8_t>(v >> 8));
}

void put_u32(std::vector<uint8_t>& b, uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
}

// Header layout, exactly as tools/fcc_database/build_firmware_db.py packs it (<4sHHHHIIIII>):
//   0 magic[4] | 4 ver u16 | 6 flags u16 | 8 state_n u16 | 10 county_n u16 | 12 rec_n u32 |
//   16 str_bytes u32 | 20 src_date u32 | 24 svc_n u32 | 28 crc32 u32 (over raw[32:] only)
// The declared counts are independent of the body so a test can make them lie.
struct OrdbSpec {
  uint16_t state_n = 0, county_n = 0;
  uint32_t rec_n = 0, str_bytes = 0, svc_n = 0;
  std::vector<uint8_t> body;
  bool good_crc = true;
  const char* magic = "ORDB";
};

std::vector<uint8_t> make_ordb(const OrdbSpec& s) {
  std::vector<uint8_t> raw(s.magic, s.magic + 4);
  put_u16(raw, 1);  // version
  put_u16(raw, 0);  // flags
  put_u16(raw, s.state_n);
  put_u16(raw, s.county_n);
  put_u32(raw, s.rec_n);
  put_u32(raw, s.str_bytes);
  put_u32(raw, 20261122u);
  put_u32(raw, s.svc_n);
  uint32_t crc = crc32_ieee(s.body.data(), s.body.size());
  if (!s.good_crc) crc ^= 0xA5A5A5A5u;
  put_u32(raw, crc);
  raw.insert(raw.end(), s.body.begin(), s.body.end());
  return raw;
}

void put_record(std::vector<uint8_t>& b, uint32_t freq, uint32_t cs_off, uint32_t ent_off) {
  put_u32(b, freq);
  put_u32(b, 41039u);  // county_fips
  b.push_back(41);     // state_fips
  b.push_back(0);      // service_idx
  b.push_back(3);      // category (FM)
  b.push_back(2);      // mod_tag (WFM)
  put_u32(b, cs_off);
  put_u32(b, ent_off);
}

// 1 service, 1 state, 1 county, 2 sorted records, 5-byte string table "\0ABC\0".
OrdbSpec valid_spec() {
  OrdbSpec s;
  s.svc_n = 1; s.state_n = 1; s.county_n = 1; s.rec_n = 2; s.str_bytes = 5;
  const uint8_t svc[8] = {'F', 'M', 0, 0, 0, 0, 0, 0};
  s.body.insert(s.body.end(), svc, svc + 8);
  s.body.push_back(41); s.body.push_back('O'); s.body.push_back('R'); s.body.push_back(0);
  put_u32(s.body, 0u);  // state name_off
  put_u32(s.body, 41039u); put_u32(s.body, 440000000u); put_u32(s.body, 0xB6000000u);
  put_u32(s.body, 0u);  // county name_off
  put_record(s.body, 88100000u, 1u, 1u);
  put_record(s.body, 99900000u, 1u, 1u);
  const uint8_t strs[5] = {0, 'A', 'B', 'C', 0};
  s.body.insert(s.body.end(), strs, strs + 5);
  return s;
}

// Wrap in a valid zlib stream, load it, and require failure for exactly the stated reason.
void expect_ordb_reject(const OrdbSpec& s, const char* why) {
  const auto z = make_stored_zlib(make_ordb(s));
  CHECK(!orcsdr::rf_db::init_builtin(z.data(), z.size()));
  if (std::strcmp(orcsdr::rf_db::last_ordb_error(), why) != 0) {
    std::fprintf(stderr, "expected ORDB reject '%s' but got '%s'\n", why,
                 orcsdr::rf_db::last_ordb_error());
    std::abort();
  }
  CHECK(!orcsdr::rf_db::is_ready());
}

void write_bytes(const char* path, const void* data, size_t len) {
  std::filesystem::create_directories(std::filesystem::path(host_path(path)).parent_path());
  FILE* f = fopen(host_path(path).c_str(), "wb");
  CHECK(f != nullptr);
  CHECK(fwrite(data, 1, len, f) == len);
  fclose(f);
}

std::vector<uint8_t> read_file_bytes(const char* path) {
  FILE* f = fopen(path, "rb");
  CHECK(f != nullptr);
  fseek(f, 0, SEEK_END);
  const long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  CHECK(sz > 0);
  std::vector<uint8_t> buf(static_cast<size_t>(sz));
  CHECK(fread(buf.data(), 1, buf.size(), f) == buf.size());
  fclose(f);
  return buf;
}

}  // namespace

int main(int argc, char** argv) {
  using namespace orcsdr::rf_db;
  const char* db_path = argc > 1 ? argv[1] : "apps/orcsdr-tab5/main/orcsdr_us_fcc.ordb.z";
  std::vector<uint8_t> compressed = read_file_bytes(db_path);

  // 1. Corrupt payload rejection + malformed ORDB header/table checks. Each reject case is built
  //    with the real header layout and a valid CRC, and must fail for the stated reason only.
  {
    std::vector<uint8_t> bad = compressed;
    bad[bad.size() - 5] ^= 0xFFu;
    CHECK(!init_builtin(bad.data(), bad.size()));
    CHECK(!is_ready());
  }
  {
    // 1a. 32-bit overflow trap. rec_n * 20 wraps to 20 in uint32_t, so a buggy 32-bit size
    //     computation gives 32 + 20 + 1 == 53 == raw.size(). Counts are within no cap, the CRC is
    //     valid and the magic is right: only the 64-bit size check can reject this.
    OrdbSpec s;
    s.rec_n = 0x40000001u;
    s.str_bytes = 1;
    s.body.assign(20, 0);
    s.body.push_back(0);
    CHECK(make_ordb(s).size() == 53u);
    expect_ordb_reject(s, "size");
  }
  {
    OrdbSpec s = valid_spec();
    s.magic = "XXXX";
    expect_ordb_reject(s, "magic");
  }
  {
    OrdbSpec s = valid_spec();
    s.good_crc = false;
    expect_ordb_reject(s, "crc");
  }
  {
    OrdbSpec s = valid_spec();
    s.rec_n = 3;  // header says 3 records, body holds 2
    expect_ordb_reject(s, "size");
  }
  {
    OrdbSpec s;  // sizes consistent, but state_n > 128
    s.state_n = 129;
    s.str_bytes = 1;
    for (int i = 0; i < 129; ++i) {
      s.body.push_back(41); s.body.push_back('O'); s.body.push_back('R'); s.body.push_back(0);
      put_u32(s.body, 0u);
    }
    s.body.push_back(0);
    expect_ordb_reject(s, "cap");
  }
  {
    OrdbSpec s = valid_spec();
    s.body.back() = 'C';  // string table no longer ends in NUL
    expect_ordb_reject(s, "strings");
  }
  {
    OrdbSpec s = valid_spec();
    const size_t rec0 = 8 + 8 + 16;
    // swap record frequencies: 99.9 MHz then 88.1 MHz
    for (int i = 0; i < 4; ++i) std::swap(s.body[rec0 + i], s.body[rec0 + 20 + i]);
    expect_ordb_reject(s, "order");
  }
  {
    OrdbSpec s = valid_spec();
    const size_t rec0 = 8 + 8 + 16;
    s.body[rec0 + 12] = 99;  // callsign_off = 99 >= str_bytes
    expect_ordb_reject(s, "bounds");
  }
  {
    // Positive control: the same builder with nothing broken must load.
    const OrdbSpec s = valid_spec();
    const auto z = make_stored_zlib(make_ordb(s));
    CHECK(init_builtin(z.data(), z.size()));
    CHECK(std::strcmp(last_ordb_error(), "ok") == 0);
    CHECK(is_ready() && builtin_record_count() == 2);
    shutdown();
  }

  // 2. Valid load of embedded ORDB
  CHECK(init_builtin(compressed.data(), compressed.size()));
  CHECK(is_ready());
  CHECK(builtin_record_count() > 5000);

  // 3. States, counties, and nearest_county (Eugene, OR -> Lane, OR 41039)
  StateInfo states[64]{};
  const size_t nstates = list_states(states, 64);
  CHECK(nstates >= 50);
  StateInfo or_st{};
  CHECK(find_state_by_abbr("OR", &or_st));
  CHECK(or_st.state_fips == 41);

  CountyInfo counties[64]{};
  const size_t ncounties = list_counties(41, counties, 64);
  CHECK(ncounties == 36);

  AreaInfo area{};
  CHECK(nearest_county(440520000, -1230867000, &area));
  CHECK(area.state_fips == 41 && area.county_fips == 41039);
  CHECK(std::strstr(area.label, "Lane") != nullptr);
  CHECK(nearest_county(213069000, -1578583000, &area));
  CHECK(area.state_fips == 15);  // Honolulu, HI
  CHECK(nearest_county(612181000, -1499003000, &area));
  CHECK(area.state_fips == 2);   // Anchorage, AK

  // 3b. International coordinates must NOT snap to US counties
  CHECK(!nearest_county(515074000, -1278000, &area));     // London, UK
  CHECK(!nearest_county(356762000, 1396503000, &area));   // Tokyo, JP
  CHECK(!nearest_county(-338688000, 1512093000, &area));  // Sydney, AU

  // 4. Area query & O(log N) builtin lookup
  Match fm_rows[16]{};
  const size_t nfm = query_by_area(41, 41039, ServiceFilter::fm_broadcast, TunerRange{}, fm_rows, 16);
  CHECK(nfm > 0);
  Match ps_rows[16]{};
  const size_t nps = query_by_area(41, 41039, ServiceFilter::public_safety, TunerRange{}, ps_rows, 16);
  CHECK(nps > 0);
  Match m{};
  CHECK(lookup_by_freq(fm_rows[0].freq_hz, 41, 41039, 100000u, &m));
  CHECK(m.source == Source::builtin_fcc);
  CHECK(m.callsign[0] != '\0');

  // 4a. International / US-off guard: state_fips == 0 && county_fips == 0 skips US FCC DB
  CHECK(!lookup_by_freq(fm_rows[0].freq_hz, 0, 0, 100000u, &m));
  CHECK(query_by_area(0, 0, ServiceFilter::pocsag, TunerRange{}, ps_rows, 16) == 0);

  // 4b. Local-radius guard: 94.5 MHz WYYY (Onondaga/Syracuse 36067) must NOT match Albany (36001)
  Match syr_m{};
  if (lookup_by_freq(94500000u, 36, 36001, 100000u, &syr_m)) {
    CHECK(std::strcmp(syr_m.callsign, "WYYY") != 0);
  }
  CHECK(lookup_by_freq(94500000u, 36, 36067, 100000u, &syr_m));
  CHECK(std::strcmp(syr_m.callsign, "WYYY") == 0);

  // 5. TunerRange E4000 gap & direct-sampling guard
  TunerRange e4000{24000000u, 1766000000u, true};
  CHECK(!e4000.allows(1200000000u));
  CHECK(!e4000.allows(1000000u));
  CHECK(e4000.allows(460000000u));
  TunerRange r820t{24000000u, 1766000000u, false};
  CHECK(r820t.allows(1200000000u));

  // 6. Missing-SD graceful fallback & precedence: user systems, named listings, nameless by_area rows
  char root[] = "/tmp/orcsdr-rfdb-XXXXXX";
  CHECK(mkdtemp(root) != nullptr);
  test_root = root;
  orcsdr::storage::FileSystem fs;

  CHECK(load_sd_overlay(fs, 41));
  CHECK(sd_user_record_count() == 0 && sd_pack_record_count() == 0);

  // Add an SD db pack overriding the same FM frequency, plus a unique SD user system on 460.500 MHz
  // A county far down a state file must still load (Lane starts past entry 5,000 in the real Oregon file).
  std::string big = "{\"41001\":[150000000";
  for (unsigned i = 1; i < 6000; ++i) big += "," + std::to_string(150000000u + i * 1250u);
  big += "],\"41039\":[160000000]}";
  const auto big_gz = make_stored_gzip(big.c_str());
  write_bytes("/orcsdr/db/us/by_area/OR.json.gz", big_gz.data(), big_gz.size());
  CHECK(load_sd_overlay(fs, 41));
  CHECK(sd_pack_record_count() == 6001);
  Match far_m{};
  CHECK(lookup_by_freq(160000000u, 41, 41039, 2500u, &far_m));
  CHECK(far_m.source == Source::sd_db_pack && far_m.county_fips == 41039);

  char json_buf[256]{};
  std::snprintf(json_buf, sizeof(json_buf), "{\"41039\":[%u]}",
                static_cast<unsigned>(fm_rows[0].freq_hz));
  const auto gz = make_stored_gzip(json_buf);
  write_bytes("/orcsdr/db/us/by_area/OR.json.gz", gz.data(), gz.size());

  const char sys_cfg[] =
      "version=3\nprotocol=p25\nsystem_name=Eugene SD Sys\ncontrol_channel_hz=460500000\n";
  write_bytes("/orcsdr/systems/eugene-sd/system.cfg", sys_cfg, sizeof(sys_cfg) - 1);

  CHECK(load_sd_overlay(fs, 41));
  CHECK(sd_pack_record_count() == 1);
  CHECK(sd_user_record_count() == 1);

  // The by_area row for this FM station has no name: the built-in licensee wins, and with no location
  // (built-in list hidden) the row still answers.
  Match sd_m{};
  CHECK(lookup_by_freq(fm_rows[0].freq_hz, 41, 41039, 100000u, &sd_m));
  CHECK(sd_m.source == Source::builtin_fcc);
  CHECK(lookup_by_freq(fm_rows[0].freq_hz, 0, 0, 100000u, &sd_m));
  CHECK(sd_m.source == Source::sd_db_pack && std::strcmp(sd_m.callsign, "SD-DB") == 0);

  Match usr_m{};
  CHECK(lookup_by_freq(460500000u, 41, 41039, 12500u, &usr_m));
  CHECK(usr_m.source == Source::sd_user_system);
  CHECK(std::strcmp(usr_m.entity_name, "Eugene SD Sys") == 0);

  // Add a user system on the SAME frequency as SD pack to prove sd_user_system > sd_db_pack
  char sys_cfg2[192]{};
  std::snprintf(sys_cfg2, sizeof(sys_cfg2),
                "version=3\nprotocol=conventional\nsystem_name=User Wins\ncontrol_channel_hz=%u\n",
                static_cast<unsigned>(fm_rows[0].freq_hz));
  write_bytes("/orcsdr/systems/user-wins/system.cfg", sys_cfg2, std::strlen(sys_cfg2));
  CHECK(load_sd_overlay(fs, 41));
  Match win_m{};
  CHECK(lookup_by_freq(fm_rows[0].freq_hz, 41, 41039, 100000u, &win_m));
  CHECK(win_m.source == Source::sd_user_system);
  CHECK(std::strcmp(win_m.entity_name, "User Wins") == 0);

  // Even with US FCC off (0, 0), SD user systems remain searchable while US FCC records stay hidden
  CHECK(lookup_by_freq(460500000u, 0, 0, 12500u, &usr_m));
  CHECK(usr_m.source == Source::sd_user_system);
  CHECK(query_by_area(0, 0, ServiceFilter::public_safety, TunerRange{}, ps_rows, 16) == 1);
  CHECK(query_by_area(0, 0, ServiceFilter::all, TunerRange{}, ps_rows, 16) == 2);

  CHECK(std::strstr(attribution_text(), "FCC") != nullptr);
  shutdown();
  std::filesystem::remove_all(test_root);
  std::printf("RF_DATABASE_TESTS PASS (%zu builtin records)\n", compressed.size());
  return 0;
}

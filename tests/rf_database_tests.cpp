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

void write_u32_le(std::vector<uint8_t>& buf, size_t off, uint32_t v) {
  buf[off + 0] = static_cast<uint8_t>(v & 0xFF);
  buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
  buf[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
  buf[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

void write_u16_le(std::vector<uint8_t>& buf, size_t off, uint16_t v) {
  buf[off + 0] = static_cast<uint8_t>(v & 0xFF);
  buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

void finalize_ordb_crc(std::vector<uint8_t>& raw) {
  write_u32_le(raw, 28, 0u);
  const uint32_t crc = crc32_ieee(raw.data(), raw.size());
  write_u32_le(raw, 28, crc);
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

  // 1. Corrupt CRC / payload rejection + malformed ORDB header/table bounds
  {
    std::vector<uint8_t> bad = compressed;
    bad[bad.size() - 5] ^= 0xFFu;
    CHECK(!init_builtin(bad.data(), bad.size()));
    CHECK(!is_ready());
  }
  {
    // 1a. 32-bit rec_n * 20 integer overflow trap: rec_n = 0x40000001u
    std::vector<uint8_t> raw(32, 0);
    std::memcpy(raw.data(), "ORDB", 4);
    write_u16_le(raw, 4, 1);   // version = 1
    write_u16_le(raw, 6, 32);  // header_bytes = 32
    write_u32_le(raw, 20, 0x40000001u);  // rec_n
    finalize_ordb_crc(raw);
    const auto z = make_stored_zlib(raw);
    CHECK(!init_builtin(z.data(), z.size()));
    CHECK(!is_ready());
  }
  {
    // 1b. Missing trailing NUL in string table
    std::vector<uint8_t> raw(32 + 4, 0);
    std::memcpy(raw.data(), "ORDB", 4);
    write_u16_le(raw, 4, 1);
    write_u16_le(raw, 6, 32);
    write_u32_le(raw, 24, 4);  // str_bytes = 4
    std::memcpy(raw.data() + 32, "ABCD", 4);  // no trailing NUL
    finalize_ordb_crc(raw);
    const auto z = make_stored_zlib(raw);
    CHECK(!init_builtin(z.data(), z.size()));
    CHECK(!is_ready());
  }
  {
    // 1c. Unsorted records (rec[0].freq_hz > rec[1].freq_hz)
    std::vector<uint8_t> raw(32 + 40 + 4, 0);
    std::memcpy(raw.data(), "ORDB", 4);
    write_u16_le(raw, 4, 1);
    write_u16_le(raw, 6, 32);
    write_u32_le(raw, 20, 2);  // rec_n = 2
    write_u32_le(raw, 24, 4);  // str_bytes = 4
    write_u32_le(raw, 32 + 0, 100000000u);
    write_u32_le(raw, 32 + 20, 90000000u);
    std::memcpy(raw.data() + 32 + 40, "OK\0\0", 4);
    finalize_ordb_crc(raw);
    const auto z = make_stored_zlib(raw);
    CHECK(!init_builtin(z.data(), z.size()));
    CHECK(!is_ready());
  }
  {
    // 1d. Out-of-bounds record string offset (label_off >= str_bytes)
    std::vector<uint8_t> raw(32 + 20 + 4, 0);
    std::memcpy(raw.data(), "ORDB", 4);
    write_u16_le(raw, 4, 1);
    write_u16_le(raw, 6, 32);
    write_u32_le(raw, 20, 1);  // rec_n = 1
    write_u32_le(raw, 24, 4);  // str_bytes = 4
    write_u32_le(raw, 32 + 0, 100000000u);
    write_u32_le(raw, 32 + 12, 99u);  // callsign_off out of bounds
    std::memcpy(raw.data() + 32 + 20, "OK\0\0", 4);
    finalize_ordb_crc(raw);
    const auto z = make_stored_zlib(raw);
    CHECK(!init_builtin(z.data(), z.size()));
    CHECK(!is_ready());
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

  // 5. TunerRange E4000 gap & direct-sampling guard
  TunerRange e4000{24000000u, 1766000000u, true};
  CHECK(!e4000.allows(1200000000u));
  CHECK(!e4000.allows(1000000u));
  CHECK(e4000.allows(460000000u));
  TunerRange r820t{24000000u, 1766000000u, false};
  CHECK(r820t.allows(1200000000u));

  // 6. Missing-SD graceful fallback & SD precedence (sd_user_system > sd_db_pack > builtin_fcc)
  char root[] = "/tmp/orcsdr-rfdb-XXXXXX";
  CHECK(mkdtemp(root) != nullptr);
  test_root = root;
  orcsdr::storage::FileSystem fs;

  CHECK(load_sd_overlay(fs, 41));
  CHECK(sd_user_record_count() == 0 && sd_pack_record_count() == 0);

  // Add an SD db pack overriding the same FM frequency, plus a unique SD user system on 460.500 MHz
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

  Match sd_m{};
  CHECK(lookup_by_freq(fm_rows[0].freq_hz, 41, 41039, 100000u, &sd_m));
  CHECK(sd_m.source == Source::sd_db_pack);
  CHECK(std::strcmp(sd_m.callsign, "SD-DB") == 0);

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

  CHECK(std::strstr(attribution_text(), "FCC") != nullptr);
  shutdown();
  std::filesystem::remove_all(test_root);
  std::printf("RF_DATABASE_TESTS PASS (%zu builtin records)\n", compressed.size());
  return 0;
}

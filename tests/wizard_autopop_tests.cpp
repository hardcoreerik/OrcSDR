#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "location_store.hpp"
#include "orcsdr_storage.hpp"
#include "p25_decoder_core.hpp"
#include "rf_autopop.hpp"
#include "rf_database.hpp"

namespace orcsdr::p25core {
const char* modulation_name(Modulation m) {
  switch (m) {
    case Modulation::c4fm: return "c4fm";
    case Modulation::cqpsk: return "cqpsk";
    default: return "auto";
  }
}
}  // namespace orcsdr::p25core

namespace orcsdr::storage {
struct File::State {};
File::File(std::shared_ptr<State> state) : state_(std::move(state)) {}
File::operator bool() const { return false; }
size_t File::read(uint8_t*, size_t) { return 0; }
size_t File::read(char*, size_t) { return 0; }
size_t File::readBytes(char*, size_t) { return 0; }
size_t File::readBytesUntil(char, char*, size_t) { return 0; }
size_t File::write(const uint8_t*, size_t) { return 0; }
size_t File::printf(const char*, ...) { return 0; }
size_t File::print(const char*) { return 0; }
bool File::available() const { return false; }
size_t File::size() const { return 0; }
size_t File::position() const { return 0; }
bool File::seek(size_t) { return false; }
bool File::flush() { return false; }
bool File::close() { return true; }
bool File::isDirectory() const { return false; }
const char* File::name() const { return ""; }
uint64_t File::getLastWrite() const { return 0; }
File File::openNextFile() { return {}; }
File FileSystem::open(const char*, const char*, bool) const { return {}; }
bool FileSystem::exists(const char*) const { return false; }
EntryStatus FileSystem::status(const char*) const { return EntryStatus::missing; }
bool FileSystem::mkdir(const char*) const { return false; }
bool FileSystem::remove(const char*) const { return false; }
bool FileSystem::rename(const char*, const char*) const { return false; }
}  // namespace orcsdr::storage

namespace {

[[noreturn]] void fail(const char* expr, int line) {
  std::fprintf(stderr, "WIZARD_AUTOPOP FAIL line=%d check=%s\n", line, expr);
  std::exit(1);
}
#define CHECK(expr) do { if (!(expr)) fail(#expr, __LINE__); } while (false)

struct MockNvsStore {
  std::map<std::string, std::vector<uint8_t>> blobs;

  bool isKey(const char* key) const {
    return key && blobs.find(key) != blobs.end();
  }
  size_t getBytesLength(const char* key) const {
    if (!key) return 0;
    auto it = blobs.find(key);
    return it == blobs.end() ? 0 : it->second.size();
  }
  size_t getBytes(const char* key, void* buf, size_t maxLen) const {
    if (!key || !buf) return 0;
    auto it = blobs.find(key);
    if (it == blobs.end() || it->second.size() > maxLen) return 0;
    std::memcpy(buf, it->second.data(), it->second.size());
    return it->second.size();
  }
  bool putBytes(const char* key, const void* value, size_t len) {
    if (!key || !value) return false;
    const uint8_t* p = static_cast<const uint8_t*>(value);
    blobs[key] = std::vector<uint8_t>(p, p + len);
    return true;
  }
  bool getBool(const char*, bool def = false) const { return def; }
  int32_t getInt(const char*, int32_t def = 0) const { return def; }
};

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
  const char* db_path = argc > 1 ? argv[1] : "apps/orcsdr-tab5/main/orcsdr_us_fcc.ordb.z";
  const auto compressed = read_file_bytes(db_path);
  CHECK(orcsdr::rf_db::init_builtin(compressed.data(), compressed.size()));

  // 1. NVS AreaRecord round-trip + receiver_location snapshot
  MockNvsStore nvs;
  orcsdr::location_store::AreaRecord in{};
  in.state_fips = 41;
  in.county_fips = 41039;
  in.autopop_done = 1;
  std::snprintf(in.area_label, sizeof(in.area_label), "Lane, OR");
  CHECK(orcsdr::location_store::save_area(nvs, in));

  orcsdr::location_store::AreaRecord out{};
  CHECK(orcsdr::location_store::load_area(nvs, &out));
  CHECK(out.state_fips == 41 && out.county_fips == 41039 && out.autopop_done == 1);
  CHECK(std::strcmp(out.area_label, "Lane, OR") == 0);

  // 2. Auto-population for Lane County, OR with no user-edited presets
  orcsdr::rf_db::TunerRange no_hf_e4000{24000000u, 1766000000u, true};
  orcsdr::rf_autopop::UserEditedFlags none_edited{};
  const auto res1 = orcsdr::rf_autopop::build_for_area(41, 41039, no_hf_e4000, none_edited, false);
  CHECK(res1.fm_applied && res1.fm_count > 0);
  // AM broadcast is < 24 MHz, so without direct sampling AM must be filtered out-of-range
  CHECK(res1.am_count == 0 && res1.skipped_out_of_range > 0);
  CHECK(res1.pocsag_applied && res1.pocsag_count > 0);
  CHECK(res1.p25_applied && res1.p25_count > 0);

  // With direct sampling enabled, AM broadcast should populate
  orcsdr::rf_db::TunerRange direct_r820t{500000u, 1766000000u, false};
  const auto res_am = orcsdr::rf_autopop::build_for_area(41, 41039, direct_r820t, none_edited, false);
  CHECK(res_am.am_applied && res_am.am_count > 0);

  // 3. Non-overwrite protection when user_edited.* is true and overwrite_confirmed is false
  orcsdr::rf_autopop::UserEditedFlags user_edited{};
  user_edited.fm = true;
  user_edited.p25 = true;
  const auto res_keep = orcsdr::rf_autopop::build_for_area(41, 41039, direct_r820t, user_edited, false);
  CHECK(!res_keep.fm_applied && res_keep.fm_skipped_user);
  CHECK(!res_keep.p25_applied && res_keep.p25_skipped_user);
  CHECK(res_keep.am_applied && !res_keep.am_skipped_user);
  CHECK(res_keep.pocsag_applied && !res_keep.pocsag_skipped_user);

  // 4. Confirmed overwrite replaces user-edited categories
  const auto res_force = orcsdr::rf_autopop::build_for_area(41, 41039, direct_r820t, user_edited, true);
  CHECK(res_force.fm_applied && !res_force.fm_skipped_user);
  CHECK(res_force.p25_applied && !res_force.p25_skipped_user);

  orcsdr::rf_db::shutdown();
  std::printf("WIZARD_AUTOPOP_TESTS PASS\n");
  return 0;
}

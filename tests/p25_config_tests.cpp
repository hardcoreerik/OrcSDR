#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <filesystem>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "p25_config.hpp"

namespace {
std::string test_root;
bool g_partial_write = false;
bool g_sync_failure = false;
bool g_close_failure = false;

std::string host_path(const char* path) {
  return test_root + (path ? path : "");
}
}

namespace orcsdr::storage {

struct File::State {
  ~State() { if (stream) fclose(stream); if (directory) closedir(directory); }
  FILE* stream = nullptr;
  DIR* directory = nullptr;
  std::string path;
};

File::File(std::shared_ptr<State> state) : state_(std::move(state)) {}
File::operator bool() const { return state_ && (state_->stream || state_->directory); }
size_t File::read(uint8_t* data, size_t size) { return !state_ || !state_->stream ? 0 : fread(data, 1, size, state_->stream); }
size_t File::read(char* data, size_t size) { return read(reinterpret_cast<uint8_t*>(data), size); }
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
  if (!state_ || !state_->stream) return 0;
  const bool temporary = state_->path.size() >= 5 &&
                         state_->path.compare(state_->path.size() - 5, 5, ".part") == 0;
  const size_t requested = g_partial_write && temporary && size > 0 ? size - 1 : size;
  return fwrite(data, 1, requested, state_->stream);
}
size_t File::printf(const char* format, ...) {
  if (!state_ || !state_->stream) return 0;
  va_list args;
  va_start(args, format);
  const int result = vfprintf(state_->stream, format, args);
  va_end(args);
  return result > 0 ? static_cast<size_t>(result) : 0;
}
size_t File::print(const char* value) { return value ? write(reinterpret_cast<const uint8_t*>(value), strlen(value)) : 0; }
bool File::available() const {
  if (!state_ || !state_->stream) return false;
  const long current = ftell(state_->stream);
  fseek(state_->stream, 0, SEEK_END);
  const long end = ftell(state_->stream);
  fseek(state_->stream, current, SEEK_SET);
  return current < end;
}
size_t File::size() const { return 0; }
size_t File::position() const { return !state_ || !state_->stream ? 0 : static_cast<size_t>(ftell(state_->stream)); }
bool File::seek(size_t position) { return state_ && state_->stream && fseek(state_->stream, static_cast<long>(position), SEEK_SET) == 0; }
bool File::flush() { return !state_ || !state_->stream || fflush(state_->stream) == 0; }
bool File::sync() {
  return state_ && state_->stream && fflush(state_->stream) == 0 && !g_sync_failure;
}
bool File::close() {
  if (!state_) return true;
  bool ok = true;
  if (state_->stream) {
    ok = fclose(state_->stream) == 0;
    state_->stream = nullptr;
  }
  if (state_->directory) {
    ok = closedir(state_->directory) == 0 && ok;
    state_->directory = nullptr;
  }
  state_.reset();
  return ok && !g_close_failure;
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
  struct stat info{};
  auto state = std::make_shared<File::State>();
  state->path = path;
  if (stat(local.c_str(), &info) == 0 && S_ISDIR(info.st_mode))
    state->directory = opendir(local.c_str());
  else
    state->stream = fopen(local.c_str(), mode && mode[0] == 'w' ? "wb" : "rb");
  return File{std::move(state)};
}
bool FileSystem::exists(const char* path) const { return path && std::filesystem::exists(host_path(path)); }
bool FileSystem::mkdir(const char* path) const {
  return path && (std::filesystem::exists(host_path(path)) ||
                  std::filesystem::create_directories(host_path(path)));
}
bool FileSystem::remove(const char* path) const { return path && std::filesystem::remove(host_path(path)); }
bool FileSystem::rename(const char* from, const char* to) const {
  if (!from || !to) return false;
  std::error_code error;
  std::filesystem::rename(host_path(from), host_path(to), error);
  return !error;
}

}  // namespace orcsdr::storage

namespace {

[[noreturn]] void fail(const char* expression, int line) {
  std::fprintf(stderr, "P25 CONFIG FAIL line=%d check=%s\n", line, expression);
  std::exit(1);
}

#define CHECK(expression) do { if (!(expression)) fail(#expression, __LINE__); } while (false)

void write_text(const char* path, const char* text) {
  std::filesystem::create_directories(std::filesystem::path(host_path(path)).parent_path());
  FILE* file = fopen(host_path(path).c_str(), "wb");
  CHECK(file != nullptr);
  CHECK(fwrite(text, 1, strlen(text), file) == strlen(text));
  fclose(file);
}

std::string read_text(const char* path) {
  FILE* file = fopen(host_path(path).c_str(), "rb");
  CHECK(file != nullptr);
  char buffer[2048]{};
  const size_t bytes = fread(buffer, 1, sizeof(buffer) - 1, file);
  fclose(file);
  return std::string(buffer, bytes);
}

bool same_config(const orcsdr::p25config::Config& a,
                 const orcsdr::p25config::Config& b) {
  using namespace orcsdr::p25config;
  if (a.version != b.version || strcmp(a.system_name, b.system_name) != 0 ||
      a.nac != b.nac || a.wacn != b.wacn || a.system_id != b.system_id ||
      a.rfss != b.rfss || a.site != b.site ||
      a.control_channel_count != b.control_channel_count ||
      a.last_control_channel_hz != b.last_control_channel_hz ||
      a.auto_follow != b.auto_follow || a.encryption_skip != b.encryption_skip ||
      a.modulation != b.modulation ||
      std::fabs(a.cqpsk_timing_gain - b.cqpsk_timing_gain) > 0.00000051f ||
      std::fabs(a.cqpsk_carrier_gain - b.cqpsk_carrier_gain) > 0.00000051f ||
      a.hold_talkgroup != b.hold_talkgroup ||
      a.talkgroup_count != b.talkgroup_count) return false;
  for (size_t i = 0; i < a.control_channel_count; ++i)
    if (a.control_channels_hz[i] != b.control_channels_hz[i]) return false;
  for (size_t i = 0; i < a.talkgroup_count; ++i)
    if (a.talkgroups[i].id != b.talkgroups[i].id ||
        strcmp(a.talkgroups[i].alias, b.talkgroups[i].alias) != 0) return false;
  return true;
}

struct Run {
  Run() {
    char root[] = "/tmp/orcsdr-p25-XXXXXX";
    CHECK(mkdtemp(root) != nullptr);
    test_root = root;
    using namespace orcsdr::p25config;
    orcsdr::storage::FileSystem fs;
    Config config{};
    StoreState state{};
    char error[64]{};

    defaults(&config);
    CHECK(config.control_channel_count == 0);
    CHECK(std::strcmp(config.system_name, "No P25 system configured") == 0);
    CHECK(!validate(config, error, sizeof(error)));
    CHECK(load_active(fs, &config, &state, error, sizeof(error)) == LoadResult::missing);

    constexpr char migrated[] =
        "version=1\nsystem_name=Portable Test\nwacn=781824\nsystem_id=101\n"
        "rfss=1\nsite=2\ncontrol_channel_hz=155000000\n"
        "control_channel_hz=851012500\nlast_control_channel_hz=851012500\n"
        "talkgroup=123,Dispatch\n";
    write_text(kLegacyPath, migrated);
    CHECK(load_active(fs, &config, &state, error, sizeof(error)) == LoadResult::ok);
    CHECK(state.count == 1 && std::strcmp(state.active_id, "legacy-import") == 0);
    CHECK(fs.exists(kLegacyPath));
    CHECK(fs.exists("/orcsdr/p25/legacy-import/profile.cfg"));
    CHECK(config.version == kSchemaVersion && config.control_channel_count == 2);

    write_text("/orcsdr/duplicate.cfg", migrated);
    CHECK(!import_profile(fs, "/orcsdr/missing.cfg", "missing-source", &state,
                          error, sizeof(error)));
    CHECK(std::strcmp(error, "import source not found") == 0);
    CHECK(!import_profile(fs, "/orcsdr/duplicate.cfg", "p25_reserved", &state,
                          error, sizeof(error)));
    CHECK(std::strcmp(error, "p25_ ids are reserved for catalog packs") == 0);
    CHECK(!import_profile(fs, "/orcsdr/duplicate.cfg", "duplicate", &state,
                          error, sizeof(error)));
    CHECK(std::strcmp(error, "system identity already installed") == 0);
    CHECK(export_profile(fs, "legacy-import", "/orcsdr/exports/test.cfg",
                         error, sizeof(error)));
    CHECK(!export_profile(fs, "legacy-import", "/orcsdr/p25/escape.cfg",
                          error, sizeof(error)));
    CHECK(!export_profile(fs, "legacy-import", "/orcsdr/exports/../escape.cfg",
                          error, sizeof(error)));
    CHECK(!export_profile(fs, "legacy-import", "/orcsdr/exports/nested/file.cfg",
                          error, sizeof(error)));
    CHECK(!export_profile(fs, "legacy-import", "/orcsdr/exports/",
                          error, sizeof(error)));
    CHECK(!export_profile(fs, "../invalid", "/orcsdr/exports/invalid.cfg",
                          error, sizeof(error)));
    CHECK(std::strcmp(error, "invalid profile id") == 0);
    CHECK(!export_profile(fs, "not-installed", "/orcsdr/exports/missing.cfg",
                          error, sizeof(error)));
    CHECK(std::strcmp(error, "profile not found") == 0);

    constexpr char full_profile[] =
        "version=2\n"
        "system_name=Round Trip P25\n"
        "nac=291\n"
        "wacn=703710\n"
        "system_id=801\n"
        "rfss=4\n"
        "site=5\n"
        "control_channel_hz=851012500\n"
        "control_channel_hz=851037500\n"
        "last_control_channel_hz=851037500\n"
        "auto_follow=false\n"
        "encryption_skip=false\n"
        "modulation=cqpsk\n"
        "cqpsk_timing_gain=0.004321\n"
        "cqpsk_carrier_gain=0.009876\n"
        "hold_talkgroup=1234\n"
        "talkgroup=1234,Fire Dispatch\n"
        "talkgroup=4321,Operations\n";
    write_text("/orcsdr/round-trip-source.cfg", full_profile);
    CHECK(import_profile(fs, "/orcsdr/round-trip-source.cfg", "round-trip",
                         &state, error, sizeof(error)));
    Config expected{}, exported{};
    CHECK(parse(full_profile, &expected, error, sizeof(error)));
    CHECK(export_profile(fs, "round-trip", "/orcsdr/exports/round-trip.cfg",
                         error, sizeof(error)));
    CHECK(load(fs, "/orcsdr/exports/round-trip.cfg", &exported,
               error, sizeof(error)) == LoadResult::ok);
    CHECK(same_config(expected, exported));
    CHECK(!import_profile(fs, "/orcsdr/exports/round-trip.cfg", "round-trip-copy",
                          &state, error, sizeof(error)));
    CHECK(std::strcmp(error, "system identity already installed") == 0);

    constexpr char keep_export[] = "existing export must survive failed replacement\n";
    write_text("/orcsdr/exports/round-trip.cfg", keep_export);
    g_partial_write = true;
    CHECK(!export_profile(fs, "round-trip", "/orcsdr/exports/round-trip.cfg",
                          error, sizeof(error)));
    g_partial_write = false;
    CHECK(read_text("/orcsdr/exports/round-trip.cfg") == keep_export);
    g_sync_failure = true;
    CHECK(!export_profile(fs, "round-trip", "/orcsdr/exports/round-trip.cfg",
                          error, sizeof(error)));
    g_sync_failure = false;
    CHECK(read_text("/orcsdr/exports/round-trip.cfg") == keep_export);
    g_close_failure = true;
    CHECK(!export_profile(fs, "round-trip", "/orcsdr/exports/round-trip.cfg",
                          error, sizeof(error)));
    g_close_failure = false;
    CHECK(read_text("/orcsdr/exports/round-trip.cfg") == keep_export);
    CHECK(!fs.exists("/orcsdr/exports/round-trip.cfg.part"));

    CHECK(rename_profile(fs, "legacy-import", "Renamed", &state, error, sizeof(error)));
    CHECK(select(fs, "legacy-import", &config, &state, error, sizeof(error)));
    CHECK(std::strcmp(config.system_name, "Renamed") == 0);
    write_text("/orcsdr/p25/legacy-import/profile.cfg", "interrupted\n");
    CHECK(select(fs, "legacy-import", &config, &state, error, sizeof(error)));
    CHECK(std::strcmp(config.system_name, "Portable Test") == 0);
    CHECK(delete_profile(fs, "round-trip", &state, error, sizeof(error)));
    CHECK(delete_profile(fs, "legacy-import", &state, error, sizeof(error)));
    CHECK(state.count == 0 && !fs.exists(kActivePath));

    constexpr char generic[] =
        "version=2\nsystem_name=Generic\ncontrol_channel_hz=851012500\n";
    write_text("/orcsdr/generic.cfg", generic);
    for (size_t i = 0; i < kMaxProfiles; ++i) {
      char id[32]{};
      snprintf(id, sizeof(id), "profile-%u", static_cast<unsigned>(i));
      CHECK(import_profile(fs, "/orcsdr/generic.cfg", id, &state, error, sizeof(error)));
    }
    CHECK(state.count == kMaxProfiles);
    CHECK(!import_profile(fs, "/orcsdr/generic.cfg", "profile-overflow", &state,
                          error, sizeof(error)));
    CHECK(std::strcmp(error, "profile limit reached") == 0);

    CHECK(!parse("version=2\nsystem_name=Bad\ncontrol_channel_hz=1\n",
                 &config, error, sizeof(error)));
    CHECK(!parse("version=2\nsystem_name=Bad\nunknown=value\n",
                 &config, error, sizeof(error)));
    CHECK(valid_profile_id("wacn-12345_sys-123"));
    CHECK(!valid_profile_id("../escape"));
    CHECK(self_check());
    std::filesystem::remove_all(test_root);
  }
} run;

}  // namespace

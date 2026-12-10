#pragma once
// stdio-backed orcsdr::storage for host tests: SD paths such as /orcsdr/db/x map to
// host_storage_root() + "/orcsdr/db/x". Include in exactly one translation unit per test binary.

#include <cerrno>
#include <sys/stat.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

#include "orcsdr_storage.hpp"

inline std::string& host_storage_root() {
  static std::string root;
  return root;
}

namespace orcsdr::storage {

struct File::State {
  ~State() {
    if (stream) std::fclose(stream);
  }
  FILE* stream = nullptr;
  std::filesystem::directory_iterator dir{};
  bool is_dir = false;
  std::string path;
  std::string root;  // the card it was opened on: reads fail once that card is gone
};

namespace host_detail {
inline size_t opens = 0;  // FileSystem::open calls
inline std::string local(const char* path) { return host_storage_root() + (path ? path : ""); }
}  // namespace host_detail

File::File(std::shared_ptr<State> state) : state_(std::move(state)) {}
File::operator bool() const { return state_ && (state_->stream || state_->is_dir); }
size_t File::read(uint8_t* data, size_t size) {
  if (!state_ || !state_->stream || state_->root != host_storage_root()) return 0;
  return std::fread(data, 1, size, state_->stream);
}
size_t File::read(char* data, size_t size) { return read(reinterpret_cast<uint8_t*>(data), size); }
size_t File::readBytes(char* data, size_t size) { return read(data, size); }
size_t File::readBytesUntil(char delimiter, char* data, size_t size) {
  if (!state_ || !state_->stream) return 0;
  size_t count = 0;
  for (; count < size; ++count) {
    const int value = std::fgetc(state_->stream);
    if (value == EOF || value == delimiter) break;
    data[count] = static_cast<char>(value);
  }
  return count;
}
size_t File::write(const uint8_t* data, size_t size) {
  return !state_ || !state_->stream ? 0 : std::fwrite(data, 1, size, state_->stream);
}
size_t File::printf(const char* format, ...) {
  if (!state_ || !state_->stream) return 0;
  va_list args;
  va_start(args, format);
  const int result = std::vfprintf(state_->stream, format, args);
  va_end(args);
  return result > 0 ? static_cast<size_t>(result) : 0;
}
size_t File::print(const char* value) {
  return value ? write(reinterpret_cast<const uint8_t*>(value), std::strlen(value)) : 0;
}
bool File::available() const { return position() < size(); }
size_t File::size() const {
  if (!state_ || !state_->stream) return 0;
  const long current = std::ftell(state_->stream);
  std::fseek(state_->stream, 0, SEEK_END);
  const long end = std::ftell(state_->stream);
  std::fseek(state_->stream, current, SEEK_SET);
  return end > 0 ? static_cast<size_t>(end) : 0;
}
size_t File::position() const {
  return !state_ || !state_->stream ? 0 : static_cast<size_t>(std::ftell(state_->stream));
}
bool File::seek(size_t position) {
  return state_ && state_->stream && std::fseek(state_->stream, static_cast<long>(position), SEEK_SET) == 0;
}
bool File::flush() { return !state_ || !state_->stream || std::fflush(state_->stream) == 0; }
bool File::sync() { return flush(); }
bool File::truncate(size_t) { return false; }
bool File::close() {
  state_.reset();
  return true;
}
bool File::isDirectory() const { return state_ && state_->is_dir; }
const char* File::name() const { return state_ ? state_->path.c_str() : ""; }
uint64_t File::getLastWrite() const { return 0; }
File File::openNextFile() {
  if (!state_ || !state_->is_dir) return {};
  auto& it = state_->dir;
  if (it == std::filesystem::directory_iterator{}) return {};
  const std::string child = state_->path + "/" + it->path().filename().string();
  ++it;
  return FileSystem{}.open(child.c_str());
}

File FileSystem::open(const char* path, const char* mode, bool) const {
  if (!path) return {};
  ++host_detail::opens;
  const std::string local = host_detail::local(path);
  auto state = std::make_shared<File::State>();
  state->path = path;
  state->root = host_storage_root();
  std::error_code ec;
  if (std::filesystem::is_directory(local, ec)) {
    state->is_dir = true;
    state->dir = std::filesystem::directory_iterator(local, ec);
  } else {
    state->stream = std::fopen(local.c_str(), mode && mode[0] == 'w' ? "wb" : "rb");
  }
  return File{std::move(state)};
}
bool FileSystem::exists(const char* path) const {
  std::error_code ec;
  return path && std::filesystem::exists(host_detail::local(path), ec);
}
EntryStatus FileSystem::status(const char* path) const {
  if (!path) return EntryStatus::error;
  std::error_code ec;
  const std::string local = host_detail::local(path);
  struct stat info{};
  if (::stat(local.c_str(), &info) != 0)  // as on the card: only ENOENT means it is not there
    return errno == ENOENT ? EntryStatus::missing : EntryStatus::error;
  return std::filesystem::is_directory(local, ec) ? EntryStatus::directory : EntryStatus::file;
}
bool FileSystem::mkdir(const char* path) const {
  std::error_code ec;
  return path && (std::filesystem::exists(host_detail::local(path), ec) ||
                  std::filesystem::create_directories(host_detail::local(path), ec));
}
bool FileSystem::remove(const char* path) const {
  std::error_code ec;
  return path && std::filesystem::remove(host_detail::local(path), ec);
}
bool FileSystem::rename(const char* from, const char* to) const {
  if (!from || !to) return false;
  std::error_code ec;
  std::filesystem::rename(host_detail::local(from), host_detail::local(to), ec);
  return !ec;
}

}  // namespace orcsdr::storage

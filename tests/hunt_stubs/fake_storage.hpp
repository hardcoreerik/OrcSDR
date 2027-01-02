#pragma once
// TEST ONLY: orcsdr_storage.hpp over a map in memory. Include in exactly one translation unit of a test.
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "orcsdr_storage.hpp"

namespace fake {
inline std::map<std::string, std::string> files;
inline std::string fail_suffix;   // writes to paths ending in this are cut short
inline bool mounted = true;
}  // namespace fake

namespace orcsdr::storage {
struct File::State {
  std::string path;
  size_t at = 0;
};
File::File(std::shared_ptr<State> state) : state_(std::move(state)) {}
File::operator bool() const { return state_ != nullptr; }
size_t File::read(uint8_t* data, size_t size) {
  const std::string& body = fake::files[state_->path];
  const size_t n = state_->at < body.size() ? std::min(size, body.size() - state_->at) : 0;
  std::memcpy(data, body.data() + state_->at, n);
  state_->at += n;
  return n;
}
size_t File::readBytesUntil(char delimiter, char* data, size_t size) {
  size_t n = 0;
  uint8_t c;
  while (n < size && read(&c, 1) == 1 && c != delimiter) data[n++] = static_cast<char>(c);
  return n;
}
size_t File::write(const uint8_t* data, size_t size) {
  const std::string& s = fake::fail_suffix;
  const std::string& p = state_->path;
  if (!s.empty() && p.size() >= s.size() && p.compare(p.size() - s.size(), s.size(), s) == 0) size /= 2;
  fake::files[p].append(reinterpret_cast<const char*>(data), size);
  return size;
}
size_t File::printf(const char* format, ...) {
  char line[256];
  va_list args;
  va_start(args, format);
  const int n = std::vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  return write(reinterpret_cast<const uint8_t*>(line), static_cast<size_t>(n));
}
bool File::available() const { return state_->at < fake::files[state_->path].size(); }
size_t File::size() const { return fake::files[state_->path].size(); }
bool File::seek(size_t position) { state_->at = position; return true; }
bool File::close() { return true; }
File FileSystem::open(const char* path, const char* mode, bool) const {
  if (!fake::mounted || (mode[0] == 'r' && !fake::files.count(path))) return File();
  if (mode[0] == 'w') fake::files[path].clear();
  else if (mode[0] == 'a') fake::files[path];
  return File(std::make_shared<File::State>(File::State{path, 0}));
}
bool FileSystem::exists(const char* path) const { return fake::files.count(path) != 0; }
bool FileSystem::mkdir(const char*) const { return true; }
bool FileSystem::remove(const char* path) const { return fake::files.erase(path) != 0; }
bool mounted() { return fake::mounted; }
FileSystem& filesystem() { static FileSystem fs; return fs; }
uint64_t free_bytes() { return 1ull << 30; }
}  // namespace orcsdr::storage

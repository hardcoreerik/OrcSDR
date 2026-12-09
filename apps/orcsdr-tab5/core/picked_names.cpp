#include "picked_names.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orcsdr::picked_names {
namespace {

// Printable ASCII only, so one name stays one line and draws in the device font.
void copy_name(char* out, const char* name) {
  size_t n = 0;
  for (; name && *name && n + 1 < kName; ++name)
    if (*name >= 0x20 && *name < 0x7F) out[n++] = *name;
  out[n] = '\0';
}

bool same_system(const Channel& a, const Channel& b) { return a.wacn && a.wacn == b.wacn && a.sysid == b.sysid; }

}  // namespace

const char* Table::find(const Channel& channel) const {
  for (size_t i = 0; i < count_; ++i)
    if (same_system(entries_[i].channel, channel)) return entries_[i].name;
  for (size_t i = 0; i < count_; ++i) {
    const Channel& c = entries_[i].channel;
    // Another system now on the same frequency is not the one that was named.
    if (channel.freq_hz && c.freq_hz == channel.freq_hz && (!c.wacn || !channel.wacn)) return entries_[i].name;
  }
  return nullptr;
}

Table::Entry* Table::at_frequency(uint32_t freq_hz) {
  for (size_t i = 0; i < count_; ++i)
    if (entries_[i].channel.freq_hz == freq_hz) return &entries_[i];
  return nullptr;
}

void Table::append(const Channel& channel, const char* name) {
  char kept[kName];
  copy_name(kept, name);       // `name` may point into the table, which is about to move
  if (count_ == kEntries) {    // full: the oldest goes
    std::memmove(entries_, entries_ + 1, sizeof(entries_[0]) * (kEntries - 1));
    --count_;
  }
  entries_[count_].channel = channel;
  std::memcpy(entries_[count_].name, kept, kName);
  ++count_;
}

void Table::pick(const Channel& channel, const char* name) {
  char kept[kName];
  copy_name(kept, name);
  if (!channel.freq_hz || !kept[0]) return;
  for (size_t i = 0; i < count_; ++i)
    if (same_system(entries_[i].channel, channel)) std::memcpy(entries_[i].name, kept, kName);
  if (Entry* e = at_frequency(channel.freq_hz)) {
    if (channel.wacn || !e->channel.wacn) e->channel = channel;
    std::memcpy(e->name, kept, kName);
  } else {
    append(channel, kept);
  }
}

bool Table::note(const Channel& channel) {
  if (!channel.freq_hz || !channel.wacn) return false;
  if (Entry* e = at_frequency(channel.freq_hz)) {
    if (e->channel.wacn) return false;
    e->channel = channel;     // picked before the system was identified: now it covers the system's channels
    return true;
  }
  for (size_t i = 0; i < count_; ++i) {
    if (!same_system(entries_[i].channel, channel)) continue;
    append(channel, entries_[i].name);
    return true;
  }
  return false;
}

size_t Table::serialize(char* out, size_t cap) const {
  if (!out || cap == 0) return 0;
  size_t used = 0;
  auto add = [&](int n) { used += n > 0 && static_cast<size_t>(n) < cap - used ? static_cast<size_t>(n) : 0; };
  add(std::snprintf(out, cap, "freq_hz,wacn,sysid,name\n"));
  for (size_t i = 0; i < count_; ++i) {
    const Entry& e = entries_[i];
    char system[16] = ",";
    if (e.channel.wacn)
      std::snprintf(system, sizeof(system), "%05lX,%03X", static_cast<unsigned long>(e.channel.wacn),
                    static_cast<unsigned>(e.channel.sysid));
    add(std::snprintf(out + used, cap - used, "%lu,%s,%s\n", static_cast<unsigned long>(e.channel.freq_hz), system,
                      e.name));
  }
  return used;
}

void Table::load(const char* text, size_t length) {
  count_ = 0;
  const char* end = text + length;
  while (text && text < end) {
    const char* stop = static_cast<const char*>(std::memchr(text, '\n', static_cast<size_t>(end - text)));
    if (!stop) stop = end;
    char line[128];
    const size_t n = static_cast<size_t>(stop - text) < sizeof(line) - 1 ? static_cast<size_t>(stop - text)
                                                                          : sizeof(line) - 1;
    std::memcpy(line, text, n);
    line[n] = '\0';
    text = stop + 1;
    char* a = std::strchr(line, ',');
    char* b = a ? std::strchr(a + 1, ',') : nullptr;
    char* c = b ? std::strchr(b + 1, ',') : nullptr;
    if (!c) continue;
    Channel channel;
    char* number_end = nullptr;
    channel.freq_hz = static_cast<uint32_t>(std::strtoul(line, &number_end, 10));
    if (number_end != a || !channel.freq_hz) continue;   // the header line, or junk
    channel.wacn = static_cast<uint32_t>(std::strtoul(a + 1, nullptr, 16));
    channel.sysid = static_cast<uint16_t>(std::strtoul(b + 1, nullptr, 16));
    char name[kName];
    copy_name(name, c + 1);
    if (name[0] && !at_frequency(channel.freq_hz)) append(channel, name);
  }
}

}  // namespace orcsdr::picked_names

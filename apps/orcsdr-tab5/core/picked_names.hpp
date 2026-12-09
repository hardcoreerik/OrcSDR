#pragma once
// Names the user picked from a MATCH report, remembered by channel and, for P25, by system (WACN + System ID).
// Pure and host-testable: no storage or display. A picked name is the user's own label, never RF evidence.
// File: one "freq_hz,wacn,sysid,name" line per channel (wacn and sysid in hex, empty when unknown); hand editable.

#include <cstddef>
#include <cstdint>

namespace orcsdr::picked_names {

constexpr size_t kEntries = 64;
constexpr size_t kName = 36;
constexpr size_t kFileBytes = 64 + kEntries * 64;

struct Channel {
  uint32_t freq_hz = 0;
  uint32_t wacn = 0;     // 0 = system not known
  uint16_t sysid = 0;
};

class Table {
 public:
  // The name for this channel: by system when it is known, else by frequency. Null when none was picked.
  const char* find(const Channel& channel) const;
  // Name a channel. A known system is renamed on every channel it was seen on.
  void pick(const Channel& channel, const char* name);
  // A channel of an already picked system was tuned: remember it. True when the table changed.
  bool note(const Channel& channel);
  size_t serialize(char* out, size_t cap) const;
  void load(const char* text, size_t length);   // replaces the table; bad lines are skipped
  size_t size() const { return count_; }

 private:
  struct Entry {
    Channel channel{};
    char name[kName]{};
  };
  Entry* at_frequency(uint32_t freq_hz);
  void append(const Channel& channel, const char* name);
  Entry entries_[kEntries]{};
  size_t count_ = 0;
};

}  // namespace orcsdr::picked_names

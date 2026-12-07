#pragma once

#include <cstddef>
#include <cstdint>

// CAPCODE identity table: pure in-RAM logic, no FreeRTOS/SD dependency here
// (matching the pocsag_decoder_core precedent), so it is host-testable.
// SD persistence (orcsdr::pocsag_store::load/save, in pocsag_store_io.cpp)
// is a separate, non-host-tested layer that only translates this table
// to/from /orcsdr/pocsag/identities.cfg using the same atomic .part/.bak
// write pattern as the existing P25 profile store.
namespace orcsdr::pocsag_store {

// Where an auto-log append goes after a failed write at `failed_at`. Rewinds only if the file still ends with the start of
// what is about to be written (the partial copy of that write); a replaced or edited file is appended to instead.
// `read_at(offset, buffer, size)` returns false when the bytes cannot be read.
template <class ReadAt>
size_t retry_append_offset(size_t file_size, size_t failed_at, const char* header, size_t header_len, const char* rows,
                           size_t rows_len, ReadAt read_at) {
  if (failed_at >= file_size) return file_size;
  const size_t head = failed_at == 0 ? header_len : 0;
  const size_t tail = file_size - failed_at;
  if (tail > head + rows_len) return file_size;
  uint8_t piece[128];
  for (size_t done = 0; done < tail;) {
    const size_t n = tail - done < sizeof(piece) ? tail - done : sizeof(piece);
    if (!read_at(failed_at + done, piece, n)) return file_size;
    for (size_t i = 0; i < n; ++i, ++done) {
      const char want = done < head ? header[done] : rows[done - head];
      if (static_cast<char>(piece[i]) != want) return file_size;
    }
  }
  return failed_at;
}

constexpr size_t kMaxIdentities = 64;
constexpr size_t kAliasLen = 20;
constexpr size_t kGroupLen = 12;
constexpr size_t kNotesLen = 32;

struct Identity {
  uint32_t frequency_hz = 0;
  uint32_t capcode = 0;
  char alias[kAliasLen] = {};
  char group[kGroupLen] = {};
  bool watched = false;
  bool muted = false;
  char notes[kNotesLen] = {};
  uint64_t first_seen_ms = 0;
  uint64_t last_seen_ms = 0;
  uint32_t hit_count = 0;
};

class Table {
 public:
  void reset();

  // Records a decoded message's capcode: creates a bounded identity record
  // if this capcode has not been seen before (evicting the least-recently-
  // seen unwatched record if the table is full; watched records are never
  // evicted), and always bumps hit_count/last_seen. Returns the identity's
  // index, or -1 only if the table is full of watched records.
  int record_hit(uint32_t capcode, uint64_t now_ms);
  int record_hit_freq(uint32_t freq_hz, uint32_t capcode, uint64_t now_ms);

  int find(uint32_t capcode) const;
  int find_freq(uint32_t freq_hz, uint32_t capcode) const;
  size_t count() const { return count_; }
  const Identity* at(size_t index) const;

  bool set_alias(uint32_t capcode, const char* alias);
  bool set_group(uint32_t capcode, const char* group);
  bool set_watched(uint32_t capcode, bool watched);
  bool set_muted(uint32_t capcode, bool muted);
  bool set_notes(uint32_t capcode, const char* notes);

  bool set_alias_freq(uint32_t freq_hz, uint32_t capcode, const char* alias);
  bool set_group_freq(uint32_t freq_hz, uint32_t capcode, const char* group);
  bool set_watched_freq(uint32_t freq_hz, uint32_t capcode, bool watched);
  bool set_muted_freq(uint32_t freq_hz, uint32_t capcode, bool muted);
  bool is_muted(uint32_t freq_hz, uint32_t capcode) const;

  size_t format_csv(char* out, size_t out_cap) const;
  size_t load_csv(const char* text, size_t len);

  // Direct restore from a persisted record (SD load), bypassing the
  // hit-tracking semantics of record_hit. Returns false if the table is
  // full or the capcode already exists.
  bool restore(const Identity& identity);

  static bool self_check();

 private:
  Identity identities_[kMaxIdentities]{};
  size_t count_ = 0;
};

}  // namespace orcsdr::pocsag_store

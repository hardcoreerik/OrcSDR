#pragma once
// "Match frequencies": rank the licences and user entries that could explain a frequency.
// Pure and host-testable. No storage, display or radio access. A licence is never proof of who transmits.

#include <cstddef>
#include <cstdint>

namespace orcsdr::freq_match {

// Modes a record lists (0 = the source does not say).
constexpr uint8_t kEmissionFm = 1, kEmissionP25 = 2, kEmissionDmr = 4, kEmissionNxdn = 8;

enum class Context : uint8_t { any, broadcast_fm, broadcast_am, paging, land_mobile };
enum class Kind : uint8_t { land_mobile, paging, fm, am, weather };
enum class Origin : uint8_t { user_card, state_db, builtin };
enum class Confidence : uint8_t { not_listed, weak, possible, likely, confirmed };

constexpr int kNearKm = 80;
constexpr size_t kEntries = 64;
constexpr size_t kRows = 5;
constexpr size_t kAdjacentRows = 2;

struct Query {
  uint32_t freq_hz = 0;
  Context context = Context::any;
  uint8_t emission = 0;       // kEmission* of the decoded signal, 0 = not known
  uint16_t nac = 0;           // decoded P25 NAC, 0 = none
  uint8_t state_fips = 0;
  uint32_t county_fips = 0;
  uint8_t near_states[7]{};   // other states within kNearKm, 0 = unused
};

struct Entry {
  uint32_t freq_hz = 0;
  uint32_t county_fips = 0;   // 0 = statewide, national or a user entry
  uint8_t state_fips = 0;     // 0 = national or a user entry
  uint8_t flags = 0;          // kEmission*
  Kind kind = Kind::land_mobile;
  Origin origin = Origin::builtin;
  int16_t distance_km = -1;   // receiver to county centre, -1 = unknown
  uint16_t nac = 0;           // user entries only
  char callsign[12]{};
  char name[44]{};
};

struct Row {
  char name[48]{};
  char detail[80]{};
};

struct Report {
  Confidence confidence = Confidence::not_listed;
  char title[80]{};
  char summary[80]{};
  Row rows[kRows]{};
  uint8_t row_count = 0;
  char adjacent[kAdjacentRows][96]{};
  uint8_t adjacent_count = 0;
  char searched[128]{};
};

// What a search could actually read, so the report never claims more than that.
enum class DataState : uint8_t { ok, not_installed, damaged, no_memory, state_missing };
struct Searched {
  bool located = false;       // a US state is set
  bool builtin = false;       // the built-in list loaded
  DataState state_data = DataState::not_installed;
  uint32_t state_date = 0;    // yyyymmdd of the public safety data
  bool nearby_unread = false; // a neighbouring state's data could not be read
  bool card = false;          // the user's SD entries were searched
  bool card_partial = false;  // ... but part of the card's database could not be read
};
void describe_search(const Searched& searched, char* out, size_t cap);

// Frequency windows: inside `exact` is a match, inside `adjacent` is only a neighbouring channel.
uint32_t exact_tolerance_hz(Context context, uint32_t freq_hz);
uint32_t adjacent_tolerance_hz(Context context, uint32_t freq_hz);

// 700 MHz narrowband channels the FCC reserves for each state's own licence (47 CFR 90.531(b)(5)).
// That licence lists no frequencies, so a frequency search alone cannot name statewide systems.
bool state_700mhz_channel(uint32_t freq_hz);
// Call sign of the state's active licence (radio service SL), or null when it holds none.
const char* state_700mhz_licence(uint8_t state_fips, const char** state_abbr);

// Searches the built-in list and then names the nearby states. Either step can be the one whose retry loads the list,
// so a listing pass that found nothing to read runs again afterwards (it reports no matches when it fails).
template <class List, class Near>
bool list_then_near(List list, Near near_states) {
  bool listed = list();
  near_states();
  if (!listed && (listed = list())) near_states();
  return listed;
}

// Splits a file read in blocks into lines; read(buffer, size) returns 0 at the end. A line longer than line[] is cut.
// One pass over the file: asking the card "is there more?" per line seeks twice and drops the read buffer each time.
template <class Read, class Line>
void for_each_line(Read read, char* line, size_t line_size, unsigned max_lines, Line on_line) {
  char block[256];
  size_t used = 0;
  unsigned lines = 0;
  for (size_t n; lines < max_lines && (n = read(block, sizeof(block))) != 0;) {
    for (size_t i = 0; i < n && lines < max_lines; ++i) {
      if (block[i] == '\n') {
        line[used] = '\0';
        on_line(line);
        used = 0;
        ++lines;
      } else if (used + 1 < line_size) {
        line[used++] = block[i];
      }
    }
  }
  if (used && lines < max_lines) {
    line[used] = '\0';
    on_line(line);
  }
}

class Matcher {
 public:
  void reset(const Query& query);
  void add(const Entry& entry);
  // The built-in list names the nearby states, and it can finish loading after reset().
  void set_near_states(const uint8_t (&states)[sizeof(Query::near_states)]) {
    for (size_t i = 0; i < sizeof(states); ++i) query_.near_states[i] = states[i];
  }
  // county_name may be null; it returns "" for an unknown county.
  void report(Report* out, const char* (*county_name)(uint32_t county_fips), const char* searched);
  const Query& query() const { return query_; }

 private:
  bool before(const Entry& a, const Entry& b) const;
  Query query_{};
  Entry entries_[kEntries]{};
  size_t count_ = 0;
  bool overflow_ = false;
};

// One data row of the website builder's /orcsdr/lists/channels.csv or pocsag.csv. False for headers and bad rows.
bool parse_list_row(const char* line, bool pocsag_list, Entry* out);

const char* confidence_name(Confidence confidence);
// Rough ground distance between two points in degrees * 10^4.
int distance_km(int32_t lat1_e4, int32_t lon1_e4, int32_t lat2_e4, int32_t lon2_e4);

}  // namespace orcsdr::freq_match

#pragma once
// "Match frequencies": rank the licences and user entries that could explain a frequency.
// Pure and host-testable. No storage, display or radio access. A licence is never proof of who transmits.

#include <cstddef>
#include <cstdint>

#include "fcc_state_db.hpp"

namespace orcsdr::freq_match {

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
  uint8_t emission = 0;       // fcc_state_db::kEmission* of the decoded signal, 0 = not known
  uint16_t nac = 0;           // decoded P25 NAC, 0 = none
  uint8_t state_fips = 0;
  uint32_t county_fips = 0;
};

struct Entry {
  uint32_t freq_hz = 0;
  uint32_t county_fips = 0;   // 0 = statewide, national or a user entry
  uint8_t state_fips = 0;     // 0 = national or a user entry
  uint8_t flags = 0;          // fcc_state_db flags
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
  char searched[96]{};
};

// Frequency windows: inside `exact` is a match, inside `adjacent` is only a neighbouring channel.
uint32_t exact_tolerance_hz(Context context, uint32_t freq_hz);
uint32_t adjacent_tolerance_hz(Context context, uint32_t freq_hz);

class Matcher {
 public:
  void reset(const Query& query);
  void add(const Entry& entry);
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

}  // namespace orcsdr::freq_match

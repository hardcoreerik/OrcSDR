#include "airband_catalog.hpp"

#include <algorithm>
#include <cmath>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace orcsdr::airband {
namespace {

constexpr double kEarthRadiusNm = 3440.065;
constexpr double kPi = 3.14159265358979323846;
constexpr size_t kLineCapacity = 320;
// A file whose first rows are all unreadable is a different schema (for example the FAA
// record-index pack), not a damaged catalog; stop instead of scanning megabytes for nothing.
constexpr size_t kUnsupportedProbeRows = 64;

bool valid_entry(const CatalogEntry& entry) {
  const bool spacing_valid = entry.channel_spacing_hz == 0 ||
                             entry.channel_spacing_hz == 8333 ||
                             entry.channel_spacing_hz == 25000;
  return entry.latitude_e7 >= -900000000 && entry.latitude_e7 <= 900000000 &&
         entry.longitude_e7 >= -1800000000 && entry.longitude_e7 <= 1800000000 &&
         in_band(entry.frequency_hz) &&
         in_band(entry.channel_frequency_hz ? entry.channel_frequency_hz : entry.frequency_hz) &&
         spacing_valid && entry.label[0] != '\0';
}

void copy_text(char* output, size_t size, const char* value) {
  if (size == 0) return;
  if (value == nullptr) {
    output[0] = '\0';
    return;
  }
  std::strncpy(output, value, size - 1);
  output[size - 1] = '\0';
}

bool contains_word(const char* value, const char* token) {
  if (!value || !token || !token[0]) return false;
  char upper[96]{};
  size_t i = 0;
  for (; value[i] && i + 1 < sizeof(upper); ++i) {
    const char c = value[i];
    upper[i] = c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
  }
  upper[i] = '\0';

  const size_t token_len = std::strlen(token);
  const char* cursor = upper;
  while ((cursor = std::strstr(cursor, token)) != nullptr) {
    const char before = cursor == upper ? '\0' : cursor[-1];
    const char after = cursor[token_len];
    const auto alpha_num = [](char ch) {
      return (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
    };
    if (!alpha_num(before) && !alpha_num(after)) return true;
    ++cursor;
  }
  return false;
}

Service parse_service(const char* value) {
  if (!value || !value[0]) return Service::unknown;
  if (std::strcmp(value, "TOWER") == 0 || std::strcmp(value, "TWR") == 0)
    return Service::tower;
  if (std::strcmp(value, "GROUND") == 0 || std::strcmp(value, "GND") == 0)
    return Service::ground;
  if (std::strcmp(value, "APPROACH") == 0 || std::strcmp(value, "APP") == 0)
    return Service::approach;
  if (std::strcmp(value, "DEPARTURE") == 0 || std::strcmp(value, "DEP") == 0)
    return Service::departure;
  if (std::strcmp(value, "CENTER") == 0 || std::strcmp(value, "ACC") == 0 ||
      std::strcmp(value, "CNTR") == 0 || std::strcmp(value, "CTR") == 0)
    return Service::center;
  if (std::strcmp(value, "CLEARANCE") == 0 || std::strcmp(value, "CLNC") == 0 ||
      std::strcmp(value, "DEL") == 0 || std::strcmp(value, "CLD") == 0)
    return Service::clearance;
  if (std::strcmp(value, "ATIS") == 0) return Service::atis;
  if (std::strcmp(value, "AWOS") == 0 || std::strcmp(value, "ASOS") == 0 ||
      std::strcmp(value, "WEATHER") == 0)
    return Service::awos;
  if (std::strcmp(value, "CTAF") == 0 || std::strcmp(value, "ADVISORY") == 0)
    return Service::ctaf;
  if (std::strcmp(value, "UNICOM") == 0) return Service::unicom;
  if (std::strcmp(value, "EMERGENCY") == 0 || std::strcmp(value, "GUARD") == 0)
    return Service::emergency;
  if (std::strcmp(value, "AFIS") == 0) return Service::afis;
  if (std::strcmp(value, "FLIGHT_INFO") == 0) return Service::flight_information;
  if (std::strcmp(value, "FLIGHT_SERVICE") == 0) return Service::flight_service;
  if (std::strcmp(value, "RADIO") == 0) return Service::radio;
  if (std::strcmp(value, "OTHER") == 0) return Service::other;
  return Service::unknown;
}

size_t split_tabs(char* line, char** fields, size_t capacity) {
  if (!line || !fields || capacity == 0) return 0;
  size_t count = 0;
  char* cursor = line;
  while (count < capacity) {
    fields[count++] = cursor;
    char* tab = std::strchr(cursor, '\t');
    if (!tab) break;
    *tab = '\0';
    cursor = tab + 1;
  }
  return count;
}

bool parse_i32(const char* value, int32_t* output) {
  if (!value || !output || !value[0]) return false;
  char* end = nullptr;
  const long parsed = std::strtol(value, &end, 10);
  if (*end != '\0' || parsed < INT32_MIN || parsed > INT32_MAX) return false;
  *output = static_cast<int32_t>(parsed);
  return true;
}

bool parse_u32(const char* value, uint32_t* output) {
  if (!value || !output || !value[0] || value[0] == '-') return false;
  char* end = nullptr;
  const unsigned long parsed = std::strtoul(value, &end, 10);
  if (*end != '\0' || parsed > UINT32_MAX) return false;
  *output = static_cast<uint32_t>(parsed);
  return true;
}

// Cheap rejection before any string work: latitude alone bounds the distance from below
// (one degree is 60 nm), so far-away rows never reach the trigonometry or the text copies.
struct Prefilter {
  bool active = false;
  int32_t latitude_e7 = 0;
  double limit_nm = 0.0;
};

enum class Parse : uint8_t { ok, malformed, far };

Parse parse_v2(char* line, CatalogEntry* output, const Prefilter& prefilter) {
  // ORCAIR2 row:
  // COM <lat_e7> <lon_e7> <hz> <service> <country> <ident> <airport_name>
  //     <callsign> <source_class> <source_name> <label>
  // Fields are tab-delimited so descriptive text may contain spaces.
  char* fields[12]{};
  if (split_tabs(line, fields, std::size(fields)) != std::size(fields) ||
      std::strcmp(fields[0], "COM") != 0)
    return Parse::malformed;
  CatalogEntry entry{};
  if (!parse_i32(fields[1], &entry.latitude_e7) ||
      !parse_i32(fields[2], &entry.longitude_e7) ||
      !parse_u32(fields[3], &entry.frequency_hz))
    return Parse::malformed;
  entry.channel_frequency_hz = entry.frequency_hz;
  entry.channel_spacing_hz = 0;  // Legacy formats do not identify channel spacing.
  if (prefilter.active) {
    const double dlat_nm = std::fabs(static_cast<double>(entry.latitude_e7) -
                                     static_cast<double>(prefilter.latitude_e7)) * 6.0e-6;
    if (dlat_nm > prefilter.limit_nm) return Parse::far;
  }
  entry.service = parse_service(fields[4]);
  copy_text(entry.country, sizeof(entry.country), fields[5]);
  copy_text(entry.airport_ident, sizeof(entry.airport_ident), fields[6]);
  copy_text(entry.airport_name, sizeof(entry.airport_name), fields[7]);
  copy_text(entry.callsign, sizeof(entry.callsign), fields[8]);
  entry.source_class = parse_source_class(fields[9]);
  copy_text(entry.source, sizeof(entry.source), fields[10]);
  copy_text(entry.label, sizeof(entry.label), fields[11]);
  if (!entry.label[0]) {
    if (entry.airport_ident[0]) {
      std::snprintf(entry.label, sizeof(entry.label), "%s %s", entry.airport_ident,
                    service_name(entry.service));
    } else {
      copy_text(entry.label, sizeof(entry.label), service_name(entry.service));
    }
  }
  if (entry.service == Service::unknown) entry.service = classify_service(entry.label);
  if (!valid_entry(entry)) return Parse::malformed;
  *output = entry;
  return Parse::ok;
}

Parse parse_v3(char* line, CatalogEntry* output, const Prefilter& prefilter) {
  // ORCAIR3 row:
  // COM <lat_e7> <lon_e7> <carrier_hz> <channel_hz> <spacing_hz> <service>
  //     <country> <ident> <airport_name> <callsign> <source_class> <source_name> <label>
  char* fields[14]{};
  if (split_tabs(line, fields, std::size(fields)) != std::size(fields) ||
      std::strcmp(fields[0], "COM") != 0)
    return Parse::malformed;
  CatalogEntry entry{};
  if (!parse_i32(fields[1], &entry.latitude_e7) ||
      !parse_i32(fields[2], &entry.longitude_e7) ||
      !parse_u32(fields[3], &entry.frequency_hz) ||
      !parse_u32(fields[4], &entry.channel_frequency_hz) ||
      !parse_u32(fields[5], &entry.channel_spacing_hz))
    return Parse::malformed;
  if (entry.channel_spacing_hz == 8333) {
    const uint32_t remainder = entry.channel_frequency_hz % 25000u;
    const uint32_t base = entry.channel_frequency_hz - remainder;
    const uint32_t expected_carrier = remainder == 0 ? base
        : remainder == 5000 ? base
        : remainder == 10000 ? base + 8333u
        : remainder == 15000 ? base + 16667u : 0u;
    if (expected_carrier == 0 || expected_carrier != entry.frequency_hz)
      return Parse::malformed;
  } else if ((entry.channel_spacing_hz == 0 || entry.channel_spacing_hz == 25000) &&
             entry.frequency_hz != entry.channel_frequency_hz) {
    return Parse::malformed;
  } else if (entry.channel_spacing_hz != 0 && entry.channel_spacing_hz != 25000) {
    return Parse::malformed;
  }
  if (prefilter.active) {
    const double dlat_nm = std::fabs(static_cast<double>(entry.latitude_e7) -
                                     static_cast<double>(prefilter.latitude_e7)) * 6.0e-6;
    if (dlat_nm > prefilter.limit_nm) return Parse::far;
  }
  entry.service = parse_service(fields[6]);
  copy_text(entry.country, sizeof(entry.country), fields[7]);
  copy_text(entry.airport_ident, sizeof(entry.airport_ident), fields[8]);
  copy_text(entry.airport_name, sizeof(entry.airport_name), fields[9]);
  copy_text(entry.callsign, sizeof(entry.callsign), fields[10]);
  entry.source_class = parse_source_class(fields[11]);
  copy_text(entry.source, sizeof(entry.source), fields[12]);
  copy_text(entry.label, sizeof(entry.label), fields[13]);
  if (!entry.label[0]) {
    if (entry.airport_ident[0]) {
      std::snprintf(entry.label, sizeof(entry.label), "%s %s", entry.airport_ident,
                    service_name(entry.service));
    } else {
      copy_text(entry.label, sizeof(entry.label), service_name(entry.service));
    }
  }
  if (entry.service == Service::unknown) entry.service = classify_service(entry.label);
  if (!valid_entry(entry)) return Parse::malformed;
  *output = entry;
  return Parse::ok;
}

Parse parse_legacy(char* line, CatalogEntry* output) {
  CatalogEntry entry{};
  if (std::sscanf(line, "ATC %" SCNd32 " %" SCNd32 " %" SCNu32 " %39[^\n]",
                  &entry.latitude_e7, &entry.longitude_e7,
                  &entry.frequency_hz, entry.label) != 4)
    return Parse::malformed;
  entry.channel_frequency_hz = entry.frequency_hz;
  entry.channel_spacing_hz = 0;  // Legacy formats do not identify channel spacing.
  entry.service = classify_service(entry.label);
  entry.source_class = SourceClass::official;
  copy_text(entry.source, sizeof(entry.source), "FAA");
  if (!valid_entry(entry)) return Parse::malformed;
  *output = entry;
  return Parse::ok;
}

}  // namespace

float distance_nm(int32_t lat_a_e7, int32_t lon_a_e7,
                  int32_t lat_b_e7, int32_t lon_b_e7) {
  const double lat1 = static_cast<double>(lat_a_e7) / 10000000.0 * kPi / 180.0;
  const double lat2 = static_cast<double>(lat_b_e7) / 10000000.0 * kPi / 180.0;
  const double dlat = lat2 - lat1;
  const double dlon =
      ((static_cast<double>(lon_b_e7) - static_cast<double>(lon_a_e7)) / 10000000.0) * kPi / 180.0;
  const double sin_lat = std::sin(dlat / 2.0);
  const double sin_lon = std::sin(dlon / 2.0);
  const double a = sin_lat * sin_lat +
                   std::cos(lat1) * std::cos(lat2) * sin_lon * sin_lon;
  const double clamped = std::min(1.0, std::max(0.0, a));
  return static_cast<float>(2.0 * kEarthRadiusNm * std::asin(std::sqrt(clamped)));
}

const char* load_result_name(LoadResult result) {
  switch (result) {
    case LoadResult::ok: return "ok";
    case LoadResult::no_location: return "no_location";
    case LoadResult::no_source: return "no_source";
    case LoadResult::bad_header: return "bad_header";
    case LoadResult::unsupported_rows: return "unsupported_rows";
    case LoadResult::no_matching_entries: return "no_matching_entries";
    case LoadResult::not_loaded: break;
  }
  return "not_loaded";
}

const char* service_name(Service service) {
  switch (service) {
    case Service::tower: return "TOWER";
    case Service::ground: return "GROUND";
    case Service::approach: return "APPROACH";
    case Service::departure: return "DEPARTURE";
    case Service::center: return "CENTER";
    case Service::clearance: return "CLEARANCE";
    case Service::atis: return "ATIS";
    case Service::awos: return "WEATHER";
    case Service::ctaf: return "CTAF";
    case Service::unicom: return "UNICOM";
    case Service::emergency: return "EMERGENCY";
    case Service::afis: return "AFIS";
    case Service::flight_information: return "FLIGHT INFO";
    case Service::flight_service: return "FLIGHT SERVICE";
    case Service::radio: return "RADIO";
    case Service::other: return "OTHER";
    case Service::unknown: break;
  }
  return "UNKNOWN";
}

Service classify_service(const char* label) {
  if (contains_word(label, "TOWER") || contains_word(label, "TWR"))
    return Service::tower;
  if (contains_word(label, "GROUND") || contains_word(label, "GND") ||
      contains_word(label, "GRD") || contains_word(label, "GMC") ||
      contains_word(label, "SMC"))
    return Service::ground;
  if (contains_word(label, "APPROACH") || contains_word(label, "APCH") ||
      contains_word(label, "APPR") || contains_word(label, "APP") ||
      contains_word(label, "TRACON") || contains_word(label, "TACC") ||
      contains_word(label, "ARRIVAL") || contains_word(label, "ARR") ||
      contains_word(label, "DIRECTOR") || contains_word(label, "TERMINAL") ||
      contains_word(label, "TCA"))
    return Service::approach;
  if (contains_word(label, "DEPARTURE") || contains_word(label, "DEPT") ||
      contains_word(label, "DEP"))
    return Service::departure;
  if (contains_word(label, "CENTER") || contains_word(label, "CENTRE") ||
      contains_word(label, "CNTR") || contains_word(label, "CTR") ||
      contains_word(label, "ARTCC") || contains_word(label, "ARTC") ||
      contains_word(label, "ACC"))
    return Service::center;
  if (contains_word(label, "CLEARANCE") || contains_word(label, "CLNC") ||
      contains_word(label, "CLD") || contains_word(label, "DELIVERY"))
    return Service::clearance;
  if (contains_word(label, "ATIS")) return Service::atis;
  if (contains_word(label, "AWOS") || contains_word(label, "ASOS") ||
      contains_word(label, "AWIB") || contains_word(label, "AWIS"))
    return Service::awos;
  if (contains_word(label, "CTAF") || contains_word(label, "ATF") ||
      contains_word(label, "ADVISORY") || contains_word(label, "TRAFFIC"))
    return Service::ctaf;
  if (contains_word(label, "UNICOM") || contains_word(label, "UNIC") ||
      contains_word(label, "MULTICOM"))
    return Service::unicom;
  if (contains_word(label, "EMERGENCY") || contains_word(label, "EMERG") ||
      contains_word(label, "GUARD"))
    return Service::emergency;
  if (contains_word(label, "AFIS")) return Service::afis;
  if (contains_word(label, "FLIGHT INFO") || contains_word(label, "FIS") ||
      contains_word(label, "FIC") || contains_word(label, "FIA") ||
      contains_word(label, "INFORMATION") || contains_word(label, "INFO"))
    return Service::flight_information;
  if (contains_word(label, "FSS") || contains_word(label, "RCO") ||
      contains_word(label, "RFSS"))
    return Service::flight_service;
  if (contains_word(label, "RADIO") || contains_word(label, "RDO"))
    return Service::radio;
  if (contains_word(label, "CLRN") || contains_word(label, "CLR"))
    return Service::clearance;
  return Service::unknown;
}

bool is_controlled_service(Service service) {
  return service == Service::tower || service == Service::ground ||
         service == Service::approach || service == Service::departure ||
         service == Service::center || service == Service::clearance;
}

bool is_advisory_service(Service service) {
  return service == Service::ctaf || service == Service::unicom ||
         service == Service::afis || service == Service::flight_information ||
         service == Service::flight_service || service == Service::radio;
}

const char* source_class_name(SourceClass source_class) {
  switch (source_class) {
    case SourceClass::official: return "OFFICIAL";
    case SourceClass::licensed: return "LICENSED";
    case SourceClass::community: return "COMMUNITY";
    case SourceClass::user: return "USER";
    case SourceClass::derived: return "DERIVED";
    case SourceClass::unknown: break;
  }
  return "UNKNOWN";
}

SourceClass parse_source_class(const char* value) {
  if (!value) return SourceClass::unknown;
  if (std::strcmp(value, "OFFICIAL") == 0) return SourceClass::official;
  if (std::strcmp(value, "LICENSED") == 0) return SourceClass::licensed;
  if (std::strcmp(value, "COMMUNITY") == 0) return SourceClass::community;
  if (std::strcmp(value, "USER") == 0) return SourceClass::user;
  if (std::strcmp(value, "DERIVED") == 0) return SourceClass::derived;
  return SourceClass::unknown;
}

void Catalog::clear() {
  count_ = 0;
  loaded_ = false;
  location_configured_ = false;
  global_schema_ = false;
  result_ = LoadResult::not_loaded;
  for (auto& entry : entries_) entry = {};
}

void Catalog::consider(const CatalogEntry& entry, bool use_distance) {
  if (!valid_entry(entry)) return;

  for (size_t i = 0; i < count_; ++i) {
    if (entries_[i].frequency_hz == entry.frequency_hz &&
        entries_[i].latitude_e7 == entry.latitude_e7 &&
        entries_[i].longitude_e7 == entry.longitude_e7 &&
        std::strncmp(entries_[i].label, entry.label, sizeof(entry.label)) == 0) {
      if (use_distance && entry.distance_nm < entries_[i].distance_nm)
        entries_[i] = entry;
      return;
    }
  }

  if (count_ < kCapacity) {
    entries_[count_++] = entry;
    if (count_ == kCapacity) update_worst();
    return;
  }

  if (!use_distance) return;
  size_t worst = 0;
  for (size_t i = 1; i < count_; ++i)
    if (entries_[i].distance_nm > entries_[worst].distance_nm) worst = i;
  if (entry.distance_nm < entries_[worst].distance_nm) {
    entries_[worst] = entry;
    update_worst();
  }
}

void Catalog::update_worst() {
  worst_nm_ = 0.0f;
  for (size_t i = 0; i < count_; ++i)
    if (entries_[i].distance_nm > worst_nm_) worst_nm_ = entries_[i].distance_nm;
}

void Catalog::sort() {
  std::sort(entries_, entries_ + count_, [](const CatalogEntry& a, const CatalogEntry& b) {
    if (a.distance_nm != b.distance_nm) return a.distance_nm < b.distance_nm;
    if (a.frequency_hz != b.frequency_hz) return a.frequency_hz < b.frequency_hz;
    return std::strcmp(a.label, b.label) < 0;
  });
}

bool Catalog::load_from(LineSource& source, const Location& location) {
  clear();
  location_configured_ = location.configured;
  if (!location.configured) {
    result_ = LoadResult::no_location;
    return false;
  }
  worst_nm_ = 0.0f;

  char line[kLineCapacity]{};
  const int header = source.read_line(line, sizeof(line));
  if (header < 0) {
    result_ = LoadResult::bad_header;
    return false;
  }
  if (header > 0 && line[header - 1] == '\r') line[header - 1] = '\0';
  const bool v3 = std::strcmp(line, "ORCAIR3") == 0;
  const bool v2 = std::strcmp(line, "ORCAIR2") == 0;
  const bool legacy = std::strcmp(line, "ORCCAT1") == 0;
  if (!v3 && !v2 && !legacy) {
    result_ = LoadResult::bad_header;
    return false;
  }
  global_schema_ = v3 || v2;
  size_t rows_seen = 0;
  size_t rows_readable = 0;

  while (true) {
    const int size = source.read_line(line, sizeof(line));
    if (size < 0) break;
    if (size == 0) continue;
    if (line[size - 1] == '\r') line[size - 1] = '\0';

    CatalogEntry entry{};
    bool parsed = false;
    bool far = false;
    if (v3 || v2) {
      // Once the table is full a row can only matter if it beats the current worst entry.
      double limit = location.radius_nm != 0 ? static_cast<double>(location.radius_nm) : 1.0e9;
      if (count_ >= kCapacity && static_cast<double>(worst_nm_) < limit)
        limit = static_cast<double>(worst_nm_);
      Prefilter prefilter;
      prefilter.active = true;
      prefilter.latitude_e7 = location.latitude_e7;
      prefilter.limit_nm = limit;
      const Parse result = v3 ? parse_v3(line, &entry, prefilter)
                              : parse_v2(line, &entry, prefilter);
      parsed = result == Parse::ok;
      far = result == Parse::far;
    } else {
      parsed = parse_legacy(line, &entry) == Parse::ok;
    }
    ++rows_seen;
    if (far) {
      ++rows_readable;
      continue;
    }
    if (!parsed) {
      if (rows_readable == 0 && rows_seen >= kUnsupportedProbeRows) {
        result_ = LoadResult::unsupported_rows;
        return false;
      }
      continue;
    }
    ++rows_readable;
    if (location.controlled_only && !is_controlled_service(entry.service)) continue;
    if (location.advisory_only && !is_advisory_service(entry.service)) continue;
    entry.distance_nm = location.configured
                            ? distance_nm(location.latitude_e7, location.longitude_e7,
                                          entry.latitude_e7, entry.longitude_e7)
                            : static_cast<float>(count_);
    if (location.configured && location.radius_nm != 0 &&
        entry.distance_nm > static_cast<float>(location.radius_nm))
      continue;
    consider(entry, location.configured);
  }
  sort();
  loaded_ = count_ != 0;
  result_ = loaded_ ? LoadResult::ok
            : rows_readable != 0 ? LoadResult::no_matching_entries
                                 : LoadResult::unsupported_rows;
  return loaded_;
}

LoadResult Catalog::validate_from(LineSource& source) {
  char line[kLineCapacity]{};
  const int header = source.read_line(line, sizeof(line));
  if (header < 0) return LoadResult::bad_header;
  if (header > 0 && line[header - 1] == '\r') line[header - 1] = '\0';
  const bool v3 = std::strcmp(line, "ORCAIR3") == 0;
  const bool v2 = std::strcmp(line, "ORCAIR2") == 0;
  const bool legacy = std::strcmp(line, "ORCCAT1") == 0;
  if (!v3 && !v2 && !legacy) return LoadResult::bad_header;

  size_t rows_seen = 0;
  while (rows_seen < kUnsupportedProbeRows) {
    const int size = source.read_line(line, sizeof(line));
    if (size < 0) break;
    if (size == 0) continue;
    if (line[size - 1] == '\r') line[size - 1] = '\0';
    CatalogEntry entry{};
    const Parse parsed = v3 ? parse_v3(line, &entry, Prefilter{})
                       : v2 ? parse_v2(line, &entry, Prefilter{})
                            : parse_legacy(line, &entry);
    if (parsed == Parse::ok) return LoadResult::ok;
    ++rows_seen;
  }
  return LoadResult::unsupported_rows;
}

size_t Catalog::make_bank(BankEntry* output, size_t capacity) const {
  if (!location_configured_ || !output || capacity == 0) return 0;
  size_t count = 0;
  for (size_t i = 0; i < count_ && count < capacity; ++i) {
    const CatalogEntry& source = entries_[i];
    bool duplicate = false;
    for (size_t j = 0; j < count; ++j)
      duplicate |= output[j].frequency_hz == source.frequency_hz;
    if (duplicate) continue;
    output[count].frequency_hz = source.frequency_hz;
    output[count].channel_frequency_hz = source.channel_frequency_hz;
    output[count].channel_spacing_hz = source.channel_spacing_hz;
    output[count].distance_nm = source.distance_nm;
    std::strncpy(output[count].label, source.label, sizeof(output[count].label) - 1);
    ++count;
  }
  return count;
}

const CatalogEntry* Catalog::match(uint32_t frequency_hz) const {
  if (!location_configured_) return nullptr;
  const CatalogEntry* best = nullptr;
  uint32_t best_delta = UINT32_MAX;
  for (size_t i = 0; i < count_; ++i) {
    const uint32_t hz = entries_[i].frequency_hz;
    const uint32_t delta = hz > frequency_hz ? hz - frequency_hz : frequency_hz - hz;
    if (delta < best_delta) {
      best = &entries_[i];
      best_delta = delta;
    }
  }
  return best_delta <= 5000u ? best : nullptr;
}

bool Catalog::self_check() {
  return classify_service("TEST TOWER") == Service::tower &&
         classify_service("PORTLAND ATIS") == Service::atis &&
         classify_service("REGIONAL ASOS") == Service::awos &&
         classify_service("SINGAPORE DELIVERY") == Service::clearance &&
         classify_service("MINNEAPOLIS CNTR") == Service::center &&
         classify_service("AERODROME FLIGHT INFORMATION AFIS") == Service::afis &&
         classify_service("NAURU RADIO") == Service::radio &&
         classify_service("SOMETHING") == Service::unknown &&
         is_controlled_service(Service::tower) &&
         is_controlled_service(Service::center) &&
         !is_controlled_service(Service::ctaf) &&
         is_advisory_service(Service::ctaf) &&
         parse_source_class("OFFICIAL") == SourceClass::official &&
         parse_source_class("COMMUNITY") == SourceClass::community &&
         std::strcmp(source_class_name(SourceClass::licensed), "LICENSED") == 0 &&
         std::strcmp(service_name(Service::ground), "GROUND") == 0;
}

}  // namespace orcsdr::airband

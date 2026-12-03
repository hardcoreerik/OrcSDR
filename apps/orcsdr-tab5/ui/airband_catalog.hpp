#pragma once

#include "airband_scanner.hpp"

#include <cstddef>
#include <cstdint>

namespace orcsdr::storage { class FileSystem; }

namespace orcsdr::airband {

constexpr const char kCatalogPath[] = "/orcsdr/data/aviation.idx";
constexpr const char kLegacyCatalogPath[] = "/orcsdr/data/faa_aviation.idx";

enum class Service : uint8_t {
  unknown,
  tower,
  ground,
  approach,
  departure,
  center,
  clearance,
  atis,
  awos,
  ctaf,
  unicom,
  emergency,
  afis,
  flight_information,
  flight_service,
  radio,
  other,
};

enum class SourceClass : uint8_t {
  unknown,
  official,
  licensed,
  community,
  user,
  derived,
};

struct CatalogEntry {
  int32_t latitude_e7 = 0;
  int32_t longitude_e7 = 0;
  // frequency_hz is the actual RF carrier the RTL-SDR must tune.
  // channel_frequency_hz is the pilot-facing channel designator (equal to RF
  // for 25 kHz channels and mapped to the carrier for 8.33 kHz channels).
  uint32_t frequency_hz = 0;
  uint32_t channel_frequency_hz = 0;
  uint32_t channel_spacing_hz = 0;  // 25000, 8333, or 0 when source spacing is unknown.
  float distance_nm = 0.0f;
  Service service = Service::unknown;
  SourceClass source_class = SourceClass::unknown;
  char country[3]{};
  char airport_ident[9]{};
  char airport_name[48]{};
  char callsign[32]{};
  char source[24]{};
  char label[40]{};
};

struct Location {
  bool configured = false;
  int32_t latitude_e7 = 0;
  int32_t longitude_e7 = 0;
  uint16_t radius_nm = 0;  // 0 = no distance limit
  bool controlled_only = false;  // Tower/ground/approach/departure/center/clearance.
  bool advisory_only = false;   // CTAF/UNICOM/AFIS/flight-information/radio fallback.
};

// Great-circle distance between two E7 lat/lon points, in nautical miles.
float distance_nm(int32_t lat_a_e7, int32_t lon_a_e7, int32_t lat_b_e7, int32_t lon_b_e7);

// Line-oriented input so catalog parsing does not depend on the SD stack (and is host-testable).
class LineSource {
 public:
  virtual ~LineSource() = default;
  // Reads one line without its terminator. Returns the length (0 for an empty line),
  // or -1 at end of input. Longer lines are truncated to capacity - 1.
  virtual int read_line(char* buffer, size_t capacity) = 0;
};

enum class LoadResult : uint8_t {
  not_loaded,
  ok,
  no_location,          // no receiver location: nothing is read, nothing is called "nearby"
  no_source,            // no aviation.idx / faa_aviation.idx on the SD card
  bad_header,           // file present but not ORCAIR2 / ORCCAT1
  unsupported_rows,     // header ok but rows are not a schema this firmware understands
  no_matching_entries,  // valid rows, none inside the receiver radius
};
const char* load_result_name(LoadResult result);

const char* service_name(Service service);
Service classify_service(const char* label);
bool is_controlled_service(Service service);
bool is_advisory_service(Service service);
const char* source_class_name(SourceClass source_class);
SourceClass parse_source_class(const char* value);

class Catalog {
 public:
  static constexpr size_t kCapacity = 32;

  // Streams /orcsdr/data/aviation.idx (or the legacy FAA index) from the SD card.
  // If the preferred file exists but is incompatible, a valid legacy file is still tried.
  bool load(storage::FileSystem* filesystem, const Location& location);
  // Parses ORCAIR3, ORCAIR2, or the coordinate-bearing legacy ORCCAT1 stream,
  // keeping at most kCapacity entries (nearest to the location). Never loads the full file.
  bool load_from(LineSource& source, const Location& location);
  // Fast schema probe: uses the same row parsers as load_from and requires at least
  // one usable aviation record within the first kProbeRows rows.
  static LoadResult validate_from(LineSource& source);
  static LoadResult validate_file(storage::FileSystem* filesystem, const char* path);
  void clear();
  bool loaded() const { return loaded_; }
  LoadResult last_result() const { return result_; }
  bool location_configured() const { return location_configured_; }
  bool global_schema() const { return global_schema_; }
  size_t count() const { return count_; }
  const CatalogEntry* entry(size_t index) const {
    return index < count_ ? &entries_[index] : nullptr;
  }

  // Airport-aware banks and labels are only enabled when a receiver location
  // is configured. This avoids presenting an arbitrary first record from a
  // national/global pack as if it were local RF identity.
  size_t make_bank(BankEntry* output, size_t capacity) const;
  const CatalogEntry* match(uint32_t frequency_hz) const;

  static bool self_check();

 private:
  void consider(const CatalogEntry& entry, bool use_distance);
  void update_worst();
  void sort();

  CatalogEntry entries_[kCapacity]{};
  size_t count_ = 0;
  bool loaded_ = false;
  bool location_configured_ = false;
  bool global_schema_ = false;
  float worst_nm_ = 0.0f;  // farthest kept entry once the table is full
  LoadResult result_ = LoadResult::not_loaded;
};

}  // namespace orcsdr::airband

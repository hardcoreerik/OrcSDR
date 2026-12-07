#pragma once

#include <cstddef>
#include <cstdint>

namespace orcsdr::storage {
class FileSystem;
}

namespace orcsdr::rf_db {

enum class Source : uint8_t {
  none = 0,
  builtin_fcc = 1,
  sd_db_pack = 2,
  sd_user_system = 3,
};

enum class Category : uint8_t {
  ps_trunked = 0,  // user SD systems that are really P25 only; FCC records never use this
  public_safety = 1,
  pocsag = 2,
  fm_broadcast = 3,
  am_broadcast = 4,
  airband = 5,
  weather = 6,
  lmr = 7,
};

enum class ModTag : uint8_t {
  nfm = 0,
  p25 = 1,
  wfm = 2,
  am = 3,
  pocsag = 4,
  unspecified = 5,  // FCC public-safety licences: protocol/modulation not known from the licence
};

enum class ServiceFilter : uint8_t {
  all = 0,
  public_safety = 1,
  pocsag = 2,
  fm_broadcast = 3,
  am_broadcast = 4,
  airband = 5,
  weather = 6,
};

struct TunerRange {
  uint32_t min_hz = 24000000;
  uint32_t max_hz = 1766000000;
  bool has_e4000_gap = false;  // E4000 has a ~1100-1250 MHz L-band gap

  bool allows(uint32_t freq_hz) const {
    if (freq_hz < min_hz || freq_hz > max_hz) return false;
    if (has_e4000_gap && freq_hz >= 1100000000u && freq_hz <= 1250000000u) return false;
    return true;
  }
};

struct StateInfo {
  uint8_t state_fips = 0;
  char abbr[3]{};
  char name[32]{};
};

struct CountyInfo {
  uint32_t county_fips = 0;
  uint8_t state_fips = 0;
  int32_t lat_e4 = 0;
  int32_t lon_e4 = 0;
  char name[32]{};
};

struct AreaInfo {
  uint8_t state_fips = 0;
  uint32_t county_fips = 0;
  char state_abbr[3]{};
  char state_name[32]{};
  char county_name[32]{};
  char label[40]{};  // e.g. "Lane, OR"
};

struct Match {
  uint32_t freq_hz = 0;
  uint32_t county_fips = 0;
  uint8_t state_fips = 0;
  Category category = Category::lmr;
  ModTag mod_tag = ModTag::nfm;
  Source source = Source::none;
  bool out_of_range = false;
  char callsign[12]{};
  char entity_name[44]{};
  char service_code[8]{};
  char system_id[32]{};  // populated for sd_user_system (/orcsdr/systems/<id>/)
};

// Initialize built-in DB from compressed ORDB buffer (for host tests or explicit init).
bool init_builtin(const uint8_t* compressed_data, size_t compressed_len);

// Lazy-load the firmware's embedded orcsdr_us_fcc.ordb.z on ESP_PLATFORM.
bool ensure_builtin_loaded();

// Free all PSRAM/heap tables (primarily for tests).
void shutdown();

// Load optional SD user systems (/orcsdr/systems/<id>/) and optional SD DB packs (/orcsdr/db/).
// Safe to call when SD is absent or unmounted (clears SD overlay and returns true).
bool load_sd_overlay(orcsdr::storage::FileSystem& fs, uint8_t active_state_fips);

bool is_ready();
// Reason the most recent ORDB parse/init failed ("ok", "magic", "version", "size", "cap",
// "crc", "strings", "bounds", "order", "decompress"). For diagnostics and tests.
const char* last_ordb_error();
size_t builtin_record_count();
size_t sd_user_record_count();
size_t sd_pack_record_count();

// O(log N) frequency lookup with precedence: sd_user_system > sd_db_pack > builtin_fcc.
bool lookup_by_freq(uint32_t freq_hz, uint8_t state_fips, uint32_t county_fips,
                    uint32_t tolerance_hz, Match* out);

// Area query for dashboard auto-population & preset refresh.
size_t query_by_area(uint8_t state_fips, uint32_t county_fips, ServiceFilter filter,
                     const TunerRange& tuner, Match* out, size_t cap,
                     bool include_out_of_range = false);

// Radius-aware POCSAG query: SD user systems, then county -> nearby counties within
// radius_km -> statewide records. Returns only SD user systems when (0, 0).
size_t query_pocsag_nearby(uint8_t state_fips, uint32_t county_fips, float radius_km,
                           const TunerRange& tuner, Match* out, size_t cap);

// Offline coordinate -> nearest US state/county FIPS using built-in county centroids.
bool nearest_county(int32_t lat_e7, int32_t lon_e7, AreaInfo* out);

// Area enumeration for Country -> State -> County UI pickers.
size_t list_states(StateInfo* out, size_t cap);
size_t list_counties(uint8_t state_fips, CountyInfo* out, size_t cap);
bool find_state_by_abbr(const char* abbr, StateInfo* out);
bool find_area_names(uint8_t state_fips, uint32_t county_fips, AreaInfo* out);

const char* category_label(Category cat);
const char* source_label(Source src);
const char* attribution_text();

}  // namespace orcsdr::rf_db

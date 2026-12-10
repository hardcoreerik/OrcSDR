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

// Unpacks a zlib stream whose unpacked size is already known. `out` must hold out_len bytes;
// false unless the stream produces exactly that many. Uses a temporary PSRAM buffer of out_len.
bool inflate_exact(const uint8_t* src, size_t src_len, uint8_t* out, size_t out_len,
                   bool* out_of_memory = nullptr);
// CRC-32 (IEEE, as zlib.crc32).
uint32_t crc32(const uint8_t* data, size_t len);

// Initialize built-in DB from compressed ORDB buffer (for host tests or explicit init).
bool init_builtin(const uint8_t* compressed_data, size_t compressed_len);

// Lazy-load the firmware's embedded orcsdr_us_fcc.ordb.z on ESP_PLATFORM.
bool ensure_builtin_loaded();

// Free all PSRAM/heap tables (primarily for tests).
void shutdown();

// Load optional SD user systems (/orcsdr/systems/<id>/) and optional SD DB packs (/orcsdr/db/).
// The named FCC pack /orcsdr/db/us_fcc.orpk stays on the card: only its block index is held in
// PSRAM (about 11 KB for the full US pack) and lookups read one or two 8 KB blocks, keeping the last
// one in an 8 KB cache. If the file is replaced while loaded (sent over USB), the next read opens the
// new file; changing the card itself needs a reboot. The old whole-file /orcsdr/db/us_fcc.ordb.z is never loaded
// (it needed about 13 MB of PSRAM); a log line says so.
// Safe to call when SD is absent or unmounted (clears SD overlay and returns true).
// defer_pack (boot): leave the named pack for load_deferred_sd_pack(), so startup does not wait for
// the card; until then queries use the built-in list and area queries say they are partial.
bool load_sd_overlay(orcsdr::storage::FileSystem& fs, uint8_t active_state_fips, bool defer_pack = false);
// Opens a pack that load_sd_overlay deferred. Meant for a background task; does nothing otherwise.
void load_deferred_sd_pack();

bool is_ready();
// Reason the most recent ORDB parse/init failed ("ok", "magic", "version", "size", "cap",
// "crc", "strings", "bounds", "order", "decompress", "memory"). For diagnostics and tests.
const char* last_ordb_error();
size_t builtin_record_count();
size_t sd_user_record_count();
size_t sd_pack_record_count();
// True when a named SD database pack is loaded (area files hold no names and are not counted).
bool sd_pack_has_names();
// One line on the SD pack: what was loaded, or why a pack file was ignored or rejected.
size_t sd_pack_status(char* out, size_t cap);
// PSRAM held between queries by the SD pack: its block index, service codes, status line, lookup
// memo and, after the first lookup, its one-block cache (0 when none is loaded). A query also
// borrows a block buffer while it runs.
size_t sd_pack_ram_bytes();
// Tell the database a file under /orcsdr/db/ was written (a USB upload): the loaded index, memo
// and block cache are dropped and the next query opens what is on the card. It does not reopen the pack; it may wait for a block read in progress before closing the file, with the database unlocked.
void note_sd_file_changed(const char* path);
// Tests: false makes SD pack queries read the pack's county table from SD even when it matches
// the built-in list's (the path used when the two differ).
void set_sd_pack_county_sharing(bool enabled);

// A named record with what is needed to rank it by place: used by "match frequencies".
struct Listing {
  Match match;
  uint16_t nac = 0;            // sd_user_system only
  bool has_centroid = false;   // county centre below is valid
  int32_t lat_e4 = 0;
  int32_t lon_e4 = 0;
};
// Every SD system, SD pack and built-in record with lo_hz <= frequency <= hi_hz, in all states.
// SD area files hold no names and are left out. The database is locked while on_listing runs
// (never across SD reads): on_listing must not call back into rf_db.
// Returns true when the built-in list was loaded and part of the search. card_complete, when given,
// is false if the card holds a pack that could not be read in full.
bool for_each_listing(uint32_t lo_hz, uint32_t hi_hz, void (*on_listing)(void*, const Listing&), void* context,
                      bool* card_complete = nullptr);
bool county_centroid(uint32_t county_fips, int32_t* lat_e4, int32_t* lon_e4);
// States that have a county centre within radius_km of the point.
size_t states_near(int32_t lat_e4, int32_t lon_e4, float radius_km, uint8_t* out, size_t cap);

// O(log N) frequency lookup with precedence: sd_user_system > named sd_db_pack > builtin_fcc > nameless SD by_area rows.
bool lookup_by_freq(uint32_t freq_hz, uint8_t state_fips, uint32_t county_fips,
                    uint32_t tolerance_hz, Match* out);

// Area query for dashboard auto-population & preset refresh.
size_t query_by_area(uint8_t state_fips, uint32_t county_fips, ServiceFilter filter,
                     const TunerRange& tuner, Match* out, size_t cap,
                     bool include_out_of_range = false, bool* complete = nullptr);
// *complete (optional) is false when part of the SD pack could not be read: rows may be missing.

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

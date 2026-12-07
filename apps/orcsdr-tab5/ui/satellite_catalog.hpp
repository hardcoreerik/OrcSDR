#pragma once

// Curated receive catalog for the Satellite dashboard: which satellites an
// RTL-SDR can usefully hear, their downlinks, and how OrcSDR handles each
// one. Orbital elements are NOT stored here; they are loaded from OMM/TLE
// files (CelesTrak/AMSAT/SatNOGS or SD import) and joined to these entries by
// NORAD catalog number, or by name alias when the number is not yet curated.
//
// Status values come from AMSAT/ARISS/NOAA/WMO sources checked on the date in
// kCatalogVerified (see docs/research/satellite-user-needs.md). Satellites
// that died are kept and marked, because users search for them.

#include <cstddef>
#include <cstdint>

namespace orcsdr::satellite {

enum class Category : uint8_t { weather, iss, fm, linear, digital, count };

enum class Liveness : uint8_t {
  active,        // heard regularly
  intermittent,  // sunlight-only, scheduled, event-based or flaky
  inactive,      // not transmitting / failed / in eclipse season
  decommissioned,
};

enum class Mode : uint8_t {
  fm_voice,   // NFM audio
  aprs,       // 1200 bd AFSK AX.25 on NFM
  sstv,       // Robot36 / PD on NFM
  lrpt,       // Meteor 72k OQPSK
  apt,        // NOAA APT (all decommissioned 2025)
  ssb,        // linear transponder passband
  cw_beacon,
  bpsk,       // 1k2 BPSK telemetry (FUNcube)
  gmsk,       // 4k8 / 9k6 GMSK / G3RUH
};

// What the current firmware can do with a transmitter. Truthful labels only:
// the dashboard never claims a decoder that is not implemented.
enum class Handling : uint8_t {
  listen,       // Doppler-corrected NFM audio
  record_only,  // IQ capture for off-device decoding
  not_receivable,
};

enum class DopplerPolicy : uint8_t {
  track,  // retune continuously
  off,    // wideband / decoder handles carrier recovery (LRPT)
};

struct Transmitter {
  const char* label;
  uint32_t downlink_hz;
  uint32_t bandwidth_hz;
  Mode mode;
  Handling handling;
  DopplerPolicy doppler;
  Liveness liveness;
};

constexpr size_t kMaxTransmitters = 4;
constexpr size_t kMaxAliases = 3;

struct CatalogEntry {
  const char* short_name;   // dashboard label, e.g. "ISS"
  uint32_t norad_id;        // 0 = not curated; join by alias only
  const char* aliases[kMaxAliases];  // OMM/TLE OBJECT_NAME matches (case-insensitive)
  Category category;
  Liveness liveness;
  const char* note;
  Transmitter transmitters[kMaxTransmitters];
  uint8_t transmitter_count;
  bool default_favourite;
};

extern const char* const kCatalogVerified;  // "YYYY-MM-DD"

size_t catalog_count();
const CatalogEntry* catalog_entry(size_t index);
const CatalogEntry* find_by_norad(uint32_t norad_id);

// Joins an element-set name/number to a catalog entry. Returns the catalog
// index, or -1 when the object is not in the curated catalog.
int match_catalog(uint32_t norad_id, const char* object_name);

const char* category_label(Category category);
const char* liveness_label(Liveness liveness);
const char* mode_label(Mode mode);
const char* handling_label(Handling handling);

// Primary transmitter: the first one that is alive and receivable, else the
// first listed.
const Transmitter* primary_transmitter(const CatalogEntry& entry);

bool catalog_self_check();

}  // namespace orcsdr::satellite

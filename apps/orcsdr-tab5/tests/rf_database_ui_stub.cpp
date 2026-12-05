#include "rf_database.hpp"

#include <cstdio>

namespace orcsdr::rf_db {

bool ensure_builtin_loaded() { return true; }

size_t list_states(StateInfo* out, size_t cap) {
  if (!out || cap == 0) return 0;
  out[0].state_fips = 41;
  std::snprintf(out[0].abbr, sizeof(out[0].abbr), "OR");
  std::snprintf(out[0].name, sizeof(out[0].name), "Oregon");
  return 1;
}

size_t list_counties(uint8_t state_fips, CountyInfo* out, size_t cap) {
  if (!out || cap == 0 || state_fips != 41) return 0;
  out[0].county_fips = 41039;
  out[0].state_fips = 41;
  out[0].lat_e4 = 440500;
  out[0].lon_e4 = -1230200;
  std::snprintf(out[0].name, sizeof(out[0].name), "Lane");
  return 1;
}

bool find_area_names(uint8_t state_fips, uint32_t county_fips, AreaInfo* out) {
  if (!out) return false;
  *out = {};
  out->state_fips = state_fips;
  out->county_fips = county_fips;
  if (state_fips == 41) {
    std::snprintf(out->state_abbr, sizeof(out->state_abbr), "OR");
    std::snprintf(out->state_name, sizeof(out->state_name), "Oregon");
    if (county_fips == 41039) {
      std::snprintf(out->county_name, sizeof(out->county_name), "Lane");
      std::snprintf(out->label, sizeof(out->label), "Lane, OR");
    } else {
      std::snprintf(out->label, sizeof(out->label), "Oregon");
    }
    return true;
  }
  return false;
}

const char* attribution_text() {
  return "FCC ULS & LMS (US Gov Public Domain, 17 U.S.C. 105; filtered for institutional licensees) | "
         "US Census 2020 County FIPS/Centroids (Public Domain)";
}

}  // namespace orcsdr::rf_db

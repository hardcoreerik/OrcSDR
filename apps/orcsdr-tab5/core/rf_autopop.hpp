#pragma once

#include <cstddef>
#include <cstdint>

#include "rf_database.hpp"

namespace orcsdr::rf_autopop {

constexpr size_t kMaxFmPresets = 10;
constexpr size_t kMaxAmPresets = 12;
constexpr size_t kMaxPocsagPresets = 12;
constexpr size_t kMaxP25Channels = 8;

struct UserEditedFlags {
  bool fm = false;
  bool am = false;
  bool pocsag = false;
  bool p25 = false;
};

struct Result {
  uint32_t fm_hz[kMaxFmPresets]{};
  uint8_t fm_count = 0;
  bool fm_applied = false;
  bool fm_skipped_user = false;

  uint32_t am_hz[kMaxAmPresets]{};
  uint8_t am_count = 0;
  bool am_applied = false;
  bool am_skipped_user = false;

  uint32_t pocsag_hz[kMaxPocsagPresets]{};
  uint8_t pocsag_count = 0;
  bool pocsag_applied = false;
  bool pocsag_skipped_user = false;

  uint32_t p25_hz[kMaxP25Channels]{};
  uint8_t p25_count = 0;
  char p25_label[48]{};
  bool p25_applied = false;
  bool p25_skipped_user = false;

  uint16_t skipped_out_of_range = 0;
};

// Build local preset lists from rf_database for (state_fips, county_fips) respecting tuner limits.
// Never marks a category as `*_applied` if `user_edited.*` is true unless `overwrite_confirmed` is true.
Result build_for_area(uint8_t state_fips, uint32_t county_fips,
                      const rf_db::TunerRange& tuner,
                      const UserEditedFlags& user_edited,
                      bool overwrite_confirmed);

}  // namespace orcsdr::rf_autopop

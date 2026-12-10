#include "rf_autopop.hpp"

#include <cstdio>
#include <cstring>

namespace orcsdr::rf_autopop {
namespace {

bool contains_u32(const uint32_t* arr, size_t count, uint32_t val) {
  for (size_t i = 0; i < count; ++i) {
    if (arr[i] == val) return true;
  }
  return false;
}

}  // namespace

Result build_for_area(uint8_t state_fips, uint32_t county_fips,
                      const rf_db::TunerRange& tuner,
                      const UserEditedFlags& user_edited,
                      bool overwrite_confirmed) {
  Result res{};
  if (state_fips == 0 && county_fips == 0) return res;

  rf_db::Match matches[48]{};

  // 1. FM Broadcast
  if (user_edited.fm && !overwrite_confirmed) {
    res.fm_skipped_user = true;
  } else {
    bool complete = true;
    const size_t n = rf_db::query_by_area(
        state_fips, county_fips, rf_db::ServiceFilter::fm_broadcast, tuner, matches, 48, true, &complete);
    for (size_t i = 0; i < n && res.fm_count < kMaxFmPresets; ++i) {
      if (matches[i].out_of_range) {
        ++res.skipped_out_of_range;
        continue;
      }
      if (!contains_u32(res.fm_hz, res.fm_count, matches[i].freq_hz)) {
        res.fm_hz[res.fm_count++] = matches[i].freq_hz;
      }
    }
    // Part of the pack unread: keep what the user has rather than save a partial list.
    if (!complete) res.incomplete = true;
    res.fm_applied = complete && res.fm_count > 0;
  }

  // 2. AM Broadcast (respects tuner min_hz e.g. >= 24 MHz skips AM unless direct-sampling / HF-capable)
  if (user_edited.am && !overwrite_confirmed) {
    res.am_skipped_user = true;
  } else {
    bool complete = true;
    const size_t n = rf_db::query_by_area(
        state_fips, county_fips, rf_db::ServiceFilter::am_broadcast, tuner, matches, 48, true, &complete);
    for (size_t i = 0; i < n && res.am_count < kMaxAmPresets; ++i) {
      if (matches[i].out_of_range) {
        ++res.skipped_out_of_range;
        continue;
      }
      if (!contains_u32(res.am_hz, res.am_count, matches[i].freq_hz)) {
        res.am_hz[res.am_count++] = matches[i].freq_hz;
      }
    }
    // Part of the pack unread: keep what the user has rather than save a partial list.
    if (!complete) res.incomplete = true;
    res.am_applied = complete && res.am_count > 0;
  }

  // 3. POCSAG Paging
  if (user_edited.pocsag && !overwrite_confirmed) {
    res.pocsag_skipped_user = true;
  } else {
    bool complete = true;
    const size_t n = rf_db::query_by_area(
        state_fips, county_fips, rf_db::ServiceFilter::pocsag, tuner, matches, 48, true, &complete);
    for (size_t i = 0; i < n && res.pocsag_count < kMaxPocsagPresets; ++i) {
      if (matches[i].out_of_range) {
        ++res.skipped_out_of_range;
        continue;
      }
      if (!contains_u32(res.pocsag_hz, res.pocsag_count, matches[i].freq_hz)) {
        res.pocsag_hz[res.pocsag_count++] = matches[i].freq_hz;
      }
    }
    // Part of the pack unread: keep what the user has rather than save a partial list.
    if (!complete) res.incomplete = true;
    res.pocsag_applied = complete && res.pocsag_count > 0;
  }

  // 4. Public Safety / LMR candidates (read-only; never written as P25 control channels or dv_plan)
  const size_t n_ps = rf_db::query_by_area(
      state_fips, county_fips, rf_db::ServiceFilter::public_safety, tuner, matches, 48, true);
  for (size_t i = 0; i < n_ps && res.ps_candidate_count < kMaxPsCandidates; ++i) {
    if (matches[i].out_of_range) {
      ++res.skipped_out_of_range;
      continue;
    }
    if (!contains_u32(res.ps_candidate_hz, res.ps_candidate_count, matches[i].freq_hz)) {
      res.ps_candidate_hz[res.ps_candidate_count++] = matches[i].freq_hz;
      if (res.ps_candidate_label[0] == '\0' && matches[i].entity_name[0] != '\0') {
        std::snprintf(res.ps_candidate_label, sizeof(res.ps_candidate_label), "%s", matches[i].entity_name);
      }
    }
  }

  return res;
}

}  // namespace orcsdr::rf_autopop

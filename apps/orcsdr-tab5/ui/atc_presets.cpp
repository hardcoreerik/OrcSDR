#include "atc_presets.hpp"

#include "airband_catalog.hpp"

#include <esp_attr.h>

#include <cstring>

namespace orcsdr::atc {
namespace {

orcsdr::storage::FileSystem* g_filesystem = nullptr;

// One answer is cached per receiver position. Finding the nearest record streams the whole
// aviation pack from the SD card, so it must not run again on every ADS-B screen refresh.
struct Cache {
  bool valid = false;
  bool found = false;
  int32_t latitude_e7 = 0;
  int32_t longitude_e7 = 0;
  Preset preset{};
};
Cache g_cache;

bool valid(const Preset& preset) {
  const bool spacing_valid = preset.channel_spacing_hz == 0 ||
                             preset.channel_spacing_hz == 8333 ||
                             preset.channel_spacing_hz == 25000;
  return preset.latitude_e7 >= -900000000 && preset.latitude_e7 <= 900000000 &&
         preset.longitude_e7 >= -1800000000 && preset.longitude_e7 <= 1800000000 &&
         orcsdr::airband::in_band(preset.frequency_hz) &&
         orcsdr::airband::in_band(preset.channel_frequency_hz ? preset.channel_frequency_hz
                                                               : preset.frequency_hz) &&
         spacing_valid && preset.label[0];
}

}  // namespace

bool load(orcsdr::storage::FileSystem* filesystem) {
  g_filesystem = filesystem;
  g_cache = Cache{};
  if (!filesystem) return false;
  return orcsdr::airband::Catalog::validate_file(filesystem, kRuntimePath) ==
             orcsdr::airband::LoadResult::ok ||
         orcsdr::airband::Catalog::validate_file(filesystem, kLegacyRuntimePath) ==
             orcsdr::airband::LoadResult::ok;
}

bool nearest(int32_t latitude_e7, int32_t longitude_e7, Preset* output) {
  if (!output || !g_filesystem) return false;
  if (g_cache.valid && g_cache.latitude_e7 == latitude_e7 &&
      g_cache.longitude_e7 == longitude_e7) {
    if (!g_cache.found) return false;
    *output = g_cache.preset;
    return true;
  }

  // The catalog keeps only the nearest records, streams the file in chunks, and rejects far
  // rows on latitude alone, so this is bounded in memory and time whatever the pack size.
  EXT_RAM_BSS_ATTR static orcsdr::airband::Catalog catalog;
  orcsdr::airband::Location location{true, latitude_e7, longitude_e7};
  location.radius_nm = 100;  // Only advertise a nearby service as the one-touch ATC preset.
  location.controlled_only = true;
  g_cache = Cache{};
  g_cache.valid = true;
  g_cache.latitude_e7 = latitude_e7;
  g_cache.longitude_e7 = longitude_e7;
  if (!catalog.load(g_filesystem, location) || catalog.count() == 0) {
    // A non-towered airport may still have useful advisory or flight-information
    // channels. Keep those visibly classified rather than mislabeling them ATC.
    location.controlled_only = false;
    location.advisory_only = true;
    if (!catalog.load(g_filesystem, location) || catalog.count() == 0) return false;
  }

  const orcsdr::airband::CatalogEntry* best = catalog.entry(0);
  Preset preset{};
  preset.latitude_e7 = best->latitude_e7;
  preset.longitude_e7 = best->longitude_e7;
  preset.frequency_hz = best->frequency_hz;
  preset.channel_frequency_hz = best->channel_frequency_hz;
  preset.channel_spacing_hz = best->channel_spacing_hz;
  preset.service = best->service;
  std::strncpy(preset.label, best->label, sizeof(preset.label) - 1);
  if (!valid(preset)) return false;
  g_cache.found = true;
  g_cache.preset = preset;
  *output = preset;
  return true;
}

bool self_check() {
  Preset sample{};
  sample.latitude_e7 = 440000000;
  sample.longitude_e7 = -1230000000;
  sample.frequency_hz = 118900000;
  sample.channel_frequency_hz = 118900000;
  sample.channel_spacing_hz = 25000;
  sample.service = orcsdr::airband::Service::tower;
  std::strcpy(sample.label, "TEST");
  Preset low = sample;
  low.frequency_hz = low.channel_frequency_hz = 117000000;
  Preset high = sample;
  high.frequency_hz = high.channel_frequency_hz = 137000000;
  return valid(sample) && !valid(low) && !valid(high);
}

}  // namespace orcsdr::atc

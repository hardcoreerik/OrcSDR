#pragma once

#include <cstdint>

#include "orcsdr_storage.hpp"
#include "airband_catalog.hpp"

namespace orcsdr::atc {

constexpr const char kRuntimePath[] = "/orcsdr/data/aviation.idx";
constexpr const char kLegacyRuntimePath[] = "/orcsdr/data/faa_aviation.idx";

struct Preset {
  int32_t latitude_e7 = 0;
  int32_t longitude_e7 = 0;
  uint32_t frequency_hz = 0;          // Actual RF carrier.
  uint32_t channel_frequency_hz = 0;  // Published channel designator.
  uint32_t channel_spacing_hz = 0;    // 25000, 8333, or 0 if unknown.
  orcsdr::airband::Service service = orcsdr::airband::Service::unknown;
  char label[40]{};
};

// Validate and remember the available aviation runtime pack. ORCAIR3 is
// preferred; ORCAIR2 and coordinate-bearing legacy ORCCAT1 remain readable.
bool load(orcsdr::storage::FileSystem* filesystem);

// Stream the active pack and return the geographically nearest communication
// record. This avoids assuming that the first rows of a national/global pack
// are local to the receiver.
bool nearest(int32_t latitude_e7, int32_t longitude_e7, Preset* output);
bool self_check();

}  // namespace orcsdr::atc

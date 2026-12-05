#pragma once

#include <cstdint>

namespace orcsdr::receiver_location {

struct Snapshot {
  bool configured = false;
  int32_t latitude_e7 = 0;
  int32_t longitude_e7 = 0;
  char label[40]{};
  char map_pack[256]{};
  char country[4]{'U', 'S', '\0', '\0'};
  uint8_t state_fips = 0;
  uint32_t county_fips = 0;
  char area_label[40]{};
  bool autopop_done = false;
  uint32_t revision = 0;
};

bool valid(bool configured, int32_t latitude_e7, int32_t longitude_e7);
void set(bool configured, int32_t latitude_e7, int32_t longitude_e7,
         const char* label = nullptr, const char* map_pack = nullptr);
void set_area(const char* country, uint8_t state_fips, uint32_t county_fips,
              const char* area_label, bool autopop_done);
Snapshot snapshot();
bool self_check();

}  // namespace orcsdr::receiver_location

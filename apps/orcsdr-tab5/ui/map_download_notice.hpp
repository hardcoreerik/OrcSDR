#pragma once
#include "map_downloads.hpp"
#include "screen_controller.hpp"

namespace orcsdr::map_download_notice {
// Shared-header gap: after the brand, before the existing device status bar.
#if ORCSDR_COMPACT_UI
// 480x480: under the title, between the battery and the BIAS badge. The touch area is the full header height.
constexpr int x=118,y=27,width=120,height=18;
#else
constexpr int x=318,y=12,width=94,height=54;
#endif
void invalidate();
bool shown(screens::Id); // the RTL-TCP tag shares this strip on 480x480 and gives way
struct TuneWarning {
  uint32_t frequency_hz = 0;
  bool nooelec_xtr = false;
};
void update(const maps::downloads::Snapshot&,screens::Id,bool blocked,TuneWarning warning = {});
bool hit(int32_t,int32_t,screens::Id,bool blocked);
}

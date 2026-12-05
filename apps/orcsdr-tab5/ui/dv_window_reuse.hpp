#pragma once
// Which channels the running 240 kS/s window can serve without moving the tuner. Pure logic.
//
// A retune costs about 300 ms of silence on the Tab5; moving the channelizer inside the captured window costs one block.
// A carrier measured the same within 0.3 dB from 52 to 90 kHz off the centre (RTL-SDR Blog V4L, 2026-12-04), so channels out
// to 90 kHz on either side are used. Nearer than 12.5 kHz sits the tuner's DC spike.
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace orcsdr::dv_reuse {

constexpr int32_t kNearHz = 12500;
constexpr int32_t kFarHz = 90000;

constexpr bool fits(uint32_t centre_hz, uint32_t channel_hz) noexcept {
  if (centre_hz == 0) return false;
  const int64_t off = static_cast<int64_t>(channel_hz) - static_cast<int64_t>(centre_hz);
  const int64_t size = off < 0 ? -off : off;
  return size >= kNearHz && size <= kFarHz;
}

// Where to put the tuner when a rising sweep needs a new window starting at channel_hz: that channel near the lower edge, so
// the channels above it follow inside the same window. A raster of 25 kHz or wider straddles the centre.
constexpr uint32_t centre_above(uint32_t channel_hz, uint32_t step_hz) noexcept {
  if (step_hz == 0 || step_hz > static_cast<uint32_t>(kFarHz)) return channel_hz + kFarHz;
  const uint32_t half = step_hz / 2u >= static_cast<uint32_t>(kNearHz) ? step_hz / 2u : 0u;
  return channel_hz + (static_cast<uint32_t>(kFarHz) - half) / step_hz * step_hz + half;
}

// Serial: RTL_DV REUSE ON | OFF | STATUS. arg is what follows REUSE. Off after every start of the app.
inline void command(const char* arg, bool& enabled, uint32_t moves, void (*write)(const char*)) noexcept {
  while (*arg == ' ') ++arg;
  if (std::strcmp(arg, "ON") == 0) enabled = true;
  else if (std::strcmp(arg, "OFF") == 0) enabled = false;
  else if (*arg != 0 && std::strcmp(arg, "STATUS") != 0) { write("RTL_DV_REUSE_ERROR use ON|OFF|STATUS"); return; }
  char line[64];
  std::snprintf(line, sizeof(line), "RTL_DV_REUSE enabled=%d moves=%lu", enabled ? 1 : 0, static_cast<unsigned long>(moves));
  write(line);
}

}  // namespace orcsdr::dv_reuse

#pragma once

#include <cstdint>

#include "lora_dashboard.hpp"

// Providers for the CoreP4X compact data page (compact_dash). Each reads a dashboard's published state and
// writes text; nothing here draws. Hooks that need main.cpp's private state are passed in once at boot.
namespace orcsdr::compact_dash_providers {

struct Glue {
  void (*adsb_publish)(uint32_t now_ms) = nullptr;
  void (*pocsag_publish)(uint32_t now_ms) = nullptr;
  const lora::Snapshot* (*lora_snapshot)() = nullptr;   // current LoRa snapshot (a buffer main owns)
};

void install(const Glue& glue);

}  // namespace orcsdr::compact_dash_providers

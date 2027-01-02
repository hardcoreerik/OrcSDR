#pragma once
// Signal Hunter serial commands, for bench testing over USB: HUNT_STATUS, HUNT_PAGE <board|brief|live|dex|log> [hunt],
// HUNT_STEP <+|->, HUNT_REC, HUNT_STOP and HUNT_SHOT (screen dump). They need no login, like RTL_REC_START: they only drive the
// receive-only capture screen. The dump is refused while any other screen is up (the app checks that).
#include <cstddef>

namespace orcsdr::serial_hunt {

// Every pointer must be set.
struct Hooks {
  void (*write_line)(const char* text) = nullptr;
  void (*status)(char* out, size_t size) = nullptr;
  bool (*page)(const char* name, int hunt) = nullptr;   // opens the dashboard when needed; hunt < 0 keeps it
  bool (*step)(int direction) = nullptr;   // the - and + buttons of the brief page
  bool (*record)() = nullptr;
  void (*stop)() = nullptr;
  void (*shot)() = nullptr;
};

bool handle_command(const char* command, bool authenticated, const Hooks& hooks);

}  // namespace orcsdr::serial_hunt

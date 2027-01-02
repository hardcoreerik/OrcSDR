#include "serial_hunt.hpp"

#include <cstring>

namespace orcsdr::serial_hunt {

bool handle_command(const char* command, bool authenticated, const Hooks& hooks) {
  (void)authenticated;
  if (strcmp(command, "HUNT_STATUS") == 0) {
    char line[384];
    hooks.status(line, sizeof(line));
    hooks.write_line(line);
    return true;
  }
  if (strncmp(command, "HUNT_PAGE ", 10) == 0) {
    char name[12] = {};
    const char* rest = command + 10;
    size_t n = 0;
    while (rest[n] && rest[n] != ' ' && n < sizeof(name) - 1) {
      name[n] = rest[n];
      ++n;
    }
    int hunt = -1;
    bool valid = n > 0 && !rest[n];
    if (n > 0 && rest[n] == ' ' && rest[n + 1] >= '0' && rest[n + 1] <= '5' && !rest[n + 2]) {
      hunt = rest[n + 1] - '0';
      valid = true;
    }
    hooks.write_line(valid && hooks.page(name, hunt) ? "HUNT_PAGE_OK"
                                                     : "HUNT_PAGE_INVALID use board|brief|live|dex|log [0-5], after the boot screen");
    return true;
  }
  if (strcmp(command, "HUNT_STEP +") == 0 || strcmp(command, "HUNT_STEP -") == 0) {
    hooks.write_line(hooks.step(command[10] == '-' ? -1 : 1) ? "HUNT_STEP_OK"
                                                             : "HUNT_STEP_ERROR brief page, tunable hunt, in range only");
    return true;
  }
  if (strcmp(command, "HUNT_REC") == 0) {
    hooks.write_line(hooks.record() ? "HUNT_REC_OK" : "HUNT_REC_ERROR see HUNT_STATUS");
    return true;
  }
  if (strcmp(command, "HUNT_STOP") == 0) {
    hooks.stop();
    hooks.write_line("HUNT_STOP_OK");
    return true;
  }
  if (strcmp(command, "HUNT_SHOT") == 0) {
    hooks.shot();
    return true;
  }
  return false;
}

}  // namespace orcsdr::serial_hunt

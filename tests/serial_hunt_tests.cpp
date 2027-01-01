#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

#include "serial_hunt.hpp"

namespace {
std::string g_out;
std::string g_page;
int g_step = 0, g_hunt = 0, g_stops = 0, g_shots = 0;
bool g_accept = true;
}  // namespace

int main() {
  orcsdr::serial_hunt::Hooks hooks;
  hooks.write_line = [](const char* t) { g_out += t; g_out += '\n'; };
  hooks.status = [](char* out, size_t size) { std::snprintf(out, size, "HUNT_STATUS open=0"); };
  hooks.page = [](const char* name, int hunt) { g_page = name; g_hunt = hunt; return g_accept; };
  hooks.step = [](int direction) { g_step = direction; return g_accept; };
  hooks.record = [] { return g_accept; };
  hooks.stop = [] { ++g_stops; };
  hooks.shot = [] { ++g_shots; };
  const auto run = [&](const char* command) {
    g_out.clear();
    return orcsdr::serial_hunt::handle_command(command, false, hooks);
  };
  assert(run("HUNT_STATUS") && g_out == "HUNT_STATUS open=0\n");
  assert(run("HUNT_PAGE dex") && g_page == "dex" && g_hunt == -1 && g_out == "HUNT_PAGE_OK\n");
  assert(run("HUNT_PAGE live 3") && g_page == "live" && g_hunt == 3);
  g_page.clear();
  for (const char* bad : {"HUNT_PAGE live 33", "HUNT_PAGE live 9", "HUNT_PAGE live ", "HUNT_PAGE live x", "HUNT_PAGE "}) {
    assert(run(bad) && g_out.rfind("HUNT_PAGE_INVALID", 0) == 0);
    assert(g_page.empty());
  }
  assert(run("HUNT_STEP +") && g_step == 1 && g_out == "HUNT_STEP_OK\n");
  assert(run("HUNT_STEP -") && g_step == -1 && g_out == "HUNT_STEP_OK\n");
  assert(!run("HUNT_STEP") && !run("HUNT_STEP ++") && !run("HUNT_STEP 1"));
  assert(run("HUNT_REC") && g_out == "HUNT_REC_OK\n");
  g_accept = false;
  assert(run("HUNT_REC") && g_out == "HUNT_REC_ERROR see HUNT_STATUS\n");
  assert(run("HUNT_STEP +") && g_out.rfind("HUNT_STEP_ERROR", 0) == 0);
  assert(run("HUNT_PAGE nope") && g_out.rfind("HUNT_PAGE_INVALID", 0) == 0);
  assert(run("HUNT_STOP") && g_stops == 1);
  assert(run("HUNT_SHOT") && g_shots == 1);
  assert(!run("HUNT_PAGE") && !run("HUNT") && !run("HUNT_STATUS "));
  std::puts("serial_hunt_tests ok");
}

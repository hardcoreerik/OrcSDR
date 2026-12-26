// Drawing and touch regression for the Settings > Radio Defaults receiver-source rows,
// run on the host against the repo's display stub (it counts full-screen and region
// clears, as ui/AGENTS.md asks). A host simulation: it does not replace a look at the
// real panel for flicker.

#include "settings_app.hpp"
#include "text_editor.hpp"

#include <M5Unified.h>

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

using namespace orcsdr;

// The shared header widgets are drawn by the application; the tests only need them to exist.
namespace orcsdr::audio_header {
void draw_brand(const char*) {}
void draw_battery(int32_t) {}
void draw_mute_button(bool) {}
void draw_visualizer_button(bool) {}
void draw_settings_button() {}
}  // namespace orcsdr::audio_header

static bool visible(const char* s) {
  return std::find(M5.Display.strings.begin(), M5.Display.strings.end(), s) != M5.Display.strings.end();
}

static settings::State base_state() {
  settings::State s;
  std::strcpy(s.default_band, "FM");
  s.fm_frequency_hz = 96100000;
  return s;
}

int main() {
  // 1. The rows draw with their defaults.
  settings::State state = base_state();
  settings::enter(state, settings::Section::rtl_tcp);
  assert(visible("RECEIVER SOURCE") && visible("AUTOMATIC") && visible("CHANGE"));
  assert(visible("SERVER") && visible("NOT SET") && visible("EDIT"));

  // 2. CHANGE cycles Automatic -> USB -> Remote -> Automatic and never clears the screen.
  const int screen_clears = M5.Display.screen_clears;
  auto action = settings::handle_touch(1070, 180);
  assert(action.kind == settings::ActionKind::receiver_source_changed && action.value == 1);
  assert(visible("LOCAL USB"));
  action = settings::handle_touch(1070, 180);
  assert(action.kind == settings::ActionKind::receiver_source_changed && action.value == 2);
  assert(visible("REMOTE RTL_TCP"));
  action = settings::handle_touch(1070, 180);
  assert(action.value == 0 && visible("AUTOMATIC"));
  assert(M5.Display.screen_clears == screen_clears);  // value changes repaint a region, not the screen

  // 3. The saved server and a coarse status show.
  state = base_state();
  state.receiver_source = 2;
  std::strcpy(state.remote_server, "192.168.1.15:5000");
  std::strcpy(state.remote_status, "REMOTE: STREAMING");
  settings::enter(state, settings::Section::rtl_tcp);
  assert(visible("192.168.1.15:5000") && visible("REMOTE RTL_TCP"));

  // 4. EDIT opens the editor prefilled; CANCEL closes it and restores header, rail, and content.
  action = settings::handle_touch(1070, 234);
  assert(action.kind == settings::ActionKind::none && text_editor::active());
  assert(std::strcmp(text_editor::value(), "192.168.1.15:5000") == 0);
  M5.Display.strings.clear();
  M5.Display.positions.clear();
  action = settings::handle_touch(180, 653);  // CANCEL
  assert(action.kind == settings::ActionKind::none && !text_editor::active());
  assert(visible("CLOSE") && visible("RTL_TCP") && visible("RECEIVER SOURCE"));
  char taken[72]{};
  assert(!settings::take_remote_server(taken, sizeof(taken)));

  // 5. EDIT then SAVE hands the text to the application once and restores header, rail, and content.
  settings::handle_touch(1070, 234);
  M5.Display.strings.clear();
  M5.Display.positions.clear();
  action = settings::handle_touch(1100, 653);  // SAVE
  assert(action.kind == settings::ActionKind::remote_server_changed);
  assert(visible("CLOSE") && visible("RTL_TCP") && visible("RECEIVER SOURCE"));
  assert(settings::take_remote_server(taken, sizeof(taken)) && std::strcmp(taken, "192.168.1.15:5000") == 0);
  assert(!settings::take_remote_server(taken, sizeof(taken)));  // consumed

  // 6. Repainting only when the status really changes.
  settings::State shown = state;
  std::strcpy(shown.rt_state, "STREAMING");
  settings::enter(shown, settings::Section::rtl_tcp);
  const int regions = M5.Display.region_clears;
  settings::update(shown);                       // identical: nothing to repaint
  assert(M5.Display.region_clears == regions);
  std::strcpy(shown.rt_state, "RETRYING");
  const int before_change = M5.Display.region_clears;
  const int clears = M5.Display.screen_clears;
  settings::update(shown);                       // a real change repaints the page region
  assert(M5.Display.region_clears > before_change);
  assert(visible("RETRYING"));
  assert(M5.Display.screen_clears == clears);    // still no full-screen clear

  // 7. In USB safe mode the page shows only the recovery control, not the new rows.
  state = base_state();
  state.rtl_usb_safe_mode = true;
  settings::enter(state, settings::Section::radio_defaults);
  assert(!visible("RECEIVER SOURCE"));
  assert(settings::handle_touch(1070, 600).kind == settings::ActionKind::none);

  // 8. Radio Defaults points at the RTL_TCP page and the button opens it.
  state = base_state();
  settings::enter(state, settings::Section::radio_defaults);
  assert(visible("OPEN RTL_TCP SETTINGS") && !visible("REMOTE SERVER"));
  settings::handle_touch(500, 650);
  assert(settings::section() == settings::Section::rtl_tcp);

  // 9. The RTL_TCP page: every typical control reports the change it made.
  state = base_state();
  settings::enter(state, settings::Section::rtl_tcp);
  assert(visible("SAMPLE RATE") && visible("FREQUENCY CORRECTION") && visible("DIRECT SAMPLING") &&
         visible("OFFSET TUNING") && visible("BIAS TEE") && visible("NEVER SENT TO A REMOTE SERVER"));
  action = settings::handle_touch(1070, 288);                       // sample rate cap
  assert(action.kind == settings::ActionKind::rtl_rate_cap_changed && action.value == 1 && visible("MAX 0.96 MS/s"));
  action = settings::handle_touch(1070, 288);
  assert(action.value == 2 && visible("0.24 MS/s ONLY"));
  action = settings::handle_touch(1070, 288);
  assert(action.value == 0);
  action = settings::handle_touch(1180, 342);                       // +10 PPM
  assert(action.kind == settings::ActionKind::rtl_ppm_changed && action.value == 10 && visible("+10 PPM"));
  action = settings::handle_touch(1108, 342);                       // +1
  assert(action.value == 11);
  action = settings::handle_touch(1035, 342);                       // -1
  assert(action.value == 10);
  action = settings::handle_touch(962, 342);                        // -10
  assert(action.value == 0 && visible("+0 PPM"));
  action = settings::handle_touch(1070, 372);                       // direct sampling: default -> I -> Q -> off
  assert(action.kind == settings::ActionKind::rtl_direct_changed && action.value == 1 && visible("I BRANCH"));
  assert(settings::handle_touch(1070, 372).value == 2);
  assert(settings::handle_touch(1070, 372).value == 0 && visible("OFF"));
  action = settings::handle_touch(1070, 420);                       // offset tuning
  assert(action.kind == settings::ActionKind::rtl_offset_changed && action.value == 1);
  assert(settings::handle_touch(1070, 420).value == 0);
  action = settings::handle_touch(1070, 516);                       // keep Wi-Fi alive (off by default)
  assert(action.kind == settings::ActionKind::rtl_wifi_keepalive_changed && action.value == 1 && visible("ON: EVERY 5 MIN"));
  assert(settings::handle_touch(1070, 516).value == 0 && visible("KEEP WI-FI ALIVE"));

  // 10. The page selector scrolls: all ten pages are reachable and UP / DOWN move the window.
  state = base_state();
  settings::enter(state, settings::Section::connectivity);
  assert(visible("RTL_TCP") && !visible("SYSTEM"));                  // the last rows are below the fold
  settings::handle_touch(210, 640);                                  // DOWN
  settings::handle_touch(210, 640);
  assert(visible("SYSTEM"));
  settings::handle_touch(80, 640);                                   // UP
  settings::handle_touch(80, 640);
  settings::handle_touch(140, 140);                                  // first row is CONNECTIVITY again
  assert(settings::section() == settings::Section::connectivity);
  settings::enter(state, settings::Section::system);                 // opening a hidden page scrolls it into view
  assert(visible("SYSTEM") && settings::section() == settings::Section::system);

  // 11. A database status stays visible while an IP-location result waits to be applied, follows
  // changes by repainting the page only, and is there again after leaving and coming back.
  state = base_state();
  state.ip_location_ready = true;
  state.ip_latitude_e7 = 440000000;
  state.ip_longitude_e7 = -1230000000;
  std::strcpy(state.db_status, "SD pack read failed - try again");
  settings::enter(state, settings::Section::location_adsb);
  assert(visible("APPLY LOOKUP RESULT") && visible("SD pack read failed - try again"));
  const int status_clears = M5.Display.screen_clears;
  std::strcpy(state.db_status, "Pick US state/county first");
  settings::update(state);
  assert(visible("APPLY LOOKUP RESULT") && visible("Pick US state/county first") &&
         !visible("SD pack read failed - try again"));
  state.db_status[0] = '\0';
  settings::update(state);
  assert(visible("APPLY LOOKUP RESULT") && !visible("Pick US state/county first"));
  assert(M5.Display.screen_clears == status_clears);
  std::strcpy(state.db_status, "SD pack read failed - try again");
  settings::leave();
  settings::enter(state, settings::Section::location_adsb);
  assert(visible("APPLY LOOKUP RESULT") && visible("SD pack read failed - try again"));

  // 12. The System page's battery row follows a cell being removed (percentage -> "--") without a full-screen clear,
  // and shows the same after leaving and coming back.
  state = base_state();
  state.battery_mv = 7900;
  state.battery_level = 80;
  settings::enter(state, settings::Section::system);
  assert(visible("7900 mV  /  80%"));
  const int power_clears = M5.Display.screen_clears;
  M5.Display.strings.clear();
  state.battery_mv = 0;
  state.battery_level = -1;
  settings::update(state);
  assert(visible("0 mV  /  --") && !visible("0 mV  /  -1%"));
  const int power_regions = M5.Display.region_clears;
  settings::update(state);                       // unchanged: nothing to repaint
  assert(M5.Display.region_clears == power_regions);
  assert(M5.Display.screen_clears == power_clears);
  settings::leave();
  M5.Display.strings.clear();
  settings::enter(state, settings::Section::system);
  assert(visible("0 mV  /  --"));

  std::printf("SETTINGS_REMOTE_UI_TESTS pass=1\n");
  return 0;
}

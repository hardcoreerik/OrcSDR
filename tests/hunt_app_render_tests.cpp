// Signal Hunt drawing: changing values and selections repaint their own area, never the whole screen or the whole
// content area, and nothing is painted under another screen or an overlay.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

#include "M5Unified.h"
#include "dashboard_audio_control.hpp"
#include "fake_storage.hpp"
#include "hunt_app.hpp"
#include "hunt_capture.hpp"
#include "screen_controller.hpp"

namespace fake {
orcsdr::hunt_capture::Status status;
bool overlay = false, tuned = true;
int starts = 0, stops = 0;
}  // namespace fake

namespace orcsdr::audio_header {
void draw_brand(const char*) {}
}
namespace orcsdr::waterfall_style {
uint16_t color565(uint8_t, float) { return 0; }
}
namespace orcsdr::hunt_capture {
bool begin() { return true; }
void end() {}
size_t ring_bytes() { return 12u << 20; }
void offer(const uint8_t*, size_t) {}
bool snapshot(uint8_t* out) { std::memset(out, 127, kSnapshotBytes); return true; }
bool start(const Request& request, uint32_t sequence) {
  ++fake::starts;
  fake::status = {};
  fake::status.state = State::recording;
  fake::status.sequence = sequence;
  fake::status.target_bytes = static_cast<uint64_t>(request.sample_rate) * 2u * request.seconds;
  return true;
}
void stop() { ++fake::stops; }
Status status() { return fake::status; }
void acknowledge() { fake::status.state = State::idle; }
}  // namespace orcsdr::hunt_capture

namespace app = orcsdr::hunt_app;

static bool content_cleared() {
  for (const auto& a : host::fills)
    if (a.w >= 1280 && a.h >= 500) return true;
  return false;
}
static void run(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 50) {
    host::now_ms += 50;
    app::tick();
  }
}

int main() {
  app::Hooks hooks;
  hooks.device_ready = [] { return true; };
  hooks.tune = [](uint32_t, uint32_t) { return true; };
  hooks.tuned = [](uint32_t, uint32_t) { return fake::tuned; };
  hooks.release = [] {};
  hooks.sd_ready = [] { return true; };
  hooks.overlay_open = [] { return fake::overlay; };
  app::install(hooks);

  app::open();
  assert(host::full_clears == 1);

  // Selecting another hunt repaints two rows and the detail panel.
  host::reset();
  app::touch(100, 168 + 76 + 10);
  assert(host::full_clears == 0 && !content_cleared() && host::drew("ACARS"));

  // Brief values change without a clear.
  assert(app::show_page("brief", 1));
  host::reset();
  run(1200);
  assert(host::full_clears == 0 && !content_cleared() && host::drew("Tuned, check the antenna"));

  // Recording starts only once the receiver is really on frequency.
  fake::tuned = false;
  run(500);
  assert(!app::start_recording() && fake::starts == 0);
  fake::tuned = true;
  run(500);
  assert(app::start_recording() && fake::starts == 1);

  // Progress updates on the capture page: values change, the screen is not cleared.
  host::reset();
  fake::status.captured_bytes = fake::status.written_bytes = 240000u * 2u * 7u;
  run(1200);
  assert(host::full_clears == 0 && !content_cleared() && host::drew("00:07") && host::drew("RECORDING"));

  // A refused page change is reported, not acknowledged.
  assert(!app::show_page("board", -1));

  // Under an overlay or another screen nothing is painted, by ticks or by serial commands.
  fake::overlay = true;
  host::reset();
  run(1200);
  assert(host::calls == 0);
  fake::overlay = false;
  orcsdr::screens::begin_transition(orcsdr::screens::Id::settings, host::now_ms);
  orcsdr::screens::finish_transition();
  host::reset();
  run(1200);
  assert(!app::start_recording() && host::calls == 0);
  static int lines;
  app::dump_screen([](const char* line) { ++lines; assert(std::strncmp(line, "HUNT_SHOT_REFUSED", 17) == 0); return true; });
  assert(lines == 1);
  orcsdr::screens::begin_transition(orcsdr::screens::Id::signal_hunter, host::now_ms);
  orcsdr::screens::finish_transition();

  // A host that stops reading ends the dump at once.
  lines = 0;
  app::dump_screen([](const char*) { return ++lines < 3; });
  assert(lines == 3);

  // The receiver moving away ends the recording.
  fake::tuned = false;
  run(100);
  assert(fake::stops >= 1);

  // Completion in the background: the shorter label is drawn over a cleared area.
  fake::status.state = orcsdr::hunt_capture::State::done;
  host::reset();
  run(100);
  bool label_cleared = false;
  for (const auto& a : host::fills)
    if (a.x <= 924 && a.x + a.w >= 1220 && a.y <= 180 && a.y + a.h >= 200) label_cleared = true;
  assert(label_cleared && host::drew("READY") && !content_cleared() && host::full_clears == 0);
  assert(fake::files.at("/orcsdr/hunt/log.csv").find(",acars,131550000,240000,") != std::string::npos);

  // Leaving and coming back: one deliberate clear.
  app::close();
  host::reset();
  app::open();
  assert(host::full_clears == 1);
  app::close();
  std::puts("hunt_app_render_tests ok");
}

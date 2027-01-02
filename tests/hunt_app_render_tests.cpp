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
int starts = 0, stops = 0, offered = 0, tunes = 0, asked = 0;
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
void offer(const uint8_t*, size_t) { ++fake::offered; }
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
  hooks.tune = [](uint32_t, uint32_t) { ++fake::tunes; return true; };
  hooks.tuned = [](uint32_t, uint32_t) { ++fake::asked; return fake::tuned; };
  hooks.release = [] {};
  hooks.sd_ready = [] { return true; };
  hooks.overlay_open = [] { return fake::overlay; };
  app::install(hooks);

  app::open();
  assert(host::full_clears == 1);
  assert(host::drew("Choose your next hunt") && host::drew("ADS-B") && host::drew("My log"));   // the page, not only the header

  // Coming back from Settings draws the whole page inside the transition too, values included.
  assert(app::show_page("brief", 1));
  orcsdr::screens::begin_transition(orcsdr::screens::Id::settings, host::now_ms);
  orcsdr::screens::finish_transition();
  host::reset();
  orcsdr::screens::begin_transition(orcsdr::screens::Id::signal_hunter, host::now_ms);
  app::draw(true);
  orcsdr::screens::finish_transition();
  assert(host::drew("131.550") && host::drew("Start recording") && host::drew("SD card") && host::drew("My log"));
  assert(app::show_page("board", 0));

  // Selecting another hunt repaints two rows and the detail panel.
  host::reset();
  app::touch(100, 168 + 76 + 10);
  assert(host::full_clears == 0 && !content_cleared() && host::drew("ACARS"));

  // Brief values change without a clear.
  assert(app::show_page("brief", 1));
  host::reset();
  run(1200);
  assert(host::full_clears == 0 && !content_cleared() && host::drew("Tuned, check the antenna"));

  // Nothing changed, nothing painted.
  host::reset();
  run(1200);
  assert(host::calls == 0);

  // Touch and serial share one frequency step: same result, same limits.
  const auto frequency = [] {
    char line[384];
    app::describe(line, sizeof(line));
    return std::string(std::strstr(line, "freq_hz=") + 8, 9);
  };
  assert(frequency() == "131550000");
  app::touch(200, 330);                         // +
  assert(frequency() == "131575000");
  assert(app::step_frequency(-1) && frequency() == "131550000");
  app::touch(100, 330);                         // -
  assert(frequency() == "131525000");
  assert(app::step_frequency(1) && frequency() == "131550000");
  int steps = 0;
  while (app::step_frequency(1)) ++steps;
  assert(steps == 218 && frequency() == "137000000");   // the band edge refuses both
  app::touch(200, 330);
  assert(frequency() == "137000000");
  while (steps--) assert(app::step_frequency(-1));
  assert(app::show_page("brief", 0) && !app::step_frequency(1));   // ADS-B is fixed
  assert(app::show_page("board", 1) && !app::step_frequency(1));   // only on the brief page
  assert(app::show_page("brief", -1));
  run(500);

  // Recording starts only once the receiver is really on frequency.
  fake::tuned = false;
  run(500);
  assert(!app::start_recording() && fake::starts == 0);
  fake::tuned = true;
  for (int i = 0; i < 2; ++i, ++host::now_ms)   // just tuned is not settled, on an even or an odd millisecond
    assert(!app::start_recording() && fake::starts == 0);
  run(500);
  host::reset();
  assert(app::start_recording() && fake::starts == 1 && host::drew("RECORDING") && host::drew("Stop & save"));

  // Progress updates on the capture page: values change, the screen is not cleared.
  host::reset();
  fake::status.captured_bytes = fake::status.written_bytes = 240000u * 2u * 7u;
  run(1200);
  assert(host::full_clears == 0 && !content_cleared() && host::drew("00:07"));

  // A refused page change is reported, not acknowledged, and a tab tap is refused the same way.
  assert(!app::show_page("board", -1) && !app::step_frequency(1));
  app::touch(100, 660);
  char line[384];
  app::describe(line, sizeof(line));
  assert(std::strstr(line, "page=live"));

  // The same progress again paints only the scope, and more progress does not blank the ring.
  host::reset();
  run(1200);
  assert(host::fills.empty() && host::texts.empty());
  fake::status.captured_bytes += 240000u * 2u * 10u;
  host::reset();
  run(600);
  assert(host::drew("00:17") && !host::drew("RECORDING") && !host::drew("Stop & save"));

  // Touch stop ends the recording like HUNT_STOP.
  const int stops = fake::stops;
  app::touch(1000, 560);
  assert(fake::stops == stops + 1);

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

  // The Record button starts one like HUNT_REC; one with no samples is failed, and no hunt is credited for it.
  fake::tuned = true;
  run(500);
  const int starts = fake::starts;
  app::touch(1000, 560);
  assert(fake::starts == starts + 1);
  fake::status.state = orcsdr::hunt_capture::State::done;
  host::reset();
  run(100);
  assert(host::drew("Failed: no samples arrived"));
  for (const auto& a : host::fills)   // a new note must not wipe the spectrum frame's bottom edge (y 609)
    assert(a.x > 860 || a.y > 609 || a.y + a.h <= 609);
  host::reset();
  assert(app::show_page("log", -1));
  assert(host::drew("1 of 6 hunts recorded") && host::drew("FAILED") && !host::drew("found") && host::drew("not uploaded"));

  // A recording with lost blocks is kept but does not count as its hunt, now or when the log is read again.
  const auto record = [](const char* hunt, uint32_t lost) {
    assert(app::show_page("live", hunt[0] - '0'));
    run(500);
    assert(app::start_recording());
    fake::status.written_bytes = 48000;
    fake::status.dropped_blocks = lost;
  };
  const auto finish = [] {
    fake::status.state = orcsdr::hunt_capture::State::done;
    host::reset();
    run(100);
  };
  record("2", 4);
  finish();
  assert(host::drew("has gaps: 4 blocks lost"));
  host::reset();
  assert(app::show_page("log", -1) && host::drew("1 of 6 hunts recorded") && host::drew("SAVED, GAPS"));
  app::close();
  app::open();
  host::reset();
  assert(app::show_page("log", -1) && host::drew("1 of 6 hunts recorded"));

  // A retune ends the recording before its first block, without waiting for a screen update.
  record("2", 0);
  const uint8_t iq[16] = {};
  const int offered = fake::offered, stopped = fake::stops;
  constexpr uint32_t here = 136975000;
  const int asked = fake::asked;   // the block's own stamp decides: the DSP task never asks the UI's state
  app::offer_iq(iq, sizeof(iq), 240000, {here, 7});
  app::offer_iq(iq, sizeof(iq), 240000, {here, 7});
  assert(fake::offered == offered + 2 && fake::stops == stopped);
  app::offer_iq(iq, sizeof(iq), 240000, {here + 25000, 8});
  assert(fake::offered == offered + 2 && fake::stops == stopped + 1 && fake::asked == asked);
  finish();
  assert(host::drew("Receiver changed"));
  // The same for an unknown centre, for leaving and coming back between two blocks, and for another sample rate.
  const struct { uint32_t rate; orcsdr::tune_stamp::Stamp tune; } gone[] = {
      {240000, {0, 8}}, {240000, {here, 9}}, {960000, {here, 7}}};
  for (const auto& g : gone) {
    record("2", 0);
    const int before = fake::offered, stops_before = fake::stops;
    app::offer_iq(iq, sizeof(iq), 240000, {here, 7});
    app::offer_iq(iq, sizeof(iq), g.rate, g.tune);
    assert(fake::offered == before + 1 && fake::stops == stops_before + 1);
    finish();
    assert(host::drew("Receiver changed"));
  }

  // A receiver that has been elsewhere for a while is tuned back by Record or by opening the page, never on its own.
  run(500);
  fake::tuned = false;
  run(3500);
  int tunes = fake::tunes;
  assert(!app::start_recording() && fake::tunes == tunes + 1);
  assert(!app::start_recording() && fake::tunes == tunes + 1);   // asked already: give it time
  run(3500);
  assert(fake::tunes == tunes + 1);
  assert(app::show_page("live", -1) && fake::tunes == tunes + 2);
  fake::tuned = true;
  run(500);
  assert(app::show_page("live", -1) && fake::tunes == tunes + 2);

  // The very first block can already be from elsewhere: then nothing is recorded.
  for (const uint32_t center : {0u, here + 25000}) {
    record("2", 0);
    const int before = fake::offered, stops_before = fake::stops;
    app::offer_iq(iq, sizeof(iq), 240000, {center, 7});
    assert(fake::offered == before && fake::stops == stops_before + 1);
    finish();
  }

  // Settling takes its full time from any clock value: exactly 0, and across the wrap.
  const uint32_t clock = host::now_ms;
  for (const uint32_t from : {0u, 1u, 0xFFFFFFFFu, 0xFFFFFF80u}) {
    fake::tuned = false;
    assert(!app::start_recording());
    fake::tuned = true;
    host::now_ms = from;
    const int before = fake::starts;
    assert(!app::start_recording());
    host::now_ms = from + 299;
    assert(!app::start_recording() && fake::starts == before);
    host::now_ms = from + 300;
    assert(app::start_recording() && fake::starts == before + 1);
    fake::status.written_bytes = 48000;
    finish();
  }
  host::now_ms = clock;
  app::close();
  app::open();

  // A log line that could not be written is reported, and cannot spoil the next one.
  fake::fail_suffix = "log.csv";
  record("3", 0);
  finish();
  assert(host::drew("but not its log line: not counted"));
  host::reset();
  assert(app::show_page("log", -1) && host::drew("2 of 6 hunts recorded"));   // acars and vdl2, not this one
  fake::fail_suffix.clear();
  const std::string torn = fake::files.at("/orcsdr/hunt/log.csv");
  assert(torn.back() != '\n');
  app::close();   // as after a restart: only the card remembers the cut line
  app::open();
  host::reset();
  assert(app::show_page("log", -1) && host::drew("2 of 6 hunts recorded"));
  record("4", 0);
  finish();
  assert(host::drew("Saved on card"));
  const std::string& csv = fake::files.at("/orcsdr/hunt/log.csv");
  assert(csv.compare(0, torn.size() + 3, torn + ",?\n") == 0 && csv.find("\n\n") == std::string::npos);
  assert(csv.find("\n", csv.size() - 60) != std::string::npos && csv.rfind(",ais,162000000,") != std::string::npos);
  app::close();
  app::open();
  host::reset();
  assert(app::show_page("log", -1) && host::drew("3 of 6 hunts recorded"));   // acars, vdl2, ais; the cut line is skipped

  // An uncertain final row with all 8 fields but no newline earns no credit after reload, nor after the next append.
  const std::string no_nl = "99,radiosonde,403000000,240000,48000,0,0,1";
  fake::files["/orcsdr/hunt/log.csv"].append(no_nl);
  app::close();
  app::open();
  host::reset();
  assert(app::show_page("log", -1) && host::drew("3 of 6 hunts recorded"));
  record("3", 0);
  finish();
  assert(host::drew("Saved on card"));
  const std::string& after_no_nl = fake::files.at("/orcsdr/hunt/log.csv");
  assert(after_no_nl.find(no_nl + ",?\n") != std::string::npos);
  assert(after_no_nl.rfind(",airvoice,118300000,") != std::string::npos && after_no_nl.back() == '\n');
  app::close();
  app::open();
  host::reset();
  assert(app::show_page("log", -1) && host::drew("4 of 6 hunts recorded"));   // acars, vdl2, ais, airvoice; not radiosonde

  // Leaving and coming back: one deliberate clear.
  app::close();
  host::reset();
  app::open();
  assert(host::full_clears == 1);
  app::close();
  std::puts("hunt_app_render_tests ok");
}

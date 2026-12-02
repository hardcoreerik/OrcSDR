#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <M5Unified.h>
#include "dashboard_audio_control.hpp"
#include "pocsag_dashboard.hpp"

// The production badge is an embedded 104x104 RGB565 asset. This test provides
// a zero-filled stand-in with the exact linker-symbol span; it never renders a
// screenshot or claims pixel parity.
asm(".global _binary_orc_badge_104_rgb565_start\n"
    "_binary_orc_badge_104_rgb565_start:\n"
    ".zero 21632\n"
    ".global _binary_orc_badge_104_rgb565_end\n"
    "_binary_orc_badge_104_rgb565_end:\n");

namespace orcsdr::screen_blit {
void scroll_up(int x, int y, int w, int h, int rows, uint16_t) {
  if (x != 366 || y != 518 || w != 874 || h != 64 || rows < 1 || rows > h) std::abort();
}
}

namespace orcsdr::audio_header {
void draw_battery(int32_t) {}
void invalidate_brand_overlays() {}
void draw_brand(const char*) {}
void draw_home_button() {}
void draw_mute_button(bool) {}
void draw_settings_button() {}
void draw_visualizer_button(bool) {}
bool home_hit(int32_t x, int32_t y) { return x < 110 && y < 100; }
bool settings_hit(int32_t x, int32_t y) { return x >= 1160 && y < 100; }
bool self_check() { return true; }
}  // namespace orcsdr::audio_header

namespace {
using namespace orcsdr::pocsag;

[[noreturn]] void fail(const char* expression, int line) {
  std::fprintf(stderr, "FAIL line=%d check=%s\n", line, expression);
  std::exit(1);
}
#define CHECK(expression) do { if (!(expression)) fail(#expression, __LINE__); } while (false)

void fill_decoder_stats(Stats& stats, uint32_t uncorrectable) {
  stats = Stats{};
  stats.lock = LockState::locked;
  stats.detected_baud = 1200;
  stats.inverted = false;
  stats.fsk_deviation_hz = 4500.0f;
  stats.frequency_offset_hz = 135.0f;
  stats.batches_synced = 5;
  stats.sync_losses = 1;
  stats.codewords_total = 80;
  stats.codewords_valid = 70;
  stats.codewords_corrected = 8;
  stats.corrected_bit_count = 11;
  stats.codewords_uncorrectable = uncorrectable;
  stats.fec_history_count = Stats::kFecHistoryCapacity;
  stats.fec_history_write = 0;
  for (size_t i = 0; i < Stats::kFecHistoryCapacity; ++i)
    stats.fec_history[i] = static_cast<uint8_t>(i % 11 == 0 ? 2 : i % 5 == 0 ? 1 : 0);

  // Synthetic host-test fixture only: the production renderer receives these
  // same fields from real oversampled discriminator samples in Decoder::Stats.
  stats.eye_samples_per_symbol = 32;
  stats.eye_sample_count = Stats::kEyeSampleCapacity;
  stats.eye_sample_write = 0;
  for (size_t i = 0; i < Stats::kEyeSampleCapacity; ++i) {
    const unsigned phase = static_cast<unsigned>(i % 32);
    const bool logic_one = ((i / 32) & 1u) == 0;
    const float ripple = 0.10f * std::sin(static_cast<float>(phase) * 6.2831853f / 32.0f);
    const float sample = (logic_one ? 0.62f : -0.62f) + ripple;
    stats.eye_samples[i] = static_cast<int16_t>(sample * 32767.0f);
    stats.eye_sample_phases[i] = static_cast<uint8_t>(phase);
  }
}

Snapshot make_snapshot(uint32_t revision, uint32_t uncorrectable) {
  Snapshot snapshot{};
  snapshot.revision = revision;
  snapshot.frequency_hz = 152007500u;
  snapshot.receiving = true;
  fill_decoder_stats(snapshot.decoder_stats, uncorrectable);
  return snapshot;
}

void make_spectrum(float* levels, size_t count, float peak_db) {
  for (size_t i = 0; i < count; ++i) levels[i] = -96.0f;
  for (size_t i = count / 2 - 5; i <= count / 2 + 5; ++i)
    levels[i] = peak_db - static_cast<float>(i > count / 2 ? i - count / 2 : count / 2 - i) * 2.0f;
}

void test_signal_updates_are_partial_and_measured() {
  host_stub::reset();
  Settings settings{};
  settings.frequency_hz = 152007500u;
  settings.min_frequency_hz = 24000000u;
  settings.max_frequency_hz = 1766000000u;
  settings.vfo_frequency_hz = 152007500u;
  settings.baud_bps = 1200;
  settings.polarity_mode = 0;

  Snapshot snapshot = make_snapshot(1, 0);
  set_live_snapshot(snapshot);
  enter(settings);
  CHECK(active());
  CHECK(handle_touch(640, 680) == Action::none);  // select SIGNAL
  CHECK(view() == static_cast<uint8_t>(View::signal));

  float levels[2048];
  make_spectrum(levels, 2048, -32.0f);
  set_spectrum_snapshot(levels, 2048, 152007500u, 960000u, 1000u);
  host_stub::now_ms = 1000u;
  update();

  const int clear_baseline = host_stub::full_screen_clear_count;
  const int image_baseline = host_stub::pushed_image_count;
  const int line_baseline = host_stub::line_count;
  CHECK(host_stub::text_at(310, 438, "0"));
  CHECK(image_baseline > 0);

  snapshot = make_snapshot(2, 2);
  set_live_snapshot(snapshot);
  make_spectrum(levels, 2048, -24.0f);
  set_spectrum_snapshot(levels, 2048, 152007500u, 960000u, 1200u);
  host_stub::now_ms = 1200u;
  update();

  CHECK(host_stub::full_screen_clear_count == clear_baseline);
  CHECK(host_stub::pushed_image_count > image_baseline);  // waterfall rows advanced
  CHECK(host_stub::line_count > line_baseline);           // Symbol Lattice and spectrum refreshed
  CHECK(host_stub::text_at(310, 438, "2"));              // decoder value visibly changed

  const size_t unchanged_calls = host_stub::primitives.size();
  host_stub::now_ms = 1300u;
  update();                                                // no new snapshot or spectrum frame
  CHECK(host_stub::primitives.size() == unchanged_calls);

  const int images_before_animation = host_stub::pushed_image_count;
  host_stub::primitives.clear();
  make_spectrum(levels, 2048, -18.0f);
  set_spectrum_snapshot(levels, 2048, 152007500u, 960000u, 1400u);
  host_stub::now_ms = 1400u;
  update();                                                // repeated waterfall/spectrum tick
  CHECK(host_stub::full_screen_clear_count == clear_baseline);
  CHECK(host_stub::pushed_image_count > images_before_animation);
  // A spectrum-only tick must leave the eye, decoder values, axis and chrome alone.
  for (const auto& op : host_stub::primitives) {
    CHECK(op.kind != host_stub::Primitive::text);
    if (op.kind == host_stub::Primitive::image) CHECK(op.y >= 444 && op.y < 582);
  }

  leave();
}

void tap_frequency(const char* value) {
  (void)value;
  // Clear then enter 173.700 MHz using the actual modal touch geometry.
  (void)handle_touch(196, 129);  // dashboard tuner
  (void)handle_touch(825, 332);  // CLEAR
  (void)handle_touch(400, 332);  // 1
  (void)handle_touch(400, 460);  // 7
  (void)handle_touch(640, 332);  // 3
  (void)handle_touch(400, 524);  // .
  (void)handle_touch(400, 460);  // 7
  (void)handle_touch(520, 524);  // 0
  (void)handle_touch(520, 524);  // 0
}

void test_frequency_editor_and_home_vfo_recall() {
  host_stub::reset();
  Settings settings{};
  settings.frequency_hz = 152007500u;
  settings.min_frequency_hz = 24000000u;
  settings.max_frequency_hz = 1766000000u;
  settings.vfo_frequency_hz = 152007500u;
  Snapshot snapshot = make_snapshot(1, 0);
  set_live_snapshot(snapshot);
  enter(settings);

  tap_frequency("173.700");
  CHECK(handle_touch(825, 524) == Action::settings_changed);  // APPLY
  CHECK(orcsdr::pocsag::settings().frequency_hz == 173700000u);

  (void)handle_touch(196, 129);
  CHECK(handle_touch(825, 396) == Action::settings_changed);  // USE HOME VFO
  CHECK(orcsdr::pocsag::settings().frequency_hz == 152007500u);
  leave();
}

void test_idle_tabs_and_overlay() {
  Settings settings{};
  Snapshot s{};
  s.frequency_hz = 173700000;
  set_live_snapshot(s);
  enter(settings);
  CHECK(host_stub::text_at(106, 36, "OrcSDR"));
  CHECK(host_stub::text_at(106, 66, "POCSAG Pager Monitor"));
  CHECK(host_stub::text_at(164, 129, "173.7000 MHz"));
  host_stub::reset();
  (void)handle_touch(420, 36);  // shared header must never open the POCSAG tuner
  CHECK(host_stub::primitives.empty());
  for (int i = 0; i < 5; ++i) {
    host_stub::reset();
    (void)handle_touch(128 + 256 * i, 680);
    CHECK(host_stub::full_screen_clear_count == 0);
    CHECK(!host_stub::text_at(106, 36, "OrcSDR"));
    host_stub::reset();
    ++s.revision;
    set_live_snapshot(s);
    host_stub::now_ms += 1100;
    update();
    (void)handle_touch(128 + 256 * i, 680);
    CHECK(host_stub::primitives.empty());
  }
  (void)handle_touch(196, 129);
  host_stub::reset();
  ++s.revision;
  s.frequency_hz += 100000;
  set_live_snapshot(s);
  host_stub::now_ms += 1100;
  update();
  CHECK(host_stub::primitives.empty());
  (void)handle_touch(825, 332);
  CHECK(!host_stub::text_at(640, 150, "POCSAG FREQUENCY TUNER"));
  (void)handle_touch(825, 460);
  CHECK(host_stub::full_screen_clear_count == 0);
  host_stub::now_ms += 1100;
  update();
  CHECK(host_stub::text_at(164, 129, "173.8000 MHz"));
  leave();
}

void test_exit_and_reentry() {
  host_stub::reset();
  Settings settings{};
  settings.frequency_hz = 152007500u;
  settings.min_frequency_hz = 24000000u;
  settings.max_frequency_hz = 1766000000u;
  Snapshot snapshot = make_snapshot(1, 0);
  set_live_snapshot(snapshot);
  enter(settings);
  (void)handle_touch(640, 680);
  float levels[2048];
  make_spectrum(levels, 2048, -30.0f);
  set_spectrum_snapshot(levels, 2048, 152007500u, 960000u, 2000u);
  host_stub::now_ms = 2000u;
  update();

  leave();
  snapshot = make_snapshot(3, 1);
  set_live_snapshot(snapshot);
  enter(settings);                       // structural re-entry may repaint layout
  (void)handle_touch(640, 680);
  set_spectrum_snapshot(levels, 2048, 152007500u, 960000u, 2200u);
  host_stub::now_ms = 2200u;
  update();
  const int reentry_clear_baseline = host_stub::full_screen_clear_count;

  snapshot = make_snapshot(4, 3);
  set_live_snapshot(snapshot);
  make_spectrum(levels, 2048, -20.0f);
  set_spectrum_snapshot(levels, 2048, 152007500u, 960000u, 2400u);
  host_stub::now_ms = 2400u;
  update();
  CHECK(host_stub::full_screen_clear_count == reentry_clear_baseline);
  CHECK(host_stub::text_at(310, 438, "3"));
  leave();
}
}  // namespace

int main() {
  test_idle_tabs_and_overlay();
  test_signal_updates_are_partial_and_measured();
  test_frequency_editor_and_home_vfo_recall();
  test_exit_and_reentry();
  std::puts("PASS: POCSAG dashboard partial redraw, Symbol Lattice, spectrum/waterfall, frequency editor and VFO recall");
  return 0;
}

// Host tests for the Satellite dashboard model and touch controller (no M5GFX, ESP-IDF or radio).
// Run with tools/test-satellite.sh.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "satellite_catalog.hpp"
#include "satellite_model.hpp"
#include "satellite_ui.hpp"

using namespace orcsdr::satellite;
using orcsdr::satellite_ui::ActionKind;
using orcsdr::satellite_ui::Controller;
using orcsdr::satellite_ui::View;
namespace L = orcsdr::satellite_ui::layout;

namespace {

int g_failures = 0;
int g_checks = 0;

void check(bool condition, const char* what) {
  ++g_checks;
  if (!condition) {
    ++g_failures;
    std::printf("FAIL: %s\n", what);
  }
}

// Writes the modulo-10 checksum into column 69 of a 68-character element line.
std::string with_checksum(std::string line) {
  line.resize(68, ' ');
  int sum = 0;
  for (char c : line) sum += c >= '0' && c <= '9' ? c - '0' : c == '-' ? 1 : 0;
  return line + static_cast<char>('0' + sum % 10);
}

// Synthetic but physically plausible elements (epoch 2026-12-07 12:00 UTC). Not real ephemerides:
// the tests check the dashboard's behaviour, not where these objects really are.
const double kEpoch = 1796558400.0;  // 2026-12-07T12:00:00Z

std::string three_line_set() {
  std::string text;
  text += "ISS (ZARYA)\n";
  text += with_checksum("1 25544U 98067A   26341.50000000  .00012000  00000-0  21000-3 0  999") + "\n";
  text += with_checksum("2 25544  51.6400 200.0000 0005000  90.0000 270.0000 15.50000000400000") + "\r\n";
  text += "SO-50\n";
  text += with_checksum("1 27607U 02058C   26341.50000000  .00000500  00000-0  70000-4 0  999") + "\n";
  text += with_checksum("2 27607  64.5500  80.0000 0060000 200.0000 160.0000 14.80000000100000") + "\n";
  text += "NOT IN CATALOG\n";
  text += with_checksum("1 99990U 26001A   26341.50000000  .00000500  00000-0  70000-4 0  999") + "\n";
  text += with_checksum("2 99990  97.5000  10.0000 0010000  10.0000 350.0000 15.10000000 10000") + "\n";
  text += "CORRUPT ISS\n";
  std::string bad = with_checksum("2 25544  51.6400 200.0000 0005000  90.0000 270.0000 15.60000000400000");
  bad[68] = bad[68] == '0' ? '1' : '0';
  text += with_checksum("1 25544U 98067A   26342.50000000  .00012000  00000-0  21000-3 0  999") + "\n" + bad + "\n";
  return text;
}

const Observer kPortland{45.52, -122.68, 50.0};

void run_until_predicted(Model& model, double now) {
  for (int i = 0; i < 64 && (model.predicting() || i == 0); ++i) model.service(now, true);
}

void test_loading() {
  Model model;
  const std::string text = three_line_set();
  check(model.load_elements(text.data(), text.size(), ElementSource::test, kEpoch) == 2,
        "3LE: ISS and SO-50 joined, unknown and corrupt sets ignored");
  const int iss = match_catalog(25544, "ISS");
  check(iss >= 0 && model.sat(iss).has_elements, "ISS has elements");
  check(std::fabs(model.sat(iss).orbit.tle.mean_motion_rev_day - 15.5) < 1e-9,
        "corrupt newer ISS set rejected by checksum");
  check(model.element_source() == ElementSource::test, "element source recorded");

  // OMM CSV: alias join for an entry without a curated number, newest epoch wins.
  const char* omm =
      "OBJECT_NAME,OBJECT_ID,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,RA_OF_ASC_NODE,ARG_OF_PERICENTER,"
      "MEAN_ANOMALY,EPHEMERIS_TYPE,CLASSIFICATION_TYPE,NORAD_CAT_ID,ELEMENT_SET_NO,REV_AT_EPOCH,BSTAR,"
      "MEAN_MOTION_DOT,MEAN_MOTION_DDOT\n"
      "ASRTU-1 (AO-123),2024-149A,2026-12-07T06:00:00,15.2,.0012,97.4,40,80,280,0,U,59999,999,1,.0003,0,0\n"
      "ISS (ZARYA),1998-067A,2026-12-06T00:00:00,15.4,.0005,51.64,200,90,270,0,U,25544,999,1,.0002,0,0\n";
  check(model.load_elements(omm, std::strlen(omm), ElementSource::network, kEpoch) == 1,
        "OMM: AO-123 joined by alias; older ISS set does not replace a newer one");
  const int ao123 = match_catalog(0, "ASRTU-1");
  check(ao123 >= 0 && model.sat(ao123).has_elements, "AO-123 elements via alias");
  check(model.sat(iss).orbit.tle.mean_motion_rev_day == 15.5, "newest ISS epoch kept");
  check(model.element_source() == ElementSource::network, "source follows the latest load");
  double oldest = 0, newest = 0;
  check(model.element_age_range(&oldest, &newest), "age range available");

  check(model.load_elements("garbage\nmore garbage\n", 21, ElementSource::test, kEpoch) == 0,
        "garbage loads nothing");
  model.clear_elements();
  check(model.sats_with_elements() == 0, "clear_elements");
}

void test_import_boundaries() {
  const std::string header = "NORAD_CAT_ID,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,"
                             "RA_OF_ASC_NODE,ARG_OF_PERICENTER,MEAN_ANOMALY,BSTAR";
  const std::string row = "25544,2026-12-07T12:00:00,15,.001,51,10,20,30,0";
  Model model;
  auto load = [&](const std::string& input) {
    return model.load_elements(input.data(), input.size(), ElementSource::test, kEpoch);
  };
  check(load("\xef\xbb\xbf" + header + "\n" + row) == 1, "UTF-8 BOM before catalog ID header");
  model.clear_elements();
  check(load(header + "\r" + row) == 1, "CR-only input without final newline");
  model.clear_elements();
  check(load(header + "\n" + row + std::string(512, ' ') + "x") == 0, "oversized row rejected whole");
  check(load(header + "\n" + row + '\0' + "x") == 0, "embedded NUL cannot hide trailing data");
  check(load(header + "\n" + row + '\0' + "x\n" + row) == 1, "valid row after corruption accepted");
}

void test_predictions_and_filters() {
  Model model;
  const std::string text = three_line_set();
  model.load_elements(text.data(), text.size(), ElementSource::test, kEpoch);
  model.service(kEpoch, true);
  check(model.visible_pass_count() == 0, "no passes before an observer is set");
  model.set_observer(kPortland, true);
  run_until_predicted(model, kEpoch);
  const size_t all = model.visible_pass_count();
  check(all >= 2, "passes predicted for ISS and SO-50");
  for (size_t i = 1; i < all; ++i)
    check(model.visible_pass(i - 1).pass.aos_unix <= model.visible_pass(i).pass.aos_unix, "sorted by AOS");
  for (size_t i = 0; i < all; ++i)
    check(model.visible_pass(i).pass.max_elevation_deg >= 10.0, "default 10 deg minimum peak");

  Settings s = model.settings();
  s.category = static_cast<uint8_t>(Category::iss);
  model.set_settings(s);
  model.service(kEpoch, true);
  for (size_t i = 0; i < model.visible_pass_count(); ++i)
    check(catalog_entry(model.visible_pass(i).sat)->category == Category::iss, "category filter");
  s.category = static_cast<uint8_t>(Category::count);
  s.min_peak_deg = 0;
  model.set_settings(s);
  check(model.visible_pass_count() >= all, "lower minimum shows at least as many passes");

  // Passes leave the list once LOS has gone by.
  const double first_los = model.visible_pass(0).pass.los_unix;
  model.service(first_los + 2.0, true);
  for (size_t i = 0; i < model.visible_pass_count(); ++i)
    check(model.visible_pass(i).pass.los_unix >= first_los + 2.0, "finished passes dropped");

  // Without a valid clock nothing is predicted or tuned.
  Model idle;
  idle.load_elements(text.data(), text.size(), ElementSource::test, kEpoch);
  idle.set_observer(kPortland, true);
  for (int i = 0; i < 40; ++i) idle.service(kEpoch, false);
  check(idle.visible_pass_count() == 0 && !idle.clock_valid(), "invalid clock: no predictions");
}

void test_listen_doppler_and_arm() {
  Model model;
  const std::string text = three_line_set();
  model.load_elements(text.data(), text.size(), ElementSource::test, kEpoch);
  model.set_observer(kPortland, true);
  run_until_predicted(model, kEpoch);
  const int iss = match_catalog(25544, "ISS");
  size_t iss_pass = model.visible_pass_count();
  for (size_t i = 0; i < model.visible_pass_count(); ++i)
    if (model.visible_pass(i).sat == iss) { iss_pass = i; break; }
  check(iss_pass < model.visible_pass_count(), "an ISS pass is visible");
  if (iss_pass >= model.visible_pass_count()) return;
  const Pass pass = model.visible_pass(iss_pass).pass;

  check(model.arm_pass(iss_pass), "arm the ISS pass");
  model.service(pass.aos_unix - 120.0, true);
  check(!model.listening(), "armed pass waits before AOS");
  model.service(pass.aos_unix - 10.0, true);
  check(model.listening() && model.selected_sat() == iss, "armed pass starts listening before AOS");
  TuneRequest tune = model.take_tune_request();
  check(tune.pending && !tune.release, "tune requested at arm start");
  check(model.current_transmitter() && model.current_transmitter()->downlink_hz == 437800000u,
        "ISS primary transmitter is the 437.800 FM downlink");
  check(tune.frequency_hz > 437800000u + 5000u, "approaching: tuned above the nominal downlink");
  check(model.take_tune_request().pending == false, "take() clears the request");

  // Doppler retunes only when the error passes the channel threshold, at most once a second.
  double t = pass.aos_unix;
  int retunes = 0;
  uint32_t last = tune.frequency_hz;
  while (t < pass.los_unix - 1.0) {
    t += 0.5;
    model.service(t, true);
    const TuneRequest r = model.take_tune_request();
    if (!r.pending) continue;
    ++retunes;
    check(r.frequency_hz < last, "Doppler only decreases across a pass");
    last = r.frequency_hz;
  }
  check(retunes > 10 && retunes < 60, "Doppler retunes are rate limited and thresholded");
  check(last < 437800000u - 5000u, "receding: tuned below the nominal downlink");
  check(model.log_count() == 1 && model.log_entry(0).sat == iss, "pass log opened during the pass");

  // Feed a spectrum with a carrier at the corrected downlink: it is the logged peak.
  const uint32_t rate = 240000;
  static float levels[2048];
  for (float& l : levels) l = -100.0f;
  const double offset = model.corrected_hz() - last;
  const long bin = std::lround(offset / rate * 2048.0 + 1024.0);
  if (bin >= 0 && bin < 2048) levels[bin] = -60.0f;
  model.feed_spectrum(levels, 2048, rate, last);
  check(model.channel_level_db() > -61.0f, "channel level follows the corrected downlink");
  check(std::fabs(model.spectrum_floor_db() + 100.0f) < 1.0f, "noise floor estimate");
  check(model.log_entry(0).peak_level_db > -61.0f, "pass log keeps the peak level");
  check(model.waterfall_rows() == 1 && model.waterfall_row(0) != nullptr, "waterfall row stored");

  model.service(pass.los_unix + 6.0, true);
  check(!model.listening() && !model.armed(), "LOS stops listening and disarms");
  tune = model.take_tune_request();
  check(tune.pending && tune.release, "receiver released at LOS");

  // Doppler off: tuned to the nominal downlink.
  Settings s = model.settings();
  s.doppler = false;
  model.set_settings(s);
  model.select_sat(static_cast<uint8_t>(iss));
  model.set_listening(true);
  tune = model.take_tune_request();
  check(tune.pending && tune.frequency_hz == 437800000u, "Doppler off: nominal frequency");

  // Retired satellites never predict or tune.
  const int noaa = match_catalog(33591, "NOAA 19");
  model.select_sat(static_cast<uint8_t>(noaa));
  check(model.current_transmitter()->handling == Handling::not_receivable, "NOAA 19 not receivable");
}

void test_controller() {
  Model model;
  const std::string text = three_line_set();
  model.load_elements(text.data(), text.size(), ElementSource::test, kEpoch);
  model.set_observer(kPortland, true);
  run_until_predicted(model, kEpoch);
  Controller ui;
  ui.reset();
  check(ui.touch(100, 50, model).kind == ActionKind::none, "header taps ignored");
  for (int i = 0; i < L::kTabCount; ++i) {
    const L::Rect t = L::tab(i);
    ui.touch(t.x + t.w / 2, t.y + t.h / 2, model);
    check(ui.view() == static_cast<View>(i), "tab selects its view");
  }
  ui.select_view(View::next);
  check(ui.touch(L::kNextTrack.x + 5, L::kNextTrack.y + 5, model).kind == ActionKind::changed &&
            ui.view() == View::track,
        "NEXT -> TRACK button");

  ui.select_view(View::passes);
  const L::Rect iss_chip = L::category_chip(1 + static_cast<int>(Category::iss));
  ui.touch(iss_chip.x + 5, iss_chip.y + 5, model);
  check(model.settings().category == static_cast<uint8_t>(Category::iss), "category chip");
  const L::Rect all_chip = L::category_chip(0);
  ui.touch(all_chip.x + 5, all_chip.y + 5, model);
  check(model.settings().category == static_cast<uint8_t>(Category::count), "ALL chip");
  ui.touch(L::kWindowChip.x + 5, L::kWindowChip.y + 5, model);
  check(model.settings().window_hours == 48, "window chip cycles 24 -> 48");
  const L::Rect el0 = L::min_el_chip(0);
  ui.touch(el0.x + 5, el0.y + 5, model);
  check(model.settings().min_peak_deg == 0, "min elevation chip");
  if (model.visible_pass_count() > 1) {
    const L::Rect row = L::pass_row(1);
    ui.touch(row.x + 5, row.y + 5, model);
    check(ui.selected_pass() == 1 && model.selected_sat() == model.visible_pass(1).sat, "pass row selects");
    ui.touch(L::kDetailArm.x + 5, L::kDetailArm.y + 5, model);
    check(model.armed() && model.armed_aos() == model.visible_pass(1).pass.aos_unix, "detail ARM arms that pass");
    ui.touch(L::kDetailArm.x + 5, L::kDetailArm.y + 5, model);
    check(!model.armed(), "second tap disarms");
  }

  ui.select_view(View::receive);
  ui.touch(L::kRxListen.x + 5, L::kRxListen.y + 5, model);
  check(model.listening(), "LISTEN starts");
  ui.touch(L::kRxDoppler.x + 5, L::kRxDoppler.y + 5, model);
  check(!model.settings().doppler, "DOPPLER toggles");
  ui.touch(L::kRxListen.x + 5, L::kRxListen.y + 5, model);
  check(!model.listening() && model.take_tune_request().release, "LISTEN stops and releases");

  ui.select_view(View::data);
  check(ui.touch(L::kUpdateNet.x + 5, L::kUpdateNet.y + 5, model).kind == ActionKind::update_elements,
        "UPDATE action");
  check(ui.touch(L::kLoadSd.x + 5, L::kLoadSd.y + 5, model).kind == ActionKind::load_elements_sd,
        "LOAD SD action");
  const bool fav = model.sat(0).favourite;
  const L::Rect star = L::catalog_star(0);
  ui.touch(star.x + 5, star.y + 5, model);
  check(model.sat(0).favourite != fav, "star toggles favourite");
  check((model.settings().favourite_mask & (1u << 31)) != 0, "favourites now user-defined");
  Settings restored = model.settings();
  Model fresh;
  fresh.set_settings(restored);
  check(fresh.sat(0).favourite == model.sat(0).favourite, "favourites persist through settings");
  ui.touch(L::kCatalogDown.x + 5, L::kCatalogDown.y + 5, model);
  check(ui.catalog_offset() == static_cast<size_t>(L::kCatalogRows), "catalog pages down");
}

void test_formatting() {
  char out[32];
  format_countdown(out, sizeof(out), 65.0);
  check(std::strcmp(out, "01:05") == 0, "mm:ss countdown");
  format_countdown(out, sizeof(out), 3 * 3600 + 5);
  check(std::strcmp(out, "03:00:05") == 0, "hh:mm:ss countdown");
  format_countdown(out, sizeof(out), 90000);
  check(std::strcmp(out, "1d 01:00:00") == 0, "day countdown");
  format_countdown(out, sizeof(out), -1);
  check(std::strcmp(out, "NOW") == 0, "negative countdown");
  check(std::strcmp(compass_point(0), "N") == 0 && std::strcmp(compass_point(359), "N") == 0 &&
            std::strcmp(compass_point(225), "SW") == 0 && std::strcmp(compass_point(100), "E") == 0,
        "compass points");
  format_clock(out, sizeof(out), 3600.0 * 25 + 61, 0, true);
  check(std::strcmp(out, "01:01:01") == 0, "clock");
  format_clock(out, sizeof(out), 0.0, -480, false);
  check(std::strcmp(out, "16:00") == 0, "clock with offset");
  double lat = 0, lon = 0;
  subsolar_point(1781870400.0, &lat, &lon);  // 2026-06-21 12:00 UTC: near the June solstice
  check(lat > 23.0 && lat < 23.5 && std::fabs(lon) < 3.0, "subsolar point at solstice noon");
}

}  // namespace

int main() {
  check(Model::self_check(), "model self-check");
  check(orcsdr::satellite_ui::ui_self_check(), "layout self-check");
  test_loading();
  test_import_boundaries();
  test_predictions_and_filters();
  test_listen_doppler_and_arm();
  test_controller();
  test_formatting();
  std::printf("satellite_dashboard_tests: %d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

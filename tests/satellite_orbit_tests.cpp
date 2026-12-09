// Host tests for the portable satellite orbit core.
// Build (one line): c++ -std=c++17 -O2 -I apps/orcsdr-tab5/ui tests/satellite_orbit_tests.cpp
//   apps/orcsdr-tab5/ui/satellite_orbit.cpp -o satellite_orbit_tests
#include "satellite_orbit.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace orcsdr::satellite;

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

void check_near(double actual, double expected, double tolerance, const char* what) {
  ++g_checks;
  if (!(std::fabs(actual - expected) <= tolerance)) {
    ++g_failures;
    std::printf("FAIL: %s: got %.6f expected %.6f (tol %.6f)\n", what, actual, expected, tolerance);
  }
}

struct Vector {
  double minutes;
  double r[3];
  double v[3];
};

void check_vectors(const char* label, const Orbit& orbit, const Vector* vectors, size_t count,
                   double pos_tol_km, double vel_tol_kms) {
  for (size_t i = 0; i < count; ++i) {
    Vec3 r, v;
    const Status status = propagate(orbit, vectors[i].minutes, r, v);
    char what[96];
    std::snprintf(what, sizeof(what), "%s t=%.0f status", label, vectors[i].minutes);
    check(status == Status::ok, what);
    const double got_r[3] = {r.x, r.y, r.z};
    const double got_v[3] = {v.x, v.y, v.z};
    for (int k = 0; k < 3; ++k) {
      std::snprintf(what, sizeof(what), "%s t=%.0f r[%d]", label, vectors[i].minutes, k);
      check_near(got_r[k], vectors[i].r[k], pos_tol_km, what);
      std::snprintf(what, sizeof(what), "%s t=%.0f v[%d]", label, vectors[i].minutes, k);
      check_near(got_v[k], vectors[i].v[k], vel_tol_kms, what);
    }
  }
}

void test_reference_vectors() {
  // Spacetrack Report #3 SGP4 test case (no valid checksums in the original).
  Tle tle;
  check(parse_tle(nullptr, "1 88888U          80275.98708465  .00073094  13844-3  66816-4 0     8",
                  "2 88888  72.8435 115.9689 0086731  52.6988 110.5714 16.05824518   105", tle,
                  false) == Status::ok,
        "parse 88888");
  check(tle.norad_id == 88888, "88888 id");
  check_near(tle.bstar, 0.66816e-4, 1e-12, "88888 bstar");
  Orbit orbit;
  check(init_orbit(tle, orbit) == Status::ok, "init 88888");
  const Vector str3[] = {
      {0.0, {2328.97048951, -5995.22076416, 1719.97067261}, {2.91207230, -0.98341546, -7.09081703}},
      {360.0, {2456.10705566, -6071.93853760, 1222.89727783}, {2.67938992, -0.44829041, -7.22879231}},
      {720.0, {2567.56195068, -6112.50384522, 713.96397400}, {2.44024599, 0.09810869, -7.31995916}},
  };
  check_vectors("88888", orbit, str3, 3, 1.0, 0.001);

  // Vallado et al. (2006) verification object 00005 (eccentric near-Earth).
  check(parse_tle(nullptr, "1 00005U 58002B   00179.78495062  .00000023  00000-0  28098-4 0  4753",
                  "2 00005  34.2682 348.7242 1859667 331.7664  19.3264 10.82419157413667", tle) ==
            Status::ok,
        "parse 00005 with checksum");
  check(init_orbit(tle, orbit) == Status::ok, "init 00005");
  const Vector v00005[] = {
      {0.0, {7022.46529266, -1400.08296755, 0.03995155}, {1.893841015, 6.405893759, 4.534807250}},
      {360.0, {-7154.03120202, -3783.17682504, -3536.19412294}, {4.741887409, -4.151817765, -2.093935425}},
  };
  check_vectors("00005", orbit, v00005, 2, 0.05, 0.0001);
}

// ISS element set used for geometry and pass tests.
const char* kIss1 = "1 25544U 98067A   26341.50000000  .00012000  00000-0  21000-3 0  9990";
const char* kIss2 = "2 25544  51.6400 200.0000 0005000  90.0000 270.0000 15.50000000400000";

void test_parse_errors() {
  Tle tle;
  char bad[80];
  std::snprintf(bad, sizeof(bad), "%s", kIss1);
  bad[30] = bad[30] == '1' ? '2' : '1';
  check(parse_tle("ISS", "1 00005U 58002B   00179.78495062  .00000023  00000-0  28098-4 0  4754",
                  "2 00005  34.2682 348.7242 1859667 331.7664  19.3264 10.82419157413667", tle) ==
            Status::bad_checksum,
        "checksum mismatch rejected");
  check(parse_tle("X", "1 25544U", "2 25544", tle) == Status::bad_format, "short line rejected");
  check(parse_tle("X", kIss2, kIss1, tle, false) == Status::bad_format, "swapped lines rejected");
  check(parse_tle("0 ISS (ZARYA)   ", kIss1, kIss2, tle, false) == Status::ok, "ISS parse");
  check(std::strcmp(tle.name, "ISS (ZARYA)") == 0, "3LE name prefix stripped");
  check_near(tle.mean_motion_rev_day, 15.5, 1e-9, "ISS mean motion");

  // Geostationary object: deep space must be refused, not mis-propagated.
  check(parse_tle("GEO", "1 41866U 16071A   26341.50000000 -.00000100  00000-0  00000-0 0  9990",
                  "2 41866   0.0500 270.0000 0001000  90.0000 180.0000  1.00270000 30000", tle,
                  false) == Status::ok,
        "GEO parse");
  Orbit orbit;
  check(init_orbit(tle, orbit) == Status::deep_space, "GEO flagged deep space");
}

void test_element_boundaries() {
  OmmColumns columns;
  check(parse_omm_header("NORAD_CAT_ID,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,"
                         "RA_OF_ASC_NODE,ARG_OF_PERICENTER,MEAN_ANOMALY,BSTAR,OBJECT_NAME", columns),
        "reordered boundary fixture");
  auto decode = [&](const char* id, const char* motion, const char* inclination, const char* name) {
    char row[160];
    std::snprintf(row, sizeof(row), "%s,2024-02-29T12:00:00Z,%s,.001,%s,10,20,30,0,%s",
                  id, motion, inclination, name);
    Tle tle;
    return parse_omm_row(columns, row, tle);
  };
  check(decode("4294967295 ", "15", "180", "ISS") == Status::ok, "largest supported catalog ID");
  check(decode("4294992840", "15", "51", "ISS") == Status::bad_format, "ID cannot wrap to ISS");
  check(decode("25544 x", "15", "51", "ISS") == Status::bad_format, "ID suffix rejected");
  check(decode("25544", "nan", "51", "ISS") == Status::bad_format, "NaN motion rejected");
  check(decode("25544", "1e999", "51", "ISS") == Status::bad_format, "infinite motion rejected");
  check(decode("25544", "15", "181", "ISS") == Status::bad_format, "invalid inclination rejected");
  check(decode("25544", "15", "51", "\"ISS") == Status::bad_format, "unterminated quote rejected");
  check(decode("25544", "15", "51", "\"ISS\"x") == Status::bad_format, "suffix after quote rejected");
  check(decode("25544", "15", "51", "\"ISS \"\"A\"\"\"") == Status::ok, "escaped quotes retained");
  double epoch;
  check(!parse_iso8601_utc("2100-02-29T00:00:00", epoch), "Gregorian century rule");
  check(parse_iso8601_utc("2000-02-29T00:00:00", epoch), "leap century accepted");
  check(!parse_iso8601_utc("2026-04-31T00:00:00", epoch), "April 31 rejected");
  check(!parse_iso8601_utc("2026-01-01T-1:00:00", epoch), "negative hour rejected");
  char first[80];
  std::snprintf(first, sizeof(first), "%s", kIss1);
  std::memcpy(first + 18, "26366", 5);
  Tle tle;
  check(parse_tle("ISS", first, kIss2, tle, false) == Status::bad_format, "non-leap day 366 rejected");
  std::memcpy(first + 18, "24366", 5);
  check(parse_tle("ISS", first, kIss2, tle, false) == Status::ok, "leap day 366 accepted");
}

void test_omm() {
  OmmColumns columns;
  const char* header =
      "OBJECT_NAME,OBJECT_ID,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,RA_OF_ASC_NODE,"
      "ARG_OF_PERICENTER,MEAN_ANOMALY,EPHEMERIS_TYPE,CLASSIFICATION_TYPE,NORAD_CAT_ID,"
      "ELEMENT_SET_NO,REV_AT_EPOCH,BSTAR,MEAN_MOTION_DOT,MEAN_MOTION_DDOT";
  check(parse_omm_header(header, columns), "OMM header");
  Tle omm;
  check(parse_omm_row(columns,
                      "ISS (ZARYA),1998-067A,2026-12-07T12:00:00.000000,15.5,.0005,51.64,200,90,"
                      "270,0,U,25544,999,40000,.00021,.00012,0\r\n",
                      omm) == Status::ok,
        "OMM row");
  Tle tle;
  parse_tle("ISS", kIss1, kIss2, tle, false);
  check_near(omm.epoch_unix, tle.epoch_unix, 1e-3, "OMM epoch matches TLE epoch");
  check_near(omm.inclination_rad, tle.inclination_rad, 1e-12, "OMM inclination");
  check_near(omm.bstar, tle.bstar, 1e-12, "OMM bstar");
  check(std::strcmp(omm.name, "ISS (ZARYA)") == 0, "OMM name");

  // Nine-digit catalog numbers (post-July-2026 objects) must survive.
  check(parse_omm_row(columns,
                      "\"SO-131, TEST\",2026-200A,2026-12-01T00:00:00,15.1,.001,97.5,10,20,30,0,U,"
                      "101101,1,1,.0001,0,0",
                      omm) == Status::ok,
        "OMM quoted name with comma");
  check(omm.norad_id == 101101, "OMM nine-digit id");
  check(std::strcmp(omm.name, "SO-131, TEST") == 0, "OMM quoted name");
  check(parse_omm_row(columns, "X,Y,not-a-date,15,0,0,0,0,0,0,U,1,1,1,0,0,0", omm) ==
            Status::bad_format,
        "OMM bad epoch rejected");

  // Header in a different order still maps.
  check(parse_omm_header("NORAD_CAT_ID,BSTAR,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,"
                         "RA_OF_ASC_NODE,ARG_OF_PERICENTER,MEAN_ANOMALY",
                         columns),
        "OMM reordered header");
  check(columns.name == -1 && columns.norad == 0, "OMM reordered indices");
  check(!parse_omm_header("EPOCH,MEAN_MOTION", columns), "OMM incomplete header rejected");

  double t = 0;
  check(parse_iso8601_utc("1970-01-02T00:00:01Z", t) && t == 86401.0, "ISO epoch");
  check(!parse_iso8601_utc("2026-13-01T00:00:00", t), "ISO bad month");
}

void test_geometry_and_passes() {
  Tle tle;
  parse_tle("ISS", kIss1, kIss2, tle, false);
  Orbit orbit;
  check(init_orbit(tle, orbit) == Status::ok, "ISS init");
  const Observer portland{45.52, -122.68, 50.0};

  const double start = tle.epoch_unix;
  const Look now = look_at(orbit, portland, start);
  check(now.status == Status::ok, "ISS look status");
  check(now.altitude_km > 300.0 && now.altitude_km < 500.0, "ISS altitude plausible");
  check(std::fabs(now.sub_lat_deg) <= 51.7, "ISS sub-latitude within inclination");
  check(now.velocity_kms > 7.5 && now.velocity_kms < 7.8, "ISS orbital speed");
  check(now.footprint_radius_km > 2000.0 && now.footprint_radius_km < 2400.0, "ISS footprint");
  check(now.azimuth_deg >= 0.0 && now.azimuth_deg < 360.0, "azimuth range");

  Pass passes[12];
  const size_t count = predict_passes(orbit, portland, start, 86400.0, 0.0, 0.0, passes, 12);
  check(count >= 3 && count <= 8, "ISS has 3-8 visible passes per day at 45N");
  double previous_los = 0.0;
  for (size_t i = 0; i < count; ++i) {
    const Pass& p = passes[i];
    check(p.aos_unix < p.tca_unix && p.tca_unix < p.los_unix, "AOS < TCA < LOS");
    check(p.los_unix - p.aos_unix < 12 * 60.0, "ISS pass shorter than 12 min");
    check(p.max_elevation_deg > 0.0 && p.max_elevation_deg <= 90.0, "peak elevation range");
    check(p.aos_unix > previous_los, "passes ordered and disjoint");
    previous_los = p.los_unix;
    check_near(look_at(orbit, portland, p.aos_unix).elevation_deg, 0.0, 0.1, "AOS on horizon");
    check_near(look_at(orbit, portland, p.los_unix).elevation_deg, 0.0, 0.1, "LOS on horizon");
    // Brute force: no sample inside the pass is higher than the reported peak.
    double best = -90.0;
    for (double t = p.aos_unix; t <= p.los_unix; t += 1.0)
      best = std::fmax(best, look_at(orbit, portland, t).elevation_deg);
    check(best <= p.max_elevation_deg + 0.01, "TCA is the true maximum");

    // Doppler at 437.8 MHz: positive (approaching) before TCA, negative after.
    const Look before = look_at(orbit, portland, p.aos_unix + 5.0);
    const Look after = look_at(orbit, portland, p.los_unix - 5.0);
    const double shift_before = doppler_hz(437.8e6, before.range_rate_kms) - 437.8e6;
    const double shift_after = doppler_hz(437.8e6, after.range_rate_kms) - 437.8e6;
    check(shift_before > 5000.0 && shift_before < 11000.0, "approach Doppler +5..11 kHz");
    check(shift_after < -5000.0 && shift_after > -11000.0, "receding Doppler -5..-11 kHz");
  }

  // Brute-force cross-check: every minute above 0 deg lies inside a pass.
  size_t missed = 0;
  for (double t = start; t < start + 86400.0; t += 20.0) {
    if (look_at(orbit, portland, t).elevation_deg < 0.5) continue;
    bool covered = false;
    for (size_t i = 0; i < count; ++i)
      covered |= t >= passes[i].aos_unix - 1.0 && t <= passes[i].los_unix + 1.0;
    missed += !covered;
  }
  check(missed == 0, "no visible interval missed by the pass search");

  // Minimum peak filter only drops passes, never invents them.
  Pass high[12];
  const size_t high_count = predict_passes(orbit, portland, start, 86400.0, 0.0, 30.0, high, 12);
  check(high_count <= count, "min-peak filter subset");
  for (size_t i = 0; i < high_count; ++i) check(high[i].max_elevation_deg >= 30.0, "min-peak honoured");

  // A pass already under way is reported as in progress.
  if (count > 0) {
    const double mid = passes[0].tca_unix;
    Pass current[2];
    const size_t c = predict_passes(orbit, portland, mid, 3600.0, 0.0, 0.0, current, 2);
    check(c >= 1 && current[0].in_progress, "in-progress pass flagged");
    check(c >= 1 && std::fabs(current[0].los_unix - passes[0].los_unix) < 2.0, "in-progress LOS");
    Look track[16];
    check(sample_pass_track(orbit, portland, passes[0], track, 16) == 16, "track samples");
    check_near(track[0].elevation_deg, 0.0, 0.1, "track starts at horizon");
  }
}

void test_maidenhead_and_time() {
  double lat = 0, lon = 0;
  check(maidenhead_to_latlon("CN85", lat, lon), "CN85 parses");
  check_near(lat, 45.5, 1e-9, "CN85 lat");
  check_near(lon, -123.0, 1e-9, "CN85 lon");
  check(maidenhead_to_latlon("cn85pm", lat, lon), "6-char lowercase parses");
  char grid[8];
  latlon_to_maidenhead(45.52, -122.68, grid, sizeof(grid));
  check(std::strcmp(grid, "CN85pm") == 0, "lat/lon -> CN85pm");
  check(!maidenhead_to_latlon("ZZ99", lat, lon), "invalid field rejected");
  check(!maidenhead_to_latlon("CN8", lat, lon), "short locator rejected");

  // GMST at J2000.0 (2000-01-01 12:00 UT1) is 280.46061837 deg.
  check_near(gmst_rad(946728000.0) * 180.0 / 3.14159265358979323846, 280.46061837, 1e-6,
             "GMST at J2000");
}

}  // namespace

int main() {
  test_reference_vectors();
  test_parse_errors();
  test_omm();
  test_element_boundaries();
  test_geometry_and_passes();
  test_maidenhead_and_time();
  std::printf("satellite_orbit_tests: %d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

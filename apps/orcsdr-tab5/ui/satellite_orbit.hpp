#pragma once

// Portable satellite orbit core for the OrcSDR Satellite dashboard.
//
// Independent implementation of the near-Earth SGP4 model (Spacetrack Report
// #3 equations, WGS-72 constants, as revised by Vallado et al. 2006) plus the
// observer geometry the dashboard needs: look angles, range rate / Doppler,
// sub-satellite point, footprint, and pass prediction.
//
// No ESP-IDF, M5GFX, or heap dependencies: it builds unchanged on the host for
// tests/satellite_orbit_tests.cpp. Deep-space orbits (period >= 225 min, e.g.
// GEO/Molniya) are rejected with Status::deep_space rather than propagated
// inaccurately; every RTL-SDR-band LEO target (ISS, Meteor, CubeSats, FM
// amateur satellites) is near-Earth.

#include <cstddef>
#include <cstdint>

namespace orcsdr::satellite {

enum class Status : uint8_t {
  ok,
  bad_format,     // line length / column layout wrong
  bad_checksum,   // modulo-10 checksum mismatch
  deep_space,     // period >= 225 minutes: SDP4 not implemented
  decayed,        // propagated radius below Earth's surface
  diverged,       // eccentricity / semi-latus rectum out of range
};

const char* status_label(Status status);

constexpr size_t kNameLen = 25;

struct Tle {
  char name[kNameLen] = {};
  uint32_t norad_id = 0;
  double epoch_unix = 0.0;      // seconds since 1970-01-01 UTC
  double bstar = 0.0;           // 1/earth radii
  double inclination_rad = 0.0;
  double raan_rad = 0.0;
  double eccentricity = 0.0;
  double arg_perigee_rad = 0.0;
  double mean_anomaly_rad = 0.0;
  double mean_motion_rev_day = 0.0;
};

// Parses a two-line element set. name may be null or empty (the "0 " prefix
// of a three-line set is stripped). verify_checksum rejects corrupted lines.
Status parse_tle(const char* name, const char* line1, const char* line2, Tle& out,
                 bool verify_checksum = true);

// CelesTrak/Space-Track OMM in CSV form (FORMAT=CSV). New objects launched
// after the five-digit catalog ran out (July 2026) are only published as OMM,
// so this is the primary format; TLE remains for older files. Columns are
// located from the header row, so column order does not matter.
struct OmmColumns {
  int8_t name = -1, epoch = -1, mean_motion = -1, eccentricity = -1, inclination = -1,
         raan = -1, arg_perigee = -1, mean_anomaly = -1, norad = -1, bstar = -1;
  bool complete() const;
};
bool parse_omm_header(const char* header_line, OmmColumns& columns);
Status parse_omm_row(const OmmColumns& columns, const char* row, Tle& out);

// Parses an ISO-8601 UTC timestamp "YYYY-MM-DDTHH:MM:SS[.ffffff]" (a trailing
// Z is accepted) into unix seconds.
bool parse_iso8601_utc(const char* text, double& unix_time);

// Age of the element set at unix time now, in days (negative if from the
// future, which usually means the device clock is wrong).
double tle_age_days(const Tle& tle, double now_unix);

struct Vec3 {
  double x = 0.0, y = 0.0, z = 0.0;
};

// Precomputed SGP4 state for one element set.
struct Orbit {
  Tle tle{};
  Status init_status = Status::bad_format;
  bool simple = false;  // perigee < 220 km: truncated drag terms
  double no_unkozai = 0, a0 = 0, con41 = 0, x1mth2 = 0, x7thm1 = 0;
  double cc1 = 0, cc4 = 0, cc5 = 0, d2 = 0, d3 = 0, d4 = 0;
  double delmo = 0, eta = 0, sinmao = 0, mdot = 0, argpdot = 0, nodedot = 0;
  double omgcof = 0, xmcof = 0, nodecf = 0, t2cof = 0, t3cof = 0, t4cof = 0, t5cof = 0;
  double xlcof = 0, aycof = 0;
};

Status init_orbit(const Tle& tle, Orbit& orbit);

// TEME position (km) and velocity (km/s) at minutes since the TLE epoch.
Status propagate(const Orbit& orbit, double minutes_since_epoch, Vec3& r_km, Vec3& v_kms);

struct Observer {
  double latitude_deg = 0.0;
  double longitude_deg = 0.0;  // east positive
  double altitude_m = 0.0;
};

struct Look {
  Status status = Status::ok;
  double azimuth_deg = 0.0;     // 0 = north, clockwise
  double elevation_deg = 0.0;
  double range_km = 0.0;
  double range_rate_kms = 0.0;  // positive = receding
  double sub_lat_deg = 0.0;
  double sub_lon_deg = 0.0;     // -180..180
  double altitude_km = 0.0;
  double footprint_radius_km = 0.0;  // ground distance to the visibility horizon
  double velocity_kms = 0.0;
};

// Greenwich mean sidereal time (radians) at unix time t.
double gmst_rad(double unix_time);

Look look_at(const Orbit& orbit, const Observer& observer, double unix_time);

// Received frequency for a satellite transmitting at downlink_hz given the
// range rate (positive range rate = receding = lower frequency).
double doppler_hz(double downlink_hz, double range_rate_kms);

struct Pass {
  double aos_unix = 0.0;
  double tca_unix = 0.0;  // time of maximum elevation
  double los_unix = 0.0;
  double max_elevation_deg = 0.0;
  double aos_azimuth_deg = 0.0;
  double tca_azimuth_deg = 0.0;
  double los_azimuth_deg = 0.0;
  bool in_progress = false;  // satellite already above the horizon at start
};

// Finds up to max_passes passes that rise above horizon_deg (and whose peak
// reaches min_peak_deg) between start_unix and start_unix + window_s.
// Returns the number written. A pass already in progress at start_unix is
// reported with in_progress set and aos_unix = start_unix.
size_t predict_passes(const Orbit& orbit, const Observer& observer, double start_unix,
                      double window_s, double horizon_deg, double min_peak_deg,
                      Pass* passes, size_t max_passes);

// Samples a pass track for a polar plot: points evenly spaced from AOS to LOS.
size_t sample_pass_track(const Orbit& orbit, const Observer& observer, const Pass& pass,
                         Look* points, size_t count);

// Maidenhead locator (4 or 6 characters) <-> coordinates. Returns false on
// invalid input. The centre of the square/subsquare is returned.
bool maidenhead_to_latlon(const char* locator, double& lat_deg, double& lon_deg);
void latlon_to_maidenhead(double lat_deg, double lon_deg, char* out, size_t out_len);

}  // namespace orcsdr::satellite

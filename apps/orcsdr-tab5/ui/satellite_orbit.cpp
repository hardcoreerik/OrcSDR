#include "satellite_orbit.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orcsdr::satellite {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;
constexpr double kDeg = kPi / 180.0;

// WGS-72 gravity model, as required for consistency with published TLEs.
constexpr double kMu = 398600.8;          // km^3/s^2
constexpr double kRe = 6378.135;          // km
constexpr double kJ2 = 0.001082616;
constexpr double kJ3 = -0.00000253881;
constexpr double kJ4 = -0.00000165597;
constexpr double kJ3oJ2 = kJ3 / kJ2;
const double kXke = 60.0 / std::sqrt(kRe * kRe * kRe / kMu);  // sqrt(GM) in er^1.5/min

// WGS-84 ellipsoid for the observer and the sub-satellite point.
constexpr double kWgs84A = 6378.137;
constexpr double kWgs84F = 1.0 / 298.257223563;
constexpr double kEarthRotation = 7.292115146706979e-5;  // rad/s
constexpr double kLightKms = 299792.458;

double wrap_two_pi(double value) {
  value = std::fmod(value, kTwoPi);
  return value < 0.0 ? value + kTwoPi : value;
}

double wrap_deg_180(double value) {
  value = std::fmod(value + 180.0, 360.0);
  if (value < 0.0) value += 360.0;
  return value - 180.0;
}

// Days from 1970-01-01 to y-m-d in the proleptic Gregorian calendar.
int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

// Copies columns [first, last] (1-based, inclusive) into out.
bool column(const char* line, size_t length, int first, int last, char* out, size_t out_len) {
  const size_t width = static_cast<size_t>(last - first + 1);
  if (static_cast<size_t>(last) > length || width + 1 > out_len) return false;
  std::memcpy(out, line + first - 1, width);
  out[width] = '\0';
  return true;
}

bool parse_double(const char* text, double& value) {
  while (*text == ' ') ++text;
  if (*text == '\0') return false;
  char* end = nullptr;
  value = std::strtod(text, &end);
  while (end && *end == ' ') ++end;
  return end && *end == '\0' && std::isfinite(value);
}

bool parse_uint(const char* text, uint32_t& value) {
  while (*text == ' ') ++text;
  if (!std::isdigit(static_cast<unsigned char>(*text))) return false;
  uint32_t result = 0;
  while (std::isdigit(static_cast<unsigned char>(*text))) {
    const auto digit = static_cast<uint32_t>(*text++ - '0');
    if (result > (UINT32_MAX - digit) / 10) return false;
    result = result * 10 + digit;
  }
  while (*text == ' ') ++text;
  if (*text) return false;
  value = result;
  return true;
}

// TLE "assumed decimal point" exponential field, e.g. " 66816-4" = 0.66816e-4.
bool parse_implied(const char* text, double& value) {
  while (*text == ' ') ++text;
  double sign = 1.0;
  if (*text == '-' || *text == '+') {
    sign = *text == '-' ? -1.0 : 1.0;
    ++text;
  }
  double mantissa = 0.0, scale = 0.1;
  int digits = 0;
  while (std::isdigit(static_cast<unsigned char>(*text))) {
    mantissa += (*text - '0') * scale;
    scale *= 0.1;
    ++digits;
    ++text;
  }
  if (digits == 0) return false;
  int exponent = 0;
  if (*text == '-' || *text == '+') {
    const int exp_sign = *text == '-' ? -1 : 1;
    ++text;
    if (!std::isdigit(static_cast<unsigned char>(*text))) return false;
    exponent = exp_sign * (*text - '0');
    ++text;
  }
  while (*text == ' ') ++text;
  if (*text != '\0') return false;
  value = sign * mantissa * std::pow(10.0, exponent);
  return true;
}

size_t trimmed_length(const char* line) {
  size_t length = std::strlen(line);
  while (length && (line[length - 1] == '\r' || line[length - 1] == '\n' ||
                    line[length - 1] == ' '))
    --length;
  return length;
}

bool checksum_ok(const char* line, size_t length) {
  if (length < 69) return false;
  int sum = 0;
  for (size_t i = 0; i < 68; ++i) {
    const char c = line[i];
    if (std::isdigit(static_cast<unsigned char>(c))) sum += c - '0';
    else if (c == '-') sum += 1;
  }
  return std::isdigit(static_cast<unsigned char>(line[68])) && sum % 10 == line[68] - '0';
}

struct Ecef {
  double x, y, z;
};

Ecef observer_ecef(const Observer& observer) {
  const double lat = observer.latitude_deg * kDeg;
  const double lon = observer.longitude_deg * kDeg;
  const double h = observer.altitude_m / 1000.0;
  const double e2 = kWgs84F * (2.0 - kWgs84F);
  const double sin_lat = std::sin(lat);
  const double n = kWgs84A / std::sqrt(1.0 - e2 * sin_lat * sin_lat);
  return {(n + h) * std::cos(lat) * std::cos(lon), (n + h) * std::cos(lat) * std::sin(lon),
          (n * (1.0 - e2) + h) * sin_lat};
}

double elevation_at(const Orbit& orbit, const Observer& observer, double t) {
  const Look look = look_at(orbit, observer, t);
  return look.status == Status::ok ? look.elevation_deg : -90.0;
}

// Coarse search step: large when the satellite is far below the horizon,
// never so large that it can jump a short pass (elevation changes by at most
// ~0.2 deg/s near the horizon for the lowest LEO).
double search_step(double elevation_deg) {
  if (elevation_deg >= 0.0) return 15.0;
  double step = -elevation_deg * 4.0;
  if (step < 15.0) step = 15.0;
  if (step > 240.0) step = 240.0;
  return step;
}

// Bisects the horizon crossing between t_below and t_above to 0.5 s.
double refine_crossing(const Orbit& orbit, const Observer& observer, double horizon,
                       double t_below, double t_above) {
  for (int i = 0; i < 40 && std::fabs(t_above - t_below) > 0.5; ++i) {
    const double mid = 0.5 * (t_below + t_above);
    if (elevation_at(orbit, observer, mid) >= horizon) t_above = mid;
    else t_below = mid;
  }
  return t_above;
}

double find_peak(const Orbit& orbit, const Observer& observer, double a, double b) {
  const double ratio = 0.6180339887498949;
  double c = b - ratio * (b - a);
  double d = a + ratio * (b - a);
  double fc = elevation_at(orbit, observer, c);
  double fd = elevation_at(orbit, observer, d);
  for (int i = 0; i < 60 && (b - a) > 1.0; ++i) {
    if (fc > fd) {
      b = d;
      d = c;
      fd = fc;
      c = b - ratio * (b - a);
      fc = elevation_at(orbit, observer, c);
    } else {
      a = c;
      c = d;
      fc = fd;
      d = a + ratio * (b - a);
      fd = elevation_at(orbit, observer, d);
    }
  }
  return 0.5 * (a + b);
}

}  // namespace

const char* status_label(Status status) {
  switch (status) {
    case Status::ok: return "OK";
    case Status::bad_format: return "BAD TLE FORMAT";
    case Status::bad_checksum: return "BAD TLE CHECKSUM";
    case Status::deep_space: return "DEEP SPACE (UNSUPPORTED)";
    case Status::decayed: return "DECAYED";
    case Status::diverged: return "ORBIT DIVERGED";
  }
  return "UNKNOWN";
}

Status parse_tle(const char* name, const char* line1, const char* line2, Tle& out,
                 bool verify_checksum) {
  if (!line1 || !line2) return Status::bad_format;
  const size_t len1 = trimmed_length(line1);
  const size_t len2 = trimmed_length(line2);
  if (len1 < 68 || len2 < 68 || line1[0] != '1' || line2[0] != '2') return Status::bad_format;
  if (verify_checksum && (!checksum_ok(line1, len1) || !checksum_ok(line2, len2)))
    return Status::bad_checksum;

  Tle tle;
  char field[24];
  uint32_t id1 = 0, id2 = 0;
  if (!column(line1, len1, 3, 7, field, sizeof(field)) || !parse_uint(field, id1))
    return Status::bad_format;
  if (!column(line2, len2, 3, 7, field, sizeof(field)) || !parse_uint(field, id2) || id1 != id2)
    return Status::bad_format;
  tle.norad_id = id1;

  uint32_t year2 = 0;
  double day = 0.0;
  if (!column(line1, len1, 19, 20, field, sizeof(field)) || !parse_uint(field, year2) ||
      !column(line1, len1, 21, 32, field, sizeof(field)) || !parse_double(field, day) ||
      day < 1.0 || day >= 367.0)
    return Status::bad_format;
  const int year = static_cast<int>(year2 < 57 ? 2000 + year2 : 1900 + year2);
  if (day >= 1 + days_from_civil(year + 1, 1, 1) - days_from_civil(year, 1, 1))
    return Status::bad_format;
  tle.epoch_unix = static_cast<double>(days_from_civil(year, 1, 1)) * 86400.0 + (day - 1.0) * 86400.0;

  if (!column(line1, len1, 54, 61, field, sizeof(field)) || !parse_implied(field, tle.bstar))
    return Status::bad_format;

  double incl = 0, raan = 0, argp = 0, mean_anom = 0, motion = 0;
  if (!column(line2, len2, 9, 16, field, sizeof(field)) || !parse_double(field, incl) ||
      !column(line2, len2, 18, 25, field, sizeof(field)) || !parse_double(field, raan) ||
      !column(line2, len2, 35, 42, field, sizeof(field)) || !parse_double(field, argp) ||
      !column(line2, len2, 44, 51, field, sizeof(field)) || !parse_double(field, mean_anom) ||
      !column(line2, len2, 53, 63, field, sizeof(field)) || !parse_double(field, motion))
    return Status::bad_format;
  char ecc_text[16];
  if (!column(line2, len2, 27, 33, field, sizeof(field))) return Status::bad_format;
  for (const char* p = field; *p; ++p)
    if (!std::isdigit(static_cast<unsigned char>(*p)) && *p != ' ') return Status::bad_format;
  std::snprintf(ecc_text, sizeof(ecc_text), "0.%.7s", field);   // columns 27-33: seven implied-decimal digits
  for (char* p = ecc_text; *p; ++p)
    if (*p == ' ') *p = '0';
  tle.eccentricity = std::strtod(ecc_text, nullptr);
  if (incl < 0 || incl > 180 || motion <= 0.0 || tle.eccentricity >= 1.0) return Status::bad_format;

  tle.inclination_rad = incl * kDeg;
  tle.raan_rad = raan * kDeg;
  tle.arg_perigee_rad = argp * kDeg;
  tle.mean_anomaly_rad = mean_anom * kDeg;
  tle.mean_motion_rev_day = motion;

  if (name) {
    while (*name == ' ') ++name;
    if (name[0] == '0' && name[1] == ' ') name += 2;
    size_t n = trimmed_length(name);
    if (n >= kNameLen) n = kNameLen - 1;
    std::memcpy(tle.name, name, n);
    tle.name[n] = '\0';
  }
  if (tle.name[0] == '\0') std::snprintf(tle.name, sizeof(tle.name), "NORAD %u",
                                         static_cast<unsigned>(tle.norad_id));
  out = tle;
  return Status::ok;
}

bool parse_iso8601_utc(const char* text, double& unix_time) {
  if (!text) return false;
  while (*text == ' ' || *text == '"') ++text;
  int y = 0, mo = 0, d = 0, h = 0, mi = 0;
  double s = 0.0;
  int consumed = 0;
  if (std::sscanf(text, "%4d-%2d-%2dT%2d:%2d:%lf%n", &y, &mo, &d, &h, &mi, &s, &consumed) != 6)
    return false;
  if (y < 1957 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || !std::isfinite(s) || s < 0.0 ||
      s >= 61.0)
    return false;
  const auto date = days_from_civil(y, mo, d);
  if (date >= days_from_civil(y + (mo == 12), mo % 12 + 1, 1)) return false;
  const char* rest = text + consumed;
  if (*rest == 'Z') ++rest;
  while (*rest == ' ' || *rest == '"' || *rest == '\r' || *rest == '\n') ++rest;
  if (*rest != '\0') return false;
  unix_time = static_cast<double>(date) * 86400.0 +
              h * 3600.0 + mi * 60.0 + s;
  return true;
}

namespace {

// Splits one CSV line into at most max_fields fields in place (quotes are
// stripped; OMM CSV never embeds commas inside quoted object names in
// practice, but a quoted comma is still honoured).
size_t split_csv(char* line, char** fields, size_t max_fields) {
  size_t count = 0;
  char* p = line;
  while (count < max_fields) {
    bool quoted = *p == '"';
    if (quoted) ++p;
    fields[count++] = p;
    char* out = p;
    while (*p) {
      if (quoted && *p == '"') {
        if (p[1] == '"') {
          *out++ = '"';
          p += 2;
          continue;
        }
        quoted = false;
        ++p;
        if (*p && *p != ',' && *p != '\r' && *p != '\n') return 0;
        break;
      }
      if (!quoted && (*p == ',' || *p == '\r' || *p == '\n')) break;
      if (*p == '"') return 0;
      *out++ = *p++;
    }
    if (quoted) return 0;
    const bool more = *p == ',';
    *out = '\0';
    if (!more) break;
    ++p;
  }
  return count;
}

}  // namespace

bool OmmColumns::complete() const {
  return epoch >= 0 && mean_motion >= 0 && eccentricity >= 0 && inclination >= 0 && raan >= 0 &&
         arg_perigee >= 0 && mean_anomaly >= 0 && norad >= 0 && bstar >= 0;
}

bool parse_omm_header(const char* header_line, OmmColumns& columns) {
  columns = OmmColumns{};
  if (!header_line) return false;
  char buffer[512];
  const size_t length = std::strlen(header_line);
  if (length >= sizeof(buffer)) return false;
  std::memcpy(buffer, header_line, length + 1);
  char* fields[40];
  const size_t count = split_csv(buffer, fields, 40);
  for (size_t i = 0; i < count && i < 127; ++i) {
    const char* f = fields[i];
    const auto idx = static_cast<int8_t>(i);
    if (!std::strcmp(f, "OBJECT_NAME")) columns.name = idx;
    else if (!std::strcmp(f, "EPOCH")) columns.epoch = idx;
    else if (!std::strcmp(f, "MEAN_MOTION")) columns.mean_motion = idx;
    else if (!std::strcmp(f, "ECCENTRICITY")) columns.eccentricity = idx;
    else if (!std::strcmp(f, "INCLINATION")) columns.inclination = idx;
    else if (!std::strcmp(f, "RA_OF_ASC_NODE")) columns.raan = idx;
    else if (!std::strcmp(f, "ARG_OF_PERICENTER")) columns.arg_perigee = idx;
    else if (!std::strcmp(f, "MEAN_ANOMALY")) columns.mean_anomaly = idx;
    else if (!std::strcmp(f, "NORAD_CAT_ID")) columns.norad = idx;
    else if (!std::strcmp(f, "BSTAR")) columns.bstar = idx;
  }
  return columns.complete();
}

Status parse_omm_row(const OmmColumns& columns, const char* row, Tle& out) {
  if (!row || !columns.complete()) return Status::bad_format;
  char buffer[512];
  const size_t length = std::strlen(row);
  if (length >= sizeof(buffer)) return Status::bad_format;
  std::memcpy(buffer, row, length + 1);
  char* fields[40];
  const size_t count = split_csv(buffer, fields, 40);
  auto field = [&](int8_t index) -> const char* {
    return index >= 0 && static_cast<size_t>(index) < count ? fields[index] : nullptr;
  };
  Tle tle;
  double motion = 0, ecc = 0, incl = 0, raan = 0, argp = 0, ma = 0, bstar = 0;
  uint32_t norad = 0;
  const char* epoch = field(columns.epoch);
  if (!epoch || !parse_iso8601_utc(epoch, tle.epoch_unix)) return Status::bad_format;
  const char* values[] = {field(columns.mean_motion), field(columns.eccentricity),
                          field(columns.inclination), field(columns.raan),
                          field(columns.arg_perigee), field(columns.mean_anomaly),
                          field(columns.bstar)};
  double* targets[] = {&motion, &ecc, &incl, &raan, &argp, &ma, &bstar};
  for (size_t i = 0; i < 7; ++i)
    if (!values[i] || !parse_double(values[i], *targets[i])) return Status::bad_format;
  const char* norad_text = field(columns.norad);
  if (!norad_text || !parse_uint(norad_text, norad) || norad == 0) return Status::bad_format;
  if (incl < 0 || incl > 180 || motion <= 0.0 || ecc < 0.0 || ecc >= 1.0) return Status::bad_format;
  tle.norad_id = norad;
  tle.mean_motion_rev_day = motion;
  tle.eccentricity = ecc;
  tle.inclination_rad = incl * kDeg;
  tle.raan_rad = raan * kDeg;
  tle.arg_perigee_rad = argp * kDeg;
  tle.mean_anomaly_rad = ma * kDeg;
  tle.bstar = bstar;
  const char* name = field(columns.name);
  if (name && *name) std::snprintf(tle.name, sizeof(tle.name), "%s", name);
  else std::snprintf(tle.name, sizeof(tle.name), "NORAD %u", static_cast<unsigned>(norad));
  out = tle;
  return Status::ok;
}

double tle_age_days(const Tle& tle, double now_unix) {
  return (now_unix - tle.epoch_unix) / 86400.0;
}

Status init_orbit(const Tle& tle, Orbit& o) {
  o = Orbit{};
  o.tle = tle;
  const double x2o3 = 2.0 / 3.0;
  const double no_kozai = tle.mean_motion_rev_day * kTwoPi / 1440.0;  // rad/min
  const double ecco = tle.eccentricity;
  const double inclo = tle.inclination_rad;
  const double argpo = tle.arg_perigee_rad;
  const double bstar = tle.bstar;

  const double ss = 78.0 / kRe + 1.0;
  const double qzms2t = std::pow((120.0 - 78.0) / kRe, 4.0);

  const double eccsq = ecco * ecco;
  const double omeosq = 1.0 - eccsq;
  const double rteosq = std::sqrt(omeosq);
  const double cosio = std::cos(inclo);
  const double cosio2 = cosio * cosio;

  // Recover the original (un-Kozai) mean motion and semi-major axis.
  const double ak = std::pow(kXke / no_kozai, x2o3);
  const double d1 = 0.75 * kJ2 * (3.0 * cosio2 - 1.0) / (rteosq * omeosq);
  double del = d1 / (ak * ak);
  const double adel = ak * (1.0 - del * del - del * (1.0 / 3.0 + 134.0 * del * del / 81.0));
  del = d1 / (adel * adel);
  o.no_unkozai = no_kozai / (1.0 + del);
  o.a0 = std::pow(kXke / o.no_unkozai, x2o3);

  if (kTwoPi / o.no_unkozai >= 225.0) {
    o.init_status = Status::deep_space;
    return o.init_status;
  }

  const double sinio = std::sin(inclo);
  const double po = o.a0 * omeosq;
  const double con42 = 1.0 - 5.0 * cosio2;
  o.con41 = -con42 - cosio2 - cosio2;
  const double posq = po * po;
  const double rp = o.a0 * (1.0 - ecco);
  o.simple = rp < (220.0 / kRe + 1.0);

  double sfour = ss;
  double qzms24 = qzms2t;
  const double perige = (rp - 1.0) * kRe;
  if (perige < 156.0) {
    sfour = perige - 78.0;
    if (perige < 98.0) sfour = 20.0;
    qzms24 = std::pow((120.0 - sfour) / kRe, 4.0);
    sfour = sfour / kRe + 1.0;
  }
  const double pinvsq = 1.0 / posq;
  const double tsi = 1.0 / (o.a0 - sfour);
  o.eta = o.a0 * ecco * tsi;
  const double etasq = o.eta * o.eta;
  const double eeta = ecco * o.eta;
  const double psisq = std::fabs(1.0 - etasq);
  const double coef = qzms24 * std::pow(tsi, 4.0);
  const double coef1 = coef / std::pow(psisq, 3.5);
  const double cc2 = coef1 * o.no_unkozai *
                     (o.a0 * (1.0 + 1.5 * etasq + eeta * (4.0 + etasq)) +
                      0.375 * kJ2 * tsi / psisq * o.con41 * (8.0 + 3.0 * etasq * (8.0 + etasq)));
  o.cc1 = bstar * cc2;
  double cc3 = 0.0;
  if (ecco > 1.0e-4) cc3 = -2.0 * coef * tsi * kJ3oJ2 * o.no_unkozai * sinio / ecco;
  o.x1mth2 = 1.0 - cosio2;
  o.cc4 = 2.0 * o.no_unkozai * coef1 * o.a0 * omeosq *
          (o.eta * (2.0 + 0.5 * etasq) + ecco * (0.5 + 2.0 * etasq) -
           kJ2 * tsi / (o.a0 * psisq) *
               (-3.0 * o.con41 * (1.0 - 2.0 * eeta + etasq * (1.5 - 0.5 * eeta)) +
                0.75 * o.x1mth2 * (2.0 * etasq - eeta * (1.0 + etasq)) * std::cos(2.0 * argpo)));
  o.cc5 = 2.0 * coef1 * o.a0 * omeosq * (1.0 + 2.75 * (etasq + eeta) + eeta * etasq);

  const double cosio4 = cosio2 * cosio2;
  const double temp1 = 1.5 * kJ2 * pinvsq * o.no_unkozai;
  const double temp2 = 0.5 * temp1 * kJ2 * pinvsq;
  const double temp3 = -0.46875 * kJ4 * pinvsq * pinvsq * o.no_unkozai;
  o.mdot = o.no_unkozai + 0.5 * temp1 * rteosq * o.con41 +
           0.0625 * temp2 * rteosq * (13.0 - 78.0 * cosio2 + 137.0 * cosio4);
  o.argpdot = -0.5 * temp1 * con42 + 0.0625 * temp2 * (7.0 - 114.0 * cosio2 + 395.0 * cosio4) +
              temp3 * (3.0 - 36.0 * cosio2 + 49.0 * cosio4);
  const double xhdot1 = -temp1 * cosio;
  o.nodedot = xhdot1 + (0.5 * temp2 * (4.0 - 19.0 * cosio2) + 2.0 * temp3 * (3.0 - 7.0 * cosio2)) * cosio;
  o.omgcof = bstar * cc3 * std::cos(argpo);
  o.xmcof = ecco > 1.0e-4 ? -x2o3 * coef * bstar / eeta : 0.0;
  o.nodecf = 3.5 * omeosq * xhdot1 * o.cc1;
  o.t2cof = 1.5 * o.cc1;
  const double denom = std::fabs(cosio + 1.0) > 1.5e-12 ? (1.0 + cosio) : 1.5e-12;
  o.xlcof = -0.25 * kJ3oJ2 * sinio * (3.0 + 5.0 * cosio) / denom;
  o.aycof = -0.5 * kJ3oJ2 * sinio;
  o.delmo = std::pow(1.0 + o.eta * std::cos(tle.mean_anomaly_rad), 3.0);
  o.sinmao = std::sin(tle.mean_anomaly_rad);
  o.x7thm1 = 7.0 * cosio2 - 1.0;

  if (!o.simple) {
    const double cc1sq = o.cc1 * o.cc1;
    o.d2 = 4.0 * o.a0 * tsi * cc1sq;
    const double temp = o.d2 * tsi * o.cc1 / 3.0;
    o.d3 = (17.0 * o.a0 + sfour) * temp;
    o.d4 = 0.5 * temp * o.a0 * tsi * (221.0 * o.a0 + 31.0 * sfour) * o.cc1;
    o.t3cof = o.d2 + 2.0 * cc1sq;
    o.t4cof = 0.25 * (3.0 * o.d3 + o.cc1 * (12.0 * o.d2 + 10.0 * cc1sq));
    o.t5cof = 0.2 * (3.0 * o.d4 + 12.0 * o.cc1 * o.d3 + 6.0 * o.d2 * o.d2 +
                     15.0 * cc1sq * (2.0 * o.d2 + cc1sq));
  }
  o.init_status = Status::ok;
  return o.init_status;
}

Status propagate(const Orbit& o, double t, Vec3& r_km, Vec3& v_kms) {
  if (o.init_status != Status::ok) return o.init_status;
  const Tle& tle = o.tle;
  const double x2o3 = 2.0 / 3.0;
  const double bstar = tle.bstar;

  const double xmdf = tle.mean_anomaly_rad + o.mdot * t;
  const double argpdf = tle.arg_perigee_rad + o.argpdot * t;
  const double nodedf = tle.raan_rad + o.nodedot * t;
  double argpm = argpdf;
  double mm = xmdf;
  const double t2 = t * t;
  double nodem = nodedf + o.nodecf * t2;
  double tempa = 1.0 - o.cc1 * t;
  double tempe = bstar * o.cc4 * t;
  double templ = o.t2cof * t2;

  if (!o.simple) {
    const double delomg = o.omgcof * t;
    const double delmtemp = 1.0 + o.eta * std::cos(xmdf);
    const double delm = o.xmcof * (delmtemp * delmtemp * delmtemp - o.delmo);
    const double temp = delomg + delm;
    mm = xmdf + temp;
    argpm = argpdf - temp;
    const double t3 = t2 * t;
    const double t4 = t3 * t;
    tempa = tempa - o.d2 * t2 - o.d3 * t3 - o.d4 * t4;
    tempe = tempe + bstar * o.cc5 * (std::sin(mm) - o.sinmao);
    templ = templ + o.t3cof * t3 + t4 * (o.t4cof + t * o.t5cof);
  }

  double nm = o.no_unkozai;
  double em = tle.eccentricity;
  const double inclm = tle.inclination_rad;
  const double am = std::pow(kXke / nm, x2o3) * tempa * tempa;
  nm = kXke / std::pow(am, 1.5);
  em = em - tempe;
  if (em >= 1.0 || em < -0.001 || am < 0.95) return Status::diverged;
  if (em < 1.0e-6) em = 1.0e-6;
  mm = mm + o.no_unkozai * templ;
  double xlm = mm + argpm + nodem;

  nodem = std::fmod(nodem, kTwoPi);
  argpm = std::fmod(argpm, kTwoPi);
  xlm = std::fmod(xlm, kTwoPi);
  mm = std::fmod(xlm - argpm - nodem, kTwoPi);

  const double sinim = std::sin(inclm);
  const double cosim = std::cos(inclm);

  // Long-period periodics.
  const double ep = em;
  const double axnl = ep * std::cos(argpm);
  double temp = 1.0 / (am * (1.0 - ep * ep));
  const double aynl = ep * std::sin(argpm) + temp * o.aycof;
  const double xl = mm + argpm + nodem + temp * o.xlcof * axnl;

  // Kepler's equation.
  const double u = std::fmod(xl - nodem, kTwoPi);
  double eo1 = u;
  double tem5 = 9999.9;
  double sineo1 = 0.0, coseo1 = 0.0;
  for (int ktr = 1; std::fabs(tem5) >= 1.0e-12 && ktr <= 10; ++ktr) {
    sineo1 = std::sin(eo1);
    coseo1 = std::cos(eo1);
    tem5 = 1.0 - coseo1 * axnl - sineo1 * aynl;
    tem5 = (u - aynl * coseo1 + axnl * sineo1 - eo1) / tem5;
    if (std::fabs(tem5) >= 0.95) tem5 = tem5 > 0.0 ? 0.95 : -0.95;
    eo1 += tem5;
  }

  // Short-period periodics.
  const double ecose = axnl * coseo1 + aynl * sineo1;
  const double esine = axnl * sineo1 - aynl * coseo1;
  const double el2 = axnl * axnl + aynl * aynl;
  const double pl = am * (1.0 - el2);
  if (pl < 0.0) return Status::diverged;
  const double rl = am * (1.0 - ecose);
  const double rdotl = std::sqrt(am) * esine / rl;
  const double rvdotl = std::sqrt(pl) / rl;
  const double betal = std::sqrt(1.0 - el2);
  temp = esine / (1.0 + betal);
  const double sinu = am / rl * (sineo1 - aynl - axnl * temp);
  const double cosu = am / rl * (coseo1 - axnl + aynl * temp);
  double su = std::atan2(sinu, cosu);
  const double sin2u = (cosu + cosu) * sinu;
  const double cos2u = 1.0 - 2.0 * sinu * sinu;
  temp = 1.0 / pl;
  const double temp1 = 0.5 * kJ2 * temp;
  const double temp2 = temp1 * temp;

  const double mrt = rl * (1.0 - 1.5 * temp2 * betal * o.con41) + 0.5 * temp1 * o.x1mth2 * cos2u;
  su = su - 0.25 * temp2 * o.x7thm1 * sin2u;
  const double xnode = nodem + 1.5 * temp2 * cosim * sin2u;
  const double xinc = inclm + 1.5 * temp2 * cosim * sinim * cos2u;
  const double mvt = rdotl - nm * temp1 * o.x1mth2 * sin2u / kXke;
  const double rvdot = rvdotl + nm * temp1 * (o.x1mth2 * cos2u + 1.5 * o.con41) / kXke;

  const double sinsu = std::sin(su), cossu = std::cos(su);
  const double snod = std::sin(xnode), cnod = std::cos(xnode);
  const double sini = std::sin(xinc), cosi = std::cos(xinc);
  const double xmx = -snod * cosi;
  const double xmy = cnod * cosi;
  const double ux = xmx * sinsu + cnod * cossu;
  const double uy = xmy * sinsu + snod * cossu;
  const double uz = sini * sinsu;
  const double vx = xmx * cossu - cnod * sinsu;
  const double vy = xmy * cossu - snod * sinsu;
  const double vz = sini * cossu;

  const double mr = mrt * kRe;
  const double vkmpersec = kRe * kXke / 60.0;
  r_km = {mr * ux, mr * uy, mr * uz};
  v_kms = {(mvt * ux + rvdot * vx) * vkmpersec, (mvt * uy + rvdot * vy) * vkmpersec,
           (mvt * uz + rvdot * vz) * vkmpersec};
  return mrt < 1.0 ? Status::decayed : Status::ok;
}

double gmst_rad(double unix_time) {
  const double jd = unix_time / 86400.0 + 2440587.5;
  const double tut1 = (jd - 2451545.0) / 36525.0;
  double seconds = -6.2e-6 * tut1 * tut1 * tut1 + 0.093104 * tut1 * tut1 +
                   (876600.0 * 3600.0 + 8640184.812866) * tut1 + 67310.54841;
  return wrap_two_pi(seconds * kDeg / 240.0);
}

Look look_at(const Orbit& orbit, const Observer& observer, double unix_time) {
  Look look;
  Vec3 r, v;
  const double minutes = (unix_time - orbit.tle.epoch_unix) / 60.0;
  look.status = propagate(orbit, minutes, r, v);
  if (look.status != Status::ok) return look;

  // TEME -> Earth-fixed (polar motion and equation of equinoxes ignored:
  // both are far below what a hand-pointed antenna can resolve).
  const double g = gmst_rad(unix_time);
  const double cg = std::cos(g), sg = std::sin(g);
  const Ecef rs{cg * r.x + sg * r.y, -sg * r.x + cg * r.y, r.z};
  const Ecef vs{cg * v.x + sg * v.y + kEarthRotation * rs.y,
                -sg * v.x + cg * v.y - kEarthRotation * rs.x, v.z};

  const Ecef ro = observer_ecef(observer);
  const double rx = rs.x - ro.x, ry = rs.y - ro.y, rz = rs.z - ro.z;
  const double lat = observer.latitude_deg * kDeg;
  const double lon = observer.longitude_deg * kDeg;
  const double sl = std::sin(lat), cl = std::cos(lat), so = std::sin(lon), co = std::cos(lon);
  const double south = sl * co * rx + sl * so * ry - cl * rz;
  const double east = -so * rx + co * ry;
  const double up = cl * co * rx + cl * so * ry + sl * rz;
  const double range = std::sqrt(rx * rx + ry * ry + rz * rz);
  look.range_km = range;
  look.elevation_deg = std::asin(up / range) / kDeg;
  look.azimuth_deg = std::fmod(std::atan2(east, -south) / kDeg + 360.0, 360.0);
  look.range_rate_kms = (rx * vs.x + ry * vs.y + rz * vs.z) / range;
  look.velocity_kms = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);

  // Geodetic sub-satellite point (Bowring-style fixed-point iteration).
  const double e2 = kWgs84F * (2.0 - kWgs84F);
  const double p = std::sqrt(rs.x * rs.x + rs.y * rs.y);
  double sub_lat = std::atan2(rs.z, p * (1.0 - e2));
  double n = kWgs84A;
  for (int i = 0; i < 6; ++i) {
    const double s = std::sin(sub_lat);
    n = kWgs84A / std::sqrt(1.0 - e2 * s * s);
    sub_lat = std::atan2(rs.z + n * e2 * s, p);
  }
  const double cos_lat = std::cos(sub_lat);
  look.altitude_km = std::fabs(cos_lat) > 1e-9 ? p / cos_lat - n
                                               : std::fabs(rs.z) - n * (1.0 - e2);
  look.sub_lat_deg = sub_lat / kDeg;
  look.sub_lon_deg = wrap_deg_180(std::atan2(rs.y, rs.x) / kDeg);
  const double radius = kWgs84A;
  look.footprint_radius_km =
      look.altitude_km > 0.0 ? radius * std::acos(radius / (radius + look.altitude_km)) : 0.0;
  return look;
}

double doppler_hz(double downlink_hz, double range_rate_kms) {
  return downlink_hz * (1.0 - range_rate_kms / kLightKms);
}

size_t predict_passes(const Orbit& orbit, const Observer& observer, double start_unix,
                      double window_s, double horizon_deg, double min_peak_deg,
                      Pass* passes, size_t max_passes) {
  if (!passes || max_passes == 0 || orbit.init_status != Status::ok) return 0;
  size_t found = 0;
  const double end = start_unix + window_s;
  double t = start_unix;
  double el = elevation_at(orbit, observer, t);
  bool first = true;

  while (t < end && found < max_passes) {
    double aos = 0.0;
    bool in_progress = false;
    if (el >= horizon_deg) {
      if (!first) {
        // Should not happen: callers resume below the horizon.
        t += 15.0;
        el = elevation_at(orbit, observer, t);
        continue;
      }
      aos = t;
      in_progress = true;
    } else {
      // Walk forward until the satellite rises.
      bool rose = false;
      while (t < end) {
        const double step = search_step(el - horizon_deg);
        const double next = t + step;
        const double next_el = elevation_at(orbit, observer, next);
        if (next_el >= horizon_deg) {
          aos = refine_crossing(orbit, observer, horizon_deg, t, next);
          rose = true;
          break;
        }
        t = next;
        el = next_el;
      }
      if (!rose) break;
    }
    first = false;

    // Walk forward until it sets.
    double s = aos;
    double los = aos;
    for (int guard = 0; guard < 2400; ++guard) {
      const double next = s + 15.0;
      if (elevation_at(orbit, observer, next) < horizon_deg) {
        double below = next, above = s;
        for (int i = 0; i < 40 && below - above > 0.5; ++i) {
          const double mid = 0.5 * (above + below);
          if (elevation_at(orbit, observer, mid) >= horizon_deg) above = mid;
          else below = mid;
        }
        los = above;
        break;
      }
      s = next;
      los = s;
    }

    const double tca = find_peak(orbit, observer, aos, los);
    const Look peak = look_at(orbit, observer, tca);
    if (peak.status == Status::ok && peak.elevation_deg >= min_peak_deg) {
      Pass& pass = passes[found++];
      pass.aos_unix = aos;
      pass.tca_unix = tca;
      pass.los_unix = los;
      pass.max_elevation_deg = peak.elevation_deg;
      pass.tca_azimuth_deg = peak.azimuth_deg;
      pass.aos_azimuth_deg = look_at(orbit, observer, aos).azimuth_deg;
      pass.los_azimuth_deg = look_at(orbit, observer, los).azimuth_deg;
      pass.in_progress = in_progress;
    }
    t = los + 30.0;
    el = elevation_at(orbit, observer, t);
    while (el >= horizon_deg && t < end) {  // numerical edge: step off the pass
      t += 15.0;
      el = elevation_at(orbit, observer, t);
    }
  }
  return found;
}

size_t sample_pass_track(const Orbit& orbit, const Observer& observer, const Pass& pass,
                         Look* points, size_t count) {
  if (!points || count < 2 || pass.los_unix <= pass.aos_unix) return 0;
  const double span = pass.los_unix - pass.aos_unix;
  for (size_t i = 0; i < count; ++i)
    points[i] = look_at(orbit, observer, pass.aos_unix + span * static_cast<double>(i) /
                                                         static_cast<double>(count - 1));
  return count;
}

bool maidenhead_to_latlon(const char* locator, double& lat_deg, double& lon_deg) {
  if (!locator) return false;
  const size_t len = std::strlen(locator);
  if (len != 4 && len != 6) return false;
  const char f0 = static_cast<char>(std::toupper(static_cast<unsigned char>(locator[0])));
  const char f1 = static_cast<char>(std::toupper(static_cast<unsigned char>(locator[1])));
  if (f0 < 'A' || f0 > 'R' || f1 < 'A' || f1 > 'R') return false;
  if (!std::isdigit(static_cast<unsigned char>(locator[2])) ||
      !std::isdigit(static_cast<unsigned char>(locator[3])))
    return false;
  double lon = (f0 - 'A') * 20.0 - 180.0 + (locator[2] - '0') * 2.0;
  double lat = (f1 - 'A') * 10.0 - 90.0 + (locator[3] - '0') * 1.0;
  if (len == 6) {
    const char s0 = static_cast<char>(std::tolower(static_cast<unsigned char>(locator[4])));
    const char s1 = static_cast<char>(std::tolower(static_cast<unsigned char>(locator[5])));
    if (s0 < 'a' || s0 > 'x' || s1 < 'a' || s1 > 'x') return false;
    lon += (s0 - 'a') * (2.0 / 24.0) + 1.0 / 24.0;
    lat += (s1 - 'a') * (1.0 / 24.0) + 0.5 / 24.0;
  } else {
    lon += 1.0;
    lat += 0.5;
  }
  lat_deg = lat;
  lon_deg = lon;
  return true;
}

void latlon_to_maidenhead(double lat_deg, double lon_deg, char* out, size_t out_len) {
  if (!out || out_len < 7) {
    if (out && out_len) out[0] = '\0';
    return;
  }
  double lon = wrap_deg_180(lon_deg) + 180.0;
  double lat = lat_deg + 90.0;
  if (lat < 0.0) lat = 0.0;
  if (lat >= 180.0) lat = 179.999999;
  if (lon >= 360.0) lon = 359.999999;
  out[0] = static_cast<char>('A' + static_cast<int>(lon / 20.0));
  out[1] = static_cast<char>('A' + static_cast<int>(lat / 10.0));
  out[2] = static_cast<char>('0' + static_cast<int>(std::fmod(lon, 20.0) / 2.0));
  out[3] = static_cast<char>('0' + static_cast<int>(std::fmod(lat, 10.0)));
  out[4] = static_cast<char>('a' + static_cast<int>(std::fmod(lon, 2.0) * 12.0));
  out[5] = static_cast<char>('a' + static_cast<int>(std::fmod(lat, 1.0) * 24.0));
  out[6] = '\0';
}

}  // namespace orcsdr::satellite

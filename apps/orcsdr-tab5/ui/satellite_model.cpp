#include "satellite_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace orcsdr::satellite {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;
constexpr uint32_t kCustomFavourites = 1u << 31;  // favourite_mask holds user choices
constexpr double kLookPeriodS = 1.0;
constexpr double kPredictRefreshS = 3600.0;
constexpr double kArmLeadS = 30.0;     // start listening this long before AOS
constexpr double kRetuneMinIntervalS = 1.0;
constexpr size_t kPassesPerSat = 16;

bool starts_with(const char* text, const char* prefix) {
  return std::strncmp(text, prefix, std::strlen(prefix)) == 0;
}

bool is_tle_line(const char* line, char which) {
  return line[0] == which && line[1] == ' ' && std::strlen(line) >= 68;
}

}  // namespace

static_assert(kMaxSats >= 19, "kMaxSats must hold the whole curated catalog");

const char* element_source_label(ElementSource source) {
  switch (source) {
    case ElementSource::sd_card: return "SD CARD";
    case ElementSource::network: return "CELESTRAK";
    case ElementSource::test: return "TEST DATA";
    default: return "NONE";
  }
}

Model::Model() {
  sat_count_ = std::min(catalog_count(), kMaxSats);
  for (size_t i = 0; i < sat_count_; ++i) sats_[i].favourite = catalog_entry(i)->default_favourite;
  predict_cursor_ = sat_count_;
}

void Model::set_observer(const Observer& observer, bool valid) {
  const bool changed = valid != observer_valid_ || observer.latitude_deg != observer_.latitude_deg ||
                       observer.longitude_deg != observer_.longitude_deg ||
                       observer.altitude_m != observer_.altitude_m;
  observer_ = observer;
  observer_valid_ = valid;
  if (!changed) return;
  pass_count_ = 0;
  visible_count_ = 0;
  track_sat_ = ground_sat_ = 0xff;
  restart_predictions();
  bump();
}

void Model::set_settings(const Settings& settings) {
  const bool window_changed = settings.window_hours != settings_.window_hours;
  settings_ = settings;
  if (settings_.window_hours != 12 && settings_.window_hours != 24 && settings_.window_hours != 48)
    settings_.window_hours = 24;
  if (settings_.category > static_cast<uint8_t>(Category::count))
    settings_.category = static_cast<uint8_t>(Category::count);
  for (size_t i = 0; i < sat_count_; ++i)
    sats_[i].favourite = (settings_.favourite_mask & kCustomFavourites)
                             ? (settings_.favourite_mask >> i) & 1u
                             : catalog_entry(i)->default_favourite;
  if (window_changed) restart_predictions();
  rebuild_visible();
  if (!settings_.doppler && listening_) tuned_hz_ = 0;  // retune to the nominal downlink
  bump();
}

size_t Model::load_elements(const char* text, size_t length, ElementSource source, double now_unix) {
  if (!text || length == 0) return 0;
  bool gained[kMaxSats] = {};
  OmmColumns omm;
  bool is_omm = false;
  bool header_seen = false;
  char name[64] = "";
  char line1[128] = "";
  bool have_line1 = false;
  char line[512];

  size_t pos = length >= 3 && std::memcmp(text, "\xef\xbb\xbf", 3) == 0 ? 3 : 0;
  while (pos < length) {
    size_t end = pos;
    while (end < length && text[end] != '\n' && text[end] != '\r') ++end;
    const char* start = text + pos;
    size_t n = end - pos;
    pos = end;
    while (pos < length && (text[pos] == '\r' || text[pos] == '\n')) ++pos;
    if (n >= sizeof(line) || std::memchr(start, '\0', n)) {
      have_line1 = false;
      name[0] = '\0';
      continue;
    }
    std::memcpy(line, start, n);
    line[n] = '\0';
    while (n && (line[n - 1] == '\r' || line[n - 1] == ' ')) line[--n] = '\0';
    if (n == 0) continue;

    if (!header_seen) {
      header_seen = true;
      if (starts_with(line, "OBJECT_NAME") || std::strstr(line, "MEAN_MOTION") != nullptr) {
        is_omm = parse_omm_header(line, omm);
        if (!is_omm) return 0;  // a CSV whose columns we cannot map
        continue;
      }
    }

    Tle tle;
    bool parsed = false;
    if (is_omm) {
      parsed = parse_omm_row(omm, line, tle) == Status::ok;
    } else if (is_tle_line(line, '1')) {
      std::snprintf(line1, sizeof(line1), "%.*s", static_cast<int>(sizeof(line1) - 1), line);
      have_line1 = true;
      continue;
    } else if (is_tle_line(line, '2') && have_line1) {
      parsed = parse_tle(name, line1, line, tle) == Status::ok;
      have_line1 = false;
      name[0] = '\0';
    } else {
      std::snprintf(name, sizeof(name), "%.*s", static_cast<int>(sizeof(name) - 1), line);
      have_line1 = false;
      continue;
    }
    if (!parsed) continue;

    const int index = match_catalog(tle.norad_id, tle.name);
    if (index < 0 || static_cast<size_t>(index) >= sat_count_) continue;
    SatState& sat = sats_[index];
    if (sat.has_elements && sat.orbit.tle.epoch_unix >= tle.epoch_unix) continue;
    Orbit orbit;
    if (init_orbit(tle, orbit) != Status::ok) continue;
    sat.orbit = orbit;
    sat.has_elements = true;
    gained[index] = true;
  }

  size_t count = 0;
  for (bool g : gained) count += g;
  if (count) {
    element_source_ = source;
    element_loaded_at_ = now_unix;
    for (size_t i = 0; i < sat_count_; ++i)
      if (gained[i] && track_sat_ == i) track_sat_ = 0xff;
    ground_sat_ = 0xff;
    restart_predictions();
    bump();
  }
  return count;
}

void Model::clear_elements() {
  for (size_t i = 0; i < sat_count_; ++i) sats_[i].has_elements = false;
  pass_count_ = visible_count_ = 0;
  element_source_ = ElementSource::none;
  track_count_ = ground_count_ = 0;
  track_sat_ = ground_sat_ = 0xff;
  bump();
}

void Model::restart_predictions() {
  predict_cursor_ = 0;
  predict_start_ = now_;
}

void Model::predict_one(uint8_t index) {
  // Replace this satellite's passes in place, so the list never empties
  // while an hourly refresh walks the catalog.
  size_t keep = 0;
  for (size_t i = 0; i < pass_count_; ++i)
    if (passes_[i].sat != index) passes_[keep++] = passes_[i];
  pass_count_ = keep;

  const SatState& sat = sats_[index];
  const CatalogEntry* entry = catalog_entry(index);
  if (!sat.has_elements || !observer_valid_ || !entry || entry->liveness == Liveness::decommissioned)
    return;
  Pass found[kPassesPerSat];
  const size_t n = predict_passes(sat.orbit, observer_, now_, settings_.window_hours * 3600.0, 0.0,
                                  0.0, found, kPassesPerSat);
  for (size_t k = 0; k < n; ++k) {
    PassItem item{index, found[k]};
    if (pass_count_ == kMaxPasses) {
      // Full: keep the earliest passes.
      if (passes_[kMaxPasses - 1].pass.aos_unix <= item.pass.aos_unix) continue;
      --pass_count_;
    }
    size_t at = pass_count_++;
    while (at > 0 && passes_[at - 1].pass.aos_unix > item.pass.aos_unix) {
      passes_[at] = passes_[at - 1];
      --at;
    }
    passes_[at] = item;
  }
}

bool Model::sat_matches_filters(uint8_t index) const {
  const CatalogEntry* entry = catalog_entry(index);
  if (!entry || entry->liveness == Liveness::decommissioned) return false;
  const Transmitter* tx = primary_transmitter(*entry);
  if (!tx || tx->handling == Handling::not_receivable) return false;
  if (settings_.category != static_cast<uint8_t>(Category::count) &&
      static_cast<uint8_t>(entry->category) != settings_.category)
    return false;
  return !settings_.favourites_only || sats_[index].favourite;
}

void Model::rebuild_visible() {
  visible_count_ = 0;
  for (size_t i = 0; i < pass_count_; ++i) {
    const PassItem& item = passes_[i];
    if (item.pass.los_unix < now_) continue;
    if (item.pass.max_elevation_deg < settings_.min_peak_deg) continue;
    if (!sat_matches_filters(item.sat)) continue;
    visible_[visible_count_++] = static_cast<uint16_t>(i);
  }
}

PassPhase Model::phase(const Pass& pass) const {
  if (now_ < pass.aos_unix) return PassPhase::upcoming;
  if (now_ <= pass.los_unix) return PassPhase::in_progress;
  return PassPhase::finished;
}

int Model::next_pass_index() const { return visible_count_ ? 0 : -1; }

size_t Model::sats_with_elements() const {
  size_t n = 0;
  for (size_t i = 0; i < sat_count_; ++i) n += sats_[i].has_elements;
  return n;
}

bool Model::element_age_range(double* oldest_days, double* newest_days) const {
  bool any = false;
  double oldest = 0.0, newest = 0.0;
  for (size_t i = 0; i < sat_count_; ++i) {
    if (!sats_[i].has_elements) continue;
    const double age = tle_age_days(sats_[i].orbit.tle, now_);
    if (!any || age > oldest) oldest = age;
    if (!any || age < newest) newest = age;
    any = true;
  }
  if (any) {
    if (oldest_days) *oldest_days = oldest;
    if (newest_days) *newest_days = newest;
  }
  return any;
}

double Model::element_age_days(uint8_t index) const {
  return index < sat_count_ && sats_[index].has_elements ? tle_age_days(sats_[index].orbit.tle, now_)
                                                          : -1.0;
}

const Transmitter* Model::current_transmitter() const {
  const CatalogEntry* entry = catalog_entry(selected_);
  if (!entry || entry->transmitter_count == 0) return nullptr;
  const uint8_t i = transmitter_ < entry->transmitter_count ? transmitter_ : 0;
  return &entry->transmitters[i];
}

bool Model::selected_pass(Pass* out) const {
  for (size_t i = 0; i < pass_count_; ++i) {
    const PassItem& item = passes_[i];
    if (item.sat != selected_ || item.pass.los_unix < now_) continue;
    if (out) *out = item.pass;
    return true;
  }
  return false;
}

double Model::doppler_shift_hz() const {
  const Transmitter* tx = current_transmitter();
  const SatState& sat = sats_[selected_];
  if (!tx || !sat.has_elements || sat.now.status != Status::ok) return 0.0;
  return doppler_hz(tx->downlink_hz, sat.now.range_rate_kms) - tx->downlink_hz;
}

double Model::corrected_hz() const {
  const Transmitter* tx = current_transmitter();
  return tx ? tx->downlink_hz + doppler_shift_hz() : 0.0;
}

void Model::select_sat(uint8_t index) {
  if (index >= sat_count_) return;
  if (index != selected_) {
    selected_ = index;
    const CatalogEntry* entry = catalog_entry(index);
    const Transmitter* primary = entry ? primary_transmitter(*entry) : nullptr;
    transmitter_ = primary ? static_cast<uint8_t>(primary - entry->transmitters) : 0;
    if (listening_) tuned_hz_ = 0;
    refresh_selected_geometry(true);
  }
  selection_user_ = true;
  bump();
}

void Model::select_transmitter(uint8_t index) {
  const CatalogEntry* entry = catalog_entry(selected_);
  if (!entry || index >= entry->transmitter_count) return;
  transmitter_ = index;
  if (listening_) tuned_hz_ = 0;
  bump();
}

void Model::set_listening(bool on) {
  if (on == listening_) return;
  listening_ = on;
  tuned_hz_ = 0;
  last_tune_at_ = -1e18;
  if (on) {
    update_doppler();
  } else {
    request_ = TuneRequest{true, true, 0, 0};
    if (log_open_) finish_log();
  }
  bump();
}

void Model::toggle_favourite(uint8_t index) {
  if (index >= sat_count_) return;
  sats_[index].favourite = !sats_[index].favourite;
  uint32_t mask = kCustomFavourites;
  for (size_t i = 0; i < sat_count_; ++i)
    if (sats_[i].favourite) mask |= 1u << i;
  settings_.favourite_mask = mask;
  rebuild_visible();
  bump();
}

bool Model::arm_pass(size_t index) {
  if (index >= visible_count_) return false;
  const PassItem& item = visible_pass(index);
  armed_ = true;
  armed_started_ = false;
  armed_sat_ = item.sat;
  armed_aos_ = item.pass.aos_unix;
  armed_los_ = item.pass.los_unix;
  bump();
  return true;
}

void Model::disarm() {
  if (!armed_) return;
  armed_ = false;
  if (armed_started_) set_listening(false);
  armed_started_ = false;
  bump();
}

TuneRequest Model::take_tune_request() {
  const TuneRequest request = request_;
  request_ = TuneRequest{};
  return request;
}

void Model::refresh_selected_geometry(bool force) {
  const SatState& sat = sats_[selected_];
  if (!sat.has_elements || !observer_valid_ || !clock_valid_) {
    track_count_ = ground_count_ = 0;
    return;
  }
  Pass pass;
  if (selected_pass(&pass)) {
    if (force || track_sat_ != selected_ || track_pass_aos_ != pass.aos_unix) {
      track_count_ = sample_pass_track(sat.orbit, observer_, pass, track_, kTrackPoints);
      track_sat_ = selected_;
      track_pass_aos_ = pass.aos_unix;
    }
  } else {
    track_count_ = 0;
    track_sat_ = 0xff;
  }
  if (force || ground_sat_ != selected_ || now_ - ground_at_ >= 60.0) {
    for (size_t i = 0; i < kGroundPoints; ++i)
      ground_[i] = look_at(sat.orbit, observer_, now_ + (static_cast<double>(i) - 20.0) * 60.0);
    ground_count_ = kGroundPoints;
    ground_sat_ = selected_;
    ground_at_ = now_;
  }
}

void Model::update_doppler() {
  if (!listening_) return;
  const Transmitter* tx = current_transmitter();
  if (!tx) return;
  const bool track = settings_.doppler && tx->doppler == DopplerPolicy::track &&
                     sats_[selected_].has_elements && sats_[selected_].now.status == Status::ok;
  const double target_exact = track ? corrected_hz() : static_cast<double>(tx->downlink_hz);
  const uint32_t target = static_cast<uint32_t>(std::lround(target_exact / 10.0) * 10);
  const uint32_t threshold = tx->bandwidth_hz >= 10000 ? 500u : 50u;
  const uint32_t error = target > tuned_hz_ ? target - tuned_hz_ : tuned_hz_ - target;
  if (tuned_hz_ != 0 && (error < threshold || now_ - last_tune_at_ < kRetuneMinIntervalS)) return;
  request_ = TuneRequest{true, false, target, tx->bandwidth_hz};
  tuned_hz_ = target;
  last_tune_at_ = now_;
}

void Model::begin_log(uint8_t index, const Pass& pass) {
  LogEntry& entry = log_[log_head_];
  entry = LogEntry{};
  entry.sat = index;
  entry.transmitter = transmitter_;
  entry.aos_unix = pass.aos_unix;
  entry.los_unix = pass.los_unix;
  entry.max_elevation_deg = static_cast<float>(pass.max_elevation_deg);
  entry.listened = true;
  log_head_ = (log_head_ + 1) % kLogCapacity;
  if (log_count_ < kLogCapacity) ++log_count_;
  log_open_ = true;
}

void Model::finish_log() { log_open_ = false; }

const LogEntry& Model::log_entry(size_t newest_first) const {
  const size_t i = (log_head_ + kLogCapacity - 1 - (newest_first % kLogCapacity)) % kLogCapacity;
  return log_[i];
}

void Model::update_automation() {
  if (armed_) {
    if (!armed_started_ && now_ >= armed_aos_ - kArmLeadS && now_ <= armed_los_) {
      selected_ = armed_sat_;
      selection_user_ = true;
      const CatalogEntry* entry = catalog_entry(armed_sat_);
      const Transmitter* primary = entry ? primary_transmitter(*entry) : nullptr;
      transmitter_ = primary ? static_cast<uint8_t>(primary - entry->transmitters) : 0;
      refresh_selected_geometry(true);
      armed_started_ = true;
      set_listening(true);
      bump();
    } else if (now_ > armed_los_ + 5.0) {
      const bool started = armed_started_;
      armed_ = false;
      armed_started_ = false;
      if (started) set_listening(false);
      bump();
    }
  }
  Pass pass;
  const bool in_pass = listening_ && selected_pass(&pass) && phase(pass) == PassPhase::in_progress;
  if (in_pass) {
    const LogEntry& last = log_entry(0);
    if (!log_open_ || last.sat != selected_ || last.aos_unix != pass.aos_unix) {
      if (log_open_) finish_log();
      begin_log(selected_, pass);
      bump();
    }
  } else if (log_open_) {
    finish_log();
    bump();
  }
}

bool Model::service(double now_unix, bool clock_valid) {
  const uint32_t before = revision_;
  now_ = now_unix;
  if (clock_valid != clock_valid_) {
    clock_valid_ = clock_valid;
    if (clock_valid) restart_predictions();
    bump();
  }
  if (!clock_valid_) return revision_ != before;

  if (predict_cursor_ >= sat_count_ && now_ - predict_start_ >= kPredictRefreshS) restart_predictions();
  if (predict_cursor_ < sat_count_) {
    predict_one(static_cast<uint8_t>(predict_cursor_++));
    rebuild_visible();
    bump();
  }

  if (now_ - last_look_ >= kLookPeriodS || now_ < last_look_) {
    last_look_ = now_;
    for (size_t i = 0; i < sat_count_; ++i)
      if (sats_[i].has_elements && observer_valid_) sats_[i].now = look_at(sats_[i].orbit, observer_, now_);
    rebuild_visible();
    if (!selection_user_ && visible_count_) {
      const uint8_t next = visible_pass(0).sat;
      if (next != selected_) {
        selected_ = next;
        const CatalogEntry* entry = catalog_entry(next);
        const Transmitter* primary = entry ? primary_transmitter(*entry) : nullptr;
        transmitter_ = primary ? static_cast<uint8_t>(primary - entry->transmitters) : 0;
      }
    }
    refresh_selected_geometry(false);
    bump();
  }
  update_automation();
  update_doppler();
  return revision_ != before;
}

void Model::feed_spectrum(const float* levels_db, size_t bins, uint32_t sample_rate_sps,
                          uint32_t tuned_center_hz) {
  if (!levels_db || bins < kSpectrumBins || sample_rate_sps == 0) return;
  const size_t group = bins / kSpectrumBins;
  for (size_t i = 0; i < kSpectrumBins; ++i) {
    float peak = levels_db[i * group];
    for (size_t k = 1; k < group; ++k) peak = std::max(peak, levels_db[i * group + k]);
    spectrum_[i] = std::isfinite(peak) ? peak : -200.0f;
  }
  spectrum_span_hz_ = sample_rate_sps;
  spectrum_center_hz_ = tuned_center_hz;

  float sorted[kSpectrumBins];
  std::memcpy(sorted, spectrum_, sizeof(sorted));
  std::nth_element(sorted, sorted + kSpectrumBins / 5, sorted + kSpectrumBins);
  floor_db_ = sorted[kSpectrumBins / 5];

  // In-channel level around the Doppler-corrected downlink.
  channel_db_ = -200.0f;
  const Transmitter* tx = current_transmitter();
  if (tx) {
    const double offset = corrected_hz() - static_cast<double>(tuned_center_hz);
    const double hz_per_bin = static_cast<double>(sample_rate_sps) / kSpectrumBins;
    const double half = std::max(static_cast<double>(tx->bandwidth_hz) / 2.0, hz_per_bin);
    const long first = std::lround((offset - half) / hz_per_bin + kSpectrumBins / 2.0);
    const long last = std::lround((offset + half) / hz_per_bin + kSpectrumBins / 2.0);
    for (long b = std::max(0L, first); b <= std::min<long>(kSpectrumBins - 1, last); ++b)
      channel_db_ = std::max(channel_db_, spectrum_[b]);
  }
  if (log_open_) {
    LogEntry& entry = log_[(log_head_ + kLogCapacity - 1) % kLogCapacity];
    if (channel_db_ > entry.peak_level_db) {
      entry.peak_level_db = channel_db_;
      entry.noise_db = floor_db_;
    }
  }

  uint8_t* row = waterfall_[waterfall_head_];
  for (size_t i = 0; i < kSpectrumBins; ++i) {
    const float scaled = (spectrum_[i] - floor_db_ + 3.0f) * (255.0f / 40.0f);
    row[i] = static_cast<uint8_t>(std::clamp(scaled, 0.0f, 255.0f));
  }
  waterfall_head_ = (waterfall_head_ + 1) % kWaterfallRows;
  if (waterfall_filled_ < kWaterfallRows) ++waterfall_filled_;
  ++spectrum_revision_;
}

const uint8_t* Model::waterfall_row(size_t age) const {
  if (age >= waterfall_filled_) return nullptr;
  return waterfall_[(waterfall_head_ + kWaterfallRows - 1 - age) % kWaterfallRows];
}

bool Model::self_check() {
  return catalog_self_check() && catalog_count() <= kMaxSats;
}

const char* compass_point(double azimuth_deg) {
  static constexpr const char* kPoints[] = {"N",  "NNE", "NE", "ENE", "E",  "ESE", "SE", "SSE",
                                            "S",  "SSW", "SW", "WSW", "W",  "WNW", "NW", "NNW"};
  double a = std::fmod(azimuth_deg, 360.0);
  if (a < 0.0) a += 360.0;
  return kPoints[static_cast<int>((a + 11.25) / 22.5) % 16];
}

void format_countdown(char* out, size_t size, double seconds) {
  if (!out || size == 0) return;
  if (seconds < 0.0) {
    std::snprintf(out, size, "NOW");
    return;
  }
  const long total = static_cast<long>(seconds);
  const long d = total / 86400, h = (total / 3600) % 24, m = (total / 60) % 60, s = total % 60;
  if (d > 0) std::snprintf(out, size, "%ldd %02ld:%02ld:%02ld", d, h, m, s);
  else if (h > 0) std::snprintf(out, size, "%02ld:%02ld:%02ld", h, m, s);
  else std::snprintf(out, size, "%02ld:%02ld", m, s);
}

void format_clock(char* out, size_t size, double unix_time, int32_t offset_minutes, bool seconds) {
  if (!out || size == 0) return;
  long t = static_cast<long>(std::floor(unix_time)) + offset_minutes * 60L;
  t %= 86400;
  if (t < 0) t += 86400;
  if (seconds) std::snprintf(out, size, "%02ld:%02ld:%02ld", t / 3600, (t / 60) % 60, t % 60);
  else std::snprintf(out, size, "%02ld:%02ld", t / 3600, (t / 60) % 60);
}

void subsolar_point(double unix_time, double* lat_deg, double* lon_deg) {
  const double n = unix_time / 86400.0 + 2440587.5 - 2451545.0;
  const double l = std::fmod(280.460 + 0.9856474 * n, 360.0);
  const double g = std::fmod(357.528 + 0.9856003 * n, 360.0) * kDeg;
  const double lambda = (l + 1.915 * std::sin(g) + 0.020 * std::sin(2.0 * g)) * kDeg;
  const double eps = (23.439 - 0.0000004 * n) * kDeg;
  const double decl = std::asin(std::sin(eps) * std::sin(lambda));
  const double ra = std::atan2(std::cos(eps) * std::sin(lambda), std::cos(lambda));
  double lon = (ra - gmst_rad(unix_time)) / kDeg;
  lon = std::fmod(lon + 540.0, 360.0) - 180.0;
  if (lat_deg) *lat_deg = decl / kDeg;
  if (lon_deg) *lon_deg = lon;
}

}  // namespace orcsdr::satellite

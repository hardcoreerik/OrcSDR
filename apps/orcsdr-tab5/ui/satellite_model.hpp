#pragma once

// Satellite dashboard model. Pure C++ (no M5GFX, ESP-IDF or Arduino) so every
// behaviour the screens show is host-tested in tests/satellite_dashboard_tests.cpp.
//
// The model joins loaded orbital elements to the curated catalog, predicts
// passes incrementally (one satellite per service() call, so the UI task never
// stalls), keeps the selected satellite's live geometry, decides Doppler
// retunes, runs the "arm this pass" automation and keeps a session pass log.
// It never touches the radio: it only publishes requests that satellite_app
// hands to main.cpp's receiver owner.

#include <cstddef>
#include <cstdint>

#include "satellite_catalog.hpp"
#include "satellite_orbit.hpp"

namespace orcsdr::satellite {

constexpr size_t kMaxSats = 24;           // >= catalog_count(); asserted in the .cpp
constexpr size_t kMaxPasses = 64;
constexpr size_t kTrackPoints = 48;       // polar-plot samples for one pass
constexpr size_t kGroundPoints = 121;     // -20 .. +100 min, 1 min apart
constexpr size_t kSpectrumBins = 512;     // display resolution of the RF trace
constexpr size_t kWaterfallRows = 96;
constexpr size_t kLogCapacity = 16;

enum class ElementSource : uint8_t { none, sd_card, network, test };
const char* element_source_label(ElementSource source);

struct Settings {
  uint8_t min_peak_deg = 10;     // passes peaking lower are hidden
  uint8_t window_hours = 24;     // 12 / 24 / 48
  uint8_t category = static_cast<uint8_t>(Category::count);  // count = all
  bool favourites_only = false;
  bool doppler = true;           // automatic Doppler retune while listening
  uint32_t favourite_mask = 0;   // bit i = catalog entry i; 0 = catalog defaults
};

struct SatState {
  bool has_elements = false;
  Orbit orbit{};
  Look now{};                    // refreshed every service tick
  bool favourite = false;
};

struct PassItem {
  uint8_t sat = 0;               // catalog index
  Pass pass{};
};

enum class PassPhase : uint8_t { upcoming, in_progress, finished };

struct TuneRequest {
  bool pending = false;
  bool release = false;          // stop listening and give the receiver back
  uint32_t frequency_hz = 0;
  uint32_t bandwidth_hz = 0;
};

struct LogEntry {
  uint8_t sat = 0;
  uint8_t transmitter = 0;
  double aos_unix = 0.0;
  double los_unix = 0.0;
  float max_elevation_deg = 0.0f;
  float peak_level_db = -200.0f;   // strongest in-channel level heard
  float noise_db = -200.0f;        // median trace level at the time of the peak
  bool listened = false;           // the receiver was on this satellite
};

class Model {
 public:
  Model();

  // ---- inputs
  void set_observer(const Observer& observer, bool valid);
  void set_settings(const Settings& settings);
  // Loads OMM CSV (header row first) or two/three-line element text. Only
  // catalog satellites are kept; for a satellite present more than once the
  // newest epoch wins. Returns how many catalog satellites gained elements.
  size_t load_elements(const char* text, size_t length, ElementSource source, double now_unix);
  void clear_elements();
  // Spectrum frame from the receiver (dB levels over the full stream).
  void feed_spectrum(const float* levels_db, size_t bins, uint32_t sample_rate_sps,
                     uint32_t tuned_center_hz);

  // ---- clock: advances predictions, live geometry, Doppler and automation.
  // Returns true when something visible changed.
  bool service(double now_unix, bool clock_valid);

  // ---- user intents
  void select_sat(uint8_t sat);
  void select_transmitter(uint8_t index);
  void set_listening(bool on);
  void toggle_favourite(uint8_t sat);
  bool arm_pass(size_t pass_index);   // index into visible passes
  void disarm();

  // ---- radio hand-off: take() clears the pending request.
  TuneRequest take_tune_request();

  // ---- outputs for the renderer
  const Settings& settings() const { return settings_; }
  bool observer_valid() const { return observer_valid_; }
  const Observer& observer() const { return observer_; }
  bool clock_valid() const { return clock_valid_; }
  double now() const { return now_; }
  uint32_t revision() const { return revision_; }

  size_t sat_count() const { return sat_count_; }
  const SatState& sat(size_t index) const { return sats_[index]; }
  size_t sats_with_elements() const;
  ElementSource element_source() const { return element_source_; }
  double element_loaded_at() const { return element_loaded_at_; }
  bool element_age_range(double* oldest_days, double* newest_days) const;
  double element_age_days(uint8_t sat) const;

  // Passes that match the filters, earliest AOS first, LOS still in the future.
  size_t visible_pass_count() const { return visible_count_; }
  const PassItem& visible_pass(size_t index) const { return passes_[visible_[index]]; }
  PassPhase phase(const Pass& pass) const;
  bool predicting() const { return predict_cursor_ < sat_count_; }
  // Index of the next pass worth showing on the NEXT page (in progress first), or -1.
  int next_pass_index() const;

  uint8_t selected_sat() const { return selected_; }
  uint8_t selected_transmitter() const { return transmitter_; }
  const Transmitter* current_transmitter() const;
  // Selected satellite's current or next pass (valid() false when none).
  bool selected_pass(Pass* out) const;
  size_t track_count() const { return track_count_; }
  const Look& track_point(size_t i) const { return track_[i]; }
  size_t ground_count() const { return ground_count_; }
  const Look& ground_point(size_t i) const { return ground_[i]; }

  bool listening() const { return listening_; }
  uint32_t tuned_hz() const { return tuned_hz_; }
  // Doppler-corrected downlink of the current transmitter right now.
  double corrected_hz() const;
  double doppler_shift_hz() const;

  bool armed() const { return armed_; }
  uint8_t armed_sat() const { return armed_sat_; }
  double armed_aos() const { return armed_aos_; }
  double armed_los() const { return armed_los_; }

  // Spectrum display data (levels in dB; valid when spectrum_ready()).
  bool spectrum_ready() const { return spectrum_revision_ != 0; }
  uint32_t spectrum_revision() const { return spectrum_revision_; }
  const float* spectrum() const { return spectrum_; }
  uint32_t spectrum_span_hz() const { return spectrum_span_hz_; }
  uint32_t spectrum_center_hz() const { return spectrum_center_hz_; }
  float spectrum_floor_db() const { return floor_db_; }
  float channel_level_db() const { return channel_db_; }
  // Waterfall: row 0 newest, values 0..255.
  const uint8_t* waterfall_row(size_t age) const;
  size_t waterfall_rows() const { return waterfall_filled_; }

  size_t log_count() const { return log_count_; }
  const LogEntry& log_entry(size_t newest_first) const;

  static bool self_check();

 private:
  void restart_predictions();
  void predict_one(uint8_t sat);
  void rebuild_visible();
  bool sat_matches_filters(uint8_t sat) const;
  void refresh_selected_geometry(bool force);
  void update_doppler();
  void update_automation();
  void begin_log(uint8_t sat, const Pass& pass);
  void finish_log();
  void bump() { ++revision_; }

  Settings settings_{};
  Observer observer_{};
  bool observer_valid_ = false;
  bool clock_valid_ = false;
  double now_ = 0.0;
  uint32_t revision_ = 1;

  SatState sats_[kMaxSats];
  size_t sat_count_ = 0;
  ElementSource element_source_ = ElementSource::none;
  double element_loaded_at_ = 0.0;

  PassItem passes_[kMaxPasses];
  size_t pass_count_ = 0;
  uint16_t visible_[kMaxPasses] = {};
  size_t visible_count_ = 0;
  size_t predict_cursor_ = 0;      // next satellite to predict; == sat_count_ when done
  double predict_start_ = 0.0;
  double last_look_ = -1e18;

  uint8_t selected_ = 0;
  bool selection_user_ = false;
  uint8_t transmitter_ = 0;
  Look track_[kTrackPoints];
  size_t track_count_ = 0;
  double track_pass_aos_ = 0.0;
  uint8_t track_sat_ = 0xff;
  Look ground_[kGroundPoints];
  size_t ground_count_ = 0;
  double ground_at_ = -1e18;
  uint8_t ground_sat_ = 0xff;

  bool listening_ = false;
  uint32_t tuned_hz_ = 0;
  double last_tune_at_ = -1e18;
  TuneRequest request_{};

  bool armed_ = false;
  uint8_t armed_sat_ = 0;
  double armed_aos_ = 0.0;
  double armed_los_ = 0.0;
  bool armed_started_ = false;

  float spectrum_[kSpectrumBins] = {};
  uint32_t spectrum_revision_ = 0;
  uint32_t spectrum_span_hz_ = 0;
  uint32_t spectrum_center_hz_ = 0;
  float floor_db_ = -120.0f;
  float channel_db_ = -200.0f;
  uint8_t waterfall_[kWaterfallRows][kSpectrumBins] = {};
  size_t waterfall_head_ = 0;
  size_t waterfall_filled_ = 0;

  LogEntry log_[kLogCapacity];
  size_t log_count_ = 0;
  size_t log_head_ = 0;
  bool log_open_ = false;
};

// Compass point for an azimuth ("N", "NNE", ... "NW").
const char* compass_point(double azimuth_deg);
// "1d 04:05:06", "04:05:06" or "05:06" style countdown; negative shows "NOW".
void format_countdown(char* out, size_t size, double seconds);
// "HH:MM" / "HH:MM:SS" in UTC with an optional offset in minutes.
void format_clock(char* out, size_t size, double unix_time, int32_t offset_minutes, bool seconds);
// Sub-solar point (degrees) for the day/night terminator.
void subsolar_point(double unix_time, double* lat_deg, double* lon_deg);

}  // namespace orcsdr::satellite

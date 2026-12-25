#include "battery_gauge.hpp"

#if ORCSDR_BOARD_GUITION10

#include <esp_adc/adc_cali_scheme.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_log.h>
#include <esp_timer.h>

#include <algorithm>
#include <mutex>

#include "battery_curve.hpp"

namespace orcsdr::battery_gauge {
namespace {

// Guition's schematic (1_PWR): battery + through 68K to GPIO52, 100K from there to ground.
// GPIO52 is ADC2 channel 3. The charger (IP5306) has no data line to the ESP32-P4.
constexpr adc_unit_t kUnit = ADC_UNIT_2;
constexpr adc_channel_t kChannel = ADC_CHANNEL_3;
constexpr int kDividerTop = 68, kDividerBottom = 100;
constexpr int64_t kIntervalUs = 2'000'000;

std::mutex g_mutex;
adc_oneshot_unit_handle_t g_adc = nullptr;
adc_cali_handle_t g_calibration = nullptr;
bool g_tried = false;
int64_t g_next_us = 0;
int g_millivolts = -1;
battery_curve::Filter g_filter;

void start() {
  g_tried = true;
  adc_oneshot_unit_init_cfg_t unit = {};
  unit.unit_id = kUnit;
  if (adc_oneshot_new_unit(&unit, &g_adc) != ESP_OK) { g_adc = nullptr; return; }
  adc_oneshot_chan_cfg_t channel = {};
  channel.atten = ADC_ATTEN_DB_12;  // a full cell puts 2.5 V on the pin
  channel.bitwidth = ADC_BITWIDTH_DEFAULT;
  adc_cali_curve_fitting_config_t calibration = {};
  calibration.unit_id = kUnit;
  calibration.chan = kChannel;
  calibration.atten = channel.atten;
  calibration.bitwidth = channel.bitwidth;
  if (adc_oneshot_config_channel(g_adc, kChannel, &channel) != ESP_OK ||
      adc_cali_create_scheme_curve_fitting(&calibration, &g_calibration) != ESP_OK) {
    (void)adc_oneshot_del_unit(g_adc);
    g_adc = nullptr;
  }
}

int sample() {
  int samples[9];
  for (int& value : samples)
    if (adc_oneshot_get_calibrated_result(g_adc, g_calibration, kChannel, &value) != ESP_OK) return -1;
  std::nth_element(samples, samples + 4, samples + 9);
  return samples[4] * (kDividerTop + kDividerBottom) / kDividerBottom;
}

}  // namespace

int32_t millivolts() {
  const std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_tried) start();
  const int64_t now = esp_timer_get_time();
  if (g_adc != nullptr && now >= g_next_us) {
    g_next_us = now + kIntervalUs;
    const int reading = sample();
    if (reading >= 0) {
      const bool was_present = g_millivolts >= battery_curve::kMissingMv;
      const bool first = g_millivolts < 0;
      g_millivolts = g_filter.add(reading);
      const bool present = g_millivolts >= battery_curve::kMissingMv;
      if (first || present != was_present)
        ESP_LOGI("battery_gauge", "%s, %d mV", present ? "battery connected" : "no battery", g_millivolts);
    }
  }
  return g_millivolts;
}

int32_t percent() { return battery_curve::percent(millivolts()); }

}  // namespace orcsdr::battery_gauge

#endif

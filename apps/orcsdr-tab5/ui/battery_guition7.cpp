#include "battery_gauge.hpp"

#include <driver/gpio.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_log.h>
#include <esp_rom_sys.h>
#include <esp_timer.h>

#include <algorithm>
#include <mutex>

#include "battery_curve.hpp"

// The battery reading of the Guition 7" (ESP32-S31).
namespace orcsdr::battery_gauge {
namespace {

// Guition's schematic: battery + through 100K to GPIO57 (ADC2 channel 7), 68K from there to ground. The charger (IP5306)
// has no data line.
constexpr adc_channel_t kChannel = ADC_CHANNEL_7;
constexpr gpio_num_t kPin = GPIO_NUM_57;
constexpr int kDividerTop = 100, kDividerBottom = 68;
constexpr int64_t kIntervalUs = 2'000'000;

std::mutex g_mutex;
adc_oneshot_unit_handle_t g_adc = nullptr;
bool g_tried = false;
int g_raw_0v = 0;
int64_t g_next_us = 0;
int g_millivolts = -1;
battery_curve::Filter g_filter;

// ESP-IDF 6.1 has no ADC calibration for the ESP32-S31, and its reading for 0 V is not 0 (about 2196). So the pin is held
// at 0 V once and read. Above that one count is about 1 mV: Guition's firmware showed 1519 mV at this pin where the
// count is 1519 above the reading for 0 V. The input saturates near 2.2 V, well above a full cell's 1.7 V.
bool learn_zero() {
  (void)gpio_set_level(kPin, 0);
  (void)gpio_set_direction(kPin, GPIO_MODE_OUTPUT);  // the divider's 100K keeps the battery out of it
  esp_rom_delay_us(200);
  const bool ok = adc_oneshot_read(g_adc, kChannel, &g_raw_0v) == ESP_OK;
  (void)gpio_set_direction(kPin, GPIO_MODE_DISABLE);
  esp_rom_delay_us(2000);  // the pin's 10 nF charges through the divider
  ESP_LOGI("battery_gauge", "ADC reads %d at 0 V", g_raw_0v);
  return ok && g_raw_0v > 1000 && g_raw_0v < 3000;
}

void start() {
  g_tried = true;
  adc_oneshot_unit_init_cfg_t unit = {};
  unit.unit_id = ADC_UNIT_2;
  if (adc_oneshot_new_unit(&unit, &g_adc) != ESP_OK) { g_adc = nullptr; return; }
  adc_oneshot_chan_cfg_t channel = {};
  channel.atten = ADC_ATTEN_DB_0;  // the ESP32-S31 has this one range only
  channel.bitwidth = ADC_BITWIDTH_DEFAULT;
  if (adc_oneshot_config_channel(g_adc, kChannel, &channel) != ESP_OK || !learn_zero()) {
    (void)adc_oneshot_del_unit(g_adc);
    g_adc = nullptr;
  }
}

int sample() {
  int samples[9];
  for (int& value : samples)
    if (adc_oneshot_read(g_adc, kChannel, &value) != ESP_OK) return -1;
  std::nth_element(samples, samples + 4, samples + 9);
  return std::max(0, samples[4] - g_raw_0v) * (kDividerTop + kDividerBottom) / kDividerBottom;
}

}  // namespace

int32_t millivolts() {
  const std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_tried) start();
  const int64_t now = esp_timer_get_time();
  if (g_adc != nullptr && now >= g_next_us) {
    g_next_us = now + kIntervalUs;
    if (const int reading = sample(); reading >= 0) g_millivolts = g_filter.add(reading);
  }
  return g_millivolts;
}

int32_t percent() { return battery_curve::percent(millivolts()); }

}  // namespace orcsdr::battery_gauge

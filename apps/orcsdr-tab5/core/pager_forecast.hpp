#pragma once

#include <cstddef>
#include <cstdint>

// Weather records for Ambient Devices forecast stations, carried as FLEX alpha pages. There is no published
// specification. The layout comes from received pages; the temperature scale, weekday character and condition names
// come from a community write-up (emergencyradio.org, "Decoding the ghost weather network", 2026) and were checked
// against received pages, not against the weather itself.
//
//   [0]      '~'
//   [1..3]   header, meaning unknown
//   [4..6]   one of two framings:
//              [4] weekday, [5][6] current temperature = 3*[5] - 196 + ([6]-'@'), [6] being '@', 'A' or 'B'
//              [4] unknown, [5] weekday, [6] a single temperature character of unknown scale
//   [7..16]  five high/low pairs, in degrees F: high = 2*c - 129, low = 2*c - 132
//   [17..21] five condition characters
//   [22..]   location name, then " [nn]" (the network's page sequence number)
//
// The weekday runs '!' (Monday) to '\'' (Sunday). A longer form carries 8 characters of extra header before a second
// '~' that starts the same record. That form may have no town name; characters [5..7] of the whole page are then a
// three-letter city code, and what follows the conditions is not decoded.
//
// Plain C++17, no allocation.
namespace orcsdr::pager_app {

constexpr size_t kForecastDays = 5;
constexpr size_t kForecastLocationCap = 40;

struct Forecast {
  bool has_now = false;
  int16_t now = 0;
  uint8_t first_weekday = 0;   // 0 = Monday
  int16_t high[kForecastDays] = {};
  int16_t low[kForecastDays] = {};
  char condition[kForecastDays] = {};
  char location[kForecastLocationCap] = {};
};

// True only when the whole layout matches. The caller must not pass a page with decode errors. *out is written only on
// success.
bool parse_forecast(const char* text, size_t len, Forecast* out);

// Short name for a condition character, or nullptr when its meaning is not known.
const char* forecast_condition_name(char condition);

// Newline-separated lines for the page inspector. Returns characters written, excluding the NUL.
size_t format_forecast(const Forecast& forecast, char* out, size_t out_cap);

}  // namespace orcsdr::pager_app

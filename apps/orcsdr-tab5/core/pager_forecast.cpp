#include "pager_forecast.hpp"

#include <cstdio>
#include <cstring>

namespace orcsdr::pager_app {
namespace {

constexpr size_t kPairsAt = 7;
constexpr size_t kConditionsAt = kPairsAt + 2 * kForecastDays;
constexpr size_t kLocationAt = kConditionsAt + kForecastDays;
constexpr size_t kWrappedRecordAt = 8;
// A daily high character this far above its low is not weather; it rejects ordinary text that happens to be ordered.
constexpr int kMaxPairSpread = 30;

bool printable(char c) { return c >= 0x20 && c <= 0x7E; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
bool weekday_char(char c) { return c >= '!' && c <= '\''; }


// One framing of the record: `base` is 0 for the short form, kWrappedRecordAt for the longer one. Validates every field.
bool parse_record(const char* text, size_t end, size_t base, Forecast* out) {
  if (end < base + kLocationAt) return false;
  const char* record = text + base;

  Forecast parsed;
  if (weekday_char(record[5])) {
    parsed.first_weekday = static_cast<uint8_t>(record[5] - '!');
  } else if (weekday_char(record[4])) {
    parsed.first_weekday = static_cast<uint8_t>(record[4] - '!');
    if (record[6] >= '@' && record[6] <= 'B') {
      parsed.has_now = true;
      parsed.now = static_cast<int16_t>(3 * record[5] - 196 + (record[6] - '@'));
    }
  } else {
    return false;
  }

  for (size_t day = 0; day < kForecastDays; ++day) {
    const char high = record[kPairsAt + 2 * day];
    const char low = record[kPairsAt + 2 * day + 1];
    parsed.high[day] = static_cast<int16_t>(2 * high - 129);
    parsed.low[day] = static_cast<int16_t>(2 * low - 132);
    // Compare the decoded temperatures (the two scales differ by 3 F), then bound the spread separately.
    if (parsed.high[day] < parsed.low[day] || high - low > kMaxPairSpread) return false;
    parsed.condition[day] = record[kConditionsAt + day];
  }

  size_t start = base + kLocationAt;
  while (end > start && (text[end - 1] == ' ' || text[end - 1] == '.')) --end;
  // A real name has at least two letters; a stray letter among punctuation is a misframed record.
  size_t letters = 0;
  for (size_t i = start; i < end; ++i) letters += letter(text[i]) ? 1 : 0;
  const bool named = letters >= 2;
  if (!named) {
    // The longer form may carry no town name, only a three-letter city code in its extra header (and further data
    // after the record whose meaning is unknown).
    constexpr size_t kCodeAt = 5, kCodeLength = 3;
    if (base == 0 || !letter(text[kCodeAt]) || !letter(text[kCodeAt + 1]) || !letter(text[kCodeAt + 2])) return false;
    start = kCodeAt;
    end = kCodeAt + kCodeLength;
  }
  size_t n = end - start;
  if (n >= kForecastLocationCap) n = kForecastLocationCap - 1;
  std::memcpy(parsed.location, text + start, n);

  *out = parsed;
  return true;
}

}  // namespace

bool parse_forecast(const char* text, size_t len, Forecast* out) {
  if (!text || !out || len == 0 || text[0] != '~') return false;
  while (len > 0 && text[len - 1] == ' ') --len;
  // Trailing "[nn]".
  if (len < 4 || text[len - 1] != ']' || !digit(text[len - 2]) || !digit(text[len - 3]) || text[len - 4] != '[')
    return false;
  const size_t end = len - 4;
  for (size_t i = 0; i < end; ++i)
    if (!printable(text[i])) return false;

  // Byte 8 is a '~' in the wrapped form, but it is also a legal first low-temperature character in the short form, so
  // the marker alone does not decide the framing: try the wrapped one, then fall back to the short one.
  if (end > kWrappedRecordAt && text[kWrappedRecordAt] == '~' && parse_record(text, end, kWrappedRecordAt, out))
    return true;
  return parse_record(text, end, 0, out);
}

const char* forecast_condition_name(char condition) {
  switch (condition) {
    case '!': return "CLEAR";
    case '"': return "PARTLY CLOUDY";
    case '#': return "RAIN LIKELY";
    case '$': return "OVERCAST";
    case '&': return "SHOWERS POSSIBLE";
    case '\'': return "RAIN";
    default: return nullptr;
  }
}

size_t format_forecast(const Forecast& forecast, char* out, size_t out_cap) {
  static constexpr const char* kWeekdays[7] = {"MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN"};
  if (!out || out_cap == 0) return 0;
  size_t w = 0;
  const auto add = [&](int n) {
    if (n > 0) w += static_cast<size_t>(n) < out_cap - w ? static_cast<size_t>(n) : out_cap - w - 1;
  };
  add(std::snprintf(out, out_cap, "%s", forecast.location));
  if (forecast.has_now)
    add(std::snprintf(out + w, out_cap - w, "\nNOW %d F", static_cast<int>(forecast.now)));
  for (size_t day = 0; day < kForecastDays; ++day) {
    char code[12];
    const char* name = forecast_condition_name(forecast.condition[day]);
    if (!name) {
      std::snprintf(code, sizeof(code), "CODE %c", forecast.condition[day]);
      name = code;
    }
    add(std::snprintf(out + w, out_cap - w, "\n%s  HI %d  LO %d  %s",
                      kWeekdays[(forecast.first_weekday + day) % 7], static_cast<int>(forecast.high[day]),
                      static_cast<int>(forecast.low[day]), name));
  }
  return w;
}

}  // namespace orcsdr::pager_app

// 480x480 view of the ADS-B dashboard (CoreP4X). Included inside adsb_dashboard.cpp's private namespace, which owns the
// aircraft model, the settings and the map projection: only drawing and touch differ from the 1280x720 screen.

using namespace cui;
using namespace layout;
using ui::RedrawGuard;
using ui::Signature;

constexpr int kTabCount = static_cast<int>(View::count);
constexpr const char* kTabNames[kTabCount] = {"RADAR", "LIST", "TARGET", "STATS", "SETTINGS"};
RedrawGuard g_guard[20];
M5Canvas g_map_frame(&M5.Display);     // map, trails, aircraft and map buttons, pushed in one piece
M5Canvas g_chart_frame(&M5.Display);   // one STATS chart at a time
EXT_RAM_BSS_ATTR Trails g_trails;
bool g_drawn_empty = false;            // LIST and TARGET have a different layout without aircraft
int32_t g_shown_battery = 0;
bool g_shown_sound = true;

// ---- Shared pieces ----
const char* lock_text() {
  return g_aircraft[g_selected].stale ? "STALE" : g_locked ? "LOCKED" : "LOCK";
}

void draw_lock(const Rect& r) {
  const bool stale = g_aircraft[g_selected].stale;
  button(r, lock_text(), stale ? TFT_RED : g_locked ? kGreen : kMuted, stale || g_locked);
}

// Every field shown for an aircraft.
void add_aircraft(Signature& s, const DisplayAircraft& a) {
  s.add(a.icao).add(a.callsign).add(a.registration).add(a.type).add(a.op).add(a.altitude_ft).add(a.speed_kts)
      .add(a.heading_deg).add(a.vertical_rate_fpm).add(static_cast<int>(a.range_nm * 10.0f)).add(a.bearing_deg)
      .add(static_cast<int>(a.latitude * 10000.0f)).add(static_cast<int>(a.longitude * 10000.0f))
      .add(a.has_altitude).add(a.has_speed).add(a.has_heading).add(a.has_vertical_rate).add(a.has_position)
      .add(a.stale).add(g_settings.location_configured);
}

template <size_t N>
void format_field(char (&out)[N], bool known, const char* format, int value) {
  if (known) snprintf(out, N, format, value);
  else strlcpy(out, "--", N);
}

template <size_t N>
void format_range(char (&out)[N], const DisplayAircraft& a) {
  if (a.has_position && g_settings.location_configured) snprintf(out, N, "%.0f NM", static_cast<double>(a.range_nm));
  else strlcpy(out, "--", N);
}

template <size_t N>
void format_atc_frequency(char (&out)[N], const char* format) {
  snprintf(out, N, format, static_cast<unsigned long>(g_settings.atc_frequency_hz / 1000000),
           static_cast<unsigned long>((g_settings.atc_frequency_hz % 1000000) / 1000));
}

// The Tab5's aircraft symbol, turned to the reported heading (north up when there is none).
void draw_plane(lgfx::LovyanGFX& g, int x, int y, int scale, const DisplayAircraft& a, uint16_t color) {
  const float angle = a.has_heading ? a.heading_deg * static_cast<float>(DEG_TO_RAD) : 0.0f;
  const float s = sinf(angle) * scale, c = cosf(angle) * scale;
  const auto triangle = [&](float ax, float ay, float bx, float by, float cx, float cy) {
    const auto px = [&](float u, float v) { return x + static_cast<int>(lroundf(u * c - v * s)); };
    const auto py = [&](float u, float v) { return y + static_cast<int>(lroundf(u * s + v * c)); };
    g.fillTriangle(px(ax, ay), py(ax, ay), px(bx, by), py(bx, by), px(cx, cy), py(cx, cy), color);
  };
  triangle(-0.13f, -0.35f, 0.13f, -0.35f, 0.13f, 0.5f);
  triangle(-0.13f, -0.35f, 0.13f, 0.5f, -0.13f, 0.5f);
  triangle(0.0f, -0.6f, -0.2f, -0.33f, 0.2f, -0.33f);
  triangle(-1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.2f);
  triangle(-0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.33f);
}

// Bars that grow to the right, as the Tab5's signal graphs. Each column is painted once, so nothing flashes.
void draw_bars(const Rect& r, int count, int lit, int blue_from) {
  const int step = r.w / count;
  for (int i = 0; i < count; ++i) {
    const int h = r.h * (i + 3) / (count + 2);
    M5.Display.fillRect(r.x + i * step, r.y + r.h - h, step - 3, h,
                        i >= lit ? TFT_DARKGREY : i >= blue_from ? kBlue : kGreen);
  }
}

float shown_signal() { return g_live ? g_live_snapshot.strongest_signal_dbfs : -100.0f; }
int signal_bars_lit(float db_per_bar, int count) {
  return std::clamp(static_cast<int>((shown_signal() + 100.0f) / db_per_bar), 0, count);
}

// A button with a small caption over its value.
void captioned_button(const Rect& r, const char* caption, const char* value, uint16_t color, bool lit = false) {
  button(r, "", color, lit);
  text_fit(caption, r.cx(), r.y + 13, r.w - 12, lit ? color : kMuted, kSmall, middle_center);
  text_fit(value, r.cx(), r.y + r.h - 17, r.w - 12, TFT_WHITE, kBody, middle_center);
}

void small_card(const Rect& r) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 6, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 6, kBorder);
}

// A caption over a value, centred; a value too long for the body font is drawn small rather than cut.
void reading(const Rect& r, const char* caption, const char* value, uint16_t color) {
  small_card(r);
  text_fit(caption, r.cx(), r.y + 11, r.w - 6, kBlue, kSmall, middle_center);
  M5.Display.setTextSize(1);
  M5.Display.setFont(kBody);
  const bool fits = M5.Display.textWidth(value) <= r.w - 6;
  text_fit(value, r.cx(), r.y + r.h - 14, r.w - 6, color, fits ? kBody : kSmall, middle_center);
}

bool ensure_canvas(M5Canvas& canvas, int w, int h) {
  if (canvas.getBuffer() != nullptr) return true;
  canvas.setPsram(true);
  return canvas.createSprite(w, h) != nullptr;
}

void release_map() {
  g_radar_base.deleteSprite();
  g_map_frame.deleteSprite();
  g_chart_frame.deleteSprite();
}

void record_trails() {
  uint32_t shown[kVisibleAircraft];
  static_assert(kVisibleAircraft <= Trails::kAircraft);
  for (size_t i = 0; i < g_aircraft_count; ++i) shown[i] = g_aircraft[i].icao;
  g_trails.keep_only(shown, g_aircraft_count);
  for (size_t i = 0; i < g_aircraft_count; ++i) {
    const DisplayAircraft& a = g_aircraft[i];
    if (!a.has_position || a.stale || !std::isfinite(a.latitude) || !std::isfinite(a.longitude) ||
        std::abs(a.latitude) > 90 || std::abs(a.longitude) > 180) continue;
    g_trails.record(a.icao, static_cast<int32_t>(std::llround(a.latitude * 1e7)),
                    static_cast<int32_t>(std::llround(a.longitude * 1e7)));
  }
}

void restart_trails() {
  g_trails.clear();
  record_trails();
}

// ---- RADAR ----
void map_button(const Rect& r, const char* title, uint16_t color, const Font* font) {
  const int x = r.x - kMap.x, y = r.y - kMap.y;
  g_map_frame.fillRoundRect(x, y, r.w, r.h, 8, color);
  g_map_frame.drawRoundRect(x, y, r.w, r.h, 8, TFT_LIGHTGREY);
  g_map_frame.setFont(font);
  g_map_frame.setTextDatum(middle_center);
  g_map_frame.setTextColor(TFT_WHITE);
  g_map_frame.drawString(title, x + r.w / 2, y + r.h / 2);
}

void draw_trail(uint32_t icao, uint16_t color) {
  const Trails::Track* track = g_trails.find(icao);
  if (track == nullptr) return;
  int old_x = 0, old_y = 0;
  bool joined = false;
  for (size_t i = 0; i < track->count; ++i) {
    const auto& p = track->at(i);
    int x = 0, y = 0;
    const bool visible = maps::project(g_radar_map, p.latitude_e7, p.longitude_e7, &x, &y);
    if (visible && joined) g_map_frame.drawLine(old_x, old_y, x, y, color);
    joined = visible;
    old_x = x;
    old_y = y;
  }
}

void draw_map() {
  draw_radar_base();
  if (g_radar_base.getBuffer() == nullptr || !ensure_canvas(g_map_frame, kMap.w, kMap.h)) {
    card(kMap);
    text("NOT ENOUGH MEMORY FOR THE MAP", kMap.cx(), kMap.cy(), TFT_ORANGE, kSmall);
    return;
  }
  g_map_frame.setTextSize(1);
  g_radar_base.pushSprite(&g_map_frame, 0, 0);
  if (g_settings.location_configured) {
    for (size_t i = 0; i < g_aircraft_count; ++i)
      draw_trail(g_aircraft[i].icao, i == g_selected ? kBlue : kMuted);
    g_map_frame.fillCircle(kMap.w / 2, kMap.h / 2, 5, kGreen);
    for (size_t i = 0; i < g_aircraft_count; ++i) {
      int x = 0, y = 0;
      if (!radar_position(g_aircraft[i], &x, &y)) continue;
      x -= kMap.x;
      y -= kMap.y;
      draw_plane(g_map_frame, x, y, i == g_selected ? 14 : 11, g_aircraft[i], i == g_selected ? kBlue : kGreen);
      g_map_frame.setFont(kSmall);
      g_map_frame.setTextDatum(middle_left);
      g_map_frame.setTextColor(i == g_selected ? TFT_WHITE : TFT_LIGHTGREY);
      g_map_frame.drawString(g_aircraft[i].callsign, x + 16, y - 5);
    }
  } else {
    map_button(kSetLocation, "SET RECEIVER LOCATION", TFT_MAROON, kBody);
  }
  map_button(kZoomIn, "+", g_settings.radar_range_nm == kRanges[0] ? TFT_DARKGREY : TFT_DARKCYAN, kTitle);
  map_button(kZoomOut, "-", g_settings.radar_range_nm == kRanges[std::size(kRanges) - 1] ? TFT_DARKGREY : TFT_DARKCYAN,
             kTitle);
  g_map_frame.pushSprite(kMap.x, kMap.y);
}

void draw_radar_static() {
  text("SIGNAL LEVEL", kSignal.cx(), kSignal.y + 7, TFT_WHITE, kSmall);
  text("POSITIONS / MIN", kPositions.cx(), kPositions.y + 7, TFT_WHITE, kSmall);
  text("ALTITUDE DIST.", kAltitudes.cx(), kAltitudes.y + 7, TFT_WHITE, kSmall);
}

void draw_radar() {
  char value[72];
  if (g_guard[0].changed(Signature().add(g_live))) {
    clear(kStatus);
    text(g_live ? "RECEIVING" : "WAITING", kStatus.x, kStatus.cy(), g_live ? kGreen : TFT_ORANGE, kSmall, middle_left);
    draw_bars({kStatus.x + 84, kStatus.y + 2, 30, 14}, 5, g_live ? 4 : 0, 5);
    text("SIGNAL", kStatus.x + 119, kStatus.cy(), TFT_LIGHTGREY, kSmall, middle_left);
    text(g_live ? "GOOD" : "--", kStatus.x + kStatus.w, kStatus.cy(), g_live ? kGreen : kMuted, kSmall, middle_right);
  }
  // The selected row of the Tab5's side list; the LIST tab has all of them.
  Signature selected;
  selected.add(static_cast<unsigned>(g_aircraft_count));
  if (g_aircraft_count) add_aircraft(selected, g_aircraft[g_selected]);
  if (g_guard[1].changed(selected)) {
    clear(kSelectedLine);
    if (g_aircraft_count) {
      const DisplayAircraft& a = g_aircraft[g_selected];
      char altitude[16], speed[16], range[16];
      format_field(altitude, a.has_altitude, "%dk", a.altitude_ft / 1000);
      format_field(speed, a.has_speed, "%d", a.speed_kts);
      format_range(range, a);
      snprintf(value, sizeof(value), "%s  %s  %s  %s", a.callsign, altitude, speed, range);
    } else {
      strlcpy(value, "0 RECEIVED", sizeof(value));
    }
    text_fit(value, kSelectedLine.x + kSelectedLine.w, kSelectedLine.cy(), kSelectedLine.w,
             g_aircraft_count ? kGreen : kBlue, kSmall, middle_right);
  }
  if (g_guard[2].changed(Signature().add(g_settings.location_configured).add(g_settings.latitude_e7)
                             .add(g_settings.longitude_e7).add(g_settings.radar_range_nm))) {
    clear(kLocation);
    if (g_settings.location_configured)
      snprintf(value, sizeof(value), "LAT %.4f   LON %.4f   RANGE %u NM", g_settings.latitude_e7 / 10000000.0,
               g_settings.longitude_e7 / 10000000.0, g_settings.radar_range_nm);
    else strlcpy(value, "RECEIVER LOCATION NOT SET", sizeof(value));
    text("LIVE TRAFFIC", kLocation.x, kLocation.cy(), kGreen, kSmall, middle_left);
    text_fit(value, kLocation.x + kLocation.w, kLocation.cy(), kLocation.w - 104, kBlue, kSmall, middle_right);
  }
  const bool labels = maps::preferences::labels(maps::preferences::Consumer::adsb);
  Signature map;
  map.add(static_cast<unsigned>(g_aircraft_count)).add(static_cast<unsigned>(g_selected)).add(maps::revision())
      .add(receiver_location::snapshot().revision).add(g_settings.radar_range_nm).add(g_settings.latitude_e7)
      .add(g_settings.longitude_e7).add(labels);
  for (size_t i = 0; i < g_aircraft_count; ++i) add_aircraft(map, g_aircraft[i]);
  if (g_guard[3].changed(map)) draw_map();

  const char* names[] = {"AIRCRAFT", "MESSAGES", "MSG / SEC", "RANGE", "DROPS"};
  char values[5][16];
  snprintf(values[0], sizeof(values[0]), "%u", static_cast<unsigned>(displayed_aircraft_count()));
  snprintf(values[1], sizeof(values[1]), "%lu", static_cast<unsigned long>(displayed_total_messages()));
  snprintf(values[2], sizeof(values[2]), "%.1f", static_cast<double>(displayed_message_rate()));
  snprintf(values[3], sizeof(values[3]), "%u NM", g_settings.radar_range_nm);
  snprintf(values[4], sizeof(values[4]), "%lu", static_cast<unsigned long>(g_live_snapshot.consumer_drops));
  for (int i = 0; i < 5; ++i)
    if (g_guard[4 + i].changed(Signature().add(values[i])))
      reading(radar_stat(i), names[i], values[i], i == 0 ? kGreen : TFT_WHITE);

  if (g_guard[9].changed(Signature().add(g_map_label_error).add(labels)))
    button(kLabels, g_map_label_error ? "SAVE FAILED" : labels ? "LABELS ON" : "LABELS OFF",
           g_map_label_error ? TFT_RED : kCyan, labels && !g_map_label_error, kSmall);
  const int lit = signal_bars_lit(5.0f, 12);
  if (g_guard[10].changed(Signature().add(lit)))
    draw_bars({kSignal.x + 1, kSignal.y + 18, 96, 36}, 12, lit, 7);
  snprintf(value, sizeof(value), "%.0f", static_cast<double>(displayed_message_rate()));
  if (g_guard[11].changed(Signature().add(value))) {
    clear({kPositions.x, kPositions.y + 16, kPositions.w, kPositions.h - 16});
    text(value, kPositions.cx(), kPositions.y + 36, TFT_WHITE, kTitle);
  }
  uint8_t bins[kAltitudeBins]{};
  const uint8_t fullest = count_altitudes(bins);
  Signature histogram;
  for (const uint8_t count : bins) histogram.add(count);
  if (g_guard[12].changed(histogram)) {
    const Rect plot{kAltitudes.x, kAltitudes.y + 16, kAltitudes.w, kAltitudes.h - 16};
    clear(plot);
    if (!fullest) text("--", plot.cx(), plot.cy(), kMuted, kBody);
    for (int i = 0; i < static_cast<int>(kAltitudeBins); ++i) {
      const int h = bins[i] ? 6 + bins[i] * 32 / fullest : 0;
      if (h) M5.Display.fillRect(plot.x + 1 + i * 10, plot.y + plot.h - h, 7, h, kBlue);
    }
  }
}

// ---- LIST ----
void draw_list_static() {
  text("ALTITUDE", kColAltitude, kListHead.cy(), TFT_WHITE, kSmall, middle_left);
  text("SPEED", kColSpeed, kListHead.cy(), TFT_WHITE, kSmall, middle_left);
  text("RANGE", kColRange, kListHead.cy(), TFT_WHITE, kSmall, middle_left);
  if (g_aircraft_count) return;
  text("SEARCHING", 240, 210, kBlue, kLarge);
  text("No aircraft in the last 60 seconds", 240, 256, TFT_LIGHTGREY, kBody);
}

void draw_list_row(int index) {
  const Rect r = list_row(index);
  const DisplayAircraft& a = g_aircraft[index];
  const bool selected = index == static_cast<int>(g_selected);
  clear(r);
  if (selected) M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 6, 0x1362);
  else M5.Display.drawFastHLine(r.x, r.y + r.h - 1, r.w, kBorder);
  draw_plane(M5.Display, r.x + 15, r.y + 21, 10, a, selected ? kGreen : kBlue);
  char value[24];
  const int top = r.y + 13, bottom = r.y + 33;
  text_fit(a.callsign, kColCall, top, kColAltitude - kColCall - 6, selected ? kGreen : TFT_WHITE);
  format_field(value, a.has_altitude, "%d ft", a.altitude_ft);
  text_fit(value, kColAltitude, top, kColSpeed - kColAltitude - 6);
  format_field(value, a.has_speed, "%d kts", a.speed_kts);
  text_fit(value, kColSpeed, top, kColRange - kColSpeed - 6);
  format_range(value, a);
  text_fit(value, kColRange, top, r.x + r.w - kColRange - 4);
  snprintf(value, sizeof(value), "%s  %06lX", a.registration[0] ? a.registration : "--",
           static_cast<unsigned long>(a.icao));
  text_fit(value, kColCall, bottom, kColAltitude - kColCall - 6, TFT_LIGHTGREY, kSmall);
  text_fit(a.type, kColAltitude, bottom, 136, TFT_WHITE, kSmall);
  text_fit(a.op, kColAltitude + 142, bottom, r.x + r.w - kColAltitude - 146, TFT_LIGHTGREY, kSmall);
}

void draw_list() {
  char value[48];
  snprintf(value, sizeof(value), "%u RECEIVED", static_cast<unsigned>(displayed_aircraft_count()));
  if (g_guard[0].changed(Signature().add(value))) {
    clear({kListHead.x, kListHead.y, kColAltitude - kListHead.x - 4, kListHead.h});
    text(value, kListHead.x, kListHead.cy(), kBlue, kSmall, middle_left);
  }
  for (size_t i = 0; i < kVisibleAircraft; ++i) {
    Signature row;
    row.add(i < g_aircraft_count).add(i == g_selected);
    if (i < g_aircraft_count) add_aircraft(row, g_aircraft[i]);
    if (!g_guard[1 + i].changed(row)) continue;
    if (i < g_aircraft_count) draw_list_row(static_cast<int>(i));
    else if (g_aircraft_count) clear(list_row(static_cast<int>(i)));
  }
  if (g_aircraft_count == 0) return;
  const DisplayAircraft& a = g_aircraft[g_selected];
  Signature summary;
  add_aircraft(summary, a);
  if (g_guard[7].changed(summary)) {
    const Rect& r = kSummary;
    const int left = r.x + 8, middle = r.x + 200, y1 = r.y + 14, y2 = r.y + 36, y3 = r.y + 56;
    small_card(r);
    text_fit(a.callsign, left, y1, 120, kGreen);
    snprintf(value, sizeof(value), "%s | %06lX", a.registration[0] ? a.registration : "--",
             static_cast<unsigned long>(a.icao));
    text_fit(value, middle, y1, r.x + r.w - middle - 6, TFT_WHITE, kSmall);
    text("RNG/BRG", left, y2, kBlue, kSmall, middle_left);
    if (a.has_position && g_settings.location_configured)
      snprintf(value, sizeof(value), "%.0f NM %03d deg", static_cast<double>(a.range_nm), a.bearing_deg);
    else strlcpy(value, "--", sizeof(value));
    text_fit(value, left + 68, y2, middle - left - 72, TFT_WHITE, kSmall);
    text("VERT", middle, y2, kBlue, kSmall, middle_left);
    format_field(value, a.has_vertical_rate, "%+d ft/min", a.vertical_rate_fpm);
    text_fit(value, middle + 42, y2, r.x + r.w - middle - 46, TFT_WHITE, kSmall);
    text("LAST SEEN", left, y3, kBlue, kSmall, middle_left);
    text(a.stale ? "STALE" : "LIVE", left + 80, y3, a.stale ? TFT_ORANGE : kGreen, kSmall, middle_left);
    draw_bars({middle, y3 - 7, 30, 14}, 5, 4, 5);
    text("ADS-B 1090", middle + 42, y3, TFT_LIGHTGREY, kSmall, middle_left);
  }
  if (g_guard[8].changed(Signature().add(lock_text()))) draw_lock(kListLock);
}

// ---- TARGET ----
void draw_target_static() {
  if (g_aircraft_count == 0) {
    text("SEARCHING FOR", 240, 206, kBlue, kLarge);
    text("AIRCRAFT", 240, 254, kBlue, kLarge);
    return;
  }
  button(kShowOnMap, "SHOW ON MAP");
}

void draw_target() {
  if (g_aircraft_count == 0) return;
  const DisplayAircraft& a = g_aircraft[g_selected];
  char value[40];
  if (g_guard[0].changed(Signature().add(a.icao).add(a.callsign).add(a.registration).add(a.type).add(a.op)
                             .add(a.has_heading).add(a.heading_deg))) {
    clear(kCallsign);
    clear(kOwner);
    clear(kType);
    text_fit(a.callsign, kCallsign.x, kCallsign.cy(), 280, kGreen, kTitle);
    draw_plane(M5.Display, kCallsign.x + kCallsign.w - 24, kCallsign.cy(), 13, a, TFT_LIGHTGREY);
    text("OWNER / OPERATOR", kOwner.x, kOwner.cy(), kMuted, kSmall, middle_left);
    text_fit(a.op, kOwner.x + 146, kOwner.cy(), kOwner.w - 146, TFT_WHITE, kSmall);
    text("AIRCRAFT", kType.x, kType.cy(), kMuted, kSmall, middle_left);
    text_fit(a.type, kType.x + 146, kType.cy(), kType.w - 146, TFT_WHITE, kSmall);
    reading(identity(0), "REGISTRATION", a.registration[0] ? a.registration : "--", TFT_WHITE);
    snprintf(value, sizeof(value), "%06lX", static_cast<unsigned long>(a.icao));
    reading(identity(1), "ICAO (HEX)", value, TFT_WHITE);
    reading(identity(2), "MODE-S", value, TFT_WHITE);
  }
  if (g_guard[1].changed(Signature().add(lock_text()))) draw_lock(kTargetLock);
  char values[kMetricCount][32], secondary[kMetricCount][28];
  format_metrics(a, values, secondary);
  constexpr const char* names[kMetricCount] = {"ALTITUDE", "SPEED", "HEADING", "VERTICAL RATE", "RANGE",
                                               "BEARING", "LATITUDE", "LONGITUDE", "LAST SEEN"};
  for (int i = 0; i < kMetricCount; ++i) {
    if (!g_guard[2 + i].changed(Signature().add(values[i]).add(secondary[i]))) continue;
    const Rect r = metric(i);
    small_card(r);
    text(names[i], r.cx(), r.y + 10, kBlue, kSmall);
    text_fit(values[i], r.cx(), r.y + 28, r.w - 8, i == 8 ? kGreen : TFT_WHITE, kBody, middle_center);
    text(secondary[i], r.cx(), r.y + 45, kMuted, kSmall);
  }
  if (g_live) snprintf(value, sizeof(value), "%.0f dBFS", static_cast<double>(shown_signal()));
  else strlcpy(value, "--", sizeof(value));
  const int lit = signal_bars_lit(7.0f, 10);
  if (g_guard[11].changed(Signature().add(value).add(lit))) {
    clear(kTargetSignal);
    text("SIGNAL", kTargetSignal.x, kTargetSignal.cy(), kBlue, kSmall, middle_left);
    draw_bars({kTargetSignal.x + 70, kTargetSignal.y + 2, 220, 20}, 10, lit, 10);
    text(value, kTargetSignal.x + kTargetSignal.w, kTargetSignal.cy(), kGreen, kBody, middle_right);
  }
  if (g_guard[12].changed(Signature().add(g_atc_listening).add(g_settings.atc_frequency_hz).add(g_settings.atc_label))) {
    if (g_atc_listening) button(kTargetAtc, "RESUME ADS-B", kGreen, true);
    else if (g_settings.atc_frequency_hz) {
      format_atc_frequency(value, "LISTEN %lu.%03lu");
      captioned_button(kTargetAtc, g_settings.atc_label, value, kCyan);
    } else button(kTargetAtc, "ATC DATA NOT INSTALLED", kMuted, false, kSmall);
  }
}

// ---- STATS ----
// Starts a chart card in the off-screen canvas; nullptr when there is no memory for it.
M5Canvas* begin_chart(const Rect& r, const char* title) {
  if (!ensure_canvas(g_chart_frame, r.w, r.h)) return nullptr;
  g_chart_frame.fillSprite(kBg);
  g_chart_frame.fillRoundRect(0, 0, r.w, r.h, 6, kPanel);
  g_chart_frame.drawRoundRect(0, 0, r.w, r.h, 6, kBorder);
  g_chart_frame.setTextSize(1);
  g_chart_frame.setTextDatum(middle_center);
  g_chart_frame.setFont(kSmall);
  g_chart_frame.setTextColor(kBlue);
  g_chart_frame.drawString(title, r.w / 2, 12);
  return &g_chart_frame;
}

void draw_stats() {
  char value[40];
  const float signal = shown_signal();
  if (g_live) snprintf(value, sizeof(value), "%.1f dBFS", static_cast<double>(signal));
  else strlcpy(value, "--", sizeof(value));
  const Rect strength = chart(0);
  if (g_guard[0].changed(Signature().add(value))) {
    if (M5Canvas* c = begin_chart(strength, "SIGNAL STRENGTH")) {
      c->setFont(kBody);
      c->setTextColor(TFT_WHITE);
      c->drawString(value, strength.w / 2, 33);
      const int lit = signal_bars_lit(5.0f, 14);
      for (int i = 0; i < 14; ++i)
        c->fillRect(6 + i * 10, 92 - (8 + i * 3), 7, 8 + i * 3, i < lit ? kGreen : TFT_DARKGREY);
      c->setFont(kSmall);
      c->setTextColor(kMuted);
      c->setTextDatum(middle_left);
      c->drawString("-100", 6, 102);
      c->setTextDatum(middle_center);
      c->drawString("-50", strength.w / 2 - 6, 102);
      c->setTextDatum(middle_right);
      c->drawString("0 dBFS", strength.w - 6, 102);
      c->pushSprite(strength.x, strength.y);
    }
  }
  if (g_guard[1].changed(Signature().add(g_live_snapshot.revision).add(static_cast<unsigned>(g_history_count)))) {
    const Rect rate = chart(1), activity = chart(2);
    const int points = static_cast<int>(g_history_count);
    constexpr int kLast = static_cast<int>(kHistorySamples) - 1;
    if (M5Canvas* c = begin_chart(rate, "MESSAGE RATE")) {
      snprintf(value, sizeof(value), "%.1f msg/sec", static_cast<double>(displayed_message_rate()));
      c->setFont(kBody);
      c->setTextColor(TFT_WHITE);
      c->drawString(value, rate.w / 2, 33);
      const float top = points ? std::max(1.0f, *std::max_element(g_rate_history, g_rate_history + points)) : 1.0f;
      const auto px = [&](int i) { return 8 + i * (rate.w - 16) / kLast; };
      const auto py = [&](int i) { return 104 - static_cast<int>(g_rate_history[i] * 54 / top); };
      for (int i = 1; i < points; ++i) c->drawLine(px(i - 1), py(i - 1), px(i), py(i), kBlue);
      c->pushSprite(rate.x, rate.y);
    }
    if (M5Canvas* c = begin_chart(activity, "MODE-S ACTIVITY")) {
      for (int i = 0; i < points; ++i) {
        const int h = std::clamp(static_cast<int>((g_signal_history[i] + 100.0f) * 1.2f), 10, 100) * 80 / 100;
        c->drawRect(6 + i * 11, 106 - h, 8, h, kBlue);
      }
      c->pushSprite(activity.x, activity.y);
    }
  }
  const char* names[] = {"AIRCRAFT", "MESSAGES", "STRONGEST", "SAMPLE RATE", "USB / DSP DROPS"};
  char values[5][28];
  snprintf(values[0], sizeof(values[0]), "%u", static_cast<unsigned>(displayed_aircraft_count()));
  snprintf(values[1], sizeof(values[1]), "%lu", static_cast<unsigned long>(displayed_total_messages()));
  snprintf(values[2], sizeof(values[2]), "%.1f dBFS", static_cast<double>(signal));
  snprintf(values[3], sizeof(values[3]), "%.3f MS/s", g_live_snapshot.effective_sps / 1000000.0);
  snprintf(values[4], sizeof(values[4]), "%lu / %lu", static_cast<unsigned long>(g_live_snapshot.usb_overruns),
           static_cast<unsigned long>(g_live_snapshot.consumer_drops));
  for (int i = 0; i < 5; ++i)
    if (g_guard[2 + i].changed(Signature().add(values[i])))
      reading(stat(i), names[i], values[i], i == 1 || i == 3 ? TFT_WHITE : kGreen);

  char atc[80];
  if (g_settings.atc_frequency_hz) {
    format_atc_frequency(value, "%lu.%03lu");
    snprintf(atc, sizeof(atc), "%s %s", value, g_settings.atc_label);
  } else strlcpy(atc, "NO NEARBY PRESET", sizeof(atc));
  const bool aircraft_db = g_live_snapshot.faa_aircraft_installed, aviation_db = g_live_snapshot.faa_aviation_installed;
  const bool map = maps::installed();
  const struct { const char *title, *line1, *line2; bool ready; } data[] = {
      {"FAA AIRCRAFT DB", aircraft_db ? "INSTALLED" : "NOT INSTALLED", "REGISTRATION LOOKUP", aircraft_db},
      {"FAA AVIATION DB", aviation_db ? "INSTALLED" : "NOT INSTALLED", "AIRPORT / ATC DATA", aviation_db},
      {"OFFLINE MAP", map ? "LOCAL MAPS AVAILABLE" : "NOT INSTALLED", "WORLD / REGIONAL", map},
      {"LISTEN TO ATC", atc, g_atc_listening ? "ADS-B PAUSED" : "MANUAL START", g_settings.atc_frequency_hz != 0}};
  for (int i = 0; i < 4; ++i) {
    if (!g_guard[7 + i].changed(Signature().add(data[i].line1).add(data[i].line2).add(data[i].ready))) continue;
    const Rect r = data_card(i);
    small_card(r);
    text(data[i].title, r.x + 10, r.y + 12, kBlue, kSmall, middle_left);
    text_fit(data[i].line1, r.x + 10, r.y + 30, r.w - 20, TFT_WHITE, kSmall);
    text(data[i].line2, r.x + 10, r.y + 47, kMuted, kSmall, middle_left);
    text(data[i].ready ? "READY" : "UNAVAILABLE", r.x + 10, r.y + 64, data[i].ready ? kGreen : TFT_ORANGE, kSmall,
         middle_left);
  }
}

// ---- SETTINGS ----
void draw_settings_static() { button(kExit, "EXIT ADS-B", TFT_RED); }

void draw_setup_card(int i, const char* title, const char* line, const char* state, uint16_t state_color,
                     const char* action, uint16_t action_color) {
  const Rect r = setup_card(i);
  small_card(r);
  text(title, r.x + 8, r.y + 10, kBlue, kSmall, middle_left);
  text_fit(line, r.x + 8, r.y + 25, r.w - 12, TFT_LIGHTGREY, kSmall);
  text_fit(state, r.x + 8, r.y + 41, r.w - 12, state_color, kSmall);
  button(setup_button(i), action, action_color, false, kSmall);
}

void draw_settings() {
  char value[40];
  const Settings& s = g_settings;
  if (g_guard[0].changed(Signature().add(g_latitude_set).add(s.latitude_e7))) {
    snprintf(value, sizeof(value), "%.7f", s.latitude_e7 / 10000000.0);
    captioned_button(kLatitude, "RECEIVER LATITUDE", g_latitude_set ? value : "NOT SET", kCyan);
  }
  if (g_guard[1].changed(Signature().add(g_longitude_set).add(s.longitude_e7))) {
    snprintf(value, sizeof(value), "%.7f", s.longitude_e7 / 10000000.0);
    captioned_button(kLongitude, "RECEIVER LONGITUDE", g_longitude_set ? value : "NOT SET", kCyan);
  }
  if (g_guard[2].changed(Signature().add(s.radar_range_nm))) {
    snprintf(value, sizeof(value), "%u NM", s.radar_range_nm);
    captioned_button(kRange, "RADAR RANGE", value, kCyan);
  }
  if (g_guard[3].changed(Signature().add(s.gain_auto).add(s.gain_auto_supported).add(s.gain_supported)
                             .add(s.gain_tenth_db))) {
    button(kGain.mode, s.gain_auto ? "AUTO" : "USE AUTO", s.gain_auto_supported ? kGreen : kMuted,
           s.gain_auto && s.gain_auto_supported, kSmall);
    clear(kGainText);
    clear({kGain.slider.x - 10, kGain.slider.y - 4, kGain.slider.w + 20, kGain.slider.h + 8});
    const int gain = std::clamp<int>(s.gain_tenth_db, kGainMinTenthDb, kGainMaxTenthDb);
    if (!s.gain_supported) strlcpy(value, "UNAVAILABLE", sizeof(value));
    else if (s.gain_auto) strlcpy(value, "TUNER AUTO", sizeof(value));
    else snprintf(value, sizeof(value), "%.1f dB", gain / 10.0);
    text("RF GAIN", kGainText.x, kGainText.cy(), kMuted, kSmall, middle_left);
    text(value, kGainText.x + kGainText.w, kGainText.cy(), s.gain_supported ? TFT_LIGHTGREY : kMuted, kSmall,
         middle_right);
    if (s.gain_supported)
      slider(kGain.slider, static_cast<float>(gain) / kGainMaxTenthDb, s.gain_auto ? kMuted : kBlue);
    else
      M5.Display.fillRoundRect(kGain.slider.x, kGain.slider.y, kGain.slider.w, kGain.slider.h, kGain.slider.h / 2,
                               kBorder);
  }
  const bool aircraft_db = g_live_snapshot.faa_aircraft_installed, aviation_db = g_live_snapshot.faa_aviation_installed;
  const bool map = maps::installed();
  if (g_guard[4].changed(Signature().add(aircraft_db)))
    draw_setup_card(0, "FAA AIRCRAFT DATABASE", "Registration, type and owner",
                    aircraft_db ? "INSTALLED" : "NOT INSTALLED", aircraft_db ? kGreen : TFT_ORANGE, "MANAGE FAA DATA",
                    kGreen);
  if (g_guard[5].changed(Signature().add(aviation_db)))
    draw_setup_card(1, "FAA AVIATION DATABASE", "Airports, verified frequencies",
                    aviation_db ? "INSTALLED" : "NOT INSTALLED", aviation_db ? kGreen : TFT_ORANGE,
                    "MANAGE AVIATION DATA", kGreen);
  if (g_guard[6].changed(Signature().add(map)))
    draw_setup_card(2, "OFFLINE MAP", map ? "Local maps available" : "No local map discovered",
                    "Firmware overview / SD packs", kMuted, "MANAGE OFFLINE MAP", kCyan);
  if (g_guard[7].changed(Signature().add(g_atc_listening).add(s.atc_frequency_hz).add(s.atc_label))) {
    if (s.atc_frequency_hz) format_atc_frequency(value, "%lu.%03lu MHz");
    else value[0] = '\0';
    draw_setup_card(3, "ATC AUDIO", s.atc_frequency_hz ? s.atc_label : "No verified nearby preset", value, kGreen,
                    g_atc_listening ? "RESUME ADS-B" : "LISTEN MANUALLY", s.atc_frequency_hz ? kGreen : kMuted);
  }
}

// ---- Coordinate entry ----
constexpr const char* kKeyNames[kKeyCount] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "+/-", "0", ".", "<"};
constexpr char kKeyValues[kKeyCount] = {'1', '2', '3', '4', '5', '6', '7', '8', '9', '-', '0', '.', '\b'};

void draw_edit_title(bool rejected) {
  const bool latitude = g_edit == EditField::latitude;
  clear(kEditTitle);
  text(rejected ? (latitude ? "ENTER -90 TO 90" : "ENTER -180 TO 180") : latitude ? "EDIT LATITUDE" : "EDIT LONGITUDE",
       kEditTitle.cx(), kEditTitle.cy(), rejected ? TFT_RED : kBlue, kTitle);
}

void draw_edit_value() { button(kEditValue, g_entry[0] ? g_entry : "0", kCyan, false, kTitle); }

void draw_editor() {
  draw_edit_title(false);
  draw_edit_value();
  for (int i = 0; i < kKeyCount; ++i) button(key(i), kKeyNames[i], kBorder, false, kTitle);
  button(kEditCancel, "CANCEL", TFT_RED);
  button(kEditSave, "SAVE", kGreen);
}

// ---- Page ----
void draw_view() {
  switch (g_view) {
    case View::radar: draw_radar(); break;
    case View::list: draw_list(); break;
    case View::target: draw_target(); break;
    case View::stats: draw_stats(); break;
    case View::settings: draw_settings(); break;
    default: break;
  }
}

void redraw_content() {
  M5.Display.clearScrollRect();
  clear({0, cui::kHeaderH, 480, 480 - cui::kHeaderH});
  for (auto& guard : g_guard) guard.invalidate();
  g_drawn_empty = g_aircraft_count == 0;
  if (g_edit != EditField::none) {
    draw_editor();
    return;
  }
  switch (g_view) {
    case View::radar: draw_radar_static(); break;
    case View::list: draw_list_static(); break;
    case View::target: draw_target_static(); break;
    case View::settings: draw_settings_static(); break;
    default: break;
  }
  tabs(kTabNames, kTabCount, static_cast<int>(g_view));
  draw_view();
}

void redraw() {
  g_shown_battery = M5.Power.getBatteryLevel();
  g_shown_sound = g_live_snapshot.sound_enabled;
  dashboard_header("ADS-B 1090", {}, 0, g_shown_sound, g_shown_battery);   // main.cpp owns the volume tray
  redraw_content();
}

// New data (at most once a second): repaints only the widgets whose content changed.
void draw_live() {
  record_trails();
  const int32_t battery = M5.Power.getBatteryLevel();
  dashboard_header_update(g_shown_battery, battery, g_shown_sound, g_live_snapshot.sound_enabled);
  g_shown_battery = battery;
  g_shown_sound = g_live_snapshot.sound_enabled;
  if (g_edit != EditField::none) return;
  if (g_drawn_empty != (g_aircraft_count == 0) && (g_view == View::list || g_view == View::target)) redraw_content();
  else draw_view();
}

// ---- Touch ----
Action touch_editor(int32_t x, int32_t y) {
  if (kEditCancel.contains(x, y)) {
    g_edit = EditField::none;
    redraw_content();
  } else if (kEditSave.contains(x, y)) {
    if (!save_edit()) {
      draw_edit_title(true);
      return Action::none;
    }
    redraw_content();
    return g_settings.location_configured ? Action::settings_changed : Action::none;
  }
  for (int i = 0; i < kKeyCount; ++i) {
    if (!key(i).contains(x, y)) continue;
    edit_key(kKeyValues[i]);
    draw_edit_title(false);
    draw_edit_value();
  }
  return Action::none;
}

Action touch_radar(int32_t x, int32_t y) {
  if (kLabels.contains(x, y)) {
    using maps::preferences::Consumer;
    g_map_label_error = !maps::preferences::set_labels(Consumer::adsb, !maps::preferences::labels(Consumer::adsb));
    draw_radar();
    return Action::none;
  }
  const bool zoom_in = kZoomIn.contains(x, y);
  if (zoom_in || kZoomOut.contains(x, y)) {
    const auto range = zoomed_range(g_settings.radar_range_nm, zoom_in);
    if (range == g_settings.radar_range_nm) return Action::none;
    set_map_range(range);
    draw_radar();
    return Action::settings_changed;
  }
  if (!g_settings.location_configured) {
    if (kSetLocation.contains(x, y)) {
      g_view = View::settings;
      redraw_content();
    }
    return Action::none;
  }
  if (!kMap.contains(x, y)) return Action::none;
  int best = 32 * 32 + 1;
  size_t nearest = g_aircraft_count;
  for (size_t i = 0; i < g_aircraft_count; ++i) {
    int px = 0, py = 0;
    if (!radar_position(g_aircraft[i], &px, &py)) continue;
    const int distance = (x - px) * (x - px) + (y - py) * (y - py);
    if (distance < best) {
      best = distance;
      nearest = i;
    }
  }
  if (nearest < g_aircraft_count) {
    g_selected = nearest;
    draw_radar();
  }
  return Action::none;
}

// Unlocking a stale target can remove the last aircraft, which changes the page layout.
void toggle_lock_and_draw() {
  toggle_lock();
  if (g_drawn_empty != (g_aircraft_count == 0)) redraw_content();
  else draw_view();
}

Action touch_settings(int32_t x, int32_t y) {
  if (kLatitude.contains(x, y) || kLongitude.contains(x, y)) {
    start_edit(kLatitude.contains(x, y) ? EditField::latitude : EditField::longitude);
    redraw_content();
  } else if (kRange.contains(x, y)) {
    size_t index = 0;
    while (index < std::size(kRanges) && kRanges[index] != g_settings.radar_range_nm) ++index;
    set_map_range(kRanges[(index + 1) % std::size(kRanges)]);
    draw_settings();
    return Action::settings_changed;
  } else if (kGain.mode.contains(x, y) && g_settings.gain_auto_supported) {
    g_settings.gain_auto = true;
    draw_settings();
    return Action::gain_auto;
  } else if (kGain.touch().contains(x, y) && g_settings.gain_supported) {
    g_settings.gain_tenth_db = static_cast<int16_t>(gain_from_slider_x(x));
    g_settings.gain_auto = false;
    draw_settings();
    return Action::gain_tenth_db;
  } else if (kExit.contains(x, y)) {
    g_active = false;
    return Action::exit;
  } else if (setup_button(3).contains(x, y) && (g_atc_listening || g_settings.atc_frequency_hz)) {
    return g_atc_listening ? Action::atc_resume : Action::atc_listen;
  }
  for (int i = 0; i < 4; ++i)
    if (setup_card(i).contains(x, y)) return Action::open_data_settings;
  return Action::none;
}

Action handle_compact_touch(int32_t x, int32_t y) {
  if (g_edit != EditField::none) return touch_editor(x, y);
  if (const int next = tab_at(x, y, kTabCount); next >= 0) {
    if (next != static_cast<int>(g_view)) {
      g_view = static_cast<View>(next);
      redraw_content();
    }
    return Action::none;
  }
  switch (g_view) {
    case View::radar: return touch_radar(x, y);
    case View::list:
      for (size_t i = 0; i < g_aircraft_count; ++i) {
        if (!list_row(static_cast<int>(i)).contains(x, y)) continue;
        g_selected = i;
        draw_list();
      }
      if (g_aircraft_count && kListLock.contains(x, y)) toggle_lock_and_draw();
      break;
    case View::target:
      if (g_aircraft_count == 0) break;
      if (kTargetLock.contains(x, y)) toggle_lock_and_draw();
      else if (kTargetAtc.contains(x, y) && (g_atc_listening || g_settings.atc_frequency_hz))
        return g_atc_listening ? Action::atc_resume : Action::atc_listen;
      else if (kShowOnMap.contains(x, y)) {
        g_view = View::radar;
        g_locked = true;
        redraw_content();
      }
      break;
    case View::settings: return touch_settings(x, y);
    default: break;
  }
  return Action::none;
}

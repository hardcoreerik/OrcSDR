// Dead Air 480x480: Overview, Environment, Events and Review. Included by dead_air_dashboard_compact.cpp.

// ---- OVERVIEW ----
uint16_t mark_color(uint8_t mark) {
  switch (static_cast<HistMark>(mark)) {
    case HistMark::rf_rise: return kRed;
    case HistMark::audio_burst: return kOrange;
    case HistMark::manual: return kViolet;
    default: return kMuted;
  }
}
// The last minute of the measured level against its baseline and event limit. Gaps in the measurement break the line;
// nothing is interpolated across a retune, a sweep or a lost receiver.
void draw_rf_strip() {
  const Snapshot& n = g->snap;
  const bool lines = g_events && n.rf_level_dbfs.baseline_valid;
  const float base = n.rf_level_dbfs.baseline;
  const float limit = lines ? base + rf_rise_threshold_db(g_events->sensitivity()) : 0.0f;
  if (!changed(Signature().add(n.rf_history_seq).add(n.rf_history_count).add(lines).add(tenths(base)).add(tenths(limit))
                   .add(n.receiver_ready)))
    return;
  M5Canvas* c = begin_plot(kStrip);
  if (c == nullptr) return;
  const int w = kStrip.w - 2, top = 2, h = kStrip.h - 4;
  const size_t count = std::min<size_t>(n.rf_history_count, kRfHistory);
  const StripScale scale = strip_scale(n.rf_history, count, lines, base, limit);
  const auto sx = [&](size_t i) {   // the newest sample sits at the right edge
    return w - static_cast<int>((count - 1 - i) * static_cast<size_t>(w - 1) / (kRfHistory - 1));
  };
  bool any = false;
  for (size_t i = 0; i < count; ++i) {
    any = any || n.rf_history[i] != kHistGap;
    if (n.rf_history_event[i]) c->drawFastVLine(sx(i), top, h, mark_color(n.rf_history_event[i]));
  }
  if (lines) {
    dashed_hline(*c, 1, strip_y(base, scale, top, h), w, kGreen);
    dashed_hline(*c, 1, strip_y(limit, scale, top, h), w, kYellow);
  }
  int px = 0, py = 0;
  bool have = false;
  for (size_t i = 0; i < count; ++i) {
    if (n.rf_history[i] == kHistGap) { have = false; continue; }
    const int x = sx(i), y = strip_y(n.rf_history[i] / 10.0f, scale, top, h);
    if (have) c->drawLine(px, py, x, y, kCyan);
    px = x; py = y; have = true;
  }
  if (have) c->fillRect(px - 1, py - 1, 3, 3, TFT_WHITE);   // newest valid sample
  if (!any)
    plot_text(*c, n.receiver_ready ? "WAITING FOR A SETTLED LEVEL" : "NO LIVE RF LEVEL", kStrip.w / 2, kStrip.h / 2, kMuted,
              middle_center);
  else if (!lines) plot_text(*c, "BASELINE WARMING", 8, 10, kYellow);
  push_plot(kStrip);
}

void overview() {
  const Snapshot& s = g->snap;
  char text[96];
  box(kInvest);
  const int x = kInvest.x + 10;
  if (g_full) cui::text("INVESTIGATION", x, kInvest.y + 11, kCyan, kSmall, middle_left);
  line({x, 72, 124, 20}, s.recording ? "RECORDING" : "READY", s.recording ? kRed : kGreen, kBody, kPanel);
  snprintf(text, sizeof(text), "ELAPSED %02lu:%02lu:%02lu", static_cast<unsigned long>(s.session_elapsed_s / 3600),
           static_cast<unsigned long>(s.session_elapsed_s / 60 % 60), static_cast<unsigned long>(s.session_elapsed_s % 60));
  line({x + 130, 72, 215, 20}, text, TFT_WHITE, kBody, kPanel);
  if (s.receiver_ready) snprintf(text, sizeof(text), "%.3f MHz  %s", s.frequency_hz / 1e6, s.demod);
  else strlcpy(text, "RECEIVER UNAVAILABLE", sizeof(text));
  line({x, 96, 345, 28}, text, s.receiver_ready ? kCyan : kYellow, s.receiver_ready ? kTitle : kBody, kPanel);
  snprintf(text, sizeof(text), "EVENT LOG: %s", recorder_text(s.recorder_state));
  line({x, 128, 345, 17}, text, recorder_color(s.recorder_state), kSmall, kPanel);
  button(cell(kOverviewButtons, 0, 2), "SESSION", kCyan);
  button(cell(kOverviewButtons, 1, 2), "VEIL-26", kViolet);

  box(kLive);
  if (g_full) {
    cui::text("LIVE OBSERVATIONS", x, kLive.y + 10, kCyan, kSmall, middle_left);
    cui::text("RF 60 s", 306, kLive.y + 10, kMuted, kSmall, middle_left);
    cui::text("BASE", 368, kLive.y + 10, kGreen, kSmall, middle_left);
    cui::text("LIMIT", 416, kLive.y + 10, kYellow, kSmall, middle_left);
  }
  const int ry = kLive.y + 19;
  reading({x, ry, 130, 18}, "RF (dBFS)", s.rf_level_dbfs, "%.1f", 72, kPanel, kSmall);
  reading({x + 132, ry, 157, 18}, "AUDIO (dBFS)", s.audio_level_dbfs, "%.1f", 99, kPanel, kSmall);
  if (g_full) cui::text("Sensitivity", 312, ry + 9, kMuted, kSmall, middle_left);
  line({387, ry, 75, 18}, sensitivity_name(g_events ? g_events->sensitivity() : Sensitivity::standard), kGreen, kSmall, kPanel,
       middle_right);
  draw_rf_strip();

  box(kLatest);
  if (g_full) cui::text("LATEST EVENTS", x, kLatest.y + 9, kCyan, kSmall, middle_left);
  const size_t count = g_events ? g_events->count() : 0;
  for (size_t i = 0; i < 4; ++i) {
    const Event* e = i < count ? g_events->newest(i) : nullptr;
    text[0] = '\0';
    if (e) format_event_row(*e, text, sizeof(text));
    else if (i == 0) strlcpy(text, "No recorded observations yet", sizeof(text));
    line(latest_row(static_cast<int>(i)), text, !e ? kMuted : i == 0 ? kGreen : TFT_WHITE, kSmall, kPanel);
  }

  box(kEnvCard);
  if (g_full) cui::text("ENV III / OPTIONAL", x, kEnvCard.y + 9, kCyan, kSmall, middle_left);
  line({250, kEnvCard.y + 2, 212, 14}, s.environment_sensor_attached ? "MODULE DETECTED" : "MODULE NOT CONNECTED",
       s.environment_sensor_attached ? kGreen : kMuted, kSmall, kPanel, middle_right);
  const int ey = kEnvCard.y + 17;
  reading({x, ey, 126, 15}, "TEMP (C)", s.temperature_c, "%.1f", 66, kPanel, kSmall);
  reading({x + 128, ey, 110, 15}, "RH (%)", s.humidity_rh, "%.1f", 52, kPanel, kSmall);
  reading({x + 242, ey, 198, 15}, "PRESSURE (hPa)", s.pressure_hpa, "%.1f", 121, kPanel, kSmall);
}
Action overview_touch(int x, int y) {
  if (cell(kOverviewButtons, 0, 2).contains(x, y)) go(g_page, Overlay::session);
  if (cell(kOverviewButtons, 1, 2).contains(x, y)) {
    go(g_page, Overlay::veil);
    return {ActionKind::veil_open, 0};
  }
  return {};
}

// ---- ENVIRONMENT: the readings, and one-minute averages, newest at the right edge. A minute with no valid reading is a gap
// and the line breaks there; nothing is interpolated or carried over.
constexpr size_t kEnvSpans[3] = {60, 360, 1440};   // buckets (minutes) shown by the 1 H, 6 H and 24 H windows
int env_window_index() {
  if (g_env_window >= 0) return g_env_window;
  const size_t have = g->snap.env_history ? g->snap.env_history->count() : 1;
  for (int i = 0; i < 2; ++i)
    if (have <= kEnvSpans[i]) return i;
  return 2;
}
void env_chart(int ch, uint16_t color, const char* name, const Reading& now_reading, float min_span, size_t span) {
  const EnvHistory* history = g->snap.env_history;
  const Rect r = chart(ch);
  char text[40];
  const char* tag = "NOW";   // the value at the cursor, else the newest accepted reading
  float shown = 0.0f;
  bool have_shown = false;
  if (g_env_cursor >= 0 && history) {
    const EnvColumn c = env_column(*history, ch, span, r.w, static_cast<size_t>(g_env_cursor));
    tag = "AT CURSOR";
    have_shown = c.valid;
    shown = c.value;
  } else if (reading_status(now_reading) == Status::current) {
    have_shown = true;
    shown = now_reading.value;
  }
  if (have_shown) snprintf(text, sizeof(text), "%.1f  %s", static_cast<double>(shown), tag);
  else snprintf(text, sizeof(text), "--  %s", tag);
  const Rect t = chart_title(ch);
  line({t.x, t.y, 160, t.h}, name, kMuted);
  line({t.x + 166, t.y, t.w - 166, t.h}, text, have_shown ? TFT_WHITE : kMuted, kSmall, kBg, middle_right);

  if (!changed(sig(r).add(g->snap.env_history_seq).add(history != nullptr).add(span).add(g_env_cursor)
                   .add(g->snap.environment_sensor_attached)))
    return;
  M5Canvas* c = begin_plot(r);
  if (c == nullptr) return;
  float lo = 0.0f, hi = 0.0f;
  bool any = false;
  for (int col = 0; history && col < r.w; ++col) {
    const EnvColumn v = env_column(*history, ch, span, r.w, static_cast<size_t>(col));
    if (!v.valid) continue;
    lo = any ? std::min(lo, v.value) : v.value;
    hi = any ? std::max(hi, v.value) : v.value;
    any = true;
  }
  if (!any) {
    plot_text(*c, g->snap.environment_sensor_attached ? "NO READINGS IN THIS WINDOW YET" : "NO ENV III READINGS", r.w / 2,
              r.h / 2, kMuted, middle_center);
  } else {
    if (hi - lo < min_span) {   // a quiet room must not look like a trend
      const float mid = (hi + lo) / 2.0f;
      lo = mid - min_span / 2.0f;
      hi = mid + min_span / 2.0f;
    }
    const float pad = (hi - lo) * 0.08f;
    lo -= pad;
    hi += pad;
    dashed_hline(*c, 1, r.h / 2, r.w - 2, plot_grid());
    int px = 0, py = 0;
    bool have = false;
    for (int col = 0; col < r.w; ++col) {
      const EnvColumn v = env_column(*history, ch, span, r.w, static_cast<size_t>(col));
      if (!v.valid) { have = false; continue; }
      const int y = std::clamp(2 + static_cast<int>((hi - v.value) / (hi - lo) * (r.h - 5)), 1, r.h - 2);
      if (have) c->drawLine(px, py, col, y, color);
      else c->drawPixel(col, y, color);   // an isolated minute still shows
      px = col; py = y; have = true;
    }
    if (have && g_env_cursor < 0) c->fillRect(px - 1, py - 1, 3, 3, TFT_WHITE);   // newest valid column
    snprintf(text, sizeof(text), "%.1f", static_cast<double>(hi));
    plot_text(*c, text, 5, 9, kMuted);
    snprintf(text, sizeof(text), "%.1f", static_cast<double>(lo));
    plot_text(*c, text, 5, r.h - 8, kMuted);
  }
  if (g_env_cursor >= 0) c->drawFastVLine(g_env_cursor, 1, r.h - 2, TFT_WHITE);
  push_plot(r);
}
void environment() {
  const Snapshot& s = g->snap;
  const int win = env_window_index();
  static constexpr const char* windows[] = {"1 H", "6 H", "24 H"};
  static constexpr const char* start[] = {"-60 m", "-6 h", "-24 h"};
  static constexpr const char* middle[] = {"-30 m", "-3 h", "-12 h"};
  line(kEnvTitle, "ENV III / OPTIONAL SENSOR", kCyan);
  line(kEnvState, s.environment_sensor_attached ? "CONNECTED" : "UNAVAILABLE", s.environment_sensor_attached ? kGreen : kMuted, kTitle);
  for (int i = 0; i < 3; ++i)
    button(window_button(i), windows[i], i == win ? kGreen : kCyan, true, nullptr, i == win ? kGreen : TFT_WHITE);
  reading(reading_cell(0), "TEMPERATURE (C)", s.temperature_c, "%.1f", 132, kBg);
  reading(reading_cell(1), "HUMIDITY (%)", s.humidity_rh, "%.1f", 144, kBg);
  reading(reading_cell(2), "PRESSURE (hPa)", s.pressure_hpa, "%.1f", 132, kBg);
  reading(reading_cell(3), "DEVICE MOTION (g)", s.motion_g, "%.3f", 144, kBg);
  env_chart(0, kOrange, "TEMPERATURE (C)", s.temperature_c, 2.0f, kEnvSpans[win]);
  env_chart(1, kCyan, "HUMIDITY (%RH)", s.humidity_rh, 10.0f, kEnvSpans[win]);
  env_chart(2, kGreen, "PRESSURE (hPa)", s.pressure_hpa, 4.0f, kEnvSpans[win]);
  line({kChartAxis.x, kChartAxis.y, 80, kChartAxis.h}, start[win], kMuted);
  line({kChartAxis.cx() - 40, kChartAxis.y, 80, kChartAxis.h}, middle[win], kMuted, kSmall, kBg, middle_center);
  line({kChartAxis.x + kChartAxis.w - 80, kChartAxis.y, 80, kChartAxis.h}, "NOW", kMuted, kSmall, kBg, middle_right);
  char text[80] = "TREND (1-MIN AVERAGES). Tap a chart to read a moment.";
  if (g_env_cursor >= 0) {
    char age[16] = "NOW";
    const size_t offset = static_cast<size_t>(chart(0).w - 1 - g_env_cursor) * kEnvSpans[win] / chart(0).w;
    if (offset) format_duration(static_cast<uint32_t>(offset) * 60u, age, sizeof(age));
    snprintf(text, sizeof(text), "CURSOR %s%s  (tap it again to clear)", offset ? "-" : "", age);
  }
  line(kCursorText, text, g_env_cursor >= 0 ? kViolet : kMuted);
  line(env_note(0), "Device motion, NOT room movement.", kMuted);
  line(env_note(1), "Core RF investigation works without ENV III.", kMuted);
}
void environment_touch(int x, int y) {
  for (int i = 0; i < 3; ++i) {
    if (!tapped(window_button(i), x, y)) continue;
    g_env_window = i;
    g_env_cursor = -1;   // a column means a different moment in another window
    return;
  }
  if (!kChartTouch.contains(x, y)) return;
  const int column = x - chart(0).x;
  g_env_cursor = g_env_cursor >= 0 && std::abs(column - g_env_cursor) <= 12 ? -1 : column;
  g_env_cursor_win = env_window_index();
  paint_again();
}

// ---- EVENTS ----
void ev_reset() {
  g_ev_has_sel = false;
  g_ev_sel_seq = 0;
  g_ev_offset = 0;
  g_ev_total = g_events ? g_events->total() : 0;
}
// A page that is not the newest keeps its place as events arrive.
void ev_sync() {
  if (!g_events) return;
  const uint32_t total = g_events->total();
  if (total < g_ev_total) { g_ev_has_sel = false; g_ev_offset = 0; }   // the model was reset
  else if (total > g_ev_total && g_ev_offset > 0) g_ev_offset += total - g_ev_total;
  g_ev_total = total;
  const size_t count = g_events->count();
  g_ev_offset = std::min(g_ev_offset, count > kEventRows ? count - kEventRows : 0);
}
// The event the detail page describes: the tapped one while it is still in the ring, otherwise the newest.
const Event* ev_detail() {
  if (!g_events || !g_events->count()) return nullptr;
  const Event* e = g_ev_has_sel ? ev_find(g_ev_sel_seq) : nullptr;
  return e ? e : g_events->newest(0);
}
const char* audio_baseline_text() {
  return !g->snap.audio_available ? "AUDIO: NOT FLOWING" : g->snap.audio_baseline_ready ? "AUDIO BASELINE READY" : "AUDIO BASELINE WARMING";
}
uint16_t audio_baseline_color() {
  return !g->snap.audio_available ? kMuted : g->snap.audio_baseline_ready ? kGreen : kYellow;
}

void event_detail(const Event& e) {
  char text[128], clock[16], suffix[64], where[24];
  snprintf(text, sizeof(text), "EVENT #%lu  %s", static_cast<unsigned long>(e.sequence), kind_name(e.kind));
  frame(text, "EVENT LOG", "BACK");
  int row = 0;
  const auto next = [&](uint16_t color) { line(detail_line(row++), text, color, kBody); };
  format_clock(e.unix_time, e.monotonic_ms, clock, sizeof(clock));
  snprintf(text, sizeof(text), e.unix_time ? "TIME %s UTC" : "TIME %s since boot (clock not set)", clock);
  next(TFT_WHITE);
  if (e.frequency_hz) snprintf(where, sizeof(where), "%.3f MHz", e.frequency_hz / 1e6);
  else strlcpy(where, "no receiver", sizeof(where));
  const double value = e.value, base = e.reference, rise = e.value - e.reference, limit = e.threshold;
  switch (e.kind) {
    case Kind::rf_rise:
    case Kind::audio_burst:
      snprintf(text, sizeof(text), "%.1f dBFS  base %.1f", value, base);
      next(TFT_WHITE);
      snprintf(text, sizeof(text), "%+.1f dB (limit +%.0f)", rise, limit);
      next(TFT_WHITE);
      snprintf(text, sizeof(text), "%s%s", where, band_suffix(e.frequency_hz, suffix, sizeof(suffix)));
      next(kMuted);
      snprintf(text, sizeof(text), "sensitivity %s", sensitivity_name(e.sensitivity));
      next(kMuted);
      break;
    case Kind::temperature_change:
    case Kind::humidity_change:
    case Kind::pressure_change:
      snprintf(text, sizeof(text), "%.2f %s  base %.2f", value,
               e.kind == Kind::temperature_change ? "C" : e.kind == Kind::humidity_change ? "%RH" : "hPa", base);
      next(TFT_WHITE);
      snprintf(text, sizeof(text), "%+.2f (limit %.2f)", rise, limit);
      next(TFT_WHITE);
      strlcpy(text, "ENV III on Port A. Held away from", sizeof(text));
      next(kMuted);
      strlcpy(text, "its baseline, in either direction.", sizeof(text));
      next(kMuted);
      snprintf(text, sizeof(text), "sensitivity %s", sensitivity_name(e.sensitivity));
      next(kMuted);
      break;
    case Kind::manual_marker:
      strlcpy(text, "Marked by you. No measurement attached.", sizeof(text));
      next(TFT_WHITE);
      snprintf(text, sizeof(text), "%s%s", where, band_suffix(e.frequency_hz, suffix, sizeof(suffix)));
      next(kMuted);
      break;
    case Kind::sweep_start:
      snprintf(text, sizeof(text), "%.3f-%.3f MHz", e.frequency_hz / 1e6, e.sweep_end_hz / 1e6);
      next(TFT_WHITE);
      snprintf(text, sizeof(text), "step %.0f kHz", e.sweep_step_hz / 1e3);
      next(TFT_WHITE);
      snprintf(text, sizeof(text), "dwell %lu ms  settle %lu ms", static_cast<unsigned long>(e.sweep_dwell_ms),
               static_cast<unsigned long>(e.sweep_settle_ms));
      next(kMuted);
      break;
    case Kind::sweep_stop:
      snprintf(text, sizeof(text), "%lu hops  %.1f s not observed", static_cast<unsigned long>(e.sweep_hops),
               e.sweep_unobserved_ms / 1000.0);
      next(TFT_WHITE);
      break;
    default: break;
  }
  if (e.source == Source::sweep) return;   // generated schedule records carry no clips
  const int clip = clip_for_event(e.sequence);
  button(cell(kDetailButtons, 0, 3), "SCRUB", kCyan);
  button(cell(kDetailButtons, 1, 3), "VIEW CLIP", clip >= 0 ? kGreen : kCyan, clip >= 0);
  button(cell(kDetailButtons, 2, 3), "VEIL-26", kViolet);   // the symbols derived from this event, if analysed
  if (clip >= 0) snprintf(text, sizeof(text), "Clip: %s", g->snap.clips[clip].name);
  else strlcpy(text, event_has_clip(e.sequence) ? "Older clip not listed" : "No clip for this event", sizeof(text));
  line(kDetailClip, text, clip >= 0 ? kGreen : kMuted, kBody);
}

void detection() {
  const Sensitivity sens = g_events ? g_events->sensitivity() : Sensitivity::standard;
  const bool rf_ready = g_events && g_events->baseline_ready();
  char text[40];
  frame("DETECTION", "EVENT LOG", "BACK");
  line(detect_line(0), "AUTO: RF RISE + AUDIO RISE", kCyan, kBody);
  snprintf(text, sizeof(text), "Threshold +%.0f dB", static_cast<double>(rf_rise_threshold_db(sens)));
  line(detect_line(1), text, TFT_WHITE, kTitle);
  line(detect_line(2), rf_ready ? "RF BASELINE READY" : "RF BASELINE WARMING", rf_ready ? kGreen : kYellow, kBody);
  line(detect_line(3), audio_baseline_text(), audio_baseline_color(), kBody);
  line(kSensLabel, "SENSITIVITY", kMuted);
  for (int i = 0; i < 3; ++i) {
    const bool selected = static_cast<int>(sens) == i;
    button(cell(kSensitivity, i, 3), sensitivity_name(static_cast<Sensitivity>(i)), selected ? kGreen : kCyan, true, nullptr,
           selected ? kGreen : TFT_WHITE);
  }
  button(kMark, "MARK EVENT", kRed, g_events != nullptr);
  button(kControlRun, "CONTROL RUN", kCyan, g_events != nullptr);
  button(kChime, g->snap.chime_on ? "CHIME ON" : "CHIME OFF", g->snap.chime_on ? kGreen : kCyan);
}

void events() {
  if (g_sub == Sub::detection) return detection();
  if (g_sub == Sub::event_detail)
    if (const Event* e = ev_detail()) return event_detail(*e);
  const size_t count = g_events ? g_events->count() : 0;
  char text[112] = "EVENT LOG";
  if (count)
    snprintf(text, sizeof(text), "EVENT LOG / %u-%u OF %u", static_cast<unsigned>(g_ev_offset + 1),
             static_cast<unsigned>(std::min(count, g_ev_offset + kEventRows)), static_cast<unsigned>(count));
  line({kEventTitle.x, kEventTitle.y, 256, kEventTitle.h}, text, kCyan);
  line({kEventTitle.x + 262, kEventTitle.y, kEventTitle.w - 262, kEventTitle.h}, count ? "Tap an event for details" : "", kMuted,
       kSmall, kBg, middle_right);
  const bool rf_ready = g_events && g_events->baseline_ready();
  snprintf(text, sizeof(text), "+%.0f dB", static_cast<double>(rf_rise_threshold_db(g_events ? g_events->sensitivity() : Sensitivity::standard)));
  line({kEventState.x, kEventState.y, 60, kEventState.h}, text);
  line({kEventState.x + 66, kEventState.y, 178, kEventState.h}, rf_ready ? "RF BASELINE READY" : "RF BASELINE WARMING",
       rf_ready ? kGreen : kYellow);
  line({kEventState.x + 250, kEventState.y, kEventState.w - 250, kEventState.h}, audio_baseline_text(), audio_baseline_color(),
       kSmall, kBg, middle_right);
  if (!count) line({X, 190, W, 40}, "NO EVENTS RECORDED", kMuted, kTitle, kBg, middle_center);
  for (int i = 0; i < kEventRows; ++i) {
    const Event* e = g_ev_offset + i < count ? g_events->newest(g_ev_offset + i) : nullptr;
    if (!e) continue;   // the row count is part of the page's structure
    const Rect r = event_row(i);
    const bool chosen = g_ev_has_sel && e->sequence == g_ev_sel_seq, clip = event_has_clip(e->sequence);
    format_event_row(*e, text, sizeof(text));
    if (!changed(sig(r).add(text).add(chosen).add(clip))) continue;
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, chosen ? kGreen : kEdge);
    const int width = r.w - 20;
    cui::text_fit(text, r.x + 10, clip ? r.y + 15 : r.cy(), width,
                  e->source == Source::manual ? kViolet : e->source == Source::sweep ? kMuted : TFT_WHITE, fitting(text, width, kBody));
    if (clip) cui::text("CLIP SAVED", r.x + 10, r.y + 33, kGreen, kSmall, middle_left);
  }
  button(cell(kEventNav, 0, 4), "NEWER", kCyan, g_ev_offset > 0);
  button(cell(kEventNav, 1, 4), "OLDER", kCyan, g_ev_offset + kEventRows < count);
  button(cell(kEventNav, 2, 4), "MARK EVENT", kRed, g_events != nullptr);
  button(cell(kEventNav, 3, 4), "DETECTION", kCyan);
}

Action detail_touch(int x, int y) {
  const Event* e = ev_detail();
  if (kClose.contains(x, y)) go(g_page);
  if (e == nullptr || e->source == Source::sweep) return {};
  const uint32_t sequence = e->sequence;
  if (cell(kDetailButtons, 0, 3).contains(x, y)) {
    go(g_page, Overlay::scrub, g_sub);
    return {ActionKind::scrub_open, static_cast<int32_t>(sequence)};
  }
  if (cell(kDetailButtons, 2, 3).contains(x, y)) {
    go(g_page, Overlay::veil, g_sub);
    return {ActionKind::veil_open, static_cast<int32_t>(sequence)};
  }
  const int clip = clip_for_event(sequence);
  if (clip >= 0 && cell(kDetailButtons, 1, 3).contains(x, y)) {
    g->snap.selected_clip = static_cast<uint8_t>(clip);   // shown at once; the app confirms it in its next snapshot
    g->snap.verify_state = 0;
    go(Page::review);
    return {ActionKind::select_clip, clip};
  }
  return {};
}
Action detection_touch(int x, int y, uint32_t now_ms) {
  if (kClose.contains(x, y)) go(g_page);
  else if (tapped(kChime, x, y)) return {ActionKind::toggle_chime, 0};
  else if (kControlRun.contains(x, y)) go(g_page, Overlay::control, g_sub);
  else if (tapped(kMark, x, y)) g_events->mark_manual(now_ms, g->snap.unix_time, g->snap.frequency_hz);
  for (int i = 0; g_sub == Sub::detection && i < 3; ++i)
    if (tapped(cell(kSensitivity, i, 3), x, y)) g_events->set_sensitivity(static_cast<Sensitivity>(i));
  return {};
}
Action events_touch(int x, int y, uint32_t now_ms) {
  if (g_events == nullptr) return {};
  if (g_sub == Sub::detection) return detection_touch(x, y, now_ms);
  if (g_sub == Sub::event_detail) return detail_touch(x, y);
  ev_sync();
  const size_t count = g_events->count();
  for (int i = 0; i < kEventRows; ++i) {
    if (!event_row(i).contains(x, y)) continue;
    if (const Event* e = g_ev_offset + i < count ? g_events->newest(g_ev_offset + i) : nullptr) {
      g_ev_has_sel = true;
      g_ev_sel_seq = e->sequence;
      go(g_page, Overlay::none, Sub::event_detail);
    }
    return {};
  }
  if (tapped(cell(kEventNav, 0, 4), x, y)) g_ev_offset = g_ev_offset > kEventRows ? g_ev_offset - kEventRows : 0;
  else if (tapped(cell(kEventNav, 1, 4), x, y)) {
    if (g_ev_offset + kEventRows < count) g_ev_offset += kEventRows;   // ev_sync() stops it at the oldest page
  } else if (tapped(cell(kEventNav, 2, 4), x, y)) g_events->mark_manual(now_ms, g->snap.unix_time, g->snap.frequency_hz);
  else if (cell(kEventNav, 3, 4).contains(x, y)) go(g_page, Overlay::none, Sub::detection);
  return {};
}

// ---- REVIEW ----
void counts(const Rect& r, const char* second, const char* third, uint32_t a, uint32_t b, uint32_t c, bool warn) {
  char text[80];
  snprintf(text, sizeof(text), "Saved %lu  %s %lu  %s %lu", static_cast<unsigned long>(a), second, static_cast<unsigned long>(b),
           third, static_cast<unsigned long>(c));
  line(r, text, warn ? kYellow : TFT_WHITE, kSmall, kPanel);
}
void archive() {
  const Snapshot& s = g->snap;
  box(kLogCard);
  box(kClipCard);
  box(kMicCard);
  const int x = X + 10, w = W - 20;
  if (g_full) {
    cui::text("EVENT LOG (JSONL)", x, kLogCard.y + 11, kMuted, kSmall, middle_left);
    cui::text("RECEIVER CLIPS (RADIO AUDIO)", x, kClipCard.y + 11, kMuted, kSmall, middle_left);
    cui::text("MICROPHONE CLIPS (ROOM AUDIO)", x, kMicCard.y + 11, kMuted, kSmall, middle_left);
  }
  line({x, kLogCard.y + 20, w, 26}, recorder_text(s.recorder_state), recorder_color(s.recorder_state), kTitle, kPanel);
  counts({x, kLogCard.y + 48, w, 16}, "Lost", "Dropped", s.recorder_saved, s.recorder_missing, s.recorder_dropped,
         s.recorder_missing || s.recorder_dropped);
  const char* clip_text = !s.clips_enabled ? "OFF" : s.clip_state == 1 ? "CAPTURING" : s.clip_state == 2 ? "WRITING" : "READY";
  line({x, kClipCard.y + 28, 230, 30}, clip_text, s.clips_enabled ? (s.clip_state ? kYellow : kGreen) : kMuted, kTitle, kPanel);
  button(kClipSwitch, s.clips_enabled ? "CLIPS ON" : "CLIPS OFF", s.clips_enabled ? kGreen : kCyan);
  counts({x, kClipCard.y + 76, w, 16}, "Failed", "Skipped", s.clips_saved, s.clips_failed, s.clips_refused, s.clips_failed != 0);
  const uint8_t m = s.mic_state;
  const char* mic_text = m == 0 ? "OFF"
                         : m == 1 ? (s.mic_clip_state == 1 ? "CAPTURING" : s.mic_clip_state == 2 ? "WRITING" : "LISTENING")
                         : m == 2 ? "PAUSED: SPEAKER ON" : "FAILED";
  line({x, kMicCard.y + 28, 230, 30}, mic_text, m == 0 ? kMuted : m == 2 ? kYellow : kRed, m == 2 ? kBody : kTitle, kPanel);
  button(kMicSwitch, m == 1 || m == 2 ? "STOP MIC" : "START MIC", m == 1 || m == 2 ? kRed : kCyan);
  counts({x, kMicCard.y + 76, w, 16}, "Failed", "Skipped", s.mic_clips_saved, s.mic_clips_failed, s.mic_clips_refused,
         s.mic_clips_failed != 0);
  line({x, kMicCard.y + 95, w, 16}, s.mic_error, kYellow, kSmall, kPanel);
}
void evidence() {
  const Snapshot& s = g->snap;
  char text[96];
  if (!s.clip_count) {
    line({X, 130, W, 30}, "NO CLIPS THIS SESSION", kMuted, kTitle);
    paragraph({X, 180, W, 48}, "A clip is saved when an event fires: 5 s before and 5 s after the event.", kMuted, 24, kBody);
    paragraph({X, 240, W, 72}, "Radio clips are the demodulated audio; mic clips are the room, never mixed.", kMuted, 24, kBody);
    return;
  }
  const uint8_t selected = std::min<uint8_t>(s.selected_clip, static_cast<uint8_t>(s.clip_count - 1));
  for (uint8_t i = 0; i < s.clip_count && i < kClipInfoCount; ++i) {
    const ClipInfo& c = s.clips[i];
    const Rect r = clip_row(i);
    const bool chosen = i == selected;
    snprintf(text, sizeof(text), "%u %s   %u.%u s%s", static_cast<unsigned>(i + 1), c.mic ? "MIC" : "RADIO",
             static_cast<unsigned>(c.duration_ds / 10), static_cast<unsigned>(c.duration_ds % 10), c.truncated ? "  TRUNCATED" : "");
    if (!changed(sig(r).add(text).add(c.name).add(chosen))) continue;
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, chosen ? (c.mic ? kRed : kGreen) : kEdge);
    const uint16_t color = c.truncated ? kYellow : chosen ? TFT_WHITE : kMuted;
    cui::text_fit(c.name, r.x + 12, r.y + 14, r.w - 24, color, fitting(c.name, r.w - 24, kBody));
    cui::text_fit(text, r.x + 12, r.y + 33, r.w - 24, color, kSmall);
  }
  const ClipInfo& c = s.clips[selected];
  if (c.mic)
    snprintf(text, sizeof(text), "ROOM MIC  speaker %s%s", c.speaker_on ? "ON" : "MUTED", c.truncated ? "  TRUNCATED" : "");
  else
    snprintf(text, sizeof(text), "%s  %.3f MHz  speaker %s%s", c.demod, c.frequency_hz / 1e6, c.speaker_on ? "ON" : "MUTED",
             c.truncated ? "  TRUNCATED" : "");
  line(clip_line(0), text, c.truncated ? kYellow : TFT_WHITE);
  snprintf(text, sizeof(text), "sha256 %s...", c.sha16);
  line(clip_line(1), text, kMuted);
  const uint8_t v = s.verify_state, rp = s.replay_state;
  line(clip_line(2), v == 1 ? "VERIFYING..." : v == 2 ? "VERIFIED: file on the card matches"
                     : v == 3 ? "MISMATCH: file differs from its hash" : v == 4 ? "FILE MISSING from the card" : "NOT RE-CHECKED YET",
       v == 2 ? kGreen : (v == 3 || v == 4) ? kRed : v == 1 ? kYellow : kMuted);
  button(cell(kClipButtons, 0, 2), "VERIFY SELECTED", kCyan, v != 1 && rp != 1 && rp != 2);
  button(cell(kClipButtons, 1, 2), rp == 2 ? "STOP REPLAY" : rp == 1 ? "LOADING..." : "PLAY SELECTED", rp == 2 ? kRed : kGreen,
         rp != 1);
  line(kReplayState, rp == 2 ? "PLAYING through the speaker; mic paused" : rp == 1 ? "Reading the clip and checking its hash"
                     : rp == 3 ? s.replay_note : "Plays only if its hash matches the card.",
       rp == 2 ? kGreen : rp == 3 ? kYellow : kMuted);
  line(kReplayNote, "Replay mutes the radio audio while it plays.", kMuted);
}
void review() {
  const bool log = g_sub == Sub::archive;
  button(cell(kReviewTabs, 0, 2), "EVIDENCE REVIEW", log ? kCyan : kGreen, true, nullptr, log ? TFT_WHITE : kGreen);
  button(cell(kReviewTabs, 1, 2), "SESSION ARCHIVE", log ? kGreen : kCyan, true, nullptr, log ? kGreen : TFT_WHITE);
  if (log) archive();
  else evidence();
}
Action review_touch(int x, int y) {
  const Snapshot& s = g->snap;
  for (int i = 0; i < 2; ++i) {
    if (!cell(kReviewTabs, i, 2).contains(x, y)) continue;
    const Sub next = i ? Sub::archive : Sub::none;
    if (next != g_sub) go(g_page, Overlay::none, next);
    return {};
  }
  if (g_sub == Sub::archive) {
    if (tapped(kClipSwitch, x, y)) return {ActionKind::toggle_clips, 0};
    if (tapped(kMicSwitch, x, y)) return {ActionKind::toggle_mic, 0};
    return {};
  }
  for (uint8_t i = 0; i < s.clip_count && i < kClipInfoCount; ++i)
    if (clip_row(i).contains(x, y)) {
      if (g->snap.selected_clip != i) {
        g->snap.selected_clip = i;   // shown at once; the app confirms it in its next snapshot
        g->snap.verify_state = 0;
        paint_again();
      }
      return {ActionKind::select_clip, i};
    }
  if (!s.clip_count) return {};
  const uint8_t rp = s.replay_state;
  if (s.verify_state != 1 && rp != 1 && rp != 2 && tapped(cell(kClipButtons, 0, 2), x, y)) return {ActionKind::verify_clip, 0};
  if (rp != 1 && tapped(cell(kClipButtons, 1, 2), x, y)) return {rp == 2 ? ActionKind::stop_replay : ActionKind::play_clip, 0};
  return {};
}

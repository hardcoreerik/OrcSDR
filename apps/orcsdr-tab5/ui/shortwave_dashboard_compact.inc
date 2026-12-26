// 480x480 view of the Shortwave dashboard (CoreP4X). Included by shortwave_dashboard.cpp, which owns the state, the
// text entry and the keypad: only drawing and touch differ from the 1280x720 screen.

namespace {

using namespace cui;
using namespace layout;
using ui::RedrawGuard;
using ui::Signature;

constexpr const char* kTabNames[kTabCount] = {"LIVE", "ON AIR", "HUNT", "MEMORY", "LOGBOOK"};
constexpr uint32_t kLevelIntervalMs = 200;
constexpr int kFilterGrabPx = 18;
constexpr uint32_t kMinTuneHz = 24000, kMaxTuneHz = 30000000;

EXT_RAM_BSS_ATTR RedrawGuard g_guard[16];
uint32_t g_level_ms = 0;
// The filter edge being dragged: where it was grabbed, which side, and the width at that moment.
int g_grab_x = 0, g_grab_side = 1;
uint32_t g_grab_hz = 0;

using ReceiverControl = receiver_controls::Control;
receiver_controls::Item control_item(ReceiverControl control) { return receiver_controls::item(control, g_snapshot.controls); }
bool available(const receiver_controls::Item& item) {
  return item.availability == receiver_controls::Availability::enabled;
}
bool storage_ready() { return g_snapshot.storage_status == StorageStatus::ready; }

ScopeView scope_view() {
  const Scope area = layout::scope(g_tuner_drawer_open);
  const int32_t half = static_cast<int32_t>(g_snapshot.filter_bandwidth_hz / 2);
  return {area.plot, area.waterfall, waterfall_style::Screen::shortwave, g_snapshot.frequency_hz, g_snapshot.span_hz,
          -half, half, false};
}

// The Tab5 button: green when active, grey when it cannot be used. A second line keeps long labels legible.
void control(const Rect& r, const char* top, const char* bottom, bool selected, bool enabled = true,
             const Font* font = kSmall) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, selected && enabled ? 0x1264 : kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, !enabled ? TFT_DARKGREY : selected ? kGreen : kCyan);
  const uint16_t color = enabled ? TFT_WHITE : kMuted;
  if (bottom == nullptr) {
    text(top, r.cx(), r.cy(), color, font);
    return;
  }
  text(top, r.cx(), r.cy() - 9, color, kSmall);
  text(bottom, r.cx(), r.cy() + 9, color, kSmall);
}

// Shows a button as pressed while its (blocking) storage work runs; the next update draws the outcome.
void show_pressed(const Rect& r, const char* title, RedrawGuard& guard) {
  if (g_self_check_running) return;
  button(r, title, kGreen, true, kSmall);
  guard.invalidate();
}

void empty_card(const Rect& r, const char* title, uint16_t color, const char* detail) {
  card(r);
  text(title, r.cx(), r.y + 54, color, kBody);
  text_wrapped(detail, r.cx(), r.y + 94, r.w - 36, 24, 3, TFT_WHITE, kBody);
}

// ---- LIVE ----
void draw_frequency() {
  const uint32_t hz = g_snapshot.frequency_hz;
  if (!g_guard[0].changed(Signature().add(hz))) return;
  const Rect& r = kFrequencyEntry;
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, kCyan);
  char value[64];
  snprintf(value, sizeof(value), "%lu.%03lu.%03lu", static_cast<unsigned long>(hz / 1000000u),
           static_cast<unsigned long>((hz / 1000u) % 1000u), static_cast<unsigned long>(hz % 1000u));
  text(value, r.x + 268, r.y + 22, TFT_WHITE, kLarge, middle_right);
  text("MHz", r.x + 276, r.y + 28, TFT_WHITE, kBody, middle_left);
  const BroadcastBand* broadcast = band_for(hz);
  const ModeGuide guide = mode_guide_for(hz);
  snprintf(value, sizeof(value), "%s  |  %s %s", broadcast ? broadcast->label : region_label(region_for(hz)),
           guide.likely_mode, guide.supported_now ? "READY" : "GUIDE");
  text(value, r.cx(), r.y + 43, guide.supported_now ? kGreen : kYellow, kSmall);
}

void draw_controls() {
  const Snapshot& s = g_snapshot;
  char value[32], detail[32];
  if (g_guard[1].changed(Signature().add(s.step_hz))) {
    snprintf(value, sizeof(value), "STEP %lu Hz", static_cast<unsigned long>(s.step_hz));
    control(kStep, value, nullptr, false);
  }
  const bool ssb = ssb_mode();
  if (g_guard[2].changed(Signature().add(ssb).add(s.filter_bandwidth_hz).add(s.clarifier_hz))) {
    snprintf(value, sizeof(value), "FILTER %.1f kHz", static_cast<double>(s.filter_bandwidth_hz) / 1000.0);
    if (ssb) {   // the SSB passband is fixed: these three trim the pitch instead
      snprintf(detail, sizeof(detail), "CLAR %+d Hz", static_cast<int>(s.clarifier_hz));
      control(kFilterDown, "-", nullptr, false, true, kTitle);
      control(kFilterValue, "", nullptr, false, false);
      text(detail, kFilterValue.cx(), kFilterValue.cy() - 9, kCyan, kSmall);
      text(value, kFilterValue.cx(), kFilterValue.cy() + 9, kMuted, kSmall);
      control(kFilterUp, "+", nullptr, false, true, kTitle);
    } else {
      control(kFilterDown, "<", nullptr, false, true, kTitle);
      control(kFilterValue, value, nullptr, false);
      control(kFilterUp, ">", nullptr, false, true, kTitle);
    }
  }
  if (g_guard[3].changed(Signature().add(s.mode).add(s.mode_auto))) {
    snprintf(value, sizeof(value), s.mode_auto ? "AUTO %s" : "%s", s.mode);
    control(kMode, value, nullptr, ssb);
  }
  const bool clean = clean_preset_active();
  if (g_guard[4].changed(Signature().add(clean))) control(kClean, "CLEAN", nullptr, clean);
  const bool boost = control_item(ReceiverControl::audio_boost).active;
  if (g_guard[5].changed(Signature().add(boost))) control(kBoost, "BOOST", nullptr, boost);
  const auto nr = s.dsp.noise_reduction;
  if (g_guard[6].changed(Signature().add(static_cast<int>(nr))))
    control(kNoiseReduction, "NR", nr == audio_dsp::NoiseReduction::off ? "OFF"
            : nr == audio_dsp::NoiseReduction::low ? "LOW" : "HIGH", nr != audio_dsp::NoiseReduction::off);
  if (g_guard[7].changed(Signature().add(s.dsp.auto_notch))) control(kNotch, "NOTCH", nullptr, s.dsp.auto_notch);
  const bool open = s.dsp.squelch != audio_dsp::SquelchMode::off && s.dsp_metrics.squelch_open;
  if (g_guard[8].changed(Signature().add(static_cast<int>(s.dsp.squelch)).add(s.dsp.squelch_dbfs).add(open))) {
    snprintf(value, sizeof(value), "%d dB", static_cast<int>(s.dsp.squelch_dbfs));
    control(kSquelch, "SQL", s.dsp.squelch == audio_dsp::SquelchMode::off ? "OFF"
            : s.dsp.squelch == audio_dsp::SquelchMode::automatic ? "AUTO" : value, open);
  }
}

// The level moves constantly: repaint it a few times a second at most.
bool level_due(RedrawGuard& guard) {
  const uint32_t now = millis();
  if (now - g_level_ms < kLevelIntervalMs) return false;
  if (!guard.changed(Signature().add(g_snapshot.running).add(g_snapshot.span_hz)
                         .add(static_cast<int>(lroundf(g_snapshot.relative_dbfs * 10.0f)))
                         .add(g_snapshot.clipping_percent > 0.1f)))
    return false;
  g_level_ms = now;
  return true;
}
uint16_t level_color() {
  return g_snapshot.clipping_percent > 0.1f ? TFT_RED : g_snapshot.running ? kGreen : TFT_ORANGE;
}

void draw_status() {
  if (!level_due(g_guard[9])) return;
  char value[96];
  snprintf(value, sizeof(value), "%s  |  %+.1f dBFS  |  %lu kHz span%s", g_snapshot.running ? "LIVE IQ" : "WAITING",
           static_cast<double>(g_snapshot.relative_dbfs), static_cast<unsigned long>(g_snapshot.span_hz / 1000u),
           g_snapshot.clipping_percent > 0.1f ? "  |  CLIP" : "");
  clear(kStatus);
  text(value, kStatus.cx(), kStatus.cy(), level_color(), kSmall);
}

void draw_drawer_static() {
  card(kDrawer);
  control(kDrawerClose, "CLOSE", nullptr, false);
}

void draw_drawer() {
  const Snapshot& s = g_snapshot;
  const auto tuner = control_item(ReceiverControl::tuner_agc);
  const auto rtl = control_item(ReceiverControl::rtl_agc);
  const auto gain = control_item(ReceiverControl::rf_gain);
  char value[64];
  if (g_guard[1].changed(Signature().add(static_cast<int>(s.controls.route)).add(s.device).add(s.driver_ready))) {
    clear(kRoute, kPanel);
    text(route_name(s.controls.route), kRoute.x, kRoute.cy(), kGreen, kSmall, middle_left);
    text_fit(s.device[0] ? s.device : "NO RTL-SDR", kRoute.x + kRoute.w, kRoute.cy(), kRoute.w - 170,
             s.driver_ready ? TFT_WHITE : TFT_ORANGE, kSmall, middle_right);
  }
  if (g_guard[2].changed(Signature().add(tuner.active).add(available(tuner))))
    control(kTunerAgc, "TUNER AGC", nullptr, tuner.active, available(tuner));
  if (g_guard[3].changed(Signature().add(rtl.active).add(available(rtl))))
    control(kRtlAgc, "RTL AGC", nullptr, rtl.active, available(rtl));
  if (level_due(g_guard[4])) {   // the status line is under the drawer; the level matters most while setting gain
    clear(kDrawerLevel, kPanel);
    snprintf(value, sizeof(value), "%s %+.1f dBFS%s", s.running ? "LIVE IQ" : "WAITING",
             static_cast<double>(s.relative_dbfs), s.clipping_percent > 0.1f ? "  CLIP" : "");
    text(value, kDrawerLevel.cx(), kDrawerLevel.cy(), level_color(), kSmall);
  }
  if (g_guard[5].changed(Signature().add(available(gain)).add(available(tuner)).add(available(rtl)).add(gain.explanation)
                             .add(tuner.explanation).add(rtl.explanation))) {
    clear(kGainLabel, kPanel);
    text("RF GAIN", kGainLabel.x, kGainLabel.cy(), available(gain) ? kCyan : kMuted, kSmall, middle_left);
    clear(kGainValue, kPanel);
    clear(kGainArea, kPanel);
    g_guard[6].invalidate();
    int line = available(gain) ? 2 : 0;   // the slider takes the first two lines
    const auto note = [&](const char* note_text, uint16_t color) {
      text_fit(note_text, 240, drawer_line_y(line++), kGainArea.w, color, kSmall, middle_center);
    };
    if (available(gain)) note("Tap TUNER AGC for auto; drag for manual", TFT_LIGHTGREY);
    const auto explain = [&](const receiver_controls::Item& item) {
      if (available(item)) return;
      snprintf(value, sizeof(value), "%s: %s", item.label, item.explanation);
      note(value, kMuted);
    };
    explain(tuner);
    explain(rtl);
    explain(gain);
    if (!available(gain)) {
      note("This receiver route has no tuner gain stage", TFT_LIGHTGREY);
      note("RTL AGC remains available when supported", TFT_LIGHTGREY);
    }
  }
  if (!available(gain)) return;
  if (g_guard[6].changed(Signature().add(s.controls.tuner_agc).add(s.controls.gain_tenth_db).add(s.gain_step_count))) {
    snprintf(value, sizeof(value), "%s %.1f dB", s.controls.tuner_agc ? "AUTO" : "MANUAL",
             static_cast<double>(s.controls.gain_tenth_db) / 10.0);
    clear(kGainValue, kPanel);
    text(value, kGainValue.x + kGainValue.w, kGainValue.cy(), s.controls.tuner_agc ? kGreen : TFT_WHITE, kSmall,
         middle_right);
    clear({kGainTrack.x - 10, kGainTrack.y - 4, kGainTrack.w + 20, kGainTrack.h + 8}, kPanel);
    const float fraction = s.gain_step_count > 1
        ? static_cast<float>(nearest_gain_step()) / static_cast<float>(s.gain_step_count - 1) : 0.0f;
    slider(kGainTrack, fraction, s.controls.tuner_agc ? kMuted : kGreen);
  }
}

void draw_scale() {
  const Snapshot& s = g_snapshot;
  if (!g_guard[10].changed(Signature().add(s.frequency_hz).add(s.span_hz))) return;
  constexpr size_t kTicks = 5;
  const Rect r = layout::scope(g_tuner_drawer_open).scale;
  clear(r);
  for (size_t tick = 0; tick < kTicks; ++tick) {
    char value[16];
    snprintf(value, sizeof(value), "%.3f",
             static_cast<double>(spectrum_tick_frequency(s.frequency_hz, s.span_hz, tick, kTicks)) / 1.0e6);
    text(value, r.x + static_cast<int>(tick) * (r.w - 1) / static_cast<int>(kTicks - 1), r.cy(),
         tick == kTicks / 2 ? kCyan : TFT_LIGHTGREY, kSmall,
         tick == 0 ? middle_left : tick + 1 == kTicks ? middle_right : middle_center);
  }
}

void draw_live_static() {
  button(kFrequencyMinus, "-", kCyan, false, kTitle);
  button(kFrequencyPlus, "+", kCyan, false, kTitle);
  if (g_tuner_drawer_open) draw_drawer_static();
  else control(kTuner, "TUNER", nullptr, false);
  scope_static(scope_view());
  button(kZoomIn, "ZOOM IN");
  button(kZoomOut, "ZOOM OUT");
}

void draw_live() {
  draw_frequency();
  if (g_tuner_drawer_open) {
    draw_drawer();
  } else {
    draw_controls();
    draw_status();
  }
  draw_scale();
  if (g_guard[11].changed(Signature().add(g_snapshot.span_hz))) {
    char value[24];
    snprintf(value, sizeof(value), "SPAN %lu kHz", static_cast<unsigned long>(g_snapshot.span_hz / 1000u));
    clear(kSpan);
    text(value, kSpan.cx(), kSpan.cy(), kCyan, kBody);
  }
}

// ---- List pages ----
void draw_storage_status() {
  if (!g_guard[12].changed(Signature().add(storage_ready()))) return;
  clear(kStorage);
  text(storage_ready() ? "SD LIBRARY READY" : "SD LIBRARY UNAVAILABLE", kStorage.x + kStorage.w, kStorage.cy(),
       storage_ready() ? kGreen : TFT_ORANGE, kSmall, middle_right);
}

void draw_subtitle(const char* value) {
  text_fit(value, kSubtitle.x, kSubtitle.cy(), kSubtitle.w, kMuted, kSmall, middle_left);
}

// A two-line entry: what it is on top, whose it is below.
void entry(const Rect& r, const char* top, const char* bottom, bool selected) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, selected ? 0x1264 : kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, selected ? kGreen : kCyan);
  text_fit(top, r.x + 10, r.y + 17, r.w - 20, TFT_WHITE, kBody);
  text_fit(bottom, r.x + 10, r.y + r.h - 14, r.w - 20, TFT_LIGHTGREY, kSmall);
}

// The nth station scheduled now near the tuned frequency, or nullptr.
const StationCard* on_air_station(size_t row) {
  for (size_t i = 0; i < station_count(); ++i) {
    const StationCard* station = station_at(i);
    if (station && schedule_matches(*station, g_snapshot.frequency_hz, g_snapshot.utc_minute, g_snapshot.utc_weekday) &&
        row-- == 0)
      return station;
  }
  return nullptr;
}

void draw_on_air() {
  draw_storage_status();
  const bool utc = g_snapshot.utc_valid;
  const bool empty = !utc || on_air_station(0) == nullptr;
  if (g_guard[0].changed(Signature().add(utc).add(empty))) {
    clear(kOnAirList);
    for (int i = 0; i < kOnAirRows; ++i) g_guard[1 + i].invalidate();
    if (!utc)
      empty_card(kOnAirEmpty, "SET UTC TO USE ON AIR", TFT_ORANGE, "Schedules stay hidden until the device clock is valid.");
    else if (empty)
      empty_card(kOnAirEmpty, "NO MATCHING LOCAL SCHEDULE", TFT_ORANGE,
                 "Tune near a listed station frequency or use HUNT to explore.");
  }
  if (empty) return;
  for (int i = 0; i < kOnAirRows; ++i) {
    const StationCard* station = on_air_station(static_cast<size_t>(i));
    if (!g_guard[1 + i].changed(Signature().add(reinterpret_cast<uintptr_t>(station)))) continue;
    if (station == nullptr) {
      clear(on_air_row(i));
      continue;
    }
    char value[96];
    snprintf(value, sizeof(value), "%.3f MHz  %s", static_cast<double>(station->frequency_hz) / 1000000.0, station->station);
    entry(on_air_row(i), value, station->program, i == 0);
  }
}

void draw_hunt() {
  const Snapshot& s = g_snapshot;
  char value[64];
  if (g_guard[0].changed(Signature().add(g_hunt_band))) {
    const BroadcastBand* selected = band(g_hunt_band);
    snprintf(value, sizeof(value), "BAND  %s  %.3f-%.3f MHz", selected ? selected->label : "--",
             selected ? static_cast<double>(selected->min_hz) / 1000000.0 : 0.0,
             selected ? static_cast<double>(selected->max_hz) / 1000000.0 : 0.0);
    button(kBand, "", kGreen, true);
    text_fit(value, kBand.cx(), kBand.cy(), kBand.w - 12, TFT_WHITE, kBody, middle_center);
  }
  if (g_guard[1].changed(Signature().add(s.hunt_active))) {
    control(kStart, s.hunt_active ? "SCANNING" : "START", nullptr, s.hunt_active, true, kBody);
    control(kCancel, "CANCEL", nullptr, false, s.hunt_active, kBody);
  }
  if (g_guard[2].changed(Signature().add(s.hunt_step).add(s.hunt_total).add(s.hunt_active))) {
    snprintf(value, sizeof(value), "%u/%u", s.hunt_step, s.hunt_total);
    clear(kProgress);
    text(value, kProgress.cx(), kProgress.cy(), s.hunt_active ? kGreen : kMuted, kBody);
  }
  const int count = std::min<int>(s.hunt_candidate_count, kHuntResults);
  if (g_guard[3].changed(Signature().add(count == 0).add(count == 0 && s.hunt_active))) {
    clear(kHuntList);
    for (int i = 0; i < kHuntResults; ++i) g_guard[4 + i].invalidate();
    if (count == 0)
      empty_card(kHuntEmpty, s.hunt_active ? "LISTENING FOR PEAKS..." : "NO HUNT RESULTS YET",
                 s.hunt_active ? kGreen : TFT_WHITE, "Select a band, start the scan, then tap a result to listen.");
  }
  if (count == 0) return;
  for (int i = 0; i < kHuntResults; ++i) {
    const Rect r = result_rect(i);
    const Candidate& candidate = s.hunt_candidates[i];
    const bool found = i < count, tuned = found && candidate.frequency_hz == s.frequency_hz && !s.hunt_active;
    if (!g_guard[4 + i].changed(Signature().add(found).add(tuned).add(found ? candidate.frequency_hz : 0u)
                                    .add(found ? static_cast<int>(lroundf(candidate.level_dbfs * 10.0f)) : 0)))
      continue;
    if (!found) {
      clear(r);
      continue;
    }
    button(r, "", tuned ? kGreen : kCyan, tuned);
    snprintf(value, sizeof(value), "%d.  %.3f MHz", i + 1, static_cast<double>(candidate.frequency_hz) / 1000000.0);
    text(value, r.cx(), r.y + 26, TFT_WHITE, kBody);
    snprintf(value, sizeof(value), "%+.1f dBFS", static_cast<double>(candidate.level_dbfs));
    text(value, r.cx(), r.y + 52, TFT_LIGHTGREY, kBody);
  }
}

// The page row shared by MEMORY and LOGBOOK. Returns the first entry of the page.
size_t draw_pager(size_t count, size_t* page) {
  const size_t pages = page_count(count);
  *page = std::min(*page, pages - 1);
  if (g_guard[0].changed(Signature().add(*page).add(pages))) {
    control(kPageDown, "<", nullptr, false, *page > 0, kTitle);
    control(kPageUp, ">", nullptr, false, *page + 1 < pages, kTitle);
    char value[24];
    snprintf(value, sizeof(value), "%u / %u", static_cast<unsigned>(*page + 1), static_cast<unsigned>(pages));
    clear(kPageText);
    text("PAGE", kPageText.cx(), kPageText.cy() - 9, kMuted, kSmall);
    text(value, kPageText.cx(), kPageText.cy() + 9, kMuted, kSmall);
  }
  return *page * kRowsPerPage;
}

// Clears the list and shows the empty card when the list becomes empty (or stops being so). True when empty.
bool draw_list_empty(size_t count, const char* title, const char* detail) {
  if (g_guard[1].changed(Signature().add(count == 0))) {
    clear(kList);
    for (int i = 0; i < kRowsPerPage; ++i) g_guard[2 + i].invalidate();
    if (count == 0) empty_card(kListEmpty, title, TFT_WHITE, detail);
  }
  return count == 0;
}

void draw_memory() {
  draw_storage_status();
  if (g_guard[13].changed(Signature().add(storage_ready())))
    control(kSaveCurrent, "SAVE CURRENT", nullptr, true, storage_ready(), kBody);
  const size_t count = g_snapshot.memories ? g_snapshot.memories->size() : 0;
  const size_t first = draw_pager(count, &g_memory_page);
  if (draw_list_empty(count, "NO SHORTWAVE MEMORIES", "Tune a signal in LIVE, then save the current frequency here."))
    return;
  for (int row = 0; row < kRowsPerPage; ++row) {
    const size_t i = first + static_cast<size_t>(row);
    const Memory* memory = i < count ? g_snapshot.memories->at(i) : nullptr;
    Signature signature;
    signature.add(memory != nullptr);
    if (memory)
      signature.add(i).add(memory->frequency_hz).add(memory->mode).add(memory->station).add(memory->favorite)
          .add(memory->frequency_hz == g_snapshot.frequency_hz).add(g_delete_memory == i);
    if (!g_guard[2 + row].changed(signature)) continue;
    if (memory == nullptr) {
      clear(list_row(row));
      continue;
    }
    char value[48];
    snprintf(value, sizeof(value), "%u.  %.3f MHz  %s", static_cast<unsigned>(i + 1),
             static_cast<double>(memory->frequency_hz) / 1000000.0, memory->mode);
    entry(memory_text(row), value, memory->station[0] ? memory->station : "Unlabeled signal",
          memory->frequency_hz == g_snapshot.frequency_hz);
    control(row_favorite(row), memory->favorite ? "STAR" : "FAV", nullptr, memory->favorite);
    control(row_edit(row), "EDIT", nullptr, false);
    button(row_delete(row), g_delete_memory == i ? "CONFIRM" : "DELETE", g_delete_memory == i ? TFT_RED : kCyan,
           g_delete_memory == i, kSmall);
  }
}

void draw_logbook() {
  draw_storage_status();
  if (g_guard[13].changed(Signature().add(storage_ready()))) {
    control(kLogCurrent, "LOG CURRENT", nullptr, true, storage_ready());
    control(kExport, "EXPORT", "CSV + ADIF", false, storage_ready());
  }
  const size_t count = g_snapshot.logs ? g_snapshot.logs->size() : 0;
  const size_t first = draw_pager(count, &g_log_page);
  if (draw_list_empty(count, "NO RECEPTION LOGS", "Log what you actually heard; station identity may remain unknown."))
    return;
  for (int row = 0; row < kRowsPerPage; ++row) {
    const size_t i = first + static_cast<size_t>(row);
    const LogEntry* log = i < count ? g_snapshot.logs->at(i) : nullptr;
    Signature signature;
    signature.add(log != nullptr);
    if (log)
      signature.add(i).add(log->timestamp_utc).add(log->frequency_hz).add(log->mode).add(log->station)
          .add(static_cast<int>(lroundf(log->signal_dbfs * 10.0f))).add(g_delete_log == i);
    if (!g_guard[2 + row].changed(signature)) continue;
    if (log == nullptr) {
      clear(list_row(row));
      continue;
    }
    char value[64];
    snprintf(value, sizeof(value), "%.3f MHz  %s  %+.1f dBFS", static_cast<double>(log->frequency_hz) / 1000000.0,
             log->mode, static_cast<double>(log->signal_dbfs));
    entry(log_text(row), value, log->station[0] ? log->station : "Unidentified reception", false);
    control(row_edit(row), "EDIT", nullptr, false);
    button(row_delete(row), g_delete_log == i ? "CONFIRM" : "DELETE", g_delete_log == i ? TFT_RED : kCyan,
           g_delete_log == i, kSmall);
  }
}

void draw_dynamic() {
  if (g_self_check_running) return;
  switch (g_state.tab()) {
    case Tab::live: draw_live(); break;
    case Tab::on_air: draw_on_air(); break;
    case Tab::hunt: draw_hunt(); break;
    case Tab::memory: draw_memory(); break;
    case Tab::logbook: draw_logbook(); break;
  }
}

void draw_content() {
  if (g_self_check_running) return;
  M5.Display.clearScrollRect();
  for (auto& guard : g_guard) guard.invalidate();
  g_level_ms = millis() - kLevelIntervalMs;
  if (g_state.modal() == Modal::frequency) {
    freq_keypad::draw(kHeaderH, kBg, "ENTER SHORTWAVE FREQUENCY", "0.024 - 30.000", "MHz", g_entry);
    return;
  }
  if (g_state.modal() != Modal::none) {
    text_editor::draw();
    return;
  }
  clear({0, kHeaderH, 480, 480 - kHeaderH});
  switch (g_state.tab()) {
    case Tab::live: draw_live_static(); break;
    case Tab::on_air: draw_subtitle("Local schedules are suggestions, never decoded identity"); break;
    case Tab::hunt:
      draw_subtitle("Scan one broadcast band and keep the strongest candidates");
      button(kBandDown, "<", kCyan, false, kTitle);
      button(kBandUp, ">", kCyan, false, kTitle);
      break;
    case Tab::memory: draw_subtitle("Saved frequencies live on the SD card"); break;
    case Tab::logbook: draw_subtitle("Reception history and community-friendly exports"); break;
  }
  tabs(kTabNames, kTabCount, static_cast<int>(g_state.tab()));
  draw_dynamic();
}

// The page buttons of MEMORY and LOGBOOK. Turning the page also drops a pending delete.
bool touch_pager(int x, int y, size_t count, size_t* page, size_t* pending_delete) {
  const size_t pages = page_count(count);
  *page = std::min(*page, pages - 1);
  if (kPageDown.contains(x, y) && *page > 0) --*page;
  else if (kPageUp.contains(x, y) && *page + 1 < pages) ++*page;
  else return false;
  *pending_delete = SIZE_MAX;
  draw_dynamic();
  return true;
}

// First tap arms DELETE (it reads CONFIRM), the second one deletes. True when confirmed.
bool confirm_delete(size_t index, int row, size_t* pending_delete) {
  if (*pending_delete == index) {
    *pending_delete = SIZE_MAX;
    show_pressed(row_delete(row), "DELETING", g_guard[2 + row]);
    return true;
  }
  *pending_delete = index;
  draw_dynamic();
  return false;
}

Action touch_on_air(int x, int y) {
  if (!g_snapshot.utc_valid) return {};
  for (int i = 0; i < kOnAirRows; ++i) {
    if (!on_air_row(i).contains(x, y)) continue;
    const StationCard* station = on_air_station(static_cast<size_t>(i));
    if (station) return {ActionKind::tune_hz, static_cast<int32_t>(station->frequency_hz)};
  }
  return {};
}

Action touch_hunt(int x, int y) {
  if (kBandDown.contains(x, y) || kBandUp.contains(x, y)) {
    g_hunt_band = (g_hunt_band + (kBandUp.contains(x, y) ? 1 : band_count() - 1)) % band_count();
    draw_dynamic();
    return {};
  }
  if (kStart.contains(x, y) && !g_snapshot.hunt_active)
    return {ActionKind::hunt_start, static_cast<int32_t>(g_hunt_band)};
  if (kCancel.contains(x, y) && g_snapshot.hunt_active) return {ActionKind::hunt_cancel};
  const int count = g_snapshot.hunt_active ? 0 : std::min<int>(g_snapshot.hunt_candidate_count, kHuntResults);
  for (int i = 0; i < count; ++i)
    if (result_rect(i).contains(x, y))
      return {ActionKind::tune_hz, static_cast<int32_t>(g_snapshot.hunt_candidates[i].frequency_hz)};
  return {};
}

Action touch_memory(int x, int y) {
  const size_t count = g_snapshot.memories ? g_snapshot.memories->size() : 0;
  if (touch_pager(x, y, count, &g_memory_page, &g_delete_memory)) return {};
  if (storage_ready() && kSaveCurrent.contains(x, y)) {
    begin_memory_save();
    return {};
  }
  for (int row = 0; row < kRowsPerPage; ++row) {
    const size_t i = g_memory_page * kRowsPerPage + static_cast<size_t>(row);
    const Memory* memory = i < count ? g_snapshot.memories->at(i) : nullptr;
    if (memory == nullptr) break;
    if (memory_text(row).contains(x, y)) return {ActionKind::tune_hz, static_cast<int32_t>(memory->frequency_hz)};
    if (row_favorite(row).contains(x, y)) {
      show_pressed(row_favorite(row), memory->favorite ? "STAR" : "FAV", g_guard[2 + row]);
      return {ActionKind::favorite_memory, static_cast<int32_t>(i)};
    }
    if (row_edit(row).contains(x, y)) {
      begin_memory_edit(i, *memory);
      return {};
    }
    if (row_delete(row).contains(x, y))
      return confirm_delete(i, row, &g_delete_memory) ? Action{ActionKind::delete_memory, static_cast<int32_t>(i)} : Action{};
  }
  g_delete_memory = SIZE_MAX;
  draw_dynamic();
  return {};
}

Action touch_logbook(int x, int y) {
  const size_t count = g_snapshot.logs ? g_snapshot.logs->size() : 0;
  if (touch_pager(x, y, count, &g_log_page, &g_delete_log)) return {};
  if (storage_ready() && kLogCurrent.contains(x, y)) {
    begin_log_current();
    return {};
  }
  if (storage_ready() && kExport.contains(x, y)) {
    show_pressed(kExport, "EXPORTING", g_guard[13]);
    return {ActionKind::export_log};
  }
  for (int row = 0; row < kRowsPerPage; ++row) {
    const size_t i = g_log_page * kRowsPerPage + static_cast<size_t>(row);
    const LogEntry* log = i < count ? g_snapshot.logs->at(i) : nullptr;
    if (log == nullptr) break;
    if (row_edit(row).contains(x, y)) {
      begin_log_edit(i, *log);
      return {};
    }
    if (row_delete(row).contains(x, y))
      return confirm_delete(i, row, &g_delete_log) ? Action{ActionKind::delete_log, static_cast<int32_t>(i)} : Action{};
  }
  g_delete_log = SIZE_MAX;
  draw_dynamic();
  return {};
}

Action touch_live(int x, int y) {
  if (kFrequencyMinus.contains(x, y)) return {ActionKind::step_down};
  if (kFrequencyPlus.contains(x, y)) return {ActionKind::step_up};
  if (kFrequencyEntry.contains(x, y)) {
    g_state.open(Modal::frequency);
    g_entry[0] = '\0';
    draw_content();
    return {};
  }
  if (kZoomIn.contains(x, y)) return {ActionKind::span_down};
  if (kZoomOut.contains(x, y)) return {ActionKind::span_up};
  if (const uint32_t hz = scope_tap_hz(scope_view(), x, y, kMinTuneHz, kMaxTuneHz))
    return {ActionKind::tune_hz, static_cast<int32_t>(hz)};
  if (g_tuner_drawer_open) {   // covers the control rows, so nothing below it may react
    if (kDrawerClose.contains(x, y)) {
      g_tuner_drawer_open = false;
      draw_content();
    } else if (kTunerAgc.contains(x, y) && available(control_item(ReceiverControl::tuner_agc))) {
      return {ActionKind::gain_auto};
    } else if (kRtlAgc.contains(x, y) && available(control_item(ReceiverControl::rtl_agc))) {
      return {ActionKind::rtl_agc, !g_snapshot.controls.rtl_agc};
    }
    return {};
  }
  if (kStep.contains(x, y)) return {ActionKind::step_cycle};
  if (kFilterDown.contains(x, y)) return {ssb_mode() ? ActionKind::clarifier_down : ActionKind::filter_down};
  if (kFilterUp.contains(x, y)) return {ssb_mode() ? ActionKind::clarifier_up : ActionKind::filter_up};
  if (kFilterValue.contains(x, y)) return {ssb_mode() ? ActionKind::none : ActionKind::filter_cycle};
  if (kMode.contains(x, y)) return {ActionKind::mode_cycle};
  if (kClean.contains(x, y)) return {ActionKind::clean_audio};
  if (kBoost.contains(x, y)) return {ActionKind::audio_boost, !g_snapshot.controls.audio_boost};
  if (kNoiseReduction.contains(x, y)) return {ActionKind::noise_reduction_cycle};
  if (kNotch.contains(x, y)) return {ActionKind::auto_notch_toggle};
  if (kSquelch.contains(x, y)) return {ActionKind::squelch_cycle};
  if (kTuner.contains(x, y)) {
    g_tuner_drawer_open = true;
    draw_content();
  }
  return {};
}

// The palette and speed chips sit in the plot; on this narrow plot a wide filter edge can lie under them.
bool on_style_chip(int x, int y) {
  const Rect plot = scope_view().plot;
  return y >= plot.y + 1 + scope::kChipMargin && y < plot.y + 1 + scope::kChipMargin + scope::kChipH &&
         x >= plot.x + 1 + scope::chip_x(plot.w - 2, 0) &&
         x < plot.x + 1 + scope::chip_x(plot.w - 2, 1) + scope::kChipW;
}

}  // namespace

void draw() {
  if (!g_active || g_self_check_running) return;
  static const audio_header::Control closed_tray{};   // main.cpp owns the volume tray
  dashboard_header("SHORTWAVE", closed_tray, g_snapshot.controls.volume, g_snapshot.sound_enabled,
                   g_snapshot.battery_percent);
  draw_content();
}

void update(const Snapshot& snapshot) {
  if (!g_active) return;
  dashboard_header_update(g_snapshot.battery_percent, snapshot.battery_percent, g_snapshot.sound_enabled,
                          snapshot.sound_enabled);
  g_snapshot = snapshot;
  g_saved_frequency = snapshot.frequency_hz;
  if (g_state.background_redraw_allowed()) draw_dynamic();
}

void draw_spectrum(const float* levels, size_t first_bin, size_t visible_bins, float floor) {
  if (spectrum_active()) scope_frame(scope_view(), levels, first_bin, visible_bins, floor);
}

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return {};
  if (spectrum_active() && scope_chip_tap(scope_view(), x, y)) return {};
  if (g_state.modal() == Modal::frequency) return handle_keypad_touch(x, y);
  if (g_state.modal() != Modal::none) return handle_editor_touch(x, y);
  if (audio_header::home_hit(x, y)) return {ActionKind::exit_home};
  if (audio_header::settings_hit(x, y)) return {ActionKind::open_settings};
  if (const int next = tab_at(x, y, kTabCount); next >= 0) {
    if (next == static_cast<int>(g_state.tab())) return {};
    const bool cancel_hunt = g_state.select_tab(static_cast<Tab>(next));
    g_delete_memory = g_delete_log = SIZE_MAX;
    draw_content();
    return cancel_hunt ? Action{ActionKind::hunt_cancel} : Action{};
  }
  switch (g_state.tab()) {
    case Tab::live: return touch_live(x, y);
    case Tab::on_air: return touch_on_air(x, y);
    case Tab::hunt: return touch_hunt(x, y);
    case Tab::memory: return touch_memory(x, y);
    case Tab::logbook: return touch_logbook(x, y);
  }
  return {};
}

Action handle_gain_drag(int32_t x, int32_t y) {
  if (!g_active || !g_tuner_drawer_open || !g_state.spectrum_allowed() || !kGainTouch.contains(x, y) ||
      g_snapshot.gain_step_count == 0 || !available(control_item(ReceiverControl::rf_gain)))
    return {};
  const int gain = g_snapshot.gain_steps_tenth_db[gain_step_at(x, g_snapshot.gain_step_count)];
  if (!g_snapshot.controls.tuner_agc && gain == g_snapshot.controls.gain_tenth_db) return {};   // finger held still
  return {ActionKind::gain_tenth_db, gain};
}

Action handle_filter_drag(int32_t x, int32_t y, bool pressed) {
  if (!pressed) {
    g_filter_dragging = false;
    return {};
  }
  if (!g_active || !g_state.spectrum_allowed() || ssb_mode()) return {};
  if (!g_filter_dragging) {
    const Rect plot = scope_view().plot;
    if (!plot.contains(x, y) || on_style_chip(x, y)) return {};
    const int half = filter_half_px(g_snapshot.filter_bandwidth_hz, g_snapshot.span_hz);
    if (std::abs(std::abs(x - plot.cx()) - half) > kFilterGrabPx) return {};
    g_filter_dragging = true;
    g_grab_x = x;
    g_grab_side = x < plot.cx() ? -1 : 1;
    g_grab_hz = g_snapshot.filter_bandwidth_hz;
  }
  return {ActionKind::filter_bandwidth_hz,
          static_cast<int32_t>(dragged_bandwidth(g_grab_hz, (x - g_grab_x) * g_grab_side, g_snapshot.span_hz))};
}

bool spectrum_contains(int32_t x, int32_t y) {
  const ScopeView view = scope_view();
  return spectrum_active() && (view.plot.contains(x, y) || view.waterfall.contains(x, y));
}

namespace {

// The 480x480 half of dashboard_self_check(): the caller has set up a test snapshot, disabled drawing and restores the
// real state afterwards. Overlaps and target sizes are covered by tests/shortwave_compact_layout_tests.cpp.
bool compact_view_self_check() {
  const auto tap = [](const Rect& r) { return handle_touch(r.cx(), r.cy()); };
  const auto kind = [&tap](const Rect& r) { return tap(r).kind; };
  const bool controls_ok =
      kind(kFrequencyMinus) == ActionKind::step_down && kind(kFrequencyPlus) == ActionKind::step_up &&
      kind(kStep) == ActionKind::step_cycle && kind(kFilterDown) == ActionKind::filter_down &&
      kind(kFilterValue) == ActionKind::filter_cycle && kind(kFilterUp) == ActionKind::filter_up &&
      kind(kMode) == ActionKind::mode_cycle && kind(kClean) == ActionKind::clean_audio &&
      kind(kBoost) == ActionKind::audio_boost && kind(kNoiseReduction) == ActionKind::noise_reduction_cycle &&
      kind(kNotch) == ActionKind::auto_notch_toggle && kind(kSquelch) == ActionKind::squelch_cycle &&
      kind(kZoomIn) == ActionKind::span_down && kind(kZoomOut) == ActionKind::span_up;
  strcpy(g_snapshot.mode, "USB");
  const bool ssb_ok = kind(kFilterDown) == ActionKind::clarifier_down && kind(kFilterValue) == ActionKind::none &&
                      kind(kFilterUp) == ActionKind::clarifier_up;
  strcpy(g_snapshot.mode, "AM");
  const int gain_end = kGainTrack.x + kGainTrack.w;
  const bool hidden_drawer_ok = kind(kTunerAgc) != ActionKind::gain_auto &&
                                handle_gain_drag(gain_end, kGainTrack.y).kind == ActionKind::none;
  const Rect plot = scope_view().plot, waterfall = scope_view().waterfall;
  const int edge = plot.cx() + filter_half_px(g_snapshot.filter_bandwidth_hz, g_snapshot.span_hz);
  const int below_chips = plot.y + plot.h - 10;
  const bool filter_drag_ok =
      spectrum_contains(waterfall.x, waterfall.y) &&
      handle_filter_drag(edge, below_chips, true).value == 9000 &&
      handle_filter_drag(edge + 6, below_chips, true).value > 9000;
  (void)handle_filter_drag(0, 0, false);
  const int chip_x = plot.x + 1 + scope::chip_x(plot.w - 2, 0) + 2;
  const bool chips_ok = on_style_chip(chip_x, plot.y + 20) &&
                        handle_filter_drag(chip_x, plot.y + 20, true).kind == ActionKind::none;
  const bool tune_ok =
      handle_touch(plot.cx(), below_chips).kind == ActionKind::tune_hz &&
      handle_touch(plot.cx(), below_chips).value == static_cast<int32_t>(g_snapshot.frequency_hz) &&
      handle_touch(plot.x - 1, waterfall.cy()).kind == ActionKind::none &&
      handle_touch(waterfall.x + waterfall.w, waterfall.cy()).kind == ActionKind::none &&
      kind(layout::scope(false).scale) == ActionKind::none;
  const bool tuner_opens = kind(kTuner) == ActionKind::none && g_tuner_drawer_open;
  const Scope narrow = layout::scope(true);
  const bool drawer_ok = kind(kTunerAgc) == ActionKind::gain_auto && kind(kRtlAgc) == ActionKind::rtl_agc &&
                         handle_gain_drag(gain_end, kGainTrack.y).value == 496 &&
                         handle_touch(kDrawer.x + 2, kDrawer.cy()).kind == ActionKind::none &&
                         kind(narrow.waterfall) == ActionKind::tune_hz;
  g_state.open(Modal::frequency);
  const bool modal_gestures_ok =
      !spectrum_contains(narrow.plot.cx(), narrow.plot.cy()) &&
      handle_filter_drag(edge, narrow.plot.y + narrow.plot.h - 10, true).kind == ActionKind::none &&
      handle_gain_drag(kGainTrack.x, kGainTrack.y).kind == ActionKind::none;
  g_state.close_modal();
  g_snapshot.controls.route = ReceiverRoute::direct_q;
  const bool direct_q_ok = kind(kTunerAgc) == ActionKind::none &&
                           handle_gain_drag(kGainTrack.x, kGainTrack.y).kind == ActionKind::none &&
                           !available(control_item(ReceiverControl::rf_gain));
  const bool tuner_closes = kind(kDrawerClose) == ActionKind::none && !g_tuner_drawer_open;
  g_snapshot.frequency_hz = 5000000;
  const bool on_air_ok = kind(tab(1, kTabCount)) == ActionKind::none && tap(on_air_row(0)).kind == ActionKind::tune_hz &&
                         tap(on_air_row(0)).value == 5000000;
  g_snapshot.frequency_hz = 5200000;
  const bool on_air_filter_ok = kind(on_air_row(0)) == ActionKind::none;
  const bool hunt_ok = kind(tab(2, kTabCount)) == ActionKind::none && kind(kStart) == ActionKind::hunt_start &&
                       kind(kCancel) == ActionKind::none && kind(tab(3, kTabCount)) == ActionKind::hunt_cancel;
  return controls_ok && ssb_ok && hidden_drawer_ok && filter_drag_ok && chips_ok && tune_ok && tuner_opens && drawer_ok &&
         modal_gestures_ok && direct_q_ok && tuner_closes && on_air_ok && on_air_filter_ok && hunt_ok;
}

}  // namespace

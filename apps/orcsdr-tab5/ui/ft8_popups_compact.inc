// Popups: information, mode, station, receiver gain and expert tuning. Included by ft8_dashboard_compact.cpp.

// ---- Information ----
constexpr size_t kInfoMaxLines = 80;
EXT_RAM_BSS_ATTR char g_info_text[kInfoMaxLines][72];
size_t g_info_line_count = 0;

void open_info() {   // the shared text, wrapped at this panel's width
  const info::Page page = info::page(info_topic(g_tab, g_snapshot.mode));
  EXT_RAM_BSS_ATTR static char text_buffer[640];
  g_info_line_count = 0;
  g_info_page = 0;
  for (size_t line = 0; line < page.line_count && g_info_line_count < kInfoMaxLines;) {
    line = info::paragraph(page, line, text_buffer, sizeof(text_buffer));
    if (text_buffer[0] == '\0') g_info_text[g_info_line_count++][0] = '\0';
    else
      wrap_left(text_buffer, kFullPanel.w - 24, static_cast<int>(kInfoMaxLines - g_info_line_count), kBody,
                [](const char* s, int) { strlcpy(g_info_text[g_info_line_count++], s, sizeof(g_info_text[0])); });
  }
  open_overlay(Overlay::info);
}
size_t info_pages() { return std::max<size_t>(1, (g_info_line_count + kInfoLines - 1) / kInfoLines); }

void draw_info() {
  if (!g_guard[0].changed(Signature().add(g_info_page))) return;
  frame(kFullPanel, kCyan);
  const int x = kFullPanel.x + 12;
  char value[64];
  std::snprintf(value, sizeof(value), "ABOUT THIS PAGE  -  %s", info::page(info_topic(g_tab, g_snapshot.mode)).title);
  text_fit(value, x, 67, kFullPanel.w - 110, kCyan, fitting_font(value, kFullPanel.w - 110));
  std::snprintf(value, sizeof(value), "PAGE %u/%u", static_cast<unsigned>(g_info_page + 1), static_cast<unsigned>(info_pages()));
  text(value, kFullPanel.x + kFullPanel.w - 12, 67, kMuted, kSmall, middle_right);
  M5.Display.drawFastHLine(x, 82, kFullPanel.w - 24, kGrid);
  for (int i = 0; i < kInfoLines; ++i) {
    const size_t line = g_info_page * kInfoLines + i;
    if (line < g_info_line_count) text(g_info_text[line], x, info_line_y(i), TFT_WHITE, kBody, middle_left);
  }
  control(kInfoPrev, "PREV", false, g_info_page > 0, kBody);
  control(kInfoNext, "NEXT", false, g_info_page + 1 < info_pages(), kBody);
  control(kInfoClose, "CLOSE", false, true, kBody);
}

// ---- Mode ----
void draw_mode_popup() {
  if (!g_guard[0].changed(Signature().add(static_cast<uint8_t>(g_snapshot.mode)).add(g_snapshot.decoder_capabilities))) return;
  frame(kModePanel, kCyan);
  text("SWITCH MODE", kModePanel.x + 12, kModePanel.y + 17, kCyan, kBody, middle_left);
  for (size_t i = 0; i < kFamilyCount; ++i)
    control(mode_pick(static_cast<int>(i)), family_name(i), family_of(g_snapshot.mode) == i, family_available(g_snapshot, i), kBody);
  text("JS8 speeds are chosen in Setup", kModePanel.x + 12, kModePanel.y + 110, kMuted, kSmall, middle_left);
}

Action touch_mode_popup(int x, int y) {
  for (size_t i = 0; i < kFamilyCount; ++i) {
    if (!mode_pick(static_cast<int>(i)).contains(x, y)) continue;
    if (!family_available(g_snapshot, i)) return {};
    const DigitalMode target = family_target(g_snapshot, i);
    const bool change = family_of(g_snapshot.mode) != i && mode_available(g_snapshot, target);
    close_overlay();
    return change ? Action{ActionKind::select_mode, static_cast<uint32_t>(target)} : Action{};
  }
  if (!kModePanel.contains(x, y)) close_overlay();
  return {};
}

// ---- Station ----
void draw_station() {
  if (!g_guard[0].changed(Signature().add(true))) return;
  const Rect& p = kStationPanel;
  frame(p, kCyan);
  text_fit(g_station.callsign, p.x + 12, p.y + 22, 210, kGreen, kTitle);
  const char* status = station_status(g_station);
  text_fit(status, p.x + p.w - 12, p.y + 22, 210, station_status_color(g_station), kBody, middle_right);
  M5.Display.drawFastHLine(p.x + 10, p.y + 42, p.w - 20, kGrid);
  int row = 0;
  const auto put = [&](const char* label, const char* value) {
    const Rect r = station_row(row++);
    text(label, r.x, r.cy(), kMuted, kSmall, middle_left);
    const Rect area{r.x + 104, r.y, r.w - 104, r.h};
    if (fitting_font(value, area.w) == kBody) text(value, area.x, area.cy(), TFT_WHITE, kBody, middle_left);
    else text_left(value, area, 14, TFT_WHITE, kSmall);
  };
  char value[64];
  format_utc_stamp(g_station.first_utc, value, sizeof(value));
  put("FIRST HEARD", value);
  format_utc_stamp(g_station.last_utc, value, sizeof(value));
  put("LAST HEARD", value);
  std::snprintf(value, sizeof(value), "%u", static_cast<unsigned>(g_station.count));
  put("TIMES HEARD", value);
  station_bands(g_station, value, sizeof(value));
  put("BANDS", value[0] ? value : "--");
  station_modes(g_station, value);
  put("MODES", value[0] ? value : "--");
  if (g_station.snr_known) std::snprintf(value, sizeof(value), "best %+d dB   last %+d dB", g_station.best_snr, g_station.last_snr);
  else std::snprintf(value, sizeof(value), "not available");
  put("SNR", value);
  put("GRID", g_station.grid[0] ? g_station.grid : "--");
  control(kStationClose, "CLOSE", false, true, kBody);
}

// ---- Receiver gain ----
void open_gain() { open_overlay(Overlay::gain); }
bool gain_has_steps() { return g_snapshot.gain_available && g_snapshot.gain_step_count > 1; }

void gain_static() {
  frame(kFullPanel, kCyan);
  text("RECEIVER GAIN", kFullPanel.x + 12, 66, kCyan, kBody, middle_left);
  text_left("AUTO: the tuner chip adjusts its own gain. MANUAL: tap the bar or - / + to pick a gain. More gain hears "
            "weaker signals, until the input overloads. A quiet band usually needs more; a busy band less. "
            "Gain stays where you put it until you press AUTO.", kGainHelp, 15, kMuted, kSmall);
}

void draw_gain() {
  const Snapshot& s = g_snapshot;
  char value[80];
  if (g_guard[0].changed(Signature().add(s.gain_available).add(s.gain_auto).add(gain_has_steps()).add(s.rtl_agc_available).add(s.rtl_agc))) {
    clear(kGainButtons, cui::kPanel);
    control(kGainAuto, "AUTO", s.gain_auto, s.gain_available, kBody);
    control(kGainManual, "MANUAL", !s.gain_auto, gain_has_steps(), kBody);
    if (s.rtl_agc_available) control(kGainRtlAgc, s.rtl_agc ? "RTL AGC ON" : "RTL AGC OFF", s.rtl_agc);
    control(kGainClose, "CLOSE", false, true, kBody);
  }
  if (g_guard[1].changed(Signature().add(s.gain_available).add(s.gain_auto).add(s.gain_tenth_db))) {
    if (!s.gain_available) std::snprintf(value, sizeof(value), "Gain control is not available for this receiver or frequency.");
    else if (s.gain_auto) std::snprintf(value, sizeof(value), "AUTO  -  tuner sets its own gain (about %.1f dB now)", static_cast<double>(s.gain_tenth_db) / 10.0);
    else std::snprintf(value, sizeof(value), "MANUAL  %.1f dB", static_cast<double>(s.gain_tenth_db) / 10.0);
    clear(kGainReadout, cui::kPanel);
    text_fit(value, kGainReadout.x + 2, kGainReadout.cy(), kGainReadout.w - 4, s.gain_auto ? kGreen : kOrange,
             fitting_font(value, kGainReadout.w - 4));
  }
  const int selected = gain_step_index(s);
  if (g_guard[2].changed(Signature().add(gain_has_steps()).add(s.gain_step_count).add(s.gain_auto).add(selected))) {
    if (gain_has_steps()) {
      control(kGainMinus, "-", false, true, kTitle);
      control(kGainPlus, "+", false, true, kTitle);
      M5.Display.drawRect(kGainBar.x, kGainBar.y, kGainBar.w, kGainBar.h, kGrid);
      const int count = s.gain_step_count;
      for (int i = 0; i < count; ++i) {
        const int x0 = kGainBar.x + 2 + i * (kGainBar.w - 4) / count, x1 = kGainBar.x + 2 + (i + 1) * (kGainBar.w - 4) / count;
        M5.Display.fillRect(x0, kGainBar.y + 4, std::max(1, x1 - x0 - 2), kGainBar.h - 8,
                            i > selected ? kGrid : s.gain_auto ? kGreen : kOrange);
      }
    } else {
      clear({kGainMinus.x, kGainMinus.y, kGainPlus.x + kGainPlus.w - kGainMinus.x, kGainMinus.h}, cui::kPanel);
    }
  }
  // Level and clipping change constantly: refresh the meter a few times a second.
  static uint32_t meter_tick = 0, meter_ms = 0;
  if (millis() - meter_ms >= 400) {
    meter_ms = millis();
    ++meter_tick;
  }
  if (!g_guard[3].changed(Signature().add(meter_tick))) return;
  const uint16_t color = gain_level_color(s);
  char level[32], clip[32];
  std::snprintf(level, sizeof(level), "INPUT LEVEL  %.1f dBFS", static_cast<double>(s.iq_dbfs));
  std::snprintf(clip, sizeof(clip), "CLIPPING  %.2f %%", static_cast<double>(s.iq_clip_pct));
  if (g_guard[4].changed(Signature().add(level).add(clip).add(color))) {
    clear(kGainLevel, cui::kPanel);
    text(level, kGainLevel.x + 2, kGainLevel.y + 11, color, kBody, middle_left);
    text(clip, kGainLevel.x + 2, kGainLevel.y + 33, color, kBody, middle_left);
  }
  const int inner = kGainMeter.w - 4;   // -40 dBFS .. 0 dBFS across the bar
  const int fill = static_cast<int>(std::clamp((s.iq_dbfs + 40.0f) / 40.0f, 0.0f, 1.0f) * static_cast<float>(inner));
  M5.Display.drawRect(kGainMeter.x, kGainMeter.y, kGainMeter.w, kGainMeter.h, kGrid);
  M5.Display.fillRect(kGainMeter.x + 2, kGainMeter.y + 2, fill, kGainMeter.h - 4, color);
  M5.Display.fillRect(kGainMeter.x + 2 + fill, kGainMeter.y + 2, inner - fill, kGainMeter.h - 4, cui::kPanel);
  const char* advice = gain_advice(s);
  if (g_guard[5].changed(Signature().add(advice))) {
    clear(kGainAdvice, cui::kPanel);
    text_left(advice, kGainAdvice, 22, color, kBody);
  }
}

Action touch_gain(int x, int y) {
  const Snapshot& s = g_snapshot;
  if (kGainClose.contains(x, y) || !kFullPanel.contains(x, y)) {
    close_overlay();
    return {};
  }
  if (s.rtl_agc_available && kGainRtlAgc.contains(x, y)) {
    press(kGainRtlAgc, g_guard[0]);
    return {ActionKind::rtl_agc, s.rtl_agc ? 0u : 1u};
  }
  if (!s.gain_available) return {};
  if (kGainAuto.contains(x, y)) {
    if (s.gain_auto) return {};
    press(kGainAuto, g_guard[0]);
    return {ActionKind::gain_auto, 0};
  }
  if (!gain_has_steps()) return {};
  const int now = gain_step_index(s);
  if (kGainManual.contains(x, y)) {
    if (!s.gain_auto) return {};
    press(kGainManual, g_guard[0]);
    return manual_gain_at(s, now);
  }
  if (kGainBar.contains(x, y)) return manual_gain_at(s, gain_step_at(x, s.gain_step_count));
  const bool minus = kGainMinus.contains(x, y);
  if (!minus && !kGainPlus.contains(x, y)) return {};
  press(minus ? kGainMinus : kGainPlus, g_guard[2]);
  return manual_gain_at(s, s.gain_auto ? now : minus ? now - 1 : now + 1);   // leaving AUTO starts from the present gain
}

// ---- Expert tuning ----
constexpr char kTuneKeys[12] = {'1', '2', '3', '4', '5', '6', '7', '8', '9', '.', '0', '<'};

void open_tune() {
  g_tune_entry[0] = '\0';
  g_tune_invalid = false;
  g_tune_target = g_snapshot.dial_hz != 0 ? g_snapshot.dial_hz : mode_dial_hz(g_snapshot.selected_band, g_snapshot.mode);
  open_overlay(Overlay::tune);
}

void tune_static() {
  frame(kFullPanel, kCyan);
  text("TUNE  (expert)", kFullPanel.x + 12, 61, kCyan, kSmall, middle_left);
  text_left("Typed values are MHz. Steps use the size chosen above.", kTuneHint, 15, kMuted, kSmall);
}

void draw_tune() {
  char value[32];
  const uint32_t hz = g_snapshot.dial_hz != 0 ? g_snapshot.dial_hz : g_tune_target;
  if (g_guard[0].changed(Signature().add(hz).add(g_snapshot.dial_custom))) {
    clear(kTuneReadout, cui::kPanel);
    tuning::format_mhz(hz, value, sizeof(value));
    text(value, kTuneReadout.cx(), kTuneReadout.cy(), g_snapshot.dial_custom ? kOrange : TFT_WHITE, kTitle);
  }
  if (g_guard[1].changed(Signature().add(g_tune_invalid).add(g_snapshot.dial_custom))) {
    clear(kTuneMessage, cui::kPanel);
    text(g_tune_invalid ? "ENTRY NOT ACCEPTED - TYPE MHz, e.g. 7.078"
         : g_snapshot.dial_custom ? "CUSTOM DIAL  (AUTO returns to the band table)" : "AUTO: band table dial",
         kTuneMessage.cx(), kTuneMessage.cy(), g_tune_invalid ? kOrange : kMuted, kSmall);
  }
  if (g_guard[2].changed(Signature().add(g_tune_entry))) {
    const Rect& r = kTuneEntry;
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, TFT_BLACK);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, kCyan);
    std::snprintf(value, sizeof(value), "%s%s", g_tune_entry[0] ? g_tune_entry : "type MHz", g_tune_entry[0] ? " MHz" : "");
    text_fit(value, r.x + 10, r.cy(), r.w - 20, g_tune_entry[0] ? TFT_WHITE : kMuted, kBody);
  }
  if (g_guard[3].changed(Signature().add(true)))
    for (int i = 0; i < 12; ++i) {
      const char label[2] = {kTuneKeys[i], '\0'};
      control(tune_key(i), kTuneKeys[i] == '<' ? "DEL" : label, false, true, kTuneKeys[i] == '<' ? kBody : kTitle);
    }
  if (g_guard[4].changed(Signature().add(g_tune_step)))
    for (size_t i = 0; i < tuning::kStepCount; ++i) control(tune_step(static_cast<int>(i)), tuning::step_label(i), i == g_tune_step);
  if (g_guard[5].changed(Signature().add(true))) {
    control(kTuneMinus, "- STEP", false, true, kBody);
    control(kTunePlus, "+ STEP", false, true, kBody);
    control(kTuneMinus10, "- 10 STEPS");
    control(kTunePlus10, "+ 10 STEPS");
  }
  if (g_guard[6].changed(Signature().add(g_snapshot.dial_custom))) {
    control(kTuneEnter, "TUNE", false, true, kBody);
    control(kTuneAuto, "AUTO (TABLE)", false, g_snapshot.dial_custom);
    control(kTuneClose, "CLOSE", false, true, kBody);
  }
}

Action touch_tune(int x, int y) {
  if (kTuneClose.contains(x, y)) {
    close_overlay();
    return {};
  }
  for (int i = 0; i < 12; ++i)
    if (tune_key(i).contains(x, y)) {
      if (tuning::entry_key(g_tune_entry, sizeof(g_tune_entry), kTuneKeys[i])) g_tune_invalid = false;
      refresh();
      return {};
    }
  for (size_t i = 0; i < tuning::kStepCount; ++i)
    if (tune_step(static_cast<int>(i)).contains(x, y)) {
      g_tune_step = i;
      refresh();
      return {};
    }
  if (kTuneEnter.contains(x, y)) {
    press(kTuneEnter, g_guard[6]);
    uint32_t hz = 0;
    g_tune_invalid = !tuning::parse_mhz(g_tune_entry, &hz);
    if (!g_tune_invalid) {
      g_tune_target = hz;
      g_tune_entry[0] = '\0';
    }
    refresh();
    return g_tune_invalid ? Action{} : Action{ActionKind::tune_dial, hz};
  }
  if (kTuneAuto.contains(x, y)) {
    if (!g_snapshot.dial_custom) return {};
    press(kTuneAuto, g_guard[6]);
    return {ActionKind::tune_auto, 0};
  }
  static constexpr struct { Rect r; int detents; } steps[] = {
      {kTuneMinus, -1}, {kTunePlus, 1}, {kTuneMinus10, -10}, {kTunePlus10, 10}};
  for (const auto& step : steps)
    if (step.r.contains(x, y)) {
      press(step.r, g_guard[5]);
      // Step from the receiver's accepted dial. A rejected request must not become the next step's starting point.
      g_tune_target = tuning::apply_steps(g_snapshot.dial_hz != 0 ? g_snapshot.dial_hz : g_tune_target, step.detents,
                                          tuning::kStepsHz[g_tune_step]);
      g_tune_invalid = false;
      return {ActionKind::tune_dial, g_tune_target};
    }
  return {};   // a tap on the panel's own background does nothing
}

// ---- Dispatch ----
void draw_overlay_static() {
  if (g_overlay == Overlay::gain) gain_static();
  else if (g_overlay == Overlay::tune) tune_static();
}

void draw_overlay() {
  switch (g_overlay) {
    case Overlay::info: draw_info(); break;
    case Overlay::mode: draw_mode_popup(); break;
    case Overlay::station: draw_station(); break;
    case Overlay::gain: draw_gain(); break;
    case Overlay::tune: draw_tune(); break;
    case Overlay::none: break;
  }
}

Action touch_overlay(int x, int y) {
  switch (g_overlay) {
    case Overlay::mode: return touch_mode_popup(x, y);
    case Overlay::gain: return touch_gain(x, y);
    case Overlay::tune: return touch_tune(x, y);
    case Overlay::station: close_overlay(); return {};   // any tap closes it
    case Overlay::info:
      if (kInfoClose.contains(x, y) || !kFullPanel.contains(x, y)) close_overlay();
      else if (kInfoPrev.contains(x, y) && g_info_page > 0) --g_info_page;
      else if (kInfoNext.contains(x, y) && g_info_page + 1 < info_pages()) ++g_info_page;
      refresh();
      return {};
    case Overlay::none: break;
  }
  return {};
}

// 480x480 view of the CB dashboard (CoreP4X). Included by cb_dashboard.cpp inside its anonymous namespace, which owns the
// snapshot, the touch handlers and the live band plot: only drawing differs from the 1280x720 screen. Every widget has a
// guard and repaints only when what it shows changed, so the page functions can run on every update.

using ui::RedrawGuard;
using ui::Signature;

// Listen: 0-11 readouts, 12-23 controls, 24-63 bars. Channels: 0-2 header, 24-63 cells. The other pages use the low ones.
constexpr int kFirstControl = 12, kFirstChannel = 24;
EXT_RAM_BSS_ATTR RedrawGuard g_guard[kFirstChannel + kChannelCount];

// A tapped control is highlighted until the first update after kPressMs. Updates only run while the receiver does.
constexpr uint32_t kPressMs = 180;
int32_t g_press_x = -1, g_press_y = -1;
uint32_t g_press_ms = 0;

void note_press(int32_t x, int32_t y) {
  g_press_x = x;
  g_press_y = y;
  g_press_ms = millis();
}

bool pressed(const Rect& r) {
  return g_snapshot.running && r.contains(g_press_x, g_press_y) && millis() - g_press_ms < kPressMs;
}

// Body text, or small text when the label is too wide for the button.
const cui::Font* label_font(const char* label, int width) {
  M5.Display.setFont(cui::kBody);
  M5.Display.setTextSize(1);
  const bool fits = M5.Display.textWidth(label) <= width - 4;
  M5.Display.setFont(nullptr);
  return fits ? cui::kBody : cui::kSmall;
}

void draw_frame(const Rect& r, bool selected, bool press, uint16_t border) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 6, selected || press ? kSelected : kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 6, press ? TFT_WHITE : border);
}

void button(RedrawGuard& guard, const Rect& r, const char* label, bool selected = false, bool enabled = true) {
  const bool press = enabled && pressed(r);
  if (!guard.changed(Signature().add(label).add(selected).add(enabled).add(press))) return;
  focus_nav::note(r.x, r.y, r.w, r.h);
  draw_frame(r, selected, press, !enabled ? TFT_DARKGREY : selected ? kGreen : kCyan);
  cui::text(label, r.cx(), r.cy(), enabled ? TFT_WHITE : kMuted, label_font(label, r.w));
}

// One line of text that owns its rectangle.
void field(RedrawGuard& guard, const Rect& r, const char* value, uint16_t color, const cui::Font* font,
           textdatum_t datum, uint16_t background) {
  if (!guard.changed(Signature().add(value).add(color))) return;
  cui::clear(r, background);
  const int x = datum == middle_left ? r.x : datum == middle_right ? r.x + r.w : r.cx();
  cui::text_fit(value, x, r.cy(), r.w, color, font, datum);
}

void draw_header() {
  cui::dashboard_header("CB RADIO", audio_header::Control{}, 0, g_snapshot.sound_enabled, g_snapshot.battery_percent);
}

void draw_tabs() {
  static constexpr const char* kNames[kTabCount] = {"LISTEN", "SPECTRUM", "ACTIVITY", "CHANNELS", "SETUP"};
  cui::tabs(kNames, kTabCount, static_cast<int>(g_tab));
  for (int i = 0; i < kTabCount; ++i) {
    const Rect r = cui::tab(i, kTabCount);
    focus_nav::note(r.x, r.y, r.w, r.h);
  }
}

// ---- LISTEN ----
int meter_x(float dbfs) {   // the same -90..-6 dBFS scale as the 1280x720 meter
  return static_cast<int>((dbfs + 90.0f) / 84.0f * (kMeter.w - 4));
}

void draw_meter() {
  const int s9 = meter_x(-36.0f), inner = kMeter.w - 4;
  const int filled = std::clamp(meter_x(g_snapshot.signal_dbfs), 0, inner);
  if (g_guard[7].changed(Signature().add(filled))) {
    const int x = kMeter.x + 2, y = kMeter.y + 2, h = kMeter.h - 4;
    if (filled > 0) M5.Display.fillRect(x, y, std::min(filled, s9), h, kGreen);
    if (filled > s9) M5.Display.fillRect(x + s9, y, filled - s9, h, TFT_RED);
    if (filled < inner) M5.Display.fillRect(x + filled, y, inner - filled, h, kPanel);
  }
  int over = 0;
  const int s = s_units(g_snapshot.signal_dbfs, &over);
  char value[48];
  if (over > 0) snprintf(value, sizeof(value), "S9+%d  %.0f dBFS rel", over, static_cast<double>(g_snapshot.signal_dbfs));
  else snprintf(value, sizeof(value), "S%d  %.0f dBFS rel", s, static_cast<double>(g_snapshot.signal_dbfs));
  field(g_guard[8], kLevelText, value, TFT_WHITE, cui::kSmall, middle_left, kPanel);
  field(g_guard[9], kSquelchText, g_snapshot.squelch_open ? "SQL OPEN" : "SQL CLOSED",
        g_snapshot.squelch_open ? kGreen : kMuted, cui::kSmall, middle_right, kPanel);
}

void draw_now_playing() {
  const uint16_t color = state_color();
  if (g_guard[0].changed(Signature().add(color)))
    M5.Display.drawRoundRect(kNowCard.x, kNowCard.y, kNowCard.w, kNowCard.h, 8, color);
  char value[64];
  snprintf(value, sizeof(value), "CH %02u", static_cast<unsigned>(g_snapshot.channel + 1));
  field(g_guard[1], kChannelText, value, TFT_WHITE, cui::kLarge, middle_left, kPanel);
  snprintf(value, sizeof(value), "%.3f MHz", mhz(g_snapshot.frequency_hz));
  field(g_guard[2], kFrequencyText, value, kCyan, cui::kTitle, middle_right, kPanel);
  snprintf(value, sizeof(value), "%s  CLAR %+.1fk", mode_name(g_snapshot.mode),
           static_cast<double>(g_snapshot.clarifier_hz) / 1000.0);
  field(g_guard[3], kModeText, value, TFT_WHITE, cui::kBody, middle_right, kPanel);
  field(g_guard[4], kNote, channel_note(g_snapshot.channel), kMuted, cui::kSmall, middle_left, kPanel);
  const char* state = state_label(value, sizeof(value));
  if (g_guard[5].changed(Signature().add(state).add(color))) {
    draw_frame(kStateBadge, true, false, color);
    cui::text(state, kStateBadge.cx(), kStateBadge.cy(), color, cui::kBody);
  }
  snprintf(value, sizeof(value), "%u ON AIR  |  %lu STOPS", static_cast<unsigned>(g_snapshot.active_count),
           static_cast<unsigned long>(g_snapshot.stops));
  field(g_guard[6], kOnAir, value, g_snapshot.active_count ? kGreen : kMuted, cui::kSmall, middle_right, kPanel);
  draw_meter();
}

void draw_controls() {
  const auto control = [](Control which, const char* label, bool selected = false, bool enabled = true) {
    button(g_guard[kFirstControl + static_cast<int>(which)], control_rect(which), label, selected, enabled);
  };
  const bool scanning = g_snapshot.scan_state != State::off;
  const bool held = g_snapshot.scan_state == State::held;
  const bool locked = g_snapshot.channels[g_snapshot.channel].locked;
  char value[24];
  control(Control::scan, scanning ? "STOP SCAN" : "SCAN", scanning);
  control(Control::hold, held ? "RESUME" : "HOLD", held, scanning);
  control(Control::skip, "SKIP", false, scanning);
  control(Control::lockout, locked ? "UNLOCK" : "LOCKOUT", locked);
  control(Control::channel_down, "CH -");
  control(Control::channel_up, "CH +");
  control(Control::ch9, "CH 9", g_snapshot.channel == kEmergencyChannel);
  control(Control::ch19, "CH 19", g_snapshot.channel == kHighwayChannel);
  snprintf(value, sizeof(value), "MODE %s", mode_name(g_snapshot.mode));
  control(Control::mode, value);
  control(Control::squelch_down, "SQL -");
  if (g_snapshot.squelch_dbfs <= -90) snprintf(value, sizeof(value), "SQL OPEN");
  else snprintf(value, sizeof(value), "SQL %ld", static_cast<long>(g_snapshot.squelch_dbfs));
  control(Control::squelch_value, value, g_snapshot.squelch_open);
  control(Control::squelch_up, "SQL +");
}

void draw_bar(size_t channel) {
  const int height = bar_height(channel);
  const uint8_t flags = bar_flags(channel);
  const int threshold = static_cast<int>(std::clamp(g_snapshot.scan.threshold_db, 0.0f, kBarMaxSnrDb) / kBarMaxSnrDb *
                                         (kBarH - 4));
  if (!g_guard[kFirstChannel + channel].changed(Signature().add(height).add(flags).add(threshold))) return;
  const Rect slot = bar_slot(channel), label = bar_label(channel);
  const ChannelView& view = g_snapshot.channels[channel];
  const bool tuned = (flags & 8u) != 0;
  const uint16_t background = tuned ? kSelected : TFT_BLACK;
  const uint16_t color = view.locked ? kRedDim : view.skipped ? kMuted : view.active ? (tuned ? kGreen : kYellow) : 0x2a69;
  // Above, beside and below the bar, then the bar itself: no pixel is cleared and then painted again.
  const int x = slot.x + 1, w = slot.w - 2, base = slot.y + slot.h - 2, top = base - height;
  M5.Display.fillRect(x, slot.y, w, top - slot.y, background);
  M5.Display.fillRect(x, top, 3, height, background);
  M5.Display.fillRect(x + w - 3, top, 3, height, background);
  M5.Display.fillRect(x, base, w, 2, background);
  M5.Display.fillRect(x + 3, top, w - 6, height, color);
  if (view.locked) {
    M5.Display.drawLine(slot.x + 4, slot.y + 8, slot.x + slot.w - 5, base - 4, TFT_RED);
    M5.Display.drawLine(slot.x + slot.w - 5, slot.y + 8, slot.x + 4, base - 4, TFT_RED);
  }
  M5.Display.drawFastHLine(x, base - threshold, w, kYellow);
  if (tuned) M5.Display.drawRect(x, slot.y, w, slot.h, kCyan);
  if (flags & 16u) cui::text("P", slot.cx(), slot.y + 8, kAmber, cui::kSmall);
  cui::clear(label, kPanel);
  char number[4];
  snprintf(number, sizeof(number), "%u", static_cast<unsigned>(channel + 1));
  cui::text(number, label.cx(), label.cy(), view.locked ? TFT_RED : tuned ? kCyan : view.active ? kGreen : TFT_LIGHTGREY,
            cui::kSmall);
}

void draw_strip() {
  char value[48];
  snprintf(value, sizeof(value), "SCAN THRESHOLD +%.0f dB", static_cast<double>(g_snapshot.scan.threshold_db));
  field(g_guard[10], kStripThreshold, value, kYellow, cui::kSmall, middle_right, kPanel);
  for (size_t channel = 0; channel < kChannelCount; ++channel) draw_bar(channel);
}

void draw_listen_static() {
  M5.Display.fillRoundRect(kNowCard.x, kNowCard.y, kNowCard.w, kNowCard.h, 8, kPanel);
  M5.Display.drawRoundRect(kMeter.x, kMeter.y, kMeter.w, kMeter.h, 3, kCyan);
  static constexpr const char* marks[] = {"1", "3", "5", "7", "9", "+20", "+40"};
  static constexpr float marks_db[] = {-84.0f, -72.0f, -60.0f, -48.0f, -36.0f, -16.0f, 4.0f};
  for (size_t i = 0; i < std::size(marks); ++i)
    cui::text(marks[i], std::min(kMeter.x + 2 + meter_x(marks_db[i]), kMeter.x + kMeter.w - 15), kMeterMarks.cy(),
              i >= 5 ? TFT_RED : TFT_LIGHTGREY, cui::kSmall);
  M5.Display.fillRect(kStrip.x, kStrip.y, kStrip.w, kStrip.h, kPanel);
  M5.Display.drawRect(kStrip.x, kStrip.y, kStrip.w, kStrip.h, kCyan);
  cui::text_fit("ALL 40 CHANNELS - LIVE ACTIVITY", kStripTitle.x, kStripTitle.cy(), kStripTitle.w, kCyan, cui::kSmall);
}

// ---- SPECTRUM ----  (the live frame itself is the shared draw_spectrum())
void draw_spectrum_static() {
  cui::text("BAND SPECTRUM", kSpecTitle.x, kSpecTitle.cy(), TFT_WHITE, cui::kBody, middle_left);
  cui::text("26.955 - 27.415 MHz. Tap a signal to tune its channel.", kSpecHint.x, kSpecHint.cy(), kMuted, cui::kSmall,
            middle_left);
  M5.Display.drawRect(kSpectrumX, kSpectrumY, kSpectrumW, kSpectrumH, kGrid);
  for (size_t channel = 0; channel < kChannelCount; ++channel) {
    const int x = x_for_hz(kChannelsHz[channel]);
    M5.Display.drawFastVLine(x, kAxisY, 4, kGrid);
    const bool special = channel == kEmergencyChannel || channel == kHighwayChannel;
    if (channel != 0 && (channel + 1) % 5 != 0 && !special) continue;
    char label[4];
    snprintf(label, sizeof(label), "%u", static_cast<unsigned>(channel + 1));
    // 9 and 19 sit 10 px from 10 and 20, so they get a line of their own.
    cui::text(label, x, kAxisY + (special ? 23 : 11), special ? kAmber : TFT_LIGHTGREY, cui::kSmall);
  }
  M5.Display.drawRect(kSpectrumX, kWaterfallY, kSpectrumW, kWaterfallH, kCyan);
  M5.Display.setScrollRect(kSpectrumX + 1, kWaterfallY + 1, kSpectrumW - 2, kWaterfallH - 2, TFT_BLACK);
}

void draw_spectrum_row() {
  char value[32];
  button(g_guard[0], kSpecDown, "CH -");
  button(g_guard[1], kSpecUp, "CH +");
  snprintf(value, sizeof(value), "CH %u  %.3f MHz", static_cast<unsigned>(g_snapshot.channel + 1),
           mhz(kChannelsHz[g_snapshot.channel]));
  field(g_guard[2], kSpecChannel, value, kCyan, cui::kBody, middle_center, TFT_BLACK);
}

// ---- ACTIVITY ----
void draw_log_row(int row) {
  const size_t index = g_log_page * kLogRows + static_cast<size_t>(row);
  const Rect r = log_row(row);
  RedrawGuard& guard = g_guard[8 + row];
  if (index >= g_snapshot.log_count) {
    if (guard.changed(Signature())) cui::clear(r);
    return;
  }
  const Hit& entry = g_snapshot.log[index];
  char ago[16];
  format_ago(g_activity_drawn_ms - (entry.start_ms + entry.duration_ms), ago, sizeof(ago));
  const bool tuned = entry.channel == g_snapshot.channel, press = pressed(r);
  if (!guard.changed(Signature().add(entry.channel).add(entry.start_ms).add(entry.duration_ms)
                         .add(static_cast<int>(std::lround(entry.peak_snr_db))).add(ago).add(tuned).add(press)))
    return;
  focus_nav::note(r.x, r.y, r.w, r.h);
  draw_frame(r, tuned, press, tuned ? kGreen : kCyan);
  char value[24];
  snprintf(value, sizeof(value), "CH %02u", static_cast<unsigned>(entry.channel + 1));
  cui::text(value, r.x + 10, r.cy(), TFT_WHITE, cui::kTitle, middle_left);
  snprintf(value, sizeof(value), "%.3f MHz", mhz(kChannelsHz[entry.channel % kChannelCount]));
  cui::text(value, r.x + 106, r.y + 15, TFT_WHITE, cui::kBody, middle_left);
  cui::text(ago, r.x + 106, r.y + 35, kMuted, cui::kSmall, middle_left);
  snprintf(value, sizeof(value), "%.1f s", static_cast<double>(entry.duration_ms) / 1000.0);
  cui::text_fit(value, r.x + 340, r.cy(), 100, TFT_WHITE, cui::kBody, middle_right);
  snprintf(value, sizeof(value), "+%.0f dB", static_cast<double>(entry.peak_snr_db));
  cui::text_fit(value, r.x + r.w - 12, r.cy(), 90, TFT_WHITE, cui::kBody, middle_right);
}

void draw_activity() {
  // Ages move every 5 s, or at once when the log or the active channels change.
  const uint16_t signature = activity_signature();
  if (signature != g_activity_signature || g_snapshot.now_ms - g_activity_drawn_ms >= 5000u) {
    g_activity_signature = signature;
    g_activity_drawn_ms = g_snapshot.now_ms;
  }
  g_log_page = std::min(g_log_page, log_pages() - 1);
  char value[192];
  button(g_guard[0], kLogPrev, "<", false, g_log_page > 0);
  snprintf(value, sizeof(value), "%u / %u", static_cast<unsigned>(g_log_page + 1), static_cast<unsigned>(log_pages()));
  field(g_guard[1], kLogPage, value, kMuted, cui::kSmall, middle_center, TFT_BLACK);
  button(g_guard[2], kLogNext, ">", false, g_log_page + 1 < log_pages());
  button(g_guard[3], kLogClear, "CLEAR LOG", false, g_snapshot.log_count > 0);
  size_t written = snprintf(value, sizeof(value), "ON AIR: "), listed = 0;
  for (size_t channel = 0; channel < kChannelCount && written + 8 < sizeof(value); ++channel) {
    if (!g_snapshot.channels[channel].active) continue;
    written += snprintf(value + written, sizeof(value) - written, "%s%u", listed++ ? ", " : "",
                        static_cast<unsigned>(channel + 1));
  }
  if (!listed) snprintf(value, sizeof(value), "ON AIR: none");
  field(g_guard[4], kOnAirList, value, listed ? kGreen : kMuted, cui::kBody, middle_left, TFT_BLACK);
  const bool empty = g_snapshot.log_count == 0;
  if (g_guard[5].changed(Signature().add(empty))) {
    cui::clear(kLogBody);
    for (int row = 0; row < kLogRows; ++row) g_guard[8 + row].invalidate();
    if (empty) {
      cui::card(kLogBody);
      cui::text("NO TRANSMISSIONS HEARD YET", 240, kLogBody.y + 80, TFT_WHITE, cui::kTitle);
      cui::text_wrapped("Every channel is watched at once, even while listening to one.", 240, kLogBody.y + 135,
                        kLogBody.w - 40, 24, 2, kMuted, cui::kBody);
      cui::text_wrapped("Transmissions longer than 0.25 s appear here with length and strength.", 240,
                        kLogBody.y + 200, kLogBody.w - 40, 24, 2, kMuted, cui::kBody);
    }
  }
  if (empty) return;
  for (int row = 0; row < kLogRows; ++row) draw_log_row(row);
}

// ---- CHANNELS ----
void draw_cell(size_t channel) {
  const Rect r = grid_cell(channel);
  const ChannelView& view = g_snapshot.channels[channel];
  const bool tuned = channel == g_snapshot.channel, press = pressed(r);
  const bool priority = g_snapshot.scan.priority_enabled && channel == g_snapshot.scan.priority_channel;
  if (!g_guard[kFirstChannel + channel].changed(
          Signature().add(view.active).add(view.locked).add(view.hits).add(tuned).add(priority).add(press)))
    return;
  focus_nav::note(r.x, r.y, r.w, r.h);
  draw_frame(r, tuned, press, view.locked ? TFT_RED : view.active ? kGreen : tuned ? kCyan : kGrid);
  char value[24];
  snprintf(value, sizeof(value), "%u", static_cast<unsigned>(channel + 1));
  cui::text(value, r.x + 4, r.y + 12, view.locked ? TFT_RED : TFT_WHITE, cui::kBody, middle_left);
  if (priority) cui::text("PRI", r.x + r.w - 3, r.y + 11, kAmber, cui::kSmall, middle_right);
  snprintf(value, sizeof(value), "%.3f", mhz(kChannelsHz[channel]));
  cui::text(value, r.cx(), r.y + 28, kMuted, cui::kSmall);
  if (view.locked) snprintf(value, sizeof(value), "LOCK");
  else snprintf(value, sizeof(value), view.hits < 10 ? "%u HITS" : view.hits < 1000 ? "%u H" : "%u",
                static_cast<unsigned>(view.hits));
  cui::text(value, r.cx(), r.y + 43, view.locked ? TFT_RED : TFT_LIGHTGREY, cui::kSmall);
}

void draw_channels() {
  size_t locked = 0;
  for (const auto& view : g_snapshot.channels) locked += view.locked ? 1u : 0u;
  char info[80];
  snprintf(info, sizeof(info), "Tap a channel to lock it out of the scan  |  %u of 40 scanned",
           static_cast<unsigned>(kChannelCount - locked));
  field(g_guard[0], kListInfo, info, kMuted, cui::kSmall, middle_left, TFT_BLACK);
  button(g_guard[1], kLockClear, "SCAN ALL 40", locked == 0);
  button(g_guard[2], kLockSsb, "SSB 36-40 ONLY");
  for (size_t channel = 0; channel < kChannelCount; ++channel) draw_cell(channel);
}

// ---- SETUP ----
// The 1280x720 help, shortened to one small line beside the buttons.
constexpr const char* kSetupHelpShort[kSetupRows] = {
    "AM for 1-40, USB/LSB for sideband", "Fine-tune sideband voices by ear", "Mutes audio below this level",
    "Level above noise that stops scan", "Wait for a reply before scanning", "Skip a stuck carrier after this long",
    "Checked first, interrupts others", "On tuning: LSB 36-40, AM 1-35"};

void draw_setup_static() {
  for (int row = 0; row < kSetupRows; ++row) {
    const Rect r = setup_row(row), t = setup_rect(kSetupText, row);
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 6, kPanel);
    cui::text_fit(kSetupLabels[row], t.x, t.y + 14, t.w, TFT_WHITE, cui::kBody);
    cui::text_fit(kSetupHelpShort[row], t.x, t.y + 33, t.w, kMuted, cui::kSmall);
  }
}

void draw_setup() {
  // Drawn 2 px smaller than the touch area above and below, so neighbouring rows stay apart.
  const auto inset = [](const Rect& r) { return Rect{r.x, r.y + 2, r.w, r.h - 4}; };
  for (int row = 0; row < kSetupRows; ++row) {
    char value[32];
    setup_value(row, value, sizeof(value));
    button(g_guard[row], inset(setup_value_rect(row)), value, setup_cycles(row));
    if (setup_cycles(row)) continue;
    button(g_guard[kSetupRows + row], inset(setup_rect(kSetupMinus, row)), "-");
    button(g_guard[2 * kSetupRows + row], inset(setup_rect(kSetupPlus, row)), "+");
  }
}

// ---- pages ----
void draw_dynamic() {
  switch (g_tab) {
    case Tab::listen:
      draw_now_playing();
      draw_controls();
      draw_strip();
      break;
    case Tab::spectrum: draw_spectrum_row(); break;
    case Tab::activity: draw_activity(); break;
    case Tab::channels: draw_channels(); break;
    case Tab::setup: draw_setup(); break;
  }
}

void draw_page() {
  M5.Display.clearScrollRect();
  cui::clear({0, cui::kHeaderH, 480, kTabsY - cui::kHeaderH});
  for (auto& guard : g_guard) guard.invalidate();
  switch (g_tab) {
    case Tab::listen: draw_listen_static(); break;
    case Tab::spectrum: draw_spectrum_static(); break;
    case Tab::activity:
      cui::text_fit("ACTIVITY LOG", kLogTitle.cx(), kLogTitle.cy(), kLogTitle.w, TFT_WHITE, cui::kBody, middle_center);
      break;
    case Tab::channels:
      cui::text("SCAN LIST", kListTitle.x, kListTitle.cy(), TFT_WHITE, cui::kBody, middle_left);
      break;
    case Tab::setup: draw_setup_static(); break;
  }
  draw_dynamic();
}

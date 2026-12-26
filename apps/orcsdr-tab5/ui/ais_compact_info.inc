// SIGNAL and SETUP pages. Included by ais_compact.cpp inside its anonymous namespace.

// ---- SIGNAL ----
void draw_signal_static() {
  text("AIS 1  /  161.975 MHZ", X, plot_title(0).cy(), kCyan, kSmall, middle_left);
  text("AIS 2  /  162.025 MHZ", X, plot_title(1).cy(), kCyan, kSmall, middle_left);
  text("NO SIGNAL GRAPH WITHOUT REAL IQ METRICS", X, kSignalNote.cy(), kMuted, kSmall, middle_left);
}

void draw_trace(int channel) {
  const Snapshot& s = *g_snap;
  const bool valid = s.spectrum_valid[channel];
  Signature inputs;
  inputs.add(valid);
  if (valid)
    for (const int16_t level : s.spectrum_dbfs[channel]) inputs.add(level);
  if (!g_guard[1 + channel].changed(inputs)) return;
  const Rect r = plot(channel);
  M5Canvas* off_screen = canvas(r.w, r.h);
  lgfx::LovyanGFX& g = off_screen ? static_cast<lgfx::LovyanGFX&>(*off_screen) : M5.Display;
  const int ox = off_screen ? 0 : r.x, oy = off_screen ? 0 : r.y;
  g.fillRect(ox, oy, r.w, r.h, kBg);
  g.drawRect(ox, oy, r.w, r.h, kGrid);
  for (int i = 1; i < 4; ++i) g.drawFastHLine(ox + 1, oy + i * r.h / 4, r.w - 2, kGrid);
  constexpr int kBins = static_cast<int>(ais_ui::kSpectrumBins);
  int last_x = 0, last_y = 0;
  for (int i = 0; valid && i < kBins; ++i) {   // tenths of dBFS, -110 to -10
    const int level = std::clamp<int>(s.spectrum_dbfs[channel][i], -1100, -100);
    const int x = ox + 3 + i * (r.w - 6) / (kBins - 1);
    const int y = oy + r.h - 3 - (level + 1100) * (r.h - 6) / 1000;
    if (i) g.drawLine(last_x, last_y, x, y, channel ? kOrange : kCyan);
    last_x = x;
    last_y = y;
  }
  if (off_screen) off_screen->pushSprite(r.x, r.y);
  if (!valid) text("NO MEASURED FFT DATA", r.cx(), r.cy(), kMuted, kSmall);
}

void draw_signal() {
  const Snapshot& s = *g_snap;
  draw_context(g_guard[0], "SIGNAL", "Dual-channel decoder and IQ metrics");
  draw_trace(0);
  draw_trace(1);
  char value[kSignalRows][32];
  const auto number = [&](int i, uint32_t n) {
    snprintf(value[i], sizeof(value[i]), "%lu", static_cast<unsigned long>(n));
  };
  strlcpy(value[0], ais_ui::receiver_label(g_snap), sizeof(value[0]));
  number(1, s.sample_rate_sps);
  number(2, s.crc_ok[0]);
  number(3, s.crc_ok[1]);
  number(4, s.crc_failed[0] + s.crc_failed[1]);
  number(5, s.iq_drops);
  strlcpy(value[6], s.rtl_tcp ? "RTL_TCP" : "LOCAL / USB", sizeof(value[6]));
  static constexpr const char* kNames[kSignalRows] = {"RECEIVER",  "IQ SAMPLES/S", "AIS 1 CRC PASS", "AIS 2 CRC PASS",
                                                      "CRC FAIL", "IQ DROPS",     "TRANSPORT"};
  for (int i = 0; i < kSignalRows; ++i) {
    const uint16_t color = i ? TFT_WHITE : s.receiver_settled ? kGreen : kOrange;
    if (!g_guard[3 + i].changed(Signature().add(value[i]).add(color))) continue;
    const Rect r = signal_row(i);
    clear(r);
    text(kNames[i], r.x, r.cy(), kMuted, kSmall, middle_left);
    text(value[i], r.x + 150, r.cy(), color, kBody, middle_left);
  }
}

// ---- SETUP ----
void draw_setup() {
  const Snapshot& s = *g_snap;
  draw_context(g_guard[0], "SETUP", "Receiver, channels, output, recording");
  const auto on_off = [](bool available, bool on, const char* yes = "ON") {
    return !available ? "NOT AVAILABLE" : on ? yes : "OFF";
  };
  const struct { const char* name; const char* value; bool enabled; } cells[kSetupCells] = {
      {"AIS 1 - 161.975 MHz", on_off(true, s.ais1_enabled), true},
      {"NMEA AIVDM OUTPUT", on_off(s.nmea_available, s.nmea_output), s.nmea_available},
      {"AIS 2 - 162.025 MHz", on_off(true, s.ais2_enabled), true},
      {"MESSAGE JOURNAL", on_off(s.journal_available, s.logging, "SAVING"), s.journal_available && s.sd_available},
      {"LONG RANGE - CH 75/76", on_off(s.long_range_available, s.long_range), s.long_range_available},
      {"SD CARD", s.sd_available ? "AVAILABLE" : "NOT FOUND", s.sd_available},
      {"INPUT", s.rtl_tcp ? "RTL_TCP" : "LOCAL USB", true},
      {"AIS STANDARD", "M.1371-6", true}};
  for (int i = 0; i < kSetupCells; ++i) {
    if (!g_guard[1 + i].changed(Signature().add(cells[i].value).add(cells[i].enabled))) continue;
    const Rect r = setup_cell(i);
    button(r, "", kGrid);
    text(cells[i].name, r.x + 10, r.y + 15, kMuted, kSmall, middle_left);
    text(cells[i].value, r.x + 10, r.y + 37, cells[i].enabled ? kGreen : kMuted, kBody, middle_left);
  }
  static constexpr struct { const char* line; uint16_t color; } kNotes[kSetupNotes] = {
      {"LONG RANGE (156.8 MHZ) NEEDS A RETUNE OR 2ND RADIO", kOrange},
      {"DISPLAY ONLY: CHANNEL AND OUTPUT SETTINGS ARE FIXED", kMuted},
      {"RECEIVE ONLY / NO AIS TRANSMISSIONS", kCyan},
      {"NO PUBLIC UPLOAD WITHOUT USER OPT-IN", kMuted},
      {"TAPS ON THESE BOXES ARE NOT APPLIED IN THIS BUILD", kMuted}};
  if (!g_guard[9].changed(Signature().add(g_setup_tapped))) return;
  for (int i = 0; i < kSetupNotes; ++i) {
    const bool answer = i == kSetupNotes - 1 && g_setup_tapped;   // the answer to a tap on a fixed setting
    text(kNotes[i].line, X, setup_note(i).cy(), answer ? kOrange : kNotes[i].color, kSmall, middle_left);
  }
}

Action touch_setup(int x, int y) {
  static constexpr ActionKind kKinds[kSetupCells] = {
      ActionKind::toggle_ais1,       ActionKind::toggle_nmea, ActionKind::toggle_ais2,  ActionKind::toggle_logging,
      ActionKind::toggle_long_range, ActionKind::none,        ActionKind::set_receiver, ActionKind::none};
  for (int i = 0; i < kSetupCells; ++i) {
    if (!setup_cell(i).contains(x, y) || kKinds[i] == ActionKind::none) continue;
    g_setup_tapped = true;
    draw_dynamic();
    return {kKinds[i]};
  }
  return {};
}

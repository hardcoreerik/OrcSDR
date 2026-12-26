// 480x480 view of the Airband dashboard (CoreP4X). Included by airband_dashboard.cpp, which owns the snapshot, the tab
// state, the label formatting and the live scope: only drawing and touch differ from the 1280x720 screen.
// The touch functions only decide; dashboard_update(), which the runtime calls after every tap, repaints what changed.

namespace {

using ui::RedrawGuard;
using ui::Signature;

constexpr int kTabCount = 6;
constexpr const char* kTabNames[kTabCount] = {"LISTEN", "SCAN", "AIRPORTS", "ACTIVITY", "SETUP", "SCOPE"};
constexpr uint32_t kPressMs = 120;

EXT_RAM_BSS_ATTR RedrawGuard g_guard[32];
int g_list_page = 0;         // AIRPORTS and ACTIVITY
int g_list_state = -1;       // which empty state (or the rows, 0) covers the list area
int g_press_guard = -1;      // widget under the last tap, and its rect
Rect g_press_rect{};
uint32_t g_press_ms = 0;
bool g_press_shown = false;
uint32_t g_last_meter_ms = 0, g_last_checked_ms = 0;
uint32_t g_checked_shown = 0, g_stops_shown = 0;

// ---- Widgets ----
// A button; `sub` makes it two small lines. Unavailable controls are grey, as on the wide screen.
void key(int guard, const Rect& r, const char* label, bool selected = false, bool enabled = true,
         const char* sub = nullptr) {
  if (!g_guard[guard].changed(Signature().add(label).add(sub).add(selected).add(enabled))) return;
  button(r, "", !enabled ? TFT_DARKGREY : selected ? kGreen : kCyan, selected);
  const uint16_t color = !enabled ? kMuted : selected ? kGreen : TFT_WHITE;
  if (sub != nullptr) {
    text(label, r.cx(), r.cy() - 9, enabled ? kCyan : kMuted, kSmall);
    text(sub, r.cx(), r.cy() + 9, color, kSmall);
    return;
  }
  const Font* font = label[0] != '\0' && label[1] == '\0' ? kTitle : kBody;
  M5.Display.setFont(font);
  M5.Display.setTextSize(1);
  if (M5.Display.textWidth(label) > r.w - 6) font = kSmall;
  M5.Display.setFont(nullptr);
  text(label, r.cx(), r.cy(), color, font);
}

// A read-only value between a - and a + button.
void value_cell(int guard, const Rect& r, const char* label, const char* value, uint16_t color) {
  if (!g_guard[guard].changed(Signature().add(label).add(value).add(color))) return;
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, kMuted);
  if (label[0] != '\0') text(label, r.cx(), r.y + 11, kCyan, kSmall);
  text(value, r.cx(), label[0] != '\0' ? r.y + 30 : r.cy(), color, r.w < 100 ? kSmall : kBody);
}

void line(int guard, const Rect& r, const char* value, uint16_t color, const Font* font, uint16_t background = kBg,
          textdatum_t datum = middle_left) {
  if (!g_guard[guard].changed(Signature().add(value).add(color))) return;
  clear(r, background);
  text_fit(value, datum == middle_right ? r.x + r.w : r.x, r.cy(), r.w, color, font, datum);
}

struct RowText {
  char left[24] = "", middle[24] = "", right[24] = "";
  const char* label = "";
  const char* note = "";
  bool selected = false;
};

void list_line(int guard, const Rect& r, const RowText& row) {
  if (!g_guard[guard].changed(Signature().add(row.left).add(row.middle).add(row.right).add(row.label).add(row.note)
                                  .add(row.selected)))
    return;
  button(r, "", row.selected ? kGreen : kCyan, row.selected);
  text(row.left, r.x + 8, r.y + 14, TFT_WHITE, kBody, middle_left);
  text(row.middle, r.x + 146, r.y + 14, TFT_WHITE, kBody, middle_left);
  text(row.right, r.x + r.w - 8, r.y + 14, TFT_WHITE, kBody, middle_right);
  text_fit(row.label, r.x + 8, r.y + 33, r.w - 104, TFT_LIGHTGREY, kSmall);
  text(row.note, r.x + r.w - 8, r.y + 33, kMuted, kSmall, middle_right);
}

void empty_row(int guard, const Rect& r) {
  if (g_guard[guard].changed(Signature().add("no row"))) clear(r);
}

void page_title(const char* title, const char* subtitle) {
  text(title, kPageTitle.x, kPageTitle.cy(), TFT_WHITE, kBody, middle_left);
  text_fit(subtitle, kPageSubtitle.x, kPageSubtitle.cy(), kPageSubtitle.w, kMuted, kSmall);
}

// True when the tap is on `r`; remembers the widget so its press can be shown.
bool tap(int guard, const Rect& r, int32_t x, int32_t y) {
  if (!r.contains(x, y)) return false;
  g_press_guard = guard;
  g_press_rect = r;
  return true;
}

void end_press() {
  if (g_press_shown && g_press_guard >= 0) g_guard[g_press_guard].invalidate();
  g_press_guard = -1;
  g_press_shown = false;
}

// Immediate feedback, before the action runs. Reading the catalog from the SD card can take a while: say so.
void show_press(ActionKind kind) {
  if (g_press_guard < 0) return;
  const Rect& r = g_press_rect;
  g_press_shown = true;
  g_press_ms = millis();
  if (kind == ActionKind::reload_catalog || kind == ActionKind::radius_cycle) {
    button(r, "LOADING...", kYellow, true, kSmall);
    end_press();
    return;
  }
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, TFT_WHITE);
  M5.Display.drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 7, TFT_WHITE);
}

// ---- Receiver gain, shared by LISTEN and SCOPE ----
struct GainState {
  bool agc_ok, gain_ok, rtl_ok, agc_on, rtl_on;
  char value[16];
};

GainState gain_state() {
  using receiver_controls::Availability;
  using receiver_controls::Control;
  const auto agc = receiver_controls::item(Control::tuner_agc, g_snapshot.controls);
  const auto gain = receiver_controls::item(Control::rf_gain, g_snapshot.controls);
  const auto rtl = receiver_controls::item(Control::rtl_agc, g_snapshot.controls);
  GainState s{};
  s.agc_ok = agc.availability == Availability::enabled;
  s.gain_ok = gain.availability == Availability::enabled;
  s.rtl_ok = rtl.availability == Availability::enabled;
  s.agc_on = s.agc_ok && agc.active;
  s.rtl_on = s.rtl_ok && rtl.active;
  if (!s.gain_ok) std::snprintf(s.value, sizeof(s.value), "N/A");
  else if (s.agc_on) std::snprintf(s.value, sizeof(s.value), "AUTO");
  else std::snprintf(s.value, sizeof(s.value), "%.1f dB", static_cast<double>(gain.value) / 10.0);
  return s;
}

const char* on_off(bool available, bool on) { return !available ? "N/A" : on ? "ON" : "OFF"; }

void squelch_text(char* out, size_t size) { setup_value(2, out, size); }

// ---- LISTEN ----
void draw_meter() {
  if (!g_guard[5].changed(Signature().add(static_cast<int>(lroundf(g_meter_snr_db * 10.0f))).add(g_meter_open)
                              .add(g_snapshot.scan.squelch_db)))
    return;
  const Rect inner{kMeter.x + 2, kMeter.y + 2, kMeter.w - 4, kMeter.h - 4};
  const int filled = static_cast<int>(inner.w * std::clamp(g_meter_snr_db / 30.0f, 0.0f, 1.0f));
  const int threshold =
      static_cast<int>(inner.w * std::clamp(static_cast<float>(g_snapshot.scan.squelch_db) / 30.0f, 0.0f, 1.0f));
  clear({inner.x, inner.y, filled, inner.h}, g_meter_open ? kGreen : kYellow);
  clear({inner.x + filled, inner.y, inner.w - filled, inner.h}, kPanel);
  clear({inner.x + std::min(threshold, inner.w - 3), inner.y, 3, inner.h}, kAmber);
}

void draw_listen() {
  char value[80];
  const Snapshot& s = g_snapshot;
  std::snprintf(value, sizeof(value), "%.3f", mhz(s.frequency_hz));
  if (g_guard[0].changed(Signature().add(value))) {
    clear(kNowFrequency, kPanel);
    text(value, kNowFrequency.x + 2, kNowFrequency.cy(), TFT_WHITE, kHuge, middle_left);
    text("MHz", kNowFrequency.x + 250, kNowFrequency.cy() + 8, kCyan, kTitle, middle_left);
  }
  if (g_guard[1].changed(Signature().add(state_color())))
    M5.Display.drawRoundRect(kNowCard.x, kNowCard.y, kNowCard.w, kNowCard.h, 10, state_color());
  line(2, kNowState, state_name(s.scan_state), state_color(), kBody, kPanel, middle_right);
  line(3, kNowMode, "AM", state_color(), kBody, kPanel, middle_right);
  line(4, kNowLabel, s.current_label[0] ? s.current_label : "AIRBAND", TFT_LIGHTGREY, kSmall, kPanel);
  draw_meter();
  std::snprintf(value, sizeof(value), "SNR %.0f dB   SQL +%d dB   %s", static_cast<double>(g_meter_snr_db),
                static_cast<int>(s.scan.squelch_db), g_meter_open ? "OPEN" : "CLOSED");
  line(6, kMeterText, value, g_meter_open ? kGreen : kMuted, kBody, kPanel);

  const bool scanning = s.scan_state != ScanState::off, held = s.scan_state == ScanState::held;
  key(7, control(0, 0), scanning ? "STOP SCAN" : "START SCAN", scanning);
  key(8, control(1, 0), held ? "RESUME" : "HOLD", held, scanning);
  key(9, control(2, 0), "SKIP", false, scanning);
  key(10, control(0, 1), "FREQ -");
  key(11, control(1, 1), "121.500 GUARD", s.frequency_hz == kGuardFrequencyHz);
  key(12, control(2, 1), "FREQ +");
  key(13, control(0, 2), source_name(s.scan.source), s.scan.source == ScanSource::airport_bank);
  key(14, control(1, 2), spacing_name(s.scan.spacing));
  key(15, control(2, 2), s.catalog_loaded ? "AVIATION DATA" : "NO AVIATION DATA", s.catalog_loaded, true,
      s.catalog_loaded ? "READY" : nullptr);

  const Rect row{kStatus.x, kStatus.y, kStatus.w, 14};
  std::snprintf(value, sizeof(value), "%lu stops   %lu checked   bank %u   guard %s",
                static_cast<unsigned long>(g_stops_shown), static_cast<unsigned long>(g_checked_shown),
                static_cast<unsigned>(s.bank_count), s.scan.priority_guard ? "ON" : "OFF");
  line(16, row, value, TFT_WHITE, kSmall);
  std::snprintf(value, sizeof(value), "SQL +%d dB   hang %.1fs", static_cast<int>(s.scan.squelch_db),
                static_cast<double>(s.scan.hang_ms) / 1000.0);
  line(17, kSettingsLine, value, TFT_WHITE, kSmall);
  const Rect note{row.x, row.y + 28, row.w, 14};
  if (!s.location_configured)
    line(18, note, "Location not set: airport labels and bank scanning are off.", kAmber, kSmall);
  else if (!s.catalog_loaded)
    line(18, note, "No aviation data: manual tuning and full-band scan still work.", kAmber, kSmall);
  else
    line(18, note, "Airport bank = closest catalog entries (not RF-decoded).", kGreen, kSmall);

  const GainState gain = gain_state();
  key(19, gain_cell(0), "TUNER AGC", gain.agc_on, gain.agc_ok, on_off(gain.agc_ok, gain.agc_on));
  key(20, gain_cell(1), "GAIN -", false, gain.gain_ok);
  value_cell(21, gain_cell(2), "RF GAIN", gain.value, gain.gain_ok ? TFT_WHITE : kMuted);
  key(22, gain_cell(3), "GAIN +", false, gain.gain_ok);
  key(23, gain_cell(4), "RTL AGC", gain.rtl_on, gain.rtl_ok, on_off(gain.rtl_ok, gain.rtl_on));
}

void draw_listen_static() {
  M5.Display.fillRoundRect(kNowCard.x, kNowCard.y, kNowCard.w, kNowCard.h, 10, kPanel);
  M5.Display.drawRect(kMeter.x, kMeter.y, kMeter.w, kMeter.h, kCyan);
  text("118.000 - 136.975 MHz  AM", kBandLine.x + kBandLine.w, kBandLine.cy(), kMuted, kSmall, middle_right);
  text("Shared receiver gain (same driver controls as AM / Shortwave)", kGainNote.cx(), kGainNote.cy(), kMuted, kSmall);
}

// ---- SCAN ----
void draw_scan() {
  char value[64];
  const Snapshot& s = g_snapshot;
  if (g_guard[0].changed(Signature().add(state_color())))
    M5.Display.drawRoundRect(kScanCard.x, kScanCard.y, kScanCard.w, kScanCard.h, 10, state_color());
  line(1, kScanState, state_name(s.scan_state), state_color(), kBody, kPanel);
  std::snprintf(value, sizeof(value), "target %.3f MHz", mhz(s.frequency_hz));
  line(2, kScanTarget, value, state_color(), kBody, kPanel);
  std::snprintf(value, sizeof(value), "%s   %s   SQL +%d dB", source_name(s.scan.source), spacing_name(s.scan.spacing),
                static_cast<int>(s.scan.squelch_db));
  line(3, kScanSettings, value, kMuted, kSmall, kPanel);
  const bool scanning = s.scan_state != ScanState::off;
  key(4, kScanButton, scanning ? "STOP SCAN" : "START SCAN", scanning);

  const bool empty = s.bank_count == 0;
  if (g_list_state != static_cast<int>(empty)) {
    g_list_state = empty;
    clear({X, bank_row(0).y, W, bank_row(kBankRows - 1).y + 44 - bank_row(0).y});
    for (int i = 0; i < kBankRows; ++i) g_guard[5 + i].invalidate();
    if (empty)
      text_wrapped("No airport bank loaded. Switch to FULL BAND or reload the FAA data pack.", 240, 270, W - 24, 26, 3,
                   kAmber, kBody);
  }
  if (empty) return;
  for (int i = 0; i < kBankRows; ++i) {
    if (i >= s.bank_count) {
      empty_row(5 + i, bank_row(i));
      continue;
    }
    RowText row;
    std::snprintf(row.left, sizeof(row.left), "%d   %.3f MHz", i + 1, mhz(s.bank[i].frequency_hz));
    row.label = s.bank[i].label;
    row.selected = s.bank[i].frequency_hz == s.frequency_hz;
    list_line(5 + i, bank_row(i), row);
  }
}

void draw_scan_static() {
  page_title("SMART SCAN", "Fast memory-bank scan first; full-band scan remains available.");
  M5.Display.fillRoundRect(kScanCard.x, kScanCard.y, kScanCard.w, kScanCard.h, 10, kPanel);
  text("SCAN BANK", kBankTitle.x, kBankTitle.cy(), kCyan, kSmall, middle_left);
}

// ---- AIRPORTS and ACTIVITY ----
constexpr int kRowGuard = 8;

int list_pages(int count) { return std::max(1, (count + kListRows - 1) / kListRows); }

void draw_pager(int count) {
  const int pages = list_pages(count);
  g_list_page = std::clamp(g_list_page, 0, pages - 1);
  key(2, kPagePrevious, "<", false, g_list_page > 0);
  key(3, kPageNext, ">", false, g_list_page + 1 < pages);
  char value[16];
  std::snprintf(value, sizeof(value), "%d/%d", g_list_page + 1, pages);
  if (!g_guard[4].changed(Signature().add(value).add(count))) return;
  clear(kPageText);
  text(value, kPageText.cx(), kPageText.y + 14, TFT_WHITE, kBody);
  std::snprintf(value, sizeof(value), "%d rows", count);
  text(value, kPageText.cx(), kPageText.y + 34, kMuted, kSmall);
}

bool pager_touch(int count, int32_t x, int32_t y) {
  if (g_list_page > 0 && tap(2, kPagePrevious, x, y)) --g_list_page;
  else if (g_list_page + 1 < list_pages(count) && tap(3, kPageNext, x, y)) ++g_list_page;
  else return false;
  return true;
}

// Index of the entry under a tap, or -1.
int list_touch(int count, int32_t x, int32_t y) {
  for (int i = 0; i < kListRows; ++i) {
    const int index = g_list_page * kListRows + i;
    if (index < count && tap(kRowGuard + i, list_row(i), x, y)) return index;
  }
  return -1;
}

// Switches the list area between its rows (state 0, title nullptr) and an empty-state card.
void list_state(int state, const char* title, uint16_t title_color, const char* first, const char* second,
                const char* third) {
  if (g_list_state == state) return;
  g_list_state = state;
  for (int i = 0; i < kListRows; ++i) g_guard[kRowGuard + i].invalidate();
  clear(kListArea);
  if (title == nullptr) return;
  card(kListArea);
  text(title, 240, kListArea.y + 34, title_color, kBody);
  text_wrapped(first, 240, kListArea.y + 78, W - 24, 24, 2, TFT_WHITE, kBody);
  text_wrapped(second, 240, kListArea.y + 142, W - 24, 24, 2, kMuted, kBody);
  text_wrapped(third, 240, kListArea.y + 206, W - 24, 24, 2, kGreen, kBody);
}

void draw_airports() {
  char value[32];
  const Snapshot& s = g_snapshot;
  if (s.scan.radius_nm == 0) std::snprintf(value, sizeof(value), "RADIUS: ANY");
  else std::snprintf(value, sizeof(value), "RADIUS: %u nm", static_cast<unsigned>(s.scan.radius_nm));
  key(0, kListAction0, value, false, s.location_configured);
  key(1, kListAction1, s.location_configured ? "RELOAD DATA" : "SET LOCATION");
  draw_pager(s.catalog_count);
  if (!s.location_configured) {
    list_state(1, "RECEIVER LOCATION NOT SET", kAmber,
               "Set one OrcSDR receiver location for Airband, ADS-B, and OrcMaps.",
               "Airport-bank scanning and station labels stay disabled until location is set.",
               "Manual tuning, 121.500 Guard, and full-band scanning still work.");
    return;
  }
  if (!s.catalog_loaded || s.catalog_count == 0) {
    switch (s.load_result) {
      case LoadResult::no_matching_entries:
        list_state(2, "NO AVIATION DATA NEAR THIS LOCATION", kAmber,
                   "Nothing in the catalog is inside the radius shown above.",
                   "Increase the radius, or use manual tuning / full-band scan.", "");
        break;
      case LoadResult::bad_header:
      case LoadResult::unsupported_rows:
        list_state(3, "AVIATION DATA FORMAT NOT SUPPORTED", kAmber,
                   "The installed file is not an ORCAIR2 airport catalog.",
                   "Install /orcsdr/data/aviation.idx (see docs/airband/README.md).", "");
        break;
      default:
        list_state(4, "AVIATION DATA NOT INSTALLED", kAmber,
                   "Expected file: /orcsdr/data/aviation.idx (ORCAIR2).",
                   "Manual tuning and full-band scan remain available.", "");
        break;
    }
    return;
  }
  list_state(0, nullptr, 0, "", "", "");
  for (int i = 0; i < kListRows; ++i) {
    const int index = g_list_page * kListRows + i;
    if (index >= s.catalog_count) {
      empty_row(kRowGuard + i, list_row(i));
      continue;
    }
    const CatalogEntry& entry = s.catalog[index];
    RowText row;
    std::snprintf(row.left, sizeof(row.left), "%.3f MHz", mhz(entry.frequency_hz));
    std::snprintf(row.middle, sizeof(row.middle), "%s", service_name(entry.service));
    std::snprintf(row.right, sizeof(row.right), "%.1f nm", static_cast<double>(entry.distance_nm));
    row.label = entry.label;
    row.note = source_class_name(entry.source_class);
    row.selected = entry.frequency_hz == s.frequency_hz;
    list_line(kRowGuard + i, list_row(i), row);
  }
}

void draw_activity() {
  const Snapshot& s = g_snapshot;
  key(0, kListAction0, "CLEAR LOG", false, s.activity_count != 0);
  draw_pager(s.activity_count);
  if (s.activity_count == 0) {
    list_state(1, "NO AIRBAND ACTIVITY LOGGED YET", TFT_WHITE, "Start scanning.",
               "Completed transmissions appear here with frequency, length,",
               "peak receiver level, and the catalog label when one is known.");
    return;
  }
  list_state(0, nullptr, 0, "", "", "");
  // The ages move on every 5 s, as on the wide screen; a new entry shows at once.
  if (s.now_ms - g_last_activity_redraw_ms >= 5000u) g_last_activity_redraw_ms = s.now_ms;
  for (int i = 0; i < kListRows; ++i) {
    const int index = g_list_page * kListRows + i;
    if (index >= s.activity_count) {
      empty_row(kRowGuard + i, list_row(i));
      continue;
    }
    const Activity& item = s.activity[index];
    const uint32_t ended = item.start_ms + item.duration_ms;
    const bool newer = static_cast<int32_t>(g_last_activity_redraw_ms - ended) < 0;
    RowText row;
    std::snprintf(row.left, sizeof(row.left), "%.3f MHz", mhz(item.frequency_hz));
    std::snprintf(row.middle, sizeof(row.middle), "%.1fs   +%.0f dB", static_cast<double>(item.duration_ms) / 1000.0,
                  static_cast<double>(item.peak_snr_db));
    format_age(newer ? ended : g_last_activity_redraw_ms, item, row.right, sizeof(row.right));
    row.label = item.label;
    row.selected = item.frequency_hz == s.frequency_hz;
    list_line(kRowGuard + i, list_row(i), row);
  }
}

// ---- SETUP ----
struct SetupRow {
  const char* label;
  const char* help[2];
  ActionKind down, up;   // both the same: one button that cycles the value
};
constexpr SetupRow kSetup[kSetupRows] = {
    {"CHANNEL SPACING", {"25 kHz or 8.33 kHz tuning plan", ""}, ActionKind::spacing_cycle, ActionKind::spacing_cycle},
    {"SCAN SOURCE", {"Closest airport frequencies or the", "complete civil voice band"}, ActionKind::source_cycle,
     ActionKind::source_cycle},
    {"AUDIO / SCAN SQUELCH", {"Open audio and stop scan when the", "carrier is this far above the floor"},
     ActionKind::squelch_down, ActionKind::squelch_up},
    {"SCAN SETTLE", {"Time allowed after each tuner move", "before evaluating activity"}, ActionKind::settle_cycle,
     ActionKind::settle_cycle},
    {"REPLY HANG", {"Wait this long for a reply before", "resuming the scan"}, ActionKind::hang_down,
     ActionKind::hang_up},
    {"121.500 PRIORITY", {"Periodically check the civil", "emergency / guard frequency"}, ActionKind::priority_toggle,
     ActionKind::priority_toggle},
    {"OFFLINE AVIATION DATA", {"Global/local catalog; database", "context is never RF identity"},
     ActionKind::reload_catalog, ActionKind::reload_catalog}};

void draw_setup_static() {
  for (int i = 0; i < kSetupRows; ++i) {
    const Rect row = setup_row(i), r = setup_text(i);
    M5.Display.fillRoundRect(row.x, row.y, row.w, row.h, 8, kPanel);
    text(kSetup[i].label, r.x, r.y + 10, TFT_WHITE, kSmall, middle_left);
    for (int n = 0; n < 2; ++n) text_fit(kSetup[i].help[n], r.x, r.y + 25 + n * 14, r.w, kMuted, kSmall);
  }
}

void draw_setup() {
  char value[32];
  for (int i = 0; i < kSetupRows; ++i) {
    setup_value(i, value, sizeof(value));
    if (kSetup[i].down != kSetup[i].up) {
      key(i * 3, setup_minus(i), "-");
      value_cell(i * 3 + 1, setup_value_rect(i), "", value, TFT_WHITE);
      key(i * 3 + 2, setup_plus(i), "+");
    } else {
      key(i * 3 + 1, setup_cycle(i), i == 6 && !g_snapshot.catalog_loaded ? "RELOAD DATA" : value,
          i == 5 && g_snapshot.scan.priority_guard);
    }
  }
}

// ---- SCOPE (the live trace itself is dashboard_draw_spectrum, shared with the wide screen) ----
constexpr int kStepGuard = 5;     // three per group
constexpr int kButtonGuard = 20;

void draw_scope_axis() {
  if (!g_guard[2].changed(Signature().add(g_scope_span_hz).add(g_snapshot.frequency_hz))) return;
  clear({kScopeX, kScopeAxisY, kScopeW, kScopeAxisH});
  if (g_scope_span_hz == 0) return;
  const uint32_t half = g_scope_span_hz / 2u, centre = g_snapshot.frequency_hz;
  const int y = kScopeAxisY + kScopeAxisH / 2;
  char value[16];
  format_mhz(value, sizeof(value), centre > half ? centre - half : 0u);
  text(value, kScopeX + 4, y, TFT_LIGHTGREY, kSmall, middle_left);
  format_mhz(value, sizeof(value), centre);
  text(value, kScopeX + kScopeW / 2, y, kCyan, kSmall);
  format_mhz(value, sizeof(value), centre + half);
  text(value, kScopeX + kScopeW - 4, y, TFT_LIGHTGREY, kSmall, middle_right);
}

void draw_scope_status() {
  char value[64];
  std::snprintf(value, sizeof(value), "SNR %.0f dB   SQL +%d   %s", static_cast<double>(g_meter_snr_db),
                static_cast<int>(g_snapshot.scan.squelch_db), g_meter_open ? "OPEN" : "CLOSED");
  line(1, kScopeStatus, value, g_meter_open ? kGreen : TFT_LIGHTGREY, kSmall);
}

void stepper(int group, const char* label, const char* value, uint16_t color, bool enabled = true) {
  const int guard = kStepGuard + group * 3;
  key(guard, scope_minus(group), "-", false, enabled);
  value_cell(guard + 1, scope_value(group), label, value, color);
  key(guard + 2, scope_plus(group), "+", false, enabled);
}

void draw_scope_controls() {
  using waterfall_style::Screen;
  char value[32];
  const Snapshot& s = g_snapshot;
  const GainState gain = gain_state();
  key(3, kScopePaletteChip, "PALETTE", false, true,
      waterfall_style::palette_name(waterfall_style::palette(Screen::airband)));
  key(4, kScopeSpeedChip, "SPEED", false, true, waterfall_style::speed_name(waterfall_style::speed(Screen::airband)));
  format_mhz(value, sizeof(value), s.frequency_hz);
  stepper(0, "CHANNEL MHz", value, TFT_WHITE);
  if (g_scope_span_hz)
    std::snprintf(value, sizeof(value), "%lu kHz", static_cast<unsigned long>(g_scope_span_hz / 1000u));
  else
    std::snprintf(value, sizeof(value), "--");
  stepper(1, "SPAN", value, kGreen);
  stepper(2, "GAIN", gain.value, gain.gain_ok ? kGreen : kMuted, gain.gain_ok);
  squelch_text(value, sizeof(value));
  stepper(3, g_meter_open ? "SQUELCH (open)" : "SQUELCH", value, g_meter_open ? kGreen : TFT_WHITE);
  std::snprintf(value, sizeof(value), "%.0f kHz", static_cast<double>(s.filter_hz) / 1000.0);
  stepper(4, "FILTER", value, kYellow);
  const bool scanning = s.scan_state != ScanState::off;
  key(kButtonGuard, scope_button(0), !gain.agc_ok ? "AGC N/A" : gain.agc_on ? "AGC ON" : "AGC OFF", gain.agc_on,
      gain.agc_ok);
  key(kButtonGuard + 1, scope_button(1), scanning ? "STOP" : "SCAN", scanning);
  key(kButtonGuard + 2, scope_button(2), "121.5", s.frequency_hz == kGuardFrequencyHz);
}

void draw_scope() {
  char value[32];
  std::snprintf(value, sizeof(value), "%.3f MHz  AM", mhz(g_snapshot.frequency_hz));
  line(0, kScopeTitle, value, TFT_WHITE, kTitle);
  draw_scope_status();
  draw_scope_axis();
  draw_scope_controls();
}

void draw_scope_static() {
  M5.Display.drawRect(kScopeX, kScopeSpecY, kScopeW, kScopeSpecH, kCyan);
  M5.Display.drawRect(kScopeX, kScopeWfY, kScopeW, kScopeWfH, kCyan);
  g_scope_ceiling_valid = false;
  M5.Display.setScrollRect(kScopeX + 1, kScopeWfY + 1, kScopeW - 2, kScopeWfH - 2, kBg);
}

// ---- Page ----
void draw_dynamic() {
  switch (g_tab) {
    case Tab::listen: draw_listen(); break;
    case Tab::scan: draw_scan(); break;
    case Tab::airports: draw_airports(); break;
    case Tab::activity: draw_activity(); break;
    case Tab::setup: draw_setup(); break;
    case Tab::scope: draw_scope(); break;
  }
}

// The level moves constantly on a noisy channel: show it in 2 dB steps, at most every 150 ms.
void sample_live_values(bool force) {
  const Snapshot& s = g_snapshot;
  if (force || s.squelch_open != g_meter_open ||
      (std::fabs(s.snr_db - g_meter_snr_db) >= 2.0f && s.now_ms - g_last_meter_ms >= 150u)) {
    g_meter_snr_db = s.snr_db;
    g_meter_open = s.squelch_open;
    g_last_meter_ms = s.now_ms;
  }
  if (force || s.stops != g_stops_shown || s.now_ms - g_last_checked_ms >= 1000u) {
    g_stops_shown = s.stops;
    g_checked_shown = s.channels_checked;
    g_last_checked_ms = s.now_ms;
  }
}

void draw_content() {
  M5.Display.startWrite();
  M5.Display.clearScrollRect();
  clear({0, kHeaderH, 480, 480 - kHeaderH});
  for (auto& guard : g_guard) guard.invalidate();
  g_press_guard = -1;
  g_press_shown = false;
  g_list_state = -1;
  g_last_activity_redraw_ms = g_snapshot.now_ms;
  sample_live_values(true);
  tabs(kTabNames, kTabCount, static_cast<int>(g_tab));
  switch (g_tab) {
    case Tab::listen: draw_listen_static(); break;
    case Tab::scan: draw_scan_static(); break;
    case Tab::airports:
      page_title("AIRPORT / ATC CHANNELS", "Offline catalog: rows are database context, not RF identity.");
      break;
    case Tab::activity:
      page_title("ACTIVITY", "Bounded local log of transmissions that opened the scanner.");
      break;
    case Tab::setup: draw_setup_static(); break;
    case Tab::scope: draw_scope_static(); break;
  }
  draw_dynamic();
  M5.Display.endWrite();
}

// ---- Touch ----
Action listen_touch(int32_t x, int32_t y) {
  static constexpr ActionKind kinds[9] = {
      ActionKind::scan_toggle,  ActionKind::hold_toggle,   ActionKind::skip,
      ActionKind::tune_down,    ActionKind::tune_guard,    ActionKind::tune_up,
      ActionKind::source_cycle, ActionKind::spacing_cycle, ActionKind::reload_catalog};
  const bool scanning = g_snapshot.scan_state != ScanState::off;
  for (int i = 0; i < 9; ++i)
    if ((scanning || (i != 1 && i != 2)) && tap(7 + i, control(i % 3, i / 3), x, y)) return {kinds[i]};
  const GainState gain = gain_state();
  if (gain.agc_ok && tap(19, gain_cell(0), x, y)) return {ActionKind::tuner_agc_toggle};
  if (gain.gain_ok && tap(20, gain_cell(1), x, y)) return {ActionKind::gain_down};
  if (gain.gain_ok && tap(22, gain_cell(3), x, y)) return {ActionKind::gain_up};
  if (gain.rtl_ok && tap(23, gain_cell(4), x, y)) return {ActionKind::rtl_agc_toggle};
  return {};
}

Action scan_touch(int32_t x, int32_t y) {
  if (tap(4, kScanButton, x, y)) return {ActionKind::scan_toggle};
  for (int i = 0; i < std::min<int>(kBankRows, g_snapshot.bank_count); ++i)
    if (tap(5 + i, bank_row(i), x, y)) return {ActionKind::tune_catalog, i};
  return {};
}

Action airports_touch(int32_t x, int32_t y) {
  if (g_snapshot.location_configured && tap(0, kListAction0, x, y)) return {ActionKind::radius_cycle};
  if (tap(1, kListAction1, x, y))
    return {g_snapshot.location_configured ? ActionKind::reload_catalog : ActionKind::open_location_settings};
  if (pager_touch(g_snapshot.catalog_count, x, y)) return {};
  const int index = list_touch(g_snapshot.catalog_count, x, y);
  return index < 0 ? Action{} : Action{ActionKind::tune_catalog, index};
}

Action activity_touch(int32_t x, int32_t y) {
  if (g_snapshot.activity_count && tap(0, kListAction0, x, y)) return {ActionKind::clear_activity};
  if (pager_touch(g_snapshot.activity_count, x, y)) return {};
  const int index = list_touch(g_snapshot.activity_count, x, y);
  return index < 0 ? Action{} : Action{ActionKind::tune_catalog, -index - 1};
}

Action setup_touch(int32_t x, int32_t y) {
  for (int i = 0; i < kSetupRows; ++i) {
    if (kSetup[i].down == kSetup[i].up) {
      if (tap(i * 3 + 1, setup_cycle(i), x, y)) return {kSetup[i].down};
    } else {
      if (tap(i * 3, setup_minus(i), x, y)) return {kSetup[i].down};
      if (tap(i * 3 + 2, setup_plus(i), x, y)) return {kSetup[i].up};
    }
  }
  return {};
}

Action scope_touch(int32_t x, int32_t y) {
  using waterfall_style::Screen;
  static constexpr ActionKind steps[5][2] = {{ActionKind::tune_down, ActionKind::tune_up},
                                             {ActionKind::span_down, ActionKind::span_up},
                                             {ActionKind::gain_down, ActionKind::gain_up},
                                             {ActionKind::squelch_down, ActionKind::squelch_up},
                                             {ActionKind::filter_down, ActionKind::filter_up}};
  const GainState gain = gain_state();
  for (int i = 0; i < 5; ++i) {
    if (i == 2 && !gain.gain_ok) continue;
    if (tap(kStepGuard + i * 3, scope_minus(i), x, y)) return {steps[i][0]};
    if (tap(kStepGuard + i * 3 + 2, scope_plus(i), x, y)) return {steps[i][1]};
  }
  if (gain.agc_ok && tap(kButtonGuard, scope_button(0), x, y)) return {ActionKind::tuner_agc_toggle};
  if (tap(kButtonGuard + 1, scope_button(1), x, y)) return {ActionKind::scan_toggle};
  if (tap(kButtonGuard + 2, scope_button(2), x, y)) return {ActionKind::tune_guard};
  if (tap(3, kScopePaletteChip, x, y)) {
    waterfall_style::next_palette(Screen::airband);
    return {};
  }
  if (tap(4, kScopeSpeedChip, x, y)) {
    waterfall_style::next_speed(Screen::airband);
    return {};
  }
  return scope_plot_touch(x, y);
}

}  // namespace

void dashboard_draw() {
  if (!g_active) return;
  dashboard_header("AIRBAND RX", audio_header::Control{}, 0, g_snapshot.sound_enabled, g_snapshot.battery_percent);
  draw_content();
}

void dashboard_update(const Snapshot& snapshot) {
  if (!g_active) return;
  M5.Display.startWrite();
  dashboard_header_update(g_snapshot.battery_percent, snapshot.battery_percent, g_snapshot.sound_enabled,
                          snapshot.sound_enabled);
  if (snapshot.frequency_hz != g_snapshot.frequency_hz) g_scope_ceiling_valid = false;
  g_snapshot = snapshot;
  if (g_press_shown && millis() - g_press_ms >= kPressMs) end_press();
  sample_live_values(false);
  draw_dynamic();
  M5.Display.endWrite();
}

Action dashboard_handle_touch(int32_t x, int32_t y) {
  if (!g_active) return {};
  if (audio_header::home_hit(x, y)) return {ActionKind::exit_home};
  if (audio_header::settings_hit(x, y)) return {ActionKind::open_settings};
  if (const int next = tab_at(x, y, kTabCount); next >= 0) {
    if (next != static_cast<int>(g_tab)) {
      set_tab(static_cast<Tab>(next));
      g_list_page = 0;
      draw_content();
    }
    return {};
  }
  end_press();   // the previous tap's highlight, if it is still showing
  Action action{};
  switch (g_tab) {
    case Tab::listen: action = listen_touch(x, y); break;
    case Tab::scan: action = scan_touch(x, y); break;
    case Tab::airports: action = airports_touch(x, y); break;
    case Tab::activity: action = activity_touch(x, y); break;
    case Tab::setup: action = setup_touch(x, y); break;
    case Tab::scope: action = scope_touch(x, y); break;
  }
  show_press(action.kind);
  return action;
}

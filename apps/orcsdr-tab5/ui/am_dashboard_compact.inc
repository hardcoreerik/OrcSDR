// 480x480 view of the AM dashboard (CoreP4X). Included by am_dashboard.cpp, which owns the presets, the scan results
// and the storage: only drawing and touch differ from the 1280x720 screen.

namespace {

using namespace cui;
using namespace layout;
using ui::RedrawGuard;
using ui::Signature;

constexpr int kTabCount = static_cast<int>(View::count);
constexpr const char* kTabNames[kTabCount] = {"LISTEN", "FINDER", "SPECTRUM", "SETTINGS"};
RedrawGuard g_guard[16];

bool dialog_open() { return g_preset_modal || g_scan_prompt; }

const GainLayout* gain_layout() {
  switch (g_view) {
    case View::listen: return &kListenGain;
    case View::spectrum: return &kSpectrumGain;
    case View::settings: return &kSettingsGain;
    default: return nullptr;
  }
}

ScopeView scope_view() {
  const int32_t half = static_cast<int32_t>(g_snapshot.filter_bandwidth_hz / 2);
  return {kPlot, kWaterfall, waterfall_style::Screen::am, g_snapshot.frequency_hz, g_snapshot.span_hz, -half, half, false};
}

void draw_gain(RedrawGuard& guard) {
  const Snapshot& s = g_snapshot;
  const bool clipping = s.clipping_percent > kSmartGainClippingLimitPercent;
  if (!guard.changed(Signature().add(s.gain_available).add(s.rtl_agc_available).add(s.rtl_agc).add(s.gain_auto)
                         .add(s.gain_auto_selecting).add(s.gain_tenth_db)
                         .add(clipping ? static_cast<int>(s.clipping_percent * 100.0f) : -1)))
    return;
  const GainLayout& l = *gain_layout();
  if (s.gain_available) {
    gain_row(l, {s.gain_auto, s.gain_auto_selecting, s.gain_tenth_db, s.clipping_percent}, kBg);
    return;
  }
  // Direct Q sampling bypasses the tuner: there is no tuner gain, only the RTL AGC.
  clear({l.slider.x - 10, l.mode.y, l.slider.w + 20, l.mode.h});
  button(l.mode, s.rtl_agc_available ? "RTL AGC" : "SMART",
         !s.rtl_agc_available ? kMuted : s.rtl_agc ? kGreen : kCyan, s.rtl_agc_available && s.rtl_agc, kSmall);
  text("GAIN", l.slider.x, l.mode.y + 9, kMuted, kSmall, middle_left);
  text(!s.rtl_agc_available ? "DIRECT Q" : s.rtl_agc ? "DIRECT Q / ON" : "DIRECT Q / OFF", l.slider.x + l.slider.w,
       l.mode.y + 9, kMuted, kSmall, middle_right);
  M5.Display.fillRoundRect(l.slider.x, l.slider.y, l.slider.w, l.slider.h, l.slider.h / 2, kGrid);
}

// ---- LISTEN ----
void draw_listen_static() {
  button(cell(kTuneRow, 0, 4), "TUNE -");
  button(cell(kTuneRow, 1, 4), "TUNE +");
  button(cell(kTuneRow, 3, 4), "DIRECT", kGreen);
  button(kSaveCurrent, "SAVE CURRENT", kGreen);
}

void draw_listen_dynamic() {
  char value[48], khz[16];
  const Snapshot& s = g_snapshot;
  if (g_guard[0].changed(Signature().add(s.db_match))) {
    clear(kMatch);
    text_fit(s.db_match, 240, kMatch.cy(), kMatch.w, kGreen, kSmall, middle_center);
  }
  if (g_guard[1].changed(Signature().add(s.frequency_hz))) {
    clear(kFrequency);
    format_khz(khz, sizeof(khz), s.frequency_hz);
    text(khz, kFrequency.x + 226, kFrequency.cy(), TFT_WHITE, kHuge, middle_right);
    text("kHz", kFrequency.x + 238, kFrequency.cy() + 8, TFT_WHITE, kTitle, middle_left);
  }
  if (g_guard[2].changed(Signature().add(s.step_hz).add(s.filter_bandwidth_hz))) {
    clear(kTuning);
    format_khz(khz, sizeof(khz), s.step_hz);
    snprintf(value, sizeof(value), "STEP %s kHz", khz);
    text(value, kTuning.x + kTuning.w, kTuning.y + 14, kCyan, kBody, middle_right);
    button(cell(kTuneRow, 2, 4), value, kCyan, false, kSmall);
    snprintf(value, sizeof(value), "BW %lu kHz", static_cast<unsigned long>(s.filter_bandwidth_hz / 1000));
    text(value, kTuning.x + kTuning.w, kTuning.y + 38, kCyan, kBody, middle_right);
  }
  const int lit = static_cast<int>(std::clamp((s.relative_dbfs + 90.0f) / 70.0f, 0.0f, 1.0f) * 20);
  if (g_guard[3].changed(Signature().add(lit))) meter(kMeter, s.relative_dbfs, -90.0f, -20.0f, 20);
  if (g_guard[4].changed(Signature().add(static_cast<int>(lroundf(s.relative_dbfs))).add(s.running))) {
    clear(kLevelText);
    snprintf(value, sizeof(value), "%.0f dBFS %s", static_cast<double>(s.relative_dbfs), s.running ? "RECEIVING" : "STOPPED");
    text(value, kLevelText.x + kLevelText.w, kLevelText.cy(), s.running ? kGreen : TFT_RED, kSmall, middle_right);
  }
  draw_gain(g_guard[5]);
  for (int i = 0; i < static_cast<int>(kPresetsPerPage); ++i) {
    const bool selected = i == s.selected_preset;
    if (!g_guard[6 + i].changed(Signature().add(s.presets_hz[i]).add(selected))) continue;
    if (s.presets_hz[i]) format_khz(khz, sizeof(khz), s.presets_hz[i]);
    button(preset_rect(i), s.presets_hz[i] ? khz : "EMPTY", selected ? kGreen : kGrid, selected);
  }
  if (g_guard[12].changed(Signature().add(s.preset_page).add(s.preset_pages).add(s.preset_count))) {
    button(kPageDown, "<", s.preset_page ? kCyan : kMuted);
    button(kPageUp, ">", s.preset_page + 1 < s.preset_pages ? kCyan : kMuted);
    clear(kPageText);
    snprintf(value, sizeof(value), "PRESETS %u/%u", s.preset_page + 1u, static_cast<unsigned>(s.preset_pages));
    text(value, kPageText.cx(), kPageText.y + 15, kCyan, kSmall);
    snprintf(value, sizeof(value), "%u SAVED", static_cast<unsigned>(s.preset_count));
    text(value, kPageText.cx(), kPageText.y + 35, TFT_WHITE, kSmall);
  }
}

// ---- FINDER ----
void draw_finder_static() {
  text("Tap a station to tune, its box to select it.", 240, kFinderHint.cy(), kMuted, kSmall);
  button(kDiscard, "DISCARD", TFT_RED);
  button(kSaveSelected, "SAVE SELECTED", kGreen);
}

void draw_finder_dynamic() {
  char value[48];
  const Snapshot& s = g_snapshot;
  const unsigned percent = s.scan_total ? s.scan_step * 100u / s.scan_total : 0;
  if (g_guard[0].changed(Signature().add(s.scan_active).add(s.scan_active ? s.scan_frequency_hz : 0u).add(percent))) {
    snprintf(value, sizeof(value), "STOP  %lu kHz  %u%%", static_cast<unsigned long>(s.scan_frequency_hz / 1000), percent);
    button(kScan, s.scan_active ? value : "SCAN BAND", s.scan_active ? TFT_RED : kGreen, s.scan_active);
  }
  if (g_guard[1].changed(Signature().add(g_scan_spacing)))
    button(kPlan, g_scan_spacing == 9000 ? "PLAN 9 kHz" : "PLAN 10 kHz");
  for (int i = 0; i < static_cast<int>(kScanResultCapacity); ++i) {
    const bool found = i < g_scan_result_count, selected = found && g_scan_results_selected[i];
    if (!g_guard[2 + i].changed(Signature().add(found).add(selected).add(found ? g_scan_results_hz[i] : 0u))) continue;
    const Rect r = result_rect(i);
    button(r, found ? "" : "--", selected ? kGreen : kGrid, selected);
    if (!found) continue;
    M5.Display.drawRect(r.x + 16, r.cy() - 12, 24, 24, selected ? kGreen : kMuted);
    if (selected) M5.Display.fillRect(r.x + 21, r.cy() - 7, 14, 14, kGreen);
    snprintf(value, sizeof(value), "%lu kHz", static_cast<unsigned long>(g_scan_results_hz[i] / 1000));
    text(value, r.x + kResultCheckW + 8, r.y + 24, TFT_WHITE, kBody, middle_left);
    snprintf(value, sizeof(value), "%.1f dBFS", static_cast<double>(g_scan_results_dbfs[i]));
    text(value, r.x + kResultCheckW + 8, r.y + 50, kMuted, kSmall, middle_left);
  }
}

// ---- SPECTRUM ----
void draw_spectrum_static() {
  scope_static(scope_view());
  button(kSpanDown, "-", kCyan, false, kTitle);
  button(kSpanUp, "+", kCyan, false, kTitle);
}

void draw_spectrum_dynamic() {
  char value[48], khz[16];
  const Snapshot& s = g_snapshot;
  if (g_guard[0].changed(Signature().add(s.frequency_hz))) {
    clear(kSpecFrequency);
    format_khz(khz, sizeof(khz), s.frequency_hz);
    snprintf(value, sizeof(value), "%s kHz", khz);
    text(value, kSpecFrequency.x, kSpecFrequency.cy(), TFT_WHITE, kTitle, middle_left);
  }
  if (g_guard[1].changed(Signature().add(s.step_hz))) {
    clear(kSpecInfo);
    format_khz(khz, sizeof(khz), s.step_hz);
    snprintf(value, sizeof(value), "STEP %s kHz", khz);
    text(value, kSpecInfo.x + kSpecInfo.w, kSpecInfo.cy(), kGreen, kBody, middle_right);
  }
  if (g_guard[2].changed(Signature().add(s.filter_bandwidth_hz))) {
    clear(kFilterText);
    clear({kFilterTrack.x - 10, kFilterTrack.y - 5, kFilterTrack.w + 20, kFilterTrack.h + 12});
    snprintf(value, sizeof(value), "FILTER %lu k", static_cast<unsigned long>(s.filter_bandwidth_hz / 1000));
    text(value, kFilterText.x, kFilterText.cy(), kGreen, kBody, middle_left);
    slider(kFilterTrack, (static_cast<float>(s.filter_bandwidth_hz) - 3000.0f) / 27000.0f, kGreen);
  }
  if (g_guard[3].changed(Signature().add(s.span_hz))) {
    clear(kSpanValue);
    text("SPAN", kSpanValue.cx(), kSpanValue.y + 13, kCyan, kSmall);
    snprintf(value, sizeof(value), "%lu k", static_cast<unsigned long>(s.span_hz / 1000));
    text(value, kSpanValue.cx(), kSpanValue.y + 33, TFT_WHITE, kBody);
  }
  draw_gain(g_guard[4]);
}

// ---- SETTINGS ----
void draw_settings_static() {
  button(kVolDown, "VOL -");
  button(kVolUp, "VOL +");
  button(kDevice, "DEVICE SETTINGS");
  button(kHome, "HOME", kGreen, true);
}

void draw_settings_dynamic() {
  char value[64], khz[16];
  const Snapshot& s = g_snapshot;
  if (g_guard[0].changed(Signature().add(s.sound_enabled)))
    button(kSound, s.sound_enabled ? "SOUND ON" : "SOUND OFF", s.sound_enabled ? kGreen : TFT_RED, true);
  if (g_guard[1].changed(Signature().add(s.step_hz))) {
    format_khz(khz, sizeof(khz), s.step_hz);
    snprintf(value, sizeof(value), "STEP %s kHz", khz);
    button(kStep, value);
  }
  if (g_guard[2].changed(Signature().add(s.graphics_enabled)))
    button(kGraphics, s.graphics_enabled ? "SPECTRUM ON" : "SPECTRUM OFF", s.graphics_enabled ? kGreen : TFT_RED, true);
  if (g_guard[3].changed(Signature().add(s.recording)))
    button(kRecord, s.recording ? "STOP RECORDING" : "RECORD AUDIO", TFT_RED, s.recording);
  if (g_guard[4].changed(Signature().add(s.volume).add(s.filter_bandwidth_hz))) {
    clear(kStatus);
    snprintf(value, sizeof(value), "VOLUME %u%%     FILTER %lu kHz", s.volume * 100u / 255u,
             static_cast<unsigned long>(s.filter_bandwidth_hz / 1000));
    text(value, 240, kStatus.cy(), TFT_WHITE, kBody);
  }
  draw_gain(g_guard[5]);
}

void draw_dialog() {
  char value[64];
  if (g_scan_prompt) {
    snprintf(value, sizeof(value), "%u strong station%s found", static_cast<unsigned>(g_scan_result_count),
             g_scan_result_count == 1 ? "" : "s");
    dialog(kDialog, "SCAN COMPLETE", value, kGreen);
    button(dialog_button(0), "DISCARD", TFT_RED);
    button(dialog_button(1), "REVIEW");
    button(dialog_button(2), "SAVE TOP", kGreen);
  } else if (g_preset_modal && g_edit_preset < g_preset_count) {
    char khz[16];
    format_khz(khz, sizeof(khz), g_presets[g_edit_preset]);
    snprintf(value, sizeof(value), "%s kHz", khz);
    dialog(kDialog, "EDIT PRESET", value, TFT_RED);
    button(dialog_button(0), "CANCEL");
    button(dialog_button(1), "REPLACE", kGreen);
    button(dialog_button(2), "DELETE", TFT_RED);
  }
}

void draw_dynamic() {
  switch (g_view) {
    case View::listen: draw_listen_dynamic(); break;
    case View::finder: draw_finder_dynamic(); break;
    case View::spectrum: draw_spectrum_dynamic(); break;
    case View::settings: draw_settings_dynamic(); break;
    default: break;
  }
}

void draw_content() {
  M5.Display.clearScrollRect();
  clear({0, kHeaderH, 480, 480 - kHeaderH});
  for (auto& guard : g_guard) guard.invalidate();
  if (g_keypad) {
    char hint[24];
    snprintf(hint, sizeof(hint), "%lu - %lu", static_cast<unsigned long>(receiver_bands::kAmBroadcast.min_hz / 1000u),
             static_cast<unsigned long>(receiver_bands::kAmBroadcast.max_hz / 1000u));
    freq_keypad::draw(kHeaderH, kBg, "ENTER AM FREQUENCY", hint, "kHz", g_entry);
    return;
  }
  switch (g_view) {
    case View::listen: draw_listen_static(); break;
    case View::finder: draw_finder_static(); break;
    case View::spectrum: draw_spectrum_static(); break;
    case View::settings: draw_settings_static(); break;
    default: break;
  }
  tabs(kTabNames, kTabCount, static_cast<int>(g_view));
  draw_dynamic();
  g_scan_prompt_draw_pending = false;
  draw_dialog();
}

void set_keypad(bool open) {
  g_keypad = open;
  g_entry[0] = '\0';
  draw_content();
}

void turn_preset_page(int delta) {
  const int page = g_preset_page + delta;
  if (page < 0 || page >= preset_pages()) return;
  g_preset_page = static_cast<uint8_t>(page);
  populate_presets(g_snapshot);
  draw_dynamic();
}

int dialog_button_at(int x, int y) {
  for (int i = 0; i < 3; ++i)
    if (dialog_button(i).contains(x, y)) return i;
  return -1;
}

}  // namespace

void enter(const Snapshot& snapshot) {
  g_snapshot = snapshot;
  g_view = View::listen;
  g_active = true;
  g_keypad = g_preset_modal = g_preset_pressed = false;
  g_entry[0] = '\0';
  audio_header::reset(g_audio_control);
  draw();
}

void leave() {
  if (g_active) M5.Display.clearScrollRect();
  g_active = g_keypad = false;
}

void draw() {
  if (!g_active) return;
  dashboard_header("AM RADIO", g_audio_control, g_snapshot.volume, g_snapshot.sound_enabled, g_snapshot.battery_percent);
  draw_content();
}

void update(const Snapshot& snapshot) {
  if (!g_active) return;
  dashboard_header_update(g_snapshot.battery_percent, snapshot.battery_percent, g_snapshot.sound_enabled,
                          snapshot.sound_enabled);
  g_snapshot = snapshot;
  if (g_keypad) return;
  if (g_scan_prompt_draw_pending.exchange(false)) draw_dialog();
  const uint32_t now = millis();
  if (dialog_open() || now - g_last_dynamic_ms < 150) return;
  g_last_dynamic_ms = now;
  draw_dynamic();
}

void draw_spectrum(const float* levels, size_t first_bin, size_t visible_bins, float floor) {
  if (spectrum_active() && !dialog_open()) scope_frame(scope_view(), levels, first_bin, visible_bins, floor);
}

uint32_t spectrum_fps() { return scope_fps(); }
uint32_t spectrum_draw_ms() { return scope_draw_ms(); }

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return {};
  if (g_keypad) {
    const auto result = freq_keypad::handle_touch(x, y, g_entry, sizeof(g_entry));
    if (result == freq_keypad::Result::cancelled) set_keypad(false);
    if (result != freq_keypad::Result::submitted) return {};
    uint32_t hz = 0;
    if (!parse_frequency_khz(g_entry, &hz)) {
      freq_keypad::show_title("OUTSIDE THE AM BAND", TFT_RED);
      return {};
    }
    set_keypad(false);
    return {ActionKind::tune_hz, hz};
  }
  if (g_scan_prompt) {
    const int choice = dialog_button_at(x, y);
    if (choice < 0) return {};
    if (choice == 0) reset_scan_results();
    else if (choice == 2) (void)save_scan_results();
    else {
      g_scan_prompt = false;
      g_view = View::finder;
    }
    populate_presets(g_snapshot);
    draw_content();
    return {};
  }
  if (const int next = tab_at(x, y, kTabCount); next >= 0) {
    if (next != static_cast<int>(g_view)) {
      g_view = static_cast<View>(next);
      draw_content();
    }
    return {};
  }
  if (const GainLayout* gain = gain_layout(); gain != nullptr && gain->mode.contains(x, y))
    return gain_button_action(g_snapshot);
  switch (g_view) {
    case View::listen:
      if (cell(kTuneRow, 0, 4).contains(x, y)) return {ActionKind::step_down};
      if (cell(kTuneRow, 1, 4).contains(x, y)) return {ActionKind::step_up};
      if (cell(kTuneRow, 2, 4).contains(x, y)) return {ActionKind::step_cycle};
      if (cell(kTuneRow, 3, 4).contains(x, y) || kFrequency.contains(x, y)) set_keypad(true);
      else if (kSaveCurrent.contains(x, y)) return {ActionKind::preset_save};
      else if (kPageDown.contains(x, y)) turn_preset_page(-1);
      else if (kPageUp.contains(x, y)) turn_preset_page(1);
      break;
    case View::finder:
      if (kScan.contains(x, y)) {
        reset_scan_results();
        return {ActionKind::scan_toggle};
      }
      if (kPlan.contains(x, y)) return {ActionKind::scan_spacing_toggle};
      for (int i = 0; i < g_scan_result_count; ++i) {
        const Rect r = result_rect(i);
        if (!r.contains(x, y)) continue;
        if (x >= r.x + kResultCheckW) return {ActionKind::tune_hz, g_scan_results_hz[i]};
        g_scan_results_selected[i] = !g_scan_results_selected[i];
      }
      if (kDiscard.contains(x, y)) reset_scan_results();
      else if (kSaveSelected.contains(x, y)) (void)save_scan_results();
      draw_dynamic();
      break;
    case View::spectrum:
      if (scope_chip_tap(scope_view(), x, y)) return {};
      if (kSpanDown.contains(x, y)) return {ActionKind::span_down};
      if (kSpanUp.contains(x, y)) return {ActionKind::span_up};
      if (const uint32_t hz = scope_tap_hz(scope_view(), x, y, receiver_bands::kAmBroadcast.min_hz,
                                           receiver_bands::kAmBroadcast.max_hz))
        return {ActionKind::tune_hz, hz};
      break;
    case View::settings: {
      static constexpr struct { Rect r; ActionKind kind; } targets[] = {
          {kSound, ActionKind::sound_toggle}, {kVolDown, ActionKind::volume_down}, {kVolUp, ActionKind::volume_up},
          {kStep, ActionKind::step_cycle}, {kGraphics, ActionKind::graphics_toggle},
          {kRecord, ActionKind::recording_toggle}, {kDevice, ActionKind::open_device_settings},
          {kHome, ActionKind::exit_home}};
      for (const auto& target : targets)
        if (target.r.contains(x, y)) return {target.kind};
      break;
    }
    default: break;
  }
  return {};
}

// Presets recall on release and open the edit dialog when held.
TouchResult handle_preset_touch(int32_t x, int32_t y, bool pressed, uint32_t now_ms) {
  if (!g_active || g_keypad || g_scan_prompt || g_view != View::listen) {
    g_preset_pressed = false;
    return {};
  }
  if (g_preset_modal) {
    const bool press = pressed && !g_preset_pressed;
    g_preset_pressed = pressed;
    const int choice = press ? dialog_button_at(x, y) : -1;
    if (choice < 0) return {{}, true};
    g_preset_modal = false;
    draw_content();
    if (choice == 1) return {{ActionKind::preset_replace, g_edit_preset}, true};
    if (choice == 2) return {{ActionKind::preset_delete, g_edit_preset}, true};
    return {{}, true};
  }
  const int slot = g_pressed_preset % static_cast<int>(kPresetsPerPage);
  if (pressed && !g_preset_pressed) {
    for (int i = 0; i < static_cast<int>(kPresetsPerPage); ++i) {
      if (!preset_rect(i).contains(x, y)) continue;
      g_preset_pressed = true;
      g_pressed_preset = static_cast<uint16_t>(g_preset_page * kPresetsPerPage + i);
      g_preset_press_valid = g_pressed_preset < g_preset_count;
      g_preset_press_ms = now_ms;
      return {{}, true};
    }
    return {};
  }
  if (!g_preset_pressed) return {};
  if (pressed) {
    if (!preset_rect(slot).contains(x, y)) g_preset_press_valid = false;
    if (g_preset_press_valid && now_ms - g_preset_press_ms >= kPresetHoldMs) {
      g_preset_press_valid = false;
      g_edit_preset = g_pressed_preset;
      g_preset_modal = true;
      draw_dialog();
    }
    return {{}, true};
  }
  g_preset_pressed = false;
  if (!g_preset_press_valid) return {{}, true};
  g_preset_press_valid = false;
  return {{ActionKind::preset_recall, g_pressed_preset}, true};
}

Action handle_gain_drag(int32_t x, int32_t y) {
  const GainLayout* gain = g_active && !g_keypad && !dialog_open() ? gain_layout() : nullptr;
  if (gain == nullptr || g_snapshot.gain_step_count == 0 || !gain->touch().contains(x, y)) return {};
  const int value = g_snapshot.gain_steps_tenth_db[gain->step_at(x, g_snapshot.gain_step_count)];
  if (!g_snapshot.gain_auto && value == g_snapshot.gain_tenth_db) return {};
  return {ActionKind::gain_tenth_db, static_cast<uint32_t>(value)};
}

Action handle_bandwidth_drag(int32_t x, int32_t y) {
  if (!spectrum_active() || dialog_open() || !kFilterTouch.contains(x, y)) return {};
  const int offset = std::clamp<int>(x - kFilterTrack.x, 0, kFilterTrack.w);
  const uint32_t hz = (3000u + static_cast<uint32_t>(offset) * 27000u / kFilterTrack.w + 500u) / 1000u * 1000u;
  if (hz == g_snapshot.filter_bandwidth_hz) return {};
  return {ActionKind::filter_bandwidth_hz, hz};
}

bool active() { return g_active; }
bool keypad_open() { return g_active && g_keypad; }

void begin_frequency_entry() {
  if (g_active && !g_keypad && !dialog_open() && g_view == View::listen) set_keypad(true);
}

bool spectrum_active() { return g_active && !g_keypad && g_view == View::spectrum; }
View view() { return g_view; }

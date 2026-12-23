// TUNE tab of the 480x480 SSTV dashboard. Included by sstv_dashboard_compact.cpp inside its unnamed namespace.
// The RF spectrum and waterfall (tap to tune; the dongle re-centres on the tap) and the audio "sync comb" the decoder
// hears, with guide rails at the SSTV tones. Both are composed in PSRAM and pushed as one image.

constexpr const char* kRailNames[4] = {"1200 SYNC", "1500 BLACK", "1900 MID", "2300 WHITE"};
struct TuneBuffers {
  uint16_t rf[kPlotW * kRfH];              // spectrum on top, waterfall below, with the tuning lines
  uint16_t comb[kPlotW * kCombH];
  uint8_t fall[kPlotW * kFallH];           // waterfall history as levels, newest row at fall_top
  uint8_t columns[kPlotW];
  uint8_t bin_low[kPlotW], bin_fraction[kPlotW];
  uint16_t palette[256];
};
TuneBuffers* g_tune = nullptr;             // PSRAM, only while the dashboard is open
int g_fall_top = 0;
float g_rf_floor = 0;
bool g_rf_have = false, g_rf_floor_known = false;
bool g_rf_shown = false;                   // a spectrum is on screen, perhaps of the frequency just left
uint32_t g_rf_reset_ms = 0;
uint32_t g_comb_sequence = 0, g_comb_ms = 0;

bool ensure_tune_buffers() {
  if (g_tune) return true;
  g_tune = static_cast<TuneBuffers*>(heap_caps_calloc(1, sizeof(TuneBuffers), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_tune) return false;
  for (int i = 0; i < 256; ++i) g_tune->palette[i] = sstv_tune::palette565(static_cast<uint8_t>(i));
  // Linear interpolation between audio bins, one lookup per pixel column.
  for (int x = 0; x < kPlotW; ++x) {
    const float position = std::clamp((x + 0.5f) * sstv_audio_scope::kBins / kPlotW - 0.5f, 0.f,
                                      static_cast<float>(sstv_audio_scope::kBins - 1) - 0.001f);
    g_tune->bin_low[x] = static_cast<uint8_t>(position);
    g_tune->bin_fraction[x] = static_cast<uint8_t>((position - std::floor(position)) * 255.f);
  }
  return true;
}
void reset_rf() {
  g_rf_have = false;
  g_fall_top = 0;
  if (g_tune) memset(g_tune->fall, 0, sizeof(g_tune->fall));
  g_rf_reset_ms = millis();
}
void free_tune_buffers() {
  heap_caps_free(g_tune);
  g_tune = nullptr;
  g_rf_have = g_rf_floor_known = false;
  g_fall_top = 0;
  g_comb_sequence = 0;
}

bool tune_visible() { return g_active && g_page == Page::tune && g_sub == Sub::none && !g_keypad; }
uint32_t rate_sps() { return g_ui.tune.rate_sps ? g_ui.tune.rate_sps : 240000; }
sstv_tune::Demod demod() { return static_cast<sstv_tune::Demod>(g_ui.tune.demod); }
sstv_tune::TuneError tune_error() {
  const Metrics m = metrics();
  return sstv_tune::tuning_error(demod(), m.sync_tone_hz, m.sync_tone_pulses);
}
uint16_t tint() {
  switch (metrics().state) {
    case SessionState::vis_acquisition: return sstv_tune::tint565(sstv_tune::Tint::header);
    case SessionState::receiving: return sstv_tune::tint565(sstv_tune::Tint::receiving);
    case SessionState::sync_analysis:
    case SessionState::provisional_lock:
    case SessionState::loss_recovery: return sstv_tune::tint565(sstv_tune::Tint::recovering);
    default: return sstv_tune::tint565(sstv_tune::Tint::searching);
  }
}

// ---------------------------------------------------------------- RF
void compose_rf() {
  uint16_t* px = g_tune->rf;
  std::fill(px, px + static_cast<size_t>(kPlotW) * kSpecH, kBg);
  for (int x = 0; x < kPlotW; ++x) {       // a filled trace, brighter at its top
    const int level = g_tune->columns[x], h = level * (kSpecH - 2) / 255;
    for (int k = 0; k < h; ++k) px[(kSpecH - 1 - k) * kPlotW + x] = g_tune->palette[40 + level / 4];
    if (h) px[(kSpecH - 1 - h) * kPlotW + x] = g_tune->palette[level];
  }
  uint16_t* out = px + static_cast<size_t>(kSpecH) * kPlotW;
  for (int y = 0; y < kFallH; ++y) {
    const uint8_t* row = g_tune->fall + static_cast<size_t>((g_fall_top + y) % kFallH) * kPlotW;
    for (int x = 0; x < kPlotW; ++x) *out++ = g_tune->palette[row[x]];
  }
  // The tuned frequency is the middle of the plot; SSB passbands hang off it on the side of the sideband.
  const auto vertical = [&](int x, uint16_t color) {
    if (x < 0 || x >= kPlotW) return;
    for (int y = 0; y < kRfH; ++y) px[y * kPlotW + x] = color;
  };
  const auto offset = [](int hz) { return static_cast<int>(static_cast<int64_t>(hz) * kPlotW / static_cast<int64_t>(rate_sps())); };
  constexpr int mid = kPlotW / 2;
  if (demod() == sstv_tune::Demod::nfm) {
    vertical(mid - offset(6000), kMuted);
    vertical(mid + offset(6000), kMuted);
  } else {
    vertical(demod() == sstv_tune::Demod::usb ? mid + offset(2700) : mid - offset(2700), kMuted);
  }
  vertical(mid, kOrange);
}
void push_rf() {
  M5.Display.pushImage(kRf.x + 1, kRf.y + 1, kPlotW, kRfH, reinterpret_cast<const lgfx::rgb565_t*>(g_tune->rf));
  g_rf_shown = true;
}

// ---------------------------------------------------------------- audio comb
void compose_comb() {
  const auto view = sstv_audio_scope::view();
  const uint16_t rail = tint();
  const auto history = [&](int64_t row) -> const uint8_t* {
    if (!view.rows || row < 0 || row >= view.sequence || row + static_cast<int64_t>(view.row_count) < view.sequence) return nullptr;
    return view.rows + static_cast<size_t>(row % view.row_count) * view.bins;
  };
  for (int y = 0; y < kCombH; ++y) {
    uint16_t* out = g_tune->comb + static_cast<size_t>(y) * kPlotW;
    const int64_t first = comb_row(view.sequence, y);
    const uint8_t* a = history(first);
    const uint8_t* b = first < 0 ? nullptr : history(first + 1);
    if (!a) a = b;
    if (!a) {
      std::fill(out, out + kPlotW, kBg);
      continue;
    }
    if (!b) b = a;
    for (int x = 0; x < kPlotW; ++x) {
      const int low = g_tune->bin_low[x], f = g_tune->bin_fraction[x];
      const int left = std::max(a[low], b[low]), right = std::max(a[low + 1], b[low + 1]);
      out[x] = g_tune->palette[(left * (255 - f) + right * f) / 255];
    }
  }
  if (g_ui.tune.rails)
    for (const uint16_t hz : kRailHz)
      for (int y = 0; y < kCombH; y += 4)
        g_tune->comb[y * kPlotW + audio_x(hz, sstv_audio_scope::kLowHz, sstv_audio_scope::kHighHz)] = rail;
  const Metrics m = metrics();
  if (m.sync_tone_pulses && m.sync_tone_hz > sstv_audio_scope::kLowHz && m.sync_tone_hz < sstv_audio_scope::kHighHz) {
    const int x = audio_x(static_cast<int>(m.sync_tone_hz), sstv_audio_scope::kLowHz, sstv_audio_scope::kHighHz);
    for (int y = 0; y < 5; ++y)
      for (int d = -2; d <= 2; ++d)
        if (x + d >= 0 && x + d < kPlotW) g_tune->comb[y * kPlotW + x + d] = TFT_WHITE;
  }
  g_comb_sequence = view.sequence;
}
void push_comb() {
  M5.Display.pushImage(kComb.x + 1, kComb.y + 1, kPlotW, kCombH, reinterpret_cast<const lgfx::rgb565_t*>(g_tune->comb));
}
// Every screen update while the tab shows: the comb moves when new rows exist.
void update_comb(uint32_t now) {
  if (!tune_visible() || !g_tune || now - g_comb_ms < 120u || sstv_audio_scope::view().sequence == g_comb_sequence) return;
  g_comb_ms = now;
  compose_comb();
  push_comb();
}

// ---------------------------------------------------------------- page
void draw_tune_static() {
  text("RF SPECTRUM  -  TAP TO TUNE", kRfTitle.x, kRfTitle.cy(), kCyan, kSmall, middle_left);
  text_fit("AUDIO  -  WHAT THE DECODER HEARS", kAudioTitle.x, kAudioTitle.cy(), kAudioTitle.w, kCyan, kSmall);
  M5.Display.drawRect(kRf.x, kRf.y, kRf.w, kRf.h, kGrid);
  button(kDown, "-", kCyan, false, kTitle);
  button(kUp, "+", kCyan, false, kTitle);
  chip(g_guard[14], kEnter, "ENTER", "FREQUENCY", TFT_WHITE, false, true);
  g_rf_shown = false;
  if (!ensure_tune_buffers()) {
    text("NOT ENOUGH MEMORY FOR", kRf.cx(), kRf.cy() - 10, kOrange, kBody);
    text("THE TUNING DISPLAY", kRf.cx(), kRf.cy() + 12, kOrange, kBody);
  }
}

void draw_tune_readout(const Metrics& m) {
  char b[80];
  const auto error = tune_error();
  uint16_t color = kMuted;
  if (demod() == sstv_tune::Demod::nfm) {
    strlcpy(b, "NFM: CENTRE THE SIGNAL ON THE SPECTRUM", sizeof(b));
  } else if (!error.valid) {
    strlcpy(b, "SYNC TONE  WAITING FOR SYNC PULSES", sizeof(b));
  } else if (std::abs(error.correction_hz) < 10) {
    snprintf(b, sizeof(b), "SYNC %.0f Hz   ON FREQUENCY", static_cast<double>(m.sync_tone_hz));
    color = kGreen;
  } else {
    snprintf(b, sizeof(b), "SYNC %.0f Hz   MOVE DIAL %+ld Hz", static_cast<double>(m.sync_tone_hz), static_cast<long>(error.correction_hz));
    color = kOrange;
  }
  line(g_guard[1], kReadout, b, color, kSmall, middle_center);
}

void draw_tune_dynamic() {
  const auto& t = g_ui.tune;
  const Metrics m = metrics();
  char b[48];
  // A retune gets its first new spectrum within a frame or two: the old one stays until then, so stepping does not blink.
  const bool waiting = !g_rf_have && (!g_rf_shown || millis() - g_rf_reset_ms > 1000u);
  if (g_tune && (g_rf_have || waiting) &&
      g_guard[0].changed(Signature().add(g_rf_have).add(t.demod).add(rate_sps()))) {
    if (g_rf_have) {
      compose_rf();
      push_rf();
    } else {
      clear(inset(kRf, 1));
      text("WAITING FOR THE RADIO", kRf.cx(), kRf.cy(), kMuted, kSmall);
      g_rf_shown = false;
    }
  }
  draw_tune_readout(m);
  if (g_guard[2].changed(Signature().add(g_ui.frequency_hz).add(g_ui.streaming))) {
    clear(kFreq);
    sstv_tune::format_mhz(b, sizeof(b), g_ui.frequency_hz);
    text_fit(b, kFreq.x, kFreq.y + 15, kFreq.w, g_ui.streaming ? TFT_WHITE : kMuted, kTitle);
    text("MHz   TAP TO TYPE", kFreq.x, kFreq.y + 36, kMuted, kSmall, middle_left);
  }
  const uint32_t step = sstv_tune::step_hz(t.step_index);
  if (step >= 1000) snprintf(b, sizeof(b), step % 1000 ? "%.1f kHz" : "%.0f kHz", step / 1000.0);
  else snprintf(b, sizeof(b), "%lu Hz", ul(step));
  chip(g_guard[3], kStep, "STEP", b, TFT_WHITE, false, true);
  chip(g_guard[4], kDemod, t.demod_auto ? "MODE AUTO" : "MODE", sstv_tune::demod_name(demod()), kGreen, t.demod_auto, true, kBody);
  snprintf(b, sizeof(b), "SPAN %lu kHz   %.0f Hz / PIXEL", ul(rate_sps() / 1000u), static_cast<double>(rate_sps()) / kPlotW);
  line(g_guard[5], kRfSpan, b, kMuted, kSmall, middle_right);
  snprintf(b, sizeof(b), "LEVEL %.0f%%  GAPS %lu", static_cast<double>(m.audio_peak * 100.f), ul(m.audio_gaps));
  line(g_guard[6], kAudioLevel, b, kMuted, kSmall, middle_right);

  // The frame, the rails and their names take the colour of the receiver's state.
  const uint16_t state = tint();
  if (g_guard[7].changed(Signature().add(state).add(t.rails))) {
    M5.Display.drawRect(kComb.x, kComb.y, kComb.w, kComb.h, state);
    clear(kRailLabels);
    for (int i = 0; i < 4; ++i)
      text(kRailNames[i], rail_label_x(i, sstv_audio_scope::kLowHz, sstv_audio_scope::kHighHz), kRailLabels.cy(),
           t.rails ? state : kMuted, kSmall);
    if (g_tune) {
      compose_comb();
      push_comb();
    }
  }

  if (!t.gain_available) strlcpy(b, "N/A", sizeof(b));
  else if (t.gain_auto) strlcpy(b, "AUTO", sizeof(b));
  else snprintf(b, sizeof(b), "%.1f dB", t.gain_tenth_db / 10.0);
  chip(g_guard[8], kGain, t.gain_auto ? "GAIN" : "GAIN MANUAL", b, t.gain_available ? kGreen : kMuted, false, t.gain_available, kBody);
  if (g_guard[9].changed(Signature().add(t.gain_available))) {
    const uint16_t border = t.gain_available ? kCyan : TFT_DARKGREY, color = t.gain_available ? TFT_WHITE : kMuted;
    button(kGainDown, "", border);
    text("G-", kGainDown.cx(), kGainDown.cy(), color);
    button(kGainUp, "", border);
    text("G+", kGainUp.cx(), kGainUp.cy(), color);
  }
  chip(g_guard[10], kRails, "GUIDE RAILS", t.rails ? "ON" : "OFF", t.rails ? kGreen : TFT_WHITE, t.rails, true, kBody);
  snprintf(b, sizeof(b), "%lu kHz", ul(t.if_hz / 1000u));
  chip(g_guard[11], kIf, t.if_auto ? "IF AUTO" : "IF", b, t.if_auto ? TFT_WHITE : kGreen, !t.if_auto, true, kBody);

  const char* preset = "NONE";
  for (const auto& profile : kProfiles)
    if (profile.hz == g_ui.frequency_hz) preset = profile.name;
  const bool on_preset = strcmp(preset, "NONE") != 0;
  chip(g_guard[12], kPreset, "PRESETS", preset, on_preset ? kGreen : TFT_WHITE, on_preset, true, kBody);
  const auto error = tune_error();
  const bool can_apply = error.valid && std::abs(error.correction_hz) >= 5;
  if (can_apply) snprintf(b, sizeof(b), "%+ld Hz", static_cast<long>(error.correction_hz));
  else strlcpy(b, "-", sizeof(b));
  chip(g_guard[13], kApply, "APPLY CORRECTION", b, can_apply ? TFT_WHITE : kMuted, false, can_apply, kBody);
}

Action touch_tune(int32_t x, int32_t y) {
  if (kFreq.contains(x, y) || kEnter.contains(x, y)) {
    open_keypad();
    return {};
  }
  if (kDown.contains(x, y)) return flash(kDown, {ActionKind::nudge, -1});
  if (kUp.contains(x, y)) return flash(kUp, {ActionKind::nudge, 1});
  if (kStep.contains(x, y))
    return {ActionKind::set_step, static_cast<int32_t>((g_ui.tune.step_index + 1) % sstv_tune::step_count())};
  if (kDemod.contains(x, y)) return {ActionKind::cycle_demod, 0};
  if (g_ui.tune.gain_available) {
    if (kGain.contains(x, y)) return flash(kGain, {ActionKind::gain_toggle, 0});
    if (kGainDown.contains(x, y)) return flash(kGainDown, {ActionKind::gain_step, -1});
    if (kGainUp.contains(x, y)) return flash(kGainUp, {ActionKind::gain_step, 1});
  }
  if (kRails.contains(x, y)) return {ActionKind::toggle_rails, 0};
  if (kIf.contains(x, y)) return {ActionKind::cycle_if, 0};
  if (kPreset.contains(x, y)) {
    open_page(Page::tune, Sub::presets);
    return {};
  }
  if (kApply.contains(x, y)) {
    const auto error = tune_error();
    if (error.valid && std::abs(error.correction_hz) >= 5)
      return {ActionKind::apply_correction, error.correction_hz};   // the button empties and the frequency moves
    return {};
  }
  if (kRf.contains(x, y)) {
    const uint32_t hz = sstv_tune::from_touch(g_ui.frequency_hz, rate_sps(), static_cast<int>(x) - kRf.x - 1, kPlotW,
                                              sstv_tune::step_hz(g_ui.tune.step_index));
    return {ActionKind::tune_hz, static_cast<int32_t>(hz)};
  }
  return {};
}

// ---------------------------------------------------------------- the preset list
static_assert(std::size(kProfiles) == kPresetCount);
void draw_presets_static() {
  text("PRESETS", kHeading.x, kHeading.cy(), kCyan, kBody, middle_left);
  button(kButtons, "BACK");
}
void draw_presets_dynamic() {
  for (int i = 0; i < kPresetCount; ++i) {
    const Rect r = preset_row(i);
    const bool on = kProfiles[i].hz == g_ui.frequency_hz;
    if (!g_guard[i].changed(Signature().add(on))) continue;
    button(r, "", on ? kGreen : kCyan, on);
    char mhz[20];
    snprintf(mhz, sizeof(mhz), "%.3f MHz", kProfiles[i].hz / 1e6);
    text(kProfiles[i].name, r.x + 16, r.cy(), on ? kGreen : TFT_WHITE, kBody, middle_left);
    text(mhz, r.x + r.w - 16, r.cy(), on ? kGreen : TFT_WHITE, kBody, middle_right);
  }
}
Action touch_presets(int32_t x, int32_t y) {
  if (kButtons.contains(x, y)) open_page(Page::tune);
  for (int i = 0; i < kPresetCount; ++i)
    if (preset_row(i).contains(x, y)) {
      g_profile = static_cast<uint8_t>(i);
      open_page(Page::tune);
      return {ActionKind::tune_profile, i};
    }
  return {};
}

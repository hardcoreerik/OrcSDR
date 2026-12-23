// Dead Air 480x480: Spectrum tab, sweep band map, Audio tab and the orb. Included by dead_air_dashboard_compact.cpp.
// Colour is only a map over measured data (dead_air_palette.hpp); nothing is drawn where nothing was measured.

constexpr float kTrailDecayDbPerS = 12.0f;
constexpr uint32_t kWaterfallRowMs = 100;   // about 10 waterfall rows per second, whatever the trace rate

int level_y(float dbfs, int height) { return height - 2 - static_cast<int>(viz::normalize(dbfs) * (height - 3)); }
bool map_shown() { return g->snap.map.count > 0 && g_map_pref; }
bool spectrum_visible() { return !g_info_open && g_page == Page::spectrum && g_overlay == Overlay::none; }

void trace_grid(M5Canvas& c) {
  for (int db = -20; db >= -100; db -= 20) c.drawFastHLine(0, level_y(static_cast<float>(db), kPlot.h), kPlot.w, plot_grid());
}
void trace_scale(M5Canvas& c) {
  static constexpr int marks[] = {-20, -60, -100};
  char text[8];
  for (const int db : marks) {
    snprintf(text, sizeof(text), "%d", db);
    plot_text(c, text, 4, std::clamp(level_y(static_cast<float>(db), kPlot.h), 9, kPlot.h - 8), kMuted);
  }
}
void idle_trace() {
  g->trail.reset();
  if (M5Canvas* c = begin_plot(kPlot)) {
    trace_grid(*c);
    trace_scale(*c);
    push_plot(kPlot);
  }
}

// ---- Sweep band map: the level measured on each channel of the last sweep, drawn where the waterfall would be. A channel
// not yet reached is a faint dash, never a bar. Tapping a bar tunes to that channel.
int map_channel_x(const BandMapView& m, int i) { return 1 + i * (kWaterfall.w - 2) / m.count; }
void draw_band_map() {
  const Snapshot& s = g->snap;
  const BandMapView& m = s.map;
  Signature k;
  k.add(m.start_hz).add(m.step_hz).add(m.count).add(m.visited).add(s.sweeping).add(s.sweeping ? s.frequency_hz : 0u);
  for (int i = 0; i < m.count; ++i) k.add(m.level[i]);
  if (!changed(k)) return;
  M5Canvas* c = begin_plot(kWaterfall);
  if (c == nullptr) return;
  const int bottom = kWaterfall.h - 3, top = 19, h = bottom - top;
  int peak = -1;
  for (int i = 0; i < m.count; ++i) {
    const int xa = map_channel_x(m, i), xb = map_channel_x(m, i + 1);
    const int bw = std::max(1, xb - xa - (xb - xa > 3 ? 1 : 0));
    if (m.level[i] == kHistGap) {
      c->fillRect(xa, bottom - 1, bw, 2, plot_grid());
      continue;
    }
    const float db = m.level[i] / 10.0f;
    const int bh = std::max(2, static_cast<int>(viz::normalize(db) * h));
    c->fillRect(xa, bottom - bh + 1, bw, bh, viz::color_at(g->lut, db));
    if (peak < 0 || m.level[i] > m.level[peak]) peak = i;
  }
  if (s.sweeping && m.step_hz && s.frequency_hz >= m.start_hz) {   // the channel being listened to now
    const int current = static_cast<int>((s.frequency_hz - m.start_hz + m.step_hz / 2) / m.step_hz);
    if (current < m.count) c->drawFastVLine(map_channel_x(m, current), top - 2, h + 2, TFT_WHITE);
  }
  char text[64];
  snprintf(text, sizeof(text), "SWEEP MAP  %u/%u CH", static_cast<unsigned>(m.visited), static_cast<unsigned>(m.count));
  plot_text(*c, text, 6, 10, kMuted);
  if (peak >= 0) {
    snprintf(text, sizeof(text), "PEAK %.3f MHz  %.1f dBFS", (m.start_hz + static_cast<double>(peak) * m.step_hz) / 1e6,
             m.level[peak] / 10.0);
    plot_text(*c, text, kWaterfall.w - 6, 10, kYellow, middle_right);
  }
  push_plot(kWaterfall);
}

void spectrum() {
  const Snapshot& s = g->snap;
  const bool ready = s.receiver_ready, run = s.sweeping;
  char text[96];
  if (ready) snprintf(text, sizeof(text), "%.3f MHz", s.frequency_hz / 1e6);
  else strlcpy(text, "NO RECEIVER", sizeof(text));
  line(kFrequency, text, kGreen, kTitle);
  line(kSettled, s.receiver_settled ? "SETTLED" : "SETTLING...", s.receiver_settled ? kGreen : kYellow, kBody);
  if (s.map.count > 0) button(kMapChip, map_shown() ? "LIVE" : "MAP", kCyan, true, nullptr, kCyan);   // map or live waterfall
  line(kPlotTitle, "RF SPECTRUM / dBFS", kCyan);
  const char* notice = ready && s.spectrum_valid ? "" : ready ? "SETTLING" : "NO LIVE SPECTRUM";   // "": the peak readout
  if (changed(sig(kPeak).add(notice))) {
    put_text(kPeak, notice, kYellow, kSmall, kBg, middle_right);
    g->live[0].invalidate();   // this cleared the readout, which may come back with the same text
  }
  if (g_full) {
    idle_trace();
    cui::clear(kWaterfall, plot_bg());
    M5.Display.drawRect(kWaterfall.x, kWaterfall.y, kWaterfall.w, kWaterfall.h, plot_grid());
    for (int x = 0; x < kLegend.w; ++x)
      M5.Display.drawFastVLine(kLegend.x + x, kLegend.y, kLegend.h, g->lut[x * (viz::kLutSize - 1) / (kLegend.w - 1)]);
    static constexpr const char* ticks[] = {"-110", "-85", "-60", "-35", "-10 dBFS"};
    for (int i = 0; i < 5; ++i)
      cui::text(ticks[i], kLegendTicks.x + i * (kLegendTicks.w - 1) / 4, kLegendTicks.cy(), kMuted, kSmall,
                i == 0 ? middle_left : i == 4 ? middle_right : middle_center);
    if (!map_shown())   // the waterfall scrolls inside this rectangle
      M5.Display.setScrollRect(kWaterfall.x + 1, kWaterfall.y + 1, kWaterfall.w - 2, kWaterfall.h - 2, plot_bg());
  }
  if (map_shown()) draw_band_map();
  line(kTuneLabel, "TUNE (BAND STEP)", kMuted);
  line(kModeLabel, "MODE (RECEIVER DEMODULATOR)", kMuted);
  button(tune_cell(0), "- STEP", kCyan, ready && !run);
  button(tune_cell(1), "+ STEP", kCyan, ready && !run);
  for (int i = 0; i < kModeCount; ++i) {
    const bool selected = ready && strcmp(s.demod, kModeNames[i]) == 0;
    button(tune_cell(2 + i), kModeNames[i], selected ? kGreen : kCyan, ready, nullptr, selected ? kGreen : TFT_WHITE);
  }
  line(kSweepLabel, "SWEEP / GENERATED SCHEDULE", kCyan);
  button(kSweepStart, run ? "STOP SWEEP" : "START SWEEP", run ? kRed : kGreen, ready);
  button(kSweepPreset, sweep_preset(s.sweep_preset).name, kCyan, ready && !run);
  snprintf(text, sizeof(text), "DWELL %u ms", static_cast<unsigned>(s.sweep_dwell_ms));
  button(kSweepDwell, text, kCyan, ready && !run);
  if (run)
    snprintf(text, sizeof(text), "HOP %lu  UNOBSERVED %.1f s  RF DETECTOR OFF", static_cast<unsigned long>(s.sweep_hops),
             s.sweep_unobserved_ms / 1000.0);
  else
    strlcpy(text, "One tuner, one channel at a time. Not simultaneous coverage.", sizeof(text));
  line(kSweepInfo, text, run ? kYellow : kMuted);
  line(kSpectrumNote, "Live trace is one tuned channel, not a sweep.", kMuted);
}

Action spectrum_touch(int x, int y) {
  const Snapshot& s = g->snap;
  if (s.map.count > 0 && kMapChip.contains(x, y)) {
    g_map_pref = !g_map_pref;   // band map <-> live waterfall
    paint_again();
    return {};
  }
  if (!s.receiver_ready) return {};
  if (tapped(kSweepStart, x, y)) return {s.sweeping ? ActionKind::stop_scan : ActionKind::start_scan, 0};
  if (s.sweeping) return {};
  if (tapped(kSweepPreset, x, y)) return {ActionKind::sweep_preset, 0};
  if (tapped(kSweepDwell, x, y)) return {ActionKind::sweep_dwell, 0};
  if (tapped(tune_cell(0), x, y)) return {ActionKind::tune_down, -1};
  if (tapped(tune_cell(1), x, y)) return {ActionKind::tune_up, 1};
  for (int i = 0; i < kModeCount; ++i)
    if (tapped(tune_cell(2 + i), x, y)) return {ActionKind::set_demod, i};
  // Tap-to-tune: on the band map, the tapped channel; on the live plot or waterfall, the tapped frequency.
  const BandMapView& m = s.map;
  const bool on_lower = kWaterfall.contains(x, y);
  if (map_shown() && on_lower) {
    if (m.step_hz == 0) return {};
    const int index = std::clamp((x - kWaterfall.x - 1) * m.count / (kWaterfall.w - 2), 0, m.count - 1);
    return {ActionKind::tune_to, static_cast<int32_t>(m.start_hz + static_cast<uint32_t>(index) * m.step_hz)};
  }
  if ((kPlot.contains(x, y) || on_lower) && s.frequency_hz && s.sample_rate_sps) {
    const double part = std::clamp((x - kPlot.x - 1) / static_cast<double>(kPlot.w - 2), 0.0, 1.0);
    const double hz = std::floor((s.frequency_hz + (part - 0.5) * s.sample_rate_sps) / 1000.0 + 0.5) * 1000.0;   // nearest kHz
    if (hz > 0.0 && hz < 2.0e9) return {ActionKind::tune_to, static_cast<int32_t>(hz)};
  }
  return {};
}

void waterfall_row() {
  M5.Display.scroll(0, -1);
  M5.Display.pushImage(kWaterfall.x + 1, kWaterfall.y + kWaterfall.h - 2, kWaterfall.w - 2, 1,
                       reinterpret_cast<const lgfx::rgb565_t*>(g->row));
}

void live_spectrum(const float* dbfs, size_t n, uint32_t epoch, uint32_t now_ms) {
  const bool new_epoch = !g_have_epoch || epoch != g_epoch;
  if (new_epoch) g->trail.reset();   // a retune or setting change breaks the peak hold
  const float dt = g_frame_ms && now_ms > g_frame_ms ? (now_ms - g_frame_ms) / 1000.0f : 0.0f;
  g->trail.update(dbfs, n, kTrailDecayDbPerS * dt);
  // The strongest point of the trace, skipping the centre where the tuner's own DC spike sits.
  size_t peak = 0;
  float best = -1e9f;
  for (size_t i = 0; i < n; ++i) {
    if (i + 2 >= n / 2 && i <= n / 2 + 2) continue;
    if (dbfs[i] > best) { best = dbfs[i]; peak = i; }
  }
  M5.Display.startWrite();
  if (M5Canvas* c = begin_plot(kPlot)) {
    const int bottom = kPlot.h - 2;
    int16_t *xs = g->xs, *ys = g->ys, *ts = g->ts;
    for (size_t i = 0; i < n; ++i) {
      xs[i] = static_cast<int16_t>(1 + static_cast<int>(i) * (kPlot.w - 3) / static_cast<int>(n - 1));
      ys[i] = static_cast<int16_t>(level_y(dbfs[i], kPlot.h));
      ts[i] = static_cast<int16_t>(level_y(g->trail.at(i), kPlot.h));
    }
    trace_grid(*c);
    for (size_t i = 1; i < n; ++i)   // fading afterimage (peak hold), behind the live trace
      c->drawLine(xs[i - 1], ts[i - 1], xs[i], ts[i], viz::color_at(g->lut, g->trail.at(i) - 10.0f));
    const uint16_t curtain = viz::rgb565(26, 10, 60);
    for (size_t i = 0; i < n; ++i)
      if (bottom > ys[i] + 2) c->drawFastVLine(xs[i], ys[i] + 2, bottom - ys[i] - 1, curtain);
    for (size_t i = 1; i < n; ++i) {
      const float t = viz::normalize(dbfs[i]);
      const uint16_t halo = g->lut[static_cast<int>(t * 110.0f)];
      c->drawLine(xs[i - 1], ys[i - 1] - 1, xs[i], ys[i] - 1, halo);
      c->drawLine(xs[i - 1], ys[i - 1] + 1, xs[i], ys[i] + 1, halo);
      c->drawLine(xs[i - 1], ys[i - 1], xs[i], ys[i], g->lut[std::min(255, 190 + static_cast<int>(t * 65.0f))]);
    }
    trace_scale(*c);
    if (best > -1e8f) {
      const int tip = std::max(11, ys[peak] - 3);
      c->fillTriangle(xs[peak], tip, xs[peak] - 5, tip - 9, xs[peak] + 5, tip - 9, kYellow);
    }
    push_plot(kPlot);
  }
  const Snapshot& s = g->snap;
  if (best > -1e8f && s.spectrum_valid && s.frequency_hz && s.sample_rate_sps && (g_peak_ms == 0 || now_ms - g_peak_ms >= 250)) {
    g_peak_ms = now_ms;
    char text[56];
    const double hz = s.frequency_hz + (static_cast<double>(peak) / (n - 1) - 0.5) * s.sample_rate_sps;
    snprintf(text, sizeof(text), "PEAK %.3f MHz  %.1f dBFS", hz / 1e6, static_cast<double>(best));
    if (g->live[0].changed(Signature().add(text))) put_text(kPeak, text, kYellow, kSmall, kBg, middle_right);
  }
  // A marker row at every retune or setting change, so continuity is never implied, then one measured row.
  if (!map_shown() && (now_ms - g_row_ms >= kWaterfallRowMs || new_epoch)) {
    if (g_have_epoch && new_epoch) {
      viz::render_gap_row(g->row, kWaterfall.w - 2);
      waterfall_row();
    }
    viz::render_row(dbfs, n, g->lut, g->row, kWaterfall.w - 2);
    waterfall_row();
    g_row_ms = now_ms;
  }
  M5.Display.endWrite();
  g_epoch = epoch;
  g_have_epoch = true;
  g_frame_ms = now_ms;
}

// ---- AUDIO ----
constexpr int kBarStep = 6;                // pixels per 80 ms level reading
constexpr float kAudioFloorDb = -70.0f;    // envelope scale: -70..0 dBFS maps to 0..full half height
int audio_half(float norm) { return static_cast<int>(std::clamp(norm, 0.0f, 1.0f) * (kAudioPlot.h / 2 - 3)); }
int audio_half_db(int db) { return audio_half((db - kAudioFloorDb) / -kAudioFloorDb); }

void audio_grid(M5Canvas& c) {
  const int cy = kAudioPlot.h / 2;
  c.drawFastHLine(0, cy, kAudioPlot.w, plot_grid());
  for (int db = -20; db >= -60; db -= 20) {
    c.drawFastHLine(0, cy - audio_half_db(db), kAudioPlot.w, plot_grid());
    c.drawFastHLine(0, cy + audio_half_db(db), kAudioPlot.w, plot_grid());
  }
}
void audio_scale(M5Canvas& c) {
  plot_text(c, "-20", 4, kAudioPlot.h / 2 - audio_half_db(-20) - 8 < 8 ? 9 : kAudioPlot.h / 2 - audio_half_db(-20) - 8, kMuted);
  plot_text(c, "-40", 4, kAudioPlot.h / 2 - audio_half_db(-40) - 8, kMuted);
}
void audio() {
  if (g_full) {
    cui::text("DEMODULATED AUDIO / PEAK ENVELOPE", kAudioTitle.x, kAudioTitle.cy(), kCyan, kSmall, middle_left);
    cui::text("0 = full scale", kAudioTitle.x + kAudioTitle.w, kAudioTitle.cy(), kMuted, kSmall, middle_right);
    if (M5Canvas* c = begin_plot(kAudioPlot)) {
      audio_grid(*c);
      audio_scale(*c);
      push_plot(kAudioPlot);
    }
  }
  box(kAnalysis);
  box(kSource);
  if (g_full) {
    static constexpr const char* names[] = {"RMS LEVEL", "PEAK", "BASELINE"};
    cui::text("AUDIO ANALYSIS", kAnalysis.x + 10, kAnalysis.y + 12, kCyan, kSmall, middle_left);
    for (int i = 0; i < 3; ++i) cui::text(names[i], audio_row(i).x, audio_row(i).cy(), kMuted, kBody, middle_left);
    cui::text("Level meter only. No speech claims.", kAnalysis.x + 10, kAnalysis.y + kAnalysis.h - 10, kMuted, kSmall, middle_left);
    cui::text("SOURCE", kSource.x + 10, kSource.y + 12, kCyan, kSmall, middle_left);
    cui::text("Clips and replay: Review tab", kSource.x + 10, kSource.y + kSource.h - 11, kMuted, kSmall, middle_left);
  }
  line({kSource.x + 10, kSource.y + 24, 220, 30}, g->snap.receiver_ready ? g->snap.demod : "NO AUDIO SOURCE", TFT_WHITE, kTitle,
       kPanel);
}
void audio_value(int row, const char* text, uint16_t color) {
  const Rect r = audio_row(row);
  if (g->live[1 + row].changed(Signature().add(text).add(color)))
    put_text({r.x + 170, r.y, r.w - 170, r.h}, text, color, kBody, kPanel, middle_left);
}
void audio_flow(bool flowing) {
  if (g->live[4].changed(Signature().add(flowing)))
    put_text({kSource.x + 236, kSource.y + 24, kSource.w - 246, 30}, flowing ? "AUDIO: FLOWING" : "AUDIO: NONE",
             flowing ? kGreen : kMuted, kBody, kPanel, middle_right);
}

void live_audio(const AudioView& v, uint32_t now_ms) {
  const bool flowing = v.flowing && v.envelope != nullptr && v.count >= 2;
  if (!flowing && g_audio_state == 0) return;
  M5.Display.startWrite();
  if (M5Canvas* c = begin_plot(kAudioPlot)) {
    const int cy = kAudioPlot.h / 2;
    audio_grid(*c);
    if (flowing) {
      // The envelope holds the whole recent history, newest last at the right edge, so every reading redraws it as a whole.
      const size_t bars = std::min<size_t>(v.count, (kAudioPlot.w - 2) / kBarStep);
      for (size_t i = 0; i < bars; ++i) {
        const float t = std::clamp(v.envelope[v.count - 1 - i], 0.0f, 1.0f);
        const int h = audio_half(t), x = kAudioPlot.w - 1 - static_cast<int>(i + 1) * kBarStep;
        if (h <= 0) continue;
        c->fillRect(x, cy - h, kBarStep - 1, 2 * h + 1, g->lut[static_cast<int>(t * 110.0f)]);
        const uint16_t cap = g->lut[std::min(255, 150 + static_cast<int>(t * 105.0f))];
        c->fillRect(x, cy - h, kBarStep - 1, 2, cap);
        c->fillRect(x, cy + h - 1, kBarStep - 1, 2, cap);
      }
    } else {   // one plain notice; no trace is invented
      plot_text(*c, "NO DEMODULATED AUDIO", kAudioPlot.w / 2, cy - 12, kYellow, middle_center);
      plot_text(*c, "Receiver idle or between channels.", kAudioPlot.w / 2, cy + 12, kMuted, middle_center);
    }
    audio_scale(*c);
    push_plot(kAudioPlot);
  }
  const bool first = g_audio_state != (flowing ? 1 : 0);
  g_audio_state = flowing ? 1 : 0;
  if (!flowing) {
    for (int i = 0; i < 3; ++i) audio_value(i, "--", kMuted);
    audio_flow(false);
  } else if (first || now_ms - g_audio_ms >= 250) {   // numbers refresh at about 4 Hz so they stay steady to read
    g_audio_ms = now_ms;
    char text[32];
    snprintf(text, sizeof(text), "%.1f dBFS", static_cast<double>(v.rms_dbfs));
    audio_value(0, text, TFT_WHITE);
    snprintf(text, sizeof(text), "%.1f dBFS", static_cast<double>(v.peak_dbfs));
    audio_value(1, text, TFT_WHITE);
    if (v.baseline_ready) snprintf(text, sizeof(text), "%.1f dBFS", static_cast<double>(v.baseline_dbfs));
    else strlcpy(text, "WARMING UP", sizeof(text));
    audio_value(2, text, v.baseline_ready ? TFT_WHITE : kYellow);
    audio_flow(true);
  }
  M5.Display.endWrite();
}

// ---- The orb: on the Overview, and small in the header of every tab ----
void render_orb(M5Canvas& c, int size, uint16_t bg, const FxFrame& f) {
  c.fillSprite(bg);
  const bool big = size >= 60;
  const int mid = size / 2, half = size / 2 - 2;
  if (!f.live && !f.burst) {   // nothing is being measured: a dim, still ring
    c.drawCircle(mid, mid, std::max(3, static_cast<int>(f.core * half)), kEdge);
    c.fillCircle(mid, mid, 2, kMuted);
    return;
  }
  const uint16_t accent = fx_color(f.burst ? f.kind : FxKind::none);
  for (uint8_t i = 0; i < f.ring_count && i < kFxRings; ++i) {
    if (f.ring_a[i] <= 0.02f) continue;
    const int r = std::max(2, static_cast<int>(f.ring_r[i] * half));
    const uint16_t ring = blend565(accent, bg, f.ring_a[i]);
    c.drawCircle(mid, mid, r, ring);
    if (big) c.drawCircle(mid, mid, r - 1, ring);
  }
  const int core = std::max(2, static_cast<int>(f.core * half));
  for (int k = 3; k >= 1; --k)
    c.fillCircle(mid, mid, core + k * (big ? 3 : 1), blend565(accent, bg, f.glow * 0.22f / static_cast<float>(k)));
  c.fillCircle(mid, mid, core, blend565(accent, bg, 0.45f + 0.55f * f.glow));
  if (f.glow > 0.55f)
    c.fillCircle(mid, mid, std::max(1, core / 2), blend565(TFT_WHITE, accent, (f.glow - 0.55f) / 0.45f));
  const uint16_t spark = blend565(TFT_WHITE, accent, 0.5f);
  for (uint8_t i = 0; i < f.spark_count && i < kFxSparks; ++i)
    if (f.spark_a[i] > 0.03f)
      c.fillCircle(mid + static_cast<int>(f.spark_x[i] * half), mid + static_cast<int>(f.spark_y[i] * half), big ? 2 : 1,
                   blend565(spark, bg, f.spark_a[i]));
}
// A burst runs at about 15 frames a second, the idle breath at 4, and a still orb is drawn only after a repaint.
bool draw_orbs(uint32_t now_ms) {
  const bool animating = g_fx.animating(now_ms);
  const FxFrame f = g_fx.frame(now_ms);
  if (!g_fx_dirty && (!animating && !f.live)) return false;
  if (!g_fx_dirty && now_ms - g_fx_last_ms < (animating ? 66u : 250u)) return false;
  g_fx_last_ms = now_ms;
  g_fx_dirty = false;
  bool painted = false;
  if (g_beacon != nullptr) {
    render_orb(*g_beacon, kBeacon.w, kBg, f);
    g_beacon->pushSprite(kBeacon.x, kBeacon.y);
    painted = true;
  }
  if (g_orb != nullptr && g_page == Page::overview && !g_info_open && g_overlay == Overlay::none) {
    render_orb(*g_orb, kOrb.w, kPanel, f);
    g_orb->pushSprite(kOrb.x, kOrb.y);
    painted = true;
  }
  return painted;
}

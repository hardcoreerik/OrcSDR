// LIVE tab of the 480x480 FT8 dashboard. Included by ft8_dashboard_compact.cpp.

enum class LiveState : uint8_t { no_memory, unbound, no_clock, listening, running };
LiveState live_state() {
  return g_snapshot.decoder_state == DecoderState::no_memory ? LiveState::no_memory
         : g_snapshot.decoder_state == DecoderState::unbound ? LiveState::unbound
         : !g_snapshot.clock_valid ? LiveState::no_clock
         : g_snapshot.wf_sequence == 0 ? LiveState::listening : LiveState::running;
}

// ---- Waterfall ----
// The picture is composed in PSRAM and pushed whole: newest row at the top, one pixel row each, the strongest of the
// bins a column covers (so a narrow signal is never skipped), with the graticule on top.
EXT_RAM_BSS_ATTR uint16_t g_picture[kPicture.w * kPicture.h];
uint32_t g_drawn_waterfall = UINT32_MAX;
constexpr uint16_t kWaterfallBg = 0x0021, kRowLine = 0x10a2;
constexpr uint16_t swapped(uint16_t c) { return static_cast<uint16_t>((c >> 8) | (c << 8)); }   // as pushImage takes it

void draw_waterfall(uint32_t newest) {
  const size_t rows = g_snapshot.wf_rows, bins = g_snapshot.wf_bins;
  if (g_snapshot.waterfall == nullptr || rows == 0 || bins == 0 || newest == 0) return;
  const uint32_t behind = g_snapshot.wf_sequence - newest;   // the ring's oldest rows are already overwritten by these
  const size_t kept = behind < rows ? rows - behind : 0;
  const size_t visible = std::min<size_t>({static_cast<size_t>(kPicture.h), kept, newest});
  for (int r = 0; r < kPicture.h; ++r) {
    uint16_t* line = g_picture + r * kPicture.w;
    if (static_cast<size_t>(r) >= visible) std::fill_n(line, kPicture.w, swapped(kWaterfallBg));
    else {
      const uint8_t* src = g_snapshot.waterfall + ((newest - 1 - r) % rows) * bins;
      for (int x = 0; x < kPicture.w; ++x) {
        const size_t first = static_cast<size_t>(x) * bins / kPicture.w;
        const size_t end = std::max(first + 1, static_cast<size_t>(x + 1) * bins / kPicture.w);
        line[x] = waterfall_color(*std::max_element(src + first, src + end));
      }
    }
    if (r % kPictureGridRow == 0 && r != 0) std::fill_n(line, kPicture.w, swapped(kRowLine));
    for (int hz = 500; hz <= 3000; hz += 500) line[audio_x(hz, kAudioLowHz, kAudioHighHz)] = swapped(kGrid);
  }
  M5.Display.pushImage(kPicture.x, kPicture.y, kPicture.w, kPicture.h, g_picture);
  g_drawn_waterfall = newest;
}

// One small step every ~55 ms while rows are waiting (a burst of rows is spread out, not painted at once).
void paced_waterfall_step() {
  static uint32_t last_ms = 0;
  const uint32_t now = millis(), seq = g_snapshot.wf_sequence;
  if (seq == 0 || seq == g_drawn_waterfall || now - last_ms < 55u) return;
  last_ms = now;
  // First paint, a restart, or too far behind: show the newest row at once.
  if (g_drawn_waterfall == UINT32_MAX || seq < g_drawn_waterfall || seq - g_drawn_waterfall >= 24) {
    draw_waterfall(seq);
    return;
  }
  const uint32_t backlog = seq - g_drawn_waterfall;
  draw_waterfall(g_drawn_waterfall + (backlog > 8 ? 4 : backlog > 3 ? 2 : 1));
}

void draw_no_memory() {
  char line[112];
  const int cx = kWaterfallCard.cx(), width = kWaterfallCard.w - 16;
  text("NOT ENOUGH MEMORY", cx, 184, TFT_RED);
  std::snprintf(line, sizeof(line), "Free %.1f MB, largest block %u KB%s", static_cast<double>(g_snapshot.mem_free) / 1048576.0,
                static_cast<unsigned>(g_snapshot.mem_largest / 1024u),
                g_snapshot.mem_needed ? "" : "; the decoder needs more than is available.");
  text_wrapped(line, cx, 203, width, 14, 2, kMuted, kSmall);
  if (g_snapshot.mem_needed) {
    std::snprintf(line, sizeof(line), "The decoder could not allocate %.1f MB.", static_cast<double>(g_snapshot.mem_needed) / 1048576.0);
    text_wrapped(line, cx, 217, width, 14, 1, kMuted, kSmall);
  }
  if (has_holders(g_snapshot)) std::snprintf(line, sizeof(line), "Held by other features: %s", g_snapshot.mem_holders);
  else std::snprintf(line, sizeof(line), "Nothing a feature can release is holding it: restart OrcSDR to recover.");
  text_wrapped(line, cx, 236, width, 14, 2, kOrange, kSmall);
  control(kFreeMemory, "FREE MEMORY", false, has_holders(g_snapshot), kBody);
}

void draw_waterfall_card(LiveState state) {
  frame(kWaterfallCard, kCyan);
  g_drawn_waterfall = UINT32_MAX;
  if (state == LiveState::no_memory) {
    draw_no_memory();
    return;
  }
  char value[48], slot[16];
  slot_seconds_text(slot, sizeof(slot), g_snapshot.mode);
  std::snprintf(value, sizeof(value), "CURRENT %s SECOND SLOT", slot);
  text(value, kPicture.x + 4, kWaterfallCard.y + 10, kCyan, kSmall, middle_left);
  clear(kPicture, kWaterfallBg);
  for (int row = kPictureGridRow; row < kPicture.h; row += kPictureGridRow)
    M5.Display.drawFastHLine(kPicture.x, kPicture.y + row, kPicture.w, kRowLine);
  for (int hz = 500; hz <= 3000; hz += 500) {
    const int x = kPicture.x + audio_x(hz, kAudioLowHz, kAudioHighHz);
    M5.Display.drawFastVLine(x, kPicture.y, kPicture.h, kGrid);
    std::snprintf(value, sizeof(value), "%d", hz);
    text(value, x, 305, kMuted, kSmall, hz == 3000 ? middle_right : middle_center);
  }
  const int cx = kPicture.cx(), cy = kPicture.cy();
  if (state == LiveState::unbound) {
    text("DECODER NOT BOUND", cx, cy - 22, kOrange);
    text_wrapped("UI/model sandbox is live; DSP samples are not being decoded yet.", cx, cy + 4, kPicture.w - 16, 16, 2,
                 kMuted, kSmall);
  } else if (state == LiveState::no_clock) {
    text("UTC CLOCK REQUIRED", cx, cy - 22, kOrange);
    text_wrapped(g_snapshot.mode == DigitalMode::ft4 ? "FT4 receive slots need accurate 7.5 second UTC boundaries."
                                                     : "FT8 / JS8 Normal slots need accurate 15 second UTC boundaries.",
                 cx, cy + 4, kPicture.w - 16, 16, 2, kMuted, kSmall);
  } else if (state == LiveState::listening) {
    text("LISTENING...", cx, cy, kMuted);
  }
}

// ---- Slot timer ----
// The dial is composed off-screen and pushed in one go, so the 10 Hz countdown never clears anything on screen.
M5Canvas g_dial(&M5.Display);
bool g_dial_ready = false;

void draw_slot_dial() {
  if (!g_dial_ready) {
    g_dial.setPsram(true);
    g_dial.setColorDepth(16);
    g_dial_ready = g_dial.createSprite(kSlotDial.w, kSlotDial.h) != nullptr;
    if (!g_dial_ready) return;
  }
  const SlotClock slot = slot_clock(g_snapshot.utc_ms, g_snapshot.mode);
  constexpr int cx = kSlotDial.w / 2, cy = kSlotDial.h / 2, radius = 34;
  g_dial.fillSprite(cui::kPanel);
  g_dial.drawCircle(cx, cy, radius, kGrid);
  g_dial.drawCircle(cx, cy, radius - 1, kGrid);
  char value[16] = "--.-";
  if (g_snapshot.clock_valid) {
    const int progress = static_cast<int>(360u * slot.elapsed_ms / slot.period_ms);
    g_dial.drawArc(cx, cy, radius, radius - 5, -90, -90 + progress, kGreen);
    std::snprintf(value, sizeof(value), "%.1f", slot.remaining_ms / 1000.0);
  }
  g_dial.setTextDatum(middle_center);
  g_dial.setFont(kBody);
  g_dial.setTextColor(TFT_WHITE);
  g_dial.drawString(value, cx, cy - 3);
  g_dial.setFont(kSmall);
  g_dial.setTextColor(kMuted);
  g_dial.drawString("sec", cx, cy + 15);
  g_dial.pushSprite(kSlotDial.x, kSlotDial.y);
}

void draw_timer() {
  char value[32];
  if (g_guard[5].changed(Signature().add(static_cast<uint8_t>(g_snapshot.mode)))) {
    frame(kTimer, kCyan);
    char slot[16];
    slot_seconds_text(slot, sizeof(slot), g_snapshot.mode);
    std::snprintf(value, sizeof(value), "%s SEC SLOT", slot);
    text(value, kTimer.cx(), kTimer.y + 11, kCyan, kSmall);
    g_guard[6].invalidate();
    g_guard[7].invalidate();
  }
  if (g_guard[6].changed(Signature().add(static_cast<uint8_t>(g_snapshot.decoder_state)).add(g_snapshot.candidate_count)
                             .add(g_snapshot.last_slot_decodes))) {
    clear(kTimerStatus, cui::kPanel);
    text(decoder_name(g_snapshot.decoder_state), kTimer.cx(), 271, decoder_color(g_snapshot.decoder_state), kSmall);
    std::snprintf(value, sizeof(value), "%u cand.", g_snapshot.candidate_count);
    text_fit(value, kTimer.cx(), 288, kTimer.w - 4, TFT_WHITE, kSmall, middle_center);
    std::snprintf(value, sizeof(value), "LAST SLOT %u", g_snapshot.last_slot_decodes);
    text_fit(value, kTimer.cx(), 305, kTimerStatus.w, kGreen, kSmall, middle_center);
  }
  const SlotClock slot = slot_clock(g_snapshot.utc_ms, g_snapshot.mode);
  if (g_guard[7].changed(Signature().add(g_snapshot.clock_valid ? slot.remaining_ms / 100u : UINT32_MAX))) draw_slot_dial();
}

// ---- Latest decodes ----
constexpr int kLatestColumns[] = {4, 76, 110, 149, 192};   // UTC, SNR, DT, DF, MESSAGE inside a row
void snr_text(const Decode& d, char* out, size_t size) {
  if (d.flags & decode_flag_snr_unavailable) std::snprintf(out, size, "--");
  else std::snprintf(out, size, "%+d", d.snr_db);
}

void draw_latest_row(int index) {
  const Rect r = latest_row(index);
  clear(r, cui::kPanel);
  const Decode* d = decode_newest(g_snapshot, index);
  if (d == nullptr) return;
  char value[20] = "--:--:--";
  const auto put = [&](int column) { text(value, r.x + kLatestColumns[column], r.cy(), TFT_WHITE, kSmall, middle_left); };
  format_utc(value, sizeof(value), d->utc_epoch);
  put(0);
  snr_text(*d, value, sizeof(value));
  put(1);
  std::snprintf(value, sizeof(value), "%+.1f", d->dt_ms / 1000.0);
  put(2);
  std::snprintf(value, sizeof(value), "%u", d->audio_hz);
  put(3);
  const int width = r.w - kLatestColumns[4] - 4;
  text_fit(d->message, r.x + kLatestColumns[4], r.cy(), width, d->kind == DecodeKind::cq ? kGreen : TFT_WHITE,
           fitting_font(d->message, width));
}

void live_static() {
  frame(kLatest);
  static constexpr const char* names[] = {"UTC", "SNR", "DT", "DF", "MESSAGE"};
  for (int i = 0; i < 5; ++i) text(names[i], latest_row(0).x + kLatestColumns[i], kLatest.y + 10, kMuted, kSmall, middle_left);
  text("LATEST DECODES", kLatest.x + kLatest.w - 8, kLatest.y + 10, kCyan, kSmall, middle_right);
}

void draw_live() {
  char value[48];
  if (g_guard[0].changed(Signature().add(shown_dial_hz()).add(g_snapshot.dial_custom).add(g_snapshot.expert_tuning))) {
    const uint32_t hz = shown_dial_hz();
    if (hz != 0) std::snprintf(value, sizeof(value), "%.6f MHz", static_cast<double>(hz) / 1e6);
    else std::snprintf(value, sizeof(value), "--");
    chip(kDial, g_snapshot.expert_tuning ? "TAP TO TUNE" : "DIAL", value, g_snapshot.dial_custom ? kOrange : TFT_WHITE,
         g_snapshot.expert_tuning ? kCyan : kGrid);
  }
  if (g_guard[1].changed(Signature().add(static_cast<uint8_t>(g_snapshot.mode))))
    chip(kMode, "MODE - TAP", mode_name(g_snapshot.mode), mode_experimental(g_snapshot.mode) ? kOrange : TFT_WHITE, kCyan);
  if (g_guard[2].changed(Signature().add(g_snapshot.gain_auto).add(g_snapshot.gain_auto ? 0 : g_snapshot.gain_tenth_db))) {
    if (g_snapshot.gain_auto) std::snprintf(value, sizeof(value), "AUTO");   // the readout under AUTO is not the effective gain
    else std::snprintf(value, sizeof(value), "MAN %.1f dB", g_snapshot.gain_tenth_db / 10.0);
    chip(kGain, "GAIN - TAP", value, TFT_WHITE, kCyan);
  }
  if (g_guard[3].changed(Signature().add(static_cast<uint8_t>(g_snapshot.decoder_state)))) {
    clear(kLiveInfo);
    text("DECODER", kLiveInfo.x + 4, kLiveInfo.cy(), kCyan, kSmall, middle_left);
    text(decoder_name(g_snapshot.decoder_state), kLiveInfo.x + 76, kLiveInfo.cy(), decoder_color(g_snapshot.decoder_state),
         kSmall, middle_left);
    text("AUDIO PASS", kLiveInfo.x + 256, kLiveInfo.cy(), kCyan, kSmall, middle_left);
    text("200-3000 Hz", kLiveInfo.x + kLiveInfo.w - 4, kLiveInfo.cy(), TFT_WHITE, kSmall, middle_right);
  }
  const LiveState state = live_state();
  Signature area;
  area.add(static_cast<uint8_t>(state)).add(static_cast<uint8_t>(g_snapshot.mode));
  if (state == LiveState::no_memory)   // exactly the values the message prints
    area.add(tenths_mb(g_snapshot.mem_free)).add(g_snapshot.mem_largest >> 10).add(tenths_mb(g_snapshot.mem_needed))
        .add(g_snapshot.mem_needed != 0).add(has_holders(g_snapshot)).add(g_snapshot.mem_holders_rev);
  if (g_guard[4].changed(area)) {
    draw_waterfall_card(state);
    if (state == LiveState::running) draw_waterfall(g_snapshot.wf_sequence);
  } else if (state == LiveState::running) {
    paced_waterfall_step();
  }
  draw_timer();
  if (g_guard[8].changed(Signature().add(g_decodes_rev)))
    for (int i = 0; i < kLatestRows; ++i) draw_latest_row(i);
}

Action touch_live(int x, int y) {
  if (kGain.contains(x, y)) open_gain();
  else if (kMode.contains(x, y)) open_overlay(Overlay::mode);
  else if (g_snapshot.expert_tuning && kDial.contains(x, y)) open_tune();
  else if (live_state() == LiveState::no_memory && has_holders(g_snapshot) && kFreeMemory.contains(x, y)) {
    press(kFreeMemory, g_guard[4]);
    return {ActionKind::free_memory, 0};
  }
  return {};
}

// Dead Air 480x480: scrub, control run, session card, VEIL-26 and the help page. Included by dead_air_dashboard_compact.cpp.
// Each covers the content like a page. The tab bar stays; a tab tap closes it.

// ---- SCRUB ----
int scrub_x(size_t i) { return static_cast<int>(i * static_cast<size_t>(kScrubRf.w - 1) / (kTraceSamples - 1)); }
size_t scrub_index() {
  const ScrubView& v = g->snap.scrub;
  if (v.cursor_valid)
    return static_cast<size_t>(std::clamp<long>(static_cast<long>(kTracePre) - 1 + std::lround(v.cursor_ms / static_cast<double>(kTraceStepMs)),
                                                0, static_cast<long>(kTraceSamples) - 1));
  return g_scrub_cursor >= 0 ? static_cast<size_t>(g_scrub_cursor) : kTracePre - 1;
}
bool scrub_collected(size_t i) { return i < kTracePre + g->snap.scrub.post_filled; }
void scrub_strip(const Rect& r, const char* name, const int16_t* data, uint16_t color, bool lines, float base, float limit,
                 const char* notice) {
  const ScrubView& v = g->snap.scrub;
  const int cursor = v.cursor_valid || g_scrub_cursor >= 0 ? static_cast<int>(scrub_index()) : -1;
  Signature k = sig(r);
  k.add(v.seq).add(v.post_filled).add(cursor).add(v.cursor_valid).add(lines).add(tenths(base)).add(tenths(limit)).add(notice);
  for (size_t i = 0; i < kTraceSamples; ++i) k.add(data[i]);
  if (!changed(k)) return;
  M5Canvas* c = begin_plot(r);
  if (c == nullptr) return;
  const StripScale scale = strip_scale(data, kTraceSamples, lines, base, limit);
  if (lines) {
    dashed_hline(*c, 1, strip_y(base, scale, 2, r.h - 4), r.w - 2, kGreen);
    dashed_hline(*c, 1, strip_y(limit, scale, 2, r.h - 4), r.w - 2, kYellow);
  }
  c->drawFastVLine(scrub_x(kTracePre - 1), 1, r.h - 2, TFT_WHITE);   // the event
  int px = 0, py = 0;
  bool have = false;
  for (size_t i = 0; i < kTraceSamples; ++i) {
    if (!scrub_collected(i) || data[i] == kHistGap) { have = false; continue; }   // a gap breaks the line
    const int x = scrub_x(i), y = strip_y(data[i] / 10.0f, scale, 2, r.h - 4);
    if (have) c->drawLine(px, py, x, y, color);
    else c->fillRect(x - 1, y - 1, 3, 3, color);
    px = x; py = y; have = true;
  }
  if (cursor >= 0) c->drawFastVLine(scrub_x(static_cast<size_t>(cursor)), 1, r.h - 2, v.cursor_valid ? kGreen : kViolet);
  plot_text(*c, name, 6, 10, kMuted);
  plot_text(*c, notice, r.w - 6, 10, kYellow, middle_right);
  push_plot(r);
}
void scrub() {
  const Snapshot& s = g->snap;
  const ScrubView& v = s.scrub;
  char text[128];
  snprintf(text, sizeof(text), "EVENT #%lu", static_cast<unsigned long>(v.seq));
  frame(text, "RF AND AUDIO AROUND IT");
  if (!v.found) {
    line({X, 140, W, 26}, "No trace was kept for this event.", kMuted, kBody);
    paragraph({X, 180, W, 48}, "Traces are kept for events logged while Dead Air is open.", kMuted, 24, kBody);
    return;
  }
  const Event* e = ev_find(v.seq);
  const bool rf_lines = e && e->kind == Kind::rf_rise, audio_lines = e && e->kind == Kind::audio_burst;
  const float base = e ? e->reference : 0.0f, limit = e ? e->reference + e->threshold : 0.0f;
  text[0] = '\0';
  if (v.post_filled < kTraceSamples - kTracePre)
    snprintf(text, sizeof(text), "COLLECTING +%.0f s OF +10 s", v.post_filled * static_cast<double>(kTraceStepMs) / 1000.0);
  scrub_strip(kScrubRf, "RF", v.rf, kCyan, rf_lines, base, limit, text);
  scrub_strip(kScrubAudio, "AUDIO", v.audio, kOrange, audio_lines, base, limit, "");
  if (g_full) {
    static constexpr struct { size_t index; const char* text; } ticks[] = {
        {0, "-10 s"}, {19, "-5 s"}, {kTracePre - 1, "EVENT"}, {59, "+5 s"}, {kTraceSamples - 1, "+10 s"}};
    for (const auto& t : ticks)
      cui::text(t.text, kScrubTicks.x + scrub_x(t.index), kScrubTicks.cy(), kMuted, kSmall,
                t.index == 0 ? middle_left : t.index == kTraceSamples - 1 ? middle_right : middle_center);
  }
  const size_t at = scrub_index();   // readout at the cursor
  char rf[24] = "--", au[24] = "--";
  if (scrub_collected(at) && v.rf[at] != kHistGap) snprintf(rf, sizeof(rf), "%.1f dBFS", v.rf[at] / 10.0);
  if (scrub_collected(at) && v.audio[at] != kHistGap) snprintf(au, sizeof(au), "%.1f dBFS", v.audio[at] / 10.0);
  snprintf(text, sizeof(text), "%s %+.2f s   RF %s   AUDIO %s", v.cursor_valid ? "PLAYING" : "CURSOR",
           (static_cast<double>(at) - static_cast<double>(kTracePre - 1)) * kTraceStepMs / 1000.0, rf, au);
  line(scrub_line(0), text, v.cursor_valid ? kGreen : TFT_WHITE);
  if (rf_lines || audio_lines)
    snprintf(text, sizeof(text), "AT EVENT %.1f dBFS  baseline %.1f  %+.1f dB  limit +%.0f dB", static_cast<double>(e->value),
             static_cast<double>(e->reference), static_cast<double>(e->value - e->reference), static_cast<double>(e->threshold));
  else
    strlcpy(text, e && e->source == Source::manual ? "A mark you made: no measurement, only the trace around it."
                  : e ? "A sensor reading left its baseline; see the Events detail."
                      : "This event has left the 48 kept in memory; its trace stays.", sizeof(text));
  line(scrub_line(1), text, e ? TFT_WHITE : kMuted);
  text[0] = '\0';
  if (e && e->frequency_hz) {
    char suffix[64];
    snprintf(text, sizeof(text), "%.3f MHz%s", e->frequency_hz / 1e6, band_suffix(e->frequency_hz, suffix, sizeof(suffix)));
  }
  line(scrub_line(2), text, kMuted);
  const uint8_t rp = s.replay_state;
  const int clip = clip_for_event(v.seq);
  line(scrub_line(3), rp == 1 ? "Reading the clip and checking its hash"
                      : rp == 2 ? "PLAYING through the speaker; the cursor follows the clip"
                      : rp == 3 ? s.replay_note : clip >= 0 ? "Plays only if its hash matches the card." : "No clip for this event.",
       rp == 2 ? kGreen : rp == 3 ? kYellow : kMuted);
  line(scrub_line(4), "Tap the plot to move the cursor. Samples are 0.25 s apart.", kMuted);
  button(kScrubPlay, rp == 2 ? "STOP" : rp == 1 ? "LOADING..." : "PLAY CLIP", rp == 2 ? kRed : kGreen,
         rp == 2 || (clip >= 0 && rp != 1));
  line(kScrubPlayNote, clip >= 0 && !v.cursor_valid && rp == 2 ? "Clip is anchored to an earlier event" : "", kMuted);
}
Action scrub_touch(int x, int y) {
  const ScrubView& v = g->snap.scrub;
  const uint8_t rp = g->snap.replay_state;
  if (v.found && kScrubPlay.contains(x, y)) {
    const bool clip = clip_for_event(v.seq) >= 0;
    if (rp == 2 || (rp != 1 && clip)) tapped(kScrubPlay, x, y);
    if (rp == 2) return {ActionKind::stop_replay, 0};
    if (rp != 1 && clip) return {ActionKind::play_event_clip, static_cast<int32_t>(v.seq)};
  } else if (v.found && !v.cursor_valid && kScrubTouch.contains(x, y)) {
    g_scrub_cursor = std::clamp((x - kScrubRf.x) * static_cast<int>(kTraceSamples - 1) / (kScrubRf.w - 1), 0,
                                static_cast<int>(kTraceSamples) - 1);
    paint_again();
  }
  return {};
}

// ---- CONTROL RUN ----
void control() {
  const ControlView& c = g->snap.control;
  char text[112], a[16], b[16];
  frame("CONTROL RUN", "FALSE-ALARM CHECK");
  paragraph(kControlText, "Run this when there is nothing to detect: antenna unplugged, a dummy load, or an empty channel. "
            "It counts what each sensitivity would have logged. Automatic detection pauses while it runs; MARK still works.",
            TFT_WHITE);
  line(kControlState, c.state == 1 ? "RUNNING" : c.state == 2 ? "COMPLETE" : c.state == 3 ? "STOPPED EARLY" : "READY",
       c.state == 0 ? kCyan : c.state == 2 ? kGreen : kYellow, kTitle);
  text[0] = '\0';
  if (c.state) {
    format_duration(c.elapsed_s, a, sizeof(a));
    format_duration(c.duration_s, b, sizeof(b));
    snprintf(text, sizeof(text), "%s of %s", a, b);
  }
  line(kControlTime, text, TFT_WHITE, kBody);
  const int fill = c.state && c.duration_s
                       ? static_cast<int>((kControlBar.w - 2ull) * std::min(c.elapsed_s, c.duration_s) / c.duration_s) : 0;
  if (changed(Signature().add(fill).add(c.state))) {
    const Rect& r = kControlBar;
    M5.Display.drawRect(r.x, r.y, r.w, r.h, plot_grid());
    M5.Display.fillRect(r.x + 1, r.y + 1, fill, r.h - 2, c.state == 1 ? kYellow : kGreen);
    M5.Display.fillRect(r.x + 1 + fill, r.y + 1, r.w - 2 - fill, r.h - 2, plot_bg());
  }
  static constexpr const char* heads[] = {"SENSITIVITY", "LIMIT", "ALARMS", "PER HOUR"};
  for (int i = 0; i < 4; ++i) line(control_cell(0, i), heads[i], kMuted);
  for (int i = 0; i < 3; ++i) {
    line(control_cell(i + 1, 0), sensitivity_name(static_cast<Sensitivity>(i)));
    snprintf(text, sizeof(text), "+%.0f dB", static_cast<double>(rf_rise_threshold_db(static_cast<Sensitivity>(i))));
    line(control_cell(i + 1, 1), text, kMuted, kBody);
    strlcpy(text, "--", sizeof(text));
    if (c.state) snprintf(text, sizeof(text), "%lu", static_cast<unsigned long>(c.count[i]));
    line(control_cell(i + 1, 2), text, c.state ? TFT_WHITE : kMuted, kBody);
    strlcpy(text, "--", sizeof(text));
    if (c.state && c.rate_ok) snprintf(text, sizeof(text), "%.0f", static_cast<double>(c.per_hour[i]));
    line(control_cell(i + 1, 3), text, c.state && c.rate_ok ? kGreen : kMuted, kBody);
  }
  line(kControlNote, c.state && !c.rate_ok ? "A per-hour rate needs at least 1 minute measured." : "", kYellow);
  text[0] = '\0';
  if (c.state) {
    format_duration(c.observed_s, a, sizeof(a));
    snprintf(text, sizeof(text), "Measured %s. Retunes and lost receiver not counted.", a);
  }
  line(kControlMeasured, text, kMuted);
  paragraph(kControlAdvice, "A real event is worth a look only if its sensitivity fires rarely on the empty setup (rate above).",
            kMuted);
  const bool running = c.state == 1, ready = g->snap.receiver_ready;
  button(kControlButton, running ? "STOP RUN" : c.state == 0 ? "START 5 MIN" : "RUN AGAIN", running ? kRed : kGreen, running || ready);
  line(kControlButtonNote, !running && !ready ? "Needs a running receiver." : "", kYellow);
}
Action control_touch(int x, int y) {
  const bool running = g->snap.control.state == 1;
  if ((!running && !g->snap.receiver_ready) || !tapped(kControlButton, x, y)) return {};
  return {running ? ActionKind::control_stop : ActionKind::control_start, 0};
}

// ---- SESSION CARD ----
void session() {
  const SessionSummary& s = g->snap.summary;
  char value[64], span[24];
  frame("SESSION CARD", "");
  int y = 0;
  const auto row = [&](const char* name, const char* text, uint16_t color = TFT_WHITE) {
    line(session_name(y), name, kMuted);
    line(session_value(y++), text, color, kBody);
  };
  format_duration(s.elapsed_s, span, sizeof(span));
  row("ELAPSED", span);
  format_duration(s.measured_s, span, sizeof(span));
  snprintf(value, sizeof(value), "%s of level measured", span);
  row("MEASURED", value);
  snprintf(value, sizeof(value), "%lu RF   %lu AUDIO   %lu MARKS", static_cast<unsigned long>(s.events_rf),
           static_cast<unsigned long>(s.events_audio), static_cast<unsigned long>(s.events_marks));
  row("EVENTS", value);
  const bool rate = s.elapsed_s >= 600;
  if (rate) snprintf(value, sizeof(value), "%.1f findings per hour", (s.events_rf + s.events_audio) * 3600.0 / s.elapsed_s);
  else strlcpy(value, "after 10 minutes", sizeof(value));
  row("RATE", value, rate ? TFT_WHITE : kMuted);
  strlcpy(value, "--", sizeof(value));
  if (s.have_level) snprintf(value, sizeof(value), "%.1f dBFS", static_cast<double>(s.level_max_dbfs));
  row("LOUDEST RF", value, s.have_level ? TFT_WHITE : kMuted);
  if (s.have_level) snprintf(value, sizeof(value), "%.1f dBFS", static_cast<double>(s.level_min_dbfs));
  row("QUIETEST RF", value, s.have_level ? TFT_WHITE : kMuted);
  format_duration(s.longest_quiet_s, span, sizeof(span));
  row("LONGEST QUIET", span);
  snprintf(value, sizeof(value), "%u%s", static_cast<unsigned>(s.channels), s.channels >= 32 ? "+" : "");
  row("CHANNELS TUNED", value);
  snprintf(value, sizeof(value), "%lu sweeps   %lu clips saved", static_cast<unsigned long>(s.sweeps),
           static_cast<unsigned long>(s.clips));
  row("SWEEPS, CLIPS", value);
  paragraph(kSessionNote, "Only counts of what the receiver measured and what was logged. No score, no interpretation.", kMuted);
}

// ---- VEIL-26 / ESOTERICA ----
// Two panels that never mix: MEASURED (numbers the receiver produced) and SYMBOLIC / INTERPRETED (what a fixed recipe derived
// from them). The analysis is opt-in, and every symbol is labelled as the output of an algorithm, not a message.
const VeilFrameView& veil_frame() { return g->snap.veil.inspect_seq ? g->snap.veil.event : g->snap.veil.live; }
void veil_row(const Rect& card, int row, const char* name, const char* value) {
  line(veil_name(card, row), name, kMuted, kSmall, kPanel);
  Rect r = veil_value(card, row);
  if (card.x == kVeilSymbolic.x && row < 2 && g->snap.veil.alphabet != runes::Alphabet::latin) r.w = kVeilRune.x - 4 - r.x;
  line(r, value, TFT_WHITE, kSmall, kPanel);
}
void veil_note(const Rect& card, int row, const char* text, uint16_t color) {
  line({card.x + 8, card.y + 20 + row * 16, card.w - 14, 15}, text, color, kSmall, kPanel);
}
void draw_rune(uint32_t state) {
  const runes::Alphabet alphabet = g->snap.veil.alphabet;
  const auto* glyph = runes::glyph(alphabet, static_cast<unsigned>(runes::index(alphabet, state)));
  if (!glyph || !changed(sig(kVeilRune).add(glyph->name))) return;
  const Rect& r = kVeilRune;
  cui::clear(r, kPanel);
  runes::draw(*glyph, 32, 2, [&](int x0, int y0, int x1, int y1) {
    M5.Display.drawLine(r.x + 5 + x0, r.y + 6 + y0, r.x + 5 + x1, r.y + 6 + y1, kViolet);
  });
}
void veil() {
  const VeilView& v = g->snap.veil;
  const VeilFrameView& f = veil_frame();
  const bool inspecting = v.inspect_seq != 0, latin = v.alphabet == runes::Alphabet::latin;
  char text[192];
  line(kVeilTitle, "VEIL-26 / ESOTERICA", kCyan, kBody);
  line(kVeilSub, "(EXPERIMENTAL)", kMuted);
  button(kVeilToggle, v.enabled ? "ANALYSIS: ON" : "ANALYSIS: OFF", v.enabled ? kGreen : kCyan);
  button(kClose, "CLOSE", kCyan);
  const int cells = inspecting ? 3 : 2;
  button(cell(kVeilRow, 0, cells), "INTENTION", kViolet, true, v.intention[0] ? v.intention : "(none)");
  button(cell(kVeilRow, 1, cells), "ALPHABET", kViolet, true, runes::alphabet(v.alphabet).label);
  if (inspecting) button(cell(kVeilRow, 2, cells), "LIVE STREAM", kCyan);
  // Which stream is shown, and for an event the measured record it belongs to.
  if (inspecting) {
    const Event* e = ev_find(v.inspect_seq);
    char row[96] = "";
    if (e) format_event_row(*e, row, sizeof(row));
    else snprintf(row, sizeof(row), "#%lu", static_cast<unsigned long>(v.inspect_seq));
    snprintf(text, sizeof(text), "EVENT %s", row);
  } else {
    strlcpy(text, v.enabled ? "LIVE STREAM: one frame a second from the settled RF level" : "LIVE STREAM: switched off", sizeof(text));
  }
  line(kVeilStream, text, inspecting || v.enabled ? TFT_WHITE : kMuted);
  box(kVeilMeasured, kGreen);
  box(kVeilSymbolic, kViolet);
  if (g_full) {
    cui::text("MEASURED", kVeilMeasured.x + 8, kVeilMeasured.y + 11, kGreen, kSmall, middle_left);
    cui::text("SYMBOLIC / INTERPRETED", kVeilSymbolic.x + 8, kVeilSymbolic.y + 11, kViolet, kSmall, middle_left);
  }
  if (f.valid) {
    snprintf(text, sizeof(text), "%.6f MHz", f.frequency_hz / 1e6);
    veil_row(kVeilMeasured, 0, "FREQ", text);
    snprintf(text, sizeof(text), "%.1f dBFS (rel.)", static_cast<double>(f.level_dbfs));
    veil_row(kVeilMeasured, 1, "LEVEL", text);
    veil_row(kVeilMeasured, 2, "SOURCE", strcmp(f.source, "audio") == 0 ? "receiver audio level" : "receiver RF level");
    char clock[24];
    format_clock(f.unix_time, f.monotonic_ms, clock, sizeof(clock));
    veil_row(kVeilMeasured, 3, "TIME", clock);
    snprintf(text, sizeof(text), "%c  (%u)", f.letter, static_cast<unsigned>(f.letter_number));
    veil_row(kVeilSymbolic, 0, "LETTER", text);
    veil_row(kVeilSymbolic, 1, "WORD", f.word);
    snprintf(text, sizeof(text), "A1Z26 %u  PYTH %u", static_cast<unsigned>(f.a1z26), static_cast<unsigned>(f.pythagorean));
    veil_row(kVeilSymbolic, 2, "GEMATRIA", text);
    snprintf(text, sizeof(text), "%08lx > %08lx", static_cast<unsigned long>(f.state_in), static_cast<unsigned long>(f.state));
    veil_row(kVeilSymbolic, 3, "SIGIL", text);
    if (!latin) draw_rune(f.state);
  } else {
    if (inspecting) {
      veil_note(kVeilMeasured, 0, "Event was not analysed.", kYellow);
      veil_note(kVeilMeasured, 1, v.enabled ? "Only RF rises and audio" : "VEIL-26 was off when it", kMuted);
      veil_note(kVeilMeasured, 2, v.enabled ? "bursts have a frequency" : "happened, or it has no", kMuted);
      veil_note(kVeilMeasured, 3, v.enabled ? "and level to quantize." : "frequency and level.", kMuted);
    } else {
      veil_note(kVeilMeasured, 0, v.enabled ? "WAITING FOR SETTLED" : "NO ANALYSIS RUNNING", kMuted);
      veil_note(kVeilMeasured, 1, v.enabled ? "RF LEVEL" : "", kMuted);
      veil_note(kVeilMeasured, 2, "Frames need a settled,", kMuted);
      veil_note(kVeilMeasured, 3, "valid level.", kMuted);
    }
    veil_note(kVeilSymbolic, 0, "Nothing derived.", kMuted);
  }
  // The running letters and the numbers the recipe used.
  const Rect letters = veil_line(0);
  line({letters.x, letters.y, 80, letters.h}, "SEQUENCE", kMuted);
  line({letters.x + 84, letters.y, letters.w - 84, letters.h}, v.letters[0] ? v.letters : "--", kViolet);
  const auto* rune = latin || !f.valid ? nullptr : runes::glyph(v.alphabet, static_cast<unsigned>(runes::index(v.alphabet, f.state)));
  snprintf(text, sizeof(text), "SEQUENCE A1Z26 %u  PYTH %u%s%s", static_cast<unsigned>(v.seq_a1z26),
           static_cast<unsigned>(v.seq_pythagorean), rune ? "   RUNE " : "", rune ? rune->name : "");
  line(veil_line(1), text, kMuted);
  strlcpy(text, "RECIPE INPUTS  --", sizeof(text));
  if (f.valid)
    snprintf(text, sizeof(text), "RECIPE INPUTS  freq_code %ld  level_code %ld", static_cast<long>(f.freq_code),
             static_cast<long>(f.level_code));
  line(veil_line(2), text, kMuted);
  text[0] = '\0';
  if (f.valid) snprintf(text, sizeof(text), "frame %lu  %s", static_cast<unsigned long>(f.frame), v.dictionary);
  line(veil_line(3), text, kMuted);
  snprintf(text, sizeof(text), "FRAMES %lu  BREAKS %lu  SKIPPED %lu", static_cast<unsigned long>(v.frames),
           static_cast<unsigned long>(v.gaps), static_cast<unsigned long>(v.skipped));
  const uint16_t health = v.write_failures || v.dropped ? kYellow : kMuted;
  line(veil_line(4), text, health);
  snprintf(text, sizeof(text), "LOG %s  written %lu  dropped %lu  failed %lu",
           v.enabled ? (v.logging ? "ON" : g->snap.recorder_state == RecorderState::active ? "READY" : "NO SD") : "OFF",
           static_cast<unsigned long>(v.written), static_cast<unsigned long>(v.dropped), static_cast<unsigned long>(v.write_failures));
  line(veil_line(5), text, health);
  paragraph({kVeilNote.x, kVeilNote.y, kVeilNote.w, 31},
            "Symbols come from a fixed recipe applied to measured numbers. They are not messages, not detections.", kMuted);
  paragraph({kVeilNote.x, kVeilNote.y + 31, kVeilNote.w, 31},
            "Dictionary placeholder-0: NOT the original VEIL-26 list. Records are kept apart from events.", kMuted);
}
Action veil_touch(int x, int y) {
  const bool inspecting = g->snap.veil.inspect_seq != 0;
  const int cells = inspecting ? 3 : 2;
  if (tapped(kVeilToggle, x, y)) return {ActionKind::veil_toggle, 0};
  if (tapped(cell(kVeilRow, 0, cells), x, y)) return {ActionKind::veil_intention, 0};
  if (tapped(cell(kVeilRow, 1, cells), x, y)) return {ActionKind::veil_alphabet, 0};
  if (inspecting && tapped(cell(kVeilRow, 2, cells), x, y)) return {ActionKind::veil_open, 0};
  return {};
}

Action overlay_touch(int x, int y) {
  if (kClose.contains(x, y)) return close_overlay();
  switch (g_overlay) {
    case Overlay::veil: return veil_touch(x, y);
    case Overlay::scrub: return scrub_touch(x, y);
    case Overlay::control: return control_touch(x, y);
    default: return {};
  }
}

// ---- HELP: the "about this page" text of the open tab ----
info::Page info_page() { return info::page(static_cast<info::Topic>(g_page)); }
// "NAME   text" is laid out in two columns; a line that starts with blanks continues the text column. 0 = plain line.
size_t info_name_length(const char* text) {
  const char* gap = text[0] == ' ' ? nullptr : strstr(text, "  ");
  return gap ? static_cast<size_t>(gap - text) : 0;
}
// The source lines are cut for the 1280x720 page, so the lines of one entry are joined and wrapped to this width. Draws the
// open help page and returns how many lines the whole text takes.
size_t info_flow() {
  const info::Page p = info_page();
  char name[32] = "";
  int column = 0;
  for (size_t i = 0; i < p.line_count; ++i) {
    strlcpy(name, p.lines[i], std::min(info_name_length(p.lines[i]) + 1, sizeof(name)));
    if (name[0]) column = std::max(column, text_width(name, kSmall) + 10);
  }
  size_t row = 0, used = 0;
  bool indented = false;
  char* entry = g->entry;
  const auto place = [&]() -> Rect {   // where line `row` goes, or an empty rect on another page
    const size_t first = g_info_page * kInfoLines;
    return row >= first && row < first + kInfoLines ? info_line(static_cast<int>(row - first)) : Rect{};
  };
  const auto flush = [&]() {
    const int x = indented ? column : 0;
    const char* text = entry;
    for (bool head = true; used && *text; head = false, ++row) {
      while (*text == ' ') ++text;
      size_t take = 0;
      for (size_t n = 1; n <= strlen(text); ++n) {
        if (text[n] != ' ' && text[n] != '\0') continue;
        char out[128];
        strlcpy(out, text, std::min(n + 1, sizeof(out)));
        if (take && text_width(out, kSmall) > W - x) break;
        take = n;
      }
      const Rect r = place();
      if (r.w) {
        char out[128];
        strlcpy(out, text, std::min(take + 1, sizeof(out)));
        if (head && name[0]) cui::text(name, r.x, r.cy(), kCyan, kSmall, middle_left);
        cui::text_fit(out, r.x + x, r.cy(), r.w - x, TFT_WHITE, kSmall);
      }
      text += take;
    }
    used = 0;
    entry[0] = name[0] = '\0';
  };
  name[0] = entry[0] = '\0';
  for (size_t i = 0; i < p.line_count; ++i) {
    const char* text = p.lines[i];
    const size_t n = info_name_length(text);
    const bool deeper = n || text[0] == ' ';
    if (n || !text[0] || deeper != indented) flush();
    if (!text[0]) {
      if (row % kInfoLines) ++row;   // no blank line at the top of a page
      continue;
    }
    indented = deeper;
    if (n) strlcpy(name, text, std::min(n + 1, sizeof(name)));
    text += n;
    while (*text == ' ') ++text;
    used += static_cast<size_t>(snprintf(entry + used, sizeof(g->entry) - used, "%s%s", used ? " " : "", text));
    used = std::min(used, sizeof(g->entry) - 1);
  }
  flush();
  return row;
}
void help() {
  char text[80];
  snprintf(text, sizeof(text), "ABOUT THIS PAGE  -  %s", info_page().title);
  line(kInfoTitle, text, kCyan, kBody);
  if (g_full)   // one page of the help is one structure: its text never changes in place
    g_info_pages = std::max<size_t>(1, (info_flow() + kInfoLines - 1) / kInfoLines);
  button(cell(kInfoButtons, 0, 4), "PREV", kCyan, g_info_page > 0);
  snprintf(text, sizeof(text), "PAGE %u/%u", static_cast<unsigned>(g_info_page + 1), static_cast<unsigned>(g_info_pages));
  line(cell(kInfoButtons, 1, 4), text, kMuted, kSmall, kBg, middle_center);
  button(cell(kInfoButtons, 2, 4), "NEXT", kCyan, g_info_page + 1 < g_info_pages);
  button(cell(kInfoButtons, 3, 4), "CLOSE", kCyan);
}

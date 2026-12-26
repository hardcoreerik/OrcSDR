// LIVE and SIGNAL of the 480x480 Digital Voice dashboard. Included by digital_voice_compact.cpp.

namespace {

struct Parties {
  Text source, destination;
  bool known = false, group = false;
};
// Who is talking: the call being played while one is on the air, otherwise the last identity-validated event. Never a guess.
Parties live_parties(const Snapshot& s) {
  Parties p;
  put(p.source, "UNKNOWN");
  put(p.destination, "UNKNOWN");
  if (!live_monitor::running(s)) return p;
  const VoiceAudioView& v = s.voice;
  if (callsign_protocol(s.protocol) && trusted_identity(s) && (s.protocol == Protocol::ysf || s.dstar_header_valid)) {
    const bool ysf = s.protocol == Protocol::ysf;
    const char* from = ysf ? s.ysf_source : s.dstar_my;
    const char* to = ysf ? s.ysf_destination : s.dstar_ur;
    p.known = true;
    put(p.source, "%s", from[0] ? from : "UNKNOWN");
    put(p.destination, "%s", to[0] ? to : "UNKNOWN");
    return p;
  }
  const bool on_air = v.available && (v.phase == VoicePhase::decoding || v.phase == VoicePhase::acquiring ||
                                      v.phase == VoicePhase::buffering || v.phase == VoicePhase::degraded ||
                                      v.phase == VoicePhase::silence_frame || v.phase == VoicePhase::call_ended);
  uint32_t from = 0, to = 0;
  if (on_air && (v.source_id || v.destination_id)) {
    p.known = true;
    from = v.source_id;
    to = v.destination_id;
    p.group = v.group_call;
  } else if (trusted_identity(s) && s.has_destination && (s.has_source || s.protocol == Protocol::p25_phase1)) {
    p.known = true;
    from = s.has_source ? s.source_id : 0;
    to = s.destination_id;
    p.group = s.group_call;
  }
  if (!p.known) return p;
  if (from) put(p.source, "%lu", ul(from));
  if (s.destination_label[0] && s.destination_id == to) put(p.destination, "%lu %.31s", ul(to), s.destination_label);
  else put(p.destination, "%lu", ul(to));
  return p;
}

// The system's own fields on the tuned channel, in two parts.
void live_system(const Snapshot& s, Text& a, Text& b) {
  const bool integrity = s.evidence >= Evidence::integrity_valid;
  a[0] = b[0] = '\0';
  if (!live_monitor::running(s)) {
    put(a, "NO CHANNEL TUNED");
  } else if (s.protocol == Protocol::dmr) {
    if (integrity && s.colour_code_valid) put(a, "CC %u", s.colour_code);
    else put(a, "CC --");
    if (integrity && slot_known(s.timeslot_valid, s.timeslot)) put(b, "TS %u", s.timeslot);
    else if (integrity && s.live_has_sys) put(b, "NET %u S%u", s.live_net_id, s.live_site_id);
    else put(b, "TS --");
  } else if (is_nxdn(s.protocol)) {
    if (integrity && s.ran_valid) put(a, "RAN %u", s.ran);
    else put(a, "RAN --");
    put(b, "%s", protocol_name(s.protocol));
  } else if (is_p25(s.protocol)) {
    if (integrity && s.nac_valid) put(a, "NAC %03X", s.nac);
    else put(a, "NAC --");
    put(b, "%s", s.protocol == Protocol::p25_phase1 ? "PHASE I" : "PHASE II");
  } else if (s.protocol == Protocol::dstar && integrity && s.dstar_header_valid) {
    put(a, "MY %.11s", s.dstar_my);
    put(b, "UR %.11s", s.dstar_ur);
  } else if (s.protocol == Protocol::ysf && integrity && s.ysf_fich_valid) {
    put(a, "FICH %08lX", ul(s.ysf_fich_raw));
  } else {
    put(a, "LISTENING FOR A SYSTEM");
  }
}

struct Fact {
  const char* key;
  Text value;
  uint16_t colour = kWhite;
};
// A verified value is green, a missing one is UNKNOWN in amber.
template <class... Args>
Fact verified(const char* key, bool known, const char* format, Args... args) {
  Fact f{key, {}, known ? kGreen : kAmber};
  if (known) put(f.value, format, args...);
  else put(f.value, "UNKNOWN");
  return f;
}
// The PROTOCOL FIELDS card, up to four facts.
int protocol_facts(const Snapshot& s, Fact (&out)[4]) {
  const bool integrity = s.evidence >= Evidence::integrity_valid;
  switch (s.protocol) {
    case Protocol::dmr:
      out[0] = verified("COLOR CODE", s.colour_code_valid, "%u", s.colour_code);
      out[1] = verified("TIME SLOT", slot_known(s.timeslot_valid, s.timeslot), "TS%u", s.timeslot);
      return 2;
    case Protocol::p25_phase1:
    case Protocol::p25_phase2:
      out[0] = verified("NAC", s.nac_valid != 0, "%03X", s.nac);
      if (s.protocol == Protocol::p25_phase1) return 1;
      out[1] = verified("PHASE II", true, "%s", dv_p25p2::kLiveAudio ? "CLEAR VOICE ONLY" : "VOICE UNSUPPORTED");
      if (!dv_p25p2::kLiveAudio) out[1].colour = kAmber;
      return 2;
    case Protocol::nxdn48:
    case Protocol::nxdn96:
      out[0] = verified("RAN", s.ran_valid && integrity, "%u", s.ran);
      out[1] = verified("CHANNEL", s.nxdn.channel_valid && integrity, "%s", nxdn_channel_name(s.nxdn.channel));
      out[2] = verified("SYSTEM", s.nxdn.topology_valid && integrity, "%s", nxdn_topology_name(s.nxdn.topology));
      out[1].colour = out[2].colour = kAmber;
      if (!s.nxdn.channel_number_valid || !integrity) return 3;
      out[3] = verified("CHANNEL #", true, "%u", s.nxdn.channel_number);
      return 4;
    case Protocol::dstar:
      out[0] = verified("MY CALL", s.dstar_header_valid && s.dstar_my[0], "%s", s.dstar_my);
      out[1] = verified("UR CALL", s.dstar_header_valid && s.dstar_ur[0], "%s", s.dstar_ur);
      return 2;
    case Protocol::ysf:
      out[0] = verified("FICH RAW", s.ysf_fich_valid, "%08lX", ul(s.ysf_fich_raw));
      out[1] = verified("CALLSIGN", s.ysf_source[0] != '\0', "%s", s.ysf_source);
      if (!s.ysf_source[0]) put(out[1].value, "NOT RECEIVED");
      return 2;
    default:
      out[0] = verified("MODE", false, "");
      put(out[0].value, "NOT VERIFIED");
      return 1;
  }
}

}  // namespace

// ---- LIVE: the receiver monitor ----
void SurfaceCompact::live_page(const Snapshot& s) {
  using live_monitor::Popup;
  const live_monitor::PlotData& d = plot_ ? *plot_ : no_plot();
  const live_common::ModeInfo mode = live_common::scan_mode_info(s);
  const bool run = live_monitor::running(s), integrity = s.evidence >= Evidence::integrity_valid;
  Text a, b;
  if (w_.changed(Signature().add("card"))) panel(kNow);
  w_.background(kPanel);
  const Protocol protocol = s.follow_active && s.protocol == Protocol::unknown ? s.follow_protocol : s.protocol;
  w_.field(kNowMode, mode.name, mode.color);
  w_.field(kNowProtocol, run && protocol != Protocol::unknown ? protocol_name(protocol) : "", integrity ? kGreen : kMuted, kBody,
           middle_right);
  live_system(s, a, b);
  w_.field(b[0] ? kNowArea : cui::Rect{kNowArea.x, kNowArea.y, kNow.w - 20, kNowArea.h}, a, run ? kCyan : kMuted);
  w_.field(b[0] ? kNowSlot : cui::Rect{kNowSlot.x + kNowSlot.w, kNowSlot.y, 0, 0}, b, kCyan);
  const Parties parties = live_parties(s);
  const uint16_t party = parties.known ? kWhite : kMuted;
  w_.fact(kNowSource, "SRC", parties.source, party, 34);
  w_.fact(kNowDest, parties.group ? "TG" : "DEST", parties.destination, party, 42);
  // A suggestion from a directory, never over-air evidence: only for the tuned frequency, in this epoch.
  uint32_t hz = s.follow_active ? s.follow_frequency_hz : s.has_frequency ? s.frequency_hz : 0;
  const bool hint = d.directory_valid && d.directory_epoch == d.epoch && hz && d.directory_hz == hz && d.directory_source[0];
  const bool mine = hint && std::strcmp(d.directory_source, "YOUR PICK") == 0;
  w_.field(kNowHintTitle, mine ? "SYSTEM (YOUR PICK)" : hint ? "LIKELY SYSTEM (DIRECTORY)" : "REPEATER UNKNOWN",
           mine ? kCyan : kAmber, kSmall);
  if (mine) put(a, "%.35s", d.directory_hint);
  else if (hint) put(a, "%.35s [%.23s]", d.directory_hint, d.directory_source);
  else a[0] = '\0';
  w_.field(kNowHint, a, kMuted, kSmall);
  w_.field(kNowPhase, live_monitor::phase(s),
           s.voice.available && s.voice.phase == VoicePhase::decoding ? kGreen : kCyan,
           std::strlen(live_monitor::phase(s)) > 22 ? kSmall : kBody);
  w_.field(kNowState, mode.state, mode.color, kSmall, middle_right);
  w_.background(kBg);
  if (state_.popup != 0) return live_popup(s);

  // DECODER STATUS: passive lights for the protocol the receiver verified, never selectors.
  static constexpr Protocol kProtocols[7] = {Protocol::dmr, Protocol::nxdn48, Protocol::nxdn96, Protocol::p25_phase1,
                                             Protocol::p25_phase2, Protocol::dstar, Protocol::ysf};
  static constexpr const char* kNames[7] = {"DMR", "N48", "N96", "P25 I", "P25 II", "D-STAR", "YSF"};
  for (int i = 0; i < 7; ++i) {
    const bool on = run && integrity && s.protocol == kProtocols[i];
    if (!w_.changed(Signature().add(i).add(on))) continue;
    const cui::Rect r = cell(kChips, i, 7);
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 4, on ? kSelected : kPanel);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 4, on ? kGreen : kEdge);
    cui::text(kNames[i], r.cx(), r.cy(), on ? kGreen : kMuted, kSmall);
  }
  if (pages_.live_numbers) {
    live_numbers(s);
  } else {
    if (graphs_.shown())
      put(a, "CENTER %lu.%06lu   SPAN %lu Hz", ul(graphs_.center() / 1000000u), ul(graphs_.center() % 1000000u), ul(graphs_.span()));
    else put(a, "RF LEVEL (SPECTRUM DATA UNAVAILABLE)");
    w_.field(kMidCaption, a, kCyan, kSmall);
    w_.field(kMidHint, "TAP: NUMBERS", kMuted, kSmall, middle_right);
  }

  if (s.follow_active) w_.button(kLiveHold, "UNFOLLOW", true, true, kSmall);
  else w_.button(kLiveHold, s.scan_on_hold ? "RELEASE" : "HOLD", live_monitor::hold_ok(s), s.scan_on_hold, kSmall);
  w_.button(kLiveSkip, "SKIP", live_monitor::skip_ok(s), false, kSmall);
  w_.button(kLiveRecord, s.save_speech ? "REC ON" : "REC OFF", live_monitor::record_ok(s), s.save_speech, kSmall);
  w_.button(kLiveAudio, "AUDIO", true, false, kSmall);
  w_.button(kLiveFilter, "FILTER", true, false, kSmall);
  w_.button(kLiveTune, "TUNE", true, false, kSmall);
  w_.button(kLiveOptions, "OPTIONS", true, false, kSmall);
}

void SurfaceCompact::live_numbers(const Snapshot& s) {
  const live_monitor::PlotData& d = plot_ ? *plot_ : no_plot();
  const bool run = live_monitor::running(s), fresh = d.metric_epoch == d.epoch && live_monitor::fresh(d.now_ms, d.metric_ms);
  w_.field(kMidCaption, "SIGNAL DIAGNOSTICS", kCyan, kSmall);
  w_.field(kMidHint, "TAP: GRAPHS", kMuted, kSmall, middle_right);
  const auto metric = [&](int line, const char* name, live_monitor::Metric m, const char* unit, bool valid) {
    char value[32] = "--";
    if (valid && m.valid) live_monitor::fmt(value, sizeof(value), m.tenths, unit);
    w_.fact(diag_line(line), name, value, valid && m.valid ? kWhite : kMuted, 76);
  };
  if (!(fresh && d.rssi.valid) && s.relative_level_valid && run) metric(0, "RF REL", {true, s.relative_level_tenths_db}, "dB", true);
  else metric(0, "RSSI", d.rssi, "dBm", fresh);
  metric(1, "SNR", d.snr, "dB", fresh);
  metric(2, "BER", d.ber, "%", fresh);
  const bool verified_mode = run && s.evidence >= Evidence::integrity_valid;
  w_.fact(diag_line(3), "MOD", verified_mode ? live_monitor::mod(s.protocol) : "--", verified_mode ? kGreen : kMuted, 76);
  metric(4, "DEV", d.dev, "Hz", fresh);
  Text t;
  if (s.diagnostics_valid) put(t, "%lu", ul(s.crc_failures));
  else put(t, "--");
  w_.fact(diag_line(5), "CRC FAIL", t, kMuted, 76);
}

void SurfaceCompact::live_popup(const Snapshot& s) {
  using live_monitor::Popup;
  const Popup open = static_cast<Popup>(state_.popup);
  Text t;
  if (w_.changed(Signature().add("popup"))) panel(kPopup);
  w_.background(kPanel);
  w_.field(kPopupTitle, live_monitor::popup_name(open), kCyan);
  const auto note = [&](int line, const char* value, uint16_t colour = kMuted) { w_.field(popup_note(line), value, colour, kSmall); };
  switch (open) {
    case Popup::audio:
      for (int i = 0; i < 4; ++i)
        w_.button(cell(popup_row(0), i, 4), kListenNames[i], s.voice.available,
                  s.voice.available && static_cast<int>(s.voice.listen) == i);
      note(0, "AUTO plays whichever time slot is talking.");
      note(1, "SLOT 1 or SLOT 2 locks to one. MUTE is silent.");
      note(2, "Volume: the speaker icon at the top.");
      note(4, s.voice.available ? "" : "Voice audio is not running.", kAmber);
      break;
    case Popup::filter:
      put(t, "MONITOR FILTER: %s", monitor_filter_name(s));
      w_.button(popup_row(0), t, s.can_scan);
      note(0, "Chooses which systems the MONITOR scan visits.");
      note(1, "All decoders keep listening; this only picks channels.");
      note(2, "Tap to step ALL, DMR, NXDN48, NXDN96. START it on SCAN.");
      break;
    case Popup::tune: {
      const bool scanning = scan_is_running(s);
      w_.button(cell(popup_row(0), 0, 2), "< PLAN", action_state(ActionKind::plan_prev, s, state_).enabled);
      w_.button(cell(popup_row(0), 1, 2), "PLAN >", action_state(ActionKind::plan_next, s, state_).enabled);
      w_.button(popup_row(1), scanning ? "STOP SCAN" : "START SCAN", action_state(ActionKind::scan, s, state_).enabled, scanning);
      put(t, "PLAN: %.40s", s.scan.plan_name[0] ? s.scan.plan_name : "-");
      note(3, t, kWhite);
      note(4, "Plans change only while the scan is stopped.");
      break;
    }
    case Popup::options:
      if (!s.can_save_speech) put(t, "LOG DATA: N/A");
      else if (s.save_log) put(t, "LOG DATA: ON (%lu)", ul(s.log_lines));
      else put(t, "LOG DATA: OFF");
      w_.button(popup_row(0), t, s.can_save_speech, s.save_log);
      w_.button(popup_row(1), "DETAILED LIVE SCREEN", true);
      note(3, "LOG DATA saves every verified event to the SD card.");
      note(4, "DETAILED: voice engine counters. Back in SETUP > DENSITY.");
      break;
    default: break;
  }
  w_.button(kPopupClose, "CLOSE", true);
}

// ---- LIVE in the analysis density: every field in words, and the voice engine ----
void SurfaceCompact::analysis_page(const Snapshot& s) {
  const bool trusted = trusted_identity(s);
  int at = 0;
  const auto show = [&](const Fact& f) { w_.stacked(fact_cell(at++), f.key, f.value, f.colour); };
  if (callsign_protocol(s.protocol) && trusted && (s.protocol == Protocol::ysf || s.dstar_header_valid)) {
    const bool ysf = s.protocol == Protocol::ysf;
    const char* from = ysf ? s.ysf_source : s.dstar_my;
    const char* to = ysf ? s.ysf_destination : s.dstar_ur;
    show(verified("SOURCE", from[0] != '\0', "%s", from));
    show(verified("DESTINATION", to[0] != '\0', "%s", to));
  } else {
    show(verified("SOURCE", trusted && s.has_source, "%lu", ul(s.source_id)));
    const bool known = trusted && s.has_destination;
    show(verified(!known ? "DEST / TG" : s.group_call ? "TALKGROUP" : "DESTINATION", known, s.destination_label[0] ? "%lu %.31s" : "%lu%s",
                  ul(s.destination_id), s.destination_label));
  }
  Fact f{"CALL TYPE", {}, kWhite};
  put(f.value, "%s", !trusted || !s.has_destination || callsign_protocol(s.protocol) ? "UNKNOWN" : s.group_call ? "GROUP" : "PRIVATE");
  show(f);
  f = {"PROTOCOL", {}, kWhite};
  put(f.value, "%s", protocol_name(s.protocol));
  show(f);
  f = {"VOICE", {}, phase_colour(s.voice.phase)};
  put(f.value, "%s", voice_phase_name(s.voice.phase));
  show(f);
  f = {"ENC", {}, !s.encryption_known ? kAmber : s.is_encrypted ? kRed : kGreen};
  put(f.value, "%s", !s.encryption_known ? "UNKNOWN" : s.is_encrypted ? "ENCRYPTED" : "CLEAR FLAG");
  show(f);
  f = {"IDENTITY GATE", {}, trusted ? kGreen : kAmber};
  put(f.value, "%s", trusted ? "PASSED" : "NOT MET");
  show(f);
  f = {"RECEIVER", {}, s.receiver == Receiver::error ? kRed : kWhite};
  put(f.value, "%s", receiver_name(s.receiver));
  show(f);
  Fact fields[4];
  const int n = protocol_facts(s, fields);
  for (int i = 0; i < 4; ++i) show(i < n ? fields[i] : Fact{"", {}, kMuted});

  const VoiceAudioView& v = s.voice;
  Text t;
  w_.field(kVoicePhase, voice_phase_name(v.phase), phase_colour(v.phase));
  if (w_.changed(Signature().add("level").add(v.level)))
    for (int i = 0; i < 8; ++i) cui::clear(cell(kVoiceMeter, i, 8, 4), i < v.level ? (i < 6 ? kGreen : kAmber) : kEdge);
  if (v.active_slot && v.phase != VoicePhase::protected_voice && v.source_id)
    put(t, "SLOT %u  %lu>%lu  %s", v.active_slot, ul(v.source_id), ul(v.destination_id), v.group_call ? "GROUP" : "PRIVATE");
  else if (v.privacy_ts1 == 2 || v.privacy_ts2 == 2) put(t, "AUDIO WITHHELD - NO DECODE");
  else put(t, "%s  SLOT1 %s  SLOT2 %s", listen_mode_name(v.listen), v.privacy_ts1 == 1 ? "CLEAR" : "-", v.privacy_ts2 == 1 ? "CLEAR" : "-");
  w_.field(kVoiceCall, t, kMuted, kSmall);
  put(t, "SP %lu  SIL %lu  ERR %lu  BUF %ums", ul(v.speech_frames), ul(v.silence_frames), ul(v.error_frames), v.buffered_ms);
  w_.field(kVoiceCounters, t, kMuted, kSmall);
  for (int i = 0; i < 4; ++i)
    w_.button(cell(kListenRow, i, 4), kListenNames[i], v.available, static_cast<int>(v.listen) == i);
}

Action SurfaceCompact::touch_live(int x, int y, const Snapshot& s) {
  using live_monitor::Popup;
  if (!live_monitor_shown()) {
    const int mode = cell_at(kListenRow, 4, x, y);
    return mode >= 0 && s.voice.available ? Action{ActionKind::set_listen, static_cast<uint8_t>(mode)} : Action{};
  }
  const auto when = [](bool enabled, ActionKind kind, uint8_t value = 0) { return enabled ? Action{kind, value} : Action{}; };
  if (state_.popup != 0) {
    if (kPopupClose.contains(x, y)) return {ActionKind::toggle_popup, 0};
    const bool first = popup_row(0).contains(x, y), second = popup_row(1).contains(x, y);
    switch (static_cast<Popup>(state_.popup)) {
      case Popup::audio:
        if (const int mode = cell_at(popup_row(0), 4, x, y); mode >= 0)
          return when(s.voice.available, ActionKind::set_listen, static_cast<uint8_t>(mode));
        break;
      case Popup::filter:
        if (first) return when(s.can_scan, ActionKind::monitor_filter);
        break;
      case Popup::tune: {
        const int step = cell_at(popup_row(0), 2, x, y);
        const ActionKind kind = step == 0 ? ActionKind::plan_prev : step == 1 ? ActionKind::plan_next : ActionKind::scan;
        if (step >= 0 || second) return when(action_state(kind, s, state_).enabled, kind);
        break;
      }
      case Popup::options:
        if (first) return when(s.can_save_speech, ActionKind::toggle_log_data);
        if (second) return {ActionKind::toggle_density};
        break;
      default: break;
    }
    return {};
  }
  if (kLiveHold.contains(x, y))
    return s.follow_active ? Action{ActionKind::follow_stop} : when(live_monitor::hold_ok(s), ActionKind::toggle_hold);
  if (kLiveSkip.contains(x, y)) return when(live_monitor::skip_ok(s), ActionKind::skip_frequency);
  if (kLiveRecord.contains(x, y)) return when(live_monitor::record_ok(s), ActionKind::toggle_save_speech);
  const struct { cui::Rect r; Popup popup; } launchers[] = {
      {kLiveAudio, Popup::audio}, {kLiveFilter, Popup::filter}, {kLiveTune, Popup::tune}, {kLiveOptions, Popup::options}};
  for (const auto& l : launchers)
    if (l.r.contains(x, y)) return {ActionKind::toggle_popup, static_cast<uint8_t>(l.popup)};
  if (kMid.contains(x, y)) pages_.live_numbers = !pages_.live_numbers;
  return {};
}

// ---- SIGNAL ----
void SurfaceCompact::signal_page(const Snapshot& s) {
  Text t;
  if (graphs_.shown())
    put(t, "TUNER %.4f  SPAN %lu kHz  RBW %lu Hz  CH %.4f", graphs_.center() / 1e6, ul(graphs_.span() / 1000u), ul(graphs_.rbw()),
        graphs_.channel() / 1e6);
  else t[0] = '\0';
  w_.field(kSigHeader, t, kMuted, kSmall);
  if (w_.changed(Signature().add("axis")))
    for (int db = -80; db <= -20; db += 20) {
      char value[8];
      std::snprintf(value, sizeof(value), "%d", db);
      const int line = kSigTrace.y + Graphs::level_y(db * 10, kSigTrace.h);
      cui::text(value, kSigAxis.x + 26, std::max(line, kSigAxis.y + 6), kMuted, kSmall, middle_right);
    }
  if (w_.changed(Signature().add(graphs_.shown()).add(graphs_.center()).add(graphs_.span()))) {
    cui::clear(kSigLabels);
    for (int i = 0; graphs_.shown() && i < 5; ++i) {
      char value[16];
      const double hz = graphs_.center() + graphs_.span() * (i / 4.0 - 0.5);
      std::snprintf(value, sizeof(value), "%.3f", hz / 1e6);
      const int x = kSigTrace.x + i * (kSigTrace.w - 1) / 4;
      cui::text(value, i == 4 ? kSigTrace.x + kSigTrace.w : x, kSigLabels.cy(), kMuted, kSmall,
                i == 0 ? middle_left : i == 4 ? middle_right : middle_center);
    }
  }
  if (pages_.signal_numbers) return signal_numbers(s);
  static constexpr const char* kTitles[3] = {"LEVEL (LIVE)", "SYMBOLS", "I / Q SCOPE"};
  static constexpr const char* kNotes[3] = {"last 6 s", "TAP: NUMBERS", "+-1.0  240 kS/s"};
  for (int i = 0; i < 3; ++i) {
    if (!w_.changed(Signature().add("small").add(i))) continue;
    const cui::Rect r = small_card(i);
    panel(r);
    cui::text(kTitles[i], r.x + 6, r.y + 10, kCyan, kSmall, middle_left);
    cui::text(kNotes[i], r.x + 6, r.y + r.h - 9, kMuted, kSmall, middle_left);
  }
}

void SurfaceCompact::signal_numbers(const Snapshot& s) {
  const live_monitor::PlotData& d = plot_ ? *plot_ : no_plot();
  const bool run = live_monitor::running(s), spectrum = live_monitor::spectrum_ok(d) && d.channel_hz != 0;
  const Protocol protocol = s.protocol == Protocol::unknown ? Protocol::dmr : s.protocol;
  char t[48];
  const auto row = [&](int column, int line, const char* key, const char* value, uint16_t colour) {
    w_.fact(number_line(column, line + 1), key, value, colour, 124, kSmall);
  };
  const auto tenths = [&](int column, int line, const char* key, bool valid, int value, const char* unit) {
    if (valid) signal_view::db(t, sizeof(t), value, unit);
    else std::snprintf(t, sizeof(t), "--");
    row(column, line, key, t, valid ? kWhite : kMuted);
  };
  w_.field(number_line(0, 0), "SIGNAL SUMMARY (TAP: PLOTS)", kCyan, kSmall);
  const signal_view::Channel c = signal_view::measure(d, protocol, spectrum);
  tenths(0, 0, "LEVEL", s.relative_level_valid && run, s.relative_level_tenths_db, "REL dB");
  tenths(0, 1, "PEAK", c.valid, c.peak_tenths, "dBFS");
  tenths(0, 2, "AVERAGE", c.valid, c.mean_tenths, "dBFS");
  tenths(0, 3, "NOISE FLOOR", spectrum, d.noise_tenths, "dBFS");
  tenths(0, 4, "CHANNEL SNR", c.valid, c.snr_tenths, "dB");
  std::snprintf(t, sizeof(t), "%.2f kHz", signal_view::channel_width_hz(protocol) / 1000.0);
  row(0, 5, "CHANNEL BW", run ? t : "--", run ? kWhite : kMuted);
  const bool offset = c.valid && c.offset_valid;
  if (d.cfo.valid) std::snprintf(t, sizeof(t), "%+d Hz DEC", static_cast<int>(d.cfo.tenths / 10));
  else if (offset) std::snprintf(t, sizeof(t), "%+d Hz SPEC", c.offset_hz);
  else std::snprintf(t, sizeof(t), "--");
  row(0, 6, "FREQ OFFSET", t, d.cfo.valid || offset ? kWhite : kMuted);
  row(0, 7, "SAMPLE RATE", spectrum ? "240 kS/s" : "--", spectrum ? kWhite : kMuted);

  w_.field(number_line(1, 0), "DECODER / IQ DIAGNOSTICS", kCyan, kSmall);
  const auto count = [&](int line, const char* key, uint32_t value) {
    std::snprintf(t, sizeof(t), s.diagnostics_valid ? "%lu" : "--", ul(value));
    row(1, line, key, t, s.diagnostics_valid ? kWhite : kMuted);
  };
  count(0, "SYNC EVENTS", s.sync_count);
  count(1, "INTEGRITY", s.integrity_frames);
  count(2, "FEC CORRECTED", s.fec_corrected);
  count(3, "CRC FAILURES", s.crc_failures);
  std::snprintf(t, sizeof(t), "%lu", ul(s.iq_drops));
  row(1, 4, "IQ GAPS", t, s.iq_drops ? kAmber : kGreen);
  const bool fresh = d.metric_epoch == d.epoch && live_monitor::fresh(d.now_ms, d.metric_ms);
  if (is_p25(s.protocol) && d.p25_valid) {
    std::snprintf(t, sizeof(t), "%s %u.%u %%", d.p25_cqpsk ? "CQPSK" : "C4FM", d.p25_lock_permille / 10, d.p25_lock_permille % 10);
    row(1, 5, "P25 LOCK", t, d.p25_sync ? kGreen : kAmber);
    std::snprintf(t, sizeof(t), "%lu / %lu", ul(d.p25_tsbk_good), ul(d.p25_tsbk_failed));
    row(1, 6, "TSBK OK / BAD", t, d.p25_tsbk_good && d.p25_tsbk_failed * 20u > d.p25_tsbk_good ? kAmber : kWhite);
  } else {
    if (is_nxdn(s.protocol) && s.nxdn.cac_metrics_valid) {
      std::snprintf(t, sizeof(t), "%lu", ul(s.nxdn.cac_crc_valid));
      row(1, 5, "CAC CRC OK", t, kGreen);
    } else {
      tenths(1, 5, "SLICER SNR", fresh && d.snr.valid, d.snr.tenths, "dB");
    }
    tenths(1, 6, "BER PRE-FEC", fresh && d.ber.valid, d.ber.tenths, "%");
  }
  std::snprintf(t, sizeof(t), "%u.%u %%", d.clip_permille / 10, d.clip_permille % 10);
  row(1, 7, "CLIPPING", spectrum ? t : "--", !spectrum ? kMuted : d.clip_permille > 5 ? kAmber : kWhite);
}

// The moving pictures of LIVE and SIGNAL. `force` after the page was painted anew.
void SurfaceCompact::draw_graphs(const Snapshot& s, bool force) {
  if (!plot_ || state_.info_open || state_.match_open) return;
  const live_monitor::PlotData& d = *plot_;
  const uint32_t now = millis();
  if (live_monitor_shown()) {
    graphs_.feed(s, d);
    if (state_.popup != 0) return;
    if (pages_.live_numbers) {
      if (graphs_.small_due(s, d, now, force)) graphs_.symbols(s, d, kLiveSymbols);
    } else if (graphs_.spectrum_due(now, force)) {
      graphs_.live_spectrum(s, kLiveTrace, kLiveWaterfall);
      graphs_.note_cost(millis() - now);
    }
  } else if (view() == View::signal) {
    graphs_.feed(s, d);
    if (graphs_.spectrum_due(now, force)) {
      graphs_.signal_spectrum(s, kSigTrace, kSigWaterfall);
      graphs_.note_cost(millis() - now);
    }
    if (pages_.signal_numbers || !graphs_.small_due(s, d, now, force)) return;
    graphs_.level(s, small_plot(0));
    if (graphs_.held() && !force) return;       // through a retune the symbols and the scope keep their last picture
    graphs_.symbols(s, d, small_plot(1));
    graphs_.iq(d, small_plot(2));
  }
}

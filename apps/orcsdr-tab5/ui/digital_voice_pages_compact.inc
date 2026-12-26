// SCAN, DISCOVER, LAST HEARD, SYSTEMS and SETUP of the 480x480 Digital Voice dashboard. Included by digital_voice_compact.cpp.

namespace {

bool scan_active(const Snapshot& s) {
  return s.scan.phase == ScanPhase::settling || s.scan.phase == ScanPhase::scanning || s.scan.phase == ScanPhase::holding ||
         s.scan.phase == ScanPhase::paused;
}
bool discover_first(const Snapshot& s) { return s.db_available && s.db_systems == 0 && !scan_active(s) && !s.discover_running; }
uint16_t stage_colour(ScanStage stage) {
  switch (stage) {
    case ScanStage::ready: return kWhite;
    case ScanStage::scanning: case ScanStage::hold: return kCyan;
    case ScanStage::candidate: case ScanStage::sync: case ScanStage::paused: return kAmber;
    case ScanStage::integrity: case ScanStage::identity: return kGreen;
    case ScanStage::error: return kRed;
    default: return kMuted;
  }
}
const char* short_evidence(Evidence e) {
  switch (e) {
    case Evidence::energy: return "ENERGY";
    case Evidence::candidate: return "CANDIDATE";
    case Evidence::sync: return "SYNC";
    case Evidence::integrity_valid: return "INTEGRITY";
    case Evidence::identity_valid: return "IDENTITY";
    default: return "NONE";
  }
}
uint16_t evidence_colour(Evidence e) {
  return e == Evidence::identity_valid ? kGreen : e == Evidence::integrity_valid ? kCyan : e == Evidence::none ? kMuted : kAmber;
}
unsigned hit_count(const Snapshot& s) { return std::min<unsigned>(s.scan_hit_count, kScanHits); }
bool recorded_here(const Snapshot& s) {
  const bool scanner = s.scan.current_frequency_valid && (scan_active(s) || !s.has_frequency);
  const uint32_t hz = scanner ? s.scan.current_frequency_hz : s.frequency_hz;
  for (unsigned i = 0; i < hit_count(s); ++i)
    if (s.scan_hits[i].has_frequency && s.scan_hits[i].frequency_hz == hz && s.scan_hits[i].evidence >= Evidence::integrity_valid)
      return true;
  return false;
}
// Why START or SAVE is off, in one line; empty when there is nothing to explain.
void off_reason(const Snapshot& s, const UiState& u, Text& out) {
  out[0] = '\0';
  const ActionState start = action_state(ActionKind::scan, s, u), save = action_state(ActionKind::save_channel, s, u);
  if (!start.enabled) put(out, "START: %s", disabled_text(start.reason));
  else if (!save.enabled && s.scan_hit_count && !(scan_active(s) && save.reason == Disabled::no_storage))
    put(out, "SAVE: %s", disabled_text(save.reason));
}
const char* plan_blurb(const char* name) {
  if (std::strncmp(name, "MONITOR", 7) == 0) return "Visits the systems DISCOVERY already found.";
  if (std::strncmp(name, "SAVED LIST", 10) == 0) return "Visits the channels you saved.";
  return "Sweeps every channel in this range. Slow, finds new systems.";
}
bool can_save_found(const Snapshot& s) { return !s.discover_running && s.discover_found > 0 && s.can_save_channel; }
constexpr uint16_t kAllBands = static_cast<uint16_t>((1u << dv::kBandPresetCount) - 1u);

// "a  b  c" of up to kTopIds IDs, after their count.
void id_list(Text& out, unsigned count, const uint32_t* ids, unsigned n) {
  put(out, "%u", count);
  for (unsigned i = 0; i < n && i < kTopIds; ++i) {
    char one[16];
    std::snprintf(one, sizeof(one), "%s%lu", i ? "  " : "    ", ul(ids[i]));
    std::strncat(out, one, sizeof(out) - std::strlen(out) - 1);
  }
}
// A list row: its background, then two lines of text by the caller.
void row_box(const cui::Rect& r, bool selected) {
  cui::clear(r);
  M5.Display.fillRoundRect(r.x, r.y + 1, r.w, r.h - 2, 5, selected ? kSelected : kPanel);
}

}  // namespace

// ---- SCAN ----
void SurfaceCompact::scan_page(const Snapshot& s) {
  const live_common::ModeInfo mode = live_common::scan_mode_info(s);
  w_.field(kScanMode, mode.name, mode.color);
  w_.field(kScanState, mode.state, kWhite, kBody, middle_right);
  const char* stage = scan_stage_name(s.scan.stage);
  w_.field(kScanStage, stage, stage_colour(s.scan.stage), std::strlen(stage) > 19 ? kSmall : kBody);
  w_.field(kScanReceiver, receiver_name(s.receiver), s.receiver == Receiver::error ? kRed : kMuted, kSmall, middle_right);
  Text t;
  switch (scan_body(s)) {
    case ScanBody::picker: picker(s); break;
    case ScanBody::signals: signals(s); break;
    case ScanBody::detail: signal_detail(s); break;
    default: {
      if (s.scan.mode == ScanMode::unavailable) put(t, "NO SCAN PLAN");
      else if (discover_first(s)) put(t, "DISCOVER FIRST: NO SYSTEMS FOUND YET");
      else if (s.scan.channel_index && s.scan.planned) put(t, "CHANNEL %u OF %u", s.scan.channel_index, s.scan.planned);
      else put(t, "%u %s IN THE PLAN", s.scan.planned, s.scan.planned == 1 ? "CHANNEL" : "CHANNELS");
      w_.field(kPlan, t, discover_first(s) ? kAmber : kMuted, kSmall);
      const unsigned pass = s.scan.est_pass_seconds;                 // an estimate, labelled as one
      if (pass) put(t, "PASS ~%u:%02u", pass / 60, pass % 60);
      else t[0] = '\0';
      w_.field(kPass, t, kMuted, kSmall, middle_right);
      w_.bar(kBar, s.scan.progress_valid ? s.scan.channel_index : 0, s.scan.planned);
      static constexpr const char* kNames[4] = {"VERIFIED", "SYNC", "NEW", "PASSES"};
      static constexpr uint16_t kColours[4] = {kGreen, kAmber, kCyan, kWhite};
      const unsigned values[4] = {s.scan.validated, s.scan.candidates, s.scan.new_this_session, s.scan.passes};
      for (int i = 0; i < 4; ++i) {
        put(t, "%u", values[i]);
        w_.fact(count_cell(i), kNames[i], t, values[i] ? kColours[i] : kMuted, i == 0 ? 72 : i == 3 ? 64 : 44);
      }
      static constexpr const char* kSteps[5] = {"CANDIDATE", "SYNC", "INTEGRITY", "IDENTITY", "RECORDED"};
      static constexpr uint16_t kStepColours[5] = {kAmber, kAmber, kCyan, kGreen, kGreen};
      const Evidence level =
          s.scan.stage == ScanStage::unavailable || s.scan.stage == ScanStage::ready ? Evidence::none : s.evidence;
      const bool reached[5] = {level >= Evidence::candidate, level >= Evidence::sync, level >= Evidence::integrity_valid,
                               level >= Evidence::identity_valid, recorded_here(s)};
      for (int i = 0; i < 5; ++i) {
        if (!w_.changed(Signature().add("step").add(reached[i]))) continue;
        const cui::Rect r = cell(kLadder, i, 5);
        M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 5, reached[i] ? kSelected : kPanel);
        M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 5, reached[i] ? kStepColours[i] : kEdge);
        cui::text(kSteps[i], r.cx(), r.cy(), reached[i] ? kStepColours[i] : kMuted, kSmall);
      }
      off_reason(s, state_, t);
      Signature trace;
      trace.add(s.rf_trace_on && scan_is_running(s)).add(t);
      for (const auto v : s.follow_trace) trace.add(v);
      if (w_.changed(trace)) graphs_.scan_strip(s, kScanTrace, t);
      break;
    }
  }
  const auto on = [&](ActionKind kind) { return action_state(kind, s, state_).enabled; };
  w_.button(kStart, scan_active(s) || s.discover_running ? "STOP SCAN" : "START SCAN", on(ActionKind::scan));
  w_.button(kHold, s.scan_on_hold ? "RESUME" : "HOLD", on(ActionKind::toggle_hold), s.scan_on_hold);
  w_.button(kSkip, "SKIP", on(ActionKind::skip_frequency));
  w_.button(scan_button(0), "SAVE", on(ActionKind::save_channel));
  w_.button(scan_button(1), "TYPE", true, scan_body(s) == ScanBody::picker);
  w_.button(scan_button(2), "DISCOVER", true, discover_first(s));      // highlighted until a discovery has found something
  put(t, "SIGNALS %u", hit_count(s));
  w_.button(scan_button(3), t, true, scan_body(s) == ScanBody::signals || scan_body(s) == ScanBody::detail);
}

void SurfaceCompact::picker(const Snapshot& s) {
  const bool none = s.scan.mode == ScanMode::unavailable;
  const ActionState previous = action_state(ActionKind::plan_prev, s, state_), next = action_state(ActionKind::plan_next, s, state_);
  Text t, why;
  const auto half = [](int i, int side) {
    const cui::Rect r = picker_line(i);
    return cui::Rect{side ? r.x + 280 : r.x, r.y, side ? r.w - 280 : 276, r.h};
  };
  w_.field(half(0, 0), "SELECT SCAN TYPE", kCyan);
  if (none) t[0] = '\0';
  else if (s.scan.plan_options > 1) put(t, "TYPE %u OF %u", s.scan.plan_option + 1u, s.scan.plan_options);
  else put(t, "ONE TYPE");
  w_.field(half(0, 1), t, kMuted, kBody, middle_right);
  w_.field(picker_line(1), none ? "NO SCAN TYPE SELECTED" : s.scan.plan_name[0] ? s.scan.plan_name : "-", none ? kMuted : kWhite);
  if (none) put(t, "Nothing to scan yet: the saved list is");
  else put(t, "%s  %u %s", scan_mode_name(s.scan.mode), s.scan.planned, s.scan.planned == 1 ? "CHANNEL" : "CHANNELS");
  w_.field(picker_line(2), t, none ? kMuted : kCyan);
  const unsigned pass = s.scan.est_pass_seconds;
  if (none) put(t, "empty or the receiver is not ready.");
  else if (pass) put(t, "ONE PASS ABOUT %u:%02u", pass / 60, pass % 60);
  else t[0] = '\0';
  w_.field(picker_line(3), t, kMuted);
  w_.field(picker_line(4), none ? "Pick a type with PREV and NEXT." : plan_blurb(s.scan.plan_name), kMuted, none ? kBody : kSmall);
  off_reason(s, state_, why);
  const bool stuck = !previous.enabled && !next.enabled;
  if (why[0] || stuck) put(t, "%.40s%s%s", why, why[0] && stuck ? "   " : "", stuck ? disabled_text(next.reason) : "");
  else put(t, "Pick a type, then START SCAN.");
  w_.field(picker_line(5), t, why[0] || stuck ? kAmber : kMuted, kSmall);
  w_.button(cell(kPickerRow, 0, 3), "< PREV", previous.enabled);
  w_.button(cell(kPickerRow, 1, 3), "NEXT >", next.enabled);
  w_.button(cell(kPickerRow, 2, 3), "DONE", true);
}

void SurfaceCompact::signals(const Snapshot& s) {
  const int count = static_cast<int>(hit_count(s));
  for (int i = 0; i < kListRows; ++i) {
    const cui::Rect r = hit_row(i);
    if (i >= count) {
      const char* note = i == 0 ? "NOTHING DISCOVERED YET" : i == kListRows - 1 ? "Candidates are never identities." : "";
      w_.field(r, note, kMuted);
      continue;
    }
    const ScanHit& h = s.scan_hits[i];
    const bool selected = state_.selected_scan_hit == i;
    char area[16], f[32];
    Text line;
    area_text(area, h.protocol, h.colour_code, h.colour_code_valid, h.ran, h.ran_valid);
    if (h.has_frequency) mhz6(f, h.frequency_hz);
    else std::snprintf(f, sizeof(f), "FREQUENCY UNKNOWN");
    if (h.seen_count > 1) put(line, "%s   x%u   %s", f, h.seen_count, h.last_time);
    else put(line, "%s   %s", f, h.last_time);
    const char* tag = h.saved ? "SAVED" : h.is_new ? "NEW" : "";
    if (!w_.changed(Signature().add(i).add(protocol_name(h.protocol)).add(area).add(line).add(tag)
                        .add(static_cast<uint8_t>(h.evidence)).add(selected)))
      continue;
    row_box(r, selected);
    const uint16_t colour = evidence_colour(h.evidence);
    cui::text_fit(protocol_name(h.protocol), r.x + 8, r.y + 14, 170, colour, kBody);
    cui::text_fit(area, r.x + 178, r.y + 14, 76, kWhite, kBody);
    cui::text_fit(tag, r.x + 256, r.y + 14, 66, h.saved ? kGreen : kCyan, kBody);
    cui::text_fit(short_evidence(h.evidence), r.x + r.w - 8, r.y + 14, 122, colour, kBody, middle_right);
    cui::text_fit(line, r.x + 8, r.y + 33, r.w - 16, kMuted, kSmall);
  }
}

void SurfaceCompact::signal_detail(const Snapshot& s) {
  Text line[6] = {};
  uint16_t colour[6] = {kMuted, kWhite, kWhite, kAmber, kAmber, kMuted};
  if (state_.selected_scan_hit >= hit_count(s)) {
    put(line[0], "TAP A SIGNAL FOR DETAILS");
  } else {
    const ScanHit& h = s.scan_hits[state_.selected_scan_hit];
    const bool identity = h.evidence == Evidence::identity_valid;
    char area[16], f[32];
    area_text(area, h.protocol, h.colour_code, h.colour_code_valid, h.ran, h.ran_valid);
    if (h.has_frequency) mhz6(f, h.frequency_hz);
    else std::snprintf(f, sizeof(f), "FREQUENCY UNKNOWN");
    put(line[0], "%s   %s", evidence_name(h.evidence), h.saved ? "SAVED" : h.is_new ? "NEW" : "");
    colour[0] = evidence_colour(h.evidence);
    put(line[1], "%s   %s", protocol_name(h.protocol), f);
    if (h.protocol == Protocol::dmr) {
      const char* slot = !slot_known(h.timeslot_valid, h.timeslot) ? "TS UNKNOWN" : h.timeslot == 1 ? "TS1" : "TS2";
      put(line[2], "%s   %s", area[0] ? area : "CC UNKNOWN", slot);
      if (identity && h.has_source) put(line[3], "SRC %lu", ul(h.source_id));
      else put(line[3], "SRC UNKNOWN");
      if (identity && h.has_destination)
        put(line[4], "%s %lu   %s", h.group_call ? "TG" : "DST", ul(h.destination_id), h.group_call ? "GROUP" : "PRIVATE");
      else put(line[4], "DST UNKNOWN");
      if (identity && h.has_source) colour[3] = kGreen;
      if (identity && h.has_destination) colour[4] = kGreen;
    } else if (is_nxdn(h.protocol)) {
      put(line[2], "%s", area[0] ? area : "RAN UNKNOWN");
      put(line[3], "%s", h.nxdn_channel_valid && h.evidence >= Evidence::integrity_valid ? nxdn_channel_name(h.nxdn_channel)
                                                                                        : "CHANNEL TYPE UNKNOWN");
      colour[3] = kWhite;
    } else {
      put(line[2], "NO PROTOCOL FIELDS VERIFIED");
      colour[2] = kMuted;
    }
    Text times = {};
    if (h.first_time[0] || h.last_time[0])
      put(times, "FIRST %s  LAST %s   ", h.first_time[0] ? h.first_time : "?", h.last_time[0] ? h.last_time : "?");
    if (h.seen_count) put(line[5], "%.60sOBSERVED %u TIMES", times, h.seen_count);
    else put(line[5], "%s", times);
  }
  for (int i = 0; i < 6; ++i) w_.field(detail_line(i), line[i], colour[i], i == 5 ? kSmall : kBody);
  w_.button(kDetailBack, "BACK TO SIGNALS", true);
}

Action SurfaceCompact::touch_scan(int x, int y, const Snapshot& s) {
  const auto act = [&](ActionKind kind, uint8_t value = 0) {      // a disabled control does nothing; the screen says why
    return action_state(kind, s, state_).enabled ? Action{kind, value} : Action{};
  };
  if (kStart.contains(x, y)) return act(ActionKind::scan);
  if (kHold.contains(x, y)) return act(ActionKind::toggle_hold);
  if (kSkip.contains(x, y)) return act(ActionKind::skip_frequency);
  const ScanBody body = scan_body(s);
  int button = 0;
  while (button < 4 && !scan_button(button).contains(x, y)) ++button;
  switch (button) {
    case 0: return act(ActionKind::save_channel, state_.selected_scan_hit);
    case 1: return {ActionKind::toggle_plan};
    case 2: return {ActionKind::open_discover};
    case 3:
      pages_.scan_signals = body == ScanBody::picker || body == ScanBody::status;
      pages_.scan_detail = false;
      return body == ScanBody::picker ? Action{ActionKind::toggle_plan} : Action{};
    default: break;
  }
  if (body == ScanBody::picker) {
    switch (cell_at(kPickerRow, 3, x, y)) {
      case 0: return act(ActionKind::plan_prev);
      case 1: return act(ActionKind::plan_next);
      case 2: return {ActionKind::toggle_plan};
      default: return {};
    }
  }
  if (body == ScanBody::detail && kDetailBack.contains(x, y)) pages_.scan_detail = false;
  if (body != ScanBody::signals) return {};
  for (int i = 0; i < static_cast<int>(hit_count(s)); ++i)
    if (hit_row(i).contains(x, y)) {
      pages_.scan_detail = true;
      return {ActionKind::select_scan_hit, static_cast<uint8_t>(i)};
    }
  return {};
}

// ---- DISCOVER ----
void SurfaceCompact::band_buttons(const Snapshot& s, bool enabled) {
  for (int i = 0; i < kBandCount; ++i)
    w_.button(band_rect(i), dv::kBandPresets[i].label, enabled, (s.band_mask >> i) & 1u, kSmall);
}

void SurfaceCompact::discover_progress(const Snapshot& s) {
  Text t;
  const bool run = s.discover_running;
  if (!run && state_.discover_pick_mode) {
    w_.field(kProgressTitle, "CHOOSE DISCOVERY MODE", kCyan);
    const unsigned full = s.band_minutes ? s.band_minutes : 1u;
    const unsigned minutes[3] = {std::max(1u, (full + 29u) / 30u), std::max(2u, (full + 9u) / 10u), full};
    static constexpr const char* kModes[3] = {"FAST", "DEEP", "FULL"};
    for (int i = 0; i < 3; ++i) {
      put(t, "%s (~%um)", kModes[i], minutes[i]);
      w_.button(cell(kModeRow, i, 3), t, true);
    }
    w_.field(kModeNote, "FAST: wideband   DEEP: peak+avg 6.25k   FULL: every ch", kMuted, kSmall);
    return;
  }
  const bool survey = run && s.discover_phase == 1, decode = run && s.discover_phase == 2;
  const char* tag = s.discover_mode == 1 ? " (FAST)" : s.discover_mode == 2 ? " (DEEP)" : s.discover_mode == 3 ? " (FULL)" : "";
  put(t, "%s%s", run && s.discover_paused ? "PAUSED" : survey ? "SURVEYING" : decode ? "DECODING" : run ? "DISCOVERING" : "READY",
      run ? tag : "");
  w_.field(kProgressTitle, t, run ? kCyan : kWhite);
  char f[32];
  if (survey && s.survey_center_hz) mhz6(f, s.survey_center_hz);
  else if (run && s.scan.current_frequency_valid) mhz6(f, s.scan.current_frequency_hz);
  else std::snprintf(f, sizeof(f), "%s", run ? "TUNING" : "-");
  put(t, "NOW  %s", f);
  w_.field(kProgressNow, t, kWhite, kTitle);
  w_.bar(kProgressBar, survey ? s.survey_done : run && s.scan.planned ? s.scan.channel_index : 0,
         survey ? s.survey_total : s.scan.planned);
  if (survey)
    put(t, "WINDOW %u / %u   %u.%02u MS/S   PASS %u", s.survey_done, s.survey_total, s.survey_rate_khz / 1000u,
        s.survey_rate_khz % 1000u / 10u, s.survey_passes + 1u);
  else if (decode) put(t, "CH %u / %u OF THE OCCUPIED   PASS %u", s.scan.channel_index, s.scan.planned, s.survey_passes);
  else if (run && s.scan.planned) put(t, "CH %u / %u   PASS %u   PLAIN SWEEP", s.scan.channel_index, s.scan.planned, s.scan.passes);
  else put(t, "%u CH IN THE PICKED BANDS", s.band_channels);
  w_.field(kProgressText, t, run ? kWhite : kMuted, kSmall);
  char signals[16] = "";
  if (survey || decode) std::snprintf(signals, sizeof(signals), "SIG %u  ", static_cast<unsigned>(s.survey_hot));
  put(t, "%sFOUND %u (V:%u C:%u)  CANDIDATES %u  NGH %u", signals, s.discover_found, s.discover_voice, s.discover_ctrl,
      s.discover_candidates, s.discover_neighbors);
  w_.field(kProgressCounts, t, s.discover_found ? kGreen : kMuted, kSmall);
}

void SurfaceCompact::discover_page(const Snapshot& s) {
  const bool run = s.discover_running, picking = !run && state_.discover_pick_mode;
  Text t;
  if (pages_.bands) {
    w_.button(cell(kTopRow, 0, 3), "ALL", !run, (s.band_mask & kAllBands) == kAllBands);
    w_.button(cell(kTopRow, 1, 3), "NONE", !run, s.band_mask == 0);
    w_.button(cell(kTopRow, 2, 3), "DONE", true);
    band_buttons(s, !run);
    put(t, run ? "STOP DISCOVERY TO CHANGE BANDS" : "%u CH IN THE PICKED BANDS", s.band_channels);
    w_.field(kBandsNote, t, run ? kAmber : kMuted);
  } else {
    discover_progress(s);
    unsigned picked = 0;
    for (int i = 0; i < kBandCount; ++i) picked += (s.band_mask >> i) & 1u;
    put(t, "BANDS %u/%d", picked, kBandCount);
    w_.button(kBandsButton, t, true, picked != 0);
    uint16_t colour = kMuted;
    if (s.band_mask == 0) {
      put(t, "NO BANDS PICKED: TAP BANDS");
      colour = kAmber;
    } else if (s.discover_saved || s.discover_skipped) {
      put(t, "SAVED %u TO LIST%s", s.discover_saved, s.discover_skipped ? "   LIST FULL: SOME SKIPPED" : "");
      colour = s.discover_skipped ? kAmber : kGreen;
    } else {
      put(t, "A channel counts as found after 3 sightings");
    }
    w_.wrapped(kResult, t, colour, kBody, 21, 2);
    w_.field(kNewestTitle, "NEWEST SYSTEMS (MHz)", kCyan, kSmall);
    const int count = static_cast<int>(system_count(s));
    for (int i = 0; i < kListRows; ++i) {
      const cui::Rect r = newest_row(i);
      if (i >= count) {
        w_.field(r, i == 0 ? "NO SYSTEMS YET" : "", kMuted);
        continue;
      }
      const ObservedSystem& y = s.observed_systems[i];
      const bool verified = y.evidence >= Evidence::integrity_valid;
      char area[16], f[32], heard[24] = "";
      area_text(area, y.protocol, y.colour_code, y.colour_code_valid, y.ran, y.ran_valid);
      put(t, "%s %s", protocol_name(y.protocol),
          area[0] && verified ? area : y.protocol == Protocol::dmr ? "CC?" : is_nxdn(y.protocol) ? "RAN?" : "");
      if (y.has_frequency) {
        std::snprintf(f, sizeof(f), "%lu.%04lu", ul(y.frequency_hz / 1000000u), ul(y.frequency_hz % 1000000u / 100u));
        std::snprintf(heard, sizeof(heard), "HEARD %lu", ul(y.heard_count));
      } else {
        std::snprintf(f, sizeof(f), "UNKNOWN");
      }
      if (!w_.changed(Signature().add(i).add(t).add(f).add(heard).add(verified))) continue;
      cui::clear(r);
      cui::text_fit(t, r.x, r.cy(), 180, verified ? kGreen : kAmber, kBody);
      cui::text_fit(f, r.x + 184, r.cy(), 98, y.has_frequency ? kWhite : kMuted, kBody);
      cui::text_fit(heard, r.x + r.w, r.cy(), 106, kMuted, kSmall, middle_right);
    }
    w_.button(kNewestUp, "UP", state_.disc_offset > 0);
    w_.button(kNewestDown, "DOWN", static_cast<size_t>(state_.disc_offset) + kObservedSystems < s.db_systems, false, kSmall);
  }
  w_.button(kDiscStart, picking ? "CANCEL" : run ? "STOP DISCOVERY" : "START DISCOVERY", picking || run || s.discover_can_start);
  w_.button(kDiscSave, !run ? "SAVE TO LIST" : s.discover_paused ? "RESUME" : "PAUSE", run || can_save_found(s),
            run && s.discover_paused);
  w_.button(kDiscBack, "BACK", true);
}

Action SurfaceCompact::touch_discover(int x, int y, const Snapshot& s) {
  const bool run = s.discover_running, picking = !run && state_.discover_pick_mode;
  if (kDiscBack.contains(x, y)) {
    if (!pages_.bands) return {ActionKind::close_discover};
    pages_.bands = false;
    return {};
  }
  if (kDiscStart.contains(x, y)) {
    if (picking) return {ActionKind::toggle_discover_picker, 0};
    if (run) return {ActionKind::discover_stop};
    if (!s.discover_can_start) return {};
    pages_.bands = false;                                         // the mode choice is on the main page
    return {ActionKind::toggle_discover_picker, 1};
  }
  if (kDiscSave.contains(x, y)) {
    if (run) return {ActionKind::discover_pause};
    return can_save_found(s) && !picking ? Action{ActionKind::discover_save} : Action{};
  }
  if (pages_.bands) {
    const int top = cell_at(kTopRow, 3, x, y);
    if (top == 2) pages_.bands = false;
    if (run || top == 2) return {};
    if (top >= 0) return {ActionKind::toggle_band, top == 0 ? kBandToggleAll : kBandToggleNone};
    for (int i = 0; i < kBandCount; ++i)
      if (band_rect(i).contains(x, y)) return {ActionKind::toggle_band, static_cast<uint8_t>(i)};
    return {};
  }
  if (kBandsButton.contains(x, y)) pages_.bands = true;
  if (kNewestUp.contains(x, y) && state_.disc_offset > 0) return {ActionKind::page_discover, 0};
  if (kNewestDown.contains(x, y) && static_cast<size_t>(state_.disc_offset) + kObservedSystems < s.db_systems)
    return {ActionKind::page_discover, 1};
  if (const int mode = picking ? cell_at(kModeRow, 3, x, y) : -1; mode >= 0 && s.discover_can_start)
    return {ActionKind::discover_start, static_cast<uint8_t>(mode + 1)};
  return {};
}

// ---- LAST HEARD ----
void SurfaceCompact::heard_page(const Snapshot& s) {
  const int size = static_cast<int>(heard_count(s));
  for (int i = 0; i < kHeardRows; ++i) {
    const cui::Rect r = heard_row(i);
    const int at = state_.history_offset + i;
    if (at >= size) {
      const char* empty = i != 0 || size ? "" : s.last_heard_available ? "NO CONFIRMED VOICE HEARD" : "HISTORY NOT INTEGRATED";
      w_.field(r, empty, s.last_heard_available ? kMuted : kAmber);
      continue;
    }
    const Heard& h = s.history[at];
    const bool identity = h.evidence == Evidence::identity_valid;
    char area[16], slot[8] = "", f[32] = "";
    Text who, line;
    if (identity && h.has_source && h.has_destination) put(who, "%lu > %lu", ul(h.source_id), ul(h.destination_id));
    else if (identity && h.has_source) put(who, "%lu", ul(h.source_id));
    else if (identity && callsign_protocol(h.protocol) && h.label[0]) put(who, "%s", h.label);
    else put(who, "ID UNKNOWN");
    area_text(area, h.protocol, h.colour_code, h.colour_code_valid, h.ran, h.ran_valid);
    if (slot_known(h.timeslot_valid, h.timeslot)) std::snprintf(slot, sizeof(slot), "TS%u", static_cast<unsigned>(h.timeslot));
    if (h.frequency_hz) mhz4(f, h.frequency_hz);
    put(line, "%s   %s %s   %s", h.has_time ? h.time_utc : "TIME ?", area, slot, f);
    const bool selected = at == state_.selected_history;
    if (!w_.changed(Signature().add(i).add(who).add(line).add(protocol_name(h.protocol)).add(identity).add(selected))) continue;
    row_box(r, selected);
    const uint16_t colour = identity ? kGreen : kMuted;
    cui::text_fit(who, r.x + 8, r.y + 14, 264, colour, kBody);
    cui::text_fit(protocol_name(h.protocol), r.x + r.w - 8, r.y + 14, 170, colour, kBody, middle_right);
    cui::text_fit(line, r.x + 8, r.y + 33, r.w - 16, kWhite, kSmall);
  }
  const bool paged = size > kHeardRows;
  Text t;
  put(t, "%d-%d OF %d", size ? state_.history_offset + 1 : 0, std::min(size, state_.history_offset + kHeardRows), size);
  w_.button(cell(kPageRow, 0, 3), "PREV", paged && state_.history_offset > 0);
  w_.field(cell(kPageRow, 1, 3), t, kMuted, kBody, middle_center);
  w_.button(cell(kPageRow, 2, 3), "NEXT", paged && state_.history_offset + kHeardRows < size);
}

void SurfaceCompact::heard_detail(const Snapshot& s) {
  const bool have = state_.selected_history < heard_count(s);
  static constexpr Heard kNone{};
  const Heard& h = have ? s.history[state_.selected_history] : kNone;
  const bool identity = have && h.evidence == Evidence::identity_valid;
  constexpr int dx = 92;
  Text t;
  char f[32] = "";
  if (h.frequency_hz) mhz4(f, h.frequency_hz);
  put(t, "%s   %s", protocol_name(h.protocol), f);
  w_.field(heard_line(0), have ? t : "SELECT AN OBSERVED EVENT", have ? kWhite : kMuted);
  w_.fact(heard_line(1), "ORIGIN", have ? origin_name(h.origin) : "", kAmber, dx);
  if (identity && h.has_source) put(t, "%lu", ul(h.source_id));
  else if (identity && callsign_protocol(h.protocol) && h.label[0]) put(t, "%s", h.label);
  else put(t, "%s", have ? "UNKNOWN" : "");
  w_.fact(heard_line(2), "SOURCE", t, identity && t[0] != 'U' ? kGreen : kAmber, dx);
  const bool to = identity && h.has_destination;
  if (to) put(t, "%lu %s", ul(h.destination_id), h.label);
  else put(t, "%s", have ? "UNKNOWN" : "");
  w_.fact(heard_line(3), "DEST", t, to ? kGreen : kAmber, dx);
  w_.fact(heard_line(4), "EVIDENCE", have ? evidence_name(h.evidence) : "", kWhite, dx);
  char area[16];
  area_text(area, h.protocol, h.colour_code, h.colour_code_valid, h.ran, h.ran_valid);
  if (area[0] && h.evidence >= Evidence::integrity_valid && slot_known(h.timeslot_valid, h.timeslot))
    put(t, "%s  TS%u  %s", area, h.timeslot, !h.has_destination ? "" : h.group_call ? "GROUP" : "PRIVATE");
  else put(t, "%s", h.evidence >= Evidence::integrity_valid ? area : "");
  w_.fact(heard_line(5), !t[0] ? "" : h.protocol == Protocol::dmr ? "COLOUR" : "AREA", t, kGreen, dx);
  if (h.picked[0]) put(t, "MY: %s", h.picked);
  else t[0] = '\0';
  w_.field(heard_line(6), t, kCyan);
  put(t, "%s   No guessed times / aliases / IDs", !have ? "" : h.has_time ? h.time_utc : "TIME ?");
  w_.field(heard_line(7), t, kMuted, kSmall);
  const bool listen = have && can_listen(h);
  if (listen) put(t, "LISTEN %s", f);
  else put(t, "LISTEN");
  w_.button(kHeardListen, t, listen && s.can_follow);
  w_.button(kBack, "BACK TO LAST HEARD", true);
}

Action SurfaceCompact::touch_heard(int x, int y, const Snapshot& s) {
  if (pages_.heard_detail) {
    if (kBack.contains(x, y)) pages_.heard_detail = false;
    const uint8_t at = state_.selected_history;
    if (kHeardListen.contains(x, y) && s.can_follow && at < heard_count(s) && can_listen(s.history[at]))
      return {ActionKind::follow_history, at};
    return {};
  }
  const int size = static_cast<int>(heard_count(s)), button = cell_at(kPageRow, 3, x, y);
  if (button == 0 && size > kHeardRows && state_.history_offset > 0) return {ActionKind::page_history, 0};
  if (button == 2 && state_.history_offset + kHeardRows < size) return {ActionKind::page_history, 1};
  for (int i = 0; i < kHeardRows && state_.history_offset + i < size; ++i)
    if (heard_row(i).contains(x, y)) {
      pages_.heard_detail = true;
      return {ActionKind::selected_history, static_cast<uint8_t>(state_.history_offset + i)};
    }
  return {};
}

// ---- SYSTEMS ----
void SurfaceCompact::system_row(const Snapshot& s, unsigned index, const cui::Rect& r, bool selected) {
  const ObservedSystem& y = s.observed_systems[index];
  const bool verified = y.evidence >= Evidence::integrity_valid;
  char area[16];
  Text net = {}, line;
  uint16_t net_colour = kCyan;
  area_text(area, y.protocol, y.colour_code, y.colour_code_valid, y.ran, y.ran_valid);
  if (!verified) area[0] = '\0';
  if (y.picked[0]) put(net, "MY: %s", y.picked);
  else if (y.has_sys && verified && y.network_sites > 1) put(net, "NET %u (%u SITES)", y.net_id, y.network_sites);
  else if (y.has_sys && verified) put(net, "NET %u S%u", y.net_id, y.site_id);
  else if (y.network_sites > 1 && verified) put(net, "(%u SITES)", y.network_sites);
  else if (y.topology_valid && verified) put(net, "%s", nxdn_topology_name(y.topology));
  else if (!area[0]) put(net, "TYPE UNKNOWN");
  if (!y.picked[0] && (net[0] == 'T' || net[0] == 'C')) net_colour = kMuted;       // a topology or TYPE UNKNOWN, not a network
  const bool voice = y.role_flags & 2u, control = y.role_flags & 1u, data = y.role_flags & 4u;
  const char* role = y.suspected_ghost ? "GHOST?" : voice && control ? "MIXED" : voice ? "VOICE" : control ? "CTRL" : data ? "DATA" : "";
  const uint16_t role_colour = y.suspected_ghost ? kAmber : voice ? kGreen : control ? kCyan : kWhite;
  if (y.has_frequency) {
    char f[32], groups[24];
    mhz6(f, y.frequency_hz);
    if (y.talkgroup_count == 1 && y.top_talkgroup_n >= 1) std::snprintf(groups, sizeof(groups), "TG %lu", ul(y.top_talkgroups[0]));
    else std::snprintf(groups, sizeof(groups), "%u TG", static_cast<unsigned>(y.talkgroup_count));
    put(line, "%s  %s  %u UNITS  HEARD %lu", f, groups, y.subscriber_count, ul(y.heard_count));
  } else {
    put(line, "FREQUENCY UNKNOWN");
  }
  if (!w_.changed(Signature().add(r.y).add(protocol_name(y.protocol)).add(area).add(net).add(role).add(line).add(y.last_time).add(verified)
                      .add(y.suspected_ghost).add(selected)))
    return;
  row_box(r, selected);
  cui::text_fit(protocol_name(y.protocol), r.x + 8, r.y + 13, 180, verified && !y.suspected_ghost ? kGreen : kAmber, kBody);
  cui::text_fit(area, r.x + 196, r.y + 13, 90, kWhite, kBody);
  cui::text_fit(role, r.x + r.w - 8, r.y + 13, 100, role_colour, kBody, middle_right);
  cui::text_fit(net, r.x + 8, r.y + 29, 340, net_colour, kSmall);
  cui::text_fit(y.has_frequency ? y.last_time : "", r.x + r.w - 8, r.y + 29, 90, kMuted, kSmall, middle_right);
  cui::text_fit(line, r.x + 8, r.y + 42, r.w - 16, kWhite, kSmall);
}

void SurfaceCompact::systems_page(const Snapshot& s) {
  Text t;
  put(t, "SHOW: %s", system_filter_name(state_.system_filter));
  w_.button(cell(kTopRow, 0, 2), t, s.systems_available, state_.system_filter != 0);
  put(t, "SORT: %s", system_sort_name(state_.system_sort));
  w_.button(cell(kTopRow, 1, 2), t, s.systems_available);
  const unsigned count = system_count(s);
  for (unsigned i = 0; i < kObservedSystems; ++i) {
    const cui::Rect r = compact::system_row(static_cast<int>(i));
    if (i < count) {
      system_row(s, i, r, i == state_.selected_system);
      continue;
    }
    const char* empty = i != 0 ? "" : !s.systems_available ? "SYSTEM LEARNING NOT INTEGRATED" :
                        s.systems_hidden ? "NO SYSTEMS MATCH THIS FILTER" : "NO SYSTEMS OBSERVED";
    w_.field(r, empty, s.systems_available ? kMuted : kAmber);
  }
  w_.field(kSystemsNote, "Directory matches never become RF evidence", kMuted, kSmall);
  const unsigned total = listed_systems(s), first = state_.system_offset;
  const bool paged = s.systems_available && total > kObservedSystems;
  w_.button(kSystemsPrev, "PREV", paged && first > 0);
  put(t, "%u-%u OF %u", count ? first + 1 : 0, first + count, std::max(total, count));
  w_.field(kSystemsRange, t, kMuted, kBody, middle_center);
  w_.button(kSystemsNext, "NEXT", paged && first + kObservedSystems < total);
  w_.button(kSystemsDetails, "DETAILS", true);
}

void SurfaceCompact::system_detail(const Snapshot& s) {
  const unsigned count = system_count(s);
  constexpr int dx = 104;
  Text t;
  const ObservedSystem* y = count ? &s.observed_systems[std::min<unsigned>(state_.selected_system, count - 1)] : nullptr;
  if (y) system_row(s, static_cast<unsigned>(y - &s.observed_systems[0]), kSystemHead, true);
  else w_.field(kSystemHead, s.systems_available ? "NO SYSTEMS OBSERVED" : "SYSTEM LEARNING NOT INTEGRATED", kMuted);
  w_.fact(system_line(0), "RF LOCK", evidence_name(s.evidence), kWhite, dx);
  if (s.db_available) put(t, "%u SYS  %u TG  %u U", s.db_systems, s.db_talkgroups, s.db_subscribers);
  else put(t, "NOT AVAILABLE");
  w_.fact(system_line(1), "DATABASE", t, s.db_available ? kGreen : kAmber, dx);
  const auto ids = [&](int line, const char* key, unsigned total, const uint32_t* list, unsigned n) {
    id_list(t, total, list, n);
    w_.fact(system_line(line), key, y ? t : "", total ? kGreen : kMuted, dx, std::strlen(t) > 28 ? kSmall : kBody);
  };
  ids(2, "TALKGROUPS", y ? y->talkgroup_count : 0, y ? &y->top_talkgroups[0] : nullptr, y ? y->top_talkgroup_n : 0);
  ids(3, "UNITS", y ? y->subscriber_count : 0, y ? &y->top_subscribers[0] : nullptr, y ? y->top_subscriber_n : 0);
  t[0] = '\0';
  if (y && y->network_sites > 1 && y->group_site_n > 0) {
    const unsigned shown = std::min<unsigned>(y->group_site_n, 2u);
    for (unsigned k = 0; k < shown; ++k) {
      char one[24];
      const char* role = y->group_site_role[k] & 2u ? "V" : y->group_site_role[k] & 1u ? "C" : "";
      std::snprintf(one, sizeof(one), "%s%lu.%04lu%s", k ? "  " : "", ul(y->group_site_hz[k] / 1000000u),
                    ul(y->group_site_hz[k] % 1000000u / 100u), role);
      std::strncat(t, one, sizeof(t) - std::strlen(t) - 1);
    }
    if (y->network_sites > shown) {
      char more[12];
      std::snprintf(more, sizeof(more), "  +%u", static_cast<unsigned>(y->network_sites - shown));
      std::strncat(t, more, sizeof(t) - std::strlen(t) - 1);
    }
  }
  w_.fact(system_line(4), t[0] ? "SITES" : "", t, kCyan, dx);
  w_.field(kSystemNote, "No guessed repeater locations", kMuted, kSmall);
  w_.button(cell(kSystemActions, 0, 2), "SAVE CHANNEL", s.can_save_channel);
  w_.button(cell(kSystemActions, 1, 2), "FOLLOW", s.can_follow && y && y->has_frequency);
  w_.button(kBack, "BACK TO SYSTEMS", true);
}

Action SurfaceCompact::touch_systems(int x, int y, const Snapshot& s) {
  if (pages_.system_detail) {
    if (kBack.contains(x, y)) pages_.system_detail = false;
    const int button = cell_at(kSystemActions, 2, x, y);
    const uint8_t at = state_.selected_system;
    if (button == 0 && s.can_save_channel) return {ActionKind::save_channel};
    if (button == 1 && s.can_follow && at < system_count(s) && s.observed_systems[at].has_frequency)
      return {ActionKind::follow_system, at};
    return {};
  }
  if (kSystemsDetails.contains(x, y)) {
    pages_.system_detail = true;
    return {};
  }
  if (!s.systems_available) return {};
  const int top = cell_at(kTopRow, 2, x, y);
  if (top >= 0) return {top == 0 ? ActionKind::cycle_system_filter : ActionKind::cycle_system_sort};
  const unsigned total = listed_systems(s);
  if (kSystemsPrev.contains(x, y) && total > kObservedSystems && state_.system_offset > 0) return {ActionKind::page_systems, 0};
  if (kSystemsNext.contains(x, y) && static_cast<size_t>(state_.system_offset) + kObservedSystems < total)
    return {ActionKind::page_systems, 1};
  for (unsigned i = 0; i < system_count(s); ++i)
    if (compact::system_row(static_cast<int>(i)).contains(x, y)) {
      pages_.system_detail = true;
      return {ActionKind::select_system, static_cast<uint8_t>(i)};
    }
  return {};
}

// ---- SETUP ----
void SurfaceCompact::setup_page(const Snapshot& s) {
  static constexpr const char* kPages[kSetupPages] = {"GENERAL", "P25", "MY BANDS"};
  for (int i = 0; i < kSetupPages; ++i) w_.button(cell(kTopRow, i, kSetupPages), kPages[i], true, pages_.setup == i);
  Text t;
  if (pages_.setup == 0) {
    if (s.can_scan) put(t, "MONITOR: %s (%u)", monitor_filter_name(s), s.monitor_entries);
    else put(t, "MONITOR: NOT CONNECTED");
    w_.button(setup_row(0), t, s.can_scan, s.monitor_selected);
    w_.button(setup_row(1), state_.density == Density::discovery_first ? "DENSITY: DISCOVERY" : "DENSITY: ANALYSIS", true);
    const auto recorder = [&](int row, const char* name, bool on, uint32_t files) {
      if (!s.can_save_speech) put(t, "%s: N/A", name);
      else if (on) put(t, "%s: ON (%lu)", name, ul(files));
      else put(t, "%s: OFF", name);
      w_.button(setup_row(row), t, s.can_save_speech, on);
    };
    recorder(2, "LOG DATA", s.save_log, s.log_lines);
    recorder(3, "SAVE DMR SPEECH", s.save_speech, s.speech_files);
    recorder(4, "SAVE DMR IQ (DEV)", s.save_iq, s.iq_files);
    w_.field(setup_note(0), "MONITOR: tap to cycle; START on SCAN. Speech: clear calls only", kMuted, kSmall);
    w_.field(setup_note(1), "FREQUENCY: SCAN / TUNE    PROTOCOL: BY SCAN ENTRY", kMuted, kSmall);
  } else if (pages_.setup == 1) {
    if (s.p25_system[0]) put(t, "P25: %s", s.p25_system);
    else put(t, "P25 SYSTEM: NONE");
    w_.button(setup_row(0), t, s.p25_system[0] != 0);
    w_.button(cell(setup_row(1), 0, 2), "IMPORT PROFILE", true);
    w_.button(cell(setup_row(1), 1, 2), s.p25_delete_armed ? "SURE?" : "DELETE PROFILE", s.p25_system[0] != 0, s.p25_delete_armed);
    w_.button(cell(setup_row(2), 0, 2), "ADD CHANNELS", true);
    put(t, "DEMOD: %s", s.p25_modulation == 1 ? "C4FM" : s.p25_modulation == 2 ? "CQPSK" : "AUTO");
    w_.button(cell(setup_row(2), 1, 2), t, true, s.p25_modulation != 0);
    w_.button(cell(setup_row(3), 0, 2), s.p25_follow ? "FOLLOW: ON" : "FOLLOW: OFF", true, s.p25_follow);
    w_.button(cell(setup_row(3), 1, 2), s.p25_skip_encrypted ? "SKIP ENC: ON" : "SKIP ENC: OFF", true, s.p25_skip_encrypted);
    static constexpr const char* kDwell[] = {"15 S", "30 S", "60 S", "120 S", "NEVER"};
    put(t, "P25 CONTROL DWELL: %s", kDwell[s.p25_dwell_index < 5 ? s.p25_dwell_index : 1]);
    w_.button(setup_row(4), t, true);
    w_.field(setup_note(0), "Tap the P25 system to step through the imported profiles.", kMuted, kSmall);
  } else {
    band_buttons(s, true);
    put(t, "%u CH  ~%u MIN PER PASS", s.band_channels, s.band_minutes);
    w_.field(kBandsNote, t, kMuted);
    w_.field(kBandsNote2, "SCAN > TYPE > MY BANDS", kMuted, kSmall);
    w_.field(kBandsNote3, "RX ONLY  /  NO TX", kCyan, kSmall);
  }
}

Action SurfaceCompact::touch_setup(int x, int y, const Snapshot& s) {
  if (const int page = cell_at(kTopRow, kSetupPages, x, y); page >= 0) {
    pages_.setup = static_cast<uint8_t>(page);
    return {};
  }
  if (pages_.setup == 2) {
    for (int i = 0; i < kBandCount; ++i)
      if (band_rect(i).contains(x, y)) return {ActionKind::toggle_band, static_cast<uint8_t>(i)};
    return {};
  }
  int row = 0;
  while (row < 5 && !setup_row(row).contains(x, y)) ++row;
  if (row == 5) return {};
  if (pages_.setup == 0) {
    if (row == 0) return s.can_scan ? Action{ActionKind::monitor_filter} : Action{};
    if (row == 1) return {ActionKind::toggle_density};
    if (!s.can_save_speech) return {};
    return {row == 2 ? ActionKind::toggle_log_data : row == 3 ? ActionKind::toggle_save_speech : ActionKind::toggle_save_iq};
  }
  if (row == 4) return {ActionKind::cycle_p25_dwell};
  if (row == 0) return s.p25_system[0] ? Action{ActionKind::next_p25_system} : Action{};
  const int side = cell_at(setup_row(row), 2, x, y);
  if (side < 0) return {};
  if (row == 1) return side == 0 ? Action{ActionKind::import_p25_profile} :
                       s.p25_system[0] ? Action{ActionKind::delete_p25_profile} : Action{};
  if (row == 2) return {side == 0 ? ActionKind::import_p25_channels : ActionKind::cycle_p25_modulation};
  return {side == 0 ? ActionKind::toggle_p25_follow : ActionKind::toggle_p25_skip_encrypted};
}

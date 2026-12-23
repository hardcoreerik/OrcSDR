// MAP, HUNTER and SETUP tabs. Included by ft8_dashboard_compact.cpp.

// ---- MAP ----
WorldView<kWorld.w, kWorld.h, 3, 5, 8> g_world;

void draw_world(bool content_changed) {
  const uint32_t now = millis();
  if (!content_changed && !g_world.due(now)) return;
  const bool labels = maps::preferences::labels(maps::preferences::Consumer::ft8);
  if (!g_world.poll(labels, now) && !content_changed) return;   // keep the displayed frame while the next one is prepared
  g_world.show(g_snapshot, kWorld.x, kWorld.y);
  int x = 0, y = 0;
  if (g_world.you(&x, &y))
    text("YOU", std::min(kWorld.x + kWorld.w - 32, kWorld.x + x + 10),
         std::clamp(kWorld.y + y - 10, kWorld.y + 9, kWorld.y + kWorld.h - 9), TFT_WHITE, kSmall, middle_left);
  if (g_guard[2].changed(Signature().add(g_world.credit()).add(g_world.status()))) {
    clear(kMapCredit);
    text_fit(g_world.credit(), kMapCredit.x, kMapCredit.cy(), kMapCredit.w, kMuted, kSmall);
    clear(kMapStatus);
    text("Polar caps: grid only", kMapStatus.x, kMapStatus.cy(), kMuted, kSmall, middle_left);
    text(g_world.status(), kMapStatus.x + kMapStatus.w, kMapStatus.cy(), kMuted, kSmall, middle_right);
  }
}

void draw_map() {
  const bool labels = maps::preferences::labels(maps::preferences::Consumer::ft8);
  if (g_guard[0].changed(Signature().add(g_second_page).add(labels))) {
    control(kMapWorld, "WORLD MAP", !g_second_page);
    control(kMapRecent, "RECENT GRIDS", g_second_page);
    control(kMapLabels, labels ? "LABELS ON" : "LABELS OFF", labels);
  }
  if (g_second_page) {
    draw_recent_grids();
    return;
  }
  if (g_guard[3].changed(Signature().add(true))) {
    text("MAIDENHEAD GRID", kMapTitle.x, kMapTitle.cy(), kCyan, kSmall, middle_left);
    text("WHOLE WORLD", kMapTitle.x + kMapTitle.w, kMapTitle.cy(), kMuted, kSmall, middle_right);
  }
  Signature content;
  draw_world(g_guard[1].changed(add_station(content.add(g_decodes_rev).add(labels))));
}

Action touch_map(int x, int y) {
  const bool recent = kMapRecent.contains(x, y);
  if ((recent || kMapWorld.contains(x, y)) && recent != g_second_page) {
    g_second_page = recent;
    draw_content();
  } else if (kMapLabels.contains(x, y)) {   // a failed save leaves both the stored and the shown value unchanged
    press(kMapLabels, g_guard[0]);
    const bool labels = maps::preferences::labels(maps::preferences::Consumer::ft8);
    (void)maps::preferences::set_labels(maps::preferences::Consumer::ft8, !labels);
    refresh();
  }
  return {};
}

// ---- HUNTER ----
bool hunter_best_ready() { return !hunter_active(g_snapshot) && g_snapshot.hunter.best_band < band_count(); }

void draw_hunter_band(size_t index) {
  const BandPreset* preset = band(index);
  if (preset == nullptr) return;
  const HunterBandResult& result = g_snapshot.hunter.results[index];
  const Rect r = hunt_band(static_cast<int>(index));
  const bool running = hunter_active(g_snapshot);
  const bool current = g_snapshot.hunter.current_band == index && running;
  const bool best = g_snapshot.hunter.best_band == index && result.visited;
  const uint16_t border = current ? kYellow : best ? kGreen : g_snapshot.selected_band == index ? kCyan
                          : result.visited ? hunter_evidence_color(result.evidence) : kGrid;
  if (!running) focus_nav::note(r.x, r.y, r.w, r.h);
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, current ? kSelected : cui::kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, border);
  const int left = r.x + 7, right = r.x + r.w - 7, y0 = r.y + 13, y1 = r.y + 30, y2 = r.y + 44;
  char value[32];
  text(preset->label, left, y0, current || best ? kGreen : TFT_WHITE, kBody, middle_left);
  std::snprintf(value, sizeof(value), "%.3f MHz", static_cast<double>(mode_dial_hz(index, g_snapshot.mode)) / 1e6);
  text(value, right, y0, kCyan, kSmall, middle_right);
  if (current) text(hunter_phase_name(g_snapshot.hunter.phase), left, y1, kYellow, kSmall, middle_left);
  else if (result.visited) text(hunter_evidence_name(result.evidence), left, y1, hunter_evidence_color(result.evidence), kSmall, middle_left);
  else text(preset->common ? "NOT CHECKED" : "OPTIONAL", left, y1, kMuted, kSmall, middle_left);
  if (best) text("BEST", right, y1, kGreen, kSmall, middle_right);
  if (result.visited) {
    std::snprintf(value, sizeof(value), "%u sync", result.sync_candidates);
    text(value, left, y2, kMuted, kSmall, middle_left);
    std::snprintf(value, sizeof(value), "%u dec.", result.valid_decodes);
    text(value, right, y2, result.valid_decodes ? kGreen : kMuted, kSmall, middle_right);
  } else {
    text("tap to listen here", left, y2, kMuted, kSmall, middle_left);
  }
}

void draw_hunter() {
  const HunterSnapshot& h = g_snapshot.hunter;
  const bool running = hunter_active(g_snapshot);
  const bool startable = !running && g_snapshot.mode == DigitalMode::ft8;   // only FT8 hunts are available
  if (g_guard[0].changed(Signature().add(running).add(startable).add(static_cast<uint8_t>(h.mode)).add(hunter_best_ready()))) {
    control(kHuntFast, "FAST HUNT", running && h.mode == HunterMode::fast, startable);
    control(kHuntDecode, "DECODE HUNT", running && h.mode == HunterMode::decode, startable);
    control(kHuntStop, "STOP", false, running);
    control(kHuntBest, "LISTEN BEST", hunter_best_ready(), hunter_best_ready());
  }
  if (g_guard[1].changed(Signature().add(running).add(static_cast<uint8_t>(h.mode)).add(static_cast<uint8_t>(h.phase)).add(h.current_band))) {
    clear(kHuntStatus);
    char status[64];
    const BandPreset* current = running && h.current_band < band_count() ? band(h.current_band) : nullptr;
    std::snprintf(status, sizeof(status), "%s  %s", current ? current->label : hunter_mode_name(h.mode), hunter_phase_name(h.phase));
    text("FT8 HUNTER", X, kHuntStatus.y + 8, kCyan, kSmall, middle_left);
    text(status, X + W, kHuntStatus.y + 8, running ? kYellow : kGreen, kSmall, middle_right);
    text_fit("QUIET -> ENERGY -> FT8 SIGNATURE -> VALID DECODE", X, kHuntStatus.y + 23, W, kMuted, kSmall);
  }
  for (size_t i = 0; i < band_count(); ++i) {   // each cell repaints only for what it prints
    const HunterBandResult& r = h.results[i];
    const bool current = running && h.current_band == i;
    if (g_guard[4 + i].changed(Signature().add(running).add(current).add(current ? static_cast<uint8_t>(h.phase) : 0)
                                   .add(h.best_band == i).add(g_snapshot.selected_band == i).add(r.visited)
                                   .add(static_cast<uint8_t>(r.evidence)).add(r.sync_candidates).add(r.valid_decodes)
                                   .add(static_cast<uint8_t>(g_snapshot.mode))))
      draw_hunter_band(i);
  }
}

Action touch_hunter(int x, int y) {
  if (hunter_active(g_snapshot)) {
    if (!kHuntStop.contains(x, y)) return {};
    press(kHuntStop, g_guard[0]);
    return {ActionKind::stop_hunt};
  }
  if (g_snapshot.mode == DigitalMode::ft8 && (kHuntFast.contains(x, y) || kHuntDecode.contains(x, y))) {
    const bool fast = kHuntFast.contains(x, y);
    press(fast ? kHuntFast : kHuntDecode, g_guard[0]);
    return {fast ? ActionKind::start_hunt_fast : ActionKind::start_hunt_decode};
  }
  if (hunter_best_ready() && kHuntBest.contains(x, y)) {
    press(kHuntBest, g_guard[0]);
    return {ActionKind::lock_hunter_best, mode_dial_hz(g_snapshot.hunter.best_band, g_snapshot.mode)};
  }
  for (size_t i = 0; i < band_count(); ++i)
    if (hunt_band(static_cast<int>(i)).contains(x, y)) {
      g_snapshot.selected_band = i;
      refresh();
      return {ActionKind::tune_band, mode_dial_hz(i, g_snapshot.mode)};
    }
  return {};
}

// ---- SETUP ----
void setup_static() { text("RX SETUP   DECODE MODE", kSetupTitle.x, kSetupTitle.cy(), kCyan, kSmall, middle_left); }

void draw_family(size_t index) {
  const Rect r = layout::family(static_cast<int>(index));
  const bool available = family_available(g_snapshot, index), selected = family_of(g_snapshot.mode) == index;
  if (available) focus_nav::note(r.x, r.y, r.w, r.h);
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, selected && available ? kSelected : cui::kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, !available ? TFT_DARKGREY : selected ? kGreen : kCyan);
  const char* sub = !available ? "UNAVAILABLE" : selected ? "SELECTED" : "";
  text(family_name(index), r.cx(), sub[0] ? r.y + 15 : r.cy(), !available ? kMuted : selected ? kGreen : TFT_WHITE);
  text(sub, r.cx(), r.y + 34, !available ? kMuted : kGreen, kSmall);
}

void draw_submode(size_t index) {
  const DigitalMode mode = submode_mode(index);
  const Rect r = submode(static_cast<int>(index));
  const bool available = mode_available(g_snapshot, mode), selected = g_snapshot.mode == mode;
  if (available) focus_nav::note(r.x, r.y, r.w, r.h);
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 6, selected && available ? kSelected : cui::kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 6, !available ? TFT_DARKGREY : selected ? kGreen : kCyan);
  // "NORMAL 15s" on two lines: the name, then the slot length.
  const uint16_t color = !available ? kMuted : selected ? kGreen : mode_experimental(mode) ? kOrange : TFT_WHITE;
  char name[24];
  strlcpy(name, submode_label(index), sizeof(name));
  char* rest = std::strchr(name, ' ');
  if (rest != nullptr) *rest++ = '\0';
  while (rest != nullptr && *rest == ' ') ++rest;
  text_fit(name, r.cx(), rest ? r.y + 15 : r.cy(), r.w - 4, color, kSmall, middle_center);
  if (rest != nullptr) text_fit(rest, r.cx(), r.y + 31, r.w - 4, color, kSmall, middle_center);
}

void draw_expert_checkbox() {   // the whole bar is the touch target
  const bool on = g_snapshot.expert_tuning;
  const Rect& r = kExpert;
  const uint16_t color = on ? kGreen : kCyan;
  focus_nav::note(r.x, r.y, r.w, r.h);
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, on ? kSelected : cui::kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, color);
  M5.Display.drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 7, color);
  const int bx = r.x + 9, by = r.y + 9;
  M5.Display.fillRoundRect(bx, by, 32, 32, 5, on ? kGreen : TFT_BLACK);
  M5.Display.drawRoundRect(bx, by, 32, 32, 5, color);
  if (on)
    for (int d = 0; d < 4; ++d) {   // a thick check mark
      M5.Display.drawLine(bx + 6 + d / 2, by + 16 + d % 2, bx + 13 + d / 2, by + 24 + d % 2, TFT_BLACK);
      M5.Display.drawLine(bx + 13 + d / 2, by + 24 + d % 2, bx + 25 + d / 2, by + 8 + d % 2, TFT_BLACK);
    }
  text("EXPERT TUNING", bx + 42, r.y + 11, on ? kGreen : TFT_WHITE, kBody, middle_left);
  text(on ? "ON" : "OFF", r.x + r.w - 12, r.y + 11, on ? kGreen : kMuted, kBody, middle_right);
  text_left(on ? "ON - tap DIAL on Live to type a frequency or step it. OrcDial turns step the dial in Hz."
               : "OFF - Auto uses the band table. Check this to type a dial frequency and step it by 10 Hz to 100 kHz.",
            {bx + 42, r.y + 20, r.w - 56, 28}, 14, kMuted, kSmall);
}

void setup_row(const Rect& r, const char* label, const char* value, uint16_t color) {
  clear(r);
  text(label, r.x + 2, r.y + 7, kMuted, kSmall, middle_left);
  text_fit(value, r.x + 2, r.y + 20, r.w - 4, color, kSmall);
  M5.Display.drawFastHLine(r.x, r.y + r.h - 1, r.w, kGrid);
}

void draw_setup() {
  const uint8_t mode = static_cast<uint8_t>(g_snapshot.mode);
  if (g_guard[0].changed(Signature().add(mode).add(g_snapshot.decoder_capabilities))) {
    for (size_t i = 0; i < kFamilyCount; ++i) draw_family(i);
    for (size_t i = 0; i < kJs8SubmodeCount; ++i) {
      if (family_of(g_snapshot.mode) == 2) draw_submode(i);
      else clear(submode(static_cast<int>(i)));
    }
  }
  if (g_guard[1].changed(Signature().add(g_snapshot.expert_tuning))) draw_expert_checkbox();
  if (g_guard[2].changed(Signature().add(mode))) {
    const StandardFacts& facts = standard_facts(g_snapshot.mode);
    setup_row(fact_row(0), "SIGNAL", facts.signal, TFT_WHITE);
    setup_row(fact_row(1), "ERROR CORRECTION", facts.code, TFT_WHITE);
    setup_row(fact_row(2), "DECODED MESSAGES", facts.messages, TFT_WHITE);
    setup_row(fact_row(3), "SNR", facts.snr, mode_is_js8(g_snapshot.mode) ? kOrange : kGreen);
  }
  if (g_guard[3].changed(Signature().add(static_cast<uint8_t>(g_snapshot.decoder_state))))
    setup_row(setup_status(0), "DECODER BINDING", decoder_name(g_snapshot.decoder_state), decoder_color(g_snapshot.decoder_state));
  if (g_guard[4].changed(Signature().add(clock_chip_key(g_snapshot)))) {
    char value[40]{};
    clock_sync::long_text(clock_level(g_snapshot), g_snapshot.clock_sync_age_s, value, sizeof(value));
    setup_row(setup_status(1), "UTC SLOT CLOCK", value, clock_color() == kGreen ? kGreen : kOrange);
  }
}

Action touch_setup(int x, int y) {
  if (kExpert.contains(x, y)) {
    press(kExpert, g_guard[1]);
    return {ActionKind::set_expert, g_snapshot.expert_tuning ? 0u : 1u};
  }
  const auto choose = [](const Rect& r, DigitalMode mode) -> Action {   // an unavailable mode does nothing
    if (!mode_available(g_snapshot, mode)) return {};
    press(r, g_guard[0]);
    return {ActionKind::select_mode, static_cast<uint32_t>(mode)};
  };
  for (size_t i = 0; i < kFamilyCount; ++i)
    if (const Rect r = layout::family(static_cast<int>(i)); r.contains(x, y))
      return family_of(g_snapshot.mode) == i ? Action{} : choose(r, family_target(g_snapshot, i));
  if (family_of(g_snapshot.mode) == 2)
    for (size_t i = 0; i < kJs8SubmodeCount; ++i)
      if (const Rect r = submode(static_cast<int>(i)); r.contains(x, y))
        return g_snapshot.mode == submode_mode(i) ? Action{} : choose(r, submode_mode(i));
  return {};
}

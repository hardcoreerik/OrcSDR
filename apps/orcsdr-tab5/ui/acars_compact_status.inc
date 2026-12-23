// 480x480 ACARS: CHANNELS, ACTIVITY and SETUP. Included by acars_compact.cpp.

// ---- CHANNELS
void channel_status_cards(const Snapshot& s) {
  const Rect& st = kChannelStatus;
  card(st);
  const int x = st.x + 14, w = st.w - 28;
  char mhz[16], value[96];
  fmt_mhz(mhz, sizeof(mhz), s.requested_hz);
  line({x, st.y + 6, w, 18}, "REQUESTED CHANNEL", kCyan, kBody, middle_left, kPanel);
  std::snprintf(value, sizeof(value), "%s MHz", mhz);
  line({x, st.y + 26, w, 42}, value, TFT_WHITE, cui::kLarge, middle_left, kPanel);
  // The whole source note of the chosen preset; the preset list has room for its start only.
  const char* source = s.custom_active ? "Custom frequency" : preset(s.prefs.region, s.prefs.preset).source;
  if (due(Signature().add(source))) {
    cui::clear({x, st.y + 70, w, 30}, kPanel);
    paragraph(source, x, st.y + 77, w, 15, 2, kMuted, kSmall);
  }
  auto row_at = [&](int i) { return Rect{x, st.y + 101 + i * 20, w, 20}; };
  pair(row_at(0), "TUNE STATUS", tune_text(s), s.tune == TuneStatus::tuned ? kGreen : kAmber);
  pair(row_at(1), "RECEIVING", s.caps.live_reception && s.receiver == ReceiverState::running ? "NOT MEASURED" : "NO");
  pair(row_at(2), "CARRIER / ACTIVITY", "NOT MEASURED", kDim);
  pair(row_at(3), "RECEIVER SESSION", receiver_short(s.receiver), receiver_color(s.receiver));

  const Rect& nt = kChannelNotes;
  card(nt);
  if (!due(Signature())) return;
  cui::text("SINGLE-CHANNEL DECODER", nt.x + 14, nt.y + 16, kCyan, kBody, middle_left);
  paragraph("The list is a set of choices, not simultaneous reception. Choosing one only changes the request. "
            "Multi-channel reception: NOT AVAILABLE.", nt.x + 14, nt.y + 38, nt.w - 28, 17, 3, kMuted, kSmall);
}

void draw_channels(const Snapshot& s) {
  char b[96];
  std::snprintf(b, sizeof(b), "REGION: %s  >", region_name(s.prefs.region));
  button(kRegion, b);
  button(kChannelToggle, g_pages.channel_status ? "CHANNELS" : "STATUS", g_pages.channel_status);
  if (g_pages.channel_status) { channel_status_cards(s); return; }
  for (size_t i = 0; i < kChannelRows; ++i) {
    const Rect r = channel(static_cast<int>(i));
    const bool present = i < s.channel_count;
    const ChannelRecord& c = s.channels[i];
    const bool selected = present && c.selected && !s.custom_active;
    const char* source = present ? preset(s.prefs.region, i).source : "";    // regions share labels, not sources
    if (!due(Signature().add(present ? c.label : "").add(source).add(selected).add(c.decoded_messages))) continue;
    cui::clear(r);
    if (!present) continue;
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 6, selected ? kSelected : kPanel);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 6, selected ? kGreen : kBorder);
    cui::text_fit(c.label, r.x + 10, r.y + 13, r.w - 16, selected ? kGreen : TFT_WHITE, font_for(c.label, r.w - 16));
    cui::text_fit(source, r.x + 10, r.y + 30, r.w - 20, kMuted, kSmall);
    if (selected) cui::text("REQUESTED", r.x + 10, r.y + 45, kGreen, kSmall, middle_left);
    if (c.decoded_messages) {
      std::snprintf(b, sizeof(b), "%u DECODED", static_cast<unsigned>(c.decoded_messages));
      cui::text(b, r.x + r.w - 10, r.y + 45, kCyan, kSmall, middle_right);
    }
  }
  button(kStepDown, "- 25k");
  button(kStepUp, "+ 25k");
  button(kCustomClear, "CLEAR", false, s.custom_active);
  char mhz[16];
  fmt_mhz(mhz, sizeof(mhz), s.requested_hz);
  std::snprintf(b, sizeof(b), s.custom_active ? "%s MHz CUSTOM" : "%s MHz (PRESET)", mhz);
  line(kCustomValue, b, s.custom_active ? kGreen : kMuted, font_for(b, kCustomValue.w));
}

Action touch_channels(int x, int y) {
  if (kRegion.contains(x, y)) return press(tab5::kChRegion);
  if (kChannelToggle.contains(x, y)) {
    g_pages.channel_status = !g_pages.channel_status;
    g_dirty = true;
    return {ActionKind::changed, 0};
  }
  if (g_pages.channel_status) return {};
  for (int i = 0; i < tab5::kChRows; ++i)
    if (channel(i).contains(x, y)) return press(tab5::ch_row(i));
  if (kStepDown.contains(x, y)) return press(tab5::kChMinus);
  if (kStepUp.contains(x, y)) return press(tab5::kChPlus);
  if (kCustomClear.contains(x, y)) return press(tab5::kChClear);
  return {};
}

// ---- ACTIVITY
void counter(int i, const char* label, bool known, uint32_t count, const char* caption, uint16_t color = TFT_WHITE) {
  const Rect r = tile(i);
  char value[16] = "--";
  if (known) std::snprintf(value, sizeof(value), "%u", static_cast<unsigned>(count));
  card(r);
  if (due(Signature())) {
    cui::text(label, r.x + 10, r.y + 11, kMuted, kSmall, middle_left);
    cui::text_fit(caption, r.x + 10, r.y + 57, r.w - 16, kMuted, kSmall);
  }
  line({r.x + 10, r.y + 20, r.w - 20, 28}, value, color, kTitle, middle_left, kPanel);
}

void draw_activity(const Snapshot& s) {
  button(activity_page(0), "COUNTERS", !g_pages.summary);
  button(activity_page(1), "SUMMARY", g_pages.summary);
  const bool have = s.stats_available;
  if (!g_pages.summary) {
    counter(0, "SYNC CANDIDATES", have, s.stats.sync_candidates, "preambles, not signal level");
    counter(1, "CRC VERIFIED", have, s.stats.crc_ok, "blocks that passed CRC-16", kGreen);
    counter(2, "REPAIRED", have, s.stats.corrected, "verified after FEC repair", s.stats.corrected ? kAmber : TFT_WHITE);
    counter(3, "CRC REJECTED", have, s.stats.crc_rejected, "dropped: CRC failed");
    counter(4, "FRAMING REJECTED", have, s.stats.framing_rejected, "dropped: bad structure");
    counter(5, "BUFFER OVERFLOWS", have, s.stats.overflows, "longer than 250 bytes", s.stats.overflows ? kRed : TFT_WHITE);
    counter(6, "BITS DEMODULATED", have, s.stats.bits, "count since decoder start");
    counter(7, "UI QUEUE DROPS", true, s.queue_drops, "events lost before display", s.queue_drops ? kRed : TFT_WHITE);
    return;
  }
  const Rect& y = kSummary;
  card(y);
  line({y.x + 14, y.y + 6, y.w - 28, 22}, "DECODE SUMMARY", kCyan, kBody, middle_left, kPanel);
  auto row_at = [&](int i) { return Rect{y.x + 14, y.y + 30 + i * 22, y.w - 28, 22}; };
  auto percent = [&](int i, const char* name, uint32_t part, uint32_t whole) {
    char v[16] = "--";
    if (have && whole) std::snprintf(v, sizeof(v), "%u%%", static_cast<unsigned>((100ull * part) / whole));
    pair(row_at(i), name, v);
  };
  percent(0, "VERIFIED PER SYNC CANDIDATE", s.stats.crc_ok, s.stats.sync_candidates);
  percent(1, "REPAIRED SHARE OF VERIFIED", s.stats.corrected, s.stats.crc_ok);
  char v[24];
  std::snprintf(v, sizeof(v), "%u / %u", static_cast<unsigned>(s.messages_held), static_cast<unsigned>(kHistoryCapacity));
  pair(row_at(2), "MESSAGES HELD", v);
  pair(row_at(3), "DECODER REPORT", have ? "RECEIVED" : "NONE YET", have ? kGreen : kAmber);
  const bool demo = s.source == SourceKind::demo;
  pair(row_at(4), "SOURCE", demo ? "DEMO (SYNTHETIC)" : "LIVE", demo ? kAmber : TFT_WHITE);

  const Rect& g = kSignal;
  card(g);
  if (!due(Signature())) return;
  cui::text("SIGNAL DIAGNOSTICS", g.x + 14, g.y + 17, kCyan, kBody, middle_left);
  cui::text("NOT AVAILABLE", g.x + 14, g.y + 42, kAmber, kBody, middle_left);
  paragraph("SNR, RSSI, carrier lock and symbol timing are not measured by the decoder yet, so nothing is estimated or drawn "
            "here. This space is reserved for them.", g.x + 14, g.y + 66, g.w - 28, 17, 4, kMuted, kSmall);
}

Action touch_activity(int x, int y) {
  for (int i = 0; i < 2; ++i)
    if (activity_page(i).contains(x, y)) {
      g_pages.summary = i == 1;
      g_dirty = true;
      return {ActionKind::changed, 0};
    }
  return {};
}

// ---- SETUP
void setting(int item, const char* name, const char* value, const char* hint, bool enabled = true) {
  if (!due(Signature().add(value).add(hint).add(enabled))) return;
  const Rect r = setup_item(item);
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, enabled ? kCyan : kDim);
  cui::text_fit(name, r.x + 10, r.y + 12, r.w - 16, kMuted, kSmall);
  cui::text_fit(value, r.x + 10, r.y + 32, r.w - 16, enabled ? TFT_WHITE : kDim, font_for(value, r.w - 16));
  cui::text_fit(hint, r.x + 10, r.y + 52, r.w - 16, enabled ? kMuted : kDim, kSmall);
}

void draw_setup(const Snapshot& s) {
  const Preferences& p = s.prefs;
  const bool demo = s.source == SourceKind::demo, plain = p.format == TextFormat::plain;
  setting(0, "PRESET REGION", region_name(p.region), "tap to change");
  setting(1, "TEXT FORMAT", plain ? "PLAIN" : "ESCAPED", plain ? "control bytes as ." : "control bytes as <XX>");
  setting(2, "RAW TEXT IN DETAIL", p.show_raw_text ? "SHOWN" : "HIDDEN", "message detail page");
  setting(3, "CORRECTED-FRAME MARKS", p.highlight_corrected ? "ON" : "OFF", "FIX badge and bar");
  setting(4, "MESSAGE FILTER", p.filter == MessageFilter::all ? "ALL VERIFIED" : "REPAIRED ONLY", "LIVE list");
  setting(5, "AIRCRAFT SORT", p.sort == AircraftSort::recent ? "MOST RECENT" : "MOST MESSAGES", "AIRCRAFT list");
  setting(6, "DEMO MODE", demo ? "ON - SYNTHETIC DATA" : "OFF", demo ? "tap to leave" : "never auto-starts");
  setting(7, "DEMO SCENARIO", demo ? acars_demo::scenario_name(s.scenario) : "ENTER DEMO MODE FIRST", "tap to cycle", demo);
  setting(8, "ARCHIVE (SD)", "PLANNED", "no provider yet", false);
  setting(9, "MULTI-CHANNEL", "PLANNED", "single channel today", false);
}

Action touch_setup(int x, int y) {
  for (int i = 0; i < tab5::kSetupItems; ++i)
    if (setup_item(i).contains(x, y)) {
      const uint32_t before = g_ui->revision();
      const Action action = press(tab5::setup_item(i / 5, i % 5));
      if (g_ui->revision() != before) {      // a new filter, sort or demo scenario starts every list from the top
        g_pages.live_row = g_pages.aircraft_row = g_pages.archive_offset = 0;
        g_pages.recent = false;
      }
      return action;
    }
  return {};
}

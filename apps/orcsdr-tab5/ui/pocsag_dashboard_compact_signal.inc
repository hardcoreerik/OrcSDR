// SIGNAL at 480x480: SYMBOLS (trace, lattice, codeword strip), STATUS, PAGES (session messages) and SETUP; and the Activity overlay.

void animate_signal() {
  if (!g_anim) return;
  const Stats& stats = live_snapshot().decoder_stats;
  g_anim->strip.advance(stats);
  if (g_info_open || g_popup != PopupMode::none || g_signal_page != SignalPage::symbols) return;
  if (stats.soft_samples_total != g_anim->drawn_samples) {
    g_anim->drawn_samples = stats.soft_samples_total;
    paint_trace(stats);
    paint_lattice(stats);
  }
  paint_strip();
  paint_trace_tag(stats);
}

// The three cards' fixed parts; whatever animate_signal() draws is forgotten first, so it all repaints.
void draw_sig_animated() {
  card(kTrace);
  small("2-FSK SOFT DECISIONS", kTrace.x + 12, kTrace.y + 14, kCyan);
  card(kCodewords);
  small("CODEWORDS (TAP)", kCodewords.x + 12, kCodewords.y + 16, kCyan);
  small("PURPLE = NOISE", kCodewords.x + kCodewords.w - 12, kCodewords.y + 16, kNoiseBar, middle_right);
  card(kLattice);
  small("LATTICE (2-FSK)", kLattice.cx(), kLattice.y + 16, kCyan, middle_center);
  ink.fillRect(kLatX, kLatY, kLatSide, kLatSide, kBg);
  ink.drawRect(kLatX, kLatY, kLatSide, kLatSide, kBorder);
  if (!ensure_anim()) return;
  const Stats& stats = live_snapshot().decoder_stats;
  paint_trace(stats);
  paint_lattice(stats);
  g_anim->drawn_samples = stats.soft_samples_total;
  for (size_t i = 0; i < CodewordStrip::kBars; ++i) g_anim->bar[i] = 0xFF;
  g_anim->tag = -1;
  g_anim->strip.advance(stats);
  paint_strip();
  paint_trace_tag(stats);
}

void draw_sig_status(const Stats& stats) {
  compose(kDecoder, kBg, [&] {
    card(kDecoder);
    small("DECODER STATUS", kDecoder.x + 12, kDecoder.y + 13, kCyan);
    StatusCell cells[10];
    status_cells(stats, cells);
    for (int i = 0; i < 10; ++i) {
      const int x = kDecoder.x + 12 + (i / 5) * 222, y = kDecoder.y + 33 + (i % 5) * 20;
      small(cells[i].label, x, y);
      text(cells[i].value, x + 210, y, cells[i].color, 1, middle_right);
    }
  });
}

void draw_sig_health(const Stats& stats) {
  compose(kHealth, kBg, [&] {
    const int x = kHealth.x + 12, right = kHealth.x + kHealth.w - 12;
    card(kHealth);
    small("DECODER HEALTH", x, kHealth.y + 13, kCyan);
    char value[40];
    flex_net_info(stats, value, sizeof(value));
    if (value[0]) small(value, right, kHealth.y + 13, kCyan, middle_right);
    HealthRow rows[3];
    health_rows(stats, rows);
    for (int i = 0; i < 3; ++i) {
      const int y = kHealth.y + 33 + i * 28;
      small(rows[i].label, x, y);
      if (rows[i].known) snprintf(value, sizeof(value), "%.0f%%", static_cast<double>(rows[i].fraction * 100.0f));
      else snprintf(value, sizeof(value), "--");
      small(value, right, y, TFT_WHITE, middle_right);
      draw_bar(x, y + 8, right - x, rows[i].known ? rows[i].fraction : 0.0f, rows[i].color);
    }
    snprintf(value, sizeof(value), "FIXED %lu bits", static_cast<unsigned long>(stats.corrected_bit_count));
    small(value, x, kHealth.y + kHealth.h - 11, kYellow);
    snprintf(value, sizeof(value), "BAD %lu words", static_cast<unsigned long>(stats.codewords_uncorrectable));
    small(value, right, kHealth.y + kHealth.h - 11, kRed, middle_right);
  });
}

void draw_sig_messages(const Snapshot& snapshot) {
  compose(kSub, kBg, [&] {
    if (g_painted) std::fill(std::begin(g_painted->signal), std::end(g_painted->signal), 0u);
    char value[40];
    small("SESSION MESSAGES - TAP TO EXPAND", kSub.x + 4, kSub.y + 11, kCyan);
    snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(snapshot.decoder_stats.messages_decoded));
    small(value, kSub.x + kSub.w - 4, kSub.y + 11, kMuted, middle_right);
    if (snapshot.message_count == 0) {
      text("No pages decoded yet", kSub.cx(), kSub.cy(), kMuted, 1);
      return;
    }
    const size_t selected = sig_selected(snapshot);
    for (int row = 0; row < kSgRows && static_cast<size_t>(row) < snapshot.message_count; ++row) {
      const DisplayMessage& m = snapshot.messages[row];
      const Rect r = sig_row(row);
      const bool on_it = static_cast<size_t>(row) == selected;
      box(r, on_it ? 0x08a4 : kPanel, on_it ? kCyan : kBorder);
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(m.capcode));
      small(value, r.x + 10, r.y + 12, kCyan);
      snprintf(value, sizeof(value), "%s %u bps / %s", m.is_flex ? "FLEX" : "POCSAG", m.baud, message_type_label(m));
      small(value, r.x + 100, r.y + 12);
      uint16_t color = kGreen;
      const char* quality = message_quality(m, &color);
      small(quality, r.x + r.w - 10, r.y + 12, color, middle_right);
      preview(m.text_length ? m.text : (m.type == MessageType::tone_only ? "tone only" : "(no text)"), r.x + 10, r.y + 32,
              r.w - 20);
      if (g_painted) g_painted->signal[row] = page_id(m);
    }
  });
}

void draw_sig_controls() {
  if (g_signal_page != SignalPage::setup) return;
  compose(kSub, kBg, [&] {
    static constexpr const char* kBaud[4] = {"AUTO", "512", "1200", "2400"};
    static constexpr const char* kPolarity[3] = {"AUTO", "NORM", "INV"};
    static constexpr const char* kCharset[5] = {"US", "FR", "DE", "SE", "DK"};
    small("BAUD RATE", kSub.x + 4, sig_baud(0).y - 11);
    for (int i = 0; i < 4; ++i) choice(sig_baud(i), kBaud[i], g_settings.baud_bps == kBaudChoices[i]);
    small("POLARITY", kSub.x + 4, sig_polarity(0).y - 11);
    small("CHARSET", sig_polarity(3).cx(), sig_polarity(3).y - 11, kMuted, middle_center);
    for (int i = 0; i < 3; ++i) choice(sig_polarity(i), kPolarity[i], g_settings.polarity_mode == i);
    choice(sig_polarity(3), kCharset[g_settings.charset < 5 ? g_settings.charset : 0], g_settings.charset != 0);
  });
}

void draw_signal() {
  static constexpr const char* kNames[4] = {"SYMBOLS", "STATUS", "PAGES", "SETUP"};
  const Snapshot& snapshot = live_snapshot();
  segments(kNames, static_cast<int>(g_signal_page));
  switch (g_signal_page) {
    case SignalPage::symbols: draw_sig_animated(); break;
    case SignalPage::status: draw_sig_status(snapshot.decoder_stats); draw_sig_health(snapshot.decoder_stats); break;
    case SignalPage::pages: draw_sig_messages(snapshot); break;
    case SignalPage::setup: draw_sig_controls(); break;
  }
  g_sig_keys = compute_sig_keys(snapshot);
}

void update_signal() {
  if (g_popup != PopupMode::none) return;
  const Snapshot& snapshot = live_snapshot();
  if (!g_sig_keys.valid) {
    compose(kBody, kBg, [] { draw_signal(); });
    return;
  }
  const SigKeys now = compute_sig_keys(snapshot);
  if (g_signal_page == SignalPage::status) {
    if (now.status != g_sig_keys.status) draw_sig_status(snapshot.decoder_stats);
    if (now.health != g_sig_keys.health) draw_sig_health(snapshot.decoder_stats);
  } else if (g_signal_page == SignalPage::pages) {
    if (now.msgs != g_sig_keys.msgs) draw_sig_messages(snapshot);
  } else if (now.ctl != g_sig_keys.ctl) {
    draw_sig_controls();
  }
  g_sig_keys = now;
}

// ---- Activity -----------------------------------------------------------------------------------------------------
void draw_activity_kpis() {
  const Stats& stats = live_snapshot().decoder_stats;
  const Rect first = kpi(0), last = kpi(3);
  compose({first.x, first.y, kBody.w, last.y + last.h - first.y}, kBg, [&] {
    const float valid = stats.codewords_total
        ? 100.0f * static_cast<float>(stats.codewords_valid) / static_cast<float>(stats.codewords_total) : 0.0f;
    static constexpr const char* kLabels[4] = {"TOTAL MESSAGES", "ACTIVE IDS", "VALID CODEWORDS", "UNCORRECTABLE"};
    const uint16_t colors[4] = {TFT_WHITE, TFT_WHITE, kGreen, kRed};
    for (int i = 0; i < 4; ++i) {
      char value[24];
      if (i == 0) snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(stats.messages_decoded));
      else if (i == 1) snprintf(value, sizeof(value), "%u", static_cast<unsigned>(live_snapshot().identity_count));
      else if (i == 2) snprintf(value, sizeof(value), "%.1f%%", static_cast<double>(valid));
      else snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(stats.codewords_uncorrectable));
      const Rect r = kpi(i);
      card(r);
      small(kLabels[i], r.x + 10, r.cy());
      text(value, r.x + r.w - 10, r.cy(), colors[i], 1, middle_right);
    }
  });
}

void draw_activity_types() {
  const Stats& stats = live_snapshot().decoder_stats;
  compose(kTypes, kBg, [&] {
    card(kTypes);
    small("MESSAGE TYPE DISTRIBUTION", kTypes.x + 10, kTypes.y + 12, kCyan);
    small("TAP TO CLOSE", kTypes.x + kTypes.w - 10, kTypes.y + 12, kYellow, middle_right);
    const uint32_t counts[3] = {stats.messages_alpha, stats.messages_numeric, stats.messages_tone_only};
    static constexpr const char* kLabels[3] = {"ALPHA", "NUMERIC", "TONE ONLY"};
    const uint16_t colors[3] = {kGreen, kCyan, kMuted};
    const uint32_t most = std::max({counts[0], counts[1], counts[2], uint32_t{1}});
    for (int i = 0; i < 3; ++i) {
      const int y = kTypes.y + 31 + i * 17;
      small(kLabels[i], kTypes.x + 10, y, TFT_WHITE);
      ink.fillRect(kTypes.x + 96, y - 6, std::max(static_cast<int>(static_cast<uint64_t>(counts[i]) * 280 / most), 2), 12,
                   colors[i]);
      char value[16];
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(counts[i]));
      small(value, kTypes.x + 384, y, TFT_WHITE);
    }
    if (stats.messages_decoded == 0) small("NO MESSAGES YET", kTypes.cx(), kTypes.y + 48, kMuted, middle_center);
  });
}

void draw_activity_top() {
  const Snapshot& snapshot = live_snapshot();
  compose(kTop, kBg, [&] {
    card(kTop);
    small("TOP CAPCODES", kTop.x + 10, kTop.y + 11, kCyan);
    if (snapshot.identity_count == 0) {
      text("NO CAPCODES OBSERVED YET", kTop.cx(), kTop.cy() + 6, kMuted, 1);
      return;
    }
    size_t order[kIdentityCapacity];
    const size_t count = std::min<size_t>(rank_capcodes(order), 8);
    uint32_t most = 1;
    for (size_t i = 0; i < count; ++i) most = std::max(most, snapshot.identities[order[i]].hit_count);
    for (size_t i = 0; i < count; ++i) {
      const IdentitySummary& id = snapshot.identities[order[i]];
      const int y = kTop.y + 26 + static_cast<int>(i) * 13;
      char value[16];
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(id.capcode));
      small_fit(id.alias[0] ? id.alias : value, kTop.x + 10, y, 150, TFT_WHITE);
      ink.fillRect(kTop.x + 168, y - 4, std::max(static_cast<int>(static_cast<uint64_t>(id.hit_count) * 208 / most), 2), 9,
                   kGreen);
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(id.hit_count));
      small(value, kTop.x + 384, y, TFT_WHITE);
    }
  });
}

void draw_activity_overlay() {
  draw_activity_kpis();
  draw_activity_types();
  draw_activity_top();
}

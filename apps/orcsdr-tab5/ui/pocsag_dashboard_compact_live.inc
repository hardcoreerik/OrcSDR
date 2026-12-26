// LIVE at 480x480: PAGES (newest and earlier pages), RECEIVER, WATCH (the eight monitored channels) and SCAN.

// Protocol, rate, function and age of the newest page; repainted alone every second while the page is young.
void draw_hero_detail(const DisplayMessage& m) {
  const Rect r{kHero.x + 150, kHero.y + 4, kHero.w - 160, 18};
  compose(r, kPanel, [&] {
    char age[16], detail[64];
    age_label(m.timestamp_ms, age, sizeof(age));
    snprintf(detail, sizeof(detail), "%s%u bps  FUNC %u  %s ago", m.is_flex ? "FLEX " : "", m.baud, m.function, age);
    small(detail, r.x + r.w, r.cy(), kMuted, middle_right);
  });
}

// The newest decoded page, or what the receiver is doing while there is none. Never invents a page.
void draw_hero_region(const Snapshot& snapshot) {
  compose(kHero, kBg, [&] {
    card(kHero);
    const int x = kHero.x + 18, right = kHero.x + kHero.w - 10, y = kHero.y;
    const auto accent = [&](uint16_t color) { ink.fillRoundRect(kHero.x + 6, y + 10, 5, kHero.h - 20, 2, color); };
    const Stats& stats = snapshot.decoder_stats;
    if (snapshot.scanning) {
      accent(kYellow);
      small("SCANNING FOR PAGERS", x, y + 14, kYellow);
      char value[40];
      snprintf(value, sizeof(value), "CHANNEL %u OF %u", static_cast<unsigned>(snapshot.scan_index + 1),
               static_cast<unsigned>(snapshot.scan_count));
      small(value, right, y + 14, kMuted, middle_right);
      snprintf(value, sizeof(value), "%.4f MHz", snapshot.scan_frequency_hz / 1000000.0);
      text(value, x, y + 58, TFT_WHITE, 3, middle_left);
      const int bar_w = right - x;
      ink.drawRoundRect(x, y + 96, bar_w, 14, 4, kBorder);
      const int fill = snapshot.scan_count
          ? static_cast<int>(static_cast<uint64_t>(snapshot.scan_index + 1) * (bar_w - 4) / snapshot.scan_count) : 0;
      if (fill > 0) ink.fillRoundRect(x + 2, y + 98, std::min(fill, bar_w - 4), 10, 2, kYellow);
      return;
    }
    small("NEWEST PAGE", x, y + 14, kCyan);
    if (snapshot.message_count == 0) {
      const bool locked = stats.lock == LockState::locked;
      accent(locked ? kGreen : kMuted);
      if (snapshot.db_match[0]) small_fit(snapshot.db_match, x + 110, y + 14, right - x - 110, kGreen);
      text(locked ? "LISTENING - SYNCED" : "WAITING FOR A PAGE", x, y + 56, locked ? kGreen : TFT_WHITE, 2, middle_left);
      char detail[96];
      snprintf(detail, sizeof(detail), "%lu batches synced   %lu codewords seen   %lu sync losses",
               static_cast<unsigned long>(stats.batches_synced), static_cast<unsigned long>(stats.codewords_total),
               static_cast<unsigned long>(stats.sync_losses));
      small_fit(detail, x, y + 100, right - x);
      return;
    }
    const DisplayMessage& m = snapshot.messages[0];
    accent(type_color(m));
    draw_hero_detail(m);
    draw_type_chip(x, y + 26, 108, 24, m);
    char code[24];
    snprintf(code, sizeof(code), "CAPCODE %lu", static_cast<unsigned long>(m.capcode));
    text(code, x + 118, y + 38, TFT_WHITE, 1, middle_left);
    uint16_t quality_color = kGreen;
    const char* quality = message_quality(m, &quality_color);
    small(quality, right, y + 38, quality_color, middle_right);
    const bool numeric = m.type == MessageType::numeric;
    const int size = numeric ? 3 : 1;
    set_text_font(ink, size, m.text);
    ink.setTextSize(1);
    char lines[3][kWrapLineCap];
    const size_t count = m.text_length ? wrap_text(m.text, right - x, numeric ? 1 : 3, lines) : 0;
    if (count == 0)
      text(m.type == MessageType::tone_only ? "TONE ONLY - no message" : "(no text)", x, y + 84, kMuted, 1, middle_left);
    for (size_t i = 0; i < count; ++i)
      text(lines[i], x, y + (numeric ? 88 : 64) + static_cast<int>(i) * 22, TFT_WHITE, size, middle_left);
  });
}

void draw_feed_age(const DisplayMessage& m, int row) {
  const Rect line = feed_row(row);
  const Rect r{line.x + line.w - 52, line.y + 7, 52, 20};
  compose(r, kPanel, [&] {
    char age[16];
    age_label(m.timestamp_ms, age, sizeof(age));
    small(age, r.x + r.w, r.cy(), kMuted, middle_right);
  });
}

void draw_feed_region(const Snapshot& snapshot) {
  compose(kFeed, kBg, [&] {
    card(kFeed);
    small("EARLIER PAGES", kFeed.x + 10, kFeed.y + 12, kCyan);
    char value[32];
    snprintf(value, sizeof(value), "%lu this session", static_cast<unsigned long>(snapshot.decoder_stats.messages_decoded));
    small(value, kFeed.x + kFeed.w - 10, kFeed.y + 12, kMuted, middle_right);
    for (int row = 0; row < kFeedRows; ++row) {
      const size_t index = static_cast<size_t>(row) + 1;   // 0 is the newest page above
      if (index >= snapshot.message_count || index >= kRecentMessageCapacity) break;
      const DisplayMessage& m = snapshot.messages[index];
      const Rect r = feed_row(row);
      if (row > 0) ink.drawFastHLine(r.x, r.y, r.w, kBorder);
      const uint16_t color = type_color(m);
      ink.fillRoundRect(r.x, r.cy() - 9, 80, 18, 9, kBg);
      ink.drawRoundRect(r.x, r.cy() - 9, 80, 18, 9, color);
      small(message_type_label(m), r.x + 40, r.cy(), color, middle_center);
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(m.capcode));
      small(value, r.x + 88, r.cy(), kCyan);
      preview(m.text_length ? m.text : (m.type == MessageType::tone_only ? "tone only" : "(no text)"), r.x + 172, r.cy(),
              r.w - 172 - 72, TFT_LIGHTGREY);
      uint16_t dot = kGreen;
      (void)message_quality(m, &dot);
      ink.fillCircle(r.x + r.w - 60, r.cy(), 5, dot);
      draw_feed_age(m, row);
    }
    if (snapshot.message_count <= 1)
      text(snapshot.message_count == 0 ? "Pages appear here as they are decoded" : "No earlier pages yet", kFeed.cx(),
           kFeed.cy() + 8, kMuted, 1);
  });
}

void draw_status_region(const Snapshot& snapshot) {
  compose(kStatus, kBg, [&] {
    const Stats& stats = snapshot.decoder_stats;
    const int x = kStatus.x + 12, right = kStatus.x + kStatus.w - 12, y = kStatus.y;
    card(kStatus);
    small("RECEIVER", x, y + 13, kCyan);
    ink.fillRoundRect(x, y + 26, 130, 30, 15, stats.lock == LockState::locked ? TFT_DARKGREEN : TFT_DARKGREY);
    text(lock_state_label(stats.lock), x + 65, y + 41, lock_state_color(stats.lock), 1);
    char value[40];
    if (stats.detected_baud) snprintf(value, sizeof(value), "%s%u bps", stats.is_flex ? "FLEX " : "", stats.detected_baud);
    else snprintf(value, sizeof(value), "-- bps");
    text(value, right, y + 41, TFT_WHITE, 2, middle_right);
    small("POLARITY", x, y + 74);
    text(stats.detected_baud ? (stats.inverted ? "INVERTED" : "NORMAL") : "--", x + 76, y + 74, TFT_WHITE, 1, middle_left);
    small("FILTER", x + 236, y + 74);
    text(stats.detected_baud ? (stats.narrow_filter ? "NARROW" : "WIDE") : "--", x + 292, y + 74, TFT_WHITE, 1, middle_left);
    // Share of the received power inside the channel filter: about 15% for noise alone, high for a signal on the channel.
    HealthRow rows[3];
    health_rows(stats, rows);
    small(rows[0].label, x, y + 98);
    snprintf(value, sizeof(value), "%.0f%%", static_cast<double>(rows[0].fraction * 100.0f));
    text(value, right, y + 97, TFT_WHITE, 1, middle_right);
    draw_bar(x, y + 110, right - x, rows[0].fraction, rows[0].color);
    struct Counter { const char* label; uint32_t value; uint16_t color; };
    const Counter counters[4] = {{"PAGES", stats.messages_decoded, TFT_WHITE},
                                 {"CLEAN", stats.codewords_valid, kGreen},
                                 {"FIXED", stats.codewords_corrected, kYellow},
                                 {"BAD", stats.codewords_uncorrectable, kRed}};
    for (int i = 0; i < 4; ++i) {
      const Rect r = cell({x, y + 126, right - x, 48}, i, 4);
      small(counters[i].label, r.cx(), r.y + 10, kMuted, middle_center);
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(counters[i].value));
      text(value, r.cx(), r.y + 32, counters[i].color, counters[i].value < 1000000u ? 2 : 1);
    }
  });
}

void draw_fec_region(const Snapshot& snapshot) {
  compose(kFec, kBg, [&] {
    const Stats& stats = snapshot.decoder_stats;
    card(kFec);
    small("LAST CODEWORDS", kFec.x + 12, kFec.y + 13, kCyan);
    if (stats.fec_history_count == 0) {
      text("none yet", kFec.cx(), kFec.y + 48, kMuted, 1);
      return;
    }
    const size_t count = std::min(stats.fec_history_count, Stats::kFecHistoryCapacity);
    const int bar_w = (kFec.w - 24) / static_cast<int>(Stats::kFecHistoryCapacity);
    for (size_t i = 0; i < count; ++i) {
      const uint8_t outcome = stats.fec_history[(stats.fec_history_write + Stats::kFecHistoryCapacity - count + i) %
                                                Stats::kFecHistoryCapacity];
      ink.fillRect(kFec.x + 12 + static_cast<int>(i) * bar_w, kFec.y + 26, bar_w - 1, kFec.h - 38,
                   outcome == 0 ? kGreen : outcome == 1 ? kYellow : kRed);
    }
  });
}

void draw_watch_region(const Snapshot& snapshot) {
  compose(kSub, kBg, [&] {
    const size_t count = g_channel_store ? std::min(g_channel_store->watchlist_count, kWatchlistDisplayCapacity)
                                         : std::min<size_t>(snapshot.watchlist_count, kWatchlistDisplayCapacity);
    char value[44];
    snprintf(value, sizeof(value), "MONITORING LIST (%u / 8 CH)", static_cast<unsigned>(count));
    text(value, kWatchTitle.x + 4, kWatchTitle.y + 14, kCyan, 1, middle_left);
    uint16_t hint_col = kMuted;
    watch_hint(count, value, sizeof(value), &hint_col);
    small(value, kWatchTitle.x + 4, kWatchTitle.y + 34, hint_col);
    btn(kWatchEdit, "EDIT", 0x0928, kCyan, kCyan);
    const uint32_t active_hz = current_channel_hz(snapshot);
    for (size_t i = 0; i < kWatchlistDisplayCapacity; ++i) {
      const Rect r = watch_chip(static_cast<int>(i));
      if (!g_channel_store || i >= count) {
        btn(r, "+ ADD CH", kBg, 0x2945, kMuted);
        continue;
      }
      const WatchlistChip& chip = g_channel_store->watchlist[i];
      const bool active = chip.freq_hz != 0 && chip.freq_hz == active_hz;
      const uint16_t tier = watch_tier_color(chip.tier);
      box(r, active ? (snapshot.scan_holding ? 0x0320 : 0x0928) : kBg,
          active ? (snapshot.scanning ? kYellow : kCyan) : (chip.tier >= 2 ? tier : kBorder));
      snprintf(value, sizeof(value), "%.4f", chip.freq_hz / 1000000.0);
      text(value, r.x + 10, r.y + 16, TFT_WHITE, 1, middle_left);
      watch_badge(chip, value, 12);
      small(value, r.x + r.w - 10, r.y + 16, tier, middle_right);
      if (chip.callsign[0]) snprintf(value, sizeof(value), "%s", chip.callsign);
      else snprintf(value, sizeof(value), "Slot %u", static_cast<unsigned>(i + 1));
      small(value, r.x + 10, r.y + 37, active ? kCyan : TFT_LIGHTGREY);
    }
  });
}

void draw_scan_region(const Snapshot& snapshot) {
  compose(kSub, kBg, [&] {
    small("SCAN & MONITOR", kScanTitle.x + 4, kScanTitle.cy(), kCyan);
    small("1-4 FAST / 8 MAX", kScanTitle.x + kScanTitle.w - 4, kScanTitle.cy(), kMuted, middle_right);
    const bool scanning = snapshot.scanning, watch = snapshot.monitor_mode == 1;
    const bool single = !(scanning && snapshot.monitor_mode == 2) && !watch;
    char value[64];
    choice(scan_mode(0), "SINGLE", single);
    snprintf(value, sizeof(value), "WATCH (%u)", static_cast<unsigned>(snapshot.watchlist_count));
    btn(scan_mode(1), value, watch ? 0x0320 : kBg, watch ? kGreen : (snapshot.watchlist_count > 0 ? kBorder : kMuted),
        watch ? kGreen : TFT_LIGHTGREY);
    if (scanning) snprintf(value, sizeof(value), "STOP %u/%u", static_cast<unsigned>(snapshot.scan_index + 1),
                           static_cast<unsigned>(std::max<size_t>(1, snapshot.scan_count)));
    else snprintf(value, sizeof(value), "DISCOVER");
    btn(scan_mode(2), value, scanning ? kRed : TFT_DARKCYAN, scanning ? kRed : TFT_DARKCYAN, TFT_WHITE);
    uint16_t note_col = kMuted;
    scan_note(snapshot, value, sizeof(value), &note_col);
    preview(value, kScanNote.x + 4, kScanNote.cy(), kScanNote.w - 8, note_col);
    choice(scan_more(0), snapshot.scan_multipass ? "MULTI: ON" : "MULTI: OFF", snapshot.scan_multipass);
    const bool verified = snapshot.verified_count > 0;
    if (verified) snprintf(value, sizeof(value), "VERIFIED (%u)", static_cast<unsigned>(snapshot.verified_count));
    else snprintf(value, sizeof(value), "CHANNELS (%u)", static_cast<unsigned>(snapshot.candidate_count));
    btn(scan_more(1), value, verified ? 0x0320 : kBg, verified ? kGreen : kCyan, verified ? kGreen : kCyan);
  });
}

void draw_live() {
  static constexpr const char* kNames[4] = {"PAGES", "RECEIVER", "WATCH", "SCAN"};
  const Snapshot& snapshot = live_snapshot();
  segments(kNames, static_cast<int>(g_live_page));
  switch (g_live_page) {
    case LivePage::pages: draw_hero_region(snapshot); draw_feed_region(snapshot); break;
    case LivePage::receiver: draw_status_region(snapshot); draw_fec_region(snapshot); break;
    case LivePage::watch: draw_watch_region(snapshot); break;
    case LivePage::scan: draw_scan_region(snapshot); break;
  }
  g_live_keys = compute_live_keys(snapshot);
}

// Live tick: repaint only what changed on the part that is showing.
void update_live() {
  const Snapshot& snapshot = live_snapshot();
  if (!g_live_keys.valid) {
    compose(kBody, kBg, [] { draw_live(); });
    return;
  }
  const LiveKeys now = compute_live_keys(snapshot);
  switch (g_live_page) {
    case LivePage::pages:
      if (now.hero != g_live_keys.hero) draw_hero_region(snapshot);
      else if (now.hero_age != g_live_keys.hero_age && !snapshot.scanning && snapshot.message_count)
        draw_hero_detail(snapshot.messages[0]);
      if (now.feed != g_live_keys.feed) {
        draw_feed_region(snapshot);
      } else {
        for (int row = 0; row < kFeedRows; ++row)
          if (now.feed_ages[row] != g_live_keys.feed_ages[row] && static_cast<size_t>(row) + 1 < snapshot.message_count)
            draw_feed_age(snapshot.messages[row + 1], row);
      }
      break;
    case LivePage::receiver:
      if (now.status != g_live_keys.status) draw_status_region(snapshot);
      if (now.fec != g_live_keys.fec) draw_fec_region(snapshot);
      break;
    case LivePage::watch:
      if (now.watch != g_live_keys.watch) draw_watch_region(snapshot);
      break;
    case LivePage::scan:
      if (now.scan != g_live_keys.scan) draw_scan_region(snapshot);
      break;
  }
  g_live_keys = now;
}

// CHANNELS at 480x480: the channel list, its options (scope, filter, FCC services, sort, dwell, save) and one channel's details.

const char* channel_filter_label(ChannelFilter f) {
  static constexpr const char* kNames[4] = {"ALL", "VERIFIED", "ACTIVE", "HIDDEN"};
  return kNames[static_cast<uint8_t>(f) & 3u];
}

void draw_channels_options(const Snapshot& snapshot, size_t total, size_t verified, size_t hidden) {
  const bool can_save = g_channel_store && g_channel_store->count > 0;
  btn(option_top(0), "< DONE", 0x18E3, kBorder, TFT_WHITE);
  btn(option_top(1), "SAVE SD", can_save ? 0x0320 : kBg, can_save ? kGreen : kBorder, can_save ? kGreen : kMuted);
  btn_value(option_top(2), "DWELL", dwell_label_text(snapshot.dwell_preset), kCyan);
  small("SCOPE", kScopeLabel.x + 4, kScopeLabel.cy());
  for (int i = 0; i < kScopeCount; ++i) choice(scope_button(i), kScopeNames[i], snapshot.discover_scope == i);
  small("SHOW", kShowLabel.x + 4, kShowLabel.cy());
  char value[96];
  choice(chan_filter(0), "ALL", g_chan_filter == ChannelFilter::all);
  snprintf(value, sizeof(value), "VERIFIED (%u)", static_cast<unsigned>(verified));
  choice(chan_filter(1), value, g_chan_filter == ChannelFilter::verified, 0x0320, kGreen);
  choice(chan_filter(2), "ACTIVE", g_chan_filter == ChannelFilter::active);
  snprintf(value, sizeof(value), "HIDDEN (%u)", static_cast<unsigned>(hidden));
  choice(chan_filter(3), value, g_chan_filter == ChannelFilter::hidden, 0x4200, kYellow);
  const bool paging = snapshot.paging_only;
  btn(option_more(0), paging ? "FCC: PAGING ONLY" : "FCC: ALL SERVICES", paging ? 0x0320 : 0x4200,
      paging ? kGreen : kYellow, paging ? kGreen : kYellow);
  btn(option_more(1), channel_sort_label(g_chan_sort), 0x0928, kCyan, kCyan);
  uint16_t color = kMuted;
  channels_status(snapshot, total, value, sizeof(value), &color);
  small_fit(value, kOptionStatus.x + 4, kOptionStatus.cy(), kOptionStatus.w - 8, color);
}

void draw_channels_row(const Snapshot& snapshot, int r, const size_t* visible, size_t total) {
  const Rect b = list_row(r);
  compose(b, kBg, [&] {
    const size_t i = g_channels_page * static_cast<size_t>(kChanRowsPerPage) + static_cast<size_t>(r);
    if (!g_channel_store || i >= total) {
      if (total == 0 && r == 1) small(channels_empty_text(), b.cx(), b.cy(), kMuted, middle_center);
      return;
    }
    const ChannelRow& row = g_channel_store->rows[visible[i]];
    const bool active = row.freq_hz == (snapshot.burst_ddc_hz ? snapshot.burst_ddc_hz : current_channel_hz(snapshot));
    box(b, active ? 0x08a4 : kPanel, row.hidden ? kYellow : (active ? (snapshot.scanning ? kYellow : kCyan) : kBorder));
    box({b.x + 6, b.y + 6, 40, b.h - 12}, row.in_watchlist ? 0x0320 : 0x18E3, row.in_watchlist ? kGreen : kBorder);
    text(row.in_watchlist ? "*" : "+", b.x + 26, b.cy(), row.in_watchlist ? kYellow : TFT_LIGHTGREY, 2);
    const int x = b.x + 56, right = b.x + b.w - 10, y1 = b.y + 14, y2 = b.y + 36;
    char value[64];
    snprintf(value, sizeof(value), "%.4f MHz", row.freq_hz / 1000000.0);
    text(value, x, y1, TFT_WHITE, 1, middle_left);
    char state[24];
    uint16_t color = kMuted;
    const bool unscanned = channel_status(row, state, sizeof(state), &color);
    ink.fillRoundRect(right - 110, y1 - 9, 110, 18, 9, kBg);
    ink.drawRoundRect(right - 110, y1 - 9, 110, 18, 9, color);
    small(state, right - 55, y1, unscanned ? kMuted : color, middle_center);
    channel_activity(row, state, sizeof(state), &color);
    small(state, right, y2, color, middle_right);
    const int activity_w = ink.textWidth(state);
    channel_description(row, value, sizeof(value));
    preview(value, x, y2, right - x - activity_w - 10, (row.custom_label || row.callsign[0]) ? kCyan : TFT_LIGHTGREY);
  });
}

void draw_channels_tools(const Snapshot& snapshot) {
  compose(kTools, kBg, [&] {
    const bool scan_on = snapshot.scanning && !snapshot.burst_watch;
    btn(kChanScan, scan_on ? "STOP" : "SCAN ALL", scan_on ? 0x4000 : TFT_DARKCYAN, scan_on ? kRed : kCyan, TFT_WHITE);
    btn(kChanBurst, snapshot.burst_rate_sps >= 3000000u ? "BURST 3.1M" : "BURST 2.3M", snapshot.burst_watch ? 0x4200 : 0x0928,
        snapshot.burst_watch ? kYellow : kCyan, snapshot.burst_watch ? kYellow : TFT_WHITE);
    char value[40];
    snprintf(value, sizeof(value), "%s - %s", kScopeNames[snapshot.discover_scope < kScopeCount ? snapshot.discover_scope : 0],
             channel_filter_label(g_chan_filter));
    btn_value(kChanOptions, "SCOPE, FILTER, SORT, SAVE", value, kCyan);
  });
}

void draw_channels_nav(const Snapshot& snapshot, size_t total, size_t pages) {
  compose({kNavPrev.x, kNavPrev.y, kBody.w, kNavPrev.h}, kBg, [&] {
    arrow(kNavPrev, "<", g_channels_page > 0);
    arrow(kNavNext, ">", g_channels_page + 1 < pages);
    char value[96];
    snprintf(value, sizeof(value), "%u ch (p.%u/%u)", static_cast<unsigned>(total), static_cast<unsigned>(g_channels_page + 1),
             static_cast<unsigned>(pages));
    text(value, kNavCenter.cx(), kNavCenter.y + 14, kCyan, 1);
    uint16_t color = kMuted;
    channels_status(snapshot, total, value, sizeof(value), &color);
    small_font(value);
    const int width = std::min(ink.textWidth(value), kNavCenter.w);
    small_fit(value, kNavCenter.cx() - width / 2, kNavCenter.y + 33, kNavCenter.w, color);
  });
}

// Everything below the strip except an open channel's details.
void draw_channels_view() {
  if (g_info_open) return;
  const Snapshot& snapshot = live_snapshot();
  size_t visible[kChannelListCapacity]{};
  size_t verified = 0, hidden = 0;
  const size_t total = collect_visible_channels(visible, kChannelListCapacity, &verified, &hidden);
  const size_t pages = std::max<size_t>(1, (total + kChanRowsPerPage - 1) / kChanRowsPerPage);
  if (g_channels_page >= pages) g_channels_page = pages - 1;
  compose(kBody, kBg, [&] {
    if (g_chan_menu) {
      draw_channels_options(snapshot, total, verified, hidden);
      return;
    }
    draw_channels_tools(snapshot);
    for (int r = 0; r < kChanRowsPerPage; ++r) draw_channels_row(snapshot, r, visible, total);
    draw_channels_nav(snapshot, total, pages);
  });
  g_chan_keys = compute_chan_keys(snapshot);
}

void draw_channel_detail_popup() {
  const int index = find_channel_row_index(g_popup_channel_hz);
  if (index < 0) {
    g_popup = PopupMode::none;
    g_popup_channel_hz = 0;
    draw_channels_view();
    return;
  }
  const ChannelRow& row = g_channel_store->rows[index];
  compose(kBody, kBg, [&] {
    card(kChanFacts);
    const int x = kChanFacts.x + 12, right = kChanFacts.x + kChanFacts.w - 12, y = kChanFacts.y;
    char value[96];
    small("CHANNEL DETAILS", x, y + 16, kCyan);
    snprintf(value, sizeof(value), "%.4f MHz", row.freq_hz / 1000000.0);
    text(value, right - 98, y + 16, TFT_WHITE, 1, middle_right);
    const uint8_t badge = effective_badge(row);
    const uint16_t color = row.hidden ? kYellow : chan_badge_color(badge);
    ink.fillRoundRect(right - 88, y + 6, 88, 20, 10, kBg);
    ink.drawRoundRect(right - 88, y + 6, 88, 20, 10, color);
    small(row.hidden ? "HIDDEN" : chan_badge_text(badge), right - 44, y + 16, color, middle_center);
    snprintf(value, sizeof(value), "%s%s", row.label[0] ? row.label : "Candidate", row.custom_label ? " [CUSTOM]" : "");
    preview(value, x, y + 42, right - x, kCyan);
    snprintf(value, sizeof(value), "CALLSIGN: %s   |   FCC SVC: %s (%s)", row.callsign[0] ? row.callsign : "--",
             row.service_code[0] ? row.service_code : "--", channel_svc_desc(row.service_code));
    small_fit(value, x, y + 64, right - x, TFT_WHITE);
    snprintf(value, sizeof(value), "PROTO: %s   |   VALID: %lu", (row.protocol_mask == 3) ? "FLEX+POCSAG"
             : (row.protocol_mask & 2) ? "FLEX" : (row.protocol_mask & 1) ? "POCSAG" : "Untested",
             static_cast<unsigned long>(row.valid));
    small_fit(value, x, y + 82, right - x, kGreen);
    snprintf(value, sizeof(value), "PLAIN: %lu   |   ENC: %lu   |   PASSES: %u", static_cast<unsigned long>(row.plain_messages),
             static_cast<unsigned long>(row.encrypted_messages), static_cast<unsigned>(row.passes));
    small_fit(value, x, y + 100, right - x, kGreen);
    snprintf(value, sizeof(value), "SIGNAL: %u%% RF   |   PEAK: %.1f dBFS   |   %s", static_cast<unsigned>(row.peak_ratio_pct),
             static_cast<double>(row.peak_dbfs_x10) / 10.0, row.hidden ? "HIDDEN FROM LIST" : "VISIBLE");
    small_fit(value, x, y + 118, right - x, row.hidden ? kYellow : kMuted);

    box(kChanNotes, kBg, kBorder);
    snprintf(value, sizeof(value), "NOTES: %s", row.notes[0] ? row.notes : "(none - tap NOTES to add)");
    preview(value, kChanNotes.x + 10, kChanNotes.cy(), kChanNotes.w - 20, row.notes[0] ? TFT_WHITE : kMuted);
    small("Auto-saves to /orcsdr/pocsag_channels.csv", kChanSaves.cx(), kChanSaves.cy(), kMuted, middle_center);

    btn(chan_action(0), "TUNE / LISTEN", 0x0320, kGreen, TFT_WHITE);
    btn(chan_action(1), row.in_watchlist ? "REMOVE WATCH" : "+ WATCHLIST", row.in_watchlist ? 0x4200 : 0x0928,
        row.in_watchlist ? kYellow : kCyan, row.in_watchlist ? kYellow : TFT_WHITE);
    btn(chan_action(2), "RENAME", 0x0928, kCyan, TFT_WHITE);
    btn(chan_action(3), "NOTES", 0x0928, kCyan, TFT_WHITE);
    btn(chan_action(4), row.hidden ? "UNHIDE CHANNEL" : "HIDE CHANNEL", row.hidden ? 0x0320 : 0x4000,
        row.hidden ? kGreen : kYellow, row.hidden ? kGreen : kYellow);
    btn(chan_action(5), "CLOSE", 0x18E3, kBorder, TFT_WHITE);
  });
}

void update_channels_view() {
  const Snapshot& snapshot = live_snapshot();
  const ChanKeys now = compute_chan_keys(snapshot);
  if (g_popup == PopupMode::channel_detail) {
    const bool changed = !g_chan_keys.valid || now.popup != g_chan_keys.popup;
    g_chan_keys = now;
    if (changed) draw_channel_detail_popup();
    return;
  }
  const bool bar = now.bar != g_chan_keys.bar, scope = now.scope != g_chan_keys.scope, filter = now.filter != g_chan_keys.filter;
  if (!g_chan_keys.valid || (g_chan_menu && (bar || scope || filter))) {
    draw_channels_view();
    return;
  }
  if (!g_chan_menu) {
    size_t visible[kChannelListCapacity]{};
    const size_t total = collect_visible_channels(visible, kChannelListCapacity);
    const size_t pages = std::max<size_t>(1, (total + kChanRowsPerPage - 1) / kChanRowsPerPage);
    if (g_channels_page >= pages) {   // the list got shorter: another page of it is showing
      draw_channels_view();
      return;
    }
    if (bar || scope || filter) {
      draw_channels_tools(snapshot);
      draw_channels_nav(snapshot, total, pages);
    }
    for (int r = 0; r < kChanRowsPerPage; ++r)
      if (now.rows[r] != g_chan_keys.rows[r] || (total == 0 && filter)) draw_channels_row(snapshot, r, visible, total);
  }
  g_chan_keys = now;
}

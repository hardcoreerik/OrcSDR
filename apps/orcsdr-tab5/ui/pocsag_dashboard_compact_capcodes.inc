// CAPCODES at 480x480: the list, and one capcode's details over it.

// Keeps the open details on the capcode they were opened for when the list is reordered; closes them when it has gone.
void sync_capcode_detail() {
  if (!g_cap_detail) return;
  size_t src_count = 0;
  const IdentitySummary* src = capcode_source(&src_count);
  size_t filtered[kCapcodeListCapacity]{};
  const size_t total = collect_filtered_capcodes(live_snapshot(), filtered, kCapcodeListCapacity);
  for (size_t i = 0; i < total; ++i) {
    const IdentitySummary& id = src[filtered[i]];
    if (id.capcode != g_cap_code || id.frequency_hz != g_cap_hz) continue;
    g_selected_id = i;
    g_capcode_page = i / kCapRowsPerPage;
    return;
  }
  g_cap_detail = false;
  g_card_keys.first = 0;
}

void draw_ids_detail(const IdentitySummary& id) {
  const Snapshot& snapshot = live_snapshot();
  btn(kBack, "< BACK", 0x18E3, kBorder, TFT_WHITE);
  small("CAPCODE DETAILS", kSubTitle.x + 4, kSubTitle.y + 9, kCyan);
  preview(id.alias[0] ? id.alias : "Unassigned pager", kSubTitle.x + 4, kSubTitle.y + 31, kSubTitle.w - 8, kCyan, 2);
  card(kCapFacts);
  const int x = kCapFacts.x + 12;
  char value[80];
  if (id.frequency_hz > 0)
    snprintf(value, sizeof(value), "CAPCODE %lu   |   %.4f MHz", static_cast<unsigned long>(id.capcode),
             id.frequency_hz / 1000000.0);
  else
    snprintf(value, sizeof(value), "CAPCODE %lu   |   Freq --", static_cast<unsigned long>(id.capcode));
  preview(value, x, kCapFacts.y + 18, kCapFacts.w - 24);
  snprintf(value, sizeof(value), "GROUP: %s   |   HITS: %lu", id.group[0] ? id.group : "Unassigned",
           static_cast<unsigned long>(id.hit_count));
  preview(value, x, kCapFacts.y + 47, kCapFacts.w - 24, kMuted);
  const char* state = id.muted ? "MUTED" : (id.watched ? "WATCHED" : "NORMAL");
  if (id.last_seen_ms > 0)
    snprintf(value, sizeof(value), "LAST SEEN: %lu s ago   |   %s",
             static_cast<unsigned long>((millis() - static_cast<uint32_t>(id.last_seen_ms)) / 1000), state);
  else
    snprintf(value, sizeof(value), "SAVED ON SD   |   %s", state);
  preview(value, x, kCapFacts.y + 76, kCapFacts.w - 24, id.muted ? kRed : (id.watched ? kYellow : kGreen));

  btn(cap_action(0), "ALIAS", 0x0928, kCyan, TFT_WHITE);
  btn(cap_action(1), "GROUP", 0x0928, kCyan, TFT_WHITE);
  btn(cap_action(2), id.watched ? "WATCHING" : "WATCH", id.watched ? 0x0320 : 0x18E3, id.watched ? kGreen : kBorder,
      id.watched ? kYellow : TFT_WHITE);
  btn(kCapMute, id.muted ? "MUTED" : "MUTE", id.muted ? 0x4000 : 0x18E3, id.muted ? kRed : kBorder,
      id.muted ? kRed : TFT_WHITE);
  btn(kCapView, "VIEW PAGES FOR THIS CAPCODE", 0x0928, kCyan, kCyan);

  small("LATEST MESSAGE IN SESSION", kCapLatest.x + 4, kCapLatest.y + 9, kCyan);
  for (size_t i = 0; i < snapshot.message_count; ++i) {
    const DisplayMessage& m = snapshot.messages[i];
    if (m.capcode != id.capcode) continue;
    set_text_font(ink, 1, m.text);
    ink.setTextSize(1);
    char lines[2][kWrapLineCap];
    const size_t count = wrap_text(m.text, kCapLatest.w - 8, 2, lines);
    for (size_t n = 0; n < count; ++n)
      text(lines[n], kCapLatest.x + 4, kCapLatest.y + 30 + static_cast<int>(n) * 21, TFT_WHITE, 1, middle_left);
    return;
  }
  text("No message retained in recent history", kCapLatest.x + 4, kCapLatest.y + 32, kMuted, 1, middle_left);
}

void draw_capcodes() {
  sync_capcode_detail();
  size_t src_count = 0;
  const IdentitySummary* src = capcode_source(&src_count);
  size_t filtered[kCapcodeListCapacity]{};
  const size_t total = collect_filtered_capcodes(live_snapshot(), filtered, kCapcodeListCapacity);
  const size_t pages = std::max<size_t>(1, (total + kCapRowsPerPage - 1) / kCapRowsPerPage);
  if (g_capcode_page >= pages) g_capcode_page = pages - 1;
  if (total > 0 && g_selected_id >= total) g_selected_id = total - 1;
  compose(kBody, kBg, [&] {
    if (g_cap_detail && total > 0) {
      draw_ids_detail(src[filtered[g_selected_id]]);
      return;
    }
    if (g_painted) std::fill(std::begin(g_painted->ids), std::end(g_painted->ids), 0u);
    if (!total)
      text(g_capcode_this_freq ? "No capcodes on this frequency" : "No pager IDs received yet", kBody.cx(), 232, kMuted, 1);
    for (int r = 0; r < kCapRowsPerPage; ++r) {
      const size_t i = g_capcode_page * kCapRowsPerPage + static_cast<size_t>(r);
      if (i >= total) break;
      const IdentitySummary& id = src[filtered[i]];
      const Rect b = cap_row(r);
      const bool selected = i == g_selected_id;
      box(b, selected ? 0x0928 : kPanel, selected ? kCyan : kBorder);
      if (g_painted) g_painted->ids[r] = id.capcode;
      char value[24];
      snprintf(value, sizeof(value), "%s%lu", id.watched ? "* " : (id.muted ? "M " : ""), static_cast<unsigned long>(id.capcode));
      text(value, b.x + 10, b.y + 14, id.muted ? kMuted : (id.watched ? kYellow : TFT_WHITE), 1, middle_left);
      snprintf(value, sizeof(value), "%lu hits", static_cast<unsigned long>(id.hit_count));
      text(value, b.x + b.w - 10, b.y + 14, kGreen, 1, middle_right);
      preview(id.alias[0] ? id.alias : "Unassigned", b.x + 10, b.y + 35, 300, id.alias[0] ? kCyan : kMuted);
      if (id.frequency_hz > 0) snprintf(value, sizeof(value), "%.4f MHz", id.frequency_hz / 1000000.0);
      else snprintf(value, sizeof(value), "--");
      small(value, b.x + b.w - 10, b.y + 36, kMuted, middle_right);
    }
    arrow(kCapPrev, "<", g_capcode_page > 0);
    arrow(kCapNext, ">", g_capcode_page + 1 < pages);
    btn(kCapFreq, g_capcode_this_freq ? "THIS FREQ" : "ALL FREQS", g_capcode_this_freq ? 0x0928 : 0x18E3,
        g_capcode_this_freq ? kCyan : kBorder, g_capcode_this_freq ? kCyan : TFT_WHITE);
    char value[32];
    snprintf(value, sizeof(value), "CAPCODES (%u)", static_cast<unsigned>(total));
    text(value, kCapLabel.cx(), kCapLabel.y + 14, kCyan, 1);
    snprintf(value, sizeof(value), "%u / %u", static_cast<unsigned>(g_capcode_page + 1), static_cast<unsigned>(pages));
    small(value, kCapLabel.cx(), kCapLabel.y + 33, kMuted, middle_center);
  });
}

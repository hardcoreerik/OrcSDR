// 480x480 ACARS: LIVE, AIRCRAFT, ARCHIVE and the message detail page. Included by acars_compact.cpp.

// ---- LIVE
void live_status_cards(const Snapshot& s) {
  const Rect& st = kLiveStatus;
  card(st);
  line({st.x + 14, st.y + 8, st.w - 28, 26}, "STATUS", kCyan, kTitle, middle_left, kPanel);
  char value[40], mhz[16];
  auto row_at = [&](int i) { return Rect{st.x + 14, st.y + 36 + i * 25, st.w - 28, 24}; };
  pair(row_at(0), "RECEIVER", receiver_short(s.receiver), receiver_color(s.receiver));
  fmt_mhz(mhz, sizeof(mhz), s.requested_hz);
  std::snprintf(value, sizeof(value), "%s MHz (REQ)", mhz);
  pair(row_at(1), "FREQUENCY", value);
  std::snprintf(value, sizeof(value), "%u / %u", static_cast<unsigned>(s.messages_held), static_cast<unsigned>(kHistoryCapacity));
  pair(row_at(2), "RECENT HELD", value);
  std::snprintf(value, sizeof(value), "%u", static_cast<unsigned>(s.messages_total));
  pair(row_at(3), "CRC VERIFIED", value, kGreen);
  std::snprintf(value, sizeof(value), "%u", static_cast<unsigned>(s.corrected_total));
  pair(row_at(4), "VERIFIED REPAIRS", value, s.corrected_total ? kAmber : kMuted);

  const bool demo = s.source == SourceKind::demo, running = s.receiver == ReceiverState::running;
  const Rect& nt = kLiveNotice;
  if (!due(Signature().add(demo).add(running))) return;
  M5.Display.fillRoundRect(nt.x, nt.y, nt.w, nt.h, 10, kPanel);
  M5.Display.drawRoundRect(nt.x, nt.y, nt.w, nt.h, 10, demo ? kAmber : kBorder);
  cui::text(demo ? "DEMO DATA" : running ? "LISTENING" : "NO RECEIVER FEED", nt.x + 14, nt.y + 20,
            demo || !running ? kAmber : kGreen, kTitle, middle_left);
  paragraph(demo      ? "Synthetic records for previewing this screen. Not RF, never archived or sent anywhere."
            : running ? "Single-channel decoder. Rows are CRC-verified blocks only."
                      : "The native decoder is not attached to a receiver yet. Preview this screen with SETUP > DEMO MODE.",
            nt.x + 14, nt.y + 46, nt.w - 28, 22, 3, kMuted, kBody);
}

void draw_live(const Snapshot& s) {
  const size_t first = first_shown(&g_pages.live_row, s.message_count);
  const size_t shown = std::min(kRows, s.message_count - first), at = s.message_offset + first;
  const bool demo = s.source == SourceKind::demo;
  if (g_pages.live_status) {
    live_status_cards(s);
  } else {
    char range[80];
    std::snprintf(range, sizeof(range), "MESSAGES  %u-%u of %u%s", static_cast<unsigned>(shown ? at + 1 : 0),
                  static_cast<unsigned>(at + shown), static_cast<unsigned>(s.matching_count),
                  s.prefs.filter == MessageFilter::corrected_only ? "  (REPAIRED ONLY)" : "");
    line(kHead, range, kCyan);
    if (s.message_count == 0)
      empty_list(kList, demo ? "NO MESSAGES IN THIS DEMO SCENARIO" : "NO MESSAGES YET",
                 demo ? "Synthetic scenario: EMPTY"
                 : s.receiver == ReceiverState::running ? "Listening - no CRC-verified block decoded yet"
                                                        : receiver_text(s.receiver));
    else
      for (size_t i = 0; i < kRows; ++i)
        message_row(row(static_cast<int>(i)), static_cast<int>(i), i < shown ? &s.messages[first + i] : nullptr,
                    s.prefs.highlight_corrected, {});
  }
  button(foot(0), "NEWER", false, !g_pages.live_status && at > 0);
  button(foot(1), "OLDER", false, !g_pages.live_status && at + shown < s.matching_count);
  button(foot(2), g_pages.live_status ? "MESSAGES" : "STATUS", g_pages.live_status);
}

Action touch_live(int x, int y) {
  if (foot(2).contains(x, y)) {
    g_pages.live_status = !g_pages.live_status;
    g_dirty = true;
    return {ActionKind::changed, 0};
  }
  if (g_pages.live_status) return {};
  if (foot(0).contains(x, y) || foot(1).contains(x, y)) {
    move_list(&g_pages.live_row, foot(1).contains(x, y), false);
    return {ActionKind::changed, 0};
  }
  const size_t first = first_shown(&g_pages.live_row, g_model->snapshot().message_count);
  for (size_t i = 0; i < kRows; ++i)
    if (row(static_cast<int>(i)).contains(x, y)) return press(tab5::live_row(static_cast<int>(first + i)));
  return {};
}

// ---- AIRCRAFT
void aircraft_row(const Rect& r, int index, const AircraftRecord* a, bool selected, bool highlight) {
  Signature signature;
  if (a)
    signature.add(a->tail).add(a->flight).add(a->last_label).add(a->message_count).add(a->corrected_count)
        .add(a->last_seen_ms).add(a->last_utc).add(a->time_valid).add(selected).add(highlight);
  if (!due(signature)) return;
  if (!a) { cui::clear(r); return; }
  cui::clear(r);
  M5.Display.fillRoundRect(r.x, r.y + 1, r.w, r.h - 2, 6, selected ? kSelected : index % 2 ? kPanel : kBg);
  if (selected) M5.Display.drawRoundRect(r.x, r.y + 1, r.w, r.h - 2, 6, kGreen);
  char value[24];
  cui::text_fit(a->tail[0] ? a->tail : "UNKNOWN", r.x + 10, r.cy(), 126, a->tail[0] ? kCyan : kMuted, a->tail[0] ? kTitle : kBody);
  cui::text("FLIGHT", r.x + 144, r.y + 11, kMuted, kSmall, middle_left);
  cui::text_fit(a->flight[0] ? a->flight : "--", r.x + 144, r.y + 30, 84, a->flight[0] ? TFT_WHITE : kMuted);
  cui::text("MSGS", r.x + 234, r.y + 11, kMuted, kSmall, middle_left);
  std::snprintf(value, sizeof(value), "%u", static_cast<unsigned>(a->message_count));
  cui::text_fit(value, r.x + 234, r.y + 30, 42, TFT_WHITE);
  cui::text("LAST", r.x + 280, r.y + 11, kMuted, kSmall, middle_left);
  cui::text(a->last_label[0] ? a->last_label : "--", r.x + 280, r.y + 30, TFT_WHITE, kBody, middle_left);
  cui::text("SEEN", r.x + 322, r.y + 11, kMuted, kSmall, middle_left);
  fmt_time(value, sizeof(value), a->time_valid, a->last_utc, a->last_seen_ms);
  cui::text(value, r.x + 322, r.y + 30, a->time_valid ? TFT_WHITE : kMuted, kSmall, middle_left);
  cui::text("REPAIRED", r.x + r.w - 6, r.y + 11, kMuted, kSmall, middle_right);
  std::snprintf(value, sizeof(value), "%u", static_cast<unsigned>(a->corrected_count));
  cui::text(value, r.x + r.w - 6, r.y + 30, a->corrected_count && highlight ? kAmber : kMuted, kBody, middle_right);
}

void draw_recent(const Snapshot& s) {
  char title[32];
  std::snprintf(title, sizeof(title), "RECENT: %s", g_ui->selected_tail()[0] ? g_ui->selected_tail() : "UNKNOWN");
  button(kBack, "< BACK");
  line(kRecentTitle, title, kCyan, kTitle);
  const MessageRecord* list[kAircraftRecentShown];
  const size_t n = g_model->aircraft_messages(g_ui->selected_tail(), list, kAircraftRecentShown);
  if (n == 0)
    empty_list(kRecentList, "", "No held messages for this aircraft");
  for (size_t j = 0; n && j < kAircraftRecentShown; ++j)
    message_row(recent_row(static_cast<int>(j)), static_cast<int>(j), j < n ? list[j] : nullptr, s.prefs.highlight_corrected,
                {.tail = false, .flight = false, .frequency = false, .interpreted = false});
  line(kRecentNote, "POSITION / ALTITUDE / ADS-B CORRELATION: NOT AVAILABLE", kMuted, kSmall);
}

void draw_aircraft(const Snapshot& s) {
  if (g_pages.recent) { draw_recent(s); return; }
  const size_t first = first_shown(&g_pages.aircraft_row, s.aircraft_count);
  const size_t shown = std::min(kRows, s.aircraft_count - first), at = s.aircraft_offset + first;
  char head[40];
  std::snprintf(head, sizeof(head), "%u AIRCRAFT", static_cast<unsigned>(s.aircraft_total));
  line(kHead, head, TFT_WHITE);
  if (s.aircraft_count == 0)
    empty_list(kList, "NO AIRCRAFT YET", "Aircraft appear after a CRC-verified block carries a tail");
  else
    for (size_t i = 0; i < kRows; ++i) {
      const AircraftRecord* a = i < shown ? &s.aircraft[first + i] : nullptr;
      const bool selected = a && g_ui->selected_tail()[0] && std::strcmp(a->tail, g_ui->selected_tail()) == 0;
      aircraft_row(row(static_cast<int>(i)), static_cast<int>(i), a, selected, s.prefs.highlight_corrected);
    }
  button(foot(0), s.prefs.sort == AircraftSort::recent ? "SORT: RECENT" : "SORT: MOST MSGS");
  button(foot(1), "UP", false, at > 0);
  button(foot(2), "DOWN", false, at + shown < s.aircraft_total);
}

Action touch_aircraft(int x, int y) {
  if (g_pages.recent) {
    if (kBack.contains(x, y)) {
      g_pages.recent = false;
      g_dirty = true;
      return {ActionKind::changed, 0};
    }
    for (int j = 0; j < static_cast<int>(kAircraftRecentShown); ++j)
      if (recent_row(j).contains(x, y)) return press(tab5::ac_msg_row(j));
    return {};
  }
  if (foot(0).contains(x, y)) {
    g_pages.aircraft_row = 0;        // the model starts a new order from the top
    return press(tab5::kAcSort);
  }
  if (foot(1).contains(x, y) || foot(2).contains(x, y)) {
    move_list(&g_pages.aircraft_row, foot(2).contains(x, y), true);
    return {ActionKind::changed, 0};
  }
  const Snapshot& s = g_model->snapshot();
  const size_t first = first_shown(&g_pages.aircraft_row, s.aircraft_count);
  for (size_t i = 0; i < kRows && first + i < s.aircraft_count; ++i)
    if (row(static_cast<int>(i)).contains(x, y)) {
      g_pages.recent = true;
      return press(tab5::ac_row(static_cast<int>(first + i)));
    }
  return {};
}

// ---- ARCHIVE
size_t archive_total() {
  size_t total = 0;
  const MessageRecord* one;
  if (g_model->archive_browsable()) (void)g_model->archive_query(g_ui->archive_query(), 0, &one, 1, &total);
  return total;
}

bool filtered() { return g_ui->archive_query().tail[0] || g_ui->archive_query().label[0]; }

void filter_boxes(const Snapshot& s, bool browsable, size_t total) {
  static constexpr const char* names[] = {"TAIL", "LABEL", "FLIGHT", "FREQUENCY", "TEXT SEARCH"};
  const ArchiveQuery& q = g_ui->archive_query();
  for (int i = 0; i < tab5::kArFilterCount; ++i) {
    const Rect r = filter(i);
    const bool enabled = browsable && i < 2;
    const char* chosen = i == 0 ? q.tail : q.label;
    const char* value = !enabled ? (browsable ? "PLANNED" : "NEEDS ARCHIVE") : chosen[0] ? chosen : "ANY";
    if (!due(Signature().add(value))) continue;
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, enabled ? kCyan : kDim);
    cui::text(names[i], r.x + 12, r.y + 16, kMuted, kSmall, middle_left);
    cui::text_fit(value, r.x + 12, r.y + 41, r.w - 24, enabled ? TFT_WHITE : kDim, kTitle);
  }
  button(filter(tab5::kArFilterCount), "CLEAR FILTERS", false, browsable && filtered());
  char result[48] = "";
  if (browsable) std::snprintf(result, sizeof(result), "%u MATCHING OF %u", static_cast<unsigned>(total),
                               static_cast<unsigned>(s.source == SourceKind::demo ? s.messages_held : s.archive_count));
  line(kFilterResult, result, kMuted, kBody, middle_center);
}

void draw_archive(const Snapshot& s) {
  const bool demo = s.source == SourceKind::demo;
  const bool browsable = demo || s.archive_available;
  const size_t total = archive_total();
  g_pages.archive_offset = std::min(g_pages.archive_offset, total > kRows ? total - kRows : 0);
  char head[64] = "ARCHIVE";
  const char* status = "";
  if (!demo && s.archive_available) {
    std::snprintf(head, sizeof(head), "SAVED BLOCKS  %u", static_cast<unsigned>(s.archive_count));
    if (g_model->archive()) status = g_model->archive()->status();
  }
  const bool saving = std::strcmp(status, "SAVING TO SD") == 0;
  line({kHead.x, kHead.y, demo ? kHead.w : 226, kHead.h}, demo ? "SYNTHETIC DEMO ARCHIVE - NOT STORED" : head,
       demo ? kAmber : kCyan);
  if (!demo) line({kHead.x + 230, kHead.y, kHead.w - 230, kHead.h}, status, saving ? kGreen : kAmber, kSmall, middle_right);
  size_t shown = 0;
  if (g_pages.filters) {
    filter_boxes(s, browsable, total);
  } else if (!browsable) {
    empty_list(kList, "ARCHIVE NOT AVAILABLE",
               "No archive source is attached. Messages are kept in memory only (last 48) and are lost at power-off.");
  } else if (total == 0) {
    empty_list(kList, "NO MATCHING MESSAGES", "", kMuted);
  } else {
    const MessageRecord* rows[kRows];
    size_t matches = 0;
    shown = g_model->archive_query(g_ui->archive_query(), g_pages.archive_offset, rows, kRows, &matches);
    for (size_t i = 0; i < kRows; ++i)
      message_row(row(static_cast<int>(i)), static_cast<int>(i), i < shown ? rows[i] : nullptr, s.prefs.highlight_corrected,
                  {.frequency = false, .crc_ok = false, .interpreted = false});
  }
  const bool list = !g_pages.filters && browsable;
  button(foot(0), "UP", false, list && g_pages.archive_offset > 0);
  button(foot(1), "DOWN", false, list && g_pages.archive_offset + shown < total);
  char label[24] = "FILTERS";
  const ArchiveQuery& q = g_ui->archive_query();
  if (g_pages.filters) std::snprintf(label, sizeof(label), "SHOW LIST");
  else if (filtered()) std::snprintf(label, sizeof(label), "%s / %s", q.tail[0] ? q.tail : "ANY", q.label[0] ? q.label : "ANY");
  button(foot(2), label, g_pages.filters || filtered());
}

Action touch_archive(int x, int y) {
  if (foot(2).contains(x, y)) {
    g_pages.filters = !g_pages.filters;
    g_dirty = true;
    return {ActionKind::changed, 0};
  }
  if (!g_model->archive_browsable()) return {};
  if (g_pages.filters) {
    for (int i = 0; i <= tab5::kArFilterCount; ++i)
      if (filter(i).contains(x, y)) {
        const Action action = press(i < tab5::kArFilterCount ? tab5::ar_filter(i) : tab5::kArClear);
        if (action.kind != ActionKind::none) g_pages.archive_offset = 0;
        return action;
      }
    return {};
  }
  const size_t total = archive_total(), last = total > kRows ? total - kRows : 0;
  size_t next = std::min(g_pages.archive_offset, last);
  if (foot(0).contains(x, y)) next -= std::min(next, kRows);
  else if (foot(1).contains(x, y)) next = std::min(next + kRows, last);
  if (next != g_pages.archive_offset) {
    g_pages.archive_offset = next;
    g_dirty = true;
    return {ActionKind::changed, 0};
  }
  // The list position is this screen's own, so the row is opened directly, as the Controller does for its rows.
  const MessageRecord* rows[kRows];
  const size_t n = g_model->archive_query(g_ui->archive_query(), next, rows, kRows, nullptr);
  for (size_t i = 0; i < n; ++i)
    if (row(static_cast<int>(i)).contains(x, y) && g_ui->open_detail(rows[i]->seq, *g_model)) return {ActionKind::changed, 0};
  return {};
}

// ---- message detail
void detail_decoded(const MessageRecord& m) {
  const Rect& r = kDetailBody;
  if (!due(Signature().add(m.seq).add(static_cast<int>(m.source)))) return;
  cui::clear({r.x + 2, r.y + 8, r.w - 4, r.h - 16}, kPanel);
  const int x = r.x + 12, w = r.w - 24;
  cui::text("APPLICATION INTERPRETATION", x, r.y + 18, kCyan, kSmall, middle_left);
  Interpretation interp;
  if (m.has_interpretation) {
    paragraph(m.interpretation, x, r.y + 44, w, 22, 7, TFT_WHITE, kBody);
  } else if (interpret(m, interp)) {
    cui::text_fit(interp.headline, x, r.y + 40, w, interp.decoded ? kGreen : kAmber, font_for(interp.headline, w));
    for (size_t i = 0, used = 0; i < interp.line_count; ++i)
      used += static_cast<size_t>(paragraph(interp.lines[i], x, r.y + 64 + static_cast<int>(used) * 19, w, 19, 2, TFT_WHITE, kBody));
  } else {
    paragraph("NOT SUPPLIED. This label or text layout is not understood yet, so the text is shown exactly as received under "
              "RAW TEXT.", x, r.y + 44, w, 22, 7, kMuted, kBody);
  }
}

void detail_raw(const Snapshot& s, const MessageRecord& m) {
  char title[48];
  std::snprintf(title, sizeof(title), "RAW TEXT (%s, %u BYTES)", s.prefs.format == TextFormat::plain ? "PLAIN" : "ESCAPED",
                m.text_length);
  line(kRawTitle, title, kCyan, font_for(title, kRawTitle.w), middle_left, kPanel);
  const size_t top = g_ui->detail_line();
  button(kRawUp, "UP", false, top > 0);
  button(kRawDown, "DOWN", false, g_ui->detail_line_count() > top + static_cast<size_t>(tab5::kDetailLines));
  if (!due(Signature().add(m.seq).add(static_cast<int>(m.source)).add(top).add(s.prefs.show_raw_text))) return;
  cui::clear(kRawText, kPanel);
  const char* note = !s.prefs.show_raw_text ? "RAW TEXT HIDDEN (SETUP > RAW TEXT)"
                     : g_ui->detail_text_length() ? nullptr : m.has_text ? "(EMPTY)" : "NO TEXT IN THIS BLOCK";
  if (note) { cui::text(note, kRawText.x, kRawText.y + 14, kMuted, kBody, middle_left); return; }
  M5.Display.setFont(&fonts::AsciiFont8x16);
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextColor(TFT_WHITE);
  for (int i = 0; i < tab5::kDetailLines; ++i) {
    const char* start;
    size_t length;
    if (!g_ui->detail_line_at(top + static_cast<size_t>(i), &start, &length)) break;
    char text[tab5::kDetailCols + 1];
    std::memcpy(text, start, length);
    text[length] = '\0';
    M5.Display.drawString(text, kRawText.x, kRawText.y + i * kRawLineH);
  }
  M5.Display.setFont(nullptr);
}

void detail_fields(const MessageRecord& m) {
  int index = 0;
  auto field = [&](const char* name, const char* value, uint16_t color = TFT_WHITE) {
    pair({kDetailBody.x + 12, kDetailBody.y + 6 + index++ * 19, kDetailBody.w - 24, 19}, name, value, color);
  };
  char v[48], t[24];
  field("AIRCRAFT", m.tail[0] ? m.tail : "UNKNOWN", m.tail[0] ? kCyan : kMuted);
  field("FLIGHT", m.flight[0] ? m.flight : "NOT IN BLOCK", m.flight[0] ? TFT_WHITE : kMuted);
  std::snprintf(v, sizeof(v), "%c", m.mode ? m.mode : '?');
  field("MODE", v);
  field("LABEL", m.label[0] ? m.label : "--");
  std::snprintf(v, sizeof(v), "%c", m.block_id ? m.block_id : '?');
  field("BLOCK ID", v);
  if (m.acknowledgement == 0x15) std::snprintf(v, sizeof(v), "NAK");
  else std::snprintf(v, sizeof(v), "%c", m.acknowledgement >= 0x20 && m.acknowledgement < 0x7f ? m.acknowledgement : '?');
  field("ACK", v);
  fmt_mhz(t, sizeof(t), m.frequency_hz);
  std::snprintf(v, sizeof(v), "%s MHz", m.frequency_hz ? t : "--");
  field("FREQUENCY", v);
  fmt_time(t, sizeof(t), m.time_valid, m.utc_epoch, m.uptime_ms);
  std::snprintf(v, sizeof(v), m.time_valid ? "%s UTC" : "%s SINCE BOOT", t);
  field("RECEIVED", v, m.time_valid ? TFT_WHITE : kMuted);
  field("BLOCK END", end_marker_name(m.end_marker), m.end_marker ? TFT_WHITE : kAmber);
  const bool fixed = m.integrity == Integrity::crc_corrected;
  if (fixed) std::snprintf(v, sizeof(v), "CRC OK AFTER %u-BIT REPAIR", m.corrected_bits);
  field("INTEGRITY", fixed ? v : "CRC VERIFIED", fixed ? kAmber : kGreen);
  const bool demo = m.source == SourceKind::demo;
  std::snprintf(v, sizeof(v), "%s  %u B", demo ? "DEMO" : "LIVE RF", m.raw_bytes);
  field("SOURCE / SIZE", v, demo ? kAmber : TFT_WHITE);
}

void draw_detail(const Snapshot& s) {
  static constexpr const char* pages[] = {"DECODED", "RAW TEXT", "FIELDS"};
  const MessageRecord& m = g_ui->detail_record();
  const bool demo = m.source == SourceKind::demo;
  button(detail_button(0), "< BACK");
  button(detail_button(1), "< OLDER", false, g_model->neighbor_seq(m.seq, false) != 0);
  button(detail_button(2), "NEWER >", false, g_model->neighbor_seq(m.seq, true) != 0);
  const Rect& t = kDetailTitle;
  line({t.x, t.y, 150, t.h}, demo ? "DEMO (SYNTHETIC)" : "MESSAGE DETAIL", demo ? kAmber : TFT_WHITE, kSmall);
  char who[64];
  std::snprintf(who, sizeof(who), "%s  %s  %s", m.tail[0] ? m.tail : "UNKNOWN", m.flight[0] ? m.flight : "--",
                m.label[0] ? m.label : "--");
  const bool held = g_ui->detail_held(*g_model);
  line({t.x + 154, t.y, t.w - 154, t.h}, held ? who : "NO LONGER IN HISTORY (COPY SHOWN)", held ? kCyan : kAmber, kSmall,
       middle_right);
  for (int i = 0; i < 3; ++i) button(detail_page(i), pages[i], g_pages.detail == i);
  card(kDetailBody);
  if (g_pages.detail == decoded_page) detail_decoded(m);
  else if (g_pages.detail == raw_page) detail_raw(s, m);
  else detail_fields(m);
}

Action touch_detail(int x, int y) {
  if (detail_button(0).contains(x, y)) return press(tab5::kDetailBack);
  if (detail_button(1).contains(x, y)) return press(tab5::kDetailOlder);
  if (detail_button(2).contains(x, y)) return press(tab5::kDetailNewer);
  for (int i = 0; i < 3; ++i)
    if (detail_page(i).contains(x, y)) {
      g_pages.detail = static_cast<DetailPage>(i);
      g_dirty = true;
      return {ActionKind::changed, 0};
    }
  if (g_pages.detail == raw_page && kRawUp.contains(x, y)) return press(tab5::kDetailRawUp);
  if (g_pages.detail == raw_page && kRawDown.contains(x, y)) return press(tab5::kDetailRawDown);
  return {};
}

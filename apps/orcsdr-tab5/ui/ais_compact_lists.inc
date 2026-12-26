// TARGETS, MESSAGES, PROTOCOL and EVENTS: the lists and the page a row opens. Included by ais_compact.cpp.
// Guards: 0 context, 1..6 rows, 7..12 row ages, 13 position, 14 filter button, 15 up/down, 16 empty text; details reuse 1..16.

void draw_row(int i, const Signature& inputs, bool selected, const char* title, uint16_t title_color, const char* note,
              uint16_t note_color, bool has_age, uint32_t age_s, uint16_t background = kBg) {
  const Rect r = row(i);
  if (selected) background = kSelectedRow;
  if (g_guard[1 + i].changed(inputs)) {
    clear({r.x, r.y, r.w, r.h - 1}, background);
    M5.Display.drawFastHLine(r.x, r.y + r.h - 1, r.w, kGrid);
    text_fit(title, r.x + 8, r.y + 14, r.w - 16 - (has_age ? 84 : 0), title_color);
    text_fit(note, r.x + 8, r.y + 35, r.w - 16, note_color, kSmall);
    g_guard[7 + i].invalidate();
  }
  if (!has_age || !g_guard[7 + i].changed(Signature().add(age_s))) return;
  char value[16];
  snprintf(value, sizeof(value), "%lus", static_cast<unsigned long>(age_s));
  const Rect a = row_age(i);
  clear(a, background);
  text_fit(value, a.x + a.w, a.cy(), a.w, kMuted, kBody, middle_right);
}

void blank_row(int i) {
  if (!g_guard[1 + i].changed(Signature().add("blank"))) return;
  clear(row(i));
}

// Position text and the buttons under a list of `total` rows. Keeps the first shown row valid when the list shrinks.
void draw_list_controls(int total, const char* list_button, uint16_t color, bool on) {
  const int first = offset(), last = std::min(first + kRows, total);
  if (g_guard[13].changed(Signature().add(first).add(total))) {
    char value[24];
    clear(kPosition);
    if (total > 0) snprintf(value, sizeof(value), "%d-%d", first + 1, last);
    else strlcpy(value, "0", sizeof(value));
    text(value, kPosition.cx(), kPosition.y + 15, TFT_WHITE);
    snprintf(value, sizeof(value), "OF %d", total);
    text(value, kPosition.cx(), kPosition.y + 36, kMuted, kSmall);
    button(kUp, "UP", first > 0 ? kCyan : kGrid);
    button(kDown, "DOWN", last < total ? kCyan : kGrid);
  }
  if (list_button != nullptr && g_guard[14].changed(Signature().add(list_button).add(on)))
    button(kListButton, list_button, color, on, kSmall);
}

void clamp_offset(int total) {
  if (offset() >= total) offset() = total > 0 ? (total - 1) / kRows * kRows : 0;
}

// The empty list's explanation, over the blank rows.
void draw_empty(bool empty, const char* first, uint16_t color, const char* second = "") {
  if (!g_guard[16].changed(Signature().add(empty).add(first).add(second)) || !empty) return;
  clear(kList);
  text(first, 240, row(1).cy(), color);
  text(second, 240, row(2).cy(), kMuted, kSmall);
}

// ---- TARGETS ----
bool passes(TargetFilter filter, Station s) {
  const bool vessel = s == Station::vessel_a || s == Station::vessel_b;
  const bool aid = s == Station::aid_physical || s == Station::aid_virtual || s == Station::aid_2026;
  switch (filter) {
    case TargetFilter::vessels: return vessel;
    case TargetFilter::aids: return aid;
    case TargetFilter::other: return !vessel && !aid;
    default: return true;
  }
}

void draw_targets() {
  static constexpr const char* kFilters[] = {"SHOW: ALL", "SHOW: VESSELS", "SHOW: AtoN", "SHOW: BASE / OTHER"};
  draw_context(g_guard[0], "TARGETS", "AIS stations: tap a row to inspect");
  uint8_t shown[ais_ui::kTargets];
  int total = 0;
  for (int i = 0; i < target_count(); ++i)
    if (passes(g_target_filter, g_snap->targets[i].station)) shown[total++] = static_cast<uint8_t>(i);
  clamp_offset(total);
  draw_empty(total == 0, target_count() ? "NO STATIONS IN THIS FILTER" : "NO AIS STATIONS DECODED", kMuted,
             ais_ui::receiver_label(g_snap));
  for (int i = 0; i < kRows; ++i) {
    g_row_target[i] = {};
    if (offset() + i >= total) {
      if (total) blank_row(i);
      else g_guard[1 + i].invalidate();
      continue;
    }
    const Target& t = g_snap->targets[shown[offset() + i]];
    const uint32_t id = ais_ui::map_target_id(t);
    g_row_target[i] = {true, t.identity_kind, id};
    const bool on = g_selected.is(t);
    char identity[32], note[64];
    ais_ui::format_identity(identity, sizeof(identity), t.identity_kind, id);
    snprintf(note, sizeof(note), "%s   %s", identity, ais_ui::station_name(t.station));
    draw_row(i, Signature().add(t.name).add(note).add(on), on, t.name[0] ? t.name : "UNNAMED AIS STATION",
             ais_ui::station_color(t.station), note, kMuted, true, t.heard_age_s);
  }
  const bool filtered = g_target_filter != TargetFilter::all;
  draw_list_controls(total, kFilters[static_cast<int>(g_target_filter)], filtered ? kGreen : kCyan, filtered);
}

void draw_target_detail() {
  draw_context(g_guard[0], "TARGETS", "Station details");
  const Target* t = selected_target();
  if (g_guard[1].changed(Signature().add(t != nullptr).add(t ? t->name : ""))) {
    clear({X, kDetailTitle.y, W, kBack.y - kDetailTitle.y});
    for (int i = 2; i < 13; ++i) g_guard[i].invalidate();
    if (t == nullptr) {
      text("STATION NO LONGER IN THE LIST", 240, 200, kMuted);
      text("Go back and tap a row to inspect it.", 240, 230, kMuted, kSmall);
    } else {
      text_fit(t->name[0] ? t->name : "UNNAMED AIS STATION", X, kDetailTitle.cy(), W, ais_ui::station_color(t->station), kTitle);
    }
  }
  if (g_guard[13].changed(Signature().add(t != nullptr && ais_ui::map_target_valid(*t))))
    button(kDetailButton, "SHOW ON MAP", t != nullptr && ais_ui::map_target_valid(*t) ? kGreen : kGrid);
  if (t == nullptr) return;
  char value[80], speed[20] = "--";
  snprintf(value, sizeof(value), t->identity_kind == IdentityKind::source_id28 ? "%lu" : "%09lu",
           static_cast<unsigned long>(ais_ui::map_target_id(*t)));
  detail(0, g_guard[2], ais_ui::id_label(t->identity_kind), value);
  detail(1, g_guard[3], "CLASS", ais_ui::station_name(t->station));
  detail(2, g_guard[4], "CALLSIGN", t->callsign[0] ? t->callsign : "--");
  detail(3, g_guard[5], "NAV", t->nav_status[0] ? t->nav_status : "--");
  if (t->has_position) snprintf(value, sizeof(value), "%.5f, %.5f", t->lat_e7 / 1e7, t->lon_e7 / 1e7);
  else strlcpy(value, "NOT TRANSMITTED", sizeof(value));
  detail(4, g_guard[6], "POSITION", value);
  if (t->has_speed) snprintf(speed, sizeof(speed), "%u.%u kn", t->speed_tenths_kn / 10, t->speed_tenths_kn % 10);
  if (t->has_course)
    snprintf(value, sizeof(value), "%u.%u deg / %s", t->course_tenths_deg / 10, t->course_tenths_deg % 10, speed);
  else snprintf(value, sizeof(value), "-- / %s", speed);
  detail(5, g_guard[7], "COURSE / SPEED", value);
  char heading[16] = "--";
  if (t->has_heading) snprintf(heading, sizeof(heading), "%u deg", static_cast<unsigned>(t->heading_deg));
  snprintf(value, sizeof(value), "%s / %s", heading, t->description[0] ? t->description : "--");
  detail(6, g_guard[8], "HEADING / TYPE", value);
  detail(7, g_guard[9], "DEST", t->destination[0] ? t->destination : "--");
  const unsigned long heard = t->heard_age_s;
  if (t->has_position)
    snprintf(value, sizeof(value), "%lus (POSITION: %lus%s)", heard, static_cast<unsigned long>(t->position_age_s),
             t->position_stale ? " STALE" : "");
  else snprintf(value, sizeof(value), "%lus (NO POSITION)", heard);
  detail(8, g_guard[10], "LAST RX", value);
  detail(9, g_guard[11], "", t->position_stale ? "POSITION IS STALE" : "", kOrange);
}

// ---- MESSAGES ----
bool same_message(const Message& a, const Message& b) {
  return a.type == b.type && a.channel == b.channel && ais_ui::message_id(a) == ais_ui::message_id(b) &&
         strcmp(a.raw_hex, b.raw_hex) == 0;
}

int shown_messages(uint8_t* shown) {
  int total = 0;
  for (int i = 0; i < message_count(); ++i)
    if (!g_only_type || g_snap->messages[i].type == g_protocol) shown[total++] = static_cast<uint8_t>(i);
  return total;
}

void draw_messages() {
  draw_context(g_guard[0], "MESSAGES", "AIS packet journal: tap a row for the packet");
  uint8_t shown[ais_ui::kMessages];
  const int total = shown_messages(shown);
  clamp_offset(total);
  draw_empty(total == 0, message_count() ? "NO MESSAGE OF THIS TYPE" : "NO VALIDATED MESSAGES YET", kMuted,
             ais_ui::receiver_label(g_snap));
  char value[64];
  for (int i = 0; i < kRows; ++i) {
    if (offset() + i >= total) {
      if (total) blank_row(i);
      else g_guard[1 + i].invalidate();
      continue;
    }
    const Message& m = g_snap->messages[shown[offset() + i]];
    const bool on = g_message.type != 0 && same_message(m, g_message);
    snprintf(value, sizeof(value), "TYPE %u  CH %u  %09lu", static_cast<unsigned>(m.type), static_cast<unsigned>(m.channel),
             static_cast<unsigned long>(ais_ui::message_id(m)));
    draw_row(i, Signature().add(value).add(m.summary).add(m.crc_ok).add(on), on, value, TFT_WHITE, m.summary,
             m.crc_ok ? kGreen : kOrange, true, m.age_ms / 1000);
  }
  snprintf(value, sizeof(value), "SHOW: TYPE %u", static_cast<unsigned>(g_protocol));
  draw_list_controls(total, g_only_type ? value : "SHOW: ALL TYPES", g_only_type ? kGreen : kCyan, g_only_type);
}

void draw_message_detail() {
  const Message& m = g_message;
  char value[64];
  draw_context(g_guard[0], "MESSAGES", "Packet inspector");
  if (g_guard[1].changed(Signature())) {   // the packet is a copy: only its age changes
    snprintf(value, sizeof(value), "TYPE %u / AIS %u", static_cast<unsigned>(m.type), static_cast<unsigned>(m.channel));
    text(value, X, kDetailTitle.cy(), TFT_WHITE, kTitle, middle_left);
    ais_ui::format_identity(value, sizeof(value), m.identity_kind, ais_ui::message_id(m));
    text(value, X, detail_row(0).cy(), kMuted, kBody, middle_left);
    text(m.crc_ok ? "RF CRC PASS" : "RF CRC NOT VALIDATED", X, detail_row(1).cy(), m.crc_ok ? kGreen : kOrange, kBody,
         middle_left);
    text_wrapped(m.summary, 240, kSummary.y + 13, W, 24, 2, m.crc_ok ? kGreen : kOrange, kBody);
    text("RAW PACKET HEX (BOUNDED)", X, kRawTitle.cy(), kMuted, kSmall, middle_left);
    const size_t length = strlen(m.raw_hex);
    for (int line = 0; line < kRaw.h / kRawLineH; ++line) {
      const size_t start = static_cast<size_t>(line) * kRawColumns;
      if (start >= length) break;
      snprintf(value, sizeof(value), "%.*s", kRawColumns, m.raw_hex + start);
      text(value, X, kRaw.y + line * kRawLineH + kRawLineH / 2, TFT_WHITE, kSmall, middle_left);
    }
    if (m.raw_truncated) text("RAW DISPLAY TRUNCATED", X, kRawNote.cy(), kOrange, kSmall, middle_left);
    text("NMEA IS GENERATED SEPARATELY", X + W, kRawNote.cy(), kMuted, kSmall, middle_right);
  }
  const unsigned long age = (m.age_ms + (millis() - g_inspect_ms)) / 1000;
  if (!g_guard[2].changed(Signature().add(age))) return;
  const Rect r{X + W - 150, detail_row(0).y, 150, detail_row(0).h};
  clear(r);
  snprintf(value, sizeof(value), "AGE %lus", age);
  text(value, r.x + r.w, r.cy(), kMuted, kBody, middle_right);
}

// ---- PROTOCOL ----
constexpr int kTypeCount = 28;

void draw_protocol() {
  draw_context(g_guard[0], "PROTOCOL", "All 28 types / ITU-R M.1371-6 (02/2026)");
  char title[56];
  for (int i = 0; i < kRows; ++i) {
    const int type = offset() + i + 1;
    if (type > kTypeCount) {
      blank_row(i);
      continue;
    }
    const bool on = type == g_protocol;
    snprintf(title, sizeof(title), "%02d  %s", type, ais_ui::kTypes[type - 1]);
    draw_row(i, Signature().add(type).add(on), on, title, on ? kGreen : TFT_WHITE,
             ais_ui::type_class(static_cast<uint8_t>(type)), kMuted, false, 0);
  }
  draw_list_controls(kTypeCount, "INSPECT SELECTED", kGreen, false);
}

void draw_type_detail() {
  char value[96];
  draw_context(g_guard[0], "PROTOCOL", "Message type inspector");
  if (g_guard[1].changed(Signature())) {
    snprintf(value, sizeof(value), "TYPE %02u", static_cast<unsigned>(g_protocol));
    text(value, X, kDetailTitle.cy(), TFT_WHITE, kTitle, middle_left);
    text("DECODER FIELD INTERPRETATION", X, detail_row(5).cy(), kMuted, kSmall, middle_left);
    snprintf(value, sizeof(value), "MESSAGES OF TYPE %u", static_cast<unsigned>(g_protocol));
    button(kDetailButton, value, kGreen);
    if (g_protocol == 21 || g_protocol == 28)
      text("AtoN != VESSEL: KEEP ITS OWN MAP ENTITY", X, detail_row(9).cy(), kCyan, kSmall, middle_left);
    if (g_protocol == 27)
      text("RF REQUIRES SEPARATE CH75/CH76 TUNING", X, detail_row(9).cy(), kOrange, kSmall, middle_left);
  }
  unsigned hits = 0;
  const Message* recent = nullptr;
  for (int i = 0; i < message_count(); ++i) {
    const Message& m = g_snap->messages[i];
    if (m.type != g_protocol || !m.crc_ok) continue;
    if (recent == nullptr) recent = &m;
    ++hits;
  }
  detail(0, g_guard[2], "NAME", ais_ui::kTypes[g_protocol - 1]);
  detail(1, g_guard[3], "SPECIFICATION", "ITU-R M.1371-6 ANNEX 7", kCyan);
  detail(2, g_guard[4], "CLASSIFICATION", ais_ui::type_class(g_protocol));
  snprintf(value, sizeof(value), "%u visible", hits);
  detail(3, g_guard[5], "VALID IN JOURNAL", value, kGreen);
  if (recent)
    snprintf(value, sizeof(value), "%s %09lu / CHANNEL %u", ais_ui::id_label(recent->identity_kind),
             static_cast<unsigned long>(ais_ui::message_id(*recent)), static_cast<unsigned>(recent->channel));
  const char* summary = recent ? recent->summary : "THE STANDARD DEFINES ITS FIELDS; NO DATA IS INVENTED.";
  if (!g_guard[6].changed(Signature().add(recent ? value : "").add(summary))) return;
  const Rect r{X, detail_row(6).y, W, 3 * detail_row(6).h};
  clear(r);
  text_fit(recent ? value : "NO VALIDATED PACKET OF THIS TYPE", X, detail_row(6).cy(), W, recent ? TFT_WHITE : kOrange);
  text_wrapped(summary, 240, detail_row(7).cy(), W, detail_row(7).h, 2, recent ? kGreen : kMuted, recent ? kBody : kSmall);
}

// ---- EVENTS ----
void draw_events() {
  draw_context(g_guard[0], "EVENTS", "Notable AIS traffic / not a safety-of-life system");
  const int total = event_count();
  clamp_offset(total);
  if (g_snap->events_collected) draw_empty(total == 0, "NO EVENTS OBSERVED", kMuted);
  else draw_empty(total == 0, "EVENT COLLECTION NOT AVAILABLE", kOrange, "IN THIS BUILD. MESSAGES SHOWS ALL PACKETS.");
  for (int i = 0; i < kRows; ++i) {
    if (offset() + i >= total) {
      if (total) blank_row(i);
      else g_guard[1 + i].invalidate();
      continue;
    }
    const Event& e = g_snap->events[offset() + i];
    draw_row(i, Signature().add(e.title).add(e.detail).add(e.safety_related), false, e.title,
             e.safety_related ? kOrange : TFT_WHITE, e.detail, kMuted, true, e.age_s, e.safety_related ? 0x3020 : kBg);
  }
  draw_list_controls(total, "ABOUT EVENTS", kCyan, false);
}

void draw_event_detail() {
  const Event& e = g_event;
  char value[40];
  draw_context(g_guard[0], "EVENTS", "Event details");
  if (g_guard[1].changed(Signature())) {   // a copy: only its age changes
    text_wrapped(e.title, 240, kDetailTitle.cy(), W, 26, 2, e.safety_related ? kOrange : TFT_WHITE, kBody);
    text_wrapped(e.detail, 240, detail_row(6).cy(), W, 25, 4, kMuted, kBody);
  }
  snprintf(value, sizeof(value), "%lus", static_cast<unsigned long>(e.age_s + (millis() - g_inspect_ms) / 1000));
  detail(1, g_guard[2], "AGE", value);
  const bool source = e.identity_kind == IdentityKind::source_id28;
  snprintf(value, sizeof(value), "%09lu", static_cast<unsigned long>(source ? e.source_id28 : e.mmsi));
  detail(2, g_guard[3], ais_ui::id_label(e.identity_kind), value);
  snprintf(value, sizeof(value), "TYPE %u", static_cast<unsigned>(e.type));
  detail(3, g_guard[4], "MESSAGE", value);
  detail(4, g_guard[5], "CLASS", e.safety_related ? "SAFETY / DISTRESS" : "TRAFFIC", e.safety_related ? kOrange : TFT_WHITE);
}

void draw_about_events() {
  static constexpr struct { const char* line; uint16_t color; } kLines[] = {
      {"SAFETY / DISTRESS TEXT", kOrange},
      {"NEW STATION / CHANGED STATE", kMuted},
      {"AtoN / VIRTUAL AtoN CHANGES", kMuted},
      {"BASE STATION & CONTROL", kMuted},
      {"", kMuted},
      {"ALL EVENTS COME FROM REAL PACKETS.", kCyan},
      {"NOT A CERTIFIED NAVIGATION TOOL.", kOrange},
      {"NO COLLISION CLAIMS WITHOUT VERIFIED", kMuted},
      {"OWN-VESSEL MOTION / POSITION.", kMuted}};
  text("EVENT CLASSIFICATION", X, kDetailTitle.cy(), kCyan, kBody, middle_left);
  int y = 120;
  for (const auto& l : kLines) {
    text(l.line, X, y, l.color, kBody, middle_left);
    y += 27;
  }
}

// ---- Touch ----
int list_total() {
  uint8_t shown[ais_ui::kMessages];
  switch (g_view) {
    case View::targets: {
      int total = 0;
      for (int i = 0; i < target_count(); ++i) total += passes(g_target_filter, g_snap->targets[i].station);
      return total;
    }
    case View::messages: return shown_messages(shown);
    case View::protocol: return kTypeCount;
    case View::events: return event_count();
    default: return 0;
  }
}

Action touch_list(int x, int y) {
  const int total = list_total();
  if (kUp.contains(x, y)) offset() = std::max(0, offset() - kRows);
  else if (kDown.contains(x, y) && offset() + kRows < total) offset() += kRows;
  else if (kListButton.contains(x, y)) {
    if (g_view == View::protocol) open_sub(Sub::type);
    else if (g_view == View::events) open_sub(Sub::about_events);
    else {
      if (g_view == View::messages) g_only_type = !g_only_type;
      else g_target_filter = static_cast<TargetFilter>((static_cast<int>(g_target_filter) + 1) % static_cast<int>(TargetFilter::count));
      offset() = 0;
    }
    if (g_sub != Sub::none) return {};
  } else if (const int r = row_at(x, y); r >= 0 && offset() + r < total) {
    if (g_view == View::targets && g_row_target[r].valid) return select_target(g_row_target[r], false, true);
    if (g_view == View::messages) {
      uint8_t shown[ais_ui::kMessages];
      (void)shown_messages(shown);
      const uint8_t index = shown[offset() + r];
      g_message = g_snap->messages[index];
      g_inspect_ms = millis();
      open_sub(Sub::message);
      return {ActionKind::message_selected, index};
    }
    if (g_view == View::protocol) {
      g_protocol = static_cast<uint8_t>(offset() + r + 1);
      open_sub(Sub::type);
      return {ActionKind::set_message_type, g_protocol};
    }
    if (g_view == View::events) {
      g_event = g_snap->events[offset() + r];
      g_inspect_ms = millis();
      open_sub(Sub::event);
    }
    return {};
  }
  draw_dynamic();
  return {};
}

void touch_detail(int x, int y) {
  if (kBack.contains(x, y)) {
    if (g_sub == Sub::target && g_target_from_map) open_view(View::map);
    else open_sub(Sub::none);
  } else if (kDetailButton.contains(x, y)) {
    const Target* t = g_sub == Sub::target ? selected_target() : nullptr;
    if (t != nullptr && ais_ui::map_target_valid(*t)) open_view(View::map);
    if (g_sub == Sub::type) {
      g_only_type = true;
      g_offset[static_cast<int>(View::messages)] = 0;
      open_view(View::messages);
    }
  }
}

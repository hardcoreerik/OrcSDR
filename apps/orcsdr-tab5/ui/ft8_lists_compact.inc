// DECODES and HEARD tabs, and the recent grids beside the map. Included by ft8_dashboard_compact.cpp.

// ---- DECODES ----
void decodes_static() {
  const int x = kDecodeHeader.x, y = kDecodeHeader.cy();
  static constexpr struct { int column; const char* name; } headers[] = {
      {kColUtc, "UTC"}, {kColSnr, "SNR"}, {kColDt, "DT"}, {kColDf, "DF"}, {kColType, "TYPE"}, {kColGrid, "GRID"},
      {kColDist, "DIST"}, {kColBrg, "BRG"}};
  for (const auto& h : headers) text(h.name, x + h.column, y, kCyan, kSmall, middle_left);
}

// Two lines per decode: the readings under their column names, then the message.
void draw_decode_row(int index, const Decode* d) {
  const Rect r = decode_row(index);
  clear(r, index & 1 ? kStripe : kBg);
  if (d == nullptr) return;
  if (const uint16_t bar = heard_bar_color(*d); bar != 0) M5.Display.fillRect(r.x, r.y + 3, 5, r.h - 6, bar);
  const int top = r.y + 11, bottom = r.y + 31;
  const auto put = [&](int column, const char* value, uint16_t color = TFT_WHITE) {
    text(value, r.x + column, top, color, kSmall, middle_left);
  };
  char value[20] = "--:--:--";
  format_utc(value, sizeof(value), d->utc_epoch);
  put(kColUtc, value);
  snr_text(*d, value, sizeof(value));
  put(kColSnr, value);
  std::snprintf(value, sizeof(value), "%+.1f", d->dt_ms / 1000.0);
  put(kColDt, value);
  std::snprintf(value, sizeof(value), "%u", d->audio_hz);
  put(kColDf, value);
  put(kColType, kind_name(d->kind), d->kind == DecodeKind::cq ? kGreen : kYellow);
  put(kColGrid, d->grid, maidenhead_valid(d->grid) ? kGreen : kMuted);
  float km = 0.0f, bearing = 0.0f;
  if (decode_geometry(g_snapshot, *d, &km, &bearing)) {
    std::snprintf(value, sizeof(value), "%.0f km", static_cast<double>(km));
    put(kColDist, value);
    std::snprintf(value, sizeof(value), "%.0f", static_cast<double>(bearing));
    put(kColBrg, value);
    M5.Display.setFont(kSmall);   // the degree sign is a small ring: the font has no reliable glyph for it
    M5.Display.drawCircle(r.x + kColBrg + M5.Display.textWidth(value) + 4, top - 4, 2, TFT_WHITE);
    M5.Display.setFont(nullptr);
  } else {
    put(kColDist, "--", kMuted);
    put(kColBrg, "--", kMuted);
  }
  const bool fresh = (d->flags & decode_flag_new_station) != 0;   // first time this callsign was heard
  const int width = r.w - kColUtc - (fresh ? 52 : 6);
  text_fit(d->message, r.x + kColUtc, bottom, width, TFT_WHITE, fitting_font(d->message, width));
  if (fresh) {
    M5.Display.drawRoundRect(r.x + r.w - 46, bottom - 10, 42, 20, 5, kGreen);
    text("NEW", r.x + r.w - 25, bottom, kGreen, kSmall);
  }
}

Signature& add_station(Signature& s) {   // the receiver's own position, for distances
  int32_t position[2];
  std::memcpy(&position[0], &g_snapshot.station_latitude, 4);
  std::memcpy(&position[1], &g_snapshot.station_longitude, 4);
  return s.add(g_snapshot.station_known).add(position[0]).add(position[1]);
}

void draw_decodes() {
  char value[32];
  Signature content;
  content.add(g_decodes_rev);
  add_station(content);
  if (g_guard[0].changed(content)) {
    const auto count = [&](int index, const char* title, size_t n) {
      std::snprintf(value, sizeof(value), "%u", static_cast<unsigned>(n));
      chip(decode_chip(index), title, value, kGreen);
    };
    count(0, "SESSION", g_snapshot.decode_count);
    count(1, "UNIQUE", unique_calls(g_snapshot));
    count(2, "CQ CALLS", cq_count(g_snapshot));
    float km = 0.0f;
    char call[16]{};
    if (farthest_heard(g_snapshot, &km, call, sizeof(call))) std::snprintf(value, sizeof(value), "%.0f km", static_cast<double>(km));
    else std::snprintf(value, sizeof(value), "%s", g_snapshot.station_known ? "--" : "SET LOCATION");
    chip(decode_chip(3), "FARTHEST", value, g_snapshot.station_known ? kGreen : kOrange);
  }
  if (g_guard[1].changed(Signature().add(static_cast<uint8_t>(g_snapshot.decoder_state))))
    chip(decode_chip(4), "DECODER", decoder_name(g_snapshot.decoder_state), decoder_color(g_snapshot.decoder_state));
  if (g_guard[2].changed(content.add(g_decode_page)))
    for (int i = 0; i < kDecodeRows; ++i) draw_decode_row(i, decode_newest(g_snapshot, g_decode_page * kDecodeRows + i));
  const size_t pages = std::max<size_t>(1, (g_snapshot.decode_count + kDecodeRows - 1) / kDecodeRows);
  if (g_guard[3].changed(Signature().add(g_decode_page).add(pages))) {
    control(kNewer, "NEWER", false, g_decode_page > 0, kBody);
    clear(kPageText);
    std::snprintf(value, sizeof(value), "PAGE %u/%u", static_cast<unsigned>(g_decode_page + 1), static_cast<unsigned>(pages));
    text_fit(value, kPageText.cx(), kPageText.cy(), kPageText.w, kMuted, kBody, middle_center);
    control(kOlder, "OLDER", false, g_decode_page + 1 < pages, kBody);
    control(kClear, "CLEAR", false, true, kBody);
  }
}

Action touch_decodes(int x, int y) {
  if (kNewer.contains(x, y) && g_decode_page > 0) --g_decode_page;
  else if (kOlder.contains(x, y) && (g_decode_page + 1) * kDecodeRows < g_snapshot.decode_count) ++g_decode_page;
  else if (kClear.contains(x, y)) {
    press(kClear, g_guard[3]);
    return {ActionKind::clear_decodes};
  }
  for (int i = 0; i < kDecodeRows; ++i)   // a row shows what the device knows about that station
    if (decode_row(i).contains(x, y)) {
      const Decode* d = decode_newest(g_snapshot, g_decode_page * kDecodeRows + i);
      if (d != nullptr) open_station_popup(d->callsign);
      return {};
    }
  refresh();
  return {};
}

// ---- HEARD ----
void draw_heard_stations() {
  if (!g_guard[1].changed(Signature().add(g_decodes_rev))) return;
  clear(kListTitle);
  text("UNIQUE STATIONS", X, kListTitle.cy(), kCyan, kSmall, middle_left);
  text("Decoded only; no Internet lookup", X + W, kListTitle.cy(), kMuted, kSmall, middle_right);
  const Decode* rows[kHeardRows];
  const size_t count = heard_rows(g_snapshot, rows);
  if (g_guard[2].changed(Signature().add(count == 0))) clear(kListArea);   // the empty notice crosses the gaps between cells
  for (int i = 0; i < kListCells; ++i) {
    const Rect r = list_cell(i);
    if (static_cast<size_t>(i) >= count) {
      clear(r);
      continue;
    }
    const Decode& d = *rows[i];
    frame(r, g_heard_lookup != nullptr ? kCyan : kGrid);
    text_fit(d.callsign, r.x + 10, r.y + 19, r.w - 90, kGreen);
    text_fit(d.grid[0] ? d.grid : "----", r.x + r.w - 10, r.y + 19, 76, maidenhead_valid(d.grid) ? kCyan : kMuted,
             fitting_font(d.grid, 76), middle_right);
    char info[64];
    if (d.flags & decode_flag_snr_unavailable) std::snprintf(info, sizeof(info), "last %u Hz   %s", d.audio_hz, kind_name(d.kind));
    else std::snprintf(info, sizeof(info), "last %+d dB   %u Hz   %s", d.snr_db, d.audio_hz, kind_name(d.kind));
    text_fit(info, r.x + 10, r.y + 42, r.w - 20, TFT_WHITE, kSmall);
  }
  if (count == 0) text("No decoded callsigns yet", X + W / 2, 270, kMuted);
}

// Propagation summary from what was decoded: farthest station, median distance and where the signals come from.
void draw_conditions() {
  Signature content;
  if (!g_guard[1].changed(add_station(content.add(g_decodes_rev)))) return;
  const Rect& p = kConditions;
  const int x = p.x + 12;
  frame(p, kCyan);
  if (!g_snapshot.station_known) {
    text_wrapped("Set your location to see distance and direction", p.cx(), p.cy() - 12, p.w - 60, 24, 2, kOrange, kBody);
    return;
  }
  const GeoPoint here{g_snapshot.station_latitude, g_snapshot.station_longitude, 0};
  Conditions c{};
  if (!compute_conditions(g_snapshot.decodes, g_snapshot.decode_count, here, &c) || c.stations == 0) {
    text("No stations with a grid yet", p.cx(), p.cy(), kMuted);
    return;
  }
  char line[64];
  std::snprintf(line, sizeof(line), "%u station%s with a grid", static_cast<unsigned>(c.stations), c.stations == 1 ? "" : "s");
  text(line, x, p.y + 15, TFT_WHITE, kBody, middle_left);
  std::snprintf(line, sizeof(line), "FARTHEST  %.0f km  %s", static_cast<double>(c.farthest_km), c.farthest_call);
  text_fit(line, x, p.y + 38, p.w - 24, kGreen);
  std::snprintf(line, sizeof(line), "%.0f deg  (%s)", static_cast<double>(c.farthest_bearing_deg),
                sector_name(bearing_sector(c.farthest_bearing_deg)));
  text(line, x, p.y + 56, kMuted, kSmall, middle_left);
  std::snprintf(line, sizeof(line), "MEDIAN  %.0f km", static_cast<double>(c.median_km));
  text(line, x, p.y + 75, TFT_WHITE, kBody, middle_left);
  text("DIRECTION OF SIGNALS", x, p.y + 96, kCyan, kSmall, middle_left);
  uint16_t peak = 1;
  for (size_t s = 0; s < kBearingSectors; ++s) peak = std::max(peak, c.sector_counts[s]);
  for (size_t s = 0; s < kBearingSectors; ++s) {
    const Rect r = sector_row(static_cast<int>(s));
    text(sector_name(s), r.x + 4, r.cy(), kMuted, kSmall, middle_left);
    const int width = c.sector_counts[s] * (r.w - 80) / peak;
    if (width > 0) M5.Display.fillRect(r.x + 36, r.y + 2, width, r.h - 4, kGreen);
    std::snprintf(line, sizeof(line), "%u", static_cast<unsigned>(c.sector_counts[s]));
    text(line, r.x + 44 + width, r.cy(), TFT_WHITE, kSmall, middle_left);
  }
}

void draw_heard() {
  if (g_guard[0].changed(Signature().add(g_second_page))) {
    control(kHeardStations, "STATIONS", !g_second_page, true, kBody);
    control(kHeardConditions, "CONDITIONS", g_second_page, true, kBody);
  }
  if (g_second_page) draw_conditions();
  else draw_heard_stations();
}

Action touch_heard(int x, int y) {
  const bool conditions = kHeardConditions.contains(x, y);
  if ((conditions || kHeardStations.contains(x, y)) && conditions != g_second_page) {
    g_second_page = conditions;
    draw_content();
    return {};
  }
  if (g_second_page) return {};
  const Decode* rows[kHeardRows];
  const size_t count = heard_rows(g_snapshot, rows);
  for (size_t i = 0; i < count; ++i)
    if (list_cell(static_cast<int>(i)).contains(x, y)) {
      open_station_popup(rows[i]->callsign);
      break;
    }
  return {};
}

// ---- RECENT GRIDS (MAP tab) ----
void draw_recent_grids() {
  if (!g_guard[1].changed(Signature().add(g_decodes_rev))) return;
  clear(kListTitle);
  text("RECENT GRIDS", X, kListTitle.cy(), kCyan, kSmall, middle_left);
  bool none = true;
  for (size_t offset = 0; none && offset < g_snapshot.decode_count; ++offset) {
    const Decode* d = decode_newest(g_snapshot, offset);
    none = d == nullptr || !maidenhead_valid(d->grid);
  }
  if (g_guard[2].changed(Signature().add(none))) clear(kListArea);   // the empty notice crosses the gaps between cells
  int cell_index = 0;
  for (size_t offset = 0; offset < g_snapshot.decode_count && cell_index < kListCells; ++offset) {
    const Decode* d = decode_newest(g_snapshot, offset);
    if (d == nullptr || !maidenhead_valid(d->grid)) continue;
    const Rect r = list_cell(cell_index++);
    frame(r);
    text_fit(d->grid, r.x + 10, r.y + 19, 84, kGreen);
    text_fit(d->callsign[0] ? d->callsign : "--", r.x + 100, r.y + 19, r.w - 106, TFT_WHITE,
             fitting_font(d->callsign, r.w - 106));
    text(kind_name(d->kind), r.x + 10, r.y + 42, kMuted, kSmall, middle_left);
  }
  for (; cell_index < kListCells; ++cell_index) clear(list_cell(cell_index));
  if (none) text("No decoded locators yet", X + W / 2, 270, kMuted);
}

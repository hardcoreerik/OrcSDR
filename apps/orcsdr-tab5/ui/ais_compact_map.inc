// LIVE MAP page and the full-screen map. Included by ais_compact.cpp inside its anonymous namespace.

uint16_t g_range_nm = 25;
ORCSDR_EXT_RAM_OBJECT(maps::RegionalView, g_map);   // camera of the map on screen, for marker taps
int g_map_dx = 0, g_map_dy = 0;              // from its coordinates to the screen
bool g_map_drawn = false;                    // the screen shows a map picture that may stay while the next one is prepared
bool g_map_pending = false;

void draw_map_static(const MapLayout& l) {
  button(l.nearer, "-", kCyan, false, kTitle);
  button(l.wider, "+", kCyan, false, kTitle);
  button(l.expand, g_sub == Sub::full_map ? "CLOSE" : "FULL", kGreen);
  card(l.card);
}

void draw_map_picture(const Rect& area) {
  const Snapshot& s = *g_snap;
  const auto center = ais_ui::choose_map_center(s, g_selected.kind, g_selected.id, g_selected.valid, g_anchor.kind,
                                                g_anchor.id, g_anchor.valid);
  if (center.origin == ais_ui::CenterOrigin::ais_target) g_anchor = {true, center.identity_kind, center.identity};
  Signature inputs;
  inputs.add(static_cast<int>(center.origin)).add(center.lat_e7).add(center.lon_e7).add(g_range_nm).add(maps::revision());
  for (int i = 0; i < target_count(); ++i) {
    const Target& t = s.targets[i];
    if (!ais_ui::map_target_valid(t)) continue;
    inputs.add(t.lat_e7).add(t.lon_e7).add(static_cast<int>(t.station)).add(g_selected.is(t));
  }
  if (!g_guard[1].changed(inputs) && !g_map_pending) return;

  M5Canvas* off_screen = canvas(area.w, area.h);
  lgfx::LovyanGFX& g = off_screen ? static_cast<lgfx::LovyanGFX&>(*off_screen) : M5.Display;
  const int ox = off_screen ? 0 : area.x, oy = off_screen ? 0 : area.y;
  if (!off_screen) M5.Display.setClipRect(area.x, area.y, area.w, area.h);
  if (off_screen || !g_map_drawn) g.fillRect(ox, oy, area.w, area.h, kBg);
  const auto note = [&](const char* value, int y) {
    g.setFont(kSmall);
    g.setTextSize(1);
    g.setTextDatum(middle_center);
    g.setTextColor(kOrange, kBg);
    g.drawString(value, ox + area.w / 2, oy + y);
    g.setFont(nullptr);
  };
  bool show = true;
  if (!center.valid()) {
    g_map.valid = false;
    g_map_pending = g_map_drawn = false;
    g.drawRect(ox, oy, area.w, area.h, kGrid);
    note("NO VALID RECEIVER OR AIS TARGET POSITION", area.h / 2);
  } else {
    const maps::RegionalView view = maps::draw_region(g, center.lat_e7, center.lon_e7, g_range_nm, ox, oy, area.w, area.h,
                                                      kPanel, kGrid, kMuted, nullptr, true);
    g_map_pending = view.frame.state == maps::Frame::pending;
    const bool picture = view.frame.credit[0] != '\0';
    show = picture || !g_map_pending || !g_map_drawn;   // nothing to show yet: keep the map that is on screen
    if (show) {
      g_map = view;
      g_map_dx = area.x - ox;
      g_map_dy = area.y - oy;
      g_map_drawn = picture;
      for (int i = 0; i < target_count(); ++i) {
        const Target& t = s.targets[i];
        int x = 0, y = 0;
        if (!ais_ui::map_target_valid(t) || !maps::project(view, t.lat_e7, t.lon_e7, &x, &y)) continue;
        const bool on = g_selected.is(t);
        g.fillCircle(x, y, on ? 9 : 6, ais_ui::station_color(t.station));
        if (on) g.drawCircle(x, y, 13, TFT_WHITE);
      }
      if (center.origin == ais_ui::CenterOrigin::ais_target) note("AIS TARGET CENTER / RECEIVER POSITION UNKNOWN", 10);
    }
  }
  if (!off_screen) M5.Display.clearClipRect();
  else if (show) off_screen->pushSprite(area.x, area.y);
}

// The selected station; a tap opens its full details.
void draw_map_card(const Rect& r) {
  const Target* t = selected_target();
  char id[32], line[96];
  const char* name = "SELECT A VESSEL OR AIS STATION";
  const char* kind = "";
  if (t != nullptr) {
    name = t->name[0] ? t->name : "NAME NOT TRANSMITTED";
    kind = ais_ui::station_name(t->station);
    char speed[16] = "--";
    if (t->has_speed) snprintf(speed, sizeof(speed), "%u.%u kn", t->speed_tenths_kn / 10, t->speed_tenths_kn % 10);
    ais_ui::format_identity(id, sizeof(id), t->identity_kind, ais_ui::map_target_id(*t));
    snprintf(line, sizeof(line), "%s   SOG %s   LAST RX %lus ago", id, speed, static_cast<unsigned long>(t->heard_age_s));
  } else {
    strlcpy(line, g_snap->receiver_settled ? "NO TARGET SELECTED" : ais_ui::receiver_label(g_snap), sizeof(line));
  }
  const Rect top{r.x + 10, r.y + 4, r.w - 20, 22}, bottom{r.x + 10, r.y + r.h - 24, r.w - 20, 18};
  if (g_guard[2].changed(Signature().add(name).add(kind))) {
    clear(top, kPanel);
    text_fit(name, top.x, top.cy(), top.w - 120, t ? TFT_WHITE : kMuted);
    text(kind, top.x + top.w, top.cy(), kCyan, kSmall, middle_right);
  }
  if (g_guard[3].changed(Signature().add(line))) {
    clear(bottom, kPanel);
    text_fit(line, bottom.x, bottom.cy(), bottom.w, kMuted, kSmall);
  }
}

void draw_map(const MapLayout& l) {
  const Snapshot& s = *g_snap;
  char value[48];
  const bool full = g_sub == Sub::full_map;
  if (!full) draw_context(g_guard[0], "LIVE MAP", "Vessels, AtoN, stations / offline OrcMaps");
  if (g_guard[4].changed(Signature().add(g_range_nm))) {
    clear(l.range);
    snprintf(value, sizeof(value), "%u NM", static_cast<unsigned>(g_range_nm));
    text(value, l.range.cx(), l.range.cy(), TFT_WHITE);
  }
  const unsigned long messages = s.crc_ok[0] + s.crc_ok[1];
  const bool warn = full && s.test_replay;   // the full map has no context line
  if (g_guard[5].changed(Signature().add(target_count()).add(messages).add(warn))) {
    clear(l.counts);
    snprintf(value, sizeof(value), "TARGETS %d", target_count());
    text(warn ? "TEST REPLAY DATA" : value, l.counts.x + 6, l.counts.y + 12, warn ? kOrange : kGreen, kSmall, middle_left);
    snprintf(value, sizeof(value), "MESSAGES %lu", messages);
    text(warn ? "NOT LIVE RF" : value, l.counts.x + 6, l.counts.y + 32, warn ? kOrange : kGreen, kSmall, middle_left);
  }
  if (!full && g_guard[6].changed(Signature().add(s.crc_ok[0]).add(s.crc_ok[1]))) {
    clear(kMapCrc);
    for (int i = 0; i < 2; ++i) {
      snprintf(value, sizeof(value), "AIS %d CRC %lu", i + 1, static_cast<unsigned long>(s.crc_ok[i]));
      text(value, cell(kMapCrc, i, 2).cx(), kMapCrc.cy(), kCyan, kSmall);
    }
  }
  draw_map_card(l.card);
  draw_map_picture(l.map);
}

Action touch_map(const MapLayout& l, int x, int y) {
  if (l.expand.contains(x, y)) {
    open_sub(g_sub == Sub::full_map ? Sub::none : Sub::full_map);
    return g_sub == Sub::full_map ? Action{ActionKind::open_full_map} : Action{};
  }
  if (l.nearer.contains(x, y) || l.wider.contains(x, y)) {
    constexpr uint16_t kRanges[] = {10, 25, 50, 100};
    int i = static_cast<int>(std::find(std::begin(kRanges), std::end(kRanges), g_range_nm) - std::begin(kRanges));
    i = std::clamp(i + (l.wider.contains(x, y) ? 1 : -1), 0, 3);
    g_range_nm = kRanges[i];
    draw_dynamic();
    return {ActionKind::set_range_nm, g_range_nm};
  }
  if (l.card.contains(x, y) && selected_target() != nullptr) return select_target(g_selected, true, true);
  if (!g_map.valid || !l.map.contains(x, y)) return {};
  const Target* nearest = nullptr;
  int best = 26 * 26 + 1;
  for (int i = 0; i < target_count(); ++i) {
    const Target& t = g_snap->targets[i];
    int px = 0, py = 0;
    if (!ais_ui::map_target_valid(t) || !maps::project(g_map, t.lat_e7, t.lon_e7, &px, &py)) continue;
    const int dx = x - px - g_map_dx, dy = y - py - g_map_dy;
    if (dx * dx + dy * dy >= best) continue;
    best = dx * dx + dy * dy;
    nearest = &t;
  }
  if (nearest == nullptr) return {};
  return select_target({true, nearest->identity_kind, ais_ui::map_target_id(*nearest)}, true, false);
}

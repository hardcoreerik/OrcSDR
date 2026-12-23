// 480x480 view of the LoRa dashboard (CoreP4X). Included by lora_dashboard.cpp, which owns the snapshot, the filters,
// the map camera and the text formatting: only drawing and touch differ from the 1280x720 screen.

namespace {

using ui::RedrawGuard;
using ui::Signature;

constexpr const char* kTabNames[] = {"OVERVIEW", "NODES", "TRAFFIC", "MAP", "RF HEALTH"};
constexpr int kTabCount = static_cast<int>(View::count);
constexpr uint16_t kSelectedFill = 0x1264;
constexpr uint32_t kValueRefreshMs = 200;
constexpr uint32_t kPressShownMs = 150;

// The four buttons above the tab bar. ActionKind::none: handled in this file (map labels, receiver).
constexpr ActionKind kActions[kTabCount][kActionCount] = {
    {ActionKind::scan_toggle, ActionKind::record_iq_toggle, ActionKind::open_channels, ActionKind::logging_toggle},
    {ActionKind::filter_next, ActionKind::toggle_favorite, ActionKind::refresh, ActionKind::export_log},
    {ActionKind::toggle_packet_details, ActionKind::export_log, ActionKind::filter_next, ActionKind::clear_events},
    {ActionKind::center_map, ActionKind::follow_node, ActionKind::none, ActionKind::none},
    {ActionKind::scan_toggle, ActionKind::record_iq_toggle, ActionKind::export_log, ActionKind::clear_events}};
constexpr int kDetailsSlot = 2, kLabelsSlot = 2, kReceiverSlot = 3;

constexpr int kStatusGuard = 0, kActionGuard = 4, kPageGuard = 8;
EXT_RAM_BSS_ATTR RedrawGuard g_guard[32];
ORCSDR_EXT_RAM_OBJECT(Event, g_open_event);      // the packet shown in full; a copy, because new packets move the list
bool g_event_open = false;
size_t g_node_offset = 0;
int g_pressed_slot = -1;
uint32_t g_pressed_ms = 0;
M5Canvas* g_map_canvas = nullptr;
audio_header::Control g_audio_control{};

const Node* selected_node() {
  return g_snapshot.node_count ? &g_snapshot.nodes[std::min<size_t>(g_snapshot.selected_node, g_snapshot.node_count - 1)]
                               : nullptr;
}

size_t visible_node_count() {
  size_t count = 0;
  while (visible_node_at(count) != nullptr) ++count;
  return count;
}

size_t node_max_offset() {
  const size_t count = visible_node_count();
  return count > kNodeRows ? count - kNodeRows : 0;
}

bool scroll(size_t& offset, size_t maximum, int delta) {
  const size_t before = offset = std::min(offset, maximum);
  offset = static_cast<size_t>(std::clamp<int>(static_cast<int>(offset) + delta, 0, static_cast<int>(maximum)));
  return offset != before;
}
bool scroll_traffic(int delta) { return scroll(g_traffic_offset, traffic_max_offset(), delta); }

ScopeView scope_view() {
  const int32_t half = g_snapshot.span_hz > g_snapshot.bandwidth_hz ? static_cast<int32_t>(g_snapshot.bandwidth_hz / 2) : 0;
  const bool health = g_view == View::rf_health;
  return {health ? kHealthPlot : kPlot, health ? kHealthWaterfall : kWaterfall, waterfall_style::Screen::lora,
          g_snapshot.frequency_hz, g_snapshot.span_hz, -half, half, false};
}

// One value in its own rect: repainted only when its text or colour changes.
void value_text(int guard, const Rect& r, const char* value, uint16_t color, const Font* font = kSmall,
                textdatum_t datum = middle_left, uint16_t background = kBg) {
  if (!g_guard[guard].changed(Signature().add(value).add(color))) return;
  clear(r, background);
  text_fit(value, datum == middle_left ? r.x : datum == middle_right ? r.x + r.w : r.cx(), r.cy(), r.w, color, font, datum);
}

// ---- On every tab ----
void draw_status() {
  const Snapshot& s = g_snapshot;
  value_text(kStatusGuard, status_cell(0), s.wifi_connected ? "WI-FI ONLINE" : "WI-FI OFFLINE",
             s.wifi_connected ? kGreen : kMuted);
  value_text(kStatusGuard + 1, status_cell(1), s.running ? "RX ONLY" : "RX STOPPED", s.running ? kGreen : kMuted, kSmall,
             middle_center);
  value_text(kStatusGuard + 2, status_cell(2), s.native_decoder_ready ? "DECODE" : "PHY PENDING",
             s.native_decoder_ready ? kGreen : kYellow, kSmall, middle_center);
  value_text(kStatusGuard + 3, status_cell(3), s.key_loaded ? "KEY LOADED" : "PUBLIC ONLY",
             s.key_loaded ? kGreen : kMuted, kSmall, middle_right);
}

void draw_actions() {
  const Snapshot& s = g_snapshot;
  const bool scope = g_view == View::overview || g_view == View::rf_health;
  for (int i = 0; i < kActionCount; ++i) {
    char label[24] = "";
    uint16_t color = kCyan;
    bool on = false;
    const auto set = [&](const char* value, bool lit = false, uint16_t lit_color = kGreen) {
      strlcpy(label, value, sizeof(label));
      on = lit;
      if (lit) color = lit_color;
    };
    switch (kActions[static_cast<int>(g_view)][i]) {
      case ActionKind::scan_toggle:
        if (s.survey_active)
          snprintf(label, sizeof(label), "SCAN %lu/%u", static_cast<unsigned long>(s.survey_progress),
                   static_cast<unsigned>(lora_channel::survey_span_count()));
        else
          strlcpy(label, "SCAN BAND", sizeof(label));
        on = s.survey_active;
        if (on) color = kGreen;
        break;
      case ActionKind::record_iq_toggle:
        set(s.iq_recording ? "CAPTURING IQ" : s.iq_busy ? "DECODING IQ" : s.iq_ready ? "SAVE IQ" : "RECORD IQ",
            s.iq_recording);
        break;
      case ActionKind::open_channels: set("CHANNELS"); break;
      case ActionKind::logging_toggle: set(s.sd_logging ? "SD LOG ON" : "SD LOG OFF", s.sd_logging); break;
      case ActionKind::filter_next:
        if (g_view == View::nodes) set(g_node_filter == 0 ? "FILTER: ALL" : "FAVORITES", g_node_filter != 0, kCyan);
        else set("FILTER TYPE");
        break;
      case ActionKind::toggle_favorite: {
        const Node* node = selected_node();
        set("FAVORITE", node && node->favorite, kYellow);
        break;
      }
      case ActionKind::refresh: set(g_node_details ? "HIDE DETAILS" : "VIEW DETAILS", g_node_details, kCyan); break;
      case ActionKind::export_log: set(g_view == View::traffic ? "SAVE LOG" : "EXPORT LOG"); break;
      case ActionKind::toggle_packet_details:
        set(g_traffic_details ? "MESSAGES" : "DETAILS", g_traffic_details, kCyan);
        break;
      case ActionKind::clear_events: set("CLEAR EVENTS"); break;
      case ActionKind::center_map: set("NODE CENTER"); break;
      case ActionKind::follow_node: set("FOLLOW NODE", g_follow_node, kCyan); break;
      default:
        if (i == kReceiverSlot) set("RECEIVER");
        else
          set(g_map_label_error ? "SAVE FAILED"
              : maps::preferences::labels(maps::preferences::Consumer::lora) ? "LABELS ON" : "LABELS OFF");
        break;
    }
    if (i == g_pressed_slot) {
      on = true;
      color = scope && color == kGreen ? kYellow : kGreen;   // still a visible change on a lit button
    }
    if (g_guard[kActionGuard + i].changed(Signature().add(label).add(color).add(on)))
      button(action_rect(i), label, color, on, kSmall);
  }
}

// ---- Packets ----
// A two- or three-line packet row; tapping it opens the packet in full. Uses guards `guard` (row) and `guard` + 1 (time).
void draw_event_row(int guard, const Rect& r, const Event* event, bool details, bool include_age, const char* empty) {
  if (event == nullptr) {
    if (!g_guard[guard].changed(Signature().add(empty))) return;
    clear(r);
    g_guard[guard + 1].invalidate();
    text_fit(empty, r.cx(), r.cy(), r.w, kMuted, kSmall, middle_center);
    return;
  }
  constexpr int kTimeW = 168;
  char sender[48];
  event_sender(*event, sender, sizeof(sender), true);
  if (g_guard[guard].changed(Signature().add(sender).add(event->packet_id).add(event->destination).add(event->port)
                                 .add(event->signal_tenths).add(event->snr_tenths).add(event->text)
                                 .add(event->encrypted).add(event->verified).add(details))) {
    g_guard[guard + 1].invalidate();
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, event->verified ? kGrid : kYellow);
    text_fit(sender, r.x + 10, r.y + 11, r.w - kTimeW - 24, event->verified ? kGreen : kYellow, kSmall);
    if (details) {
      char line[96]{};
      format_event_details(line, sizeof(line), *event);
      char* signal = strstr(line, "  RSSI");
      if (signal != nullptr) *signal = '\0';
      text_fit(line, r.x + 10, r.y + 27, r.w - 20, TFT_WHITE, kSmall);
      if (signal != nullptr) text_fit(signal + 2, r.x + 10, r.y + 43, r.w - 20, TFT_WHITE, kSmall);
    } else {
      text_fit(event_message(*event), r.x + 10, r.y + 20 + (r.h - 20) / 2, r.w - 20, TFT_WHITE, kBody);
    }
  }
  char received[32];
  format_event_time(received, sizeof(received), *event, millis(), include_age);
  value_text(guard + 1, {r.x + r.w - kTimeW - 8, r.y + 4, kTimeW, 15}, received, event->received_utc ? kMuted : kYellow,
             kSmall, middle_right, kPanel);
}

void draw_event_page() {
  const Event& e = g_open_event;
  char value[64], a[16], b[16];
  const auto field = [&](int line, const char* label, uint16_t color, const char* shown) {
    const Rect r = event_line(line);
    if (g_guard[kPageGuard + line].changed(Signature().add(shown).add(color))) {
      clear(r, kPanel);
      text(label, r.x, r.cy(), kCyan, kSmall, middle_left);
      text_fit(shown, r.x + 84, r.cy(), r.w - 84, color, kBody);
    }
  };
  const uint16_t sender_color = e.verified ? kGreen : kYellow;
  event_sender(e, value, sizeof(value), true);
  field(0, "FROM", sender_color, value);
  format_id(value, sizeof(value), e.destination);
  field(1, "TO", TFT_WHITE, value);
  snprintf(value, sizeof(value), "%08lX   PORT %u", static_cast<unsigned long>(e.packet_id), e.port);
  field(2, "ID", TFT_WHITE, value);
  format_event_time(value, sizeof(value), e, millis());
  field(3, "RECEIVED", e.received_utc ? TFT_WHITE : kYellow, value);
  strlcpy(a, kNone, sizeof(a));
  strlcpy(b, kNone, sizeof(b));
  if (e.signal_tenths != INT16_MAX) snprintf(a, sizeof(a), "%.1f", e.signal_tenths / 10.0);
  if (e.snr_tenths != INT16_MAX) snprintf(b, sizeof(b), "%.1f", e.snr_tenths / 10.0);
  snprintf(value, sizeof(value), "RSSI %s   SNR %s", a, b);
  field(4, "SIGNAL", kCyan, value);
  format_coord(a, sizeof(a), e.latitude_e7);
  format_coord(b, sizeof(b), e.longitude_e7);
  snprintf(value, sizeof(value), "%s   %s", a, b);
  field(5, "POSITION", TFT_WHITE, value);
  snprintf(value, sizeof(value), "%s%s", e.verified ? "VERIFIED" : "NOT VERIFIED", e.encrypted ? ", ENCRYPTED" : "");
  field(6, "STATE", sender_color, value);
  if (g_guard[kPageGuard + kEventLines].changed(Signature().add(event_message(e)))) {
    clear(kEventText, kPanel);
    text_wrapped(event_message(e), kEventText.cx(), kEventText.y + 12, kEventText.w, 24, 4, TFT_WHITE, kBody);
  }
}

// ---- OVERVIEW and RF HEALTH ----
void draw_recent(int guard, bool survey) {
  const Snapshot& s = g_snapshot;
  char value[48];
  if (g_guard[guard].changed(Signature().add(survey))) {
    for (int i = 0; i < 6; ++i) g_guard[guard + 1 + i].invalidate();
    clear({kRecentTitle.x, kRecentTitle.y, kRecentTitle.w, survey_row(2).y + survey_row(2).h - kRecentTitle.y});
    text(survey ? "SCAN RESULTS" : g_view == View::rf_health ? "RECENT EVENTS" : "RECENT", kRecentTitle.x,
         kRecentTitle.cy(), g_view == View::rf_health ? kGreen : kCyan, kSmall, middle_left);
    if (g_view == View::overview)
      text(survey ? "RELATIVE ENERGY" : "Meshtastic RX Monitor", kRecentTitle.x + kRecentTitle.w, kRecentTitle.cy(),
           kMuted, kSmall, middle_right);
  }
  if (survey) {
    for (int i = 0; i < static_cast<int>(kSurveyResultCapacity); ++i) {
      const Rect r = survey_row(i);
      const bool found = i < s.survey_result_count;
      snprintf(value, sizeof(value), "%d  %.3f MHz", i + 1, s.survey_results[i].frequency_hz / 1000000.0);
      value_text(guard + 1 + i * 2, {r.x, r.y, 250, r.h}, found ? value : "", TFT_WHITE, kBody);
      snprintf(value, sizeof(value), "%.1f dBFS", static_cast<double>(s.survey_results[i].level_dbfs));
      value_text(guard + 2 + i * 2, {r.x + 254, r.y, r.w - 254, r.h}, found ? value : "", kGreen, kBody, middle_right);
    }
    return;
  }
  for (int i = 0; i < kRecentRows; ++i) {
    // RF HEALTH always shows both rows, as WAITING until a packet arrives.
    const bool shown = i < s.event_count || g_view == View::rf_health;
    draw_event_row(guard + 1 + i * 2, recent_row(i), shown ? &s.events[i] : nullptr, false, true,
                   s.event_count == 0 && i == 0 ? "WAITING FOR VERIFIED TRAFFIC" : "");
  }
}

void draw_overview() {
  const Snapshot& s = g_snapshot;
  char value[48];
  snprintf(value, sizeof(value), "SIGNAL %.1f dBFS", static_cast<double>(s.relative_dbfs));
  value_text(kPageGuard, kSignal, value, kGreen, kSmall, middle_right);
  snprintf(value, sizeof(value), "CENTER %.3f MHz", s.frequency_hz / 1000000.0);
  value_text(kPageGuard + 1, kCenter, value, kCyan, kBody);
  snprintf(value, sizeof(value), "SF%u  BW %luk", s.sf, static_cast<unsigned long>(s.bandwidth_hz / 1000u));
  value_text(kPageGuard + 2, kModem, value, kGreen, kBody, middle_right);
  if (g_guard[kPageGuard + 3].changed(Signature().add(s.frequency_hz).add(s.span_hz))) {
    const uint32_t half = s.span_hz / 2u;
    clear(kAxis);
    snprintf(value, sizeof(value), "%.3f", (s.frequency_hz > half ? s.frequency_hz - half : 0) / 1000000.0);
    text(value, kAxis.x, kAxis.cy(), kMuted, kSmall, middle_left);
    snprintf(value, sizeof(value), "%.3f MHz", s.frequency_hz / 1000000.0);
    text(value, kAxis.cx(), kAxis.cy(), kCyan, kSmall);
    snprintf(value, sizeof(value), "%.3f", (s.frequency_hz + half) / 1000000.0);
    text(value, kAxis.x + kAxis.w, kAxis.cy(), kMuted, kSmall, middle_right);
  }
  draw_recent(kPageGuard + 4, s.survey_result_count != 0);
}

void draw_health() {
  const Snapshot& s = g_snapshot;
  static constexpr const char* kTitles[] = {"FREQUENCY", "REGION", "MONITOR", "ENCRYPTED", "NODES", "MODE"};
  char value[64];
  for (int i = 0; i < 6; ++i) {
    uint16_t color = TFT_WHITE;
    switch (i) {
      case 0: snprintf(value, sizeof(value), "%.3f MHz", s.frequency_hz / 1000000.0); break;
      case 1: strlcpy(value, s.region[0] ? s.region : "US", sizeof(value)); break;
      case 2:
        strlcpy(value, s.running ? "PASSIVE RX" : "STOPPED", sizeof(value));
        color = s.running ? kGreen : kMuted;
        break;
      case 3:
        snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(s.encrypted_frames));
        if (s.encrypted_frames) color = kYellow;
        break;
      case 4:
        snprintf(value, sizeof(value), "%u", s.node_count);
        color = kGreen;
        break;
      default:
        strlcpy(value, "RX ONLY", sizeof(value));
        color = kGreen;
        break;
    }
    if (!g_guard[kPageGuard + i].changed(Signature().add(value).add(color))) continue;
    const Rect r = metric_rect(i);
    card(r);
    text(kTitles[i], r.cx(), r.y + 10, kGreen, kSmall);
    text_fit(value, r.cx(), r.y + 27, r.w - 12, color, kBody, middle_center);
  }
  snprintf(value, sizeof(value), "RATE %.3f MSPS", s.effective_sps / 1000000.0);
  value_text(kPageGuard + 6, {kCounters.x, kCounters.y, 140, kCounters.h}, value, kGreen);
  snprintf(value, sizeof(value), "USB %lu  DROP %lu  CRC %lu", static_cast<unsigned long>(s.usb_overruns),
           static_cast<unsigned long>(s.consumer_drops), static_cast<unsigned long>(s.crc_ok));
  value_text(kPageGuard + 7, {kCounters.x + 144, kCounters.y, kCounters.w - 144, kCounters.h}, value, kCyan, kSmall,
             middle_right);
  draw_recent(kPageGuard + 8, false);
}

// ---- NODES ----
void format_node_age(char* out, size_t size, const Node& node) {
  if (node.seen_ms == 0) strlcpy(out, "SAVED", size);
  else snprintf(out, size, "%lus", static_cast<unsigned long>(node.id == 0 ? 0 : (millis() - node.seen_ms) / 1000u));
}

const char* log_status() { return g_snapshot.log_status[0] ? g_snapshot.log_status : "EXPORTS RECENT EVENTS"; }

void draw_node_list() {
  char value[64];
  const size_t count = visible_node_count();
  g_node_offset = std::min(g_node_offset, node_max_offset());
  if (count) snprintf(value, sizeof(value), "%u-%u / %u", static_cast<unsigned>(g_node_offset + 1),
                      static_cast<unsigned>(std::min<size_t>(g_node_offset + kNodeRows, count)), static_cast<unsigned>(count));
  else value[0] = '\0';
  value_text(kPageGuard, kListRange, value, kMuted, kSmall, middle_right);
  for (int row = 0; row < kNodeRows; ++row) {
    const Rect cell_rect = node_row(row);
    const Rect r{cell_rect.x, cell_rect.y, cell_rect.w, cell_rect.h - 2};
    const int guard = kPageGuard + 1 + row * 2;
    size_t index = 0;
    const Node* node = visible_node_at(g_node_offset + row, &index);
    if (node == nullptr) {
      const char* empty = count || row != kNodeRows / 2 ? "" : g_node_filter == 0 ? "NO VERIFIED NODES" : "NO FAVORITE NODES";
      if (g_guard[guard].changed(Signature().add(empty))) {
        clear(cell_rect);
        g_guard[guard + 1].invalidate();
        text(empty, r.cx(), r.cy(), kMuted);
      }
      continue;
    }
    const bool selected = index == g_snapshot.selected_node;
    const uint16_t fill = selected ? kSelectedFill : kBg;
    char name[32];
    node_name(*node, name, sizeof(name));
    if (g_guard[guard].changed(Signature().add(name).add(node->id).add(node->favorite).add(node->hops)
                                   .add(node->battery_percent).add(node->signal_tenths).add(node->snr_tenths).add(selected))) {
      g_guard[guard + 1].invalidate();
      M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 7, fill);
      M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 7, selected ? kGreen : kGrid);
      const int name_x = r.x + (node->favorite ? 32 : 10);
      if (node->favorite) draw_star(r.x + 17, r.cy(), kYellow);
      text_fit(name, name_x, r.cy(), kHopsX - 6 - name_x, selected ? kGreen : TFT_WHITE);
      if (node->hops == UINT8_MAX) strlcpy(value, kNone, sizeof(value));
      else snprintf(value, sizeof(value), "%u", node->hops);
      text(value, kHopsX, r.cy(), TFT_WHITE, kSmall, middle_left);
      const bool battery = node->battery_percent != UINT8_MAX;
      if (battery) snprintf(value, sizeof(value), "%u%%", node->battery_percent);
      else strlcpy(value, kNone, sizeof(value));
      text(value, kBatteryX, r.cy(), battery ? kGreen : kMuted, kSmall, middle_left);
      if (node->signal_tenths == INT16_MAX) strlcpy(value, kNone, sizeof(value));
      else if (node->snr_tenths == INT16_MAX) snprintf(value, sizeof(value), "%d", node->signal_tenths / 10);
      else snprintf(value, sizeof(value), "%d/%d", node->signal_tenths / 10, node->snr_tenths / 10);
      text_fit(value, kSignalX, r.cy(), r.x + r.w - 4 - kSignalX, TFT_WHITE, kSmall);
    }
    format_node_age(value, sizeof(value), *node);
    value_text(guard + 1, {kAgeX, r.y + 12, kSignalX - 2 - kAgeX, r.h - 24}, value, kMuted, kSmall, middle_left, fill);
  }
  const bool up = g_node_offset > 0, down = g_node_offset < node_max_offset();
  if (g_guard[kPageGuard + 11].changed(Signature().add(up).add(down))) {
    button(kNodeUp, "^", up ? kCyan : kMuted);
    button(kNodeDown, "v", down ? kCyan : kMuted);
  }
  const Node* node = selected_node();
  char id[16];
  if (node) {
    node_name(*node, value, sizeof(value));
    format_id(id, sizeof(id), node->id);
  } else {
    strlcpy(value, kNone, sizeof(value));
    id[0] = '\0';
  }
  if (g_guard[kPageGuard + 12].changed(Signature().add(value).add(id).add(log_status()))) {
    const Rect& r = kNodeStrip;
    clear(r);
    text("SELECTED NODE", r.x + 8, r.y + 12, kCyan, kSmall, middle_left);
    text_fit(value, r.x + 128, r.y + 12, 142, node ? kGreen : kMuted, kSmall);
    text(id, r.x + r.w - 6, r.y + 12, TFT_WHITE, kSmall, middle_right);
    text_fit(log_status(), r.cx(), r.y + 32, r.w - 12, kMuted, kSmall, middle_center);
  }
}

void draw_node_details() {
  const Node* node = selected_node();
  char value[64];
  if (node) node_name(*node, value, sizeof(value));
  else strlcpy(value, kNone, sizeof(value));
  const bool favorite = node && node->favorite;
  if (g_guard[kPageGuard].changed(Signature().add(value).add(node != nullptr).add(favorite))) {
    clear(kNodeName, kPanel);
    if (favorite) draw_star(kNodeName.x + 14, kNodeName.cy(), kYellow);
    text_fit(value, kNodeName.x + (favorite ? 34 : 0), kNodeName.cy(), kNodeName.w - 34, node ? kGreen : kMuted, kTitle);
  }
  static constexpr const char* kLabels[kNodeLines] = {"ID", "LAST", "LATITUDE", "LONGITUDE", "SIGNAL", "TELEMETRY", "LOG"};
  for (int i = 0; i < kNodeLines; ++i) {
    char a[16], b[16];
    strlcpy(a, kNone, sizeof(a));
    strlcpy(b, kNone, sizeof(b));
    strlcpy(value, kNone, sizeof(value));
    uint16_t color = TFT_WHITE;
    if (i == kNodeLines - 1) {
      strlcpy(value, log_status(), sizeof(value));
      color = kMuted;
    } else if (node) {
      switch (i) {
        case 0: format_id(value, sizeof(value), node->id); break;
        case 1:
          format_node_age(value, sizeof(value), *node);
          color = kCyan;
          break;
        case 2: format_coord(value, sizeof(value), node->latitude_e7); break;
        case 3: format_coord(value, sizeof(value), node->longitude_e7); break;
        case 4:
          if (node->signal_tenths != INT16_MAX) snprintf(a, sizeof(a), "%d", node->signal_tenths / 10);
          if (node->snr_tenths != INT16_MAX) snprintf(b, sizeof(b), "%.1f", node->snr_tenths / 10.0);
          snprintf(value, sizeof(value), "RSSI %s   SNR %s", a, b);
          color = kCyan;
          break;
        default:
          if (node->battery_percent != UINT8_MAX) snprintf(a, sizeof(a), "%u%%", node->battery_percent);
          if (node->hops != UINT8_MAX) snprintf(b, sizeof(b), "%u", node->hops);
          snprintf(value, sizeof(value), "BAT %s   HOPS %s", a, b);
          break;
      }
    }
    const Rect r = node_line(i);
    value_text(kPageGuard + 1 + i, {r.x + 100, r.y, r.w - 100, r.h}, value, color, kBody, middle_left, kPanel);
    if (g_guard[kPageGuard + 1 + kNodeLines + i].changed(Signature().add(i)))
      text(kLabels[i], r.x, r.cy(), kCyan, kSmall, middle_left);
  }
}

// ---- TRAFFIC ----
void draw_traffic() {
  char value[64];
  const size_t count = visible_event_count();
  g_traffic_offset = std::min(g_traffic_offset, traffic_max_offset());
  const char* filter = g_traffic_filter == 0 ? "ALL" : "SUPPORTED";
  if (count)
    snprintf(value, sizeof(value), "FILTER: %s   %u-%u / %u", filter, static_cast<unsigned>(g_traffic_offset + 1),
             static_cast<unsigned>(std::min(g_traffic_offset + kTrafficRows, count)), static_cast<unsigned>(count));
  else
    snprintf(value, sizeof(value), "FILTER: %s", filter);
  value_text(kPageGuard, kListRange, value, kCyan, kSmall, middle_right);
  for (int i = 0; i < static_cast<int>(kTrafficRows); ++i)
    draw_event_row(kPageGuard + 1 + i * 2, traffic_row(i), visible_event_at(g_traffic_offset + i), g_traffic_details,
                   g_traffic_details, count == 0 && i == 2 ? "WAITING FOR DECODED TRAFFIC" : "");
  const bool up = g_traffic_offset > 0, down = g_traffic_offset < traffic_max_offset();
  if (g_guard[kPageGuard + 11].changed(Signature().add(up).add(down))) {
    button(kTrafficUp, "^", up ? kCyan : kMuted);
    button(kTrafficDown, "v", down ? kCyan : kMuted);
  }
}

// ---- MAP ----
void free_map_canvas() {
  delete g_map_canvas;   // the destructor frees the sprite
  g_map_canvas = nullptr;
}

// Made once when the map opens: basemap, markers and zoom buttons are composed here and shown in one push.
void make_map_canvas() {
  if (g_map_canvas != nullptr) return;
  g_map_canvas = new M5Canvas(&M5.Display);
  g_map_canvas->setPsram(true);
  g_map_canvas->setColorDepth(16);
  if (g_map_canvas->createSprite(kMapW, kMapH)) g_map_canvas->fillSprite(kBg);
  else free_map_canvas();   // no memory: the map is drawn straight onto the display
}

void draw_zoom_button(lgfx::v1::LovyanGFX& g, int x, int y, const char* title) {
  g.fillRoundRect(x, y, kMapZoomSize, kMapZoomSize, 8, kPanel);
  g.drawRoundRect(x, y, kMapZoomSize, kMapZoomSize, 8, kCyan);
  g.setFont(kTitle);
  g.setTextSize(1);
  g.setTextDatum(middle_center);
  g.setTextColor(TFT_WHITE);
  g.drawString(title, x + kMapZoomSize / 2, y + kMapZoomSize / 2);
  g.setFont(nullptr);
}

void draw_map_controls() { draw_actions(); }

void draw_map_dynamic(bool = true) {
  ORCSDR_EXT_RAM_OBJECT(maps::FrameInfo, map_info);
  g_map_revision_seen = maps::revision();
  place_map_camera();
  if (!g_map_center_set) {
    if (g_guard[kPageGuard].changed(Signature().add(false))) {
      clear(kMap);
      M5.Display.drawRect(kMap.x, kMap.y, kMap.w, kMap.h, kGrid);
      text("NO MAPPABLE POSITION", kMap.cx(), kMap.cy() - 14, kMuted);
      text_wrapped("Set receiver location or select a positioned node.", kMap.cx(), kMap.cy() + 14, kMap.w - 24, 18, 2,
                   kMuted, kSmall);
    }
  } else {
    g_guard[kPageGuard].invalidate();
    const bool off_screen = g_map_canvas != nullptr;
    lgfx::v1::LovyanGFX& g = off_screen ? static_cast<lgfx::v1::LovyanGFX&>(*g_map_canvas)
                                        : static_cast<lgfx::v1::LovyanGFX&>(M5.Display);
    const int ox = off_screen ? 0 : kMapX, oy = off_screen ? 0 : kMapY;
    paint_map(g, ox, oy, &map_info);
    draw_zoom_button(g, ox + kMapZoomX - kMapX, oy + kMapZoomY - kMapY, "+");
    draw_zoom_button(g, ox + kMapZoomX - kMapX, oy + kMapZoomY - kMapY + kMapZoomStep, "-");
    if (off_screen) g_map_canvas->pushSprite(kMapX, kMapY);
  }
  const Node* node = map_node();
  char value[96], a[16], b[16];
  const auto split = [](int line, int left_w, bool right) {
    const Rect r = map_line(line);
    return right ? Rect{r.x + left_w + 4, r.y, r.w - left_w - 4, r.h} : Rect{r.x, r.y, left_w, r.h};
  };
  if (node) {
    char name[32];
    node_name(*node, name, sizeof(name));
    snprintf(value, sizeof(value), "SELECTED NODE  %s", name);
  } else {
    strlcpy(value, "NO NODE SELECTED", sizeof(value));
  }
  value_text(kPageGuard + 1, split(0, 316, false), value, node ? kGreen : kMuted);
  value_text(kPageGuard + 2, split(0, 316, true),
             g_follow_node ? (node && has_map_position(*node) ? "FOLLOWING" : "WAITING POSITION") : "FREE MAP",
             g_follow_node ? kGreen : kCyan, kSmall, middle_right);
  value[0] = '\0';
  if (node) {
    format_coord(a, sizeof(a), node->latitude_e7);
    format_coord(b, sizeof(b), node->longitude_e7);
    snprintf(value, sizeof(value), "%s   %s", a, b);
  }
  value_text(kPageGuard + 3, split(1, 316, false), value, TFT_WHITE);
  snprintf(value, sizeof(value), "ZOOM %u", g_map_camera.zoom);
  value_text(kPageGuard + 4, split(1, 316, true), g_map_center_set ? value : "", kMuted, kSmall, middle_right);
  snprintf(value, sizeof(value), "OFFLINE MAP   %s", g_map_center_set ? map_info.title : "NO VERIFIED CENTER");
  value_text(kPageGuard + 5, map_line(2), value, kMuted);
  value_text(kPageGuard + 6, split(3, 264, false), g_map_center_set ? map_info.status : "", kMuted);
  value_text(kPageGuard + 7, split(3, 264, true), "VERIFIED POSITIONS ONLY", kMuted, kSmall, middle_right);
}

// ---- Channel picker ----
void draw_channels() {
  const Snapshot& s = g_snapshot;
  char value[64];
  if (g_guard[kPageGuard].changed(Signature().add(true))) {
    M5.Display.fillRoundRect(kChannels.x, kChannels.y, kChannels.w, kChannels.h, 14, kBg);
    M5.Display.drawRoundRect(kChannels.x, kChannels.y, kChannels.w, kChannels.h, 14, kCyan);
    text("MESHTASTIC LONGFAST", kChannelsTitle.x, kChannelsTitle.cy(), kCyan, kBody, middle_left);
    button(kClose, "CLOSE", kYellow);
    for (int row = 0; row < 2; ++row) {
      button(picker_prev(row), "<", kCyan, false, kTitle);
      button(picker_next(row), ">", kCyan, false, kTitle);
      text(row == 0 ? "REGION" : "SLOT", picker_value(row).cx(), picker_value(row).y + 10, kMuted, kSmall);
    }
  }
  const auto value_rect = [](int row) {
    const Rect r = picker_value(row);
    return Rect{r.x, r.y + 20, r.w, r.h - 20};
  };
  value_text(kPageGuard + 1, value_rect(0), s.region[0] ? s.region : "US", kGreen, kTitle, middle_center);
  snprintf(value, sizeof(value), "%u / %u", s.channel_slot, s.channel_count);
  value_text(kPageGuard + 2, value_rect(1), value, TFT_WHITE, kTitle, middle_center);
  snprintf(value, sizeof(value), "%.3f MHz   DEFAULT SLOT %u", s.frequency_hz / 1000000.0, s.default_slot);
  value_text(kPageGuard + 3, kChannelInfo, value, s.channel_slot == s.default_slot ? kGreen : kMuted, kBody, middle_center);
}

// Everything that changes with the receiver, except the map image (draw_map_dynamic).
void draw_dynamic() {
  draw_status();
  if (g_channels_open) return draw_channels();
  if (g_event_open) return draw_event_page();
  switch (g_view) {
    case View::overview: draw_overview(); break;
    case View::nodes:
      if (g_node_details) draw_node_details();
      else draw_node_list();
      break;
    case View::traffic: draw_traffic(); break;
    case View::rf_health: draw_health(); break;
    default: break;
  }
  draw_actions();
}
void draw_lists() { draw_dynamic(); }

// The whole page under the header: a tab, details, packet or picker was opened or closed.
void draw_static() {
  M5.Display.startWrite();
  M5.Display.clearScrollRect();
  clear({0, kHeaderH, 480, 480 - kHeaderH});
  for (auto& guard : g_guard) guard.invalidate();
  if (g_view != View::map) free_map_canvas();
  tabs(kTabNames, kTabCount, static_cast<int>(g_view));
  if (g_event_open) {
    card(kEventCard);
    button(kBack, "BACK");
  } else if (g_view == View::overview || g_view == View::rf_health) {
    scope_static(scope_view());
    if (g_view == View::overview) text("PASSIVE LORA MONITOR", kTitleRow.x, kTitleRow.cy(), kGreen, kSmall, middle_left);
  } else if (g_view == View::nodes && g_node_details) {
    card(kNodeCard);
  } else if (g_view == View::nodes) {
    text("RECENTLY SEEN NODES", kListTitle.x, kListTitle.cy(), kCyan, kSmall, middle_left);
    static constexpr struct { const char* name; int x; } kHeads[] = {
        {"NAME", X + 10}, {"HOPS", kHopsX}, {"BATTERY", kBatteryX}, {"AGE", kAgeX}, {"SIGNAL", kSignalX}};
    for (const auto& head : kHeads) text(head.name, head.x, kColumns.cy(), kCyan, kSmall, middle_left);
  } else if (g_view == View::traffic) {
    text("DECODED TRAFFIC", kListTitle.x, kListTitle.cy(), kGreen, kSmall, middle_left);
  } else {
    make_map_canvas();
    draw_map_dynamic();
  }
  if (g_channels_open) {   // the page behind the picker, once
    draw_overview();
    draw_actions();
    for (int i = kPageGuard; i < static_cast<int>(std::size(g_guard)); ++i) g_guard[i].invalidate();
  }
  draw_dynamic();
  M5.Display.endWrite();
}

// Shows the press at once (before slow SD work); service_press() ends it.
void press(int slot) {
  g_pressed_slot = slot;
  g_pressed_ms = millis();
  draw_actions();
}

void service_press() {
  if (g_pressed_slot < 0 || millis() - g_pressed_ms < kPressShownMs) return;
  g_pressed_slot = -1;
  if (!g_channels_open && !g_event_open) draw_actions();
}

void close_overlays() {
  g_channels_open = g_event_open = false;
  g_pressed_slot = -1;
}

Action open_event(const Event* event) {
  if (event == nullptr) return {};
  g_open_event = *event;
  g_event_open = true;
  g_pressed_slot = -1;
  draw_static();
  return {};
}

// Boot self-check: the button table matches the 1280x720 screen's controls.
bool compact_controls_ok() {
  const auto is = [](View view, int slot, ActionKind kind) { return kActions[static_cast<int>(view)][slot] == kind; };
  return is(View::nodes, 0, ActionKind::filter_next) && is(View::nodes, 1, ActionKind::toggle_favorite) &&
         is(View::nodes, kDetailsSlot, ActionKind::refresh) && is(View::nodes, 3, ActionKind::export_log) &&
         is(View::traffic, 0, ActionKind::toggle_packet_details) && is(View::traffic, 1, ActionKind::export_log) &&
         is(View::traffic, 2, ActionKind::filter_next) && is(View::traffic, 3, ActionKind::clear_events) &&
         visible_node_count() == 1 && node_max_offset() == 0;
}

}  // namespace

void enter(const Snapshot& snapshot) {
  g_snapshot = snapshot;
  g_active = true;
  close_overlays();
  g_node_details = false;
  start_map_camera();
  g_last_dynamic_ms = g_last_spectrum_ms = 0;
  g_waterfall_floor_valid = false;
  audio_header::reset(g_audio_control);
  draw();
}

void leave() {
  g_map_drag = false;
  close_overlays();
  free_map_canvas();
  if (!g_active) return;
  M5.Display.clearScrollRect();
  g_active = false;
}

void draw() {
  if (!g_active) return;
  dashboard_header("LORA MESH", g_audio_control, 0, g_snapshot.sound_enabled, g_snapshot.battery_percent);
  draw_static();
}

void update(const Snapshot& snapshot) {
  if (!g_active) return;
  dashboard_header_update(g_snapshot.battery_percent, snapshot.battery_percent, g_snapshot.sound_enabled,
                          snapshot.sound_enabled);
  const bool nodes_changed = map_nodes_changed(snapshot);
  const bool content_changed = nodes_changed || snapshot.revision != g_snapshot.revision ||
                               snapshot.frequency_hz != g_snapshot.frequency_hz ||
                               snapshot.region_index != g_snapshot.region_index || snapshot.running != g_snapshot.running;
  g_snapshot = snapshot;
  const uint32_t now = millis();
  if (!content_changed && now - g_last_dynamic_ms < kValueRefreshMs) return;
  g_last_dynamic_ms = now;
  M5.Display.startWrite();
  // The basemap is repainted only for a new frame or moved nodes, never for counters.
  if (g_view == View::map && (nodes_changed || g_map_revision_seen != maps::revision())) draw_map_dynamic();
  draw_dynamic();
  M5.Display.endWrite();
}

void draw_spectrum(const float* levels, size_t first_bin, size_t visible_bins, float /*floor*/) {
  if (!spectrum_active() || levels == nullptr || visible_bins < 2) return;
  const uint32_t now = millis();
  if (now - g_last_spectrum_ms < kSpectrumRefreshIntervalMs) return;
  g_last_spectrum_ms = now;
  scope_frame(scope_view(), levels, first_bin, visible_bins, track_noise_floor(levels, first_bin, visible_bins));
}

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return {};
  if (g_channels_open) {
    if (picker_prev(0).contains(x, y)) return {ActionKind::region_previous};
    if (picker_next(0).contains(x, y)) return {ActionKind::region_next};
    if (picker_prev(1).contains(x, y)) return {ActionKind::channel_previous};
    if (picker_next(1).contains(x, y)) return {ActionKind::channel_next};
    if (kChannels.contains(x, y) && !kClose.contains(x, y)) return {};
    g_channels_open = false;
    draw_static();
    return {};
  }
  if (audio_header::home_hit(x, y)) return {ActionKind::exit_home};
  if (audio_header::settings_hit(x, y)) return {ActionKind::open_settings};
  if (const int next = tab_at(x, y, kTabCount); next >= 0) return {ActionKind::select_view, static_cast<uint32_t>(next)};
  if (g_event_open) {
    if (kBack.contains(x, y)) {
      g_event_open = false;
      draw_static();
    }
    return {};
  }
  for (int slot = 0; slot < kActionCount; ++slot) {
    if (!action_rect(slot).contains(x, y)) continue;
    press(slot);
    if (g_view == View::nodes && slot == kDetailsSlot) {
      g_node_details = !g_node_details;
      draw_static();
    } else if (g_view == View::map && slot == kLabelsSlot) {
      using maps::preferences::Consumer;
      g_map_label_error = !maps::preferences::set_labels(Consumer::lora, !maps::preferences::labels(Consumer::lora));
      draw_actions();
      draw_map_dynamic(false);
    } else if (g_view == View::map && slot == kReceiverSlot) {
      map_control(MapControl::receiver);
    }
    return {kActions[static_cast<int>(g_view)][slot]};
  }
  const auto recent_tap = [&]() -> const Event* {
    for (int i = 0; i < kRecentRows; ++i)
      if (recent_row(i).contains(x, y) && i < g_snapshot.event_count) return &g_snapshot.events[i];
    return nullptr;
  };
  switch (g_view) {
    case View::overview:
      if (!scope_chip_tap(scope_view(), x, y) && g_snapshot.survey_result_count == 0) return open_event(recent_tap());
      break;
    case View::rf_health:
      if (!scope_chip_tap(scope_view(), x, y)) return open_event(recent_tap());
      break;
    case View::nodes:
      if (g_node_details) break;
      if (kNodeUp.contains(x, y) || kNodeDown.contains(x, y)) {
        if (scroll(g_node_offset, node_max_offset(), kNodeUp.contains(x, y) ? -kNodeRows : kNodeRows)) draw_dynamic();
        break;
      }
      for (int row = 0; row < kNodeRows; ++row) {
        size_t index = 0;
        if (node_row(row).contains(x, y) && visible_node_at(g_node_offset + row, &index))
          return {ActionKind::select_node, static_cast<uint32_t>(index)};
      }
      break;
    case View::traffic:
      if (kTrafficUp.contains(x, y) || kTrafficDown.contains(x, y)) {
        if (scroll_traffic(kTrafficUp.contains(x, y) ? -1 : 1)) draw_dynamic();
        break;
      }
      for (int row = 0; row < static_cast<int>(kTrafficRows); ++row)
        if (traffic_row(row).contains(x, y)) return open_event(visible_event_at(g_traffic_offset + row));
      break;
    case View::map:
      if (kZoomIn.contains(x, y)) map_control(MapControl::zoom_in);
      else if (kZoomOut.contains(x, y)) map_control(MapControl::zoom_out);
      break;
    default: break;
  }
  return {};
}

bool active() { return g_active; }
bool spectrum_active() {
  return g_active && !g_channels_open && !g_event_open && (g_view == View::overview || g_view == View::rf_health);
}
View view() { return g_view; }

void open_channel_picker() {
  if (!g_active) return;
  close_overlays();
  g_view = View::overview;
  g_channels_open = true;
  draw_static();
}

// A tab change: the header stays as it is, so the battery, BIAS badge and buttons do not flash.
void show_documentation_view(View view_value, const Snapshot& snapshot) {
  g_view = view_value;
  if (!g_active) {
    enter(snapshot);
    return;
  }
  g_snapshot = snapshot;
  close_overlays();
  g_node_details = false;
  start_map_camera();
  draw_static();
}

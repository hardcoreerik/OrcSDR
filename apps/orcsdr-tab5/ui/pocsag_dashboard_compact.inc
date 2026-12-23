// 480x480 view of the pager dashboard (CoreP4X). Included by pocsag_dashboard.cpp inside its unnamed namespace: that file
// owns the state, the lists, the message inspector and every label; the files here only draw and lay out.
// Every widget is composed off screen (pocsag_canvas.hpp) and copied over, so nothing on the panel is seen blank.

enum class LivePage : uint8_t { pages, receiver, watch, scan };
enum class SignalPage : uint8_t { symbols, status, pages, setup };
LivePage g_live_page = LivePage::pages;
SignalPage g_signal_page = SignalPage::symbols;
bool g_filter_menu = false;     // PAGES: the filter choices cover the list
bool g_chan_menu = false;       // CHANNELS: scopes, filters and list options cover the list
bool g_cap_detail = false;      // CAPCODES: the details cover the list
uint32_t g_cap_code = 0, g_cap_hz = 0;   // the capcode those details belong to, wherever the list has moved it
bool g_guide_second = false;    // each guide page is shown in two halves
size_t g_read_page = 0, g_read_pages = 1;   // the reader's text, a screenful at a time

void reset_subpages() {
  g_live_page = LivePage::pages;
  g_signal_page = SignalPage::symbols;
  g_filter_menu = g_chan_menu = g_cap_detail = g_guide_second = false;
}

bool on(const Rect& r, int32_t x, int32_t y) { return r.contains(x, y); }

template <class Fn> void compose(const Rect& r, uint16_t background, Fn&& fn) {
  compose(r.x, r.y, r.w, r.h, background, fn);
}
void card(const Rect& r) { card(r.x, r.y, r.w, r.h); }

// 12 px text. There is no 12 px accented font: such text uses the 18 px one.
void small_font(const char* value) {
  if (needs_latin1(value)) set_text_font(ink, 1, value);
  else ink.setFont(cui::kSmall);
  ink.setTextSize(1);
}
void small(const char* value, int x, int y, uint16_t color = kMuted, textdatum_t datum = middle_left) {
  small_font(value);
  ink.setTextDatum(datum);
  ink.setTextColor(color);
  ink.drawString(value, x, y);
}
// Cut at `width` with "..", left aligned.
void small_fit(const char* value, int x, int y, int width, uint16_t color = kMuted) {
  char line[128];
  snprintf(line, sizeof(line) - 2, "%s", value);
  for (char* p = line; *p; ++p) if (static_cast<unsigned char>(*p) < ' ') *p = ' ';
  size_t length = trim_partial_utf8(line, std::strlen(line));
  small_font(line);
  if (ink.textWidth(line) > width) {
    while (length && ink.textWidth(line) + ink.textWidth("..") > width) {
      line[--length] = '\0';
      length = trim_partial_utf8(line, length);
    }
    std::strcat(line, "..");
  }
  small(line, x, y, color);
}

void box(const Rect& r, uint16_t fill, uint16_t border) {
  ink.fillRoundRect(r.x, r.y, r.w, r.h, 7, fill);
  ink.drawRoundRect(r.x, r.y, r.w, r.h, 7, border);
}
// 18 px label, or 12 px when that does not fit.
void btn(const Rect& r, const char* label, uint16_t fill, uint16_t border, uint16_t color) {
  box(r, fill, border);
  set_text_font(ink, 1, label);
  ink.setTextSize(1);
  if (ink.textWidth(label) <= r.w - 10) text(label, r.cx(), r.cy(), color, 1);
  else small(label, r.cx(), r.cy(), color, middle_center);
}
void choice(const Rect& r, const char* label, bool selected, uint16_t fill = 0x0928, uint16_t color = kCyan) {
  btn(r, label, selected ? fill : kPanel, selected ? color : kBorder, selected ? color : TFT_LIGHTGREY);
}
void arrow(const Rect& r, const char* label, bool enabled) {
  btn(r, label, enabled ? 0x0928 : 0x1082, enabled ? kCyan : kBorder, enabled ? TFT_WHITE : kMuted);
}
// A small caption over a value, for buttons that open or cycle something.
void btn_value(const Rect& r, const char* caption, const char* value, uint16_t color) {
  box(r, 0x0928, color);
  small(caption, r.cx(), r.y + 12, kMuted, middle_center);
  set_text_font(ink, 1, value);
  if (ink.textWidth(value) <= r.w - 8) text(value, r.cx(), r.y + 30, color, 1);
  else small(value, r.cx(), r.y + 30, color, middle_center);
}
void segments(const char* const (&names)[4], int selected) {
  compose(kSegments, kBg, [&] { for (int i = 0; i < 4; ++i) choice(segment(i), names[i], i == selected); });
}

// ---- Header, receiver strip and tabs ------------------------------------------------------------------------------
uint32_t g_strip_key = 0;

uint32_t strip_key(const Snapshot& s) {
  uint32_t h = mix(mix(2166136261u, static_cast<uint32_t>(s.decoder_stats.lock)), s.decoder_stats.messages_decoded);
  if (s.scanning) h = mix(mix(h, static_cast<uint32_t>(s.scan_index) + 1u), static_cast<uint32_t>(s.scan_count));
  return mix(h, (s.burst_watch ? 1u : 0u) | (s.burst_rate_sps >= 3000000u ? 2u : 0u));
}

// Mode, frequency with the lock state and page count (the Tab5 keeps those two in its status bar), SCAN and the guide.
void draw_receiver_row() {
  compose(kStrip, kBg, [&] {
    const Snapshot& snapshot = live_snapshot();
    uint32_t hz = 0;
    const char* label = nullptr;
    bool from_page = false;
    resolve_receiver_row_display(snapshot, &hz, &label, &from_page);
    remember_row(snapshot, hz, label);
    g_strip_key = strip_key(snapshot);

    char mode[16];
    uint16_t mode_col = kCyan, mode_fill = 0x0928;
    mode_pill(snapshot, mode, &mode_col, &mode_fill);
    btn(kModePill, mode, mode_fill, mode_col, mode_col);

    box(kFreqBox, kPanel, snapshot.scanning ? kBorder : kCyan);
    const int x = kFreqBox.x + 8, right = kFreqBox.x + kFreqBox.w - 8, y1 = kFreqBox.y + 15, y2 = kFreqBox.y + 34;
    char value[24];
    snprintf(value, sizeof(value), "%.4f", hz / 1000000.0);
    text(value, x, y1, (from_page && hz != current_channel_hz(snapshot)) ? kCyan : TFT_WHITE, 1, middle_left);
    small("MHz", x + ink.textWidth(value) + 5, y1 + 2, kMuted);
    const Stats& stats = snapshot.decoder_stats;
    char state[24];
    uint16_t state_col = lock_state_color(stats.lock);
    if (snapshot.scanning) {
      snprintf(state, sizeof(state), "SCANNING %u/%u", static_cast<unsigned>(snapshot.scan_index + 1),
               static_cast<unsigned>(snapshot.scan_count));
      state_col = kYellow;
    } else {
      snprintf(value, sizeof(value), "%u MSGS", static_cast<unsigned>(stats.messages_decoded));
      small(value, right, y1 + 2, TFT_WHITE, middle_right);
      snprintf(state, sizeof(state), "%s", lock_state_label(stats.lock));
    }
    small(state, x, y2, state_col);
    const int state_w = ink.textWidth(state);
    if (label && label[0]) small_fit(label, x + state_w + 8, y2, right - x - state_w - 8, kGreen);

    btn(kStripScan, snapshot.scanning ? "STOP" : "SCAN", snapshot.scanning ? 0x4000 : TFT_DARKCYAN,
        snapshot.scanning ? kRed : kCyan, TFT_WHITE);
    btn(kInfoBtn, "i", g_info_open ? 0x0928 : kPanel, g_info_open ? kCyan : kBorder, kCyan);
  });
}

void draw_header_live_values() {
  if (strip_key(live_snapshot()) != g_strip_key) draw_receiver_row();
}

void draw_header() {
  audio_header::draw_brand("POCSAG/FLEX");
  audio_header::draw_battery(M5.Power.getBatteryLevel());
  audio_header::draw_home_button();
  audio_header::draw_mute_button(true);
  audio_header::draw_settings_button();
}

void draw_tabs() {
  static constexpr const char* kNames[kTabCount] = {"LIVE", "PAGES", "CHANNELS", "CAPCODES", "SIGNAL"};
  cui::tabs(kNames, kTabCount, static_cast<int>(g_view));
}

// Marks a tapped control at once and has the page repainted from the next snapshot, which carries the result.
void ack(const Rect& r) {
  ink.drawRoundRect(r.x, r.y, r.w, r.h, 7, TFT_WHITE);
  ink.drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 6, TFT_WHITE);
  g_strip_key = 0;
  g_live_keys.valid = g_chan_keys.valid = g_sig_keys.valid = false;
  g_card_keys = CardKeys{};
}

#include "pocsag_dashboard_compact_live.inc"
#include "pocsag_dashboard_compact_reader.inc"
#include "pocsag_dashboard_compact_signal.inc"
#include "pocsag_dashboard_compact_pages.inc"
#include "pocsag_dashboard_compact_capcodes.inc"
#include "pocsag_dashboard_compact_channels.inc"

// Repaints what changed on the PAGES and CAPCODES tabs and in the Activity overlay.
void update_cards() {
  if (g_view == View::capcodes) sync_capcode_detail();
  const CardKeys now = compute_card_keys();
  const bool first = now.first != g_card_keys.first, second = now.second != g_card_keys.second;
  if (g_info_open || g_popup == PopupMode::message_detail) {   // covered; drawn again when that closes
  } else if (g_view == View::capcodes) {
    if (g_cap_detail ? second : first) draw_capcodes();
  } else if (g_view == View::signal && g_popup == PopupMode::activity_stats) {
    if (first) draw_activity_kpis();
    if (second) draw_activity_types();
    if (now.third != g_card_keys.third) draw_activity_top();
  } else if (g_view == View::pages) {
    if (first || second) draw_pages();
  }
  g_card_keys = now;
}

// ---- Guide --------------------------------------------------------------------------------------------------------
void draw_info_modal() {
  compose(kBody, kBg, [&] {
    card(kGuideText);
    char hdr[64];
    snprintf(hdr, sizeof(hdr), "POCSAG / FLEX MONITOR GUIDE (%u/%u)%s", static_cast<unsigned>(g_info_page + 1),
             static_cast<unsigned>(kInfoPages), g_guide_second ? " - continued" : "");
    small(hdr, kGuideText.x + 10, kGuideText.y + 12, kCyan);
    int y = kGuideText.y + 34;
    const int start = g_guide_second ? 4 : 0;
    for (int i = start; i < start + 4; ++i) {
      const char* line = kGuide[g_info_page][i];
      const size_t length = std::strlen(line);
      set_text_font(ink, 1, line);
      ink.setTextSize(1);
      for (size_t pos = 0; pos < length;) {
        char part[kWrapLineCap];
        if (!wrap_line(line, length, pos, kGuideText.w - 20, false, part)) break;
        text(part, kGuideText.x + 10, y, i == 0 ? kGreen : (i >= 6 ? kCyan : TFT_WHITE), 1, middle_left);
        y += 19;
      }
      y += 5;
    }
    arrow(guide_button(0), "< PREV", g_info_page > 0 || g_guide_second);
    arrow(guide_button(1), "NEXT >", g_info_page + 1 < kInfoPages || !g_guide_second);
    btn(guide_button(2), "CLOSE", 0x18E3, kCyan, TFT_WHITE);
  });
}

// ---- Whole page ---------------------------------------------------------------------------------------------------
void redraw_content() {
  if (g_popup == PopupMode::channel_detail && find_channel_row_index(g_popup_channel_hz) < 0) {
    g_popup = PopupMode::none;
    g_popup_channel_hz = 0;
  }
  compose(kBody, kBg, [] {   // one picture: what draws below lands in it
    if (g_info_open) draw_info_modal();
    else if (g_popup == PopupMode::message_detail) draw_message_popup();
    else if (g_popup == PopupMode::activity_stats) draw_activity_overlay();
    else if (g_popup == PopupMode::channel_detail) draw_channel_detail_popup();
    else switch (g_view) {
      case View::live: draw_live(); break;
      case View::pages: draw_pages(); break;
      case View::channels: draw_channels_view(); break;
      case View::capcodes: draw_capcodes(); break;
      case View::signal: draw_signal(); break;
      default: break;
    }
  });
  g_card_keys = compute_card_keys();
}

void draw_keypad();

// Everything below the header.
void redraw_page() {
  M5.Display.clearScrollRect();
  if (g_text_edit != TextEditTarget::none && text_editor::active()) {
    text_editor::draw();
    return;
  }
  if (g_keypad) {
    draw_keypad();
    return;
  }
  compose(kPage, kBg, [] {
    draw_receiver_row();
    redraw_content();
  });
  draw_tabs();
}

void redraw() {
  draw_header();
  redraw_page();
}

// ---- "USE HOME VFO" on the numpad: at the end of the entry field, there while nothing has been typed ---------------
bool home_vfo_hit(int32_t x, int32_t y) { return has_home_vfo() && !g_entry[0] && on(kHomeVfo, x, y); }

void draw_home_vfo() {
  if (!has_home_vfo() || g_entry[0]) return;
  box(kHomeVfo, kPanel, kCyan);
  small("USE HOME VFO", kHomeVfo.cx(), kHomeVfo.y + 13, kCyan, middle_center);
  char saved[24];
  snprintf(saved, sizeof(saved), "%.6f MHz", g_settings.home_vfo_frequency_hz / 1000000.0);
  small(saved, kHomeVfo.cx(), kHomeVfo.y + 31, TFT_WHITE, middle_center);
}

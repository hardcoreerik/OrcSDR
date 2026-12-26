// The page reader: PAGE DETAILS and FULL MESSAGE DETAILS of the 1280x720 screen in one, over the whole body. It shows a copy of the
// page (g_inspector->popup_msg), so a page arriving meanwhile does not move the text. Long text is read a screenful at a time.
void draw_message_popup() {
  if (!ensure_inspector()) return;
  const DisplayMessage& m = g_inspector->popup_msg;
  static uint32_t shown = 0;   // which text the reader is on; another page or view starts at its beginning
  const uint32_t now = mix(mix(page_select_key(m), static_cast<uint32_t>(effective_view(m))),
                           static_cast<uint32_t>(g_inspect_profile));
  if (now != shown) g_read_page = 0;
  shown = now;
  compose(kBody, kBg, [&] {
    btn(kBack, "< BACK", 0x18E3, kYellow, kYellow);
    char value[96];
    const int right = kReadMeta.x + kReadMeta.w;
    snprintf(value, sizeof(value), "CAPCODE %lu", static_cast<unsigned long>(m.capcode));
    text(value, kReadMeta.x, kReadMeta.y + 10, TFT_WHITE, 1, middle_left);
    if (m.frequency_hz > 0) {
      snprintf(value, sizeof(value), "%.4f MHz", m.frequency_hz / 1000000.0);
      small(value, right, kReadMeta.y + 11, kCyan, middle_right);
    }
    snprintf(value, sizeof(value), "%s %u bps / %s / FUNC %u", m.is_flex ? "FLEX" : "POCSAG", m.baud, message_type_label(m),
             m.function);
    small(value, kReadMeta.x, kReadMeta.y + 26);
    uint16_t color = kGreen;
    const char* quality = message_quality(m, &color);
    snprintf(value, sizeof(value), "%s / fixed %u bits / bad %u words", quality, m.corrected_bits, m.uncorrectable_words);
    small_fit(value, kReadMeta.x, kReadMeta.y + 39, kReadMeta.w, color);

    draw_inspector_controls(effective_view(m), kReadTabs.x, kReadTabs.y, read_tab(0).w, read_tab(1).x - read_tab(0).x - read_tab(0).w,
                            kReadTabs.h, kProfPrev.x, kProfile.x, kProfile.w, kProfNext.x, kProfReset.x, kProfReset.w,
                            kProfile.y, kProfile.h);

    int y = kReadBody.y;
    const int bottom = kReadBody.y + kReadBody.h;
    security_line(m, value, sizeof(value), &color);
    if (value[0]) {
      small_fit(value, kReadBody.x + 4, y + 7, kReadBody.w - 8, color);
      y += 15;
    }
    char notice[80]{};
    uint16_t notice_col = kMuted;
    build_inspector_body(m, g_inspector->lcd_text, sizeof(g_inspector->lcd_text), notice, sizeof(notice), &notice_col);
    g_read_pages = 1;
    pager_app::Forecast forecast;
    if (effective_view(m) == InspectView::app && weather_forecast(m, &forecast)) {   // an unreadable one is shown as text
      if (notice[0]) small_fit(notice, kReadBody.x + 4, y + 7, kReadBody.w - 8, notice_col);
      y += notice[0] ? 15 : 0;
      (void)draw_forecast_card(m, kReadBody.x, y, kReadBody.w, bottom - y);
      return;
    }
    constexpr int kLineH = 21;
    const char* body = g_inspector->lcd_text;
    const size_t length = std::strlen(body);
    char line[kWrapLineCap];
    const auto walk = [&](size_t first, size_t count, bool draw_lines, int top) {
      set_text_font(ink, 1, body);
      ink.setTextSize(1);
      size_t n = 0;
      for (size_t pos = 0; pos < length; ++n) {
        const size_t before = pos;
        if (!wrap_line(body, length, pos, kReadBody.w - 8, true, line) && pos == before) break;   // an empty line is a line
        if (draw_lines && n >= first && n < first + count) {
          text(line, kReadBody.x + 4, top + static_cast<int>(n - first) * kLineH + kLineH / 2, TFT_WHITE, 1, middle_left);
          set_text_font(ink, 1, body);
        }
      }
      return n;
    };
    const size_t total = walk(0, 0, false, 0);
    const bool long_text = total > static_cast<size_t>((bottom - y - (notice[0] ? 15 : 0)) / kLineH);
    if (notice[0] || long_text) {
      const size_t lines = static_cast<size_t>((bottom - y - 15) / kLineH);
      g_read_pages = std::max<size_t>(1, (total + lines - 1) / lines);
      if (g_read_page >= g_read_pages) g_read_page = g_read_pages - 1;
      if (notice[0]) small_fit(notice, kReadBody.x + 4, y + 7, kReadBody.w - (long_text ? 146 : 8), notice_col);
      if (long_text) {
        snprintf(value, sizeof(value), "TAP FOR MORE %u/%u", static_cast<unsigned>(g_read_page + 1),
                 static_cast<unsigned>(g_read_pages));
        small(value, kReadBody.x + kReadBody.w - 4, y + 7, kYellow, middle_right);
      }
      y += 15;
      (void)walk(g_read_page * lines, lines, true, y);
    } else {
      g_read_page = 0;
      (void)walk(0, total, true, y);
    }
  });
}

void open_reader(const DisplayMessage& m) {
  if (!ensure_inspector()) return;
  g_inspector->popup_msg = m;
  g_popup = PopupMode::message_detail;
  g_read_page = 0;
  draw_message_popup();
}

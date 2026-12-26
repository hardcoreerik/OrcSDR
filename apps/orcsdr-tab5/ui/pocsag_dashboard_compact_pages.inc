// PAGES at 480x480: the list of decoded pages, and the filter choices over it. A tapped page opens in the reader.

bool pages_clear_armed(size_t src_count) {
  return src_count > 0 && g_clear_confirm_until_ms != 0 && static_cast<int32_t>(g_clear_confirm_until_ms - millis()) > 0;
}

void draw_pages_filters() {
  static constexpr const char* kLong[kPagesFilterCount] = {"ALL", "PLAIN", "OPAQUE", "FLEX", "POCSAG", "NUMERIC"};
  btn(kBack, "< BACK", 0x18E3, kBorder, TFT_WHITE);
  text("SHOW WHICH PAGES", kSubTitle.x + 4, kSubTitle.cy(), kCyan, 1, middle_left);
  for (int i = 0; i < kPagesFilterCount; ++i) choice(filter_button(i), kLong[i], g_pages_filter == i);
}

void draw_page_row(const DisplayMessage& m, int row, bool selected) {
  const Rect r = list_row(row);
  const int y1 = r.y + 14, y2 = r.y + 35;
  box(r, selected ? 0x0928 : kPanel, selected ? kCyan : kBorder);
  ink.fillRoundRect(r.x + 8, y1 - 9, 42, 18, 4, m.is_flex ? 0x0320 : 0x0928);
  small(m.is_flex ? "FLEX" : "POC", r.x + 29, y1, m.is_flex ? kGreen : kCyan, middle_center);
  char code[16];
  snprintf(code, sizeof(code), "%lu", static_cast<unsigned long>(m.capcode));
  text(code, r.x + 58, y1, TFT_WHITE, 1, middle_left);
  uint16_t color = kGreen;
  const char* quality = message_quality(m, &color);
  small(quality, r.x + r.w - 24, y1, color, middle_right);
  ink.fillCircle(r.x + r.w - 13, y1, 5, color);
  char label[96], temps[32];
  if (weather_row_summary(m, label, sizeof(label), temps, sizeof(temps))) {
    preview(label, r.x + 10, y2, r.w - 20 - 170, kCyan);
    text(temps, r.x + r.w - 10, y2, kCyan, 1, middle_right);
  } else {
    preview(m.text_length ? m.text : "(no text)", r.x + 10, y2, r.w - 20);
  }
}

void draw_pages() {
  size_t src_count = 0;
  uint32_t rev = 0;
  const DisplayMessage* src = pages_source(&src_count, &rev);
  size_t filtered[kPageHistoryCapacity]{};
  const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
  sync_pinned_page_selection(src, filtered, total);
  const size_t pages = std::max<size_t>(1, (total + kPagesRowsPerPage - 1) / kPagesRowsPerPage);
  if (g_pages_page >= pages) g_pages_page = pages - 1;
  compose(kBody, kBg, [&] {
    if (g_filter_menu) {
      draw_pages_filters();
      return;
    }
    const Snapshot& snapshot = live_snapshot();
    btn_value(pages_tool(0), "SHOW", kPageFilterLabels[g_pages_filter], kCyan);
    const bool auto_on = snapshot.autolog_enabled, any = src_count > 0, armed = pages_clear_armed(src_count);
    btn(pages_tool(1), auto_on ? "AUTO: ON" : "AUTO: OFF", auto_on ? 0x0320 : 0x1082, auto_on ? kGreen : kBorder,
        auto_on ? kGreen : kMuted);
    btn(pages_tool(2), "SAVE SD", any ? 0x0928 : 0x1082, any ? kCyan : kBorder, any ? TFT_WHITE : kMuted);
    btn(pages_tool(3), armed ? "CONFIRM?" : "CLEAR", armed ? 0x4000 : (any ? 0x18E3 : 0x1082),
        armed ? kRed : (any ? kYellow : kBorder), armed ? kYellow : (any ? TFT_WHITE : kMuted));

    if (total == 0) text("No matching pages yet", kBody.cx(), 258, kMuted, 1);
    for (int r = 0; r < kPagesRowsPerPage; ++r) {
      const size_t i = g_pages_page * kPagesRowsPerPage + static_cast<size_t>(r);
      if (i < total) draw_page_row(src[filtered[i]], r, i == g_pages_selected);
    }

    arrow(kNavPrev, "<", g_pages_page > 0);
    arrow(kNavNext, ">", g_pages_page + 1 < pages);
    char value[48];
    if (g_pages_capcode_filter != 0) {   // tapping it shows every pager again
      box(kNavCenter, 0x0928, kCyan);
      snprintf(value, sizeof(value), "ID %lu [X]   %u / %u", static_cast<unsigned long>(g_pages_capcode_filter),
               static_cast<unsigned>(g_pages_page + 1), static_cast<unsigned>(pages));
    } else {
      snprintf(value, sizeof(value), "ALL PAGES (%u)   %u / %u", static_cast<unsigned>(total),
               static_cast<unsigned>(g_pages_page + 1), static_cast<unsigned>(pages));
    }
    text(value, kNavCenter.cx(), kNavCenter.y + 14, kCyan, 1);
    if (snapshot.save_status[0]) {
      const bool warn = std::strncmp(snapshot.save_status, "No ", 3) == 0 ||
                        std::strncmp(snapshot.save_status, "Save failed", 11) == 0;
      small(snapshot.save_status, kNavCenter.cx(), kNavCenter.y + 33, warn ? kYellow : kGreen, middle_center);
    } else {
      small(total ? "TAP A PAGE TO EXPAND" : "", kNavCenter.cx(), kNavCenter.y + 33, kMuted, middle_center);
    }
  });
}

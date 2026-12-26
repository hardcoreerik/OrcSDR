// Part of rf_visualizer_compact.cpp (inside its anonymous namespace): everything around the plot, drawn straight to the
// display. One guard per widget: a widget repaints only when what it shows has changed.

using layout::Rect;

struct Guards {
  ui::RedrawGuard top, state, status, bottom, fps, chooser, tabs, scroll, presets, rows[layout::kDrawerRows];
};
Guards g_guards;

struct Overlays {   // what covers the plot
  bool chooser = false, drawer = false, toast = false, source_lost = false;
  bool operator==(const Overlays&) const = default;
};
Overlays g_painted{};
char g_painted_message[sizeof(g_message)]{};

void button(const Rect& r, const char* title, uint16_t color, bool selected = false, const cui::Font* font = cui::kSmall) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 7, selected ? color : kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 7, color);
  cui::text_fit(title, r.cx(), r.cy(), r.w - 6, selected ? kBg : color, font, middle_center);
}

// One line when it fits, otherwise two.
void name_button(const Rect& r, const char* title, uint16_t color, bool selected) {
  button(r, "", color, selected);
  const uint16_t ink = selected ? kBg : color;
  M5.Display.setFont(cui::kBody);
  M5.Display.setTextSize(1);
  const bool fits = M5.Display.textWidth(title) <= r.w - 12;
  M5.Display.setFont(nullptr);
  if (fits) cui::text(title, r.cx(), r.cy(), ink);
  else cui::text_wrapped(title, r.cx(), r.cy() - 11, r.w - 12, 22, 2, ink, cui::kBody);
}

void draw_top(bool bar) {
  if (g_guards.top.changed(ui::Signature().add(bar).add(g_view.load()).add(g_chooser))) {
    cui::clear(layout::kTop);
    g_guards.state.invalidate();
    if (bar) {
      button(layout::kBack, "BACK", kCyan);
      button(layout::kPrev, "<", kCyan, false, cui::kBody);
      button(layout::kName, view_name(view()), kGreen, g_chooser, cui::kBody);
      button(layout::kNext, ">", kCyan, false, cui::kBody);
    } else {
      M5.Display.fillRoundRect(layout::kTopHandle.x, layout::kTopHandle.y, layout::kTopHandle.w, layout::kTopHandle.h, 2, kGrid);
      char number[4];
      snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(g_view.load() + 1));
      const Rect& n = layout::kNumber;
      M5.Display.drawRoundRect(n.x, n.y, n.w, n.h, 7, kCyan);
      cui::text(number, n.cx(), n.cy(), kCyan);
      cui::text_fit(view_name(view()), layout::kTitle.x, layout::kTitle.cy(), layout::kTitle.w);
    }
  }
  if (bar) return;
  const char* state = !source_available() ? "NO SOURCE" : value("visual.freeze") ? "FROZEN" : "LIVE";
  if (!g_guards.state.changed(ui::Signature().add(state))) return;
  cui::clear(layout::kState);
  cui::text(state, layout::kState.x + layout::kState.w, layout::kState.cy(), strcmp(state, "LIVE") == 0 ? kGreen : kYellow,
            cui::kSmall, middle_right);
}

void draw_bottom(bool bar) {
  const bool frozen = value("visual.freeze") != 0;
  if (g_guards.bottom.changed(ui::Signature().add(bar).add(bar && frozen).add(bar && g_hud_locked))) {
    cui::clear(layout::kBottom);
    g_guards.fps.invalidate();
    g_guards.status.invalidate();
    if (bar) {
      button(layout::kFreeze, frozen ? "FROZEN" : "FREEZE", kYellow, frozen);
      button(layout::kControls, "CONTROLS", kCyan);
      button(layout::kLock, g_hud_locked ? "LOCKED" : "LOCK", kCyan, g_hud_locked);
      button(layout::kSpan, "SPAN", kCyan);
    } else {
      const Rect& h = layout::kBottomHandle;
      M5.Display.fillRoundRect(h.x, h.y, h.w, h.h, 2, kGrid);
    }
  }
  char line[2][64];
  if (bar) {
    snprintf(line[0], sizeof(line[0]), "P %.0f  A %.0f", static_cast<double>(g_presentation_fps),
             static_cast<double>(g_analysis_fps));
    snprintf(line[1], sizeof(line[1]), "DROP %lu", static_cast<unsigned long>(g_ui_frame->input_drops));
    if (!g_guards.fps.changed(ui::Signature().add(line[0]).add(line[1]))) return;
    const Rect& r = layout::kFps;
    cui::clear(r);
    for (int i = 0; i < 2; ++i) cui::text(line[i], r.x + r.w - 4, r.y + 13 + i * 18, kMuted, cui::kSmall, middle_right);
    return;
  }
  if (millis() - g_last_status_ms < 500) return;
  const Runtime runtime = runtime_copy();
  snprintf(line[0], sizeof(line[0]), "%.4f MHz    SPAN %lu kHz", runtime.center_hz / 1e6,
           static_cast<unsigned long>(runtime.span_hz / 1000));
  if (!runtime.source_available) strlcpy(line[1], "Start an RF source first", sizeof(line[1]));
  else if (g_ui_frame->revision == 0) strlcpy(line[1], "Waiting for samples", sizeof(line[1]));
  else snprintf(line[1], sizeof(line[1]), "PEAK %.4f MHz    SNR %.0f dB", g_ui_frame->strongest_frequency_hz / 1e6,
                static_cast<double>(g_ui_frame->snr_db));
  if (!g_guards.status.changed(ui::Signature().add(line[0]).add(line[1]))) return;
  g_last_status_ms = millis();
  const Rect* rows[] = {&layout::kStatus1, &layout::kStatus2};
  for (int i = 0; i < 2; ++i) {
    cui::clear(*rows[i]);
    cui::text(line[i], rows[i]->x, rows[i]->cy(), i ? kMuted : TFT_WHITE, cui::kSmall, middle_left);
  }
}

void draw_chooser() {
  if (!g_guards.chooser.changed(ui::Signature().add(g_view.load()))) return;
  cui::clear(layout::kCanvas, kPanel);
  M5.Display.drawRoundRect(layout::kCanvas.x, layout::kCanvas.y, layout::kCanvas.w, layout::kCanvas.h, 8, kCyan);
  for (int i = 0; i < layout::kViews; ++i)
    name_button(layout::chooser_cell(i), view_name(static_cast<View>(i)), i == g_view.load() ? kGreen : kCyan,
                i == g_view.load());
}

void draw_control_row(int row, const ControlDescriptor* c) {
  size_t index = 0;
  float current = 0;
  bool enabled = false;
  char text[40] = "";
  if (c) {
    find_control(c->id, &index);
    current = g_persist->values[index];
    enabled = available(*c);
    if (c->kind != ControlKind::action) format_value(*c, current, text, sizeof(text));
  }
  if (!g_guards.rows[row].changed(ui::Signature().add(c ? c->id : "").add(text).add(enabled))) return;
  cui::clear(layout::drawer_row(row), kPanel);
  if (!c) return;
  const Rect label = layout::row_label(row);
  cui::text_fit(c->label, label.x, label.cy(), label.w, enabled ? TFT_WHITE : kMuted, cui::kSmall);
  const uint16_t color = enabled ? kCyan : kMuted;
  if (c->kind == ControlKind::action) {
    button(layout::row_action(row), "RUN", color, false, cui::kBody);
    return;
  }
  button(layout::row_minus(row), "-", color, false, cui::kTitle);
  button(layout::row_value(row), text, enabled ? kGreen : kMuted, false, strlen(text) > 12 ? cui::kSmall : cui::kBody);
  button(layout::row_plus(row), "+", color, false, cui::kTitle);
}

void draw_presets() {
  ui::Signature signature;
  signature.add(g_view.load()).add(g_selected_preset).add(value("visual.quality") == 0).add(value("visual.quality") == 2);
  for (size_t i = 0; i < kCustomPresets; ++i) signature.add(preset_at(i).used).add(preset_at(i).name);
  if (!g_guards.presets.changed(signature)) return;
  button(layout::quick_preset(0), "DEFAULT", kGreen);
  button(layout::quick_preset(1), "MAX DETAIL", kCyan, value("visual.quality") == 0);
  button(layout::quick_preset(2), "RADIO PRIORITY", kYellow, value("visual.quality") == 2);
  for (size_t i = 0; i < kCustomPresets; ++i) {
    const Preset& p = preset_at(i);
    char label[32];
    snprintf(label, sizeof(label), "%u: %s", static_cast<unsigned>(i + 1), p.used ? p.name : "EMPTY");
    const Rect r = layout::preset_slot(static_cast<int>(i));
    button(r, label, p.used ? kCyan : kMuted, false, cui::kBody);
    if (i == g_selected_preset) M5.Display.fillRoundRect(r.x + 8, r.y + r.h - 6, r.w - 16, 3, 1, kGreen);
  }
  button(layout::kRename, "RENAME SELECTED PRESET", kCyan, false, cui::kBody);
}

void draw_drawer() {
  if (g_guards.tabs.changed(ui::Signature().add(g_drawer_page))) {
    cui::clear(layout::kDrawer, kPanel);
    M5.Display.drawFastHLine(0, layout::kDrawer.y, layout::kDrawer.w, kCyan);
    constexpr const char* names[] = {"QUICK", "ADVANCED", "DISPLAY", "PRESETS", "CLOSE"};
    for (int i = 0; i < 5; ++i) button(layout::drawer_tab(i), names[i], i == 4 ? kMuted : kCyan, i == g_drawer_page);
    g_guards.scroll.invalidate();
    g_guards.presets.invalidate();
    for (auto& guard : g_guards.rows) guard.invalidate();
  }
  if (g_drawer_page == 3) {
    draw_presets();
    return;
  }
  const ControlDescriptor* shown[kMaxShown]{};
  const int count = static_cast<int>(visible_controls(shown, kMaxShown));
  g_control_scroll = std::clamp(g_control_scroll, 0, layout::scroll_max(count));
  for (int row = 0; row < layout::kDrawerRows; ++row)
    draw_control_row(row, g_control_scroll + row < count ? shown[g_control_scroll + row] : nullptr);
  if (!g_guards.scroll.changed(ui::Signature().add(g_control_scroll).add(count))) return;
  button(layout::kScrollUp, "UP", g_control_scroll > 0 ? kCyan : kMuted);
  button(layout::kScrollDown, "DOWN", g_control_scroll < layout::scroll_max(count) ? kCyan : kMuted);
  char text[16];
  const Rect& r = layout::kScrollText;
  cui::clear(r, kPanel);
  snprintf(text, sizeof(text), "%d-%d", g_control_scroll + 1, std::min(count, g_control_scroll + layout::kDrawerRows));
  cui::text(text, r.cx(), r.y + 15, TFT_WHITE, cui::kSmall);
  snprintf(text, sizeof(text), "of %d", count);
  cui::text(text, r.cx(), r.y + 33, kMuted, cui::kSmall);
}

// The part of the plot nothing covers. The clip keeps a new frame from flashing through a message or the drawer.
void push_plot(const Overlays& o) {
  if (o.chooser) return;
  const int top = o.toast ? layout::kToastBottom : layout::kCanvas.y;
  const int bottom = o.drawer ? layout::kDrawer.y : layout::kCanvas.y + layout::kCanvas.h;
  M5.Display.setClipRect(layout::kCanvas.x, top, layout::kCanvas.w, bottom - top);
  g_canvas->pushSprite(layout::kCanvas.x, layout::kCanvas.y);
  if (o.source_lost) {
    for (int y = layout::kPlot.y; y < layout::kPlot.y + layout::kPlot.h; y += 6)
      M5.Display.drawFastHLine(layout::kPlot.x, y, layout::kPlot.w, kPanel);
    const Rect& r = layout::kSourceBox;
    M5.Display.fillRect(r.x, r.y, r.w, r.h, kPanel);
    M5.Display.drawRect(r.x, r.y, r.w, r.h, kYellow);
    cui::text(g_had_source ? "SOURCE LOST - PAUSED" : "START AN RF SOURCE FIRST", r.cx(), r.cy(), kYellow);
  }
  M5.Display.clearClipRect();
}

void paint(uint32_t now, bool new_frame) {
  if (g_message_until_ms && static_cast<int32_t>(g_message_until_ms - now) <= 0) g_message_until_ms = 0;
  bool push = new_frame;
  if (g_repaint_all) {   // entering, or back from the text editor
    g_repaint_all = false;
    M5.Display.clearScrollRect();
    M5.Display.clearClipRect();
    M5.Display.fillScreen(kBg);
    g_guards = {};
    g_painted = {};
    g_painted_message[0] = '\0';
    push = true;
  }
  const Overlays o{g_chooser, g_drawer, g_message_until_ms != 0 && !g_chooser, !source_available()};
  if (!(o == g_painted)) {
    push = true;
    if (o.chooser) g_guards.chooser.invalidate();
    if (o.drawer) g_guards.tabs.invalidate();
    if (g_painted.drawer && !o.drawer) {
      cui::clear({0, layout::kCanvas.y + layout::kCanvas.h, 480, 480 - layout::kCanvas.y - layout::kCanvas.h});
      g_guards.bottom.invalidate();
    }
    if (o.toast) g_painted_message[0] = '\0';
    g_painted = o;
  }
  draw_top(g_inspect);
  if (push) push_plot(o);
  if (o.toast && strcmp(g_message, g_painted_message) != 0) {
    strlcpy(g_painted_message, g_message, sizeof(g_painted_message));
    const Rect& r = layout::kToast;
    cui::clear({0, layout::kCanvas.y, 480, layout::kToastBottom - layout::kCanvas.y});
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 8, kPanel);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 8, kYellow);
    cui::text_fit(g_message, r.cx(), r.cy(), r.w - 16, kYellow, strlen(g_message) > 30 ? cui::kSmall : cui::kBody,
                  middle_center);
  }
  if (o.chooser) draw_chooser();
  if (o.drawer) draw_drawer();
  else draw_bottom(g_inspect);
}

// Pictures of the 480x480 SSTV dashboard: painting, the RECEIVE and IMAGES tabs and the pages opened from them.
// Included by sstv_dashboard_compact.cpp inside its unnamed namespace.

// ---------------------------------------------------------------- painting
// Only rows that were decoded since the last call are pushed, one line at a time, so a picture grows down the screen
// without a repaint. The DSP thread never touches the display.
struct Painter {
  const uint16_t* source = nullptr;
  int screen_rows = 0;
  uint16_t source_rows = 0;
};
Painter g_painter;               // the one large picture on the page
EXT_RAM_BSS_ATTR uint16_t g_line[kWidth];

void paint_picture(Painter& painter, const Image& im, const Rect& area) {
  if (!im.pixels || !im.width || !im.height) return;
  const Rect r = fit(area, im.width, im.height);
  if (r.w > static_cast<int>(std::size(g_line))) return;
  const uint16_t rows = im.partial ? im.decoded_rows : im.height;
  if (painter.source != im.pixels || rows < painter.source_rows) {
    clear(area);
    painter = {im.pixels, 0, 0};
  }
  for (int dy = painter.screen_rows; dy < r.h; ++dy) {
    const int sy = dy * im.height / r.h;
    if (sy >= rows) break;
    const uint16_t* source = im.pixels + static_cast<size_t>(sy) * im.width;
    for (int dx = 0; dx < r.w; ++dx) g_line[dx] = source[dx * im.width / r.w];
    // Native RGB565 row: pushed as rgb565_t (a uint16_t* image is read as big-endian and shows wrong hues).
    M5.Display.pushImage(r.x, r.y + dy, r.w, 1, reinterpret_cast<const lgfx::rgb565_t*>(g_line));
    painter.screen_rows = dy + 1;
  }
  painter.source_rows = rows;
}

// The picture being received, or the newest finished one while nothing is.
Image receive_image() {
  const Image live = live_image();
  return live.pixels ? live : archived_image(0);
}
void picture_frame(const Rect& r) { M5.Display.drawRect(r.x, r.y, r.w, r.h, kGrid); }

// ---------------------------------------------------------------- selection
// Tiles are positions in the gallery, but a new picture shifts every one of them. The choice follows the image itself;
// 0 means "the newest", which is what the page starts with.
uint32_t g_selected_serial = 0;
size_t selected_index() {
  for (size_t i = 0; g_selected_serial && i < archive_count(); ++i)
    if (archived_image(i).serial == g_selected_serial) return i;
  return 0;
}
void select(size_t index) { g_selected_serial = archived_image(index).serial; }

// True when an open image page lost its image (the gallery dropped it or was cleared) and the gallery was drawn instead.
bool follow_gallery() {
  if (g_page != Page::gallery || g_sub == Sub::none) return false;
  const Image im = archived_image(selected_index());
  if (im.pixels && im.serial == g_selected_serial) return false;
  g_selected_serial = 0;
  open_page(Page::gallery);
  return true;
}

// Short save status for one image, from the background archive.
const char* save_text(const Image& im, uint16_t* color) {
  arc::Result r;
  if (im.session_id && arc::result_for(im.session_id, &r)) {
    switch (r.state) {
      case arc::JobState::saved: *color = kGreen; return "SAVED TO SD";
      case arc::JobState::saving: *color = kCyan; return "SAVING...";
      case arc::JobState::pending: *color = kCyan; return "QUEUED FOR SD";
      case arc::JobState::failed: *color = kOrange; return arc::error_name(r.error);
      case arc::JobState::skipped: *color = kMuted; return "TOO SHORT TO SAVE";
      default: break;
    }
  }
  *color = kMuted;
  return g_ui.settings.autosave ? "WAITING" : "NOT SAVED (AUTO-SAVE OFF)";
}

// ---------------------------------------------------------------- RECEIVE
void draw_receive_static() {
  static constexpr const char* labels[] = {"MODE", "HEADER", "IMAGE", "AUDIO", "STATE"};
  picture_frame(kPicture);
  for (int i = 0; i < 5; ++i)
    if (i != 2) text(labels[i], info_block(i).x, info_block(i).y + kInfoLine / 2, kCyan, kSmall, middle_left);
  text("TAP TO ENLARGE", kEnlargeHint.x + kEnlargeHint.w, kEnlargeHint.cy(), kMuted, kSmall, middle_right);
  button(cell(kButtons, 0, 2), "ABORT IMAGE");
  button(cell(kButtons, 1, 2), "CAPTURE IMAGE");
}

// Guard 0 belongs to the empty picture text, on this page and on the large one.
void draw_picture_or_empty(const Rect& frame, const Image& im) {
  if (im.pixels) {
    g_guard[0].invalidate();
    paint_picture(g_painter, im, inset(frame, 2));
  } else if (g_guard[0].changed(Signature().add("empty"))) {
    g_painter = {};
    clear(inset(frame, 2));
    text("WAITING FOR FIRST IMAGE", frame.cx(), frame.cy() - 10, kMuted, kSmall);
    text("/ VIS HEADER", frame.cx(), frame.cy() + 10, kMuted, kSmall);
  }
}

void draw_info(int block, const char* first, uint16_t first_color, const char* second, uint16_t second_color) {
  const Rect r = info_block(block);
  line(g_guard[1 + block * 2], {r.x, r.y + kInfoLine, r.w, kInfoLine}, first, first_color);
  if (block < 4) line(g_guard[2 + block * 2], {r.x, r.y + 2 * kInfoLine, r.w, kInfoLine}, second, second_color);
}

void draw_receive_dynamic() {
  const Metrics m = metrics();
  const Image last = archived_image(0);
  const Image* previous = last.pixels ? &last : nullptr;
  char a[64], b[64];
  draw_picture_or_empty(kPicture, receive_image());

  const ModeSpec* spec = m.receiving ? mode_spec(m.received_mode) : nullptr;
  if (spec) snprintf(b, sizeof(b), "%u x %u", spec->width, spec->height);
  draw_info(0, spec ? spec->name : "WAITING FOR A", TFT_WHITE, spec ? b : "TRANSMISSION", TFT_WHITE);

  if (m.receiving && m.identification == Identification::vis) {
    snprintf(a, sizeof(a), "VIS %u", static_cast<unsigned>(m.vis));
    strlcpy(b, "(CONFIRMED)", sizeof(b));
  } else if (m.receiving && m.identification == Identification::sync) {
    strlcpy(a, "NO VIS -", sizeof(a));
    snprintf(b, sizeof(b), "SYNC LIKELY (%u)", static_cast<unsigned>(m.identification_score));
  } else {
    snprintf(a, sizeof(a), "VIS OK %lu", ul(m.good_vis));
    snprintf(b, sizeof(b), "VIS BAD %lu", ul(m.bad_vis));
  }
  const uint16_t header_color = m.receiving ? TFT_WHITE : kMuted;
  draw_info(1, a, header_color, b, header_color);

  const Rect image = info_block(2);
  line(g_guard[11], {image.x, image.y, image.w, kInfoLine}, !m.receiving && previous ? "LAST IMAGE" : "IMAGE", kCyan);
  if (m.receiving) {
    draw_info(2, "IN PROGRESS", m.start_unknown ? kOrange : TFT_WHITE, m.start_unknown ? "START UNKNOWN" : "", kOrange);
  } else if (previous) {
    sstv_status::ImageChips chips;
    sstv_status::image_chips(*previous, &chips);
    draw_info(2, chips.completeness, TFT_WHITE, "", TFT_WHITE);
  } else {
    draw_info(2, "NONE YET", TFT_WHITE, "", TFT_WHITE);
  }
  snprintf(a, sizeof(a), "%.0f Hz  %.0f%%", static_cast<double>(m.tone_hz), static_cast<double>(m.audio_peak * 100.f));
  snprintf(b, sizeof(b), "GAPS %lu", ul(m.audio_gaps));
  const uint16_t audio_color = m.audio_gaps || m.audio_overruns ? kOrange : kMuted;
  draw_info(3, a, audio_color, b, audio_color);
  draw_info(4, state_name(m.state), kMuted, "", kMuted);

  const auto head = sstv_status::headline(m, previous);
  line(g_guard[12], kHeadline, head.text, tone_color(head.tone), kBody);
  const int filled = m.rows ? kProgress.w * std::min(m.row, m.rows) / m.rows : 0;
  if (g_guard[13].changed(Signature().add(filled).add(m.start_unknown))) {
    clear({kProgress.x + filled, kProgress.y, kProgress.w - filled, kProgress.h}, kGrid);
    if (filled) clear({kProgress.x, kProgress.y, filled, kProgress.h}, m.start_unknown ? kOrange : kGreen);
  }
  snprintf(a, sizeof(a), "ROWS %u / %u (%u%%)", static_cast<unsigned>(m.row), static_cast<unsigned>(m.rows),
           m.rows ? static_cast<unsigned>(100u * m.row / m.rows) : 0u);
  line(g_guard[14], kRowText, a, TFT_WHITE, kSmall, middle_right);
  snprintf(a, sizeof(a), "SYNC  LOCKED %u  MISSED %u  ERR %.1f ms", static_cast<unsigned>(m.session_sync_locked),
           static_cast<unsigned>(m.session_sync_missed), static_cast<double>(m.line_error_ms));
  line(g_guard[15], kSync, a, m.session_sync_missed ? kOrange : kMuted);
}

Action touch_receive(int32_t x, int32_t y) {
  if (cell(kButtons, 0, 2).contains(x, y)) return flash(cell(kButtons, 0, 2), {ActionKind::abort_rx, 0});
  if (cell(kButtons, 1, 2).contains(x, y)) return flash(cell(kButtons, 1, 2), {ActionKind::save_image, -1});
  if (kPicture.contains(x, y)) open_page(Page::receive, Sub::large);
  return {};
}

// ---------------------------------------------------------------- IMAGES: the gallery
void draw_gallery_static() {
  text("RECEIVED IMAGES", kHeading.x, kHeading.cy(), kCyan, kBody, middle_left);
  button(cell(kButtons, 0, 2), "SAVE BMP TO SD", kCyan, false, kSmall);
  button(cell(kButtons, 1, 2), "CLEAR RAM GALLERY", kCyan, false, kSmall);
}

void draw_tile(int i, const Image& im, bool selected) {
  const Rect t = tile(i);
  uint16_t color = kMuted;
  const char* saved = im.pixels ? save_text(im, &color) : "";
  if (!g_guard[2 + i].changed(Signature().add(im.pixels != nullptr).add(im.serial).add(selected).add(saved).add(color))) return;
  clear(t);
  if (!im.pixels) return;
  M5.Display.drawRoundRect(t.x, t.y, t.w, t.h, 8, selected ? kGreen : kGrid);
  Painter painter;
  paint_picture(painter, im, tile_picture(t));
  sstv_status::ImageChips chips;
  sstv_status::image_chips(im, &chips);
  char number[16];
  snprintf(number, sizeof(number), "#%lu", ul(im.serial));
  const auto put = [&](int row, const char* value, uint16_t c) {
    const Rect r = tile_line(t, row);
    text_fit(value, r.x, r.cy(), r.w, c, kSmall);
  };
  put(0, number, TFT_WHITE);
  put(1, mode_name(im.mode), TFT_WHITE);
  put(2, chips.completeness, im.partial ? kOrange : kGreen);
  put(3, chips.identification, kMuted);
  if (im.start_unknown) put(4, "JOINED IN PROGRESS", kOrange);
  put(5, saved, color);
}

void draw_gallery_dynamic() {
  const size_t count = archive_count();
  char b[24];
  snprintf(b, sizeof(b), "%u IN MEMORY", static_cast<unsigned>(count));
  line(g_guard[0], {kHeading.x + 230, kHeading.y, kHeading.w - 230, kHeading.h}, b, kMuted, kSmall, middle_right);
  if (g_guard[1].changed(Signature().add(count == 0))) {   // the empty text runs across the tiles
    clear({X, 98, W, 264});
    for (int i = 0; i < 4; ++i) g_guard[2 + i].invalidate();
    if (count == 0) {
      text("NO IMAGES YET", 240, 210, kMuted, kTitle);
      text_wrapped("Complete and interrupted transmissions are added here automatically", 240, 246, W - 40, 24, 2, kMuted, kBody);
    }
  }
  if (count == 0) return;
  for (int i = 0; i < 4; ++i) draw_tile(i, archived_image(i), static_cast<size_t>(i) == selected_index());
}

Action touch_gallery(int32_t x, int32_t y) {
  if (cell(kButtons, 0, 2).contains(x, y))
    return flash(cell(kButtons, 0, 2), {ActionKind::save_image, static_cast<int32_t>(selected_index())});
  if (cell(kButtons, 1, 2).contains(x, y)) return flash(cell(kButtons, 1, 2), {ActionKind::clear_gallery, 0});
  for (int i = 0; i < 4; ++i)
    if (tile(i).contains(x, y) && archived_image(i).pixels) {
      select(i);
      open_page(Page::gallery, Sub::detail);
      break;
    }
  return {};
}

// ---------------------------------------------------------------- IMAGES: one image
// NEWER and OLDER walk the gallery; the picture and every line follow through their guards.
void draw_steps(int guard, const Rect& newer, const Rect& older) {
  const size_t index = selected_index();
  const bool has_newer = index > 0, has_older = index + 1 < archive_count();
  if (g_guard[guard].changed(Signature().add(has_newer).add(has_older))) {
    button(newer, "", has_newer ? kCyan : TFT_DARKGREY);
    text("NEWER", newer.cx(), newer.cy(), has_newer ? TFT_WHITE : kMuted, kSmall);
    button(older, "", has_older ? kCyan : TFT_DARKGREY);
    text("OLDER", older.cx(), older.cy(), has_older ? TFT_WHITE : kMuted, kSmall);
  }
}
void step_selection(int direction) {
  const size_t index = selected_index();
  if (direction < 0 ? index == 0 : index + 1 >= archive_count()) return;
  select(index + direction);
  g_painter = {};
  g_refresh = true;
}

void draw_detail_static() {
  picture_frame(kDetailPicture);
  button(cell(kDetailNav, 2, 3), "VIEW LARGE", kCyan, false, kSmall);
  button(cell(kButtons, 0, 2), "BACK", kCyan, false, kSmall);
  button(cell(kButtons, 1, 2), "SAVE BMP TO SD", kCyan, false, kSmall);
}

void draw_detail_dynamic() {
  const Image im = archived_image(selected_index());
  if (!im.pixels) return;
  paint_picture(g_painter, im, inset(kDetailPicture, 2));
  sstv_status::ImageChips chips;
  sstv_status::image_chips(im, &chips);
  char b[96];
  int row = 0;
  const auto put = [&](const char* value, uint16_t color, const Font* font = kSmall) {
    line(g_guard[row], detail_line(row), value, color, font);
    ++row;
  };
  snprintf(b, sizeof(b), "#%lu  %s", ul(im.serial), mode_name(im.mode));
  put(b, TFT_WHITE, kBody);
  snprintf(b, sizeof(b), "%.5f MHz", im.frequency_hz / 1e6);
  put(b, kCyan, kBody);
  char when[28] = "TIME NOT VERIFIED";
  if (im.utc_epoch) orcsdr::time_service::format_utc(when, sizeof(when), im.utc_epoch);
  put(when, im.utc_epoch ? TFT_WHITE : kMuted);
  put(chips.identification, TFT_WHITE);
  put(chips.completeness, im.partial ? kOrange : kGreen);
  put(im.start_unknown ? "JOINED IN PROGRESS" : chips.origin, im.start_unknown ? kOrange : kMuted);
  put(im.start_unknown ? "START ROW UNKNOWN" : "", kOrange);
  snprintf(b, sizeof(b), "ENDED  %s", chips.ending[0] ? chips.ending : "-");
  put(b, kMuted);
  snprintf(b, sizeof(b), "SYNC %u LOCKED / %u MISSED", static_cast<unsigned>(im.sync_locked),
           static_cast<unsigned>(im.sync_missed));
  put(b, im.sync_missed ? kOrange : kMuted);
  uint16_t color = kMuted;
  const char* saved = save_text(im, &color);
  snprintf(b, sizeof(b), "SD  %s", saved);
  put(b, color);
  arc::Result r;
  const bool named = im.session_id && arc::result_for(im.session_id, &r) && r.filename[0];
  line(g_guard[row], kFilename, named ? r.filename : "", kMuted);
  draw_steps(row + 1, cell(kDetailNav, 0, 3), cell(kDetailNav, 1, 3));
}

Action save_selected(const Rect& r) {
  return flash(r, {ActionKind::save_image, static_cast<int32_t>(selected_index())});
}

Action touch_detail(int32_t x, int32_t y) {
  if (cell(kDetailNav, 0, 3).contains(x, y)) step_selection(-1);
  else if (cell(kDetailNav, 1, 3).contains(x, y)) step_selection(1);
  else if (kDetailPicture.contains(x, y) || cell(kDetailNav, 2, 3).contains(x, y)) open_page(Page::gallery, Sub::large);
  else if (cell(kButtons, 0, 2).contains(x, y)) open_page(Page::gallery);
  else if (cell(kButtons, 1, 2).contains(x, y)) return save_selected(cell(kButtons, 1, 2));
  return {};
}

// ---------------------------------------------------------------- the large picture
// Opened from RECEIVE it keeps growing with the reception; opened from an image it shows that image.
void draw_large_static() {
  picture_frame(kLargePicture);
  if (g_page == Page::receive) {
    static constexpr const char* names[] = {"BACK", "ABORT IMAGE", "CAPTURE IMAGE"};
    for (int i = 0; i < 3; ++i) button(cell(kButtons, i, 3), names[i], kCyan, false, kSmall);
  } else {
    button(cell(kButtons, 0, 4), "BACK", kCyan, false, kSmall);
    button(cell(kButtons, 3, 4), "SAVE BMP", kCyan, false, kSmall);
  }
}

void draw_large_dynamic() {
  char b[96];
  if (g_page == Page::receive) {
    draw_picture_or_empty(kLargePicture, receive_image());
    const Metrics m = metrics();
    const Image last = archived_image(0);
    const auto head = sstv_status::headline(m, last.pixels ? &last : nullptr);
    if (m.receiving) snprintf(b, sizeof(b), "%s   %u / %u", head.text, static_cast<unsigned>(m.row), static_cast<unsigned>(m.rows));
    else strlcpy(b, head.text, sizeof(b));
    line(g_guard[1], kCaption, b, tone_color(head.tone), kSmall, middle_center);
    return;
  }
  const Image im = archived_image(selected_index());
  if (!im.pixels) return;
  paint_picture(g_painter, im, inset(kLargePicture, 2));
  sstv_status::ImageChips chips;
  sstv_status::image_chips(im, &chips);
  snprintf(b, sizeof(b), "#%lu   %s   %s", ul(im.serial), mode_name(im.mode), chips.completeness);
  line(g_guard[1], kCaption, b, im.partial ? kOrange : kGreen, kSmall, middle_center);
  draw_steps(2, cell(kButtons, 1, 4), cell(kButtons, 2, 4));
}

Action touch_large(int32_t x, int32_t y) {
  if (g_page == Page::receive) {
    if (kLargePicture.contains(x, y) || cell(kButtons, 0, 3).contains(x, y)) open_page(Page::receive);
    else if (cell(kButtons, 1, 3).contains(x, y)) return flash(cell(kButtons, 1, 3), {ActionKind::abort_rx, 0});
    else if (cell(kButtons, 2, 3).contains(x, y)) return flash(cell(kButtons, 2, 3), {ActionKind::save_image, -1});
    return {};
  }
  if (kLargePicture.contains(x, y) || cell(kButtons, 0, 4).contains(x, y)) open_page(Page::gallery, Sub::detail);
  else if (cell(kButtons, 1, 4).contains(x, y)) step_selection(-1);
  else if (cell(kButtons, 2, 4).contains(x, y)) step_selection(1);
  else if (cell(kButtons, 3, 4).contains(x, y)) return save_selected(cell(kButtons, 3, 4));
  return {};
}

// Every screen update: rows decoded since the last one appear at once; the readings wait for their own tick.
uint32_t g_painted_revision = 0;
void update_picture() {
  const uint32_t revision = image_revision();
  if (revision == g_painted_revision) return;
  g_painted_revision = revision;
  if (g_page == Page::receive) draw_picture_or_empty(g_sub == Sub::large ? kLargePicture : kPicture, receive_image());
}

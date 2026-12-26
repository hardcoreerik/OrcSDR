// CoreP4X compact data dashboards: one generic 480x480 page filled by per-dashboard providers.
// Repaint is per region (chip, each status line, each visible row); a value that did not change paints nothing.
#include "compact_dash.hpp"

#include "compact_home_layout.hpp"
#include "orc_badge.hpp"

#include <M5Unified.h>
#include <esp_attr.h>

#include <cstdio>
#include <cstring>

namespace orcsdr::compact_dash {
namespace {

using namespace compact_layout;

constexpr uint16_t kAccent = 0x7784;
constexpr uint16_t kBg = 0x0062;
constexpr uint16_t kPanel = 0x08C5;
constexpr uint16_t kDim = 0x2A4B;
constexpr uint16_t kMuted = 0x8D71;
constexpr size_t kMaxProviders = 24;

Provider g_providers[kMaxProviders];
size_t g_provider_count = 0;
bool g_active = false;
dashboards::Id g_id = dashboards::Id::count;
size_t g_scroll = 0;
uint32_t g_last_refresh_ms = 0;
uint32_t g_last_publish_ms = 0;
EXT_RAM_BSS_ATTR View g_view;    // what the provider last produced
EXT_RAM_BSS_ATTR View g_shown;   // what is on the panel
bool g_shown_valid = false;
size_t g_shown_scroll = 0;

void text(const char* value, int x, int y, uint16_t color, const lgfx::GFXfont* font,
          textdatum_t datum = middle_left) {
  M5.Display.setFont(font);
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(datum);
  M5.Display.setTextColor(color, kBg);
  M5.Display.drawString(value, x, y);
  M5.Display.setFont(nullptr);
}

void button(const Rect& r, const char* label, uint16_t accent, bool enabled) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 10, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 10, enabled ? accent : kDim);
  M5.Display.setFont(&fonts::DejaVu18);
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(middle_center);
  M5.Display.setTextColor(enabled ? TFT_WHITE : kDim, kPanel);
  M5.Display.drawString(label, r.cx(), r.cy());
  M5.Display.setFont(nullptr);
}

void draw_header(const View& v) {
  M5.Display.fillRect(kDataHeader.x, kDataHeader.y, kDataHeader.w, kDataHeader.h, kBg);
  badge::draw(kDataHeader.x, kDataHeader.y + 2, 40);
  text(v.title, kDataHeader.x + 52, kDataHeader.cy(), TFT_WHITE, &fonts::DejaVu24);
  if (v.chip[0] != '\0')
    text(v.chip, kDataHeader.x + kDataHeader.w, kDataHeader.cy(), v.chip_color, &fonts::DejaVu18,
         middle_right);
}

void draw_stat(const View& v, int line) {
  const int y = kDataStatus.y + line * kDataStatLineH;
  M5.Display.fillRect(kDataStatus.x, y, kDataStatus.w, kDataStatLineH, kBg);
  text(v.stat[line], kDataStatus.x, y + kDataStatLineH / 2, line == 0 ? TFT_WHITE : kMuted,
       &fonts::DejaVu18);
}

void draw_row(const View& v, size_t index_in_view, size_t scroll) {
  const Rect r = data_row(static_cast<int>(index_in_view));
  M5.Display.fillRect(r.x, r.y, r.w, r.h, kBg);
  const size_t index = scroll + index_in_view;
  if (index < v.row_count) {
    const Row& row = v.rows[index];
    M5.Display.fillRect(r.x, r.y + 4, 3, r.h - 8, row.color);
    text(row.main, r.x + 10, r.y + 16, row.color, &fonts::DejaVu18);
    text(row.sub, r.x + 10, r.y + 38, kMuted, &fonts::DejaVu12);
    M5.Display.drawFastHLine(r.x, r.y + r.h - 1, r.w, kDim);
  } else if (index == 0 && v.row_count == 0) {
    text(v.empty_text[0] ? v.empty_text : "Nothing yet", r.x + 10, r.y + r.h / 2, kMuted,
         &fonts::DejaVu18);
  }
}

void draw_footer(const View& v, size_t scroll) {
  button(data_button(0), "Home", kAccent, true);
  button(data_button(1), v.row_count > kDataVisibleRows ? "More" : "", kAccent,
         v.row_count > kDataVisibleRows);
  for (int i = 0; i < 3; ++i)
    button(data_button(2 + i), v.action[i][0] ? v.action[i] : "", kAccent, v.action[i][0] != '\0');
}

void fill_view() {
  View& v = g_view;
  v = View{};
  const dashboards::Descriptor* d = dashboards::find(g_id);
  strlcpy(v.title, d != nullptr ? d->title : "Dashboard", sizeof(v.title));
  if (const Provider* p = provider_for(g_id); p != nullptr && p->fill != nullptr) p->fill(v);
  g_scroll = clamp_scroll(g_scroll, v.row_count, kDataVisibleRows);
}

}  // namespace

bool register_provider(const Provider& provider) {
  if (provider.id == dashboards::Id::count || g_provider_count >= kMaxProviders) return false;
  for (size_t i = 0; i < g_provider_count; ++i) {
    if (g_providers[i].id == provider.id) {
      g_providers[i] = provider;
      return true;
    }
  }
  g_providers[g_provider_count++] = provider;
  return true;
}

const Provider* provider_for(dashboards::Id id) {
  for (size_t i = 0; i < g_provider_count; ++i)
    if (g_providers[i].id == id) return &g_providers[i];
  return nullptr;
}

bool open(dashboards::Id id) {
  if (provider_for(id) == nullptr) return false;
  g_id = id;
  g_active = true;
  g_scroll = 0;
  g_shown_valid = false;
  return true;
}

void close() {
  g_active = false;
  g_shown_valid = false;
  g_id = dashboards::Id::count;
}

bool active() { return g_active; }
dashboards::Id current() { return g_id; }

void draw_full() {
  if (!g_active) return;
  fill_view();
  M5.Display.fillScreen(kBg);
  draw_header(g_view);
  for (int i = 0; i < 3; ++i) draw_stat(g_view, i);
  for (size_t i = 0; i < kDataVisibleRows; ++i) draw_row(g_view, i, g_scroll);
  draw_footer(g_view, g_scroll);
  g_shown = g_view;
  g_shown_scroll = g_scroll;
  g_shown_valid = true;
}

void refresh(uint32_t now_ms) {
  if (!g_active) return;
  if (!g_shown_valid) {
    draw_full();
    return;
  }
  if (now_ms - g_last_refresh_ms < 450) return;
  g_last_refresh_ms = now_ms;
  fill_view();
  const View& n = g_view;
  View& s = g_shown;
  if (strcmp(n.title, s.title) != 0 || strcmp(n.chip, s.chip) != 0 || n.chip_color != s.chip_color) {
    draw_header(n);
    strlcpy(s.title, n.title, sizeof(s.title));
    strlcpy(s.chip, n.chip, sizeof(s.chip));
    s.chip_color = n.chip_color;
  }
  for (int i = 0; i < 3; ++i) {
    if (strcmp(n.stat[i], s.stat[i]) != 0) {
      draw_stat(n, i);
      strlcpy(s.stat[i], n.stat[i], sizeof(s.stat[i]));
    }
  }
  bool footer_changed = g_scroll != g_shown_scroll || n.row_count != s.row_count ||
                        strcmp(n.action[0], s.action[0]) != 0 || strcmp(n.action[1], s.action[1]) != 0 ||
                        strcmp(n.action[2], s.action[2]) != 0;
  for (size_t i = 0; i < kDataVisibleRows; ++i) {
    const size_t idx = g_scroll + i;
    const bool had = g_shown_scroll + i < s.row_count;
    const bool has = idx < n.row_count;
    bool changed = (g_scroll != g_shown_scroll) || had != has;
    if (!changed && has) {
      const Row& a = n.rows[idx];
      const Row& b = s.rows[g_shown_scroll + i];
      changed = strcmp(a.main, b.main) != 0 || strcmp(a.sub, b.sub) != 0 || a.color != b.color;
    }
    if (!changed && !has && i == 0)
      changed = strcmp(n.empty_text, s.empty_text) != 0 || (n.row_count == 0) != (s.row_count == 0);
    if (changed) draw_row(n, i, g_scroll);
  }
  if (footer_changed) draw_footer(n, g_scroll);
  g_shown = n;
  g_shown_scroll = g_scroll;
}

TouchResult handle_target(int button_index, uint32_t now_ms) {
  if (!g_active) return TouchResult::none;
  switch (button_index) {
    case 0: return TouchResult::home;
    case 1: {   // next page of rows; past the end it wraps to the top
      const size_t next = g_scroll + kDataVisibleRows;
      g_scroll = next < g_view.row_count ? clamp_scroll(next, g_view.row_count, kDataVisibleRows) : 0;
      break;
    }
    case 2:
    case 3:
    case 4: {
      const Provider* p = provider_for(g_id);
      if (p != nullptr && p->action != nullptr && g_view.action[button_index - 2][0] != '\0')
        p->action(button_index - 2);
      break;
    }
    default: return TouchResult::none;
  }
  g_last_refresh_ms = 0;   // repaint now: the press gets visible feedback on the next refresh
  refresh(now_ms);
  return TouchResult::handled;
}

TouchResult touch(int32_t x, int32_t y, uint32_t now_ms) {
  for (int i = 0; i < 5; ++i)
    if (data_button(i).contains(x, y)) return handle_target(i, now_ms);
  return TouchResult::none;
}

void service(uint32_t now_ms) {
  if (!g_active) return;
  const Provider* p = provider_for(g_id);
  if (p != nullptr && p->publish != nullptr && now_ms - g_last_publish_ms >= 250) {
    g_last_publish_ms = now_ms;
    p->publish(now_ms);
  }
}

}  // namespace orcsdr::compact_dash

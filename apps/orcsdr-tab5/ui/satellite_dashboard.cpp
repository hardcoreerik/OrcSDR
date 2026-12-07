#include "satellite_dashboard.hpp"

#include <M5GFX.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "dashboard_audio_control.hpp"

#if defined(ESP_PLATFORM)
#include <esp_attr.h>
#define SAT_PSRAM_BSS EXT_RAM_BSS_ATTR
#else
#define SAT_PSRAM_BSS
#endif

namespace orcsdr::satellite_dashboard {
namespace {

using namespace orcsdr::satellite;
using satellite_ui::View;
using satellite_ui::layout::Rect;
namespace L = satellite_ui::layout;

static_assert(L::kStatusBar.x == audio_header::kStatusBarX && L::kStatusBar.y == audio_header::kStatusBarY &&
                  L::kStatusBar.w == audio_header::kStatusBarW && L::kStatusBar.h == audio_header::kStatusBarH,
              "Satellite layout must reserve exactly the shared status-bar rectangle");

// Shared OrcSDR palette (ACARS / POCSAG / FT8).
constexpr uint16_t kBg = 0x0000;
constexpr uint16_t kPanel = 0x0861;
constexpr uint16_t kSelected = 0x08a4;
constexpr uint16_t kBorder = 0x2350;
constexpr uint16_t kCyan = 0x04ff;
constexpr uint16_t kGreen = 0x6fe8;
constexpr uint16_t kYellow = 0xffe0;
constexpr uint16_t kAmber = 0xfd20;
constexpr uint16_t kRed = 0xf800;
constexpr uint16_t kMuted = 0x9cf3;
constexpr uint16_t kDim = 0x4a69;
constexpr uint16_t kWhite = 0xffff;
constexpr uint16_t kLightGrey = 0xd69a;
constexpr uint16_t kOcean = 0x0886;
constexpr uint16_t kNight = 0x0023;
constexpr uint16_t kDarkGreen = 0x0320;
constexpr uint16_t kGrid = 0x2945;

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;

// f80 is DejaVu40 at twice the size: no larger font is linked into the firmware (the app partition is tight).
enum Font : uint8_t { f18, f24, f40, f80 };

// All drawing goes through this shim: coordinates are absolute screen coordinates and the shim subtracts the
// target's origin row, so the same code paints a region canvas or a full-screen target.
struct Painter {
  lgfx::LovyanGFX* g = nullptr;
  int oy = 0;

  void font(Font f) {
    switch (f) {
      case f18: g->setFont(&fonts::DejaVu18); break;
      case f24: g->setFont(&fonts::DejaVu24); break;
      default: g->setFont(&fonts::DejaVu40); break;
    }
    g->setTextSize(f == f80 ? 2 : 1);
  }
  // The DejaVu fonts in M5GFX carry ASCII only, so a UTF-8 degree sign ("\xc2\xb0") is drawn as a small ring.
  static constexpr const char* kDegree = "\xc2\xb0";
  int ring_radius() { return std::max(2, static_cast<int>(g->fontHeight()) / 11); }
  int ring_advance() { return 2 * ring_radius() + std::max(2, static_cast<int>(g->fontHeight()) / 10); }
  int measure(const char* s) {   // current font
    int w = 0;
    char part[96];
    while (*s) {
      const char* deg = std::strstr(s, kDegree);
      const size_t n = deg ? static_cast<size_t>(deg - s) : std::strlen(s);
      if (n) {
        std::snprintf(part, sizeof(part), "%.*s", static_cast<int>(n), s);
        w += g->textWidth(part);
      }
      if (!deg) break;
      w += ring_advance();
      s = deg + 2;
    }
    return w;
  }
  void text(const char* s, int x, int y, uint16_t color, Font f, textdatum_t datum = middle_left) {
    font(f);
    g->setTextColor(color);
    if (!std::strstr(s, kDegree)) {
      g->setTextDatum(datum);
      g->drawString(s, x, y - oy);
      return;
    }
    // Lay the pieces out left to right from the datum's left edge, keeping its vertical anchor.
    const int horizontal = datum & 3;
    const int total = measure(s);
    int cx = horizontal == 1 ? x - total / 2 : horizontal == 2 ? x - total : x;
    const textdatum_t left = static_cast<textdatum_t>(datum & ~3);
    g->setTextDatum(left);
    const int fh = g->fontHeight();
    const int vertical = datum & ~3;
    const int top = vertical == top_left ? y : vertical == middle_left ? y - fh / 2
                    : vertical == bottom_left ? y - fh : y - fh * 3 / 4;
    char part[96];
    while (*s) {
      const char* deg = std::strstr(s, kDegree);
      const size_t n = deg ? static_cast<size_t>(deg - s) : std::strlen(s);
      if (n) {
        std::snprintf(part, sizeof(part), "%.*s", static_cast<int>(n), s);
        g->drawString(part, cx, y - oy);
        cx += g->textWidth(part);
      }
      if (!deg) break;
      const int r = ring_radius();
      const int ry = top + fh / 5 + r;
      g->drawCircle(cx + r + 1, ry - oy, r, color);
      if (r >= 4) g->drawCircle(cx + r + 1, ry - oy, r - 1, color);
      cx += ring_advance();
      s = deg + 2;
    }
  }
  int width(const char* s, Font f) {
    font(f);
    return measure(s);
  }
  // Text shortened with "..." to fit max_w pixels.
  void fit(const char* s, int x, int y, int max_w, uint16_t color, Font f, textdatum_t datum = middle_left) {
    char line[96];
    std::snprintf(line, sizeof(line), "%.*s", static_cast<int>(sizeof(line) - 1), s);
    font(f);
    size_t n = std::strlen(line);
    if (measure(line) > max_w) {
      while (n && measure(line) + g->textWidth("...") > max_w) {
        line[--n] = '\0';
        if (n && static_cast<unsigned char>(line[n - 1]) == 0xc2) line[--n] = '\0';   // never split the degree sign
      }
      std::strncat(line, "...", sizeof(line) - std::strlen(line) - 1);
    }
    text(line, x, y, color, f, datum);
  }
  void fill(const Rect& r, uint16_t c) { g->fillRect(r.x, r.y - oy, r.w, r.h, c); }
  void fill(int x, int y, int w, int h, uint16_t c) { g->fillRect(x, y - oy, w, h, c); }
  void round(const Rect& r, int rad, uint16_t c) { g->fillRoundRect(r.x, r.y - oy, r.w, r.h, rad, c); }
  void frame(const Rect& r, int rad, uint16_t c) { g->drawRoundRect(r.x, r.y - oy, r.w, r.h, rad, c); }
  void hline(int x, int y, int w, uint16_t c) { g->drawFastHLine(x, y - oy, w, c); }
  void vline(int x, int y, int h, uint16_t c) { g->drawFastVLine(x, y - oy, h, c); }
  void line(int x0, int y0, int x1, int y1, uint16_t c) { g->drawLine(x0, y0 - oy, x1, y1 - oy, c); }
  void circle(int x, int y, int r, uint16_t c) { g->drawCircle(x, y - oy, r, c); }
  void disc(int x, int y, int r, uint16_t c) { g->fillCircle(x, y - oy, r, c); }
  void pixel(int x, int y, uint16_t c) { g->drawPixel(x, y - oy, c); }
  void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) {
    g->fillTriangle(x0, y0 - oy, x1, y1 - oy, x2, y2 - oy, c);
  }
  void clip(const Rect& r) { g->setClipRect(r.x, r.y - oy, r.w, r.h); }
  void unclip() { g->clearClipRect(); }
};

struct Clip {
  Painter& p;
  Clip(Painter& painter, const Rect& r) : p(painter) { p.clip(r); }
  ~Clip() { p.unclip(); }
};

Painter P;
const Frame* F = nullptr;
const Model* M = nullptr;

void card(const Rect& r, const char* title = nullptr, uint16_t title_color = kCyan) {
  P.round(r, 12, kPanel);
  P.frame(r, 12, kBorder);
  if (title) P.text(title, r.x + 18, r.y + 22, title_color, f18);
}

void button(const Rect& r, const char* label, bool active, uint16_t accent = kCyan, bool enabled = true) {
  const uint16_t fill = !enabled ? kPanel : active ? (accent == kGreen ? kDarkGreen : kSelected) : kBg;
  P.round(r, 8, fill);
  P.frame(r, 8, enabled ? accent : kDim);
  P.fit(label, r.x + r.w / 2, r.y + r.h / 2, r.w - 12, enabled ? (active ? accent : kWhite) : kDim, f18,
        middle_center);
}

void arrow_button(const Rect& r, bool up) {
  P.round(r, 8, kBg);
  P.frame(r, 8, kCyan);
  const int cx = r.x + r.w / 2, cy = r.y + r.h / 2, h = r.h / 4;
  if (up) P.tri(cx - 2 * h, cy + h, cx + 2 * h, cy + h, cx, cy - h, kWhite);
  else P.tri(cx - 2 * h, cy - h, cx + 2 * h, cy - h, cx, cy + h, kWhite);
}

void chip(const Rect& r, const char* label, uint16_t color) {
  P.round(r, r.h / 2, kBg);
  P.frame(r, r.h / 2, color);
  P.fit(label, r.x + r.w / 2, r.y + r.h / 2, r.w - 10, color, f18, middle_center);
}

uint16_t liveness_color(Liveness l) {
  switch (l) {
    case Liveness::active: return kGreen;
    case Liveness::intermittent: return kAmber;
    case Liveness::inactive: return kMuted;
    default: return kRed;
  }
}

uint16_t age_color(double days) {
  if (days < 0) return kRed;
  if (days < 3) return kGreen;
  if (days < 7) return kYellow;
  if (days < 14) return kAmber;
  return kRed;
}

uint16_t elevation_color(double el) {
  if (el >= 60) return kGreen;
  if (el >= 30) return kCyan;
  if (el >= 10) return kAmber;
  return kMuted;
}

void fmt_mhz(char* out, size_t size, double hz, int decimals = 3) {
  std::snprintf(out, size, "%.*f MHz", decimals, hz / 1e6);
}

void fmt_time(char* out, size_t size, double unix_time, bool seconds = false) {
  format_clock(out, size, unix_time, F->utc_offset_minutes, seconds);
}

const char* zone_label() { return F->utc_offset_minutes == 0 ? "UTC" : "LOCAL"; }

const char* weekday(double unix_time) {
  static constexpr const char* kDays[] = {"THU", "FRI", "SAT", "SUN", "MON", "TUE", "WED"};
  const long day = static_cast<long>(std::floor((unix_time + F->utc_offset_minutes * 60.0) / 86400.0));
  return kDays[((day % 7) + 7) % 7];
}

const CatalogEntry& entry_of(uint8_t sat) { return *catalog_entry(sat); }

// ---------------------------------------------------------------- shared pieces

void draw_context() {
  const Rect& r = L::kContext;
  P.fill(r.x, r.y, r.w, r.h, kBg);
  P.round(r, 8, kPanel);
  const CatalogEntry& e = entry_of(M->selected_sat());
  const Transmitter* tx = M->current_transmitter();
  char line[96];
  if (tx) {
    char mhz[24];
    fmt_mhz(mhz, sizeof(mhz), tx->downlink_hz);
    std::snprintf(line, sizeof(line), "%s  /  %s  %s", e.short_name, tx->label, mhz);
  } else {
    std::snprintf(line, sizeof(line), "%.*s", static_cast<int>(sizeof(line) - 1), e.short_name);
  }
  P.fit(line, r.x + 14, r.y + r.h / 2, 470, kCyan, f18);

  double oldest = 0, newest = 0;
  if (M->element_age_range(&oldest, &newest)) {
    std::snprintf(line, sizeof(line), "ELEMENTS %.1f d", oldest);
    P.text(line, 520, r.y + r.h / 2, age_color(oldest), f18);
  } else {
    P.text("NO ORBIT DATA", 520, r.y + r.h / 2, kRed, f18);
  }
  if (M->armed()) {
    char t[12];
    fmt_time(t, sizeof(t), M->armed_aos());
    std::snprintf(line, sizeof(line), "ARMED %s %s", entry_of(M->armed_sat()).short_name, t);
    P.fit(line, 720, r.y + r.h / 2, 220, kGreen, f18);
  } else if (M->listening()) {
    P.text("LISTENING", 720, r.y + r.h / 2, kGreen, f18);
  }
  if (M->observer_valid()) {
    char grid[8];
    latlon_to_maidenhead(M->observer().latitude_deg, M->observer().longitude_deg, grid, sizeof(grid));
    P.text(grid, 1010, r.y + r.h / 2, kLightGrey, f18, middle_right);
  } else {
    P.text("NO LOCATION", 1010, r.y + r.h / 2, kAmber, f18, middle_right);
  }
  if (M->clock_valid()) {
    char t[12];
    fmt_time(t, sizeof(t), M->now(), true);
    std::snprintf(line, sizeof(line), "%s %s", zone_label(), t);
    P.text(line, r.x + r.w - 14, r.y + r.h / 2, kWhite, f18, middle_right);
  } else {
    P.text("CLOCK NOT SET", r.x + r.w - 14, r.y + r.h / 2, kRed, f18, middle_right);
  }
}

void tab_icon(int index, int x, int y, uint16_t c) {
  switch (index) {
    case 0:  // NEXT: clock
      P.circle(x, y, 13, c);
      P.line(x, y, x, y - 8, c);
      P.line(x, y, x + 7, y + 3, c);
      break;
    case 1:  // PASSES: list
      for (int i = 0; i < 3; ++i) {
        P.disc(x - 11, y - 8 + i * 8, 2, c);
        P.hline(x - 5, y - 8 + i * 8, 18, c);
      }
      break;
    case 2:  // TRACK: polar
      P.circle(x, y, 13, c);
      P.circle(x, y, 6, c);
      P.hline(x - 15, y, 30, c);
      P.vline(x, y - 15, 30, c);
      break;
    case 3:  // RECEIVE: carrier
      P.line(x - 15, y + 8, x - 6, y + 8, c);
      P.line(x - 6, y + 8, x - 2, y - 12, c);
      P.line(x - 2, y - 12, x + 2, y + 8, c);
      P.line(x + 2, y + 8, x + 15, y + 8, c);
      break;
    case 4:  // MAP: globe
      P.circle(x, y, 13, c);
      P.hline(x - 13, y, 26, c);
      P.line(x, y - 13, x - 6, y, c);
      P.line(x - 6, y, x, y + 13, c);
      P.line(x, y - 13, x + 6, y, c);
      P.line(x + 6, y, x, y + 13, c);
      break;
    default:  // DATA: stack
      for (int i = 0; i < 3; ++i) P.frame({x - 13, y - 12 + i * 8, 26, 7}, 2, c);
      break;
  }
}

void draw_tabs() {
  P.fill(0, L::kTabsY, L::kScreenW, 74, kBg);
  P.hline(0, L::kTabsY, L::kScreenW, kBorder);
  for (int i = 0; i < L::kTabCount; ++i) {
    const Rect t = L::tab(i);
    const bool sel = static_cast<int>(F->ui->view()) == i;
    if (sel) {
      P.fill(t.x, t.y + 1, t.w, 73, kSelected);
      P.fill(t.x, t.y + 1, t.w, 3, kCyan);
    }
    if (i) P.vline(t.x, t.y, 74, kBorder);
    const uint16_t c = sel ? kCyan : kLightGrey;
    tab_icon(i, t.x + 40, t.y + 38, c);
    P.text(satellite_ui::view_label(static_cast<View>(i)), t.x + 68, t.y + 39, c, f18);
  }
}

// Big centred message for states with nothing to show yet.
bool draw_blocker(const Rect& r) {
  const char* title = nullptr;
  const char* hint = nullptr;
  if (!M->clock_valid()) {
    title = "SET THE CLOCK";
    hint = "Pass times need UTC: connect Wi-Fi (NTP) or set the time in Settings";
  } else if (!M->observer_valid()) {
    title = "SET YOUR LOCATION";
    hint = "Settings > Location: a grid square or latitude / longitude is enough";
  } else if (M->sats_with_elements() == 0) {
    title = "NO ORBIT DATA";
    hint = "DATA tab: UPDATE VIA WI-FI, or LOAD FROM SD (/orcsdr/satellite/)";
  }
  if (!title) return false;
  P.text(title, r.x + r.w / 2, r.y + r.h / 2 - 22, kAmber, f40, middle_center);
  P.fit(hint, r.x + r.w / 2, r.y + r.h / 2 + 30, r.w - 40, kMuted, f18, middle_center);
  return true;
}

// ---------------------------------------------------------------- polar plot

void polar_point(int cx, int cy, int r, double az, double el, int* x, int* y) {
  const double radius = r * (90.0 - std::clamp(el, 0.0, 90.0)) / 90.0;
  *x = cx + static_cast<int>(std::lround(radius * std::sin(az * kDeg)));
  *y = cy - static_cast<int>(std::lround(radius * std::cos(az * kDeg)));
}

void polar_grid(int cx, int cy, int r, bool labels) {
  P.disc(cx, cy, r, 0x0841);
  for (int ring = 0; ring < 3; ++ring) P.circle(cx, cy, r * (3 - ring) / 3, ring == 0 ? kBorder : kGrid);
  P.hline(cx - r, cy, 2 * r, kGrid);
  P.vline(cx, cy - r, 2 * r, kGrid);
  if (!labels) return;
  P.text("N", cx, cy - r - 14, kLightGrey, f18, middle_center);
  P.text("S", cx, cy + r + 14, kLightGrey, f18, middle_center);
  P.text("E", cx + r + 12, cy, kLightGrey, f18, middle_center);
  P.text("W", cx - r - 12, cy, kLightGrey, f18, middle_center);
  P.text("30", cx + 4, cy - r * 2 / 3 + 10, kDim, f18);
  P.text("60", cx + 4, cy - r / 3 + 10, kDim, f18);
}

void polar_track(int cx, int cy, int r, const Look* pts, size_t n, bool thick) {
  if (n < 2) return;
  int px = 0, py = 0;
  polar_point(cx, cy, r, pts[0].azimuth_deg, pts[0].elevation_deg, &px, &py);
  for (size_t i = 1; i < n; ++i) {
    int x = 0, y = 0;
    polar_point(cx, cy, r, pts[i].azimuth_deg, pts[i].elevation_deg, &x, &y);
    const uint16_t c = elevation_color(pts[i].elevation_deg);
    P.line(px, py, x, y, c);
    if (thick) {
      P.line(px + 1, py, x + 1, y, c);
      P.line(px, py + 1, x, y + 1, c);
    }
    px = x;
    py = y;
  }
  int ax = 0, ay = 0, lx = 0, ly = 0;
  polar_point(cx, cy, r, pts[0].azimuth_deg, 0, &ax, &ay);
  polar_point(cx, cy, r, pts[n - 1].azimuth_deg, 0, &lx, &ly);
  P.disc(ax, ay, thick ? 8 : 5, kGreen);
  P.disc(lx, ly, thick ? 8 : 5, kRed);
  if (thick) {
    P.text("AOS", ax, ay + (ay > cy ? 20 : -20), kGreen, f18, middle_center);
    P.text("LOS", lx, ly + (ly > cy ? 20 : -20), kRed, f18, middle_center);
  }
}

// ---------------------------------------------------------------- NEXT

void draw_next() {
  const Rect& hero = L::kNextHero;
  card(hero);
  const int next = M->next_pass_index();
  if (!draw_blocker(hero)) {
    if (next < 0) {
      char line[80];
      P.text(M->predicting() ? "PREDICTING PASSES..." : "NO PASSES", hero.x + hero.w / 2, hero.y + 130, kAmber, f40,
             middle_center);
      std::snprintf(line, sizeof(line), "No pass peaks above %u deg in the next %u h with these filters",
                    M->settings().min_peak_deg, M->settings().window_hours);
      P.fit(line, hero.x + hero.w / 2, hero.y + 180, hero.w - 40, kMuted, f18, middle_center);
    } else {
      const PassItem& item = M->visible_pass(static_cast<size_t>(next));
      const Pass& pass = item.pass;
      const CatalogEntry& e = entry_of(item.sat);
      const bool now = M->phase(pass) == PassPhase::in_progress;
      P.text(now ? "PASS IN PROGRESS" : "NEXT PASS", hero.x + 24, hero.y + 26, now ? kGreen : kCyan, f18);
      chip({hero.x + hero.w - 170, hero.y + 10, 150, 34}, liveness_label(e.liveness), liveness_color(e.liveness));
      P.fit(e.short_name, hero.x + 24, hero.y + 78, 360, kWhite, f40);
      char count[24], line[120];
      format_countdown(count, sizeof(count), now ? pass.los_unix - M->now() : pass.aos_unix - M->now());
      P.text(now ? "LOS IN" : "AOS IN", hero.x + 400, hero.y + 40, kMuted, f18);
      P.text(count, hero.x + 400, hero.y + 96, now ? kGreen : kYellow, f80);
      const int minutes = static_cast<int>((pass.los_unix - pass.aos_unix + 30) / 60);
      std::snprintf(line, sizeof(line), "MAX %.0f\xc2\xb0   %d MIN   RISES %s  PEAKS %s  SETS %s",
                    pass.max_elevation_deg, minutes, compass_point(pass.aos_azimuth_deg),
                    compass_point(pass.tca_azimuth_deg), compass_point(pass.los_azimuth_deg));
      P.fit(line, hero.x + 24, hero.y + 152, hero.w - 48, elevation_color(pass.max_elevation_deg), f24);
      const Transmitter* tx = primary_transmitter(e);
      if (tx) {
        char mhz[24];
        fmt_mhz(mhz, sizeof(mhz), tx->downlink_hz);
        char aos[12], los[12];
        fmt_time(aos, sizeof(aos), pass.aos_unix);
        fmt_time(los, sizeof(los), pass.los_unix);
        std::snprintf(line, sizeof(line), "%s %s  %s   %s  %s-%s %s", tx->label, mode_label(tx->mode), mhz,
                      handling_label(tx->handling), aos, los, zone_label());
        P.fit(line, hero.x + 24, hero.y + 190, hero.w - 48, kLightGrey, f18);
      }
      P.fit(e.note, hero.x + 24, hero.y + 214, hero.w - 48, kMuted, f18);
      const bool armed = M->armed() && M->armed_sat() == item.sat && M->armed_aos() == pass.aos_unix;
      button(L::kNextTrack, "TRACK", false);
      button(L::kNextArm, armed ? "ARMED - TAP TO CANCEL" : "ARM: LISTEN AT AOS", armed, kGreen,
             tx && tx->handling != Handling::not_receivable);
      double age = M->element_age_days(item.sat);
      std::snprintf(line, sizeof(line), "elements %.1f d", age);
      P.text(line, hero.x + hero.w - 20, hero.y + 417 - 158, age_color(age), f18, middle_right);
    }
  }

  const Rect& list = L::kNextList;
  card(list, "AFTER THAT");
  size_t shown = 0;
  for (int i = 0; i < L::kNextRows; ++i) {
    const size_t index = static_cast<size_t>(i) + 1;
    if (index >= M->visible_pass_count()) break;
    const PassItem& item = M->visible_pass(index);
    const Rect row = L::next_row(i);
    P.round(row, 8, i % 2 ? kPanel : 0x0882);
    P.fill(row.x, row.y + 6, 5, row.h - 12, elevation_color(item.pass.max_elevation_deg));
    P.fit(entry_of(item.sat).short_name, row.x + 16, row.y + 18, 200, kWhite, f24);
    char t[12], line[40];
    fmt_time(t, sizeof(t), item.pass.aos_unix);
    std::snprintf(line, sizeof(line), "%s %s  %s", weekday(item.pass.aos_unix), t,
                  M->phase(item.pass) == PassPhase::in_progress ? "NOW" : "");
    P.text(line, row.x + 16, row.y + 43, kMuted, f18);
    std::snprintf(line, sizeof(line), "%.0f\xc2\xb0", item.pass.max_elevation_deg);
    P.text(line, row.x + row.w - 14, row.y + row.h / 2, elevation_color(item.pass.max_elevation_deg), f40,
           middle_right);
    ++shown;
  }
  if (shown == 0) P.text("Nothing else in the window", list.x + list.w / 2, list.y + 150, kMuted, f18, middle_center);

  // 12-hour timeline.
  const Rect& tl = L::kTimeline;
  char title[48];
  std::snprintf(title, sizeof(title), "NEXT 12 HOURS (%s)", zone_label());
  card(tl, title);
  const Rect& plot = L::kTimelinePlot;
  P.hline(plot.x, plot.y + plot.h, plot.w, kBorder);
  if (!M->clock_valid()) return;
  const double start = M->now();
  const double span = 12 * 3600.0;
  // Hour ticks on whole local hours.
  const double offset = F->utc_offset_minutes * 60.0;
  double hour = std::ceil((start + offset) / 3600.0) * 3600.0 - offset;
  for (; hour < start + span; hour += 3600.0) {
    const int x = plot.x + static_cast<int>((hour - start) / span * plot.w);
    P.vline(x, plot.y, plot.h, 0x18c3);
    if (x - plot.x < 60) continue;   // leave room for NOW
    char t[8];
    fmt_time(t, sizeof(t), hour);
    t[2] = '\0';
    P.text(t, x, plot.y + plot.h + 16, kMuted, f18, middle_center);
  }
  P.vline(plot.x, plot.y, plot.h + 6, kYellow);
  P.text("NOW", plot.x + 4, plot.y + plot.h + 16, kYellow, f18);
  int last_label_x = -1000;
  for (size_t i = 0; i < M->visible_pass_count(); ++i) {
    const PassItem& item = M->visible_pass(i);
    if (item.pass.aos_unix > start + span) break;
    const double a = std::max(item.pass.aos_unix, start);
    const int x0 = plot.x + static_cast<int>((a - start) / span * plot.w);
    const int x1 = plot.x + static_cast<int>((item.pass.los_unix - start) / span * plot.w);
    const int h = std::max(6, static_cast<int>(item.pass.max_elevation_deg / 90.0 * plot.h));
    P.fill(x0, plot.y + plot.h - h, std::max(4, x1 - x0), h, elevation_color(item.pass.max_elevation_deg));
    if (x0 - last_label_x > 70) {
      P.fit(entry_of(item.sat).short_name, x0, plot.y + plot.h - h - 12, 90, kLightGrey, f18);
      last_label_x = x0;
    }
  }
}

// ---------------------------------------------------------------- PASSES

void draw_passes() {
  const Rect& f = L::kFilters;
  P.round(f, 10, kPanel);
  const uint8_t cat = M->settings().category;
  for (int i = 0; i < L::kCategoryChips; ++i) {
    const bool sel = i == 0 ? cat == static_cast<uint8_t>(Category::count) : cat == static_cast<uint8_t>(i - 1);
    button(L::category_chip(i), i == 0 ? "ALL" : category_label(static_cast<Category>(i - 1)), sel);
  }
  static constexpr uint8_t kEl[] = {0, 10, 30};
  for (int i = 0; i < L::kMinElChips; ++i) {
    char label[12];
    std::snprintf(label, sizeof(label), ">%u\xc2\xb0", kEl[i]);
    button(L::min_el_chip(i), label, M->settings().min_peak_deg == kEl[i]);
  }
  button(L::kFavChip, "FAVOURITES", M->settings().favourites_only, kAmber);
  char window[16];
  std::snprintf(window, sizeof(window), "NEXT %u H", M->settings().window_hours);
  button(L::kWindowChip, window, false);

  const Rect& list = L::kPassList;
  char title[48];
  std::snprintf(title, sizeof(title), "%u PASSES%s", static_cast<unsigned>(M->visible_pass_count()),
                M->predicting() ? "  (predicting...)" : "");
  card(list, title);
  arrow_button(L::kPassUp, true);
  arrow_button(L::kPassDown, false);
  static constexpr struct { const char* t; int x; } kCols[] = {
      {"AOS", 40}, {"SATELLITE", 190}, {"MAX", 380}, {"MIN", 450}, {"PATH", 510}, {"MODE", 650}};
  for (const auto& c : kCols) P.text(c.t, c.x, list.y + 62 - 4, kMuted, f18);
  if (draw_blocker({list.x, list.y + 40, list.w, list.h - 40})) {
  } else {
    for (int i = 0; i < L::kPassRows; ++i) {
      const size_t index = F->ui->pass_offset() + static_cast<size_t>(i);
      if (index >= M->visible_pass_count()) break;
      const PassItem& item = M->visible_pass(index);
      const Rect row = L::pass_row(i);
      const bool sel = index == F->ui->selected_pass();
      P.fill(row.x, row.y + 1, row.w, row.h - 2, sel ? kSelected : (i % 2 ? kPanel : 0x0882));
      if (sel) P.fill(row.x, row.y + 1, 4, row.h - 2, kCyan);
      const bool now = M->phase(item.pass) == PassPhase::in_progress;
      const bool armed = M->armed() && M->armed_sat() == item.sat && M->armed_aos() == item.pass.aos_unix;
      char t[12], line[48];
      fmt_time(t, sizeof(t), item.pass.aos_unix);
      std::snprintf(line, sizeof(line), "%s %s", weekday(item.pass.aos_unix), t);
      const int cy = row.y + row.h / 2;
      P.text(now ? "NOW" : line, 40, cy, now ? kGreen : kWhite, f18);
      P.fit(entry_of(item.sat).short_name, 190, cy, 180, kWhite, f24);
      std::snprintf(line, sizeof(line), "%.0f\xc2\xb0", item.pass.max_elevation_deg);
      P.text(line, 380, cy, elevation_color(item.pass.max_elevation_deg), f24);
      std::snprintf(line, sizeof(line), "%.0f", (item.pass.los_unix - item.pass.aos_unix) / 60.0);
      P.text(line, 450, cy, kLightGrey, f18);
      std::snprintf(line, sizeof(line), "%s > %s", compass_point(item.pass.aos_azimuth_deg),
                    compass_point(item.pass.los_azimuth_deg));
      P.text(line, 510, cy, kLightGrey, f18);
      const Transmitter* tx = primary_transmitter(entry_of(item.sat));
      if (armed) P.text("ARMED", 650, cy, kGreen, f18);
      else if (tx) P.text(mode_label(tx->mode), 650, cy, tx->handling == Handling::listen ? kCyan : kAmber, f18);
      if (M->sat(item.sat).favourite) P.text("*", 790, cy, kAmber, f24, middle_center);
    }
  }

  const Rect& d = L::kPassDetail;
  card(d, "SELECTED PASS");
  if (F->ui->selected_pass() >= M->visible_pass_count()) {
    P.text("Tap a pass", d.x + d.w / 2, d.y + d.h / 2, kMuted, f18, middle_center);
    return;
  }
  const PassItem& item = M->visible_pass(F->ui->selected_pass());
  const CatalogEntry& e = entry_of(item.sat);
  P.fit(e.short_name, d.x + 18, d.y + 56, 250, kWhite, f40);
  chip({d.x + d.w - 150, d.y + 38, 134, 34}, liveness_label(e.liveness), liveness_color(e.liveness));
  Look track[24];
  const size_t n = sample_pass_track(M->sat(item.sat).orbit, M->observer(), item.pass, track, 24);
  polar_grid(L::kPreviewCx, L::kPreviewCy, L::kPreviewR, false);
  polar_track(L::kPreviewCx, L::kPreviewCy, L::kPreviewR, track, n, false);
  char a[12], c[12], l[12], line[64];
  fmt_time(a, sizeof(a), item.pass.aos_unix);
  fmt_time(c, sizeof(c), item.pass.tca_unix);
  fmt_time(l, sizeof(l), item.pass.los_unix);
  std::snprintf(line, sizeof(line), "AOS %s %s", a, compass_point(item.pass.aos_azimuth_deg));
  P.text(line, d.x + 18, d.y + 104, kGreen, f18);
  std::snprintf(line, sizeof(line), "MAX %s %.0f\xc2\xb0", c, item.pass.max_elevation_deg);
  P.text(line, d.x + 18, d.y + 130, kWhite, f18);
  std::snprintf(line, sizeof(line), "LOS %s %s", l, compass_point(item.pass.los_azimuth_deg));
  P.text(line, d.x + 18, d.y + 156, kRed, f18);
  const bool armed = M->armed() && M->armed_sat() == item.sat && M->armed_aos() == item.pass.aos_unix;
  button(L::kDetailTrack, "TRACK", false);
  const Transmitter* tx = primary_transmitter(e);
  button(L::kDetailArm, armed ? "CANCEL ARM" : "ARM", armed, kGreen, tx && tx->handling != Handling::not_receivable);
}

// ---------------------------------------------------------------- TRACK

void tile(const Rect& r, const char* label, const char* value, uint16_t color, const char* sub = nullptr) {
  card(r);
  P.text(label, r.x + 16, r.y + 22, kMuted, f18);
  P.fit(value, r.x + 16, r.y + 66, r.w - 28, color, f40);
  if (sub) P.fit(sub, r.x + 16, r.y + 104, r.w - 28, kMuted, f18);
}

void draw_track() {
  const Rect& pc = L::kPolarCard;
  card(pc, "SKY VIEW  (N UP)");
  polar_grid(L::kPolarCx, L::kPolarCy, L::kPolarR, true);
  const uint8_t sat = M->selected_sat();
  const CatalogEntry& e = entry_of(sat);
  const SatState& state = M->sat(sat);
  Pass pass;
  const bool has_pass = M->selected_pass(&pass);
  if (M->track_count() > 1) {
    Look pts[kTrackPoints];
    for (size_t i = 0; i < M->track_count(); ++i) pts[i] = M->track_point(i);
    polar_track(L::kPolarCx, L::kPolarCy, L::kPolarR, pts, M->track_count(), true);
  }
  const bool up = state.has_elements && state.now.status == Status::ok && state.now.elevation_deg >= 0.0;
  if (up) {
    int x = 0, y = 0;
    polar_point(L::kPolarCx, L::kPolarCy, L::kPolarR, state.now.azimuth_deg, state.now.elevation_deg, &x, &y);
    P.disc(x, y, 12, kYellow);
    P.circle(x, y, 17, kYellow);
  }

  const Rect& big = L::kTrackBig;
  card(big);
  P.fit(e.short_name, big.x + 20, big.y + 34, 360, kWhite, f40);
  chip({big.x + big.w - 170, big.y + 14, 150, 36}, liveness_label(e.liveness), liveness_color(e.liveness));
  if (draw_blocker({big.x, big.y + 50, big.w, big.h - 50})) return;
  char line[64];
  if (!state.has_elements) {
    P.text("NO ORBIT DATA FOR THIS SATELLITE", big.x + big.w / 2, big.y + 130, kAmber, f24, middle_center);
    return;
  }
  const Look& now = state.now;
  std::snprintf(line, sizeof(line), "%03.0f\xc2\xb0", now.azimuth_deg);
  P.text("AZ", big.x + 20, big.y + 84, kMuted, f18);
  P.text(line, big.x + 20, big.y + 146, up ? kYellow : kLightGrey, f80);
  P.text(compass_point(now.azimuth_deg), big.x + 250, big.y + 172, kMuted, f24);
  std::snprintf(line, sizeof(line), "%.0f\xc2\xb0", now.elevation_deg);
  P.text("EL", big.x + 380, big.y + 84, kMuted, f18);
  P.text(line, big.x + 380, big.y + 146, up ? kYellow : kLightGrey, f80);
  P.text(up ? (now.range_rate_kms < 0 ? "RISING" : "SETTING") : "BELOW HORIZON", big.x + big.w - 20, big.y + 186,
         up ? kGreen : kMuted, f18, middle_right);

  char value[32], sub[48];
  if (has_pass) {
    const bool in = M->phase(pass) == PassPhase::in_progress;
    format_countdown(value, sizeof(value), in ? pass.los_unix - M->now() : pass.aos_unix - M->now());
    std::snprintf(sub, sizeof(sub), "peak %.0f\xc2\xb0 %s", pass.max_elevation_deg, compass_point(pass.tca_azimuth_deg));
    tile(L::track_tile(0), in ? "LOS IN" : "AOS IN", value, in ? kGreen : kYellow, sub);
  } else {
    tile(L::track_tile(0), "NEXT PASS", "--", kMuted, "none in window");
  }
  std::snprintf(value, sizeof(value), "%.0f km", now.range_km);
  tile(L::track_tile(1), "RANGE", value, kWhite);
  std::snprintf(value, sizeof(value), "%+.2f", now.range_rate_kms);
  tile(L::track_tile(2), "RANGE RATE km/s", value, now.range_rate_kms < 0 ? kGreen : kAmber,
       now.range_rate_kms < 0 ? "approaching" : "receding");
  const Transmitter* tx = M->current_transmitter();
  std::snprintf(value, sizeof(value), "%+.2f kHz", M->doppler_shift_hz() / 1000.0);
  std::snprintf(sub, sizeof(sub), "from %.3f MHz", tx ? tx->downlink_hz / 1e6 : 0.0);
  tile(L::track_tile(3), "DOPPLER", value, kCyan, sub);
  std::snprintf(value, sizeof(value), "%.4f", M->corrected_hz() / 1e6);
  tile(L::track_tile(4), "TUNE TO MHz", value, kWhite, M->settings().doppler ? "Doppler auto ON" : "Doppler auto OFF");
  std::snprintf(value, sizeof(value), "%.0f km", now.altitude_km);
  std::snprintf(sub, sizeof(sub), "moving %.2f km/s", now.velocity_kms);
  tile(L::track_tile(5), "ALTITUDE", value, kWhite, sub);
}

// ---------------------------------------------------------------- RECEIVE

void draw_receive() {
  const Rect& scope = L::kRxScope;
  card(scope, "SPECTRUM / WATERFALL  (markers follow Doppler)");
  const Rect& sp = L::kRxSpectrum;
  const Rect& wf = L::kRxWaterfall;
  P.fill(sp, 0x0020);
  P.fill(wf, 0x0020);
  const uint8_t sat = M->selected_sat();
  const CatalogEntry& e = entry_of(sat);
  if (!M->spectrum_ready()) {
    P.text(M->listening() ? "Waiting for the receiver..." : "Tap LISTEN to tune the receiver", sp.x + sp.w / 2,
           sp.y + sp.h / 2 + 60, kMuted, f24, middle_center);
  } else {
    const float* s = M->spectrum();
    const float floor = M->spectrum_floor_db();
    const float top = floor + 50.0f;
    for (int i = 1; i < 5; ++i) P.hline(sp.x, sp.y + sp.h * i / 5, sp.w, 0x0861);
    int px = sp.x, py = sp.y + sp.h;
    for (int x = 0; x < sp.w; ++x) {
      const size_t bin = static_cast<size_t>(x) * kSpectrumBins / static_cast<size_t>(sp.w);
      const float v = std::clamp((s[bin] - (floor - 5.0f)) / (top - floor + 5.0f), 0.0f, 1.0f);
      const int y = sp.y + sp.h - 1 - static_cast<int>(v * (sp.h - 2));
      P.vline(sp.x + x, y, sp.y + sp.h - y, 0x0410);
      if (x) P.line(px, py, sp.x + x, y, kGreen);
      px = sp.x + x;
      py = y;
    }
    const size_t rows = std::min<size_t>(M->waterfall_rows(), static_cast<size_t>(wf.h));
    for (size_t r = 0; r < rows; ++r) {
      const uint8_t* row = M->waterfall_row(r);
      if (!row) break;
      const int y = wf.y + static_cast<int>(r) * wf.h / static_cast<int>(kWaterfallRows);
      const int h = std::max(1, wf.h / static_cast<int>(kWaterfallRows) + 1);
      for (int x = 0; x < wf.w; x += 2) {
        const size_t bin = static_cast<size_t>(x) * kSpectrumBins / static_cast<size_t>(wf.w);
        P.fill(wf.x + x, y, 2, h, waterfall_color(row[bin]));
      }
    }
    // Transmitter markers at their Doppler-corrected positions.
    const double span = M->spectrum_span_hz();
    const double center = M->spectrum_center_hz();
    const double shift = M->doppler_shift_hz();
    for (uint8_t i = 0; i < e.transmitter_count; ++i) {
      const Transmitter& tx = e.transmitters[i];
      const double f = tx.downlink_hz + (M->settings().doppler ? shift : 0.0);
      const double rel = (f - center) / span + 0.5;
      if (rel < 0.0 || rel > 1.0) continue;
      const int x = sp.x + static_cast<int>(rel * sp.w);
      const int half = std::max(2, static_cast<int>(tx.bandwidth_hz / span * sp.w / 2));
      const bool sel = i == M->selected_transmitter();
      const uint16_t c = sel ? kYellow : kMuted;
      P.frame({x - half, sp.y + 2, 2 * half, sp.h + wf.h + 2}, 2, c);
      const int ly = sp.y + 14 + i * 22;
      if (x + half + 4 + P.width(tx.label, f18) <= sp.x + sp.w) P.text(tx.label, x + half + 4, ly, c, f18);
      else P.text(tx.label, x - half - 4, ly, c, f18, middle_right);
    }
    char line[48];
    fmt_mhz(line, sizeof(line), center, 4);
    P.text(line, sp.x + sp.w / 2, wf.y + wf.h + 14, kMuted, f18, middle_center);
    std::snprintf(line, sizeof(line), "-%u kHz", static_cast<unsigned>(span / 2000));
    P.text(line, sp.x, wf.y + wf.h + 14, kMuted, f18);
    std::snprintf(line, sizeof(line), "+%u kHz", static_cast<unsigned>(span / 2000));
    P.text(line, sp.x + sp.w, wf.y + wf.h + 14, kMuted, f18, middle_right);
  }

  // Transmitter chips.
  const Rect& bar = L::kRxTxBar;
  P.round(bar, 10, kPanel);
  for (int i = 0; i < L::kTxChips && i < e.transmitter_count; ++i) {
    const Transmitter& tx = e.transmitters[i];
    const Rect c = L::tx_chip(i);
    const bool sel = i == M->selected_transmitter();
    P.round(c, 8, sel ? kSelected : kBg);
    P.frame(c, 8, sel ? kYellow : liveness_color(tx.liveness));
    char line[32];
    P.fit(tx.label, c.x + 10, c.y + 17, c.w - 40, sel ? kYellow : kWhite, f18);
    P.disc(c.x + c.w - 16, c.y + 17, 6, liveness_color(tx.liveness));   // green active, amber at times
    const char* mode = mode_label(tx.mode);
    std::snprintf(line, sizeof(line), "%.3f MHz  %s", tx.downlink_hz / 1e6, std::strcmp(mode, tx.label) ? mode : "");
    P.fit(line, c.x + 10, c.y + 40, c.w - 20, kMuted, f18);
  }

  // Receiver panel.
  const Rect& panel = L::kRxPanel;
  card(panel, "RECEIVER");
  const Transmitter* tx = M->current_transmitter();
  char line[64];
  P.fit(e.short_name, panel.x + 18, panel.y + 58, panel.w - 36, kWhite, f40);
  if (tx) {
    std::snprintf(line, sizeof(line), "%s  %s", tx->label, mode_label(tx->mode));
    P.text(line, panel.x + 18, panel.y + 96, kCyan, f18);
    std::snprintf(line, sizeof(line), "NOMINAL  %.6f", tx->downlink_hz / 1e6);
    P.text(line, panel.x + 18, panel.y + 126, kLightGrey, f18);
    std::snprintf(line, sizeof(line), "DOPPLER  %+.2f kHz", M->doppler_shift_hz() / 1000.0);
    P.text(line, panel.x + 18, panel.y + 152, kCyan, f18);
    if (M->listening() && M->tuned_hz()) std::snprintf(line, sizeof(line), "TUNED    %.6f", M->tuned_hz() / 1e6);
    else std::snprintf(line, sizeof(line), "TUNED    --");
    P.text(line, panel.x + 18, panel.y + 178, M->listening() ? kGreen : kMuted, f18);
  }
  // Signal meter.
  const Rect meter{panel.x + 18, panel.y + 204, panel.w - 36, 22};
  P.round(meter, 4, kBg);
  P.frame(meter, 4, kBorder);
  if (M->spectrum_ready() && M->listening()) {
    const float snr = M->channel_level_db() - M->spectrum_floor_db();
    const int w = static_cast<int>(std::clamp(snr / 40.0f, 0.0f, 1.0f) * (meter.w - 4));
    P.fill(meter.x + 2, meter.y + 2, w, meter.h - 4, snr > 15 ? kGreen : snr > 6 ? kAmber : kMuted);
    std::snprintf(line, sizeof(line), "SIGNAL %+.0f dB over noise", snr);
  } else {
    std::snprintf(line, sizeof(line), "SIGNAL --");
  }
  P.text(line, panel.x + 18, panel.y + 244, kLightGrey, f18);
  const char* how = !tx ? "" :
      tx->handling == Handling::listen ? "NFM audio, Doppler tracked" :
      tx->handling == Handling::record_only ? "No decoder yet: watch the spectrum" :
      "Retired: not receivable";
  P.fit(how, panel.x + 18, panel.y + 274, panel.w - 36, tx && tx->handling == Handling::listen ? kMuted : kAmber, f18);
  if (!F->receiver_ready) P.text("NO RTL-SDR CONNECTED", panel.x + 18, panel.y + 298, kRed, f18);

  const bool can_listen = tx && tx->handling != Handling::not_receivable && F->receiver_ready;
  button(L::kRxListen, M->listening() ? "STOP LISTENING" : "LISTEN", M->listening(), kGreen, can_listen || M->listening());
  button(L::kRxDoppler, M->settings().doppler ? "DOPPLER AUTO" : "DOPPLER OFF", M->settings().doppler);
  button(L::kRxArm, M->armed() ? "DISARM" : "ARM NEXT", M->armed(), kGreen);
}

// ---------------------------------------------------------------- MAP

struct MapFrame {
  int x, y, w, h;
  int px(double lon) const { return x + static_cast<int>(std::floor((lon + 180.0) / 360.0 * w)); }
  int py(double lat) const { return y + static_cast<int>(std::floor((90.0 - lat) / 180.0 * h)); }
};

void map_polyline(const MapFrame& m, const double* lats, const double* lons, size_t n, uint16_t color, bool thick) {
  for (size_t i = 1; i < n; ++i) {
    if (std::fabs(lons[i] - lons[i - 1]) > 180.0) continue;   // antimeridian: break the line
    const int x0 = m.px(lons[i - 1]), y0 = m.py(lats[i - 1]), x1 = m.px(lons[i]), y1 = m.py(lats[i]);
    P.line(x0, y0, x1, y1, color);
    if (thick) P.line(x0, y0 + 1, x1, y1 + 1, color);
  }
}

void draw_map() {
  const Rect& card_r = L::kMapCard;
  card(card_r);
  constexpr int kW = L::kMapImage.w, kH = L::kMapImage.h;
  const MapFrame m{L::kMapImage.x, L::kMapImage.y, kW, kH};
  Clip clip(P, {m.x, m.y, m.w, m.h});
  // Night side: per column, the row where the terminator crosses (night is below it when the sun is north).
  SAT_PSRAM_BSS static int16_t terminator[kW];
  double slat = 0, slon = 0;
  const bool night = M->clock_valid();
  if (night) {
    subsolar_point(M->now(), &slat, &slon);
    const double tan_decl = std::tan(slat * kDeg);
    for (int x = 0; x < kW; ++x) {
      const double lon = (x + 0.5) / kW * 360.0 - 180.0;
      const double ha = (lon - slon) * kDeg;
      const double lat_t = std::fabs(tan_decl) < 1e-6 ? (std::cos(ha) > 0 ? -90.0 : 90.0)
                                                      : std::atan(-std::cos(ha) / tan_decl) / kDeg;
      terminator[x] = static_cast<int16_t>(m.py(lat_t) - m.y);
    }
  }
  const auto is_night = [&](int x, int y) { return night && (slat >= 0 ? y >= terminator[x] : y < terminator[x]); };
  if (F->basemap) {
    // The basemap row by row, halved in brightness on the night side.
    SAT_PSRAM_BSS static lgfx::rgb565_t row[kW];
    for (int y = 0; y < kH; ++y) {
      const uint16_t* src = F->basemap + static_cast<size_t>(y) * kW;
      for (int x = 0; x < kW; ++x) row[x].raw = is_night(x, y) ? static_cast<uint16_t>((src[x] >> 1) & 0x7BEF) : src[x];
      P.g->pushImage(m.x, m.y + y - P.oy, kW, 1, row);
    }
  } else {
    P.fill(m.x, m.y, m.w, m.h, kOcean);
    if (night)
      for (int x = 0; x < kW; x += 2) {
        if (slat >= 0) P.fill(m.x + x, m.y + terminator[x], 2, kH - terminator[x], kNight);
        else P.fill(m.x + x, m.y, 2, terminator[x], kNight);
      }
  }
  for (int lon = -150; lon <= 150; lon += 30) P.vline(m.px(lon), m.y, m.h, 0x10a3);
  for (int lat = -60; lat <= 60; lat += 30) P.hline(m.x, m.py(lat), m.w, 0x10a3);
  // Every tracked satellite as a small dot, the selected one with track and footprint.
  for (size_t i = 0; i < M->sat_count(); ++i) {
    const SatState& s = M->sat(i);
    if (!s.has_elements || s.now.status != Status::ok || i == M->selected_sat()) continue;
    const int x = m.px(s.now.sub_lon_deg), y = m.py(s.now.sub_lat_deg);
    P.disc(x, y, 3, kMuted);
    P.text(entry_of(static_cast<uint8_t>(i)).short_name, x + 6, y - 8, kDim, f18);
  }
  const size_t n = M->ground_count();
  if (n > 1) {
    double lats[kGroundPoints], lons[kGroundPoints];
    for (size_t i = 0; i < n; ++i) {
      lats[i] = M->ground_point(i).sub_lat_deg;
      lons[i] = M->ground_point(i).sub_lon_deg;
    }
    map_polyline(m, lats, lons, 21, kDim, false);                // last 20 minutes
    map_polyline(m, lats + 20, lons + 20, n - 20, kYellow, true);  // next 100 minutes
    const SatState& s = M->sat(M->selected_sat());
    if (s.now.status == Status::ok) {
      // Footprint (visibility circle) as a closed small-circle polyline.
      const double lambda = s.now.footprint_radius_km / 6371.0;
      const double phi = s.now.sub_lat_deg * kDeg;
      double flat[73], flon[73];
      for (int k = 0; k <= 72; ++k) {
        const double theta = k * 5.0 * kDeg;
        const double lat2 = std::asin(std::sin(phi) * std::cos(lambda) + std::cos(phi) * std::sin(lambda) * std::cos(theta));
        double lon2 = s.now.sub_lon_deg / 1.0 * kDeg +
                      std::atan2(std::sin(theta) * std::sin(lambda) * std::cos(phi),
                                 std::cos(lambda) - std::sin(phi) * std::sin(lat2));
        lon2 = std::fmod(lon2 / kDeg + 540.0, 360.0) - 180.0;
        flat[k] = lat2 / kDeg;
        flon[k] = lon2;
      }
      map_polyline(m, flat, flon, 73, kCyan, false);
      const int x = m.px(s.now.sub_lon_deg), y = m.py(s.now.sub_lat_deg);
      P.disc(x, y, 7, kYellow);
      P.text(entry_of(M->selected_sat()).short_name, x + 10, y - 14, kYellow, f24);
    }
  }
  if (M->observer_valid()) {
    const int x = m.px(M->observer().longitude_deg), y = m.py(M->observer().latitude_deg);
    P.circle(x, y, 7, kWhite);
    P.hline(x - 12, y, 24, kWhite);
    P.vline(x, y - 12, 24, kWhite);
    P.text("YOU", x + 10, y + 14, kWhite, f18);
  }
  P.unclip();

  {
    // Captions along the map's bottom edge: the basemap credit or status, and the track legend.
    const Rect& img = L::kMapImage;
    const char* note = F->basemap_note[0] ? F->basemap_note : "LOADING WORLD";
    const int w = std::min(P.width(note, f18) + 16, img.w / 2);
    P.fill(img.x, img.y + img.h - 26, w, 26, kBg);
    P.fit(note, img.x + 8, img.y + img.h - 13, w - 12, kMuted, f18);
    const char* legend = "Yellow: next 100 min";
    const int lw = P.width(legend, f18) + 16;
    P.fill(img.x + img.w - lw, img.y + img.h - 26, lw, 26, kBg);
    P.text(legend, img.x + img.w - 8, img.y + img.h - 13, kMuted, f18, middle_right);
  }
  const Rect& info = L::kMapInfo;
  card(info, "GROUND TRACK");
  const uint8_t sat = M->selected_sat();
  const SatState& s = M->sat(sat);
  P.fit(entry_of(sat).short_name, info.x + 16, info.y + 60, info.w - 32, kWhite, f40);
  if (!s.has_elements || s.now.status != Status::ok) {
    P.text("No orbit data", info.x + 16, info.y + 110, kAmber, f18);
    return;
  }
  struct Row { const char* label; char value[32]; uint16_t color; } rows[6];
  std::snprintf(rows[0].value, sizeof(rows[0].value), "%.2f %c", std::fabs(s.now.sub_lat_deg), s.now.sub_lat_deg >= 0 ? 'N' : 'S');
  rows[0].label = "LATITUDE"; rows[0].color = kWhite;
  std::snprintf(rows[1].value, sizeof(rows[1].value), "%.2f %c", std::fabs(s.now.sub_lon_deg), s.now.sub_lon_deg >= 0 ? 'E' : 'W');
  rows[1].label = "LONGITUDE"; rows[1].color = kWhite;
  std::snprintf(rows[2].value, sizeof(rows[2].value), "%.0f km", s.now.altitude_km);
  rows[2].label = "ALTITUDE"; rows[2].color = kWhite;
  std::snprintf(rows[3].value, sizeof(rows[3].value), "%.2f km/s", s.now.velocity_kms);
  rows[3].label = "SPEED"; rows[3].color = kWhite;
  std::snprintf(rows[4].value, sizeof(rows[4].value), "%.0f km", s.now.footprint_radius_km);
  rows[4].label = "FOOTPRINT RADIUS"; rows[4].color = kCyan;
  const bool up = s.now.elevation_deg >= 0;
  std::snprintf(rows[5].value, sizeof(rows[5].value), "%s", up ? "IN VIEW" : "BELOW HORIZON");
  rows[5].label = "FROM YOU"; rows[5].color = up ? kGreen : kMuted;
  for (int i = 0; i < 6; ++i) {
    P.text(rows[i].label, info.x + 16, info.y + 108 + i * 54, kMuted, f18);
    P.text(rows[i].value, info.x + 16, info.y + 132 + i * 54, rows[i].color, f24);
  }

}

// ---------------------------------------------------------------- DATA

void star(int cx, int cy, int r, uint16_t c, bool filled) {
  int xs[10], ys[10];
  for (int k = 0; k < 10; ++k) {
    const double a = (-90.0 + k * 36.0) * kDeg;
    const double rr = k % 2 ? r * 0.45 : r;
    xs[k] = cx + static_cast<int>(std::lround(rr * std::cos(a)));
    ys[k] = cy + static_cast<int>(std::lround(rr * std::sin(a)));
  }
  for (int k = 0; k < 10; ++k) {
    const int j = (k + 1) % 10;
    if (filled) P.tri(cx, cy, xs[k], ys[k], xs[j], ys[j], c);
    else P.line(xs[k], ys[k], xs[j], ys[j], c);
  }
}

void draw_data() {
  const Rect& cat = L::kCatalog;
  char title[48];
  std::snprintf(title, sizeof(title), "SATELLITES  (status %s)", kCatalogVerified);
  card(cat, title);
  arrow_button(L::kCatalogUp, true);
  arrow_button(L::kCatalogDown, false);
  for (int i = 0; i < L::kCatalogRows; ++i) {
    const size_t index = F->ui->catalog_offset() + static_cast<size_t>(i);
    if (index >= M->sat_count()) break;
    const CatalogEntry& e = entry_of(static_cast<uint8_t>(index));
    const Rect row = L::catalog_row(i);
    const bool sel = index == M->selected_sat();
    P.round(row, 6, sel ? kSelected : (i % 2 ? kPanel : 0x0882));
    const int cy = row.y + row.h / 2;
    P.fit(e.short_name, row.x + 12, cy - 9, 190, e.liveness == Liveness::decommissioned ? kDim : kWhite, f24);
    P.text(category_label(e.category), row.x + 12, cy + 13, kMuted, f18);
    chip({row.x + 214, row.y + 8, 130, 32}, liveness_label(e.liveness), liveness_color(e.liveness));
    const double age = M->element_age_days(static_cast<uint8_t>(index));
    char line[24];
    if (age >= 0) std::snprintf(line, sizeof(line), "%.1f d", age);
    else std::snprintf(line, sizeof(line), "no data");
    P.text(line, row.x + 470, cy, age >= 0 ? age_color(age) : kDim, f18, middle_right);
    const Transmitter* tx = primary_transmitter(e);
    if (tx) P.text(mode_label(tx->mode), row.x + 486, cy, kMuted, f18);
    star(L::catalog_star(i).x + 28, cy, 14, kAmber, M->sat(index).favourite);
  }

  const Rect& el = L::kElements;
  card(el, "ORBIT DATA (OMM / TLE)");
  char line[96];
  std::snprintf(line, sizeof(line), "%u of %u satellites have elements  -  source: %s",
                static_cast<unsigned>(M->sats_with_elements()), static_cast<unsigned>(M->sat_count()),
                element_source_label(M->element_source()));
  P.fit(line, el.x + 18, el.y + 58, el.w - 36, kWhite, f18);
  double oldest = 0, newest = 0;
  if (M->element_age_range(&oldest, &newest)) {
    std::snprintf(line, sizeof(line), "Newest %.1f d, oldest %.1f d  (refresh before 7 d)", newest, oldest);
    P.fit(line, el.x + 18, el.y + 86, el.w - 36, age_color(oldest), f18);
  } else {
    P.text("No elements loaded", el.x + 18, el.y + 86, kRed, f18);
  }
  const char* fetch_text = F->fetch_note[0] ? F->fetch_note :
      F->fetch == FetchState::busy ? "Downloading..." : "CelesTrak: amateur + weather groups, at most every 12 h";
  const uint16_t fetch_color = F->fetch == FetchState::failed || F->fetch == FetchState::no_wifi ? kRed :
                               F->fetch == FetchState::too_soon ? kAmber :
                               F->fetch == FetchState::ok ? kGreen : kMuted;
  P.fit(fetch_text, el.x + 18, el.y + 114, el.w - 36, fetch_color, f18);
  if (M->observer_valid()) {
    char grid[8];
    latlon_to_maidenhead(M->observer().latitude_deg, M->observer().longitude_deg, grid, sizeof(grid));
    std::snprintf(line, sizeof(line), "Observer %.3f%c %.3f%c  %s", std::fabs(M->observer().latitude_deg),
                  M->observer().latitude_deg >= 0 ? 'N' : 'S', std::fabs(M->observer().longitude_deg),
                  M->observer().longitude_deg >= 0 ? 'E' : 'W', grid);
  } else {
    std::snprintf(line, sizeof(line), "Observer not set: Settings > Location");
  }
  P.fit(line, el.x + 18, el.y + 142, el.w - 36, M->observer_valid() ? kLightGrey : kAmber, f18);
  button(L::kUpdateNet, F->fetch == FetchState::busy ? "UPDATING..." : "UPDATE VIA WI-FI", F->fetch == FetchState::busy);
  button(L::kLoadSd, "LOAD FROM SD", false, kCyan, F->sd_available);

  const Rect& lg = L::kLog;
  card(lg, "PASS LOG (THIS SESSION)");
  if (M->log_count() == 0) {
    P.fit("Passes you listen to are logged here with their peak signal", lg.x + lg.w / 2, lg.y + lg.h / 2,
          lg.w - 40, kMuted, f18, middle_center);
    return;
  }
  for (int i = 0; i < L::kLogRows && static_cast<size_t>(i) < M->log_count(); ++i) {
    const LogEntry& entry = M->log_entry(static_cast<size_t>(i));
    const int y = lg.y + 66 + i * 42;
    char a[12], l[12];
    fmt_time(a, sizeof(a), entry.aos_unix);
    fmt_time(l, sizeof(l), entry.los_unix);
    P.fit(entry_of(entry.sat).short_name, lg.x + 18, y, 150, kWhite, f24);
    std::snprintf(line, sizeof(line), "%s-%s  MAX %.0f\xc2\xb0", a, l, entry.max_elevation_deg);
    P.text(line, lg.x + 176, y, kLightGrey, f18);
    if (entry.peak_level_db > -199.0f)
      std::snprintf(line, sizeof(line), "PEAK %+.0f dB", entry.peak_level_db - entry.noise_db);
    else
      std::snprintf(line, sizeof(line), "no signal data");
    P.text(line, lg.x + lg.w - 18, y, entry.peak_level_db - entry.noise_db > 10 ? kGreen : kMuted, f18, middle_right);
  }
}

}  // namespace

uint16_t waterfall_color(uint8_t level) {
  // Navy -> blue -> cyan -> yellow -> white; distinct from the FT8 and SSTV ramps.
  const int v = level;
  int r, g, b;
  if (v < 64) { r = 0; g = 0; b = 40 + v * 2; }
  else if (v < 128) { r = 0; g = (v - 64) * 4; b = 168 + (v - 64); }
  else if (v < 192) { r = (v - 128) * 4; g = 255; b = 232 - (v - 128) * 3; }
  else { r = 255; g = 255; b = (v - 192) * 4; }
  r = std::min(r, 255); g = std::min(g, 255); b = std::clamp(b, 0, 255);
  return static_cast<uint16_t>(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

void paint(lgfx::LovyanGFX& target, int origin_y, const Frame& frame) {
  if (!frame.model || !frame.ui) return;
  P.g = &target;
  P.oy = origin_y;
  F = &frame;
  M = frame.model;
  target.startWrite();
  P.fill(0, kRegionY, L::kScreenW, L::kScreenH - kRegionY, kBg);
  draw_context();
  switch (frame.ui->view()) {
    case View::next: draw_next(); break;
    case View::passes: draw_passes(); break;
    case View::track: draw_track(); break;
    case View::receive: draw_receive(); break;
    case View::map: draw_map(); break;
    case View::data: draw_data(); break;
    default: break;
  }
  draw_tabs();
  target.endWrite();
  F = nullptr;
  M = nullptr;
}

size_t live_rects(View view, Rect* out, size_t capacity) {
  if (!out || capacity == 0) return 0;
  size_t n = 0;
  auto add = [&](const Rect& r) { if (n < capacity) out[n++] = r; };
  add(L::kContext);
  switch (view) {
    case View::next: add(L::kNextHero); add(L::kNextList); add(L::kTimeline); break;
    case View::passes: add(L::kPassList); break;
    case View::track: add(L::kPolarCard); add({L::kTrackBig.x, L::kTrackBig.y, L::kTrackBig.w, 480}); break;
    case View::receive: add(L::kRxScope); add(L::kRxPanel); break;
    case View::map: add(L::kMapCard); add(L::kMapInfo); break;
    case View::data: add(L::kElements); add(L::kLog); break;
    default: break;
  }
  return n;
}

}  // namespace orcsdr::satellite_dashboard

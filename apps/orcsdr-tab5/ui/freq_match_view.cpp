#include "freq_match_view.hpp"

#include <cstdio>
#include <cstring>

namespace orcsdr::freq_match_view {
namespace {

constexpr uint16_t kBack = 0x0021, kEdge = 0x07FF, kName = 0xFFFF, kDetail = 0xBDF7, kGood = 0x07E0,
                   kWarn = 0xFD20, kRule = 0x4228;

// One line, cut to the width with "..".
void line(lgfx::LovyanGFX& gfx, const char* value, int x, int y, int w, uint16_t color, int size) {
  char text[128];
  std::snprintf(text, sizeof(text), "%s", value);
  gfx.setTextSize(size);
  gfx.setTextColor(color, kBack);
  size_t length = std::strlen(text);
  while (length > 2 && gfx.textWidth(text) > w) {
    text[--length] = '\0';
    text[length - 1] = text[length - 2] = '.';
  }
  gfx.drawString(text, x, y);
}

void box(lgfx::LovyanGFX& gfx, int x, int y, int w, int h) {
  gfx.setFont(nullptr);
  gfx.setTextDatum(textdatum_t::top_left);
  gfx.fillRoundRect(x, y, w, h, 12, kBack);
  gfx.drawRoundRect(x, y, w, h, 12, kEdge);
}

}  // namespace

void draw_searching(lgfx::LovyanGFX& gfx, int x, int y, int w, int h) {
  gfx.startWrite();
  box(gfx, x, y, w, h);
  line(gfx, "SEARCHING...", x + 24, y + 24, w - 48, kEdge, 3);
  gfx.endWrite();
}

void draw(lgfx::LovyanGFX& gfx, int x, int y, int w, int h, const freq_match::Report* report) {
  gfx.startWrite();
  box(gfx, x, y, w, h);
  const int left = x + 24, width = w - 48;
  if (!report) {
    line(gfx, "Not enough memory to search.", left, y + 24, width, kWarn, 3);
    line(gfx, "TAP TO CLOSE", left, y + h - 32, width, kEdge, 2);
    gfx.endWrite();
    return;
  }
  const bool good = report->confidence == freq_match::Confidence::confirmed ||
                    report->confidence == freq_match::Confidence::likely;
  line(gfx, report->title, left, y + 18, width, good ? kGood : kWarn, 3);
  line(gfx, report->summary, left, y + 54, width, kDetail, 2);
  gfx.drawFastHLine(left, y + 80, width, kRule);
  int row_y = y + 90;
  for (unsigned i = 0; i < report->row_count; ++i, row_y += 56) {
    line(gfx, report->rows[i].name, left, row_y, width, kName, 3);
    line(gfx, report->rows[i].detail, left, row_y + 30, width, kDetail, 2);
  }
  row_y = y + h - 106;
  for (unsigned i = 0; i < report->adjacent_count; ++i)
    line(gfx, report->adjacent[i], left, row_y + static_cast<int>(i) * 22, width, kRule + 0x4208, 2);
  line(gfx, report->searched, left, y + h - 58, width, kDetail, 2);
  line(gfx, "TAP TO CLOSE", left, y + h - 30, width, kEdge, 2);
  gfx.endWrite();
}

}  // namespace orcsdr::freq_match_view

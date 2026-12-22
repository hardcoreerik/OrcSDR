#include "compact_keyboard.hpp"

#include <cstring>

#ifndef ORCSDR_KEYBOARD_HOST_TEST
#include <M5Unified.h>
#endif

namespace orcsdr::compact_keyboard {

namespace {
const char* const kLayers[3][3] = {
    {"qwertyuiop", "asdfghjkl", "zxcvbnm"},
    {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"},
    {"1234567890", "@#$%&-_+=/", ".,:;!?'\"()"},
};
}  // namespace

char key_char(int layer, int row, int column) {
  if (layer < 0 || layer > 2 || row < 0 || row > 2 || column < 0) return 0;
  const char* keys = kLayers[layer][row];
  return column < static_cast<int>(strlen(keys)) ? keys[column] : 0;
}

#ifndef ORCSDR_KEYBOARD_HOST_TEST
namespace {

constexpr uint16_t kBg = 0x0062, kPanel = 0x08C5, kAccent = 0x7784, kDim = 0x2A4B, kMuted = 0x8D71;
constexpr int kKeyH = 56, kGap = 4, kRowsY = 108;

bool g_open = false, g_masked = true, g_show = false;
int g_layer = 0;   // 0 lower, 1 upper, 2 symbols
char g_title[48]{};
char g_text[kMaxText + 1]{};
size_t g_len = 0;

struct Key { int x, y, w, h; };

Key letter_key(int row, int col) {
  const int count = static_cast<int>(strlen(kLayers[g_layer][row]));
  const int w = (480 - 8 - (count - 1) * kGap) / count;
  const int total = count * w + (count - 1) * kGap;
  return {(480 - total) / 2 + col * (w + kGap), kRowsY + row * (kKeyH + kGap), w, kKeyH};
}

// Bottom two rows: [Shift][ 123 ][ Space ][ Del ] and [Cancel][ Show ][ Join ].
Key bottom_key(int row, int col) {
  const int y = kRowsY + (3 + row) * (kKeyH + kGap);
  if (row == 0) {
    static const int xs[] = {4, 100, 196, 392}, ws[] = {92, 92, 192, 84};
    return {xs[col], y, ws[col], kKeyH};
  }
  static const int xs[] = {4, 164, 324}, ws[] = {156, 156, 152};
  return {xs[col], y, ws[col], kKeyH};
}

bool inside(const Key& k, int x, int y) { return x >= k.x && x < k.x + k.w && y >= k.y && y < k.y + k.h; }

void draw_key(const Key& k, const char* label, uint16_t edge) {
  M5.Display.fillRoundRect(k.x, k.y, k.w, k.h, 8, kPanel);
  M5.Display.drawRoundRect(k.x, k.y, k.w, k.h, 8, edge);
  M5.Display.setFont(&fonts::DejaVu18);
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(middle_center);
  M5.Display.setTextColor(TFT_WHITE, kPanel);
  M5.Display.drawString(label, k.x + k.w / 2, k.y + k.h / 2);
  M5.Display.setFont(nullptr);
}

void draw_field() {
  M5.Display.fillRect(0, 44, 480, 56, kBg);
  M5.Display.drawRoundRect(4, 48, 472, 48, 8, kAccent);
  char shown[kMaxText + 2];
  size_t n = g_len;
  if (g_masked && !g_show) {
    memset(shown, '*', n);
  } else {
    memcpy(shown, g_text, n);
  }
  shown[n] = '\0';
  const char* tail = shown;
  if (n > 28) tail = shown + (n - 28);   // keep the newest characters visible
  M5.Display.setFont(&fonts::DejaVu18);
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(middle_left);
  M5.Display.setTextColor(TFT_WHITE, kBg);
  M5.Display.drawString(tail, 14, 72);
  M5.Display.setFont(nullptr);
}

const char* g_done_label = "Join";

int g_drawn_layer = -1;

void draw_keys() {
  if (g_drawn_layer != g_layer) {   // rows differ in length between layers: old key edges would show in the gaps
    g_drawn_layer = g_layer;
    M5.Display.fillRect(0, kRowsY, 480, 3 * (kKeyH + kGap), kBg);
  }
  for (int row = 0; row < 3; ++row) {
    const int count = static_cast<int>(strlen(kLayers[g_layer][row]));
    for (int col = 0; col < count; ++col) {
      char label[2] = {kLayers[g_layer][row][col], '\0'};
      draw_key(letter_key(row, col), label, kDim);
    }
  }
  draw_key(bottom_key(0, 0), g_layer == 1 ? "abc" : "ABC", g_layer == 1 ? kAccent : kDim);
  draw_key(bottom_key(0, 1), g_layer == 2 ? "abc" : "123", g_layer == 2 ? kAccent : kDim);
  draw_key(bottom_key(0, 2), "space", kDim);
  draw_key(bottom_key(0, 3), "Del", kDim);
  draw_key(bottom_key(1, 0), "Cancel", kDim);
  draw_key(bottom_key(1, 1), g_show ? "Hide" : "Show", g_show ? kAccent : kDim);
  draw_key(bottom_key(1, 2), g_done_label, kAccent);
}

}  // namespace

void open(const char* title, bool masked, const char* done_label) {
  g_done_label = done_label;
  g_open = true;
  g_masked = masked;
  g_show = false;
  g_layer = 0;
  g_len = 0;
  g_text[0] = '\0';
  strlcpy(g_title, title ? title : "", sizeof(g_title));
}

void close() { g_open = false; }
bool active() { return g_open; }
const char* text() { return g_text; }

void wipe() {
  memset(g_text, 0, sizeof(g_text));
  g_len = 0;
}

void draw() {
  if (!g_open) return;
  M5.Display.fillScreen(kBg);
  M5.Display.setFont(&fonts::DejaVu18);
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(middle_left);
  M5.Display.setTextColor(kMuted, kBg);
  M5.Display.drawString(g_title, 10, 24);
  M5.Display.setFont(nullptr);
  draw_field();
  draw_keys();
}

Result touch(int32_t x, int32_t y) {
  if (!g_open) return Result::none;
  for (int row = 0; row < 3; ++row) {
    const int count = static_cast<int>(strlen(kLayers[g_layer][row]));
    for (int col = 0; col < count; ++col) {
      if (!inside(letter_key(row, col), x, y)) continue;
      if (g_len < kMaxText) {
        g_text[g_len++] = kLayers[g_layer][row][col];
        g_text[g_len] = '\0';
        if (g_layer == 1) { g_layer = 0; draw_keys(); }   // one capital, then back to lower case
        draw_field();
      }
      return Result::handled;
    }
  }
  if (inside(bottom_key(0, 0), x, y)) { g_layer = g_layer == 1 ? 0 : 1; draw_keys(); return Result::handled; }
  if (inside(bottom_key(0, 1), x, y)) { g_layer = g_layer == 2 ? 0 : 2; draw_keys(); return Result::handled; }
  if (inside(bottom_key(0, 2), x, y)) {
    if (g_len < kMaxText) { g_text[g_len++] = ' '; g_text[g_len] = '\0'; draw_field(); }
    return Result::handled;
  }
  if (inside(bottom_key(0, 3), x, y)) {
    if (g_len > 0) { g_text[--g_len] = '\0'; draw_field(); }
    return Result::handled;
  }
  if (inside(bottom_key(1, 0), x, y)) { g_open = false; wipe(); return Result::cancel; }
  if (inside(bottom_key(1, 1), x, y)) { g_show = !g_show; draw_field(); draw_keys(); return Result::handled; }
  if (inside(bottom_key(1, 2), x, y)) { g_open = false; return Result::done; }
  return Result::none;
}
#endif

}  // namespace orcsdr::compact_keyboard

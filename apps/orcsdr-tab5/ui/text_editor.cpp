#include "text_editor.hpp"

#include <M5Unified.h>

#include <algorithm>
#include <cstring>

namespace orcsdr::text_editor {
namespace {
struct State {
  char title[32]{};
  char value[64]{};
  char accept[12]{};
  size_t maximum = 63;
  bool masked = false;
  bool reveal = false;
  bool shift = false;
  bool symbols = false;
  bool open = false;
} g;
uint64_t g_generation=0;

struct Box { int x, y, w, h; };
#if ORCSDR_COMPACT_UI
// 480x480 panel, below the 48 px header. The accept and cancel buttons stay clear of the keys.
constexpr int kPanelW = 480, kPanelH = 480, kTopY = 48;
constexpr int kLeft = 4, kWidth = 472;
constexpr int kTitleY = 64;
constexpr int kFieldY = 80, kFieldH = 44;
constexpr int kKeyY = 130, kKeyH = 52, kKeyPitch = 56, kKeyGap = 4;
constexpr int kFnY = 354, kFnH = 52;
constexpr int kActionY = 416, kActionH = 60, kActionW = 200;
constexpr Box kShift{kLeft, kFnY, 84, kFnH};
constexpr Box kSymbols{kLeft + 88, kFnY, 84, kFnH};
constexpr Box kSpace{kLeft + 176, kFnY, 120, kFnH};
constexpr Box kBack{kLeft + 300, kFnY, 84, kFnH};
constexpr Box kReveal{kLeft + 388, kFnY, 84, kFnH};
constexpr const char* kShiftOff = "Aa", *kShiftOn = "AA", *kSymbolsLabel = "#+=";
#else
// Full-width layout below the 72 px header: large keys and size-4 letters so
// the keyboard is usable with a fingertip on the 1280x720 panel.
constexpr int kPanelW = 1280, kPanelH = 720, kTopY = 72;
constexpr const char* kShiftOff = "SHIFT", *kShiftOn = "SHIFT ON", *kSymbolsLabel = "SYMBOLS";
constexpr int kLeft = 20, kWidth = 1240;
constexpr int kTitleY = 100;
constexpr int kFieldY = 124, kFieldH = 64;
constexpr int kKeyY = 202, kKeyH = 74, kKeyPitch = 82, kKeyGap = 8;
constexpr int kFnY = 534, kFnH = 66;
constexpr int kActionY = 614, kActionH = 80, kActionW = 320;

constexpr Box kShift{kLeft, kFnY, 190, kFnH};
constexpr Box kSymbols{kLeft + 205, kFnY, 210, kFnH};
constexpr Box kSpace{kLeft + 430, kFnY, 370, kFnH};
constexpr Box kBack{kLeft + 815, kFnY, 200, kFnH};
constexpr Box kReveal{kLeft + 1030, kFnY, 210, kFnH};
#endif
constexpr Box kCancel{kLeft, kActionY, kActionW, kActionH};
constexpr Box kAccept{kLeft + kWidth - kActionW, kActionY, kActionW, kActionH};

bool hit(int x, int y, int bx, int by, int bw, int bh) {
  return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

bool hit(int x, int y, const Box& b) { return hit(x, y, b.x, b.y, b.w, b.h); }

void button(const char* label, int x, int y, int w, int h, uint16_t color,
            uint8_t size = 3) {
  M5.Display.fillRoundRect(x, y, w, h, 8, 0x1082);
  M5.Display.drawRoundRect(x, y, w, h, 8, color);
  M5.Display.setTextDatum(middle_center);
  M5.Display.setTextColor(color == TFT_DARKGREY ? TFT_WHITE : color, 0x1082);
#if ORCSDR_COMPACT_UI
  M5.Display.setFont(size >= 4 ? &fonts::DejaVu24 : &fonts::DejaVu18);
  M5.Display.setTextSize(1);
  M5.Display.drawString(label, x + w / 2, y + h / 2);
  M5.Display.setFont(nullptr);
#else
  M5.Display.setTextSize(size);
  M5.Display.drawString(label, x + w / 2, y + h / 2);
#endif
}

void button(const char* label, const Box& b, uint16_t color) {
  button(label, b.x, b.y, b.w, b.h, color);
}

// Every row uses the ten-key width; shorter rows are centred like a real
// keyboard, and the 12-key symbol row shrinks to fit.
Box key_box(int row_index, int col, int count) {
  const int ten = (kWidth - 9 * kKeyGap) / 10;
  const int width = std::min(ten, (kWidth - (count - 1) * kKeyGap) / count);
  const int span = count * width + (count - 1) * kKeyGap;
  return {kLeft + (kWidth - span) / 2 + col * (width + kKeyGap),
          kKeyY + row_index * kKeyPitch, width, kKeyH};
}

const char* row(int index) {
  static constexpr const char* normal[] = {
      "1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
  static constexpr const char* shift[] = {
      "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
  static constexpr const char* symbols[] = {
      "!@#$%^&*()", "-_=+[]{}\\|", ";:'\",.<>?/`~", ""};
  return g.symbols ? symbols[index] : g.shift ? shift[index] : normal[index];
}

void draw_field() {
  char shown[64]{};
  if (g.masked && !g.reveal) memset(shown, '*', strlen(g.value));
  else strlcpy(shown, g.value, sizeof(shown));
  const char* tail = shown;
#if ORCSDR_COMPACT_UI
  M5.Display.setFont(&fonts::DejaVu18);   // a long value keeps its newest characters in view
  M5.Display.setTextSize(1);
  while (*tail && M5.Display.textWidth(tail) > kWidth - 20) ++tail;
  while ((static_cast<uint8_t>(*tail) & 0xC0) == 0x80) ++tail;
#endif
  button(tail[0] ? tail : " ", kLeft, kFieldY, kWidth, kFieldH, TFT_GREEN, 3);
}
}  // namespace

void begin(const char* title, const char* initial, size_t maximum_length,
           bool masked, const char* accept_label) {
  ++g_generation;
  g = {};
  strlcpy(g.title, title ? title : "EDIT TEXT", sizeof(g.title));
  strlcpy(g.value, initial ? initial : "", sizeof(g.value));
  strlcpy(g.accept, accept_label ? accept_label : "SAVE", sizeof(g.accept));
  g.maximum = std::min(maximum_length, sizeof(g.value) - 1);
  g.value[g.maximum] = '\0';
  g.masked = masked;
  g.open = true;
}

bool active() { return g.open; }
uint64_t generation() { return g_generation; }
const char* value() { return g.value; }
void close() { g.open = false; }

void draw() {
  if (!g.open) return;
  constexpr uint16_t bg = 0x0841, cyan = 0x04ff;
  M5.Display.setFont(nullptr);
  M5.Display.fillRect(0, kTopY, kPanelW, kPanelH - kTopY, bg);
  M5.Display.setTextDatum(middle_left);
  M5.Display.setTextColor(cyan, bg);
#if ORCSDR_COMPACT_UI
  M5.Display.clearScrollRect();
  M5.Display.setFont(&fonts::DejaVu18);
  M5.Display.setTextSize(1);
  M5.Display.drawString(g.title, kLeft + 6, kTitleY);
  M5.Display.setFont(nullptr);
#else
  M5.Display.setTextSize(3);
  M5.Display.drawString(g.title, kLeft, kTitleY);
#endif
  draw_field();
  for (int r = 0; r < 4; ++r) {
    const char* keys = row(r);
    const int count = static_cast<int>(strlen(keys));
    for (int col = 0; col < count; ++col) {
      char label[2] = {keys[col], '\0'};
      const Box b = key_box(r, col, count);
      button(label, b.x, b.y, b.w, b.h, TFT_DARKGREY, 4);
    }
  }
  button(g.shift ? kShiftOn : kShiftOff, kShift, TFT_DARKCYAN);
  button(g.symbols ? "ABC" : kSymbolsLabel, kSymbols, TFT_DARKCYAN);
  button("SPACE", kSpace, TFT_DARKGREY);
  button("BACK", kBack, TFT_DARKGREY);
  if (g.masked) button(g.reveal ? "HIDE" : "SHOW", kReveal, TFT_GREEN);
  button("CANCEL", kCancel, TFT_MAROON);
  button(g.accept, kAccept, TFT_DARKGREEN);
}

Result handle_touch(int x, int y) {
  if (!g.open) return Result::none;
  if (hit(x, y, kCancel)) { g.open = false; return Result::cancelled; }
  if (hit(x, y, kAccept)) { g.open = false; return Result::accepted; }
  if (hit(x, y, kShift)) { g.shift = !g.shift; g.symbols = false; draw(); return Result::changed; }
  if (hit(x, y, kSymbols)) { g.symbols = !g.symbols; draw(); return Result::changed; }
  size_t length = strlen(g.value);
  if (hit(x, y, kSpace)) {
    if (length < g.maximum) g.value[length++] = ' ', g.value[length] = '\0';
    draw_field(); return Result::changed;
  }
  if (hit(x, y, kBack)) {
    if (length) g.value[length - 1] = '\0';
    draw_field(); return Result::changed;
  }
  if (g.masked && hit(x, y, kReveal)) {
    g.reveal = !g.reveal; draw(); return Result::changed;
  }
  for (int r = 0; r < 4; ++r) {
    const char* keys = row(r);
    const int count = static_cast<int>(strlen(keys));
    for (int col = 0; col < count; ++col) {
      if (!hit(x, y, key_box(r, col, count))) continue;
      if (length < g.maximum) g.value[length] = keys[col], g.value[length + 1] = '\0';
      if (g.shift && !g.symbols) {   // one capital, then lower case again: the keys change
        g.shift = false;
        draw();
      } else {
        draw_field();
      }
      return Result::changed;
    }
  }
  return Result::none;
}

keyboard_input::EditAction handle_key(const keyboard_input::Key& key) {
  using keyboard_input::EditAction;
  if (!g.open) return EditAction::none;
  const EditAction action =
      keyboard_input::apply_edit(g.value, sizeof(g.value), g.maximum, key);
  if (action == EditAction::edited) {
    draw_field();
  } else if (action == EditAction::toggle_reveal) {
    if (!g.masked) return EditAction::none;
    g.reveal = !g.reveal;
    draw();
  }
  return action;
}

bool masked() { return g.open && g.masked; }
void accept_point(int* x, int* y) {
  if (x) *x = kAccept.x + kAccept.w / 2;
  if (y) *y = kAccept.y + kAccept.h / 2;
}
void cancel_point(int* x, int* y) {
  if (x) *x = kCancel.x + kCancel.w / 2;
  if (y) *y = kCancel.y + kCancel.h / 2;
}

bool self_check() {
  begin("NAME", "abc", 4, false, "SAVE");
  const bool ok = active() && strcmp(value(), "abc") == 0;
  close();
  // Layout: the symbol row fits the panel and rows do not overlap the function row.
  const Box last = key_box(2, 11, 12);
  return ok && !active() && last.x + last.w <= kLeft + kWidth &&
         key_box(3, 0, 7).y + kKeyH < kFnY && kFnY + kFnH < kActionY &&
         kActionY + kActionH <= kPanelH && kReveal.x + kReveal.w <= kLeft + kWidth;
}

}  // namespace orcsdr::text_editor

#pragma once
// CoreP4X (480x480) on-screen keyboard for short text such as a Wi-Fi password. Full screen while open; one tap per call.
#include <cstddef>
#include <cstdint>

namespace orcsdr::compact_keyboard {

enum class Result : uint8_t { none, handled, cancel, done };

constexpr size_t kMaxText = 63;

// `title` is shown above the field. `masked` hides the text until the Show key is pressed.
// `done_label` names the confirm key.
void open(const char* title, bool masked, const char* done_label = "Join");
void close();
bool active();
void draw();
Result touch(int32_t x, int32_t y);
const char* text();
void wipe();   // clears the typed text from memory

// Pure key layout, shared with the host test: the character a key produces, or 0 when (row, column) holds no character key.
char key_char(int layer, int row, int column);   // layer 0 lower, 1 upper, 2 symbols

}  // namespace orcsdr::compact_keyboard

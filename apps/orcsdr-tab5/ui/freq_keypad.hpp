#pragma once

#include <cstddef>
#include <cstdint>

// Shared direct-tuning numpad for the FM, AM and shortwave dashboards, so all
// three use the same large-key layout. The caller owns the entry buffer and
// validates the value on submit.
namespace orcsdr::freq_keypad {

enum class Result : uint8_t { none, changed, cancelled, submitted };

// Clears from clear_top down to the bottom of the panel and draws the keypad.
// title/hint/unit are copied.
void draw(int clear_top, uint16_t background, const char* title, const char* hint,
          const char* unit, const char* entry);
// Repaints just the entry using the unit and hint from the open keypad.
void show_entry(const char* entry);
// Replaces the title line alone, for example to say why a value was refused. The entry and the keys are untouched.
void show_title(const char* title, uint16_t color = 0x05FF);
// Digits, '.', and backspace edit entry in place (and repaint the field);
// CANCEL and TUNE are reported for the caller to act on.
Result handle_touch(int32_t x, int32_t y, char* entry, size_t entry_size);
// Centre of a key ('0'-'9', '.', '\b' for backspace) or of the action buttons, for callers that
// press them on the user's behalf (a physical keyboard). Returns false for an unknown key.
bool key_point(char key, int* x, int* y);
void cancel_point(int* x, int* y);
void tune_point(int* x, int* y);
bool self_check();

}  // namespace orcsdr::freq_keypad

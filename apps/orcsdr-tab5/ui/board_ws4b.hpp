#pragma once

#include <M5Unified.h>

// Waveshare ESP32-P4-WIFI6-Touch-LCD-4B: ST7703 720x720 DSI panel, GT911 touch, ES8311 codec.
// M5Unified does not know this board, so this file builds the display and audio itself.
// Compiled only for ORCSDR_BOARD=ws4b.
namespace orcsdr::board_ws4b {

// Replaces M5.begin(). The screens stay 480x480; the panel shows them at 1.5x.
void begin(const m5::M5Unified::config_t& config);

// The 480x480 RGB565 buffer M5.Display draws into. For code that writes pixels itself;
// call M5.Display.display(0, 0, 480, 480) afterwards to put them on the panel.
void* canvas_buffer();

}  // namespace orcsdr::board_ws4b

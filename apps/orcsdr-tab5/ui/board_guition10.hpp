#pragma once

#include <M5Unified.h>

// Guition JC8012P4A1 (10.1"): JD9365 800x1280 DSI panel, GSL3680 touch, ES8311 codec.
// M5Unified does not know this board, so this file builds the display and audio itself.
// Compiled only for ORCSDR_BOARD=guition10.
namespace orcsdr::board_guition10 {

// Replaces M5.begin(). Turned on its side the panel is 1280x800: the 1280x720 screens fill it from the top and leave
// an 80-pixel strip below.
void begin(const m5::M5Unified::config_t& config);

// For the AUDIO_CODEC serial command: one ES8311 register, and the level on the amplifier's enable pin.
uint8_t codec_register(uint8_t reg);
bool amplifier_enabled();

}  // namespace orcsdr::board_guition10

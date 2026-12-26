#pragma once

#include <M5Unified.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>

// Guition JC1060F570C (7"): ESP32-S31, JD9165 1024x600 RGB panel, GT911 touch, ES8389 codec.
// M5Unified knows neither the board nor the chip, so this file builds the display and audio itself.
// Compiled only for ORCSDR_BOARD=guition7.
namespace orcsdr::board_guition7 {

inline constexpr int kUiWidth = 1280, kUiHeight = 720;

// Replaces M5.begin(). M5GFX draws the same 1280x720 screens as on the Tab5 in a picture in PSRAM; each drawing
// transaction is then shown at 0.8x by a task of its own: 1024x576 pixels, with 12 black rows above and below.
void begin(const m5::M5Unified::config_t& config);

// For code that draws without M5GFX seeing it (rf_visualizer). Frame 0 is the picture M5GFX draws in; frame 1 is a
// spare of the same size, allocated on first use and freed by release_spare_frame(). nullptr when there is none.
void* frame_buffer(int index);
void release_spare_frame();
// Shows a whole frame soon after returning; later changes to it may show too.
bool present(const void* frame);
// Copies a finished byte-swapped 16-bit sprite to the screen, several times faster than M5GFX's pixel by pixel copy.
// false = nothing was drawn (another rotation, an odd width or a place partly off the screen); use M5GFX then.
// `background`: may return before the copy is done; call finish_push() before changing or freeing the pixels.
bool push_sprite(const void* pixels, int w, int h, int x, int y, bool background = false);
void finish_push();

// The microSD card, on its own four data lines; its supply has no switch.
bool mount_card(const char* path, const esp_vfs_fat_sdmmc_mount_config_t& options,
                decltype(sdmmc_host_t::check_buffer_alignment) buffer_aligned, sdmmc_card_t** card);

// For the AUDIO_CODEC serial command: one ES8389 register, and the level on the amplifiers' enable pin.
uint8_t codec_register(uint8_t reg);
bool amplifier_enabled();

}  // namespace orcsdr::board_guition7

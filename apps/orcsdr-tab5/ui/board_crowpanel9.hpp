#pragma once

#include <M5Unified.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>

// Elecrow CrowPanel Advanced 9.0" (V1.1/V1.2/V1.3): ESP32-P4NRW32 rev v1.3, EK79007 1024x600 MIPI-DSI panel,
// GT911 touch, NS4168 digital I2S amplifier, 1-bit SDMMC microSD, ESP32-C6-MINI-1 over SDIO.
// M5Unified does not know this board, so this file builds the display, touch, audio, and SD mount itself.
// Compiled only for ORCSDR_BOARD=crowpanel9.
namespace orcsdr::board_crowpanel9 {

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
// Copies a finished byte-swapped 16-bit sprite to the screen via PPA.
// false = nothing was drawn (another rotation, an odd width or a place partly off the screen); use M5GFX then.
// `background`: may return before the copy is done; call finish_push() before changing or freeing the pixels.
bool push_sprite(const void* pixels, int w, int h, int x, int y, bool background = false);
void finish_push();

// The microSD card on SDMMC Slot 0 in 1-bit mode (CLK 43, CMD 44, D0 39; GPIO40-42 belong to LCD/touch).
bool mount_card(const char* path, const esp_vfs_fat_sdmmc_mount_config_t& options,
                decltype(sdmmc_host_t::check_buffer_alignment) buffer_aligned, bool hosted_running,
                sdmmc_card_t** card);

// For the AUDIO_CODEC serial command: NS4168 has no I2C registers, only an active-low enable pin (GPIO30).
bool amplifier_enabled();

}  // namespace orcsdr::board_crowpanel9

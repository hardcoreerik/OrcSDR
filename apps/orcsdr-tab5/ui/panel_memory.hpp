#pragma once

#include <M5Unified.h>

#if ORCSDR_BOARD_GUITION7
#include "panel_memory_guition7.hpp"
#elif ORCSDR_BOARD_CROWPANEL9
#include "panel_memory_crowpanel9.hpp"
#else
#include <esp_lcd_panel_ops.h>
#include <lgfx/v1/platforms/esp32p4/Panel_DSI.hpp>

// For code that writes to the panel's framebuffer without going through M5GFX.
//
// On most boards the framebuffer is exactly the picture. A board whose panel is larger than the 1280x720 screens can
// show them in the middle: its panel config then has panel_width = the picture, memory_width = a whole framebuffer
// row, and offset_x = where the picture starts in each row (board_guition10.cpp).
namespace orcsdr::panel_memory {

struct Layout {
  int row_pixels = 0;  // framebuffer row length
  int offset_x = 0;    // first pixel of the picture in each row
};

inline Layout layout(const lgfx::Panel_DSI& panel) {
  const auto& config = panel.config();
  if (config.offset_x == 0) return {config.panel_width, 0};
  return {config.memory_width, config.offset_x};
}

// Points a sprite at the picture inside a framebuffer, so drawing in it cannot reach the unused border.
inline void attach(m5gfx::M5Canvas& canvas, void* frame_buffer, const lgfx::Panel_DSI& panel) {
  const auto& config = panel.config();
  const Layout l = layout(panel);
  canvas.setBuffer(static_cast<uint16_t*>(frame_buffer) + l.offset_x, config.panel_width, config.panel_height);
  // M5GFX has no public way to give a sprite a longer row than its width; member pointers reach the protected fields.
  struct Sprite : lgfx::LGFX_Sprite {
    static lgfx::Panel_Sprite& panel(lgfx::LGFX_Sprite& sprite) { return sprite.*(&Sprite::_panel_sprite); }
  };
  struct Row : lgfx::Panel_Sprite {
    static void set(lgfx::Panel_Sprite& sprite, int pixels) { sprite.*(&Row::_bitwidth) = pixels; }
  };
  if (l.row_pixels != config.panel_width) Row::set(Sprite::panel(canvas), l.row_pixels);
}

// Two whole frames that code can draw in and show in turn (rf_visualizer). M5GFX draws in frame 0.
inline constexpr bool kSecondFrameOnDemand = false;  // it is one of the panel's own framebuffers
inline void release_second_frame() {}
inline lgfx::Panel_DSI& dsi_panel() { return *static_cast<lgfx::Panel_DSI*>(M5.Display.getPanel()); }
inline void* frame(int index) { return dsi_panel().getFrameBuffer(index); }
inline size_t frame_bytes() {
  const auto& panel = dsi_panel();
  return static_cast<size_t>(layout(panel).row_pixels) * panel.config().panel_height * sizeof(uint16_t);
}
inline bool show_frame(void* frame_buffer) {
  auto& panel = dsi_panel();
  return panel.getPanelHandle() != nullptr &&
         esp_lcd_panel_draw_bitmap(panel.getPanelHandle(), 0, 0, layout(panel).row_pixels, panel.config().panel_height,
                                   frame_buffer) == ESP_OK;
}
inline void show_direct_drawing() {}  // the panel scans frame 0 out itself
inline void attach_frame(m5gfx::M5Canvas& canvas, void* frame_buffer) {
  attach(canvas, frame_buffer, dsi_panel());
  canvas.setRotation(M5.Display.getRotation());
}

}  // namespace orcsdr::panel_memory

#endif

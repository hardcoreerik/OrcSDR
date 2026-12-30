#pragma once

#include <M5Unified.h>

#include "board_crowpanel9.hpp"

// The CrowPanel 9" part of panel_memory.hpp: two whole 1280x720 frames in PSRAM scaled onto the 1024x600 DSI panel.
namespace orcsdr::panel_memory {

inline constexpr bool kSecondFrameOnDemand = true;
inline void release_second_frame() { board_crowpanel9::release_spare_frame(); }
inline void* frame(int index) { return board_crowpanel9::frame_buffer(index); }
inline size_t frame_bytes() {
  return static_cast<size_t>(board_crowpanel9::kUiWidth) * board_crowpanel9::kUiHeight * 2;
}
inline bool show_frame(void* frame_buffer) { return board_crowpanel9::present(frame_buffer); }
inline void show_direct_drawing() { (void)board_crowpanel9::present(board_crowpanel9::frame_buffer(0)); }
inline void attach_frame(m5gfx::M5Canvas& canvas, void* frame_buffer) {
  canvas.setBuffer(frame_buffer, board_crowpanel9::kUiWidth, board_crowpanel9::kUiHeight);
  canvas.setRotation(M5.Display.getRotation() == 3 ? 2 : 0);  // the frame is stored in landscape
}

}  // namespace orcsdr::panel_memory

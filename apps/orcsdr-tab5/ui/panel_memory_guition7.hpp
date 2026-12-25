#pragma once

#include <M5Unified.h>

#include "board_guition7.hpp"

// The Guition 7" part of panel_memory.hpp: two whole frames that code can draw in and show in turn.
namespace orcsdr::panel_memory {

// The frames are in PSRAM at the size of the screens; showing one scales it onto the panel (board_guition7.cpp).
// Frame 1 takes 1.8 MB of this board's 16 MB, so it exists only while something shows frames in turn.
inline constexpr bool kSecondFrameOnDemand = true;
inline void release_second_frame() { board_guition7::release_spare_frame(); }
inline void* frame(int index) { return board_guition7::frame_buffer(index); }
inline size_t frame_bytes() { return static_cast<size_t>(board_guition7::kUiWidth) * board_guition7::kUiHeight * 2; }
inline bool show_frame(void* frame_buffer) { return board_guition7::present(frame_buffer); }
// What was drawn straight into frame 0 is not on the panel until this.
inline void show_direct_drawing() { (void)board_guition7::present(board_guition7::frame_buffer(0)); }
inline void attach_frame(m5gfx::M5Canvas& canvas, void* frame_buffer) {
  canvas.setBuffer(frame_buffer, board_guition7::kUiWidth, board_guition7::kUiHeight);
  canvas.setRotation(M5.Display.getRotation() == 3 ? 2 : 0);  // the frame is stored in landscape
}

}  // namespace orcsdr::panel_memory

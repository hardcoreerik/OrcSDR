#pragma once
// Satellite dashboard interaction state: current tab, list scroll positions and selections, and the
// touch -> model-change logic. Pure C++ (no M5GFX) so every control is host-tested. The renderer
// (satellite_dashboard.cpp) reads this state and the model; it never decides behaviour.
#include <cstddef>
#include <cstdint>

#include "satellite_layout.hpp"
#include "satellite_model.hpp"

namespace orcsdr::satellite_ui {

enum class ActionKind : uint8_t {
  none,
  changed,           // a view, selection or preference changed: repaint (and persist settings)
  update_elements,   // DATA: fetch elements over Wi-Fi
  load_elements_sd,  // DATA: reload elements from the SD card
};

struct Action {
  ActionKind kind = ActionKind::none;
};

class Controller {
 public:
  void reset();
  View view() const { return view_; }
  void select_view(View view);
  uint32_t revision() const { return revision_; }

  // Touch in screen coordinates; taps in the shared header (y < 104) are not this dashboard's.
  Action touch(int32_t x, int32_t y, satellite::Model& model);

  size_t pass_offset() const { return pass_offset_; }
  size_t selected_pass() const { return selected_pass_; }   // index into the model's visible passes
  size_t catalog_offset() const { return catalog_offset_; }

  // Keeps scroll positions and the pass selection inside the model's current lists.
  void clamp(const satellite::Model& model);

 private:
  void bump() { ++revision_; }
  Action touch_next(int x, int y, satellite::Model& model);
  Action touch_passes(int x, int y, satellite::Model& model);
  Action touch_receive(int x, int y, satellite::Model& model);
  Action touch_data(int x, int y, satellite::Model& model);

  View view_ = View::next;
  uint32_t revision_ = 1;
  size_t pass_offset_ = 0;
  size_t selected_pass_ = 0;
  size_t catalog_offset_ = 0;
};

const char* view_label(View view);
bool ui_self_check();

}  // namespace orcsdr::satellite_ui

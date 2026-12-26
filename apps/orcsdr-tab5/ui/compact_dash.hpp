#pragma once

#include <cstddef>
#include <cstdint>

#include "dashboard_registry.hpp"

// CoreP4X 480x480 data dashboards. One generic page (header chip, three status lines, a scrolling list of
// two-line rows, two action buttons) that every data dashboard fills through a Provider. Providers only read
// state and publish text; the UI task owns the pixels (docs/UI_RENDERING_STANDARD.md). The page is a Page of
// compact_home, so the screen stays Home and the receiver keeps its normal ownership.
namespace orcsdr::compact_dash {

constexpr size_t kMaxRows = 24;

struct Row {
  char main[40]{};
  char sub[56]{};
  uint16_t color = 0xFFFF;  // main-line colour (rgb565)
};

struct View {
  char title[24]{};
  char chip[14]{};             // right-hand state chip ("LIVE", "IDLE", ...)
  uint16_t chip_color = 0x8D71;
  char stat[3][56]{};
  Row rows[kMaxRows]{};
  size_t row_count = 0;
  char empty_text[56]{};       // shown in the list while it has no rows
  char action[3][10]{};        // footer action labels ("" = no button)
};

struct Provider {
  dashboards::Id id = dashboards::Id::count;
  void (*fill)(View& view) = nullptr;    // called about twice a second while the page is open
  void (*action)(int index) = nullptr;   // footer action 0, 1 or 2
  void (*publish)(uint32_t now_ms) = nullptr;  // optional: refresh the model the view reads (main loop)
};

bool register_provider(const Provider& provider);
const Provider* provider_for(dashboards::Id id);

// Page lifecycle, driven by compact_home. open() returns false when the dashboard has no provider.
bool open(dashboards::Id id);
void close();
bool active();
dashboards::Id current();
void draw_full();                        // entry or structural change: whole page
void refresh(uint32_t now_ms);           // ~2 Hz: partial repaint of the regions whose text changed
// Footer/list touch. Returns true when the tap closes the page (Home button).
enum class TouchResult : uint8_t { none, handled, home };
TouchResult handle_target(int button_index, uint32_t now_ms);   // footer button 0..4
// A raw panel tap (for dashboards that own the screen themselves instead of living on the Home page).
TouchResult touch(int32_t x, int32_t y, uint32_t now_ms);
void service(uint32_t now_ms);           // main loop: provider publish hook

// Host-testable: clamp the scroll offset for a row count.
inline size_t clamp_scroll(size_t scroll, size_t row_count, size_t visible) {
  if (row_count <= visible) return 0;
  const size_t max_scroll = row_count - visible;
  return scroll > max_scroll ? max_scroll : scroll;
}

}  // namespace orcsdr::compact_dash

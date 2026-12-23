// Host test for the LoRa dashboard's 480x480 geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/lora_compact_layout_tests.cpp
#include "lora_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using namespace orcsdr::lora::layout;

static bool inside(const Rect& outer, const Rect& r) {
  return r.x >= outer.x && r.y >= outer.y && r.x + r.w <= outer.x + outer.w && r.y + r.h <= outer.y + outer.h;
}

// Things shown together: inside `area`, no overlaps, and targets at least 44 px both ways.
static void check(const char* page, const Rect& area, std::vector<Rect> targets, const std::vector<Rect>& regions) {
  for (const Rect& r : targets)
    if (r.w < orcsdr::cui::kMinTarget || r.h < orcsdr::cui::kMinTarget) {
      std::printf("%s: target %d,%d is %dx%d\n", page, r.x, r.y, r.w, r.h);
      assert(false);
    }
  targets.insert(targets.end(), regions.begin(), regions.end());
  for (size_t i = 0; i < targets.size(); ++i) {
    const Rect& a = targets[i];
    if (!inside(area, a)) {
      std::printf("%s: %d,%d %dx%d is outside its area\n", page, a.x, a.y, a.w, a.h);
      assert(false);
    }
    for (size_t j = i + 1; j < targets.size(); ++j)
      if (a.intersects(targets[j])) {
        std::printf("%s: %d,%d %dx%d overlaps %d,%d\n", page, a.x, a.y, a.w, a.h, targets[j].x, targets[j].y);
        assert(false);
      }
  }
}

int main() {
  const Rect content{0, orcsdr::cui::kHeaderH, 480, orcsdr::cui::kTabsY - orcsdr::cui::kHeaderH};
  std::vector<Rect> actions, status;
  for (int i = 0; i < kActionCount; ++i) {
    actions.push_back(action_rect(i));
    status.push_back(status_cell(i));
  }
  const auto with = [](std::vector<Rect> list, std::vector<Rect> more) {
    list.insert(list.end(), more.begin(), more.end());
    return list;
  };

  check("overview", content, with(actions, {recent_row(0), recent_row(1)}),
        with(status, {kTitleRow, kSignal, kCenter, kModem, kAxis, kPlot, kWaterfall, kRecentTitle}));
  check("overview.survey", content, actions,
        with(status, {kWaterfall, kRecentTitle, survey_row(0), survey_row(1), survey_row(2)}));

  std::vector<Rect> health = with(status, {kHealthPlot, kHealthWaterfall, kCounters, kRecentTitle});
  for (int i = 0; i < 6; ++i) health.push_back(metric_rect(i));
  check("health", content, with(actions, {recent_row(0), recent_row(1)}), health);

  std::vector<Rect> nodes = with(actions, {kNodeUp, kNodeDown});
  for (int i = 0; i < kNodeRows; ++i) nodes.push_back(node_row(i));
  check("nodes", content, nodes, with(status, {kListTitle, kListRange, kColumns, kNodeStrip}));
  assert(X < kHopsX && kHopsX + 38 <= kBatteryX && kBatteryX + 60 <= kAgeX && kAgeX < kSignalX && kSignalX + 60 <= X + W);
  check("node", content, actions, with(status, {kNodeCard}));
  std::vector<Rect> lines{kNodeName};
  for (int i = 0; i < kNodeLines; ++i) lines.push_back(node_line(i));
  check("node.lines", kNodeCard, {}, lines);

  std::vector<Rect> traffic = with(actions, {kTrafficUp, kTrafficDown});
  for (int i = 0; i < 5; ++i) traffic.push_back(traffic_row(i));
  check("traffic", content, traffic, with(status, {kListTitle, kListRange}));

  check("event", content, {kBack}, with(status, {kEventCard}));
  lines = {kEventText};
  for (int i = 0; i < kEventLines; ++i) lines.push_back(event_line(i));
  check("event.lines", kEventCard, {}, lines);

  std::vector<Rect> map = with(status, {kMap});
  for (int i = 0; i < kMapLines; ++i) map.push_back(map_line(i));
  check("map", content, actions, map);
  check("map.zoom", kMap, {kZoomIn, kZoomOut}, {});
  assert(kZoomOut.y + kZoomOut.h <= kMap.y + kMap.h - kMapCaptionH);

  assert(inside(content, kChannels));
  check("channels", kChannels, {kClose, picker_prev(0), picker_next(0), picker_prev(1), picker_next(1)},
        {kChannelsTitle, picker_value(0), picker_value(1), kChannelInfo});
  std::puts("lora_compact_layout_tests OK");
}

#pragma once
// CoreP4X (480x480) AIS dashboard: the same seven pages, readings and actions as the 1280x720 one (ais_dashboard.hpp),
// behind the same entry points ais_app drives. UI task only. The snapshot passed in must stay valid until leave().
#include "ais_dashboard.hpp"

namespace orcsdr::ais_ui_compact {
using ais_ui::Action;
using ais_ui::ActionKind;
using ais_ui::ReceiveState;
using ais_ui::Snapshot;
using ais_ui::View;
bool enter(const Snapshot& snapshot);
void update(const Snapshot& snapshot);
void leave();
bool active();
bool map_settled();
View view();
uint8_t protocol_type();
Action handle_touch(int32_t x, int32_t y);
}  // namespace orcsdr::ais_ui_compact

#pragma once

#include <M5Unified.h>

#include <cstdint>

// The battery reading every screen uses. Most boards have a gauge M5Unified can read. The Guition boards have only a
// voltage divider on an ADC pin, which M5Unified does not read. Any task may call these.
namespace orcsdr::battery_gauge {

// percent() is 0..100, or negative when the board cannot tell or no battery is connected.
#if ORCSDR_BOARD_GUITION10 || ORCSDR_BOARD_GUITION7
int32_t percent();
int32_t millivolts();
#elif ORCSDR_BOARD_WS4B || ORCSDR_BOARD_CROWPANEL9
// No battery gauge on this board; M5.Power reads 0.
inline int32_t percent() { return -1; }
inline int32_t millivolts() { return -1; }
#else
inline int32_t percent() { return M5.Power.getBatteryLevel(); }
inline int32_t millivolts() { return M5.Power.getBatteryVoltage(); }
#endif

}  // namespace orcsdr::battery_gauge

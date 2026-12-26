#pragma once

#include <cstdint>

// M5Stack CoreP4X board support: the pieces M5Unified 0.3.1 does not do
// (USB-C VBUS, SD detect, Ethernet) plus boot evidence logging.
// Compiled only for ORCSDR_BOARD=corep4x; Tab5 never links this file.
namespace orcsdr::board_corep4x {

struct Status {
  bool board_ok = false;       // M5.getBoard() == board_M5CoreP4X
  int detected_board = -1;     // raw m5::board_t value, for the log
  bool i2c_scanned = false;
  int imu_address = -1;        // 0x68 BMI270, 0x6A LSM6DS3TR-C, -1 unknown
  bool l3b_on = false;         // M5IOE1 IO12, re-asserted and read back
  bool sd_detected = false;    // M5IOE1 IO13 low = card inserted
  bool charging = false;       // M5IOE1 IO6 low (charger status line)
  bool usb_a_vbus = false;     // M5IOE1 IO2 latch (0.52 A MT9700 limit)
  bool usb_c_vbus = false;     // M5IOE1 IO4 latch (explicit BSP control)
  bool ethernet_started = false;
  bool ethernet_link = false;
  bool ethernet_ip_ready = false;
  char ethernet_ip[16]{};
};

// Call once, immediately after M5.begin(). Guards board identity, scans the
// internal I2C bus, drives USB-C VBUS on, records USB-A VBUS state, verifies
// L3B, reads SD detect + charge status, and starts Ethernet in the
// background (autoneg must not stall boot). Safe to call on wrong hardware:
// if the board is not a CoreP4X it logs loudly and touches no rails.
void begin_early();

const Status& status();
bool board_ok();
// Live re-reads (SD hot-insert, charge state can change after boot).
bool sd_card_detected();
bool charging();
// USB-A VBUS via the Power API ext_USB mapping (= IO2 on CoreP4X). This is
// the RTL-SDR host rail; the switch is current-limited to 0.52 A.
void set_usb_a_vbus(bool enable);
bool ethernet_connected();  // link up and DHCP address assigned
const char* ethernet_ip();

// One COREP4X_BOOT summary block for serial bring-up evidence. The caller
// passes the subsystems only main.cpp knows about.
void log_boot_summary(bool sd_mounted, bool wifi_station_ready,
                      bool wifi_connected, bool rtl_ready,
                      uint32_t speaker_sample_rate_hz, bool speaker_stereo);

}  // namespace orcsdr::board_corep4x

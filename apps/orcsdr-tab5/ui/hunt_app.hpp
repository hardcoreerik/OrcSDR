#pragma once
// Signal Hunter: the OrcSense collection game on the Tab5. Five pages (hunt board, hunt brief, live capture, Signal
// Dex, hunt log). It records raw IQ to the SD card (hunt_capture) and uploads nothing: there is no server yet, so no
// points, rank or team progress are shown. Card art comes from a pack on the card, never from the firmware
// (tools/build_signaldex_pack.py).
//
// The firmware supplies what only it can reach through Hooks and forwards open(), close(), tick(), draw(), touch()
// and, from the DSP task, offer_iq().
#include <cstddef>
#include <cstdint>

namespace orcsdr::hunt_app {

struct Hooks {
  void (*header_controls)() = nullptr;
  bool (*device_ready)() = nullptr;
  bool (*tune)(uint32_t center_hz, uint32_t sample_rate) = nullptr;
  void (*release)() = nullptr;               // give the receiver back as it was before the first tune()
  // True once the stream is running on this centre and rate with no retune or restart pending. tune() only
  // accepts a request; samples are recorded only after this has held for a moment. Also called from the DSP task for
  // every block of a recording, so it may only compare values.
  bool (*tuned)(uint32_t center_hz, uint32_t sample_rate) = nullptr;
  uint32_t (*lost_blocks)() = nullptr;       // running count of IQ blocks the receiver lost; any task
  bool (*sd_ready)() = nullptr;              // mounts the card if needed (UI task only)
  uint32_t (*utc_epoch)() = nullptr;         // 0 when the clock is not set
  int (*gain_tenth_db)() = nullptr;          // hunt_capture::kGainAuto when the tuner sets its own
  uint32_t (*airband_hz)() = nullptr;        // where the air voice hunt starts
  bool (*overlay_open)() = nullptr;
  void (*go_home)() = nullptr;
  void (*log)(const char* line) = nullptr;    // one serial line, no newline
};

void install(const Hooks& hooks);
void open();
void close();                        // stops and saves a recording, releases the receiver. No-op when not open.
void tick();
void draw(bool static_panel);
void touch(int32_t x, int32_t y);    // taps below the shared header
bool active();

bool capturing();                    // the DSP task hands every block to offer_iq() and does nothing else with it
void offer_iq(const uint8_t* cu8, size_t bytes, uint32_t sample_rate);

// Serial automation (serial_hunt).
bool show_page(const char* name, int hunt);   // board | brief | live | dex | log
bool step_frequency(int direction);           // the brief page's - and + buttons; false when refused
bool start_recording();
void stop_recording();
void describe(char* out, size_t size);
// RGB565, run-length encoded, base64 per row. Refused unless Signal Hunt owns the screen (other screens can show
// secrets, such as a revealed Wi-Fi password). Stops at the first line write_line() could not send.
void dump_screen(bool (*write_line)(const char* text));
}  // namespace orcsdr::hunt_app

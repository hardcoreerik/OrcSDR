#pragma once
// Satellite dashboard application glue: owns the PSRAM model, controller and canvases, the orbital-element
// download task and the Doppler retune hand-off. main.cpp supplies only what it alone can reach (header controls,
// receiver tuning, clock, location, SD files, Wi-Fi state, preferences) through Hooks and forwards open(), close(),
// tick(), draw(), touch() and the spectrum seam, exactly like acars_app.
#include <cstddef>
#include <cstdint>

namespace orcsdr::satellite_app {

struct Store {
  uint8_t (*get_u8)(const char* key, uint8_t fallback) = nullptr;
  void (*put_u8)(const char* key, uint8_t value) = nullptr;
  uint32_t (*get_u32)(const char* key, uint32_t fallback) = nullptr;
  void (*put_u32)(const char* key, uint32_t value) = nullptr;
};

struct Hooks {
  void (*header_controls)() = nullptr;          // brand + shared battery / home / mute / settings controls
  bool (*overlay_open)() = nullptr;             // the shared volume tray is drawn over the content
  bool (*receiver_ready)() = nullptr;           // an RTL-SDR is attached and usable
  // Tune the general receiver (NFM listening on the browse band) to frequency_hz. A request: true if accepted.
  bool (*tune)(uint32_t frequency_hz) = nullptr;
  void (*release)() = nullptr;                  // stop owning the receiver's tuning
  uint32_t (*tuned_center)() = nullptr;         // the centre frequency the stream is at now
  bool (*utc_now)(uint32_t* epoch) = nullptr;   // false while the wall clock is not valid
  int32_t (*utc_offset_minutes)() = nullptr;
  bool (*location)(double* latitude_deg, double* longitude_deg) = nullptr;
  bool (*sd_available)() = nullptr;
  // Whole-file SD access under /orcsdr/satellite/. read returns bytes read (0 = missing / error).
  size_t (*read_file)(const char* path, char* out, size_t capacity) = nullptr;
  bool (*write_file)(const char* path, const char* data, size_t length) = nullptr;
  bool (*wifi_connected)() = nullptr;
  uint32_t (*now_ms)() = nullptr;
  Store store;
};

void install(const Hooks& hooks);   // call before open(); safe to repeat
void open();                        // screen opened: model, preferences, elements from SD, first draw
void close();                       // left for any reason; stops listening and releases the receiver
void tick();                        // main loop: clock, predictions, Doppler, element download, repaint
void draw(bool static_panel);       // screen refresh requested by the ScreenController
void touch(int32_t x, int32_t y);   // taps below the shared header
bool active();

// RF spectrum for the RECEIVE tab (main.cpp's shared scope computes it; called from the UI task).
bool wants_spectrum();
void feed_spectrum(const float* levels_db, size_t bins, uint32_t rate_sps);

// One diagnostic line for the serial console.
void describe(char* out, size_t size);

}  // namespace orcsdr::satellite_app

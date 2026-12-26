#include "board_ws4b.hpp"

#include <algorithm>
#include <cstring>

#include <driver/gpio.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <lgfx/v1/platforms/esp32/Light_PWM.hpp>
#include <lgfx/v1/platforms/esp32p4/Bus_DSI.hpp>
#include <lgfx/v1/platforms/esp32p4/Panel_DSI.hpp>
#include <lgfx/v1/touch/Touch_GT911.hpp>

#include "scale_1x5.hpp"

namespace orcsdr::board_ws4b {
namespace {

constexpr char kTag[] = "board_ws4b";

// Pins: Waveshare BSP esp32_p4_wifi6_touch_lcd_4b 3.0.2 and the board schematic.
constexpr gpio_num_t kI2cSda = GPIO_NUM_7;
constexpr gpio_num_t kI2cScl = GPIO_NUM_8;
constexpr gpio_num_t kI2sMclk = GPIO_NUM_13;
constexpr gpio_num_t kI2sBclk = GPIO_NUM_12;
constexpr gpio_num_t kI2sWs = GPIO_NUM_10;
constexpr gpio_num_t kI2sDout = GPIO_NUM_9;
constexpr gpio_num_t kAmpEnable = GPIO_NUM_53;
constexpr int kLcdReset = 27;
constexpr int kBacklight = 26;  // PWM, active low
constexpr int kTouchReset = 23;
constexpr int kI2cPort = I2C_NUM_1;
constexpr uint8_t kCodecAddr = 0x18;  // ES8311

constexpr int kPanelSide = 720;
constexpr int kUiSide = 480;
// Any value M5GFX does not assign: it makes M5.begin() skip pin probing, which
// would drive other boards' pins (GPIO45 and 54 are wired to other things here).
constexpr auto kBoardId = static_cast<m5gfx::board_t>(127);

class Ws4bPanel : public lgfx::Panel_DSI {
 public:
  bool init(bool use_reset) override {
    if (!Panel_DSI::init(use_reset)) return false;
    // The DPI panel is up at 720x720. From here M5GFX sees a 480x480 panel backed by ui_.
    physical_ = static_cast<uint16_t*>(_frame_buffers[0]);
    constexpr size_t bytes = kUiSide * kUiSide * sizeof(uint16_t);
    ui_ = static_cast<uint16_t*>(heap_caps_aligned_calloc(128, 1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (physical_ == nullptr || ui_ == nullptr) return false;
    for (int y = 0; y < kUiSide; ++y) _lines_buffer[y] = reinterpret_cast<uint8_t*>(ui_ + y * kUiSide);
    _cfg.panel_width = _cfg.memory_width = kUiSide;
    _cfg.panel_height = _cfg.memory_height = kUiSide;
    _config_detail.buffer = ui_;
    _config_detail.buffer_length = bytes;
    setRotation(getRotation());
    touchCalibrate();  // GT911 reports 0..719; map it onto 0..479
    return true;
  }

  // Called by M5GFX at the end of each drawing transaction: scale what changed onto the panel.
  void display(uint_fast16_t x, uint_fast16_t y, uint_fast16_t w, uint_fast16_t h) override {
    if (physical_ == nullptr) return;
    if (w > 0 && h > 0) {
      const uint_fast8_t r = _internal_rotation;
      if (r) {
        if ((1u << r) & 0b10010110) y = _height - (y + h);
        if (r & 2) x = _width - (x + w);
        if (r & 1) {
          std::swap(x, y);
          std::swap(w, h);
        }
      }
      _range_mod.left = std::min<int_fast16_t>(_range_mod.left, x);
      _range_mod.right = std::max<int_fast16_t>(_range_mod.right, x + w - 1);
      _range_mod.top = std::min<int_fast16_t>(_range_mod.top, y);
      _range_mod.bottom = std::max<int_fast16_t>(_range_mod.bottom, y + h - 1);
    }
    if (_range_mod.empty()) return;
    const int rows_y = scale_1x5::upscale(ui_, kUiSide, kUiSide, physical_, kPanelSide, _range_mod.left,
                                          _range_mod.top, _range_mod.right, _range_mod.bottom);
    const int top = (_range_mod.top & ~1) / 2 * 3;
    (void)esp_cache_msync(physical_ + top * kPanelSide, static_cast<size_t>(rows_y) * kPanelSide * sizeof(uint16_t),
                          ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    _range_mod.top = _range_mod.left = INT16_MAX;
    _range_mod.right = _range_mod.bottom = 0;
  }

  void* ui_buffer() const { return ui_; }

 protected:
  const uint8_t* getInitParams(size_t list) const override;
  size_t getInitDelay(size_t list) const override {
    return list == 1 ? 250 : list == 2 ? 50 : 0;
  }

 private:
  uint16_t* physical_ = nullptr;
  uint16_t* ui_ = nullptr;
};

#include "st7703_ws4b_init.inc"

const uint8_t* Ws4bPanel::getInitParams(size_t list) const {
  return list == 0 ? kSt7703Setup : list == 1 ? kSt7703SleepOut : list == 2 ? kSt7703DisplayOn : nullptr;
}

lgfx::Bus_DSI g_bus;
Ws4bPanel g_panel;
lgfx::Light_PWM g_light;
lgfx::Touch_GT911 g_touch;

// M5GFX and M5Unified keep these protected. Member pointers reach them without
// changing either library.
struct BoardAccess : lgfx::LGFX_Device {
  static void set(lgfx::LGFX_Device& device, m5gfx::board_t board) { device.*(&BoardAccess::_board) = board; }
};
struct SpeakerAccess : m5::Speaker_Class {
  static void set(m5::Speaker_Class& speaker, bool (*callback)(void*, bool)) {
    (speaker.*(&SpeakerAccess::setCallback))(nullptr, callback);
  }
};

bool speaker_enabled(void*, bool enabled) {
  // ES8311 as I2S slave, MCLK = 256 x sample rate. Same codec and table as the CoreP4X.
  static constexpr uint8_t kRegisters[][2] = {
      {0x0D, 0xFA}, {0x44, 0x08}, {0x44, 0x08}, {0x01, 0x30}, {0x02, 0x00}, {0x03, 0x10}, {0x16, 0x24},
      {0x04, 0x10}, {0x05, 0x00}, {0x0B, 0x00}, {0x0C, 0x00}, {0x10, 0x1F}, {0x11, 0x7F}, {0x00, 0x80},
      {0x01, 0x3F}, {0x06, 0x03}, {0x13, 0x10}, {0x1B, 0x0A}, {0x1C, 0x6A}, {0x44, 0x58}, {0x09, 0x00},
      {0x17, 0xBF}, {0x0E, 0x02}, {0x12, 0x00}, {0x14, 0x1A}, {0x0D, 0x01}, {0x15, 0x40}, {0x37, 0x08},
      {0x45, 0x00}, {0x07, 0x00}, {0x08, 0xFF}, {0x32, 0xBF}};
  gpio_set_level(kAmpEnable, 0);
  if (!enabled) return true;
  for (const auto& reg : kRegisters) {
    bool written = false;
    for (int attempt = 0; attempt < 4 && !written; ++attempt)
      written = M5.In_I2C.writeRegister8(kCodecAddr, reg[0], reg[1], 100000);
    if (!written) ESP_LOGW(kTag, "ES8311 register 0x%02x not acknowledged", reg[0]);
  }
  gpio_set_level(kAmpEnable, 1);
  return true;
}

bool start_display() {
  auto bus = g_bus.config();
  bus.lane_num = 2;
  bus.lane_mbps = 480;
  bus.ldo_chan_id = 3;
  bus.ldo_voltage_mv = 2500;
  g_bus.config(bus);

  auto panel = g_panel.config();
  panel.panel_width = panel.memory_width = kPanelSide;
  panel.panel_height = panel.memory_height = kPanelSide;
  panel.pin_rst = kLcdReset;
  panel.rgb_order = true;
  g_panel.config(panel);

  auto timing = g_panel.config_detail();
  timing.dpi_freq_mhz = 38;
  timing.hsync_back_porch = 50;
  timing.hsync_pulse_width = 20;
  timing.hsync_front_porch = 50;
  timing.vsync_back_porch = 20;
  timing.vsync_pulse_width = 4;
  timing.vsync_front_porch = 20;
  g_panel.config_detail(timing);
  g_panel.setBus(&g_bus);

  auto light = g_light.config();
  light.pin_bl = kBacklight;
  light.invert = true;
  light.freq = 5000;
  light.pwm_channel = 7;
  g_light.config(light);
  g_panel.setLight(&g_light);

  auto touch = g_touch.config();
  touch.i2c_port = kI2cPort;
  touch.pin_sda = kI2cSda;
  touch.pin_scl = kI2cScl;
  touch.pin_rst = kTouchReset;
  touch.pin_int = -1;  // not wired to a GPIO
  touch.freq = 400000;
  touch.x_min = touch.y_min = 0;
  touch.x_max = touch.y_max = kPanelSide - 1;
  g_touch.config(touch);
  g_panel.setTouch(&g_touch);

  return M5.Display.init(&g_panel);
}

void configure_speaker() {
  gpio_config_t amp = {};
  amp.pin_bit_mask = 1ULL << kAmpEnable;
  amp.mode = GPIO_MODE_OUTPUT;
  (void)gpio_config(&amp);
  gpio_set_level(kAmpEnable, 0);

  auto speaker = M5.Speaker.config();
  speaker.pin_mck = kI2sMclk;
  speaker.pin_bck = kI2sBclk;
  speaker.pin_ws = kI2sWs;
  speaker.pin_data_out = kI2sDout;
  speaker.i2s_port = I2S_NUM_0;
  speaker.sample_rate = 24000;
  speaker.magnification = 4;
  M5.Speaker.config(speaker);
  SpeakerAccess::set(M5.Speaker, speaker_enabled);
}

}  // namespace

void begin(const m5::M5Unified::config_t& config) {
  const bool display_ok = start_display();
  // Set even when the display failed: probing other boards' pins would not fix it.
  BoardAccess::set(M5.Display, kBoardId);
  M5.begin(config);
  (void)M5.In_I2C.begin(static_cast<i2c_port_t>(kI2cPort), kI2cSda, kI2cScl);
  configure_speaker();
  ESP_LOGI(kTag, "display %s %ldx%ld, codec %s, touch controller %s", display_ok ? "ready" : "FAILED",
           static_cast<long>(M5.Display.width()), static_cast<long>(M5.Display.height()),
           M5.In_I2C.scanID(kCodecAddr) ? "found" : "missing",
           M5.In_I2C.scanID(g_touch.config().i2c_addr) ? "found" : "missing");
}

void* canvas_buffer() { return g_panel.ui_buffer(); }

}  // namespace orcsdr::board_ws4b

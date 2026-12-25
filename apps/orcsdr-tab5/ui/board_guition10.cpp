#include "board_guition10.hpp"

#include <driver/gpio.h>
#include <esp_log.h>
#include <lgfx/v1/platforms/esp32/Light_PWM.hpp>
#include <lgfx/v1/platforms/esp32p4/Bus_DSI.hpp>
#include <lgfx/v1/platforms/esp32p4/Panel_DSI.hpp>

#include "touch_gsl3680.hpp"

#if ORCSDR_GSL3680_FIRMWARE
extern const uint8_t gsl3680_fw_start[] asm("_binary_gsl3680_fw_bin_start");
extern const uint8_t gsl3680_fw_end[] asm("_binary_gsl3680_fw_bin_end");
#endif

namespace orcsdr::board_guition10 {
namespace {

constexpr char kTag[] = "board_guition10";

// Pins and timing: Guition board support package guition/guition_boards 0.3.0 (jc8012p4a1).
constexpr gpio_num_t kI2cSda = GPIO_NUM_7;
constexpr gpio_num_t kI2cScl = GPIO_NUM_8;
constexpr gpio_num_t kI2sMclk = GPIO_NUM_13;
constexpr gpio_num_t kI2sBclk = GPIO_NUM_12;
constexpr gpio_num_t kI2sWs = GPIO_NUM_10;
constexpr gpio_num_t kI2sDout = GPIO_NUM_9;
constexpr gpio_num_t kAmpEnable = GPIO_NUM_20;  // active high
constexpr int kLcdReset = 27;
constexpr int kBacklight = 23;
constexpr int kTouchReset = 22;
constexpr int kI2cPort = I2C_NUM_1;
constexpr uint8_t kCodecAddr = 0x18;  // ES8311

constexpr int kPanelWidth = 800;
constexpr int kPanelHeight = 1280;
// The screens are 1280x720. Turned on its side the panel has 800 rows, so 40 stay black above and below the picture.
constexpr int kPictureWidth = 720;
constexpr int kPictureOffset = (kPanelWidth - kPictureWidth) / 2;
// Any value M5GFX does not assign: it makes M5.begin() skip pin probing, which
// would drive other boards' pins (several are wired to other things here).
constexpr auto kBoardId = static_cast<m5gfx::board_t>(126);

#include "jd9365_guition10_init.inc"

class Guition10Panel : public lgfx::Panel_DSI {
 public:
  bool init(bool use_reset) override {
    if (!Panel_DSI::init(use_reset)) return false;
    // The hardware keeps scanning out all 800 pixels per row. From here on M5GFX draws in the middle 720 only.
    // panel_memory.hpp tells code that writes to the framebuffer directly.
    for (int y = 0; y < kPanelHeight; ++y) _lines_buffer[y] += kPictureOffset * sizeof(uint16_t);
    _cfg.memory_width = kPanelWidth;
    _cfg.panel_width = kPictureWidth;
    _cfg.offset_x = kPictureOffset;
    return true;
  }

 protected:
  const uint8_t* getInitParams(size_t list) const override {
    return list == 0 ? kJd9365Setup : list == 1 ? kJd9365SleepOut : list == 2 ? kJd9365DisplayOn : nullptr;
  }
  size_t getInitDelay(size_t list) const override { return list == 1 ? 120 : list == 2 ? 20 : 0; }
};

lgfx::Bus_DSI g_bus;
Guition10Panel g_panel;
lgfx::Light_PWM g_light;
TouchGsl3680 g_touch;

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
  // ES8311 as I2S slave, MCLK = 256 x sample rate, as the factory firmware runs it.
  // 0x31 clears mute: the codec keeps its registers while the ESP32 restarts, and the factory firmware leaves it muted.
  static constexpr uint8_t kRegisters[][2] = {
      {0x0D, 0xFA}, {0x44, 0x08}, {0x44, 0x08}, {0x01, 0x30}, {0x02, 0x00}, {0x03, 0x10}, {0x16, 0x24},
      {0x04, 0x10}, {0x05, 0x00}, {0x0B, 0x00}, {0x0C, 0x00}, {0x10, 0x1F}, {0x11, 0x7F}, {0x00, 0x80},
      {0x01, 0x3F}, {0x06, 0x03}, {0x13, 0x10}, {0x1B, 0x0A}, {0x1C, 0x6A}, {0x44, 0x58}, {0x09, 0x00},
      {0x17, 0xBF}, {0x0E, 0x02}, {0x12, 0x00}, {0x14, 0x1A}, {0x0D, 0x01}, {0x15, 0x40}, {0x37, 0x08},
      {0x45, 0x00}, {0x07, 0x00}, {0x08, 0xFF}, {0x31, 0x00}, {0x32, 0xBF}};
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
  bus.lane_mbps = 1500;
  bus.ldo_chan_id = 3;
  bus.ldo_voltage_mv = 2500;
  g_bus.config(bus);

  auto panel = g_panel.config();
  panel.panel_width = panel.memory_width = kPanelWidth;
  panel.panel_height = panel.memory_height = kPanelHeight;
  panel.pin_rst = kLcdReset;
  panel.rgb_order = true;
  g_panel.config(panel);

  auto timing = g_panel.config_detail();
  timing.dpi_freq_mhz = 70;
  timing.hsync_back_porch = 20;
  timing.hsync_pulse_width = 20;
  timing.hsync_front_porch = 40;
  timing.vsync_back_porch = 4;
  timing.vsync_pulse_width = 10;
  timing.vsync_front_porch = 30;
  g_panel.config_detail(timing);
  g_panel.setBus(&g_bus);

  auto light = g_light.config();
  light.pin_bl = kBacklight;
  light.invert = false;
  light.freq = 5000;
  light.pwm_channel = 7;
  g_light.config(light);
  g_panel.setLight(&g_light);

#if ORCSDR_GSL3680_FIRMWARE
  g_touch.set_firmware(gsl3680_fw_start, static_cast<size_t>(gsl3680_fw_end - gsl3680_fw_start));
#endif
  auto touch = g_touch.config();
  touch.i2c_port = kI2cPort;
  touch.pin_sda = kI2cSda;
  touch.pin_scl = kI2cScl;
  touch.i2c_addr = TouchGsl3680::kI2cAddress;
  touch.pin_rst = kTouchReset;
  touch.pin_int = -1;  // GPIO21; polled instead
  touch.freq = 400000;
  // The controller's own units: X at the picture's edges, running right to left, and Y at the panel's.
  constexpr int kTouchLeft = 893, kTouchRight = 2;  // X at the panel's edges
  touch.x_min = kTouchLeft - (kTouchLeft - kTouchRight) * kPictureOffset / (kPanelWidth - 1);
  touch.x_max = kTouchRight + (kTouchLeft - kTouchRight) * kPictureOffset / (kPanelWidth - 1);
  touch.y_min = 0;
  touch.y_max = 1657;
  g_touch.config(touch);
  g_panel.setTouch(&g_touch);

  const bool ok = M5.Display.init(&g_panel);
  g_panel.touchCalibrate();  // for the picture width set in init()
  return ok;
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

// What answers on the board's I2C bus: the published documents do not say whether a clock chip or battery gauge is fitted.
void log_i2c_devices() {
  bool found[120] = {};
  M5.In_I2C.scanID(found);
  char list[96] = {};
  size_t used = 0;
  for (int address = 8; address < 120 && used + 4 < sizeof(list); ++address)
    if (found[address]) used += static_cast<size_t>(snprintf(list + used, sizeof(list) - used, " %02x", address));
  ESP_LOGI(kTag, "I2C devices:%s", used ? list : " none");
}

}  // namespace

uint8_t codec_register(uint8_t reg) { return M5.In_I2C.readRegister8(kCodecAddr, reg, 100000); }

bool amplifier_enabled() {
  (void)gpio_input_enable(kAmpEnable);  // read the pin itself, not the value last written
  return gpio_get_level(kAmpEnable) != 0;
}

void begin(const m5::M5Unified::config_t& config) {
  const bool display_ok = start_display();
  // Set even when the display failed: probing other boards' pins would not fix it.
  BoardAccess::set(M5.Display, kBoardId);
  M5.begin(config);
  (void)M5.In_I2C.begin(static_cast<i2c_port_t>(kI2cPort), kI2cSda, kI2cScl);
  configure_speaker();
  ESP_LOGI(kTag, "display %s %ldx%ld, codec %s, touch %s", display_ok ? "ready" : "FAILED",
           static_cast<long>(M5.Display.width()), static_cast<long>(M5.Display.height()),
           M5.In_I2C.scanID(kCodecAddr) ? "found" : "missing", g_touch.ready() ? "ready" : "off");
  log_i2c_devices();
}

}  // namespace orcsdr::board_guition10

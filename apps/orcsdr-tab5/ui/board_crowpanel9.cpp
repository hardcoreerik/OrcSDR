#include "board_crowpanel9.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>

#include <driver/gpio.h>
#include <driver/ppa.h>
#include <driver/sdmmc_default_configs.h>
#include <driver/sdmmc_host.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_lcd_mipi_dsi.h>
#include <esp_lcd_panel_commands.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_ldo_regulator.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lgfx/v1/panel/Panel_FrameBufferBase.hpp>
#include <lgfx/v1/platforms/esp32/Light_PWM.hpp>
#include <lgfx/v1/touch/Touch_GT911.hpp>

#include "scale_4x5.hpp"

namespace orcsdr::board_crowpanel9 {
namespace {

constexpr char kTag[] = "board_crowpanel9";

// Pins and timing: Elecrow CrowPanel Advanced 9.0" V1.2 schematic and verified ESP-IDF examples.
constexpr gpio_num_t kI2cSda = GPIO_NUM_45;
constexpr gpio_num_t kI2cScl = GPIO_NUM_46;
constexpr int kTouchReset = 40;
constexpr int kTouchInt = 42;
constexpr int kI2cPort = I2C_NUM_0;

constexpr int kBacklight = 31;  // LEDC PWM, 30 kHz, active high
constexpr gpio_num_t kI2sWs = GPIO_NUM_21;
constexpr gpio_num_t kI2sBclk = GPIO_NUM_22;
constexpr gpio_num_t kI2sDout = GPIO_NUM_23;
constexpr gpio_num_t kAmpEnable = GPIO_NUM_30;  // P-MOSFET Q10 gate: LOW = amplifier ON, HIGH = OFF

constexpr int kPanelWidth = 1024;
constexpr int kPanelHeight = 600;
constexpr int kPictureHeight = kUiHeight / 5 * 4;
constexpr int kPictureTop = (kPanelHeight - kPictureHeight) / 2;
static_assert(kUiWidth / 5 * 4 == kPanelWidth && kPictureTop == 12);
constexpr size_t kUiBytes = static_cast<size_t>(kUiWidth) * kUiHeight * sizeof(uint16_t);

// Any value M5GFX does not assign: makes M5.begin() skip pin probing, which would drive other boards' pins.
constexpr auto kBoardId = static_cast<m5gfx::board_t>(124);

esp_ldo_channel_handle_t g_ldo3 = nullptr;  // 2.5 V -> VDD_MIPI_DPHY
esp_ldo_channel_handle_t g_ldo4 = nullptr;  // 3.3 V -> VDDPST_5 (GPIO39-48: SD card, GT911 touch, LCD_RESET)

uint16_t* alloc_frame() {
  return static_cast<uint16_t*>(heap_caps_aligned_calloc(128, 1, kUiBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

bool acquire_board_ldos() {
  if (g_ldo3 == nullptr) {
    esp_ldo_channel_config_t ldo3_cfg = {};
    ldo3_cfg.chan_id = 3;
    ldo3_cfg.voltage_mv = 2500;
    const esp_err_t err = esp_ldo_acquire_channel(&ldo3_cfg, &g_ldo3);
    if (err != ESP_OK) {
      ESP_LOGE(kTag, "LDO3 (2.5V MIPI PHY) failed: %s", esp_err_to_name(err));
      return false;
    }
  }
  if (g_ldo4 == nullptr) {
    esp_ldo_channel_config_t ldo4_cfg = {};
    ldo4_cfg.chan_id = 4;
    ldo4_cfg.voltage_mv = 3300;
    const esp_err_t err = esp_ldo_acquire_channel(&ldo4_cfg, &g_ldo4);
    if (err != ESP_OK) {
      ESP_LOGE(kTag, "LDO4 (3.3V VDDPST_5) failed: %s", esp_err_to_name(err));
      return false;
    }
  }
  return true;
}

// One copy at a time from a sprite into the 1280x720 frame via the P4's PPA engine.
class FrameCopier {
 public:
  using Changed = void (*)(int left, int top, int right, int bottom);
  explicit FrameCopier(Changed changed) : changed_(changed) {}

  bool begin() {
    done_ = xSemaphoreCreateBinary();
    lock_ = xSemaphoreCreateMutex();
    ppa_client_config_t config = {};
    config.oper_type = PPA_OPERATION_SRM;
    config.max_pending_trans_num = 1;
    config.data_burst_length = PPA_DATA_BURST_LENGTH_128;
    if (done_ == nullptr || lock_ == nullptr || ppa_register_client(&config, &client_) != ESP_OK) client_ = nullptr;
    ppa_event_callbacks_t callbacks = {};
    callbacks.on_trans_done = copied;
    if (client_ != nullptr && ppa_client_register_event_callbacks(client_, &callbacks) != ESP_OK) client_ = nullptr;
    return client_ != nullptr;
  }

  bool start(const void* pixels, int w, int h, uint16_t* frame, int x, int y, TaskHandle_t screen) {
    if (client_ == nullptr) return false;
    rows_ = frame + y * kUiWidth;
    bytes_ = static_cast<size_t>(h) * kUiWidth * sizeof(uint16_t);
    (void)esp_cache_msync(rows_, bytes_, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    ppa_srm_oper_config_t op = {};
    op.in.buffer = pixels;
    op.in.pic_w = op.in.block_w = w;
    op.in.pic_h = op.in.block_h = h;
    op.in.srm_cm = op.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    op.out.buffer = frame;
    op.out.buffer_size = kUiBytes;
    op.out.pic_w = kUiWidth;
    op.out.pic_h = kUiHeight;
    op.out.block_offset_x = x;
    op.out.block_offset_y = y;
    op.scale_x = op.scale_y = 1.0f;
    op.byte_swap = true;  // M5GFX sprites are byte-swapped; the frame is native RGB565
    op.mode = PPA_TRANS_MODE_NON_BLOCKING;
    op.user_data = this;
    left_ = x, top_ = y, right_ = x + w - 1, bottom_ = y + h - 1;
    screen_ = screen;
    copying_.store(true, std::memory_order_release);
    if (ppa_do_scale_rotate_mirror(client_, &op) == ESP_OK) return true;
    copying_.store(false, std::memory_order_release);
    return false;
  }

  void finish() { wait(portMAX_DELAY); }
  void finish_if_done() { wait(0); }

 private:
  static bool copied(ppa_client_handle_t, ppa_event_data_t*, void* self) {
    auto* const copier = static_cast<FrameCopier*>(self);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(copier->done_, &woken);
    if (copier->screen_ != nullptr) vTaskNotifyGiveFromISR(copier->screen_, &woken);
    return woken == pdTRUE;
  }

  void wait(TickType_t ticks) {
    if (!copying_.load(std::memory_order_acquire)) return;
    if (xSemaphoreTake(lock_, ticks) != pdTRUE) return;
    if (copying_.load(std::memory_order_acquire) && xSemaphoreTake(done_, ticks) == pdTRUE) {
      (void)esp_cache_msync(rows_, bytes_, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
      changed_(left_, top_, right_, bottom_);
      copying_.store(false, std::memory_order_release);
    }
    xSemaphoreGive(lock_);
  }

  const Changed changed_;
  ppa_client_handle_t client_ = nullptr;
  SemaphoreHandle_t done_ = nullptr, lock_ = nullptr;
  TaskHandle_t screen_ = nullptr;
  std::atomic<bool> copying_{false};
  uint16_t* rows_ = nullptr;
  size_t bytes_ = 0;
  int left_ = 0, top_ = 0, right_ = 0, bottom_ = 0;
};

void frame_changed(int left, int top, int right, int bottom);

class CrowPanel9Panel : public lgfx::Panel_FrameBufferBase {
 public:
  bool init(bool use_reset) override {
    if (!start_dsi_panel()) return false;
    frames_[0] = alloc_frame();
    if (frames_[0] == nullptr) return false;
    if (!copier_.begin()) ESP_LOGW(kTag, "no picture copier: the CPU copies instead");
    for (int y = 0; y < kUiHeight; ++y) rows_[y] = reinterpret_cast<uint8_t*>(frames_[0] + y * kUiWidth);
    _lines_buffer = rows_;
    _cfg.panel_width = _cfg.memory_width = kUiWidth;
    _cfg.panel_height = _cfg.memory_height = kUiHeight;
    // The screens use rotations 1 and 3 for landscape. The picture is stored in landscape, so 1 is its natural order.
    _cfg.offset_rotation = 3;
    _cfg.readable = true;
    _write_depth = _read_depth = lgfx::color_depth_t::rgb565_nonswapped;
    reading_ = xSemaphoreCreateMutex();
    if (reading_ == nullptr) return false;
    return Panel_FrameBufferBase::init(use_reset);
  }

  lgfx::color_depth_t setColorDepth(lgfx::color_depth_t) override { return _write_depth; }

  void beginTransaction() override {
    copier_.finish();
    Panel_FrameBufferBase::beginTransaction();
  }

  bool copy(const void* pixels, int w, int h, int x, int y, bool background) {
    copier_.finish();
    if (!copier_.start(pixels, w, h, frames_[0], x, y, task_)) return false;
    if (!background) copier_.finish();
    return true;
  }
  void finish_copy() { copier_.finish(); }

  void display(uint_fast16_t x, uint_fast16_t y, uint_fast16_t w, uint_fast16_t h) override {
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
    changed(frames_[0], _range_mod.left, _range_mod.top, _range_mod.right, _range_mod.bottom);
    _range_mod.top = _range_mod.left = INT16_MAX;
    _range_mod.right = _range_mod.bottom = 0;
  }

  void changed(const uint16_t* frame, int left, int top, int right, int bottom) {
    left = std::max(left, 0);
    right = std::min(right, kUiWidth - 1);
    const int first = std::max(top, 0) / 5, last = std::min(bottom, kUiHeight - 1) / 5;
    if (left > right || first > last) return;
    portENTER_CRITICAL(&lock_);
    source_ = frame;
    for (int band = first; band <= last; ++band) {
      bands_[band].left = std::min<int16_t>(bands_[band].left, left);
      bands_[band].right = std::max<int16_t>(bands_[band].right, right);
    }
    portEXIT_CRITICAL(&lock_);
    if (task_ != nullptr) xTaskNotifyGive(task_);
  }

  bool start_task() {
    // Core 1, below DSP (priority 6) so drawing on Core 0 never stalls waiting for the 0.8x downscale.
    return xTaskCreatePinnedToCore([](void* panel) { static_cast<CrowPanel9Panel*>(panel)->run(); }, "screen", 3072,
                                   this, 3, &task_, 1) == pdPASS;
  }

  uint16_t* frame(int index) {
    if (index < 0 || index > 1) return nullptr;
    if (frames_[index] == nullptr) frames_[index] = alloc_frame();
    return frames_[index];
  }

  void release_spare() {
    if (frames_[1] == nullptr) return;
    (void)xSemaphoreTake(reading_, portMAX_DELAY);
    portENTER_CRITICAL(&lock_);
    if (source_ == frames_[1]) source_ = frames_[0];
    portEXIT_CRITICAL(&lock_);
    heap_caps_free(frames_[1]);
    frames_[1] = nullptr;
    xSemaphoreGive(reading_);
  }

  bool present(const uint16_t* frame) {
    if (frame == nullptr) return false;
    copier_.finish();
    // Hold reading_ while switching source_ so any in-flight worker scan of the
    // previously presented buffer finishes before the caller can swap back and
    // redraw it. When single-buffered (no spare frame), scale synchronously so
    // direct writes into frame 0 cannot race with the worker.
    (void)xSemaphoreTake(reading_, portMAX_DELAY);
    portENTER_CRITICAL(&lock_);
    source_ = frame;
    for (int band = 0; band < kBands; ++band) {
      bands_[band].left = 0;
      bands_[band].right = kUiWidth - 1;
    }
    portEXIT_CRITICAL(&lock_);
    if (frames_[1] == nullptr) {
      show_changes();
      xSemaphoreGive(reading_);
      return true;
    }
    xSemaphoreGive(reading_);
    if (task_ != nullptr) xTaskNotifyGive(task_);
    return true;
  }

 private:
  FrameCopier copier_{frame_changed};
  SemaphoreHandle_t reading_ = nullptr;
  struct Span {
    int16_t left = INT16_MAX, right = -1;
  };
  static constexpr int kBands = kUiHeight / 5;
  static constexpr TickType_t kPanelRefresh = pdMS_TO_TICKS(25);

  [[noreturn]] void run() {
    for (;;) {
      (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      const TickType_t started = xTaskGetTickCount();
      copier_.finish_if_done();
      (void)xSemaphoreTake(reading_, portMAX_DELAY);
      show_changes();
      xSemaphoreGive(reading_);
      const TickType_t took = xTaskGetTickCount() - started;
      vTaskDelay(took < kPanelRefresh ? std::max<TickType_t>(kPanelRefresh - took, 5) : 5);
    }
  }

  void show_changes() {
    portENTER_CRITICAL(&lock_);
    const uint16_t* const frame = source_;
    for (int band = 0; band < kBands; ++band) {
      showing_[band] = bands_[band];
      bands_[band] = {};
    }
    portEXIT_CRITICAL(&lock_);
    if (frame == nullptr || scanout_ == nullptr) return;
    uint16_t* const picture = scanout_ + kPictureTop * kPanelWidth;
    for (int band = 0; band < kBands;) {
      if (showing_[band].left > showing_[band].right) {
        ++band;
        continue;
      }
      const int first = band;
      for (; band < kBands && showing_[band].left <= showing_[band].right; ++band)
        (void)scale_4x5::downscale(frame, kUiWidth, kUiHeight, picture, kPanelWidth, showing_[band].left, band * 5,
                                   showing_[band].right, band * 5 + 4);
      (void)esp_cache_msync(picture + first * 4 * kPanelWidth,
                            static_cast<size_t>(band - first) * 4 * kPanelWidth * sizeof(uint16_t),
                            ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    }
  }

  bool start_dsi_panel() {
    if (!acquire_board_ldos()) return false;

    esp_lcd_dsi_bus_config_t bus_config = {};
    bus_config.bus_id = 0;
    bus_config.num_data_lanes = 2;
    bus_config.phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT;
    bus_config.lane_bit_rate_mbps = 900;
    esp_err_t err = esp_lcd_new_dsi_bus(&bus_config, &dsi_bus_);
    if (err != ESP_OK) {
      ESP_LOGE(kTag, "DSI bus failed: %s", esp_err_to_name(err));
      return false;
    }

    esp_lcd_dbi_io_config_t dbi_config = {};
    dbi_config.virtual_channel = 0;
    dbi_config.lcd_cmd_bits = 8;
    dbi_config.lcd_param_bits = 8;
    err = esp_lcd_new_panel_io_dbi(dsi_bus_, &dbi_config, &dbi_io_);
    if (err != ESP_OK) {
      ESP_LOGE(kTag, "DBI IO failed: %s", esp_err_to_name(err));
      return false;
    }

    esp_lcd_dpi_panel_config_t dpi_config = {};
    dpi_config.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT;
    dpi_config.dpi_clock_freq_mhz = 51;
    dpi_config.virtual_channel = 0;
    dpi_config.in_color_format = LCD_COLOR_FMT_RGB565;
    dpi_config.num_fbs = 1;
    dpi_config.video_timing.h_size = kPanelWidth;
    dpi_config.video_timing.v_size = kPanelHeight;
    dpi_config.video_timing.hsync_back_porch = 160;
    dpi_config.video_timing.hsync_pulse_width = 70;
    dpi_config.video_timing.hsync_front_porch = 160;
    dpi_config.video_timing.vsync_back_porch = 23;
    dpi_config.video_timing.vsync_pulse_width = 10;
    dpi_config.video_timing.vsync_front_porch = 12;

    err = esp_lcd_new_panel_dpi(dsi_bus_, &dpi_config, &dpi_panel_);
    if (err != ESP_OK) {
      ESP_LOGE(kTag, "DPI panel failed: %s", esp_err_to_name(err));
      return false;
    }

    // EK79007 software reset and init sequence (matches Elecrow V1.2 esp_lcd_ek79007 1.0.2).
    if ((err = esp_lcd_panel_io_tx_param(dbi_io_, LCD_CMD_SWRESET, nullptr, 0)) != ESP_OK) {
      ESP_LOGE(kTag, "EK79007 SWRESET failed: %s", esp_err_to_name(err));
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(20));

    static constexpr uint8_t kEk79007Regs[][2] = {
        {0xB2, 0x10},  // 2-lane DSI
        {0x80, 0x8B},
        {0x81, 0x78},
        {0x82, 0x84},
        {0x83, 0x88},
        {0x84, 0xA8},
        {0x85, 0xE3},
        {0x86, 0x88},
    };
    for (const auto& reg : kEk79007Regs) {
      if ((err = esp_lcd_panel_io_tx_param(dbi_io_, reg[0], &reg[1], 1)) != ESP_OK) {
        ESP_LOGE(kTag, "EK79007 cmd 0x%02x failed: %s", reg[0], esp_err_to_name(err));
        return false;
      }
    }
    if ((err = esp_lcd_panel_io_tx_param(dbi_io_, LCD_CMD_SLPOUT, nullptr, 0)) != ESP_OK) {
      ESP_LOGE(kTag, "EK79007 SLPOUT failed: %s", esp_err_to_name(err));
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(120));

    void* memory = nullptr;
    err = esp_lcd_dpi_panel_get_frame_buffer(dpi_panel_, 1, &memory);
    if (err == ESP_OK && memory != nullptr) {
      const size_t scan_bytes = static_cast<size_t>(kPanelWidth) * kPanelHeight * sizeof(uint16_t);
      std::memset(memory, 0, scan_bytes);
      (void)esp_cache_msync(memory, scan_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    }
    if (err == ESP_OK) err = esp_lcd_panel_init(dpi_panel_);
    if (err != ESP_OK || memory == nullptr) {
      ESP_LOGE(kTag, "DPI panel init failed: %s", esp_err_to_name(err));
      return false;
    }
    scanout_ = static_cast<uint16_t*>(memory);
    return true;
  }

  esp_lcd_dsi_bus_handle_t dsi_bus_ = nullptr;
  esp_lcd_panel_io_handle_t dbi_io_ = nullptr;
  esp_lcd_panel_handle_t dpi_panel_ = nullptr;
  uint16_t* scanout_ = nullptr;  // 1024x600 MIPI-DSI framebuffer
  uint16_t* frames_[2] = {};     // 1280x720 virtual UI frames
  uint8_t* rows_[kUiHeight] = {};
  portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
  const uint16_t* source_ = nullptr;
  Span bands_[kBands], showing_[kBands];
  TaskHandle_t task_ = nullptr;
};

CrowPanel9Panel g_panel;

void frame_changed(int left, int top, int right, int bottom) {
  g_panel.changed(static_cast<const uint16_t*>(g_panel.frame(0)), left, top, right, bottom);
}

lgfx::Light_PWM g_light;
lgfx::Touch_GT911 g_touch;

// M5GFX and M5Unified keep these protected. Member pointers reach them without modifying either library.
struct BoardAccess : lgfx::LGFX_Device {
  static void set(lgfx::LGFX_Device& device, m5gfx::board_t board) { device.*(&BoardAccess::_board) = board; }
};
struct SpeakerAccess : m5::Speaker_Class {
  static void set(m5::Speaker_Class& speaker, bool (*callback)(void*, bool)) {
    (speaker.*(&SpeakerAccess::setCallback))(nullptr, callback);
  }
};

// NS4168 digital I2S amplifier has no I2C control; GPIO30 drives P-MOSFET Q10 (LOW = ON, HIGH = OFF).
bool speaker_enabled(void*, bool enabled) {
  gpio_set_level(kAmpEnable, enabled ? 0 : 1);
  return true;
}

bool start_display() {
  if (!acquire_board_ldos()) return false;

  auto light = g_light.config();
  light.pin_bl = kBacklight;
  light.invert = false;
  light.freq = 30000;
  light.pwm_channel = 7;
  g_light.config(light);
  g_panel.setLight(&g_light);

  // Strap GT911 to 0x5D (INT low during RST rising edge), then release INT and let M5GFX poll.
  // Passing pin_int to Touch_GT911 makes M5GFX skip I2C reads unless INT is low at the exact poll instant,
  // which drops taps because GT911's INT is a brief pulse on this panel.
  gpio_config_t tp_strap = {};
  tp_strap.pin_bit_mask = (1ULL << kTouchReset) | (1ULL << kTouchInt);
  tp_strap.mode = GPIO_MODE_OUTPUT;
  (void)gpio_config(&tp_strap);
  gpio_set_level(static_cast<gpio_num_t>(kTouchInt), 0);
  gpio_set_level(static_cast<gpio_num_t>(kTouchReset), 0);
  vTaskDelay(pdMS_TO_TICKS(10));
  gpio_set_level(static_cast<gpio_num_t>(kTouchReset), 1);
  vTaskDelay(pdMS_TO_TICKS(60));
  gpio_set_direction(static_cast<gpio_num_t>(kTouchInt), GPIO_MODE_INPUT);

  auto touch = g_touch.config();
  touch.i2c_port = kI2cPort;
  touch.pin_sda = kI2cSda;
  touch.pin_scl = kI2cScl;
  touch.pin_rst = -1;  // already strapped above; do not reset again without INT low
  touch.pin_int = -1;  // polled over I2C (matches board_guition7 / board_ws4b)
  touch.i2c_addr = 0x5D;
  touch.freq = 400000;
  // GT911 reports 1024x600 panel pixels; map the active 1024x576 picture window onto the 1280x720 UI.
  touch.x_min = 0;
  touch.x_max = kPanelWidth - 1;
  touch.y_min = kPictureTop;
  touch.y_max = kPictureTop + kPictureHeight - 1;
  g_touch.config(touch);
  g_panel.setTouch(&g_touch);

  const bool ok = M5.Display.init(&g_panel) && g_panel.start_task();
  g_panel.touchCalibrate();
  return ok;
}

void configure_speaker() {
  gpio_config_t amp = {};
  amp.pin_bit_mask = 1ULL << kAmpEnable;
  amp.mode = GPIO_MODE_INPUT_OUTPUT;  // readable for amplifier_enabled()
  (void)gpio_config(&amp);
  gpio_set_level(kAmpEnable, 1);  // active-low: keep off until playback begins

  auto speaker = M5.Speaker.config();
  speaker.pin_mck = -1;
  speaker.pin_bck = kI2sBclk;
  speaker.pin_ws = kI2sWs;
  speaker.pin_data_out = kI2sDout;
  speaker.i2s_port = I2S_NUM_0;
  speaker.sample_rate = 48000;
  speaker.magnification = 4;
  M5.Speaker.config(speaker);
  SpeakerAccess::set(M5.Speaker, speaker_enabled);
}

void log_i2c_devices() {
  bool found[120] = {};
  M5.In_I2C.scanID(found);
  char list[96] = {};
  size_t used = 0;
  for (int address = 8; address < 120 && used + 4 < sizeof(list); ++address)
    if (found[address]) used += static_cast<size_t>(snprintf(list + used, sizeof(list) - used, " %02x", address));
  ESP_LOGI(kTag, "I2C devices:%s", used ? list : " none");
}

esp_err_t sdmmc_host_init_already_running() { return ESP_OK; }
esp_err_t sdmmc_host_deinit_already_running() { return ESP_OK; }

}  // namespace

bool mount_card(const char* path, const esp_vfs_fat_sdmmc_mount_config_t& options,
                decltype(sdmmc_host_t::check_buffer_alignment) buffer_aligned, bool hosted_running,
                sdmmc_card_t** card) {
  // LDO4 (VDDPST_5) is already held at 3.3 V by board_crowpanel9; do not let SD unmount power-cycle touch I2C.
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.check_buffer_alignment = buffer_aligned;
  host.slot = SDMMC_HOST_SLOT_0;
  host.max_freq_khz = 10000;
  if (hosted_running) {
    host.init = &sdmmc_host_init_already_running;
    host.deinit = &sdmmc_host_deinit_already_running;
  }
  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = 1;  // 1-bit only: GPIO40-42 are GT911 RST, LCD RESET, and GT911 INT.
  slot.clk = GPIO_NUM_43;
  slot.cmd = GPIO_NUM_44;
  slot.d0 = GPIO_NUM_39;
  slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
  const esp_err_t err = esp_vfs_fat_sdmmc_mount(path, &host, &slot, &options, card);
  if (err == ESP_OK) sdmmc_card_print_info(stdout, *card);
  else ESP_LOGE(kTag, "SD card: %s", esp_err_to_name(err));
  return err == ESP_OK;
}

bool amplifier_enabled() { return gpio_get_level(kAmpEnable) == 0; }

void* frame_buffer(int index) {
  g_panel.finish_copy();
  return g_panel.frame(index);
}
void release_spare_frame() { g_panel.release_spare(); }

bool push_sprite(const void* pixels, int w, int h, int x, int y, bool background) {
  uint16_t* const frame = g_panel.frame(0);
  if (pixels == nullptr || frame == nullptr || M5.Display.getRotation() != 1 || w <= 0 || h <= 0 || (w & 1) != 0 ||
      x < 0 || y < 0 || x + w > kUiWidth || y + h > kUiHeight || (reinterpret_cast<uintptr_t>(pixels) & 3) != 0)
    return false;
  if (w * h >= 16'384 && g_panel.copy(pixels, w, h, x, y, background && M5.Display.getStartCount() == 0)) return true;
  g_panel.finish_copy();
  using Pair [[gnu::may_alias]] = uint32_t;
  const Pair* from = static_cast<const Pair*>(pixels);
  for (int row = 0; row < h; ++row) {
    uint16_t* to = frame + (y + row) * kUiWidth + x;
    for (const uint16_t* const end = to + w; to != end; to += 2) {
      const uint32_t pair = *from++;
      const uint32_t native = ((pair & 0x00FF00FFu) << 8) | ((pair >> 8) & 0x00FF00FFu);
      to[0] = static_cast<uint16_t>(native);
      to[1] = static_cast<uint16_t>(native >> 16);
    }
  }
  g_panel.changed(frame, x, y, x + w - 1, y + h - 1);
  return true;
}

void finish_push() { g_panel.finish_copy(); }

bool present(const void* frame) {
  return g_panel.present(static_cast<const uint16_t*>(frame));
}

void begin(const m5::M5Unified::config_t& config) {
  const bool display_ok = start_display();
  BoardAccess::set(M5.Display, kBoardId);
  M5.begin(config);
  (void)M5.In_I2C.begin(static_cast<i2c_port_t>(kI2cPort), kI2cSda, kI2cScl);
  configure_speaker();
  ESP_LOGI(kTag, "display %s %ldx%ld, amp NS4168(GPIO30), touch controller %s", display_ok ? "ready" : "FAILED",
           static_cast<long>(M5.Display.width()), static_cast<long>(M5.Display.height()),
           M5.In_I2C.scanID(0x5D) || M5.In_I2C.scanID(0x14) ? "found" : "missing");
  log_i2c_devices();
}

}  // namespace orcsdr::board_crowpanel9

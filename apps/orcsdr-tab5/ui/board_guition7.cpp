#include "board_guition7.hpp"

#include <algorithm>
#include <atomic>
#include <iterator>

#include <driver/gpio.h>
#include <driver/i2s_std.h>
#include <driver/ppa.h>
#include <driver/sdmmc_default_configs.h>
#include <driver/sdmmc_host.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <hal/axi_dma_ll.h>
#include <hal/axi_icm_ll.h>
#include <hal/gdma_channel.h>
#include <hal/lcd_ll.h>
#include <hal/usb_dwc_hal.h>
#include <soc/spi_mem_s_struct.h>
#include <esp_log.h>
#include <esp_rom_sys.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lgfx/v1/panel/Panel_FrameBufferBase.hpp>
#include <lgfx/v1/platforms/esp32/Light_PWM.hpp>
#include <lgfx/v1/touch/Touch_GT911.hpp>

#include "scale_4x5.hpp"

namespace orcsdr::board_guition7 {
namespace {

constexpr char kTag[] = "board_guition7";

// Pins and timing: Guition board support package guition/guition_boards 0.3.0 (jc1060f570c) and the board schematic.
constexpr gpio_num_t kI2cSda = GPIO_NUM_2;
constexpr gpio_num_t kI2cScl = GPIO_NUM_3;
constexpr gpio_num_t kI2sBclk = GPIO_NUM_54;
constexpr gpio_num_t kI2sWs = GPIO_NUM_47;
constexpr gpio_num_t kI2sDout = GPIO_NUM_56;
constexpr gpio_num_t kAmpEnable = GPIO_NUM_42;  // both NS4150 amplifiers, active high
constexpr int kBacklight = 52;
constexpr int kI2cPort = I2C_NUM_0;
constexpr uint8_t kCodecAddr = 0x10;  // ES8389
constexpr uint32_t kTopBusPriority = 15;  // of 0..15; every bus user starts at 0

constexpr int kPanelWidth = 1024;
constexpr int kPanelHeight = 600;
constexpr int kPictureHeight = kUiHeight / 5 * 4;
constexpr int kPictureTop = (kPanelHeight - kPictureHeight) / 2;
static_assert(kUiWidth / 5 * 4 == kPanelWidth && kPictureTop == 12);
constexpr size_t kUiBytes = static_cast<size_t>(kUiWidth) * kUiHeight * sizeof(uint16_t);
// Any value M5GFX does not assign: it makes M5.begin() skip pin probing, which
// would drive other boards' pins (several are wired to other things here).
constexpr auto kBoardId = static_cast<m5gfx::board_t>(125);

uint16_t* alloc_frame() {
  return static_cast<uint16_t*>(heap_caps_aligned_calloc(128, 1, kUiBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

// One copy at a time from a sprite into the frame, by the PPA. The CPU caches must not hold older pixels of the frame
// afterwards, so whoever sees the end of the copy first (the drawing task or the screen task) drops them.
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

  // Only the drawing task may call this, after finish().
  bool start(const void* pixels, int w, int h, uint16_t* frame, int x, int y, TaskHandle_t screen) {
    if (client_ == nullptr) return false;
    rows_ = frame + y * kUiWidth;
    bytes_ = static_cast<size_t>(h) * kUiWidth * sizeof(uint16_t);
    // The PPA driver drops the cached rows: what was drawn beside the picture has to reach the memory first.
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
    op.byte_swap = true;  // sprites are byte-swapped, the frame is not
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

class Guition7Panel : public lgfx::Panel_FrameBufferBase {
 public:
  bool init(bool use_reset) override {
    if (!start_scanout()) return false;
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

  // Called by M5GFX before it draws or reads anything: never while a picture is still being copied into the frame.
  void beginTransaction() override {
    copier_.finish();
    Panel_FrameBufferBase::beginTransaction();
  }

  // Copies a picture into the frame with the PPA, which takes about half the CPU's time. `background`: returns at once; the pixels must
  // then stay as they are until finish_copy().
  bool copy(const void* pixels, int w, int h, int x, int y, bool background) {
    copier_.finish();
    if (!copier_.start(pixels, w, h, frames_[0], x, y, task_)) return false;
    if (!background) copier_.finish();
    return true;
  }
  void finish_copy() { copier_.finish(); }

  // Called by M5GFX at the end of each drawing transaction: scale what changed onto the panel.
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

  // Notes the area (inclusive) for the screen task and returns: drawing code never waits for the scaling.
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
    // Core 1, in the time the receiver's signal processing (priority 6) leaves: drawing is on core 0, with USB, and would
    // stand still during every pass there.
    return xTaskCreatePinnedToCore([](void* panel) { static_cast<Guition7Panel*>(panel)->run(); }, "screen", 3072, this,
                                   3, &task_, 1) == pdPASS;
  }

  uint16_t* frame(int index) {
    if (index < 0 || index > 1) return nullptr;
    if (frames_[index] == nullptr) frames_[index] = alloc_frame();
    return frames_[index];
  }

  // Show frame 0 before this. Waits for a screen pass that is still reading the spare, then frees it.
  void release_spare() {
    (void)xSemaphoreTake(reading_, portMAX_DELAY);
    portENTER_CRITICAL(&lock_);
    if (source_ == frames_[1]) source_ = frames_[0];
    portEXIT_CRITICAL(&lock_);
    heap_caps_free(frames_[1]);
    frames_[1] = nullptr;
    xSemaphoreGive(reading_);
  }

 private:
  FrameCopier copier_{frame_changed};
  SemaphoreHandle_t reading_ = nullptr;  // held while the screen task reads a frame
  struct Span {  // the changed columns of five rows; empty when left > right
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
      // Several drawing steps between two refreshes of the panel are shown once. The decoders on this core always get time.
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

  // When the picture data still comes late, the panel driver goes on with the pixels shifted, for good: ESP-IDF 6.1 has no
  // restart for this chip. The controller's flag for that is read at the end of each frame, and the panel is started
  // again in the pause before the next one.
  static bool frame_ended(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t*, void* self) {
    if ((LCD_CAM.lc_dma_int_raw.val & LCD_LL_EVENT_UNDERRUN) == 0) return false;
    LCD_CAM.lc_dma_int_clr.val = LCD_LL_EVENT_UNDERRUN;
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(static_cast<Guition7Panel*>(self)->align_task_, &woken);
    return woken == pdTRUE;
  }

  [[noreturn]] void realign() {
    uint32_t count = 0;
    TickType_t reported = 0;
    for (;;) {
      (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      stop_panel_dma();
      (void)start_panel();
      ++count;
      if (const TickType_t now = xTaskGetTickCount(); reported == 0 || now - reported >= pdMS_TO_TICKS(10'000)) {
        reported = now;
        ESP_LOGW(kTag, "picture data came late; picture realigned (%lu since start)", static_cast<unsigned long>(count));
      }
    }
  }

  // The driver's own reset does not wait for a transfer that is under way, and the channel then ignores it: the picture
  // stays shifted, by an odd byte even with wrong colours (espressif/esp-idf issue 19552; not fixed in 6.1).
  static void stop_panel_dma() {
    for (uint32_t channel = 0; channel < std::size(AXI_DMA.out); ++channel) {
      if (AXI_DMA.out[channel].conf.out_peri_sel.peri_out_sel_chn != SOC_GDMA_TRIG_PERIPH_LCD0) continue;
      axi_dma_ll_tx_abort(&AXI_DMA, channel, true);
      for (int us = 0; us < 200 && !axi_dma_ll_tx_is_reset_avail(&AXI_DMA, channel); ++us) esp_rom_delay_us(1);
      axi_dma_ll_tx_reset_channel(&AXI_DMA, channel);
      axi_dma_ll_tx_abort(&AXI_DMA, channel, false);
    }
  }

  esp_err_t start_panel() {
    const esp_err_t err = esp_lcd_panel_init(panel_);
    // Off, or the driver's interrupt handler clears the flag before frame_ended() and prints a line each time.
    portENTER_CRITICAL(&lock_);
    LCD_CAM.lc_dma_int_ena.val &= ~LCD_LL_EVENT_UNDERRUN;
    portEXIT_CRITICAL(&lock_);
    return err;
  }

  bool start_scanout() {
    esp_lcd_rgb_panel_config_t config = {};
    config.clk_src = LCD_CLK_SRC_DEFAULT;
    config.timings.pclk_hz = 34'000'000;
    config.timings.h_res = kPanelWidth;
    config.timings.v_res = kPanelHeight;
    config.timings.hsync_pulse_width = 24;
    config.timings.hsync_back_porch = 160;
    config.timings.hsync_front_porch = 136;
    config.timings.vsync_pulse_width = 1;
    config.timings.vsync_back_porch = 23;
    config.timings.vsync_front_porch = 11;
    config.timings.flags.pclk_active_neg = true;
    config.data_width = 16;
    config.in_color_format = LCD_COLOR_FMT_RGB565;
    config.out_color_format = LCD_COLOR_FMT_RGB565;
    config.num_fbs = 1;
    config.dma_burst_size = 128;
    config.hsync_gpio_num = GPIO_NUM_44;
    config.vsync_gpio_num = GPIO_NUM_45;
    config.de_gpio_num = GPIO_NUM_43;
    config.pclk_gpio_num = GPIO_NUM_40;
    config.disp_gpio_num = GPIO_NUM_NC;
    static constexpr int kData[16] = {36, 37, 38, 39, 46, 7, 35, 48, 49, 50, 51, 4, 5, 0, 1, 6};  // B0..4, G0..5, R0..4
    for (gpio_num_t& pin : config.data_gpio_nums) pin = GPIO_NUM_NC;
    for (int i = 0; i < 16; ++i) config.data_gpio_nums[i] = static_cast<gpio_num_t>(kData[i]);
    config.flags.fb_in_psram = true;
    esp_lcd_panel_handle_t panel = nullptr;
    void* memory = nullptr;
    // The panel cannot wait: when its picture data comes late from the PSRAM, the picture jumps sideways. Its DMA goes
    // ahead of the processors, which use the same PSRAM, and the PSRAM serves reads before writes.
    SPIMEM2.mem_cache_fctrl.mem_arb_req0_pri = 1;  // reads
    SPIMEM2.mem_cache_fctrl.mem_arb_req1_pri = 0;  // writes
    axi_icm_ll_set_gdma_qos_arbiter_prio(kTopBusPriority, kTopBusPriority);
    esp_err_t err = esp_lcd_new_rgb_panel(&config, &panel);
    if (err == ESP_OK) err = esp_lcd_rgb_panel_get_frame_buffer(panel, 1, &memory);
    if (err == ESP_OK) err = esp_lcd_panel_reset(panel);
    esp_lcd_rgb_panel_event_callbacks_t events = {};
    events.on_vsync = frame_ended;
    if (err == ESP_OK) err = esp_lcd_rgb_panel_register_event_callbacks(panel, &events, this);
    if (err == ESP_OK && xTaskCreatePinnedToCore([](void* self) { static_cast<Guition7Panel*>(self)->realign(); },
                                                 "lcd_align", 3072, this, 20, &align_task_, 0) != pdPASS)
      err = ESP_ERR_NO_MEM;
    panel_ = panel;
    if (err == ESP_OK) err = start_panel();
    if (err != ESP_OK) {
      ESP_LOGE(kTag, "RGB panel: %s", esp_err_to_name(err));
      return false;
    }
    scanout_ = static_cast<uint16_t*>(memory);
    return true;
  }

  uint16_t* scanout_ = nullptr;  // what the panel shows, 1024x600
  uint16_t* frames_[2] = {};     // 1280x720
  uint8_t* rows_[kUiHeight] = {};
  portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
  const uint16_t* source_ = nullptr;
  Span bands_[kBands], showing_[kBands];
  TaskHandle_t task_ = nullptr, align_task_ = nullptr;
  esp_lcd_panel_handle_t panel_ = nullptr;
};

Guition7Panel g_panel;

void frame_changed(int left, int top, int right, int bottom) {
  g_panel.changed(static_cast<const uint16_t*>(g_panel.frame(0)), left, top, right, bottom);
}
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

void codec_write(uint8_t reg, uint8_t value) {
  for (int attempt = 0; attempt < 4; ++attempt)
    if (M5.In_I2C.writeRegister8(kCodecAddr, reg, value, 400000)) return;
  ESP_LOGW(kTag, "ES8389 register 0x%02x not acknowledged", reg);
}

bool speaker_enabled(void*, bool enabled) {
  // ES8389 as I2S slave, 16-bit, clocked from BCLK = 32 x 48 kHz because no master clock is wired. Playback only.
  // Register values follow Espressif's esp_codec_dev ES8389 driver (Apache-2.0).
  static constexpr uint8_t kRegisters[][2] = {
      {0xF3, 0x00}, {0x00, 0x7E}, {0xF3, 0x38}, {0x24, 0x64}, {0x25, 0x04}, {0x45, 0x03}, {0x60, 0x2A}, {0x61, 0xC9},
      {0x62, 0x4F}, {0x63, 0x06}, {0x6B, 0x00}, {0x6D, 0x16}, {0x6E, 0xAA}, {0x6F, 0x66}, {0x70, 0x99}, {0x23, 0x00},
      {0x10, 0xC4}, {0x01, 0x08}, {0xF1, 0x00}, {0x12, 0x01}, {0x13, 0x01}, {0x14, 0x01}, {0x15, 0x01}, {0x16, 0x35},
      {0x17, 0x09}, {0x18, 0x91}, {0x19, 0x28}, {0x1A, 0x01}, {0x1B, 0x01}, {0x1C, 0x11}, {0x2A, 0x00}, {0x20, 0x60},
      {0x40, 0x60}, {0xF0, 0x12}, {0x02, 0x40},
      // Clock dividers for BCLK / WS = 32 at 48 kHz.
      {0x04, 0x00}, {0x05, 0x45}, {0x06, 0xA4}, {0x07, 0xD0}, {0x08, 0x10}, {0x09, 0xD1}, {0x0A, 0x80}, {0x0B, 0x04},
      {0x0C, 0x01}, {0x0D, 0x00}, {0x0F, 0x10}, {0x11, 0x00}, {0x21, 0x1F}, {0x22, 0x7F}, {0x26, 0xBF}, {0x2F, 0xC0},
      {0x30, 0xF4}, {0x31, 0x00}, {0x44, 0x00}, {0x41, 0x7F}, {0x42, 0x7F}, {0x43, 0x10}, {0x49, 0x0F}, {0x4C, 0xC0},
      {0x00, 0x00}, {0x03, 0xC1}, {0x00, 0x01}, {0x4D, 0x00}, {0x46, 0xBF}, {0x47, 0xBF}, {0x48, 0xBE},  // 0xBF = 0 dB
      // Output stage on.
      {0x69, 0x20}, {0x61, 0xD9}, {0x64, 0x8F}, {0x10, 0xE4}, {0x00, 0x01}, {0x03, 0xC3}};
  gpio_set_level(kAmpEnable, 0);
  if (!enabled) return true;
  for (const auto& reg : kRegisters) {
    if (reg[0] == 0x69)
      codec_write(0x69, M5.In_I2C.readRegister8(kCodecAddr, 0x69, 400000) | 0x20);
    else
      codec_write(reg[0], reg[1]);
  }
  gpio_set_level(kAmpEnable, 1);
  return true;
}

bool start_display() {
  auto light = g_light.config();
  light.pin_bl = kBacklight;
  light.invert = false;
  light.freq = 20000;
  light.pwm_channel = 7;
  g_light.config(light);
  g_panel.setLight(&g_light);

  auto touch = g_touch.config();
  touch.i2c_port = kI2cPort;
  touch.pin_sda = kI2cSda;
  touch.pin_scl = kI2cScl;
  touch.pin_rst = -1;  // the documents disagree about GPIO60, which is also a boot pin; the controller resets at power-on
  touch.pin_int = -1;
  touch.freq = 400000;
  // The controller reports panel pixels; these are the ones at the picture's edges.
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
  gpio_set_level(kAmpEnable, 0);

  auto speaker = M5.Speaker.config();
  speaker.pin_mck = -1;
  speaker.pin_bck = kI2sBclk;
  speaker.pin_ws = kI2sWs;
  speaker.pin_data_out = kI2sDout;
  speaker.i2s_port = I2S_NUM_0;
  speaker.sample_rate = 48000;  // the codec's clock table above is for this rate only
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

}  // namespace

bool mount_card(const char* path, const esp_vfs_fat_sdmmc_mount_config_t& options,
                decltype(sdmmc_host_t::check_buffer_alignment) buffer_aligned, sdmmc_card_t** card) {
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.check_buffer_alignment = buffer_aligned;
  host.slot = SDMMC_HOST_SLOT_0;
  host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = 4;
  slot.clk = GPIO_NUM_24;
  slot.cmd = GPIO_NUM_25;
  slot.d0 = GPIO_NUM_20;
  slot.d1 = GPIO_NUM_21;
  slot.d2 = GPIO_NUM_22;
  slot.d3 = GPIO_NUM_23;
  slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
  const esp_err_t err = esp_vfs_fat_sdmmc_mount(path, &host, &slot, &options, card);
  if (err == ESP_OK) sdmmc_card_print_info(stdout, *card);
  else ESP_LOGE(kTag, "SD card: %s", esp_err_to_name(err));
  return err == ESP_OK;
}

uint8_t codec_register(uint8_t reg) { return M5.In_I2C.readRegister8(kCodecAddr, reg, 400000); }
bool amplifier_enabled() { return gpio_get_level(kAmpEnable) != 0; }

void* frame_buffer(int index) {
  g_panel.finish_copy();
  return g_panel.frame(index);
}
void release_spare_frame() { g_panel.release_spare(); }

bool push_sprite(const void* pixels, int w, int h, int x, int y, bool background) {
  uint16_t* const frame = g_panel.frame(0);
  // Rotation 1 is the frame's own order. Rows of even length keep every source row aligned to two pixels.
  if (pixels == nullptr || frame == nullptr || M5.Display.getRotation() != 1 || w <= 0 || h <= 0 || (w & 1) != 0 ||
      x < 0 || y < 0 || x + w > kUiWidth || y + h > kUiHeight || (reinterpret_cast<uintptr_t>(pixels) & 3) != 0)
    return false;
  // Setting up the PPA costs more than a small picture. In an open drawing transaction nothing would wait for a copy.
  if (w * h >= 16'384 && g_panel.copy(pixels, w, h, x, y, background && M5.Display.getStartCount() == 0)) return true;
  g_panel.finish_copy();
  using Pair [[gnu::may_alias]] = uint32_t;
  const Pair* from = static_cast<const Pair*>(pixels);
  for (int row = 0; row < h; ++row) {
    uint16_t* to = frame + (y + row) * kUiWidth + x;
    for (const uint16_t* const end = to + w; to != end; to += 2) {
      const uint32_t pair = *from++;
      const uint32_t native = ((pair & 0x00FF00FFu) << 8) | ((pair >> 8) & 0x00FF00FFu);  // sprites are byte-swapped
      to[0] = static_cast<uint16_t>(native);
      to[1] = static_cast<uint16_t>(native >> 16);
    }
  }
  g_panel.changed(frame, x, y, x + w - 1, y + h - 1);
  return true;
}

void finish_push() { g_panel.finish_copy(); }

bool present(const void* frame) {
  if (frame == nullptr) return false;
  g_panel.changed(static_cast<const uint16_t*>(frame), 0, 0, kUiWidth - 1, kUiHeight - 1);
  return true;
}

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
  log_i2c_devices();
}

}  // namespace orcsdr::board_guition7

// M5Unified opens its I2S port with the chip's default clock, the 40 MHz crystal, which reaches 48 kHz only through a
// fractional divider. The codec makes its own clock from that uneven bit clock and keeps losing it: crackling, and noise
// of 3000 instead of 13 steps in its microphone data. The audio PLL divides evenly. Linked with --wrap (main/CMakeLists.txt).
extern "C" esp_err_t __real_i2s_channel_init_std_mode(i2s_chan_handle_t handle, const i2s_std_config_t* config);
extern "C" esp_err_t __wrap_i2s_channel_init_std_mode(i2s_chan_handle_t handle, const i2s_std_config_t* config) {
  if (config == nullptr) return ESP_ERR_INVALID_ARG;
  i2s_std_config_t even = *config;
  even.clk_cfg.clk_src = I2S_CLK_SRC_APLL;
  return __real_i2s_channel_init_std_mode(handle, &even);
}

// ESP-IDF 6.1's SDMMC driver deletes its mutex while still holding it, when no card answers and at every unmount. FreeRTOS
// then counts the task as a mutex holder for good, and never ends a priority boost it gets later: the drawing task went
// from priority 1 to 18, and the screen task on the same core managed one update a second. So give the mutex back first.
extern "C" void __real_vSemaphoreDeleteWithCaps(SemaphoreHandle_t semaphore);
extern "C" void __wrap_vSemaphoreDeleteWithCaps(SemaphoreHandle_t semaphore) {
  if (xSemaphoreGetMutexHolder(semaphore) == xTaskGetCurrentTaskHandle()) (void)xSemaphoreGive(semaphore);
  __real_vSemaphoreDeleteWithCaps(semaphore);
}

// The USB controller writes the receiver's samples to the PSRAM. ESP-IDF has it write 4 bytes at a time, and each write waits
// for its turn: during a PPA copy it got half of the memory time it needs, and the receiver lost 12% of its samples without
// any error. 16 words (64 bytes) at a time lose none. Called each time the port comes up, after ESP-IDF's own setting.
extern "C" void __real_usb_dwc_hal_port_enable(usb_dwc_hal_context_t* hal);
extern "C" void __wrap_usb_dwc_hal_port_enable(usb_dwc_hal_context_t* hal) {
  constexpr uint32_t kIncr16 = 7;
  usb_dwc_ll_gahbcfg_set_hbstlen(hal->dev, kIncr16);
  __real_usb_dwc_hal_port_enable(hal);
}

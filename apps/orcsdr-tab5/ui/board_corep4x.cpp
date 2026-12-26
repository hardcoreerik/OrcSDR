// M5Stack CoreP4X board support. See board_corep4x.hpp.
//
// Pin truth (docs + UserDemo pinmap, cross-checked in the Phase 2 research):
//   M5IOE1 (0x4F) IO1 audio power, IO2 USB-A VBUS, IO3 amp, IO4 USB-C VBUS,
//   IO5 Grove 5V, IO6 charge status (low = charging), IO12 L3B 3V3 rail,
//   IO13 SD card detect (low = inserted). Enum name = documented IO number.
//   Ethernet IP101GRI RMII: REF_CLK in GPIO32, TXEN 33, TXD0 41, TXD1 35,
//   CRS_DV 28, RXD0 29, RXD1 30, MDC 31, MDIO 36, PHY reset 52, PHY addr 1.
//   The PHY has its own 25 MHz crystal; REF_CLK is an input to the P4 and
//   the PHY sits on the L3B rail, so L3B must be up and settled first.

#include "board_corep4x.hpp"

#include <M5Unified.h>
#include <utility/M5IOE1_Class.hpp>

#include <esp_eth.h>
#include <esp_eth_mac_esp.h>
#include <esp_event.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cstdio>
#include <cstring>

#include "esp_eth_phy_ip101.h"  // vendored Espressif IP101 PHY (Apache-2.0)

namespace orcsdr::board_corep4x {
namespace {

constexpr const char* kTag = "corep4x";
Status g_status{};
bool g_begun = false;
esp_eth_handle_t g_eth_handle = nullptr;
esp_netif_t* g_eth_netif = nullptr;

using m5::M5IOE1_Class;

bool ioe1_write(M5IOE1_Class::gpio_t pin, bool level) {
  auto& ioe1 = M5.getIOExpander(0);  // CoreP4X has exactly one expander
  return ioe1.setHighImpedance(pin, false) &&  // false = push-pull
         ioe1.setDirection(pin, true) && ioe1.digitalWrite(pin, level);
}

bool ioe1_read(M5IOE1_Class::gpio_t pin, bool* level) {
  auto& ioe1 = M5.getIOExpander(0);
  return ioe1.getInputLevel(pin, level);
}

void scan_internal_i2c() {
  bool ack[128]{};
  M5.In_I2C.scanID(ack, 100000);
  g_status.i2c_scanned = true;
  char line[256];
  int used = snprintf(line, sizeof(line), "COREP4X_I2C ack=");
  bool any = false;
  for (int addr = 0x08; addr < 0x78; ++addr) {
    if (!ack[addr]) continue;
    any = true;
    if (used > 0 && used < static_cast<int>(sizeof(line)) - 8)
      used += snprintf(line + used, sizeof(line) - used, "%s0x%02x",
                       used > 16 ? "," : "", addr);
  }
  if (!any && used > 0 && used < static_cast<int>(sizeof(line)) - 8)
    snprintf(line + used, sizeof(line) - used, "none");
  ESP_LOGI(kTag, "%s", line);
  // IMU variant: BMI270 answers at 0x68 (alt 0x69), LSM6DS3TR-C at 0x6A
  // (alt 0x6B). M5Unified autodetects either; this is evidence, not control.
  if (ack[0x68] || ack[0x69]) g_status.imu_address = ack[0x68] ? 0x68 : 0x69;
  if (ack[0x6a] || ack[0x6b]) g_status.imu_address = ack[0x6a] ? 0x6a : 0x6b;
  ESP_LOGI(kTag, "COREP4X_IMU addr=0x%02x variant=%s", g_status.imu_address,
           g_status.imu_address == 0x68 || g_status.imu_address == 0x69
               ? "BMI270"
               : g_status.imu_address == 0x6a || g_status.imu_address == 0x6b
                     ? "LSM6DS3TR-C"
                     : "unknown");
}

void eth_event_handler(void*, esp_event_base_t base, int32_t id, void* data) {
  if (base == ETH_EVENT) {
    if (id == ETHERNET_EVENT_CONNECTED) {
      g_status.ethernet_link = true;
      ESP_LOGI(kTag, "COREP4X_ETH link=up");
    } else if (id == ETHERNET_EVENT_DISCONNECTED) {
      g_status.ethernet_link = false;
      g_status.ethernet_ip_ready = false;
      g_status.ethernet_ip[0] = '\0';
      ESP_LOGI(kTag, "COREP4X_ETH link=down");
    } else if (id == ETHERNET_EVENT_START) {
      ESP_LOGI(kTag, "COREP4X_ETH started");
    } else if (id == ETHERNET_EVENT_STOP) {
      g_status.ethernet_link = false;
      ESP_LOGI(kTag, "COREP4X_ETH stopped");
    }
  } else if (base == IP_EVENT && id == IP_EVENT_ETH_GOT_IP) {
    auto* event = static_cast<ip_event_got_ip_t*>(data);
    snprintf(g_status.ethernet_ip, sizeof(g_status.ethernet_ip), IPSTR,
             IP2STR(&event->ip_info.ip));
    g_status.ethernet_ip_ready = true;
    ESP_LOGI(kTag, "COREP4X_ETH ip=%s", g_status.ethernet_ip);
  }
}

void ethernet_task(void*) {
  // L3B powers the PHY; give it time to settle before PHY detect.
  vTaskDelay(pdMS_TO_TICKS(200));
  esp_err_t err = esp_netif_init();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    ESP_LOGW(kTag, "COREP4X_ETH netif_init=%s", esp_err_to_name(err));
  err = esp_event_loop_create_default();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    ESP_LOGW(kTag, "COREP4X_ETH event_loop=%s", esp_err_to_name(err));
  esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, &eth_event_handler,
                             nullptr);
  esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, &eth_event_handler,
                             nullptr);

  eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
  eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
  phy_config.phy_addr = 1;
  phy_config.reset_gpio_num = 52;
  eth_esp32_emac_config_t emac = ETH_ESP32_EMAC_DEFAULT_CONFIG();
  emac.smi_gpio.mdc_num = 31;
  emac.smi_gpio.mdio_num = 36;
  emac.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN;
  emac.clock_config.rmii.clock_gpio = 32;
  emac.emac_dataif_gpio.rmii.tx_en_num = 33;
  emac.emac_dataif_gpio.rmii.txd0_num = 41;
  emac.emac_dataif_gpio.rmii.txd1_num = 35;  // BOOT strap, buffered on board
  emac.emac_dataif_gpio.rmii.crs_dv_num = 28;
  emac.emac_dataif_gpio.rmii.rxd0_num = 29;
  emac.emac_dataif_gpio.rmii.rxd1_num = 30;
  esp_eth_mac_t* mac = esp_eth_mac_new_esp32(&emac, &mac_config);
  esp_eth_phy_t* phy = esp_eth_phy_new_ip101(&phy_config);
  if (mac == nullptr || phy == nullptr) {
    ESP_LOGE(kTag, "COREP4X_ETH mac=%p phy=%p create_failed",
             static_cast<void*>(mac), static_cast<void*>(phy));
    vTaskDelete(nullptr);
    return;
  }
  esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
  err = esp_eth_driver_install(&config, &g_eth_handle);
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "COREP4X_ETH driver_install=%s", esp_err_to_name(err));
    vTaskDelete(nullptr);
    return;
  }
  esp_netif_config_t netif_config = ESP_NETIF_DEFAULT_ETH();
  g_eth_netif = esp_netif_new(&netif_config);
  if (g_eth_netif == nullptr) {
    ESP_LOGE(kTag, "COREP4X_ETH netif_new_failed");
    vTaskDelete(nullptr);
    return;
  }
  void* glue = esp_eth_new_netif_glue(g_eth_handle);
  err = esp_netif_attach(g_eth_netif, glue);
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "COREP4X_ETH netif_attach=%s", esp_err_to_name(err));
    vTaskDelete(nullptr);
    return;
  }
  err = esp_eth_start(g_eth_handle);
  g_status.ethernet_started = err == ESP_OK;
  ESP_LOGI(kTag, "COREP4X_ETH start=%s phy=IP101 addr=1 reset_gpio=52",
           esp_err_to_name(err));
  vTaskDelete(nullptr);
}

}  // namespace

void begin_early() {
  if (g_begun) return;
  g_begun = true;
  g_status.detected_board = static_cast<int>(M5.getBoard());
  g_status.board_ok = M5.getBoard() == m5::board_t::board_M5CoreP4X;
  ESP_LOGI(kTag, "COREP4X_BOARD detected=%d expected=%d ok=%d display=%dx%d",
           g_status.detected_board,
           static_cast<int>(m5::board_t::board_M5CoreP4X),
           g_status.board_ok ? 1 : 0, static_cast<int>(M5.Display.width()),
           static_cast<int>(M5.Display.height()));
  if (!g_status.board_ok) {
    // A failed detection falls back to StampP4X with a different pinmap.
    // Driving CoreP4X rails on unknown hardware is how boards get hurt.
    ESP_LOGE(kTag,
             "COREP4X_BOARD_MISMATCH refusing rail/ethernet control; "
             "check M5PM1/M5IOE1 on GPIO9/11");
    return;
  }

  scan_internal_i2c();

  // L3B (IO12): M5Unified already turned it on; re-assert and verify the
  // latch, since SD, Ethernet, RTC and IMU all sit on this rail.
  const bool l3b_write = ioe1_write(M5IOE1_Class::gpio12, true);
  bool l3b_level = false;
  const bool l3b_read = ioe1_read(M5IOE1_Class::gpio12, &l3b_level);
  g_status.l3b_on = l3b_write && (!l3b_read || l3b_level);
  ESP_LOGI(kTag, "COREP4X_L3B write=%d read_ok=%d level=%d",
           l3b_write ? 1 : 0, l3b_read ? 1 : 0, l3b_level ? 1 : 0);

  // USB-C host VBUS (IO4): nobody in M5Unified touches this. Explicit on so
  // the FS host port is powered deterministically, not by prior firmware.
  const bool usbc_write = ioe1_write(M5IOE1_Class::gpio4, true);
  g_status.usb_c_vbus = usbc_write;
  ESP_LOGI(kTag, "COREP4X_USB_C_VBUS io4=on write=%d", usbc_write ? 1 : 0);

  // USB-A VBUS (IO2): M5.begin() output_power already drove it; record the
  // latch. Boot staging owns power-cycling from here (0.52 A limit).
  g_status.usb_a_vbus = M5.Power.getUsbOutput();
  ESP_LOGI(kTag, "COREP4X_USB_A_VBUS io2=%s limit_ma=520",
           g_status.usb_a_vbus ? "on" : "off");

  // SD detect (IO13) + charge status (IO6): inputs with pull-ups.
  auto& ioe1 = M5.getIOExpander(0);
  ioe1.setDirection(M5IOE1_Class::gpio13, false);
  ioe1.setPullMode(M5IOE1_Class::gpio13, m5::IOExpander_Base::pull_up);
  g_status.sd_detected = sd_card_detected();
  g_status.charging = charging();
  ESP_LOGI(kTag, "COREP4X_SD_DETECT io13_inserted=%d COREP4X_CHARGE io6_charging=%d",
           g_status.sd_detected ? 1 : 0, g_status.charging ? 1 : 0);

  // WAKE GPIO40 (C6 add-on) stays high-Z: no hosted sdkconfig home exists
  // for it and the factory demo leaves it floating.

  // The add-on keeps running when the P4 restarts, and a link start against that left-over session can
  // fail for good. Reset it now (active low); it has long finished booting before Wi-Fi is first used.
  gpio_reset_pin(GPIO_NUM_42);
  gpio_set_direction(GPIO_NUM_42, GPIO_MODE_OUTPUT);
  gpio_set_level(GPIO_NUM_42, 0);
  vTaskDelay(pdMS_TO_TICKS(20));
  gpio_set_level(GPIO_NUM_42, 1);

  if (xTaskCreate(ethernet_task, "corep4x_eth", 4096, nullptr, 5, nullptr) !=
      pdPASS)
    ESP_LOGE(kTag, "COREP4X_ETH task_create_failed");
}

const Status& status() { return g_status; }
bool board_ok() { return g_status.board_ok; }

bool sd_card_detected() {
  if (!g_status.board_ok) return false;
  bool level = true;
  if (!ioe1_read(M5IOE1_Class::gpio13, &level)) return g_status.sd_detected;
  g_status.sd_detected = !level;  // low = inserted
  return g_status.sd_detected;
}

bool charging() {
  if (!g_status.board_ok) return false;
  bool level = true;
  if (!ioe1_read(M5IOE1_Class::gpio6, &level)) return g_status.charging;
  g_status.charging = !level;  // low = charging
  return g_status.charging;
}

void set_usb_a_vbus(bool enable) {
  if (!g_status.board_ok) return;
  // ext_USB is USB-A VBUS (IO2) on CoreP4X and sets direction + latch.
  M5.Power.setExtOutput(enable, m5::ext_USB);
  g_status.usb_a_vbus = enable;
  ESP_LOGI(kTag, "COREP4X_USB_A_VBUS io2=%s limit_ma=520",
           enable ? "on" : "off");
}

bool ethernet_connected() {
  return g_status.ethernet_link && g_status.ethernet_ip_ready;
}
const char* ethernet_ip() { return g_status.ethernet_ip; }

void log_boot_summary(bool sd_mounted, bool wifi_station_ready,
                      bool wifi_connected, bool rtl_ready,
                      uint32_t speaker_sample_rate_hz, bool speaker_stereo) {
  ESP_LOGI(kTag, "COREP4X_BOOT begin");
  ESP_LOGI(kTag, "COREP4X_BOOT board=%s display=%dx%d rot=%d touch=cst3530",
           g_status.board_ok ? "M5CoreP4X" : "MISMATCH",
           static_cast<int>(M5.Display.width()),
           static_cast<int>(M5.Display.height()),
           static_cast<int>(M5.Display.getRotation()));
  ESP_LOGI(kTag, "COREP4X_BOOT psram_free=%u internal_free=%u dma_free=%u",
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
           static_cast<unsigned>(
               heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)));
  ESP_LOGI(kTag,
           "COREP4X_BOOT audio=ES8311/ES7210 speaker_hz=%u stereo=%d "
           "codec_table_hz=24000 ratio_256fs=1 pitch_hw_check=pending",
           static_cast<unsigned>(speaker_sample_rate_hz),
           speaker_stereo ? 1 : 0);
  ESP_LOGI(kTag, "COREP4X_BOOT sd_detected=%d sd_mounted=%d bus=sdspi cs=50",
           sd_card_detected() ? 1 : 0, sd_mounted ? 1 : 0);
  ESP_LOGI(kTag,
           "COREP4X_BOOT eth_started=%d eth_link=%d eth_ip=%s wifi_station=%d "
           "wifi_connected=%d",
           g_status.ethernet_started ? 1 : 0,
           g_status.ethernet_link ? 1 : 0,
           g_status.ethernet_ip[0] ? g_status.ethernet_ip : "none",
           wifi_station_ready ? 1 : 0, wifi_connected ? 1 : 0);
  ESP_LOGI(kTag,
           "COREP4X_BOOT usb_a_vbus=%d usb_c_vbus=%d rtl_ready=%d charging=%d "
           "battery_pct=%d vbus_mv=%d",
           g_status.usb_a_vbus ? 1 : 0, g_status.usb_c_vbus ? 1 : 0,
           rtl_ready ? 1 : 0, charging() ? 1 : 0,
           static_cast<int>(M5.Power.getBatteryLevel()),
           static_cast<int>(M5.Power.getVBUSVoltage()));
  ESP_LOGI(kTag, "COREP4X_BOOT end");
}

}  // namespace orcsdr::board_corep4x

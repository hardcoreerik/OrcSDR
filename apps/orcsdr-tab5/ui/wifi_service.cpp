#include "wifi_service.hpp"
#include "orcsdr_restart.hpp"
#include "rf_database.hpp"

#include <cstring>
#include <atomic>

extern "C" {
#include <esp_event.h>
#if !ORCSDR_NATIVE_WIFI
#include <esp_hosted.h>
#include <esp_hosted_ota.h>
#include <eh_host_event.h>
#include <esp_hosted_transport_config.h>
#endif
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>
#include <esp_heap_caps.h>
}

namespace orcsdr::wifi {
namespace {
bool g_started = false;
std::atomic<bool> g_connected{false};
std::atomic<bool> g_failed{false};
std::atomic<int64_t> g_outage_until_us{0};   // simulate_outage(): connect fails until this esp_timer time
bool g_versions_match = false;
char g_c6_version[16]{"unknown"};
bool g_hosted_transport_ready = false;
portMUX_TYPE g_update_lock = portMUX_INITIALIZER_UNLOCKED;
C6UpdateStatus g_update_status{};
std::atomic<bool> g_scan_done{false};
esp_netif_t* g_sta_netif = nullptr;
const char* g_failure_stage = "none";
int32_t g_failure_code = ESP_OK;
char g_ssid[33]{};
std::atomic<uint32_t> g_ip_addr{0};

#if ORCSDR_HAS_EMBEDDED_C6_FIRMWARE
// zlib-compressed C6 image; the unpacked size and CRC come from the build (main/CMakeLists.txt).
extern const uint8_t c6_packed_start[]
    asm("_binary_esp_hosted_tab5_c6_bin_z_start");
extern const uint8_t c6_packed_end[]
    asm("_binary_esp_hosted_tab5_c6_bin_z_end");
#endif

void set_update_status(C6UpdateState state, uint8_t progress, const char* stage) {
  portENTER_CRITICAL(&g_update_lock);
  g_update_status.state = state;
  g_update_status.progress_percent = progress;
  g_update_status.image_embedded = ORCSDR_HAS_EMBEDDED_C6_FIRMWARE;
  strlcpy(g_update_status.stage, stage ? stage : "none", sizeof(g_update_status.stage));
  portEXIT_CRITICAL(&g_update_lock);
}

void update_fail(const char* stage, esp_err_t error) {
  g_failure_stage = stage;
  g_failure_code = error;
  set_update_status(C6UpdateState::failed, 0, stage);
  ESP_LOGE("orcsdr_wifi", "C6 update failed stage=%s err=%s", stage, esp_err_to_name(error));
  ESP_LOGE("orcsdr_wifi", "RTL_WIFI_C6_UPDATE state=failed stage=%s err=%s", stage,
           esp_err_to_name(error));
}

void c6_update_task(void* offered_state) {
#if ORCSDR_HAS_EMBEDDED_C6_FIRMWARE
  // Unpack and check the whole image before touching the C6, so a bad image cannot half-write it.
  constexpr size_t size = ORCSDR_C6_FIRMWARE_RAW_BYTES;
  uint8_t* const image = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  bool out_of_memory = !image;
  const bool unpacked = image && orcsdr::rf_db::inflate_exact(c6_packed_start, c6_packed_end - c6_packed_start,
                                                              image, size, &out_of_memory);
  if (out_of_memory) {   // nothing was written: put the offer back so it can be tried again
    heap_caps_free(image);
    set_update_status(static_cast<C6UpdateState>(reinterpret_cast<uintptr_t>(offered_state)), 0, "image_memory");
    ESP_LOGE("orcsdr_wifi", "RTL_WIFI_C6_UPDATE state=not_started stage=image_memory");
    vTaskDelete(nullptr); return;
  }
  if (!unpacked || orcsdr::rf_db::crc32(image, size) != ORCSDR_C6_FIRMWARE_CRC32) {
    heap_caps_free(image);
    update_fail("image_unpack", ESP_ERR_INVALID_CRC); vTaskDelete(nullptr); return;
  }
  if (const esp_err_t result = esp_hosted_slave_ota_begin(); result != ESP_OK) {
    heap_caps_free(image);
    update_fail("ota_begin", result); vTaskDelete(nullptr); return;
  }
  uint8_t reported = 0;
  for (size_t offset = 0; offset < size;) {
    const size_t chunk = size - offset > 1024 ? 1024 : size - offset;
    if (const esp_err_t result = esp_hosted_slave_ota_write(image + offset, chunk);
        result != ESP_OK) {
      (void)esp_hosted_slave_ota_end();
      heap_caps_free(image);
      update_fail("ota_write", result); vTaskDelete(nullptr); return;
    }
    offset += chunk;
    const uint8_t progress = static_cast<uint8_t>((offset * 100u) / size);
    set_update_status(C6UpdateState::updating, progress, "writing");
    if (progress >= reported + 10 || progress == 100) {
      reported = progress;
      ESP_LOGI("orcsdr_wifi", "RTL_WIFI_C6_UPDATE state=writing percent=%u", progress);
    }
    vTaskDelay(1);
  }
  heap_caps_free(image);
  if (const esp_err_t result = esp_hosted_slave_ota_end(); result != ESP_OK) {
    update_fail("ota_end", result); vTaskDelete(nullptr); return;
  }
  if (const esp_err_t result = esp_hosted_slave_ota_activate(); result != ESP_OK) {
    update_fail("ota_activate", result); vTaskDelete(nullptr); return;
  }
  set_update_status(C6UpdateState::rebooting, 100, "restarting");
  ESP_LOGI("orcsdr_wifi", "RTL_WIFI_C6_UPDATE state=rebooting target=3.0.6 bytes=%u",
           static_cast<unsigned>(size));
  vTaskDelay(pdMS_TO_TICKS(300));
  orcsdr_restart_clean();
#else
  update_fail("image_unavailable", ESP_ERR_NOT_SUPPORTED);
#endif
  vTaskDelete(nullptr);
}

const char* security_name(wifi_auth_mode_t authmode) {
  switch (authmode) {
    case WIFI_AUTH_OPEN: return "OPEN";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2";
    case WIFI_AUTH_ENTERPRISE: return "WPA2-ENT";
    case WIFI_AUTH_WPA3_PSK: return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
    case WIFI_AUTH_WAPI_PSK: return "WAPI";
    case WIFI_AUTH_OWE: return "OWE";
    case WIFI_AUTH_WPA3_ENT_192: return "WPA3-ENT";
    case WIFI_AUTH_DPP: return "DPP";
    case WIFI_AUTH_WPA3_ENTERPRISE: return "WPA3-ENT";
    case WIFI_AUTH_WPA2_WPA3_ENTERPRISE: return "WPA2/3-ENT";
    case WIFI_AUTH_WPA_ENTERPRISE: return "WPA-ENT";
    default: return "UNKNOWN";
  }
}

void format_phy(const wifi_ap_record_t& record, char* out, size_t size) {
  char* cursor = out;
  size_t remaining = size;
  const auto append = [&](const char* value) {
    const int written = snprintf(cursor, remaining, "%s%s", cursor == out ? "" : "/", value);
    if (written > 0 && static_cast<size_t>(written) < remaining) {
      cursor += written;
      remaining -= static_cast<size_t>(written);
    }
  };
  if (record.phy_11b) append("b");
  if (record.phy_11g) append("g");
  if (record.phy_11n) append("n");
  if (record.phy_11ax) append("ax");
  if (cursor == out) strlcpy(out, "unknown", size);
}

void on_wifi_event(void*, esp_event_base_t base, int32_t id, void* data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    const auto* event = static_cast<const wifi_event_sta_disconnected_t*>(data);
    ESP_LOGW("orcsdr_wifi", "station disconnected reason=%u", event ? event->reason : 0u);
    g_connected.store(false, std::memory_order_release);
    g_failed.store(true, std::memory_order_release);
  }
  if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
    g_scan_done.store(true, std::memory_order_release);
    ESP_LOGI("orcsdr_wifi", "scan done event");
  }
}

// The SDIO link to the C6 can fail after bring-up (every CMD53 times out).
// Hosted RPCs then block 5 s each, so a link failure must stop all polling.
std::atomic<bool> g_link_failed{false};
// Ignore stray failure events while a recovery tears down and rebuilds.
std::atomic<bool> g_link_recovering{false};

void mark_link_failed(const char* why) {
  if (g_link_failed.exchange(true, std::memory_order_acq_rel)) return;
  g_connected.store(false, std::memory_order_release);
  g_failed.store(true, std::memory_order_release);
  ESP_LOGE("orcsdr_wifi", "RTL_WIFI_LINK_LOST reason=%s", why);
}

// The C6 announces every boot with its reset reason. Counted (and the reason kept) so a recovery can tell whether the C6
// restarted by itself (brown-out or power-on on a disturbed supply) instead of being wedged.
std::atomic<uint32_t> g_cp_init_count{0};
std::atomic<int32_t> g_cp_reset_reason{-1};

#if !ORCSDR_NATIVE_WIFI
void on_hosted_event(void*, esp_event_base_t, int32_t id, void* data) {
  if (id == EH_HOST_EVENT_CP_INIT && data != nullptr) {
    const int32_t reason = static_cast<int32_t>(static_cast<const eh_host_event_init_t*>(data)->reason);
    g_cp_reset_reason.store(reason, std::memory_order_release);
    g_cp_init_count.fetch_add(1, std::memory_order_acq_rel);
    return;
  }
  if (g_link_recovering.load(std::memory_order_acquire)) return;
  if (id == EH_HOST_EVENT_TRANSPORT_FAILURE) mark_link_failed("transport_failure");
  // TRANSPORT_DOWN is posted only by esp_hosted_deinit() (our own recovery),
  // asynchronously; treating it as a failure could hit the new link.
}
#endif

void on_ip_event(void*, esp_event_base_t, int32_t, void* data) {
  const auto* event = static_cast<ip_event_got_ip_t*>(data);
  g_ip_addr.store(event->ip_info.ip.addr, std::memory_order_release);
  g_failed.store(false, std::memory_order_release);
  g_connected.store(true, std::memory_order_release);
}
}

namespace {
#if ORCSDR_NATIVE_WIFI
bool connect_pending() { return false; }
void forget_connect() {}
#elif !ORCSDR_TAB5_HW
// When the C6 does not answer (an add-on that is missing, or old C6 firmware), the connect call retries for a long time, and it is made from the
// loop that draws the screen. So it runs in a helper task with a bounded wait, like esp_hosted_deinit() below.
constexpr uint32_t kConnectTimeoutMs = 4000;
enum : int { kConnectIdle = 0, kConnectRunning = 1, kConnectDone = 2 };
std::atomic<int> g_connect_state{kConnectIdle};
std::atomic<int> g_connect_result{0};
void connect_worker(void*) {
  g_connect_result.store(esp_hosted_connect_to_slave(), std::memory_order_release);
  g_connect_state.store(kConnectDone, std::memory_order_release);
  vTaskDelete(nullptr);
}
bool connect_pending() { return g_connect_state.load(std::memory_order_acquire) == kConnectRunning; }
void forget_connect() { g_connect_state.store(kConnectIdle, std::memory_order_release); }   // after a shutdown
esp_err_t hosted_connect_bounded() {
  const bool fresh = g_connect_state.load(std::memory_order_acquire) == kConnectIdle;
  if (fresh) {
    g_connect_state.store(kConnectRunning, std::memory_order_release);
    if (xTaskCreatePinnedToCore(connect_worker, "wifi_connect", 6144, nullptr, 5, nullptr, xPortGetCoreID()) != pdPASS) {
      g_connect_state.store(kConnectIdle, std::memory_order_release);
      return ESP_ERR_NO_MEM;
    }
  }
  // A connect left over from an earlier call is never waited for again; only its result is taken.
  const TickType_t start = xTaskGetTickCount();
  const TickType_t wait = fresh ? pdMS_TO_TICKS(kConnectTimeoutMs) : 0;
  while (connect_pending()) {
    if (xTaskGetTickCount() - start >= wait) return ESP_ERR_TIMEOUT;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  g_connect_state.store(kConnectIdle, std::memory_order_release);
  return static_cast<esp_err_t>(g_connect_result.load(std::memory_order_acquire));
}
#else
bool connect_pending() { return false; }
void forget_connect() {}
esp_err_t hosted_connect_bounded() { return esp_hosted_connect_to_slave(); }
#endif
}  // namespace

bool start() {
  if (g_started) return true;
  g_failure_stage = "none";
  g_failure_code = ESP_OK;
  g_versions_match = false;
  g_hosted_transport_ready = false;
  strlcpy(g_c6_version, "unknown", sizeof(g_c6_version));
  const esp_err_t netif = esp_netif_init();
  if (netif != ESP_OK && netif != ESP_ERR_INVALID_STATE) {
    g_failure_stage = "netif"; g_failure_code = netif; return false;
  }
  const esp_err_t loop = esp_event_loop_create_default();
  if (loop != ESP_OK && loop != ESP_ERR_INVALID_STATE) {
    g_failure_stage = "event_loop"; g_failure_code = loop; return false;
  }
  if (g_sta_netif == nullptr) {
    g_sta_netif = esp_netif_create_default_wifi_sta();
    if (g_sta_netif == nullptr) { g_failure_stage = "sta_netif"; g_failure_code = ESP_FAIL; return false; }
  }
#if ORCSDR_NATIVE_WIFI
  // The ESP32-S31 has its own radio: no C6 to start, check or update. The callers read "current" as nothing to do.
  g_hosted_transport_ready = true;
  g_versions_match = true;
  strlcpy(g_c6_version, "built-in", sizeof(g_c6_version));
  set_update_status(C6UpdateState::current, 100, "current");
#else
  const esp_err_t hosted_init = esp_hosted_init();
  if (hosted_init != ESP_OK) {
    g_failure_stage = "hosted_init"; g_failure_code = hosted_init;
    set_update_status(C6UpdateState::unreachable, 0, "hosted_init"); return false;
  }
  const esp_err_t hosted_connect = hosted_connect_bounded();
  if (hosted_connect != ESP_OK) {
    g_failure_stage = "hosted_connect"; g_failure_code = hosted_connect;
    set_update_status(C6UpdateState::unreachable, 0, "hosted_connect"); return false;
  }
  g_hosted_transport_ready = true;
  esp_hosted_coprocessor_fwver_t cp{};
  const esp_err_t version = esp_hosted_get_coprocessor_fwversion(&cp);
  if (version == ESP_OK)
    snprintf(g_c6_version, sizeof(g_c6_version), "%lu.%lu.%lu",
             static_cast<unsigned long>(cp.major1), static_cast<unsigned long>(cp.minor1),
             static_cast<unsigned long>(cp.patch1));
  else
    strlcpy(g_c6_version, "unavailable", sizeof(g_c6_version));
  if (version != ESP_OK) {
    g_failure_stage = "version"; g_failure_code = version;
    set_update_status(C6UpdateState::unavailable, 0, "version_query");
    return false;
  }
  // Tested pairings with this P4 host: 3.0.6 (matched) and 2.12.6 (keeps M5 Launcher's Wi-Fi/OTA working).
  // Any other version is attempted anyway; a failure below reports its own stage instead of blocking up front.
  const bool is_306 = cp.major1 == 3 && cp.minor1 == 0 && cp.patch1 == 6;
  const bool is_2126 = cp.major1 == 2 && cp.minor1 == 12 && cp.patch1 == 6;
  g_versions_match = is_306 || is_2126;
  if (!g_versions_match)
    ESP_LOGW("orcsdr_wifi", "RTL_WIFI_C6_UNTESTED version=%s attempting Wi-Fi start", g_c6_version);
  if (is_306 || !ORCSDR_HAS_EMBEDDED_C6_FIRMWARE)
    set_update_status(C6UpdateState::current, 100, "current");
  else
    set_update_status(C6UpdateState::optional, 100, "optional");
#endif
  wifi_init_config_t wifi_cfg = WIFI_INIT_CONFIG_DEFAULT();
  const esp_err_t wifi_init = esp_wifi_init(&wifi_cfg);
  if (wifi_init != ESP_OK && wifi_init != ESP_ERR_WIFI_INIT_STATE) {
    g_failure_stage = "wifi_init"; g_failure_code = wifi_init; return false;
  }
  const esp_err_t wifi_event = esp_event_handler_register(
      WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, nullptr);
  if (wifi_event != ESP_OK) { g_failure_stage = "wifi_event"; g_failure_code = wifi_event; return false; }
#if !ORCSDR_NATIVE_WIFI
  (void)esp_event_handler_register(EH_HOST_EVENT, ESP_EVENT_ANY_ID, on_hosted_event, nullptr);
#endif
  const esp_err_t ip_event = esp_event_handler_register(
      IP_EVENT, IP_EVENT_STA_GOT_IP, on_ip_event, nullptr);
  if (ip_event != ESP_OK) { g_failure_stage = "ip_event"; g_failure_code = ip_event; return false; }
  const esp_err_t wifi_mode = esp_wifi_set_mode(WIFI_MODE_STA);
  if (wifi_mode != ESP_OK) { g_failure_stage = "wifi_mode"; g_failure_code = wifi_mode; return false; }
  const esp_err_t wifi_start = esp_wifi_start();
  if (wifi_start != ESP_OK) { g_failure_stage = "wifi_start"; g_failure_code = wifi_start; return false; }
  // Modem sleep (the default) lets the radio doze between beacons, which throttles sustained
  // transfers; a failure here only costs speed, never the link.
  const esp_err_t power_save = esp_wifi_set_ps(WIFI_PS_NONE);
  if (power_save != ESP_OK) ESP_LOGW("orcsdr_wifi", "esp_wifi_set_ps(NONE) failed: %s", esp_err_to_name(power_save));
  g_started = true;
  apply_max_tx_power();   // re-applied on every start, so a C6 restart keeps the cap
  return true;
}

// C6 transmit-power cap in 0.25 dBm units (8..84); 0 = the C6's own maximum. Set by the adaptive policy in
// c6_tx_policy and re-applied on every Wi-Fi start, so a C6 that restarted keeps its cap.
static std::atomic<int8_t> g_max_tx_qdbm{0};
static int8_t g_applied_qdbm = 0;
void apply_max_tx_power() {
  const int8_t cap = g_max_tx_qdbm.load(std::memory_order_relaxed);
  if (!g_started || (cap == 0 && g_applied_qdbm == 0)) return;   // never capped: leave the C6 exactly as before
  // 84 (21 dBm) is the C6's ceiling, so "no cap" is applied as 84: it restores full power after a cap was lifted.
  const int8_t want = cap == 0 ? 84 : cap;
  const esp_err_t set = esp_wifi_set_max_tx_power(want);
  int8_t readback = 0;
  const esp_err_t got = esp_wifi_get_max_tx_power(&readback);
  if (cap != g_applied_qdbm || set != ESP_OK)
    printf("RTL_WIFI_TXPWR cap_qdbm=%d result=%s readback_qdbm=%d (%s)\n", cap, esp_err_to_name(set), readback,
           esp_err_to_name(got));
  if (set == ESP_OK) g_applied_qdbm = cap;
}
void set_max_tx_power_qdbm(int8_t cap, bool apply_now) {
  g_max_tx_qdbm.store(cap, std::memory_order_relaxed);
  if (apply_now) apply_max_tx_power();
}
uint32_t c6_init_count() { return g_cp_init_count.load(std::memory_order_acquire); }
int32_t c6_last_reset_reason() { return g_cp_reset_reason.load(std::memory_order_acquire); }

void stop() { if (g_started) { esp_wifi_disconnect(); esp_wifi_stop(); } g_started = false; g_connected.store(false, std::memory_order_release); }
bool begin_scan() {
  if (!g_started) return false;
  g_scan_done.store(false, std::memory_order_release);
  const esp_err_t result = esp_wifi_scan_start(nullptr, false);
  if (result == ESP_OK) return true;
  ESP_LOGE("orcsdr_wifi", "scan start failed: %s", esp_err_to_name(result));
  return false;
}
int scan_results(ScanResult* results, size_t capacity) {
  uint16_t count = 0;
  if (!g_started || !g_scan_done.load(std::memory_order_acquire) ||
      esp_wifi_scan_get_ap_num(&count) != ESP_OK) return -1;
  if (results == nullptr || capacity == 0) return count;
  const uint16_t take = static_cast<uint16_t>(count < capacity ? count : capacity);
  wifi_ap_record_t records[16]{};
  uint16_t received = take < 16 ? take : 16;
  if (esp_wifi_scan_get_ap_records(&received, records) != ESP_OK) return -1;
  g_scan_done.store(false, std::memory_order_release);
  for (uint16_t i = 0; i < received; ++i) {
    strlcpy(results[i].ssid, reinterpret_cast<const char*>(records[i].ssid), sizeof(results[i].ssid));
    memcpy(results[i].bssid, records[i].bssid, sizeof(results[i].bssid));
    results[i].rssi = records[i].rssi;
    results[i].channel = records[i].primary;
    results[i].secondary_channel_offset = records[i].second == WIFI_SECOND_CHAN_ABOVE ? 4 :
                                          records[i].second == WIFI_SECOND_CHAN_BELOW ? -4 : 0;
    strlcpy(results[i].security, security_name(records[i].authmode), sizeof(results[i].security));
    format_phy(records[i], results[i].phy, sizeof(results[i].phy));
    results[i].secure = records[i].authmode != WIFI_AUTH_OPEN;
  }
  return received;
}
uint32_t outage_remaining_s() {
  const int64_t left = g_outage_until_us.load(std::memory_order_acquire) - esp_timer_get_time();
  return left > 0 ? static_cast<uint32_t>((left + 999999) / 1000000) : 0;
}

void simulate_outage(uint32_t seconds) {
  g_outage_until_us.store(seconds ? esp_timer_get_time() + static_cast<int64_t>(seconds) * 1000000 : 0, std::memory_order_release);
  ESP_LOGW("orcsdr_wifi", "RTL_WIFI_OUTAGE seconds=%u", static_cast<unsigned>(seconds));
  if (seconds && g_started && g_connected.load(std::memory_order_acquire)) esp_wifi_disconnect();   // the access point 'goes away'
}

bool connect(const char* network, const char* password) {
  if (!g_started || !network || !*network) return false;
  wifi_config_t config{};
  // Simulated outage: ask the C6 for a network that does not exist, so it runs its real scan-and-fail path (reason 201, no AP found)
  // exactly as when an access point is gone, instead of the app skipping the radio.
  const bool simulated = outage_remaining_s() != 0;
  strlcpy(reinterpret_cast<char*>(config.sta.ssid), simulated ? "orcsdr-outage-sim" : network, sizeof(config.sta.ssid));
  strlcpy(reinterpret_cast<char*>(config.sta.password), simulated || !password ? "" : password, sizeof(config.sta.password));
  if (simulated)
    ESP_LOGW("orcsdr_wifi", "simulated outage: connecting to a network that is not there, %u s left", static_cast<unsigned>(outage_remaining_s()));
  g_failed.store(false, std::memory_order_release);
  g_connected.store(false, std::memory_order_release);
  strlcpy(g_ssid, network, sizeof(g_ssid));
  const esp_err_t set_config = esp_wifi_set_config(WIFI_IF_STA, &config);
  // ESP_FAIL / ESP_ERR_TIMEOUT here means the request reached the C6 and got no answer (5 s RPC timeout): the C6 is gone
  // (on a disturbed supply it power-on resets during transmit bursts) while the SDIO transport has not reported it yet.
  // Mark the link failed so the recovery starts now, not when some later transfer happens to fail.
  const auto silent = [](esp_err_t e) { return e == ESP_FAIL || e == ESP_ERR_TIMEOUT; };
  if (set_config != ESP_OK) {
    ESP_LOGE("orcsdr_wifi", "set_config failed: 0x%x", static_cast<unsigned>(set_config));
    if (silent(set_config)) mark_link_failed("c6_no_response");
    return false;
  }
  const esp_err_t connect = esp_wifi_connect();
  if (connect != ESP_OK) {
    ESP_LOGE("orcsdr_wifi", "connect request failed: 0x%x", static_cast<unsigned>(connect));
    if (silent(connect)) mark_link_failed("c6_no_response");
  }
  return connect == ESP_OK;
}
void disconnect() { esp_wifi_disconnect(); g_connected.store(false, std::memory_order_release); }
bool connected() { return g_connected.load(std::memory_order_acquire); }
bool connect_failed() { return g_failed.load(std::memory_order_acquire); }
const char* ssid() { return g_ssid; }
const char* ip() {
  static char snapshot[16];
  esp_ip4_addr_t address{};
  address.addr = g_ip_addr.load(std::memory_order_acquire);
  snprintf(snapshot, sizeof(snapshot), IPSTR, IP2STR(&address));
  return snapshot;
}
int16_t rssi() {
  // Called from UI refreshes: never issue the RPC over a dead link, and at
  // most every 5 s. Two consecutive failures while connected mark the link
  // failed (covers bus faults that do not post a transport event).
  static int16_t cached = 0;
  static uint32_t last_ms = 0;
  static uint8_t failures = 0;
  if (g_link_failed.load(std::memory_order_acquire) ||
      !g_connected.load(std::memory_order_acquire)) return 0;
  const uint32_t now = static_cast<uint32_t>(esp_log_timestamp());
  if (last_ms != 0 && now - last_ms < 5000) return cached;
  last_ms = now;
  wifi_ap_record_t ap{};
  if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
    failures = 0;
    cached = ap.rssi;
  } else if (++failures >= 2) {
    mark_link_failed("rpc_timeouts");
  }
  return cached;
}
bool link_details(LinkDetails* out) {
  if (out == nullptr || g_link_failed.load(std::memory_order_acquire) ||
      !g_connected.load(std::memory_order_acquire)) return false;
  wifi_ap_record_t ap{};
  if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return false;
  wifi_ps_type_t ps = WIFI_PS_NONE;
  wifi_bandwidth_t bandwidth = WIFI_BW20;  // IDF 6 renamed WIFI_BW_HT20
  (void)esp_wifi_get_ps(&ps);
  (void)esp_wifi_get_bandwidth(WIFI_IF_STA, &bandwidth);
  *out = {ap.rssi, ap.primary, static_cast<uint8_t>(ap.second), ap.phy_11b != 0, ap.phy_11g != 0,
          ap.phy_11n != 0, ap.phy_11ax != 0, static_cast<int>(ps), static_cast<int>(bandwidth)};
  return true;
}
bool link_failed() { return g_link_failed.load(std::memory_order_acquire); }
void note_start_failure() {
  if (strcmp(g_failure_stage, "hosted_init") == 0 || strcmp(g_failure_stage, "hosted_connect") == 0 ||
      strcmp(g_failure_stage, "version") == 0)
    mark_link_failed(g_failure_stage);
}
// esp_hosted_deinit() can block forever. Seen 2026-11-22 on COM17: the C6 browned out during its boot, so it never sent
// its transport INIT; ESP-Hosted's sdio_write task waits for that INIT in a loop that does not check for shutdown
// (eh_host_bus_sdio.c sdio_write_task), and deinit joins that task with no timeout. Called from the main loop, that froze
// the screen, touch and receiver until a power-cycle. So deinit runs in a helper task and the main loop waits at most
// kDeinitTimeoutMs. A helper that never returns keeps ESP-Hosted's lifecycle lock, so Wi-Fi cannot be re-initialised
// until the Tab5 restarts: link_wedged() reports that, and later recoveries return at once instead of blocking again.
namespace {
constexpr uint32_t kDeinitTimeoutMs = 5000;
enum : int { kDeinitIdle = 0, kDeinitRunning = 1, kDeinitDone = 2 };
std::atomic<int> g_deinit_state{kDeinitIdle};
std::atomic<int> g_deinit_result{0};
void deinit_worker(void*) {
#if ORCSDR_NATIVE_WIFI
  (void)esp_wifi_stop();
  g_deinit_result.store(esp_wifi_deinit(), std::memory_order_release);
#else
  g_deinit_result.store(esp_hosted_deinit(), std::memory_order_release);
#endif
  g_deinit_state.store(kDeinitDone, std::memory_order_release);
  vTaskDeleteWithCaps(nullptr);
}
// Returns true with *result set when deinit finished; false when it timed out (or the helper could not start).
bool hosted_deinit_bounded(int* result) {
  const bool fresh = g_deinit_state.load(std::memory_order_acquire) == kDeinitIdle;
  if (fresh) {
    g_deinit_state.store(kDeinitRunning, std::memory_order_release);
    if (xTaskCreatePinnedToCoreWithCaps(deinit_worker, "wifi_deinit", 4096, nullptr, 5, nullptr, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
      g_deinit_state.store(kDeinitIdle, std::memory_order_release);
      ESP_LOGE("orcsdr_wifi", "RTL_WIFI_LINK_RECOVERY deinit_task=failed");
      return false;
    }
  }
  // Not fresh: an earlier timed-out deinit is still blocked (or has since finished). Never start a second one, and do
  // not stall the caller again: only take its result if it is already done.
  const TickType_t start = xTaskGetTickCount();
  const TickType_t wait = fresh ? pdMS_TO_TICKS(kDeinitTimeoutMs) : 0;
  while (g_deinit_state.load(std::memory_order_acquire) != kDeinitDone) {
    if (xTaskGetTickCount() - start >= wait) {
      ESP_LOGE("orcsdr_wifi", "RTL_WIFI_LINK_WEDGED reason=hosted_deinit_timeout wait_ms=%u (restart the Tab5 to restore Wi-Fi)",
               static_cast<unsigned>(fresh ? kDeinitTimeoutMs : 0u));
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  *result = g_deinit_result.load(std::memory_order_acquire);
  g_deinit_state.store(kDeinitIdle, std::memory_order_release);
  return true;
}
}  // namespace

bool link_wedged() { return g_deinit_state.load(std::memory_order_acquire) == kDeinitRunning; }

bool begin_link_recovery() {
  if (connect_pending()) return false;   // shutting down under a connect in progress would block; try again later
  g_link_recovering.store(true, std::memory_order_release);
  // No esp_wifi_stop()/disconnect(): over a dead link each RPC blocks 5 s.
  int deinit = 0;
  if (!hosted_deinit_bounded(&deinit)) {
    g_link_recovering.store(false, std::memory_order_release);
    return false;
  }
  ESP_LOGW("orcsdr_wifi", "link recovery: esp_hosted_deinit=%d", deinit);
  if (deinit == 0) forget_connect();   // a result from before the shutdown must not stand in for a new connect
  if (deinit != 0) {
    // Lifecycle lock timeout/error: teardown did not run, so re-init would
    // fail on the same lock. Leave the link marked failed and retry later.
    g_link_recovering.store(false, std::memory_order_release);
    return false;
  }
  // Without esp_wifi_stop() the STA netif is still added to lwIP; the next
  // WIFI_EVENT_STA_START would add it again (netif_add assert). Recreate it.
  if (g_sta_netif != nullptr) {
    esp_netif_destroy_default_wifi(g_sta_netif);
    g_sta_netif = nullptr;
  }
  g_ip_addr.store(0, std::memory_order_release);
  g_started = false;
  g_hosted_transport_ready = false;
  g_versions_match = false;
  g_connected.store(false, std::memory_order_release);
  g_failed.store(false, std::memory_order_release);
  g_link_failed.store(false, std::memory_order_release);
  return true;
}
void end_link_recovery() { g_link_recovering.store(false, std::memory_order_release); }
bool hosted_versions_match() { return g_versions_match; }
const char* hosted_c6_version() { return g_c6_version; }
bool hosted_transport_ready() { return g_hosted_transport_ready && !link_failed(); }
const char* hosted_failure_stage() { return g_failure_stage; }
int32_t hosted_failure_code() { return g_failure_code; }
C6UpdateStatus c6_update_status() {
  C6UpdateStatus snapshot{};
  portENTER_CRITICAL(&g_update_lock);
  snapshot = g_update_status;
  portEXIT_CRITICAL(&g_update_lock);
  return snapshot;
}
const char* c6_update_state_name(C6UpdateState state) {
  switch (state) {
    case C6UpdateState::unreachable: return "unreachable";
    case C6UpdateState::current: return "current";
    case C6UpdateState::optional: return "optional";
    case C6UpdateState::ready: return "ready";
    case C6UpdateState::updating: return "updating";
    case C6UpdateState::failed: return "failed";
    case C6UpdateState::rebooting: return "rebooting";
    default: return "unavailable";
  }
}
bool begin_c6_update(bool allow_current_for_orcdial) {
  const C6UpdateStatus status = c6_update_status();
  const bool eligible = status.state == C6UpdateState::ready
      || status.state == C6UpdateState::optional
#if ORCSDR_ORCDIAL
      || (allow_current_for_orcdial && status.state == C6UpdateState::current)
#endif
      ;
  if (!hosted_transport_ready() || !status.image_embedded || !eligible)
    return false;
  set_update_status(C6UpdateState::updating, 0, "starting");
  if (xTaskCreate(c6_update_task, "c6_ota", 4096, reinterpret_cast<void*>(static_cast<uintptr_t>(status.state)), 4,
                  nullptr) != pdPASS) {
    update_fail("task_create", ESP_ERR_NO_MEM);
    return false;
  }
  ESP_LOGI("orcsdr_wifi", "RTL_WIFI_C6_UPDATE state=starting target=3.0.6");
  return true;
}
}  // namespace orcsdr::wifi

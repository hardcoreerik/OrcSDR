#include "rtl_acq_link.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>

#include "dv_radio.hpp"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_store.hpp"

namespace orcsdr::rtl_acq {
namespace {

constexpr uint32_t kMagic = 0x41435131u;       // "ACQ1": a stored copy is only trusted with this and valid values
constexpr uint8_t kBootLimit = 3;              // lab settings are dropped after this many boots without a STATUS
constexpr size_t kSlots = 8, kRecords = 256;

struct Saved { uint32_t magic; Config config; };
Saved g_saved{};                               // copy of the stored lab settings: what the next boot will use
bool g_unconfirmed = false;                    // this boot runs stored settings nobody has asked about yet

struct State {                                 // PSRAM
  dv_acq::BlockInfo slot[kSlots];
  Retune record[kRecords];
  Retune copy[kRecords];
  int32_t scratch[kRecords];
};

Config g_active;
State* g_state = nullptr;
std::atomic<bool> g_metadata{false};
esp_err_t g_configure_error = ESP_OK;

// Driver delivery task.
dv_acq::BlockInfo g_pending;
esp_rtl_sdr_iq_block_t g_block;
uint64_t g_generation = 0;
bool g_open = false;                           // a retune record is waiting for its first block past the guard
Retune g_open_record;
int64_t g_open_asked = 0;
uint32_t g_flags_seen = 0, g_last_flags = 0, g_center = 0;
uint64_t g_epoch = 0, g_blocks = 0, g_failed = 0, g_usb_errors = 0, g_known_lost = 0;

// DSP task.
const dv_acq::BlockInfo* g_selected = nullptr;

portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
int64_t g_requested_us = 0, g_applying_us = 0, g_paired_us = 0;   // application request and the driver call it led to
uint32_t g_applying_hz = 0;
uint32_t g_count = 0, g_next = 0, g_unfinished = 0;

Config saved() {
  return g_saved.magic == kMagic && valid(g_saved.config) ? g_saved.config : Config{};
}

// Flash, not RTC memory: OrcSDR turns a software restart into a watchdog reset, which clears RTC memory.
void write_saved() {
  NvsStore store;
  if (!store.begin("rtl_acq")) return;
  if (g_saved.magic == kMagic) store.put_bytes("lab", &g_saved, sizeof(g_saved));
  else store.remove("lab");
  store.put_u8("boots", 0);
}

// At install. A setting that keeps the receiver or the board from coming up must not survive for ever.
void read_saved() {
  NvsStore store;
  g_saved = {};
  if (!store.begin("rtl_acq") || store.get_bytes("lab", &g_saved, sizeof(g_saved)) != sizeof(g_saved) ||
      g_saved.magic != kMagic || !valid(g_saved.config)) {
    g_saved = {};
    return;
  }
  const uint8_t boots = store.get_u8("boots", 0);
  if (boots >= kBootLimit) {
    g_saved = {};
    store.remove("lab");
    std::printf("RTL_ACQ stored settings dropped after %u unconfirmed boots%c", static_cast<unsigned>(boots), 10);
    return;
  }
  store.put_u8("boots", static_cast<uint8_t>(boots + 1));
  g_unconfirmed = true;
}

void confirm() {
  if (!g_unconfirmed) return;
  g_unconfirmed = false;
  NvsStore store;
  if (store.begin("rtl_acq")) store.put_u8("boots", 0);
}

int32_t span(int64_t from, int64_t to) {
  return from > 0 && to >= from && to - from < 100000000 ? static_cast<int32_t>(to - from) : -1;
}

void store(const Retune& r) {
  portENTER_CRITICAL(&g_mux);
  g_state->record[g_next] = r;
  g_next = (g_next + 1) % kRecords;
  if (g_count < kRecords) ++g_count;
  portEXIT_CRITICAL(&g_mux);
}

void time_block(const esp_rtl_sdr_sample_meta_t& m) {
  const int64_t observed = esp_timer_get_time();
  if (m.tuning_generation != g_generation) {
    g_generation = m.tuning_generation;
    if (g_open) { store(g_open_record); ++g_unfinished; g_open = false; }
    const esp_rtl_sdr_retune_timing_t& t = m.retune_timing;
    if (t.apply_started_us == 0 || m.center_frequency_hz == 0) return;          // a start, or a failed control
    portENTER_CRITICAL(&g_mux);
    int64_t asked = 0, call = 0;
    if (g_applying_hz == m.center_frequency_hz && g_applying_us <= t.apply_started_us) { call = g_applying_us; asked = g_paired_us; }
    portEXIT_CRITICAL(&g_mux);
    Retune r;
    for (int32_t& v : r.us) v = -1;
    r.combined_bandwidth = t.combined_bandwidth;
    r.us[kQueue] = span(asked ? asked : call, t.apply_started_us);
    r.us[kDrain] = span(t.apply_started_us, t.transfers_drained_us);
    r.us[kTuner] = span(t.transfers_drained_us, t.tuner_done_us);
    r.us[kFrontend] = span(t.tuner_done_us, t.frontend_done_us);
    r.us[kFifo] = span(t.frontend_done_us, t.fifo_done_us);
    r.us[kResume] = span(t.resume_requested_us, t.first_observed_us);
    g_open_asked = asked ? asked : (call ? call : t.apply_started_us);
    r.us[kFirstIq] = span(g_open_asked, t.first_observed_us);
    g_open_record = r;
    g_open = true;
  }
  if (g_open && (g_active.guard_us == 0 || (m.flags & ESP_RTL_SDR_ACQ_GUARD_PASSED))) {
    g_open_record.us[kGuardIq] = span(g_open_asked, observed);
    store(g_open_record);
    g_open = false;
  }
}

dv_acq::BlockInfo reduce(const esp_rtl_sdr_sample_meta_t& m) {
  dv_acq::BlockInfo b;
  b.valid = true;
  b.epoch = m.epoch;
  b.generation = m.tuning_generation;
  b.center_hz = m.center_frequency_hz;
  b.error = (m.flags & (ESP_RTL_SDR_ACQ_CONTROL_FAILED | ESP_RTL_SDR_ACQ_USB_ERROR | ESP_RTL_SDR_ACQ_DISCONNECTED)) != 0;
  b.settling = (m.flags & ESP_RTL_SDR_ACQ_SETTLING) != 0;
  b.guard_passed = (m.flags & ESP_RTL_SDR_ACQ_GUARD_PASSED) != 0;
  b.loss = (m.flags & (ESP_RTL_SDR_ACQ_KNOWN_LOSS | ESP_RTL_SDR_ACQ_UNKNOWN_LOSS)) != 0 &&
           (m.flags & ESP_RTL_SDR_ACQ_EPOCH_START) == 0;
  return b;
}

void report(WriteLine write) {
  char line[400];
  print("RTL_DV_ACQ active", g_active, line, sizeof(line));
  write(line);
  print("RTL_DV_ACQ next_boot", saved(), line, sizeof(line));
  write(line);
  const dv_radio::AcqStatus a = dv_radio::acq_status();
  std::snprintf(line, sizeof(line),
                "RTL_DV_ACQ_STATE metadata_on=%d configure=%s blocks=%llu epoch=%llu generation=%llu center=%lu flags=0x%05lx "
                "flags_seen=0x%05lx failed_controls=%llu usb_errors=%llu known_lost=%llu internal_free=%u",
                g_metadata.load() ? 1 : 0, esp_err_to_name(g_configure_error), static_cast<unsigned long long>(g_blocks),
                static_cast<unsigned long long>(g_epoch), static_cast<unsigned long long>(g_generation),
                static_cast<unsigned long>(g_center), static_cast<unsigned long>(g_last_flags),
                static_cast<unsigned long>(g_flags_seen), static_cast<unsigned long long>(g_failed),
                static_cast<unsigned long long>(g_usb_errors), static_cast<unsigned long long>(g_known_lost),
                static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
  write(line);
  std::snprintf(line, sizeof(line),
                "RTL_DV_ACQ_GATE used=%d expected=%lu landed=%d accepted=%lu wrong_center=%lu uncertain=%lu errors=%lu "
                "settling=%lu landings=%lu generations=%lu side_epochs=%lu losses=%lu land_ms_last=%lu land_ms_avg=%lu",
                a.metadata ? 1 : 0, static_cast<unsigned long>(a.expected_hz), a.landed ? 1 : 0,
                static_cast<unsigned long>(a.counts.accepted), static_cast<unsigned long>(a.counts.wrong_center),
                static_cast<unsigned long>(a.counts.uncertain), static_cast<unsigned long>(a.counts.errors),
                static_cast<unsigned long>(a.counts.settling), static_cast<unsigned long>(a.counts.landings),
                static_cast<unsigned long>(a.counts.generations), static_cast<unsigned long>(a.counts.side_epochs),
                static_cast<unsigned long>(a.counts.losses), static_cast<unsigned long>(a.land_ms_last),
                static_cast<unsigned long>(a.land_ms_avg));
  write(line);
}

void timing(bool dump, WriteLine write) {
  if (!g_state) { write("RTL_DV_ACQ_ERROR no receiver installed"); return; }
  portENTER_CRITICAL(&g_mux);
  const uint32_t n = g_count, next = g_next, unfinished = g_unfinished;
  std::memcpy(g_state->copy, g_state->record, sizeof(Retune) * kRecords);
  portEXIT_CRITICAL(&g_mux);
  char line[256];
  uint32_t combined = 0;
  for (uint32_t i = 0; i < n; ++i) combined += g_state->copy[i].combined_bandwidth ? 1 : 0;
  std::snprintf(line, sizeof(line), "RTL_DV_ACQ_TIMING retunes=%lu kept=%u unfinished=%lu combined_bandwidth=%lu unit=us",
                static_cast<unsigned long>(n), static_cast<unsigned>(kRecords), static_cast<unsigned long>(unfinished),
                static_cast<unsigned long>(combined));
  write(line);
  if (dump) {
    for (uint32_t i = 0; i < n; ++i) {
      const Retune& r = g_state->copy[n < kRecords ? i : (next + i) % kRecords];
      std::snprintf(line, sizeof(line), "RTL_DV_ACQ_ROW i=%lu queue=%ld drain=%ld tuner=%ld frontend=%ld fifo=%ld "
                    "resume_to_iq=%ld request_to_iq=%ld request_to_guard=%ld combined=%d",
                    static_cast<unsigned long>(i), static_cast<long>(r.us[0]), static_cast<long>(r.us[1]),
                    static_cast<long>(r.us[2]), static_cast<long>(r.us[3]), static_cast<long>(r.us[4]),
                    static_cast<long>(r.us[5]), static_cast<long>(r.us[6]), static_cast<long>(r.us[7]),
                    r.combined_bandwidth ? 1 : 0);
      write(line);
      if (i % 8 == 7) vTaskDelay(1);
    }
  }
  for (unsigned p = 0; p < kPhases; ++p) {
    const Spread s = spread(g_state->copy, n, p, g_state->scratch);
    std::snprintf(line, sizeof(line), "RTL_DV_ACQ_PHASE name=%s n=%lu min=%ld median=%ld p95=%ld p99=%ld max=%ld",
                  kPhaseNames[p], static_cast<unsigned long>(s.n), static_cast<long>(s.min), static_cast<long>(s.median),
                  static_cast<long>(s.p95), static_cast<long>(s.p99), static_cast<long>(s.max));
    write(line);
  }
  write("RTL_DV_ACQ_END");
}

}  // namespace

void before_install(esp_rtl_sdr_config_t& cfg) {
  read_saved();
  g_active = saved();
  cfg.transfer_bytes = g_active.xfer_bytes;
  cfg.transfer_count = g_active.xfer_count;
  cfg.retune_drain_grace_ms = g_active.grace_ms;
}

void after_install(esp_rtl_sdr_handle_t handle) {
  if (!g_state) g_state = static_cast<State*>(heap_caps_calloc(1, sizeof(State), MALLOC_CAP_SPIRAM));
  g_metadata = false;
  g_generation = 0;
  g_open = false;
  if (!g_state || !g_active.metadata) return;
  esp_rtl_sdr_acquisition_config_t acq;
  esp_rtl_sdr_acquisition_config_default(&acq);
  acq.enabled = true;
  acq.quality_stride_pairs = 0;
  acq.settling_guard_us = g_active.guard_us;
  g_configure_error = esp_rtl_sdr_configure_acquisition(handle, &acq);
  g_metadata = g_configure_error == ESP_OK;
  std::printf("RTL_ACQ configure=%s guard_us=%lu grace_ms=%lu xfer=%lux%lu\n", esp_err_to_name(g_configure_error),
              static_cast<unsigned long>(g_active.guard_us), static_cast<unsigned long>(g_active.grace_ms),
              static_cast<unsigned long>(g_active.xfer_count), static_cast<unsigned long>(g_active.xfer_bytes));
}

uint32_t min_interval_ms() { return g_active.interval_ms; }
bool guard_configured() { return g_metadata.load(std::memory_order_relaxed) && g_active.guard_us != 0; }

uint32_t applied_center(uint32_t requested_hz) {
  uint32_t hz = requested_hz;
  return esp_rtl_sdr_normalize_frequency(requested_hz, &hz) ? hz : requested_hz;
}

void note_request() {
  const int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&g_mux);
  g_requested_us = now;
  portEXIT_CRITICAL(&g_mux);
}

void note_apply(uint32_t frequency_hz) {
  const int64_t now = esp_timer_get_time();
  const uint32_t hz = applied_center(frequency_hz);
  portENTER_CRITICAL(&g_mux);
  // A request older than the previous driver call already led to that call.
  g_paired_us = g_requested_us > g_applying_us ? g_requested_us : 0;
  g_applying_us = now;
  g_applying_hz = hz;
  portEXIT_CRITICAL(&g_mux);
}

const esp_rtl_sdr_iq_block_t* block(esp_rtl_sdr_event_t event, const void* payload) {
  if (!g_metadata.load(std::memory_order_relaxed)) {
    if (event != ESP_RTL_SDR_EVT_IQ_BLOCK) return nullptr;
    g_pending = {};
    return static_cast<const esp_rtl_sdr_iq_block_t*>(payload);
  }
  if (event != ESP_RTL_SDR_EVT_IQ_BLOCK_EX || !payload) return nullptr;
  const auto* ex = static_cast<const esp_rtl_sdr_iq_block_ex_t*>(payload);
  const esp_rtl_sdr_sample_meta_t& m = ex->metadata;
  ++g_blocks;
  g_epoch = m.epoch;
  g_center = m.center_frequency_hz;
  g_last_flags = m.flags;
  g_flags_seen |= m.flags;
  if (m.flags & ESP_RTL_SDR_ACQ_CONTROL_FAILED) ++g_failed;
  if (m.flags & ESP_RTL_SDR_ACQ_USB_ERROR) ++g_usb_errors;
  g_known_lost += m.known_lost_samples;
  time_block(m);
  g_pending = reduce(m);
  g_block = {};
  g_block.data = const_cast<uint8_t*>(ex->data);
  g_block.bytes = ex->bytes;
  g_block.frequency_hz = m.center_frequency_hz;
  g_block.sample_rate_sps = m.programmed_rate_sps;
  g_block.host_timestamp_us = m.host_timestamp_us;
  return &g_block;
}

void stamp(uint8_t slot) { if (g_state) g_state->slot[slot % kSlots] = g_pending; }
void stamp_none(uint8_t slot) { if (g_state) g_state->slot[slot % kSlots] = {}; }
void select(uint8_t slot) { g_selected = g_state ? &g_state->slot[slot % kSlots] : nullptr; }

bool current(dv_acq::BlockInfo* out) {
  if (!g_selected || !g_selected->valid) return false;
  *out = *g_selected;
  return true;
}

bool command(const char* arg, WriteLine write) {
  while (*arg == ' ') ++arg;
  if (*arg == '\0' || std::strcmp(arg, "STATUS") == 0) { confirm(); report(write); return true; }
  if (std::strcmp(arg, "TIMING") == 0 || std::strcmp(arg, "TIMING DUMP") == 0) { timing(arg[6] != '\0', write); return true; }
  if (std::strcmp(arg, "RESET") == 0) {
    portENTER_CRITICAL(&g_mux);
    g_count = g_next = g_unfinished = 0;
    portEXIT_CRITICAL(&g_mux);
    g_flags_seen = 0;
    write("RTL_DV_ACQ reset ok");
    return true;
  }
  if (std::strcmp(arg, "DEFAULT") == 0) {
    g_saved = {};
    write_saved();
    write("RTL_DV_ACQ default ok; takes effect after APPLY");
    return true;
  }
  if (std::strncmp(arg, "SET ", 4) == 0) {
    Config next;
    if (!parse(arg + 4, saved(), &next)) {
      write("RTL_DV_ACQ_ERROR use SET metadata=0|1 grace=0..800 guard=0..1000000 bytes=512..32768 count=2..8 interval=0..2000");
      return true;
    }
    g_saved.config = next;
    g_saved.magic = kMagic;
    write_saved();
    char line[200];
    print("RTL_DV_ACQ next_boot", next, line, sizeof(line));
    write(line);
    return true;
  }
  if (std::strcmp(arg, "APPLY") == 0) {
    write("RTL_DV_ACQ apply: restarting");
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
    return true;
  }
  write("RTL_DV_ACQ_ERROR use STATUS|TIMING [DUMP]|RESET|SET ...|DEFAULT|APPLY");
  return true;
}

}  // namespace orcsdr::rtl_acq

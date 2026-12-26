// RF Lab session logic for the CoreP4X view: the action queue, measurement runs, reference, recipes and the SD records.
// Included by rf_lab_compact.cpp inside orcsdr::rf_lab's unnamed namespace. The functions are the ones in rf_lab.cpp,
// with the captured screen size taken from kScreenW/kScreenH, so rf_lab.cpp can include this file in place of its copy.

constexpr uint32_t kBiasHoldMs = 2000;
constexpr size_t kActionCapacity = 32;
constexpr size_t kMaxReadings = 3600;

// PSRAM variables start zeroed whatever their initialisers say. Only Runtime::sound_enabled and the Snapshot levels have
// other defaults; set_runtime() and initialize() set those before use.

std::atomic<bool> g_active{false};
ORCSDR_EXT_RAM_OBJECT(Runtime, g_runtime);
ORCSDR_EXT_RAM_OBJECT(Runtime, g_initial);
portMUX_TYPE g_runtime_mux = portMUX_INITIALIZER_UNLOCKED;
Page g_page = Page::live;
uint8_t g_origin_screen = 0, g_origin_tab = 0;
bool g_keep_settings = false;
bool g_dirty = true;   // a value on screen may have changed; the view repaints only the widgets that did
uint32_t g_last_draw_ms = 0;
uint32_t g_last_revision = 0;
// PSRAM (~24 KB): a UI copy refreshed from rf_analysis every 100 ms. PSRAM
// starts zeroed, so initialize() gives it its defaults (-160 dBFS levels)
// once at boot, before enter() or an RTL_LAB command can read it.
ORCSDR_EXT_RAM_OBJECT(rf_analysis::Snapshot, g_snapshot);
EXT_RAM_BSS_ATTR Action g_actions[kActionCapacity]{};
size_t g_action_read = 0, g_action_write = 0;
bool g_pressed = false;
int32_t g_press_x = 0, g_press_y = 0;
uint32_t g_press_ms = 0;
bool g_bias_ack = false;
bool g_bias_hold_fired = false;
EXT_RAM_BSS_ATTR char g_message[96]{};
uint32_t g_message_until_ms = 0;
uint32_t g_bias_cli_ack_until_ms = 0;
storage::FileSystem* g_filesystem = nullptr;

struct Reference {
  bool configured = false;
  bool calibrated = false;
  uint32_t frequency_hz = 0;
  float source_dbm = 0;
  float path_loss_db = 0;
  float tolerance_db = 0;
  float dbm_offset = 0;
  Runtime calibration_runtime{};
  char note[64]{};
};

struct Reading {
  uint32_t elapsed_ms = 0;
  uint32_t frequency_hz = 0;
  uint32_t effective_sps = 0;
  float peak_dbfs = -160;
  float peak_offset_hz = 0;
  float noise_dbfs = -160;
  float snr_db = 0;
  float channel_power_dbfs = -160;
  float occupied_bandwidth_hz = 0;
  float clipping_percent = 0;
  float dc_i = 0, dc_q = 0, iq_imbalance_db = 0;
  bool source_available = false;
  bool marker = false;
  char note[48]{};
};

struct SaveJob {
  Reading* readings = nullptr;
  size_t count = 0;
  uint16_t* screen = nullptr;
  Runtime runtime{};
  Reference reference{};
  uint32_t started_ms = 0;
  uint32_t stopped_ms = 0;
  char id[32]{};
  char result[32]{};
};

ORCSDR_EXT_RAM_OBJECT(Reference, g_reference);
Reading* g_readings = nullptr;
size_t g_reading_count = 0;
bool g_run_active = false;
bool g_run_paused = false;
uint32_t g_run_started_ms = 0;
uint32_t g_run_duration_ms = 0;
uint32_t g_last_reading_ms = 0;
char g_pending_marker[48]{};
ORCSDR_EXT_RAM_OBJECT(SaveJob, g_save_job);
std::atomic<bool> g_save_pending{false};
std::atomic<bool> g_save_busy{false};
std::atomic<bool> g_save_ok{false};
std::atomic<bool> g_save_finished{false};
TaskHandle_t g_save_task = nullptr;
EXT_RAM_BSS_ATTR char g_recent_ids[8][32]{};
EXT_RAM_BSS_ATTR char g_recent_results[8][32]{};
size_t g_recent_count = 0;
uint32_t g_session_sequence = 0;
bool g_last_source_available = false;
bool g_source_state_known = false;
uint32_t g_loss_revision = 0;
char g_recipe[32]{"NONE"};
char g_recipe_status[64]{"IDLE"};
uint32_t g_recipe_usb_overruns = 0;
uint32_t g_recipe_consumer_drops = 0;
float g_bias_volts[3]{};
uint8_t g_bias_stage = 0;

void message(const char* value) {
  strlcpy(g_message, value, sizeof(g_message));
  g_message_until_ms = millis() + 3500;
  g_dirty = true;
}

bool queue(ActionKind kind, int32_t value) {
  const size_t next = (g_action_write + 1) % kActionCapacity;
  if (next == g_action_read) return false;
  g_actions[g_action_write] = {kind, value};
  g_action_write = next;
  return true;
}

bool pending_bias_enable() {
  bool pending = false;
  for (size_t i = g_action_read; i != g_action_write; i = (i + 1) % kActionCapacity) {
    if (g_actions[i].kind == ActionKind::bias_tee) pending = g_actions[i].value != 0;
  }
  return pending;
}

bool safe_note(const char* value) {
  if (!value || strlen(value) >= sizeof(g_pending_marker)) return false;
  for (const char* p = value; *p; ++p)
    if (*p < 32 || *p > 126 || *p == '"' || *p == '\\' || *p == ',') return false;
  return true;
}

bool write_hashed(File& file, orcsdr_sha256_context& sha, const void* data,
                  size_t bytes) {
  return file.write(static_cast<const uint8_t*>(data), bytes) == bytes &&
         orcsdr_sha256_update(&sha, static_cast<const uint8_t*>(data), bytes) == 0;
}

void hex_string(const uint8_t* bytes, size_t count, char* output, size_t capacity) {
  if (!bytes || !output || capacity < count * 2 + 1) return;
  for (size_t i = 0; i < count; ++i) snprintf(output + i * 2, 3, "%02x", bytes[i]);
}

void json_sanitize(const char* input, char* output, size_t capacity) {
  if (!output || !capacity) return;
  size_t written = 0;
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(input ? input : "");
       *p && written + 1 < capacity; ++p)
    output[written++] = (*p >= 32 && *p <= 126 && *p != '"' && *p != '\\')
                            ? static_cast<char>(*p)
                            : '_';
  output[written] = '\0';
}

bool begin_part(const char* path, char* part, size_t part_size, File* file) {
  if (!g_filesystem || !path || !part || !file ||
      snprintf(part, part_size, "%s.part", path) >= static_cast<int>(part_size)) return false;
  g_filesystem->remove(part);
  *file = g_filesystem->open(part, FILE_WRITE, true);
  if (!*file) *file = g_filesystem->open(part, FILE_WRITE);
  return static_cast<bool>(*file);
}

bool finish_part(const char* part, const char* path, File* file) {
  if (!file || !*file) return false;
  file->flush();
  file->close();
  g_filesystem->remove(path);
  if (g_filesystem->rename(part, path)) return true;
  g_filesystem->remove(part);
  return false;
}

bool write_csv(const SaveJob& job, const char* directory, uint8_t hash[32]) {
  char path[112], part[120];
  snprintf(path, sizeof(path), "%s/readings.csv", directory);
  File file;
  if (!begin_part(path, part, sizeof(part), &file)) return false;
  orcsdr_sha256_context sha;
  orcsdr_sha256_init(&sha);
  bool ok = orcsdr_sha256_starts(&sha, 0) == 0;
  constexpr char header[] =
      "elapsed_ms,frequency_hz,effective_sps,peak_dbfs,peak_offset_hz,noise_dbfs,snr_db,channel_power_dbfs,occupied_bandwidth_hz,clipping_percent,dc_i,dc_q,iq_imbalance_db,source,marker,note\n";
  ok = ok && write_hashed(file, sha, header, sizeof(header) - 1);
  char line[384];
  for (size_t i = 0; ok && i < job.count; ++i) {
    const Reading& r = job.readings[i];
    const int length = snprintf(
        line, sizeof(line),
        "%lu,%lu,%lu,%.3f,%.1f,%.3f,%.3f,%.3f,%.1f,%.4f,%.5f,%.5f,%.3f,%d,%d,\"%s\"\n",
        static_cast<unsigned long>(r.elapsed_ms),
        static_cast<unsigned long>(r.frequency_hz),
        static_cast<unsigned long>(r.effective_sps), static_cast<double>(r.peak_dbfs),
        static_cast<double>(r.peak_offset_hz), static_cast<double>(r.noise_dbfs),
        static_cast<double>(r.snr_db), static_cast<double>(r.channel_power_dbfs),
        static_cast<double>(r.occupied_bandwidth_hz),
        static_cast<double>(r.clipping_percent), static_cast<double>(r.dc_i),
        static_cast<double>(r.dc_q), static_cast<double>(r.iq_imbalance_db),
        r.source_available, r.marker, r.note);
    ok = length > 0 && length < static_cast<int>(sizeof(line)) &&
         write_hashed(file, sha, line, static_cast<size_t>(length));
  }
  ok = ok && orcsdr_sha256_finish(&sha, hash) == 0;
  orcsdr_sha256_free(&sha);
  if (!ok) {
    file.close(); g_filesystem->remove(part); return false;
  }
  return finish_part(part, path, &file);
}

constexpr uint16_t unswap565(uint16_t value) {
  return static_cast<uint16_t>((value << 8) | (value >> 8));
}

void put_u16(uint8_t* out, uint16_t value) {
  out[0] = static_cast<uint8_t>(value); out[1] = static_cast<uint8_t>(value >> 8);
}

void put_u32(uint8_t* out, uint32_t value) {
  for (int i = 0; i < 4; ++i) out[i] = static_cast<uint8_t>(value >> (i * 8));
}

bool write_bmp(const SaveJob& job, const char* directory, uint8_t hash[32]) {
  if (!job.screen) return false;
  char path[112], part[120];
  snprintf(path, sizeof(path), "%s/screen.bmp", directory);
  File file;
  if (!begin_part(path, part, sizeof(part), &file)) return false;
  constexpr uint32_t header_size = 54;
  constexpr uint32_t image_bytes = kScreenPixels * 3u;
  uint8_t header[header_size]{};
  header[0] = 'B'; header[1] = 'M';
  put_u32(header + 2, header_size + image_bytes); put_u32(header + 10, header_size);
  put_u32(header + 14, 40); put_u32(header + 18, kScreenW); put_u32(header + 22, kScreenH);
  put_u16(header + 26, 1); put_u16(header + 28, 24); put_u32(header + 34, image_bytes);
  orcsdr_sha256_context sha;
  orcsdr_sha256_init(&sha);
  bool ok = orcsdr_sha256_starts(&sha, 0) == 0 &&
            write_hashed(file, sha, header, sizeof(header));
  uint8_t row[kScreenW * 3];
  for (int y = kScreenH - 1; ok && y >= 0; --y) {
    const uint16_t* source = job.screen + static_cast<size_t>(y) * kScreenW;
    for (size_t x = 0; x < kScreenW; ++x) {
      const uint16_t pixel = unswap565(source[x]);
      row[x * 3] = static_cast<uint8_t>((pixel & 0x1f) * 255 / 31);
      row[x * 3 + 1] = static_cast<uint8_t>(((pixel >> 5) & 0x3f) * 255 / 63);
      row[x * 3 + 2] = static_cast<uint8_t>(((pixel >> 11) & 0x1f) * 255 / 31);
    }
    ok = write_hashed(file, sha, row, sizeof(row));
  }
  ok = ok && orcsdr_sha256_finish(&sha, hash) == 0;
  orcsdr_sha256_free(&sha);
  if (!ok) { file.close(); g_filesystem->remove(part); return false; }
  return finish_part(part, path, &file);
}

bool write_json(const SaveJob& job, const char* directory, const uint8_t csv_hash[32],
                const uint8_t bmp_hash[32]) {
  char path[112], part[120], csv_hex[65]{}, bmp_hex[65]{}, device[48]{}, health[28]{};
  snprintf(path, sizeof(path), "%s/session.json", directory);
  hex_string(csv_hash, 32, csv_hex, sizeof(csv_hex));
  hex_string(bmp_hash, 32, bmp_hex, sizeof(bmp_hex));
  json_sanitize(job.runtime.device, device, sizeof(device));
  json_sanitize(job.runtime.health, health, sizeof(health));
  File file;
  if (!begin_part(path, part, sizeof(part), &file)) return false;
  const esp_app_desc_t* app = esp_app_get_description();
  const size_t written = file.printf(
      "{\n  \"schema_version\":1,\n  \"id\":\"%s\",\n  \"result\":\"%s\",\n"
      "  \"firmware\":\"%s\",\n  \"driver\":\"%s\",\n  \"device\":\"%s\",\n  \"health\":\"%s\",\n"
      "  \"started_ms\":%lu,\n  \"stopped_ms\":%lu,\n  \"readings\":%u,\n"
      "  \"configuration\":{\"frequency_hz\":%lu,\"sample_rate_sps\":%lu,\"ppm\":%d,\"gain_mode\":\"%s\",\"gain_tenth_db\":%d,\"rtl_agc\":%s,\"bias_tee\":%s},\n"
      "  \"stream\":{\"effective_sps\":%lu,\"usb_overruns\":%lu,\"consumer_drops\":%lu},\n"
      "  \"capabilities\":%lu,\n  \"reference\":{\"configured\":%s,\"frequency_hz\":%lu,\"source_dbm\":%.3f,\"path_loss_db\":%.3f,\"tolerance_db\":%.3f,\"calibrated\":%s,\"dbm_offset\":%.3f,\"note\":\"%s\"},\n"
      "  \"artifacts\":{\"readings.csv\":\"%s\",\"screen.bmp\":\"%s\"}\n}\n",
      job.id, job.result, app ? app->version : "unknown", job.runtime.driver_version,
      device, health, static_cast<unsigned long>(job.started_ms),
      static_cast<unsigned long>(job.stopped_ms), static_cast<unsigned>(job.count),
      static_cast<unsigned long>(job.runtime.frequency_hz),
      static_cast<unsigned long>(job.runtime.sample_rate_sps), job.runtime.ppm,
      job.runtime.gain_mode == GainMode::automatic ? "AUTO" : "MANUAL",
      job.runtime.gain_tenth_db, job.runtime.rtl_agc ? "true" : "false",
      job.runtime.bias_tee ? "true" : "false",
      static_cast<unsigned long>(job.runtime.effective_sps),
      static_cast<unsigned long>(job.runtime.usb_overruns),
      static_cast<unsigned long>(job.runtime.consumer_drops),
      static_cast<unsigned long>(job.runtime.capabilities),
      job.reference.configured ? "true" : "false",
      static_cast<unsigned long>(job.reference.frequency_hz),
      static_cast<double>(job.reference.source_dbm),
      static_cast<double>(job.reference.path_loss_db),
      static_cast<double>(job.reference.tolerance_db),
      job.reference.calibrated ? "true" : "false",
      static_cast<double>(job.reference.dbm_offset), job.reference.note, csv_hex, bmp_hex);
  if (written == 0) { file.close(); g_filesystem->remove(part); return false; }
  return finish_part(part, path, &file);
}

void save_worker(void*) {
  while (true) {
    if (!g_save_pending.exchange(false, std::memory_order_acq_rel)) {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    g_save_busy.store(true, std::memory_order_release);
    bool ok = g_filesystem && g_save_job.readings && g_save_job.screen;
    char directory[96]{};
    if (ok) {
      g_filesystem->mkdir("/orcsdr");
      g_filesystem->mkdir("/orcsdr/rf_lab");
      snprintf(directory, sizeof(directory), "/orcsdr/rf_lab/%s", g_save_job.id);
      ok = g_filesystem->mkdir(directory) || g_filesystem->exists(directory);
    }
    uint8_t csv_hash[32]{}, bmp_hash[32]{};
    if (ok) ok = write_csv(g_save_job, directory, csv_hash);
    if (ok) ok = write_bmp(g_save_job, directory, bmp_hash);
    if (ok) ok = write_json(g_save_job, directory, csv_hash, bmp_hash);
    heap_caps_free(g_save_job.readings);
    heap_caps_free(g_save_job.screen);
    g_save_job = {};
    g_save_ok.store(ok, std::memory_order_release);
    g_save_finished.store(true, std::memory_order_release);
    g_save_busy.store(false, std::memory_order_release);
  }
}

Runtime runtime() {
  Runtime copy{};
  portENTER_CRITICAL(&g_runtime_mux);
  copy = g_runtime;
  portEXIT_CRITICAL(&g_runtime_mux);
  return copy;
}

bool same_calibration_state(const Runtime& a, const Runtime& b) {
  return a.frequency_hz == b.frequency_hz &&
         a.sample_rate_sps == b.sample_rate_sps && a.ppm == b.ppm &&
         a.gain_tenth_db == b.gain_tenth_db && a.gain_mode == b.gain_mode &&
         a.rtl_agc == b.rtl_agc &&
         a.tuner_bandwidth_applied_hz == b.tuner_bandwidth_applied_hz;
}

void invalidate_calibration_if_needed(const Runtime& current) {
  if (g_reference.calibrated &&
      !same_calibration_state(current, g_reference.calibration_runtime))
    g_reference.calibrated = false;
}

Reading make_reading(uint32_t now_ms, const char* note = nullptr, bool marker = false) {
  Reading reading{};
  const Runtime r = runtime();
  reading.elapsed_ms = g_run_started_ms ? now_ms - g_run_started_ms : 0;
  reading.frequency_hz = r.frequency_hz;
  reading.effective_sps = r.effective_sps;
  reading.peak_dbfs = g_snapshot.strongest;
  reading.peak_offset_hz = g_snapshot.strongest_offset_hz;
  reading.noise_dbfs = g_snapshot.noise;
  reading.snr_db = g_snapshot.snr_db;
  reading.channel_power_dbfs = g_snapshot.channel_power_dbfs;
  reading.occupied_bandwidth_hz = static_cast<float>(g_snapshot.occupied_bandwidth_hz);
  reading.clipping_percent = g_snapshot.clipping_percent;
  reading.dc_i = g_snapshot.dc_i;
  reading.dc_q = g_snapshot.dc_q;
  reading.iq_imbalance_db = g_snapshot.iq_imbalance_db;
  reading.source_available = r.source_available;
  reading.marker = marker;
  if (note) strlcpy(reading.note, note, sizeof(reading.note));
  return reading;
}

bool start_run(uint32_t seconds, const char* label = "RUN") {
  if (!g_filesystem || g_run_active || g_save_busy.load(std::memory_order_acquire) ||
      g_save_pending.load(std::memory_order_acquire)) return false;
  g_readings = static_cast<Reading*>(heap_caps_calloc(
      kMaxReadings, sizeof(Reading), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_readings) return false;
  g_reading_count = 0;
  g_run_active = true;
  g_run_paused = false;
  g_run_started_ms = millis();
  g_run_duration_ms = seconds ? seconds * 1000u : 0;
  g_last_reading_ms = 0;
  strlcpy(g_pending_marker, label, sizeof(g_pending_marker));
  g_dirty = true;
  return true;
}

void cancel_run() {
  heap_caps_free(g_readings);
  g_readings = nullptr;
  g_reading_count = 0;
  g_run_active = false;
  g_run_paused = false;
  g_run_duration_ms = 0;
  strlcpy(g_recipe, "NONE", sizeof(g_recipe));
  strlcpy(g_recipe_status, "CANCELLED", sizeof(g_recipe_status));
  g_dirty = true;
}

bool capture_screen(uint16_t** output) {
  if (!output) return false;
  auto* pixels = static_cast<uint16_t*>(heap_caps_malloc(
      kScreenPixels * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!pixels) return false;
  constexpr int rows = 8;
  for (int y = 0; y < kScreenH; y += rows)
    M5.Display.readRect(0, y, kScreenW, std::min(rows, kScreenH - y),
                        pixels + static_cast<size_t>(y) * kScreenW);
  *output = pixels;
  return true;
}

bool finish_run(const char* result) {
  if (!g_run_active || !g_readings || g_save_busy.load(std::memory_order_acquire) ||
      g_save_pending.load(std::memory_order_acquire)) return false;
  if (g_reading_count == 0) g_readings[g_reading_count++] = make_reading(millis());
  uint16_t* screen = nullptr;
  if (!capture_screen(&screen)) return false;
  SaveJob job{};
  job.readings = g_readings;
  job.count = g_reading_count;
  job.screen = screen;
  job.runtime = runtime();
  job.reference = g_reference;
  job.started_ms = g_run_started_ms;
  job.stopped_ms = millis();
  char candidate_path[96];
  do {
    snprintf(job.id, sizeof(job.id), "boot-%010lu-%03lu",
             static_cast<unsigned long>(job.stopped_ms),
             static_cast<unsigned long>(++g_session_sequence));
    snprintf(candidate_path, sizeof(candidate_path), "/orcsdr/rf_lab/%s", job.id);
  } while (g_filesystem->exists(candidate_path));
  strlcpy(job.result, result ? result : "RECORDED", sizeof(job.result));
  g_save_job = job;
  g_readings = nullptr;
  g_reading_count = 0;
  g_run_active = false;
  g_run_paused = false;
  if (g_recent_count < std::size(g_recent_ids)) ++g_recent_count;
  for (size_t i = g_recent_count - 1; i > 0; --i) {
    strlcpy(g_recent_ids[i], g_recent_ids[i - 1], sizeof(g_recent_ids[i]));
    strlcpy(g_recent_results[i], g_recent_results[i - 1], sizeof(g_recent_results[i]));
  }
  strlcpy(g_recent_ids[0], job.id, sizeof(g_recent_ids[0]));
  strlcpy(g_recent_results[0], job.result, sizeof(g_recent_results[0]));
  g_save_pending.store(true, std::memory_order_release);
  g_dirty = true;
  return true;
}

bool snapshot_session(const char* note) {
  if (!start_run(0, "SNAPSHOT")) return false;
  g_readings[g_reading_count++] = make_reading(millis(), note, note && *note);
  return finish_run(runtime().source_available ? "RECORDED" : "INCONCLUSIVE_SOURCE_LOST");
}

bool snapshot_result(const char* note, const char* result) {
  if (!start_run(0, "RECIPE")) return false;
  g_readings[g_reading_count++] = make_reading(millis(), note, true);
  return finish_run(result);
}

void complete_timed_run() {
  const Runtime r = runtime();
  const bool transport = strcmp(g_recipe, "transport") == 0;
  const bool pass = r.source_available && r.usb_overruns == g_recipe_usb_overruns &&
                    r.consumer_drops == g_recipe_consumer_drops;
  const char* result = g_run_paused ? "INCONCLUSIVE_SOURCE_LOST" :
                       (transport ? (pass ? "PASS" : "FAIL_HEALTH_DELTA") : "RECORDED");
  if (finish_run(result) && transport) {
    strlcpy(g_recipe_status, result, sizeof(g_recipe_status));
    strlcpy(g_recipe, "NONE", sizeof(g_recipe));
  }
}

bool has_cap(uint32_t capability) {
  return (runtime().capabilities & capability) != 0;
}

// The driver's single BlogV3 profile is a generic R820T2 identity: a bias
// capability does not prove a bias circuit on every such stick.
bool generic_blog_v3(const Runtime& r) {
  return (r.capabilities & ESP_RTL_SDR_CAP_DIRECT_SAMPLING) != 0 &&
         (r.capabilities & ESP_RTL_SDR_CAP_BIAS_TEE) != 0;
}

bool bandwidth_selectable(const Runtime& r) {
  return (r.capabilities & ESP_RTL_SDR_CAP_TUNER_BANDWIDTH) != 0 &&
         r.sample_rate_sps == 2400000 && r.tuner_bandwidth_count > 0;
}

void bandwidth_label(uint32_t hz, char* out, size_t size) {
  if (hz == 0) snprintf(out, size, "AUTO");
  else snprintf(out, size, "%.2f MHz", hz / 1.0e6);
}

// Cycles through the widths the driver lists for the current route.
uint32_t next_bandwidth(const Runtime& r) {
  const uint8_t count = std::min<uint8_t>(r.tuner_bandwidth_count, std::size(r.tuner_bandwidths));
  for (uint8_t i = 0; i < count; ++i)
    if (r.tuner_bandwidths[i] == r.tuner_bandwidth_requested_hz)
      return r.tuner_bandwidths[(i + 1) % count];
  return count ? r.tuner_bandwidths[0] : 0;
}

const char* page_name(Page value) {
  switch (value) {
    case Page::live: return "LIVE";
    case Page::controls: return "CONTROLS";
    case Page::measurements: return "MEASUREMENTS";
    case Page::records: return "RECORDS";
  }
  return "LIVE";
}

void queue_restore() {
  if (g_keep_settings) return;
  queue(ActionKind::ppm, g_initial.ppm);
  queue(ActionKind::sample_rate_sps, static_cast<int32_t>(g_initial.sample_rate_sps));
  queue(ActionKind::tune_hz, static_cast<int32_t>(g_initial.frequency_hz));
  queue(ActionKind::gain_mode, g_initial.gain_mode == GainMode::automatic ? 0 : 1);
  if (g_initial.gain_mode == GainMode::manual)
    queue(ActionKind::gain_tenth_db, g_initial.gain_tenth_db);
  queue(ActionKind::rtl_agc, g_initial.rtl_agc ? 1 : 0);
  // Exit restore may turn bias OFF but never back ON: by exit the attached
  // receiver or antenna may not be the one bias was enabled for.
  if (runtime().bias_tee || pending_bias_enable()) queue(ActionKind::bias_tee, 0);
  if ((g_initial.capabilities & ESP_RTL_SDR_CAP_TUNER_BANDWIDTH) &&
      g_initial.sample_rate_sps == 2400000)
    queue(ActionKind::tuner_bandwidth_hz,
          static_cast<int32_t>(g_initial.tuner_bandwidth_requested_hz));
}

void request_close() {
  if (g_run_active && !finish_run("CANCELLED_EXIT")) cancel_run();
  queue_restore();
  queue(ActionKind::close, 0);
}

uint32_t next_rate(uint32_t current) {
  // Through the driver's 3.20 MS/s ceiling. 3.2 is the RTL vendor maximum:
  // full throughput on the P4, but occasional sample-continuity breaks.
  constexpr uint32_t rates[] = {256000,  960000,  1024000, 1800000,
                                2048000, 2400000, 2560000, 3200000};
  for (uint32_t rate : rates)
    if (rate > current) return rate;
  return rates[0];
}

int next_gain(const Runtime& r) {
  if (!r.gain_count) return r.gain_tenth_db;
  for (uint8_t i = 0; i < r.gain_count; ++i)
    if (r.gain_ladder[i] > r.gain_tenth_db) return r.gain_ladder[i];
  return r.gain_ladder[0];
}

bool valid_gain(const Runtime& r, int value) {
  for (uint8_t i = 0; i < r.gain_count; ++i)
    if (r.gain_ladder[i] == value) return true;
  return false;
}

bool bias_voltage_pass(float initial_off, float on, float final_off) {
  return initial_off <= 0.2f && on >= 4.0f && on <= 5.0f && final_off <= 0.2f;
}

bool parse_page(const char* value, Page* output) {
  if (!value || !output) return false;
  if (strcasecmp(value, "LIVE") == 0) *output = Page::live;
  else if (strcasecmp(value, "CONTROLS") == 0) *output = Page::controls;
  else if (strcasecmp(value, "MEASUREMENTS") == 0) *output = Page::measurements;
  else if (strcasecmp(value, "RECORDS") == 0) *output = Page::records;
  else return false;
  return true;
}

// Pauses a run while the source is unstable, takes the 5 Hz readings and ends timed or full runs.
void service_run(const Runtime& r, uint32_t now_ms) {
  const bool stable_source = r.source_available && g_snapshot.source_stable &&
                             g_snapshot.revision > g_loss_revision;
  const bool paused = g_run_active && !stable_source;
  if (paused != g_run_paused) {
    g_run_paused = paused;
    if (paused && g_readings && g_reading_count < kMaxReadings)
      g_readings[g_reading_count++] = make_reading(now_ms, "SOURCE LOST", true);
    g_dirty = true;
  }
  if (g_run_active && !g_run_paused && now_ms - g_last_reading_ms >= 200 &&
      g_reading_count < kMaxReadings) {
    g_last_reading_ms = now_ms;
    g_readings[g_reading_count++] = make_reading(now_ms,
        g_pending_marker[0] ? g_pending_marker : nullptr, g_pending_marker[0]);
    g_pending_marker[0] = '\0';
  }
  if (g_run_active && g_reading_count >= kMaxReadings) finish_run("RECORDED_LIMIT");
  if (g_run_active && g_run_duration_ms && now_ms - g_run_started_ms >= g_run_duration_ms)
    complete_timed_run();
}

void service_reconnect_recipe(const Runtime& r, uint32_t now_ms) {
  if (strcmp(g_recipe, "source_reconnect") == 0) {
    if (strcmp(g_recipe_status, "WAITING_FOR_SOURCE_LOSS") == 0 && !r.source_available) {
      strlcpy(g_recipe_status, "WAITING_FOR_STABLE_RECONNECT", sizeof(g_recipe_status));
    } else if (strcmp(g_recipe_status, "WAITING_FOR_STABLE_RECONNECT") == 0 &&
               r.source_available && g_snapshot.source_stable &&
               g_snapshot.revision > g_loss_revision) {
      if (g_readings && g_reading_count < kMaxReadings)
        g_readings[g_reading_count++] = make_reading(now_ms, "SOURCE RESTORED", true);
      const bool ok = finish_run("PASS");
      strlcpy(g_recipe_status, ok ? "PASS" : "SAVE_FAILED", sizeof(g_recipe_status));
      strlcpy(g_recipe, "NONE", sizeof(g_recipe));
    }
  }
}

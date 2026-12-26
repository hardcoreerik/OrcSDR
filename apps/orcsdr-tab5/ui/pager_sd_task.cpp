// Core 0, priority 1, PSRAM stack: the same placement as sd_writer, away from the DSP.
#include "pager_sd_task.hpp"

#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>

#include "orcsdr_storage.hpp"

namespace orcsdr::pager_sd {
namespace {

constexpr uint32_t kPollMs = 500;
constexpr uint32_t kTaskStackBytes = 8192;
constexpr UBaseType_t kTaskPriority = 1;
constexpr size_t kPathMax = 64;

struct Pending {
  uint32_t id;
  char path[kPathMax];
  char* data;
  size_t size;
};

portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
Pending g_pending{};
TaskHandle_t g_task = nullptr;
void (*g_service_log)() = nullptr;

volatile bool g_writing = false;
volatile uint32_t g_posted = 0, g_done = 0;
volatile bool g_done_ok = false;

// The id and its result are published together: a reader never pairs one write's id with another's result.
void publish_done(uint32_t id, bool ok) {
  portENTER_CRITICAL(&g_mux);
  g_done = id;
  g_done_ok = ok;
  portEXIT_CRITICAL(&g_mux);
}

bool write_now(const char* path, char* data, size_t size) {
  bool ok = false;
  // open() does not create parent directories, and a card inserted after boot may not have /orcsdr yet.
  (void)storage::filesystem().mkdir("/orcsdr");
  // Write a temporary file and swap it in, so a reset during the (seconds-long) write leaves the last complete file.
  char tmp[kPathMax + 8];
  std::snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  storage::File file = storage::filesystem().open(tmp, FILE_WRITE, true);
  if (file) {
    ok = file.write(reinterpret_cast<const uint8_t*>(data), size) == size;
    ok = file.close() && ok;
  }
  if (ok) {
    // FAT rename does not replace a file. Move the old copy aside first so a reset at any point leaves one complete
    // file under `path` or `path.bak`; recover_file() restores the backup on the next boot.
    char bak[kPathMax + 8];
    std::snprintf(bak, sizeof(bak), "%s.bak", path);
    const bool recovered = recover_file(path);  // a backup left by a failed swap is the only copy if `path` is missing
    if (recovered && storage::filesystem().exists(path)) (void)storage::filesystem().remove(bak);
    const bool had_old = storage::filesystem().exists(path);
    if (had_old) (void)storage::filesystem().rename(path, bak);
    ok = storage::filesystem().rename(tmp, path);
    if (!ok && had_old) (void)storage::filesystem().rename(bak, path);
    if (ok && had_old) (void)storage::filesystem().remove(bak);
  } else {
    (void)storage::filesystem().remove(tmp);
  }
  heap_caps_free(data);
  return ok;
}

void task(void*) {
  for (;;) {
    (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kPollMs));
    portENTER_CRITICAL(&g_mux);
    const Pending job = g_pending;
    g_pending.data = nullptr;
    g_writing = job.data != nullptr;
    portEXIT_CRITICAL(&g_mux);
    if (job.data != nullptr) {
      const bool ok = write_now(job.path, job.data, job.size);
      publish_done(job.id, ok);
      g_writing = false;
    }
    if (g_service_log != nullptr) g_service_log();
  }
}

}  // namespace

bool start(void (*service_log)()) {
  if (g_task != nullptr) return true;
  g_service_log = service_log;
  if (xTaskCreatePinnedToCoreWithCaps(task, "pager_sd", kTaskStackBytes, nullptr, kTaskPriority, &g_task, 0,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    g_task = nullptr;
  }
  return g_task != nullptr;
}

void drain(uint32_t timeout_ms) {
  if (g_task == nullptr) return;
  const TickType_t start = xTaskGetTickCount();
  while (xTaskGetTickCount() - start < pdMS_TO_TICKS(timeout_ms)) {
    portENTER_CRITICAL(&g_mux);
    const bool busy = g_pending.data != nullptr || g_writing;
    portEXIT_CRITICAL(&g_mux);
    if (!busy) return;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

bool result(uint32_t id, bool* ok) {
  if (id == 0) return false;
  portENTER_CRITICAL(&g_mux);
  const uint32_t done = g_done;
  const bool done_ok = g_done_ok;
  portEXIT_CRITICAL(&g_mux);
  if (done - id > 0x7fffffffu) return false;  // not yet (wrap-safe compare)
  if (ok) *ok = done_ok;
  return true;
}

bool recover_file(const char* path) {
  char bak[kPathMax + 8];
  std::snprintf(bak, sizeof(bak), "%s.bak", path);
  if (!storage::filesystem().exists(path) && storage::filesystem().exists(bak))
    return storage::filesystem().rename(bak, path);
  return true;
}

uint32_t post_file(const char* path, char* data, size_t size) {
  if (data == nullptr) return 0;
  // gnu++26 deprecates ++ on volatile; explicit load/store, same semantics
  // (monotonic id, skipping 0 on wrap).
  uint32_t id = g_posted + 1;
  if (id == 0) id = 1;
  g_posted = id;
  if (g_task == nullptr || std::strlen(path) >= kPathMax) {
    publish_done(id, write_now(path, data, size));
    return id;
  }
  Pending job{};
  job.id = id;
  std::strcpy(job.path, path);
  job.data = data;
  job.size = size;
  portENTER_CRITICAL(&g_mux);
  char* replaced = g_pending.data;
  g_pending = job;
  portEXIT_CRITICAL(&g_mux);
  heap_caps_free(replaced);
  xTaskNotifyGive(g_task);
  return id;
}

}  // namespace orcsdr::pager_sd

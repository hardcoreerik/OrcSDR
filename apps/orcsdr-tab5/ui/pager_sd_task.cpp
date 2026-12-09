// Core 0, priority 1, PSRAM stack: the same placement as sd_writer, away from the DSP.
#include "pager_sd_task.hpp"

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
  char path[kPathMax];
  char* data;
  size_t size;
};

portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
Pending g_pending{};
TaskHandle_t g_task = nullptr;
void (*g_service_log)() = nullptr;

void write_now(const char* path, char* data, size_t size) {
  storage::File file = storage::filesystem().open(path, FILE_WRITE, true);
  if (file) {
    (void)file.write(reinterpret_cast<const uint8_t*>(data), size);
    (void)file.close();
  }
  heap_caps_free(data);
}

void task(void*) {
  for (;;) {
    (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kPollMs));
    portENTER_CRITICAL(&g_mux);
    const Pending job = g_pending;
    g_pending.data = nullptr;
    portEXIT_CRITICAL(&g_mux);
    if (job.data != nullptr) write_now(job.path, job.data, job.size);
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

void post_file(const char* path, char* data, size_t size) {
  if (data == nullptr) return;
  if (g_task == nullptr || std::strlen(path) >= kPathMax) {
    write_now(path, data, size);
    return;
  }
  Pending job{};
  std::strcpy(job.path, path);
  job.data = data;
  job.size = size;
  portENTER_CRITICAL(&g_mux);
  char* replaced = g_pending.data;
  g_pending = job;
  portEXIT_CRITICAL(&g_mux);
  heap_caps_free(replaced);
  xTaskNotifyGive(g_task);
}

}  // namespace orcsdr::pager_sd

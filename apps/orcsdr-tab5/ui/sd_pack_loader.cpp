#include "sd_pack_loader.hpp"

#include <atomic>

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "rf_database.hpp"

namespace orcsdr::sd_pack_loader {
namespace {

std::atomic<bool> g_started{false};
std::atomic<bool> g_finished{false};

void load() {
  rf_db::load_deferred_sd_pack();
  g_finished.store(true);
}

void worker(void*) {
  load();
  vTaskDeleteWithCaps(nullptr);  // frees the PSRAM stack
}

}  // namespace

void start() {
  if (g_started.exchange(true)) return;
  if (xTaskCreatePinnedToCoreWithCaps(worker, "sd_pack_load", 8192, nullptr, 1, nullptr, tskNO_AFFINITY,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    load();
  }
}

bool take_finished() { return g_finished.exchange(false); }

}  // namespace orcsdr::sd_pack_loader

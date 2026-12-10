// The firmware side of sd_layout: one low-priority task, with its stack and its list of names in PSRAM, that runs once
// per boot. It collects the loose names first and then renames them one at a time with a pause after each, because a
// rename in a folder of several hundred files holds the card for a second or more.
#include "sd_layout.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

#include "orcsdr_storage.hpp"

namespace orcsdr::sd_layout {
namespace {

constexpr uint32_t kSettleMs = 30000;      // after boot, so startup and the first screen are not slowed
constexpr uint32_t kBetweenMs = 500;       // lets everything else that wants the card have it
constexpr uint32_t kBusyWaitMs = 2000;
constexpr size_t kNameBytes = 32 * 1024;   // about 900 names; any left over are moved after the next boot
constexpr unsigned kMaxFailures = 5;       // in a row: the card is gone or unwritable, so give up until the next boot

std::atomic<bool> g_started{false};
std::atomic<bool> g_busy{true};  // until the main loop says otherwise

int make_dir(const char* path, void*) {
  return storage::filesystem().mkdir(path) ? 0 : EIO;
}

int rename_file(const char* from, const char* to, void*) {
  char source[168], destination[200];
  snprintf(source, sizeof(source), "/sd%s", from);
  snprintf(destination, sizeof(destination), "/sd%s", to);
  return ::rename(source, destination) == 0 ? 0 : (errno ? errno : EIO);
}

void wait_while_busy() {
  while (g_busy.load()) vTaskDelay(pdMS_TO_TICKS(kBusyWaitMs));
}

void run() {
  vTaskDelay(pdMS_TO_TICKS(kSettleMs));
  wait_while_busy();
  if (!storage::mounted()) return;
  char* names = static_cast<char*>(heap_caps_malloc(kNameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!names) return;
  size_t used = 0;
  unsigned found = 0;
  if (DIR* directory = ::opendir("/sd/orcsdr")) {
    while (const dirent* entry = ::readdir(directory)) {
      if (entry->d_type == DT_DIR || !folder_for(entry->d_name)) continue;
      const size_t bytes = strlen(entry->d_name) + 1;
      if (used + bytes > kNameBytes) break;
      memcpy(names + used, entry->d_name, bytes);
      used += bytes;
      ++found;
    }
    ::closedir(directory);
  }
  if (found) printf("[sd] moving %u files into folders in the background\n", found);
  const Ops ops{make_dir, rename_file, nullptr};
  unsigned moved = 0, failures = 0;
  for (size_t at = 0; at < used && failures < kMaxFailures; at += strlen(names + at) + 1) {
    wait_while_busy();
    Move result;
    {
      const std::lock_guard<std::mutex> hold(g_move_mutex);
      result = move_to_folder(ops, names + at);
    }
    if (result == Move::moved) ++moved;
    failures = result == Move::failed ? failures + 1 : 0;
    vTaskDelay(pdMS_TO_TICKS(kBetweenMs));
  }
  heap_caps_free(names);
  if (found) printf("[sd] moved %u of %u files into folders\n", moved, found);
}

void worker(void*) {
  run();
  vTaskDeleteWithCaps(nullptr);  // frees the PSRAM stack
}

}  // namespace

void publish_busy(bool busy) { g_busy.store(busy); }

void start() {
  if (g_started.exchange(true)) return;
  // No inline fallback: the files stay where they are and the next boot tries again.
  (void)xTaskCreatePinnedToCoreWithCaps(worker, "sd_layout", 6144, nullptr, 1, nullptr, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

}  // namespace orcsdr::sd_layout

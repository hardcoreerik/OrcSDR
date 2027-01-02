#include "hunt_capture.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "orcsdr_storage.hpp"

namespace orcsdr::hunt_capture {
namespace {

constexpr size_t kPiece = 32 * 1024;
constexpr size_t kRingChoices[] = {12u << 20, 8u << 20, 4u << 20, 2u << 20};

uint8_t* g_ring = nullptr;
size_t g_ring_bytes = 0;
uint8_t* g_snapshot = nullptr;
std::atomic<bool> g_snapshot_full{false};
std::atomic<State> g_state{State::idle};
std::atomic<uint64_t> g_head{0};     // bytes put in the ring (DSP task)
std::atomic<uint64_t> g_tail{0};     // bytes taken out (writer task)
std::atomic<uint32_t> g_drops{0};
uint32_t g_lost_before = 0;          // Request::lost_blocks when the recording started
std::atomic<bool> g_stop{false};
std::atomic<bool> g_quit{false};
std::atomic<bool> g_in_offer{false};
uint64_t g_target = 0;
Request g_request;
char g_slug[24];
char g_path[96];
uint32_t g_sequence = 0;
const char* g_error = "";
TaskHandle_t g_task = nullptr;

// Adds the blocks lost upstream since start(). A count that went back means the stream restarted: at least one break.
void count_upstream_losses() {
  if (!g_request.lost_blocks) return;
  const uint32_t now = g_request.lost_blocks();
  g_drops.fetch_add(now >= g_lost_before ? now - g_lost_before : 1u);
}

bool write_meta() {
  char path[96];
  std::snprintf(path, sizeof(path), "/orcsdr/hunt/%04u_%s.sigmf-meta", static_cast<unsigned>(g_sequence), g_slug);
  char gain[48] = "\"orcsense:gain_mode\":\"auto\"";
  if (g_request.gain_tenth_db != kGainAuto)
    std::snprintf(gain, sizeof(gain), "\"orcsense:gain_tenth_db\":%d", g_request.gain_tenth_db);
  char json[640];
  const int n = std::snprintf(
      json, sizeof(json),
      "{\"global\":{\"core:datatype\":\"cu8\",\"core:sample_rate\":%u,\"core:version\":\"1.0.0\","
      "\"core:recorder\":\"OrcSDR Signal Hunter (Tab5)\",\"orcsense:hunt\":\"%s\",%s,"
      "\"orcsense:dropped_blocks\":%u},"
      "\"captures\":[{\"core:sample_start\":0,\"core:frequency\":%u,\"orcsense:utc_epoch\":%u}],\"annotations\":[]}\n",
      static_cast<unsigned>(g_request.sample_rate), g_slug, gain,
      static_cast<unsigned>(g_drops.load()), static_cast<unsigned>(g_request.center_hz),
      static_cast<unsigned>(g_request.utc_epoch));
  File meta = storage::filesystem().open(path, FILE_WRITE);
  if (!meta) return false;
  bool ok = n > 0 && static_cast<size_t>(n) < sizeof(json) &&
            meta.write(reinterpret_cast<const uint8_t*>(json), static_cast<size_t>(n)) == static_cast<size_t>(n);
  ok = meta.close() && ok;
  if (!ok) (void)storage::filesystem().remove(path);   // never leave a cut-off description beside the samples
  return ok;
}

void record_to_card() {
  File file = storage::filesystem().open(g_path, FILE_WRITE);
  uint8_t* piece = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, kPiece, MALLOC_CAP_SPIRAM));
  if (!file || piece == nullptr) {
    g_error = file ? "no memory" : "cannot create file";
    if (piece) heap_caps_free(piece);
    g_state.store(State::failed);
    return;
  }
  bool ok = true;
  for (;;) {
    const uint64_t tail = g_tail.load(std::memory_order_relaxed);
    const uint64_t head = g_head.load(std::memory_order_acquire);
    const bool closing = g_stop.load() || head >= g_target;
    if (closing && g_state.load() == State::recording) {
      count_upstream_losses();
      g_state.store(State::saving);
    }
    const size_t ready = static_cast<size_t>(head - tail);
    if (ready < kPiece && !(closing && ready)) {
      if (closing) break;
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }
    const size_t n = std::min(ready, kPiece);
    const size_t at = static_cast<size_t>(tail % g_ring_bytes);
    const size_t first = std::min(n, g_ring_bytes - at);
    std::memcpy(piece, g_ring + at, first);
    if (n > first) std::memcpy(piece + first, g_ring, n - first);
    if (file.write(piece, n) != n) {
      ok = false;
      break;
    }
    g_tail.store(tail + n, std::memory_order_release);
    vTaskDelay(1);
  }
  ok = file.close() && ok;
  heap_caps_free(piece);
  g_error = ok ? "" : "card write failed";
  if (ok && !write_meta()) {
    g_error = "metadata write failed";
    ok = false;
  }
  g_state.store(ok ? State::done : State::failed);
}

void writer_task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
    if (g_quit.load()) break;
    if (g_state.load() == State::recording) record_to_card();
  }
  g_task = nullptr;
  vTaskDelete(nullptr);
}

bool start_writer() {
  if (g_task) return true;
  if (xTaskCreatePinnedToCore(writer_task, "hunt_sd", 6144, nullptr, 2, &g_task, 0) == pdPASS) return true;
  g_task = nullptr;
  return false;
}
bool busy() {
  const State state = g_state.load();
  return state == State::recording || state == State::saving;
}

}  // namespace

bool begin() {
  if (g_ring) {   // kept by an end() that found the writer still at work
    g_quit.store(false);
    return start_writer();
  }
  if (!g_snapshot) g_snapshot = static_cast<uint8_t*>(heap_caps_malloc(kSnapshotBytes, MALLOC_CAP_SPIRAM));
  for (const size_t size : kRingChoices) {
    g_ring = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM));
    if (g_ring) {
      g_ring_bytes = size;
      break;
    }
  }
  if (!g_ring || !g_snapshot) {
    end();
    return false;
  }
  g_quit.store(false);
  if (!start_writer()) {
    end();
    return false;
  }
  return true;
}

void end() {
  stop();
  // The writer finishes what is buffered before anything is freed.
  for (int i = 0; i < 3000 && busy(); ++i) vTaskDelay(pdMS_TO_TICKS(10));
  if (busy()) return;   // a stuck card: the writer still reads the ring, so nothing is freed yet
  g_quit.store(true);
  if (g_task) xTaskNotifyGive(g_task);
  for (int i = 0; i < 100 && g_task; ++i) vTaskDelay(pdMS_TO_TICKS(10));
  if (g_task) return;
  uint8_t* ring = g_ring;
  uint8_t* snap = g_snapshot;
  g_ring = nullptr;
  g_snapshot = nullptr;
  while (g_in_offer.load()) vTaskDelay(1);
  if (ring) heap_caps_free(ring);
  if (snap) heap_caps_free(snap);
  g_ring_bytes = 0;
  g_snapshot_full.store(false);
}

size_t ring_bytes() { return g_ring_bytes; }

void offer(const uint8_t* cu8, size_t bytes) {
  g_in_offer.store(true);
  if (g_snapshot && bytes >= kSnapshotBytes && !g_snapshot_full.load(std::memory_order_acquire)) {
    std::memcpy(g_snapshot, cu8, kSnapshotBytes);
    g_snapshot_full.store(true, std::memory_order_release);
  }
  if (g_ring && g_state.load(std::memory_order_acquire) == State::recording && !g_stop.load()) {
    const uint64_t head = g_head.load(std::memory_order_relaxed);
    if (head < g_target) {
      const size_t n = static_cast<size_t>(std::min<uint64_t>(bytes, g_target - head));
      if (n > g_ring_bytes - static_cast<size_t>(head - g_tail.load(std::memory_order_acquire))) {
        g_drops.fetch_add(1);
      } else {
        const size_t at = static_cast<size_t>(head % g_ring_bytes);
        const size_t first = std::min(n, g_ring_bytes - at);
        std::memcpy(g_ring + at, cu8, first);
        if (n > first) std::memcpy(g_ring, cu8 + first, n - first);
        g_head.store(head + n, std::memory_order_release);
      }
    }
  }
  g_in_offer.store(false);
}

bool snapshot(uint8_t* out) {
  if (!g_snapshot || !g_snapshot_full.load(std::memory_order_acquire)) return false;
  std::memcpy(out, g_snapshot, kSnapshotBytes);
  g_snapshot_full.store(false, std::memory_order_release);
  return true;
}

bool start(const Request& request, uint32_t sequence) {
  if (!g_ring || g_state.load() != State::idle || !request.sample_rate || !request.seconds) return false;
  auto& fs = storage::filesystem();
  if (!storage::mounted()) return false;
  fs.mkdir("/orcsdr");
  fs.mkdir("/orcsdr/hunt");
  g_request = request;
  std::snprintf(g_slug, sizeof(g_slug), "%s", request.slug);
  // Never write over a recording that is already on the card, whatever the caller's count says.
  for (;; ++sequence) {
    char meta[96];
    std::snprintf(g_path, sizeof(g_path), "/orcsdr/hunt/%04u_%s.sigmf-data", static_cast<unsigned>(sequence), g_slug);
    std::snprintf(meta, sizeof(meta), "/orcsdr/hunt/%04u_%s.sigmf-meta", static_cast<unsigned>(sequence), g_slug);
    if (!fs.exists(g_path) && !fs.exists(meta)) break;
  }
  g_sequence = sequence;
  g_target = static_cast<uint64_t>(request.sample_rate) * 2u * request.seconds;
  g_head.store(0);
  g_tail.store(0);
  g_drops.store(0);
  g_lost_before = request.lost_blocks ? request.lost_blocks() : 0;
  g_stop.store(false);
  g_error = "";
  g_state.store(State::recording);
  xTaskNotifyGive(g_task);
  return true;
}

void stop() { g_stop.store(true); }

Status status() {
  Status s;
  s.state = g_state.load();
  s.captured_bytes = g_head.load();
  s.written_bytes = g_tail.load();
  s.target_bytes = g_target;
  s.dropped_blocks = g_drops.load();
  s.sequence = g_sequence;
  std::snprintf(s.path, sizeof(s.path), "%s", g_path);
  s.error = g_error;
  return s;
}

void acknowledge() {
  const State state = g_state.load();
  if (state == State::done || state == State::failed) g_state.store(State::idle);
}

}  // namespace orcsdr::hunt_capture

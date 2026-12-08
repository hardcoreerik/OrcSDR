#include "dv_p25p2.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

#include "p25p2_call.hpp"

namespace orcsdr::dv_p25p2 {
namespace {

// One block in external RAM: the Tab5's internal RAM has no room for it.
struct State {
  p25p2::Receiver receiver;
  p25p2::CallTracker call;
  VoiceMsg ring[kVoiceRing];
  Assignment pending, active;
  // Each group has one writer: the decode worker, then the voice service.
  std::atomic<uint32_t> samples{0}, decode_us{0}, chunk_us_max{0}, chunk_samples{0};
  std::atomic<uint32_t> frames{0}, synth_us{0}, synth_us_max{0};
  std::atomic<uint32_t> ends{0};
};

State* g_state = nullptr;
std::atomic<uint32_t> g_head{0}, g_tail{0};
std::atomic<uint32_t> g_arm_serial{0};  // odd while `pending` is being written
std::atomic<bool> g_armed{false};
// The stamp is the outside generation (arm, disarm, reset from any thread) over the tracker's own epoch.
std::atomic<uint32_t> g_generation{0}, g_epoch{0};
std::atomic<uint32_t> g_voice_bursts{0}, g_checked{0}, g_privacy{0};
std::atomic<bool> g_encrypted{false};
std::atomic<uint32_t> g_slots{0}, g_released{0}, g_withheld{0}, g_dropped{0}, g_no_memory{0};
std::atomic<uint32_t> g_follows{0};
uint32_t g_applied_serial = 0;  // decode worker only
bool g_ready = false;           // decode worker only: the tracker holds a usable system identity

void verdict(bool encrypted) {
  g_encrypted.store(encrypted, std::memory_order_relaxed);
  g_privacy.fetch_add(1, std::memory_order_release);
}

// Takes up a new assignment. False when there is none to decode.
bool apply_pending() {
  const uint32_t serial = g_arm_serial.load(std::memory_order_acquire);
  if (serial == g_applied_serial) return g_ready;
  if (serial & 1u) return false;
  const Assignment next = g_state->pending;
  if (g_arm_serial.load(std::memory_order_acquire) != serial) return false;
  g_applied_serial = serial;
  g_state->active = next;
  g_state->receiver.reset();
  g_ready = g_state->call.start(next.wacn, next.system_id, next.nac, next.channel, next.talkgroup);
  g_epoch.store(g_state->call.epoch(), std::memory_order_release);
  return g_ready;
}

}  // namespace

bool init() {
  if (g_state) return true;
#if defined(ESP_PLATFORM)
  void* memory = heap_caps_malloc(sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  void* memory = std::malloc(sizeof(State));
#endif
  if (!memory) {
    g_no_memory.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  g_state = new (memory) State();
  g_head.store(0);
  g_tail.store(0);
  g_applied_serial = g_arm_serial.load();
  g_ready = false;
  return true;
}

void release() {
  disarm();
  if (!g_state) return;
  g_state->~State();
#if defined(ESP_PLATFORM)
  heap_caps_free(g_state);
#else
  std::free(g_state);
#endif
  g_state = nullptr;
}

void arm(const Assignment& assignment) {
  if (!init()) return;
  g_generation.fetch_add(1, std::memory_order_acq_rel);
  g_arm_serial.fetch_add(1, std::memory_order_acq_rel);
  g_state->pending = assignment;
  g_arm_serial.fetch_add(1, std::memory_order_acq_rel);
  g_armed.store(true, std::memory_order_release);
  g_follows.fetch_add(1, std::memory_order_relaxed);
}

void disarm() {
  if (!g_armed.exchange(false, std::memory_order_acq_rel)) return;
  g_generation.fetch_add(1, std::memory_order_acq_rel);
}

bool armed() { return g_armed.load(std::memory_order_acquire); }

uint64_t stamp() {
  return (static_cast<uint64_t>(g_generation.load(std::memory_order_acquire)) << 32) | g_epoch.load(std::memory_order_acquire);
}

Activity activity() {
  Activity a;
  a.voice_bursts = g_voice_bursts.load(std::memory_order_relaxed);
  a.checked = g_checked.load(std::memory_order_relaxed);
  a.privacy = g_privacy.load(std::memory_order_acquire);
  a.encrypted = g_encrypted.load(std::memory_order_relaxed);
  return a;
}

Stats stats() {
  Stats s;
  s.slots = g_slots.load(std::memory_order_relaxed);
  s.released = g_released.load(std::memory_order_relaxed);
  s.withheld = g_withheld.load(std::memory_order_relaxed);
  s.dropped = g_dropped.load(std::memory_order_relaxed);
  s.no_memory = g_no_memory.load(std::memory_order_relaxed);
  s.follows = g_follows.load(std::memory_order_relaxed);
  return s;
}

void reset() {
  if (!g_state) return;
  g_generation.fetch_add(1, std::memory_order_acq_rel);
  g_state->receiver.reset();
  g_state->call.discontinuity();
  g_epoch.store(g_state->call.epoch(), std::memory_order_release);
}

void push_slot(const p25p2::Slot& slot) {
  if (!g_state || !armed() || !apply_pending()) return;
  const uint32_t generation = g_generation.load(std::memory_order_acquire);
  const p25p2::CallResult result = g_state->call.push(slot);
  // The epoch is published before anything released under it is queued.
  g_epoch.store(g_state->call.epoch(), std::memory_order_release);
  g_slots.fetch_add(1, std::memory_order_relaxed);
  if (result.has_message) {
    g_checked.fetch_add(1, std::memory_order_relaxed);
    if (result.message.has_algorithm) verdict(result.message.algorithm != p25p2::kAlgClear);
    else if (result.message.has_group && result.message.service_encrypted) verdict(true);
    const p25p2::MacType type = result.message.type;
    if (type == p25p2::MacType::end_ptt || type == p25p2::MacType::idle || type == p25p2::MacType::hangtime)
      g_state->ends.fetch_add(1, std::memory_order_release);
  }
  if (result.voice_count == 0 && !result.voice_withheld) return;
  g_voice_bursts.fetch_add(1, std::memory_order_relaxed);
  if (result.voice_withheld) {
    g_withheld.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  for (uint8_t i = 0; i < result.voice_count; ++i) {
    const uint32_t head = g_head.load(std::memory_order_relaxed);
    if (head - g_tail.load(std::memory_order_acquire) >= kVoiceRing) {
      g_dropped.fetch_add(1, std::memory_order_relaxed);
      continue;
    }
    VoiceMsg& m = g_state->ring[head % kVoiceRing];
    std::memcpy(m.frame, result.voice[i], sizeof(m.frame));
    m.stamp = (static_cast<uint64_t>(generation) << 32) | result.epoch;
    m.call = (generation << 8) | (result.epoch & 0xFFu);
    m.talkgroup = g_state->call.talkgroup() ? g_state->call.talkgroup() : g_state->active.talkgroup;
    m.source = g_state->active.source;
    g_head.store(head + 1, std::memory_order_release);
    g_released.fetch_add(1, std::memory_order_relaxed);
  }
}

void process(const dv::Iq48* in, size_t n) {
  if (!g_state || !armed() || !apply_pending()) return;
  for (size_t i = 0; i < n; ++i)
    if (g_state->receiver.push(in[i].re, in[i].im)) push_slot(g_state->receiver.framer.slot());
}

void note_decode(uint32_t us, uint32_t samples) {
  if (!g_state) return;
  g_state->samples.fetch_add(samples, std::memory_order_relaxed);
  g_state->decode_us.fetch_add(us, std::memory_order_relaxed);
  if (us > g_state->chunk_us_max.load(std::memory_order_relaxed)) {
    g_state->chunk_us_max.store(us, std::memory_order_relaxed);
    g_state->chunk_samples.store(samples, std::memory_order_relaxed);
  }
}

void note_synth(uint32_t us) {
  if (!g_state) return;
  g_state->frames.fetch_add(1, std::memory_order_relaxed);
  g_state->synth_us.fetch_add(us, std::memory_order_relaxed);
  if (us > g_state->synth_us_max.load(std::memory_order_relaxed)) g_state->synth_us_max.store(us, std::memory_order_relaxed);
}

Load load() {
  Load l;
  if (!g_state) return l;
  l.samples = g_state->samples.load(std::memory_order_relaxed);
  l.decode_us = g_state->decode_us.load(std::memory_order_relaxed);
  l.chunk_us_max = g_state->chunk_us_max.load(std::memory_order_relaxed);
  l.chunk_samples = g_state->chunk_samples.load(std::memory_order_relaxed);
  l.frames = g_state->frames.load(std::memory_order_relaxed);
  l.synth_us = g_state->synth_us.load(std::memory_order_relaxed);
  l.synth_us_max = g_state->synth_us_max.load(std::memory_order_relaxed);
  return l;
}

uint32_t talkspurts_ended() { return g_state ? g_state->ends.load(std::memory_order_acquire) : 0; }

bool pop_voice(VoiceMsg* out) {
  if (!out || !g_state) return false;
  for (;;) {
    const uint32_t tail = g_tail.load(std::memory_order_relaxed);
    if (tail == g_head.load(std::memory_order_acquire)) return false;
    *out = g_state->ring[tail % kVoiceRing];
    g_tail.store(tail + 1, std::memory_order_release);
    if (out->stamp == stamp()) return true;  // otherwise the permission it was released under is gone
  }
}

}  // namespace orcsdr::dv_p25p2

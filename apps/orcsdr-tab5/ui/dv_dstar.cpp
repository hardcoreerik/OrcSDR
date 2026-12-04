#include "dv_dstar.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>

#include "orcsdr_digital_voice_rx/dstar_receiver.hpp"

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

namespace orcsdr::dv_dstar {
namespace {
namespace rx = orcsdr::digital_voice_rx::dstar;
namespace ui = digital_voice_ui;

constexpr size_t kBlock = 256;             // samples converted per receiver call
constexpr uint32_t kEventPeriodMs = 480;   // repeat of a live call's header identity

struct State {
  rx::Receiver receiver;
  rx::IQSample block[kBlock];
  VoiceMsg ring[kVoiceRing];
  dv_radio::Event identity;                // from the current call's header
  bool has_identity = false, in_call = false;
  bool headerless_voice = false;           // accepted late-entry voice in the process() call in progress
  // The sink and clock of the process() call in progress.
  EventSink sink = nullptr;
  uint32_t now_ms = 0;
  uint32_t call = 0, last_event_ms = 0;
  rx::Stats seen{};                        // receiver counters already added to the totals
};

State* g_state = nullptr;
std::atomic<uint32_t> g_head{0}, g_tail{0};
std::atomic<uint32_t> g_flush{0};          // queue position of the newest reset: older messages are stale
std::atomic<uint32_t> g_readers{0};
std::atomic<bool> g_releasing{false}, g_voice_on{false};
std::atomic<uint32_t> g_headers{0}, g_failures{0}, g_late{0}, g_ends{0}, g_losses{0}, g_events{0}, g_calls{0};
std::atomic<uint32_t> g_voice{0}, g_noisy{0}, g_dropped{0};

void queue_voice(const VoiceMsg& m) {
  if (!g_voice_on.load(std::memory_order_relaxed)) return;
  const uint32_t head = g_head.load(std::memory_order_relaxed);
  if (head - g_tail.load(std::memory_order_acquire) >= kVoiceRing) {
    if (!m.end) g_dropped.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  g_state->ring[head % kVoiceRing] = m;
  g_head.store(head + 1, std::memory_order_release);
}

template <size_t N, size_t M>
void copy_field(char (&out)[N], const std::array<char, M>& in) {
  static_assert(N >= M, "field too small");
  std::memset(out, 0, N);
  std::memcpy(out, in.data(), M - 1);
  for (size_t i = std::strlen(out); i && out[i - 1] == ' '; --i) out[i - 1] = 0;   // sent padded with spaces
}

void send_identity(State& s) {
  if (!s.sink) return;
  s.sink(s.identity);
  s.last_event_ms = s.now_ms;
  g_events.fetch_add(1, std::memory_order_relaxed);
}

void new_call(State& s) {
  ++s.call;
  g_calls.fetch_add(1, std::memory_order_relaxed);
  s.in_call = true;
}

void on_event(const rx::Event& e, void* user) noexcept {
  State& s = *static_cast<State*>(user);
  VoiceMsg m;
  m.t_ms = s.now_ms;
  switch (e.kind) {
    case rx::EventKind::header: {
      new_call(s);
      s.identity = {};
      s.identity.protocol = ui::Protocol::dstar;
      s.identity.dstar_header_valid = true;
      copy_field(s.identity.dstar_my, e.header.my);
      copy_field(s.identity.dstar_ur, e.header.ur);
      copy_field(s.identity.dstar_rpt1, e.header.rpt1);
      copy_field(s.identity.dstar_rpt2, e.header.rpt2);
      s.identity.evidence = s.identity.dstar_my[0] ? ui::Evidence::identity_valid : ui::Evidence::integrity_valid;
      s.has_identity = true;
      send_identity(s);
      break;
    }
    case rx::EventKind::voice: {
      if (!s.in_call) {                    // late entry: voice without a header
        new_call(s);
        s.has_identity = false;
      }
      m.call = s.call;
      m.noisy = e.weak_bits > rx::kWeakFrameLimit;
      std::memcpy(m.bits, e.voice.data(), kVoiceBits);
      g_voice.fetch_add(1, std::memory_order_relaxed);
      if (m.noisy) g_noisy.fetch_add(1, std::memory_order_relaxed);
      queue_voice(m);
      if (!s.has_identity && !m.noisy) s.headerless_voice = true;
      if (s.has_identity && !m.noisy && s.now_ms - s.last_event_ms >= kEventPeriodMs) send_identity(s);
      break;
    }
    case rx::EventKind::end:
    case rx::EventKind::lost:
      if (s.in_call) {
        m.end = true;
        m.call = s.call;
        queue_voice(m);
      }
      s.in_call = s.has_identity = false;
      break;
  }
}

void count(State& s) {
  const rx::Stats& now = s.receiver.stats();
  g_headers.fetch_add(now.headers - s.seen.headers, std::memory_order_relaxed);
  g_failures.fetch_add(now.header_failures - s.seen.header_failures, std::memory_order_relaxed);
  g_late.fetch_add(now.late_entries - s.seen.late_entries, std::memory_order_relaxed);
  g_ends.fetch_add(now.ends - s.seen.ends, std::memory_order_relaxed);
  g_losses.fetch_add(now.losses - s.seen.losses, std::memory_order_relaxed);
  s.seen = now;
}

void clear_state(State& s) {
  s.receiver.reset();
  s.seen = {};
  s.in_call = s.has_identity = false;
  s.last_event_ms = 0;
}
}  // namespace

bool init() {
  if (g_state) return true;
#if defined(ESP_PLATFORM)
  void* mem = heap_caps_calloc(1, sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  void* mem = std::calloc(1, sizeof(State));
#endif
  if (!mem) return false;
  g_state = new (mem) State();
  g_head = g_tail = g_flush = 0;
  g_headers = g_failures = g_late = g_ends = g_losses = g_events = g_calls = g_voice = g_noisy = g_dropped = 0;
  g_releasing.store(false, std::memory_order_release);
  return true;
}

void release() {
  if (!g_state) return;
  g_releasing.store(true, std::memory_order_release);
  while (g_readers.load(std::memory_order_acquire) != 0) {}   // a pop is a short copy
  State* s = g_state;
  g_state = nullptr;
  s->~State();
#if defined(ESP_PLATFORM)
  heap_caps_free(s);
#else
  std::free(s);
#endif
}

void reset() {
  if (!g_state) return;
  clear_state(*g_state);
  // Queued speech belongs to the stream that just ended. Only the consumer moves the tail (it may be copying a slot
  // right now), so the producer (the caller) just marks how far the stale messages reach.
  g_flush.store(g_head.load(std::memory_order_relaxed), std::memory_order_release);
}

void set_voice_enabled(bool enabled) { g_voice_on.store(enabled, std::memory_order_relaxed); }

bool process(const dv::Iq48* in, size_t n, uint32_t now_ms, EventSink sink) {
  if (!g_state) return false;
  State& s = *g_state;
  s.headerless_voice = false;
  s.sink = sink;
  s.now_ms = now_ms;
  while (n) {
    const size_t m = std::min(n, kBlock);
    for (size_t i = 0; i < m; ++i) s.block[i] = {in[i].re, in[i].im};
    const bool ok = s.receiver.feed(s.block, m, on_event, &s);
    count(s);
    if (!ok) clear_state(s);               // non-finite input: start over
    in += m;
    n -= m;
  }
  s.sink = nullptr;
  return s.headerless_voice;
}

bool pop_voice(VoiceMsg* out) {
  g_readers.fetch_add(1, std::memory_order_acq_rel);
  bool ok = false;
  if (out && !g_releasing.load(std::memory_order_acquire) && g_state) {
    uint32_t tail = g_tail.load(std::memory_order_relaxed);
    const uint32_t flush = g_flush.load(std::memory_order_acquire);
    if (static_cast<int32_t>(flush - tail) > 0) {
      tail = flush;
      g_tail.store(tail, std::memory_order_release);
    }
    if (tail != g_head.load(std::memory_order_acquire)) {
      *out = g_state->ring[tail % kVoiceRing];          // the slot stays reserved until the tail moves
      // A reset during the copy makes the message stale; the next call discards it.
      ok = static_cast<int32_t>(g_flush.load(std::memory_order_acquire) - tail) <= 0;
      if (ok) g_tail.store(tail + 1, std::memory_order_release);
    }
  }
  g_readers.fetch_sub(1, std::memory_order_acq_rel);
  return ok;
}

Stats stats() {
  return {g_headers.load(), g_failures.load(), g_late.load(), g_ends.load(), g_losses.load(), g_events.load(), g_calls.load(),
          g_voice.load(), g_noisy.load(), g_dropped.load()};
}

}  // namespace orcsdr::dv_dstar

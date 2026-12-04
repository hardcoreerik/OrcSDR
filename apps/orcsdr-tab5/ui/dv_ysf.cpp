#include "dv_ysf.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>

#include "orcsdr_digital_voice_rx/ysf_frontend.hpp"
#include "orcsdr_digital_voice_rx/ysf_payload.hpp"

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

namespace orcsdr::dv_ysf {
namespace {
namespace rx = orcsdr::digital_voice_rx::ysf;
namespace ui = digital_voice_ui;

constexpr size_t kBlock = 256;             // samples converted per front-end call
constexpr uint32_t kEventPeriodMs = 480;   // repeat of an unchanged live call

struct State {
  rx::Frontend frontend;
  rx::PayloadDecoder payload;
  rx::Callsigns calls;
  rx::IQSample block[kBlock];
  VoiceMsg ring[kVoiceRing];
  // The sink and clock of the process() call in progress.
  EventSink sink = nullptr;
  uint32_t now_ms = 0;
  uint32_t call = 0, last_frame_ms = 0, last_event_ms = 0;
  bool in_call = false;
};

State* g_state = nullptr;
std::atomic<uint32_t> g_head{0}, g_tail{0};
std::atomic<uint32_t> g_flush{0};          // queue position of the newest reset: older messages are stale
std::atomic<uint32_t> g_readers{0};
std::atomic<bool> g_releasing{false}, g_voice_on{false};
std::atomic<uint32_t> g_stream{0};         // counts resets
std::atomic<uint32_t> g_acquisitions{0}, g_frames{0}, g_fich{0}, g_events{0}, g_calls{0}, g_voice{0}, g_dropped{0};

void queue_voice(const VoiceMsg& m) {
  if (!g_voice_on.load(std::memory_order_relaxed)) return;
  const uint32_t head = g_head.load(std::memory_order_relaxed);
  if (head - g_tail.load(std::memory_order_acquire) >= kVoiceRing) {
    g_dropped.fetch_add(m.count, std::memory_order_relaxed);
    return;
  }
  g_state->ring[head % kVoiceRing] = m;
  g_state->ring[head % kVoiceRing].stream = g_stream.load(std::memory_order_relaxed);
  g_head.store(head + 1, std::memory_order_release);
}

void copy_call(char (&out)[kCallsignChars + 1], const std::array<char, rx::kCallsignBytes + 1>& in) {
  static_assert(sizeof(out) == sizeof(in), "callsign sizes differ");
  std::memcpy(out, in.data(), sizeof(out));
  out[kCallsignChars] = 0;
  for (size_t i = std::strlen(out); i && out[i - 1] == ' '; --i) out[i - 1] = 0;   // sent padded to ten characters
}

void on_frame(State& s, const rx::FramePayload& f) {
  g_frames.fetch_add(1, std::memory_order_relaxed);
  if (f.fich_valid) g_fich.fetch_add(1, std::memory_order_relaxed);
  const bool header = f.fich_valid && f.fich.frame_type == 0;
  const bool terminator = f.fich_valid && f.fich.frame_type == 2;
  const bool stale = s.now_ms - s.last_frame_ms > kCallGapMs;
  const bool new_call = f.new_lock || header || !s.in_call || stale;
  if (new_call && !terminator) {
    ++s.call;
    g_calls.fetch_add(1, std::memory_order_relaxed);
    s.in_call = true;
  }
  if ((new_call && !terminator) || stale) s.calls = rx::Callsigns{};      // identity never carries into another transmission
  s.last_frame_ms = s.now_ms;
  const bool changed = rx::update_callsigns(f, s.calls);

  if (f.voice_count) {
    VoiceMsg m;
    m.count = static_cast<uint8_t>(std::min<size_t>(f.voice_count, kFramesPerMsg));
    m.call = s.call;
    m.t_ms = s.now_ms;
    for (unsigned i = 0; i < m.count; ++i) {
      m.disagreements[i] = f.voice[i].disagreements;
      std::memcpy(m.bits[i], f.voice[i].bits.data(), kParamBits);
    }
    g_voice.fetch_add(m.count, std::memory_order_relaxed);
    queue_voice(m);
  }
  if (terminator && s.in_call) {
    VoiceMsg m;
    m.end = true;
    m.call = s.call;
    m.t_ms = s.now_ms;
    queue_voice(m);
  }

  // An event needs this frame's own CRC-valid FICH. New call, new callsign, the end, or a slow repeat.
  if (f.fich_valid && s.sink && (new_call || changed || terminator || s.now_ms - s.last_event_ms >= kEventPeriodMs)) {
    dv_radio::Event e;
    e.protocol = ui::Protocol::ysf;
    e.evidence = s.calls.source[0] ? ui::Evidence::identity_valid : ui::Evidence::integrity_valid;
    e.ysf_fich_valid = true;
    e.ysf_fich_raw = f.fich.raw;
    copy_call(e.ysf_source, s.calls.source);
    copy_call(e.ysf_destination, s.calls.destination);
    s.sink(e);
    s.last_event_ms = s.now_ms;
    g_events.fetch_add(1, std::memory_order_relaxed);
  }
  if (terminator) s.in_call = false;
}

void on_symbol(const rx::FrontendSymbol& symbol, void* user) noexcept {
  State& s = *static_cast<State*>(user);
  if (symbol.acquired) g_acquisitions.fetch_add(1, std::memory_order_relaxed);
  rx::FramePayload frame{};
  if (s.payload.push(symbol, frame)) on_frame(s, frame);
}

void clear_state(State& s) {
  s.frontend.reset();
  s.payload.reset();
  s.calls = rx::Callsigns{};
  s.in_call = false;
  s.last_frame_ms = s.last_event_ms = 0;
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
  g_acquisitions = g_frames = g_fich = g_events = g_calls = g_voice = g_dropped = 0;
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
  g_stream.fetch_add(1, std::memory_order_relaxed);
  // Queued speech belongs to the stream that just ended. Only the consumer moves the tail (it may be copying a slot
  // right now), so the producer (the caller) just marks how far the stale messages reach.
  g_flush.store(g_head.load(std::memory_order_relaxed), std::memory_order_release);
}

void set_voice_enabled(bool enabled) { g_voice_on.store(enabled, std::memory_order_relaxed); }

void process(const dv::Iq48* in, size_t n, uint32_t now_ms, EventSink sink) {
  if (!g_state) return;
  State& s = *g_state;
  s.sink = sink;
  s.now_ms = now_ms;
  while (n) {
    const size_t m = std::min(n, kBlock);
    for (size_t i = 0; i < m; ++i) s.block[i] = {in[i].re, in[i].im};
    if (!s.frontend.feed(s.block, m, on_symbol, &s)) clear_state(s);   // non-finite input: start over
    in += m;
    n -= m;
  }
  s.sink = nullptr;
}

uint32_t stream() { return g_stream.load(std::memory_order_relaxed); }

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
  return {g_acquisitions.load(), g_frames.load(), g_fich.load(), g_events.load(), g_calls.load(), g_voice.load(), g_dropped.load()};
}

}  // namespace orcsdr::dv_ysf

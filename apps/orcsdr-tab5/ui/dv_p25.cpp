#include "dv_p25.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

namespace orcsdr::dv_p25 {
namespace {

namespace ui = digital_voice_ui;

VoiceMsg* g_ring = nullptr;
std::atomic<uint32_t> g_head{0}, g_tail{0};
std::atomic<bool> g_voice_on{false};
std::atomic<uint32_t> g_identity_events{0}, g_grant_events{0}, g_voice_frames{0}, g_voice_dropped{0};

// Producer-side state (decode worker only).
uint32_t g_call = 0;
uint32_t g_last_voice_ms = 0;
uint32_t g_now_ms = 0;
uint32_t g_last_tsbk = 0, g_last_identity_ms = 0, g_last_grant_ms = 0, g_last_poll_ms = 0;
bool g_have_identity = false;
uint32_t g_ident_wacn = 0;
uint16_t g_ident_sysid = 0, g_ident_nac = 0;
uint8_t g_ident_rfss = 0, g_ident_site = 0;

void* alloc_bytes(size_t bytes) {
#if defined(ESP_PLATFORM)
  return heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  return std::calloc(1, bytes);
#endif
}
void free_bytes(void* p) {
#if defined(ESP_PLATFORM)
  heap_caps_free(p);
#else
  std::free(p);
#endif
}

// p25core calls this from process_channel_iq on the worker. Returning false tells the core the consumer is full (it counts the drop).
bool on_voice_frame(const p25core::VoiceFrame& frame, void*) {
  if (!g_ring || !g_voice_on.load(std::memory_order_relaxed)) return true;       // nobody listening: not an overrun
  const uint32_t head = g_head.load(std::memory_order_relaxed);
  const uint32_t tail = g_tail.load(std::memory_order_acquire);
  if (head - tail >= kVoiceRing) {
    g_voice_dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  if (g_last_voice_ms == 0 || g_now_ms - g_last_voice_ms > 400u) ++g_call;        // a pause of 400 ms or more: a new voice sequence
  g_last_voice_ms = g_now_ms ? g_now_ms : 1u;
  VoiceMsg& m = g_ring[head % kVoiceRing];
  std::memcpy(m.bits, frame.bits, sizeof(m.bits));
  m.seq = frame.sequence;
  m.t_ms = g_now_ms;
  m.call = g_call;
  m.enc = frame.encryption;
  const p25core::Snapshot s = p25core::snapshot();
  m.es_total = s.encryption_sync_good + s.encryption_sync_failed;
  g_head.store(head + 1, std::memory_order_release);
  g_voice_frames.fetch_add(1, std::memory_order_relaxed);
  return true;
}

void fill_identity(dv_radio::Event& e, const p25core::Snapshot& s) {
  e.nac = s.nac;
  e.nac_valid = s.nid_good > 0;
  e.p25_identity = s.identity_valid;
  e.wacn = s.wacn;
  e.sysid = s.system_id;
  e.rfss = s.rfss;
  e.site = s.site;
}

// Identity and grants are state in the shared receiver, not callbacks: look for change after each chunk (cheap, every few milliseconds).
void poll(const p25core::Snapshot& s, uint32_t now_ms, EventSink sink) {
  if (!sink) return;
  const bool ident_changed = s.identity_valid && (!g_have_identity || s.wacn != g_ident_wacn || s.system_id != g_ident_sysid ||
                                                  s.nac != g_ident_nac || s.rfss != g_ident_rfss || s.site != g_ident_site);
  // A verified control message is a verified event: report identity when it changes and then about once a second while TSBKs keep passing.
  const bool tsbk_moving = s.tsbk_good != g_last_tsbk && now_ms - g_last_identity_ms >= 1000u;
  if ((s.nid_good > 0 && (ident_changed || tsbk_moving)) && (s.identity_valid || s.tsbk_good > 0)) {
    dv_radio::Event e;
    e.protocol = ui::Protocol::p25_phase1;
    e.evidence = ui::Evidence::integrity_valid;
    fill_identity(e, s);
    sink(e);
    g_identity_events.fetch_add(1, std::memory_order_relaxed);
    g_last_identity_ms = now_ms;
    g_last_tsbk = s.tsbk_good;
    if (s.identity_valid) {
      g_have_identity = true;
      g_ident_wacn = s.wacn; g_ident_sysid = s.system_id; g_ident_nac = s.nac; g_ident_rfss = s.rfss; g_ident_site = s.site;
    }
  }
  const p25core::Grant& g = s.current_grant;
  if (g.valid && g.seen_ms != g_last_grant_ms) {
    g_last_grant_ms = g.seen_ms;
    dv_radio::Event e;
    e.protocol = g.tdma ? ui::Protocol::p25_phase2 : ui::Protocol::p25_phase1;
    e.evidence = ui::Evidence::identity_valid;            // a TSBK that passed its CRC carries the talkgroup and the source unit
    fill_identity(e, s);
    e.destination_id = g.talkgroup;
    e.has_destination = true;
    e.group_call = true;
    e.source_id = g.source_id;
    e.has_source = g.source_id != 0;
    e.encrypted = g.encrypted;
    e.emergency = g.emergency;
    e.grant_hz = g.frequency_hz;
    e.slot = g.tdma ? static_cast<uint8_t>(g.slot + 1u) : 0;
    e.slot_valid = g.tdma;
    sink(e);
    g_grant_events.fetch_add(1, std::memory_order_relaxed);
  }
}

}  // namespace

bool init() {
  if (g_ring) return true;
  g_ring = static_cast<VoiceMsg*>(alloc_bytes(sizeof(VoiceMsg) * kVoiceRing));
  g_head.store(0); g_tail.store(0);
  return g_ring != nullptr;
}

void release() {
  g_voice_on.store(false, std::memory_order_release);
  void* p = g_ring;
  g_ring = nullptr;
  if (p) free_bytes(p);
}

void reset(uint32_t now_ms) {
  p25core::reset(now_ms);
  g_tail.store(g_head.load(std::memory_order_acquire), std::memory_order_release);   // drop queued frames: they belong to the old stream
  g_call = 0; g_last_voice_ms = 0;
  g_last_tsbk = 0; g_last_identity_ms = 0; g_last_grant_ms = 0; g_last_poll_ms = 0;
  g_have_identity = false;
}

void configure(p25core::Modulation modulation, float timing_gain, float carrier_gain) {
  p25core::configure(modulation, timing_gain, carrier_gain);
}

void set_voice_enabled(bool enabled) { g_voice_on.store(enabled, std::memory_order_release); }

void process(const dv::Iq48* in, size_t n, uint32_t now_ms, EventSink sink) {
  g_now_ms = now_ms;
  // Installs the voice sink for this chunk and runs the core's per-chunk bookkeeping (modulation choice, health) with no IQ of its own.
  p25core::process_cu8(nullptr, 0, now_ms, on_voice_frame, nullptr);
  // The core's own front end works on raw cu8 counts (about +-128), the shared channelizer produces +-1: scale to match.
  for (size_t i = 0; i < n; ++i) p25core::process_channel_iq(in[i].re * 127.5f, in[i].im * 127.5f, now_ms);
  if (now_ms - g_last_poll_ms >= 20u) {                    // identity and grants change at most a few times a second: copying the receiver state every chunk is wasted work
    g_last_poll_ms = now_ms;
    poll(p25core::snapshot(), now_ms, sink);
  }
}

bool pop_voice(VoiceMsg* out) {
  if (!out || !g_ring) return false;
  const uint32_t tail = g_tail.load(std::memory_order_relaxed);
  if (tail == g_head.load(std::memory_order_acquire)) return false;
  *out = g_ring[tail % kVoiceRing];
  g_tail.store(tail + 1, std::memory_order_release);
  return true;
}

Stats stats() {
  Stats s;
  s.identity_events = g_identity_events.load(std::memory_order_relaxed);
  s.grant_events = g_grant_events.load(std::memory_order_relaxed);
  s.voice_frames = g_voice_frames.load(std::memory_order_relaxed);
  s.voice_dropped = g_voice_dropped.load(std::memory_order_relaxed);
  return s;
}

p25core::Snapshot snapshot() { return p25core::snapshot(); }

}  // namespace orcsdr::dv_p25

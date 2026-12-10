#include "dv_radio.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>

#include "dv_channelizer.hpp"
#include "orcsdr_dmr/d1_bridge.hpp"
#include "orcsdr_dmr/d1_call.hpp"
#include "orcsdr_nxdn/decoder.hpp"
#include "dv_p25.hpp"
#include "dv_p25p2.hpp"
#include "dv_dstar.hpp"
#include "dv_settle.hpp"
#include "dv_settle_probe.hpp"
#include "dv_window_probe.hpp"
#include "dv_window_judge.hpp"
#include "dv_window_reuse.hpp"
#include "dv_ysf.hpp"
#if ORCSDR_NXDN_BENCH_VOICE
#include "voice_gate.hpp"
#endif
#include "orcsdr_nxdn/frontend.hpp"

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

namespace orcsdr::dv_radio {
namespace {
namespace ui = digital_voice_ui;
namespace dmr1 = dmr::d1::integration;

constexpr uint32_t kGapResetMs = 250;    // longer without a block = IQ discontinuity
constexpr uint32_t kStatsPeriodMs = 250;
constexpr size_t kSlicePairs = 2048;     // input pairs per DSP slice (bounds stack and latency)
constexpr size_t kOutPerSlice = kSlicePairs / dv::Channelizer::kDecimation + 2;
constexpr size_t kRing = 32;             // event ring
constexpr size_t kVoiceRing = 12;        // qualified voice groups waiting for the voice task (12 x 360 ms = 4.3 s)
constexpr uint32_t kSampleRing = 32768;  // 48 kS/s samples between the DSP task and the worker (0.68 s, 256 KiB PSRAM)
constexpr size_t kWorkerChunk = 512;     // samples per worker step (keeps the worker preemptible and the timing fine-grained)
static_assert((kSampleRing & (kSampleRing - 1)) == 0, "ring size must be a power of two");

// The decoders' per-sample state (filter histories and taps, ~25 KiB) is the hot working set of the worker. It lives in PSRAM.
// MEASURED on the Tab5 (2026-11-27, same firmware, same plan, 12 s of scanning each): with the state in internal RAM the DMR decoder cost
// 3.97 us per sample (worker 82 percent busy, sample ring overflowing, main loop starved to about 3 percent of core 0, touch lost);
// with the state in PSRAM it cost 1.14 us (worker 22 percent, no ring drops). The earlier belief that internal RAM is faster was wrong
// on this board, and which of the two a boot got depended on how much internal RAM happened to be free. Set kDecodersInInternalRam only
// after measuring again.
constexpr bool kDecodersInInternalRam = false;
struct Decoders {
#if ORCSDR_NXDN_BENCH_VOICE
  nxdn::voice::Gate voice_gate;
  uint32_t stream_epoch = 0, listen_epoch = 0, gate_fence = 0, sent_call = 0;
#endif
  dmr1::Receiver dmr;
  dmr::d1::CallManager calls;   // privacy / identity / continuity gate between D1 voice groups and the voice task
  nxdn::CompactFrontend f48{nxdn::Mode::nxdn48, 24000.0};   // fed through dec2 (half rate): NXDN48 at 48 kS/s exceeds one core
  dv::Decimator2 dec2;
  nxdn::Decoder d48{nxdn::Mode::nxdn48};
  nxdn::CompactFrontend f96{nxdn::Mode::nxdn96};
  nxdn::Decoder d96{nxdn::Mode::nxdn96};
};
struct State {
  dv::Channelizer channelizer;
  Decoders* dec = nullptr;
  bool dec_internal = false;
  dv::Iq48 out[kOutPerSlice];                 // DSP task: channelizer output
  dmr::d1::ComplexSample dmr_in[kWorkerChunk];   // decode side (worker, or the DSP task when there is no worker)
  nxdn::IQSample nx_in[kWorkerChunk];
  Event ring[kRing];
  VoiceMsg vring[kVoiceRing];
  uint32_t last_stats_ms = 0;
  // Decode-thread-owned DMR signal diagnostics (published via g_diag_seq seqlock into diag).
  int16_t dmr_sym_ring[96]{};
  uint8_t dmr_sym_head = 0, dmr_sym_count = 0;
  uint32_t dmr_sym_total = 0, dmr_sym_published = 0, dmr_sym_seq = 0;
  // Live raw FM discriminator baseline (4800 Hz decimated from 48 kS/s channelized IQ: real signal, never synthetic).
  float disc_prev_re = 0.0f, disc_prev_im = 0.0f;
  bool disc_have_prev = false;
  uint8_t disc_decim = 0;
  int16_t disc_ring[96]{};
  uint8_t disc_head = 0, disc_count = 0;
  uint32_t disc_total = 0, disc_published = 0, disc_seq = 0;
  float disc_rms_sq_ema = 0.0f;
  uint32_t last_lock_ms = 0;
  int32_t hold_dev_t = 0, hold_snr_t = 0;
  bool hold_dev = false, hold_snr = false;
  struct DataBerWin { uint16_t errs; uint16_t bits; };
  DataBerWin data_ber_win[8]{};
  uint8_t data_ber_head = 0, data_ber_count = 0;
  uint32_t data_ber_ms = 0;
  SignalDiag diag{};
};

Hooks g_hooks{};
dv_iq_rec::Recorder g_iq;                          // DEVELOPMENT IQ capture; its 5.76 MB ring is allocated only while enabled
State* g_state = nullptr;
dv::Iq48* g_ring = nullptr;                      // sample ring (PSRAM), producer = DSP task, consumer = worker
std::atomic<uint32_t> g_ring_w{0}, g_ring_r{0};  // monotonic positions
std::atomic<uint32_t> g_reset_gen{0}, g_reset_pos{0};   // DSP -> worker: discard everything before reset_pos, reset decoders
std::atomic<bool> g_worker_run{false}, g_worker_on{false};
std::atomic<uint32_t> g_dec_internal_bytes{0};
std::atomic<uint32_t> g_ring_drops{0}, g_ring_fill_max{0};
std::atomic<uint64_t> g_worker_busy_us{0};
uint32_t g_start_us_ms = 0;
std::atomic<bool> g_running{false}, g_in_offer{false}, g_apply_pending{false};
std::atomic<uint8_t> g_mask{kMaskAuto};
std::atomic<uint32_t> g_channel_hz{0}, g_epoch{0}, g_settle_until{0}, g_last_block_ms{0};
std::atomic<uint32_t> g_tune_ms{0}, g_seen_block_ms{0};   // the last tune request; the last live block, used or not
dv_acq::Gate g_gate;                                      // acquisition metadata: which blocks belong to the wanted centre
std::atomic<bool> g_metadata{false};                      // the running stream's blocks carry it
std::atomic<uint32_t> g_land_ms{0}, g_land_total_ms{0};   // tune request to the first usable block
std::atomic<int32_t> g_offset_hz{kChannelOffsetHz};       // where the wanted channel sits above the tuned centre
std::atomic<uint32_t> g_centre_hz{0}, g_window_moves{0};  // the centre last accepted (0 = unknown); channel changes without a retune
bool g_last_reused = false;                                // UI task only
std::atomic<uint32_t> g_window_id{1}, g_window_step{0};     // changes with every hardware retune; the sweep's raster (0 = not a sweep)
std::atomic<uint32_t> g_stream_window{0}, g_stream_centre{0};   // the window the blocks being processed belong to
std::atomic<uint32_t> g_blocks{0}, g_wrong_rate{0}, g_settle_skipped{0}, g_gaps{0}, g_loss_events{0};
std::atomic<uint32_t> g_events{0}, g_dropped{0}, g_seq{0};
std::atomic<uint32_t> g_max_us{0}, g_level_milli{0}, g_level_micro{0};
std::atomic<uint32_t> g_level_tune{0};              // tune generation of the block the levels were measured on
std::atomic<uint64_t> g_total_us{0}, g_samples{0}, g_us_ch{0}, g_us_dmr{0}, g_us_n48{0}, g_us_n96{0};
// Samples actually delivered to each decoder (48 kS/s for DMR and NXDN96, 24 kS/s after the half-rate decimator for NXDN48). `pairs` counts the raw
// 240 kS/s complex input pairs and is not comparable with these.
std::atomic<uint64_t> g_smp_dmr{0}, g_smp_n48{0}, g_smp_n96{0}, g_us_p25{0}, g_smp_p25{0};
std::atomic<uint64_t> g_us_ysf{0}, g_smp_ysf{0};
std::atomic<uint64_t> g_us_dstar{0}, g_smp_dstar{0};
// Which retune samples belong to. A decode can still be running, or queued, when the channel changes: its results must
// never take the new channel's name.
//   g_tune_gen   two per accepted retune (UI task), odd while the new channel is being written
//   g_stream_*   what the samples now being queued were received under (DSP task, set when it applies the retune)
//   g_dec_*      what the decoders were last reset for (taken from g_stream_* by whoever resets them)
std::atomic<uint32_t> g_tune_gen{0};
std::atomic<uint32_t> g_stream_tune{0}, g_stream_channel{0}, g_stream_epoch{0};
std::atomic<uint32_t> g_listen_tune{0}, g_listen_ms{0};   // IQ processed since the tune g_listen_tune
uint32_t g_listen_pairs = 0;                              // DSP task: samples not yet counted as a whole millisecond
std::atomic<uint32_t> g_stream_seq{0};                    // odd while the DSP task publishes them with a reset request
std::atomic<uint32_t> g_dec_tune{0}, g_dec_channel{0}, g_dec_epoch{0};
// Activity times, tagged with the retune they were heard under (upper half): a time from an earlier one reads as none.
std::atomic<uint64_t> g_verified_at{0}, g_identity_at{0};
std::atomic<uint64_t> g_voice_at{0};   // newest voice that no verified event stands for (D-STAR late entry)
std::atomic<uint64_t> g_candidate_at{0};       // upper 32: retune gen, lower 8: protocol mask bitmask (0 = none)
std::atomic<uint32_t> g_dmr_acq{0}, g_dmr_id{0}, g_dmr_ev{0};
std::atomic<uint32_t> g_n48_frames{0}, g_n48_valid{0}, g_n96_frames{0}, g_n96_valid{0};
std::atomic<uint32_t> g_ring_head{0}, g_ring_tail{0};
std::atomic<uint32_t> g_vring_head{0}, g_vring_tail{0}, g_voice_dropped{0}, g_voice_flushes{0}, g_voice_pending_lost{0};
std::atomic<bool> g_voice_queue_on{false};
std::atomic<uint32_t> g_voice_readers{0};      // pop_voice() calls in flight: stop() waits for them before freeing the queue
std::atomic<bool> g_state_stopping{false};
uint32_t g_call_serial = 0;
#if ORCSDR_NXDN_BENCH_VOICE
// The DSP publishes the stream epoch with its ring discard position. A worker
// finishing an older chunk cannot relabel it with a newly selected channel.
std::atomic<uint32_t> g_reset_epoch{0}, g_nx_call{0}, g_nx_listen{0};
std::atomic<uint32_t> g_nx_qualified{0}, g_nx_queued{0}, g_nx_dropped{0};
#endif
// Snapshot of decoder-owned voice counters, published by the decode side (the worker) for any reader thread.
std::atomic<uint32_t> g_vs[16];
std::atomic<uint8_t> g_vpriv[3], g_vactive[3];
std::atomic<uint32_t> g_diag_seq{0};
std::atomic<uint32_t> g_dmr_crc_fail{0}, g_dmr_fec_corr{0};
std::atomic<bool> g_replay{false};
uint64_t g_last_lost = 0;
uint32_t g_tune_calls = 0, g_tune_refused = 0, g_alloc_failed = 0;
bool g_owns_rate = false;
uint32_t g_baseline_acq = 0, g_baseline_n48 = 0, g_baseline_n96 = 0;   // sync-level counters at the last tune

uint32_t now() { return g_hooks.now_ms ? g_hooks.now_ms() : 0u; }
uint32_t micros32() { return g_hooks.micros ? g_hooks.micros() : 0u; }

bool decoding_current() { return g_dec_tune.load(std::memory_order_acquire) == g_tune_gen.load(std::memory_order_acquire); }
void mark(std::atomic<uint64_t>& at, uint32_t ms) {
  at.store((static_cast<uint64_t>(g_dec_tune.load(std::memory_order_relaxed)) << 32) | (ms ? ms : 1u), std::memory_order_release);
}
uint32_t marked(const std::atomic<uint64_t>& at) {
  const uint64_t v = at.load(std::memory_order_acquire);
  return static_cast<uint32_t>(v >> 32) == g_tune_gen.load(std::memory_order_acquire) ? static_cast<uint32_t>(v) : 0u;
}
uint8_t protocol_mask(ui::Protocol p) {
  switch (p) {
    case ui::Protocol::dmr: return kMaskDmr;
    case ui::Protocol::nxdn48: return kMaskNxdn48;
    case ui::Protocol::nxdn96: return kMaskNxdn96;
    case ui::Protocol::p25_phase1:
    case ui::Protocol::p25_phase2: return kMaskP25;
    case ui::Protocol::ysf: return kMaskYsf;
    case ui::Protocol::dstar: return kMaskDstar;
    default: return 0u;
  }
}
void mark_candidate(uint8_t proto_mask) {
  const uint32_t tune = g_dec_tune.load(std::memory_order_relaxed);
  if (tune == 0u || proto_mask == 0u) return;
  uint64_t cur = g_candidate_at.load(std::memory_order_relaxed);
  while (true) {
    const uint8_t prev = (static_cast<uint32_t>(cur >> 32) == tune) ? static_cast<uint8_t>(cur & 0xffu) : 0u;
    const uint64_t next = (static_cast<uint64_t>(tune) << 32) | static_cast<uint64_t>(prev | proto_mask);
    if (cur == next || g_candidate_at.compare_exchange_weak(cur, next, std::memory_order_release, std::memory_order_relaxed)) break;
  }
}

void* alloc_fast(size_t bytes, bool* internal) {
#if defined(ESP_PLATFORM)
  void* p = heap_caps_calloc(1, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (p) { *internal = true; return p; }
#else
  (void)bytes;
#endif
  *internal = false;
  return nullptr;
}
void* alloc_state(size_t bytes) {
#if defined(ESP_PLATFORM)
  return heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  return std::calloc(1, bytes);
#endif
}
void free_state(void* p) {
#if defined(ESP_PLATFORM)
  heap_caps_free(p);
#else
  std::free(p);
#endif
}

void push(const Event& base) {
  if (!g_state || !decoding_current()) return;       // decoded from the channel before a retune: nothing to report it against
  const uint32_t head = g_ring_head.load(std::memory_order_relaxed);
  const uint32_t tail = g_ring_tail.load(std::memory_order_acquire);
  if (head - tail >= kRing) {
    g_dropped.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  Event e = base;
  e.seq = g_seq.fetch_add(1, std::memory_order_relaxed) + 1;
  e.t_ms = now();
  e.frequency_hz = g_dec_channel.load(std::memory_order_relaxed);
  e.epoch = g_dec_epoch.load(std::memory_order_relaxed);
  e.replay = g_replay.load(std::memory_order_relaxed);
  g_state->ring[head % kRing] = e;
  g_ring_head.store(head + 1, std::memory_order_release);
  g_events.fetch_add(1, std::memory_order_relaxed);
  mark(g_verified_at, e.t_ms);
  if (e.evidence == ui::Evidence::identity_valid) {
    mark(g_identity_at, e.t_ms);
    g_iq.trigger(e.t_ms, e.frequency_hz, g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0u);
  }
  mark_candidate(protocol_mask(e.protocol));   // a verified event is more than a candidate
}

void on_dstar_event(const Event& e) { push(e); } // dv_dstar sink: radio header events
void on_ysf_event(const Event& e) { push(e); }   // dv_ysf sink: FICH and callsign events
void on_p25_event(const Event& e) { push(e); }   // dv_p25 sink: P25 identity and grant events join the same ring as DMR and NXDN

void push_voice(const VoiceMsg& m) {
  if (!g_state || !g_voice_queue_on.load(std::memory_order_relaxed)) return;
  if (m.kind != VoiceKind::flush && !decoding_current()) return;
  const uint32_t head = g_vring_head.load(std::memory_order_relaxed);
  const uint32_t tail = g_vring_tail.load(std::memory_order_acquire);
  if (head - tail >= kVoiceRing) {
    g_voice_dropped.fetch_add(1, std::memory_order_relaxed);
#if ORCSDR_NXDN_BENCH_VOICE
    if (m.nxdn_words) { g_nx_dropped += m.nxdn_words; return; }
#endif
    if (m.kind == VoiceKind::group) g_voice_pending_lost.fetch_add(1u + m.lost_superframes, std::memory_order_relaxed);
    return;
  }
  VoiceMsg& slot = g_state->vring[head % kVoiceRing];
  slot = m;
  slot.t_ms = now();
  slot.frequency_hz = g_dec_channel.load(std::memory_order_relaxed);
#if ORCSDR_NXDN_BENCH_VOICE
  if (m.nxdn_words) g_nx_queued += m.nxdn_words;
  else
#endif
  if (m.kind == VoiceKind::group) {
    const uint32_t extra = g_voice_pending_lost.exchange(0, std::memory_order_relaxed);
    slot.lost_superframes = static_cast<uint16_t>(slot.lost_superframes + extra);
  }
  g_vring_head.store(head + 1, std::memory_order_release);
}
void on_voice_group(const dmr::d1::VoiceGroup& g, void*) noexcept { g_state->dec->calls.on_group(g); }
void on_qualified(const dmr::d1::QualifiedGroup& q, void*) noexcept {
  VoiceMsg m;
  m.kind = VoiceKind::group;
  m.slot = q.slot; m.colour_code = q.colour_code; m.group_call = q.group_call; m.new_call = q.new_call;
  m.lost_superframes = static_cast<uint16_t>(q.lost_superframes > 0xffffu ? 0xffffu : q.lost_superframes);
  m.source_id = q.source_id; m.destination_id = q.destination_id;
  if (q.new_call) ++g_call_serial;
  m.call_serial = g_call_serial;
  for (size_t i = 0; i < kVoicePayloadBytes; ++i) m.payload[i] = q.group->payload[i];
  m.has_c0_soft = q.group->has_c0_soft;
  if (m.has_c0_soft) {
    for (size_t i = 0; i < kVoiceC0SoftBytes; ++i) m.c0_soft[i] = q.group->c0_soft[i];
  }
  // A qualified voice group is verified activity: it extends the scanner's hold for as long as the call lasts.
  if (!decoding_current()) return;
  mark(g_verified_at, now());
  mark(g_identity_at, now());   // a qualified call is the strongest evidence there is
  g_iq.trigger(now(), g_dec_channel.load(std::memory_order_relaxed), g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0u);
  mark_candidate(kMaskDmr);
  push_voice(m);
}
void on_voice_notice(const dmr::d1::Notice& n, void*) noexcept {
  VoiceMsg m;
  m.kind = n.kind == dmr::d1::NoticeKind::call_ended ? VoiceKind::call_ended
         : n.kind == dmr::d1::NoticeKind::protected_voice ? VoiceKind::protected_voice : VoiceKind::unqualified;
  m.slot = n.slot;
  m.call_serial = g_call_serial;
  if (n.kind != dmr::d1::NoticeKind::call_ended && decoding_current()) g_iq.trigger(now(), g_dec_channel.load(std::memory_order_relaxed), g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0u);   // voice we could not qualify: the cases worth keeping
  push_voice(m);
}

void on_dmr_symbol(std::int16_t dev_hz, float, void*) noexcept {
  if (!g_state) return;
  g_state->dmr_sym_ring[g_state->dmr_sym_head] = dev_hz;
  g_state->dmr_sym_head = static_cast<uint8_t>((g_state->dmr_sym_head + 1u) % 96u);
  if (g_state->dmr_sym_count < 96u) ++g_state->dmr_sym_count;
  ++g_state->dmr_sym_total;
}

void on_dmr(const dmr1::Event& ev, void*) noexcept {
  const dmr::d1::Event& d = ev.decoded;
  g_state->dec->calls.on_data(d);
  g_dmr_ev.fetch_add(1, std::memory_order_relaxed);
  if (decoding_current()) mark_candidate(kMaskDmr);
  if (d.bptc_valid && !d.integrity_valid) {
    g_dmr_crc_fail.fetch_add(1, std::memory_order_relaxed);
  }
  // Only events that passed RS/CRC (integrity_valid) become UI events; sync/slot-type alone stay counters.
  if (!d.integrity_valid) return;
  const uint32_t fec_bits = (d.golay_valid ? static_cast<uint32_t>(d.golay_corrected_bits) : 0u) +
                            (d.bptc_valid ? static_cast<uint32_t>(d.bptc_corrected_bits) : 0u);
  const uint32_t coded_bits = (d.golay_valid ? 20u : 0u) + (d.bptc_valid ? 196u : 0u);
  if (fec_bits) g_dmr_fec_corr.fetch_add(fec_bits, std::memory_order_relaxed);
  if (coded_bits > 0u) {
    const uint16_t e_clamped = static_cast<uint16_t>(std::min<uint32_t>(fec_bits, coded_bits));
    g_state->data_ber_win[g_state->data_ber_head] = {e_clamped, static_cast<uint16_t>(coded_bits)};
    g_state->data_ber_head = static_cast<uint8_t>((g_state->data_ber_head + 1u) & 7u);
    if (g_state->data_ber_count < 8u) ++g_state->data_ber_count;
    g_state->data_ber_ms = now();
  }
  Event e;
  e.protocol = ui::Protocol::dmr;
  const bool identity = d.evidence == dmr::d1::Evidence::identity_valid && d.identity != dmr::d1::IdentityKind::none;
  e.evidence = identity ? ui::Evidence::identity_valid : ui::Evidence::integrity_valid;
  if (identity) {
    e.source_id = d.source_id;
    e.destination_id = d.destination_id;
    e.has_source = e.has_destination = true;
    e.group_call = d.identity == dmr::d1::IdentityKind::group;
    g_dmr_id.fetch_add(1, std::memory_order_relaxed);
  }
  e.colour_code = d.colour_code;
  e.colour_code_valid = d.golay_valid || d.late_entry;   // CC comes from the Golay-checked slot type, or from the QR(16,7,6)-checked EMB of a checksummed late-entry LC
  e.slot = d.slot;
  e.slot_valid = d.slot != 0;                 // 0 stays UNKNOWN; never defaulted to TS1
  e.has_data_type = d.golay_valid && d.data_type != 0xff; e.data_type = d.data_type; e.late_entry = d.late_entry;
  e.flco = d.flco; e.feature_id = d.feature_id; e.service_options = d.service_options;
  if (d.info_valid) { e.info_valid = true; for (size_t i = 0; i < 12; ++i) e.info[i] = d.info[i]; }
  push(e);
}

void on_nxdn_event(const nxdn::Event& ev, void*) noexcept {
  Event e;
  const bool is96 = ev.mode == nxdn::Mode::nxdn96;
  e.protocol = is96 ? ui::Protocol::nxdn96 : ui::Protocol::nxdn48;
  e.evidence = ui::Evidence::integrity_valid;   // LICH parity + SACCH FEC/CRC; no identity is inferred
  e.ran = ev.ran;
  e.ran_valid = true;                            // RAN 0 is a valid value
  e.nxdn_rf_channel = ev.rf_channel;
  e.nxdn_rf_valid = true;
  (is96 ? g_n96_valid : g_n48_valid).fetch_add(1, std::memory_order_relaxed);
  push(e);
}
void on_nxdn_frame(const nxdn::FrameObservation& obs, void*) noexcept {
  const bool wide = obs.mode == nxdn::Mode::nxdn96;
  (wide ? g_n96_frames : g_n48_frames).fetch_add(1, std::memory_order_relaxed);
  if (decoding_current()) mark_candidate(wide ? kMaskNxdn96 : kMaskNxdn48);
#if ORCSDR_NXDN_BENCH_VOICE
  auto& dec = *g_state->dec;
  if (g_mask.load() != (wide ? kMaskNxdn96 : kMaskNxdn48) ||
      dec.stream_epoch != g_epoch.load() || g_apply_pending.load()) return;
  const auto listen = g_nx_listen.load();
  if (listen != dec.listen_epoch) {
    dec.voice_gate.reset();
    dec.listen_epoch = listen;
  }
  const auto q = dec.voice_gate.consume(obs, dec.stream_epoch);
  if (q.fence_epoch != dec.gate_fence) {      // released speech was revoked: stale queued and buffered audio
    dec.gate_fence = q.fence_epoch;
    ++g_nx_call;
  }
  if (q.ended) {                              // normal release: queued speech stays current and plays out
    VoiceMsg end;
    end.kind = VoiceKind::call_ended;
    end.slot = 1;
    push_voice(end);
  }
  if (!q.count || q.call.privacy != nxdn::voice::Privacy::clear) return;
  g_nx_qualified += q.count;
  VoiceMsg m;
  m.kind = VoiceKind::group;
  m.slot = 1;
  m.nxdn_words = q.count;
  m.stream_epoch = dec.stream_epoch;
  m.listen_epoch = listen;
  m.call_serial = g_nx_call.load();
  m.new_call = q.call_epoch != dec.sent_call;  // fresh codec state even when the previous tail is still playing
  dec.sent_call = q.call_epoch;
  static_assert(sizeof(q.frames) <= sizeof(m.payload));
  for (unsigned i = 0; i < q.count; ++i)
    std::copy(q.frames[i].begin(), q.frames[i].end(), m.payload + 9 * i);
  push_voice(m);
#endif
}
void on_dibit_48(std::uint8_t d, void*) noexcept {
  (void)g_state->dec->d48.feed(&d, 1, on_nxdn_event, nullptr, on_nxdn_frame, nullptr);
}
void on_dibit_96(std::uint8_t d, void*) noexcept {
  (void)g_state->dec->d96.feed(&d, 1, on_nxdn_event, nullptr, on_nxdn_frame, nullptr);
}

void publish_diag(const SignalDiag& d) {
  if (!g_state) return;
  g_diag_seq.fetch_add(1, std::memory_order_acq_rel);
  g_state->diag = d;
  g_diag_seq.fetch_add(1, std::memory_order_release);
}

void reset_channelizer() { g_state->channelizer.reset(); }
void apply_channel_offset() {   // DSP task: take up the offset of the channel now asked for, only if it changed
  const int32_t want = g_offset_hz.load(std::memory_order_acquire);
  if (g_state->channelizer.offset_hz() != want) g_state->channelizer.set_offset(want);
}
void reset_decoders() {
#if ORCSDR_NXDN_BENCH_VOICE
  g_state->dec->voice_gate.reset();
  g_state->dec->stream_epoch = g_reset_epoch.load();
  ++g_nx_call;
#endif
  dv_p25::reset(now());                            // idle unless the P25 decoder is in the mask
  dv_p25p2::reset();                               // idle unless a TDMA grant is being followed
  dv_ysf::reset();
  dv_dstar::reset();
  g_state->dec->dmr.reset();
  g_state->dec->calls.reset();
  g_state->dec->dmr.set_voice_sink(on_voice_group, nullptr);
  g_state->dec->dmr.set_symbol_sink(on_dmr_symbol, nullptr);
  g_state->dec->calls.set_sinks(on_qualified, on_voice_notice, nullptr);
  g_state->dmr_sym_head = g_state->dmr_sym_count = 0;
  g_state->disc_prev_re = g_state->disc_prev_im = 0.0f;
  g_state->disc_have_prev = false;
  g_state->disc_decim = 0;
  g_state->disc_head = g_state->disc_count = 0;
  g_state->disc_rms_sq_ema = 0.0f;
  g_state->last_lock_ms = 0;
  g_state->hold_dev = g_state->hold_snr = false;
  g_state->hold_dev_t = g_state->hold_snr_t = 0;
  g_state->data_ber_head = g_state->data_ber_count = 0;
  g_state->data_ber_ms = 0;
  {
    SignalDiag d{};
    d.epoch = g_epoch.load(std::memory_order_relaxed);
    d.dmr_crc_failures = g_dmr_crc_fail.load(std::memory_order_relaxed);
    d.dmr_fec_corrected = g_dmr_fec_corr.load(std::memory_order_relaxed);
    publish_diag(d);
  }
  {   // the voice task must drop whatever speech it is holding: nothing may bridge a stream discontinuity
    VoiceMsg flush;
    flush.kind = VoiceKind::flush;
    push_voice(flush);
    g_voice_flushes.fetch_add(1, std::memory_order_relaxed);
  }
  g_state->dec->f48.reset();
  g_state->dec->dec2.reset();
  g_state->dec->d48.reset();
  g_state->dec->f96.reset();
  g_state->dec->d96.reset();
  const uint32_t tune = g_stream_tune.load(std::memory_order_acquire);
  g_dec_channel.store(g_stream_channel.load(std::memory_order_relaxed), std::memory_order_relaxed);
  g_dec_epoch.store(g_stream_epoch.load(std::memory_order_relaxed), std::memory_order_relaxed);
  if (g_dec_tune.exchange(tune, std::memory_order_acq_rel) != tune) {   // new channel: sync-level activity counts from here
    g_baseline_acq = static_cast<uint32_t>(g_state->dec->dmr.stats().acquisitions);
    g_baseline_n48 = g_n48_frames.load(std::memory_order_relaxed);
    g_baseline_n96 = g_n96_frames.load(std::memory_order_relaxed);
  }
}

void publish_stats() {
  {
    static uint64_t prev_anchors = 0;                      // a voice SYNC that never became a complete superframe also triggers
    const uint64_t a = g_state->dec->dmr.voice_stats().anchors;
    if (a < prev_anchors) prev_anchors = a;
    if (a > prev_anchors && decoding_current()) g_iq.trigger(now(), g_dec_channel.load(std::memory_order_relaxed), g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0u);
    prev_anchors = a;
    g_iq.service(now());
  }
  {
    const auto& c = g_state->dec->calls.stats();
    const auto& v = g_state->dec->dmr.voice_stats();
    const uint32_t vals[16] = {static_cast<uint32_t>(v.anchors), static_cast<uint32_t>(c.groups_seen),
        static_cast<uint32_t>(c.groups_qualified), static_cast<uint32_t>(c.groups_protected), static_cast<uint32_t>(c.groups_unqualified),
        static_cast<uint32_t>(c.calls_started), static_cast<uint32_t>(c.calls_ended), static_cast<uint32_t>(c.lost_superframes),
        static_cast<uint32_t>(v.abandoned_emb), static_cast<uint32_t>(v.abandoned_sync), static_cast<uint32_t>(v.embedded_lc_ok),
        static_cast<uint32_t>(v.embedded_lc_bad), static_cast<uint32_t>(c.unknown_slot), static_cast<uint32_t>(c.conflicting_identity), 0, 0};
    for (int i = 0; i < 16; ++i) g_vs[i].store(vals[i], std::memory_order_relaxed);
    for (unsigned sl = 1; sl <= 2; ++sl) {
      g_vpriv[sl].store(static_cast<uint8_t>(g_state->dec->calls.privacy(sl)), std::memory_order_relaxed);
      g_vactive[sl].store(g_state->dec->calls.active(sl) ? 1 : 0, std::memory_order_relaxed);
    }
  }
  const auto& s = g_state->dec->dmr.stats();
  g_dmr_acq.store(static_cast<uint32_t>(s.acquisitions), std::memory_order_relaxed);
  const uint32_t acq = static_cast<uint32_t>(s.acquisitions);
  const uint32_t n48 = g_n48_frames.load(std::memory_order_relaxed);
  const uint32_t n96 = g_n96_frames.load(std::memory_order_relaxed);
  if (decoding_current()) {
    if (acq > g_baseline_acq) mark_candidate(kMaskDmr);
    if (n48 > g_baseline_n48) mark_candidate(kMaskNxdn48);
    if (n96 > g_baseline_n96) mark_candidate(kMaskNxdn96);
  }

  {
    SignalDiag d{};
    d.epoch = g_epoch.load(std::memory_order_relaxed);
    d.updated_ms = now();
    d.dmr_crc_failures = g_dmr_crc_fail.load(std::memory_order_relaxed);
    d.dmr_fec_corrected = g_dmr_fec_corr.load(std::memory_order_relaxed);
    const auto& fs = g_state->dec->dmr.frontend_stats();
    const uint32_t lsym = g_state->dec->dmr.locked_symbols();
    const uint32_t t_now = d.updated_ms;
    d.dmr_locked = fs.locked;
    if (fs.locked && std::isfinite(fs.deviation_per_level_hz) &&
        fs.deviation_per_level_hz >= 400.0f && fs.deviation_per_level_hz <= 950.0f) {
      d.dev_valid = true;
      d.dev_tenths_hz = static_cast<int32_t>(std::lroundf(3.0f * fs.deviation_per_level_hz * 10.0f));
      d.cfo_tenths_hz = std::isfinite(fs.carrier_offset_hz)
                            ? static_cast<int32_t>(std::lroundf(fs.carrier_offset_hz * 10.0f))
                            : 0;
      g_state->last_lock_ms = t_now ? t_now : 1u;
      g_state->hold_dev = true;
      g_state->hold_dev_t = d.dev_tenths_hz;
      if (lsym >= 102u && std::isfinite(fs.decision_rms_hz)) {
        const uint32_t n_dec = lsym > 78u ? (lsym - 78u) : 0u;
        const float raw_mse = fs.decision_rms_hz * fs.decision_rms_hz;
        const float w = n_dec >= 400u ? 1.0f : (1.0f - std::pow(0.99f, static_cast<float>(n_dec)));
        const float mse = w > 0.05f ? (raw_mse / w) : raw_mse;
        const float sig_pow = 5.0f * fs.deviation_per_level_hz * fs.deviation_per_level_hz;
        const float snr_db = std::clamp(10.0f * std::log10(sig_pow / std::max(mse, sig_pow * 1.0e-5f)), -10.0f, 50.0f);
        d.snr_valid = true;
        d.snr_tenths_db = static_cast<int32_t>(std::lroundf(snr_db * 10.0f));
        g_state->hold_snr = true;
        g_state->hold_snr_t = d.snr_tenths_db;
      }
      if (g_state->dmr_sym_count >= 16u) {
        d.symbols_valid = true;
        d.disc_valid = false;
        d.symbol_count = g_state->dmr_sym_count;
        const uint8_t start = (g_state->dmr_sym_count < 96u) ? 0u : g_state->dmr_sym_head;
        for (uint8_t i = 0; i < d.symbol_count; ++i) {
          d.symbols[i] = g_state->dmr_sym_ring[(start + i) % 96u];
        }
        const int16_t a1 = static_cast<int16_t>(std::lroundf(fs.deviation_per_level_hz));
        const int16_t a3 = static_cast<int16_t>(std::lroundf(3.0f * fs.deviation_per_level_hz));
        d.reference[0] = a3;
        d.reference[1] = a1;
        d.reference[2] = static_cast<int16_t>(-a1);
        d.reference[3] = static_cast<int16_t>(-a3);
        d.symbol_extent_hz = std::max<int32_t>(2500, static_cast<int32_t>(a3) + static_cast<int32_t>(a1));
        if (g_state->dmr_sym_total != g_state->dmr_sym_published) {
          g_state->dmr_sym_published = g_state->dmr_sym_total;
          ++g_state->dmr_sym_seq;
        }
        d.symbol_seq = g_state->dmr_sym_seq;
      }
    } else {
      // Short same-epoch hold-over (1.5 s) prevents SNR/DEV from blinking to "--" between bursts.
      const bool hold_ok = g_state->last_lock_ms != 0u && static_cast<uint32_t>(t_now - g_state->last_lock_ms) <= 1500u;
      if (hold_ok) {
        if (g_state->hold_dev) { d.dev_valid = true; d.dev_tenths_hz = g_state->hold_dev_t; }
        if (g_state->hold_snr) { d.snr_valid = true; d.snr_tenths_db = g_state->hold_snr_t; }
      } else {
        g_state->dmr_sym_head = g_state->dmr_sym_count = 0;
      }
      // Real live FM discriminator baseline whenever the receiver is streaming IQ (even at low signal or on NXDN).
      if (g_state->disc_count >= 16u) {
        d.symbols_valid = true;
        d.disc_valid = true;
        d.symbol_count = g_state->disc_count;
        const uint8_t start = (g_state->disc_count < 96u) ? 0u : g_state->disc_head;
        for (uint8_t i = 0; i < d.symbol_count; ++i) {
          d.symbols[i] = g_state->disc_ring[(start + i) % 96u];
        }
        d.symbol_extent_hz = 4000;
        const float rms_hz = std::sqrt(std::max(0.0f, g_state->disc_rms_sq_ema));
        d.disc_rms_tenths_hz = static_cast<int32_t>(std::lroundf(std::clamp(rms_hz, 0.0f, 4000.0f) * 10.0f));
        if (g_state->disc_total != g_state->disc_published) {
          g_state->disc_published = g_state->disc_total;
          ++g_state->disc_seq;
        }
        d.symbol_seq = g_state->disc_seq;
      }
    }
    if (g_state->data_ber_count > 0u) {
      uint32_t errs = 0, bits = 0;
      for (uint8_t i = 0; i < g_state->data_ber_count; ++i) {
        errs += g_state->data_ber_win[i].errs;
        bits += g_state->data_ber_win[i].bits;
      }
      if (bits > 0u) {
        d.ber_valid = true;
        const uint32_t pct_t = static_cast<uint32_t>((static_cast<uint64_t>(errs) * 1000ull + bits / 2u) / bits);
        d.ber_tenths_pct = static_cast<int32_t>(pct_t > 1000u ? 1000u : pct_t);
        d.ber_updated_ms = g_state->data_ber_ms;
      }
    }
    publish_diag(d);
  }
}

// Decode side. Runs on the worker, or inline in offer_iq when there is no worker. Single consumer of the sample ring.
void decode_samples(const dv::Iq48* in, size_t n, uint8_t mask) {
  State& st = *g_state;
  // Live real FM discriminator tap at 4800 Hz (every 10th 48 kS/s channelized IQ sample) for unlocked/low-signal/NXDN baseline.
  constexpr float kDiscScale = 48000.0f / (2.0f * 3.14159265f);
  for (size_t i = 0; i < n; ++i) {
    const float re = in[i].re, im = in[i].im;
    if (++st.disc_decim >= 10u) {
      st.disc_decim = 0u;
      if (st.disc_have_prev) {
        const float cross = im * st.disc_prev_re - re * st.disc_prev_im;
        const float dot = re * st.disc_prev_re + im * st.disc_prev_im;
        const float f_hz = (cross == 0.0f && dot == 0.0f) ? 0.0f : std::clamp(std::atan2(cross, dot) * kDiscScale, -4000.0f, 4000.0f);
        st.disc_ring[st.disc_head] = static_cast<int16_t>(std::lroundf(f_hz));
        st.disc_head = static_cast<uint8_t>((st.disc_head + 1u) % 96u);
        if (st.disc_count < 96u) ++st.disc_count;
        ++st.disc_total;
        st.disc_rms_sq_ema = st.disc_rms_sq_ema * 0.96f + (f_hz * f_hz) * 0.04f;
      }
      st.disc_have_prev = true;
    }
    st.disc_prev_re = re;
    st.disc_prev_im = im;
  }
  uint32_t a = micros32();
  if (mask & kMaskDmr) {
    for (size_t i = 0; i < n; ++i) st.dmr_in[i] = {in[i].re, in[i].im};
    (void)st.dec->dmr.process(st.dmr_in, n, on_dmr, nullptr);
    g_smp_dmr.fetch_add(n, std::memory_order_relaxed);
    st.dec->calls.on_time(st.dec->dmr.protocol_dibits());
  }
  uint32_t b = micros32();
  g_us_dmr.fetch_add(b - a, std::memory_order_relaxed);
  if (mask & (kMaskNxdn48 | kMaskNxdn96)) {
    for (size_t i = 0; i < n; ++i) st.nx_in[i] = {in[i].re, in[i].im};
    a = micros32();
    if (mask & kMaskNxdn48) {
      dv::Iq48 half[kWorkerChunk / 2 + 2];
      const size_t m = st.dec->dec2.process(in, n, half, sizeof(half) / sizeof(half[0]));
      nxdn::IQSample half_nx[kWorkerChunk / 2 + 2];
      for (size_t i = 0; i < m; ++i) half_nx[i] = {half[i].re, half[i].im};
      (void)st.dec->f48.feed(half_nx, m, on_dibit_48, nullptr);
      g_smp_n48.fetch_add(m, std::memory_order_relaxed);
    }
    b = micros32();
    g_us_n48.fetch_add(b - a, std::memory_order_relaxed);
    if (mask & kMaskNxdn96) { (void)st.dec->f96.feed(st.nx_in, n, on_dibit_96, nullptr); g_smp_n96.fetch_add(n, std::memory_order_relaxed); }
    g_us_n96.fetch_add(micros32() - b, std::memory_order_relaxed);
  }
  if (mask & kMaskP25) {   // P25: the unchanged p25core receiver on the shared 48 kS/s channel stream, events and voice frames out (dv_p25.cpp)
    a = micros32();
    if (dv_p25p2::armed()) {   // on a followed TDMA voice channel
      dv_p25p2::process(in, n);
      dv_p25p2::note_decode(micros32() - a, static_cast<uint32_t>(n));
    } else {
      dv_p25::process(in, n, now(), on_p25_event);
    }
    g_smp_p25.fetch_add(n, std::memory_order_relaxed);
    g_us_p25.fetch_add(micros32() - a, std::memory_order_relaxed);
  }
  if (mask & kMaskDstar) {   // D-STAR: its own receiver on the shared channel stream (dv_dstar.cpp)
    a = micros32();
    if (dv_dstar::process(in, n, now(), on_dstar_event)) {
      mark(g_voice_at, now());
      mark_candidate(kMaskDstar);
    }
    g_smp_dstar.fetch_add(n, std::memory_order_relaxed);
    g_us_dstar.fetch_add(micros32() - a, std::memory_order_relaxed);
  }
  if (mask & kMaskYsf) {   // System Fusion: its own front end on the shared channel stream (dv_ysf.cpp)
    a = micros32();
    dv_ysf::process(in, n, now(), on_ysf_event);
    g_smp_ysf.fetch_add(n, std::memory_order_relaxed);
    g_us_ysf.fetch_add(micros32() - a, std::memory_order_relaxed);
  }
}

// Worker: drains the ring in small chunks. A reset request from the DSP task discards every sample queued before it.
void worker_main(void*) {
  uint32_t seen_gen = 0;                      // start() zeroes it: a reset asked for before this task first ran still counts
  uint32_t last_stats = 0;
  bool work_pending_publish = false;
  uint32_t worker_listen_tune = 0;
  uint32_t worker_listen_rem = 0;             // 48 kHz decimated samples not yet counted as a whole millisecond
  while (g_worker_run.load(std::memory_order_acquire)) {
    const uint32_t gen = g_reset_gen.load(std::memory_order_acquire);
    if (gen != seen_gen) {
      const uint32_t seq = g_stream_seq.load(std::memory_order_acquire);
      if (seq & 1u) {
        if (g_hooks.sleep_ms) g_hooks.sleep_ms(1);
        continue;
      }
      const uint32_t pos = g_reset_pos.load(std::memory_order_acquire);
      if (static_cast<int32_t>(pos - g_ring_r.load(std::memory_order_relaxed)) > 0) g_ring_r.store(pos, std::memory_order_release);
      reset_decoders();
      work_pending_publish = false;
      if (g_stream_seq.load(std::memory_order_acquire) != seq) continue;   // a new stream was published meanwhile: reset again
      seen_gen = gen;
    }
    const uint32_t r = g_ring_r.load(std::memory_order_relaxed);
    const uint32_t w = g_ring_w.load(std::memory_order_acquire);
    uint32_t avail = w - r;
    if (avail == 0) {
      if (work_pending_publish) {
        publish_stats();
        work_pending_publish = false;
        last_stats = now();
      }
      if (g_hooks.sleep_ms) g_hooks.sleep_ms(2);
      continue;
    }
    if (avail > kWorkerChunk) avail = kWorkerChunk;
    dv::Iq48 local[kWorkerChunk];
    for (uint32_t i = 0; i < avail; ++i) local[i] = g_ring[(r + i) & (kSampleRing - 1)];
    const uint32_t t0 = micros32();
    decode_samples(local, avail, g_mask.load(std::memory_order_relaxed));
    g_worker_busy_us.fetch_add(micros32() - t0, std::memory_order_relaxed);
    work_pending_publish = true;
    // A reset requested while this chunk decoded makes it stale: do not advance past the reset position.
    if (g_reset_gen.load(std::memory_order_acquire) == seen_gen) {
      g_ring_r.store(r + avail, std::memory_order_release);
      // Count completed worker decoding (48 kHz decimated samples) toward visit_listen_ms.
      const uint32_t tune = g_stream_tune.load(std::memory_order_acquire);
      uint32_t ms = g_listen_ms.load(std::memory_order_relaxed);
      if (worker_listen_tune != tune || g_listen_tune.load(std::memory_order_relaxed) != tune) {
        ms = 0;
        worker_listen_rem = 0;
        worker_listen_tune = tune;
      }
      worker_listen_rem += avail;
      constexpr uint32_t kDecimPerMs = (kStreamRate / dv::Channelizer::kDecimation) / 1000u;
      g_listen_ms.store(ms + worker_listen_rem / kDecimPerMs, std::memory_order_relaxed);
      worker_listen_rem %= kDecimPerMs;
      g_listen_tune.store(tune, std::memory_order_release);
    }
    const uint32_t t = now();
    if (t - last_stats >= kStatsPeriodMs ||
        (g_state->dmr_sym_total != g_state->dmr_sym_published && g_state->dmr_sym_count >= 16u && t - last_stats >= 50u)) {
      last_stats = t;
      publish_stats();
      work_pending_publish = false;
    }
  }
}
}  // namespace

const char* link_name(Link link) {
  switch (link) {
    case Link::stopped: return "stopped";
    case Link::no_memory: return "no_memory";
    case Link::no_receiver: return "no_receiver";
    case Link::tuning: return "tuning";
    case Link::receiving: return "receiving";
    case Link::wrong_stream: return "wrong_stream";
    case Link::stalled: return "stalled";
  }
  return "?";
}

void install(const Hooks& hooks) { g_hooks = hooks; }

bool start() {
  if (g_running.load()) return true;
  if (!g_hooks.tune || !g_hooks.now_ms || !g_hooks.device_ready) return false;
  if (!g_state) {
    void* mem = alloc_state(sizeof(State));
    if (!mem) {
      g_alloc_failed = static_cast<uint32_t>(sizeof(State));
      return false;
    }
    g_state = new (mem) State();
    bool internal = false;
    void* dm = kDecodersInInternalRam ? alloc_fast(sizeof(Decoders), &internal) : nullptr;
    if (!dm) dm = alloc_state(sizeof(Decoders));
    if (!dm) {
      g_alloc_failed = static_cast<uint32_t>(sizeof(Decoders));
      g_state->~State();
      free_state(g_state);
      g_state = nullptr;
      return false;
    }
    (void)dv_p25::init();                       // P25 voice ring; without it P25 still decodes events, just no audio
    if (dv_p25p2::kLiveAudio) (void)dv_p25p2::init();
    (void)dv_dstar::init();                     // without it D-STAR entries decode nothing
    (void)dv_ysf::init();                       // without it System Fusion entries decode nothing
    g_state->dec = new (dm) Decoders();
    g_state->dec_internal = internal;
    g_dec_internal_bytes.store(internal ? static_cast<uint32_t>(sizeof(Decoders)) : 0u);
  }
  const bool want_worker = g_hooks.spawn_worker != nullptr;
  if (want_worker && !g_ring) {
    g_ring = static_cast<dv::Iq48*>(alloc_state(sizeof(dv::Iq48) * kSampleRing));
    if (!g_ring) {
      g_alloc_failed = static_cast<uint32_t>(sizeof(dv::Iq48) * kSampleRing);
      g_state->~State();
      free_state(g_state);
      g_state = nullptr;
      return false;
    }
  }
  g_tune_gen = g_stream_tune = g_stream_channel = g_stream_epoch = g_dec_tune = g_dec_channel = g_dec_epoch = 0;
  g_listen_tune = g_listen_ms = 0; g_listen_pairs = 0;
  g_stream_seq = 0;
  g_verified_at = 0; g_identity_at = 0; g_voice_at = 0; g_candidate_at = 0;
  g_offset_hz = kChannelOffsetHz;
  g_state->channelizer.set_offset(kChannelOffsetHz);
  reset_channelizer();
  reset_decoders();
  g_ring_w = g_ring_r = 0; g_reset_gen = g_reset_pos = 0; g_ring_drops = g_ring_fill_max = 0; g_worker_busy_us = 0;
  g_ring_head.store(0); g_ring_tail.store(0);
  g_vring_head.store(0); g_vring_tail.store(0); g_voice_dropped = g_voice_flushes = g_voice_pending_lost = 0; g_call_serial = 0;
  g_blocks = g_wrong_rate = g_settle_skipped = g_gaps = g_loss_events = 0;
  g_events = g_dropped = g_seq = 0;
  g_diag_seq = 0; g_dmr_crc_fail = 0; g_dmr_fec_corr = 0;
  g_state->dmr_sym_total = 0; g_state->dmr_sym_published = 0; g_state->dmr_sym_seq = 0;
  g_state->last_stats_ms = now();
  g_state->diag = SignalDiag{};
  g_max_us = g_level_milli = g_level_micro = g_level_tune = 0; g_total_us = 0; g_samples = 0;
  g_us_ch = g_us_dmr = g_us_n48 = g_us_n96 = 0;
  g_smp_dmr = g_smp_n48 = g_smp_n96 = g_us_p25 = g_smp_p25 = g_us_ysf = g_smp_ysf = g_us_dstar = g_smp_dstar = 0;
  g_dmr_acq = g_dmr_id = g_dmr_ev = 0;
  g_n48_frames = g_n48_valid = g_n96_frames = g_n96_valid = 0;
  g_replay = false; g_channel_hz = 0; g_centre_hz = 0; g_window_moves = 0; g_last_reused = false; g_window_step = 0; g_stream_centre = 0; g_epoch = 0; g_settle_until = 0; g_last_block_ms = 0; g_tune_ms = 0; g_seen_block_ms = 0; g_gate.reset(); g_metadata = false; g_land_ms = 0; g_land_total_ms = 0;
  g_baseline_acq = g_baseline_n48 = g_baseline_n96 = 0;
  g_last_lost = g_hooks.lost_samples ? g_hooks.lost_samples() : 0;
  g_tune_calls = g_tune_refused = 0;
  g_apply_pending = false;
  g_start_us_ms = now();
  g_worker_on = false;
  if (want_worker) {
    g_worker_run.store(true, std::memory_order_release);
    if (g_hooks.spawn_worker(worker_main, nullptr)) {
      g_worker_on.store(true, std::memory_order_release);
    } else {
      g_worker_run.store(false, std::memory_order_release);   // no worker: decode inline (slower, never silent)
    }
  }
  g_running.store(true, std::memory_order_release);
  return true;
}

void stop() {
  g_running.store(false, std::memory_order_release);
  if (g_worker_on.load()) {
    g_worker_run.store(false, std::memory_order_release);
    if (g_hooks.join_worker) g_hooks.join_worker();
    g_worker_on.store(false, std::memory_order_release);
  }
  if (!g_state) return;
  g_state_stopping.store(true, std::memory_order_release);
  for (uint32_t waited = now(); g_voice_readers.load(std::memory_order_acquire) != 0 && now() - waited < 100u;) {}   // bounded
  const uint32_t from = now();
  while (g_in_offer.load(std::memory_order_acquire)) {   // bounded wait for a block that is mid-flight
    if (now() - from > 100u) break;
  }
  if (g_owns_rate && g_hooks.release) g_hooks.release();
  g_owns_rate = false;
  dv_p25::release();
  dv_p25p2::disarm();
  dv_ysf::release();
  dv_dstar::release();
  if (g_ring) { free_state(g_ring); g_ring = nullptr; }
  if (g_state->dec) { g_state->dec->~Decoders(); free_state(g_state->dec); g_state->dec = nullptr; }
  g_state->~State();
  free_state(g_state);
  g_state = nullptr;
  g_state_stopping.store(false, std::memory_order_release);
  g_channel_hz = 0;
}

bool running() { return g_running.load(std::memory_order_acquire); }
bool last_tune_reused() { return g_last_reused; }
int32_t channel_offset_hz() { return g_offset_hz.load(std::memory_order_acquire); }
uint32_t window_moves() { return g_window_moves.load(std::memory_order_relaxed); }
bool channel_quiet(uint32_t channel_hz) { return dv_judge::take_quiet(g_window_id.load(std::memory_order_acquire), channel_hz); }
void request_decoder_reset() {
  if (!g_state) return;
#if ORCSDR_NXDN_BENCH_VOICE
  g_reset_epoch.store(++g_epoch);
  g_stream_epoch.store(g_reset_epoch.load());
#endif
  if (g_worker_on.load(std::memory_order_relaxed)) {
    g_reset_pos.store(g_ring_w.load(std::memory_order_relaxed), std::memory_order_release);
    g_reset_gen.fetch_add(1, std::memory_order_acq_rel);
  } else {
    reset_decoders();
  }
}
void set_protocol_mask(uint8_t mask) {
  mask &= kMaskAll;
  const auto previous = g_mask.exchange(mask);
#if ORCSDR_NXDN_BENCH_VOICE
  if (previous != mask && ((mask | previous) & (kMaskNxdn48 | kMaskNxdn96))) {
    ++g_epoch;
    g_apply_pending.store(true);
  }
#else
  (void)previous;
#endif
}
P25Stats dstar_stats_time() { return {g_us_dstar.load(std::memory_order_relaxed), g_smp_dstar.load(std::memory_order_relaxed)}; }
P25Stats ysf_stats_time() { return {g_us_ysf.load(std::memory_order_relaxed), g_smp_ysf.load(std::memory_order_relaxed)}; }
P25Stats p25_stats() { return {g_us_p25.load(std::memory_order_relaxed), g_smp_p25.load(std::memory_order_relaxed)}; }

bool tune_channel(uint32_t channel_hz, uint32_t window_step_hz) {
  g_last_reused = false;
  if (!g_running.load() || !g_state || !g_hooks.tune || channel_hz <= static_cast<uint32_t>(kChannelOffsetHz)) return false;
  // IQ recordings and replays assume the channel 60 kHz above the centre: while recording is on, every channel is retuned.
  const bool window = window_step_hz != 0 && !g_replay.load() && !g_iq.enabled();
  g_window_step.store(window ? window_step_hz : 0u, std::memory_order_relaxed);
  if (window && dv_reuse::fits(g_centre_hz.load(), channel_hz)) {
    // Already inside the captured window: move the channelizer only. The settle gate is left alone, so a hardware retune
    // that has not landed yet is still waited for.
    g_tune_gen.fetch_add(1, std::memory_order_acq_rel);
    g_channel_hz.store(channel_hz, std::memory_order_relaxed);
    g_offset_hz.store(static_cast<int32_t>(channel_hz - g_centre_hz.load()), std::memory_order_relaxed);
    g_epoch.fetch_add(1, std::memory_order_relaxed);
    g_apply_pending.store(true, std::memory_order_release);
    g_tune_gen.fetch_add(1, std::memory_order_acq_rel);
    g_window_moves.fetch_add(1, std::memory_order_relaxed);
    g_last_reused = true;
    return true;
  }
  const uint32_t centre = window ? dv_reuse::centre_above(channel_hz, window_step_hz)
                                 : channel_hz - static_cast<uint32_t>(kChannelOffsetHz);
  ++g_tune_calls;
  g_window_id.fetch_add(1, std::memory_order_acq_rel);    // whatever the old window's spectrum said no longer applies
  const bool ok = g_hooks.tune(centre, kStreamRate);
  if (!ok) {
    g_centre_hz = 0;
    ++g_tune_refused;
    return false;
  }
  g_owns_rate = true;
  g_tune_gen.fetch_add(1, std::memory_order_acq_rel);   // first: from here on, results of the old channel are stale
  g_gate.expect(g_hooks.applied_center ? g_hooks.applied_center(centre) : centre);
  g_channel_hz.store(channel_hz, std::memory_order_relaxed);
  g_centre_hz.store(centre, std::memory_order_relaxed);
  g_offset_hz.store(static_cast<int32_t>(channel_hz - centre), std::memory_order_relaxed);
  const uint32_t asked = now();
  g_tune_ms.store(asked, std::memory_order_release);
  g_settle_until.store(asked + dv_settle::kFixedMs, std::memory_order_release);   // at the latest: the end of the retune's pause opens it sooner
  g_epoch.fetch_add(1, std::memory_order_relaxed);
  g_apply_pending.store(true, std::memory_order_release);   // the DSP task resets every decoder before the next block
  g_tune_gen.fetch_add(1, std::memory_order_acq_rel);   // last: blocks may be admitted again
  return true;
}

void service() {}

#if ORCSDR_NXDN_BENCH_VOICE
bool nxdn_current(const VoiceMsg& m) {
  return running() && m.stream_epoch == g_epoch.load() && m.call_serial == g_nx_call.load() &&
         m.listen_epoch == g_nx_listen.load() && !g_apply_pending.load();
}
void fence_nxdn_listening() { ++g_nx_listen; }
NxdnCounts nxdn_counts() { return {g_nx_qualified.load(), g_nx_queued.load(), g_nx_dropped.load()}; }
#endif

bool pop_voice(VoiceMsg* out) {
  // The voice task may call this while the UI task stops the receiver and frees the state: register as a reader first.
  g_voice_readers.fetch_add(1, std::memory_order_acq_rel);
  bool got = false;
  if (g_state && out && !g_state_stopping.load(std::memory_order_acquire)) {
    const uint32_t tail = g_vring_tail.load(std::memory_order_relaxed);
    if (tail != g_vring_head.load(std::memory_order_acquire)) {
      *out = g_state->vring[tail % kVoiceRing];
      g_vring_tail.store(tail + 1, std::memory_order_release);
      got = true;
    }
  }
  g_voice_readers.fetch_sub(1, std::memory_order_acq_rel);
  return got;
}
void iq_set_enabled(bool on) { g_iq.set_enabled(on); }
bool iq_enabled() { return g_iq.enabled(); }
bool iq_ready(const uint8_t** data, size_t* bytes, char* name, size_t name_size) { g_iq.service(now()); return g_iq.ready(data, bytes, name, name_size); }
void iq_saving() { g_iq.saving(); }
void iq_snap() { g_iq.trigger(now(), g_channel_hz.load(std::memory_order_relaxed), g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0u); }
void iq_release(bool saved) { g_iq.release(saved, now()); }
dv_iq_rec::Stats iq_stats() { return g_iq.stats(); }
void set_voice_queue_enabled(bool enabled) { g_voice_queue_on.store(enabled, std::memory_order_release); dv_p25::set_voice_enabled(enabled); dv_ysf::set_voice_enabled(enabled); dv_dstar::set_voice_enabled(enabled); }
VoiceStatus voice_status() {
  VoiceStatus v;
  v.anchors = g_vs[0].load(std::memory_order_relaxed); v.groups_seen = g_vs[1].load(std::memory_order_relaxed);
  v.qualified = g_vs[2].load(std::memory_order_relaxed); v.protected_groups = g_vs[3].load(std::memory_order_relaxed);
  v.unqualified = g_vs[4].load(std::memory_order_relaxed); v.calls_started = g_vs[5].load(std::memory_order_relaxed);
  v.calls_ended = g_vs[6].load(std::memory_order_relaxed); v.lost_superframes = g_vs[7].load(std::memory_order_relaxed);
  v.emb_abandoned = g_vs[8].load(std::memory_order_relaxed); v.sync_abandoned = g_vs[9].load(std::memory_order_relaxed);
  v.embedded_lc_ok = g_vs[10].load(std::memory_order_relaxed); v.embedded_lc_bad = g_vs[11].load(std::memory_order_relaxed);
  v.unknown_slot = g_vs[12].load(std::memory_order_relaxed); v.conflicting_identity = g_vs[13].load(std::memory_order_relaxed);
  v.queue_drops = g_voice_dropped.load(std::memory_order_relaxed); v.flushes = g_voice_flushes.load(std::memory_order_relaxed);
  v.queue_pending = g_vring_head.load(std::memory_order_acquire) - g_vring_tail.load(std::memory_order_relaxed);
  for (unsigned i = 1; i <= 2; ++i) { v.privacy[i] = g_vpriv[i].load(std::memory_order_relaxed); v.active[i] = g_vactive[i].load(std::memory_order_relaxed) != 0; }
  return v;
}

bool pop_event(Event* out) {
  if (!g_state || !out) return false;
  const uint32_t tail = g_ring_tail.load(std::memory_order_relaxed);
  if (tail == g_ring_head.load(std::memory_order_acquire)) return false;
  *out = g_state->ring[tail % kRing];
  g_ring_tail.store(tail + 1, std::memory_order_release);
  return true;
}

namespace {
void offer_internal(const uint8_t* cu8, size_t bytes, uint32_t sample_rate, bool from_replay) {
  if (!g_running.load(std::memory_order_acquire) || !g_state) return;
  if (g_replay.load(std::memory_order_acquire) != from_replay) return;   // live blocks are ignored during a replay, and vice versa
  g_in_offer.store(true);
  if (!g_running.load()) {
    g_in_offer.store(false, std::memory_order_release);
    return;
  }
  struct Leave { ~Leave() { g_in_offer.store(false, std::memory_order_release); } } leave_guard;
  if (sample_rate != kStreamRate) {
    g_wrong_rate.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  const uint32_t t0 = micros32();
  const uint32_t t = now();
  const uint32_t tune = g_tune_gen.load(std::memory_order_acquire);   // the retune this block is admitted under, and no later one
  if (tune & 1u) { g_settle_skipped.fetch_add(1, std::memory_order_relaxed); return; }   // a retune is being written
  const bool retune_pending = g_apply_pending.load(std::memory_order_acquire);   // before the settle time: see below
  const uint32_t channel_hz = g_channel_hz.load(std::memory_order_acquire);
  if (channel_hz == 0) return;                                           // no channel asked for yet
  const uint32_t asked = g_tune_ms.load(std::memory_order_acquire);
  const uint32_t previous = from_replay ? 0u : g_seen_block_ms.exchange(t, std::memory_order_acq_rel);
  if (!from_replay) dv_settle_probe::offer(cu8, bytes, sample_rate, tune, channel_hz, t - asked);   // dev measurement, off unless asked
  dv_acq::BlockInfo info;
  const bool metadata = !from_replay && g_hooks.block_info && g_hooks.block_info(&info) && info.valid;
  bool broken = false;                                                   // the metadata says this does not continue the last block
  if (!from_replay) g_metadata.store(metadata, std::memory_order_relaxed);
  uint32_t until = g_settle_until.load(std::memory_order_acquire);
  if (metadata) {                                                        // no timing guess: the block says where it is from
    const dv_acq::Verdict v = g_gate.admit(info, g_hooks.guard_configured && g_hooks.guard_configured());
    if (!v.accept) { g_settle_skipped.fetch_add(1, std::memory_order_relaxed); return; }
    broken = v.discontinuity;
    if (v.landed) { g_land_ms.store(t - asked, std::memory_order_relaxed); g_land_total_ms.fetch_add(t - asked, std::memory_order_relaxed); }
    if (static_cast<int32_t>(t - until) < 0) g_settle_until.compare_exchange_strong(until, t);
  } else if (static_cast<int32_t>(t - until) < 0) {
    // Open the gate early when this block ends the retune's pause. The exchange fails if a newer tune moved the deadline.
    if (from_replay || !dv_settle::pause_ended(t, asked, previous) || !g_settle_until.compare_exchange_strong(until, t)) {
      g_settle_skipped.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    const size_t head = dv_settle::head_bytes(bytes);   // the tuner was still moving
    cu8 += head;
    bytes -= head;
  }
  const uint32_t last = g_last_block_ms.load(std::memory_order_relaxed);
  // A retune that arrives after this block passed the settle check is not taken now: this block predates it.
  bool reset = retune_pending && g_apply_pending.exchange(false, std::memory_order_acq_rel);
  if (g_tune_gen.load(std::memory_order_acquire) != tune) {   // retuned during admission: the flag just taken may be the newer one
    if (reset) g_apply_pending.store(true, std::memory_order_release);
    g_settle_skipped.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  const bool retuned = reset;
  if (broken) reset = true;
  const bool gap = !reset && last != 0 && t - last > kGapResetMs;
  if (g_hooks.lost_samples && !from_replay) {
    const uint64_t lost = g_hooks.lost_samples();
    if (lost != g_last_lost) {
      g_last_lost = lost;
      g_loss_events.fetch_add(1, std::memory_order_relaxed);
      reset = true;
    }
  }
  if (gap) g_gaps.fetch_add(1, std::memory_order_relaxed);
  const bool worker = g_worker_on.load(std::memory_order_relaxed);
  auto request_decoder_reset = [&]() {
#if ORCSDR_NXDN_BENCH_VOICE
    g_reset_epoch.store(g_epoch.load());
#endif
    if (worker) {
      g_reset_pos.store(g_ring_w.load(std::memory_order_relaxed), std::memory_order_release);   // drop everything queued
      g_reset_gen.fetch_add(1, std::memory_order_acq_rel);
    } else {
      reset_decoders();
    }
  };
  if (reset || gap) {
    apply_channel_offset();
    reset_channelizer();
    if (!g_apply_pending.load()) g_epoch.fetch_add(1, std::memory_order_relaxed);
    g_stream_seq.fetch_add(1, std::memory_order_acq_rel);
    if (retuned) {                             // samples queued from here on belong to the new channel
      g_stream_tune.store(tune, std::memory_order_release);   // a later retune makes this block's results stale
      g_stream_channel.store(channel_hz, std::memory_order_relaxed);
      g_stream_window.store(g_window_id.load(std::memory_order_acquire), std::memory_order_relaxed);
      g_stream_centre.store(g_centre_hz.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
    g_stream_epoch.store(g_epoch.load(std::memory_order_relaxed), std::memory_order_relaxed);
    request_decoder_reset();
    g_stream_seq.fetch_add(1, std::memory_order_acq_rel);
  }
  if (reset || gap) g_iq.reset();
  g_last_block_ms.store(t, std::memory_order_release);
  if (!from_replay) g_iq.feed(cu8, bytes);
  if (!from_replay && g_hooks.raw_iq_tap) g_hooks.raw_iq_tap(cu8, bytes, g_epoch.load(std::memory_order_relaxed), channel_hz);
  g_blocks.fetch_add(1, std::memory_order_relaxed);
  const size_t pairs_total = bytes / 2;
  g_samples.fetch_add(pairs_total, std::memory_order_relaxed);
  const uint8_t mask = g_mask.load(std::memory_order_relaxed);
  State& st = *g_state;
  size_t pairs_taken = 0;                          // not the slices dropped because the worker was behind
  for (size_t off = 0; off < pairs_total; off += kSlicePairs) {
    const size_t pairs = pairs_total - off < kSlicePairs ? pairs_total - off : kSlicePairs;
    const uint32_t a = micros32();
    const size_t n = st.channelizer.process_cu8(cu8 + 2 * off, pairs, st.out, kOutPerSlice);
    g_us_ch.fetch_add(micros32() - a, std::memory_order_relaxed);
    if (worker) {
      const uint32_t w = g_ring_w.load(std::memory_order_relaxed);
      const uint32_t used = w - g_ring_r.load(std::memory_order_acquire);
      if (used + n > kSampleRing) {                 // the worker fell behind: drop, never wait, never decode stale data
        g_ring_drops.fetch_add(1, std::memory_order_relaxed);
        g_epoch.fetch_add(1, std::memory_order_relaxed);
        g_stream_epoch.store(g_epoch.load(std::memory_order_relaxed), std::memory_order_relaxed);
        request_decoder_reset();
      } else {
        for (size_t i = 0; i < n; ++i) g_ring[(w + i) & (kSampleRing - 1)] = st.out[i];
        g_ring_w.store(w + static_cast<uint32_t>(n), std::memory_order_release);
        pairs_taken += pairs;
        if (used + n > g_ring_fill_max.load(std::memory_order_relaxed))
          g_ring_fill_max.store(used + static_cast<uint32_t>(n), std::memory_order_relaxed);
      }
    } else {
      for (size_t i = 0; i < n; i += kWorkerChunk)
        decode_samples(st.out + i, n - i < kWorkerChunk ? n - i : kWorkerChunk, mask);
      pairs_taken += pairs;
    }
  }
  if (!worker) {   // inline path: worker_main tracks completed decoding when the worker is active
    const uint32_t tune = g_stream_tune.load(std::memory_order_relaxed);
    uint32_t ms = g_listen_ms.load(std::memory_order_relaxed);
    if (g_listen_tune.load(std::memory_order_relaxed) != tune) { ms = 0; g_listen_pairs = 0; }
    g_listen_pairs += static_cast<uint32_t>(pairs_taken);
    constexpr uint32_t kPairsPerMs = kStreamRate / 1000u;
    g_listen_ms.store(ms + g_listen_pairs / kPairsPerMs, std::memory_order_relaxed);
    g_listen_pairs %= kPairsPerMs;
    g_listen_tune.store(tune, std::memory_order_release);      // after the count it describes
  }
  const float level = st.channelizer.take_level();
  g_level_milli.store(static_cast<uint32_t>(level * 1000.0f), std::memory_order_relaxed);
  g_level_micro.store(static_cast<uint32_t>(level * 1000000.0f), std::memory_order_relaxed);   // empty channels read 1 or 2 in thousandths
  g_level_tune.store(g_stream_tune.load(std::memory_order_relaxed), std::memory_order_release);   // after the level it describes
  if (!from_replay)
    dv_judge::offer(cu8, bytes, g_stream_window.load(std::memory_order_relaxed), g_stream_centre.load(std::memory_order_relaxed), channel_hz,
                    g_window_step.load(std::memory_order_relaxed));
  dv_window_probe::offer(cu8, bytes, g_stream_tune.load(std::memory_order_relaxed), channel_hz, level, g_offset_hz.load(std::memory_order_relaxed));   // dev measurement, off unless asked
  if (!worker && (t - st.last_stats_ms >= kStatsPeriodMs ||
                  (st.dmr_sym_total != st.dmr_sym_published && st.dmr_sym_count >= 16u &&
                   (t - st.last_stats_ms >= 50u || st.dmr_sym_published == 0u)))) {
    st.last_stats_ms = t;
    publish_stats();
  }
  const uint32_t us = micros32() - t0;
  g_total_us.fetch_add(us, std::memory_order_relaxed);
  if (us > g_max_us.load(std::memory_order_relaxed)) g_max_us.store(us, std::memory_order_relaxed);
}

}  // namespace

void offer_iq(const uint8_t* cu8, size_t bytes, uint32_t sample_rate) { offer_internal(cu8, bytes, sample_rate, false); }
AcqStatus acq_status() {
  AcqStatus a;
  a.metadata = g_metadata.load();
  a.landed = a.metadata && g_gate.landed();
  a.expected_hz = g_gate.expected();
  a.counts = g_gate.counts();
  a.land_ms_last = g_land_ms.load();
  a.land_ms_avg = a.counts.landings ? g_land_total_ms.load() / a.counts.landings : 0;
  return a;
}
void feed_replay(const uint8_t* cu8, size_t bytes) { offer_internal(cu8, bytes, kStreamRate, true); }

bool begin_replay(uint32_t channel_hz) {
  if (!g_running.load() || !g_state || channel_hz == 0) return false;
  g_replay.store(true, std::memory_order_release);
  g_tune_gen.fetch_add(1, std::memory_order_acq_rel);
  g_centre_hz = 0; g_offset_hz = kChannelOffsetHz; g_last_reused = false;   // recordings have the channel at +60 kHz
  g_channel_hz.store(channel_hz, std::memory_order_relaxed);
  g_settle_until.store(now(), std::memory_order_release);           // a file has no settle time
  g_epoch.fetch_add(1, std::memory_order_relaxed);
  g_apply_pending.store(true, std::memory_order_release);
  g_tune_gen.fetch_add(1, std::memory_order_acq_rel);
  return true;
}

Status status() {
  Status s;
  s.running = g_running.load();
  s.replay = g_replay.load();
  s.mask = g_mask.load();
  s.channel_hz = g_channel_hz.load();
  s.epoch = g_epoch.load();
  s.blocks = g_blocks.load();
  s.wrong_rate_blocks = g_wrong_rate.load();
  s.settle_skipped = g_settle_skipped.load();
  s.metadata = g_metadata.load();
  s.landed = s.metadata && g_gate.landed();
  s.discontinuities = g_gaps.load();
  s.loss_events = g_loss_events.load();
  s.tune_calls = g_tune_calls;
  s.tune_refused = g_tune_refused;
  s.events = g_events.load();
  s.events_dropped = g_dropped.load();
  s.dmr_acquisitions = g_dmr_acq.load();
  s.dmr_identities = g_dmr_id.load();
  s.dmr_events = g_dmr_ev.load();
  s.nxdn48_frames = g_n48_frames.load();
  s.nxdn48_sacch_valid = g_n48_valid.load();
  s.nxdn96_frames = g_n96_frames.load();
  s.nxdn96_sacch_valid = g_n96_valid.load();
  s.max_block_us = g_max_us.load();
  s.avg_block_us = s.blocks ? static_cast<uint32_t>(g_total_us.load() / s.blocks) : 0;
  const bool level_of_visit = g_level_tune.load(std::memory_order_acquire) == g_tune_gen.load(std::memory_order_acquire);
  s.level_milli = g_level_milli.load();
  s.visit_level_micro = level_of_visit ? g_level_micro.load() : 0u;
  s.visit_listen_ms = g_listen_tune.load(std::memory_order_acquire) == g_tune_gen.load(std::memory_order_acquire) ? g_listen_ms.load() : 0u;
  s.worker = g_worker_on.load();
  { const uint32_t w = g_ring_w.load(), r = g_ring_r.load(); s.ring_pending = w - r; }
  s.ring_fill_max = g_ring_fill_max.load();
  s.ring_drops = g_ring_drops.load();
  { const uint32_t el = now() - g_start_us_ms;
    s.worker_busy_permille = el ? static_cast<uint32_t>(g_worker_busy_us.load() / 1000ull * 1000ull / el) : 0; }
  s.samples_in = g_samples.load();
  s.state_bytes = g_state ? static_cast<uint32_t>(sizeof(State) + sizeof(Decoders)) : 0;
  s.alloc_failed_bytes = g_alloc_failed;
  s.verified_ms = marked(g_verified_at);
  s.identity_ms = marked(g_identity_at);
  s.voice_ms = marked(g_voice_at);
  {
    const uint64_t c = g_candidate_at.load(std::memory_order_acquire);
    const uint32_t tune = static_cast<uint32_t>(c >> 32);
    if (tune != 0u && tune == g_tune_gen.load(std::memory_order_acquire)) {
      s.candidate_mask = static_cast<uint8_t>(c & 0xffu);
      s.candidate = s.candidate_mask != 0u;
    }
  }
  if (!s.running) s.link = g_alloc_failed && !g_state ? Link::no_memory : Link::stopped;
  else if (!g_hooks.device_ready || !g_hooks.device_ready()) s.link = Link::no_receiver;
  else if (s.channel_hz == 0 || (s.blocks == 0 && s.wrong_rate_blocks == 0)) s.link = Link::tuning;
  else if (s.blocks == 0) s.link = Link::wrong_stream;
  else if (now() - g_last_block_ms.load() > 1500u) s.link = Link::stalled;
  else s.link = Link::receiving;
  return s;
}

SignalDiag signal_diag() {
  SignalDiag out{};
  g_voice_readers.fetch_add(1, std::memory_order_acq_rel);
  if (g_state && !g_state_stopping.load(std::memory_order_acquire)) {
    for (int i = 0; i < 4; ++i) {
      const uint32_t a = g_diag_seq.load(std::memory_order_acquire);
      if (a & 1u) continue;
      out = g_state->diag;
      if (g_diag_seq.load(std::memory_order_acquire) == a) break;
    }
  }
  g_voice_readers.fetch_sub(1, std::memory_order_acq_rel);
  return out;
}

void format_status(char* out, size_t size) {
  if (!out || size == 0) return;
  const Status s = status();
  const SignalDiag sd = signal_diag();
  const unsigned diag_mask = (sd.dev_valid ? 1u : 0u) | (sd.snr_valid ? 2u : 0u) |
                             (sd.ber_valid ? 4u : 0u) | (sd.symbols_valid ? 8u : 0u);
  std::snprintf(out, size,
      "RTL_DV_STATUS link=%s running=%d ch_hz=%lu epoch=%lu blocks=%lu wrong_rate=%lu settle_skipped=%lu gaps=%lu loss=%lu "
      "tune=%lu/%lu events=%lu dropped=%lu dmr_acq=%lu dmr_ev=%lu dmr_id=%lu n48_frames=%lu n48_ok=%lu n96_frames=%lu n96_ok=%lu "
      "blk_us_max=%lu blk_us_avg=%lu level_milli=%lu mask=%u state_bytes=%lu pairs=%llu us_ch=%llu us_dmr=%llu us_n48=%llu us_n96=%llu worker=%d ring_pend=%lu ring_max=%lu ring_drops=%lu worker_busy_pm=%lu dec_internal=%lu smp_dmr=%llu smp_n48=%llu smp_n96=%llu "
      "dmr_lock=%d dmr_diag_mask=%u dmr_dev_t=%ld dmr_snr_t=%ld dmr_ber_t=%ld dmr_crc_fail=%lu dmr_fec=%lu",
      link_name(s.link), s.running ? 1 : 0, (unsigned long)s.channel_hz, (unsigned long)s.epoch, (unsigned long)s.blocks,
      (unsigned long)s.wrong_rate_blocks, (unsigned long)s.settle_skipped, (unsigned long)s.discontinuities,
      (unsigned long)s.loss_events, (unsigned long)s.tune_calls, (unsigned long)s.tune_refused, (unsigned long)s.events,
      (unsigned long)s.events_dropped, (unsigned long)s.dmr_acquisitions, (unsigned long)s.dmr_events,
      (unsigned long)s.dmr_identities, (unsigned long)s.nxdn48_frames, (unsigned long)s.nxdn48_sacch_valid,
      (unsigned long)s.nxdn96_frames, (unsigned long)s.nxdn96_sacch_valid, (unsigned long)s.max_block_us,
      (unsigned long)s.avg_block_us, (unsigned long)s.level_milli, (unsigned)s.mask, (unsigned long)s.state_bytes,
      (unsigned long long)s.samples_in, (unsigned long long)g_us_ch.load(), (unsigned long long)g_us_dmr.load(),
      (unsigned long long)g_us_n48.load(), (unsigned long long)g_us_n96.load(), s.worker ? 1 : 0,
      (unsigned long)s.ring_pending, (unsigned long)s.ring_fill_max, (unsigned long)s.ring_drops,
      (unsigned long)s.worker_busy_permille, (unsigned long)g_dec_internal_bytes.load(),
      (unsigned long long)g_smp_dmr.load(), (unsigned long long)g_smp_n48.load(), (unsigned long long)g_smp_n96.load(),
      sd.dmr_locked ? 1 : 0, diag_mask, static_cast<long>(sd.dev_valid ? sd.dev_tenths_hz : 0),
      static_cast<long>(sd.snr_valid ? sd.snr_tenths_db : 0), static_cast<long>(sd.ber_valid ? sd.ber_tenths_pct : 0),
      static_cast<unsigned long>(sd.dmr_crc_failures), static_cast<unsigned long>(sd.dmr_fec_corrected));
}

}  // namespace orcsdr::dv_radio

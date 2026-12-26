#include "ft8_runtime.hpp"
#include "js8_native_backend.hpp"

#include "ft8_audio_tap.hpp"
#include "ft8_native_backend.hpp"
#include "ft8_clock_estimator.hpp"
#include "wwv_tick.hpp"
#include "ft8_spectral_fft.hpp"
#include "memory_budget.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <sys/time.h>

#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace orcsdr::ft8_runtime {
namespace {

using orcsdr::ftx::Mode;
namespace tap_ns = orcsdr::ftx::audio_tap;

constexpr size_t kRingSamples = 12000u * 32u;    // 32 s of 12 kS/s audio, PSRAM
constexpr size_t kDecodeCapacity = 24;
constexpr uint32_t kStartDelayMs = 400;          // ring must hold the last samples of a slot before it is cut
// Wide search (FT8 only): the slot is cut with this much audio before and after it, so stations still decode when the clock is seconds
// off (a clock error e puts a station e seconds into the slot; the lead covers a slow clock, the trail a fast one). The decode waits for
// the trail, so it costs this long on top of the decode time; the 15 s slot has room for both.
constexpr uint32_t kWideExtraMs = 3000;
constexpr uint64_t kWwvStreamPeriod = 12000;     // samples in one second of the audio stream

struct Runtime {
  std::atomic<bool> active{false};
  std::atomic<bool> task_alive{false};
  std::atomic<bool> wf_alive{false};
  std::atomic<uint32_t> feeding{0};   // receiver tasks inside offer_iq(): the ring may not be freed meanwhile
  uint8_t* wf = nullptr;
  std::atomic<uint32_t> wf_sequence{0};
  TaskHandle_t wf_task = nullptr;
  std::atomic<bool> reset_pending{false};
  std::atomic<uint64_t> total{0};                // 12 kS/s samples written to the ring
  std::atomic<uint64_t> cont_ms{0};              // wall time of the last discontinuity (tap start / reset)
  std::atomic<uint64_t> cont_total{0};           // ring total at that moment
  std::atomic<uint32_t> blocks_us_sum{0};
  std::atomic<uint32_t> blocks_us_n{0};
  std::atomic<uint32_t> max_block_us{0};
  std::atomic<uint64_t> tap_blocks{0};
  std::atomic<uint8_t> state{static_cast<uint8_t>(State::stopped)};
  std::atomic<bool> mode_changed{false};
  std::atomic<int64_t> last_touch_us{0};
  std::atomic<bool> headless{false};
  std::atomic<bool> config_dirty{false};
  std::atomic<bool> wide_search{false};
  std::atomic<int32_t> pending_step_ms{0};       // clock correction the decoded stations ask for (0 = none)
  std::atomic<bool> clock_stepped{false};        // the wall clock was just stepped: the slot schedule and the evidence restart
  std::atomic<int32_t> dt_error_ms{0};           // latest estimate of our clock error from decoded DTs
  std::atomic<uint16_t> dt_stations{0};
  std::atomic<bool> dt_valid{false};
  std::atomic<bool> last_slot_wide{false};
  orcsdr::ft8::clock_dt::Estimator dt_estimator;
  // WWV tick measurement: the decoder task pumps the audio ring through the detector while phase is 1.
  std::atomic<uint8_t> wwv_phase{0};
  std::atomic<bool> wwv_stop_req{false};
  uint32_t wwv_seconds = 0;
  orcsdr::wwv::Detector* wwv = nullptr;       // PSRAM, allocated on first use
  bool wwv_running = false;                   // decoder task only
  std::atomic<uint32_t> wwv_progress_s{0};    // whole seconds folded so far, published for wwv_report() on other tasks
  std::atomic<uint32_t> wwv_step_count{0};    // wall-clock steps seen (clock_stepped), so a run that spans one can be abandoned
  uint32_t wwv_step_at_start = 0;
  uint64_t wwv_pos = 0;
  uint64_t wwv_cont_total = 0;
  uint64_t wwv_cont_at_request = 0;           // the discontinuity count when the measurement was requested (the retune is still to come)
  int64_t wwv_requested_us = 0;
  int64_t wwv_started_us = 0;
  double wwv_tau_ref_ms = 0.0;
  double wwv_tau_sum_ms = 0.0;
  uint32_t wwv_tau_n = 0;
  WwvReport wwv_result;
  uint16_t cfg_k = 64;
  uint16_t cfg_gate = 32;
  uint8_t cfg_fine_rows = 4;
  uint32_t cfg_deadline_ms = 11000;
  bool have_slot = false;
  int16_t* inject = nullptr;                  // test recording
  size_t inject_count = 0;
  size_t inject_capacity = 0;
  size_t inject_written = 0;
  std::atomic<bool> inject_pending{false};
  orcsdr::ft8::DigitalMode inject_mode = orcsdr::ft8::DigitalMode::ft8;
  int16_t* snapshot = nullptr;                 // stable copy of the last decoded slot (for DUMP / SAVE)
  size_t snapshot_count = 0;
  uint64_t snapshot_slot_ms = 0;
  std::atomic<bool> snapshot_hold{false};
  std::atomic<bool> snapshot_wanted{orcsdr::memory_budget::kCopyEverySlot};
  int64_t idle_since_us = 0;

  int16_t* ring = nullptr;
  orcsdr::ftx::native::Backend* backend = nullptr;
  bool ftx_ready = false;                        // the FT8/FT4 backend holds its buffers
  orcsdr::js8::native::Backend* js8 = nullptr;   // allocated on first use of a JS8 mode
  Js8Stats js8_stats{};
  Js8Raw js8_raw[16]{};
  std::atomic<uint8_t> js8_raw_count{0};
  tap_ns::Tap tap{};
  bool tap_ready = false;
  uint32_t input_rate = 0;

  orcsdr::ft8::DigitalMode mode = orcsdr::ft8::DigitalMode::ft8;
  DecodeCallback on_decode = nullptr;
  std::atomic<uint64_t> radio_context{uint64_t{255} << 32};
  std::atomic<uint64_t> captured_radio_context{uint64_t{255} << 32};
  std::atomic<uint32_t> continuity_sequence{0}; // odd while the audio task publishes a discontinuity
  void* context = nullptr;
  ClockValidFn clock_valid = nullptr;
  DialOffsetFn dial_offset_fn = nullptr;
  std::atomic<float> dial_offset_hz{0.0f};
  TaskHandle_t task = nullptr;

  Status status{};
};

// Zero-initialised, not real-time and not DMA: kept in PSRAM so internal RAM stays free for the boot-time DMA pool.
// PSRAM .bss is not loaded with starting values, and Runtime has non-zero ones (the search limits among
// them), so build it in place at startup instead of declaring it there.
EXT_RAM_BSS_ATTR alignas(Runtime) unsigned char g_storage[sizeof(Runtime)];
Runtime& g = *::new (g_storage) Runtime();

uint64_t wall_ms() {
  timeval tv{};
  gettimeofday(&tv, nullptr);
  return static_cast<uint64_t>(tv.tv_sec) * 1000u + static_cast<uint64_t>(tv.tv_usec / 1000);
}

uint64_t now_us_fn() { return static_cast<uint64_t>(esp_timer_get_time()); }

void set_state(State s) { g.state.store(static_cast<uint8_t>(s), std::memory_order_release); }

Mode ftx_mode(orcsdr::ft8::DigitalMode m) { return m == orcsdr::ft8::DigitalMode::ft4 ? Mode::ft4 : Mode::ft8; }

bool is_js8(orcsdr::ft8::DigitalMode m) { return orcsdr::ft8::mode_is_js8(m); }
// Only Normal has an established sync pattern; every other JS8 submode is refused (never mapped to Normal).
bool js8_supported(orcsdr::ft8::DigitalMode m) { return m == orcsdr::ft8::DigitalMode::js8_normal; }

std::atomic<uint32_t> g_alloc_fail_bytes{0};   // size of the most recent PSRAM request that returned null (0 = none since start() began)
StartReport g_start_report;

void* psram_alloc(size_t bytes) {
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (p == nullptr) g_alloc_fail_bytes.store(static_cast<uint32_t>(bytes), std::memory_order_relaxed);
  return p;
}
void psram_free(void* p) { heap_caps_free(p); }

// Records why start() gave up. An allocation that returned null makes it a memory failure, whatever stage noticed it.
bool start_failed(StartFailure kind) {
  const uint32_t requested = g_alloc_fail_bytes.load(std::memory_order_relaxed);
  g_start_report.failure = (kind == StartFailure::backend && requested != 0) ? StartFailure::memory : kind;
  g_start_report.requested_bytes = g_start_report.failure == StartFailure::memory ? requested : 0;
  g_start_report.psram_free = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  g_start_report.psram_largest = static_cast<uint32_t>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
  ++g_start_report.failures;
  return false;
}

// Whether to copy the slot just decoded for DUMP / SAVE. The buffer is taken when it is first wanted.
bool take_snapshot() {
  if (!g.snapshot_wanted.load(std::memory_order_acquire) || g.snapshot_hold.load(std::memory_order_acquire)) return false;
  if (g.snapshot == nullptr) g.snapshot = static_cast<int16_t*>(psram_alloc((12000u * 16u) * sizeof(int16_t)));
  return g.snapshot != nullptr;
}

uint32_t slot_ms_for(orcsdr::ft8::DigitalMode m) {
  if (is_js8(m)) return orcsdr::js8::profile(orcsdr::js8::Submode::normal).slot_ms;
  return orcsdr::ftx::profile(ftx_mode(m)).slot_ms;
}

// Allocates and starts the JS8 backend in PSRAM on first use (about 700 KB), so FT8/FT4 users never pay for it.
void log_js8_frames(const char* tag);
bool js8_attach() {
  if (g.js8 != nullptr) return true;
  void* memory = psram_alloc(sizeof(orcsdr::js8::native::Backend));
  if (memory == nullptr) return false;
  auto* backend = new (memory) orcsdr::js8::native::Backend();
  orcsdr::js8::native::Config config;
  config.now_us = now_us_fn;
  config.deadline_ms = 11000;
  orcsdr::js8::native::Memory ram;
  ram.alloc = psram_alloc;
  ram.release = psram_free;
  if (!backend->begin(12000, orcsdr::js8::Submode::normal, config, ram)) {
    backend->~Backend();
    psram_free(memory);
    return false;
  }
  g.js8 = backend;
  return true;
}

void js8_detach() {
  if (g.js8 == nullptr) return;
  g.js8->~Backend();
  psram_free(g.js8);
  g.js8 = nullptr;
}

bool ftx_attach(Mode mode) {
  orcsdr::ftx::native::Config config;
  config.candidate_k = g.cfg_k;
  config.gate = g.cfg_gate;
  config.fine_rows = g.cfg_fine_rows;
  config.deadline_ms = g.cfg_deadline_ms;       // finish inside the slot that follows
  config.window_extra_ms = kWideExtraMs;        // buffers sized for the wide search; a normal slot does not use the extra
  config.now_us = now_us_fn;
  orcsdr::ftx::native::Memory memory;
  memory.alloc = psram_alloc;
  memory.release = psram_free;
  g.ftx_ready = g.backend->begin(12000, mode, config, memory);
  return g.ftx_ready;
}

// Makes the decoder for a mode ready. Where the memory holds only one, the other one's is freed first. Only the decoder task may call this once
// it runs.
bool use_decoder(orcsdr::ft8::DigitalMode mode) {
  if (is_js8(mode)) {
    if (orcsdr::memory_budget::kOneDecoderAtATime && g.js8 == nullptr) {
      g.backend->end();
      g.ftx_ready = false;
    }
    return js8_attach();
  }
  if (orcsdr::memory_budget::kOneDecoderAtATime) js8_detach();
  return g.ftx_ready || ftx_attach(ftx_mode(mode));
}

// Where the memory holds only one decoder, a failed switch leaves none. Stop, so that the screen's next start() makes one again or
// reports why it cannot.
void stop_if_no_decoder() {
  if (!orcsdr::memory_budget::kOneDecoderAtATime) return;
  g.tap_ready = false;
  g.active.store(false, std::memory_order_release);
  set_state(State::stopped);
  std::printf("ORC_FT8_RT stopped (no decoder)\n");
}

void mark_discontinuity() {
  g.continuity_sequence.fetch_add(1, std::memory_order_acq_rel);
  g.captured_radio_context.store(g.radio_context.load(std::memory_order_acquire), std::memory_order_release);
  g.cont_ms.store(wall_ms(), std::memory_order_release);
  g.cont_total.store(g.total.load(std::memory_order_acquire), std::memory_order_release);
  g.continuity_sequence.fetch_add(1, std::memory_order_release);
}

double wall_ms_precise() {
  timeval tv{};
  gettimeofday(&tv, nullptr);
  return static_cast<double>(tv.tv_sec) * 1000.0 + static_cast<double>(tv.tv_usec) / 1000.0;
}

void wwv_finish(uint8_t note) {
  WwvReport r;
  r.note = note;
  if (g.wwv != nullptr && g.wwv_running) {
    const auto d = g.wwv->result();
    r.seconds = d.seconds;
    r.carrier_found = d.carrier_found;
    r.carrier_hz = d.carrier_hz;
    r.carrier_snr_db = d.carrier_snr_db;
    r.ticks = d.ticks;
    r.tick_stream_ms = d.tick_ms;
    r.peak_z = d.peak_z;
    r.halves_agree = d.halves_agree;
    r.even_ms = d.even_ms;
    r.odd_ms = d.odd_ms;
    // Where the stream's seconds fall in wall time: sample index s was produced at tau + s / 12 ms, so a stream second boundary (s a
    // multiple of 12000) sits at tau modulo 1000. The tick follows its stream boundary by tick_stream_ms.
    if (g.wwv_tau_n > 0) {
      const double tau = g.wwv_tau_ref_ms + g.wwv_tau_sum_ms / static_cast<double>(g.wwv_tau_n);
      double frac = std::fmod(tau + static_cast<double>(d.tick_ms), 1000.0);
      if (frac < 0.0) frac += 1000.0;
      r.tick_wall_ms = static_cast<float>(frac);
    }
  }
  r.phase = 2;
  g.wwv_result = r;
  g.wwv_running = false;
  g.wwv_progress_s.store(0, std::memory_order_release);
  g.wwv_phase.store(2, std::memory_order_release);
  std::printf("ORC_FT8_WWV_DONE note=%u seconds=%u carrier=%d hz=%.2f snr_db=%.1f ticks=%d tick_wall_ms=%.2f z=%.1f agree=%d\n", static_cast<unsigned>(note),
              static_cast<unsigned>(r.seconds), r.carrier_found ? 1 : 0, static_cast<double>(r.carrier_hz), static_cast<double>(r.carrier_snr_db),
              r.ticks ? 1 : 0, static_cast<double>(r.tick_wall_ms), static_cast<double>(r.peak_z), r.halves_agree ? 1 : 0);
}

// Called every loop while phase is 1: feeds the audio that arrived since the last call to the detector, tracks the stream-to-wall-clock
// offset, and finishes when enough seconds are folded.
void wwv_pump() {
  if (g.wwv == nullptr) {
    g.wwv_phase.store(0, std::memory_order_release);
    return;
  }
  if (g.wwv_stop_req.exchange(false, std::memory_order_acq_rel)) {
    wwv_finish(1);
    return;
  }
  const uint64_t total_now = g.total.load(std::memory_order_acquire);
  const uint64_t cont_total = g.cont_total.load(std::memory_order_acquire);
  if (!g.wwv_running) {
    if (g.wwv_step_count.load(std::memory_order_acquire) != g.wwv_step_at_start) {   // the clock was stepped since the request
      wwv_finish(3);
      return;
    }
    // The caller retunes just before asking: wait for that retune to show up as a discontinuity (or 8 s), then for 3 s of settled audio.
    if (cont_total == g.wwv_cont_at_request && esp_timer_get_time() - g.wwv_requested_us < 8000000) return;
    if (esp_timer_get_time() - g.wwv_requested_us > 60000000) {   // no settled audio within 60 s: stop waiting
      wwv_finish(4);
      return;
    }
    if (total_now < cont_total + 36000u) return;
    g.wwv_pos = total_now;
    g.wwv_cont_total = cont_total;
    g.wwv_started_us = esp_timer_get_time();
    g.wwv_tau_n = 0;
    g.wwv_tau_sum_ms = 0.0;
    g.wwv_progress_s.store(0, std::memory_order_release);
    g.wwv->reset(static_cast<uint32_t>(g.wwv_pos % kWwvStreamPeriod));
    g.wwv_running = true;
    return;
  }
  if (cont_total != g.wwv_cont_total || total_now - g.wwv_pos > kRingSamples - 12000u ||
      g.wwv_step_count.load(std::memory_order_acquire) != g.wwv_step_at_start) {
    wwv_finish(3);   // the audio was interrupted (a retune, a lost block): a tick fold across a gap means nothing
    return;
  }
  EXT_RAM_BSS_ATTR static int16_t block[1024];
  const uint64_t pos_before = g.wwv_pos;
  while (g.wwv_pos < total_now) {
    const size_t n = static_cast<size_t>(std::min<uint64_t>(sizeof(block) / sizeof(block[0]), total_now - g.wwv_pos));
    for (size_t i = 0; i < n; ++i) block[i] = g.ring[(g.wwv_pos + i) % kRingSamples];
    g.wwv->process(block, n);
    g.wwv_pos += n;
  }
  g.wwv_progress_s.store(g.wwv->seconds(), std::memory_order_release);
  if (g.wwv_pos > pos_before) {   // only a poll that consumed audio says anything about the stream-to-wall offset
    const double tau = wall_ms_precise() - static_cast<double>(total_now) / 12.0;
    if (g.wwv_tau_n == 0) g.wwv_tau_ref_ms = tau;
    g.wwv_tau_sum_ms += tau - g.wwv_tau_ref_ms;
    ++g.wwv_tau_n;
  }
  const int64_t elapsed_s = (esp_timer_get_time() - g.wwv_started_us) / 1000000;
  if (g.wwv->failed()) wwv_finish(2);
  else if (g.wwv->seconds() >= g.wwv_seconds) wwv_finish(0);
  else if (elapsed_s > static_cast<int64_t>(g.wwv_seconds) + 30) wwv_finish(4);
}

// While the clock or the audio tap is not usable wwv_pump() does not run; a pending STOP (or the settle timeout) must still end the measurement.
// Uses nothing that depends on the wall clock.
void wwv_guard_check() {
  if (g.wwv_phase.load(std::memory_order_acquire) != 1) return;
  if (g.wwv_stop_req.exchange(false, std::memory_order_acq_rel)) wwv_finish(1);
  else if (g.wwv_step_count.load(std::memory_order_acquire) != g.wwv_step_at_start) wwv_finish(3);
  else if (!g.wwv_running && esp_timer_get_time() - g.wwv_requested_us > 60000000) wwv_finish(4);
  else if (g.wwv_running && (esp_timer_get_time() - g.wwv_started_us) / 1000000 > static_cast<int64_t>(g.wwv_seconds) + 30) wwv_finish(4);
}

// The published clock-error estimate (FT8 CLOCK) must go with the evidence it came from.
void reset_dt_report() {
  g.dt_valid.store(false, std::memory_order_release);
  g.dt_error_ms.store(0, std::memory_order_release);
  g.dt_stations.store(0, std::memory_order_release);
  g.last_slot_wide.store(false, std::memory_order_release);
}

void decode_slot(uint64_t slot_start_ms, uint32_t slot_ms, uint64_t now_ms, uint64_t total_now, bool wide) {
  const uint32_t lead_ms = wide ? kWideExtraMs : 0u;           // FT8 only; the caller never sets it for JS8
  const uint64_t lead_samples = static_cast<uint64_t>(lead_ms) * 12u;
  const uint64_t window_samples = static_cast<uint64_t>(slot_ms + 2u * lead_ms) * 12u;
  const uint32_t continuity = g.continuity_sequence.load(std::memory_order_acquire);
  const uint64_t radio = g.captured_radio_context.load(std::memory_order_acquire);
  const uint64_t ms_since_start = now_ms - slot_start_ms;
  const uint64_t slot_samples = static_cast<uint64_t>(slot_ms) * 12u;
  const int64_t start_total = static_cast<int64_t>(total_now) - static_cast<int64_t>(ms_since_start * 12u);
  Status& s = g.status;

  const uint64_t cont_ms = g.cont_ms.load(std::memory_order_acquire);
  const uint64_t cont_total = g.cont_total.load(std::memory_order_acquire);
  bool incomplete = (continuity & 1u) != 0 || g.continuity_sequence.load(std::memory_order_acquire) != continuity;
  const char* why = incomplete ? "continuity" : "";
  double rate_seen = 0.0;
  if (start_total < static_cast<int64_t>(lead_samples) || slot_start_ms < cont_ms + 100u + lead_ms ||
      total_now - static_cast<uint64_t>(start_total) + lead_samples > kRingSamples - 12000u) {
    incomplete = true;
    why = start_total < static_cast<int64_t>(lead_samples) ? "ring_start"
          : (slot_start_ms < cont_ms + 100u + lead_ms ? "before_discontinuity" : "ring_span");
  } else if (now_ms - cont_ms > 5000u) {
    // The tap must have delivered samples at the real 12 kS/s since the last discontinuity, or a block was lost.
    rate_seen = static_cast<double>(total_now - cont_total) / static_cast<double>(now_ms - cont_ms);
    if (rate_seen < 11.82 || rate_seen > 12.18) {
      incomplete = true;
      why = "rate";
      // The rate is averaged since the last discontinuity, so one lost second would keep failing every later slot for as long as the
      // receiver had been running (seen: 51 minutes of history, 121 of 201 slots skipped on a healthy stream). Samples were lost
      // somewhere in that span, so start a fresh span: the tap resets on the next block and this costs the next slot, not the session.
      // Only for a span over a minute: a short one is still noisy (network delivery is bursty) and simply gets longer by itself.
      if (now_ms - cont_ms > 60000u) g.reset_pending.store(true, std::memory_order_release);
    }
  }
  if (incomplete) {
    ++s.slots_skipped_incomplete;
    // The reason and the figures behind it: a skipped slot is otherwise indistinguishable from a quiet band.
    std::printf("ORC_FT8_RT slot_skipped_incomplete start_ms=%llu why=%s since_cont_ms=%lld rate=%.3f samples_since_cont=%llu\n",
                static_cast<unsigned long long>(slot_start_ms), why,
                static_cast<long long>(static_cast<int64_t>(now_ms) - static_cast<int64_t>(cont_ms)), rate_seen,
                static_cast<unsigned long long>(total_now - cont_total));
    return;
  }

  // Decoder-task scratch, never a DMA/ISR buffer; do not reserve 8 KiB of internal RAM at boot.
  static EXT_RAM_BSS_ATTR int16_t chunk[4096];
  if (is_js8(g.mode)) {
    // JS8 (receive only): the backend returns a Decode only for a frame whose parity and CRC-12 both hold and that renders as a verified message.
    if (!js8_supported(g.mode) || g.js8 == nullptr) return;
    set_state(State::decoding);
    g.js8->begin_slot(slot_start_ms);
    uint64_t jpos = static_cast<uint64_t>(start_total);
    uint64_t jremaining = slot_samples;
    uint64_t jsumsq = 0;
    uint32_t jpeak = 0, jclipped = 0;
    while (jremaining > 0) {
      const size_t take = jremaining > sizeof(chunk) / sizeof(chunk[0]) ? sizeof(chunk) / sizeof(chunk[0]) : static_cast<size_t>(jremaining);
      for (size_t i = 0; i < take; ++i) {
        const int16_t v = g.ring[(jpos + i) % kRingSamples];
        chunk[i] = v;
        const uint32_t a = static_cast<uint32_t>(v < 0 ? -v : v);
        jsumsq += static_cast<uint64_t>(a) * a;
        if (a > jpeak) jpeak = a;
        if (a >= 32767u) ++jclipped;
      }
      g.js8->offer_audio(chunk, take);
      jpos += take;
      jremaining -= take;
    }
    orcsdr::ft8::Decode jout[kDecodeCapacity];   // same capacity as FT8/FT4: a busy JS8 slot must not drop its ninth verified message
    if (g.reset_pending.load(std::memory_order_acquire) || g.continuity_sequence.load(std::memory_order_acquire) != continuity) {
      ++s.slots_skipped_incomplete;
      return; // retuned while the slot was being copied
    }
    const size_t jn = g.js8->finish_slot(jout, sizeof(jout) / sizeof(jout[0]));
    const auto& js = g.js8->stats();
    s.slot_rms = static_cast<uint32_t>(std::sqrt(static_cast<double>(jsumsq) / static_cast<double>(slot_samples)));
    s.slot_peak = jpeak;
    s.slot_clipped = jclipped;
    ++s.slots_decoded;
    if (take_snapshot()) {
      std::memcpy(g.snapshot, g.js8->slot_audio(), g.js8->buffered() * sizeof(int16_t));
      g.snapshot_count = g.js8->buffered();
      g.snapshot_slot_ms = slot_start_ms;
      g.have_slot = true;
    }
    s.last_slot_decodes = static_cast<uint32_t>(jn);
    s.last_decode_ms = js.total_ms;
    s.last_spectral_ms = js.spectral_ms;
    s.last_deadline_hit = js.deadline_hit;
    s.last_coarse = js.candidates;
    s.last_strong = js.strong_candidates;
    Js8Stats& out = g.js8_stats;
    out.attached = true;
    out.active = true;
    ++out.slots;
    out.total_ms = js.total_ms;
    out.spectral_ms = js.spectral_ms;
    out.search_ms = js.search_ms;
    out.demod_ms = js.demod_ms;
    out.grid_rows = js.grid_rows;
    out.candidates = js.candidates;
    out.strong_candidates = js.strong_candidates;
    out.raw_frames = js.raw_frames;
    out.best_sync_score = js.best_sync_score;
    out.deadline_hit = js.deadline_hit;
    out.decodes = js.decodes;
    out.decodes_total += js.decodes;
    const size_t keep = std::min<size_t>(g.js8->raw_count(), sizeof(g.js8_raw) / sizeof(g.js8_raw[0]));
    g.js8_raw_count.store(0, std::memory_order_release);
    for (size_t i = 0; i < keep; ++i) {
      const auto* r = g.js8->raw(i);
      g.js8_raw[i] = Js8Raw{r->audio_hz, r->dt_ms, r->sync_score, r->sync_hits, r->mean_margin};
    }
    g.js8_raw_count.store(static_cast<uint8_t>(keep), std::memory_order_release);
    std::printf("ORC_JS8_RT slot=%llu decodes=%u raw_frames=%u candidates=%u strong=%u best_sync=%.2f total_ms=%u spectral=%u search=%u demod=%u rows=%u deadline=%d\n",
                static_cast<unsigned long long>(slot_start_ms / 1000u), static_cast<unsigned>(jn), static_cast<unsigned>(js.raw_frames),
                static_cast<unsigned>(js.candidates), static_cast<unsigned>(js.strong_candidates), static_cast<double>(js.best_sync_score),
                static_cast<unsigned>(js.total_ms), static_cast<unsigned>(js.spectral_ms), static_cast<unsigned>(js.search_ms),
                static_cast<unsigned>(js.demod_ms), static_cast<unsigned>(js.grid_rows), js.deadline_hit ? 1 : 0);
    log_js8_frames("ORC_JS8_RT");
    if (g.on_decode != nullptr)
      for (size_t i = 0; i < jn; ++i) {
        jout[i].band_index = static_cast<uint8_t>(radio >> 32);
        jout[i].dial_hz = static_cast<uint32_t>(radio);
        g.on_decode(jout[i], g.context);
      }
    set_state(State::ready);
    return;
  }

  set_state(State::decoding);
  if (!g.ftx_ready) return;   // the mode changed a moment ago: its decoder is not here yet
  g.backend->begin_slot(slot_start_ms, static_cast<size_t>(lead_samples));
  uint64_t sumsq = 0;
  uint32_t peak = 0, clipped = 0;
  uint64_t pos = static_cast<uint64_t>(start_total) - lead_samples;
  uint64_t remaining = window_samples;
  while (remaining > 0) {
    const size_t take = remaining > sizeof(chunk) / sizeof(chunk[0]) ? sizeof(chunk) / sizeof(chunk[0]) : static_cast<size_t>(remaining);
    for (size_t i = 0; i < take; ++i) chunk[i] = g.ring[(pos + i) % kRingSamples];
    for (size_t i = 0; i < take; ++i) {
      const int32_t v = chunk[i];
      const uint32_t a = static_cast<uint32_t>(v < 0 ? -v : v);
      sumsq += static_cast<uint64_t>(a) * a;
      if (a > peak) peak = a;
      if (a >= 32767u) ++clipped;
    }
    g.backend->offer_audio(chunk, take);
    pos += take;
    remaining -= take;
  }
  orcsdr::ft8::Decode out[kDecodeCapacity];
  if (g.reset_pending.load(std::memory_order_acquire) || g.continuity_sequence.load(std::memory_order_acquire) != continuity) {
    ++s.slots_skipped_incomplete;
    return;
  }
  const size_t n = g.backend->finish_slot(out, kDecodeCapacity);
  const auto& st = g.backend->stats();
  s.slot_rms = static_cast<uint32_t>(std::sqrt(static_cast<double>(sumsq) / static_cast<double>(window_samples)));
  s.slot_peak = peak;
  s.slot_clipped = clipped;
  ++s.slots_decoded;
  if (take_snapshot()) {
    // The saved slot is the nominal 15 s (without the wide-search lead and trail), so DUMP and SAVE keep their format.
    const size_t kept = std::min<size_t>(g.backend->buffered() - static_cast<size_t>(lead_samples), static_cast<size_t>(slot_samples));
    std::memcpy(g.snapshot, g.backend->slot_audio() + lead_samples, kept * sizeof(int16_t));
    g.snapshot_count = kept;
    g.snapshot_slot_ms = slot_start_ms;
    g.have_slot = true;
  }
  s.last_slot_decodes = static_cast<uint32_t>(n);
  s.last_decode_ms = st.total_ms;
  s.last_spectral_ms = st.spectral_ms;
  s.last_refine_ms = st.refine_ms;
  s.last_gate_ms = st.gate_ms;
  s.last_deadline_hit = st.deadline_hit;
  s.last_coarse = st.coarse_candidates;
  s.last_strong = st.strong_candidates;
  {   // Our clock error as the decoded stations see it (median DT): evidence for a correction, and a cross-check on a network sync.
    orcsdr::ft8::clock_dt::Sample samples[kDecodeCapacity];
    size_t sample_count = 0;
    for (size_t i = 0; i < n && sample_count < kDecodeCapacity; ++i)
      samples[sample_count++] = orcsdr::ft8::clock_dt::Sample{out[i].dt_ms, orcsdr::ft8::clock_dt::station_id(out[i].callsign)};
    g.dt_estimator.add_slot(samples, sample_count);
    const auto estimate = g.dt_estimator.estimate();
    g.dt_valid.store(estimate.valid, std::memory_order_release);
    g.dt_error_ms.store(estimate.error_ms, std::memory_order_release);
    g.dt_stations.store(estimate.stations, std::memory_order_release);
    g.last_slot_wide.store(wide, std::memory_order_release);
    const int32_t step = g.dt_estimator.step_ms();
    if (step != 0) {
      g.pending_step_ms.store(step, std::memory_order_release);
      g.dt_estimator.clear();   // one request per body of evidence; the next estimate starts fresh
      reset_dt_report();
      std::printf("ORC_FT8_CLOCK_DT correction_requested step_ms=%d stations=%u\n", static_cast<int>(step), static_cast<unsigned>(estimate.stations));
    }
  }
  std::printf("ORC_FT8_RT slot=%llu decodes=%u total_ms=%u spectral=%u search=%u refine=%u gates=%u coarse=%u attempted=%u deadline=%d\n",
              static_cast<unsigned long long>(slot_start_ms / 1000u), static_cast<unsigned>(n), static_cast<unsigned>(st.total_ms),
              static_cast<unsigned>(st.spectral_ms), static_cast<unsigned>(st.search_ms), static_cast<unsigned>(st.refine_ms),
              static_cast<unsigned>(st.gate_ms), static_cast<unsigned>(st.coarse_candidates), static_cast<unsigned>(st.attempted),
              st.deadline_hit ? 1 : 0);
  if (g.on_decode != nullptr)
    for (size_t i = 0; i < n; ++i) {
      out[i].band_index = static_cast<uint8_t>(radio >> 32);
      out[i].dial_hz = static_cast<uint32_t>(radio);
      g.on_decode(out[i], g.context);
    }
  set_state(State::ready);
}


// One log line per raw frame that reached the soft decoder (host tool js8-wav-front prints the same fields), plus one per verified message.
void log_js8_frames(const char* tag) {
  for (size_t i = 0; i < g.js8->raw_count(); ++i) {
    const auto* r = g.js8->raw(i);
    if (!r->attempted) continue;
    std::printf("%s_FRAME hz=%.2f dt_ms=%d sync_hits=%u sync=%.3f margin=%.3f initial_syndrome=%u bp_iter=%u osd_order=%u corrections=%u final_syndrome=%u crc=%s",
                tag, static_cast<double>(r->audio_hz), static_cast<int>(r->dt_ms), static_cast<unsigned>(r->sync_hits), static_cast<double>(r->sync_score),
                static_cast<double>(r->mean_margin), static_cast<unsigned>(r->initial_syndrome), static_cast<unsigned>(r->bp_iterations),
                static_cast<unsigned>(r->osd_order), static_cast<unsigned>(r->hard_corrections), static_cast<unsigned>(r->final_syndrome), r->crc_valid ? "ok" : "fail");
    if (r->crc_valid) std::printf(" kind=%u payload=%s", static_cast<unsigned>(r->frame_kind), r->payload);
    if (r->rendered) std::printf(" text=%s", r->text);
    std::printf("%s", "\n");
  }
}

void run_js8_injection() {
  if (g.js8 == nullptr) {
    std::printf("ORC_JS8_INJECT_ERROR no_backend\n");
    return;
  }
  g.js8->begin_slot(1791446400000ull);
  size_t pos = 0;
  while (pos < g.inject_count) {
    const size_t take = std::min<size_t>(4096, g.inject_count - pos);
    g.js8->offer_audio(g.inject + pos, take);
    pos += take;
  }
  orcsdr::ft8::Decode jout[kDecodeCapacity];   // same capacity as FT8/FT4: a busy JS8 slot must not drop its ninth verified message
  const size_t n = g.js8->finish_slot(jout, sizeof(jout) / sizeof(jout[0]));
  const auto& st = g.js8->stats();
  std::printf("ORC_JS8_INJECT_RESULT submode=normal samples=%u decodes=%u raw_frames=%u candidates=%u strong=%u best_sync=%.2f total_ms=%u spectral=%u search=%u demod=%u rows=%u\n",
              static_cast<unsigned>(g.inject_count), static_cast<unsigned>(n), static_cast<unsigned>(st.raw_frames), static_cast<unsigned>(st.candidates),
              static_cast<unsigned>(st.strong_candidates), static_cast<double>(st.best_sync_score), static_cast<unsigned>(st.total_ms),
              static_cast<unsigned>(st.spectral_ms), static_cast<unsigned>(st.search_ms), static_cast<unsigned>(st.demod_ms),
              static_cast<unsigned>(st.grid_rows));
  for (size_t i = 0; i < g.js8->raw_count(); ++i) {
    const auto* r = g.js8->raw(i);
    std::printf("ORC_JS8_INJECT_RAW hz=%.1f dt_ms=%d sync=%.2f hits=%u margin=%.2f\n", static_cast<double>(r->audio_hz), static_cast<int>(r->dt_ms),
                static_cast<double>(r->sync_score), static_cast<unsigned>(r->sync_hits), static_cast<double>(r->mean_margin));
  }
  log_js8_frames("ORC_JS8_INJECT");
  std::printf("ORC_JS8_INJECT_DONE\n");
}

void run_injection() {
  // Another decoder for this recording, and back to the screen's own afterwards.
  struct Restore {
    ~Restore() {
      if (!use_decoder(g.mode)) stop_if_no_decoder();
    }
  } restore;
  if (!use_decoder(g.inject_mode)) {
    std::printf("ORC_FT8_INJECT_ERROR no_memory\n");
    return;
  }
  if (is_js8(g.inject_mode)) {
    run_js8_injection();
    return;
  }
  const orcsdr::ft8::DigitalMode keep = g.mode;
  g.backend->set_mode(ftx_mode(g.inject_mode));
  g.backend->begin_slot(1791446400000ull);
  size_t pos = 0;
  while (pos < g.inject_count) {
    const size_t take = std::min<size_t>(4096, g.inject_count - pos);
    g.backend->offer_audio(g.inject + pos, take);
    pos += take;
  }
  orcsdr::ft8::Decode out[kDecodeCapacity];
  const size_t n = g.backend->finish_slot(out, kDecodeCapacity);
  const auto& st = g.backend->stats();
  std::printf("ORC_FT8_INJECT_RESULT mode=%d samples=%u decodes=%u total_ms=%u spectral=%u search=%u refine=%u gates=%u coarse=%u strong=%u\n",
              static_cast<int>(g.inject_mode), static_cast<unsigned>(g.inject_count), static_cast<unsigned>(n), static_cast<unsigned>(st.total_ms),
              static_cast<unsigned>(st.spectral_ms), static_cast<unsigned>(st.search_ms), static_cast<unsigned>(st.refine_ms),
              static_cast<unsigned>(st.gate_ms), static_cast<unsigned>(st.coarse_candidates), static_cast<unsigned>(st.strong_candidates));
  for (size_t i = 0; i < n; ++i)
    std::printf("ORC_FT8_INJECT_DECODE hz=%u dt_ms=%d msg=[%s]\n", static_cast<unsigned>(out[i].audio_hz), static_cast<int>(out[i].dt_ms), out[i].message);
  std::printf("ORC_FT8_INJECT_DONE\n");
  g.backend->set_mode(ftx_mode(keep));
}

void decoder_task(void*) {
  uint64_t last_slot = UINT64_MAX;
  g.task_alive.store(true, std::memory_order_release);
  while (g.active.load(std::memory_order_acquire)) {
    vTaskDelay(pdMS_TO_TICKS(100));
    if (g.dial_offset_fn != nullptr) g.dial_offset_hz.store(g.dial_offset_fn(), std::memory_order_release);
    if (!g.headless.load(std::memory_order_acquire) &&
        esp_timer_get_time() - g.last_touch_us.load(std::memory_order_acquire) > 8000000) {
      if (g.wwv_phase.load(std::memory_order_acquire) == 1) wwv_finish(1);   // the band must come back: ft8_wwv_service restores it at phase 2
      g.active.store(false, std::memory_order_release);
      g.tap_ready = false;
      set_state(State::stopped);
      std::printf("ORC_FT8_RT stopped (screen left)\n");
      break;
    }
    if (g.inject_pending.exchange(false, std::memory_order_acq_rel)) run_injection();
    if (g.ftx_ready && g.config_dirty.exchange(false, std::memory_order_acq_rel)) {
      orcsdr::ftx::native::Config c = g.backend->config();
      c.candidate_k = g.cfg_k;
      c.gate = g.cfg_gate;
      c.fine_rows = g.cfg_fine_rows;
      c.deadline_ms = g.cfg_deadline_ms;
      c.window_extra_ms = kWideExtraMs;
      g.backend->set_config(c);
    }
    if (g.clock_stepped.exchange(false, std::memory_order_acq_rel)) {
      g.dt_estimator.clear();   // the old DTs were measured against the old clock
      g.pending_step_ms.store(0, std::memory_order_release);   // a correction queued from those DTs is stale too
      reset_dt_report();
      last_slot = UINT64_MAX;   // the slot index jumped with the clock: restart the schedule
    }
    if (g.mode_changed.exchange(false, std::memory_order_acq_rel)) {
      if (is_js8(g.mode)) {
        if (!use_decoder(g.mode)) {
          std::printf("ORC_JS8_RT attach_failed\n");
          stop_if_no_decoder();
        } else {
          g.js8_stats.attached = true;
        }
      } else if (!use_decoder(g.mode)) {
        std::printf("ORC_FT8_RT attach_failed\n");
        stop_if_no_decoder();
      } else {
        g.backend->set_mode(ftx_mode(g.mode));
      }
      g.js8_stats.active = is_js8(g.mode);
      last_slot = UINT64_MAX;
    }
    if (g.clock_valid != nullptr && !g.clock_valid()) {
      set_state(State::waiting_clock);
      wwv_guard_check();
      continue;
    }
    if (!g.tap_ready) {
      set_state(State::waiting_signal);
      wwv_guard_check();
      continue;
    }
    if (static_cast<State>(g.state.load(std::memory_order_acquire)) == State::waiting_clock ||
        static_cast<State>(g.state.load(std::memory_order_acquire)) == State::waiting_signal)
      set_state(State::listening);

    if (g.wwv_phase.load(std::memory_order_acquire) == 1) {   // measuring WWV: the audio goes to the tick detector, no slot is decoded
      wwv_pump();
      last_slot = UINT64_MAX;
      continue;
    }
    const uint32_t slot_ms = slot_ms_for(g.mode);
    const uint64_t t_before = g.total.load(std::memory_order_acquire);
    const uint64_t now_ms = wall_ms();
    const uint64_t total_now = g.total.load(std::memory_order_acquire);
    (void)t_before;
    const uint64_t current = now_ms / slot_ms;
    if (last_slot == UINT64_MAX) {
      last_slot = current;
      continue;
    }
    const bool wide = g.wide_search.load(std::memory_order_acquire) && g.mode == orcsdr::ft8::DigitalMode::ft8;
    if (current > last_slot && (now_ms % slot_ms) >= kStartDelayMs + (wide ? kWideExtraMs : 0u)) {
      const uint64_t finished = current - 1;
      last_slot = current;
      decode_slot(finished * slot_ms, slot_ms, now_ms, total_now, wide);
    }
  }
  if (g.wwv_phase.load(std::memory_order_acquire) == 1) wwv_finish(1);   // stop() ended the loop mid-measurement: report it so the band is restored and the next start is accepted
  g.task_alive.store(false, std::memory_order_release);
  // Do not delete ourselves: on ESP-IDF 5.5.4 a self-deleting WithCaps task needs a temporary cleanup task from internal RAM and
  // abort()s when that allocation fails. Park instead; reap() deletes this task by handle from another task, which frees the PSRAM
  // stack and control block without the temporary task.
  vTaskSuspend(nullptr);
}


void waterfall_task(void*) {
  g.wf_alive.store(true, std::memory_order_release);
  auto* plan = static_cast<orcsdr::ftx::spectral_fft::Plan*>(psram_alloc(sizeof(orcsdr::ftx::spectral_fft::Plan)));
  auto* scratch = static_cast<orcsdr::ftx::spectral_fft::Scratch*>(psram_alloc(sizeof(orcsdr::ftx::spectral_fft::Scratch)));
  auto* window = static_cast<int16_t*>(psram_alloc(1920 * sizeof(int16_t)));
  auto* power = static_cast<float*>(psram_alloc(kWaterfallBins * sizeof(float)));
  auto* sorted = static_cast<float*>(psram_alloc(kWaterfallBins * sizeof(float)));
  bool ok = plan && scratch && window && power && sorted;
  if (ok) {
    new (plan) orcsdr::ftx::spectral_fft::Plan();
    new (scratch) orcsdr::ftx::spectral_fft::Scratch();
    ok = orcsdr::ftx::spectral_fft::make_plan(plan, 1920);
  }
  uint64_t last_total = 0;
  uint32_t wf_ms_sum = 0, wf_rows_timed = 0;
  while (ok && g.active.load(std::memory_order_acquire)) {
    vTaskDelay(pdMS_TO_TICKS(60));   // short period + overlapping 160 ms windows give a smooth scroll
    if (!g.tap_ready) continue;
    const uint64_t total = g.total.load(std::memory_order_acquire);
    if (total < 1920) continue;
    if (last_total == 0 || total - last_total > 840u * 6u) last_total = total - 840u;   // (re)start: one row now, no long catch-up
    // One row per 70 ms of audio. The tap hands over audio in bursts about every 120 ms, so a burst yields two rows
    // (windows ending 70 ms apart) and the scroll can run at a steady pace instead of in steps.
    while (total - last_total >= 840u && g.active.load(std::memory_order_acquire)) {
    last_total += 840u;
    const int64_t wf_t0 = esp_timer_get_time();
    for (size_t i = 0; i < 1920; ++i) window[i] = g.ring[(last_total - 1920 + i) % kRingSamples];
    orcsdr::ftx::spectral_fft::power_bins(*plan, scratch, window, 1920, 32, kWaterfallBins, power);
    std::memcpy(sorted, power, kWaterfallBins * sizeof(float));
    std::nth_element(sorted, sorted + kWaterfallBins / 2, sorted + kWaterfallBins);
    const float floor_db = 10.0f * std::log10(sorted[kWaterfallBins / 2] + 1.0e-9f);
    uint8_t* row = g.wf + (g.wf_sequence.load(std::memory_order_relaxed) % kWaterfallRows) * kWaterfallBins;
    for (size_t b = 0; b < kWaterfallBins; ++b) {
      const float v = (10.0f * std::log10(power[b] + 1.0e-9f) - floor_db - 3.0f) * 8.0f;   // noise stays dark; +10 dB reads about 56, +30 dB about 216
      row[b] = static_cast<uint8_t>(v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v));
    }
    g.wf_sequence.fetch_add(1, std::memory_order_release);
    wf_ms_sum += static_cast<uint32_t>((esp_timer_get_time() - wf_t0) / 1000);
    if (++wf_rows_timed == 100) {   // row cost, for tuning the scroll rate
      std::printf("ORC_FT8_RT wf_row_ms_avg=%u\n", static_cast<unsigned>(wf_ms_sum / 100));
      wf_ms_sum = 0;
      wf_rows_timed = 0;
    }
    }   // while rows pending
  }
  if (plan) psram_free(plan);
  if (scratch) psram_free(scratch);
  if (window) psram_free(window);
  if (power) psram_free(power);
  if (sorted) psram_free(sorted);
  g.wf_alive.store(false, std::memory_order_release);
  vTaskSuspend(nullptr);   // parked for reap(), as the decoder task above
}

}  // namespace

WaterfallView waterfall() {
  WaterfallView v;
  v.data = g.wf;
  v.sequence = g.wf_sequence.load(std::memory_order_acquire);
  return v;
}

bool active() { return g.active.load(std::memory_order_acquire); }

static void mem_mark(const char* stage) {   // internal DMA-capable heap at each start step (the SD card needs it)
  std::printf("ORC_FT8_RT mem stage=%s dma_free=%u dma_largest=%u\n", stage,
              static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
              static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)));
}

StartReport last_start_report() { return g_start_report; }

void reap() {
  // A finished task clears its flag and suspends itself; deleting it from here (another task) frees its WithCaps memory without
  // the temporary cleanup task a self-delete needs. vTaskDeleteWithCaps suspends it again and waits until it is not running.
  if (g.task != nullptr && !g.task_alive.load(std::memory_order_acquire)) {
    vTaskDeleteWithCaps(g.task);
    g.task = nullptr;
  }
  if (g.wf_task != nullptr && !g.wf_alive.load(std::memory_order_acquire)) {
    vTaskDeleteWithCaps(g.wf_task);
    g.wf_task = nullptr;
  }
}

void return_idle_memory() {
  if (g.active.load(std::memory_order_acquire) || g.task_alive.load(std::memory_order_acquire) || g.wf_alive.load(std::memory_order_acquire) ||
      g.snapshot_hold.load(std::memory_order_acquire)) {
    g.idle_since_us = 0;
    return;
  }
  if (g.backend == nullptr && g.ring == nullptr && g.wf == nullptr) return;
  // The receiver's task may still be inside offer_iq() with a block it began before the decoder stopped.
  if (g.feeding.load() != 0) return;
  const int64_t now = esp_timer_get_time();
  if (g.idle_since_us == 0) g.idle_since_us = now;
  if (now - g.idle_since_us < 1000000) return;
  g.idle_since_us = 0;
  reap();
  const auto drop = [](auto*& buffer) {
    psram_free(buffer);
    buffer = nullptr;
  };
  if (g.backend != nullptr) {
    g.backend->~Backend();
    drop(g.backend);
  }
  g.ftx_ready = false;
  js8_detach();
  g.js8_stats = Js8Stats{};
  g.have_slot = false;
  g.snapshot_count = 0;
  g.snapshot_wanted.store(orcsdr::memory_budget::kCopyEverySlot, std::memory_order_release);
  if (g.inject_pending.exchange(false, std::memory_order_acq_rel))   // accepted but not started: it must not run on an empty buffer
    std::printf("ORC_FT8_INJECT_ERROR dropped\n");
  g.inject_count = g.inject_capacity = g.inject_written = 0;
  drop(g.snapshot);
  drop(g.inject);
  drop(g.wf);
  g.wf_sequence.store(0, std::memory_order_release);   // the next buffer starts with no rows in it
  drop(g.ring);
  std::printf("ORC_FT8_RT buffers returned psram_free=%u\n", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

bool start(orcsdr::ft8::DigitalMode mode, DecodeCallback on_decode, void* context, ClockValidFn clock_valid, DialOffsetFn dial_offset) {
  if (g.active.load(std::memory_order_acquire)) return true;
  reap();   // tasks from the previous session must be gone before new ones take the handles
  mem_mark("entry");
  g_alloc_fail_bytes.store(0, std::memory_order_relaxed);
  if (g.task_alive.load(std::memory_order_acquire) || g.wf_alive.load(std::memory_order_acquire))
    return start_failed(StartFailure::backend);   // previous tasks still exiting: counted, and a stale memory report is replaced
  if (g.wf == nullptr) {
    g.wf = static_cast<uint8_t*>(psram_alloc(kWaterfallRows * kWaterfallBins));
    if (g.wf == nullptr) return start_failed(StartFailure::memory);
  }
  if (g.ring == nullptr) {
    g.ring = static_cast<int16_t*>(psram_alloc(kRingSamples * sizeof(int16_t)));
    if (g.ring == nullptr) return start_failed(StartFailure::memory);
  }
  if (orcsdr::memory_budget::kCopyEverySlot && g.snapshot == nullptr) {
    g.snapshot = static_cast<int16_t*>(psram_alloc((12000u * 16u) * sizeof(int16_t)));
    if (g.snapshot == nullptr) return start_failed(StartFailure::memory);
  }
  if (g.backend == nullptr) {
    void* mem = psram_alloc(sizeof(orcsdr::ftx::native::Backend));
    if (mem == nullptr) return start_failed(StartFailure::memory);
    g.backend = new (mem) orcsdr::ftx::native::Backend();
  }
  mem_mark("buffers");
  const bool js8_only = orcsdr::memory_budget::kOneDecoderAtATime && is_js8(mode);
  if (orcsdr::memory_budget::kOneDecoderAtATime && !js8_only) js8_detach();
  if (!js8_only && !ftx_attach(ftx_mode(mode))) {
    const bool memory = g_alloc_fail_bytes.load(std::memory_order_relaxed) != 0;
    if (g_start_report.failures % 64u == 0)   // the screen retries; say it once in a while, not on every attempt
      std::printf("ORC_FT8_RT start_failed backend%s psram_free=%u psram_largest=%u needed=%u\n", memory ? " (out of memory)" : "",
                  static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
                  static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)),
                  static_cast<unsigned>(g_alloc_fail_bytes.load(std::memory_order_relaxed)));
    return start_failed(StartFailure::backend);
  }
  if (is_js8(mode) && (!js8_supported(mode) || !use_decoder(mode))) {
    std::printf("ORC_FT8_RT start_failed js8\n");
    return start_failed(StartFailure::backend);
  }
  g.mode = mode;
  g.on_decode = on_decode;
  g.context = context;
  g.clock_valid = clock_valid;
  g.dial_offset_fn = dial_offset;
  g.dial_offset_hz.store(dial_offset != nullptr ? dial_offset() : 0.0f, std::memory_order_release);
  g.tap_ready = false;
  g.input_rate = 0;
  g.total.store(0, std::memory_order_release);
  g.cont_ms.store(wall_ms(), std::memory_order_release);
  g.cont_total.store(0, std::memory_order_release);
  g.status = Status{};
  g.max_block_us.store(0);
  g.blocks_us_sum.store(0);
  g.blocks_us_n.store(0);
  g.tap_blocks.store(0);
  g.dt_estimator.clear();   // evidence, a queued correction and the estimate from an earlier session must not carry over: the clock or band may have changed
  g.pending_step_ms.store(0, std::memory_order_release);
  g.clock_stepped.store(false, std::memory_order_release);
  g.dt_valid.store(false, std::memory_order_release);
  g.dt_error_ms.store(0, std::memory_order_release);
  g.dt_stations.store(0, std::memory_order_release);
  g.last_slot_wide.store(false, std::memory_order_release);
  g.reset_pending.store(true, std::memory_order_release);
  g.last_touch_us.store(esp_timer_get_time(), std::memory_order_release);
  set_state(State::waiting_signal);
  g.active.store(true, std::memory_order_release);
  // Mark the task alive BEFORE creating it: a new task may not have run yet when the main loop next calls reap(), and a
  // false flag with a non-null handle would make reap() delete it before it starts.
  g.task_alive.store(true, std::memory_order_release);
  if (xTaskCreatePinnedToCoreWithCaps(decoder_task, "ft8_native", 20480, nullptr, 1, &g.task, 0,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    g.task_alive.store(false, std::memory_order_release);
    g.task = nullptr;
    g.active.store(false, std::memory_order_release);
    set_state(State::error);
    // The stack comes from PSRAM but the task control block from internal RAM, so a failure is only a PSRAM shortage when PSRAM really
    // cannot hold the stack. Otherwise it is reported as a different failure, with the internal figures, and FREE MEMORY is not offered.
    constexpr size_t kTaskStackBytes = 20480u;
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < kTaskStackBytes + 4096u) {
      std::printf("ORC_FT8_RT start_failed task (out of PSRAM) needed=%u\n", static_cast<unsigned>(kTaskStackBytes));
      g_alloc_fail_bytes.store(static_cast<uint32_t>(kTaskStackBytes), std::memory_order_relaxed);
      return start_failed(StartFailure::memory);
    }
    std::printf("ORC_FT8_RT start_failed task (internal) internal_free=%u internal_largest=%u\n",
                static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
    g_alloc_fail_bytes.store(0, std::memory_order_relaxed);
    return start_failed(StartFailure::backend);
  }
  {   // started: the last failure no longer applies (the failure count stays). Cleared only now, after the last step that can fail.
    const uint32_t failures = g_start_report.failures;
    g_start_report = StartReport{};
    g_start_report.failures = failures;
  }
  mem_mark("backend");
  g.wf_alive.store(true, std::memory_order_release);   // before creation, as for the decoder task above
  if (xTaskCreatePinnedToCoreWithCaps(waterfall_task, "ft8_wf", 8192, nullptr, 1, &g.wf_task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    g.wf_alive.store(false, std::memory_order_release);
    g.wf_task = nullptr;
  }
  mem_mark("tasks");
  std::printf("ORC_FT8_RT started mode=%d\n", static_cast<int>(mode));
  return true;
}

void stop() {
  g.active.store(false, std::memory_order_release);
  g.tap_ready = false;
  set_state(State::stopped);
}

bool set_mode(orcsdr::ft8::DigitalMode mode) {
  const bool ftx = mode == orcsdr::ft8::DigitalMode::ft8 || mode == orcsdr::ft8::DigitalMode::ft4;
  if (!ftx && !js8_supported(mode)) return false;   // JS8 Fast/40/Slow/60 stay refused; never mapped to Normal
  g.mode = mode;
  g.mode_changed.store(true, std::memory_order_release);
  g.reset_pending.store(true, std::memory_order_release);
  return true;
}

void touch() { g.last_touch_us.store(esp_timer_get_time(), std::memory_order_release); }

void note_discontinuity() { g.reset_pending.store(true, std::memory_order_release); }

bool wwv_start(uint32_t seconds) {
  if (!g.active.load(std::memory_order_acquire) || !g.tap_ready || seconds < 20 || seconds > 240) return false;
  if (g.wwv_phase.load(std::memory_order_acquire) == 1) return false;
  if (g.wwv == nullptr) {
    void* memory = psram_alloc(sizeof(orcsdr::wwv::Detector));
    if (memory == nullptr) return false;
    g.wwv = new (memory) orcsdr::wwv::Detector();
  }
  g.wwv_seconds = seconds;
  g.wwv_running = false;
  g.wwv_cont_at_request = g.cont_total.load(std::memory_order_acquire);
  g.wwv_requested_us = esp_timer_get_time();
  g.wwv_step_at_start = g.wwv_step_count.load(std::memory_order_acquire);   // a clock step between now and the end of the run voids it
  g.wwv_stop_req.store(false, std::memory_order_release);
  g.wwv_result = WwvReport{};
  g.wwv_phase.store(1, std::memory_order_release);
  return true;
}

void wwv_stop() { g.wwv_stop_req.store(true, std::memory_order_release); }

WwvReport wwv_report() {
  WwvReport r;
  const uint8_t phase = g.wwv_phase.load(std::memory_order_acquire);
  if (phase == 2) return g.wwv_result;
  r.phase = phase;
  if (phase == 1) r.seconds = g.wwv_progress_s.load(std::memory_order_acquire);
  return r;
}

void set_wide_search(bool wide) { g.wide_search.store(wide, std::memory_order_release); }

bool take_clock_step(int32_t* delta_ms) {
  const int32_t step = g.pending_step_ms.exchange(0, std::memory_order_acq_rel);
  if (step == 0) return false;
  if (delta_ms != nullptr) *delta_ms = step;
  return true;
}

void clock_changed() {
  // The clock was set or disturbed by hand: corrections decoded against the old clock are void, and so is a WWV run spanning the change.
  g.pending_step_ms.store(0, std::memory_order_release);
  g.wwv_step_count.fetch_add(1, std::memory_order_acq_rel);
  g.clock_stepped.store(true, std::memory_order_release);
}

void clock_stepped(int32_t delta_ms) {
  // The ring is indexed by sample count and the discontinuity stamp by wall time: move the stamp with the clock so the "samples since the
  // last discontinuity" rate check stays valid, and have the decoder task restart its slot schedule and evidence.
  g.cont_ms.fetch_add(static_cast<uint64_t>(static_cast<int64_t>(delta_ms)), std::memory_order_acq_rel);
  g.wwv_step_count.fetch_add(1, std::memory_order_acq_rel);
  g.clock_stepped.store(true, std::memory_order_release);
}

DtReport dt_report() {
  DtReport r;
  r.valid = g.dt_valid.load(std::memory_order_acquire);
  r.error_ms = g.dt_error_ms.load(std::memory_order_acquire);
  r.stations = g.dt_stations.load(std::memory_order_acquire);
  r.wide = g.last_slot_wide.load(std::memory_order_acquire);
  return r;
}
void set_radio_context(uint8_t band_index, uint32_t dial_hz) {
  g.radio_context.store((uint64_t{band_index} << 32) | dial_hz, std::memory_order_release);
  note_discontinuity();
}
uint32_t requested_dial_hz() { return static_cast<uint32_t>(g.radio_context.load(std::memory_order_acquire)); }

void offer_iq(const uint8_t* iq, size_t bytes, uint32_t sample_rate_hz) {
  struct Feeding {
    Feeding() { g.feeding.fetch_add(1); }   // counted before active is read: see return_idle_memory()
    ~Feeding() { g.feeding.fetch_sub(1); }
  } feeding;
  if (!g.active.load() || g.ring == nullptr) return;
  if (!g.headless.load(std::memory_order_acquire) &&
      esp_timer_get_time() - g.last_touch_us.load(std::memory_order_acquire) > 6000000)
    return;   // screen is gone
  if (sample_rate_hz != g.input_rate) {
    std::printf("ORC_FT8_RT tap_discontinuity cause=rate_change from=%lu to=%lu\n", static_cast<unsigned long>(g.input_rate),
                static_cast<unsigned long>(sample_rate_hz));
    g.tap_ready = tap_ns::begin(&g.tap, sample_rate_hz);
    g.input_rate = sample_rate_hz;
    g.reset_pending.store(false, std::memory_order_release);
    mark_discontinuity();
  } else if (g.reset_pending.exchange(false, std::memory_order_acq_rel)) {
    std::printf("ORC_FT8_RT tap_discontinuity cause=reset_pending\n");
    tap_ns::reset(&g.tap);
    mark_discontinuity();
  }
  if (!g.tap_ready) return;
  {
    // Follow the tuner: when the dial's position in the baseband moves, shift the passband (a retune is also a discontinuity).
    const float wanted = g.dial_offset_hz.load(std::memory_order_acquire);
    const float have = g.tap.dial_offset_hz;
    if (wanted != have) {
      tap_ns::set_dial_offset(&g.tap, wanted);
      if (std::fabs(wanted - have) > 200.0f) {
        std::printf("ORC_FT8_RT tap_discontinuity cause=dial_offset wanted=%.0f have=%.0f\n", static_cast<double>(wanted), static_cast<double>(have));
        tap_ns::reset(&g.tap);
        mark_discontinuity();
      }
    }
  }

  const int64_t t0 = esp_timer_get_time();
  static int16_t out[512];
  uint64_t total = g.total.load(std::memory_order_relaxed);
  size_t offset = 0;
  while (offset < bytes) {
    const size_t take = (bytes - offset) > 8192u ? 8192u : (bytes - offset);
    const size_t n = tap_ns::process_cu8(&g.tap, iq + offset, take, out, sizeof(out) / sizeof(out[0]));
    for (size_t i = 0; i < n; ++i) g.ring[(total + i) % kRingSamples] = out[i];
    total += n;
    offset += take;
  }
  g.total.store(total, std::memory_order_release);

  const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - t0);
  g.tap_blocks.fetch_add(1, std::memory_order_relaxed);
  g.blocks_us_sum.fetch_add(us, std::memory_order_relaxed);
  g.blocks_us_n.fetch_add(1, std::memory_order_relaxed);
  uint32_t prev = g.max_block_us.load(std::memory_order_relaxed);
  while (us > prev && !g.max_block_us.compare_exchange_weak(prev, us, std::memory_order_relaxed)) {
  }
}


bool inject_begin(size_t samples) {
  if (!g.active.load(std::memory_order_acquire) || samples == 0 || samples > 12000u * 16u) return false;
  if (g.inject == nullptr) {
    g.inject = static_cast<int16_t*>(psram_alloc(12000u * 16u * sizeof(int16_t)));
    if (g.inject == nullptr) return false;
    g.inject_capacity = 12000u * 16u;
  }
  std::memset(g.inject, 0, g.inject_capacity * sizeof(int16_t));
  g.inject_count = samples;
  g.inject_written = 0;
  return true;
}

bool inject_write(size_t offset, const int16_t* data, size_t count) {
  if (g.inject == nullptr || data == nullptr || offset + count > g.inject_count) return false;
  std::memcpy(g.inject + offset, data, count * sizeof(int16_t));
  g.inject_written += count;
  return true;
}

size_t inject_written() { return g.inject_written; }

uint32_t inject_crc32() {
  uint32_t crc = 0xFFFFFFFFu;
  const uint8_t* b = reinterpret_cast<const uint8_t*>(g.inject);
  for (size_t i = 0; g.inject != nullptr && i < g.inject_count * 2; ++i) {
    crc ^= b[i];
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

bool inject_run(orcsdr::ft8::DigitalMode mode) {
  if (g.inject == nullptr || g.inject_count == 0 || !g.active.load(std::memory_order_acquire)) return false;
  if (mode != orcsdr::ft8::DigitalMode::ft8 && mode != orcsdr::ft8::DigitalMode::ft4 && !js8_supported(mode)) return false;
  if (!orcsdr::memory_budget::kOneDecoderAtATime && is_js8(mode) && !js8_attach()) return false;
  g.inject_mode = mode;
  g.inject_pending.store(true, std::memory_order_release);
  return true;
}

void set_headless(bool headless) {
  g.headless.store(headless, std::memory_order_release);
  if (headless) touch();
}

bool set_config(uint16_t k, uint16_t gate, uint8_t fine_rows, uint32_t deadline_ms) {
  if ((fine_rows != 4 && fine_rows != 8) || k < 1 || k > orcsdr::ftx::native::Backend::kMaxCandidateK || gate < 1 || gate > orcsdr::ftx::native::Backend::kMaxCandidateK)
    return false;
  g.cfg_k = k;
  g.cfg_gate = gate;
  g.cfg_fine_rows = fine_rows;
  g.cfg_deadline_ms = deadline_ms;
  g.config_dirty.store(true, std::memory_order_release);
  return true;
}

bool last_slot_audio(const int16_t** samples, size_t* count, uint64_t* slot_epoch_ms) {
  g.snapshot_wanted.store(true, std::memory_order_release);   // without a copy yet, the next slot makes one
  if (g.snapshot == nullptr || !g.have_slot || g.snapshot_count == 0 || samples == nullptr || count == nullptr || slot_epoch_ms == nullptr)
    return false;
  g.snapshot_hold.store(true, std::memory_order_release);   // keeps the copy still until release_slot_audio()
  *samples = g.snapshot;
  *count = g.snapshot_count;
  *slot_epoch_ms = g.snapshot_slot_ms;
  return true;
}

void release_slot_audio() { g.snapshot_hold.store(false, std::memory_order_release); }

Status status() {
  Status s = g.status;
  s.mode = g.mode;
  s.headless = g.headless.load(std::memory_order_acquire);
  s.cfg_k = g.cfg_k;
  s.dial_offset_hz = g.tap.dial_offset_hz;
  s.cfg_gate = g.cfg_gate;
  s.cfg_fine_rows = g.cfg_fine_rows;
  s.cfg_deadline_ms = g.cfg_deadline_ms;
  s.state = static_cast<State>(g.state.load(std::memory_order_acquire));
  s.tap_running = g.tap_ready && g.active.load(std::memory_order_acquire);
  s.input_rate_hz = g.input_rate;
  s.tap_blocks = g.tap_blocks.load(std::memory_order_relaxed);
  s.ring_samples = g.total.load(std::memory_order_acquire);
  s.max_block_us = g.max_block_us.load(std::memory_order_relaxed);
  const uint32_t n = g.blocks_us_n.load(std::memory_order_relaxed);
  s.avg_block_us = n != 0 ? g.blocks_us_sum.load(std::memory_order_relaxed) / n : 0;
  return s;
}

Js8Stats js8_stats() {
  Js8Stats copy = g.js8_stats;
  copy.attached = g.js8 != nullptr;
  copy.active = g.active.load(std::memory_order_acquire) && is_js8(g.mode);
  return copy;
}

size_t js8_raw(Js8Raw* out, size_t capacity) {
  if (out == nullptr) return 0;
  const size_t count = std::min<size_t>(g.js8_raw_count.load(std::memory_order_acquire), capacity);
  for (size_t i = 0; i < count; ++i) out[i] = g.js8_raw[i];
  return count;
}

}  // namespace orcsdr::ft8_runtime

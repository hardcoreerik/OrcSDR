#include "dv_voice_audio.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

extern "C" {
#include "orcsdr_vocoder.h"
}

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#include <esp_timer.h>
#else
#include <chrono>
#endif

namespace orcsdr::dv_voice {
namespace {
constexpr size_t kFrameSamples8k = 160;
constexpr size_t kUp = 6;                       // 8 kHz -> 48 kHz
constexpr size_t kTapsPerPhase = 32;
constexpr size_t kTaps = kUp * kTapsPerPhase;   // 192
constexpr size_t kFramesPerGroup = 18;
constexpr size_t kLatencyQueue = 8;

constexpr float kAgcTargetRms = 8500.0f;       // ~-11.7 dBFS RMS at 1.0x trim (loud, clear Tab5 speaker speech)
constexpr float kAgcNoiseFloorRms = 55.0f;     // hold gain on dead-air/codec-floor frames (never pump silence)
constexpr float kAgcMinGain = 1.0f;
constexpr float kAgcMaxGain = 32.0f;           // brings 207..367 raw RMS handhelds cleanly to target
constexpr float kAgcInitGain = 18.0f;          // fast loudness even on short ~1s calls
constexpr float kAgcPeakBudget = 52000.0f;     // pre-limiter peak budget (smoothly soft-limited below 30500 at 48 kHz)
constexpr float kAgcAttack = 0.65f;            // fast downward attack (20 ms/frame)
constexpr float kAgcRelease = 0.24f;           // smooth upward release (~60-80 ms)
constexpr float kLimitKnee = 23000.0f;         // linear below -3.1 dBFS
constexpr float kLimitCeil = 30500.0f;         // asymptotic ceiling -0.6 dBFS at 48 kHz -> mathematically 0 hard clips

inline float soft_limit(float x) {
  const float ax = std::fabs(x);
  if (ax <= kLimitKnee) return x;
  const float over = ax - kLimitKnee;
  const float head = kLimitCeil - kLimitKnee;
  const float y = kLimitKnee + (head * over) / (head + over);
  return x < 0.0f ? -y : y;
}

float* g_taps = nullptr;   // 768 B, allocated once in PSRAM: the Tab5 internal RAM boot pool has no room for statics
void* alloc_psram(size_t bytes);
void build_taps() {
  if (g_taps) return;
  g_taps = static_cast<float*>(alloc_psram(sizeof(float) * kTaps));
  if (!g_taps) return;
  // Hann-windowed sinc, cutoff 3.9 kHz of the 48 kHz output rate (passes telephone speech, rejects the 4-12 kHz images).
  const double pi = 3.14159265358979323846, fc = 3900.0 / 48000.0;
  double sum = 0;
  double tmp[kTaps];
  for (size_t n = 0; n < kTaps; ++n) {
    const double x = static_cast<double>(n) - (static_cast<double>(kTaps) - 1.0) / 2.0;
    const double s = std::fabs(x) < 1e-9 ? 2.0 * fc : std::sin(2.0 * pi * fc * x) / (pi * x);
    const double w = 0.5 - 0.5 * std::cos(2.0 * pi * static_cast<double>(n) / (static_cast<double>(kTaps) - 1.0));
    tmp[n] = s * w;
    sum += tmp[n];
  }
  for (size_t n = 0; n < kTaps; ++n) g_taps[n] = static_cast<float>(tmp[n] * static_cast<double>(kUp) / sum);
}

void* alloc_psram(size_t bytes) {
#if defined(ESP_PLATFORM)
  return heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  return std::calloc(1, bytes);
#endif
}
void free_psram(void* p) {
#if defined(ESP_PLATFORM)
  heap_caps_free(p);
#else
  std::free(p);
#endif
}
uint32_t micros() {
#if defined(ESP_PLATFORM)
  return static_cast<uint32_t>(esp_timer_get_time());
#else
  return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}
}  // namespace

const char* listen_name(Listen l) {
  switch (l) {
    case Listen::automatic: return "AUTO";
    case Listen::ts1: return "TS1";
    case Listen::ts2: return "TS2";
    case Listen::mute: return "MUTE";
  }
  return "?";
}
const char* phase_name(Phase p) {
  switch (p) {
    case Phase::listening: return "LISTENING";
    case Phase::acquiring: return "ACQUIRING VOICE";
    case Phase::buffering: return "BUFFERING";
    case Phase::decoding: return "DECODING SPEECH";
    case Phase::silence_frame: return "SILENCE FRAME";
    case Phase::degraded: return "DEGRADED AUDIO";
    case Phase::call_ended: return "CALL ENDED";
    case Phase::protected_voice: return "PROTECTED VOICE";
    case Phase::privacy_unknown: return "PRIVACY UNKNOWN";
    case Phase::muted: return "AUDIO MUTED";
    case Phase::unavailable: return "AUDIO UNAVAILABLE";
  }
  return "?";
}

struct Engine::Slot {
  orc_vocoder codec;
  float hist[kTapsPerPhase - 1];
  float hp_z1, hp_z2;
  float eq_z1, eq_z2;
  float agc_gain;
  bool agc_fresh;
  uint32_t serial;
  bool live;
  struct Lat { uint64_t pos; uint32_t ms; } lat[kLatencyQueue];
  uint8_t lat_r, lat_w;
};

bool Engine::begin(const Config& cfg) {
  end();
  build_taps();
  if (!g_taps) return false;
  cfg_ = cfg;
  ring_cap_ = static_cast<size_t>(cfg.ring_ms) * kOutRate / 1000u;
  slots_ = static_cast<Slot*>(alloc_psram(sizeof(Slot) * 3));
  ring_ = static_cast<int16_t*>(alloc_psram(ring_cap_ * sizeof(int16_t)));
  if (!slots_ || !ring_) {
    end();
    return false;
  }
  for (int i = 0; i < 3; ++i) {
    orc_vocoder_reset(&slots_[i].codec);
    slots_[i].hp_z1 = slots_[i].hp_z2 = 0.0f;
    slots_[i].eq_z1 = slots_[i].eq_z2 = 0.0f;
    slots_[i].agc_gain = kAgcInitGain;
    slots_[i].agc_fresh = true;
  }
  stats_ = {};
  stats_.agc_gain_x100 = 100;
  synth_total_us_ = 0;
  std::memset(ber_win_, 0, sizeof(ber_win_));
  ber_win_head_ = ber_win_count_ = 0;
  pending_ber_errs_ = pending_ber_bits_ = 0;
  rd_ = wr_ = 0;
  playing_ = false;
  voiced_slot_ = 0;
  return true;
}
void Engine::end() {
  if (ring_) free_psram(ring_);
  if (slots_) free_psram(slots_);
  ring_ = nullptr;
  slots_ = nullptr;
  ring_cap_ = 0;
}

void Engine::set_enabled(bool on) {
  enabled_ = on;
  if (!on) reset_stream();
}
void Engine::set_listen(Listen l) {
  if (l == listen_) return;
  listen_ = l;
  // A new selection never inherits audio from the previous one.
  drop_playout();
  voiced_slot_ = 0;
}
void Engine::set_muted(bool m) {
  muted_ = m;
  if (m) drop_playout();
}

bool Engine::selected(uint8_t slot) const {
  if (!enabled_ || muted_ || listen_ == Listen::mute) return false;
  switch (listen_) {
    case Listen::ts1: return slot == 1;
    case Listen::ts2: return slot == 2;
    default: return voiced_slot_ == 0 || voiced_slot_ == slot;
  }
}

void Engine::drop_playout() {
#if ORCSDR_NXDN_BENCH_VOICE
  pending_.nxdn_words = 0;
#endif
  pending_active_ = false;       // a group being synthesized belongs to the audio just dropped
  rd_ = wr_;
  playing_ = false;
  latency_pending_ = false;
  if (slots_) for (int i = 0; i < 3; ++i) slots_[i].lat_r = slots_[i].lat_w = 0;
}
void Engine::reset_stream() {
  drop_playout();
  voiced_slot_ = 0;
  voiced_serial_ = 0;
  for (auto& p : privacy_) p = 0;
  if (slots_) for (int i = 0; i < 3; ++i) {
    orc_vocoder_reset(&slots_[i].codec);
    slots_[i].live = false;
    slots_[i].hp_z1 = slots_[i].hp_z2 = 0.0f;
    slots_[i].eq_z1 = slots_[i].eq_z2 = 0.0f;
    slots_[i].agc_gain = kAgcInitGain;
    slots_[i].agc_fresh = true;
    std::memset(slots_[i].hist, 0, sizeof(slots_[i].hist));
  }
  stats_.agc_gain_x100 = 100;
  std::memset(ber_win_, 0, sizeof(ber_win_));
  ber_win_head_ = ber_win_count_ = 0;
  pending_ber_errs_ = pending_ber_bits_ = 0;
  stats_.ber_valid = false;
  stats_.ber_tenths_pct = 0;
  stats_.ber_updated_ms = 0;
}
size_t Engine::buffered_samples() const { return static_cast<size_t>(wr_ - rd_); }

void Engine::push_frame(uint8_t slot, const int16_t pcm[160], bool silent, bool freeze_agc) {
  Slot& s = slots_[slot];
#if ORCSDR_NXDN_BENCH_VOICE
  if (!pending_.nxdn_words)    // the SD speech recorder labels its files as DMR
#endif
  if (speech_sink_ && slot >= 1 && slot <= 2) speech_sink_(slot, s.serial, src_, dst_, pcm, silent, pending_now_ms_, speech_user_);
  if (ring_cap_ - static_cast<size_t>(wr_ - rd_) < kFrameSamples8k * kUp) { ++stats_.overruns; return; }
  float buf[kTapsPerPhase - 1 + kFrameSamples8k];
  std::memcpy(buf, s.hist, sizeof(s.hist));
  const bool use_agc = agc_ && slot >= 1 && slot <= 2;
  if (!use_agc) {
    for (size_t i = 0; i < kFrameSamples8k; ++i) buf[kTapsPerPhase - 1 + i] = silent ? 0.0f : static_cast<float>(pcm[i]) * gain_;
  } else if (silent) {
    for (size_t i = 0; i < kFrameSamples8k; ++i) buf[kTapsPerPhase - 1 + i] = 0.0f;
  } else {
    // 8 kHz voice shaping before AGC: 250 Hz 2nd-order Butterworth HPF + 2000 Hz +2.5 dB Q=1.0 peaking EQ.
    // Keeps low-frequency rumble from driving AGC and restores clarity on the 8 kHz AMBE+2 bandwidth.
    constexpr float kHpB0 = 0.870330784f, kHpB1 = -1.740661568f, kHpB2 = 0.870330784f;
    constexpr float kHpA1 = -1.723776197f, kHpA2 = 0.757546958f;
    constexpr float kEqB0 = 1.100775029f, kEqB1 = 0.0f, kEqB2 = 0.294915747f;
    constexpr float kEqA1 = 0.0f, kEqA2 = 0.395690776f;
    float shaped[kFrameSamples8k];
    float sq = 0.0f, peak = 0.0f;
    for (size_t i = 0; i < kFrameSamples8k; ++i) {
      const float x0 = static_cast<float>(pcm[i]);
      const float y_hp = kHpB0 * x0 + s.hp_z1;
      s.hp_z1 = kHpB1 * x0 - kHpA1 * y_hp + s.hp_z2;
      s.hp_z2 = kHpB2 * x0 - kHpA2 * y_hp;
      const float y_eq = kEqB0 * y_hp + s.eq_z1;
      s.eq_z1 = kEqB1 * y_hp - kEqA1 * y_eq + s.eq_z2;
      s.eq_z2 = kEqB2 * y_hp - kEqA2 * y_eq;
      shaped[i] = y_eq;
      sq += y_eq * y_eq;
      const float ax = std::fabs(y_eq);
      if (ax > peak) peak = ax;
    }
    const float frame_rms = std::sqrt(sq / static_cast<float>(kFrameSamples8k));
    float prev_g = s.agc_gain;
    float next_g = prev_g;
    if (!freeze_agc && frame_rms >= kAgcNoiseFloorRms) {
      const float g_rms = kAgcTargetRms / frame_rms;
      const float g_pk = peak > 1.0f ? (kAgcPeakBudget / peak) : kAgcMaxGain;
      float desired = g_rms < g_pk ? g_rms : g_pk;
      if (desired < kAgcMinGain) desired = kAgcMinGain;
      if (desired > kAgcMaxGain) desired = kAgcMaxGain;
      if (s.agc_fresh) {
        next_g = desired < kAgcInitGain ? desired : kAgcInitGain;
        prev_g = next_g;
        s.agc_fresh = false;
      } else {
        const float alpha = desired < prev_g ? kAgcAttack : kAgcRelease;
        next_g = prev_g + alpha * (desired - prev_g);
        if (peak > 1.0f && next_g * peak > kAgcPeakBudget) {
          const float cap = kAgcPeakBudget / peak;
          next_g = cap < kAgcMinGain ? kAgcMinGain : cap;
        }
      }
    }
    const float dg = (next_g - prev_g) / static_cast<float>(kFrameSamples8k);
    for (size_t i = 0; i < kFrameSamples8k; ++i) {
      const float g = (prev_g + dg * static_cast<float>(i)) * gain_;
      buf[kTapsPerPhase - 1 + i] = shaped[i] * g;
    }
    s.agc_gain = next_g;
    stats_.agc_gain_x100 = static_cast<uint32_t>(next_g * 100.0f + 0.5f);
  }
  for (size_t i = 0; i < kFrameSamples8k; ++i) {
    const float* x = buf + kTapsPerPhase - 1 + i;
    for (size_t p = 0; p < kUp; ++p) {
      float acc = 0.0f;
      for (size_t k = 0; k < kTapsPerPhase; ++k) acc += g_taps[p + kUp * k] * x[-static_cast<ptrdiff_t>(k)];
      if (use_agc) acc = soft_limit(acc);
      int32_t v = static_cast<int32_t>(acc >= 0.0f ? acc + 0.5f : acc - 0.5f);
      if (v > 32767) { v = 32767; ++stats_.clipped_samples; }
      if (v < -32768) { v = -32768; ++stats_.clipped_samples; }
      ring_[static_cast<size_t>(wr_ % ring_cap_)] = static_cast<int16_t>(v);
      ++wr_;
    }
  }
  std::memcpy(s.hist, buf + kFrameSamples8k, sizeof(s.hist));
  stats_.samples_in += kFrameSamples8k * kUp;
}

void Engine::emit_silence(uint8_t slot, size_t frames8k) {
  static const int16_t zeros[kFrameSamples8k] = {0};
  for (size_t i = 0; i < frames8k; ++i) push_frame(slot, zeros, true);
  stats_.frames_concealed += frames8k;
}

bool Engine::inject_test_pcm(const int16_t* pcm8k, size_t n, uint32_t now_ms) {
  if (!running() || !pcm8k || n == 0 || n % kFrameSamples8k) return false;
  if (wr_ == rd_) { first_group_ms_ = now_ms; playing_ = false; }
  for (size_t i = 0; i < n; i += kFrameSamples8k) push_frame(0, pcm8k + i, false);
  stats_.test_samples += n;
  return true;
}

void Engine::begin_group(const dv_radio::VoiceMsg& m, uint32_t now_ms) {
  Slot& s = slots_[m.slot];
  const uint32_t t0 = micros();
  pending_now_ms_ = now_ms;
  pending_first_sample_ = wr_;
  if (m.new_call || !s.live || s.serial != m.call_serial) {
    orc_vocoder_reset(&s.codec);
    std::memset(s.hist, 0, sizeof(s.hist));
    s.hp_z1 = s.hp_z2 = 0.0f;
    s.eq_z1 = s.eq_z2 = 0.0f;
    s.agc_gain = kAgcInitGain;
    s.agc_fresh = true;
    s.live = true;
    s.serial = m.call_serial;
    ++stats_.calls;
  } else if (m.lost_superframes) {
    // Whole superframes are missing: the predictor state is stale. Fill with silence, never with repeated speech.
    orc_vocoder_reset(&s.codec);
    std::memset(s.hist, 0, sizeof(s.hist));
    s.hp_z1 = s.hp_z2 = 0.0f;
    s.eq_z1 = s.eq_z2 = 0.0f;
    emit_silence(m.slot, static_cast<size_t>(m.lost_superframes) * kFramesPerGroup);
    stats_.lost_superframes += m.lost_superframes;
  }
  pending_ = m;
  pending_active_ = true;
  pending_next_ = 0;
  pending_sq_ = 0;
  pending_peak_ = 0;
  pending_samples_ = 0;
  pending_bad_ = false;
  pending_silent_only_ = true;
  pending_ber_errs_ = 0;
  pending_ber_bits_ = 0;
  pending_us_ = micros() - t0;
  pending_now_ms_ = now_ms;
}

size_t Engine::service(uint32_t now_ms, size_t max_frames) {
  if (!pending_active_ || !running()) return 0;
  const uint32_t t0 = micros();
  const dv_radio::VoiceMsg& m = pending_;
  Slot& s = slots_[m.slot];
  size_t done = 0;
  size_t words = kFramesPerGroup;
#if ORCSDR_NXDN_BENCH_VOICE
  if (m.nxdn_words) words = m.nxdn_words;
#endif
  while (done < max_frames && pending_next_ < words) {
    const size_t b = pending_next_ / 3, f = pending_next_ % 3;
    const uint8_t* wire = m.payload + b * 27 + f * 9;
    int16_t pcm[kFrameSamples8k];
    orc_vocoder_result r;
    const uint8_t* c0s = m.has_c0_soft ? (m.c0_soft + pending_next_ * 12u) : nullptr;
    const int ok = orc_vocoder_dmr_soft(&s.codec, wire, c0s, ORC_PRIVACY_CLEAR, pcm, &r);
    ++stats_.frames;
    const bool error = !ok || std::strchr(r.flags, 'E') != nullptr;
    const bool silence = !error && (std::strchr(r.flags, 'S') != nullptr || std::strchr(r.flags, 'T') != nullptr);
    if (tap_) tap_(m.slot, m.call_serial, wire, pcm, r.corrected, r.total, r.flags, tap_user_);
    stats_.corrected_bits += static_cast<uint64_t>(r.corrected);
    stats_.total_corrected_bits += static_cast<uint64_t>(r.total);
    if (ok) {
      if (!error) {
        const uint16_t e = static_cast<uint16_t>(r.total < 0 ? 0 : (r.total > 47 ? 47 : r.total));
        pending_ber_errs_ = static_cast<uint16_t>(pending_ber_errs_ + e);
        pending_ber_bits_ = static_cast<uint16_t>(pending_ber_bits_ + 47u);
      } else {
        // C0 failed (>3 errors): C1 demodulation key is invalid, so only C0's 24 bits contribute.
        const uint16_t e = static_cast<uint16_t>((r.corrected >= 4 && r.corrected <= 24) ? r.corrected : 4);
        pending_ber_errs_ = static_cast<uint16_t>(pending_ber_errs_ + e);
        pending_ber_bits_ = static_cast<uint16_t>(pending_ber_bits_ + 24u);
      }
    }
    if (error) {
      ++stats_.frames_error;
      ++stats_.frames_concealed;
      pending_bad_ = true;
      const bool concealed_repeat = ok && std::strchr(r.flags, 'R') != nullptr;
      push_frame(m.slot, pcm, !concealed_repeat, true);   // 1-2 bad frames repeat attenuated speech (freeze AGC); 3+ emit silence and reset
    } else if (silence) {
      ++stats_.frames_silence;
      push_frame(m.slot, pcm, true);
    } else {
      ++stats_.frames_speech;
      pending_silent_only_ = false;
      if (r.total >= 8) pending_bad_ = true;
      push_frame(m.slot, pcm, false);
      for (size_t i = 0; i < kFrameSamples8k; ++i) {
        const int32_t a = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (a > pending_peak_) pending_peak_ = a;
        pending_sq_ += static_cast<int64_t>(pcm[i]) * pcm[i];
      }
      pending_samples_ += kFrameSamples8k;
    }
    ++pending_next_;
    ++done;
  }
  pending_us_ += micros() - t0;
  if (pending_next_ >= words) {
    (void)now_ms;
    finish_group();
  }
  return done;
}

void Engine::finish_group() {
  const dv_radio::VoiceMsg& m = pending_;
  ++stats_.groups;
  stats_.peak_last = pending_peak_;
  stats_.rms_last = pending_samples_ ? static_cast<int32_t>(std::sqrt(static_cast<double>(pending_sq_) / static_cast<double>(pending_samples_))) : 0;
  if (pending_bad_) last_degraded_ms_ = pending_now_ms_;
  if (pending_silent_only_) last_silence_ms_ = pending_now_ms_;
  stats_.synth_us_last = pending_us_;   // CPU time spent on this group (the slices added up), not wall time
  if (pending_us_ > stats_.synth_us_max) stats_.synth_us_max = pending_us_;
  synth_total_us_ += pending_us_;
  stats_.synth_us_avg = static_cast<uint32_t>(synth_total_us_ / stats_.groups);
  ber_win_[ber_win_head_] = {pending_ber_errs_, pending_ber_bits_};
  ber_win_head_ = static_cast<uint8_t>((ber_win_head_ + 1u) & 3u);
  if (ber_win_count_ < 4u) ++ber_win_count_;
  uint32_t sum_e = 0, sum_b = 0;
  for (uint8_t i = 0; i < ber_win_count_; ++i) {
    sum_e += ber_win_[i].errs;
    sum_b += ber_win_[i].bits;
  }
  if (sum_b > 0u) {
    stats_.ber_valid = true;
    const uint32_t t = static_cast<uint32_t>((static_cast<uint64_t>(sum_e) * 1000ull + sum_b / 2u) / sum_b);
    stats_.ber_tenths_pct = t > 1000u ? 1000u : t;
    stats_.ber_updated_ms = pending_now_ms_;
  }
  // Latency bookkeeping: when the read position reaches this group's first sample we log now - arrival.
  Slot& v = slots_[m.slot];
  const uint8_t next = static_cast<uint8_t>((v.lat_w + 1) % kLatencyQueue);
  if (next != v.lat_r) { v.lat[v.lat_w] = {pending_first_sample_, pending_now_ms_}; v.lat_w = next; }
  pending_active_ = false;
}

void Engine::handle(const dv_radio::VoiceMsg& m, uint32_t now_ms, bool defer) {
  if (!running()) return;
#if ORCSDR_NXDN_BENCH_VOICE
  if (m.nxdn_words && ((m.nxdn_words != 4 && m.nxdn_words != 16) || listen_ != Listen::automatic)) return;
#endif
  if (pending_active_ && m.kind != dv_radio::VoiceKind::flush) (void)service(now_ms, kFramesPerGroup);   // finish the previous group first, in order
  using K = dv_radio::VoiceKind;
  switch (m.kind) {
    case K::flush:
      ++stats_.flushes;
      reset_stream();
      return;
    case K::call_ended:
      if (m.slot >= 1 && m.slot <= 2) {
        if (m.slot == voiced_slot_) { voiced_slot_ = 0; last_end_ms_ = now_ms; }
        if (privacy_[m.slot] == 1) privacy_[m.slot] = 0;
        slots_[m.slot].live = false;
      }
      return;
    case K::protected_voice:
      if (m.slot >= 1 && m.slot <= 2) privacy_[m.slot] = 2;
      last_protected_ms_ = now_ms;
      if (m.slot == voiced_slot_) { voiced_slot_ = 0; slots_[m.slot].live = false; }
      return;
    case K::unqualified:
      if (m.slot >= 1 && m.slot <= 2) privacy_[m.slot] = 0;
      last_unqualified_ms_ = now_ms;
      if (m.slot == voiced_slot_) { voiced_slot_ = 0; slots_[m.slot].live = false; }
      return;
    case K::group:
      break;
  }
  if (m.slot < 1 || m.slot > 2) return;
  privacy_[m.slot] = 1;
  if (!selected(m.slot)) { ++stats_.groups_dropped_not_selected; return; }
  if (voiced_slot_ != m.slot) {
    voiced_slot_ = m.slot;
    voiced_serial_ = m.call_serial;
  }
  src_ = m.source_id; dst_ = m.destination_id; group_call_ = m.group_call; cc_ = m.colour_code;
  if (wr_ == rd_) { first_group_ms_ = now_ms; playing_ = false; }
  if (last_group_ms_ != 0 && !m.new_call && m.lost_superframes == 0 && now_ms - last_group_ms_ < 1500) {
    const uint32_t gap = now_ms - last_group_ms_;
    if (stats_.gap_min_ms == 0 || gap < stats_.gap_min_ms) stats_.gap_min_ms = gap;
    if (gap > stats_.gap_max_ms) stats_.gap_max_ms = gap;
  }
  last_group_ms_ = now_ms;
  begin_group(m, now_ms);
  if (!defer) (void)service(now_ms, kFramesPerGroup);
}

void Engine::handle_pcm8k(const int16_t pcm[160], uint32_t call, uint32_t src, uint32_t dst, bool group, uint32_t now_ms) {
  if (!running() || !pcm || !enabled_ || muted_ || listen_ == Listen::mute) return;
  constexpr uint8_t kSlot = 1;
  Slot& s = slots_[kSlot];
  if (!s.live || s.serial != call) {                          // a new call: no filter or AGC state bridges two calls
    std::memset(s.hist, 0, sizeof(s.hist));
    s.hp_z1 = s.hp_z2 = 0.0f;
    s.eq_z1 = s.eq_z2 = 0.0f;
    s.agc_gain = kAgcInitGain;
    s.agc_fresh = true;
    s.live = true;
    s.serial = call;
    ++stats_.calls;
  }
  privacy_[kSlot] = 1;
  if (voiced_slot_ != kSlot) { voiced_slot_ = kSlot; voiced_serial_ = call; }
  src_ = src; dst_ = dst; group_call_ = group; cc_ = 0;
  if (wr_ == rd_) { first_group_ms_ = now_ms; playing_ = false; }
  last_group_ms_ = now_ms;
  pending_now_ms_ = now_ms;
  push_frame(kSlot, pcm, false);
  ++stats_.frames; ++stats_.frames_speech;
  int64_t sq = 0; int32_t peak = 0;
  for (size_t i = 0; i < kFrameSamples8k; ++i) { const int32_t v = pcm[i]; sq += static_cast<int64_t>(v) * v; const int32_t a = v < 0 ? -v : v; if (a > peak) peak = a; }
  stats_.peak_last = peak;
  stats_.rms_last = static_cast<int32_t>(std::sqrt(static_cast<double>(sq) / static_cast<double>(kFrameSamples8k)));
}

void Engine::note_protected_stream(uint32_t now_ms) {
  if (!running()) return;
  privacy_[1] = 2;
  last_protected_ms_ = now_ms;
  if (voiced_slot_ == 1) { voiced_slot_ = 0; slots_[1].live = false; }
}

void Engine::end_pcm8k_call(uint32_t now_ms) {
  if (!running()) return;
  if (voiced_slot_ == 1) { voiced_slot_ = 0; last_end_ms_ = now_ms; }
  if (privacy_[1] == 1) privacy_[1] = 0;
  slots_[1].live = false;
}

size_t Engine::pull(int16_t* out, size_t n, uint32_t now_ms) {
  if (!running() || !out || n == 0) return 0;
  if (voiced_slot_ && now_ms - last_group_ms_ > 2500u) { voiced_slot_ = 0; last_end_ms_ = now_ms; }   // no end notice arrived
  if (!playing_) {
    if (wr_ == rd_) return 0;
    if (now_ms - first_group_ms_ < cfg_.target_buffer_ms) return 0;
    playing_ = true;
  }
  size_t avail = static_cast<size_t>(wr_ - rd_);
  if (avail == 0) {
    if (voiced_slot_ != 0) ++stats_.underruns;     // dry in the middle of a call: rebuffer before resuming
    playing_ = false;
    return 0;
  }
  const size_t take = n < avail ? n : avail;
  for (size_t i = 0; i < take; ++i) out[i] = ring_[static_cast<size_t>((rd_ + i) % ring_cap_)];
  rd_ += take;
  stats_.samples_out += take;
  for (int sl = 1; sl <= 2; ++sl) {
    Slot& v = slots_[sl];
    while (v.lat_r != v.lat_w && v.lat[v.lat_r].pos < rd_) {
      stats_.latency_ms_last = now_ms - v.lat[v.lat_r].ms;
      v.lat_r = static_cast<uint8_t>((v.lat_r + 1) % kLatencyQueue);
    }
  }
  const uint32_t ms = static_cast<uint32_t>((wr_ - rd_) * 1000u / kOutRate);
  if (ms > stats_.buffered_peak_ms) stats_.buffered_peak_ms = ms;
  return take;
}

Snapshot Engine::snapshot(uint32_t now_ms) const {
  Snapshot s;
  s.listen = listen_;
  s.enabled = enabled_;
  s.muted = muted_;
  s.playing = playing_;
  s.active_slot = voiced_slot_;
  for (int i = 0; i < 3; ++i) s.privacy[i] = privacy_[i];
  s.source_id = src_; s.destination_id = dst_; s.group_call = group_call_; s.colour_code = cc_;
  s.stats = stats_;
  s.stats.buffered_ms = static_cast<uint32_t>((wr_ - rd_) * 1000u / kOutRate);
  s.stats.target_buffer_ms = cfg_.target_buffer_ms;
  auto recent = [&](uint32_t t, uint32_t hold) { return t != 0 && now_ms - t < hold; };
  if (!running()) s.phase = Phase::unavailable;
  else if (!enabled_ || muted_ || listen_ == Listen::mute) s.phase = Phase::muted;
  else if (recent(last_protected_ms_, 2500)) s.phase = Phase::protected_voice;
  else if (voiced_slot_ != 0) {
    if (!playing_) s.phase = Phase::buffering;
    else if (recent(last_degraded_ms_, cfg_.degraded_hold_ms)) s.phase = Phase::degraded;
    else if (recent(last_silence_ms_, 1000)) s.phase = Phase::silence_frame;
    else s.phase = Phase::decoding;
  } else if (wr_ != rd_) s.phase = Phase::decoding;   // tail of a finished call still draining
  else if (recent(last_end_ms_, cfg_.call_end_hold_ms)) s.phase = Phase::call_ended;
  else if (recent(last_unqualified_ms_, 2500)) s.phase = Phase::privacy_unknown;
  else s.phase = Phase::listening;
  return s;
}

}  // namespace orcsdr::dv_voice

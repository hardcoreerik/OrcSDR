// Glue between the DSP task and dsp/fm_fast.hpp (broadcast FM at 2.4 MS/s).
// Included by main.cpp just ahead of demodulate_fm(); returns false when the
// per-sample chain there must run instead (other rates, other filter widths,
// or RTL_DSP FM FAST 0).

static EXT_RAM_BSS_ATTR float fm_fast_i[orcsdr::fm_fast::kMaxIqOut];
static EXT_RAM_BSS_ATTR float fm_fast_q[orcsdr::fm_fast::kMaxIqOut];
static EXT_RAM_BSS_ATTR float fm_fast_mpx[orcsdr::fm_fast::kMaxIqOut];
static EXT_RAM_BSS_ATTR float fm_fast_audio[orcsdr::fm_fast::kMaxIqOut / 5 + 2];
static EXT_RAM_BSS_ATTR float fm_fast_diff[orcsdr::fm_fast::kStereoBurst / 5 + 2];

__attribute__((noinline)) bool demodulate_fm_fast(const uint8_t* iq, size_t bytes, float audio_scale,
                                                  uint32_t sample_rate_sps) {
  using namespace orcsdr::fm_fast;
  if (sample_rate_sps == ESP_RTL_SDR_RATE_2400K)
    orcsdr::hd_detect::feed(iq, bytes, rtl_requested_frequency_hz.load(std::memory_order_relaxed));
  const uint32_t width = rtl_clamp_filter_hz(RtlBand::fm, rtl_filter_bandwidth_hz.load(std::memory_order_relaxed));
  if (!enabled.load(std::memory_order_relaxed) || sample_rate_sps != ESP_RTL_SDR_RATE_2400K ||
      width < 200000 || width > 300000 || g_sstv_if_hz.load(std::memory_order_relaxed) != 0 ||
      bytes > (kMaxIqOut - 1) * kDecim * 2 || (bytes & 3) || (reinterpret_cast<uintptr_t>(iq) & 3))
    return false;

  const uint32_t audio_rate_hz = orcsdr::rtl_rate_plan::audio_rate(sample_rate_sps);
  const Coefficients c{
      orcsdr::rtl_rate_plan::rescale_one_pole(kWbfmAudioLpfK, audio_rate_hz),
      orcsdr::rtl_rate_plan::rescale_one_pole(kWbfmDeemphK, audio_rate_hz),
      kPilotTwoRCos, kPilotR2, kSubTwoRCos, kSubR2, kStereoEnvK, kStereoLockOn, kStereoLockOff};

  uint32_t clipped_pairs = 0;
  const size_t n = fm_fast_state.front.run(iq, bytes, fm_fast_i, fm_fast_q, clipped_pairs);
  const size_t m = fm_fast_state.demod.discriminate(fm_fast_i, fm_fast_q, n, fm_fast_mpx);

  orcsdr::rds_capture::Tap capture;
  if (orcsdr::rds_capture::tap_begin(&capture)) {
    for (size_t k = 0; k < m && capture.write < capture.capacity; ++k)
      capture.data[capture.write++] =
          static_cast<int16_t>(constrain(fm_fast_mpx[k] * kRdsMpxToInt16, -32767.0f, 32767.0f));
    orcsdr::rds_capture::tap_end(capture, kRdsCaptureHooks);
  }

  size_t first = 0;
  const size_t pairs = fm_fast_state.demod.stereo(fm_fast_mpx, m, c, fm_fast_diff, first);
  const size_t count = fm_fast_state.demod.audio(fm_fast_mpx, m, c, fm_fast_audio);
  const bool locked = fm_fast_state.demod.stereo_locked;
  rtl_audio.stereo_locked = locked;
  rtl_audio.pilot_env = fm_fast_state.demod.pilot_env;

  int16_t* audio = rtl_audio_buffers[rtl_audio.buffer];
  int16_t peak = rtl_audio.peak;
  uint64_t square_sum = rtl_audio.square_sum;
  float block_mono = 0.0f, burst_l = 0.0f, burst_r = 0.0f;
  {
    const float boost = g_stream_band == RtlBand::shortwave &&
                                rtl_shortwave_audio_boost.load(std::memory_order_relaxed) ? 4.0f : 1.0f;
    Shaper shaper{rtl_audio.agc_gain, rtl_audio.agc_level, rtl_audio.last_out, rtl_audio.fade_in};
    shaper.run(fm_fast_audio, count, audio_scale * boost, audio);
    rtl_audio.agc_gain = shaper.gain;
    rtl_audio.agc_level = shaper.level;
    rtl_audio.last_out = shaper.last_out;
    rtl_audio.fade_in = shaper.fade_in;
  }
  for (size_t k = 0; k < count; ++k) {
    const float mono = fm_fast_audio[k];
    const int16_t sample = audio[k];
    const int16_t magnitude = sample < 0 ? -sample : sample;
    if (magnitude > peak) peak = magnitude;
    square_sum += static_cast<uint32_t>(sample * sample);
    if (fabsf(mono) > block_mono) block_mono = fabsf(mono);
    if (k >= first && k < first + pairs) {
      // Metered before AGC and the soft limiter, as the per-sample chain does.
      const float diff = locked ? fm_fast_diff[k - first] : 0.0f;
      if (fabsf(mono + diff) > burst_l) burst_l = fabsf(mono + diff);
      if (fabsf(mono - diff) > burst_r) burst_r = fabsf(mono - diff);
    }
  }
  rtl_audio.peak = peak;
  rtl_audio.square_sum = square_sum;
  rtl_audio.samples += count;

#if ORCSDR_DSP_STAGE_TIMING
  const uint32_t rds_start = esp_cpu_get_cycle_count();
#endif
  if (m) rds_process_mpx_block(fm_fast_mpx, nullptr, m, false);
#if ORCSDR_DSP_STAGE_TIMING
  orcsdr::dsp::stats::add(orcsdr::dsp::stats::Stage::rds,
                          (esp_cpu_get_cycle_count() - rds_start) / CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
#endif
  rtl_block_clip.note(clipped_pairs);

  constexpr float kFullScaleInv = 1.0f / 32768.0f;
  rtl_stereo_locked.store(locked, std::memory_order_relaxed);
  rtl_pilot_env.store(rtl_audio.pilot_env, std::memory_order_relaxed);
  if (pairs) {
    // Unlocked meters show mono, which the whole block can give. Locked ones
    // take their peak from the burst: the L-R part dominates and is steady.
    const float held_l = fm_fast_state.left.push(burst_l), held_r = fm_fast_state.right.push(burst_r);
    const float meter_peak_l = (locked ? held_l : block_mono) * audio_scale;
    const float meter_peak_r = (locked ? held_r : block_mono) * audio_scale;
    rtl_audio_left_dbfs.store(20.0f * log10f(meter_peak_l * kFullScaleInv + 1.0e-6f), std::memory_order_relaxed);
    rtl_audio_right_dbfs.store(20.0f * log10f(meter_peak_r * kFullScaleInv + 1.0e-6f), std::memory_order_relaxed);
  }
  rds_publish_state();
  queue_demod_audio(audio, count, sample_rate_sps);
  return true;
}

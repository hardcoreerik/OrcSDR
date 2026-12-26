// Part of rf_visualizer_compact.cpp (inside its anonymous namespace): settings, presets, histories and the analysis
// observer. The rules are those of rf_visualizer.cpp, the 1280x720 version; keep the two in step. Nothing here draws.

uint8_t clamp_quality(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 2.0f)); }

Runtime runtime_copy() {
  portENTER_CRITICAL(&g_runtime_mux);
  const Runtime copy = g_runtime;
  portEXIT_CRITICAL(&g_runtime_mux);
  return copy;
}

float value(const char* id) {
  size_t index = 0;
  return find_control(id, &index) && index < kMaxControls ? g_persist->values[index] : 0;
}
int choice(const char* id, int maximum) { return std::clamp(static_cast<int>(value(id)), 0, maximum); }

int choice_count(const char* choices) {
  if (!choices || !choices[0]) return 0;
  int count = 1;
  for (const char* p = choices; *p; ++p) if (*p == '|') ++count;
  return count;
}

void message(const char* text, uint32_t duration = 1800) {
  strlcpy(g_message, text ? text : "", sizeof(g_message));
  g_message_until_ms = std::max<uint32_t>(1, millis() + duration);
}

void queue_action(ActionKind kind, uint32_t v = 0) {
  portENTER_CRITICAL(&g_action_mux);
  g_action = {kind, v};
  portEXIT_CRITICAL(&g_action_mux);
}

int selected_fft_size(View current) {
  if (current == View::doppler) {
    constexpr int sizes[] = {1024, 2048, 4096, 8192};
    const int i = choice("doppler.fft_size", 3);
    return sizes[g_effective_quality > 0 && i > 2 ? 2 : i];
  }
  if (current == View::audio_spectrogram) {
    constexpr int sizes[] = {256, 512, 1024, 2048};
    return sizes[choice("audiospec.fft_size", 3)];
  }
  constexpr int sizes[] = {256, 512, 1024, 2048, 4096};
  return sizes[current == View::spectrum ? choice("fft.size", 4) : 2];
}

uint16_t analysis_interval_ms() { return g_effective_quality == 0 ? 16 : g_effective_quality == 1 ? 33 : 100; }

void configure_analysis() {
  const Runtime runtime = runtime_copy();
  const View current = view();
  rf_analysis::Config config{};
  config.center_hz = runtime.center_hz;
  // The transform covers the whole sample rate. Label it so, and crop_frame() cuts out the span on show.
  config.span_hz = layout::full_span(runtime.span_hz, runtime.sample_rate_sps) ? runtime.span_hz : runtime.sample_rate_sps;
  config.sample_rate_sps = runtime.sample_rate_sps;
  config.audio_rate_sps = runtime.audio_rate_sps;
  config.measurement_bandwidth_hz = runtime.filter_bandwidth_hz;
  config.fft_size = static_cast<uint16_t>(current == View::audio_spectrogram ? 1024 : selected_fft_size(current));
  config.audio_fft_size = static_cast<uint16_t>(selected_fft_size(View::audio_spectrogram));
  config.interval_ms = analysis_interval_ms();
  // Doppler shares its core with DSP and audio: 20 Hz keeps a fluid trace without risking reception.
  if (current == View::doppler) config.interval_ms = std::max<uint16_t>(50, config.interval_ms);
  config.audio_spectrum = current == View::audio_spectrogram;
  config.audio_demod = runtime.audio_demod == AudioDemod::fm   ? rf_analysis::AudioDemod::fm
                       : runtime.audio_demod == AudioDemod::am ? rf_analysis::AudioDemod::am
                                                               : rf_analysis::AudioDemod::none;
  rf_analysis::set_config(config);
}

void set_value(size_t index, float next, bool persist = true) {
  size_t count = 0;
  const auto* list = controls(&count);
  if (index >= count || index >= kMaxControls) return;
  const auto& c = list[index];
  if (c.kind == ControlKind::action) return;
  next = std::clamp(next, c.minimum, c.maximum);
  if (c.kind != ControlKind::real) next = roundf(next);
  if (c.kind == ControlKind::choice) next = std::min(next, static_cast<float>(std::max(0, choice_count(c.choices) - 1)));
  if (strcmp(c.id, "display.floor_dbfs") == 0) next = std::min(next, value("display.ceiling_dbfs") - 20.0f);
  if (strcmp(c.id, "display.ceiling_dbfs") == 0) next = std::max(next, value("display.floor_dbfs") + 20.0f);
  if (strcmp(c.id, "audiospec.floor_dbfs") == 0) next = std::min(next, value("audiospec.ceiling_dbfs") - 20.0f);
  if (strcmp(c.id, "audiospec.ceiling_dbfs") == 0) next = std::max(next, value("audiospec.floor_dbfs") + 20.0f);
  g_persist->values[index] = next;
  ChannelState& channel = g_channels[g_selected_channel & 15];
  if (strcmp(c.id, "visual.quality") == 0) g_effective_quality = static_cast<uint8_t>(next);
  else if (strcmp(c.id, "channelizer.solo") == 0) g_channel_solo = next != 0;
  else if (strcmp(c.id, "channelizer.mute") == 0) channel.muted = next != 0;
  else if (strcmp(c.id, "channelizer.demod") == 0) {
    channel.demod = static_cast<uint8_t>(next);
    size_t bandwidth = 0;
    if (next == 4 && value("channelizer.bandwidth") < 5 && find_control("channelizer.bandwidth", &bandwidth))
      g_persist->values[bandwidth] = 5;
  } else if (strcmp(c.id, "channelizer.squelch_dbfs") == 0) channel.squelch = next;
  else if (strcmp(c.id, "channelizer.selected_offset_hz") == 0) channel.offset_hz = next;
  if (strcmp(c.id, "visual.freeze") == 0) persist = false;
  if (persist) g_persist_due_ms = std::max<uint32_t>(1, millis() + 2000);
  if (g_initialized) configure_analysis();
}

void set_by_id(const char* id, float next, bool persist = true) {
  size_t index = 0;
  if (find_control(id, &index)) set_value(index, next, persist);
}

uint32_t capabilities() {
  const Runtime runtime = runtime_copy();
  uint32_t result = runtime.source_available ? cap_iq | cap_carrier_frequency : 0;
  if (runtime.filtered_iq) result |= cap_filtered_iq;
  if (runtime.stereo_audio) result |= cap_stereo_audio;
  if (runtime.sd_writable) result |= cap_sd;
  if (g_effective_quality <= 2) result |= cap_channel_audio;
  return result;
}

bool available(const ControlDescriptor& c) {
  if (c.required_caps == cap_none || strcmp(c.id, "doppler.units") == 0) return true;
  return (capabilities() & c.required_caps) == c.required_caps;
}

// ---- histories (PSRAM; g_history_mutex guards them against the analysis task) ----

template <typename T>
T* psram(size_t count) {
  return static_cast<T*>(heap_caps_calloc(count, sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}
template <typename T>
void release(T*& pointer) {
  heap_caps_free(pointer);
  pointer = nullptr;
}

void free_view_buffers() {
  release(g_history);
  release(g_density);
  release(g_density_snapshot);
  release(g_doppler_snapshot);
  g_history_rows = g_history_head = g_history_count = 0;
  g_last_density_decay_ms = 0;
  g_density_decay_phase = 0;
}

size_t memory_budget() {
  const size_t free_psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  constexpr size_t mib = 1024u * 1024u;
  switch (clamp_quality(value("visual.quality"))) {
    case 0: return std::min<size_t>(8 * mib, free_psram * 35u / 100u);
    case 1: return std::min<size_t>(4 * mib, free_psram * 20u / 100u);
    default: return std::min<size_t>(2 * mib, free_psram * 10u / 100u);
  }
}

// The audio view scrolls its picture and needs no rows of its own here.
void allocate_view_buffers(View next) {
  if (!g_active.load(std::memory_order_acquire)) return;   // enter() allocates for the view it opens
  if (xSemaphoreTake(g_history_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return;
  const bool history_view = next == View::waterfall || next == View::spectrum3d || next == View::doppler;
  // Spectrum, averages and tiles keep an existing history, so stepping through them does not lose it.
  if (!history_view && next != View::spectrum && next != View::peak_average && next != View::channelizer) free_view_buffers();
  if (history_view) {
    if (!g_history) {
      free_view_buffers();
      g_history_rows = std::clamp<size_t>(memory_budget() / kBins, 64, 4096);
      g_history = psram<uint8_t>(g_history_rows * kBins);
      if (!g_history) g_history_rows = 0;
    }
    if (next == View::doppler && !g_doppler_snapshot) g_doppler_snapshot = psram<uint8_t>(kDopplerColumns * kBins);
  } else if (next == View::phosphor) {
    g_density = psram<uint8_t>(kDensityRows * kBins);
    g_density_snapshot = psram<uint8_t>(kDensityRows * kBins);
    if (!g_density || !g_density_snapshot) free_view_buffers();
  }
  xSemaphoreGive(g_history_mutex);
}

void clear_histories() {
  if (xSemaphoreTake(g_history_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    if (g_history) memset(g_history, 0, g_history_rows * kBins);
    if (g_density) memset(g_density, 0, kDensityRows * kBins);
    g_history_count = 0;
    xSemaphoreGive(g_history_mutex);
  }
  g_occupancy = {};
}

// ---- presets ----

size_t copy_view_values(View current, float* output, size_t capacity) {
  size_t count = 0, total = 0;
  const auto* list = controls(&total);
  for (size_t i = 0; i < total && count < capacity; ++i)
    if ((list[i].view == View::common || list[i].view == current) && list[i].kind != ControlKind::action)
      output[count++] = g_persist->values[i];
  return count;
}

void apply_view_values(View current, const Preset& preset) {
  size_t used = 0, total = 0;
  const auto* list = controls(&total);
  for (size_t i = 0; i < total && used < std::min<size_t>(preset.value_count, kPresetValues); ++i)
    if ((list[i].view == View::common || list[i].view == current) && list[i].kind != ControlKind::action)
      set_value(i, preset.values[used++], false);
  g_persist_due_ms = std::max<uint32_t>(1, millis() + 1);
  allocate_view_buffers(current);
}

bool preset_slot(const char* text, size_t* slot) {
  if (!text || !slot) return false;
  char* end = nullptr;
  const long number = strtol(text, &end, 10);
  if (end == text || *end != '\0' || number < 1 || number > static_cast<long>(kCustomPresets)) return false;
  *slot = static_cast<size_t>(number - 1);
  return true;
}

Preset& preset_at(size_t slot) { return g_persist->presets[static_cast<size_t>(view())][slot]; }

void save_preset(size_t slot, const char* name) {
  Preset& preset = preset_at(slot);
  preset = {};
  if (name && name[0]) strlcpy(preset.name, name, sizeof(preset.name));
  else snprintf(preset.name, sizeof(preset.name), "Custom %u", static_cast<unsigned>(slot + 1));
  preset.value_count = static_cast<uint8_t>(copy_view_values(view(), preset.values, kPresetValues));
  preset.used = true;
  g_persist_due_ms = std::max<uint32_t>(1, millis() + 1);
}

void reset_view_defaults() {
  size_t count = 0;
  const auto* list = controls(&count);
  const View current = view();
  for (size_t i = 0; i < count && i < kMaxControls; ++i)
    if (list[i].view == current || list[i].view == View::common) g_persist->values[i] = list[i].default_value;
  g_persist_due_ms = std::max<uint32_t>(1, millis() + 1);
  allocate_view_buffers(current);
  configure_analysis();
}

void set_persist_defaults() {
  size_t count = 0;
  const auto* list = controls(&count);
  *g_persist = {};
  g_persist->magic = kPersistMagic;
  g_persist->version = kPersistVersion;
  g_persist->bytes = sizeof(Persisted);
  for (size_t i = 0; i < count && i < kMaxControls; ++i) g_persist->values[i] = list[i].default_value;
}

void load_persisted() {
  if (!g_store) return;
  Persisted* saved = psram<Persisted>(1);   // 8 KB: too large for the stack
  if (!saved) return;
  if (g_store->get_bytes(kPersistKey, saved, sizeof(*saved)) == sizeof(*saved) && saved->magic == kPersistMagic &&
      saved->version == kPersistVersion && saved->bytes == sizeof(*saved))
    *g_persist = *saved;
  release(saved);
}

void write_persisted() {
  if (g_store && g_persist_due_ms) g_store->put_bytes(kPersistKey, g_persist, sizeof(*g_persist));
  g_persist_due_ms = 0;
}

// ---- pure rules, checked by self_check() ----

uint8_t waterfall_rate(int selected) {
  constexpr uint8_t rates[] = {30, 5, 10, 15, 20, 30, 45, 60};
  return rates[std::clamp(selected, 0, 7)];
}

uint8_t waterfall_intensity(float level, float floor, float ceiling, float gamma) {
  const float normalized = std::clamp((level - floor) / (ceiling - floor), 0.0f, 1.0f);
  return static_cast<uint8_t>(255.0f * powf(normalized, gamma));
}

uint16_t density_decay_scale(uint32_t elapsed_ms, float half_life_s) {
  const float scale = powf(0.5f, elapsed_ms / std::max(100.0f, half_life_s * 1000.0f));
  return static_cast<uint16_t>(std::clamp(lroundf(scale * 256.0f), 0l, 256l));
}

uint8_t density_linear_decay(uint32_t elapsed_ms, float half_life_s) {
  return static_cast<uint8_t>(std::clamp(lroundf(127.5f * elapsed_ms / std::max(100.0f, half_life_s * 1000.0f)), 1l, 255l));
}

uint8_t density_accumulate(uint8_t current, uint8_t sample, uint8_t mode) {
  if (mode == 0) return std::max(current, sample);
  const unsigned increment = mode == 1 ? std::max(1u, sample / 8u) : 12u;   // mode 2 counts hits
  return static_cast<uint8_t>(std::min(255u, current + increment));
}

uint8_t density_display_intensity(uint8_t stored, float exposure) {
  return static_cast<uint8_t>(std::clamp(lroundf(stored * std::clamp(exposure, 0.25f, 8.0f) * 10.0f), 0l, 255l));
}

// Automatic floor and ceiling for the spectrum, averages and phosphor views.
void track_levels(Levels* levels, const Frame& frame, float* floor, float* ceiling) {
  const int mode = choice("display.auto_levels", 2);
  if (!mode) {
    *levels = {value("display.floor_dbfs"), value("display.ceiling_dbfs"), false};
  } else {
    const float top = std::clamp(frame.strongest + 8.0f, -80.0f, 5.0f);
    const float bottom = std::clamp(frame.noise - 12.0f, -140.0f, top - 40.0f);
    const float alpha = !levels->valid ? 1.0f : mode == 2 ? 0.25f : 0.06f;
    levels->floor += alpha * (bottom - levels->floor);
    levels->ceiling += alpha * (top - levels->ceiling);
    levels->valid = true;
  }
  *floor = levels->floor;
  *ceiling = std::max(levels->floor + 40.0f, levels->ceiling);
}

// ---- analysis observer (runs in the rf_analysis task) ----

void crop_frame(Frame* frame, const Runtime& runtime) {
  const layout::Crop crop = layout::crop_bins(frame->bins, runtime.span_hz, runtime.sample_rate_sps);
  if (crop.count >= frame->bins) return;
  for (float* levels : {frame->live, frame->average, frame->peak})
    memmove(levels, levels + crop.first, crop.count * sizeof(float));
  const float bin_hz = static_cast<float>(frame->span_hz) / frame->bins;
  frame->bins = static_cast<uint16_t>(crop.count);
  frame->span_hz = runtime.span_hz;
  const float* best = std::max_element(frame->live, frame->live + crop.count);
  frame->strongest = *best;
  frame->snr_db = std::max(0.0f, frame->strongest - frame->noise);
  frame->strongest_frequency_hz = layout::tuned_hz(
      frame->center_hz, lroundf((static_cast<float>(best - frame->live) - crop.count / 2.0f) * bin_hz));
}

void transform_iq_frame(Frame* frame, const Runtime& runtime) {
  if (!frame->iq_count) return;
  const View current = view();
  const bool constellation = current == View::constellation;
  if (!constellation && current != View::polar) return;
  const int source = static_cast<int>(value(constellation ? "constellation.source" : "polar.source"));
  const float manual = value(constellation ? "constellation.phase_deg" : "polar.rotation_deg") * kPi / 180.0f;
  static float filtered_i = 0, filtered_q = 0, carrier_phase = 0, carrier_rate = 0;
  if (source <= 0) {
    const float c = cosf(manual), s = sinf(manual);
    for (size_t i = 0; manual != 0 && i < frame->iq_count; ++i) {
      const float re = frame->iq_i[i], im = frame->iq_q[i];
      frame->iq_i[i] = re * c + im * s;
      frame->iq_q[i] = im * c - re * s;
    }
    return;
  }
  const float bandwidth = constellation ? value("constellation.channel_bw_hz") : std::max(2400.0f, runtime.span_hz / 8.0f);
  const float alpha =
      std::clamp(2 * kPi * bandwidth / std::max(1.0f, static_cast<float>(runtime.sample_rate_sps)), 0.002f, 0.35f);
  const int recovery = constellation ? static_cast<int>(value("constellation.carrier_recovery"))
                                     : (value("polar.phase_reference") == 2 ? 1 : 0);
  for (size_t i = 0; i < frame->iq_count; ++i) {
    filtered_i += alpha * (frame->iq_i[i] - filtered_i);
    filtered_q += alpha * (frame->iq_q[i] - filtered_q);
    const float phase = carrier_phase + manual;
    const float c = cosf(phase), s = sinf(phase);
    const float re = filtered_i * c + filtered_q * s, im = filtered_q * c - filtered_i * s;
    frame->iq_i[i] = re;
    frame->iq_q[i] = im;
    if (!recovery) continue;
    const float error = recovery == 2 ? copysignf(1.0f, re) * im - copysignf(1.0f, im) * re : atan2f(im, re);
    carrier_rate = std::clamp(carrier_rate + 0.00002f * error, -0.08f, 0.08f);
    carrier_phase += carrier_rate + 0.002f * error;
    if (carrier_phase > kPi) carrier_phase -= 2 * kPi;
    if (carrier_phase < -kPi) carrier_phase += 2 * kPi;
  }
  const float symbol_rate = constellation && source > 1 ? value("constellation.symbol_rate") : 0;
  if (symbol_rate <= 0 || runtime.sample_rate_sps <= symbol_rate) return;
  const float samples_per_symbol = runtime.sample_rate_sps / symbol_rate;
  size_t output = 0;
  for (float cursor = 0; cursor < frame->iq_count && output < frame->iq_count; cursor += samples_per_symbol) {
    const size_t index = std::min<size_t>(frame->iq_count - 1, static_cast<size_t>(cursor));
    frame->iq_i[output] = frame->iq_i[index];
    frame->iq_q[output++] = frame->iq_q[index];
  }
  frame->iq_count = static_cast<uint16_t>(output);
}

void add_history_row(const Frame& frame) {
  if (!frame.bins || xSemaphoreTake(g_history_mutex, 0) != pdTRUE) return;
  if (g_history && g_history_rows) {
    uint8_t* row = g_history + g_history_head * kBins;
    const float floor = value("display.floor_dbfs");
    const float range = std::max(20.0f, value("display.ceiling_dbfs") - floor);
    for (size_t x = 0; x < kBins; ++x)
      row[x] = static_cast<uint8_t>(std::clamp((frame.live[x * frame.bins / kBins] - floor) * 255.0f / range, 0.0f, 255.0f));
    g_history_head = (g_history_head + 1) % g_history_rows;
    g_history_count = std::min(g_history_count + 1, g_history_rows);
  }
  xSemaphoreGive(g_history_mutex);
}

void decay_density(uint32_t now) {
  if (!g_last_density_decay_ms) g_last_density_decay_ms = now;
  const uint32_t elapsed = now - g_last_density_decay_ms;
  if (elapsed < 100) return;
  // An eighth of the cells each pass: a short lock, and no visible erase band.
  const float half_life = value("persistence.half_life_s");
  const bool exponential = value("persistence.decay_curve") != 0;
  const uint16_t scale = density_decay_scale(elapsed * 8, half_life);
  const uint8_t decrement = density_linear_decay(elapsed * 8, half_life);
  for (size_t i = g_density_decay_phase; i < kBins * kDensityRows; i += 8) {
    uint8_t& cell = g_density[i];
    cell = exponential ? static_cast<uint8_t>(cell * scale / 256) : cell > decrement ? cell - decrement : 0;
  }
  g_density_decay_phase = static_cast<uint8_t>((g_density_decay_phase + 1) & 7);
  g_last_density_decay_ms = now;
}

void add_density(const Frame& frame) {
  if (!frame.bins || xSemaphoreTake(g_history_mutex, pdMS_TO_TICKS(2)) != pdTRUE) return;
  if (g_density) {
    float floor = 0, ceiling = 0;
    track_levels(&g_phosphor_levels, frame, &floor, &ceiling);
    const float reject = std::min(frame.noise + value("persistence.background_reject_db"), frame.strongest - 1.5f);
    const uint8_t accumulation = static_cast<uint8_t>(value("persistence.accumulation"));
    const int spread = std::clamp(static_cast<int>(value("persistence.point_size")) - 1, 0, 2);
    decay_density(millis());
    for (size_t x = 0; x < kBins; ++x) {
      const float level = frame.live[x * frame.bins / kBins];
      const float relative = std::clamp((level - reject) / std::max(6.0f, ceiling - reject), 0.0f, 1.0f);
      if (relative <= 0.0f) continue;
      const float n = std::clamp((level - floor) / std::max(20.0f, ceiling - floor), 0.0f, 1.0f);
      const int y = std::min<int>(kDensityRows - 1, static_cast<int>((1.0f - n) * (kDensityRows - 1)));
      const uint8_t sample = static_cast<uint8_t>(lroundf(sqrtf(relative) * 255.0f));
      for (int offset = -spread; offset <= spread; ++offset) {
        const int row = y + offset;
        if (row < 0 || row >= static_cast<int>(kDensityRows)) continue;
        uint8_t& cell = g_density[static_cast<size_t>(row) * kBins + x];
        cell = density_accumulate(cell, offset == 0 ? sample : static_cast<uint8_t>(sample / 3), accumulation);
      }
    }
  }
  xSemaphoreGive(g_history_mutex);
}

size_t occupancy_bands() { return size_t{4} << choice("occupancy.band_count", 3); }

void update_occupancy(const Frame& frame) {
  if (!frame.bins) return;
  constexpr uint32_t time_bins_ms[] = {100, 250, 500, 1000, 2000, 5000, 10000};
  Occupancy& o = g_occupancy;
  const size_t bands = occupancy_bands();
  const float threshold = frame.noise + value("occupancy.threshold_offset_db");
  const uint32_t required_ms = static_cast<uint32_t>(value("occupancy.minimum_dwell_ms"));
  const uint32_t now = millis();
  if (!o.bin_started_ms) o.bin_started_ms = now;
  ++o.bin_frames;
  for (size_t band = 0; band < bands; ++band) {
    const size_t first = band * frame.bins / bands, last = (band + 1) * frame.bins / bands;
    float peak = -160;
    for (size_t i = first; i < last; ++i) peak = std::max(peak, frame.live[i]);
    ++o.frames[band];
    o.dwell_ms[band] = peak >= threshold ? std::min<uint32_t>(required_ms, o.dwell_ms[band] + analysis_interval_ms()) : 0;
    if (o.dwell_ms[band] >= required_ms) {
      ++o.busy[band];
      ++o.bin_busy[band];
    }
  }
  if (now - o.bin_started_ms < time_bins_ms[choice("occupancy.time_bin_ms", 6)]) return;
  uint8_t* row = o.heatmap[o.head];
  for (size_t band = 0; band < kMaxBands; ++band)
    row[band] = band < bands ? static_cast<uint8_t>(std::min<uint32_t>(255, 255 * o.bin_busy[band] / std::max<uint32_t>(1, o.bin_frames))) : 0;
  o.head = (o.head + 1) % kOccupancyRows;
  o.count = std::min(kOccupancyRows, o.count + 1);
  o.bin_frames = 0;
  memset(o.bin_busy, 0, sizeof(o.bin_busy));
  o.bin_started_ms = now;
}

int channel_count() { return 2 << choice("channelizer.count", 3); }

void process_channel_audio(const uint8_t* iq, size_t bytes, const Runtime& runtime) {
  if (!g_audio_sink || !g_channel_solo || !iq || bytes < 40) return;
  const size_t tiles = static_cast<size_t>(channel_count());
  const size_t audio_limit = g_effective_quality == 0 ? 8 : g_effective_quality == 1 ? 4 : 2;
  const size_t channels = std::min(tiles, audio_limit);
  if (g_selected_channel >= channels) return;
  int16_t pcm[512];
  size_t pcm_count = 0;
  const uint32_t decim = std::max<uint32_t>(1, runtime.sample_rate_sps / 48000u);
  const float rate = std::max(1.0f, static_cast<float>(runtime.sample_rate_sps));
  // The tiles divide the span on show, which can be narrower than the sample rate.
  const float shown = layout::full_span(runtime.span_hz, runtime.sample_rate_sps) ? 1.0f : runtime.span_hz / rate;
  const bool contiguous = value("channelizer.plan") == 0;
  for (size_t channel = 0; channel < channels; ++channel) {
    ChannelState& state = g_channels[channel];
    const float offset = contiguous ? ((static_cast<float>(channel) + 0.5f) / tiles - 0.5f) * shown : state.offset_hz / rate;
    const float omega = -2.0f * kPi * offset;
    const float step_i = cosf(omega), step_q = sinf(omega);
    for (size_t sample = 0; sample < bytes / 2; ++sample) {
      const float in_i = (static_cast<int>(iq[sample * 2]) - 127.5f) / 127.5f;
      const float in_q = (static_cast<int>(iq[sample * 2 + 1]) - 127.5f) / 127.5f;
      const float mixed_i = in_i * state.nco_i - in_q * state.nco_q;
      const float mixed_q = in_i * state.nco_q + in_q * state.nco_i;
      const float next_i = state.nco_i * step_i - state.nco_q * step_q;
      state.nco_q = state.nco_i * step_q + state.nco_q * step_i;
      state.nco_i = next_i;
      state.lpf_i += 0.12f * (mixed_i - state.lpf_i);
      state.lpf_q += 0.12f * (mixed_q - state.lpf_q);
      if (++state.phase < decim) continue;
      state.phase = 0;
      float demod = 0;
      if (state.demod == 1) demod = hypotf(state.lpf_i, state.lpf_q);
      else if (state.demod == 2) demod = state.lpf_i - state.lpf_q;
      else if (state.demod == 3) demod = state.lpf_i + state.lpf_q;
      else if (state.have_previous)
        demod = atan2f(state.previous_i * state.lpf_q - state.previous_q * state.lpf_i,
                       state.previous_i * state.lpf_i + state.previous_q * state.lpf_q);
      state.previous_i = state.lpf_i;
      state.previous_q = state.lpf_q;
      state.have_previous = true;
      state.level = 0.98f * state.level + 0.02f * (20.0f * log10f(hypotf(state.lpf_i, state.lpf_q) + 1.0e-6f));
      state.dc += 0.002f * (demod - state.dc);
      const float scale = state.demod == 4 ? 3600.0f : state.demod == 0 ? 7000.0f : 12000.0f;
      if (channel == g_selected_channel && !state.muted && state.level >= state.squelch && pcm_count < std::size(pcm))
        pcm[pcm_count++] = static_cast<int16_t>(std::clamp((demod - state.dc) * scale, -15000.0f, 15000.0f));
    }
  }
  if (pcm_count) g_audio_sink(pcm, pcm_count);
}

void reset_channels() {
  for (ChannelState& channel : g_channels) {
    channel = {};
    channel.nco_i = 1;
    channel.level = -120;
    channel.squelch = -90;
  }
}

void analysis_observer(const rf_analysis::Snapshot& snapshot, const uint8_t* iq, size_t bytes) {
  if (!g_active.load(std::memory_order_acquire) || !g_observer_frame) return;
  const Runtime runtime = runtime_copy();
  *g_observer_frame = snapshot;
  crop_frame(g_observer_frame, runtime);
  transform_iq_frame(g_observer_frame, runtime);
  if (xSemaphoreTake(g_frame_mutex, pdMS_TO_TICKS(2)) == pdTRUE) {
    *g_frame = *g_observer_frame;
    xSemaphoreGive(g_frame_mutex);
  }
  const View current = view();
  if (!value("visual.freeze")) {
    if (current == View::phosphor) add_density(*g_observer_frame);
    else if (current == View::waterfall || current == View::spectrum3d || current == View::doppler)
      add_history_row(*g_observer_frame);
    else if (current == View::occupancy) update_occupancy(*g_observer_frame);
  }
  if (current == View::channelizer) process_channel_audio(iq, bytes, runtime);
  ++g_analysis_frames;
}

// Lost samples lower the quality one step at a time; five quiet seconds raise it again.
void service_health(uint32_t now) {
  if (now - g_last_health_ms < 1000) return;
  g_last_health_ms = now;
  const Runtime runtime = runtime_copy();
  const uint8_t requested = clamp_quality(value("visual.quality"));
  const bool stressed = runtime.usb_overruns > g_last_usb_overruns || runtime.consumer_drops > g_last_consumer_drops ||
                        runtime.audio_drops > g_last_audio_drops;
  const uint8_t before = g_effective_quality;
  if (stressed) {
    g_effective_quality = std::min<uint8_t>(2, static_cast<uint8_t>(before + 1));
    g_stable_since_ms = now;
    message("VIS: RADIO PRIORITY", 1200);
  } else if (before > requested && now - g_stable_since_ms >= 5000) {
    g_effective_quality = static_cast<uint8_t>(before - 1);
    g_stable_since_ms = now;
  }
  g_last_usb_overruns = runtime.usb_overruns;
  g_last_consumer_drops = runtime.consumer_drops;
  g_last_audio_drops = runtime.audio_drops;
  if (g_effective_quality != before) configure_analysis();
}

// ---- which controls a drawer page shows ----

bool quick_control_visible(View current, const ControlDescriptor& control, bool waterfall_custom) {
  if (control.view != View::common && control.view != current) return false;
  const auto is = [&](const char* id) { return strcmp(control.id, id) == 0; };
  if (current == View::waterfall && (is("display.floor_dbfs") || is("display.ceiling_dbfs"))) return !waterfall_custom;
  if (current == View::waterfall && (is("waterfall.floor_dbfs") || is("waterfall.ceiling_dbfs"))) return waterfall_custom;
  if (control.view != View::common) return control.group == ControlGroup::quick;
  if (is("rf.span_hz")) return current == View::spectrum;
  return is("visual.freeze") &&
         (current == View::waterfall || current == View::phosphor || current == View::spectrum3d);
}

size_t visible_controls_for(View current, ControlGroup wanted, bool waterfall_custom, const ControlDescriptor** output,
                            size_t capacity) {
  size_t count = 0, total = 0;
  const auto* list = controls(&total);
  for (size_t i = 0; i < total && count < capacity; ++i) {
    if (list[i].view != View::common && list[i].view != current) continue;
    if (wanted == ControlGroup::quick ? quick_control_visible(current, list[i], waterfall_custom)
                                      : list[i].group == wanted || (wanted == ControlGroup::advanced &&
                                                                    list[i].group == ControlGroup::action))
      output[count++] = &list[i];
  }
  return count;
}

size_t visible_controls(const ControlDescriptor** output, size_t capacity) {
  constexpr ControlGroup pages[] = {ControlGroup::quick, ControlGroup::advanced, ControlGroup::display};
  return visible_controls_for(view(), pages[std::min<uint8_t>(g_drawer_page, 2)], value("waterfall.level_mode") != 0, output,
                              capacity);
}

void format_value(const ControlDescriptor& c, float v, char* out, size_t size) {
  if (c.kind == ControlKind::toggle) {
    strlcpy(out, v ? "ON" : "OFF", size);
  } else if (c.kind == ControlKind::choice && c.choices && c.choices[0]) {
    const char* start = c.choices;
    for (int i = static_cast<int>(v); i > 0; --i) {
      const char* next = strchr(start, '|');
      if (!next) break;
      start = next + 1;
    }
    const char* end = strchr(start, '|');
    const size_t length = std::min(size - 1, end ? static_cast<size_t>(end - start) : strlen(start));
    memcpy(out, start, length);
    out[length] = '\0';
  } else if (c.kind == ControlKind::integer) {
    snprintf(out, size, "%ld", static_cast<long>(lroundf(v)));
  } else {
    snprintf(out, size, "%.2f", static_cast<double>(v));
  }
}

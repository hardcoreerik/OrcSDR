// Part of rf_visualizer_compact.cpp (inside its anonymous namespace): the twelve views, composed in the off-screen
// canvas. Coordinates are the canvas' own: the plot fills kPlotW x kPlotH and the axis labels sit below it.

constexpr int kW = layout::kPlotW, kH = layout::kPlotH;

uint16_t rgb(int r, int g, int b) {
  const auto byte = [](int v) { return static_cast<uint8_t>(std::clamp(v, 0, 255)); };
  return lgfx::color565(byte(r), byte(g), byte(b));
}

uint16_t heat_color(uint8_t v, uint8_t palette = 0) {
  switch (palette) {
    case 0:
      if (v < 32) return rgb(0, 0, v * 2);
      if (v < 96) return rgb(0, 0, 64 + (v - 32) * 3);
      if (v < 144) return rgb(0, (v - 96) * 5, 255);
      if (v < 192) return rgb((v - 144) * 5, 255, 255 - (v - 144) * 5);
      if (v < 232) return rgb(255, 255 - (v - 192) * 6, 0);
      return rgb(255, (v - 232) * 11, (v - 232) * 11);
    case 4: return rgb(v, v, v);
    case 5:
    case 7: return rgb(v, static_cast<int>(v * 0.55f), 0);
    case 6: return rgb(static_cast<int>(v * 0.3f), v, 0);
    case 8: return rgb(0, v, v);
    default: break;
  }
  return rgb(palette == 2 ? v * v / 384 : palette == 3 ? v * 2 : (v - 128) * 2,
             palette == 1 ? 255 - std::abs(128 - v) * 2 : palette == 3 ? v * v / 255 : (v - 64) * 4,
             palette == 3 ? (v < 128 ? v : 255 - v) : v < 128 ? v * 2 : 255 - (v - 128) * 4);
}

// M5GFX reads a plain uint16_t image as byte-swapped; our colours are native RGB565.
void push_pixels(int x, int y, int w, int h, const uint16_t* pixels) {
  g_canvas->pushImage(x, y, w, h, reinterpret_cast<const lgfx::rgb565_t*>(pixels));
}

void plot_text(const char* s, int x, int y, uint16_t color, textdatum_t datum = middle_left) {
  g_canvas->setFont(cui::kSmall);
  g_canvas->setTextSize(1);
  g_canvas->setTextDatum(datum);
  g_canvas->setTextColor(color);
  g_canvas->drawString(s, x, y);
}

void plot_note(const char* s) {
  g_canvas->fillSprite(kBg);
  g_canvas->setFont(cui::kBody);
  g_canvas->setTextSize(1);
  g_canvas->setTextDatum(middle_center);
  g_canvas->setTextColor(kMuted);
  g_canvas->drawString(s, kW / 2, kH / 2);
}

void axis(const char* left, const char* middle, const char* right) {
  g_canvas->fillRect(0, kH, kW, layout::kAxisH, kBg);
  const int y = kH + layout::kAxisH / 2;
  plot_text(left, 4, y, kMuted);
  plot_text(middle, kW / 2, y, kMuted, middle_center);
  plot_text(right, kW - 4, y, kMuted, middle_right);
}

void frequency_axis(const Frame& f, const char* middle = nullptr) {
  char text[3][16];
  const double half = f.span_hz / 2e6, mid = f.center_hz / 1e6;
  snprintf(text[0], sizeof(text[0]), "%.3f", mid - half);
  snprintf(text[1], sizeof(text[1]), "%.3f", mid);
  snprintf(text[2], sizeof(text[2]), "%.3f", mid + half);
  axis(text[0], middle ? middle : text[1], text[2]);
}

void draw_grid(bool lines = true) {
  g_canvas->fillRect(0, 0, kW, kH, kBg);
  g_canvas->drawRect(0, 0, kW, kH, kGrid);
  for (int i = 1; lines && i < 8; ++i) g_canvas->drawFastVLine(i * kW / 8, 0, kH, kGrid);
  for (int i = 1; lines && i < 6; ++i) g_canvas->drawFastHLine(0, i * kH / 6, kW, kGrid);
}

// Strongest of the bins behind a pixel, so a narrow carrier never falls between two columns.
template <typename T>
T strongest(const T* values, size_t bins, int x, int width) {
  const size_t first = static_cast<size_t>(x) * bins / width;
  const size_t last = std::min(bins, std::max(first + 1, static_cast<size_t>(x + 1) * bins / width));
  T best = values[std::min(first, bins - 1)];
  for (size_t i = first + 1; i < last; ++i) best = std::max(best, values[i]);
  return best;
}

void draw_trace(const float* levels, size_t bins, uint16_t color, int thickness, float floor, float ceiling) {
  if (bins < 2) return;
  int previous = 0;
  for (int x = 0; x < kW; ++x) {
    const float n = std::clamp((strongest(levels, bins, x, kW) - floor) / std::max(20.0f, ceiling - floor), 0.0f, 1.0f);
    const int y = kH - 1 - static_cast<int>(n * (kH - 2));
    if (x) g_canvas->drawLine(x - 1, previous, x, y, color);
    if (x && thickness > 1) g_canvas->drawLine(x - 1, previous + 1, x, y + 1, color);
    previous = y;
  }
}

void draw_spectrum_view(const Frame& frame) {
  draw_grid();
  float floor = 0, ceiling = 0;
  track_levels(&g_spectrum_levels, frame, &floor, &ceiling);
  draw_trace(frame.live, frame.bins, kCyan, static_cast<int>(value("fft.trace_thickness")), floor, ceiling);
  if (value("fft.peak_hold_mode") > 0) draw_trace(frame.peak, frame.bins, kYellow, 1, floor, ceiling);
  if (value("fft.center_cursor") > 0) g_canvas->drawFastVLine(kW / 2, 0, kH, kGreen);
  frequency_axis(frame);
}

void draw_peak_average(const Frame& frame) {
  draw_grid();
  float floor = 0, ceiling = 0;
  track_levels(&g_spectrum_levels, frame, &floor, &ceiling);
  if (value("peakavg.show_max")) draw_trace(frame.peak, frame.bins, kYellow, 1, floor, ceiling);
  if (value("peakavg.show_live")) draw_trace(frame.live, frame.bins, kCyan, 1, floor, ceiling);
  if (value("peakavg.show_average")) draw_trace(frame.average, frame.bins, kGreen, 1, floor, ceiling);
  frequency_axis(frame);
}

bool draw_waterfall_view(const Frame& frame) {
  const uint32_t now = millis();
  if (g_picture_started && now - g_last_row_ms < 1000u / waterfall_rate(choice("waterfall.speed", 7))) return false;
  g_last_row_ms = now;
  const bool custom = value("waterfall.level_mode") != 0;
  const float low = value(custom ? "waterfall.floor_dbfs" : "display.floor_dbfs");
  const float high = value(custom ? "waterfall.ceiling_dbfs" : "display.ceiling_dbfs");
  const int tracking = choice("display.auto_levels", 2);
  Levels& l = g_waterfall_levels;
  if (!tracking || custom) {
    l.floor = low;
    l.ceiling = high;
  } else {
    const float floor = std::max(low, frame.noise - 2.0f);
    const float ceiling = std::min(high, std::max(floor + 16.0f, frame.strongest + 1.0f));
    const float alpha = tracking == 2 ? 0.25f : 0.06f;
    l.floor += alpha * (floor - l.floor);
    l.ceiling += alpha * (ceiling - l.ceiling);
  }
  l.ceiling = std::max(l.floor + 16.0f, l.ceiling);

  const float gamma = value("waterfall.gamma");
  const uint8_t palette = static_cast<uint8_t>(value("waterfall.palette"));
  uint16_t* row = g_work->pixels;
  for (int x = 0; x < kW; ++x)
    row[x] = heat_color(waterfall_intensity(strongest(frame.live, frame.bins, x, kW), l.floor, l.ceiling, gamma), palette);
  if (!g_picture_started) {
    for (int y = 0; y < kH; ++y) push_pixels(0, y, kW, 1, row);
  } else {
    const bool newest_at_bottom = value("waterfall.direction") != 0;
    g_canvas->setScrollRect(0, 0, kW, kH, kBg);
    g_canvas->scroll(0, newest_at_bottom ? -1 : 1);
    g_canvas->clearScrollRect();
    push_pixels(0, newest_at_bottom ? kH - 1 : 0, kW, 1, row);
  }
  g_picture_started = true;
  frequency_axis(frame);
  return true;
}

bool draw_audio_spectrogram(const Frame& frame) {
  if (!frame.audio_bins) {
    if (g_picture_started || g_note_shown) return false;
    plot_note("NO AUDIO FROM THIS RECEIVER MODE");
    g_note_shown = true;
    return true;
  }
  constexpr uint8_t spans_s[] = {5, 10, 20, 30, 60};
  const uint8_t span_s = spans_s[choice("audiospec.time_span_s", 4)];
  const uint32_t now = millis();
  int columns = 1;
  if (g_picture_started) {
    uint32_t used_ms = 0;
    columns = layout::audio_pixels(now - g_last_row_ms, span_s, &used_ms);
    if (!columns) return false;
    g_last_row_ms += used_ms;
  } else {
    g_canvas->fillRect(0, 0, kW, kH, kBg);
    g_last_row_ms = now;
  }
  const float low = value("audiospec.floor_dbfs"), high = value("audiospec.ceiling_dbfs");
  const int tracking = choice("audiospec.normalization", 2);
  Levels& l = g_audio_levels;
  if (!tracking) {
    l.floor = low;
    l.ceiling = high;
  } else {
    float mean = 0, top = -160;
    for (size_t i = 0; i < frame.audio_bins; ++i) {
      mean += frame.audio[i] / frame.audio_bins;
      top = std::max(top, frame.audio[i]);
    }
    const float floor = std::max(low, mean - 8.0f);
    const float ceiling = std::min(high, std::max(floor + 35.0f, top + 3.0f));
    const float alpha = !g_picture_started || tracking == 2 ? 1.0f : 0.06f;
    l.floor += alpha * (floor - l.floor);
    l.ceiling += alpha * (ceiling - l.ceiling);
  }
  l.ceiling = std::max(l.floor + 20.0f, l.ceiling);
  if (g_picture_started) {
    g_canvas->setScrollRect(0, 0, kW, kH, kBg);
    g_canvas->scroll(-columns, 0);
    g_canvas->clearScrollRect();
  }
  const uint8_t palette = static_cast<uint8_t>(value("audiospec.palette"));
  for (int y = 0; y < kH; ++y) {
    const float level = strongest(frame.audio, frame.audio_bins, kH - 1 - y, kH);
    g_canvas->drawFastHLine(kW - columns, y, columns, heat_color(waterfall_intensity(level, l.floor, l.ceiling, 1), palette));
  }
  g_picture_started = true;
  char left[12], middle[24];
  snprintf(left, sizeof(left), "-%u s", span_s);
  snprintf(middle, sizeof(middle), "0 to %lu kHz", static_cast<unsigned long>(runtime_copy().audio_rate_sps / 2000));
  axis(left, middle, "NOW");
  return true;
}

void draw_phosphor_view(const Frame& frame) {
  if (!g_density || !g_density_snapshot) {
    plot_note("NOT ENOUGH MEMORY FOR THIS VIEW");
    return;
  }
  // When the analysis task holds the density for a moment, the previous complete copy is drawn again.
  if (xSemaphoreTake(g_history_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    memcpy(g_density_snapshot, g_density, kDensityRows * kBins);
    xSemaphoreGive(g_history_mutex);
  }
  const uint8_t palette = static_cast<uint8_t>(6 + choice("persistence.palette", 3));
  const float exposure = value("persistence.exposure");
  uint16_t* colors = g_work->colors;
  for (int i = 0; i < 256; ++i) colors[i] = heat_color(static_cast<uint8_t>(i), palette);
  uint16_t* row = g_work->pixels;   // two identical lines
  for (size_t sy = 0; sy < kDensityRows; ++sy) {
    for (int x = 0; x < kW; x += 2) {
      const uint8_t hit = strongest(g_density_snapshot + sy * kBins, kBins, x / 2, kW / 2);
      row[x] = row[x + 1] = colors[density_display_intensity(hit, exposure)];
    }
    memcpy(row + kW, row, kW * sizeof(uint16_t));
    push_pixels(0, static_cast<int>(sy) * 2, kW, 2, row);
  }
  g_canvas->drawRect(0, 0, kW, kH, kGrid);
  plot_text("PERSIST", kW - 98, 12, kMuted, middle_right);
  for (int i = 0; i < 5; ++i) g_canvas->fillRect(kW - 92 + i * 17, 5, 15, 14, colors[i * 63]);
  frequency_axis(frame);
}

void draw_3d_view(const Frame& frame) {
  draw_grid();
  frequency_axis(frame);
  if (xSemaphoreTake(g_history_mutex, pdMS_TO_TICKS(20)) != pdTRUE) return;
  const size_t head = g_history_head, count = g_history_count;
  xSemaphoreGive(g_history_mutex);
  if (!g_history || !count) return;
  constexpr size_t choices[] = {16, 24, 32, 48, 64, 96, 128};
  const size_t cap = g_effective_quality == 0 ? 32 : g_effective_quality == 1 ? 24 : 16;
  const size_t slices = std::min({choices[choice("spectrum3d.slices", 6)], count, cap});
  const int step = g_effective_quality == 0 ? 3 : g_effective_quality == 1 ? 4 : 6;
  uint8_t* row = g_work->row;
  for (size_t s = 0; s < slices; ++s) {
    if (xSemaphoreTake(g_history_mutex, pdMS_TO_TICKS(2)) != pdTRUE) continue;
    memcpy(row, g_history + (head + g_history_rows - 1 - s * count / slices) % g_history_rows * kBins, kBins);
    xSemaphoreGive(g_history_mutex);
    const float depth = slices > 1 ? static_cast<float>(s) / (slices - 1) : 0.0f;
    const int dx = static_cast<int>(lroundf(depth * 76));
    const int base = kH - 12 - static_cast<int>(lroundf(depth * 238));
    const int width = kW - dx - 4, amplitude = static_cast<int>(110.0f * (1.0f - 0.55f * depth));
    int px = dx, py = base;
    for (int x = step; x < width; x += step) {
      const uint8_t level = strongest(row, kBins, x / step, width / step + 1);
      const int y = std::clamp(base - level * amplitude / 255, 3, kH - 3);
      g_canvas->drawLine(px, py, dx + x, y, heat_color(level));
      px = dx + x;
      py = y;
    }
  }
}

// Pixels per unit of I/Q. `mode` is the view's Normalize control: Off keeps the true scale.
float iq_scale(const Frame& frame, int mode, float radius) {
  float sum = 0, peak = 0;
  for (size_t i = 0; i < frame.iq_count; ++i) {
    const float power = frame.iq_i[i] * frame.iq_i[i] + frame.iq_q[i] * frame.iq_q[i];
    sum += power;
    peak = std::max(peak, power);
  }
  if (mode == 0 || !frame.iq_count || peak < 1.0e-9f) return radius * 0.75f;
  return mode == 1 ? radius * 0.55f / sqrtf(sum / frame.iq_count) : radius * 0.95f / sqrtf(peak);
}

void draw_iq_points(const Frame& frame, float scale, uint16_t color) {
  for (size_t i = 0; i < frame.iq_count; ++i) {
    const float x = kW / 2 + frame.iq_i[i] * scale, y = kH / 2 - frame.iq_q[i] * scale;
    if (x >= 1 && x < kW - 2 && y >= 1 && y < kH - 2)
      g_canvas->fillRect(static_cast<int>(x), static_cast<int>(y), 2, 2, color);
  }
}

void draw_constellation(const Frame& frame) {
  draw_grid();
  g_canvas->drawFastHLine(0, kH / 2, kW, kMuted);
  g_canvas->drawFastVLine(kW / 2, 0, kH, kMuted);
  draw_iq_points(frame, iq_scale(frame, choice("constellation.normalize", 2), kH / 2 - 6), kCyan);
  plot_text("LIVE IQ", 8, 14, kGreen);
  axis("", "I ACROSS, Q UP", "");
}

void draw_polar(const Frame& frame) {
  draw_grid(false);
  constexpr int cx = kW / 2, cy = kH / 2, radius = 168;
  for (int r = radius / 4; r <= radius; r += radius / 4) g_canvas->drawCircle(cx, cy, r, kGrid);
  for (int a = 0; a < 360; a += 45) {
    const float angle = a * kPi / 180.0f;
    g_canvas->drawLine(cx, cy, cx + static_cast<int>(cosf(angle) * radius), cy - static_cast<int>(sinf(angle) * radius), kGrid);
  }
  draw_iq_points(frame, iq_scale(frame, choice("polar.normalize", 2), radius), kMagenta);
  axis("", "PHASE AND MAGNITUDE", "");
}

void draw_iqscope(const Frame& frame) {
  draw_grid();
  if (frame.iq_count < 2) return;
  const float scale = kH / 6 / std::max(0.1f, value("iqscope.vertical_scale"));   // one division per setting
  const auto trace = [&](const float* samples, int top, uint16_t color) {
    const int middle = top + kH / 4;
    g_canvas->drawFastHLine(0, middle, kW, kMuted);
    int previous = 0;
    for (int x = 0; x < kW; ++x) {
      const float sample = samples[static_cast<size_t>(x) * frame.iq_count / kW];
      const int y = std::clamp(middle - static_cast<int>(sample * scale), top + 1, top + kH / 2 - 2);
      if (x) g_canvas->drawLine(x - 1, previous, x, y, color);
      previous = y;
    }
  };
  trace(frame.iq_i, 0, kCyan);
  trace(frame.iq_q, kH / 2, kYellow);
  plot_text("I", 8, 14, kCyan);
  plot_text("Q", 8, kH / 2 + 14, kYellow);
  char duration[24];
  snprintf(duration, sizeof(duration), "%.0f us",
           frame.iq_count * 1.0e6 / std::max<uint32_t>(1, frame.sample_rate_sps));
  axis("0", "TIME", duration);
}

void draw_occupancy(const Frame& frame) {
  const Occupancy& o = g_occupancy;
  const int bands = static_cast<int>(occupancy_bands());
  const int cell_w = kW / bands;
  const size_t rows = std::clamp<size_t>(o.count, 1, kOccupancyRows);
  g_canvas->fillRect(0, 0, kW, kH, kBg);
  for (size_t row = 0; row < rows; ++row) {
    const uint8_t* values = o.heatmap[(o.head + kOccupancyRows - rows + row) % kOccupancyRows];
    const int y0 = static_cast<int>(row) * layout::kHeat.h / static_cast<int>(rows);
    const int y1 = static_cast<int>(row + 1) * layout::kHeat.h / static_cast<int>(rows);
    for (int band = 0; band < bands; ++band)
      g_canvas->fillRect(band * cell_w + 1, y0 + 1, cell_w - 2, std::max(1, y1 - y0 - 1), heat_color(values[band]));
  }
  g_canvas->drawRect(0, 0, kW, layout::kHeat.h, kGrid);
  for (int band = 1; band < bands; ++band) g_canvas->drawFastVLine(band * cell_w, 0, layout::kHeat.h, kGrid);
  plot_text("OCCUPANCY BY BAND", 4, layout::kOccCaptionY, kMuted);
  plot_text("0", kW - 126, layout::kOccCaptionY, kMuted, middle_right);
  for (int i = 0; i < 5; ++i)
    g_canvas->fillRect(kW - 122 + i * 16, layout::kOccCaptionY - 7, 14, 14, heat_color(static_cast<uint8_t>(i * 63)));
  plot_text("100%", kW - 4, layout::kOccCaptionY, kMuted, middle_right);
  char label[12];
  for (int i = 0; i < bands; ++i) {
    const float part = o.frames[i] ? static_cast<float>(o.busy[i]) / o.frames[i] : 0;
    const int h = static_cast<int>(part * layout::kOccBarsH), x = i * cell_w + cell_w / 2;
    const int stagger = bands > 16 ? (i & 1) * layout::kOccRowH : 0;   // 15 px columns: alternate two lines
    g_canvas->fillRect(i * cell_w + 2, layout::kOccBarsY + layout::kOccBarsH - h, cell_w - 4, h,
                       heat_color(static_cast<uint8_t>(lroundf(part * 255.0f))));
    snprintf(label, sizeof(label), bands > 8 ? "%.0f" : "%.0f%%", static_cast<double>(part * 100.0f));
    plot_text(label, x, layout::kOccPercentY + stagger, TFT_WHITE, middle_center);
    snprintf(label, sizeof(label), "%d", i + 1);
    plot_text(label, x, layout::kOccNumberY + stagger, kMuted, middle_center);
  }
  g_canvas->drawFastHLine(0, layout::kOccBarsY + layout::kOccBarsH, kW, kGrid);
  frequency_axis(frame, "BAND #");
}

// The tracked bin in one history column, or -1 when nothing stands out of it.
int doppler_track_bin(const uint8_t* source, int first, int last, int tracker, int window, int threshold, int previous) {
  int bin = first;
  uint32_t sum = 0;
  for (int i = first; i <= last; ++i) {
    sum += source[i];
    if (source[i] > source[bin]) bin = i;
  }
  const int baseline = static_cast<int>(sum / static_cast<uint32_t>(last - first + 1));
  if (!tracker || source[bin] == 0 || source[bin] < std::min(255, baseline + threshold)) return -1;
  if (tracker >= 2) {
    uint32_t weighted = 0, weight = 0;
    for (int i = std::max(first, bin - window); i <= std::min(last, bin + window); ++i) {
      const uint32_t signal = source[i] > baseline ? source[i] - baseline : 0;
      weighted += static_cast<uint32_t>(i) * signal;
      weight += signal;
    }
    if (weight) bin = static_cast<int>(weighted / weight);
  }
  return tracker == 3 && previous >= 0 ? (previous * 4 + bin) / 5 : bin;
}

void draw_doppler() {
  constexpr float spans_hz[] = {250, 500, 1000, 2000, 5000};
  constexpr uint16_t history_seconds[] = {10, 30, 60, 300, 900};
  const float span_hz = spans_hz[choice("doppler.span_hz", 4)];
  const uint32_t history_s = history_seconds[choice("doppler.history_s", 4)];
  g_canvas->fillSprite(kBg);
  if (!g_history || !g_doppler_snapshot) {
    plot_note("NOT ENOUGH MEMORY FOR THIS VIEW");
    return;
  }
  const uint32_t interval_ms = std::max<uint32_t>(50, analysis_interval_ms());
  const size_t columns = g_effective_quality < 2 ? kDopplerColumns : kDopplerColumns / 2;
  if (xSemaphoreTake(g_history_mutex, pdMS_TO_TICKS(20)) != pdTRUE) return;
  const size_t samples = std::min<size_t>(g_history_count, history_s * 1000 / interval_ms);
  const size_t used = samples ? std::min(columns, std::max<size_t>(1, (samples * interval_ms * columns + history_s * 1000 - 1) /
                                                                          (history_s * 1000)))
                              : 0;
  const size_t first_column = columns - used;
  for (size_t column = 0; column < used; ++column) {
    const size_t sample = used > 1 ? column * (samples - 1) / (used - 1) : 0;
    memcpy(g_doppler_snapshot + (first_column + column) * kBins,
           g_history + (g_history_head + g_history_rows - samples + sample) % g_history_rows * kBins, kBins);
  }
  xSemaphoreGive(g_history_mutex);

  const float bins_per_hz = kBins / std::max(1.0f, static_cast<float>(runtime_copy().span_hz));
  const int half = std::max(1, static_cast<int>(lroundf(span_hz * bins_per_hz / 2.0f)));
  const int first_bin = std::max(0, static_cast<int>(kBins / 2) - half);
  const int last_bin = std::min(static_cast<int>(kBins - 1), static_cast<int>(kBins / 2) + half);
  const int tracker = choice("doppler.tracking", 3);
  const int window = std::max(1, static_cast<int>(lroundf(value("doppler.track_window_hz") * bins_per_hz)));
  const int threshold = std::clamp(static_cast<int>(lroundf(value("doppler.threshold_db") * 2.5f)), 8, 96);
  int previous = -1;
  for (size_t column = 0; column < columns; ++column) {
    const int bin = column < first_column ? -1
                                          : doppler_track_bin(g_doppler_snapshot + column * kBins, first_bin, last_bin,
                                                              tracker, window, threshold, previous);
    g_work->track[column] = static_cast<int16_t>(bin);
    if (bin >= 0) previous = bin;
  }

  const uint8_t palette = static_cast<uint8_t>(value("waterfall.palette"));
  uint16_t* colors = g_work->colors;
  for (int i = 0; i < 256; ++i) colors[i] = heat_color(static_cast<uint8_t>(i), palette);
  uint16_t* row = g_work->pixels;
  for (int y = 0; y < kH; y += 2) {
    const float ratio = static_cast<float>(y + 1) / (kH - 1);
    const int bin = std::clamp(static_cast<int>(lroundf(last_bin - ratio * (last_bin - first_bin))), first_bin, last_bin);
    for (int x = 0; x < kW; x += 2) {
      const size_t column = static_cast<size_t>(x) * columns / kW;
      row[x] = row[x + 1] = column < first_column ? kBg : colors[g_doppler_snapshot[column * kBins + bin]];
    }
    memcpy(row + kW, row, kW * sizeof(uint16_t));
    push_pixels(0, y, kW, 2, row);
  }
  for (int i = 1; i < 6; ++i) {
    g_canvas->drawFastHLine(0, i * kH / 6, kW, kGrid);
    g_canvas->drawFastVLine(i * kW / 6, 0, kH, kGrid);
  }
  int last_x = -1, last_y = -1;
  for (size_t column = 0; column < columns; ++column) {
    const int bin = g_work->track[column];
    if (bin < first_bin || bin > last_bin) continue;
    const int x = static_cast<int>(column * (kW - 1) / (columns - 1));
    const int y = (last_bin - bin) * (kH - 1) / std::max(1, last_bin - first_bin);
    if (last_x >= 0) g_canvas->drawLine(last_x, last_y, x, y, kYellow);
    last_x = x;
    last_y = y;
  }
  g_canvas->drawRect(0, 0, kW, kH, kGrid);
  char label[32];
  snprintf(label, sizeof(label), "+%.1f kHz", static_cast<double>(span_hz / 2000.0f));
  plot_text(label, 6, 12, TFT_WHITE);
  plot_text("0", 6, kH / 2 - 9, TFT_WHITE);
  label[0] = '-';
  plot_text(label, 6, kH - 12, TFT_WHITE);
  plot_text("TIME", kW / 2, kH - 12, TFT_WHITE, middle_center);
  for (int i = 0; i <= 6; ++i) {
    snprintf(label, sizeof(label), "%us", static_cast<unsigned>(history_s * i / 6));
    plot_text(label, i == 0 ? 4 : i == 6 ? kW - 4 : i * kW / 6, kH + layout::kAxisH / 2, kMuted,
              i == 0 ? middle_left : i == 6 ? middle_right : middle_center);
  }
}

void draw_channelizer(const Frame& frame) {
  g_canvas->fillRect(0, 0, kW, kH, kBg);
  const int count = channel_count();
  char label[48];
  for (int i = 0; i < count; ++i) {
    const layout::Rect t = layout::channel_tile(i, count);
    const bool selected = i == g_selected_channel;
    g_canvas->drawRect(t.x + 2, t.y + 2, t.w - 4, t.h - 4, selected ? kGreen : kGrid);
    snprintf(label, sizeof(label), "CH %d", i + 1);
    plot_text(label, t.x + 9, t.y + 13, selected ? kGreen : TFT_WHITE);
    const size_t first = static_cast<size_t>(i) * frame.bins / count, last = static_cast<size_t>(i + 1) * frame.bins / count;
    if (last <= first) continue;
    const int width = t.w - 12, bottom = t.y + t.h - 23;
    float peak = -160;
    int previous = bottom;
    for (int x = 0; x < width; ++x) {
      const float level = strongest(frame.live + first, last - first, x, width);
      peak = std::max(peak, level);
      const int y = bottom - static_cast<int>(std::clamp((level + 120.0f) / 100.0f, 0.0f, 1.0f) * (t.h - 45));
      if (x) g_canvas->drawLine(t.x + 5 + x, previous, t.x + 6 + x, y, kCyan);
      previous = y;
    }
    snprintf(label, sizeof(label), "%.1f dBFS", static_cast<double>(peak));
    plot_text(label, t.cx(), t.y + t.h - 13, kGreen, middle_center);
  }
  constexpr float guard_pct[] = {0, 5, 10, 20};
  const float bandwidth =
      runtime_copy().span_hz / static_cast<float>(count) * (1.0f - guard_pct[choice("channelizer.guard_pct", 3)] / 100.0f);
  snprintf(label, sizeof(label), "AUTO CHANNEL BW %.2f kHz", static_cast<double>(bandwidth / 1000.0f));
  axis("", label, "");
}

// Composes the current view. False when the picture did not change (a scrolling view that is not due yet).
bool draw_active_view(const Frame& frame) {
  if (frame.bins < 2) return false;
  switch (view()) {
    case View::spectrum: draw_spectrum_view(frame); break;
    case View::waterfall: return draw_waterfall_view(frame);
    case View::phosphor: draw_phosphor_view(frame); break;
    case View::spectrum3d: draw_3d_view(frame); break;
    case View::constellation: draw_constellation(frame); break;
    case View::iqscope: draw_iqscope(frame); break;
    case View::polar: draw_polar(frame); break;
    case View::occupancy: draw_occupancy(frame); break;
    case View::peak_average: draw_peak_average(frame); break;
    case View::doppler: draw_doppler(); break;
    case View::channelizer: draw_channelizer(frame); break;
    case View::audio_spectrogram: return draw_audio_spectrogram(frame);
    default: return false;
  }
  return true;
}

// Shortest time between two frames; the slower values keep the radio first.
uint32_t frame_interval_ms(View current) {
  const int q = std::min<int>(g_effective_quality, 2);
  constexpr uint8_t heavy[] = {66, 100, 125}, medium[] = {50, 66, 100}, light[] = {33, 50, 66}, scroll[] = {16, 16, 33};
  if (current == View::spectrum3d) return heavy[q];
  if (current == View::doppler || current == View::phosphor) return medium[q];
  return current == View::waterfall || current == View::audio_spectrogram ? scroll[q] : light[q];
}

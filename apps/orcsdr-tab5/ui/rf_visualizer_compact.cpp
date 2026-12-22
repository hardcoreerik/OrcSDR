// CoreP4X (480x480) Visualizer: replaces rf_visualizer.cpp in the corep4x build with the same public entry points
// (rf_visualizer.hpp). One plot fills the page; the footer steps through the views, freezes the picture and changes the
// span. Doppler, the channelizer and the control drawer are not available at this size.
// Touch only records a request; service_ui() (the UI task) owns every pixel. The plot is composed off screen and pushed
// whole, and the header and status lines repaint only when their text changes.
#include "rf_visualizer.hpp"

#include "compact_home_layout.hpp"
#include "nvs_store.hpp"
#include "orc_badge.hpp"
#include "rf_analysis.hpp"

#include <M5Unified.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace orcsdr::visualizer {
namespace {

using namespace compact_layout;
using Frame = rf_analysis::Snapshot;

constexpr uint16_t kAccent = 0x7784, kBg = 0x0062, kPanel = 0x08C5, kDim = 0x2A4B, kMuted = 0x8D71, kOrange = 0xFD20;
constexpr const char* kViewKey = "rf_vis_cview";
constexpr Rect kPlot{kMargin, 104, kContentW, 292};
constexpr int kW = kPlot.w;
constexpr int kAxisH = 20;
constexpr int kH = kPlot.h - kAxisH;   // plot area above the axis labels
constexpr uint32_t kFrameMs = 66;
constexpr int kDensityW = kW / 2, kDensityH = kH / 2;   // phosphor cells are 2x2 pixels
constexpr int kTraces = 20, kTracePoints = 114;         // 3D history
constexpr int kSegments = 32;                           // occupancy
constexpr uint32_t kMinSpanHz = 150000;

constexpr View kViews[] = {View::spectrum,    View::waterfall,     View::phosphor, View::spectrum3d, View::peak_average,
                           View::occupancy,   View::constellation, View::iqscope,  View::polar,      View::audio_spectrogram};

struct Work {   // PSRAM, allocated while the page is open
  Frame frame;
  float column[kW];
  float shown[kW];
  float held[kW];
  uint8_t density[kDensityW * kDensityH];
  uint8_t traces[kTraces][kTracePoints];
  uint32_t busy[kSegments];
};

NvsStore* g_store = nullptr;
Runtime g_run{};
bool g_ready = false;
std::atomic<bool> g_active{false};
std::atomic<uint8_t> g_view{0};
std::atomic<bool> g_frozen{false};
std::atomic<bool> g_redraw{false};       // footer, header and plot start over
std::atomic<bool> g_freeze_changed{false};
std::atomic<uint8_t> g_action{0};        // ActionKind
std::atomic<uint32_t> g_action_value{0};
uint8_t g_origin = 0, g_origin_tab = 0, g_saved_view = 0;
bool g_was_pressed = false;
Work* g_work = nullptr;
M5Canvas* g_canvas = nullptr;
bool g_history_valid = false;
uint32_t g_revision = 0, g_last_draw_ms = 0, g_last_status_ms = 0, g_history_center = 0, g_history_span = 0;
uint32_t g_occupancy_frames = 0;
int g_trace_head = 0, g_trace_count = 0;
float g_floor = -90, g_ceiling = -40;
char g_shown_title[32]{}, g_shown_chip[16]{}, g_shown_status[2][56]{};
uint32_t g_fps_frames = 0, g_fps_since_ms = 0;
float g_fps = 0;

View current_view() { return static_cast<View>(g_view.load(std::memory_order_acquire)); }

bool supported(View v) { return std::find(std::begin(kViews), std::end(kViews), v) != std::end(kViews); }

void step_view(int delta) {
  const int count = static_cast<int>(std::size(kViews));
  const auto it = std::find(std::begin(kViews), std::end(kViews), current_view());
  const int index = it == std::end(kViews) ? 0 : static_cast<int>(it - std::begin(kViews));
  g_view.store(static_cast<uint8_t>(kViews[(index + delta + count) % count]), std::memory_order_release);
  g_frozen.store(false);
  g_redraw.store(true);
}

void request(ActionKind kind, uint32_t value = 0) {
  g_action_value.store(value);
  g_action.store(static_cast<uint8_t>(kind), std::memory_order_release);
}

void configure() {
  rf_analysis::Config c{};
  c.center_hz = g_run.center_hz;
  c.span_hz = g_run.span_hz;
  c.sample_rate_sps = g_run.sample_rate_sps;
  c.audio_rate_sps = g_run.audio_rate_sps;
  c.measurement_bandwidth_hz = g_run.filter_bandwidth_hz;
  c.interval_ms = 50;
  c.audio_spectrum = current_view() == View::audio_spectrogram;
  c.audio_demod = g_run.audio_demod == AudioDemod::fm   ? rf_analysis::AudioDemod::fm
                  : g_run.audio_demod == AudioDemod::am ? rf_analysis::AudioDemod::am
                                                        : rf_analysis::AudioDemod::none;
  rf_analysis::set_config(c);
}

void label(const char* value, int x, int y, uint16_t color, const lgfx::GFXfont* font, textdatum_t datum, uint16_t back) {
  M5.Display.setFont(font);
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(datum);
  M5.Display.setTextColor(color, back);
  M5.Display.drawString(value, x, y);
  M5.Display.setFont(nullptr);
}

void button(int index, const char* value, bool lit) {
  const Rect r = data_button(index);
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 10, kPanel);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 10, lit ? kOrange : kAccent);
  label(value, r.cx(), r.cy(), TFT_WHITE, &fonts::DejaVu18, middle_center, kPanel);
}

void draw_footer() {
  button(0, "Home", false);
  button(1, "< View", false);
  button(2, "View >", false);
  button(3, g_frozen.load() ? "Run" : "Freeze", g_frozen.load());
  button(4, "Span", false);
}

void draw_header() {
  const char* chip = !g_run.source_available ? "NO SOURCE" : g_frozen.load() ? "FROZEN" : "LIVE";
  const char* title = view_name(current_view());
  if (strcmp(chip, g_shown_chip) == 0 && strcmp(title, g_shown_title) == 0) return;
  strlcpy(g_shown_chip, chip, sizeof(g_shown_chip));
  strlcpy(g_shown_title, title, sizeof(g_shown_title));
  M5.Display.fillRect(kDataHeader.x, kDataHeader.y, kDataHeader.w, kDataHeader.h, kBg);
  badge::draw(kDataHeader.x, kDataHeader.y + 2, 40);
  label(title, kDataHeader.x + 52, kDataHeader.cy(), TFT_WHITE, &fonts::DejaVu18, middle_left, kBg);
  label(chip, kDataHeader.x + kDataHeader.w, kDataHeader.cy(),
        g_run.source_available && !g_frozen.load() ? kAccent : kOrange, &fonts::DejaVu18, middle_right, kBg);
}

void draw_status(int line, const char* value) {
  if (strcmp(value, g_shown_status[line]) == 0) return;
  strlcpy(g_shown_status[line], value, sizeof(g_shown_status[line]));
  const int y = 50 + line * 25;
  M5.Display.fillRect(kMargin, y, kContentW, 25, kBg);
  label(value, kMargin, y + 12, line == 0 ? TFT_WHITE : kMuted, &fonts::DejaVu18, middle_left, kBg);
}

void draw_status_lines(const Frame& f) {
  char text[56];
  snprintf(text, sizeof(text), "%.4f MHz   span %lu kHz", g_run.center_hz / 1e6, static_cast<unsigned long>(g_run.span_hz / 1000));
  draw_status(0, text);
  if (!g_run.source_available) strlcpy(text, "Start a receiver, then come back", sizeof(text));
  else if (f.revision == 0) strlcpy(text, "Waiting for samples...", sizeof(text));
  else snprintf(text, sizeof(text), "Peak %.4f MHz   SNR %.0f dB", f.strongest_frequency_hz / 1e6, static_cast<double>(f.snr_db));
  draw_status(1, text);
}

uint16_t heat(float n) {
  const int v = static_cast<int>(std::clamp(n, 0.0f, 1.0f) * 255);
  if (v < 64) return lgfx::color565(0, 0, v * 2);
  if (v < 128) return lgfx::color565(0, (v - 64) * 4, 128 + (v - 64) * 2 - 1);
  if (v < 192) return lgfx::color565((v - 128) * 4, 255, 255 - (v - 128) * 4);
  return lgfx::color565(255, 255 - (v - 192) * 4, 0);
}

float norm(float level) { return std::clamp((level - g_floor) / (g_ceiling - g_floor), 0.0f, 1.0f); }
int level_y(float level) { return (kH - 2) - static_cast<int>(norm(level) * (kH - 6)); }

// Largest bin behind each pixel column, so a narrow carrier never falls between columns.
void to_columns(const float* bins, size_t count, float* out) {
  for (int x = 0; x < kW; ++x) {
    const size_t a = static_cast<size_t>(x) * count / kW;
    const size_t b = std::max(a + 1, static_cast<size_t>(x + 1) * count / kW);
    float level = -200;
    for (size_t i = a; i < b && i < count; ++i) level = std::max(level, bins[i]);
    out[x] = level;
  }
}

void track_levels(float floor, float ceiling) {
  ceiling = std::max(ceiling, floor + 30);
  if (!g_history_valid) {
    g_floor = floor;
    g_ceiling = ceiling;
  } else {
    g_floor += 0.08f * (floor - g_floor);
    g_ceiling += (ceiling > g_ceiling ? 0.4f : 0.04f) * (ceiling - g_ceiling);
  }
}

void axis(const char* left, const char* middle, const char* right) {
  g_canvas->fillRect(0, kH, kW, kAxisH, kBg);
  g_canvas->setFont(&fonts::DejaVu12);
  g_canvas->setTextColor(kMuted, kBg);
  g_canvas->setTextDatum(middle_left);
  g_canvas->drawString(left, 0, kH + kAxisH / 2);
  g_canvas->setTextDatum(middle_center);
  g_canvas->drawString(middle, kW / 2, kH + kAxisH / 2);
  g_canvas->setTextDatum(middle_right);
  g_canvas->drawString(right, kW, kH + kAxisH / 2);
}

void frequency_axis(const Frame& f) {
  char a[16], b[16], c[16];
  const double half = f.span_hz / 2e6, mid = f.center_hz / 1e6;
  snprintf(a, sizeof(a), "%.3f", mid - half);
  snprintf(b, sizeof(b), "%.3f", mid);
  snprintf(c, sizeof(c), "%.3f", mid + half);
  axis(a, b, c);
}

void grid() {
  g_canvas->fillRect(0, 0, kW, kH, TFT_BLACK);
  for (int i = 1; i < 5; ++i) {
    g_canvas->drawFastHLine(0, i * kH / 5, kW, kDim);
    g_canvas->drawFastVLine(i * kW / 5, 0, kH, kDim);
  }
}

void trace(const float* levels, uint16_t color) {
  for (int x = 1; x < kW; ++x) g_canvas->drawLine(x - 1, level_y(levels[x - 1]), x, level_y(levels[x]), color);
}

void draw_spectrum(Work& w) {
  for (int x = 0; x < kW; ++x) {
    w.shown[x] = g_history_valid ? 0.6f * w.shown[x] + 0.4f * w.column[x] : w.column[x];
    w.held[x] = g_history_valid ? std::max(w.column[x], w.held[x] - 0.3f) : w.column[x];
  }
  grid();
  for (int x = 0; x < kW; ++x) {
    const int y = level_y(w.shown[x]);
    g_canvas->drawFastVLine(x, y, kH - y, 0x1A46);
    g_canvas->drawPixel(x, level_y(w.held[x]), kOrange);
  }
  trace(w.shown, kAccent);
}

void draw_scroll_row(const float* levels) {   // newest row on top
  if (!g_history_valid) g_canvas->fillRect(0, 0, kW, kH, TFT_BLACK);
  g_canvas->setScrollRect(0, 0, kW, kH, TFT_BLACK);
  g_canvas->scroll(0, 2);
  g_canvas->clearScrollRect();
  for (int x = 0; x < kW; ++x) g_canvas->drawFastVLine(x, 0, 2, heat(norm(levels[x])));
}

void draw_phosphor(Work& w) {
  if (!g_history_valid) memset(w.density, 0, sizeof(w.density));
  for (uint8_t& cell : w.density) cell = static_cast<uint8_t>(cell * 15 / 16);
  int previous = level_y(w.column[0]) / 2;
  for (int x = 0; x < kDensityW; ++x) {
    const int y = level_y(std::max(w.column[x * 2], w.column[x * 2 + 1])) / 2;
    for (int k = std::min(y, previous); k <= std::max(y, previous); ++k) {
      uint8_t& cell = w.density[std::clamp(k, 0, kDensityH - 1) * kDensityW + x];
      cell = static_cast<uint8_t>(std::min(255, cell + 48));
    }
    previous = y;
  }
  grid();
  for (int y = 0; y < kDensityH; ++y)
    for (int x = 0; x < kDensityW; ++x)
      if (const uint8_t v = w.density[y * kDensityW + x]; v > 8) g_canvas->fillRect(x * 2, y * 2, 2, 2, heat(0.2f + v / 320.0f));
}

void draw_3d(Work& w) {
  if (!g_history_valid) g_trace_head = g_trace_count = 0;
  uint8_t* row = w.traces[g_trace_head];
  for (int i = 0; i < kTracePoints; ++i) {
    float level = -200;
    for (int k = 0; k < kW / kTracePoints; ++k) level = std::max(level, w.column[i * (kW / kTracePoints) + k]);
    row[i] = static_cast<uint8_t>(norm(level) * 255);
  }
  g_trace_head = (g_trace_head + 1) % kTraces;
  g_trace_count = std::min(g_trace_count + 1, kTraces);
  g_canvas->fillRect(0, 0, kW, kH, TFT_BLACK);
  for (int age = g_trace_count - 1; age >= 0; --age) {   // oldest at the back, each trace hides what is behind it
    const uint8_t* t = w.traces[(g_trace_head - 1 - age + 2 * kTraces) % kTraces];
    const int base = kH - 4 - age * 8;
    const int inset = age * 3, width = kW - 2 * inset;
    int px = 0, py = 0;
    for (int i = 0; i < kTracePoints; ++i) {
      const int x = inset + i * (width - 1) / (kTracePoints - 1);
      const int y = base - t[i] * 105 / 255;
      if (i) {
        g_canvas->fillTriangle(px, py, x, y, x, base, TFT_BLACK);
        g_canvas->fillTriangle(px, py, px, base, x, base, TFT_BLACK);
        g_canvas->drawLine(px, py, x, y, heat(0.3f + std::max(t[i], t[i - 1]) / 364.0f));
      }
      px = x;
      py = y;
    }
  }
}

void draw_peak_average(Work& w) {
  const size_t n = w.frame.bins;
  grid();
  to_columns(w.frame.peak, n, w.shown);
  trace(w.shown, kOrange);
  trace(w.column, kDim);
  to_columns(w.frame.average, n, w.shown);
  trace(w.shown, kAccent);
}

void draw_occupancy(Work& w) {
  if (!g_history_valid) {
    memset(w.busy, 0, sizeof(w.busy));
    g_occupancy_frames = 0;
  }
  ++g_occupancy_frames;
  grid();
  for (int s = 0; s < kSegments; ++s) {
    const int x0 = s * kW / kSegments, x1 = (s + 1) * kW / kSegments;
    const float level = *std::max_element(w.column + x0, w.column + x1);
    const bool busy = level > w.frame.noise + 10;
    if (busy) ++w.busy[s];
    const float part = static_cast<float>(w.busy[s]) / g_occupancy_frames;
    const int h = std::max(1, static_cast<int>(part * (kH - 16)));
    g_canvas->fillRect(x0 + 1, kH - h, x1 - x0 - 2, h, heat(0.25f + part * 0.75f));
    g_canvas->fillRect(x0 + 1, 2, x1 - x0 - 2, 8, busy ? kOrange : kDim);   // busy right now
  }
}

float iq_scale(const Frame& f) {
  float peak = 0.02f;
  for (size_t i = 0; i < f.iq_count; ++i) peak = std::max(peak, std::max(std::fabs(f.iq_i[i]), std::fabs(f.iq_q[i])));
  static float shown = 0;
  shown = !g_history_valid || peak > shown ? peak : shown * 0.95f + peak * 0.05f;
  return 1.0f / shown;
}

void draw_iq(const Frame& f, View v) {
  const float k = iq_scale(f);
  const int cx = kW / 2, cy = kH / 2, r = kH / 2 - 6;
  if (v == View::iqscope) {
    grid();
    const int n = std::min<int>(f.iq_count, kW);
    for (int x = 1; x < n; ++x) {
      g_canvas->drawLine(x - 1, cy - static_cast<int>(f.iq_q[x - 1] * k * r), x, cy - static_cast<int>(f.iq_q[x] * k * r), kOrange);
      g_canvas->drawLine(x - 1, cy - static_cast<int>(f.iq_i[x - 1] * k * r), x, cy - static_cast<int>(f.iq_i[x] * k * r), kAccent);
    }
    axis("I green", "time", "Q orange");
    return;
  }
  g_canvas->fillRect(0, 0, kW, kH, TFT_BLACK);
  g_canvas->drawFastHLine(cx - r, cy, 2 * r, kDim);
  g_canvas->drawFastVLine(cx, cy - r, 2 * r, kDim);
  int px = 0, py = 0;
  if (v == View::polar)
    for (int i = 1; i <= 3; ++i) g_canvas->drawCircle(cx, cy, r * i / 3, kDim);
  else
    g_canvas->drawRect(cx - r, cy - r, 2 * r, 2 * r, kDim);
  for (int i = 0; i < f.iq_count; ++i) {
    const int x = cx + static_cast<int>(f.iq_i[i] * k * r), y = cy - static_cast<int>(f.iq_q[i] * k * r);
    if (v == View::constellation) g_canvas->fillRect(x - 1, y - 1, 2, 2, kAccent);
    else if (i && i < 256) g_canvas->drawLine(px, py, x, y, kAccent);
    px = x;
    py = y;
  }
  axis("", v == View::polar ? "I/Q path" : "I across, Q up", "");
}

void draw_plot(Work& w) {
  const Frame& f = w.frame;
  const View v = current_view();
  if (v == View::constellation || v == View::iqscope || v == View::polar) {
    draw_iq(f, v);
  } else if (v == View::audio_spectrogram) {
    if (f.audio_bins == 0) {
      g_canvas->fillRect(0, 0, kW, kH, TFT_BLACK);
      axis("", "no audio from this receiver mode", "");
      return;
    }
    to_columns(f.audio, f.audio_bins, w.column);
    const float top = *std::max_element(w.column, w.column + kW);
    track_levels(top - 60, top);
    draw_scroll_row(w.column);
    axis("0 kHz", "12", "24 kHz");
  } else {
    to_columns(f.live, f.bins, w.column);
    track_levels(f.noise - 8, f.strongest + 6);
    switch (v) {
      case View::waterfall: draw_scroll_row(w.column); break;
      case View::phosphor: draw_phosphor(w); break;
      case View::spectrum3d: draw_3d(w); break;
      case View::peak_average: draw_peak_average(w); break;
      case View::occupancy: draw_occupancy(w); break;
      default: draw_spectrum(w); break;
    }
    frequency_axis(f);
  }
  g_history_valid = true;
}

void free_work() {
  if (g_canvas) {
    g_canvas->deleteSprite();
    delete g_canvas;
    g_canvas = nullptr;
  }
  heap_caps_free(g_work);
  g_work = nullptr;
}

bool allocate_work() {
  g_work = static_cast<Work*>(heap_caps_calloc(1, sizeof(Work), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  g_canvas = new M5Canvas(&M5.Display);
  g_canvas->setPsram(true);
  g_canvas->setColorDepth(16);
  if (g_work && g_canvas->createSprite(kPlot.w, kPlot.h)) return true;
  free_work();
  return false;
}

}  // namespace

bool initialize(NvsStore* store, AudioSink) {
  if (store) g_store = store;
  if (!g_ready) {
    if (!rf_analysis::initialize() || !rf_analysis::self_check()) return false;
    g_ready = true;
  }
  if (g_store) {
    const auto saved = static_cast<View>(g_store->get_u8(kViewKey, 0));
    g_view.store(static_cast<uint8_t>(supported(saved) ? saved : View::spectrum));
    g_saved_view = g_view.load();
  }
  return true;
}

void set_runtime(const Runtime& r) {
  const bool changed = r.center_hz != g_run.center_hz || r.span_hz != g_run.span_hz || r.sample_rate_sps != g_run.sample_rate_sps ||
                       r.audio_rate_sps != g_run.audio_rate_sps || r.audio_demod != g_run.audio_demod ||
                       r.filter_bandwidth_hz != g_run.filter_bandwidth_hz;
  g_run = r;
  if (g_ready && active() && changed) configure();
}

void offer_iq(const uint8_t* iq, size_t bytes) { rf_analysis::offer_iq(iq, bytes); }
void offer_audio(const int16_t* left, const int16_t* right, size_t frames, uint32_t rate) {
  rf_analysis::offer_audio(left, right, frames, rate);
}

bool enter(uint8_t origin, uint8_t tab) {
  if (!g_ready || active() || !allocate_work()) return false;
  g_origin = origin;
  g_origin_tab = tab;
  g_was_pressed = true;   // the finger that opened the page must lift before a button here counts
  g_frozen.store(false);
  g_action.store(0);
  g_redraw.store(true);
  g_active.store(true, std::memory_order_release);
  configure();
  rf_analysis::set_enabled(true);
  M5.Display.fillScreen(kBg);
  service_ui(millis());
  return true;
}

void leave() {
  if (!active()) return;
  g_active.store(false, std::memory_order_release);
  rf_analysis::set_enabled(false);
  free_work();
  if (g_store && g_saved_view != g_view.load()) {
    g_saved_view = g_view.load();
    g_store->put_u8(kViewKey, g_saved_view);
  }
}

bool active() { return g_active.load(std::memory_order_acquire); }
uint8_t origin_screen() { return g_origin; }
uint8_t origin_tab() { return g_origin_tab; }
View view() { return current_view(); }

void service_ui(uint32_t now) {
  if (!active() || !g_work) return;
  Work& w = *g_work;
  if (g_redraw.exchange(false)) {
    configure();
    g_history_valid = false;
    g_revision = w.frame.revision;
    g_shown_title[0] = g_shown_chip[0] = g_shown_status[0][0] = g_shown_status[1][0] = '\0';
    draw_header();
    draw_footer();
    draw_status_lines(w.frame);
    g_canvas->fillSprite(TFT_BLACK);
    g_canvas->pushSprite(kPlot.x, kPlot.y);
    g_fps_since_ms = now;
    g_fps_frames = 0;
  }
  if (g_freeze_changed.exchange(false)) {   // the picture stays; only the button and chip change
    draw_header();
    button(3, g_frozen.load() ? "Run" : "Freeze", g_frozen.load());
  }
  if (now - g_last_status_ms >= 500) {
    g_last_status_ms = now;
    draw_header();
    if (!g_frozen.load()) draw_status_lines(w.frame);
  }
  if (now - g_fps_since_ms >= 1000) {
    g_fps = g_fps_frames * 1000.0f / (now - g_fps_since_ms);
    g_fps_frames = 0;
    g_fps_since_ms = now;
  }
  if (g_frozen.load() || !g_run.source_available || now - g_last_draw_ms < kFrameMs) return;
  if (!rf_analysis::copy_snapshot(&w.frame) || w.frame.revision == g_revision || w.frame.bins < 2) return;
  g_last_draw_ms = now;
  g_revision = w.frame.revision;
  if (w.frame.center_hz != g_history_center || w.frame.span_hz != g_history_span) {   // old rows no longer line up
    g_history_center = w.frame.center_hz;
    g_history_span = w.frame.span_hz;
    g_history_valid = false;
  }
  draw_plot(w);
  g_canvas->pushSprite(kPlot.x, kPlot.y);
  ++g_fps_frames;
}

void handle_touch(int32_t x, int32_t y, bool pressed, uint8_t, int32_t, int32_t, uint32_t) {
  const bool edge = pressed && !g_was_pressed;
  g_was_pressed = pressed;
  if (!active() || !edge) return;
  if (data_button(0).contains(x, y)) request(ActionKind::close);
  else if (data_button(1).contains(x, y)) step_view(-1);
  else if (data_button(2).contains(x, y) || kPlot.contains(x, y)) step_view(1);
  else if (data_button(3).contains(x, y)) {
    g_frozen.store(!g_frozen.load());
    g_freeze_changed.store(true);
  } else if (data_button(4).contains(x, y)) {   // halve; past the narrowest, back to the widest the receiver allows
    const uint32_t half = g_run.span_hz / 2;
    request(ActionKind::span_hz, half >= kMinSpanHz ? half : UINT32_MAX);
  }
}

bool take_action(Action* action) {
  if (!action) return false;
  action->kind = static_cast<ActionKind>(g_action.exchange(0, std::memory_order_acq_rel));
  action->value = g_action_value.load();
  return action->kind != ActionKind::none;
}

bool channel_audio_active() { return false; }

bool process_command(const char* command, char* response, size_t size) {
  if (!command || !response || size == 0) return false;
  strlcpy(response, "RTL_VIS_OK", size);
  if (strcmp(command, "RTL_VIS STATUS") == 0) {
    snprintf(response, size, "RTL_VIS_STATUS active=%d view=%s source=%d frozen=%d presentation_fps=%.1f", active() ? 1 : 0,
             view_slug(view()), g_run.source_available ? 1 : 0, g_frozen.load() ? 1 : 0, static_cast<double>(g_fps));
  } else if (strcmp(command, "RTL_VIS NEXT") == 0) {
    step_view(1);
  } else if (strcmp(command, "RTL_VIS PREV") == 0) {
    step_view(-1);
  } else if (strcmp(command, "RTL_VIS CLOSE") == 0) {
    request(ActionKind::close);
  } else if (strcmp(command, "RTL_VIS FREEZE ON") == 0 || strcmp(command, "RTL_VIS FREEZE OFF") == 0) {
    g_frozen.store(strstr(command, " ON") != nullptr);
    g_freeze_changed.store(true);
  } else if (strncmp(command, "RTL_VIS OPEN", 12) == 0) {
    View requested{};
    if (command[12] == ' ') {
      if (!parse_view(command + 13, &requested) || !supported(requested)) {
        strlcpy(response, "RTL_VIS_ERROR unknown_view", size);
        return true;
      }
      g_view.store(static_cast<uint8_t>(requested));
      g_redraw.store(true);
    }
    strlcpy(response, "RTL_VIS_OPEN_REQUEST", size);
  } else if (strcmp(command, "RTL_VIS SELF_CHECK") == 0) {
    snprintf(response, size, "RTL_VIS_SELF_CHECK pass=%d", self_check() ? 1 : 0);
  } else {
    return false;
  }
  return true;
}

bool self_check() { return kPlot.y + kPlot.h <= kDataFooterY && controls_self_check() && rf_analysis::self_check(); }

}  // namespace orcsdr::visualizer

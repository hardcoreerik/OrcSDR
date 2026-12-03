#pragma once
// The SIGNAL screen of the Digital Voice dashboard: an RF analysis workspace where everything is visible at once. Draw-only; every number and
// every trace comes from a real measurement (PlotData is filled by digital_voice_app.cpp from the raw-IQ spectrum producer, the DMR decoder's
// diagnostics and the receiver's own counters). A value nobody measured is a dash or a message. Nothing is interpolated or invented.
//
// Layout (1280 x 720; the shared header and the tab bar are not ours):
//   spectrum card ........ real spectrum + scrolling waterfall of the raw 240 kS/s IQ, the selected channel marked at its true offset
//   three small cards .... LEVEL (the receiver's RF level history), SYMBOLS (4FSK decisions, or the raw discriminator while unlocked), I/Q SCOPE
//   right column ......... SIGNAL SUMMARY and DECODER / IQ DIAGNOSTICS
//
// No flicker: a graph is composed off screen (a PSRAM sprite) and pushed once; the waterfall rows are overwritten in place; nothing is
// cleared and redrawn on screen. Graphs repaint at most ten times a second and only when their data moved. Through a retune the last
// picture stays up, dimmed and marked RETUNING, and the waterfall carries on below a dashed line. Rows measured around another tuner centre
// stay dimmed: the frequency labels do not belong to them.
#include "digital_voice_dashboard_model.hpp"
#include "digital_voice_dashboard_paint.hpp"
#include "digital_voice_live_monitor.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <type_traits>
#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#include <esp_timer.h>
#else
#include <cstdlib>
#endif

namespace orcsdr::digital_voice_ui::signal_view {
using layout::Rect;
// Where a graph repaint spends its time (microseconds summed over repaints): the trace, the waterfall, the three small plots. RTL_DV SPEC prints them.
inline uint64_t g_prof_us[3] = {0, 0, 0};
inline uint32_t g_prof_n = 0;
inline uint32_t g_restart[4] = {0, 0, 0, 0};   // waterfall: [0] channel changes divided by a line, [1] history cleared (spectrum lost or another span), [2] first start, [3] unused
#if defined(ESP_PLATFORM)
inline uint64_t prof_now() { return static_cast<uint64_t>(esp_timer_get_time()); }
#else
inline uint64_t prof_now() { return 0; }
#endif
using namespace paint;
using live_monitor::PlotData;

constexpr Rect graph{20, 158, 850, 300};
constexpr Rect summary{882, 158, 378, 236};
constexpr Rect diag{882, 404, 378, 232};
constexpr int kBinPx = 3;                                       // 256 bins x 3 px = 768 px
constexpr int kPlotX = 96, kPlotW = static_cast<int>(live_monitor::hi_bins) * kBinPx;
constexpr Rect header{kPlotX, 166, kPlotW, 20};
constexpr Rect trace{kPlotX, 190, kPlotW, 100};
constexpr Rect freq_labels{kPlotX - 30, 292, 804, 20};
constexpr Rect waterfall{kPlotX, 314, kPlotW, 136};
constexpr int kRowPx = 1;                                       // one pixel per row: the waterfall scrolls in the finest step the display has
constexpr unsigned kRows = static_cast<unsigned>(waterfall.h / kRowPx);   // waterfall history: 136 rows
constexpr Rect small_card(unsigned i) { return {20 + static_cast<int>(i) * 287, 466, 276, 170}; }
constexpr Rect small_plot(unsigned i) { return {small_card(i).x + 10, small_card(i).y + 34, 256, 100}; }
// Floor and ceiling of the power axis, tenths of dBFS (the 8-bit ADC full scale: relative, not dBm at the antenna).
constexpr int kFloor = -950, kCeil = -150;
constexpr int kValueX = 206;                                    // value column of the right-hand panels (labels are at most 15 characters)

constexpr bool geometry_ok() {
  for (unsigned i = 0; i < 3; ++i) {
    if (!layout::inside(small_card(i), layout::kContent) || !layout::inside(small_plot(i), small_card(i))) return false;
    if (small_card(i).intersects(graph) || small_card(i).intersects(summary) || small_card(i).intersects(diag)) return false;
    for (unsigned j = i + 1; j < 3; ++j) if (small_card(i).intersects(small_card(j))) return false;
  }
  return layout::inside(graph, layout::kContent) && layout::inside(summary, layout::kContent) && layout::inside(diag, layout::kContent) &&
         layout::inside(header, graph) && layout::inside(trace, graph) && layout::inside(freq_labels, graph) && layout::inside(waterfall, graph) &&
         !graph.intersects(summary) && !graph.intersects(diag) && !summary.intersects(diag) &&
         !header.intersects(trace) && !trace.intersects(freq_labels) && !freq_labels.intersects(waterfall);
}
static_assert(geometry_ok(), "Signal layout");

inline Action touch(int, int) { return {}; }   // the screen has no controls of its own: it follows what the receiver is doing

// ---- measurements derived from the real spectrum frame (no invented numbers) ----
struct Channel {
  bool valid = false;
  int first = 0, last = 0;              // bin range of the selected channel inside the spectrum
  int mean_tenths = -1600, peak_tenths = -1600;
  int snr_tenths = 0;                   // channel mean above the analyser's noise floor
  int offset_hz = 0;                    // strongest bin in the channel, from the channel centre
  bool offset_valid = false;
};
inline int channel_width_hz(Protocol p) { return p == Protocol::nxdn48 ? 6250 : 12500; }
inline int bin_x(const PlotData& d, int64_t hz) {      // frequency -> x inside the plot, or -1 when outside the span
  if (!d.span_hz) return -1;
  const int64_t rel = hz - (static_cast<int64_t>(d.center_hz) - static_cast<int64_t>(d.span_hz) / 2);
  if (rel < 0 || rel >= static_cast<int64_t>(d.span_hz)) return -1;
  return kPlotX + static_cast<int>(rel * kPlotW / d.span_hz);
}
inline Channel measure(const PlotData& d, Protocol proto, bool spectrum_valid) {
  Channel c;
  if (!spectrum_valid || !d.span_hz || !d.channel_hz) return c;
  const double bin_hz = static_cast<double>(d.span_hz) / live_monitor::hi_bins;
  const double centre_bin = (static_cast<double>(d.channel_hz) - (static_cast<double>(d.center_hz) - d.span_hz / 2.0)) / bin_hz;
  const double half = channel_width_hz(proto) / 2.0 / bin_hz;
  c.first = std::max(0, static_cast<int>(std::floor(centre_bin - half)));
  c.last = std::min<int>(live_monitor::hi_bins - 1, static_cast<int>(std::ceil(centre_bin + half)));
  if (c.last <= c.first) return c;
  double lin = 0; int n = 0, best = -1600, best_bin = c.first;
  for (int i = c.first; i <= c.last; ++i) {
    lin += std::pow(10.0, d.spec_avg[i] / 100.0);
    ++n;
    if (d.spec_live[i] > best) { best = d.spec_live[i]; best_bin = i; }
  }
  c.mean_tenths = static_cast<int>(std::lround(100.0 * std::log10(lin / n + 1e-20)));
  c.peak_tenths = best;
  c.snr_tenths = std::max(0, c.mean_tenths - d.noise_tenths);
  // Only a clear carrier gives a trustworthy offset: the strongest bin must stand well above the floor.
  c.offset_valid = best - d.noise_tenths >= 100;
  c.offset_hz = static_cast<int>(std::lround((best_bin + 0.5 - centre_bin) * bin_hz));
  c.valid = true;
  return c;
}

// ---- the cards and the right-hand panels (retained widgets: Paint diff, slots chosen by the Dashboard) ----
enum Panel : unsigned { kFrame = 0, kSummary, kDiag, kPanelCount };
inline void db(char* b, size_t n, int tenths, const char* unit) {
  std::snprintf(b, n, "%s%d.%d %s", tenths < 0 ? "-" : "", std::abs(tenths) / 10, std::abs(tenths) % 10, unit);
}
inline void row(Paint& p, const char* k, const char* v, int y, Rect clip, uint16_t col = kWhite) {
  p.text(k, clip.x + 14, y, kMuted, 2, clip);
  p.text(v, clip.x + kValueX, y, col, 2, clip);
}
inline void panel(Paint& p, const Snapshot& s, const PlotData& d, const UiState&, bool spectrum_valid, unsigned id) {
  char b[48];
  switch (id) {
  case kFrame:
    p.card(graph);
    p.card(small_card(0)); p.card(small_card(1)); p.card(small_card(2));
    p.title("LEVEL (LIVE)", small_card(0).x + 12, small_card(0).y + 16, small_card(0));
    p.title("SYMBOLS", small_card(1).x + 12, small_card(1).y + 16, small_card(1));
    p.title("I / Q SCOPE", small_card(2).x + 12, small_card(2).y + 16, small_card(2));
    p.label("RF level, last 6 s", small_card(0).x + 12, small_card(0).y + 152, small_card(0));
    p.label("Scale +-1.0  240 kS/s", small_card(2).x + 12, small_card(2).y + 152, small_card(2));
    break;
  case kSummary: {
    p.card(summary);
    p.title("SIGNAL SUMMARY", summary.x + 14, summary.y + 20, summary);
    const bool lvl = s.relative_level_valid && live_monitor::running(s);
    if (lvl) db(b, sizeof(b), s.relative_level_tenths_db, "REL dB"); else std::snprintf(b, sizeof(b), "-- REL dB");
    p.text(b, summary.x + 14, summary.y + 50, lvl ? kWhite : kMuted, 3, summary);
    const Channel c = measure(d, s.protocol == Protocol::unknown ? Protocol::dmr : s.protocol, spectrum_valid);
    const int y0 = summary.y + 84, dy = 22;
    auto line = [&](int i, const char* k, bool ok, int tenths, const char* unit) {
      if (ok) db(b, sizeof(b), tenths, unit); else std::snprintf(b, sizeof(b), "--");
      row(p, k, b, y0 + i * dy, summary, ok ? kWhite : kMuted);
    };
    line(0, "PEAK", c.valid, c.peak_tenths, "dBFS");
    line(1, "AVERAGE", c.valid, c.mean_tenths, "dBFS");
    line(2, "NOISE FLOOR", spectrum_valid, d.noise_tenths, "dBFS");
    line(3, "CHANNEL SNR", c.valid, c.snr_tenths, "dB");
    std::snprintf(b, sizeof(b), "%.2f kHz", channel_width_hz(s.protocol == Protocol::unknown ? Protocol::dmr : s.protocol) / 1000.0);
    row(p, "CHANNEL BW", live_monitor::running(s) ? b : "--", y0 + 4 * dy, summary, live_monitor::running(s) ? kWhite : kMuted);
    if (d.cfo.valid) { std::snprintf(b, sizeof(b), "%+d Hz DEC", static_cast<int>(d.cfo.tenths / 10)); row(p, "FREQ OFFSET", b, y0 + 5 * dy, summary); }
    else if (c.valid && c.offset_valid) { std::snprintf(b, sizeof(b), "%+d Hz SPEC", c.offset_hz); row(p, "FREQ OFFSET", b, y0 + 5 * dy, summary); }
    else row(p, "FREQ OFFSET", "--", y0 + 5 * dy, summary, kMuted);
    row(p, "SAMPLE RATE", spectrum_valid ? "240 kS/s" : "--", y0 + 6 * dy, summary, spectrum_valid ? kWhite : kMuted);
    break; }
  case kDiag: {
    p.card(diag);
    p.title("DECODER / IQ DIAGNOSTICS", diag.x + 14, diag.y + 20, diag);
    const int y0 = diag.y + 50, dy = 22;
    auto cnt = [&](int i, const char* k, uint32_t v, bool valid) {
      std::snprintf(b, sizeof(b), valid ? "%lu" : "--", static_cast<unsigned long>(v));
      row(p, k, b, y0 + i * dy, diag, valid ? kWhite : kMuted);
    };
    cnt(0, "SYNC EVENTS", s.sync_count, s.diagnostics_valid);
    cnt(1, "INTEGRITY", s.integrity_frames, s.diagnostics_valid);
    cnt(2, "FEC CORRECTED", s.fec_corrected, s.diagnostics_valid);
    cnt(3, "CRC FAILURES", s.crc_failures, s.diagnostics_valid);
    std::snprintf(b, sizeof(b), "%lu", static_cast<unsigned long>(s.iq_drops));
    row(p, "IQ GAPS", b, y0 + 4 * dy, diag, s.iq_drops ? kAmber : kGreen);
    const bool f = d.metric_epoch == d.epoch && live_monitor::fresh(d.now_ms, d.metric_ms);
    if ((s.protocol == Protocol::p25_phase1 || s.protocol == Protocol::p25_phase2) && d.p25_valid) {
      std::snprintf(b, sizeof(b), "%s %u.%u %%", d.p25_cqpsk ? "CQPSK" : "C4FM", d.p25_lock_permille / 10, d.p25_lock_permille % 10);
      row(p, "P25 LOCK", b, y0 + 5 * dy, diag, d.p25_sync ? kGreen : kAmber);
      std::snprintf(b, sizeof(b), "%lu / %lu", static_cast<unsigned long>(d.p25_tsbk_good), static_cast<unsigned long>(d.p25_tsbk_failed));
      row(p, "TSBK OK / BAD", b, y0 + 6 * dy, diag, d.p25_tsbk_failed * 20u > d.p25_tsbk_good && d.p25_tsbk_good ? kAmber : kWhite);
      if (spectrum_valid) std::snprintf(b, sizeof(b), "%u.%u %%", d.clip_permille / 10, d.clip_permille % 10); else std::snprintf(b, sizeof(b), "--");
      row(p, "CLIPPING", b, y0 + 7 * dy, diag, spectrum_valid ? (d.clip_permille > 5 ? kAmber : kWhite) : kMuted);
      break;
    }
    if ((s.protocol == Protocol::nxdn48 || s.protocol == Protocol::nxdn96) && s.nxdn.cac_metrics_valid) {
      std::snprintf(b, sizeof(b), "%lu", static_cast<unsigned long>(s.nxdn.cac_crc_valid));
      row(p, "CAC CRC OK", b, y0 + 5 * dy, diag, kGreen);                 // NXDN: the decoder's own count
    } else {
      if (f && d.snr.valid) db(b, sizeof(b), d.snr.tenths, "dB"); else std::snprintf(b, sizeof(b), "--");
      row(p, "SLICER SNR", b, y0 + 5 * dy, diag, f && d.snr.valid ? kWhite : kMuted);
    }
    if (f && d.ber.valid) db(b, sizeof(b), d.ber.tenths, "%"); else std::snprintf(b, sizeof(b), "--");
    row(p, "BER PRE-FEC", b, y0 + 6 * dy, diag, f && d.ber.valid ? kWhite : kMuted);
    if (spectrum_valid) std::snprintf(b, sizeof(b), "%u.%u %%", d.clip_permille / 10, d.clip_permille % 10); else std::snprintf(b, sizeof(b), "--");
    row(p, "CLIPPING", b, y0 + 7 * dy, diag, spectrum_valid ? (d.clip_permille > 5 ? kAmber : kWhite) : kMuted);
    break; }
  default: break;
  }
}

// ---- the graphs (direct M5GFX drawing; bounded history) ----
inline uint16_t heat(int v) {                          // 0..255 -> dark blue, cyan, green, yellow, red (RGB565)
  v = std::clamp(v, 0, 255);
  if (v < 64) return static_cast<uint16_t>(v * 31 / 64);
  if (v < 128) return static_cast<uint16_t>(31 | ((v - 64) * 63 / 64 << 5));
  if (v < 192) return static_cast<uint16_t>((63 << 5) | (31 - (v - 128) * 31 / 64) | ((v - 128) * 31 / 64 << 11));
  return static_cast<uint16_t>((31 << 11) | ((255 - v) * 63 / 63 << 5));
}
inline uint16_t swap565(uint16_t c) { return static_cast<uint16_t>((c >> 8) | (c << 8)); }   // pushImage takes big-endian RGB565
inline uint16_t tone_half(uint16_t c) { return static_cast<uint16_t>((c >> 1) & 0x7BEF); }
inline int intensity(int tenths) { return std::clamp((tenths - kFloor) * 255 / (kCeil - kFloor), 0, 255); }
inline int ty(int tenths) {                            // power -> y inside the trace
  const int h = std::clamp((tenths - kFloor) * (trace.h - 1) / (kCeil - kFloor), 0, trace.h - 1);
  return trace.y + trace.h - 1 - h;
}

// Drawing target with an origin: a sprite (coordinates shifted so absolute screen coordinates still work) or the display itself.
struct Canvas {
  lgfx::LovyanGFX* g;
  int ox, oy;
  void fillRect(int x, int y, int w, int h, uint16_t c) { g->fillRect(x - ox, y - oy, w, h, c); }
  void drawFastHLine(int x, int y, int w, uint16_t c) { g->drawFastHLine(x - ox, y - oy, w, c); }
  void drawFastVLine(int x, int y, int h, uint16_t c) { g->drawFastVLine(x - ox, y - oy, h, c); }
  void drawLine(int x0, int y0, int x1, int y1, uint16_t c) { g->drawLine(x0 - ox, y0 - oy, x1 - ox, y1 - oy, c); }
  void drawPixel(int x, int y, uint16_t c) { g->drawPixel(x - ox, y - oy, c); }
  void text(const char* t, int x, int y, uint16_t c, int size = 2) {
    g->setFont(nullptr); g->setTextSize(size); g->setTextDatum(middle_left); g->setTextColor(c); g->drawString(t, x - ox, y - oy);
  }
};

class Plots {
  uint8_t* history_ = nullptr;                         // kRows x hi_bins (34 KiB, PSRAM), newest row at head_-1
  int16_t smooth_[live_monitor::hi_bins] = {};         // the cyan line: the live spectrum smoothed over a few frames (display only; the waterfall shows the raw bins)
  int16_t avg_[live_monitor::hi_bins] = {}, peak_[live_monitor::hi_bins] = {};   // the last frame drawn, so a held picture can be composed again
  uint8_t divider_[kRows] = {};                        // per history row: kLine = a channel change, kOldAxis = measured around another tuner centre
  static constexpr uint8_t kLine = 1, kOldAxis = 2;
  unsigned count_ = 0, head_ = 0;
  uint32_t seq_ = 0, center_ = 0, span_ = 0, channel_ = 0, rbw_ = 0, drawn_seq_ = 0, last_ms_ = 0, last_ok_ms_ = 0, drawn_sym_seq_ = 0;
  bool initialized_ = false, scanning_ = false, small_due_ = false;
  unsigned drawn_sym_kind_ = 99;
  PlotData* kept_ = nullptr;                           // PSRAM copy of what the small plots last showed, for a repaint during a hold without sprites
  bool kept_valid_ = false, kept_ok_ = false;
  static_assert(std::is_trivially_copyable_v<PlotData>);
  enum class Mode : uint8_t { none, live, held };
  Mode mode_ = Mode::none;
  uint64_t t_trace_ = 0;                               // microseconds the last trace composition took (profiling)
  unsigned wf_top_ = 0;                                // the waterfall sprite is a ring: this row of it is the newest (no scrolling, no copying)
  uint32_t cost_ms_ = 0;                               // smoothed milliseconds one graph repaint takes (paces the next one)
  uint32_t last_small_ms_ = 0;                        // the three small plots repaint at most ten times a second
  unsigned pending_ = 0;                               // waterfall rows added since the waterfall sprite was last brought up to date
  bool rebuild_ = true;                                // the waterfall sprite must be rebuilt from the history (reset, new stream, entry)
#if defined(ESP_PLATFORM)
  lgfx::LGFX_Sprite* spr_[5] = {};                     // the spectrum trace (768 x 100), the three small plots (256 x 100) and the waterfall (768 x 136), all PSRAM
  lgfx::LGFX_Sprite* sprite(unsigned i, int w, int h) {
    if (spr_[i]) return spr_[i];
    auto* s = new lgfx::LGFX_Sprite();
    s->setColorDepth(16);
    s->setPsram(true);
    if (!s->createSprite(w, h)) { delete s; return nullptr; }
    if (i == 4) rebuild_ = true;                        // a new waterfall sprite starts empty: fill it from the history
    return spr_[i] = s;
  }
#endif
  // A canvas for rect r: the sprite when there is one (composed off screen, pushed once), the display otherwise.
  Canvas open(lgfx::LovyanGFX& g, unsigned slot, Rect r) {
#if defined(ESP_PLATFORM)
    if (auto* s = sprite(slot, r.w, r.h)) return Canvas{s, r.x, r.y};
#else
    (void)slot; (void)r;
#endif
    return Canvas{&g, 0, 0};
  }
  void close(lgfx::LovyanGFX& g, unsigned slot, Rect r, const Canvas& c) {
#if defined(ESP_PLATFORM)
    if (c.g != &g && spr_[slot]) { spr_[slot]->pushSprite(&g, r.x, r.y); return; }
#else
    (void)g; (void)slot; (void)r; (void)c;
#endif
  }
  // The symbol and I/Q plots as they last were: from their sprites, or drawn again from the kept data where there are none.
  void restore_small(lgfx::LovyanGFX& g) {
#if defined(ESP_PLATFORM)
    if (spr_[2] && spr_[3]) {
      spr_[2]->pushSprite(&g, small_plot(1).x, small_plot(1).y);
      spr_[3]->pushSprite(&g, small_plot(2).x, small_plot(2).y);
      return;
    }
#endif
    if (kept_valid_) {
      draw_symbols(g, *kept_, drawn_sym_kind_);
      draw_iq(g, *kept_, kept_ok_);
      return;
    }
    for (unsigned i = 1; i < 3; ++i) {                       // no memory for a copy either: say why the plot is empty
      const Rect r = small_plot(i);
      g.fillRect(r.x, r.y, r.w, r.h, kBg);
      text(g, "RETUNING", r.x + 8, r.y + r.h / 2, kMuted);
    }
  }
  static void text(lgfx::LovyanGFX& g, const char* t, int x, int y, uint16_t c, int size = 2) {
    g.setFont(nullptr); g.setTextSize(size); g.setTextDatum(middle_left); g.setTextColor(c); g.drawString(t, x, y);
  }
  // Raw FM discriminator samples (no lock) and locked DMR symbol decisions are different things and are never mixed up.
  static bool raw_ok(const PlotData& d) {
    return d.symbol_valid && d.epoch == d.symbol_epoch && live_monitor::fresh(d.now_ms, d.symbol_ms) && d.symbol_protocol == Protocol::unknown && d.reference_count == 0 && d.symbol_count > 0;
  }
  static bool locked_ok(const Snapshot& s, const PlotData& d) {
    return live_monitor::symbols_ok(d, s.protocol == Protocol::unknown ? Protocol::dmr : s.protocol) && d.reference_count == 4;
  }
  // Hopping between channels: one waterfall cannot belong to one station then.
  static bool hopping(const Snapshot& s) {
    return s.discover_running || (!s.follow_active && !s.scan_on_hold && (s.scan.phase == ScanPhase::scanning || s.scan.phase == ScanPhase::settling));
  }
  static int symbol_y(const PlotData& d, int v, Rect r) {
    const int64_t e = std::max<int64_t>(1, d.extent_hz);
    const int64_t b = std::clamp<int64_t>(v, -e, e);
    return r.y + static_cast<int>((e - b) * (r.h - 1) / (2 * e));
  }

 public:
  static constexpr uint32_t kHoldMs = 2500;           // how long the last picture stays up without a spectrum
  bool ensure() {
    if (history_) return true;
#if defined(ESP_PLATFORM)
    history_ = static_cast<uint8_t*>(heap_caps_calloc(1, kRows * live_monitor::hi_bins, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    kept_ = static_cast<PlotData*>(heap_caps_calloc(1, sizeof(PlotData), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#else
    history_ = static_cast<uint8_t*>(std::calloc(1, kRows * live_monitor::hi_bins));
    kept_ = static_cast<PlotData*>(std::calloc(1, sizeof(PlotData)));
#endif
    return history_ != nullptr;
  }
  void release() {
    if (history_) {
#if defined(ESP_PLATFORM)
      heap_caps_free(history_);
#else
      std::free(history_);
#endif
      history_ = nullptr;
    }
#if defined(ESP_PLATFORM)
    heap_caps_free(kept_);
#else
    std::free(kept_);
#endif
    kept_ = nullptr;
#if defined(ESP_PLATFORM)
    for (auto*& s : spr_) { delete s; s = nullptr; }
#endif
    reset();
  }
  void reset() { wipe(); initialized_ = small_due_ = kept_valid_ = false; mode_ = Mode::none; drawn_seq_ = 0; last_ms_ = 0; last_ok_ms_ = 0; drawn_sym_kind_ = 99; }
  unsigned rows_held() const { return count_; }

  // True when the next draw() starts a new stream (or resumes after a held picture): the caller leaves its own repaints for
  // the following tick, so one UI tick does not carry the whole screen.
  bool relabel_pending(const PlotData& d) const {
    if (!initialized_ || count_ == 0 || !(live_monitor::spectrum_ok(d) && d.channel_hz != 0)) return false;
    return mode_ != Mode::live || center_ != d.center_hz || span_ != d.span_hz || channel_ != d.channel_hz;
  }
  bool holding() const { return mode_ == Mode::held; }

  // One call per UI tick. force = entry, a card repaint, or an overlay dismissal. Everything else is decided here from the data.
  void draw(lgfx::LovyanGFX& g, const Snapshot& s, const PlotData& d, bool force) {
    if (!history_) return;
    const bool ok = live_monitor::spectrum_ok(d) && d.channel_hz != 0;
    const bool hop = hopping(s);
    // A retune leaves a gap without a spectrum (the receiver discards blocks while the tuner settles). The last picture stays
    // up, marked, for a short while; only a longer loss of the spectrum clears it.
    const bool hold = !ok && count_ != 0 && live_monitor::running(s) && static_cast<uint32_t>(d.now_ms - last_ok_ms_) < kHoldMs;
    const Mode mode = ok ? Mode::live : hold ? Mode::held : Mode::none;
    if (mode == Mode::none && count_ != 0) { ++g_restart[1]; wipe(); }
    const bool stream_changed = ok && (count_ == 0 || center_ != d.center_hz || span_ != d.span_hz || channel_ != d.channel_hz);
    if (stream_changed) {
      if (count_ != 0 && span_ != d.span_hz) { ++g_restart[1]; wipe(); }      // another span: the old rows do not fit this axis
      if (count_ != 0 && center_ != d.center_hz) { for (auto& f : divider_) f |= kOldAxis; rebuild_ = true; }   // the labels move, these rows do not
      if (count_ != 0) { ++g_restart[0]; push_row(nullptr); }                  // another channel: a dashed line divides old rows from new
      else ++g_restart[2];
      center_ = d.center_hz; span_ = d.span_hz; channel_ = d.channel_hz; rbw_ = d.rbw_hz;
    }
    if (ok) {
      last_ok_ms_ = d.now_ms;
      if (stream_changed || seq_ != d.spectrum_seq) {
        push_row(d.spec_live.data());
        seq_ = d.spectrum_seq;
        for (unsigned i = 0; i < live_monitor::hi_bins; ++i) {         // smoothing: 60 percent of the way to the new value, restarted with every new stream
          smooth_[i] = stream_changed ? d.spec_live[i] : static_cast<int16_t>(smooth_[i] + (d.spec_live[i] - smooth_[i]) * 3 / 5);
          avg_[i] = d.spec_avg[i];
          peak_[i] = d.spec_peak[i];
        }
      }
    }
    // Graphs repaint at most about twenty times a second, and never faster than the last repaint took plus a little: a slow unit (more
    // background load) then repaints at a steady pace instead of alternating between one and two new rows per push.
    const bool due = static_cast<uint32_t>(d.now_ms - last_ms_) >= std::max<uint32_t>(45u, cost_ms_ + 12u);
    const bool state_moved = force || stream_changed || mode != mode_ || hop != scanning_;
    const bool new_row = ok && seq_ != drawn_seq_;
    const unsigned kind = locked_ok(s, d) ? 2 : raw_ok(d) ? 1 : 0;
    const bool sym_moved = mode != Mode::held && (kind != drawn_sym_kind_ || (kind != 0 && d.symbol_seq != drawn_sym_seq_));
    if ((mode == Mode::held) != (mode_ == Mode::held)) rebuild_ = true;       // the waterfall is dimmed for a held picture, and restored after it
    mode_ = mode; scanning_ = hop; initialized_ = true;
    if (!(state_moved || small_due_ || (due && (new_row || sym_moved || (s.rf_trace_on && live_monitor::running(s)))))) return;
    const uint64_t t0 = prof_now();
    t_trace_ = 0;
    if (state_moved || new_row) draw_spectrum(g, s, hop, state_moved);
    const uint64_t t1 = prof_now();
    // The first picture of a new stream already repaints the labels, the trace and the waterfall: the small plots follow one tick later.
    const bool defer = stream_changed && !force;
    if (defer) small_due_ = true;
    else if (state_moved || small_due_ || sym_moved || static_cast<uint32_t>(d.now_ms - last_small_ms_) >= 200u) {   // diagnostics: five times a second is enough
      draw_level(g, s);
      if (mode_ != Mode::held) {                                       // while held, the symbols and the scope keep their last picture too
        draw_symbols(g, d, kind);
        draw_iq(g, d, ok);
        drawn_sym_seq_ = d.symbol_seq;
        drawn_sym_kind_ = kind;
        if (kept_) { *kept_ = d; kept_ok_ = ok; kept_valid_ = true; }
      } else if (force) {                                              // the cards were repainted during the hold: put the pictures back
        restore_small(g);
      }
      last_small_ms_ = d.now_ms;
      small_due_ = false;
    }
    const uint64_t t2 = prof_now();
    cost_ms_ = (cost_ms_ * 3u + static_cast<uint32_t>((t2 - t0) / 1000u)) / 4u;      // smoothed repaint cost (0 off the device)
    g_prof_us[0] += t_trace_; g_prof_us[1] += (t1 - t0) - t_trace_; g_prof_us[2] += t2 - t1; ++g_prof_n;
    drawn_seq_ = seq_;
    last_ms_ = d.now_ms;
  }

 private:
  void wipe() { count_ = head_ = 0; pending_ = 0; rebuild_ = true; }
  void push_row(const int16_t* live) {                     // nullptr: the dividing line of a channel change
    uint8_t* r = history_ + static_cast<size_t>(head_) * live_monitor::hi_bins;
    for (unsigned i = 0; i < live_monitor::hi_bins; ++i) r[i] = live ? static_cast<uint8_t>(intensity(live[i])) : 0u;
    divider_[head_] = live ? 0u : kLine;
    head_ = (head_ + 1) % kRows;
    count_ = std::min(count_ + 1, kRows);
    ++pending_;
  }
  static int stream_x(uint32_t center, uint32_t span, int64_t hz) {
    PlotData axis{};
    axis.center_hz = center; axis.span_hz = span;
    return bin_x(axis, hz);
  }

  void draw_spectrum(lgfx::LovyanGFX& g, const Snapshot& s, bool hop, bool statics) {
    const Protocol proto = s.protocol == Protocol::unknown ? Protocol::dmr : s.protocol;
    const bool held = mode_ == Mode::held, shown = mode_ != Mode::none;
    if (statics) {                                           // the labels around the plot: only when the stream or the layout changed
      g.fillRect(graph.x + 2, graph.y + 2, 90, graph.h - 4, kPanel);                       // power axis column
      g.fillRect(freq_labels.x, freq_labels.y, freq_labels.w, freq_labels.h, kPanel);
      g.fillRect(header.x, header.y, header.w, header.h, kPanel);
      for (int t = -100; t <= -20; t += 20) {
        char b[12]; std::snprintf(b, sizeof(b), "%d", t);
        g.setFont(nullptr); g.setTextSize(2); g.setTextDatum(middle_left); g.setTextColor(kMuted);
        g.drawString(b, kPlotX - 8 - static_cast<int>(g.textWidth(b)), ty(t * 10));
      }
      text(g, "dBFS", graph.x + 10, header.y + 10, kCyan);
      if (shown) {
        char b[96];
        std::snprintf(b, sizeof(b), "TUNER %.4f MHz  SPAN %u kHz  RBW %u Hz  CH %.4f MHz", center_ / 1e6, static_cast<unsigned>(span_ / 1000), static_cast<unsigned>(rbw_), channel_ / 1e6);
        text(g, b, header.x, header.y + 10, kMuted);
        for (int i = 0; i <= 8; i += 2) {
          const int x = trace.x + i * (trace.w - 1) / 8;
          const int64_t hz = static_cast<int64_t>(center_) - static_cast<int64_t>(span_) / 2 + static_cast<int64_t>(span_) * i / 8;
          std::snprintf(b, sizeof(b), "%.3f", static_cast<double>(hz) / 1e6);
          g.setFont(nullptr); g.setTextSize(2); g.setTextDatum(middle_left); g.setTextColor(kMuted);
          const int tw = static_cast<int>(g.textWidth(b));
          g.drawString(b, std::clamp(x - tw / 2, graph.x + 4, graph.x + graph.w - 4 - tw), freq_labels.y + 10);
        }
      }
    }
    // The trace is composed off screen and pushed once.
    const uint64_t tt0 = prof_now();
    Canvas c = open(g, 0, trace);
    c.fillRect(trace.x, trace.y, trace.w, trace.h, kBg);
    if (!shown) {
      c.text(hop ? "SCANNING: NO SINGLE-CHANNEL SPECTRUM" : "NO SPECTRUM (NO FRESH IQ FOR THIS CHANNEL)", kPlotX + 16, trace.y + 30, kAmber);
      c.text(hop ? "The waterfall restarts at every channel change." : "Start FOLLOW, HOLD a channel, or SCAN.", kPlotX + 16, trace.y + 62, kMuted);
      close(g, 0, trace, c);
      if (statics) g.fillRect(waterfall.x, waterfall.y, waterfall.w, waterfall.h, kBg);
      return;
    }
    auto tone = [&](uint16_t col) { return held ? tone_half(col) : col; };   // held picture: half brightness
    for (int t = -100; t <= -20; t += 20) c.drawFastHLine(trace.x, ty(t * 10), trace.w, kEdge);
    for (int i = 0; i <= 8; ++i) c.drawFastVLine(trace.x + i * (trace.w - 1) / 8, trace.y, trace.h, kEdge);
    int prev_y = -1;
    for (unsigned i = 0; i < live_monitor::hi_bins; ++i) {   // averaged power as filled bars, the live power as a cyan line, the slow peak hold as amber dots
      const int x = trace.x + static_cast<int>(i) * kBinPx;
      const int ya = ty(avg_[i]);
      c.fillRect(x, ya, kBinPx, trace.y + trace.h - ya, tone(kSelected));
      const int yl = ty(smooth_[i]);
      if (prev_y >= 0) c.drawLine(x - kBinPx, prev_y, x, yl, tone(kCyan)); else c.drawPixel(x, yl, tone(kCyan));
      prev_y = yl;
      c.drawPixel(x + 1, ty(peak_[i]), tone(kAmber));
    }
    const int half = channel_width_hz(proto) / 2;           // the selected channel (amber edges, white centre) and the true tuner centre (dim)
    const int xl = stream_x(center_, span_, static_cast<int64_t>(channel_) - half), xr = stream_x(center_, span_, static_cast<int64_t>(channel_) + half);
    const int xc = stream_x(center_, span_, channel_), xt = stream_x(center_, span_, center_);
    for (int y = trace.y; y < trace.y + trace.h; y += 6) {
      if (xl >= 0) c.drawFastVLine(xl, y, 3, tone(kAmber));
      if (xr >= 0) c.drawFastVLine(xr, y, 3, tone(kAmber));
    }
    if (xc >= 0) c.drawFastVLine(xc, trace.y, trace.h, tone(kWhite));
    if (xt >= 0) for (int y = trace.y; y < trace.y + trace.h; y += 8) c.drawFastVLine(xt, y, 2, kMuted);
    if (held) {
      c.fillRect(trace.x + trace.w - 150, trace.y + 6, 144, 26, kBg);
      c.text("RETUNING", trace.x + trace.w - 126, trace.y + 19, kAmber);
    }
    t_trace_ = prof_now() - tt0;
    close(g, 0, trace, c);
    // The waterfall. On the device it lives in a sprite: a new frame scrolls it down two pixels, writes the newest row at the top and pushes the
    // sprite once (a handful of milliseconds, nothing blanked on screen). Off the device (host tests) every row is overwritten in place.
    const int mx0 = xl >= 0 ? xl - waterfall.x : -1, mx1 = xr >= 0 ? xr - waterfall.x : -1;
    uint16_t line[live_monitor::hi_bins * kBinPx];
    auto make_line = [&](unsigned age) {
      const unsigned at = (head_ + kRows - 1 - age) % kRows;
      const uint8_t* src = history_ + static_cast<size_t>(at) * live_monitor::hi_bins;
      if (divider_[at] & kLine) {                                      // a channel change: a dashed line across the waterfall
        for (int x = 0; x < kPlotW; ++x) line[x] = swap565((x / 8) & 1 ? kBg : kMuted);
        return;
      }
      const bool old_axis = (divider_[at] & kOldAxis) != 0;
      for (unsigned i = 0; i < live_monitor::hi_bins; ++i) {
        const uint16_t col = swap565(held || old_axis ? tone_half(heat(src[i])) : heat(src[i]));
        for (int k = 0; k < kBinPx; ++k) line[i * kBinPx + k] = col;
      }
      if (old_axis) return;                                                     // the channel's edges mark the new axis only
      const uint16_t edge = swap565(held ? tone_half(kAmber) : kAmber);         // the selected channel's edges ride along with every row
      if (mx0 >= 0 && mx0 < kPlotW) line[mx0] = edge;
      if (mx1 >= 0 && mx1 < kPlotW) line[mx1] = edge;
    };
#if defined(ESP_PLATFORM)
    if (auto* w = sprite(4, kPlotW, waterfall.h)) {
      if (rebuild_) {
        w->fillRect(0, 0, kPlotW, waterfall.h, kBg);
        wf_top_ = 0;
        for (unsigned r = 0; r < count_; ++r) { make_line(r); w->pushImage(0, static_cast<int>(r) * kRowPx, kPlotW, kRowPx, line); }
      } else if (pending_) {
        const unsigned n = std::min(pending_, count_);
        for (unsigned k = n; k-- > 0;) {                          // oldest of the new rows first: the newest ends up on top
          wf_top_ = (wf_top_ + kRows - 1) % kRows;
          make_line(k);
          w->pushImage(0, static_cast<int>(wf_top_) * kRowPx, kPlotW, kRowPx, line);
        }
      }
      pending_ = 0; rebuild_ = false;
      // The ring goes to the display in two pieces (newest row to the end, then the wrap-around): no copy inside the sprite.
      const uint16_t* buf = static_cast<const uint16_t*>(w->getBuffer());
      const int top_rows = static_cast<int>(kRows - wf_top_);
      g.pushImage(waterfall.x, waterfall.y, kPlotW, top_rows, buf + static_cast<size_t>(wf_top_) * kPlotW);
      if (wf_top_) g.pushImage(waterfall.x, waterfall.y + top_rows, kPlotW, static_cast<int>(wf_top_), buf);
      return;
    }
#endif
    for (unsigned r = 0; r < kRows; ++r) {
      if (r < count_) {
        make_line(r);
        g.pushImage(waterfall.x, waterfall.y + static_cast<int>(r) * kRowPx, kPlotW, kRowPx, line);
      } else if (statics || r == count_) {                  // rows nobody measured yet: blank them once (or as the history first grows)
        g.fillRect(waterfall.x, waterfall.y + static_cast<int>(r) * kRowPx, kPlotW, kRowPx, kBg);
      }
    }
    pending_ = 0; rebuild_ = false;
  }

  // LEVEL: the receiver's own relative RF level, the last 64 tenths of a second (see Snapshot::follow_trace). Real data, scaled -60..0 dB.
  void draw_level(lgfx::LovyanGFX& g, const Snapshot& s) {
    const Rect r = small_plot(0);
    Canvas c = open(g, 1, r);
    c.fillRect(r.x, r.y, r.w, r.h, kBg);
    for (int k = 0; k <= 5; ++k) c.drawFastHLine(r.x, r.y + k * (r.h - 1) / 5, r.w, kEdge);
    if (!(s.rf_trace_on && live_monitor::running(s))) {
      c.text("NOT SAMPLING", r.x + 8, r.y + r.h / 2, kMuted);
    } else {
      const int bw = std::max(1, r.w / static_cast<int>(Snapshot::kFollowTrace));
      int px = -1, py = -1;
      for (size_t i = 0; i < Snapshot::kFollowTrace; ++i) {
        if (!s.follow_trace[i]) { px = -1; continue; }
        const int x = r.x + static_cast<int>(i) * bw, y = r.y + r.h - 1 - s.follow_trace[i] * (r.h - 1) / 255;
        if (px >= 0) c.drawLine(px, py, x, y, kGreen);
        px = x; py = y;
      }
    }
    close(g, 1, r, c);
  }
  void draw_symbols(lgfx::LovyanGFX& g, const PlotData& d, unsigned kind) {
    const Rect r = small_plot(1);
    Canvas c = open(g, 2, r);
    c.fillRect(r.x, r.y, r.w, r.h, kBg);
    if (kind == 0) {
      c.text("NOT LOCKED", r.x + 8, r.y + r.h / 2, kMuted);
    } else {
      if (kind == 2) for (unsigned i = 0; i < 4; ++i) c.drawFastHLine(r.x, symbol_y(d, d.reference[i], r), r.w, kEdge);
      else c.drawFastHLine(r.x, r.y + r.h / 2, r.w, kEdge);
      for (unsigned i = 0; i < d.symbol_count; ++i) {
        const int x = r.x + static_cast<int>(i) * (r.w - 3) / std::max(1, static_cast<int>(d.symbol_count) - 1);
        c.fillRect(x, symbol_y(d, d.deviation[i], r) - 1, 2, 2, kind == 2 ? kGreen : kCyan);
      }
      c.text(kind == 2 ? "4FSK DECISIONS" : "RAW DISC (NO LOCK)", r.x + 4, r.y + 8, kMuted, 1);
    }
    close(g, 2, r, c);
  }
  void draw_iq(lgfx::LovyanGFX& g, const PlotData& d, bool ok) {
    const Rect r = small_plot(2);
    Canvas c = open(g, 3, r);
    c.fillRect(r.x, r.y, r.w, r.h, kBg);
    c.drawFastHLine(r.x, r.y + r.h / 2, r.w, kEdge);
    for (int k = 1; k < 4; ++k) c.drawFastVLine(r.x + k * r.w / 4, r.y, r.h, kEdge);
    if (!ok || !d.iq_count) {
      c.text("NO FRESH IQ", r.x + 8, r.y + r.h / 2 - 14, kMuted);
    } else {
      auto yv = [&](int v) { return r.y + r.h / 2 - v * (r.h / 2 - 2) / 127; };
      const unsigned n = d.iq_count;
      for (unsigned i = 2; i < n; i += 2) {                    // every other point: 127 segments are plenty for 256 pixels
        const int x0 = r.x + static_cast<int>(i - 2) * (r.w - 1) / (static_cast<int>(n) - 1), x1 = r.x + static_cast<int>(i) * (r.w - 1) / (static_cast<int>(n) - 1);
        c.drawLine(x0, yv(d.iq_i[i - 2]), x1, yv(d.iq_i[i]), kCyan);
        c.drawLine(x0, yv(d.iq_q[i - 2]), x1, yv(d.iq_q[i]), kAmber);
      }
      c.text("I", r.x + 4, r.y + 8, kCyan, 1);
      c.text("Q", r.x + 16, r.y + 8, kAmber, 1);
    }
    close(g, 3, r, c);
  }
};

}  // namespace orcsdr::digital_voice_ui::signal_view

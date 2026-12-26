#pragma once
// Live graphs of the 480x480 Digital Voice dashboard: spectrum, waterfall, RF level, symbols and the I/Q scope. Same data, same rules
// and same retune behaviour as the 1280x720 screen (signal_view::Plots): real measurements only, the last picture stays up through a
// retune, a dashed line divides two channels. Every graph is composed in one PSRAM canvas and pushed once. A repaint never takes more
// than about a quarter of the UI loop, because the decoders share this chip.
#include "digital_voice_compact_paint.hpp"
#include "digital_voice_live_common.hpp"
#include "digital_voice_live_monitor.hpp"
#include "digital_voice_signal_view.hpp"

#include <esp_heap_caps.h>

#include <algorithm>
#include <cmath>
#include <new>

namespace orcsdr::digital_voice_ui::compact {

using live_monitor::PlotData;

class Graphs {
 public:
  static constexpr int kBins = static_cast<int>(live_monitor::hi_bins);
  Graphs() = default;
  Graphs(const Graphs&) = delete;
  Graphs& operator=(const Graphs&) = delete;
  ~Graphs() { release(); }

  void release() {
    delete canvas_;
    canvas_ = nullptr;
    heap_caps_free(history_);
    history_ = nullptr;
    reset();
  }
  void reset() {
    count_ = head_ = 0;
    mode_ = Mode::none;
    seq_ = drawn_seq_ = drawn_symbol_seq_ = 0;
    drawn_kind_ = 99;
  }
  bool shown() const { return mode_ != Mode::none; }
  uint32_t center() const { return center_; }
  uint32_t span() const { return span_; }
  uint32_t channel() const { return channel_; }
  uint32_t rbw() const { return rbw_; }

  // Takes the newest frame into the history. Call every tick while a page with a spectrum is up, even when it is covered.
  void feed(const Snapshot& s, const PlotData& d) {
    if (!history_) {
      history_ = static_cast<uint8_t*>(heap_caps_calloc(kRows, kBins, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (!history_) return;
    }
    const bool ok = live_monitor::spectrum_ok(d) && d.channel_hz != 0;
    const bool hold = !ok && count_ != 0 && live_monitor::running(s) && d.now_ms - last_ok_ms_ < kHoldMs;
    const Mode mode = ok ? Mode::live : hold ? Mode::held : Mode::none;
    if (mode == Mode::none && count_ != 0) {
      ++signal_view::g_restart[1];
      count_ = head_ = 0;
    }
    if (mode != mode_) moved_ = true;
    mode_ = mode;
    if (!ok) return;
    last_ok_ms_ = d.now_ms;
    const bool changed = count_ == 0 || center_ != d.center_hz || span_ != d.span_hz || channel_ != d.channel_hz;
    if (changed) {
      moved_ = true;
      if (count_ != 0 && span_ != d.span_hz) {        // another span: the old rows do not fit this axis
        ++signal_view::g_restart[1];
        count_ = head_ = 0;
      }
      if (center_ != d.center_hz)
        for (auto& f : flags_) f |= kOldAxis;         // the labels move, these rows do not
      if (count_ != 0) {
        ++signal_view::g_restart[0];
        push_row(nullptr);
      } else {
        ++signal_view::g_restart[2];
      }
      center_ = d.center_hz;
      span_ = d.span_hz;
      channel_ = d.channel_hz;
      rbw_ = d.rbw_hz;
    }
    if (!changed && seq_ == d.spectrum_seq) return;
    seq_ = d.spectrum_seq;
    push_row(d.spec_live.data());
    for (int i = 0; i < kBins; ++i) {
      live_[i] = changed ? d.spec_live[i] : static_cast<int16_t>(live_[i] + (d.spec_live[i] - live_[i]) * 3 / 5);
      avg_[i] = d.spec_avg[i];
      peak_[i] = d.spec_peak[i];
    }
  }

  // True when the spectrum and waterfall are due. Paced by what the last repaint cost.
  bool spectrum_due(uint32_t now, bool force) {
    const bool due = now - last_ms_ >= std::max<uint32_t>(66u, cost_ms_ * 4u);
    if (!(force || moved_ || (due && (seq_ != drawn_seq_ || (mode_ == Mode::none && now - last_ms_ >= 200u))))) return false;
    moved_ = false;
    drawn_seq_ = seq_;
    last_ms_ = now;
    return true;
  }
  void note_cost(uint32_t ms) { cost_ms_ = (cost_ms_ * 3u + ms) / 4u; }

  // LIVE: bars of the live spectrum with the tuned frequency marked, or the RF level strip while there is no spectrum.
  void live_spectrum(const Snapshot& s, const cui::Rect& trace, const cui::Rect& waterfall) {
    Canvas c = open(trace);
    if (mode_ == Mode::none) {
      paint::Paint p{*c.g};
      const int left = c.x(0) + (trace.w % static_cast<int>(Snapshot::kFollowTrace)) / 2;
      (void)live_common::rf_trace(p, s, {left, c.y(0), trace.w, trace.h}, s.rf_trace_on && live_monitor::running(s));
      close(c);
      Canvas w = open(waterfall);
      label(w, "NO WATERFALL", 8, waterfall.h / 2, kMuted);
      close(w);
      return;
    }
    grid(c);
    for (int x = 0; x < trace.w; ++x) {
      const int y = level_y(live_[x * kBins / trace.w], trace.h);
      c.g->drawFastVLine(c.x(x), c.y(y), trace.h - y, tone(kGreen));
    }
    uint32_t tuned = s.has_frequency ? s.frequency_hz : channel_;
    if (const int x = x_of(tuned, trace.w); x >= 0) c.g->drawFastVLine(c.x(x), c.y(0), trace.h, tone(kAmber));
    retuning(c);
    close(c);
    draw_waterfall(waterfall, -1, -1);
  }

  // SIGNAL: averaged power as bars, live power as a line, peak hold as dots, the channel's edges and centre, the tuner centre.
  void signal_spectrum(const Snapshot& s, const cui::Rect& trace, const cui::Rect& waterfall) {
    const uint64_t t0 = signal_view::prof_now();
    Canvas c = open(trace);
    if (mode_ == Mode::none) {
      const bool hop = s.discover_running || (!s.follow_active && !s.scan_on_hold &&
                                              (s.scan.phase == ScanPhase::scanning || s.scan.phase == ScanPhase::settling));
      label(c, hop ? "SCANNING: NO SINGLE-CHANNEL SPECTRUM" : "NO SPECTRUM (NO FRESH IQ FOR THIS CHANNEL)", 8, 26, kAmber);
      label(c, hop ? "The waterfall restarts at every channel change." : "Start FOLLOW, HOLD a channel, or SCAN.", 8, 50, kMuted);
      close(c);
      close(open(waterfall));
      return;
    }
    grid(c);
    int previous = -1;
    for (int x = 0; x < trace.w; ++x) {
      const int bin = x * kBins / trace.w;
      const int a = level_y(avg_[bin], trace.h), l = level_y(live_[bin], trace.h);
      c.g->drawFastVLine(c.x(x), c.y(a), trace.h - a, tone(kSelected));
      if (previous >= 0) c.g->drawLine(c.x(x - 1), c.y(previous), c.x(x), c.y(l), tone(kCyan));
      previous = l;
      if (x % 2) c.g->drawPixel(c.x(x), c.y(level_y(peak_[bin], trace.h)), tone(kAmber));
    }
    const int half = signal_view::channel_width_hz(s.protocol == Protocol::unknown ? Protocol::dmr : s.protocol) / 2;
    const int left = x_of(static_cast<int64_t>(channel_) - half, trace.w), right = x_of(static_cast<int64_t>(channel_) + half, trace.w);
    const int middle = x_of(channel_, trace.w), tuner = x_of(center_, trace.w);
    for (int y = 0; y < trace.h; y += 6) {
      if (left >= 0) c.g->drawFastVLine(c.x(left), c.y(y), 3, tone(kAmber));
      if (right >= 0) c.g->drawFastVLine(c.x(right), c.y(y), 3, tone(kAmber));
      if (tuner >= 0 && y % 12 == 0) c.g->drawFastVLine(c.x(tuner), c.y(y), 2, kMuted);
    }
    if (middle >= 0) c.g->drawFastVLine(c.x(middle), c.y(0), trace.h, tone(kWhite));
    retuning(c);
    close(c);
    const uint64_t t1 = signal_view::prof_now();
    draw_waterfall(waterfall, left, right);
    signal_view::g_prof_us[0] += t1 - t0;
    signal_view::g_prof_us[1] += signal_view::prof_now() - t1;
    ++signal_view::g_prof_n;
  }

  // The small graphs follow at most five times a second; new symbols or a repainted page bring them forward.
  bool small_due(const Snapshot& s, const PlotData& d, uint32_t now, bool force) {
    const unsigned kind = symbol_kind(s, d);
    const bool symbols = kind != drawn_kind_ || (kind != 0 && d.symbol_seq != drawn_symbol_seq_);
    if (!force && now - last_small_ms_ < (symbols ? 100u : 200u)) return false;
    last_small_ms_ = now;
    drawn_kind_ = kind;
    drawn_symbol_seq_ = d.symbol_seq;
    return true;
  }
  bool held() const { return mode_ == Mode::held; }

  void level(const Snapshot& s, const cui::Rect& r) {
    Canvas c = open(r);
    for (int k = 0; k <= 5; ++k) c.g->drawFastHLine(c.x(0), c.y(k * (r.h - 1) / 5), r.w, kEdge);
    if (!(s.rf_trace_on && live_monitor::running(s))) {
      label(c, "NOT SAMPLING", 8, r.h / 2, kMuted);
    } else {
      constexpr int kSamples = static_cast<int>(Snapshot::kFollowTrace);
      int px = -1, py = 0;
      for (int i = 0; i < kSamples; ++i) {
        if (!s.follow_trace[i]) {
          px = -1;
          continue;
        }
        const int x = i * (r.w - 1) / (kSamples - 1), y = r.h - 1 - s.follow_trace[i] * (r.h - 1) / 255;
        if (px >= 0) c.g->drawLine(c.x(px), c.y(py), c.x(x), c.y(y), kGreen);
        px = x;
        py = y;
      }
    }
    close(c);
  }
  // Raw discriminator samples (no lock) and locked symbol decisions are different things and never mixed up.
  void symbols(const Snapshot& s, const PlotData& d, const cui::Rect& r) {
    const unsigned kind = symbol_kind(s, d);
    Canvas c = open(r);
    c.g->drawRect(c.x(0), c.y(0), r.w, r.h, kEdge);
    if (kind == 0) {
      label(c, held() ? "RETUNING" : "NOT LOCKED", 8, r.h / 2, kMuted);
    } else {
      const int64_t extent = std::max<int64_t>(1, d.extent_hz);
      const auto y_of = [&](int v) {
        return 16 + static_cast<int>((extent - std::clamp<int64_t>(v, -extent, extent)) * (r.h - 20) / (2 * extent));
      };
      if (kind == 1) c.g->drawFastHLine(c.x(1), c.y(y_of(0)), r.w - 2, kEdge);
      else
        for (unsigned i = 0; i < d.reference_count; ++i) c.g->drawFastHLine(c.x(1), c.y(y_of(d.reference[i])), r.w - 2, kEdge);
      const int last = std::max(1, static_cast<int>(d.symbol_count) - 1);
      for (int i = 0; i < d.symbol_count; ++i)
        c.g->fillRect(c.x(2 + i * (r.w - 6) / last), c.y(y_of(d.deviation[i])), 2, 2, kind == 2 ? kGreen : kCyan);
      label(c, kind == 2 ? "4FSK DECISIONS" : "RAW DISC (NO LOCK)", 4, 8, kMuted);
    }
    close(c);
  }
  void iq(const PlotData& d, const cui::Rect& r) {
    Canvas c = open(r);
    c.g->drawFastHLine(c.x(0), c.y(r.h / 2), r.w, kEdge);
    for (int k = 1; k < 4; ++k) c.g->drawFastVLine(c.x(k * r.w / 4), c.y(0), r.h, kEdge);
    if (mode_ != Mode::live || d.iq_count < 4) {
      label(c, held() ? "RETUNING" : "NO FRESH IQ", 8, r.h / 2 - 14, kMuted);
    } else {
      const int n = std::min<int>(d.iq_count, live_monitor::iq_points);
      const auto y_of = [&](int v) { return r.h / 2 - v * (r.h / 2 - 2) / 127; };
      for (int i = 2; i < n; i += 2) {
        const int x0 = c.x((i - 2) * (r.w - 1) / (n - 1)), x1 = c.x(i * (r.w - 1) / (n - 1));
        c.g->drawLine(x0, c.y(y_of(d.iq_i[i - 2])), x1, c.y(y_of(d.iq_i[i])), kCyan);
        c.g->drawLine(x0, c.y(y_of(d.iq_q[i - 2])), x1, c.y(y_of(d.iq_q[i])), kAmber);
      }
      label(c, "I", 4, 8, kCyan);
      label(c, "Q", 14, 8, kAmber);
    }
    close(c);
  }
  // SCAN: the RF level strip; `reason` (why a control is off) covers its top line.
  void scan_strip(const Snapshot& s, const cui::Rect& r, const char* reason) {
    Canvas c = open(r);
    paint::Paint p{*c.g};
    (void)live_common::rf_trace(p, s, {c.x(0), c.y(0), r.w, r.h}, s.rf_trace_on && live_common::scan_is_running(s));
    if (reason[0]) {
      c.g->fillRect(c.x(0), c.y(0), r.w, 18, kPanel);
      label(c, reason, 6, 9, kAmber);
    }
    close(c);
  }

 private:
  enum class Mode : uint8_t { none, live, held };
  static constexpr unsigned kRows = 68;                // the taller of the two waterfalls, one pixel a row
  static constexpr uint32_t kHoldMs = signal_view::Plots::kHoldMs;
  static constexpr uint8_t kLine = 1, kOldAxis = 2;
  static constexpr int kCanvasW = cui::kWidth, kCanvasH = 104;   // the largest graph of each direction

  // Graph coordinates to the canvas, or to the display when there was no memory for one.
  struct Canvas {
    lgfx::LovyanGFX* g;
    cui::Rect r;
    bool offscreen;
    int x(int v) const { return offscreen ? v : r.x + v; }
    int y(int v) const { return offscreen ? v : r.y + v; }
  };
  Canvas open(const cui::Rect& r) {
    if (!canvas_) {
      canvas_ = new (std::nothrow) lgfx::LGFX_Sprite();
      if (canvas_) {
        canvas_->setColorDepth(16);
        canvas_->setPsram(true);
        if (!canvas_->createSprite(kCanvasW, kCanvasH)) {
          delete canvas_;
          canvas_ = nullptr;
        }
      }
    }
    Canvas c{canvas_ ? static_cast<lgfx::LovyanGFX*>(canvas_) : &M5.Display, r, canvas_ != nullptr};
    c.g->setClipRect(c.x(0), c.y(0), r.w, r.h);
    c.g->fillRect(c.x(0), c.y(0), r.w, r.h, kBg);
    return c;
  }
  void close(const Canvas& c) {
    c.g->clearClipRect();
    if (!c.offscreen) return;
    M5.Display.setClipRect(c.r.x, c.r.y, c.r.w, c.r.h);
    canvas_->pushSprite(&M5.Display, c.r.x, c.r.y);
    M5.Display.clearClipRect();
  }
  static void label(const Canvas& c, const char* value, int x, int y, uint16_t colour) {
    c.g->setFont(kSmall);
    c.g->setTextSize(1);
    c.g->setTextDatum(middle_left);
    c.g->setTextColor(colour);
    c.g->drawString(value, c.x(x), c.y(y));
    c.g->setFont(nullptr);
  }
  uint16_t tone(uint16_t colour) const { return held() ? signal_view::tone_half(colour) : colour; }
  static void grid(const Canvas& c) {
    for (int t = -80; t <= -20; t += 20) c.g->drawFastHLine(c.x(0), c.y(level_y(t * 10, c.r.h)), c.r.w, kEdge);
    for (int i = 0; i <= 8; ++i) c.g->drawFastVLine(c.x(i * (c.r.w - 1) / 8), c.y(0), c.r.h, kEdge);
  }
  void retuning(const Canvas& c) const {
    if (!held()) return;
    c.g->fillRect(c.x(c.r.w - 86), c.y(3), 82, 16, kBg);
    label(c, "RETUNING", c.r.w - 80, 11, kAmber);
  }
  int x_of(int64_t hz, int w) const {
    if (!span_) return -1;
    const int64_t rel = hz - (static_cast<int64_t>(center_) - span_ / 2);
    return rel < 0 || rel >= span_ ? -1 : static_cast<int>(rel * w / span_);
  }
  static unsigned symbol_kind(const Snapshot& s, const PlotData& d) {
    if (!live_monitor::symbols_ok(d, s.protocol == Protocol::unknown ? Protocol::dmr : s.protocol)) return 0;
    return d.reference_count == 4 ? 2 : d.symbol_protocol == Protocol::unknown && d.reference_count == 0 ? 1 : 0;
  }
  void push_row(const int16_t* live) {                 // nullptr: the dividing line of a channel change
    uint8_t* row = history_ + head_ * kBins;
    for (int i = 0; i < kBins; ++i) row[i] = live ? static_cast<uint8_t>(signal_view::intensity(live[i])) : 0;
    flags_[head_] = live ? 0 : kLine;
    head_ = (head_ + 1) % kRows;
    count_ = std::min(count_ + 1, kRows);
  }
  void draw_waterfall(const cui::Rect& r, int left, int right) {
    Canvas c = open(r);
    uint16_t line[kCanvasW];                           // big-endian RGB565, as pushImage takes it
    for (int y = 0; y < r.h && y < static_cast<int>(count_); ++y) {
      const unsigned at = (head_ + kRows - 1 - y) % kRows;
      const uint8_t* row = history_ + at * kBins;
      const bool old_axis = flags_[at] & kOldAxis, dim = held() || old_axis;
      if (flags_[at] & kLine) {
        for (int x = 0; x < r.w; ++x) line[x] = signal_view::swap565((x / 8) & 1 ? kBg : kMuted);
      } else {
        int bin = -1;
        uint16_t colour = 0;
        for (int x = 0; x < r.w; ++x) {
          if (const int b = x * kBins / r.w; b != bin) {
            bin = b;
            colour = signal_view::heat(row[b]);
            colour = signal_view::swap565(dim ? signal_view::tone_half(colour) : colour);
          }
          line[x] = colour;
        }
        if (!old_axis) {
          if (left >= 0) line[left] = signal_view::swap565(tone(kAmber));
          if (right >= 0) line[right] = signal_view::swap565(tone(kAmber));
        }
      }
      c.g->pushImage(c.x(0), c.y(y), r.w, 1, line);
    }
    close(c);
  }

 public:
  static int level_y(int tenths, int h) {
    return h - 1 - std::clamp((tenths - signal_view::kFloor) * (h - 1) / (signal_view::kCeil - signal_view::kFloor), 0, h - 1);
  }

 private:
  lgfx::LGFX_Sprite* canvas_ = nullptr;
  uint8_t* history_ = nullptr;                         // kRows x kBins, PSRAM, newest row at head_ - 1
  uint8_t flags_[kRows] = {};
  int16_t live_[kBins] = {}, avg_[kBins] = {}, peak_[kBins] = {};
  unsigned count_ = 0, head_ = 0, drawn_kind_ = 99;
  uint32_t seq_ = 0, drawn_seq_ = 0, drawn_symbol_seq_ = 0, center_ = 0, span_ = 0, channel_ = 0, rbw_ = 0;
  uint32_t last_ok_ms_ = 0, last_ms_ = 0, last_small_ms_ = 0, cost_ms_ = 0;
  Mode mode_ = Mode::none;
  bool moved_ = false;
};

}  // namespace orcsdr::digital_voice_ui::compact

#include "pocsag_dashboard.hpp"

#include "dashboard_audio_control.hpp"
#include "orc_badge.hpp"
#include "screen_blit.hpp"

#include <M5Unified.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace orcsdr::pocsag {
namespace {

constexpr uint16_t kBg = TFT_BLACK;
constexpr uint16_t kPanel = 0x0861;
constexpr uint16_t kBorder = 0x2350;
constexpr uint16_t kCyan = 0x04ff;
constexpr uint16_t kGreen = 0x6fe8;
constexpr uint16_t kYellow = 0xffe0;
constexpr uint16_t kRed = 0xf800;
constexpr uint16_t kMuted = 0x9cf3;
constexpr int kHeaderH = 100;
constexpr int kTabsY = 646;
constexpr int kTabW = 256;
// Content area between the header and tab bar, with a 12px top margin and a
// 12px bottom margin so cards never overlap the tab strip.
// Match the DMR dashboard's separation between shared chrome, receiver controls and cards.
constexpr int kReceiverY = 108, kReceiverH = 42;
constexpr int kTunerX = 20, kTunerW = 354;
constexpr int kBodyY = 158;
constexpr int kContentH = kTabsY - kBodyY - 12;
static_assert(kReceiverY >= kHeaderH && kReceiverY + kReceiverH < kBodyY);

Settings g_settings;
View g_view = View::live;
bool g_active = false;
bool g_live = false;
struct Damage {
  bool distribution{}, messages{}, identities{}, hero{}, inbox{}, status{}, soft{}, activity{}, eye{}, fec{};
} g_dirty;
uint32_t g_last_draw_ms = 0;
bool g_layout = false;
M5Canvas* g_eye = nullptr;
M5Canvas* g_trace = nullptr;

M5Canvas* plot_buffer(M5Canvas*& buffer, int w, int h) {
  if (!buffer) {
    buffer = new (std::nothrow) M5Canvas(&M5.Display);
    if (buffer) {
      buffer->setPsram(true);
      buffer->setColorDepth(8);
      if (!buffer->createSprite(w, h)) { delete buffer; buffer = nullptr; }
    }
  }
  return buffer;
}
size_t g_selected_id = 0;
size_t g_selected_message = 0;
Snapshot* g_snapshot = nullptr;

constexpr int kSignalLeftX = 20;
constexpr int kSignalLeftY = kBodyY;
constexpr int kSignalLeftW = 310;
constexpr int kSignalRightX = 346;
constexpr int kSignalRightW = 914;
constexpr int kEyePlotX = kSignalRightX + 20;
constexpr int kEyePlotY = kSignalLeftY + 50;
constexpr int kEyePlotW = kSignalRightW - 40;
constexpr int kEyePlotH = 144;
constexpr int kRfCardY = 394;
constexpr int kSpectrumBins = 180;
constexpr int kWaterfallRows = 64;
constexpr uint32_t kPocsagSpectrumSpanHz = 240000;
uint8_t g_spectrum_latest[kSpectrumBins]{};
uint8_t* g_waterfall_history = nullptr;  // 180 x 64 bytes, allocated in PSRAM
size_t g_waterfall_write = 0;
size_t g_waterfall_count = 0;
uint32_t g_spectrum_revision = 0;
uint32_t g_drawn_spectrum_revision = 0;
uint32_t g_spectrum_timestamp_ms = 0;
uint32_t g_waterfall_last_ms = 0;
uint32_t g_spectrum_center_hz = 0;
uint32_t g_spectrum_span_hz = 0;
bool g_spectrum_valid = false;

bool g_frequency_editor_open = false;
char g_frequency_input[16] = {};
char g_frequency_error[64] = {};

// Lazily PSRAM-allocated rather than a plain internal-DRAM global: this
// Snapshot (message/identity arrays plus the decoder Stats) is a few KB,
// and a prior revision's plain global -- combined with similar globals in
// main.cpp -- pushed static BSS just far enough to starve ESP-IDF's own
// early internal/DMA heap-pool reservation, producing a boot-time abort
// before setup() even runs (confirmed by flashing an unmodified baseline,
// which boots cleanly on the same hardware).
//
// A prior revision of this function "fixed" that by falling back to a
// `static Snapshot fallback{};` local on allocation failure -- but a
// function-local static of non-trivial type still reserves its full
// sizeof(Snapshot) in internal-DRAM BSS at link time, regardless of
// whether the fallback path is ever taken. That reintroduced the exact
// problem this function exists to avoid. Falling back to an internal-heap
// allocation (still dynamic, so it costs nothing unless actually used) is
// the only fallback that doesn't have this defect; PSRAM is abundant
// enough (32 MB) that neither allocation should realistically fail.
bool ensure_live_snapshot() {
  if (!g_snapshot) {
    void* memory = heap_caps_malloc(sizeof(Snapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) memory = heap_caps_malloc(sizeof(Snapshot), MALLOC_CAP_8BIT);
    if (memory) g_snapshot = new (memory) Snapshot();
  }
  return g_snapshot != nullptr;
}

Snapshot& live_snapshot() {
  return *g_snapshot;
}

bool ensure_waterfall_history() {
  if (g_waterfall_history) return true;
  g_waterfall_history = static_cast<uint8_t*>(
      heap_caps_malloc(static_cast<size_t>(kSpectrumBins) * kWaterfallRows,
                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (g_waterfall_history)
    std::memset(g_waterfall_history, 0,
                static_cast<size_t>(kSpectrumBins) * kWaterfallRows);
  return g_waterfall_history != nullptr;
}

void reset_signal_history() {
  std::memset(g_spectrum_latest, 0, sizeof(g_spectrum_latest));
  if (g_waterfall_history)
    std::memset(g_waterfall_history, 0,
                static_cast<size_t>(kSpectrumBins) * kWaterfallRows);
  g_waterfall_write = 0;
  g_waterfall_count = 0;
  g_spectrum_revision = 0;
  g_drawn_spectrum_revision = 0;
  g_spectrum_timestamp_ms = 0;
  g_waterfall_last_ms = 0;
  g_spectrum_center_hz = 0;
  g_spectrum_span_hz = 0;
  g_spectrum_valid = false;
}

void format_frequency_mhz(uint32_t frequency_hz, char* out, size_t capacity) {
  if (!out || capacity == 0) return;
  std::snprintf(out, capacity, "%.6f", static_cast<double>(frequency_hz) / 1000000.0);
  size_t length = std::strlen(out);
  char* decimal = std::strchr(out, '.');
  const size_t decimal_index = decimal ? static_cast<size_t>(decimal - out) : length;
  while (decimal && length - decimal_index - 1 > 3 && out[length - 1] == '0')
    out[--length] = '\0';
}

bool parse_frequency_mhz(const char* input, uint32_t minimum_hz, uint32_t maximum_hz,
                         uint32_t* frequency_hz) {
  if (!input || !*input || !frequency_hz) return false;
  unsigned fractional_digits = 0;
  bool decimal_seen = false;
  unsigned integer_digits = 0;
  for (const char* p = input; *p; ++p) {
    if (*p == '.') {
      if (decimal_seen) return false;
      decimal_seen = true;
      continue;
    }
    if (*p < '0' || *p > '9') return false;
    if (decimal_seen) ++fractional_digits;
    else ++integer_digits;
  }
  if (integer_digits == 0 || integer_digits > 4 || fractional_digits > 6) return false;
  char* end = nullptr;
  const double mhz = std::strtod(input, &end);
  if (end == input || !end || *end != '\0' || !std::isfinite(mhz) || mhz <= 0.0 ||
      mhz > 4294.0) return false;
  const double hz = mhz * 1000000.0;
  if (hz < static_cast<double>(minimum_hz) || hz > static_cast<double>(maximum_hz))
    return false;
  const uint64_t rounded = static_cast<uint64_t>(std::llround(hz));
  if (rounded < minimum_hz || rounded > maximum_hz || rounded > UINT32_MAX) return false;
  *frequency_hz = static_cast<uint32_t>(rounded);
  return true;
}

uint16_t waterfall_color(uint8_t value) {
  const float v = static_cast<float>(value) / 255.0f;
  float r = 0.0f, g = 0.0f, b = 0.0f;
  if (v < 0.30f) {
    b = 18.0f + v * 190.0f;
    g = v * 55.0f;
  } else if (v < 0.62f) {
    const float t = (v - 0.30f) / 0.32f;
    b = 75.0f + 120.0f * t;
    g = 24.0f + 190.0f * t;
  } else {
    const float t = (v - 0.62f) / 0.38f;
    r = 20.0f + 235.0f * t;
    g = 214.0f + 35.0f * t;
    b = 195.0f - 175.0f * t;
  }
  return static_cast<uint16_t>((static_cast<uint16_t>(r) >> 3) << 11 |
                               (static_cast<uint16_t>(g) >> 2) << 5 |
                               (static_cast<uint16_t>(b) >> 3));
}

void offer_spectrum_snapshot(const float* levels, size_t count, uint32_t center_hz,
                             uint32_t sample_rate_hz, uint32_t timestamp_ms) {
  if (!g_active || g_view != View::signal || !levels || count < 32 ||
      sample_rate_hz == 0 || timestamp_ms == g_spectrum_timestamp_ms) return;

  g_spectrum_timestamp_ms = timestamp_ms;
  g_spectrum_center_hz = center_hz;
  g_spectrum_span_hz = std::min(sample_rate_hz, kPocsagSpectrumSpanHz);
  const double bins_per_hz = static_cast<double>(count) / sample_rate_hz;
  const double source_bins_per_display_bin =
      static_cast<double>(g_spectrum_span_hz) * bins_per_hz / kSpectrumBins;
  float display_levels[kSpectrumBins] = {};
  float maximum_level = -120.0f;

  // The shared spectrum engine exposes logarithmic FFT power, not calibrated
  // dBFS. Keep this visualization honest: use a per-frame relative power
  // window, and do not attach an absolute dBFS scale to these values.
  for (int i = 0; i < kSpectrumBins; ++i) {
    const double fraction = (static_cast<double>(i) + 0.5) / kSpectrumBins - 0.5;
    const double center_bin = static_cast<double>(count) * 0.5 +
                              fraction * g_spectrum_span_hz * bins_per_hz;
    const int first = std::max(0, static_cast<int>(
        std::floor(center_bin - source_bins_per_display_bin * 0.5)));
    const int last = std::min(static_cast<int>(count) - 1, static_cast<int>(
        std::ceil(center_bin + source_bins_per_display_bin * 0.5)));
    float strongest_level = -120.0f;
    for (int source = first; source <= last; ++source) {
      const float level = levels[source];
      if (std::isfinite(level)) strongest_level = std::max(strongest_level, level);
    }
    display_levels[i] = strongest_level;
    maximum_level = std::max(maximum_level, strongest_level);
  }

  constexpr float kRelativePowerRange = 48.0f;
  const float floor_level = maximum_level - kRelativePowerRange;
  for (int i = 0; i < kSpectrumBins; ++i) {
    const float normalized = std::clamp(
        (display_levels[i] - floor_level) / kRelativePowerRange, 0.0f, 1.0f);
    g_spectrum_latest[i] = static_cast<uint8_t>(normalized * 255.0f + 0.5f);
  }

  g_spectrum_valid = true;
  if (g_waterfall_history &&
      (g_waterfall_last_ms == 0 || timestamp_ms - g_waterfall_last_ms >= 120u)) {
    std::memcpy(g_waterfall_history + g_waterfall_write * kSpectrumBins,
                g_spectrum_latest, kSpectrumBins);
    g_waterfall_write = (g_waterfall_write + 1) % kWaterfallRows;
    if (g_waterfall_count < kWaterfallRows) ++g_waterfall_count;
    g_waterfall_last_ms = timestamp_ms;
  }
  ++g_spectrum_revision;
}

void text(const char* value, int x, int y, uint16_t color = TFT_WHITE, int size = 2,
          textdatum_t datum = middle_center, lgfx::LovyanGFX& target = M5.Display) {
  switch (size) {
    case 1: target.setFont(&fonts::DejaVu18); break;
    case 2: target.setFont(&fonts::DejaVu24); break;
    default: target.setFont(&fonts::DejaVu40); break;
  }
  target.setTextDatum(datum);
  target.setTextSize(1);
  target.setTextColor(color);
  target.drawString(value, x, y);
}

void card(int x, int y, int w, int h) {
  if (g_layout) {
    for (int cx : {x, x + w - 12})
      for (int cy : {y, y + h - 12}) M5.Display.fillRect(cx, cy, 12, 12, kBg);
  }
  M5.Display.fillRoundRect(x, y, w, h, 12, kPanel);
  M5.Display.drawRoundRect(x, y, w, h, 12, kBorder);
}

void preview(const char* value, int x, int y, int width, uint16_t color = TFT_WHITE,
             int size = 1) {
  char line[kMaxMessageChars];
  snprintf(line, sizeof(line), "%s", value);
  for (char* p = line; *p; ++p) if (*p < ' ') *p = ' ';
  M5.Display.setFont(size == 1 ? &fonts::DejaVu18 : &fonts::DejaVu24);
  size_t length = std::strlen(line);
  if (M5.Display.textWidth(line) > width) {
    while (length && M5.Display.textWidth(line) + M5.Display.textWidth("...") > width)
      line[--length] = '\0';
    if (length + 3 < sizeof(line)) std::strcat(line, "...");
  }
  text(line, x, y, color, size, middle_left);
}

bool hit(int32_t x, int32_t y, int bx, int by, int bw, int bh) {
  return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

const char* lock_state_label(LockState state) {
  switch (state) {
    case LockState::locked: return "LOCKED";
    case LockState::searching: return "SEARCHING";
    case LockState::lost: return "LOST SYNC";
    default: return "NO SIGNAL";
  }
}

uint16_t lock_state_color(LockState state) {
  switch (state) {
    case LockState::locked: return kGreen;
    case LockState::lost: return kYellow;
    default: return kMuted;
  }
}

const char* message_type_label(MessageType type) {
  switch (type) {
    case MessageType::alpha: return "ALPHA";
    case MessageType::numeric: return "NUMERIC";
    case MessageType::tone_only: return "TONE";
    default: return "UNKNOWN";
  }
}

void tab_icon(int index, int x, int y, uint16_t color) {
  switch (index) {
    case 0:  // LIVE
      M5.Display.drawCircle(x, y, 13, color);
      M5.Display.drawCircle(x, y, 4, color);
      break;
    case 1:  // IDS
      M5.Display.fillCircle(x - 6, y - 4, 6, color);
      M5.Display.fillCircle(x + 6, y - 4, 6, color);
      M5.Display.drawFastHLine(x - 14, y + 10, 28, color);
      break;
    case 2:  // SIGNAL
      for (int i = 0; i < 4; ++i)
        M5.Display.fillRect(x - 16 + i * 9, y + 12 - (i + 1) * 6, 6, (i + 1) * 6, color);
      break;
    case 3:  // ACTIVITY
      M5.Display.drawLine(x - 16, y + 6, x - 6, y - 8, color);
      M5.Display.drawLine(x - 6, y - 8, x + 4, y + 2, color);
      M5.Display.drawLine(x + 4, y + 2, x + 16, y - 12, color);
      break;
    default:  // ARCHIVE
      M5.Display.drawRoundRect(x - 16, y - 10, 32, 22, 3, color);
      M5.Display.drawFastHLine(x - 16, y - 2, 32, color);
      break;
  }
}

// Receiver readouts belong to the dashboard body.
void draw_receiver_values(bool force = false) {
  const auto& s = live_snapshot();
  static uint32_t last_hz, last_count;
  static bool last_scan;
  static size_t last_index, last_total;
  static LockState last_lock;
  const uint32_t hz = s.scanning ? s.scan_frequency_hz :
                      s.frequency_hz ? s.frequency_hz : g_settings.frequency_hz;
  if (force || hz != last_hz) {
    last_hz = hz;
    char freq[24];
    snprintf(freq, sizeof(freq), "%.4f MHz", hz / 1000000.0);
    // The complete frequency field is a touch target on every tab.
    M5.Display.fillRect(kTunerX + 134, kReceiverY + 3, kTunerW - 142, kReceiverH - 6, kPanel);
    text(freq, kTunerX + 144, kReceiverY + kReceiverH / 2, TFT_WHITE, 2, middle_left);
  }
  if (force || last_scan != s.scanning || last_lock != s.decoder_stats.lock ||
      (s.scanning && (last_index != s.scan_index || last_total != s.scan_count))) {
    last_scan = s.scanning;
    last_lock = s.decoder_stats.lock;
    last_index = s.scan_index;
    last_total = s.scan_count;
    char label[32];
    if (s.scanning) snprintf(label, sizeof(label), "SCAN %u/%u",
                             static_cast<unsigned>(last_index + 1), static_cast<unsigned>(last_total));
    else snprintf(label, sizeof(label), "%s", lock_state_label(last_lock));
    M5.Display.fillRoundRect(394, kReceiverY, 150, kReceiverH, 8,
        last_lock == LockState::locked && !s.scanning ? TFT_DARKGREEN : kPanel);
    text(label, 469, kReceiverY + kReceiverH / 2, s.scanning ? kYellow : TFT_LIGHTGREY, 1);
  }
  if (force || last_count != s.decoder_stats.messages_decoded) {
    last_count = s.decoder_stats.messages_decoded;
    char count[16];
    snprintf(count, sizeof(count), "%lu", static_cast<unsigned long>(last_count));
    M5.Display.fillRect(1140, kReceiverY, 120, kReceiverH, kBg);
    text(count, 1256, kReceiverY + kReceiverH / 2, TFT_WHITE, 2, middle_right);
  }
}

void draw_header() {
  M5.Display.fillRect(0, 0, 1280, kHeaderH, kBg);
  M5.Display.drawFastHLine(20, kHeaderH - 1, 1240, kBorder);
  audio_header::invalidate_brand_overlays();
  orcsdr::badge::draw(24, 18, 64);
  text("OrcSDR", 106, 36, TFT_WHITE, 2, middle_left);
  text("POCSAG Pager Monitor", 106, 66, kCyan, 1, middle_left);
  M5.Display.setFont(nullptr);
  audio_header::draw_home_button();
  audio_header::draw_battery(M5.Power.getBatteryLevel());
  audio_header::draw_mute_button(true);
  audio_header::draw_visualizer_button(g_live);
  audio_header::draw_settings_button();
}

void draw_receiver_row() {
  M5.Display.fillRect(20, kHeaderH, 1240, kBodyY - kHeaderH, kBg);
  M5.Display.fillRoundRect(kTunerX, kReceiverY, kTunerW, kReceiverH, 8, kPanel);
  M5.Display.drawRoundRect(kTunerX, kReceiverY, kTunerW, kReceiverH, 8, kCyan);
  text("FREQUENCY", kTunerX + 15, kReceiverY + kReceiverH / 2, kCyan, 1, middle_left);
  text("MESSAGES", 1128, kReceiverY + kReceiverH / 2, kMuted, 1, middle_right);
  draw_receiver_values(true);
}

void draw_tabs(View previous = View::count) {
  static constexpr const char* labels[] = {"LIVE", "IDS", "SIGNAL", "ACTIVITY", "SESSION"};

  for (int i = 0; i < 5; ++i) {
    const bool selected = static_cast<int>(g_view) == i;
    if (previous != View::count && i != static_cast<int>(previous) && !selected) continue;
    M5.Display.fillRect(i * kTabW, kTabsY + 1, kTabW, 73, selected ? 0x08a4 : kBg);
    M5.Display.drawFastHLine(i * kTabW, kTabsY, kTabW, kBorder);
    if (selected) {
      M5.Display.fillRect(i * kTabW, kTabsY + 1, kTabW, 3, kCyan);
    }
    if (i) M5.Display.drawFastVLine(i * kTabW, kTabsY, 74, kBorder);
    const uint16_t color = selected ? kCyan : TFT_LIGHTGREY;
    tab_icon(i, i * kTabW + 68, kTabsY + 38, color);
    text(labels[i], i * kTabW + 96, kTabsY + 39, color, 1, middle_left);
  }
}

// Owned by this dashboard's content area, not the shared header row --
// architecture.md reserves the header for Home/Settings/Battery/Volume and
// requires new controls to extend dashboard_audio_control rather than add
// independent header geometry. FIND PAGERS sits inside the message-inbox
// card below, not the header.
constexpr int kHeroX = 20, kHeroY = kBodyY, kHeroW = 740, kHeroH = 180;
constexpr int kStatusX = kHeroX + kHeroW + 16, kStatusY = kHeroY;
constexpr int kStatusW = 20 + 1240 - kHeroW - 16 - kHeroX, kStatusH = kHeroH;
constexpr int kInboxX = 20, kInboxY = kHeroY + kHeroH + 16, kInboxW = 1240;
constexpr int kInboxH = kContentH - kHeroH - 16;
constexpr int kScanButtonW = 170, kScanButtonH = 36;
constexpr int kScanButtonX = kInboxX + kInboxW - 20 - kScanButtonW;
constexpr int kScanButtonY = kInboxY + 14;

// Hero: the newest decoded page, big and legible -- or, absent one yet, a
// live "still listening" readout (lock state + a ticking batch/codeword
// count) so the tab visibly proves the receiver is doing something rather
// than sitting on dead text. Never fabricates a page that wasn't decoded.
void draw_message_age(const DisplayMessage& m) {
  M5.Display.fillRect(kHeroX + 28, kHeroY + 139, 590, 25, kPanel);
  char age[64];
  snprintf(age, sizeof(age), "%u bps  /  FUNCTION %u  /  %lu s AGO", m.baud, m.function,
       static_cast<unsigned long>((millis() - static_cast<uint32_t>(m.timestamp_ms)) / 1000));
  text(age, kHeroX + 30, kHeroY + 151, kMuted, 1, middle_left);
}

void draw_hero(const Snapshot& snapshot) {
  card(kHeroX, kHeroY, kHeroW, kHeroH);
  if (snapshot.scanning) {
    M5.Display.fillRoundRect(kHeroX + 8, kHeroY + 10, 6, kHeroH - 20, 3, kYellow);
    text("SCANNING POCSAG FREQUENCIES", kHeroX + 30, kHeroY + 24, kYellow, 1, middle_left);
    char freq[24];
    snprintf(freq, sizeof(freq), "%.4f MHz", snapshot.scan_frequency_hz / 1000000.0);
    text(freq, kHeroX + 30, kHeroY + 70, TFT_WHITE, 3, middle_left);
    char label[32];
    snprintf(label, sizeof(label), "CHANNEL %u OF %u",
             static_cast<unsigned>(snapshot.scan_index + 1),
             static_cast<unsigned>(snapshot.scan_count));
    text(label, kHeroX + kHeroW - 24, kHeroY + 24, kMuted, 1, middle_right);
    // Progress bar across the candidate list, not decoration -- the fill
    // fraction is the actual scan_index/scan_count position.
    const int bar_x = kHeroX + 30, bar_y = kHeroY + 132, bar_w = kHeroW - 60, bar_h = 16;
    M5.Display.drawRoundRect(bar_x, bar_y, bar_w, bar_h, 4, kBorder);
    const int fill_w = snapshot.scan_count
                           ? static_cast<int>(static_cast<uint64_t>(snapshot.scan_index + 1) *
                                               (bar_w - 4) / snapshot.scan_count)
                           : 0;
    if (fill_w > 0) M5.Display.fillRoundRect(bar_x + 2, bar_y + 2, fill_w, bar_h - 4, 2, kYellow);
    text("HUNTING FOR AN ACTIVE PAGING CHANNEL...", kHeroX + 30, kHeroY + 160, kMuted, 1,
         middle_left);
    return;
  }
  if (snapshot.message_count > 0) {
    const DisplayMessage& m = snapshot.messages[0];
    const uint16_t accent = m.type == MessageType::alpha
                                 ? kGreen
                                 : m.type == MessageType::numeric ? kCyan : kMuted;
    M5.Display.fillRoundRect(kHeroX + 8, kHeroY + 10, 6, kHeroH - 20, 3, accent);
    text("NEWEST MESSAGE", kHeroX + 30, kHeroY + 24, kCyan, 1, middle_left);
    char meta[64];
    snprintf(meta, sizeof(meta), "CAPCODE %lu  *  %s",
             static_cast<unsigned long>(m.capcode), message_type_label(m.type));
    text(meta, kHeroX + 30, kHeroY + 54, TFT_LIGHTGREY, 1, middle_left);
    preview(m.text_length ? m.text : "(no text)", kHeroX + 30, kHeroY + 100,
            kHeroW - 60, TFT_WHITE, 2);
    draw_message_age(m);
    const char* quality = m.uncorrectable_words ? "UNCORRECTABLE"
                           : m.corrected_bits    ? "FEC CORRECTED"
                                                  : "CLEAN DECODE";
    const uint16_t quality_color =
        m.uncorrectable_words ? kRed : m.corrected_bits ? kYellow : kGreen;
    text(quality, kHeroX + kHeroW - 24, kHeroY + 24, quality_color, 1, middle_right);
    return;
  }
  const Stats& stats = snapshot.decoder_stats;
  M5.Display.fillRoundRect(kHeroX + 8, kHeroY + 10, 6, kHeroH - 20, 3,
                            lock_state_color(stats.lock));
  text("MONITORING", kHeroX + 30, kHeroY + 24, kCyan, 1, middle_left);
  text(lock_state_label(stats.lock), kHeroX + 30, kHeroY + 68, lock_state_color(stats.lock), 3,
       middle_left);
  char detail[96];
  snprintf(detail, sizeof(detail), "%lu BATCHES SYNCED  *  %lu CODEWORDS SEEN",
           static_cast<unsigned long>(stats.batches_synced),
           static_cast<unsigned long>(stats.codewords_total));
  text(detail, kHeroX + 30, kHeroY + 124, kMuted, 1, middle_left);
  text(snapshot.receiving ? "RECEIVER ACTIVE -- WAITING FOR THE NEXT PAGE" : "NOT RECEIVING",
       kHeroX + 30, kHeroY + 154, kMuted, 1, middle_left);
}

// Always-visible decode-health readout plus a live soft-symbol sparkline --
// a second proof-of-life signal (actual measured FSK samples, not a
// decoration) even while the hero card above is still waiting for a page.
void draw_decode_status_card(const Stats& stats) {
  if (g_layout) {
    card(kStatusX, kStatusY, kStatusW, kStatusH);
    text("DECODE STATUS", kStatusX + 20, kStatusY + 24, kCyan, 1, middle_left);
  }
  int y = kStatusY + 54;
  char line[48];
  if (!g_layout) M5.Display.fillRect(kStatusX + 210, y - 11, kStatusW - 225, 23, kPanel);
  if (g_layout) text("BAUD", kStatusX + 20, y, kMuted, 1, middle_left);
  snprintf(line, sizeof(line), "%u bps", stats.detected_baud);
  text(line, kStatusX + kStatusW - 20, y, TFT_WHITE, 1, middle_right);
  y += 28;
  if (!g_layout) M5.Display.fillRect(kStatusX + 210, y - 11, kStatusW - 225, 23, kPanel);
  if (g_layout) text("VALID / CORR / BAD", kStatusX + 20, y, kMuted, 1, middle_left);
  snprintf(line, sizeof(line), "%lu / %lu / %lu",
           static_cast<unsigned long>(stats.codewords_valid),
           static_cast<unsigned long>(stats.codewords_corrected),
           static_cast<unsigned long>(stats.codewords_uncorrectable));
  text(line, kStatusX + kStatusW - 20, y, TFT_WHITE, 1, middle_right);

}

void draw_soft_symbols(const Stats& stats) {
  const int plot_y0 = kStatusY + 112;
  const int plot_x0 = kStatusX + 20, plot_w = kStatusW - 40;
  const int plot_h = kStatusY + kStatusH - 16 - plot_y0;
  M5.Display.fillRect(plot_x0, plot_y0, plot_w, plot_h, kPanel);
  M5.Display.drawFastHLine(plot_x0, plot_y0 + plot_h / 2, plot_w, kBorder);
  if (stats.soft_symbol_count > 0) {
    const size_t count = std::min(stats.soft_symbol_count, Stats::kSoftSymbolCapacity);
    for (size_t i = 0; i < count; ++i) {
      const size_t index = (stats.soft_symbol_write + Stats::kSoftSymbolCapacity - count + i) %
                            Stats::kSoftSymbolCapacity;
      const float sample = std::clamp(stats.soft_symbols[index], -1.0f, 1.0f);
      const int px = plot_x0 + static_cast<int>(i * plot_w / Stats::kSoftSymbolCapacity);
      const int py = plot_y0 + plot_h / 2 - static_cast<int>(sample * (plot_h / 2 - 4));
      M5.Display.fillCircle(px, py, 2, sample >= 0.0f ? kGreen : kCyan);
    }
  } else {
    text("NO SAMPLES YET", plot_x0 + plot_w / 2, plot_y0 + plot_h / 2, kMuted, 1);
  }
}

void draw_live() {
  const Snapshot& snapshot = live_snapshot();
  if (g_layout || g_dirty.hero || g_dirty.messages) draw_hero(snapshot);
  else if (snapshot.message_count && !snapshot.scanning) draw_message_age(snapshot.messages[0]);
  if (g_layout || g_dirty.status) draw_decode_status_card(snapshot.decoder_stats);
  if (g_layout || g_dirty.soft) draw_soft_symbols(snapshot.decoder_stats);
  if (!g_layout && !g_dirty.inbox && !g_dirty.messages) return;

  card(kInboxX, kInboxY, kInboxW, kInboxH);
  text("MESSAGE INBOX", kInboxX + 24, kInboxY + 24, kCyan, 1, middle_left);
  const bool scanning = snapshot.scanning;
  M5.Display.fillRoundRect(kScanButtonX, kScanButtonY, kScanButtonW, kScanButtonH, 8,
                            scanning ? TFT_DARKGREY : TFT_DARKCYAN);
  if (scanning) {
    char label[24];
    snprintf(label, sizeof(label), "STOP SCAN");
    text(label, kScanButtonX + kScanButtonW / 2, kScanButtonY + kScanButtonH / 2, TFT_WHITE, 1);
  } else {
    char label[24];
    snprintf(label, sizeof(label), "SCAN %u FREQS",
             static_cast<unsigned>(snapshot.candidate_count));
    text(label, kScanButtonX + kScanButtonW / 2, kScanButtonY + kScanButtonH / 2, TFT_WHITE, 1);
  }

  if (snapshot.message_count == 0) {
    text("NO MESSAGES DECODED YET", kInboxX + kInboxW / 2, kInboxY + kInboxH / 2 + 10, kMuted, 1);
    return;
  }
  const int row_h = 34;
  const size_t max_rows = std::max<int>(0, (kInboxH - 64) / row_h);
  const size_t visible = std::min<size_t>(snapshot.message_count, max_rows);
  for (size_t i = 0; i < visible; ++i) {
    const DisplayMessage& m = snapshot.messages[i];
    const int y = kInboxY + 64 + static_cast<int>(i) * row_h;
    if (i == 0) M5.Display.fillRoundRect(kInboxX + 10, y - 15, kInboxW - 20, 31, 5, 0x0928);
    else M5.Display.drawFastHLine(kInboxX + 14, y + 17, kInboxW - 28, kBorder);
    char capcode[16];
    snprintf(capcode, sizeof(capcode), "%lu", static_cast<unsigned long>(m.capcode));
    text(capcode, kInboxX + 24, y, TFT_WHITE, 1, middle_left);
    text(message_type_label(m.type), kInboxX + 170, y,
         m.type == MessageType::alpha ? kGreen : m.type == MessageType::numeric ? kCyan : kMuted,
         1, middle_left);
    preview(m.text_length ? m.text : "(no text)", kInboxX + 310, y, kInboxW - 360, TFT_LIGHTGREY);
    const int dot_x = kInboxX + kInboxW - 20;
    if (m.uncorrectable_words) M5.Display.fillCircle(dot_x, y, 6, kRed);
    else if (m.corrected_bits) M5.Display.fillCircle(dot_x, y, 6, kYellow);
    else M5.Display.fillCircle(dot_x, y, 6, kGreen);
  }
}

void draw_signal_metric(int row, int y, const char* value, uint16_t color = TFT_WHITE) {
  static char previous[12][40]{};
  if (!g_layout && std::strcmp(previous[row], value) == 0) return;
  std::snprintf(previous[row], sizeof(previous[row]), "%s", value);
  M5.Display.fillRect(196, y - 11, 118, 22, kPanel);
  text(value, 310, y, color, 1, middle_right);
}

void paint_eye(const Stats& stats, lgfx::LovyanGFX& plot, int x0, int y0) {
  plot.fillRect(x0, y0, kEyePlotW, kEyePlotH, kBg);
  const int mid_y = y0 + kEyePlotH / 2;
  for (int i = 0; i <= 4; ++i) {
    const int x = x0 + i * (kEyePlotW - 1) / 4;
    for (int y = y0; y < y0 + kEyePlotH; y += 12)
      plot.drawFastVLine(x, y, 2, kBorder);
  }
  for (int i = 0; i <= 4; ++i)
    plot.drawFastHLine(x0, y0 + i * (kEyePlotH - 1) / 4,
                             kEyePlotW, kBorder);
  plot.drawFastHLine(x0, mid_y, kEyePlotW, kMuted);
  text("LOGIC 1", x0 + 8, y0 + 10, kGreen, 1, middle_left, plot);
  text("ZERO THRESHOLD", x0 + kEyePlotW / 2, mid_y - 10, kMuted, 1, middle_center, plot);
  text("LOGIC 0", x0 + 8, y0 + kEyePlotH - 10, kCyan, 1, middle_left, plot);

  const uint16_t sps = stats.eye_samples_per_symbol;
  const size_t count = std::min(stats.eye_sample_count, Stats::kEyeSampleCapacity);
  if (stats.lock != LockState::locked || sps < 2 || count < static_cast<size_t>(sps) * 2) {
    text("WAITING FOR LOCKED, OVERSAMPLED DISCRIMINATOR SAMPLES",
         x0 + kEyePlotW / 2, mid_y + 22, kMuted, 1, middle_center, plot);
    return;
  }

  const size_t first = (stats.eye_sample_write + Stats::kEyeSampleCapacity - count) %
                       Stats::kEyeSampleCapacity;
  float peak = 0.0f;
  float positive_sum = 0.0f, negative_sum = 0.0f;
  size_t positive_count = 0, negative_count = 0;
  for (size_t i = 0; i < count; ++i) {
    const int16_t raw = stats.eye_samples[(first + i) % Stats::kEyeSampleCapacity];
    const float sample = static_cast<float>(raw) / 32767.0f;
    peak = std::max(peak, std::fabs(sample));
    if (sample >= 0.0f) { positive_sum += sample; ++positive_count; }
    else { negative_sum += sample; ++negative_count; }
  }
  const float scale = static_cast<float>(kEyePlotH / 2 - 14) / std::max(peak, 0.12f);
  const float mark_mean = positive_count ? positive_sum / positive_count : 0.0f;
  const float space_mean = negative_count ? negative_sum / negative_count : 0.0f;
  const int mark_y = mid_y - static_cast<int>(mark_mean * scale);
  const int space_y = mid_y - static_cast<int>(space_mean * scale);
  for (int x = x0; x < x0 + kEyePlotW; x += 10) {
    plot.drawFastHLine(x, mark_y, 5, kGreen);
    plot.drawFastHLine(x, space_y, 5, kCyan);
  }

  static constexpr uint16_t kTraceColors[] = {0x07ff, 0x6fe8, 0xffe0, 0x7d7c, 0xfd20};
  int symbol_index = -1;
  int previous_phase = -1;
  int previous_x = -1, previous_y = 0;
  size_t trace_index = 0;
  for (size_t i = 0; i < count; ++i) {
    const size_t index = (first + i) % Stats::kEyeSampleCapacity;
    const int phase = stats.eye_sample_phases[index];
    if (previous_phase >= 0 && phase + 3 < previous_phase) {
      ++symbol_index;
      if ((symbol_index & 1) == 0) {
        previous_x = -1;
        ++trace_index;
      }
    }
    previous_phase = phase;
    if (symbol_index < 0) continue;
    const float ui = (static_cast<float>(symbol_index & 1) +
                      static_cast<float>(phase) / static_cast<float>(sps - 1)) * 0.5f;
    const int x = x0 + static_cast<int>(ui * (kEyePlotW - 1));
    const float sample = static_cast<float>(stats.eye_samples[index]) / 32767.0f;
    const int y = mid_y - static_cast<int>(sample * scale);
    const uint16_t color = kTraceColors[trace_index % std::size(kTraceColors)];
    if (previous_x >= 0) plot.drawLine(previous_x, previous_y, x, y, color);
    else plot.drawPixel(x, y, color);
    previous_x = x;
    previous_y = y;
  }

  // The decoder integrates each symbol interval and makes its decision at
  // the interval boundary. Mark those real boundaries rather than inventing
  // an eye-centre sampling instant the slicer does not use.
  for (int boundary = 0; boundary <= 2; ++boundary) {
    const int x = x0 + boundary * (kEyePlotW - 1) / 2;
    for (int y = y0; y < y0 + kEyePlotH; y += 10)
      plot.drawFastVLine(x, y, 4, kYellow);
  }
  char detail[48];
  std::snprintf(detail, sizeof(detail), "2 UI  /  %u SAMPLES PER SYMBOL", sps);
  text(detail, x0 + kEyePlotW - 8, y0 + 10, kMuted, 1, middle_right, plot);
}

void draw_eye_lattice(const Stats& stats) {
  if (plot_buffer(g_eye, kEyePlotW, kEyePlotH)) {
    paint_eye(stats, *g_eye, 0, 0);
    g_eye->pushSprite(kEyePlotX, kEyePlotY);
  } else paint_eye(stats, M5.Display, kEyePlotX, kEyePlotY);
}

void draw_spectrum_waterfall() {
  constexpr int kSpectrumX = kEyePlotX;
  constexpr int kSpectrumY = kRfCardY + 50;
  constexpr int kSpectrumH = 66;
  constexpr int kWaterfallY = kSpectrumY + 74;
  constexpr int kWaterfallH = 64;
  if (!g_spectrum_valid) {
    M5.Display.fillRect(kSpectrumX, kSpectrumY, kEyePlotW, kSpectrumH, kBg);
    M5.Display.fillRect(kSpectrumX, kWaterfallY, kEyePlotW, kWaterfallH, kBg);
    text("WAITING FOR LIVE RTL-SDR IQ SPECTRUM",
         kSpectrumX + kEyePlotW / 2, kSpectrumY + kSpectrumH / 2, kMuted, 1);
    text("Spectrum appears when the POCSAG SIGNAL view owns the receiver.",
         kSpectrumX + kEyePlotW / 2, kWaterfallY + kWaterfallH / 2, kMuted, 1);
    return;
  }

  bool buffered = plot_buffer(g_trace, kEyePlotW, kSpectrumH) != nullptr;
  lgfx::LovyanGFX& plot = buffered ? static_cast<lgfx::LovyanGFX&>(*g_trace) : M5.Display;
  const int x0 = buffered ? 0 : kSpectrumX, y0 = buffered ? 0 : kSpectrumY;
  plot.fillRect(x0, y0, kEyePlotW, kSpectrumH, kBg);
  for (int i = 0; i <= 4; ++i) {
    const int y = y0 + i * (kSpectrumH - 1) / 4;
    plot.drawFastHLine(x0, y, kEyePlotW, kBorder);
  }
  int previous_y = y0 + kSpectrumH - 2;
  for (int i = 0; i < kSpectrumBins; ++i) {
    const int x = x0 + i * (kEyePlotW - 1) / (kSpectrumBins - 1);
    const int y = y0 + kSpectrumH - 3 -
                  static_cast<int>(g_spectrum_latest[i]) * (kSpectrumH - 8) / 255;
    if (i) plot.drawLine(x0 + (i - 1) * (kEyePlotW - 1) /
                                  (kSpectrumBins - 1), previous_y, x, y, kCyan);
    else plot.drawPixel(x, y, kCyan);
    previous_y = y;
  }
  const int center_x = x0 + kEyePlotW / 2;
  for (int y = y0; y < y0 + kSpectrumH; y += 8)
    plot.drawFastVLine(center_x, y, 3, kYellow);

  if (buffered) g_trace->pushSprite(kSpectrumX, kSpectrumY);
  static uint32_t last_waterfall, last_center, last_span;
  static size_t last_waterfall_write = 0;
  static size_t last_waterfall_count = 0;
  static bool waterfall_drawn = false;
  const bool axis_changed = g_layout || g_spectrum_center_hz != last_center ||
                            g_spectrum_span_hz != last_span;
  const bool new_history = last_waterfall != g_waterfall_last_ms;
  if (!axis_changed && !new_history) return;

  if (!g_waterfall_history || g_waterfall_count == 0) {
    if (axis_changed || !waterfall_drawn) {
      M5.Display.fillRect(kSpectrumX, kWaterfallY, kEyePlotW, kWaterfallH, kBg);
      text("WATERFALL HISTORY NOT AVAILABLE", kSpectrumX + kEyePlotW / 2,
           kWaterfallY + kWaterfallH / 2, kMuted, 1);
    }
    waterfall_drawn = true;
  } else {
    uint16_t row[kEyePlotW];
    const size_t oldest = (g_waterfall_write + kWaterfallRows - g_waterfall_count) %
                          kWaterfallRows;
    const size_t advanced = (g_waterfall_write + kWaterfallRows - last_waterfall_write) %
                            kWaterfallRows;
    const bool can_append = waterfall_drawn && last_waterfall_count > 0 &&
                            !axis_changed && new_history && advanced > 0 &&
                            advanced <= static_cast<size_t>(kWaterfallH);
    if (can_append) {
      // Move the existing waterfall by only the number of new rows. The old
      // implementation repainted all 64 rows every 140 ms, creating visible
      // shimmer/flicker even when only one new RF history row had arrived.
      screen_blit::scroll_up(kSpectrumX, kWaterfallY, kEyePlotW, kWaterfallH,
                             static_cast<int>(advanced), kBg);
      for (size_t i = 0; i < advanced; ++i) {
        const size_t history_row = (last_waterfall_write + i) % kWaterfallRows;
        const uint8_t* source = g_waterfall_history + history_row * kSpectrumBins;
        for (int x = 0; x < kEyePlotW; ++x) {
          const size_t bin = static_cast<size_t>(x) * kSpectrumBins / kEyePlotW;
          row[x] = waterfall_color(source[bin]);
        }
        M5.Display.pushImage(kSpectrumX, kWaterfallY + kWaterfallH -
                             static_cast<int>(advanced) + static_cast<int>(i),
                             kEyePlotW, 1,
                             reinterpret_cast<const lgfx::rgb565_t*>(row));
      }
    } else {
      // First paint, axis/range change, or a missed full ring: rebuild once.
      M5.Display.startWrite();
      for (size_t r = 0; r < kWaterfallRows; ++r) {
        const int y = kWaterfallY + static_cast<int>(r);
        if (r < kWaterfallRows - g_waterfall_count) {
          std::fill(std::begin(row), std::end(row), kBg);
        } else {
          const size_t history_row = (oldest + r - (kWaterfallRows - g_waterfall_count)) %
                                     kWaterfallRows;
          const uint8_t* source = g_waterfall_history + history_row * kSpectrumBins;
          for (int x = 0; x < kEyePlotW; ++x) {
            const size_t bin = static_cast<size_t>(x) * kSpectrumBins / kEyePlotW;
            row[x] = waterfall_color(source[bin]);
          }
        }
        M5.Display.pushImage(kSpectrumX, y, kEyePlotW, 1,
                             reinterpret_cast<const lgfx::rgb565_t*>(row));
      }
      M5.Display.endWrite();
    }
    waterfall_drawn = true;
  }
  last_waterfall = g_waterfall_last_ms;
  last_waterfall_write = g_waterfall_write;
  last_waterfall_count = g_waterfall_count;

  if (!axis_changed) return;
  last_center = g_spectrum_center_hz;
  last_span = g_spectrum_span_hz;
  M5.Display.fillRect(kSpectrumX, kWaterfallY + kWaterfallH, kEyePlotW, 22, kPanel);
  char axis[32];
  const double start_mhz = (static_cast<double>(g_spectrum_center_hz) -
                            static_cast<double>(g_spectrum_span_hz) * 0.5) / 1e6;
  const double end_mhz = (static_cast<double>(g_spectrum_center_hz) +
                          static_cast<double>(g_spectrum_span_hz) * 0.5) / 1e6;
  std::snprintf(axis, sizeof(axis), "%.3f MHz", start_mhz);
  text(axis, kSpectrumX, kWaterfallY + kWaterfallH + 10, kMuted, 1, middle_left);
  std::snprintf(axis, sizeof(axis), "%.3f MHz", end_mhz);
  text(axis, kSpectrumX + kEyePlotW, kWaterfallY + kWaterfallH + 10, kMuted, 1, middle_right);
}

constexpr int kHealthRows[] = {202, 225, 248, 271, 294, 323, 346, 369, 392, 415, 438, 461};

void draw_signal_dynamic() {
  const Stats& stats = live_snapshot().decoder_stats;
  char value[40];
  std::snprintf(value, sizeof(value), "%s", lock_state_label(stats.lock));
  draw_signal_metric(0, kHealthRows[0], value, lock_state_color(stats.lock));
  std::snprintf(value, sizeof(value), "%u bps", stats.detected_baud);
  draw_signal_metric(1, kHealthRows[1], value);
  std::snprintf(value, sizeof(value), "%s", stats.inverted ? "INVERTED" : "NORMAL");
  draw_signal_metric(2, kHealthRows[2], value);
  std::snprintf(value, sizeof(value), "%+.1f Hz", static_cast<double>(stats.fsk_deviation_hz));
  draw_signal_metric(3, kHealthRows[3], value, kCyan);
  std::snprintf(value, sizeof(value), "%+.1f Hz", static_cast<double>(stats.frequency_offset_hz));
  draw_signal_metric(4, kHealthRows[4], value, kCyan);
  std::snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(stats.batches_synced));
  draw_signal_metric(5, kHealthRows[5], value);
  std::snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(stats.sync_losses));
  draw_signal_metric(6, kHealthRows[6], value, stats.sync_losses ? kYellow : TFT_WHITE);
  std::snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(stats.codewords_total));
  draw_signal_metric(7, kHealthRows[7], value);
  std::snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(stats.codewords_valid));
  draw_signal_metric(8, kHealthRows[8], value, kGreen);
  std::snprintf(value, sizeof(value), "%lu / %lu bits",
                static_cast<unsigned long>(stats.codewords_corrected),
                static_cast<unsigned long>(stats.corrected_bit_count));
  draw_signal_metric(9, kHealthRows[9], value, kYellow);
  std::snprintf(value, sizeof(value), "%lu",
                static_cast<unsigned long>(stats.codewords_uncorrectable));
  draw_signal_metric(10, kHealthRows[10], value, stats.codewords_uncorrectable ? kRed : TFT_WHITE);
  std::snprintf(value, sizeof(value), "%lu",
                static_cast<unsigned long>(stats.parity_failures));
  draw_signal_metric(11, kHealthRows[11], value, stats.parity_failures ? kRed : TFT_WHITE);

}

void draw_fec(const Stats& stats) {
  constexpr int kFecX = 36, kFecY = 512, kFecW = 278, kFecH = 18;
  M5.Display.fillRect(kFecX, kFecY, kFecW, kFecH, kBg);
  if (stats.fec_history_count) {
    const size_t count = std::min(stats.fec_history_count, Stats::kFecHistoryCapacity);
    for (size_t i = 0; i < count; ++i) {
      const size_t index = (stats.fec_history_write + Stats::kFecHistoryCapacity - count + i) %
                           Stats::kFecHistoryCapacity;
      const uint8_t outcome = stats.fec_history[index];
      const uint16_t color = outcome == 0 ? kGreen : outcome == 1 ? kYellow : kRed;
      const int x0 = kFecX + static_cast<int>(i) * kFecW / Stats::kFecHistoryCapacity;
      const int x1 = kFecX + static_cast<int>(i + 1) * kFecW / Stats::kFecHistoryCapacity;
      M5.Display.fillRect(x0, kFecY, std::max(1, x1 - x0 - 1), kFecH, color);
    }
  } else {
    text("NO CODEWORDS", kFecX + kFecW / 2, kFecY + kFecH / 2, kMuted, 1);
  }
}

void draw_signal_controls() {
  M5.Display.fillRoundRect(36, 540, 278, 36, 7, 0x0928);
  M5.Display.drawRoundRect(36, 540, 278, 36, 7, kCyan);
  M5.Display.fillRoundRect(36, 584, 278, 36, 7, 0x0928);
  M5.Display.drawRoundRect(36, 584, 278, 36, 7, kCyan);

  char line[48];
  std::snprintf(line, sizeof(line), "BAUD: %s", g_settings.baud_bps == 0 ? "AUTO" :
                g_settings.baud_bps == 512 ? "512" :
                g_settings.baud_bps == 1200 ? "1200" : "2400");
  text(line, 175, 558, kCyan, 1);
  text(g_settings.polarity_mode == 0 ? "POLARITY: AUTO" :
       g_settings.polarity_mode == 1 ? "POLARITY: NORMAL" : "POLARITY: INVERTED",
       175, 602, kCyan, 1);
}

void draw_signal() {
  const int left_h = kContentH;
  card(kSignalLeftX, kSignalLeftY, kSignalLeftW, left_h);
  text("DECODER HEALTH", kSignalLeftX + 16, kSignalLeftY + 24, kCyan, 1, middle_left);
  static constexpr const char* labels[] = {
      "SYNC STATE", "BAUD", "POLARITY", "FSK DEVIATION", "CARRIER OFFSET",
      "SYNCED BATCHES", "SYNC LOSSES", "CODEWORDS", "VALID", "CORRECTED",
      "UNCORRECTABLE", "PARITY FAILURES"};
  for (size_t i = 0; i < std::size(labels); ++i)
    text(labels[i], 36, kHealthRows[i], kMuted, 1, middle_left);
  M5.Display.drawFastHLine(36, 309, 278, kBorder);
  text("RECENT FEC OUTCOMES", 36, 494, kCyan, 1, middle_left);
  card(kSignalRightX, kSignalLeftY, kSignalRightW, kEyePlotH + 70);
  text("SYMBOL LATTICE  /  2-FSK PERSISTENCE", kSignalRightX + 20,
       kSignalLeftY + 24, kCyan, 1, middle_left);
  card(kSignalRightX, kRfCardY, kSignalRightW, kTabsY - kRfCardY - 12);
  text("RF SPECTRUM + WATERFALL  /  240 kHz  /  RELATIVE POWER", kSignalRightX + 20,
       kRfCardY + 24, kCyan, 1, middle_left);
  draw_signal_dynamic();
  draw_fec(live_snapshot().decoder_stats);
  draw_eye_lattice(live_snapshot().decoder_stats);
  draw_spectrum_waterfall();
  g_drawn_spectrum_revision = g_spectrum_revision;

  draw_signal_controls();
}

void frequency_editor_key(int x, int y, const char* label, bool accent = false,
                          bool disabled = false) {
  const uint16_t fill = disabled ? TFT_DARKGREY : accent ? 0x0928 : kPanel;
  const uint16_t edge = disabled ? kBorder : accent ? kCyan : 0x3a70;
  M5.Display.fillRoundRect(x, y, 100, 54, 8, fill);
  M5.Display.drawRoundRect(x, y, 100, 54, 8, edge);
  text(label, x + 50, y + 27, disabled ? kMuted : accent ? kCyan : TFT_WHITE, 1);
}

void frequency_editor_action(int x, int y, const char* label, bool accent = false,
                             bool disabled = false) {
  const uint16_t fill = disabled ? TFT_DARKGREY : accent ? 0x0928 : kPanel;
  const uint16_t edge = disabled ? kBorder : accent ? kCyan : 0x3a70;
  M5.Display.fillRoundRect(x, y, 190, 54, 8, fill);
  M5.Display.drawRoundRect(x, y, 190, 54, 8, edge);
  text(label, x + 95, y + 27, disabled ? kMuted : accent ? kCyan : TFT_WHITE, 1);
}

void draw_frequency_input() {
  M5.Display.fillRect(360, 216, 485, 46, kPanel);
  M5.Display.fillRect(310, 272, 660, 28, kBg);
  text(g_frequency_input, 370, 239, TFT_WHITE, 3, middle_left);
  if (g_frequency_error[0])
    text(g_frequency_error, 640, 286, kYellow, 1);

}

void draw_frequency_editor() {
  M5.Display.fillRoundRect(300, 118, 680, 500, 16, kBg);
  M5.Display.drawRoundRect(300, 118, 680, 500, 16, kCyan);
  text("POCSAG FREQUENCY TUNER", 640, 150, kCyan, 2);
  text("ENTER FREQUENCY IN MHz", 350, 190, kMuted, 1, middle_left);
  M5.Display.fillRoundRect(340, 210, 600, 58, 8, kPanel);
  M5.Display.drawRoundRect(340, 210, 600, 58, 8, kBorder);
  draw_frequency_input();
  text("MHz", 915, 239, kCyan, 1, middle_right);
  static constexpr const char* keys[4][3] = {
      {"1", "2", "3"}, {"4", "5", "6"}, {"7", "8", "9"}, {".", "0", "DEL"}};
  for (int row = 0; row < 4; ++row)
    for (int col = 0; col < 3; ++col)
      frequency_editor_key(350 + col * 120, 305 + row * 64, keys[row][col],
                           row == 3 && col == 1);

  frequency_editor_action(730, 305, "CLEAR");
  const bool has_vfo = g_settings.vfo_frequency_hz >= g_settings.min_frequency_hz &&
                       g_settings.vfo_frequency_hz <= g_settings.max_frequency_hz &&
                       g_settings.vfo_frequency_hz != 0;
  frequency_editor_action(730, 369, "USE HOME VFO", false, !has_vfo);
  frequency_editor_action(730, 433, "CANCEL");
  frequency_editor_action(730, 497, "APPLY", true);
  text("Example: 173.700  |  Up to 1 Hz entry precision",
       640, 584, kMuted, 1);
}

void begin_frequency_editor() {
  const auto& snapshot = live_snapshot();
  format_frequency_mhz(snapshot.frequency_hz ? snapshot.frequency_hz : g_settings.frequency_hz, g_frequency_input,
                       sizeof(g_frequency_input));
  g_frequency_error[0] = '\0';
  g_frequency_editor_open = true;
  draw_frequency_editor();
}

bool append_frequency_input(const char* token) {
  if (!token || !*token) return false;
  const size_t length = std::strlen(g_frequency_input);
  if (length + 1 >= sizeof(g_frequency_input)) return false;
  if (token[0] == '.') {
    if (std::strchr(g_frequency_input, '.')) return false;
    if (length == 0) g_frequency_input[0] = '0', g_frequency_input[1] = '\0';
    std::strcat(g_frequency_input, ".");
    return true;
  }
  if (token[0] < '0' || token[0] > '9') return false;
  const char* decimal = std::strchr(g_frequency_input, '.');
  const size_t integer_digits = decimal ? static_cast<size_t>(decimal - g_frequency_input) : length;
  const size_t fractional_digits = decimal ? std::strlen(decimal + 1) : 0;
  if ((!decimal && integer_digits >= 4) || (decimal && fractional_digits >= 6)) return false;
  std::strcat(g_frequency_input, token);
  return true;
}

void redraw_content();

void close_frequency_editor() {
  g_frequency_editor_open = false;
  draw_receiver_row();
  redraw_content();
}

Action handle_frequency_editor_touch(int32_t x, int32_t y) {
  g_frequency_error[0] = '\0';
  if (hit(x, y, 350, 305, 100, 54)) append_frequency_input("1");
  else if (hit(x, y, 470, 305, 100, 54)) append_frequency_input("2");
  else if (hit(x, y, 590, 305, 100, 54)) append_frequency_input("3");
  else if (hit(x, y, 350, 369, 100, 54)) append_frequency_input("4");
  else if (hit(x, y, 470, 369, 100, 54)) append_frequency_input("5");
  else if (hit(x, y, 590, 369, 100, 54)) append_frequency_input("6");
  else if (hit(x, y, 350, 433, 100, 54)) append_frequency_input("7");
  else if (hit(x, y, 470, 433, 100, 54)) append_frequency_input("8");
  else if (hit(x, y, 590, 433, 100, 54)) append_frequency_input("9");
  else if (hit(x, y, 350, 497, 100, 54)) append_frequency_input(".");
  else if (hit(x, y, 470, 497, 100, 54)) append_frequency_input("0");
  else if (hit(x, y, 590, 497, 100, 54)) {
    const size_t length = std::strlen(g_frequency_input);
    if (length) g_frequency_input[length - 1] = '\0';
  } else if (hit(x, y, 730, 305, 190, 54)) {
    g_frequency_input[0] = '\0';
  } else if (hit(x, y, 730, 369, 190, 54)) {
    if (g_settings.vfo_frequency_hz == 0) {
      std::snprintf(g_frequency_error, sizeof(g_frequency_error), "NO SAVED HOME VFO FREQUENCY");
    } else if (live_snapshot().scanning) {
      std::snprintf(g_frequency_error, sizeof(g_frequency_error), "STOP FIND PAGERS BEFORE TUNING");
    } else {
      const uint32_t selected = g_settings.vfo_frequency_hz;
      const bool changed = selected != g_settings.frequency_hz;
      g_settings.frequency_hz = selected;
      close_frequency_editor();
      return changed ? Action::settings_changed : Action::none;
    }
  } else if (hit(x, y, 730, 433, 190, 54)) {
    close_frequency_editor();
    return Action::none;
  } else if (hit(x, y, 730, 497, 190, 54)) {
    if (live_snapshot().scanning) {
      std::snprintf(g_frequency_error, sizeof(g_frequency_error), "STOP FIND PAGERS BEFORE TUNING");
    } else {
      uint32_t frequency_hz = 0;
      if (!parse_frequency_mhz(g_frequency_input, g_settings.min_frequency_hz,
                               g_settings.max_frequency_hz, &frequency_hz)) {
        std::snprintf(g_frequency_error, sizeof(g_frequency_error),
                      "INVALID FREQUENCY OR OUTSIDE RECEIVER RANGE");
      } else {
        const bool changed = frequency_hz != g_settings.frequency_hz;
        g_settings.frequency_hz = frequency_hz;
        close_frequency_editor();
        return changed ? Action::settings_changed : Action::none;
      }
    }
  } else if (!hit(x, y, 300, 118, 680, 500)) {
    close_frequency_editor();
    return Action::none;
  }
  draw_frequency_input();
  return Action::none;
}

void kpi_card(int index, int x, int y, int w, int h, const char* label, const char* value,
              uint16_t value_color) {
  static char previous[4][24]{};
  if (!g_layout && std::strcmp(previous[index], value) == 0) return;
  std::snprintf(previous[index], sizeof(previous[index]), "%s", value);
  if (g_layout) {
    card(x, y, w, h);
    text(label, x + 16, y + 22, kMuted, 1, middle_left);
  } else M5.Display.fillRect(x + 8, y + 38, w - 16, 36, kPanel);
  text(value, x + w / 2, y + h / 2 + 10, value_color, 2);
}

void draw_activity() {
  const Stats& stats = live_snapshot().decoder_stats;

  const int kpi_y = kBodyY, kpi_h = 90, kpi_gap = 16;
  const int kpi_w = (1240 - kpi_gap * 3) / 4;
  char value[24];

  snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(stats.messages_decoded));
  kpi_card(0, 20, kpi_y, kpi_w, kpi_h, "TOTAL MESSAGES", value, TFT_WHITE);

  snprintf(value, sizeof(value), "%u", static_cast<unsigned>(live_snapshot().identity_count));
  kpi_card(1, 20 + (kpi_w + kpi_gap), kpi_y, kpi_w, kpi_h, "ACTIVE IDS", value, TFT_WHITE);

  const uint32_t total_codewords = stats.codewords_total;
  const float valid_pct = total_codewords
                               ? 100.0f * static_cast<float>(stats.codewords_valid) /
                                     static_cast<float>(total_codewords)
                               : 0.0f;
  snprintf(value, sizeof(value), "%.1f%%", static_cast<double>(valid_pct));
  kpi_card(2, 20 + 2 * (kpi_w + kpi_gap), kpi_y, kpi_w, kpi_h, "VALID CODEWORDS", value, kGreen);

  snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(stats.codewords_uncorrectable));
  kpi_card(3, 20 + 3 * (kpi_w + kpi_gap), kpi_y, kpi_w, kpi_h, "UNCORRECTABLE", value, kRed);

  const int panel_y = kpi_y + kpi_h + 16;
  const int panel_h = kBodyY + kContentH - panel_y;
  const int panel_gap = 16;
  const int panel_w = (1240 - panel_gap) / 2;

  // Left: message-type distribution.
  if (g_layout || g_dirty.distribution) {
    card(20, panel_y, panel_w, panel_h);
    text("MESSAGE TYPE DISTRIBUTION", 44, panel_y + 24, kCyan, 1, middle_left);
    const uint32_t type_counts[3] = {stats.messages_alpha, stats.messages_numeric,
                                      stats.messages_tone_only};
    const char* type_labels[3] = {"ALPHA", "NUMERIC", "TONE ONLY"};
    const uint16_t type_colors[3] = {kGreen, kCyan, kMuted};
    uint32_t type_max = 1;
    for (uint32_t count : type_counts) type_max = std::max(type_max, count);
    const int bar_x0 = 160, bar_max_w = panel_w - 200;
    for (int i = 0; i < 3; ++i) {
      const int y = panel_y + 66 + i * 56;
      text(type_labels[i], 44, y, TFT_WHITE, 1, middle_left);
      const int bar_w = static_cast<int>(static_cast<uint64_t>(type_counts[i]) * bar_max_w / type_max);
      M5.Display.fillRect(bar_x0, y - 12, std::max(bar_w, 2), 24, type_colors[i]);
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(type_counts[i]));
      text(value, bar_x0 + bar_max_w + 16, y, TFT_WHITE, 1, middle_left);
    }
    if (stats.messages_decoded == 0)
      text("NO MESSAGES YET", 44 + panel_w / 2 - 44, panel_y + panel_h / 2 + 40, kMuted, 1);
  }
  if (!g_layout && !g_dirty.identities) return;

  // Right: top CAPCODEs by hit count (sorted from the bounded identity
  // snapshot -- a small, cheap sort of at most kIdentityCapacity entries).
  const int right_x = 20 + panel_w + panel_gap;
  card(right_x, panel_y, panel_w, panel_h);
  text("TOP CAPCODES", right_x + 24, panel_y + 24, kCyan, 1, middle_left);
  if (live_snapshot().identity_count == 0) {
    text("NO CAPCODES OBSERVED YET", right_x + panel_w / 2, panel_y + panel_h / 2, kMuted, 1);
    return;
  }
  size_t order[kIdentityCapacity];
  const size_t identity_count = std::min(live_snapshot().identity_count, kIdentityCapacity);
  for (size_t i = 0; i < identity_count; ++i) order[i] = i;
  std::sort(order, order + identity_count, [](size_t a, size_t b) {
    return live_snapshot().identities[a].hit_count > live_snapshot().identities[b].hit_count;
  });
  const size_t top_count = std::min<size_t>(identity_count, 8);
  uint32_t top_max = 1;
  for (size_t i = 0; i < top_count; ++i)
    top_max = std::max(top_max, live_snapshot().identities[order[i]].hit_count);
  const int top_bar_x0 = right_x + 200, top_bar_max_w = panel_w - 240;
  for (size_t i = 0; i < top_count; ++i) {
    const IdentitySummary& id = live_snapshot().identities[order[i]];
    const int y = panel_y + 56 + static_cast<int>(i) * 40;
    char capcode[16];
    snprintf(capcode, sizeof(capcode), "%lu", static_cast<unsigned long>(id.capcode));
    text(id.alias[0] ? id.alias : capcode, right_x + 24, y, TFT_WHITE, 1, middle_left);
    const int bar_w =
        static_cast<int>(static_cast<uint64_t>(id.hit_count) * top_bar_max_w / top_max);
    M5.Display.fillRect(top_bar_x0, y - 10, std::max(bar_w, 2), 20, kGreen);
    snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(id.hit_count));
    text(value, top_bar_x0 + top_bar_max_w + 16, y, TFT_WHITE, 1, middle_left);
  }
}

void draw_id_age(const IdentitySummary& id) {
  char value[64];
  M5.Display.fillRect(628, 351, 400, 24, kPanel);
  snprintf(value, sizeof(value), "LAST SEEN   %lu s ago",
           static_cast<unsigned long>((millis() - static_cast<uint32_t>(id.last_seen_ms)) / 1000));
  text(value, 630, 363, kMuted, 1, middle_left);
}

void draw_ids() {
  const auto& snapshot = live_snapshot();
  card(20, kBodyY, 570, kContentH);
  card(606, kBodyY, 654, kContentH);
  text("CAPCODE DIRECTORY", 40, 180, kCyan, 1, middle_left);
  text("ID DETAILS", 628, 180, kCyan, 1, middle_left);
  const size_t count = std::min(snapshot.identity_count, kIdentityCapacity);
  if (!count) {
    text("No pager IDs received yet", 305, 340, kMuted, 1);
    text("Details appear after a decoded message", 933, 340, kMuted, 1);
    return;
  }
  g_selected_id = std::min(g_selected_id, count - 1);
  text("CAPCODE", 42, 207, kMuted, 1, middle_left);
  text("ALIAS", 200, 207, kMuted, 1, middle_left);
  text("HITS", 558, 207, kMuted, 1, middle_right);
  for (size_t i = 0; i < count; ++i) {
    const auto& id = snapshot.identities[i];
    const int y = 237 + static_cast<int>(i) * 33;
    if (i == g_selected_id) {
      M5.Display.fillRoundRect(30, y - 16, 550, 33, 5, 0x0928);
      M5.Display.drawRoundRect(30, y - 16, 550, 33, 5, kCyan);
    }
    char value[24];
    snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(id.capcode));
    text(value, 42, y, TFT_WHITE, 1, middle_left);
    preview(id.alias[0] ? id.alias : "Unassigned", 200, y, 245, id.alias[0] ? kCyan : kMuted);
    snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(id.hit_count));
    text(value, 558, y, kGreen, 1, middle_right);
  }
  const auto& id = snapshot.identities[g_selected_id];
  preview(id.alias[0] ? id.alias : "Unassigned pager", 630, 221, 600, kCyan, 2);
  char value[80];
  snprintf(value, sizeof(value), "CAPCODE   %lu", static_cast<unsigned long>(id.capcode));
  text(value, 630, 258, TFT_WHITE, 1, middle_left);
  snprintf(value, sizeof(value), "GROUP     %s", id.group[0] ? id.group : "Unassigned");
  text(value, 630, 293, kMuted, 1, middle_left);
  snprintf(value, sizeof(value), "TOTAL HITS   %lu", static_cast<unsigned long>(id.hit_count));
  text(value, 630, 328, kGreen, 1, middle_left);
  draw_id_age(id);
  text("LATEST MESSAGE IN SESSION", 630, 411, kCyan, 1, middle_left);
  for (size_t i = 0; i < snapshot.message_count; ++i) {
    if (snapshot.messages[i].capcode == id.capcode) {
      preview(snapshot.messages[i].text, 630, 450, 596);
      return;
    }
  }
  text("No message retained in recent history", 630, 450, kMuted, 1, middle_left);
}

void draw_archive() {
  const auto& snapshot = live_snapshot();
  card(20, kBodyY, 740, kContentH);
  card(776, kBodyY, 484, kContentH);
  text("SESSION MESSAGES", 42, 180, kCyan, 1, middle_left);
  text("Recent messages in RAM / cleared on restart", 42, 207, kMuted, 1, middle_left);
  text("MESSAGE DETAILS", 798, 180, kCyan, 1, middle_left);
  const size_t count = std::min(snapshot.message_count, kRecentMessageCapacity);
  if (!count) {
    text("No messages received yet", 390, 340, kMuted, 1);
    return;
  }
  g_selected_message = std::min(g_selected_message, count - 1);
  for (size_t i = 0; i < count; ++i) {
    const auto& m = snapshot.messages[i];
    const int y = 237 + static_cast<int>(i) * 33;
    if (i == g_selected_message) {
      M5.Display.fillRoundRect(30, y - 16, 720, 33, 5, 0x0928);
      M5.Display.drawRoundRect(30, y - 16, 720, 33, 5, kCyan);
    }
    char code[24];
    snprintf(code, sizeof(code), "%lu", static_cast<unsigned long>(m.capcode));
    text(code, 42, y, kCyan, 1, middle_left);
    preview(m.text_length ? m.text : "(no text)", 196, y, 530);
  }
  const auto& m = snapshot.messages[g_selected_message];
  char value[64];
  snprintf(value, sizeof(value), "CAPCODE %lu", static_cast<unsigned long>(m.capcode));
  text(value, 800, 221, TFT_WHITE, 1, middle_left);
  snprintf(value, sizeof(value), "%u bps / %s / FUNC %u", m.baud, message_type_label(m.type), m.function);
  text(value, 800, 255, kMuted, 1, middle_left);
  snprintf(value, sizeof(value), "Corrected bits %u / bad words %u", m.corrected_bits, m.uncorrectable_words);
  text(value, 800, 289, m.uncorrectable_words ? kRed : kGreen, 1, middle_left);
  text("MESSAGE TEXT", 800, 332, kCyan, 1, middle_left);
  // Fixed-width chunks fit the bounded detail card; all stored text is short.
  M5.Display.setFont(&fonts::DejaVu18);
  const char* cursor = m.text;
  int y = 366;
  while (*cursor && y < 610) {
    char line[kMaxMessageChars]{};
    size_t n = 0;
    while (cursor[n] && cursor[n] != '\n' && n + 1 < sizeof(line)) {
      line[n] = cursor[n] < ' ' ? ' ' : cursor[n];
      line[n + 1] = '\0';
      if (M5.Display.textWidth(line) > 430) { line[n] = '\0'; break; }
      ++n;
    }
    if (!n && *cursor != '\n') break;
    text(line, 800, y, TFT_WHITE, 1, middle_left);
    cursor += n;
    if (*cursor == '\n') ++cursor;
    y += 26;
  }
  if (*cursor) text("...", 800, 612, kMuted, 1, middle_left);
}
void redraw_content() {
  g_layout = true;
  // The five layouts share outer margins. Only the incoming card gutters can reveal old pixels.
  constexpr int y = kBodyY;
  if (g_view == View::live) {
    M5.Display.fillRect(kHeroX + kHeroW, y, 16, kHeroH, kBg);
    M5.Display.fillRect(20, y + kHeroH, 1240, 16, kBg);
  } else if (g_view == View::signal) {
    M5.Display.fillRect(330, y, 16, kContentH, kBg);
    M5.Display.fillRect(346, y + kEyePlotH + 70, 914, kRfCardY - y - kEyePlotH - 70, kBg);
  } else if (g_view == View::activity) {
    for (int i = 1; i < 4; ++i) M5.Display.fillRect(20 + i * 314 - 16, y, 16, 90, kBg);
    M5.Display.fillRect(20, y + 90, 1240, 16, kBg);
    M5.Display.fillRect(632, y + 106, 16, kContentH - 106, kBg);
  } else {
    M5.Display.fillRect(g_view == View::ids ? 590 : 760, y, 16, kContentH, kBg);
  }
  switch (g_view) {
    case View::live: draw_live(); break;
    case View::ids: draw_ids(); break;
    case View::signal: draw_signal(); break;
    case View::activity: draw_activity(); break;
    case View::archive: draw_archive(); break;
    default: break;
  }
  g_layout = false;
  g_dirty = {};
}

void redraw() {
  M5.Display.fillScreen(kBg);
  draw_header();
  draw_receiver_row();
  redraw_content();
  draw_tabs();
  if (g_frequency_editor_open) draw_frequency_editor();
  M5.Display.setFont(nullptr);
}

}  // namespace

void enter(const Settings& settings_value) {
  g_settings = settings_value;
  g_view = View::live;
  g_frequency_editor_open = false;
  if (!ensure_live_snapshot()) {
    g_active = false;
    g_live = false;
    return;
  }
  (void)ensure_waterfall_history();
  reset_signal_history();
  g_active = true;
  g_last_draw_ms = millis();
  redraw();
}

void leave() {
  delete g_eye; g_eye = nullptr;
  delete g_trace; g_trace = nullptr;
  g_active = false;
  g_frequency_editor_open = false;
  if (g_waterfall_history) {
    heap_caps_free(g_waterfall_history);
    g_waterfall_history = nullptr;
  }
  reset_signal_history();
  M5.Display.setFont(nullptr);
}

void draw() {
  if (g_active) redraw();
}

void update() {
  if (!g_active || !g_live || g_frequency_editor_open) return;
  const uint32_t now = millis();
  if (now - g_last_draw_ms < (g_view == View::signal ? 140u : 1000u)) return;
  g_last_draw_ms = now;
  draw_receiver_values();
  const auto& s = live_snapshot();
  switch (g_view) {
    case View::live: draw_live(); break;
    case View::ids:
      if (g_dirty.identities || g_dirty.messages) draw_ids();
      else if (s.identity_count) draw_id_age(s.identities[g_selected_id]);
      break;
    case View::activity: if (g_dirty.activity || g_dirty.identities) draw_activity(); break;
    case View::archive: if (g_dirty.messages) draw_archive(); break;
    case View::signal:
      draw_signal_dynamic();
      if (g_dirty.eye) draw_eye_lattice(s.decoder_stats);
      if (g_dirty.fec) draw_fec(s.decoder_stats);
      if (g_drawn_spectrum_revision != g_spectrum_revision) {
        draw_spectrum_waterfall();
        g_drawn_spectrum_revision = g_spectrum_revision;
      }
      break;
    default: break;
  }
  g_dirty = {};
}

void set_live_snapshot(const Snapshot& snapshot) {
  if (!ensure_live_snapshot()) return;
  const auto& old = live_snapshot();
  const auto& a = old.decoder_stats;
  const auto& b = snapshot.decoder_stats;
  const bool scan = old.scanning != snapshot.scanning;
  g_dirty.messages |= old.message_count != snapshot.message_count ||
      memcmp(old.messages, snapshot.messages, std::min(snapshot.message_count, kRecentMessageCapacity) * sizeof(DisplayMessage)) != 0;
  g_dirty.identities |= old.identity_count != snapshot.identity_count ||
      memcmp(old.identities, snapshot.identities, std::min(snapshot.identity_count, kIdentityCapacity) * sizeof(IdentitySummary)) != 0;
  g_dirty.hero |= scan || (snapshot.scanning ?
      old.scan_index != snapshot.scan_index || old.scan_frequency_hz != snapshot.scan_frequency_hz || old.scan_count != snapshot.scan_count :
      !snapshot.message_count && (a.lock != b.lock || a.batches_synced != b.batches_synced ||
          a.codewords_total != b.codewords_total || old.receiving != snapshot.receiving));
  g_dirty.inbox |= scan || old.candidate_count != snapshot.candidate_count;
  g_dirty.status |= a.detected_baud != b.detected_baud || a.codewords_valid != b.codewords_valid ||
      a.codewords_corrected != b.codewords_corrected || a.codewords_uncorrectable != b.codewords_uncorrectable;
  g_dirty.soft |= a.soft_symbol_count != b.soft_symbol_count || a.soft_symbol_write != b.soft_symbol_write ||
      memcmp(a.soft_symbols, b.soft_symbols, sizeof(b.soft_symbols)) != 0;
  g_dirty.distribution |= a.messages_decoded != b.messages_decoded || a.messages_alpha != b.messages_alpha ||
      a.messages_numeric != b.messages_numeric || a.messages_tone_only != b.messages_tone_only;
  g_dirty.activity |= g_dirty.distribution || a.codewords_total != b.codewords_total || a.codewords_valid != b.codewords_valid ||
      a.codewords_uncorrectable != b.codewords_uncorrectable;
  g_dirty.fec |= a.fec_history_count != b.fec_history_count || a.fec_history_write != b.fec_history_write ||
      memcmp(a.fec_history, b.fec_history, sizeof(b.fec_history)) != 0;
  g_dirty.eye |= (a.lock == LockState::locked) != (b.lock == LockState::locked) ||
      (b.lock == LockState::locked && (a.eye_sample_count != b.eye_sample_count ||
       a.eye_sample_write != b.eye_sample_write || a.eye_samples_per_symbol != b.eye_samples_per_symbol ||
       memcmp(a.eye_samples, b.eye_samples, sizeof(b.eye_samples)) != 0 ||
       memcmp(a.eye_sample_phases, b.eye_sample_phases, sizeof(b.eye_sample_phases)) != 0));
  live_snapshot() = snapshot;
  g_live = true;
}

void set_spectrum_snapshot(const float* levels, size_t count, uint32_t center_hz,
                           uint32_t sample_rate_hz, uint32_t timestamp_ms) {
  offer_spectrum_snapshot(levels, count, center_hz, sample_rate_hz, timestamp_ms);
}

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return Action::none;
  if (audio_header::home_hit(x, y)) return Action::exit;
  if (audio_header::settings_hit(x, y)) return Action::none;
  if (g_frequency_editor_open) return handle_frequency_editor_touch(x, y);
  if (hit(x, y, kTunerX, kReceiverY, kTunerW, kReceiverH)) {
    begin_frequency_editor();
    return Action::none;
  }
  if (g_view == View::live &&
      hit(x, y, kScanButtonX, kScanButtonY, kScanButtonW, kScanButtonH))
    return live_snapshot().scanning ? Action::scan_cancelled : Action::scan_requested;
  if (g_view == View::signal && hit(x, y, 36, 540, 278, 36)) {
    g_settings.baud_bps = g_settings.baud_bps == 0 ? 512 :
        g_settings.baud_bps == 512 ? 1200 : g_settings.baud_bps == 1200 ? 2400 : 0;
    draw_signal_controls();
    return Action::settings_changed;
  }
  if (g_view == View::signal && hit(x, y, 36, 584, 278, 36)) {
    g_settings.polarity_mode = (g_settings.polarity_mode + 1) % 3;
    draw_signal_controls();
    return Action::settings_changed;
  }
  if (g_view == View::ids && x >= 30 && x < 580 && y >= 221 && y < 617) {
    const size_t index = (y - 221) / 33;
    if (index < live_snapshot().identity_count && index != g_selected_id) { g_selected_id = index; draw_ids(); }
    return Action::none;
  }
  if (g_view == View::archive && x >= 30 && x < 750 && y >= 221 && y < 617) {
    const size_t index = (y - 221) / 33;
    if (index < live_snapshot().message_count && index != g_selected_message) { g_selected_message = index; draw_archive(); }
    return Action::none;
  }
  if (y >= kTabsY && y < 720 && x >= 0 && x < 1280) {
    const View previous = g_view;
    g_view = static_cast<View>(x / kTabW);
    if (previous != g_view) {
      draw_tabs(previous);
      redraw_content();
    }
    return Action::none;
  }
  return Action::none;
}

const Settings& settings() { return g_settings; }

uint8_t view() { return static_cast<uint8_t>(g_view); }

bool active() { return g_active; }

bool self_check() {
  // Runs before the splash: validate layout without drawing or seeding
  // the live dashboard with synthetic messages.
  return static_cast<uint8_t>(View::count) == 5 && kTabW * 5 == 1280 &&
         kHeaderH < kTabsY && kTabsY < 720 && kContentH > 0 &&
         audio_header::self_check();
}

bool interaction_check() {
  if (!g_active) return false;
  const Settings saved = g_settings;
  const View saved_view = g_view;
  bool ok = self_check() && g_active && g_view == saved_view;
  for (int i = 0; i < 5; ++i) {
    ok = handle_touch(i * kTabW + 128, 680) == Action::none &&
         static_cast<int>(g_view) == i && ok;
  }
  (void)handle_touch(640, 680);
  for (int i = 0; i < 4; ++i)
    ok = handle_touch(170, 558) == Action::settings_changed && ok;
  for (int i = 0; i < 3; ++i)
    ok = handle_touch(170, 602) == Action::settings_changed && ok;
  ok = g_settings.baud_bps == saved.baud_bps &&
       g_settings.polarity_mode == saved.polarity_mode && ok;

  if (!live_snapshot().scanning && saved.min_frequency_hz <= 173700000u &&
      saved.max_frequency_hz >= 173700000u) {
    (void)handle_touch(kTunerX + kTunerW / 2, kReceiverY + kReceiverH / 2);  // open the always-visible frequency field
    (void)handle_touch(825, 332); // clear the input
    (void)handle_touch(400, 332); // 1
    (void)handle_touch(400, 460); // 7
    (void)handle_touch(640, 332); // 3
    (void)handle_touch(400, 524); // .
    (void)handle_touch(400, 460); // 7
    (void)handle_touch(520, 524); // 0
    (void)handle_touch(520, 524); // 0
    ok = handle_touch(825, 524) == Action::settings_changed &&
         g_settings.frequency_hz == 173700000u && ok;
  }
  g_frequency_editor_open = false;
  (void)handle_touch(128, 680);
  ok = handle_touch(kScanButtonX + 10, kScanButtonY + 10) ==
       (live_snapshot().scanning ? Action::scan_cancelled : Action::scan_requested) && ok;
  g_settings = saved;
  g_view = saved_view;
  g_frequency_editor_open = false;
  redraw();
  return ok;
}

}  // namespace orcsdr::pocsag

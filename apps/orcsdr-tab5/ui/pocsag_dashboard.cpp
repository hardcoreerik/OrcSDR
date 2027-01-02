#include "pocsag_dashboard.hpp"
#include "battery_gauge.hpp"
#include "pager_forecast.hpp"
#include "pocsag_protocol_mask.hpp"
#include "pocsag_canvas.hpp"
#include "pocsag_latin1_fonts.hpp"
#include "pocsag_signal_anim.hpp"
#include "screen_controller.hpp"
#include "freq_keypad.hpp"
#include "text_editor.hpp"

#include "dashboard_audio_control.hpp"
#include "dashboard_info_button.hpp"
#include "orc_badge.hpp"
#if ORCSDR_COMPACT_UI
#include "compact_ui.hpp"
#include "pocsag_compact_layout.hpp"
#endif

#include <M5Unified.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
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
constexpr uint16_t kPurple = 0xB3DF;
constexpr uint16_t kMuted = 0x9cf3;
constexpr int kTabCount = 5;
#if ORCSDR_COMPACT_UI
using namespace layout;   // the 480x480 geometry, under the names the shared code below uses
#else
constexpr int kHeaderH = 100;
constexpr int kTabsY = 646;
constexpr int tab_x(int i) { return (i * 1280) / kTabCount; }
constexpr int tab_w(int i) { return tab_x(i + 1) - tab_x(i); }
// The receiver row (frequency; tap to tune) sits under the status-bar divider on every tab, so the frequency is
// not in the status bar itself.
constexpr int kRowY = kHeaderH + 4, kRowH = 48;
// Content area between the receiver row and tab bar, with a 6px gap above and a
// 12px bottom margin so cards never overlap the tab strip.
constexpr int kBodyY = kRowY + kRowH + 6;
constexpr int kContentH = kTabsY - kBodyY - 12;
// The widest card: the session list. Everything repainted on a live tick is composed off screen (pocsag_canvas.hpp).
constexpr size_t kLargestCardPixels = 740u * static_cast<size_t>(kContentH);
#endif
constexpr int kListRows = 12;   // rows the IDs and Session lists show: everything the snapshot retains
constexpr size_t kWrapLineCap = 96;
Ink ink;
OffScreen g_off;
template <class Fn> void compose(int x, int y, int w, int h, uint16_t background, Fn&& fn) {
  g_off.set_capacity(kLargestCardPixels);
  g_off.compose(ink, x, y, w, h, background, fn);
}

Settings g_settings;
View g_view = View::live;
bool g_active = false;
bool g_live = false;
uint32_t g_drawn_revision = 0;
size_t g_selected_id = 0;
Snapshot* g_snapshot = nullptr;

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

// What each list row on the screen shows, so a tap picks that entry even if a newer snapshot has moved the list. Zero: the
// row is blank. Without this record (no memory for it) rows cannot be told apart, so they are not selectable.
struct PaintedRows {
  uint32_t ids[kListRows];
  uint32_t pages[kListRows];
  uint32_t signal[kListRows];
};
PaintedRows* g_painted = nullptr;
Snapshot* g_before_demo = nullptr;   // the real snapshot while the documentation demo is showing
bool g_live_before_demo = false;

bool ensure_painted() {
  if (!g_painted) {
    g_painted = static_cast<PaintedRows*>(heap_caps_malloc(sizeof(PaintedRows), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (g_painted) *g_painted = PaintedRows{};
  }
  return g_painted != nullptr;
}

uint32_t page_id(const DisplayMessage& m) {
  const uint32_t id = (m.capcode * 16777619u) ^ static_cast<uint32_t>(m.timestamp_ms);
  return id ? id : 1u;   // zero marks a blank row
}

bool g_keypad = false;
bool g_entry_rejected = false;
char g_entry[16] = {};
uint32_t g_row_hz = 0;
bool g_row_scanning = false;
uint8_t g_row_mode = 0;
uint8_t g_row_wl_count = 0;
bool g_row_holding = false;
uint32_t g_row_db_hash = 0;
size_t g_channels_page = 0;
uint8_t g_selected_scope = 0;
uint32_t g_toggled_wl_hz = 0;
bool g_info_open = false;
uint8_t g_info_page = 0;
constexpr uint8_t kInfoPages = 3;
uint32_t g_clear_confirm_until_ms = 0;
enum class PopupMode : uint8_t { none, message_detail, activity_stats, channel_detail };
PopupMode g_popup = PopupMode::none;
struct InspectorState {
  DisplayMessage popup_msg{};
  uint8_t scratch_bytes[kMaxMessageChars]{};
  char decoded_text[kMaxMessageChars * 4]{};
  char lcd_text[kMaxMessageChars * 4]{};
};
InspectorState* g_inspector = nullptr;
InspectView g_inspect_view = InspectView::text;
// True once the user taps a view tab; until then a weather page opens on its forecast.
bool g_inspect_view_explicit = false;
pager_app::InspectProfile g_inspect_profile = pager_app::InspectProfile::auto_detect;

bool ensure_inspector() {
  if (!g_inspector) {
    void* memory = heap_caps_malloc(sizeof(InspectorState), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) memory = heap_caps_malloc(sizeof(InspectorState), MALLOC_CAP_8BIT);
    if (memory) g_inspector = new (memory) InspectorState();
  }
  return g_inspector != nullptr;
}
uint32_t g_popup_channel_hz = 0;
enum class TextEditTarget : uint8_t { none, channel_label, channel_notes, capcode_alias, capcode_group };
TextEditTarget g_text_edit = TextEditTarget::none;
uint32_t g_edited_channel_hz = 0;
uint32_t g_edited_capcode = 0;
uint32_t g_edited_capcode_freq_hz = 0;
char g_edited_text[52]{};
ChannelFilter g_chan_filter = ChannelFilter::all;
ChannelSort g_chan_sort = ChannelSort::verified;
bool g_capcode_this_freq = false;
size_t g_capcode_page = 0;
uint32_t g_pages_capcode_filter = 0;

struct CapcodeStore {
  IdentitySummary items[kCapcodeListCapacity]{};
  size_t count = 0;
  uint32_t revision = 0;
};
CapcodeStore* g_capcode_store = nullptr;

bool ensure_capcode_store() {
  if (!g_capcode_store) {
    void* memory = heap_caps_malloc(sizeof(CapcodeStore), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) memory = heap_caps_malloc(sizeof(CapcodeStore), MALLOC_CAP_8BIT);
    if (memory) g_capcode_store = new (memory) CapcodeStore();
  }
  return g_capcode_store != nullptr;
}

struct ChannelStore {
  ChannelRow rows[kChannelListCapacity]{};
  size_t count = 0;
  uint32_t revision = 0;
  WatchlistChip watchlist[kWatchlistDisplayCapacity]{};
  size_t watchlist_count = 0;
  uint32_t watchlist_revision = 0;
};
ChannelStore* g_channel_store = nullptr;

struct PageHistoryStore {
  DisplayMessage items[kPageHistoryCapacity]{};
  size_t count = 0;
  uint32_t revision = 0;
};
PageHistoryStore* g_page_history = nullptr;
uint8_t g_pages_filter = 0;  // 0=ALL, 1=FLEX, 2=POCSAG, 3=ALPHA, 4=NUM
size_t g_pages_page = 0;
size_t g_pages_selected = 0;
uint32_t g_pages_pinned_id = 0;

bool ensure_page_history() {
  if (!g_page_history) {
    void* memory = heap_caps_malloc(sizeof(PageHistoryStore), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) memory = heap_caps_malloc(sizeof(PageHistoryStore), MALLOC_CAP_8BIT);
    if (memory) g_page_history = new (memory) PageHistoryStore();
  }
  return g_page_history != nullptr;
}

bool ensure_channel_store() {
  if (!g_channel_store) {
    void* memory = heap_caps_malloc(sizeof(ChannelStore), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) memory = heap_caps_malloc(sizeof(ChannelStore), MALLOC_CAP_8BIT);
    if (memory) g_channel_store = new (memory) ChannelStore();
  }
  return g_channel_store != nullptr;
}

Snapshot& live_snapshot() {
  return *g_snapshot;
}

void text(const char* value, int x, int y, uint16_t color = TFT_WHITE, int size = 2,
          textdatum_t datum = middle_center) {
  set_text_font(ink, size, value);
  ink.setTextDatum(datum);
  ink.setTextSize(1);
  ink.setTextColor(color);
  ink.drawString(value, x, y);
}

void card(int x, int y, int w, int h) {
  ink.fillRoundRect(x, y, w, h, 12, kPanel);
  ink.drawRoundRect(x, y, w, h, 12, kBorder);
}

void preview(const char* value, int x, int y, int width, uint16_t color = TFT_WHITE,
             int size = 1) {
  char line[kWrapLineCap];
  snprintf(line, sizeof(line), "%s", value);
  for (char* p = line; *p; ++p) if (*p < ' ') *p = ' ';
  size_t length = trim_partial_utf8(line, std::strlen(line));
  set_text_font(ink, size == 1 ? 1 : 2, line);
  if (ink.textWidth(line) > width) {
    while (length && ink.textWidth(line) + ink.textWidth("...") > width) {
      line[--length] = '\0';
      length = trim_partial_utf8(line, length);
    }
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
    case MessageType::raw: return "RAW WORDS";
    default: return "UNKNOWN";
  }
}

// ERMES transparent data: hex text (MSB nibble first, '?' for an unreadable nibble) with an exact bit length.
bool is_ermes_binary_msg(const DisplayMessage& m) { return m.is_ermes && m.type == MessageType::raw; }

bool is_flex_binary_msg(const DisplayMessage& m) {
  return m.vector_type == pager_app::VectorType::flex_binary ||
         (m.is_flex && m.type == MessageType::raw);
}

// Only a complete page with no decode errors is read as a weather record.
bool weather_forecast(const DisplayMessage& m, pager_app::Forecast* out) {
  if (!m.is_flex || m.type != MessageType::alpha || m.encrypted || m.decrypted || m.uncorrectable_words || m.truncated ||
      m.incomplete || m.frag_gap)
    return false;
  return pager_app::parse_forecast(m.original_text(), m.original_length(), out);
}

bool is_weather_page(const DisplayMessage& m) {
  pager_app::Forecast forecast;
  return weather_forecast(m, &forecast);
}

// A weather page opens on its forecast (APP) unless the user chose a view; every other page uses the chosen view.
InspectView effective_view(const DisplayMessage& m) {
  if (!g_inspect_view_explicit && g_inspect_view == InspectView::text &&
      g_inspect_profile == pager_app::InspectProfile::auto_detect && is_weather_page(m))
    return InspectView::app;
  return g_inspect_view;
}

// The page list row: "WEATHER <town>" on the left and today's high/low on the right, so a long town is clipped
// without taking the temperatures with it.
bool weather_row_summary(const DisplayMessage& m, char* label, size_t label_cap, char* temps, size_t temps_cap) {
  pager_app::Forecast f;
  if (!weather_forecast(m, &f)) return false;
  snprintf(label, label_cap, "WEATHER  %s", f.location);
  snprintf(temps, temps_cap, "HI %d  LO %d F", static_cast<int>(f.high[0]), static_cast<int>(f.low[0]));
  return true;
}

const char* message_type_label(const DisplayMessage& m) {
  if (is_flex_binary_msg(m) || is_ermes_binary_msg(m)) return "BINARY";
  if (is_weather_page(m)) return "WEATHER";
  return message_type_label(m.type);
}

// One honest quality line for a page: anything that makes the text less than
// the full, certain message the transmitter sent is named, worst first.
const char* message_quality(const DisplayMessage& m, uint16_t* color) {
  if (m.uncorrectable_words) { *color = kRed; return "UNCORRECTABLE"; }
  if (m.frag_gap) { *color = kRed; return "FRAG GAP"; }
  if (m.incomplete) { *color = kRed; return "INCOMPLETE"; }
  if (m.truncated) { *color = kYellow; return "TRUNCATED"; }
  if (m.app.security == pager_app::SecurityClass::decrypt_authenticated) {
    *color = kGreen;
    return "AUTH DEC";
  }
  if (m.app.security == pager_app::SecurityClass::decrypt_app_valid) {
    *color = kCyan;
    return "APP VALID";
  }
  if (m.app.security == pager_app::SecurityClass::decrypt_candidate || m.decrypted) {
    *color = kCyan;
    return "CAND DEC";
  }
  if (m.app.security == pager_app::SecurityClass::decrypt_failed) {
    *color = kRed;
    return "DEC FAIL";
  }
  if (m.app.security == pager_app::SecurityClass::encrypted_documented) {
    *color = kPurple;
    return "ENCRYPTED";
  }
  if (m.app.security == pager_app::SecurityClass::key_unavailable) {
    *color = kPurple;
    return "NO KEY";
  }
  if (m.app.security == pager_app::SecurityClass::secure_vector) {
    *color = kPurple;
    return "SECURE VEC";
  }
  if (m.app.security == pager_app::SecurityClass::candidate_encoded_data ||
      m.app.security == pager_app::SecurityClass::opaque_app_data) {
    *color = kYellow;
    return pager_app::security_class_badge(m.app.security, m.app.transport);
  }
  if (m.app.security == pager_app::SecurityClass::encoded_app_data) {
    *color = kCyan;
    return ((m.is_flex && m.type == MessageType::raw) || is_ermes_binary_msg(m)) ? "HEX / BINARY" : "APP DATA";
  }
  if (m.encrypted) { *color = kPurple; return "SECURE VEC"; }
  if ((m.is_flex && m.type == MessageType::raw) || is_ermes_binary_msg(m)) { *color = kCyan; return "HEX / BINARY"; }
  if (m.type == MessageType::raw) { *color = kYellow; return "FORMAT UNKNOWN"; }
  if (m.format_inferred) { *color = kYellow; return "FORMAT GUESSED"; }
  if (m.corrected_bits) { *color = kYellow; return "FEC CORRECTED"; }
  *color = kGreen;
  return "CLEAN DECODE";
}

#if !ORCSDR_COMPACT_UI
void tab_icon(int index, int x, int y, uint16_t color) {
  switch (index) {
    case 0:  // LIVE
      ink.drawCircle(x, y, 13, color);
      ink.drawCircle(x, y, 4, color);
      break;
    case 1:  // PAGES (stacked pages)
      ink.drawRoundRect(x - 13, y - 11, 22, 24, 2, color);
      ink.drawFastHLine(x - 8, y - 4, 12, color);
      ink.drawFastHLine(x - 8, y + 2, 12, color);
      ink.drawFastHLine(x - 8, y + 8, 8, color);
      break;
    case 2:  // CHANNELS
      for (int i = 0; i < 3; ++i) {
        ink.fillCircle(x - 12, y - 8 + i * 8, 2, color);
        ink.drawFastHLine(x - 5, y - 8 + i * 8, 20, color);
      }
      break;
    case 3:  // CAPCODES
      ink.fillCircle(x - 6, y - 4, 6, color);
      ink.fillCircle(x + 6, y - 4, 6, color);
      ink.drawFastHLine(x - 14, y + 10, 28, color);
      break;
    default:  // SIGNAL
      for (int i = 0; i < 4; ++i)
        ink.fillRect(x - 16 + i * 9, y + 12 - (i + 1) * 6, 6, (i + 1) * 6, color);
      break;
  }
}

// Lock-badge/message-count region, redrawn both on full header entry and on every live
// update (~1/s) without touching the Home/Info/Settings buttons either side of it. The
// frequency is not shown here: it lives in the receiver row below the status bar.
void draw_header_live_values() {
  compose(380, 12, 416, 52, kBg, [&] {
    ink.fillRect(380, 12, 416, 52, kBg);   // stops short of the (i) info button at x=804
    const Snapshot& snapshot = live_snapshot();
    if (snapshot.scanning) {
      ink.fillRoundRect(396, 18, 150, 40, 8, TFT_DARKGREY);
      char scan_label[16];
      snprintf(scan_label, sizeof(scan_label), "%u/%u", static_cast<unsigned>(snapshot.scan_index + 1),
               static_cast<unsigned>(snapshot.scan_count));
      text("SCANNING", 471, 30, kYellow, 1);
      text(scan_label, 471, 46, TFT_WHITE, 1);
      return;
    }
    const LockState lock = snapshot.decoder_stats.lock;
    ink.fillRoundRect(396, 18, 150, 40, 8,
                              lock == LockState::locked ? TFT_DARKGREEN : TFT_DARKGREY);
    text(lock_state_label(lock), 471, 38, lock_state_color(lock), 1);
    char msgs[24];
    snprintf(msgs, sizeof(msgs), "%u MSGS",
             static_cast<unsigned>(snapshot.decoder_stats.messages_decoded));
    text(msgs, 562, 38, TFT_WHITE, 2, middle_left);
  });
}

// The receiver's frequency, on every tab, under the status bar. Shows current mode + prominent SCAN/STOP & KEYPAD buttons.
constexpr int kRowModeBtnX = 32, kRowModeBtnW = 124;
constexpr int kRowScanBtnX = 884, kRowScanBtnW = 196;
constexpr int kRowKeypadBtnX = 1090, kRowKeypadBtnW = 160;
#endif

uint32_t row_db_hash(const char* s) {
  uint32_t h = 2166136261u;
  if (!s) return h;
  for (size_t i = 0; s[i] && i < 48; ++i) h = (h ^ static_cast<uint8_t>(s[i])) * 16777619u;
  return h;
}

void resolve_receiver_row_display(const Snapshot& snapshot, uint32_t* out_hz,
                                  const char** out_label, bool* out_from_page);

// The receiver row's mode pill: its wording and colours.
void mode_pill(const Snapshot& snapshot, char (&mode_lbl)[16], uint16_t* mode_col, uint16_t* mode_fill) {
  if (snapshot.scan_holding) {
    snprintf(mode_lbl, sizeof(mode_lbl), "HOLD");
    *mode_col = kGreen;
    *mode_fill = 0x0320;
  } else if (snapshot.burst_watch || snapshot.monitor_mode == 3) {
    snprintf(mode_lbl, sizeof(mode_lbl),
             snapshot.burst_rate_sps >= 3000000u ? "BURST 3.1M" : "BURST 2.3M");
    *mode_col = kYellow;
    *mode_fill = 0x4200;
  } else if (snapshot.monitor_mode == 2 || (snapshot.scanning && snapshot.monitor_mode != 1)) {
    snprintf(mode_lbl, sizeof(mode_lbl), "SCAN");
    *mode_col = kYellow;
    *mode_fill = 0x4200;
  } else if (snapshot.monitor_mode == 1) {
    snprintf(mode_lbl, sizeof(mode_lbl), "WATCH %u", static_cast<unsigned>(snapshot.watchlist_count));
    *mode_col = kGreen;
    *mode_fill = 0x0320;
  } else {
    snprintf(mode_lbl, sizeof(mode_lbl), "SINGLE");
    *mode_col = kCyan;
    *mode_fill = 0x0928;
  }
}

void remember_row(const Snapshot& snapshot, uint32_t hz, const char* label) {
  g_row_hz = hz;
  g_row_scanning = snapshot.scanning;
  g_row_mode = snapshot.monitor_mode;
  g_row_wl_count = snapshot.watchlist_count;
  g_row_holding = snapshot.scan_holding;
  g_row_db_hash = row_db_hash(label);
}

#if !ORCSDR_COMPACT_UI
void draw_receiver_row() {
  compose(20, kRowY, 1240, kRowH, kBg, [&] {
    const Snapshot& snapshot = live_snapshot();
    uint32_t hz = 0;
    const char* label = nullptr;
    bool from_page = false;
    resolve_receiver_row_display(snapshot, &hz, &label, &from_page);
    const uint32_t live_hz = snapshot.scanning ? snapshot.scan_frequency_hz
                             : snapshot.frequency_hz ? snapshot.frequency_hz : g_settings.frequency_hz;
    remember_row(snapshot, hz, label);
    card(20, kRowY, 1240, kRowH);

    char mode_lbl[16];
    uint16_t mode_col = kCyan;
    uint16_t mode_fill = 0x0928;
    mode_pill(snapshot, mode_lbl, &mode_col, &mode_fill);
    ink.fillRoundRect(kRowModeBtnX, kRowY + 6, kRowModeBtnW, kRowH - 12, 7, mode_fill);
    ink.drawRoundRect(kRowModeBtnX, kRowY + 6, kRowModeBtnW, kRowH - 12, 7, mode_col);
    text(mode_lbl, kRowModeBtnX + kRowModeBtnW / 2, kRowY + kRowH / 2, mode_col, 1);

    char freq[24];
    snprintf(freq, sizeof(freq), "%.4f MHz", hz / 1000000.0);
    text(freq, 170, kRowY + kRowH / 2, (from_page && hz != live_hz) ? kCyan : TFT_WHITE, 2, middle_left);

    if (label && label[0]) {
      preview(label, 364, kRowY + kRowH / 2, 504, kGreen);
    }

    const bool scanning = snapshot.scanning;
    ink.fillRoundRect(kRowScanBtnX, kRowY + 4, kRowScanBtnW, kRowH - 8, 8, scanning ? 0x4000 : TFT_DARKCYAN);
    ink.drawRoundRect(kRowScanBtnX, kRowY + 4, kRowScanBtnW, kRowH - 8, 8, scanning ? kRed : kCyan);
    ink.drawRoundRect(kRowScanBtnX + 1, kRowY + 5, kRowScanBtnW - 2, kRowH - 10, 7, scanning ? kRed : kCyan);
    text(scanning ? "STOP SCAN" : "SCAN", kRowScanBtnX + kRowScanBtnW / 2, kRowY + kRowH / 2, TFT_WHITE, 2);

    ink.fillRoundRect(kRowKeypadBtnX, kRowY + 4, kRowKeypadBtnW, kRowH - 8, 8,
                      snapshot.scanning ? kPanel : 0x1A6E);
    ink.drawRoundRect(kRowKeypadBtnX, kRowY + 4, kRowKeypadBtnW, kRowH - 8, 8,
                      snapshot.scanning ? kBorder : TFT_WHITE);
    text("KEYPAD", kRowKeypadBtnX + kRowKeypadBtnW / 2, kRowY + kRowH / 2,
         snapshot.scanning ? kMuted : TFT_WHITE, 2);
  });
}

void draw_header() {
  ink.fillRect(0, 0, 1280, kHeaderH, kBg);
  ink.drawFastHLine(20, kHeaderH - 1, 1240, kBorder);
  // draw_brand() sets its own size but not its font, and text() leaves a DejaVu font selected: without this the
  // logo and title are drawn oversized on every tab except the first.
  ink.setFont(nullptr);
  ink.setTextSize(1);
  audio_header::draw_brand("POCSAG/FLEX MONITOR");
  ink.drawFastVLine(370, 12, 76, kBorder);
  draw_header_live_values();
  info_button::draw(M5.Display, g_info_open);
  audio_header::draw_home_button();
  audio_header::draw_battery(orcsdr::battery_gauge::percent());
  audio_header::draw_mute_button(true);
  audio_header::draw_visualizer_button(g_live);
  audio_header::draw_settings_button();
}

void draw_tabs() {
  static constexpr const char* labels[] = {"LIVE", "PAGES", "CHANNELS", "CAPCODES", "SIGNAL"};
  ink.fillRect(0, kTabsY, 1280, 74, kBg);
  ink.drawFastHLine(0, kTabsY, 1280, kBorder);
  for (int i = 0; i < kTabCount; ++i) {
    const int x0 = tab_x(i);
    const int w = tab_w(i);
    const bool selected = static_cast<int>(g_view) == i;
    if (selected) {
      ink.fillRect(x0, kTabsY + 1, w, 73, 0x08a4);
      ink.fillRect(x0, kTabsY + 1, w, 3, kCyan);
    }
    if (i) ink.drawFastVLine(x0, kTabsY, 74, kBorder);
    const uint16_t color = selected ? kCyan : TFT_LIGHTGREY;
    tab_icon(i, x0 + 52, kTabsY + 38, color);
    text(labels[i], x0 + 82, kTabsY + 39, color, 1, middle_left);
  }
}
#endif

// ---- LIVE: the page feed ---------------------------------------------------------------------------------------
// Left: newest page, earlier pages, and the 8-channel monitoring list. Right: receiver status, last codewords,
// and SCAN & MONITOR controls. Each region repaints only when what it shows changed.
#if !ORCSDR_COMPACT_UI
constexpr int kLeftX = 20, kLeftW = 800;
constexpr int kHeroX = kLeftX, kHeroY = kBodyY, kHeroW = kLeftW, kHeroH = 156;
constexpr int kFeedX = kLeftX, kFeedY = kHeroY + kHeroH + 12, kFeedW = kLeftW, kFeedH = 152;
constexpr int kFeedRowY0 = kFeedY + 38, kFeedRowH = 36, kFeedRows = 3;
constexpr int kWatchX = kLeftX, kWatchY = kFeedY + kFeedH + 12, kWatchW = kLeftW;
constexpr int kWatchH = kBodyY + kContentH - kWatchY;
constexpr int kWatchEditBtnX = kWatchX + kWatchW - 106, kWatchEditBtnY = kWatchY + 8, kWatchEditBtnW = 90,
              kWatchEditBtnH = 26;
constexpr int kWatchGridX = kWatchX + 16, kWatchGridY = kWatchY + 40, kWatchGapX = 10, kWatchGapY = 8;
constexpr int kWatchChipW = (kWatchW - 32 - 3 * kWatchGapX) / 4, kWatchChipH = 44;
constexpr int kRightX = 836, kRightW = 424;
constexpr int kStatusX = kRightX, kStatusY = kBodyY, kStatusW = kRightW, kStatusH = 216;
constexpr int kFecX = kRightX, kFecY = kStatusY + kStatusH + 12, kFecW = kRightW, kFecH = 92;
constexpr int kScanCardX = kRightX, kScanCardY = kFecY + kFecH + 12, kScanCardW = kRightW;
constexpr int kScanCardH = kBodyY + kContentH - kScanCardY;
constexpr int kMode1ChBtnX = kScanCardX + 16, kModeBtnY = kScanCardY + 34, kMode1ChBtnW = 98, kModeBtnH = 42;
constexpr int kModeWatchBtnX = kMode1ChBtnX + kMode1ChBtnW + 8, kModeWatchBtnW = 134;
constexpr int kScanButtonX = kModeWatchBtnX + kModeWatchBtnW + 8, kScanButtonY = kModeBtnY, kScanButtonW = 144, kScanButtonH = kModeBtnH;
constexpr int kMultiBtnX = kScanCardX + 16, kMultiBtnY = kScanCardY + 98, kMultiBtnW = 190, kMultiBtnH = 36;
constexpr int kChanBtnX = kMultiBtnX + kMultiBtnW + 12, kChanBtnY = kMultiBtnY, kChanBtnW = 190, kChanBtnH = 36;
#endif

uint16_t type_color(MessageType type) {
  switch (type) {
    case MessageType::alpha: return kGreen;
    case MessageType::numeric: return kCyan;
    case MessageType::raw: return kYellow;
    default: return kMuted;
  }
}

uint16_t type_color(const DisplayMessage& m) {
  if (is_flex_binary_msg(m)) return kCyan;
  return type_color(m.type);
}

// "12 s", "4 min", "2 h": how long ago a page arrived.
void age_label(uint64_t timestamp_ms, char* out, size_t size) {
  const uint32_t seconds = (millis() - static_cast<uint32_t>(timestamp_ms)) / 1000u;
  if (seconds < 60u) snprintf(out, size, "%lu s", static_cast<unsigned long>(seconds));
  else if (seconds < 3600u) snprintf(out, size, "%lu min", static_cast<unsigned long>(seconds / 60u));
  else snprintf(out, size, "%lu h", static_cast<unsigned long>(seconds / 3600u));
}

// Takes one greedily word-wrapped line of the given pixel width (the font must be set) from source at pos, and moves pos
// past it. Control characters become spaces. False when nothing was taken.
bool wrap_line(const char* source, size_t length, size_t& pos, int width, bool hard_newlines, char* line) {
  size_t n = 0;
  size_t last_space = 0;
  while (pos + n < length && n + 1 < kWrapLineCap) {
    char c = source[pos + n];
    if (hard_newlines && c == '\n') {
      ++pos;   // consume the break
      break;
    }
    if (static_cast<unsigned char>(c) < ' ') c = ' ';
    const size_t bytes = utf8_char_bytes(c);
    if (pos + n + bytes > length || n + bytes >= kWrapLineCap) break;
    line[n] = c;
    for (size_t i = 1; i < bytes; ++i) line[n + i] = source[pos + n + i];
    line[n + bytes] = '\0';
    if (ink.textWidth(line) > width) {
      if (last_space > 0) n = last_space;   // break at the last space
      line[n] = '\0';
      break;
    }
    if (c == ' ') last_space = n;
    n += bytes;
  }
  line[n] = '\0';
  if (n == 0) return false;
  pos += n;
  while (pos < length && source[pos] == ' ') ++pos;
  return true;
}

// Word wrap of a page's text into at most max_lines lines. Text that does not fit ends in "...".
size_t wrap_text(const char* source, int width, size_t max_lines, char (*lines)[kWrapLineCap],
                 bool hard_newlines = false) {
  size_t line_count = 0;
  size_t length = std::strlen(source);
  size_t pos = 0;
  while (pos < length && line_count < max_lines && wrap_line(source, length, pos, width, hard_newlines, lines[line_count]))
    ++line_count;
  if (pos < length && line_count > 0) {   // more text than room: mark the cut
    char* last = lines[line_count - 1];
    size_t n = std::strlen(last);
    while (n > 0 && ink.textWidth(last) + ink.textWidth("...") > width) {
      last[--n] = '\0';
      n = trim_partial_utf8(last, n);
    }
    if (n + 4 < kWrapLineCap) std::strcat(last, "...");
  }
  return line_count;
}

void draw_type_chip(int x, int y, int w, int h, const DisplayMessage& m) {
  const uint16_t color = type_color(m);
  ink.fillRoundRect(x, y, w, h, h / 2, kBg);
  ink.drawRoundRect(x, y, w, h, h / 2, color);
  text(message_type_label(m), x + w / 2, y + h / 2, color, 1);
}

#if !ORCSDR_COMPACT_UI
// The rate / function / age line of the hero; repainted alone every second while the page is young.
void draw_hero_detail(const DisplayMessage& m) {
  compose(kHeroX + 480, kHeroY + 36, kHeroW - 480 - 16, 32, kPanel, [&] {
    ink.fillRect(kHeroX + 480, kHeroY + 36, kHeroW - 480 - 16, 32, kPanel);
    char age[16];
    age_label(m.timestamp_ms, age, sizeof(age));
    char detail[64];
    snprintf(detail, sizeof(detail), "%s%u bps  FUNC %u  %s ago",
             orcsdr::pocsag::protocol_prefix(m.is_flex, m.is_ermes), m.baud, m.function, age);
    text(detail, kHeroX + kHeroW - 24, kHeroY + 52, kMuted, 1, middle_right);
  });
}

// Hero: the newest decoded page, or what the receiver is doing while there is none. Never invents a page.
void draw_hero_region(const Snapshot& snapshot) {
  compose(kHeroX, kHeroY, kHeroW, kHeroH, kBg, [&] {
    card(kHeroX, kHeroY, kHeroW, kHeroH);
    const Stats& stats = snapshot.decoder_stats;
    if (snapshot.scanning) {
      ink.fillRoundRect(kHeroX + 8, kHeroY + 10, 6, kHeroH - 20, 3, kYellow);
      text("SCANNING FOR PAGERS", kHeroX + 32, kHeroY + 24, kYellow, 1, middle_left);
      char freq[24];
      snprintf(freq, sizeof(freq), "%.4f MHz", snapshot.scan_frequency_hz / 1000000.0);
      text(freq, kHeroX + 32, kHeroY + 72, TFT_WHITE, 3, middle_left);
      char label[40];
      snprintf(label, sizeof(label), "CHANNEL %u OF %u", static_cast<unsigned>(snapshot.scan_index + 1),
               static_cast<unsigned>(snapshot.scan_count));
      text(label, kHeroX + kHeroW - 24, kHeroY + 24, kMuted, 1, middle_right);
      const int bar_x = kHeroX + 32, bar_y = kHeroY + 118, bar_w = kHeroW - 64, bar_h = 14;
      ink.drawRoundRect(bar_x, bar_y, bar_w, bar_h, 4, kBorder);
      const int fill_w = snapshot.scan_count
          ? static_cast<int>(static_cast<uint64_t>(snapshot.scan_index + 1) * (bar_w - 4) / snapshot.scan_count) : 0;
      if (fill_w > 0) ink.fillRoundRect(bar_x + 2, bar_y + 2, fill_w, bar_h - 4, 2, kYellow);
      return;
    }
    if (snapshot.message_count == 0) {
      const uint16_t accent = stats.lock == LockState::locked ? kGreen : kMuted;
      ink.fillRoundRect(kHeroX + 8, kHeroY + 10, 6, kHeroH - 20, 3, accent);
      text("NEWEST PAGE", kHeroX + 32, kHeroY + 24, kCyan, 1, middle_left);
      if (snapshot.db_match[0]) {
        text(snapshot.db_match, kHeroX + kHeroW - 24, kHeroY + 24, kGreen, 1, middle_right);
      }
      text(stats.lock == LockState::locked ? "LISTENING - SYNCED" : "WAITING FOR A PAGE", kHeroX + 32,
           kHeroY + 74, stats.lock == LockState::locked ? kGreen : TFT_WHITE, 3, middle_left);
      char detail[96];
      snprintf(detail, sizeof(detail), "%lu batches synced   %lu codewords seen   %lu sync losses",
               static_cast<unsigned long>(stats.batches_synced), static_cast<unsigned long>(stats.codewords_total),
               static_cast<unsigned long>(stats.sync_losses));
      text(detail, kHeroX + 32, kHeroY + 124, kMuted, 1, middle_left);
      return;
    }
    const DisplayMessage& m = snapshot.messages[0];
    const uint16_t accent = type_color(m);
    ink.fillRoundRect(kHeroX + 8, kHeroY + 10, 6, kHeroH - 20, 3, accent);
    text("NEWEST PAGE", kHeroX + 32, kHeroY + 22, kCyan, 1, middle_left);
    uint16_t quality_color = kGreen;
    const char* quality = message_quality(m, &quality_color);
    text(quality, kHeroX + kHeroW - 24, kHeroY + 22, quality_color, 1, middle_right);
    draw_type_chip(kHeroX + 32, kHeroY + 38, 104, 26, m);
    char meta[48];
    snprintf(meta, sizeof(meta), "CAPCODE %lu", static_cast<unsigned long>(m.capcode));
    text(meta, kHeroX + 152, kHeroY + 51, TFT_WHITE, 2, middle_left);
    draw_hero_detail(m);
    const bool numeric = m.type == MessageType::numeric;
    set_text_font(ink, numeric ? 3 : 2, m.text);
    char lines[3][kWrapLineCap];
    const size_t line_count = m.text_length ? wrap_text(m.text, kHeroW - 64, numeric ? 1 : 3, lines) : 0;
    if (line_count == 0) {
      text(m.type == MessageType::tone_only ? "TONE ONLY - no message" : "(no text)", kHeroX + 32, kHeroY + 106,
           kMuted, 2, middle_left);
      return;
    }
    const int line_h = numeric ? 42 : 24;
    for (size_t i = 0; i < line_count; ++i)
      text(lines[i], kHeroX + 32, kHeroY + 88 + static_cast<int>(i) * line_h, TFT_WHITE, numeric ? 3 : 2,
           middle_left);
  });
}

void draw_feed_age(const DisplayMessage& m, int cy) {
  compose(kFeedX + kFeedW - 20 - 72, cy - 14, 72, 28, kPanel, [&] {
    ink.fillRect(kFeedX + kFeedW - 20 - 72, cy - 14, 72, 28, kPanel);
    char age[16];
    age_label(m.timestamp_ms, age, sizeof(age));
    text(age, kFeedX + kFeedW - 20, cy, kMuted, 1, middle_right);
  });
}

// One earlier page: a row in the feed.
void draw_feed_row(const Snapshot& snapshot, size_t row) {
  const int y = kFeedRowY0 + static_cast<int>(row) * kFeedRowH;
  ink.fillRect(kFeedX + 8, y, kFeedW - 16, kFeedRowH, kPanel);
  const size_t index = row + 1;   // 0 is the hero
  if (index >= snapshot.message_count || index >= kRecentMessageCapacity) return;
  const DisplayMessage& m = snapshot.messages[index];
  if (row > 0) ink.drawFastHLine(kFeedX + 20, y, kFeedW - 40, kBorder);
  const int cy = y + kFeedRowH / 2;
  draw_type_chip(kFeedX + 20, cy - 13, 112, 26, m);
  char code[16];
  snprintf(code, sizeof(code), "%lu", static_cast<unsigned long>(m.capcode));
  text(code, kFeedX + 148, cy, kCyan, 1, middle_left);
  preview(m.text_length ? m.text : (m.type == MessageType::tone_only ? "tone only" : "(no text)"), kFeedX + 262, cy,
          kFeedW - 262 - 140, TFT_LIGHTGREY);
  draw_feed_age(m, cy);
  uint16_t dot = kGreen;
  (void)message_quality(m, &dot);
  ink.fillCircle(kFeedX + kFeedW - 108, cy, 6, dot);
}

void draw_feed_region(const Snapshot& snapshot) {
  compose(kFeedX, kFeedY, kFeedW, kFeedH, kBg, [&] {
    card(kFeedX, kFeedY, kFeedW, kFeedH);
    text("EARLIER PAGES", kFeedX + 24, kFeedY + 20, kCyan, 1, middle_left);
    char count[32];
    snprintf(count, sizeof(count), "%lu this session",
             static_cast<unsigned long>(snapshot.decoder_stats.messages_decoded));
    text(count, kFeedX + kFeedW - 24, kFeedY + 20, kMuted, 1, middle_right);
    for (size_t row = 0; row < static_cast<size_t>(kFeedRows); ++row) draw_feed_row(snapshot, row);
    if (snapshot.message_count <= 1)   // after the rows: they clear their own rectangles
      text(snapshot.message_count == 0 ? "Pages appear here as they are decoded" : "No earlier pages yet",
           kFeedX + kFeedW / 2, kFeedY + kFeedH / 2 + 12, kMuted, 1);
  });
}

void draw_status_region(const Snapshot& snapshot) {
  compose(kStatusX, kStatusY, kStatusW, kStatusH, kBg, [&] {
    const Stats& stats = snapshot.decoder_stats;
    card(kStatusX, kStatusY, kStatusW, kStatusH);
    text("RECEIVER", kStatusX + 20, kStatusY + 20, kCyan, 1, middle_left);
    // Lock pill and rate.
    const bool locked = stats.lock == LockState::locked;
    ink.fillRoundRect(kStatusX + 20, kStatusY + 36, 150, 36, 18, locked ? TFT_DARKGREEN : TFT_DARKGREY);
    text(lock_state_label(stats.lock), kStatusX + 95, kStatusY + 54, lock_state_color(stats.lock), 1);
    char value[40];
    if (stats.detected_baud) {
      snprintf(value, sizeof(value), "%s%u bps", orcsdr::pocsag::protocol_prefix(stats.is_flex, stats.is_ermes), stats.detected_baud);
    } else {
      snprintf(value, sizeof(value), "-- bps");
    }
    text(value, kStatusX + kStatusW - 20, kStatusY + 54, TFT_WHITE, 2, middle_right);
    // Polarity and filter path, as the decoder resolved them.
    text("POLARITY", kStatusX + 20, kStatusY + 94, kMuted, 1, middle_left);
    text(stats.detected_baud ? (stats.inverted ? "INVERTED" : "NORMAL") : "--", kStatusX + 128, kStatusY + 94,
         TFT_WHITE, 1, middle_left);
    text("FILTER", kStatusX + 236, kStatusY + 94, kMuted, 1, middle_left);
    text(stats.detected_baud ? (stats.narrow_filter ? "NARROW" : "WIDE") : "--", kStatusX + 310, kStatusY + 94,
         TFT_WHITE, 1, middle_left);
    // Share of the received power inside the channel filter: about 15% for noise alone, high for a signal on the
    // channel, very low when a strong neighbouring channel dominates.
    text("CHANNEL ENERGY", kStatusX + 20, kStatusY + 122, kMuted, 1, middle_left);
    const float ratio = std::clamp(stats.in_channel_ratio, 0.0f, 1.0f);
    snprintf(value, sizeof(value), "%.0f%%", static_cast<double>(ratio * 100.0f));
    text(value, kStatusX + kStatusW - 20, kStatusY + 122, TFT_WHITE, 1, middle_right);
    const int bar_x = kStatusX + 20, bar_y = kStatusY + 138, bar_w = kStatusW - 40, bar_h = 10;
    ink.fillRoundRect(bar_x, bar_y, bar_w, bar_h, 4, kBg);
    ink.drawRoundRect(bar_x, bar_y, bar_w, bar_h, 4, kBorder);
    const uint16_t bar_color = ratio < 0.08f ? kRed : ratio < 0.22f ? kMuted : ratio < 0.45f ? kCyan : kGreen;
    const int fill = static_cast<int>(ratio * (bar_w - 4));
    if (fill > 0) ink.fillRoundRect(bar_x + 2, bar_y + 2, fill, bar_h - 4, 3, bar_color);
    // Counters.
    struct Counter { const char* label; uint32_t value; uint16_t color; };
    const Counter counters[4] = {{"PAGES", stats.messages_decoded, TFT_WHITE},
                                 {"CLEAN", stats.codewords_valid, kGreen},
                                 {"FIXED", stats.codewords_corrected, kYellow},
                                 {"BAD", stats.codewords_uncorrectable, kRed}};
    const int cell_w = (kStatusW - 40) / 4;
    for (int i = 0; i < 4; ++i) {
      const int cx = kStatusX + 20 + i * cell_w + cell_w / 2;
      text(counters[i].label, cx, kStatusY + 170, kMuted, 1);
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(counters[i].value));
      text(value, cx, kStatusY + 195, counters[i].color, 2);
    }
  });
}

void draw_fec_region(const Snapshot& snapshot) {
  compose(kFecX, kFecY, kFecW, kFecH, kBg, [&] {
    const Stats& stats = snapshot.decoder_stats;
    card(kFecX, kFecY, kFecW, kFecH);
    text("LAST CODEWORDS", kFecX + 20, kFecY + 22, kCyan, 1, middle_left);
    const int x0 = kFecX + 20, y0 = kFecY + 40, w = kFecW - 40, h = kFecH - 54;
    if (stats.fec_history_count == 0) {
      text("none yet", kFecX + kFecW / 2, y0 + h / 2, kMuted, 1);
      return;
    }
    const size_t count = std::min(stats.fec_history_count, Stats::kFecHistoryCapacity);
    const int bar_w = std::max(1, w / static_cast<int>(Stats::kFecHistoryCapacity));
    for (size_t i = 0; i < count; ++i) {
      const size_t index = (stats.fec_history_write + Stats::kFecHistoryCapacity - count + i) %
                           Stats::kFecHistoryCapacity;
      const uint8_t outcome = stats.fec_history[index];
      const uint16_t color = outcome == 0 ? kGreen : outcome == 1 ? kYellow : kRed;
      ink.fillRect(x0 + static_cast<int>(i) * bar_w, y0, bar_w - 1, h, color);
    }
  });
}
#endif
uint16_t watch_tier_color(uint8_t tier) {
  switch (tier) {
    case 4: return kGreen;
    case 3: return kCyan;
    case 2: return kYellow;
    case 1: return kMuted;
    default: return TFT_LIGHTGREY;
  }
}

void watch_hint(size_t wl_count, char* hint, size_t size, uint16_t* hint_col) {
  if (wl_count == 0) {
    snprintf(hint, size, "Tap EDIT or CHANNELS to select");
  } else if (wl_count <= 4) {
    snprintf(hint, size, "FAST ~%.1fs/cyc (1-4 optimal)", wl_count * 0.15);
    *hint_col = kGreen;
  } else {
    snprintf(hint, size, "~%.1fs/cyc (>4 slower scan)", wl_count * 0.15);
    *hint_col = kYellow;
  }
}

void watch_badge(const WatchlistChip& chip, char* badge, size_t size) {
  if (chip.tier == 4) snprintf(badge, size, "POCSAG");
  else if (chip.tier == 3) snprintf(badge, size, "SYNC");
  else if (chip.tier == 2) snprintf(badge, size, "RF %u%%", static_cast<unsigned>(chip.ratio_pct));
  else if (chip.tier == 1) snprintf(badge, size, "QUIET");
  else snprintf(badge, size, "WATCH");
}

// The line under the scan buttons: what the receiver is doing, or what the scan would use.
void scan_note(const Snapshot& snapshot, char* note, size_t size, uint16_t* note_col) {
  const bool scanning = snapshot.scanning, is_watch = snapshot.monitor_mode == 1;
  if (snapshot.scan_holding) {
    snprintf(note, size, "HOLDING on carrier - decoding");
    *note_col = kGreen;
  } else if (is_watch && scanning) {
    const double cyc_s = snapshot.watchlist_count * 0.15;
    if (snapshot.watchlist_count > 4) {
      snprintf(note, size, "Watch %u ch (~%.1fs/cyc, >4 slow)",
               static_cast<unsigned>(snapshot.watchlist_count), cyc_s);
      *note_col = kYellow;
    } else {
      snprintf(note, size, "Fast watch %u ch (~%.1fs/cyc)",
               static_cast<unsigned>(snapshot.watchlist_count), cyc_s);
      *note_col = kGreen;
    }
  } else if (scanning) {
    snprintf(note, size, "Pass %u (%u/%u) fast probe",
             static_cast<unsigned>(std::max<uint16_t>(1, snapshot.scan_pass)),
             static_cast<unsigned>(snapshot.scan_index + 1),
             static_cast<unsigned>(snapshot.scan_count));
    *note_col = kYellow;
  } else {
    const char* src = snapshot.scan_source[0] ? snapshot.scan_source : "Local DB";
    if (snapshot.verified_count > 0) {
      snprintf(note, size, "%s - %u verified", src, static_cast<unsigned>(snapshot.verified_count));
      *note_col = kGreen;
    } else {
      snprintf(note, size, "SINGLE monitor | %s", src);
    }
  }
}

#if !ORCSDR_COMPACT_UI
void draw_watch_region(const Snapshot& snapshot) {
  compose(kWatchX, kWatchY, kWatchW, kWatchH, kBg, [&] {
    card(kWatchX, kWatchY, kWatchW, kWatchH);
    const size_t wl_count = g_channel_store
        ? std::min(g_channel_store->watchlist_count, kWatchlistDisplayCapacity)
        : std::min<size_t>(snapshot.watchlist_count, kWatchlistDisplayCapacity);

    char hdr[36];
    snprintf(hdr, sizeof(hdr), "MONITORING LIST (%u / 8 CH)", static_cast<unsigned>(wl_count));
    text(hdr, kWatchX + 20, kWatchY + 20, kCyan, 1, middle_left);

    char hint[44];
    uint16_t hint_col = kMuted;
    watch_hint(wl_count, hint, sizeof(hint), &hint_col);
    text(hint, kWatchX + 340, kWatchY + 20, hint_col, 1, middle_left);

    ink.fillRoundRect(kWatchEditBtnX, kWatchEditBtnY, kWatchEditBtnW, kWatchEditBtnH, 6, 0x0928);
    ink.drawRoundRect(kWatchEditBtnX, kWatchEditBtnY, kWatchEditBtnW, kWatchEditBtnH, 6, kCyan);
    text("EDIT", kWatchEditBtnX + kWatchEditBtnW / 2, kWatchEditBtnY + kWatchEditBtnH / 2, kCyan, 1);

    const uint32_t active_hz = snapshot.scanning
        ? snapshot.scan_frequency_hz
        : (snapshot.frequency_hz ? snapshot.frequency_hz : g_settings.frequency_hz);

    for (size_t i = 0; i < kWatchlistDisplayCapacity; ++i) {
      const int col = static_cast<int>(i % 4);
      const int row = static_cast<int>(i / 4);
      const int cx = kWatchGridX + col * (kWatchChipW + kWatchGapX);
      const int cy = kWatchGridY + row * (kWatchChipH + kWatchGapY);

      if (g_channel_store && i < wl_count) {
        const WatchlistChip& chip = g_channel_store->watchlist[i];
        const bool is_active = chip.freq_hz != 0 && chip.freq_hz == active_hz;
        const uint16_t tcol = watch_tier_color(chip.tier);
        const uint16_t fill = is_active ? (snapshot.scan_holding ? 0x0320 : 0x0928) : kBg;
        const uint16_t border = is_active ? (snapshot.scanning ? kYellow : kCyan) : (chip.tier >= 2 ? tcol : kBorder);
        ink.fillRoundRect(cx, cy, kWatchChipW, kWatchChipH, 6, fill);
        ink.drawRoundRect(cx, cy, kWatchChipW, kWatchChipH, 6, border);

        char fbuf[16];
        snprintf(fbuf, sizeof(fbuf), "%.4f", chip.freq_hz / 1000000.0);
        text(fbuf, cx + 8, cy + 13, TFT_WHITE, 1, middle_left);

        char badge[12];
        watch_badge(chip, badge, sizeof(badge));
        text(badge, cx + kWatchChipW - 8, cy + 13, tcol, 1, middle_right);

        char sub_lbl[20];
        if (chip.callsign[0]) snprintf(sub_lbl, sizeof(sub_lbl), "%s", chip.callsign);
        else snprintf(sub_lbl, sizeof(sub_lbl), "Slot %u", static_cast<unsigned>(i + 1));
        text(sub_lbl, cx + 8, cy + 31, is_active ? kCyan : TFT_LIGHTGREY, 1, middle_left);
      } else {
        ink.fillRoundRect(cx, cy, kWatchChipW, kWatchChipH, 6, kBg);
        ink.drawRoundRect(cx, cy, kWatchChipW, kWatchChipH, 6, 0x2945);
        text("+ ADD CH", cx + kWatchChipW / 2, cy + kWatchChipH / 2, kMuted, 1);
      }
    }
  });
}

void draw_scan_region(const Snapshot& snapshot) {
  compose(kScanCardX, kScanCardY, kScanCardW, kScanCardH, kBg, [&] {
    card(kScanCardX, kScanCardY, kScanCardW, kScanCardH);
    text("SCAN & MONITOR", kScanCardX + 16, kScanCardY + 18, kCyan, 1, middle_left);
    text("1-4 FAST / 8 MAX", kScanCardX + kScanCardW - 16, kScanCardY + 18, kMuted, 1, middle_right);
    const bool scanning = snapshot.scanning;
    const bool is_discover = scanning && snapshot.monitor_mode == 2;
    const bool is_watch = snapshot.monitor_mode == 1;
    const bool is_single = !is_discover && !is_watch;

    // SINGLE button
    ink.fillRoundRect(kMode1ChBtnX, kModeBtnY, kMode1ChBtnW, kModeBtnH, 7,
                      is_single ? 0x0928 : kBg);
    ink.drawRoundRect(kMode1ChBtnX, kModeBtnY, kMode1ChBtnW, kModeBtnH, 7,
                      is_single ? kCyan : kBorder);
    text("SINGLE", kMode1ChBtnX + kMode1ChBtnW / 2, kModeBtnY + kModeBtnH / 2,
         is_single ? kCyan : TFT_LIGHTGREY, 1);

    // WATCH (N) button
    char watch_lbl[20];
    snprintf(watch_lbl, sizeof(watch_lbl), "WATCH (%u)", static_cast<unsigned>(snapshot.watchlist_count));
    ink.fillRoundRect(kModeWatchBtnX, kModeBtnY, kModeWatchBtnW, kModeBtnH, 7,
                      is_watch ? 0x0320 : kBg);
    ink.drawRoundRect(kModeWatchBtnX, kModeBtnY, kModeWatchBtnW, kModeBtnH, 7,
                      is_watch ? kGreen : (snapshot.watchlist_count > 0 ? kBorder : kMuted));
    text(watch_lbl, kModeWatchBtnX + kModeWatchBtnW / 2, kModeBtnY + kModeBtnH / 2,
         is_watch ? kGreen : TFT_LIGHTGREY, 1);

    // DISCOVER / STOP button
    ink.fillRoundRect(kScanButtonX, kScanButtonY, kScanButtonW, kScanButtonH, 7,
                      scanning ? kRed : TFT_DARKCYAN);
    char disc_lbl[24];
    if (scanning) {
      snprintf(disc_lbl, sizeof(disc_lbl), "STOP %u/%u",
               static_cast<unsigned>(snapshot.scan_index + 1),
               static_cast<unsigned>(std::max<size_t>(1, snapshot.scan_count)));
    } else {
      snprintf(disc_lbl, sizeof(disc_lbl), "DISCOVER");
    }
    text(disc_lbl, kScanButtonX + kScanButtonW / 2, kScanButtonY + kScanButtonH / 2, TFT_WHITE, 1);

    char note[64];
    uint16_t note_col = kMuted;
    scan_note(snapshot, note, sizeof(note), &note_col);
    text(note, kScanCardX + kScanCardW / 2, kModeBtnY + kModeBtnH + 11, note_col, 1);

    // Secondary row: MULTI-PASS toggle + CHANNELS / VERIFIED button
    ink.fillRoundRect(kMultiBtnX, kMultiBtnY, kMultiBtnW, kMultiBtnH, 7,
                      snapshot.scan_multipass ? 0x0928 : kBg);
    ink.drawRoundRect(kMultiBtnX, kMultiBtnY, kMultiBtnW, kMultiBtnH, 7,
                      snapshot.scan_multipass ? kCyan : kBorder);
    text(snapshot.scan_multipass ? "MULTI: ON" : "MULTI: OFF",
         kMultiBtnX + kMultiBtnW / 2, kMultiBtnY + kMultiBtnH / 2,
         snapshot.scan_multipass ? kCyan : TFT_LIGHTGREY, 1);

    const bool has_ver = snapshot.verified_count > 0;
    ink.fillRoundRect(kChanBtnX, kChanBtnY, kChanBtnW, kChanBtnH, 7,
                      has_ver ? 0x0320 : kBg);
    ink.drawRoundRect(kChanBtnX, kChanBtnY, kChanBtnW, kChanBtnH, 7,
                      has_ver ? kGreen : kCyan);
    char chan_lbl[24];
    if (has_ver) snprintf(chan_lbl, sizeof(chan_lbl), "VERIFIED (%u)", static_cast<unsigned>(snapshot.verified_count));
    else snprintf(chan_lbl, sizeof(chan_lbl), "CHANNELS (%u)", static_cast<unsigned>(snapshot.candidate_count));
    text(chan_lbl, kChanBtnX + kChanBtnW / 2, kChanBtnY + kChanBtnH / 2,
         has_ver ? kGreen : kCyan, 1);
  });
}
#endif

// Region keys: a region repaints only when its key changes, so a quiet screen does not flash every second.
struct LiveKeys {
  uint32_t hero = 0, hero_age = 0, status = 0, fec = 0, scan = 0, watch = 0,
           feed_rows[kFeedRows] = {}, feed_ages[kFeedRows] = {}, feed = 0;
  bool valid = false;
};
LiveKeys g_live_keys;

uint32_t mix(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }

uint32_t age_key(const DisplayMessage& m) {
  const uint32_t seconds = (millis() - static_cast<uint32_t>(m.timestamp_ms)) / 1000u;
  return seconds < 60u ? seconds : 1000u + seconds / 60u;   // the age as shown
}

uint32_t message_key(const DisplayMessage& m) {
  uint32_t h = 2166136261u;
  h = mix(h, static_cast<uint32_t>(m.timestamp_ms));
  h = mix(h, m.capcode);
  h = mix(h, m.text_length);
  h = mix(h, (m.function) | (static_cast<uint32_t>(m.type) << 4) | (m.truncated ? 0x100u : 0) |
                 (m.incomplete ? 0x200u : 0) | (m.format_inferred ? 0x400u : 0) |
                 (m.encrypted ? 0x800u : 0) | (m.decrypted ? 0x1000u : 0) |
                 (m.frag_gap ? 0x2000u : 0));
  h = mix(h, static_cast<uint32_t>(m.vector_type) |
                 (static_cast<uint32_t>(m.app.transport) << 8) |
                 (static_cast<uint32_t>(m.app.security) << 16) |
                 (static_cast<uint32_t>(m.app.format) << 24));
  h = mix(h, (static_cast<uint32_t>(m.corrected_bits) << 16) | m.uncorrectable_words);
  return h;
}

LiveKeys compute_live_keys(const Snapshot& snapshot) {
  LiveKeys k;
  const Stats& s = snapshot.decoder_stats;
  uint32_t h = 2166136261u;
  if (snapshot.scanning) {
    h = mix(h, 1u); h = mix(h, snapshot.scan_frequency_hz); h = mix(h, static_cast<uint32_t>(snapshot.scan_index));
    h = mix(h, static_cast<uint32_t>(snapshot.scan_count));
  } else if (snapshot.message_count == 0) {
    h = mix(h, 2u); h = mix(h, static_cast<uint32_t>(s.lock)); h = mix(h, s.batches_synced);
    h = mix(h, s.codewords_total); h = mix(h, s.sync_losses);
  } else {
    h = mix(h, message_key(snapshot.messages[0]));
  }
  k.hero = h;
  k.hero_age = !snapshot.scanning && snapshot.message_count ? age_key(snapshot.messages[0]) : 0;
  h = 2166136261u;
  h = mix(h, static_cast<uint32_t>(snapshot.message_count));
  h = mix(h, s.messages_decoded);
  for (size_t row = 0; row < static_cast<size_t>(kFeedRows); ++row) {
    const size_t index = row + 1;
    k.feed_rows[row] = index < snapshot.message_count ? message_key(snapshot.messages[index]) : 0;
    k.feed_ages[row] = index < snapshot.message_count ? age_key(snapshot.messages[index]) : 0;
    h = mix(h, k.feed_rows[row]);
  }
  k.feed = h;
  h = 2166136261u;
  h = mix(h, static_cast<uint32_t>(s.lock)); h = mix(h, s.detected_baud);
  h = mix(h, (s.inverted ? 1u : 0u) | (s.narrow_filter ? 2u : 0u));
  h = mix(h, static_cast<uint32_t>(std::clamp(s.in_channel_ratio, 0.0f, 1.0f) * 50.0f));   // 2% steps
  h = mix(h, s.messages_decoded); h = mix(h, s.codewords_valid); h = mix(h, s.codewords_corrected);
  h = mix(h, s.codewords_uncorrectable);
  k.status = h;
  k.fec = mix(mix(2166136261u, static_cast<uint32_t>(s.fec_history_write)), static_cast<uint32_t>(s.fec_history_count));
  h = 2166136261u;
  h = mix(h, snapshot.scanning ? 1u : 0u); h = mix(h, static_cast<uint32_t>(snapshot.scan_index));
  h = mix(h, static_cast<uint32_t>(snapshot.scan_count)); h = mix(h, static_cast<uint32_t>(snapshot.candidate_count));
  h = mix(h, snapshot.scan_multipass ? 1u : 0u); h = mix(h, static_cast<uint32_t>(snapshot.scan_pass));
  h = mix(h, static_cast<uint32_t>(snapshot.verified_count));
  h = mix(h, snapshot.monitor_mode); h = mix(h, snapshot.discover_scope);
  h = mix(h, snapshot.watchlist_count); h = mix(h, snapshot.scan_holding ? 1u : 0u);
  for (size_t i = 0; snapshot.scan_source[i] && i < sizeof(snapshot.scan_source); ++i) {
    h = mix(h, static_cast<uint8_t>(snapshot.scan_source[i]));
  }
  k.scan = h;
  h = 2166136261u;
  h = mix(h, snapshot.watchlist_revision);
  h = mix(h, snapshot.watchlist_count);
  h = mix(h, snapshot.scanning ? 1u : 0u);
  h = mix(h, snapshot.scan_holding ? 1u : 0u);
  h = mix(h, snapshot.scanning ? snapshot.scan_frequency_hz : snapshot.frequency_hz);
  k.watch = h;
  k.valid = true;
  return k;
}

#if !ORCSDR_COMPACT_UI
// Full repaint (tab change, entry, keypad close): every region.
void draw_live() {
  const Snapshot& snapshot = live_snapshot();
  draw_hero_region(snapshot);
  draw_feed_region(snapshot);
  draw_watch_region(snapshot);
  draw_status_region(snapshot);
  draw_fec_region(snapshot);
  draw_scan_region(snapshot);
  g_live_keys = compute_live_keys(snapshot);
}

// Live tick: repaint only what changed. The ages tick every second while a page is young; they repaint alone.
void update_live() {
  const Snapshot& snapshot = live_snapshot();
  if (!g_live_keys.valid) { draw_live(); return; }
  const LiveKeys now = compute_live_keys(snapshot);
  if (now.hero != g_live_keys.hero) draw_hero_region(snapshot);
  else if (now.hero_age != g_live_keys.hero_age && !snapshot.scanning && snapshot.message_count)
    draw_hero_detail(snapshot.messages[0]);
  if (now.feed != g_live_keys.feed) {
    draw_feed_region(snapshot);   // a page arrived or changed
  } else {
    for (size_t row = 0; row < static_cast<size_t>(kFeedRows); ++row)
      if (now.feed_ages[row] != g_live_keys.feed_ages[row] && row + 1 < snapshot.message_count)
        draw_feed_age(snapshot.messages[row + 1], kFeedRowY0 + static_cast<int>(row) * kFeedRowH + kFeedRowH / 2);
  }
  if (now.watch != g_live_keys.watch) draw_watch_region(snapshot);
  if (now.status != g_live_keys.status) draw_status_region(snapshot);
  if (now.fec != g_live_keys.fec) draw_fec_region(snapshot);
  if (now.scan != g_live_keys.scan) draw_scan_region(snapshot);
  g_live_keys = now;
}
#endif

// ---- SIGNAL: how well the receiver is reading the channel ---------------------------------------------------------
// Left: the session's pages and the selected page's details. Middle: the soft-decision trace, the FEC strip and the
// decoder's counters. Right: decoder health, the symbol lattice and the baud/polarity selectors. Every region repaints
// only when its own key changes (update_signal); there is no spectrum here because the decoder does not see one.
#if !ORCSDR_COMPACT_UI
constexpr int kSgLX = 20, kSgLW = 400;
constexpr int kSgMX = 432, kSgMW = 470;
constexpr int kSgRX = 914, kSgRW = 346;
constexpr int kSgMsgH = 270, kSgDetY = kBodyY + kSgMsgH + 12, kSgDetH = kBodyY + kContentH - kSgDetY;
constexpr int kSgTraceH = 190, kSgFecY = kBodyY + kSgTraceH + 12, kSgFecH = 120;
constexpr int kSgStatY = kSgFecY + kSgFecH + 12, kSgStatH = kBodyY + kContentH - kSgStatY;
constexpr int kSgHealthH = 176, kSgLatY = kBodyY + kSgHealthH + 12, kSgLatH = 144;
constexpr int kSgCtlY = kSgLatY + kSgLatH + 12, kSgCtlH = kBodyY + kContentH - kSgCtlY;
constexpr int kSgRowH = 44, kSgRows = 5, kSgRowY0 = kBodyY + 44;
constexpr int kSgSegH = 34, kSgBaudY = kSgCtlY + 28, kSgPolY = kSgCtlY + 90;
#endif
constexpr uint16_t kBaudChoices[4] = {0, 512, 1200, 2400};
#if !ORCSDR_COMPACT_UI
constexpr int kSgBaudSegW = (kSgRW - 32 - 3 * 6) / 4, kSgPolSegW = kSgBaudSegW;  // 3 polarities + the character set
#endif

size_t g_sig_selected = 0;

struct SigKeys {
  uint32_t msgs = 0, detail = 0, status = 0, health = 0, ctl = 0;
  bool valid = false;
};
SigKeys g_sig_keys;

size_t sig_selected(const Snapshot& snapshot) {
  return snapshot.message_count ? std::min(g_sig_selected, snapshot.message_count - 1) : 0;
}

#if !ORCSDR_COMPACT_UI
void draw_segment(int x, int y, int w, const char* label, bool selected) {
  ink.fillRoundRect(x, y, w, kSgSegH, 7, selected ? 0x0928 : kBg);
  ink.drawRoundRect(x, y, w, kSgSegH, 7, selected ? kCyan : kBorder);
  text(label, x + w / 2, y + kSgSegH / 2, selected ? kCyan : TFT_LIGHTGREY, 1);
}
#endif

void draw_bar(int x, int y, int w, float fraction, uint16_t color) {
  ink.fillRoundRect(x, y, w, 10, 4, kBg);
  ink.drawRoundRect(x, y, w, 10, 4, kBorder);
  const int fill = static_cast<int>(std::clamp(fraction, 0.0f, 1.0f) * (w - 4));
  if (fill > 0) ink.fillRoundRect(x + 2, y + 2, fill, 6, 2, color);
}

#if !ORCSDR_COMPACT_UI
void draw_sig_messages(const Snapshot& snapshot) {
  compose(kSgLX, kBodyY, kSgLW, kSgMsgH, kBg, [&] {
    if (g_painted) std::fill(std::begin(g_painted->signal), std::end(g_painted->signal), 0u);
    card(kSgLX, kBodyY, kSgLW, kSgMsgH);
    text("SESSION MESSAGES", kSgLX + 20, kBodyY + 22, kCyan, 1, middle_left);
    char count[24];
    snprintf(count, sizeof(count), "%lu", static_cast<unsigned long>(snapshot.decoder_stats.messages_decoded));
    text(count, kSgLX + kSgLW - 20, kBodyY + 22, kMuted, 1, middle_right);
    if (snapshot.message_count == 0) {
      text("No pages decoded yet", kSgLX + kSgLW / 2, kBodyY + kSgMsgH / 2 + 14, kMuted, 1);
      return;
    }
    const size_t selected = sig_selected(snapshot);
    for (int row = 0; row < kSgRows && static_cast<size_t>(row) < snapshot.message_count; ++row) {
      const DisplayMessage& m = snapshot.messages[row];
      const int y = kSgRowY0 + row * kSgRowH;
      if (static_cast<size_t>(row) == selected) {
        ink.fillRoundRect(kSgLX + 8, y + 2, kSgLW - 16, kSgRowH - 4, 6, 0x08a4);
        ink.drawRoundRect(kSgLX + 8, y + 2, kSgLW - 16, kSgRowH - 4, 6, kCyan);
      }
      char code[16];
      snprintf(code, sizeof(code), "%lu", static_cast<unsigned long>(m.capcode));
      text(code, kSgLX + 20, y + kSgRowH / 2, kCyan, 1, middle_left);
      preview(m.text_length ? m.text : (m.type == MessageType::tone_only ? "tone only" : "(no text)"), kSgLX + 130,
              y + kSgRowH / 2, kSgLW - 130 - 20, TFT_WHITE);
      if (g_painted) g_painted->signal[row] = page_id(m);
    }
  });
}

void draw_sig_details(const Snapshot& snapshot) {
  compose(kSgLX, kSgDetY, kSgLW, kSgDetH, kBg, [&] {
    card(kSgLX, kSgDetY, kSgLW, kSgDetH);
    text("MESSAGE DETAILS", kSgLX + 20, kSgDetY + 22, kCyan, 1, middle_left);
    if (snapshot.message_count > 0) {
      text("TAP TO EXPAND", kSgLX + kSgLW - 20, kSgDetY + 22, kMuted, 1, middle_right);
    }
    if (snapshot.message_count == 0) {
      text("Waiting for a page", kSgLX + kSgLW / 2, kSgDetY + kSgDetH / 2 + 10, kMuted, 1);
      return;
    }
    const DisplayMessage& m = snapshot.messages[sig_selected(snapshot)];
    char value[64];
    snprintf(value, sizeof(value), "CAPCODE %lu", static_cast<unsigned long>(m.capcode));
    text(value, kSgLX + 20, kSgDetY + 50, TFT_WHITE, 1, middle_left);
    snprintf(value, sizeof(value), "%s %u bps / %s / FUNC %u",
           orcsdr::pocsag::protocol_name(m.is_flex, m.is_ermes), m.baud, message_type_label(m), m.function);
    text(value, kSgLX + 20, kSgDetY + 76, kMuted, 1, middle_left);
    uint16_t quality_color = kGreen;
    const char* quality = message_quality(m, &quality_color);
    snprintf(value, sizeof(value), "%s / fixed %u / bad %u", quality, m.corrected_bits, m.uncorrectable_words);
    text(value, kSgLX + 20, kSgDetY + 102, quality_color, 1, middle_left);
    set_text_font(ink, 1, m.text);
    char lines[2][kWrapLineCap];
    const size_t line_count = m.text_length ? wrap_text(m.text, kSgLW - 40, 2, lines) : 0;
    for (size_t i = 0; i < line_count; ++i)
      text(lines[i], kSgLX + 20, kSgDetY + 136 + static_cast<int>(i) * 26, TFT_WHITE, 1, middle_left);
  });
}
#endif

// The moving part of the tab: the trace, the lattice and the codeword strip repaint every kSignalAnimationMs, only the
// marks that changed, over cards drawn once. With no lock they show the live noise, dimmed (pocsag_signal_anim.hpp).
constexpr uint16_t kIdleUpper = 0x3C05, kIdleLower = 0x1B34, kNoiseBar = 0x6A95;
constexpr size_t kDots = Stats::kSoftSymbolCapacity;
#if !ORCSDR_COMPACT_UI
constexpr int kTraceX = kSgMX + 20, kTraceY = kBodyY + 44, kTraceW = kSgMW - 40, kTraceH = kSgTraceH - 62;
constexpr int kLatSide = 100, kLatX = kSgRX + (kSgRW - kLatSide) / 2, kLatY = kSgLatY + 36;
constexpr int kStripX = kSgMX + 20, kStripY = kSgFecY + 44, kStripH = kSgFecH - 62;
constexpr int kStripBarW = (kSgMW - 40) / static_cast<int>(CodewordStrip::kBars);
constexpr int kTagX = kSgMX + kSgMW - 150, kTagY = kBodyY + 10, kTagW = 134;
#endif

struct SignalAnim {
  CodewordStrip strip;
  // What is on the screen now. A bar of 0xff: nothing drawn there.
  uint32_t drawn_samples;
  uint8_t bar[CodewordStrip::kBars];
  int8_t tag;
};
SignalAnim* g_anim = nullptr;

bool ensure_anim() {
  if (!g_anim) {   // PSRAM, like the snapshot: nothing here may grow internal RAM
    void* memory = heap_caps_malloc(sizeof(SignalAnim), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) memory = heap_caps_malloc(sizeof(SignalAnim), MALLOC_CAP_8BIT);
    if (memory) g_anim = new (memory) SignalAnim();
  }
  return g_anim != nullptr;
}

void paint_trace(const Stats& stats) {
  const int mid = kTraceY + kTraceH / 2;
  const size_t count = std::min(stats.soft_symbol_count, kDots);
  compose(kTraceX - 3, kTraceY - 1, kTraceW + 6, kTraceH + 2, kPanel, [&] {
    ink.drawFastHLine(kTraceX, mid, kTraceW, kBorder);
    for (size_t i = 0; i < count; ++i) {
      const size_t index = (stats.soft_symbol_write + kDots - count + i) % kDots;
      const float sample = std::clamp(stats.soft_symbols[index], -1.0f, 1.0f);
      const bool idle = (stats.soft_idle_mask >> index) & 1u;
      ink.fillCircle(kTraceX + static_cast<int>(i * kTraceW / kDots),
                     mid - static_cast<int>(sample * (kTraceH / 2 - 4)), 2,
                     sample >= 0.0f ? (idle ? kIdleUpper : kGreen) : (idle ? kIdleLower : kCyan));
    }
  });
}

// Each soft sample against the one before it: noise is a loose cloud, a clean 2-FSK signal makes tight clusters.
void paint_lattice(const Stats& stats) {
  const int cx = kLatX + kLatSide / 2, cy = kLatY + kLatSide / 2;
  const size_t count = std::min(stats.soft_symbol_count, kDots);
  compose(kLatX, kLatY, kLatSide, kLatSide, kBg, [&] {
    ink.drawRect(kLatX, kLatY, kLatSide, kLatSide, kBorder);
    ink.drawFastHLine(kLatX + 1, cy, kLatSide - 2, kBorder);
    ink.drawFastVLine(cx, kLatY + 1, kLatSide - 2, kBorder);
    float previous = 0.0f;
    for (size_t i = 0; i < count; ++i) {
      const size_t index = (stats.soft_symbol_write + kDots - count + i) % kDots;
      const float sample = std::clamp(stats.soft_symbols[index], -1.0f, 1.0f);
      if (i > 0) {
        const bool idle = (stats.soft_idle_mask >> index) & 1u;
        ink.fillCircle(cx + static_cast<int>(previous * (kLatSide / 2 - 4)),
                       cy - static_cast<int>(sample * (kLatSide / 2 - 4)), 2,
                       idle ? (sample >= 0.0f ? kIdleUpper : kIdleLower) : (sample >= 0.0f ? kGreen : kCyan));
      }
      previous = sample;
    }
  });
}

void paint_strip() {
  const CodewordStrip& strip = g_anim->strip;
  ink.startWrite();
  for (size_t i = 0; i < CodewordStrip::kBars; ++i) {
    const uint8_t value = i < strip.count ? strip.bar[i] : 0xFF;
    if (value == g_anim->bar[i]) continue;
    const int x = kStripX + static_cast<int>(i) * kStripBarW;
    int h = 0;
    uint16_t color = kPanel;
    if (value != 0xFF) {
      const bool noise = value & CodewordStrip::kNoise;
      h = noise ? std::max(2, (value & 0x7F) * kStripH / 127) : kStripH;
      color = noise ? kNoiseBar : value == 0 ? kGreen : value == 1 ? kYellow : kRed;
    }
    if (h < kStripH) ink.fillRect(x, kStripY, kStripBarW - 1, kStripH - h, kPanel);
    if (h > 0) ink.fillRect(x, kStripY + kStripH - h, kStripBarW - 1, h, color);
    g_anim->bar[i] = value;
  }
  ink.endWrite();
}

// "NOISE" beside the trace's title while what it plots was taken without a lock.
void paint_trace_tag(const Stats& stats) {
  const size_t last = (stats.soft_symbol_write + kDots - 1) % kDots;
  const int8_t tag = !stats.soft_symbol_count ? 0 : ((stats.soft_idle_mask >> last) & 1u) ? 1 : 2;
  if (tag == g_anim->tag) return;
  g_anim->tag = tag;
  compose(kTagX, kTagY, kTagW, 24, kPanel, [&] {
    if (tag)
      text(tag == 1 ? "NOISE" : "SYMBOLS", kTagX + kTagW - 4, kTagY + 12, tag == 1 ? kMuted : kGreen, 1, middle_right);
    else
      ink.fillRect(kTagX, kTagY, kTagW, 24, kPanel);
  });
}

#if !ORCSDR_COMPACT_UI
void animate_signal() {
  if (!g_anim) return;
  const Stats& stats = live_snapshot().decoder_stats;
  g_anim->strip.advance(stats);
  if (g_info_open || g_popup == PopupMode::activity_stats) return;
  if (stats.soft_samples_total != g_anim->drawn_samples) {
    g_anim->drawn_samples = stats.soft_samples_total;
    paint_trace(stats);
    paint_lattice(stats);
  }
  if (g_popup != PopupMode::message_detail) paint_strip();
  paint_trace_tag(stats);
}

// The three cards' fixed parts; whatever animate_signal() draws is forgotten first, so it all repaints.
void draw_sig_animated() {
  card(kSgMX, kBodyY, kSgMW, kSgTraceH);
  text("2-FSK SOFT DECISIONS", kSgMX + 20, kBodyY + 22, kCyan, 1, middle_left);
  card(kSgMX, kSgFecY, kSgMW, kSgFecH);
  text("CODEWORDS (TAP)", kSgMX + 20, kSgFecY + 22, kCyan, 1, middle_left);
  text("PURPLE = NOISE", kSgMX + kSgMW - 20, kSgFecY + 22, kNoiseBar, 1, middle_right);
  card(kSgRX, kSgLatY, kSgRW, kSgLatH);
  text("SYMBOL LATTICE (2-FSK)", kSgRX + 20, kSgLatY + 22, kCyan, 1, middle_left);
  ink.fillRect(kLatX, kLatY, kLatSide, kLatSide, kBg);
  ink.drawRect(kLatX, kLatY, kLatSide, kLatSide, kBorder);
  if (!ensure_anim()) return;
  const Stats& stats = live_snapshot().decoder_stats;
  paint_trace(stats);
  paint_lattice(stats);
  g_anim->drawn_samples = stats.soft_samples_total;
  for (size_t i = 0; i < CodewordStrip::kBars; ++i) g_anim->bar[i] = 0xFF;
  g_anim->tag = -1;
  animate_signal();
}
#endif

struct StatusCell { const char* label; char value[24]; uint16_t color; };

void status_cells(const Stats& stats, StatusCell (&cells)[10]) {
  const StatusCell labels[10] = {{"SYNC", "", TFT_WHITE}, {"BAUD", "", TFT_WHITE}, {"POLAR", "", TFT_WHITE},
                   {"DEV", "", TFT_WHITE}, {"OFFSET", "", TFT_WHITE}, {"BATCHES", "", TFT_WHITE}, {"SYNC LOSS", "", TFT_WHITE},
                   {"CODEWORDS", "", TFT_WHITE}, {"PARITY BAD", "", kRed},
                   {"ADDR LOST", "", TFT_WHITE}};
  std::copy(std::begin(labels), std::end(labels), cells);
  snprintf(cells[0].value, sizeof(cells[0].value), "%s", lock_state_label(stats.lock));
  cells[0].color = lock_state_color(stats.lock);
  if (stats.detected_baud) snprintf(cells[1].value, sizeof(cells[1].value), "%u bps", stats.detected_baud);
  else snprintf(cells[1].value, sizeof(cells[1].value), "--");
  snprintf(cells[2].value, sizeof(cells[2].value), "%s", stats.detected_baud ? (stats.inverted ? "INVERTED" : "NORMAL") : "--");
  snprintf(cells[3].value, sizeof(cells[3].value), "%+.0f Hz", static_cast<double>(stats.fsk_deviation_hz));
  snprintf(cells[5].value, sizeof(cells[5].value), "%lu", static_cast<unsigned long>(stats.batches_synced));
  snprintf(cells[6].value, sizeof(cells[6].value), "%lu", static_cast<unsigned long>(stats.sync_losses));
  snprintf(cells[7].value, sizeof(cells[7].value), "%lu", static_cast<unsigned long>(stats.codewords_total));
  snprintf(cells[8].value, sizeof(cells[8].value), "%lu", static_cast<unsigned long>(stats.parity_failures));
  // Tuning error of the carrier, to the nearest 50 Hz; only meaningful once something is locked.
  if (stats.detected_baud)
    snprintf(cells[4].value, sizeof(cells[4].value), "%+d Hz",
             static_cast<int>(std::lround(stats.frequency_offset_hz / 50.0f)) * 50);
  else snprintf(cells[4].value, sizeof(cells[4].value), "--");
  snprintf(cells[9].value, sizeof(cells[9].value), "%lu", static_cast<unsigned long>(stats.addresses_dropped));
}

// FLEX network identity and over-the-air time, empty when neither was received.
void flex_net_info(const Stats& stats, char* net_info, size_t size) {
  net_info[0] = '\0';
  if (!stats.flex_has_ssid && !stats.flex_has_time) return;
  if (stats.flex_has_ssid && stats.flex_has_time) {
    snprintf(net_info, size, "LID %u CZ %u %02u:%02u:%02u",
             static_cast<unsigned>(stats.flex_lid), static_cast<unsigned>(stats.flex_cov),
             static_cast<unsigned>(stats.flex_hour), static_cast<unsigned>(stats.flex_min),
             static_cast<unsigned>(stats.flex_sec));
  } else if (stats.flex_has_ssid) {
    snprintf(net_info, size, "LID %u CZ %u",
             static_cast<unsigned>(stats.flex_lid), static_cast<unsigned>(stats.flex_cov));
  } else {
    snprintf(net_info, size, "OTA %02u:%02u:%02u",
             static_cast<unsigned>(stats.flex_hour), static_cast<unsigned>(stats.flex_min),
             static_cast<unsigned>(stats.flex_sec));
  }
}

struct HealthRow { const char* label; float fraction; bool known; uint16_t color; };

void health_rows(const Stats& stats, HealthRow (&rows)[3]) {
  const uint32_t scored = stats.codewords_valid + stats.codewords_corrected + stats.codewords_uncorrectable;
  const float ratio = std::clamp(stats.in_channel_ratio, 0.0f, 1.0f);
  const float corrected_share = scored ? static_cast<float>(stats.codewords_valid + stats.codewords_corrected) / scored : 0.0f;
  const float clean_share = scored ? static_cast<float>(stats.codewords_valid) / scored : 0.0f;
  const HealthRow values[3] = {
      {"CHANNEL ENERGY", ratio, true, ratio < 0.08f ? kRed : ratio < 0.22f ? kMuted : ratio < 0.45f ? kCyan : kGreen},
      {"ERROR CORRECTION", corrected_share, scored > 0, corrected_share >= 0.9f ? kGreen : kYellow},
      {"CLEAN CODEWORDS", clean_share, scored > 0, clean_share >= 0.9f ? kGreen : kYellow}};
  std::copy(std::begin(values), std::end(values), rows);
}

#if !ORCSDR_COMPACT_UI
void draw_sig_status(const Stats& stats) {
  compose(kSgMX, kSgStatY, kSgMW, kSgStatH, kBg, [&] {
    card(kSgMX, kSgStatY, kSgMW, kSgStatH);
    text("DECODER STATUS", kSgMX + 20, kSgStatY + 22, kCyan, 1, middle_left);
    StatusCell cells[10];
    status_cells(stats, cells);
    const int col_w = (kSgMW - 40) / 2;
    for (int i = 0; i < 10; ++i) {
      const int col = i / 5, row = i % 5;
      const int x = kSgMX + 20 + col * (col_w + 12);
      const int y = kSgStatY + 43 + row * 21;
      text(cells[i].label, x, y, kMuted, 1, middle_left);
      text(cells[i].value, x + col_w - 16, y, cells[i].color, 1, middle_right);
    }
  });
}

void draw_sig_health(const Stats& stats) {
  compose(kSgRX, kBodyY, kSgRW, kSgHealthH, kBg, [&] {
    card(kSgRX, kBodyY, kSgRW, kSgHealthH);
    text("DECODER HEALTH", kSgRX + 20, kBodyY + 22, kCyan, 1, middle_left);
    if (stats.flex_has_ssid || stats.flex_has_time) {
      char net_info[40];
      flex_net_info(stats, net_info, sizeof(net_info));
      text(net_info, kSgRX + kSgRW - 20, kBodyY + 22, kCyan, 1, middle_right);
    }
    HealthRow rows[3];
    health_rows(stats, rows);
    for (int i = 0; i < 3; ++i) {
      const int y = kBodyY + 46 + i * 36;
      text(rows[i].label, kSgRX + 20, y, kMuted, 1, middle_left);
      char value[16];
      if (rows[i].known) snprintf(value, sizeof(value), "%.0f%%", static_cast<double>(rows[i].fraction * 100.0f));
      else snprintf(value, sizeof(value), "--");
      text(value, kSgRX + kSgRW - 20, y, TFT_WHITE, 1, middle_right);
      draw_bar(kSgRX + 20, y + 12, kSgRW - 40, rows[i].known ? rows[i].fraction : 0.0f, rows[i].color);
    }
    char value[40];
    snprintf(value, sizeof(value), "FIXED %lu bits", static_cast<unsigned long>(stats.corrected_bit_count));
    text(value, kSgRX + 20, kBodyY + kSgHealthH - 18, kYellow, 1, middle_left);
    snprintf(value, sizeof(value), "BAD %lu words", static_cast<unsigned long>(stats.codewords_uncorrectable));
    text(value, kSgRX + kSgRW - 20, kBodyY + kSgHealthH - 18, kRed, 1, middle_right);
  });
}

void draw_sig_controls() {
  compose(kSgRX, kSgCtlY, kSgRW, kSgCtlH, kBg, [&] {
    card(kSgRX, kSgCtlY, kSgRW, kSgCtlH);
    text("BAUD RATE", kSgRX + 20, kSgCtlY + 16, kMuted, 1, middle_left);
    static constexpr const char* baud_labels[4] = {"AUTO", "512", "1200", "2400"};
    for (int i = 0; i < 4; ++i)
      draw_segment(kSgRX + 16 + i * (kSgBaudSegW + 6), kSgBaudY, kSgBaudSegW, baud_labels[i],
                   g_settings.baud_bps == kBaudChoices[i]);
    text("POLARITY", kSgRX + 20, kSgCtlY + 78, kMuted, 1, middle_left);
    text("CHARSET", kSgRX + kSgRW - 16, kSgCtlY + 78, kMuted, 1, middle_right);
    static constexpr const char* pol_labels[3] = {"AUTO", "NORM", "INV"};
    for (int i = 0; i < 3; ++i)
      draw_segment(kSgRX + 16 + i * (kSgPolSegW + 6), kSgPolY, kSgPolSegW, pol_labels[i],
                   g_settings.polarity_mode == i);
    static constexpr const char* charset_labels[5] = {"US", "FR", "DE", "SE", "DK"};
    draw_segment(kSgRX + 16 + 3 * (kSgPolSegW + 6), kSgPolY, kSgPolSegW,
                 charset_labels[g_settings.charset < 5 ? g_settings.charset : 0], g_settings.charset != 0);
  });
}
#endif
SigKeys compute_sig_keys(const Snapshot& snapshot) {
  const Stats& s = snapshot.decoder_stats;
  SigKeys k;
  uint32_t h = mix(2166136261u, static_cast<uint32_t>(snapshot.message_count));
  h = mix(h, static_cast<uint32_t>(sig_selected(snapshot)));
  h = mix(h, s.messages_decoded);
  for (size_t i = 0; i < static_cast<size_t>(kSgRows) && i < snapshot.message_count; ++i)
    h = mix(h, message_key(snapshot.messages[i]));
  k.msgs = h;
  k.detail = snapshot.message_count ? mix(message_key(snapshot.messages[sig_selected(snapshot)]), 7u) : 1u;
  h = mix(2166136261u, static_cast<uint32_t>(s.lock));
  h = mix(h, s.detected_baud); h = mix(h, s.inverted ? 1u : 0u);
  h = mix(h, static_cast<uint32_t>(static_cast<int32_t>(s.fsk_deviation_hz)));
  h = mix(h, s.batches_synced); h = mix(h, s.sync_losses); h = mix(h, s.codewords_total); h = mix(h, s.parity_failures);
  h = mix(h, static_cast<uint32_t>(std::lround(s.frequency_offset_hz / 50.0f))); h = mix(h, s.addresses_dropped);
  k.status = h;
  h = mix(2166136261u, s.codewords_valid);
  h = mix(h, s.codewords_corrected); h = mix(h, s.codewords_uncorrectable); h = mix(h, s.corrected_bit_count);
  h = mix(h, static_cast<uint32_t>(std::clamp(s.in_channel_ratio, 0.0f, 1.0f) * 50.0f));
  h = mix(h, (s.flex_has_ssid ? 0x10000u : 0u) | (static_cast<uint32_t>(s.flex_lid) << 5) | s.flex_cov);
  h = mix(h, (s.flex_has_time ? 0x100000u : 0u) | (static_cast<uint32_t>(s.flex_hour) << 12) |
                 (static_cast<uint32_t>(s.flex_min) << 6) | s.flex_sec);
  k.health = h;
  k.ctl = mix(mix(mix(2166136261u, g_settings.baud_bps), static_cast<uint32_t>(g_settings.polarity_mode)),
              g_settings.charset);
  k.valid = true;
  return k;
}

#if !ORCSDR_COMPACT_UI
constexpr int kMsgPopX = 20, kMsgPopY = 236, kMsgPopW = 882, kMsgPopH = 398;
constexpr int kMsgPopCloseX = kMsgPopX + kMsgPopW - 108, kMsgPopCloseY = kMsgPopY + 5;
constexpr int kMsgPopCloseW = 94, kMsgPopCloseH = 26;
constexpr int kMsgPopTabX0 = kMsgPopX + 20, kMsgPopTabY = kMsgPopY + 114, kMsgPopTabW = 108, kMsgPopTabGap = 8, kMsgPopTabH = 26;
constexpr int kMsgPopProfY = kMsgPopY + 146, kMsgPopProfH = 26;
constexpr int kMsgPopPrevX = kMsgPopX + 20, kMsgPopPrevW = 46;
constexpr int kMsgPopProfLblX = kMsgPopPrevX + kMsgPopPrevW + 6, kMsgPopProfLblW = 280;
constexpr int kMsgPopNextX = kMsgPopProfLblX + kMsgPopProfLblW + 6, kMsgPopNextW = 46;
constexpr int kMsgPopRstX = kMsgPopNextX + kMsgPopNextW + 8, kMsgPopRstW = 64;
constexpr int kMsgPopBodyY = kMsgPopY + 196;

constexpr int kDetTabX0 = 790, kDetTabY = 342, kDetTabW = 86, kDetTabGap = 6, kDetTabH = 26;
constexpr int kDetProfY = 374, kDetProfH = 26;
constexpr int kDetPrevX = 790, kDetPrevW = 46;
constexpr int kDetProfLblX = kDetPrevX + kDetPrevW + 6, kDetProfLblW = 284;
constexpr int kDetNextX = kDetProfLblX + kDetProfLblW + 6, kDetNextW = 46;
constexpr int kDetRstX = kDetNextX + kDetNextW + 6, kDetRstW = 60;
constexpr int kDetBodyY = 416;
#endif

const char* inspect_view_label(InspectView v) {
  switch (v) {
    case InspectView::text: return "TEXT";
    case InspectView::hex: return "HEX";
    case InspectView::bits: return "BITS";
    case InspectView::header: return "HDR";
    case InspectView::app: return "APP";
    default: return "TEXT";
  }
}

bool find_paired_association(const DisplayMessage& target, bool* out_has_partner) {
  if (out_has_partner) *out_has_partner = false;
  const uint32_t tok = target.flex_binary_header.association;
  if (tok == 0) return false;
  size_t count = 0;
  uint32_t rev = 0;
  const DisplayMessage* items = nullptr;
  if (g_page_history && g_page_history->count > 0) {
    items = g_page_history->items;
    count = g_page_history->count;
  } else if (g_snapshot) {
    items = g_snapshot->messages;
    count = std::min(g_snapshot->message_count, kRecentMessageCapacity);
  }
  (void)rev;
  if (!items) return true;
  for (size_t i = 0; i < count; ++i) {
    const DisplayMessage& other = items[i];
    if (other.flex_binary_header.association == tok &&
        other.capcode == target.capcode &&
        other.flex_binary_header.has_second() &&
        target.flex_binary_header.has_second() &&
        other.flex_binary_header.header_message() != target.flex_binary_header.header_message()) {
      if (out_has_partner) *out_has_partner = true;
      return true;
    }
  }
  return true;
}

void draw_inspector_controls(InspectView shown, int tab_x0, int tab_y, int tab_w, int tab_gap, int tab_h,
                             int prev_x, int prof_x, int prof_w, int next_x, int rst_x,
                             int rst_w, int prof_y, int prof_h) {
  for (int i = 0; i < static_cast<int>(InspectView::count); ++i) {
    const int bx = tab_x0 + i * (tab_w + tab_gap);
    const bool sel = (shown == static_cast<InspectView>(i));
    ink.fillRoundRect(bx, tab_y, tab_w, tab_h, 5, sel ? 0x0928 : 0x1082);
    ink.drawRoundRect(bx, tab_y, tab_w, tab_h, 5, sel ? kCyan : kBorder);
    text(inspect_view_label(static_cast<InspectView>(i)), bx + tab_w / 2, tab_y + tab_h / 2,
         sel ? kCyan : TFT_LIGHTGREY, 1);
  }
  ink.fillRoundRect(prev_x, prof_y, 46, prof_h, 5, 0x1082);
  ink.drawRoundRect(prev_x, prof_y, 46, prof_h, 5, kBorder);
  text("<", prev_x + 23, prof_y + prof_h / 2, TFT_WHITE, 1);

  const bool custom_prof = (g_inspect_profile != pager_app::InspectProfile::auto_detect);
  ink.fillRoundRect(prof_x, prof_y, prof_w, prof_h, 5, custom_prof ? 0x0928 : 0x1082);
  ink.drawRoundRect(prof_x, prof_y, prof_w, prof_h, 5, custom_prof ? kCyan : kBorder);
  char plbl[40];
  snprintf(plbl, sizeof(plbl), "PROF: %s", pager_app::inspect_profile_name(g_inspect_profile));
  text(plbl, prof_x + prof_w / 2, prof_y + prof_h / 2, custom_prof ? kCyan : TFT_WHITE, 1);

  ink.fillRoundRect(next_x, prof_y, 46, prof_h, 5, 0x1082);
  ink.drawRoundRect(next_x, prof_y, 46, prof_h, 5, kBorder);
  text(">", next_x + 23, prof_y + prof_h / 2, TFT_WHITE, 1);

  ink.fillRoundRect(rst_x, prof_y, rst_w, prof_h, 5, 0x1082);
  ink.drawRoundRect(rst_x, prof_y, rst_w, prof_h, 5, kBorder);
  text("RST", rst_x + rst_w / 2, prof_y + prof_h / 2, kYellow, 1);
}

// Simple condition icons from the same primitives as the tab icons (no bitmap assets).
void draw_cloud_icon(int cx, int cy, uint16_t color) {
  ink.fillCircle(cx - 11, cy + 2, 9, color);
  ink.fillCircle(cx + 1, cy - 5, 12, color);
  ink.fillCircle(cx + 13, cy + 2, 8, color);
  ink.fillRect(cx - 11, cy + 2, 25, 9, color);
}

void draw_condition_icon(char condition, int cx, int cy) {
  constexpr uint16_t kCloud = 0xC618, kSun = kYellow, kDrop = 0x04ff;
  const auto sun = [&](int sx, int sy, int r) {
    ink.fillCircle(sx, sy, r, kSun);
    for (int i = 0; i < 8; ++i) {
      static constexpr int dx[8] = {1, 1, 0, -1, -1, -1, 0, 1}, dy[8] = {0, 1, 1, 1, 0, -1, -1, -1};
      ink.drawLine(sx + dx[i] * (r + 3), sy + dy[i] * (r + 3), sx + dx[i] * (r + 8), sy + dy[i] * (r + 8), kSun);
    }
  };
  const auto drops = [&](int n, int dx = 0, int dy = 0) {
    for (int i = 0; i < n; ++i) {
      const int x = cx - 12 + i * 12 + dx;
      ink.drawLine(x, cy + 14 + dy, x - 3, cy + 24 + dy, kDrop);
    }
  };
  switch (condition) {
    case '!': sun(cx, cy, 11); break;
    case '"': sun(cx - 8, cy - 8, 9); draw_cloud_icon(cx + 4, cy + 4, kCloud); break;
    case '#': draw_cloud_icon(cx, cy - 4, kCloud); drops(3); break;
    case '$': draw_cloud_icon(cx, cy, kCloud); break;
    case '&': draw_cloud_icon(cx, cy - 4, kCloud); drops(2); break;
    case '\'': draw_cloud_icon(cx, cy - 6, kCloud); drops(3); drops(3, 6, 8); break;   // RAIN: a second, offset row
    default: {
      char unknown[8];
      snprintf(unknown, sizeof(unknown), "(%c)", condition);
      text(unknown, cx, cy, kMuted, 1);
      break;
    }
  }
}

// The forecast as a picture: town and current temperature on top, five day columns below. Draws nothing and
// returns false when the page is not a readable weather page.
#if ORCSDR_COMPACT_UI
constexpr int kFcTitle = 14, kFcRule = 26, kFcDay = 38, kFcIcon = 68, kFcHigh = 40, kFcLow = 14;
#else
constexpr int kFcTitle = 20, kFcRule = 38, kFcDay = 58, kFcIcon = 104, kFcHigh = 50, kFcLow = 20;
#endif

bool draw_forecast_card(const DisplayMessage& m, int x, int y, int w, int h) {
  static constexpr const char* kDays[7] = {"MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN"};
  pager_app::Forecast f;
  if (!weather_forecast(m, &f)) return false;
  ink.fillRoundRect(x, y, w, h, 8, 0x0861);
  ink.drawRoundRect(x, y, w, h, 8, kBorder);
  preview(f.location, x + 14, y + kFcTitle, f.has_now ? w - 150 : w - 28);   // clipped so a long town cannot run into NOW
  if (f.has_now) {
    char now[16];
    snprintf(now, sizeof(now), "NOW %d F", static_cast<int>(f.now));
    text(now, x + w - 14, y + kFcTitle, kCyan, 1, middle_right);
  }
  ink.drawFastHLine(x + 10, y + kFcRule, w - 20, kBorder);
  const int col_w = w / static_cast<int>(pager_app::kForecastDays);
  for (size_t d = 0; d < pager_app::kForecastDays; ++d) {
    const int cx = x + static_cast<int>(d) * col_w + col_w / 2;
    text(kDays[(f.first_weekday + d) % 7], cx, y + kFcDay, kMuted, 1);
    draw_condition_icon(f.condition[d], cx, y + kFcIcon);
    char hi[8], lo[8];
    snprintf(hi, sizeof(hi), "%d", static_cast<int>(f.high[d]));
    snprintf(lo, sizeof(lo), "%d", static_cast<int>(f.low[d]));
    text(hi, cx, y + h - kFcHigh, TFT_WHITE, 2);
    text(lo, cx, y + h - kFcLow, kMuted, 1);
  }
  return true;
}

void build_inspector_body(const DisplayMessage& m, char* out, size_t out_cap,
                          char* notice, size_t notice_cap, uint16_t* notice_col) {
  if (!out || out_cap == 0) return;
  out[0] = '\0';
  if (notice && notice_cap > 0) notice[0] = '\0';
  if (notice_col) *notice_col = kMuted;

  const char* orig = m.original_text();
  const size_t orig_len = m.original_length();
  const InspectView view = effective_view(m);

  if (view == InspectView::text) {
    if (g_inspect_profile == pager_app::InspectProfile::auto_detect) {
      if (m.type == MessageType::tone_only && m.text_length == 0) {
        snprintf(out, out_cap, "TONE ONLY - no message body");
        return;
      }
      if (m.text_length == 0) {
        snprintf(out, out_cap, "(no message text)");
        return;
      }
      bool unrenderable = false;
      pager_app::format_lcd_utf8(m.text, m.text_length, out, out_cap, &unrenderable);
      if (notice && notice_cap > 0 && is_weather_page(m)) {
        snprintf(notice, notice_cap, "Raw weather page (tap APP for forecast)");
        if (notice_col) *notice_col = kCyan;
      } else if (m.decrypted && notice && notice_cap > 0) {
        snprintf(notice, notice_cap, "Decrypted preview (raw payload preserved)");
        if (notice_col) *notice_col = kGreen;
      } else if (unrenderable && notice && notice_cap > 0) {
        snprintf(notice, notice_cap, "Non-LCD glyphs -> U+XXXX (serial=UTF-8)");
        if (notice_col) *notice_col = kYellow;
      }
      return;
    }
    if (!ensure_inspector()) {
      snprintf(out, out_cap, "Inspector memory unavailable");
      return;
    }
    const auto res = pager_app::apply_inspect_profile(
        g_inspect_profile, m.vector_type, m.app.transport, orig, orig_len, m.payload_bit_len,
        g_inspector->decoded_text, sizeof(g_inspector->decoded_text),
        g_inspector->scratch_bytes, sizeof(g_inspector->scratch_bytes));
    if (res.error != pager_app::DecodeError::ok) {
      if (res.non_byte_aligned) {
        snprintf(out, out_cap, "Profile %s error: non-byte-aligned (%ub)",
                 pager_app::inspect_profile_name(g_inspect_profile),
                 static_cast<unsigned>(m.payload_bit_len));
      } else {
        snprintf(out, out_cap, "Profile %s error: %s",
                 pager_app::inspect_profile_name(g_inspect_profile),
                 pager_app::decode_error_name(res.error));
      }
      if (notice && notice_cap > 0) {
        snprintf(notice, notice_cap, "Original raw payload preserved");
        if (notice_col) *notice_col = kRed;
      }
      return;
    }
    bool unrenderable = false;
    pager_app::format_lcd_utf8(g_inspector->decoded_text, res.text_len, out, out_cap, &unrenderable);
    if (notice && notice_cap > 0) {
      if (unrenderable) {
        snprintf(notice, notice_cap, "Non-LCD glyphs -> U+XXXX (serial=UTF-8)");
        if (notice_col) *notice_col = kYellow;
      } else {
        snprintf(notice, notice_cap, "Profile %s (%uB)",
                 pager_app::inspect_profile_name(g_inspect_profile),
                 static_cast<unsigned>(res.decoded_bytes));
        if (notice_col) *notice_col = kCyan;
      }
    }
    return;
  }

  if (view == InspectView::hex) {
    if (orig_len == 0) {
      snprintf(out, out_cap, "(empty payload, 0 bits)");
      return;
    }
    if (is_flex_binary_msg(m) || is_ermes_binary_msg(m)) {
      size_t w = 0;
      for (size_t i = 0; i < orig_len && w + 4u < out_cap; ++i) {
        if (i > 0 && (i % 2u) == 0u) out[w++] = ' ';
        out[w++] = orig[i];
      }
      out[w] = '\0';
      if (notice && notice_cap > 0) {
        snprintf(notice, notice_cap, "RAW HEX %u bits (%u hex chars)%s",
                 static_cast<unsigned>(m.payload_bit_len),
                 static_cast<unsigned>(orig_len),
                 (m.payload_bit_len % 8u) ? " [non-octet]" : "");
        if (notice_col) *notice_col = kCyan;
      }
      return;
    }
    static constexpr char kHex[] = "0123456789ABCDEF";
    size_t w = 0;
    for (size_t i = 0; i < orig_len && w + 3u < out_cap; ++i) {
      if (i > 0) out[w++] = ' ';
      const unsigned char b = static_cast<unsigned char>(orig[i]);
      out[w++] = kHex[(b >> 4) & 0xFu];
      out[w++] = kHex[b & 0xFu];
    }
    out[w] = '\0';
    if (notice && notice_cap > 0) {
      snprintf(notice, notice_cap, "RAW BYTES (%uB / %ub)",
               static_cast<unsigned>(orig_len), static_cast<unsigned>(orig_len * 8u));
      if (notice_col) *notice_col = kCyan;
    }
    return;
  }

  if (view == InspectView::bits) {
    if (orig_len == 0) {
      snprintf(out, out_cap, "(0 bits)");
      return;
    }
    size_t bit_total = 0;
    size_t ermes_bits_shown = 0;
    if (is_ermes_binary_msg(m)) {
      // Bits in transmission order: each hex character is four bits, most significant first; '?' is four unknown bits.
      size_t w = 0;
      const size_t limit = m.payload_bit_len;
      bit_total = limit;  // the payload length; the preview below may be shorter if the buffer is small
      size_t shown = 0;
      for (size_t bi = 0; bi < limit && w + 2u < out_cap; ++bi) {
        const char c = orig[bi / 4u];
        if (bi > 0 && (bi % 8u) == 0u) out[w++] = ' ';
        int v = (c >= '0' && c <= '9') ? c - '0' : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        out[w++] = v < 0 ? '?' : (((v >> (3 - static_cast<int>(bi % 4u))) & 1) ? '1' : '0');
        ++shown;
      }
      out[w] = '\0';
      ermes_bits_shown = shown;
    } else if (is_flex_binary_msg(m) && ensure_inspector()) {
      size_t nbytes = 0, nbits = 0;
      if (pager_app::unpack_hex_bits(orig, orig_len, m.payload_bit_len,
                                     g_inspector->scratch_bytes, sizeof(g_inspector->scratch_bytes),
                                     &nbytes, &nbits) == pager_app::DecodeError::ok) {
        bit_total = nbits;
        size_t w = 0;
        for (size_t bi = 0; bi < nbits && w + 2u < out_cap; ++bi) {
          if (bi > 0 && (bi % 8u) == 0u) out[w++] = ' ';
          const uint8_t bit = (g_inspector->scratch_bytes[bi / 8u] >> (bi % 8u)) & 1u;
          out[w++] = bit ? '1' : '0';
        }
        out[w] = '\0';
      }
    } else {
      bit_total = orig_len * 8u;
      size_t w = 0;
      for (size_t i = 0; i < orig_len && w + 9u < out_cap; ++i) {
        if (i > 0) out[w++] = ' ';
        const unsigned char b = static_cast<unsigned char>(orig[i]);
        for (int bit = 0; bit < 8 && w + 1u < out_cap; ++bit) {
          out[w++] = ((b >> bit) & 1u) ? '1' : '0';
        }
      }
      out[w] = '\0';
    }
    if (notice && notice_cap > 0) {
      if (is_ermes_binary_msg(m) && ermes_bits_shown < bit_total) {
        snprintf(notice, notice_cap, "MSB-first payload bits: %u bits (preview: first %u)", static_cast<unsigned>(bit_total),
                 static_cast<unsigned>(ermes_bits_shown));
      } else {
        snprintf(notice, notice_cap, "%s payload bits: %u bits", is_ermes_binary_msg(m) ? "MSB-first" : "LSB-first",
                 static_cast<unsigned>(bit_total));
      }
      if (notice_col) *notice_col = kCyan;
    }
    return;
  }

  if (view == InspectView::header) {
    if (!m.flex_binary_header.has_first()) {
      snprintf(out, out_cap, "Vector: %s | %s %u bps | No FLEX binary header",
               pager_app::vector_type_name(m.vector_type),
               orcsdr::pocsag::protocol_name(m.is_flex, m.is_ermes), m.baud);
      return;
    }
    const auto& h = m.flex_binary_header;
    bool paired = false;
    const bool has_tok = find_paired_association(m, &paired);
    const char* assoc_lbl = paired ? "PAIRED" : (has_tok ? "CANDIDATE" : "NONE");
    snprintf(out, out_cap,
             "W1:%06lX W2:%06lX WL:%06lX N:%u F:%u->%u C:%u B:%u %s R:%u M:%u D:%s "
             "b8:%u b12:%u s8..12:%u S:%02X K:%s S_chk:%s bits:%u %s #%lu",
             static_cast<unsigned long>(h.first & 0x1FFFFFu),
             h.has_second() ? static_cast<unsigned long>(h.second & 0x1FFFFFu) : 0ul,
             static_cast<unsigned long>(h.last & 0x1FFFFFu),
             static_cast<unsigned>(h.number()),
             static_cast<unsigned>(h.first_fragment()),
             static_cast<unsigned>(h.last_fragment()),
             h.continued() ? 1u : 0u,
             h.has_second() ? static_cast<unsigned>(h.blocking()) : 0u,
             h.has_second() ? (h.header_message() ? "HDR" : "DATA") : "?",
             h.retrieval() ? 1u : 0u,
             h.maildrop() ? 1u : 0u,
             h.right_to_left() ? "RTL" : "LTR",
             h.status_bit() ? 1u : 0u,
             h.arib_status_bit() ? 1u : 0u,
             static_cast<unsigned>(h.arib_reserved()),
             static_cast<unsigned>(h.signature()),
             flex::integrity_name(h.fragment_checksum),
             flex::integrity_name(h.message_signature),
             static_cast<unsigned>(m.payload_bit_len),
             assoc_lbl,
             static_cast<unsigned long>(h.association));
    if (notice && notice_cap > 0) {
      snprintf(notice, notice_cap, "gap:%u dup:%u K:%s S:%s",
               m.frag_gap ? 1u : 0u, static_cast<unsigned>(m.duplicate_frags),
               flex::integrity_name(h.fragment_checksum),
               flex::integrity_name(h.message_signature));
      if (notice_col) *notice_col = kCyan;
    }
    return;
  }

  // InspectView::app
  pager_app::Forecast forecast;
  if (weather_forecast(m, &forecast)) {
    pager_app::format_forecast(forecast, out, out_cap);
    if (notice && notice_cap > 0) {
      snprintf(notice, notice_cap, "Ghost Weather Network (Ambient Devices)");
      if (notice_col) *notice_col = kCyan;
    }
    return;
  }
  snprintf(out, out_cap,
           "Vec:%s Trans:%s Fmt:%s Sec:%s Err:%s Bytes:%u Bits:%u Align16:%u Dec:%u Status:%u Wild:%u RawLen:%u",
           pager_app::vector_type_name(m.vector_type),
           pager_app::transport_name(m.app.transport),
           pager_app::payload_format_name(m.app.format),
           pager_app::security_class_badge(m.app.security, m.app.transport),
           pager_app::decode_error_name(m.app.error),
           static_cast<unsigned>(m.app.decoded_bytes),
           static_cast<unsigned>(m.app.payload_bits),
           m.app.aligned16 ? 1u : 0u,
           m.decrypted ? 1u : 0u,
           static_cast<unsigned>(m.decrypt_status),
           m.decrypt_wildcard ? 1u : 0u,
           static_cast<unsigned>(orig_len));
}

// What is known about how the payload is protected or encoded; empty for plain text.
void security_line(const DisplayMessage& m, char* out, size_t size, uint16_t* color) {
  out[0] = '\0';
  if (m.app.security == pager_app::SecurityClass::decrypt_authenticated) {
    snprintf(out, size, "%s", "Authenticated plaintext");
    *color = kGreen;
  } else if (m.app.security == pager_app::SecurityClass::decrypt_app_valid) {
    snprintf(out, size, "%s", "App-validated (unauthenticated)");
    *color = kCyan;
  } else if (m.app.security == pager_app::SecurityClass::decrypt_candidate || m.decrypted) {
    snprintf(out, size, "%s",
             m.decrypt_wildcard ? "Candidate plaintext (wildcard key)" : "Candidate plaintext (unauthenticated)");
    *color = kCyan;
  } else if (m.app.transport == pager_app::TransportEncoding::armor64_0x30_lsb) {
    snprintf(out, size, "%s / %s / %uB%s",
             pager_app::vector_type_name(m.vector_type),
             pager_app::transport_name(m.app.transport),
             static_cast<unsigned>(m.app.decoded_bytes),
             m.app.aligned16 ? " (16B)" : "");
    *color = kYellow;
  } else if (is_flex_binary_msg(m) && m.flex_binary_header.has_first()) {
    const auto& h = m.flex_binary_header;
    snprintf(out, size, "BIN %ub N%u B%u %s K:%s S:%s",
             static_cast<unsigned>(m.payload_bit_len), static_cast<unsigned>(h.number()),
             h.has_second() ? static_cast<unsigned>(h.blocking()) : 0u,
             h.has_second() ? (h.header_message() ? "HDR" : "DATA") : "?",
             flex::integrity_name(h.fragment_checksum), flex::integrity_name(h.message_signature));
    *color = kCyan;
  } else if (m.app.security != pager_app::SecurityClass::plain_text) {
    snprintf(out, size, "%s", pager_app::security_class_detail(m.app.security));
    *color = kMuted;
  }
}

#if !ORCSDR_COMPACT_UI
void draw_message_popup() {
  if (!ensure_inspector()) return;
  compose(kMsgPopX, kMsgPopY, kMsgPopW, kMsgPopH, kBg, [&] {
    ink.fillRoundRect(kMsgPopX, kMsgPopY, kMsgPopW, kMsgPopH, 12, kPanel);
    ink.drawRoundRect(kMsgPopX, kMsgPopY, kMsgPopW, kMsgPopH, 12, kCyan);
    ink.drawRoundRect(kMsgPopX + 1, kMsgPopY + 1, kMsgPopW - 2, kMsgPopH - 2, 11, kCyan);
    ink.fillRoundRect(kMsgPopX + 2, kMsgPopY + 2, kMsgPopW - 4, 34, 10, 0x08a4);
    text("FULL MESSAGE DETAILS", kMsgPopX + 20, kMsgPopY + 19, kCyan, 1, middle_left);
    ink.fillRoundRect(kMsgPopCloseX, kMsgPopCloseY, kMsgPopCloseW, kMsgPopCloseH, 5, 0x18E3);
    ink.drawRoundRect(kMsgPopCloseX, kMsgPopCloseY, kMsgPopCloseW, kMsgPopCloseH, 5, kYellow);
    text("CLOSE", kMsgPopCloseX + kMsgPopCloseW / 2, kMsgPopCloseY + kMsgPopCloseH / 2, kYellow, 1);

    const DisplayMessage& m = g_inspector->popup_msg;
    char meta[96];
    snprintf(meta, sizeof(meta), "CAPCODE %lu   |   %s %u bps / %s / FUNC %u",
             static_cast<unsigned long>(m.capcode),
             orcsdr::pocsag::protocol_name(m.is_flex, m.is_ermes), m.baud, message_type_label(m), m.function);
    text(meta, kMsgPopX + 20, kMsgPopY + 52, TFT_WHITE, 1, middle_left);

    uint16_t quality_color = kGreen;
    const char* quality = message_quality(m, &quality_color);
    char qline[96];
    snprintf(qline, sizeof(qline), "%s   |   fixed %u bits, bad %u words",
             quality, m.corrected_bits, m.uncorrectable_words);
    text(qline, kMsgPopX + 20, kMsgPopY + 76, quality_color, 1, middle_left);

    if (m.app.security == pager_app::SecurityClass::decrypt_authenticated) {
      text("Authenticated plaintext", kMsgPopX + kMsgPopW - 20, kMsgPopY + 76, kGreen, 1, middle_right);
    } else if (m.app.security == pager_app::SecurityClass::decrypt_app_valid) {
      text("App-validated (unauthenticated)", kMsgPopX + kMsgPopW - 20, kMsgPopY + 76, kCyan, 1, middle_right);
    } else if (m.app.security == pager_app::SecurityClass::decrypt_candidate || m.decrypted) {
      text(m.decrypt_wildcard ? "Candidate plaintext (wildcard key)" : "Candidate plaintext (unauthenticated)",
           kMsgPopX + kMsgPopW - 20, kMsgPopY + 76, kCyan, 1, middle_right);
    } else if (m.app.transport == pager_app::TransportEncoding::armor64_0x30_lsb) {
      char app_info[64];
      snprintf(app_info, sizeof(app_info), "ARMOR64-LSB %uB%s",
               static_cast<unsigned>(m.app.decoded_bytes),
               m.app.aligned16 ? " (16B)" : "");
      text(app_info, kMsgPopX + kMsgPopW - 20, kMsgPopY + 76, kYellow, 1, middle_right);
    } else if (is_flex_binary_msg(m) && m.flex_binary_header.has_first()) {
      char app_info[96];
      const auto& h = m.flex_binary_header;
      snprintf(app_info, sizeof(app_info), "BIN %ub N%u K:%s S:%s",
               static_cast<unsigned>(m.payload_bit_len), static_cast<unsigned>(h.number()),
               flex::integrity_name(h.fragment_checksum), flex::integrity_name(h.message_signature));
      text(app_info, kMsgPopX + kMsgPopW - 20, kMsgPopY + 76, kCyan, 1, middle_right);
    } else if (m.app.security != pager_app::SecurityClass::plain_text) {
      text(pager_app::security_class_detail(m.app.security),
           kMsgPopX + kMsgPopW - 20, kMsgPopY + 76, kMuted, 1, middle_right);
    }

    char notice[80]{};
    uint16_t notice_col = kMuted;
    build_inspector_body(m, g_inspector->lcd_text, sizeof(g_inspector->lcd_text),
                         notice, sizeof(notice), &notice_col);
    if (notice[0]) {
      text(notice, kMsgPopX + 20, kMsgPopY + 100, notice_col, 1, middle_left);
    }

    draw_inspector_controls(effective_view(m), kMsgPopTabX0, kMsgPopTabY, kMsgPopTabW, kMsgPopTabGap, kMsgPopTabH,
                            kMsgPopPrevX, kMsgPopProfLblX, kMsgPopProfLblW,
                            kMsgPopNextX, kMsgPopRstX, kMsgPopRstW,
                            kMsgPopProfY, kMsgPopProfH);

    ink.drawFastHLine(kMsgPopX + 16, kMsgPopY + 178, kMsgPopW - 32, kBorder);
    if (effective_view(m) == InspectView::app &&
        draw_forecast_card(m, kMsgPopX + 20, kMsgPopY + 186, kMsgPopW - 40, 196))
      return;
    set_text_font(ink, 1, g_inspector->lcd_text);
    char lines[8][kWrapLineCap];
    const size_t line_count = g_inspector->lcd_text[0]
                                  ? wrap_text(g_inspector->lcd_text, kMsgPopW - 40, 8, lines, true)
                                  : 0;
    for (size_t i = 0; i < line_count; ++i)
      text(lines[i], kMsgPopX + 20, kMsgPopBodyY + static_cast<int>(i) * 23, TFT_WHITE, 1, middle_left);
  });
}

void draw_signal() {
  const Snapshot& snapshot = live_snapshot();
  const Stats& stats = snapshot.decoder_stats;
  draw_sig_messages(snapshot);
  draw_sig_details(snapshot);
  draw_sig_animated();
  draw_sig_status(stats);
  draw_sig_health(stats);
  draw_sig_controls();
  g_sig_keys = compute_sig_keys(snapshot);
}

// Live tick: repaint only the regions whose inputs changed.
void update_signal() {
  const Snapshot& snapshot = live_snapshot();
  if (!g_sig_keys.valid) { draw_signal(); return; }
  const Stats& stats = snapshot.decoder_stats;
  const SigKeys now = compute_sig_keys(snapshot);
  if (now.msgs != g_sig_keys.msgs) draw_sig_messages(snapshot);
  if (g_popup != PopupMode::message_detail && now.detail != g_sig_keys.detail) draw_sig_details(snapshot);
  if (g_popup != PopupMode::message_detail && now.status != g_sig_keys.status) draw_sig_status(stats);
  if (now.health != g_sig_keys.health) draw_sig_health(stats);
  if (now.ctl != g_sig_keys.ctl) draw_sig_controls();
  g_sig_keys = now;
}
#endif

// Where the page painted with this id is now; SIZE_MAX for a blank row or a page that has gone.
size_t painted_page(const Snapshot& snapshot, uint32_t id) {
  if (!id) return SIZE_MAX;
  for (size_t i = 0; i < snapshot.message_count; ++i)
    if (page_id(snapshot.messages[i]) == id) return i;
  return SIZE_MAX;
}

#if !ORCSDR_COMPACT_UI
// Touch on the Signal tab: a page row selects it, details/codewords open non-blocking popups, segments set baud/polarity.
bool signal_touch(int32_t x, int32_t y, Action* action) {
  const Snapshot& snapshot = live_snapshot();
  if (hit(x, y, kSgLX, kSgDetY, kSgLW, kSgDetH) && snapshot.message_count > 0 && ensure_inspector()) {
    g_inspector->popup_msg = snapshot.messages[sig_selected(snapshot)];
    g_popup = PopupMode::message_detail;
    draw_message_popup();
    *action = Action::none;
    return true;
  }
  if (hit(x, y, kSgMX, kSgFecY, kSgMW, kSgFecH)) {
    g_popup = PopupMode::activity_stats;
    *action = Action::none;
    return true;
  }
  if (hit(x, y, kSgLX, kSgRowY0, kSgLW, kSgRows * kSgRowH)) {
    const size_t row = static_cast<size_t>((y - kSgRowY0) / kSgRowH);
    const uint32_t painted = g_painted ? g_painted->signal[row] : 0;
    if (painted) {
      const size_t index = painted_page(snapshot, painted);
      if (index != SIZE_MAX) g_sig_selected = index;   // it may have moved below the rows: the details still show it
      draw_sig_messages(snapshot);
      draw_sig_details(snapshot);
      const SigKeys now = compute_sig_keys(snapshot);   // only the keys of what was painted
      g_sig_keys.msgs = now.msgs;
      g_sig_keys.detail = now.detail;
    }
    *action = Action::none;
    return true;
  }
  for (int i = 0; i < 4; ++i)
    if (hit(x, y, kSgRX + 16 + i * (kSgBaudSegW + 6), kSgBaudY, kSgBaudSegW, kSgSegH)) {
      if (g_settings.baud_bps == kBaudChoices[i]) {   // applying it again would restart the decoder mid-page
        *action = Action::none;
        return true;
      }
      g_settings.baud_bps = kBaudChoices[i];
      draw_sig_controls();
      g_sig_keys.ctl = compute_sig_keys(snapshot).ctl;
      *action = Action::settings_changed;
      return true;
    }
  for (int i = 0; i < 3; ++i)
    if (hit(x, y, kSgRX + 16 + i * (kSgPolSegW + 6), kSgPolY, kSgPolSegW, kSgSegH)) {
      if (g_settings.polarity_mode == i) {
        *action = Action::none;
        return true;
      }
      g_settings.polarity_mode = static_cast<decltype(g_settings.polarity_mode)>(i);
      draw_sig_controls();
      g_sig_keys.ctl = compute_sig_keys(snapshot).ctl;
      *action = Action::settings_changed;
      return true;
    }
  if (hit(x, y, kSgRX + 16 + 3 * (kSgPolSegW + 6), kSgPolY, kSgPolSegW, kSgSegH)) {
    g_settings.charset = static_cast<uint8_t>((g_settings.charset + 1) % 5);  // new pages only
    draw_sig_controls();
    g_sig_keys.ctl = compute_sig_keys(snapshot).ctl;
    *action = Action::settings_changed;
    return true;
  }
  return false;
}
#endif

// The snapshot's capcodes, most hits first. Returns how many.
size_t rank_capcodes(size_t (&order)[kIdentityCapacity]) {
  const size_t identity_count = std::min(live_snapshot().identity_count, kIdentityCapacity);
  // Insertion sort, most hits first: at most twelve entries (std::sort here trips a false array-bounds error in GCC 14).
  for (size_t i = 0; i < identity_count; ++i) {
    size_t at = i;
    for (; at > 0 && live_snapshot().identities[order[at - 1]].hit_count < live_snapshot().identities[i].hit_count; --at)
      order[at] = order[at - 1];
    order[at] = i;
  }
  return identity_count;
}

#if !ORCSDR_COMPACT_UI
void kpi_card(int x, int y, int w, int h, const char* label, const char* value,
              uint16_t value_color) {
  card(x, y, w, h);
  text(label, x + 16, y + 22, kMuted, 1, middle_left);
  text(value, x + w / 2, y + h / 2 + 10, value_color, 2);
}

constexpr int kKpiH = 90, kActGap = 16;
constexpr int kPanelY = kBodyY + kKpiH + kActGap, kPanelH = kBodyY + kContentH - kPanelY;
constexpr int kPanelW = (1240 - kActGap) / 2, kTopX = 20 + kPanelW + kActGap;
constexpr int kTopRows = 8, kTopFirstY = 66;
constexpr int kTopPitch = (kPanelH - kTopFirstY - 16) / (kTopRows - 1);   // the last row ends inside the card

void draw_activity_kpis() {
  const Stats& stats = live_snapshot().decoder_stats;
  const int kpi_y = kBodyY, kpi_h = kKpiH, kpi_gap = kActGap;
  const int kpi_w = (1240 - kpi_gap * 3) / 4;
  char value[24];

  snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(stats.messages_decoded));
  kpi_card(20, kpi_y, kpi_w, kpi_h, "TOTAL MESSAGES", value, TFT_WHITE);

  snprintf(value, sizeof(value), "%u", static_cast<unsigned>(live_snapshot().identity_count));
  kpi_card(20 + (kpi_w + kpi_gap), kpi_y, kpi_w, kpi_h, "ACTIVE IDS", value, TFT_WHITE);

  const uint32_t total_codewords = stats.codewords_total;
  const float valid_pct = total_codewords
                               ? 100.0f * static_cast<float>(stats.codewords_valid) /
                                     static_cast<float>(total_codewords)
                               : 0.0f;
  snprintf(value, sizeof(value), "%.1f%%", static_cast<double>(valid_pct));
  kpi_card(20 + 2 * (kpi_w + kpi_gap), kpi_y, kpi_w, kpi_h, "VALID CODEWORDS", value, kGreen);

  snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(stats.codewords_uncorrectable));
  kpi_card(20 + 3 * (kpi_w + kpi_gap), kpi_y, kpi_w, kpi_h, "UNCORRECTABLE", value, kRed);
  text("TAP TO CLOSE", 20 + 3 * (kpi_w + kpi_gap) + kpi_w - 14, kpi_y + 22, kYellow, 1, middle_right);
}

// Left: message-type distribution.
void draw_activity_types() {
  const Stats& stats = live_snapshot().decoder_stats;
  const int panel_y = kPanelY, panel_h = kPanelH, panel_w = kPanelW;
  char value[24];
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
    ink.fillRect(bar_x0, y - 12, std::max(bar_w, 2), 24, type_colors[i]);
    snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(type_counts[i]));
    text(value, bar_x0 + bar_max_w + 16, y, TFT_WHITE, 1, middle_left);
  }
  if (stats.messages_decoded == 0)
    text("NO MESSAGES YET", 44 + panel_w / 2 - 44, panel_y + panel_h / 2 + 40, kMuted, 1);

}

// Right: top CAPCODEs by hit count (sorted from the bounded identity
// snapshot -- a small, cheap sort of at most kIdentityCapacity entries).
void draw_activity_top() {
  const int panel_y = kPanelY, panel_h = kPanelH, panel_w = kPanelW, right_x = kTopX;
  char value[24];
  card(right_x, panel_y, panel_w, panel_h);
  text("TOP CAPCODES", right_x + 24, panel_y + 24, kCyan, 1, middle_left);
  if (live_snapshot().identity_count == 0) {
    text("NO CAPCODES OBSERVED YET", right_x + panel_w / 2, panel_y + panel_h / 2, kMuted, 1);
    return;
  }
  size_t order[kIdentityCapacity];
  const size_t identity_count = rank_capcodes(order);
  const size_t top_count = std::min<size_t>(identity_count, kTopRows);
  uint32_t top_max = 1;
  for (size_t i = 0; i < top_count; ++i)
    top_max = std::max(top_max, live_snapshot().identities[order[i]].hit_count);
  const int top_bar_x0 = right_x + 200, top_bar_max_w = panel_w - 240;
  for (size_t i = 0; i < top_count; ++i) {
    const IdentitySummary& id = live_snapshot().identities[order[i]];
    const int y = panel_y + kTopFirstY + static_cast<int>(i) * kTopPitch;
    char capcode[16];
    snprintf(capcode, sizeof(capcode), "%lu", static_cast<unsigned long>(id.capcode));
    text(id.alias[0] ? id.alias : capcode, right_x + 24, y, TFT_WHITE, 1, middle_left);
    const int bar_w =
        static_cast<int>(static_cast<uint64_t>(id.hit_count) * top_bar_max_w / top_max);
    ink.fillRect(top_bar_x0, y - 10, std::max(bar_w, 2), 20, kGreen);
    snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(id.hit_count));
    text(value, top_bar_x0 + top_bar_max_w + 16, y, TFT_WHITE, 1, middle_left);
  }
}

void draw_activity_overlay() {
  compose(20, kBodyY, 1240, kKpiH, kBg, [] { draw_activity_kpis(); });
  compose(20, kPanelY, kPanelW, kPanelH, kBg, [] { draw_activity_types(); });
  compose(kTopX, kPanelY, kPanelW, kPanelH, kBg, [] { draw_activity_top(); });
}

constexpr int kCapListX = 20, kCapListW = 580;
constexpr int kCapDetX = 616, kCapDetW = 644;
constexpr int kCapRowsPerPage = 9, kCapRowY0 = 246, kCapRowPitch = 36;
constexpr int kCapFreqBtnX = 420, kCapFreqBtnY = 168, kCapFreqBtnW = 164, kCapFreqBtnH = 34;
constexpr int kCapPrevX = 36, kCapNextX = 464, kCapNavY = 580, kCapNavW = 120, kCapNavH = 40;
constexpr int kCapBtnY1 = 386, kCapBtnY2 = 436, kCapBtnH = 40;
constexpr int kCapAliasX = 636, kCapGroupX = 838, kCapWatchX = 1040, kCapBtnW1 = 190, kCapWatchW = 196;
constexpr int kCapMuteX = 636, kCapViewPagesX = 838, kCapViewPagesW = 398;
#endif

const IdentitySummary* capcode_source(size_t* out_count) {
  if (g_capcode_store && g_capcode_store->count > 0) {
    *out_count = g_capcode_store->count;
    return g_capcode_store->items;
  }
  const auto& snapshot = live_snapshot();
  *out_count = std::min(snapshot.identity_count, kIdentityCapacity);
  return snapshot.identities;
}

uint32_t current_channel_hz(const Snapshot& snapshot) {
  return snapshot.scanning ? snapshot.scan_frequency_hz
         : (snapshot.frequency_hz ? snapshot.frequency_hz : g_settings.frequency_hz);
}

bool capcode_freq_matches(uint32_t a, uint32_t b) {
  if (a == 0 || b == 0) return false;
  const uint32_t d = a > b ? (a - b) : (b - a);
  return d <= 2500u;
}

size_t collect_filtered_capcodes(const Snapshot& snapshot, size_t* out_indices, size_t cap) {
  size_t src_count = 0;
  const IdentitySummary* src = capcode_source(&src_count);
  const uint32_t cur_hz = current_channel_hz(snapshot);
  size_t n = 0;
  for (size_t i = 0; i < src_count && n < cap; ++i) {
    if (g_capcode_this_freq && cur_hz != 0 && src[i].frequency_hz != 0 &&
        !capcode_freq_matches(src[i].frequency_hz, cur_hz)) {
      continue;
    }
    out_indices[n++] = i;
  }
  return n;
}

#if !ORCSDR_COMPACT_UI
void draw_ids_list() {
  const auto& snapshot = live_snapshot();
  if (g_painted) std::fill(std::begin(g_painted->ids), std::end(g_painted->ids), 0u);
  card(kCapListX, kBodyY, kCapListW, kContentH);

  size_t src_count = 0;
  const IdentitySummary* src = capcode_source(&src_count);
  size_t filtered[kCapcodeListCapacity]{};
  const size_t total = collect_filtered_capcodes(snapshot, filtered, kCapcodeListCapacity);
  const size_t pages = std::max<size_t>(1, (total + kCapRowsPerPage - 1) / kCapRowsPerPage);
  if (g_capcode_page >= pages) g_capcode_page = pages - 1;
  if (total > 0 && g_selected_id >= total) g_selected_id = total - 1;

  char hdr[32];
  snprintf(hdr, sizeof(hdr), "CAPCODES (%u)", static_cast<unsigned>(total));
  text(hdr, 40, 185, kCyan, 1, middle_left);

  ink.fillRoundRect(kCapFreqBtnX, kCapFreqBtnY, kCapFreqBtnW, kCapFreqBtnH, 6,
                    g_capcode_this_freq ? 0x0928 : 0x18E3);
  ink.drawRoundRect(kCapFreqBtnX, kCapFreqBtnY, kCapFreqBtnW, kCapFreqBtnH, 6,
                    g_capcode_this_freq ? kCyan : kBorder);
  text(g_capcode_this_freq ? "THIS FREQ" : "ALL FREQS",
       kCapFreqBtnX + kCapFreqBtnW / 2, kCapFreqBtnY + kCapFreqBtnH / 2,
       g_capcode_this_freq ? kCyan : TFT_WHITE, 1);

  if (!total) {
    text(g_capcode_this_freq ? "No capcodes on this frequency" : "No pager IDs received yet",
         kCapListX + kCapListW / 2, 410, kMuted, 1);
  } else {
    text("CAPCODE", 42, 222, kMuted, 1, middle_left);
    text("FREQ", 172, 222, kMuted, 1, middle_left);
    text("ALIAS", 292, 222, kMuted, 1, middle_left);
    text("HITS", 580, 222, kMuted, 1, middle_right);
    const size_t start = g_capcode_page * kCapRowsPerPage;
    for (int r = 0; r < kCapRowsPerPage; ++r) {
      const size_t fi = start + static_cast<size_t>(r);
      if (fi >= total) break;
      const auto& id = src[filtered[fi]];
      const int ry = kCapRowY0 + r * kCapRowPitch;
      const int cy = ry + (kCapRowPitch - 2) / 2;
      if (fi == g_selected_id) {
        ink.fillRoundRect(30, ry, kCapListW - 20, kCapRowPitch - 2, 5, 0x0928);
        ink.drawRoundRect(30, ry, kCapListW - 20, kCapRowPitch - 2, 5, kCyan);
      }
      if (g_painted && r < kListRows) g_painted->ids[r] = id.capcode;
      char value[24];
      snprintf(value, sizeof(value), "%s%lu", id.watched ? "* " : (id.muted ? "M " : ""),
               static_cast<unsigned long>(id.capcode));
      text(value, 40, cy, id.muted ? kMuted : (id.watched ? kYellow : TFT_WHITE), 1, middle_left);
      if (id.frequency_hz > 0) snprintf(value, sizeof(value), "%.4f", id.frequency_hz / 1000000.0);
      else snprintf(value, sizeof(value), "--");
      text(value, 172, cy, kMuted, 1, middle_left);
      preview(id.alias[0] ? id.alias : "Unassigned", 292, cy, 220, id.alias[0] ? kCyan : kMuted);
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(id.hit_count));
      text(value, 580, cy, kGreen, 1, middle_right);
    }
  }

  const bool can_prev = g_capcode_page > 0;
  ink.fillRoundRect(kCapPrevX, kCapNavY, kCapNavW, kCapNavH, 7, can_prev ? 0x0928 : 0x1082);
  ink.drawRoundRect(kCapPrevX, kCapNavY, kCapNavW, kCapNavH, 7, can_prev ? kCyan : kBorder);
  text("< PREV", kCapPrevX + kCapNavW / 2, kCapNavY + kCapNavH / 2, can_prev ? TFT_WHITE : kMuted, 1);

  char pg_lbl[20];
  snprintf(pg_lbl, sizeof(pg_lbl), "%u / %u", static_cast<unsigned>(g_capcode_page + 1),
           static_cast<unsigned>(pages));
  text(pg_lbl, kCapListX + kCapListW / 2, kCapNavY + kCapNavH / 2, kMuted, 1);

  const bool can_next = (g_capcode_page + 1) < pages;
  ink.fillRoundRect(kCapNextX, kCapNavY, kCapNavW, kCapNavH, 7, can_next ? 0x0928 : 0x1082);
  ink.drawRoundRect(kCapNextX, kCapNavY, kCapNavW, kCapNavH, 7, can_next ? kCyan : kBorder);
  text("NEXT >", kCapNextX + kCapNavW / 2, kCapNavY + kCapNavH / 2, can_next ? TFT_WHITE : kMuted, 1);
}

void draw_ids_detail() {
  const auto& snapshot = live_snapshot();
  card(kCapDetX, kBodyY, kCapDetW, kContentH);
  text("CAPCODE DETAILS", kCapDetX + 22, 185, kCyan, 1, middle_left);
  size_t src_count = 0;
  const IdentitySummary* src = capcode_source(&src_count);
  size_t filtered[kCapcodeListCapacity]{};
  const size_t total = collect_filtered_capcodes(snapshot, filtered, kCapcodeListCapacity);
  if (!total) {
    text("Details appear after a decoded message", kCapDetX + kCapDetW / 2, 410, kMuted, 1);
    return;
  }
  g_selected_id = std::min(g_selected_id, total - 1);
  const auto& id = src[filtered[g_selected_id]];
  preview(id.alias[0] ? id.alias : "Unassigned pager", kCapDetX + 22, 228, 600, kCyan, 2);

  char value[80];
  if (id.frequency_hz > 0) {
    snprintf(value, sizeof(value), "CAPCODE %lu   |   %.4f MHz",
             static_cast<unsigned long>(id.capcode), id.frequency_hz / 1000000.0);
  } else {
    snprintf(value, sizeof(value), "CAPCODE %lu   |   Freq --",
             static_cast<unsigned long>(id.capcode));
  }
  text(value, kCapDetX + 22, 268, TFT_WHITE, 1, middle_left);

  snprintf(value, sizeof(value), "GROUP: %s   |   HITS: %lu",
           id.group[0] ? id.group : "Unassigned", static_cast<unsigned long>(id.hit_count));
  text(value, kCapDetX + 22, 302, kMuted, 1, middle_left);

  if (id.last_seen_ms > 0) {
    snprintf(value, sizeof(value), "LAST SEEN: %lu s ago   |   %s",
             static_cast<unsigned long>((millis() - static_cast<uint32_t>(id.last_seen_ms)) / 1000),
             id.muted ? "MUTED" : (id.watched ? "WATCHED" : "NORMAL"));
  } else {
    snprintf(value, sizeof(value), "SAVED ON SD   |   %s",
             id.muted ? "MUTED" : (id.watched ? "WATCHED" : "NORMAL"));
  }
  text(value, kCapDetX + 22, 336, id.muted ? kRed : (id.watched ? kYellow : kGreen), 1, middle_left);

  ink.fillRoundRect(kCapAliasX, kCapBtnY1, kCapBtnW1, kCapBtnH, 7, 0x0928);
  ink.drawRoundRect(kCapAliasX, kCapBtnY1, kCapBtnW1, kCapBtnH, 7, kCyan);
  text("ALIAS", kCapAliasX + kCapBtnW1 / 2, kCapBtnY1 + kCapBtnH / 2, TFT_WHITE, 1);

  ink.fillRoundRect(kCapGroupX, kCapBtnY1, kCapBtnW1, kCapBtnH, 7, 0x0928);
  ink.drawRoundRect(kCapGroupX, kCapBtnY1, kCapBtnW1, kCapBtnH, 7, kCyan);
  text("GROUP", kCapGroupX + kCapBtnW1 / 2, kCapBtnY1 + kCapBtnH / 2, TFT_WHITE, 1);

  ink.fillRoundRect(kCapWatchX, kCapBtnY1, kCapWatchW, kCapBtnH, 7, id.watched ? 0x0320 : 0x18E3);
  ink.drawRoundRect(kCapWatchX, kCapBtnY1, kCapWatchW, kCapBtnH, 7, id.watched ? kGreen : kBorder);
  text(id.watched ? "WATCHING" : "WATCH", kCapWatchX + kCapWatchW / 2, kCapBtnY1 + kCapBtnH / 2,
       id.watched ? kYellow : TFT_WHITE, 1);

  ink.fillRoundRect(kCapMuteX, kCapBtnY2, kCapBtnW1, kCapBtnH, 7, id.muted ? 0x4000 : 0x18E3);
  ink.drawRoundRect(kCapMuteX, kCapBtnY2, kCapBtnW1, kCapBtnH, 7, id.muted ? kRed : kBorder);
  text(id.muted ? "MUTED" : "MUTE", kCapMuteX + kCapBtnW1 / 2, kCapBtnY2 + kCapBtnH / 2,
       id.muted ? kRed : TFT_WHITE, 1);

  ink.fillRoundRect(kCapViewPagesX, kCapBtnY2, kCapViewPagesW, kCapBtnH, 7, 0x0928);
  ink.drawRoundRect(kCapViewPagesX, kCapBtnY2, kCapViewPagesW, kCapBtnH, 7, kCyan);
  text("VIEW PAGES FOR THIS CAPCODE", kCapViewPagesX + kCapViewPagesW / 2,
       kCapBtnY2 + kCapBtnH / 2, kCyan, 1);

  text("LATEST MESSAGE IN SESSION", kCapDetX + 22, 506, kCyan, 1, middle_left);
  for (size_t i = 0; i < snapshot.message_count; ++i) {
    if (snapshot.messages[i].capcode == id.capcode) {
      preview(snapshot.messages[i].text, kCapDetX + 22, 544, 596);
      return;
    }
  }
  text("No message retained in recent history", kCapDetX + 22, 544, kMuted, 1, middle_left);
}

void draw_ids() {
  draw_ids_list();
  draw_ids_detail();
}

constexpr int kPagesCapFilterX = 206, kPagesCapFilterY = 168, kPagesCapFilterW = 160, kPagesCapFilterH = 34;
constexpr int kPagesAutoLogX = 374, kPagesAutoLogY = 168, kPagesAutoLogW = 118, kPagesAutoLogH = 34;
constexpr int kPagesRowsPerPage = 9;
constexpr int kPagesRowY0 = 246;
constexpr int kPagesRowPitch = 36;
constexpr int kPagesSaveX = 500, kPagesSaveY = 168, kPagesSaveW = 124, kPagesSaveH = 34;
constexpr int kPagesClearX = 634, kPagesClearY = 168, kPagesClearW = 112, kPagesClearH = 34;
constexpr int kPagesPrevX = 36, kPagesNextX = 614, kPagesNavY = 578, kPagesNavW = 130, kPagesNavH = 42;
constexpr int kPagesFilterY = 208, kPagesFilterH = 30, kPagesFilterCount = 6;
constexpr int kPagesFilterX0 = 34, kPagesFilterW = 112, kPagesFilterGap = 8;
#endif

const DisplayMessage* pages_source(size_t* out_count, uint32_t* out_rev) {
  if (g_page_history && g_page_history->count > 0) {
    *out_count = g_page_history->count;
    *out_rev = g_page_history->revision;
    return g_page_history->items;
  }
  const auto& snap = live_snapshot();
  *out_count = std::min(snap.message_count, kRecentMessageCapacity);
  *out_rev = snap.revision;
  return snap.messages;
}

bool page_matches_filter(const DisplayMessage& m, uint8_t filter) {
  switch (filter) {
    case 1: return !pager_app::is_security_flagged(m.app.security) && m.text_length > 0;
    case 2: return pager_app::is_security_flagged(m.app.security);
    case 3: return m.is_flex;
    case 4: return !m.is_flex && !m.is_ermes;
    case 5: return m.type == MessageType::numeric;
    default: return true;
  }
}

size_t collect_filtered_pages(size_t* out_indices, size_t max_out) {
  size_t src_count = 0;
  uint32_t rev = 0;
  const DisplayMessage* src = pages_source(&src_count, &rev);
  size_t n = 0;
  for (size_t i = 0; i < src_count && n < max_out; ++i) {
    if (g_pages_capcode_filter != 0 && src[i].capcode != g_pages_capcode_filter) continue;
    if (page_matches_filter(src[i], g_pages_filter)) out_indices[n++] = i;
  }
  return n;
}

uint32_t page_select_key(const DisplayMessage& m) {
  uint32_t h = page_id(m);
  h = mix(h, m.frequency_hz);
  h = mix(h, m.text_length);
  for (size_t i = 0; i < m.text_length && i < 16; ++i)
    h = (h ^ static_cast<uint8_t>(m.text[i])) * 16777619u;
  return h ? h : 1u;
}

void sync_pinned_page_selection(const DisplayMessage* src, const size_t* filtered, size_t total) {
  if (total == 0) {
    g_pages_selected = 0;
    g_pages_page = 0;
    g_pages_pinned_id = 0;
    return;
  }
  if (g_pages_pinned_id != 0) {
    for (size_t i = 0; i < total; ++i) {
      if (page_select_key(src[filtered[i]]) == g_pages_pinned_id) {
        g_pages_selected = i;
        g_pages_page = i / kPagesRowsPerPage;
        return;
      }
    }
    g_pages_pinned_id = 0;
  }
  if (g_pages_selected >= total) g_pages_selected = total - 1;
}

uint32_t selected_page_frequency_hz() {
  if (g_view != View::pages) return 0;
  size_t src_count = 0;
  uint32_t rev = 0;
  const DisplayMessage* src = pages_source(&src_count, &rev);
  size_t filtered[kPageHistoryCapacity]{};
  const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
  if (total == 0) return 0;
  sync_pinned_page_selection(src, filtered, total);
  const size_t sel = std::min(g_pages_selected, total - 1);
  return src[filtered[sel]].frequency_hz;
}

const char* channel_label_for_freq(uint32_t hz) {
  if (hz == 0 || !g_channel_store) return nullptr;
  for (size_t i = 0; i < g_channel_store->count; ++i) {
    const auto& row = g_channel_store->rows[i];
    const uint32_t d = (row.freq_hz > hz) ? (row.freq_hz - hz) : (hz - row.freq_hz);
    if (d <= 2500u && row.label[0] != '\0') return row.label;
  }
  return nullptr;
}

void resolve_receiver_row_display(const Snapshot& snapshot, uint32_t* out_hz,
                                  const char** out_label, bool* out_from_page) {
  const uint32_t live_hz = snapshot.scanning ? snapshot.scan_frequency_hz
                           : snapshot.frequency_hz ? snapshot.frequency_hz : g_settings.frequency_hz;
  const uint32_t page_hz = selected_page_frequency_hz();
  if (page_hz != 0) {
    *out_hz = page_hz;
    *out_from_page = true;
    const char* ch_lbl = channel_label_for_freq(page_hz);
    if (ch_lbl) *out_label = ch_lbl;
    else if (page_hz == live_hz && snapshot.db_match[0]) *out_label = snapshot.db_match;
    else *out_label = nullptr;
    return;
  }
  *out_hz = live_hz;
  *out_from_page = false;
  *out_label = (!snapshot.scanning && snapshot.db_match[0]) ? snapshot.db_match : nullptr;
}

static constexpr const char* kPageFilterLabels[kPagesFilterCount] = {"ALL", "PLAIN", "OPAQ", "FLEX", "POC", "NUM"};

#if !ORCSDR_COMPACT_UI
void draw_pages_list() {
  size_t src_count = 0;
  uint32_t rev = 0;
  const DisplayMessage* src = pages_source(&src_count, &rev);
  size_t filtered[kPageHistoryCapacity]{};
  const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
  sync_pinned_page_selection(src, filtered, total);
  const size_t page_count = std::max<size_t>(1, (total + kPagesRowsPerPage - 1) / kPagesRowsPerPage);
  if (g_pages_page >= page_count) g_pages_page = page_count - 1;

  compose(20, kBodyY, 740, kContentH, kBg, [&] {
    card(20, kBodyY, 740, kContentH);
    char hdr[40];
    snprintf(hdr, sizeof(hdr), "ALL PAGES (%u)", static_cast<unsigned>(total));
    text(hdr, 40, 184, kCyan, 1, middle_left);

    if (g_pages_capcode_filter != 0) {
      ink.fillRoundRect(kPagesCapFilterX, kPagesCapFilterY, kPagesCapFilterW, kPagesCapFilterH, 6, 0x0928);
      ink.drawRoundRect(kPagesCapFilterX, kPagesCapFilterY, kPagesCapFilterW, kPagesCapFilterH, 6, kCyan);
      char cflbl[32];
      snprintf(cflbl, sizeof(cflbl), "ID %lu [X]", static_cast<unsigned long>(g_pages_capcode_filter));
      text(cflbl, kPagesCapFilterX + kPagesCapFilterW / 2, kPagesCapFilterY + kPagesCapFilterH / 2, kCyan, 1);
    }

    const bool auto_on = live_snapshot().autolog_enabled;
    ink.fillRoundRect(kPagesAutoLogX, kPagesAutoLogY, kPagesAutoLogW, kPagesAutoLogH, 6,
                      auto_on ? 0x0320 : 0x1082);
    ink.drawRoundRect(kPagesAutoLogX, kPagesAutoLogY, kPagesAutoLogW, kPagesAutoLogH, 6,
                      auto_on ? kGreen : kBorder);
    text(auto_on ? "AUTO: ON" : "AUTO: OFF",
         kPagesAutoLogX + kPagesAutoLogW / 2, kPagesAutoLogY + kPagesAutoLogH / 2,
         auto_on ? kGreen : kMuted, 1);

    const bool has_pages = (src_count > 0);
    ink.fillRoundRect(kPagesSaveX, kPagesSaveY, kPagesSaveW, kPagesSaveH, 6,
                      has_pages ? 0x0928 : 0x1082);
    ink.drawRoundRect(kPagesSaveX, kPagesSaveY, kPagesSaveW, kPagesSaveH, 6,
                      has_pages ? kCyan : kBorder);
    text("SAVE SD", kPagesSaveX + kPagesSaveW / 2, kPagesSaveY + kPagesSaveH / 2,
         has_pages ? TFT_WHITE : kMuted, 1);

    const bool clear_confirm = has_pages && g_clear_confirm_until_ms != 0 &&
                               static_cast<int32_t>(g_clear_confirm_until_ms - millis()) > 0;
    ink.fillRoundRect(kPagesClearX, kPagesClearY, kPagesClearW, kPagesClearH, 6,
                      clear_confirm ? 0x4000 : (has_pages ? 0x18E3 : 0x1082));
    ink.drawRoundRect(kPagesClearX, kPagesClearY, kPagesClearW, kPagesClearH, 6,
                      clear_confirm ? kRed : (has_pages ? kYellow : kBorder));
    text(clear_confirm ? "CONFIRM?" : "CLEAR",
         kPagesClearX + kPagesClearW / 2, kPagesClearY + kPagesClearH / 2,
         clear_confirm ? kYellow : (has_pages ? TFT_WHITE : kMuted), 1);

    for (int f = 0; f < kPagesFilterCount; ++f) {
      const int fx = kPagesFilterX0 + f * (kPagesFilterW + kPagesFilterGap);
      const bool sel = (g_pages_filter == static_cast<uint8_t>(f));
      ink.fillRoundRect(fx, kPagesFilterY, kPagesFilterW, kPagesFilterH, 6, sel ? 0x0928 : 0x1082);
      ink.drawRoundRect(fx, kPagesFilterY, kPagesFilterW, kPagesFilterH, 6, sel ? kCyan : kBorder);
      text(kPageFilterLabels[f], fx + kPagesFilterW / 2, kPagesFilterY + kPagesFilterH / 2,
           sel ? kCyan : TFT_LIGHTGREY, 1);
    }

    if (total == 0) {
      text("No matching pages yet", 390, 410, kMuted, 1);
    } else {
      const size_t start = g_pages_page * kPagesRowsPerPage;
      for (int r = 0; r < kPagesRowsPerPage; ++r) {
        const size_t fi = start + static_cast<size_t>(r);
        if (fi >= total) break;
        const DisplayMessage& m = src[filtered[fi]];
        const int ry = kPagesRowY0 + r * kPagesRowPitch;
        if (fi == g_pages_selected) {
          ink.fillRoundRect(30, ry, 720, kPagesRowPitch - 2, 5, 0x0928);
          ink.drawRoundRect(30, ry, 720, kPagesRowPitch - 2, 5, kCyan);
        }
        const int cy = ry + (kPagesRowPitch - 2) / 2;
        ink.fillRoundRect(38, ry + 5, 52, kPagesRowPitch - 12, 4, m.is_flex ? 0x0320 : 0x0928);
        text(m.is_ermes ? "ERMES" : m.is_flex ? "FLEX" : "POC", 64, cy, m.is_ermes ? kYellow : m.is_flex ? kGreen : kCyan, 1);

        char code[16];
        snprintf(code, sizeof(code), "%lu", static_cast<unsigned long>(m.capcode));
        text(code, 98, cy, TFT_WHITE, 1, middle_left);

        uint16_t qcol = kGreen;
        (void)message_quality(m, &qcol);
        ink.fillCircle(206, cy, 4, qcol);

        char weather_label[96], weather_temps[32];
        if (weather_row_summary(m, weather_label, sizeof(weather_label), weather_temps, sizeof(weather_temps))) {
          constexpr int kTempsW = 170;   // room for "HI -99  LO -99 F"
          preview(weather_label, 220, cy, 515 - kTempsW - 10, kCyan);
          text(weather_temps, 220 + 515, cy, kCyan, 1, middle_right);
        } else {
          preview(m.text_length ? m.text : "(no text)", 220, cy, 515);
        }
      }
    }

    const bool can_prev = g_pages_page > 0;
    ink.fillRoundRect(kPagesPrevX, kPagesNavY, kPagesNavW, kPagesNavH, 8, can_prev ? 0x0928 : 0x1082);
    ink.drawRoundRect(kPagesPrevX, kPagesNavY, kPagesNavW, kPagesNavH, 8, can_prev ? kCyan : kBorder);
    text("< PREV", kPagesPrevX + kPagesNavW / 2, kPagesNavY + kPagesNavH / 2,
         can_prev ? TFT_WHITE : kMuted, 1);

    char pg_lbl[24];
    snprintf(pg_lbl, sizeof(pg_lbl), "PAGE %u / %u", static_cast<unsigned>(g_pages_page + 1),
             static_cast<unsigned>(page_count));
    text(pg_lbl, 390, kPagesNavY + kPagesNavH / 2, TFT_WHITE, 2);

    const bool can_next = (g_pages_page + 1) < page_count;
    ink.fillRoundRect(kPagesNextX, kPagesNavY, kPagesNavW, kPagesNavH, 8, can_next ? 0x0928 : 0x1082);
    ink.drawRoundRect(kPagesNextX, kPagesNavY, kPagesNavW, kPagesNavH, 8, can_next ? kCyan : kBorder);
    text("NEXT >", kPagesNextX + kPagesNavW / 2, kPagesNavY + kPagesNavH / 2,
         can_next ? TFT_WHITE : kMuted, 1);
  });
}

void draw_pages_detail() {
  size_t src_count = 0;
  uint32_t rev = 0;
  const DisplayMessage* src = pages_source(&src_count, &rev);
  size_t filtered[kPageHistoryCapacity]{};
  const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
  sync_pinned_page_selection(src, filtered, total);

  compose(776, kBodyY, 484, kContentH, kBg, [&] {
    card(776, kBodyY, 484, kContentH);
    text("PAGE DETAILS", 798, 184, kCyan, 1, middle_left);
    const auto& snap = live_snapshot();
    if (snap.save_status[0]) {
      const bool warn = (std::strncmp(snap.save_status, "No ", 3) == 0 ||
                         std::strncmp(snap.save_status, "Save failed", 11) == 0);
      text(snap.save_status, 1246, 184, warn ? kYellow : kGreen, 1, middle_right);
    } else if (total > 0) {
      text("TAP TO EXPAND", 1246, 184, kMuted, 1, middle_right);
    }
    if (total == 0) {
      text("Select a page to inspect", 1018, 410, kMuted, 1);
      return;
    }
    const DisplayMessage& m = src[filtered[g_pages_selected]];
    char value[64];
    snprintf(value, sizeof(value), "CAPCODE %lu", static_cast<unsigned long>(m.capcode));
    text(value, 800, 232, TFT_WHITE, 1, middle_left);
    if (m.frequency_hz > 0) {
      char fbuf[24];
      snprintf(fbuf, sizeof(fbuf), "%.4f MHz", m.frequency_hz / 1000000.0);
      text(fbuf, 1246, 232, kCyan, 1, middle_right);
    }

    snprintf(value, sizeof(value), "%s %u bps / %s / F%u",
             orcsdr::pocsag::protocol_name(m.is_flex, m.is_ermes), m.baud, message_type_label(m), m.function);
    text(value, 800, 268, kMuted, 1, middle_left);

    uint16_t quality_color = kGreen;
    const char* quality = message_quality(m, &quality_color);
    snprintf(value, sizeof(value), "%s / fixed %u / bad %u", quality, m.corrected_bits, m.uncorrectable_words);
    text(value, 800, 304, quality_color, 1, middle_left);
    char security[96];
    uint16_t security_color = kMuted;
    security_line(m, security, sizeof(security), &security_color);
    if (security[0]) text(security, 800, 328, security_color, 1, middle_left);

    draw_inspector_controls(effective_view(m), kDetTabX0, kDetTabY, kDetTabW, kDetTabGap, kDetTabH,
                            kDetPrevX, kDetProfLblX, kDetProfLblW,
                            kDetNextX, kDetRstX, kDetRstW,
                            kDetProfY, kDetProfH);

    if (ensure_inspector()) {
      char notice[80]{};
      uint16_t notice_col = kMuted;
      build_inspector_body(m, g_inspector->lcd_text, sizeof(g_inspector->lcd_text),
                           notice, sizeof(notice), &notice_col);
      if (notice[0]) {
        text(notice, 800, 412, notice_col, 1, middle_left);
      }
      if (effective_view(m) == InspectView::app && draw_forecast_card(m, 790, 428, 456, 196)) return;
      set_text_font(ink, 1, g_inspector->lcd_text);
      char lines[9][kWrapLineCap];
      // Wrap to the number of lines that are drawn, so the truncation marker lands on the last visible line.
      const int max_lines = notice[0] ? 8 : 9;
      const size_t line_count = g_inspector->lcd_text[0]
                                    ? wrap_text(g_inspector->lcd_text, 444, static_cast<size_t>(max_lines), lines, true)
                                    : 0;
      const int y0 = notice[0] ? 436 : 422;
      for (size_t i = 0; i < line_count && i < static_cast<size_t>(max_lines); ++i)
        text(lines[i], 800, y0 + static_cast<int>(i) * 24, TFT_WHITE, 1, middle_left);
    }
  });
}

void draw_pages() {
  draw_pages_list();
  draw_pages_detail();
}
#endif

// The inputs of each card of the IDs, Activity and Session tabs: a card is repainted only when its own change.
struct CardKeys {
  uint32_t first = 0, second = 0, third = 0;
};
CardKeys g_card_keys;

uint32_t mix_text(uint32_t h, const char* s) {
  while (*s) h = mix(h, static_cast<uint8_t>(*s++));
  return h;
}

uint32_t mix_identity(uint32_t h, const IdentitySummary& id) {
  return mix_text(mix(mix(h, id.capcode), id.hit_count), id.alias);
}

CardKeys compute_card_keys() {
  const Snapshot& snapshot = live_snapshot();
  const Stats& stats = snapshot.decoder_stats;
  CardKeys k;
  if (g_view == View::capcodes) {
    size_t src_count = 0;
    const IdentitySummary* src = capcode_source(&src_count);
    size_t filtered[kCapcodeListCapacity]{};
    const size_t total = collect_filtered_capcodes(snapshot, filtered, kCapcodeListCapacity);
    const size_t selected = total ? std::min(g_selected_id, total - 1) : 0;
    k.first = mix(mix(mix(2166136261u, static_cast<uint32_t>(total)),
                      static_cast<uint32_t>((g_capcode_page << 12) | selected)),
                  g_capcode_this_freq ? (current_channel_hz(snapshot) | 1u) : 0u);
    const size_t start = g_capcode_page * kCapRowsPerPage;
    for (size_t r = 0; r < kCapRowsPerPage && start + r < total; ++r) {
      const auto& id = src[filtered[start + r]];
      k.first = mix(mix_identity(k.first, id), (id.watched ? 1u : 0u) | (id.muted ? 2u : 0u));
    }
    k.second = mix(2166136261u, static_cast<uint32_t>(total));
    if (total) {
      const IdentitySummary& id = src[filtered[selected]];
      k.second = mix_text(mix_identity(k.second, id), id.group);
      k.second = mix(k.second, (id.watched ? 1u : 0u) | (id.muted ? 2u : 0u));
      if (id.last_seen_ms > 0) k.second = mix(k.second, (millis() - static_cast<uint32_t>(id.last_seen_ms)) / 1000);
      for (size_t i = 0; i < snapshot.message_count; ++i)
        if (snapshot.messages[i].capcode == id.capcode) {
          k.second = mix(k.second, page_id(snapshot.messages[i]));
          break;
        }
    }
  } else if (g_view == View::signal && g_popup == PopupMode::activity_stats) {
    const uint32_t permille = stats.codewords_total
                                  ? static_cast<uint32_t>(1000.0f * stats.codewords_valid / stats.codewords_total + 0.5f) : 0;
    k.first = mix(mix(mix(mix(2166136261u, stats.messages_decoded), static_cast<uint32_t>(snapshot.identity_count)), permille),
                  stats.codewords_uncorrectable);
    k.second = mix(mix(mix(mix(2166136261u, stats.messages_alpha), stats.messages_numeric), stats.messages_tone_only),
                   stats.messages_decoded ? 1u : 0u);
    k.third = mix(2166136261u, static_cast<uint32_t>(snapshot.identity_count));
    for (size_t i = 0; i < std::min(snapshot.identity_count, kIdentityCapacity); ++i)
      k.third = mix_identity(k.third, snapshot.identities[i]);
  } else if (g_view == View::pages) {
    size_t src_count = 0;
    uint32_t rev = 0;
    const DisplayMessage* src = pages_source(&src_count, &rev);
    size_t filtered[kPageHistoryCapacity]{};
    const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
    sync_pinned_page_selection(src, filtered, total);
    const size_t sel = total ? std::min(g_pages_selected, total - 1) : 0;
    const bool clear_confirm = src_count > 0 && g_clear_confirm_until_ms != 0 &&
                               static_cast<int32_t>(g_clear_confirm_until_ms - millis()) > 0;
    k.first = mix(mix(mix(2166136261u, static_cast<uint32_t>(total)),
                      static_cast<uint32_t>(g_pages_filter) | (clear_confirm ? 0x100u : 0u) |
                          (snapshot.autolog_enabled ? 0x200u : 0u)),
                  static_cast<uint32_t>((g_pages_page << 12) | sel));
    k.first = mix(k.first, g_pages_capcode_filter);
    const size_t start = g_pages_page * kPagesRowsPerPage;
    for (size_t r = 0; r < kPagesRowsPerPage && start + r < total; ++r)
      k.first = mix(k.first, page_id(src[filtered[start + r]]));
    k.second = total ? mix(message_key(src[filtered[sel]]), page_id(src[filtered[sel]])) : 1u;
    k.second = mix(mix(k.second, static_cast<uint32_t>(total ? effective_view(src[filtered[sel]]) : g_inspect_view)),
                   static_cast<uint32_t>(g_inspect_profile));
    k.second = mix_text(k.second, snapshot.save_status);
  }
  return k;
}

#if !ORCSDR_COMPACT_UI
// Repaints, off screen, the cards whose inputs changed. Each draw function stays inside its own card.
void update_cards() {
  const CardKeys now = compute_card_keys();
  const bool first = now.first != g_card_keys.first, second = now.second != g_card_keys.second;
  if (g_view == View::capcodes) {
    if (first) compose(kCapListX, kBodyY, kCapListW, kContentH, kBg, [] { draw_ids_list(); });
    if (second) compose(kCapDetX, kBodyY, kCapDetW, kContentH, kBg, [] { draw_ids_detail(); });
  } else if (g_view == View::signal && g_popup == PopupMode::activity_stats) {
    if (first) compose(20, kBodyY, 1240, kKpiH, kBg, [] { draw_activity_kpis(); });
    if (second) compose(20, kPanelY, kPanelW, kPanelH, kBg, [] { draw_activity_types(); });
    if (now.third != g_card_keys.third) compose(kTopX, kPanelY, kPanelW, kPanelH, kBg, [] { draw_activity_top(); });
  } else if (g_view == View::pages) {
    if (first) draw_pages_list();
    if (second && g_popup != PopupMode::message_detail) draw_pages_detail();
  }
  g_card_keys = now;
}
#endif

// ---- CHANNELS & WATCHLIST sub-view --------------------------------------------------------------------------------
#if !ORCSDR_COMPACT_UI
constexpr int kChanX = 20, kChanW = 1240;
constexpr int kChanBarY = kBodyY, kChanBarH = 44;
constexpr int kScopeBarY = kBodyY + 48, kScopeBarH = 34;
constexpr int kScopeCount = 7;
constexpr int kScopeBtnW = 170, kScopeBtnGap = 8;
constexpr int kChanFilterBarY = kBodyY + 86, kChanFilterBarH = 34;
constexpr int kFiltAllX = 28, kFiltAllW = 78;
constexpr int kFiltVerX = 112, kFiltVerW = 148;
constexpr int kFiltActX = 266, kFiltActW = 104;
constexpr int kFiltHidX = 376, kFiltHidW = 132;
constexpr int kPagingOnlyBtnX = 524, kPagingOnlyBtnW = 196;
constexpr int kSortBtnX = 732, kSortBtnW = 228;
constexpr int kChanColHdrY = kBodyY + 123, kChanColHdrH = 19;
constexpr int kChanRowY0 = kBodyY + 144, kChanRowH = 47, kChanRowsPerPage = 7;
constexpr int kChanScanBtnX = 500, kChanScanBtnW = 126;
constexpr int kChanBurstBtnX = 634, kChanBurstBtnW = 136;
constexpr int kChanDwellBtnX = 778, kChanDwellBtnW = 128;
constexpr int kSaveBtnX = 914, kSaveBtnY = kChanBarY + 4, kSaveBtnW = 116, kSaveBtnH = 36;
constexpr int kPrevBtnX = 1038, kNextBtnX = 1142, kPageBtnW = 96;
constexpr int kStarHitW = 54;

// Channel Detail Popup (860 * 388 = 333,680 px <= kLargestCardPixels)
constexpr int kChPopX = 210, kChPopY = 196, kChPopW = 860, kChPopH = 388;
constexpr int kChPopBtnW = 264, kChPopBtnH = 48;
constexpr int kChPopBtnX0 = 230, kChPopBtnX1 = 508, kChPopBtnX2 = 786;
constexpr int kChPopBtnY1 = 418, kChPopBtnY2 = 478;
#endif

struct ChanKeys {
  uint32_t bar = 0;
  uint32_t scope = 0;
  uint32_t filter = 0;
  uint32_t popup = 0;
  uint32_t rows[kChanRowsPerPage]{};
  bool valid = false;
};
ChanKeys g_chan_keys;

uint8_t effective_badge(const ChannelRow& row) {
  return (row.badge == 0 && row.tier > 0) ? (row.tier >= 2 ? 2 : 1) : row.badge;
}

bool chan_freq_close(uint32_t a, uint32_t b) {
  const uint32_t d = a > b ? (a - b) : (b - a);
  return d <= 2500u;
}

int find_channel_row_index(uint32_t freq_hz) {
  if (!g_channel_store || freq_hz == 0) return -1;
  for (size_t i = 0; i < g_channel_store->count; ++i) {
    if (chan_freq_close(g_channel_store->rows[i].freq_hz, freq_hz)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

const char* channel_sort_label(ChannelSort s) {
  switch (s) {
    case ChannelSort::freq: return "SORT: FREQ";
    case ChannelSort::rf: return "SORT: RF%";
    case ChannelSort::label: return "SORT: LABEL";
    default: return "SORT: VERIFIED";
  }
}

const char* channel_svc_desc(const char* svc) {
  if (!svc || !svc[0]) return "Preset / User";
  if (std::strcmp(svc, "PW") == 0) return "Pub Safety Paging";
  if (std::strcmp(svc, "GS") == 0 || std::strcmp(svc, "GC") == 0) return "929 MHz Paging";
  if (std::strcmp(svc, "CP") == 0 || std::strcmp(svc, "CZ") == 0) return "Dedicated Paging";
  if (std::strcmp(svc, "IK") == 0) return "Commercial Paging";
  if (std::strcmp(svc, "CD") == 0) return "Part 22 Paging/Radio";
  if (std::strcmp(svc, "IG") == 0) return "Business On-Site";
  return svc;
}

int ci_strcmp(const char* a, const char* b) {
  while (*a && *b) {
    char ca = *a++, cb = *b++;
    if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + ('a' - 'A'));
    if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + ('a' - 'A'));
    if (ca != cb) return static_cast<unsigned char>(ca) - static_cast<unsigned char>(cb);
  }
  return static_cast<unsigned char>(*a) - static_cast<unsigned char>(*b);
}

size_t collect_visible_channels(size_t* out_indices, size_t cap,
                                size_t* out_verified_cnt = nullptr,
                                size_t* out_hidden_cnt = nullptr) {
  size_t ver_cnt = 0, hid_cnt = 0, n = 0;
  if (g_channel_store) {
    for (size_t i = 0; i < g_channel_store->count; ++i) {
      const ChannelRow& r = g_channel_store->rows[i];
      if (r.hidden) {
        ++hid_cnt;
        if (g_chan_filter == ChannelFilter::hidden && n < cap) out_indices[n++] = i;
        continue;
      }
      const uint8_t eb = effective_badge(r);
      if (eb >= 2) ++ver_cnt;
      if (g_chan_filter == ChannelFilter::hidden) continue;
      if (g_chan_filter == ChannelFilter::verified && eb < 2) continue;
      if (g_chan_filter == ChannelFilter::active && eb < 1) continue;
      if (n < cap) out_indices[n++] = i;
    }
    auto before = [&](size_t ia, size_t ib) -> bool {
      const ChannelRow& a = g_channel_store->rows[ia];
      const ChannelRow& b = g_channel_store->rows[ib];
      if (g_chan_sort == ChannelSort::freq) {
        return a.freq_hz < b.freq_hz;
      }
      if (g_chan_sort == ChannelSort::rf) {
        if (a.peak_ratio_pct != b.peak_ratio_pct) return a.peak_ratio_pct > b.peak_ratio_pct;
        if (a.peak_dbfs_x10 != b.peak_dbfs_x10) return a.peak_dbfs_x10 > b.peak_dbfs_x10;
        const uint8_t ba = effective_badge(a), bb = effective_badge(b);
        if (ba != bb) return ba > bb;
        return a.freq_hz < b.freq_hz;
      }
      if (g_chan_sort == ChannelSort::label) {
        const char* la = a.label[0] ? a.label : a.callsign;
        const char* lb = b.label[0] ? b.label : b.callsign;
        const int cmp = ci_strcmp(la, lb);
        if (cmp != 0) return cmp < 0;
        return a.freq_hz < b.freq_hz;
      }
      // ChannelSort::verified (default)
      const uint8_t ba = effective_badge(a), bb = effective_badge(b);
      if (ba != bb) return ba > bb;
      if (a.messages != b.messages) return a.messages > b.messages;
      if (a.valid != b.valid) return a.valid > b.valid;
      if (a.peak_ratio_pct != b.peak_ratio_pct) return a.peak_ratio_pct > b.peak_ratio_pct;
      return a.freq_hz < b.freq_hz;
    };
    for (size_t i = 1; i < n; ++i) {
      const size_t key = out_indices[i];
      size_t j = i;
      while (j > 0 && before(key, out_indices[j - 1])) {
        out_indices[j] = out_indices[j - 1];
        --j;
      }
      out_indices[j] = key;
    }
  }
  if (out_verified_cnt) *out_verified_cnt = ver_cnt;
  if (out_hidden_cnt) *out_hidden_cnt = hid_cnt;
  return n;
}

const char* chan_badge_text(uint8_t badge) {
  switch (badge) {
    case 4: return "MIXED";
    case 3: return "OPAQUE";
    case 2: return "PLAIN";
    case 1: return "RF ONLY";
    default: return "QUIET";
  }
}

uint16_t chan_badge_color(uint8_t badge) {
  switch (badge) {
    case 4: return kYellow;
    case 3: return kPurple;
    case 2: return kGreen;
    case 1: return kCyan;
    default: return kMuted;
  }
}

const char* dwell_label_text(uint8_t preset) {
  switch (preset) {
    case 1: return "PAT 30s";
    case 2: return "DEEP 5m";
    case 3: return "EXT 30m";
    default: return "FAST 6s";
  }
}

uint32_t mix_str(uint32_t h, const char* s, size_t max_len) {
  if (!s) return h;
  for (size_t i = 0; s[i] && i < max_len; ++i) h = mix(h, static_cast<uint8_t>(s[i]));
  return h;
}

uint32_t mix_chan_row(uint32_t rh, const ChannelRow& row, uint32_t active_hz) {
  rh = mix(rh, row.freq_hz);
  rh = mix(rh, static_cast<uint32_t>(row.badge) | (static_cast<uint32_t>(row.protocol_mask) << 8) |
                   (row.custom_label ? 0x10000u : 0u) | (row.hidden ? 0x20000u : 0u));
  rh = mix(rh, row.passes);
  rh = mix(rh, row.valid);
  rh = mix(rh, row.messages);
  rh = mix(rh, row.plain_messages);
  rh = mix(rh, row.encrypted_messages);
  rh = mix(rh, row.peak_ratio_pct);
  rh = mix(rh, row.in_watchlist ? 1u : 0u);
  rh = mix(rh, static_cast<uint32_t>(static_cast<int32_t>(row.peak_dbfs_x10)));
  rh = mix(rh, row.freq_hz == active_hz ? 1u : 0u);
  rh = mix_str(rh, row.callsign, sizeof(row.callsign));
  rh = mix_str(rh, row.label, sizeof(row.label));
  rh = mix_str(rh, row.service_code, sizeof(row.service_code));
  rh = mix_str(rh, row.notes, sizeof(row.notes));
  return rh;
}

ChanKeys compute_chan_keys(const Snapshot& snapshot) {
  ChanKeys k;
  size_t visible[kChannelListCapacity]{};
  size_t ver_cnt = 0, hid_cnt = 0;
  const size_t total = collect_visible_channels(visible, kChannelListCapacity, &ver_cnt, &hid_cnt);

  uint32_t h = 2166136261u;
  h = mix(h, static_cast<uint32_t>(total));
  h = mix(h, static_cast<uint32_t>(g_channels_page));
  h = mix(h, snapshot.verified_count);
  h = mix(h, snapshot.scan_pass);
  h = mix(h, (snapshot.scanning ? 1u : 0u) | (snapshot.burst_watch ? 2u : 0u) |
                 (static_cast<uint32_t>(snapshot.dwell_preset) << 4));
  h = mix(h, snapshot.burst_center_hz);
  h = mix(h, snapshot.burst_ddc_hz);
  h = mix(h, snapshot.burst_rate_sps);
  h = mix(h, snapshot.watchlist_count);
  h = mix_str(h, snapshot.scan_source, sizeof(snapshot.scan_source));
  h = mix_str(h, snapshot.save_status, sizeof(snapshot.save_status));
  k.bar = h;
  k.scope = mix(2166136261u, snapshot.discover_scope);

  uint32_t fh = 2166136261u;
  fh = mix(fh, static_cast<uint32_t>(g_chan_filter));
  fh = mix(fh, static_cast<uint32_t>(g_chan_sort));
  fh = mix(fh, snapshot.paging_only ? 1u : 0u);
  fh = mix(fh, static_cast<uint32_t>(ver_cnt));
  fh = mix(fh, static_cast<uint32_t>(hid_cnt));
  fh = mix(fh, static_cast<uint32_t>(total));
  fh = mix(fh, static_cast<uint32_t>(g_channels_page));
  k.filter = fh;

  const uint32_t active_hz = snapshot.scanning ? snapshot.scan_frequency_hz
                             : (snapshot.frequency_hz ? snapshot.frequency_hz : g_settings.frequency_hz);
  if (g_popup == PopupMode::channel_detail && g_popup_channel_hz != 0) {
    const int pidx = find_channel_row_index(g_popup_channel_hz);
    k.popup = (pidx >= 0) ? mix_chan_row(mix(2166136261u, g_popup_channel_hz),
                                         g_channel_store->rows[pidx], active_hz)
                          : 1u;
  }

  for (int r = 0; r < kChanRowsPerPage; ++r) {
    const size_t vi = g_channels_page * static_cast<size_t>(kChanRowsPerPage) + static_cast<size_t>(r);
    uint32_t rh = 2166136261u;
    if (g_channel_store && vi < total) {
      rh = mix_chan_row(rh, g_channel_store->rows[visible[vi]], active_hz);
    }
    k.rows[r] = rh;
  }
  k.valid = true;
  return k;
}

// The channel page's status line: the last save, burst watch, or how to use the list.
void channels_status(const Snapshot& snapshot, size_t total, char* sub, size_t size, uint16_t* sub_col) {
  if (snapshot.save_status[0]) {
    snprintf(sub, size, "%s", snapshot.save_status);
    *sub_col = (std::strncmp(snapshot.save_status, "Watchlist full", 14) == 0) ? kYellow : kGreen;
  } else if (snapshot.burst_watch && snapshot.burst_center_hz > 0) {
    const char* burst_tag = (snapshot.burst_rate_sps >= 3000000u) ? "BURST 3.1M" : "BURST 2.3M";
    if (snapshot.burst_ddc_hz > 0) {
      snprintf(sub, size, "%s @ %.3f -> DDC %.4f MHz",
               burst_tag,
               snapshot.burst_center_hz / 1000000.0,
               snapshot.burst_ddc_hz / 1000000.0);
    } else {
      snprintf(sub, size, "%s @ %.3f MHz (watching %u ch + blind)",
               burst_tag,
               snapshot.burst_center_hz / 1000000.0,
               static_cast<unsigned>(total));
    }
    *sub_col = kYellow;
  } else {
    snprintf(sub, size, "Watch %u/8 | Tap + to watch, row for details",
             static_cast<unsigned>(snapshot.watchlist_count));
  }
}

static constexpr const char* kScopeNames[] = {
    "LOCAL DB", "WATCHLIST", "152/158 VHF", "454/462 UHF", "931 MHz", "929 MHz", "INTL/HAM"};

const char* channels_empty_text() {
  return (g_chan_filter == ChannelFilter::verified)
                        ? "No verified channels yet - run SCAN ALL or BURST 2.3M"
                    : (g_chan_filter == ChannelFilter::hidden)
                        ? "No hidden channels - tap any channel row to hide it"
                    : (g_chan_filter == ChannelFilter::active)
                        ? "No active RF channels yet"
                        : "No matching channels in this scope";
}

void channel_description(const ChannelRow& row, char* desc, size_t size) {
  if (row.callsign[0] && row.label[0]) snprintf(desc, size, "%s - %s", row.callsign, row.label);
  else if (row.callsign[0]) snprintf(desc, size, "%s", row.callsign);
  else snprintf(desc, size, "%s", row.label[0] ? row.label : "Candidate");
  if (row.notes[0]) {
    const size_t dl = std::strlen(desc);
    if (dl + 4 < size) std::strcat(desc, " [N]");
  }
}

// The badge text; true when the channel has never been scanned.
bool channel_status(const ChannelRow& row, char* status_lbl, size_t size, uint16_t* bcol) {
  const uint8_t badge_val = effective_badge(row);
  const bool unscanned = (!row.hidden && badge_val == 0 && row.passes == 0 && row.valid == 0 && row.messages == 0);
  char proto_sfx_buf[16];
  const char* proto_sfx = orcsdr::pocsag_verifier::protocol_mask_text(row.protocol_mask, false, proto_sfx_buf, sizeof(proto_sfx_buf));
  if (row.hidden) {
    snprintf(status_lbl, size, "HIDDEN");
    *bcol = kYellow;
  } else if (unscanned) {
    snprintf(status_lbl, size, "UNSCANNED");
    *bcol = kBorder;
  } else if (badge_val >= 2 && proto_sfx[0]) {
    const char* base = (badge_val == 4) ? "MIXED" : (badge_val == 3) ? "ENCR" : "PLAIN";
    snprintf(status_lbl, size, "%s * %s", base, proto_sfx);
    *bcol = chan_badge_color(badge_val);
  } else {
    snprintf(status_lbl, size, "%s", chan_badge_text(badge_val));
    *bcol = chan_badge_color(badge_val);
  }
  return unscanned;
}

void channel_activity(const ChannelRow& row, char* activity, size_t size, uint16_t* acol) {
  const uint32_t total_msgs = row.plain_messages + row.encrypted_messages;
  if (row.plain_messages > 0 && row.encrypted_messages > 0) {
    snprintf(activity, size, "%luP / %luO msgs",
             static_cast<unsigned long>(row.plain_messages),
             static_cast<unsigned long>(row.encrypted_messages));
    *acol = kYellow;
  } else if (total_msgs > 0 || row.messages > 0) {
    const uint32_t mcnt = total_msgs > 0 ? total_msgs : row.messages;
    snprintf(activity, size, "%lu msgs", static_cast<unsigned long>(mcnt));
    *acol = (effective_badge(row) == 3) ? kYellow : kGreen;
  } else if (row.valid > 0) {
    snprintf(activity, size, "%lu valid", static_cast<unsigned long>(row.valid));
    *acol = kCyan;
  } else if (row.peak_ratio_pct >= 30) {
    snprintf(activity, size, "RF %u%%", static_cast<unsigned>(row.peak_ratio_pct));
    *acol = kCyan;
  } else if (row.passes > 0) {
    snprintf(activity, size, "Scanned");
    *acol = kMuted;
  } else {
    snprintf(activity, size, "--");
    *acol = kMuted;
  }
}

#if !ORCSDR_COMPACT_UI
void draw_channels_bar(const Snapshot& snapshot) {
  compose(kChanX, kChanBarY, kChanW, kChanBarH, kBg, [&] {
    card(kChanX, kChanBarY, kChanW, kChanBarH);
    text("CHANNELS & SCAN", kChanX + 18, kChanBarY + 14, kCyan, 1, middle_left);
    size_t visible[kChannelListCapacity]{};
    const size_t total = collect_visible_channels(visible, kChannelListCapacity);
    const size_t pages = std::max<size_t>(1, (total + kChanRowsPerPage - 1) / kChanRowsPerPage);
    char sub[96];
    uint16_t sub_col = kMuted;
    channels_status(snapshot, total, sub, sizeof(sub), &sub_col);
    preview(sub, kChanX + 18, kChanBarY + 32, kChanScanBtnX - kChanX - 28, sub_col);   // stops short of SCAN ALL

    const bool scan_on = snapshot.scanning && !snapshot.burst_watch;
    ink.fillRoundRect(kChanScanBtnX, kSaveBtnY, kChanScanBtnW, kSaveBtnH, 7, scan_on ? 0x4000 : TFT_DARKCYAN);
    ink.drawRoundRect(kChanScanBtnX, kSaveBtnY, kChanScanBtnW, kSaveBtnH, 7, scan_on ? kRed : kCyan);
    text(scan_on ? "STOP" : "SCAN ALL", kChanScanBtnX + kChanScanBtnW / 2, kSaveBtnY + kSaveBtnH / 2, TFT_WHITE, 1);

    ink.fillRoundRect(kChanBurstBtnX, kSaveBtnY, kChanBurstBtnW, kSaveBtnH, 7, snapshot.burst_watch ? 0x4200 : 0x0928);
    ink.drawRoundRect(kChanBurstBtnX, kSaveBtnY, kChanBurstBtnW, kSaveBtnH, 7, snapshot.burst_watch ? kYellow : kCyan);
    text(snapshot.burst_rate_sps >= 3000000u ? "BURST 3.1M" : "BURST 2.3M",
         kChanBurstBtnX + kChanBurstBtnW / 2, kSaveBtnY + kSaveBtnH / 2,
         snapshot.burst_watch ? kYellow : TFT_WHITE, 1);

    ink.fillRoundRect(kChanDwellBtnX, kSaveBtnY, kChanDwellBtnW, kSaveBtnH, 7, 0x0928);
    ink.drawRoundRect(kChanDwellBtnX, kSaveBtnY, kChanDwellBtnW, kSaveBtnH, 7, kCyan);
    text(dwell_label_text(snapshot.dwell_preset), kChanDwellBtnX + kChanDwellBtnW / 2,
         kSaveBtnY + kSaveBtnH / 2, kCyan, 1);

    const bool can_save = g_channel_store && g_channel_store->count > 0;
    ink.fillRoundRect(kSaveBtnX, kSaveBtnY, kSaveBtnW, kSaveBtnH, 7, can_save ? 0x0320 : kBg);
    ink.drawRoundRect(kSaveBtnX, kSaveBtnY, kSaveBtnW, kSaveBtnH, 7, can_save ? kGreen : kBorder);
    text("SAVE SD", kSaveBtnX + kSaveBtnW / 2, kSaveBtnY + kSaveBtnH / 2,
         can_save ? kGreen : kMuted, 1);

    const bool can_prev = g_channels_page > 0;
    ink.fillRoundRect(kPrevBtnX, kSaveBtnY, kPageBtnW, kSaveBtnH, 7, kBg);
    ink.drawRoundRect(kPrevBtnX, kSaveBtnY, kPageBtnW, kSaveBtnH, 7, can_prev ? kCyan : kBorder);
    text("<", kPrevBtnX + kPageBtnW / 2, kSaveBtnY + kSaveBtnH / 2, can_prev ? kCyan : kMuted, 1);

    const bool can_next = (g_channels_page + 1) < pages;
    ink.fillRoundRect(kNextBtnX, kSaveBtnY, kPageBtnW, kSaveBtnH, 7, kBg);
    ink.drawRoundRect(kNextBtnX, kSaveBtnY, kPageBtnW, kSaveBtnH, 7, can_next ? kCyan : kBorder);
    text(">", kNextBtnX + kPageBtnW / 2, kSaveBtnY + kSaveBtnH / 2, can_next ? kCyan : kMuted, 1);
  });
}

void draw_channels_scope_bar(const Snapshot& snapshot) {
  compose(kChanX, kScopeBarY, kChanW, kScopeBarH, kBg, [&] {
    for (int i = 0; i < kScopeCount; ++i) {
      const int bx = kChanX + i * (kScopeBtnW + kScopeBtnGap);
      const bool active = snapshot.discover_scope == static_cast<uint8_t>(i);
      ink.fillRoundRect(bx, kScopeBarY, kScopeBtnW, kScopeBarH, 6, active ? 0x0928 : kPanel);
      ink.drawRoundRect(bx, kScopeBarY, kScopeBtnW, kScopeBarH, 6, active ? kCyan : kBorder);
      text(kScopeNames[i], bx + kScopeBtnW / 2, kScopeBarY + kScopeBarH / 2,
           active ? kCyan : TFT_LIGHTGREY, 1);
    }
  });
}

void draw_channels_filter_bar(const Snapshot& snapshot) {
  compose(kChanX, kChanFilterBarY, kChanW, kChanFilterBarH, kBg, [&] {
    size_t visible[kChannelListCapacity]{};
    size_t ver_cnt = 0, hid_cnt = 0;
    const size_t total = collect_visible_channels(visible, kChannelListCapacity, &ver_cnt, &hid_cnt);
    const size_t pages = std::max<size_t>(1, (total + kChanRowsPerPage - 1) / kChanRowsPerPage);
    const int cy = kChanFilterBarY + kChanFilterBarH / 2;

    auto draw_pill = [&](int x, int w, const char* lbl, bool sel, uint16_t fill, uint16_t col) {
      ink.fillRoundRect(x, kChanFilterBarY, w, kChanFilterBarH, 6, sel ? fill : kPanel);
      ink.drawRoundRect(x, kChanFilterBarY, w, kChanFilterBarH, 6, sel ? col : kBorder);
      text(lbl, x + w / 2, cy, sel ? col : TFT_LIGHTGREY, 1);
    };

    draw_pill(kFiltAllX, kFiltAllW, "ALL", g_chan_filter == ChannelFilter::all, 0x0928, kCyan);
    char ver_lbl[24];
    snprintf(ver_lbl, sizeof(ver_lbl), "VERIFIED (%u)", static_cast<unsigned>(ver_cnt));
    draw_pill(kFiltVerX, kFiltVerW, ver_lbl, g_chan_filter == ChannelFilter::verified, 0x0320, kGreen);
    draw_pill(kFiltActX, kFiltActW, "ACTIVE", g_chan_filter == ChannelFilter::active, 0x0928, kCyan);
    char hid_lbl[24];
    snprintf(hid_lbl, sizeof(hid_lbl), "HIDDEN (%u)", static_cast<unsigned>(hid_cnt));
    draw_pill(kFiltHidX, kFiltHidW, hid_lbl, g_chan_filter == ChannelFilter::hidden, 0x4200, kYellow);

    const bool pg_only = snapshot.paging_only;
    ink.fillRoundRect(kPagingOnlyBtnX, kChanFilterBarY, kPagingOnlyBtnW, kChanFilterBarH, 6,
                      pg_only ? 0x0320 : 0x4200);
    ink.drawRoundRect(kPagingOnlyBtnX, kChanFilterBarY, kPagingOnlyBtnW, kChanFilterBarH, 6,
                      pg_only ? kGreen : kYellow);
    text(pg_only ? "FCC: PAGING ONLY" : "FCC: ALL SERVICES",
         kPagingOnlyBtnX + kPagingOnlyBtnW / 2, cy, pg_only ? kGreen : kYellow, 1);

    ink.fillRoundRect(kSortBtnX, kChanFilterBarY, kSortBtnW, kChanFilterBarH, 6, 0x0928);
    ink.drawRoundRect(kSortBtnX, kChanFilterBarY, kSortBtnW, kChanFilterBarH, 6, kCyan);
    text(channel_sort_label(g_chan_sort), kSortBtnX + kSortBtnW / 2, cy, kCyan, 1);

    char sum[32];
    snprintf(sum, sizeof(sum), "%u ch (p.%u/%u)", static_cast<unsigned>(total),
             static_cast<unsigned>(g_channels_page + 1), static_cast<unsigned>(pages));
    text(sum, kChanX + kChanW - 14, cy, kMuted, 1, middle_right);
  });
}

void draw_channels_col_header() {
  compose(kChanX, kChanColHdrY, kChanW, kChanColHdrH, kBg, [&] {
    const int cy = kChanColHdrY + kChanColHdrH / 2;
    text("FREQ", kChanX + 56, cy, kMuted, 1, middle_left);
    text("NAME / LICENSEE", kChanX + 256, cy, kMuted, 1, middle_left);
    text("STATUS", kChanX + 825, cy, kMuted, 1);
    text("ACTIVITY", kChanX + kChanW - 16, cy, kMuted, 1, middle_right);
  });
}

void draw_channels_row(const Snapshot& snapshot, int r, const size_t* visible, size_t total) {
  const int y = kChanRowY0 + r * kChanRowH;
  compose(kChanX, y, kChanW, kChanRowH - 4, kBg, [&] {
    const size_t vi = g_channels_page * static_cast<size_t>(kChanRowsPerPage) + static_cast<size_t>(r);
    if (!g_channel_store || vi >= total) {
      ink.fillRect(kChanX, y, kChanW, kChanRowH - 4, kBg);
      if (total == 0 && r == 1) {
        text(channels_empty_text(), kChanX + kChanW / 2, y + (kChanRowH - 4) / 2, kMuted, 1);
      }
      return;
    }
    const ChannelRow& row = g_channel_store->rows[visible[vi]];
    const uint32_t active_hz = snapshot.burst_ddc_hz ? snapshot.burst_ddc_hz
                               : (snapshot.scanning ? snapshot.scan_frequency_hz
                                                    : (snapshot.frequency_hz ? snapshot.frequency_hz : g_settings.frequency_hz));
    const bool is_active = row.freq_hz == active_hz;
    const uint16_t fill = is_active ? 0x08a4 : kPanel;
    const uint16_t border = row.hidden ? kYellow : (is_active ? (snapshot.scanning ? kYellow : kCyan) : kBorder);
    ink.fillRoundRect(kChanX, y, kChanW, kChanRowH - 4, 8, fill);
    ink.drawRoundRect(kChanX, y, kChanW, kChanRowH - 4, 8, border);
    const int cy = y + (kChanRowH - 4) / 2;

    // Watchlist toggle star box on left
    ink.fillRoundRect(kChanX + 8, y + 5, 38, kChanRowH - 14, 6, row.in_watchlist ? 0x0320 : 0x18E3);
    ink.drawRoundRect(kChanX + 8, y + 5, 38, kChanRowH - 14, 6, row.in_watchlist ? kGreen : kBorder);
    text(row.in_watchlist ? "*" : "+", kChanX + 27, cy, row.in_watchlist ? kYellow : TFT_LIGHTGREY, 2);

    char freq[24];
    snprintf(freq, sizeof(freq), "%.4f MHz", row.freq_hz / 1000000.0);
    text(freq, kChanX + 56, cy, TFT_WHITE, 2, middle_left);

    char desc[64];
    channel_description(row, desc, sizeof(desc));
    preview(desc, kChanX + 256, cy, 464, (row.custom_label || row.callsign[0]) ? kCyan : TFT_LIGHTGREY);

    char status_lbl[24];
    uint16_t bcol = kMuted;
    const bool unscanned = channel_status(row, status_lbl, sizeof(status_lbl), &bcol);
    ink.fillRoundRect(kChanX + 736, y + 8, 178, 28, 14, kBg);
    ink.drawRoundRect(kChanX + 736, y + 8, 178, 28, 14, bcol);
    text(status_lbl, kChanX + 825, cy, unscanned ? kMuted : bcol, 1);

    char activity[32];
    uint16_t acol = kMuted;
    channel_activity(row, activity, sizeof(activity), &acol);
    text(activity, kChanX + kChanW - 16, cy, acol, 1, middle_right);
  });
}

void draw_channel_detail_popup() {
  const int idx = find_channel_row_index(g_popup_channel_hz);
  if (idx < 0) {
    g_popup = PopupMode::none;
    g_popup_channel_hz = 0;
    return;
  }
  const ChannelRow& row = g_channel_store->rows[idx];
  compose(kChPopX, kChPopY, kChPopW, kChPopH, kBg, [&] {
    ink.fillRoundRect(kChPopX, kChPopY, kChPopW, kChPopH, 12, kPanel);
    ink.drawRoundRect(kChPopX, kChPopY, kChPopW, kChPopH, 12, kCyan);
    ink.drawRoundRect(kChPopX + 1, kChPopY + 1, kChPopW - 2, kChPopH - 2, 11, kCyan);
    ink.fillRoundRect(kChPopX + 2, kChPopY + 2, kChPopW - 4, 38, 10, 0x08a4);

    text("CHANNEL DETAILS", kChPopX + 20, kChPopY + 21, kCyan, 1, middle_left);
    char hdr_f[24];
    snprintf(hdr_f, sizeof(hdr_f), "%.4f MHz", row.freq_hz / 1000000.0);
    text(hdr_f, kChPopX + kChPopW / 2, kChPopY + 21, TFT_WHITE, 2);

    const uint8_t eb = effective_badge(row);
    const uint16_t bcol = row.hidden ? kYellow : chan_badge_color(eb);
    ink.fillRoundRect(kChPopX + kChPopW - 150, kChPopY + 7, 134, 28, 14, kBg);
    ink.drawRoundRect(kChPopX + kChPopW - 150, kChPopY + 7, 134, 28, 14, bcol);
    text(row.hidden ? "HIDDEN" : chan_badge_text(eb), kChPopX + kChPopW - 83, kChPopY + 21, bcol, 1);

    char lbl[48];
    snprintf(lbl, sizeof(lbl), "%s%s", row.label[0] ? row.label : "Candidate",
             row.custom_label ? " [CUSTOM]" : "");
    preview(lbl, kChPopX + 22, kChPopY + 62, kChPopW - 44, kCyan, 2);

    char line1[96];
    snprintf(line1, sizeof(line1), "CALLSIGN: %s   |   FCC SVC: %s (%s)",
             row.callsign[0] ? row.callsign : "--",
             row.service_code[0] ? row.service_code : "--",
             channel_svc_desc(row.service_code));
    text(line1, kChPopX + 22, kChPopY + 96, TFT_WHITE, 1, middle_left);

    char proto_lbl_buf[24];
    const char* proto_lbl = orcsdr::pocsag_verifier::protocol_mask_text(row.protocol_mask, true, proto_lbl_buf, sizeof(proto_lbl_buf));
    char line2[96];
    snprintf(line2, sizeof(line2), "PROTO: %s   |   PLAIN: %lu   ENC: %lu   VALID: %lu",
             proto_lbl, static_cast<unsigned long>(row.plain_messages),
             static_cast<unsigned long>(row.encrypted_messages),
             static_cast<unsigned long>(row.valid));
    text(line2, kChPopX + 22, kChPopY + 122, kGreen, 1, middle_left);

    char line3[96];
    snprintf(line3, sizeof(line3), "SIGNAL: %u%% RF   |   PEAK: %.1f dBFS   |   PASSES: %u   |   %s",
             static_cast<unsigned>(row.peak_ratio_pct),
             static_cast<double>(row.peak_dbfs_x10) / 10.0,
             static_cast<unsigned>(row.passes),
             row.hidden ? "HIDDEN FROM LIST" : "VISIBLE");
    text(line3, kChPopX + 22, kChPopY + 148, row.hidden ? kYellow : kMuted, 1, middle_left);

    ink.fillRoundRect(kChPopX + 20, kChPopY + 164, kChPopW - 40, 44, 6, kBg);
    ink.drawRoundRect(kChPopX + 20, kChPopY + 164, kChPopW - 40, 44, 6, kBorder);
    char nbuf[72];
    snprintf(nbuf, sizeof(nbuf), "NOTES: %s",
             row.notes[0] ? row.notes : "(none - tap NOTES to add)");
    preview(nbuf, kChPopX + 30, kChPopY + 186, kChPopW - 60, row.notes[0] ? TFT_WHITE : kMuted);

    auto pop_btn = [&](int bx, int by, const char* btext, uint16_t fill, uint16_t border, uint16_t tcol) {
      ink.fillRoundRect(bx, by, kChPopBtnW, kChPopBtnH, 8, fill);
      ink.drawRoundRect(bx, by, kChPopBtnW, kChPopBtnH, 8, border);
      text(btext, bx + kChPopBtnW / 2, by + kChPopBtnH / 2, tcol, 1);
    };

    pop_btn(kChPopBtnX0, kChPopBtnY1, "TUNE / LISTEN", 0x0320, kGreen, TFT_WHITE);
    pop_btn(kChPopBtnX1, kChPopBtnY1,
            row.in_watchlist ? "REMOVE WATCH" : "+ WATCHLIST",
            row.in_watchlist ? 0x4200 : 0x0928, row.in_watchlist ? kYellow : kCyan,
            row.in_watchlist ? kYellow : TFT_WHITE);
    pop_btn(kChPopBtnX2, kChPopBtnY1, "RENAME", 0x0928, kCyan, TFT_WHITE);

    pop_btn(kChPopBtnX0, kChPopBtnY2, "NOTES", 0x0928, kCyan, TFT_WHITE);
    pop_btn(kChPopBtnX1, kChPopBtnY2,
            row.hidden ? "UNHIDE CHANNEL" : "HIDE CHANNEL",
            row.hidden ? 0x0320 : 0x4000, row.hidden ? kGreen : kYellow,
            row.hidden ? kGreen : kYellow);
    pop_btn(kChPopBtnX2, kChPopBtnY2, "CLOSE", 0x18E3, kBorder, TFT_WHITE);

    text("Auto-saves to /orcsdr/pocsag_channels.csv  |  Tap outside or CLOSE",
         kChPopX + kChPopW / 2, kChPopY + 360, kMuted, 1);
  });
}

void draw_channels_view() {
  const Snapshot& snapshot = live_snapshot();
  size_t visible[kChannelListCapacity]{};
  const size_t total = collect_visible_channels(visible, kChannelListCapacity);
  const size_t pages = std::max<size_t>(1, (total + kChanRowsPerPage - 1) / kChanRowsPerPage);
  if (g_channels_page >= pages) g_channels_page = pages - 1;
  draw_channels_bar(snapshot);
  draw_channels_scope_bar(snapshot);
  draw_channels_filter_bar(snapshot);
  draw_channels_col_header();
  for (int r = 0; r < kChanRowsPerPage; ++r) draw_channels_row(snapshot, r, visible, total);
  g_chan_keys = compute_chan_keys(snapshot);
}

void update_channels_view() {
  const Snapshot& snapshot = live_snapshot();
  if (!g_chan_keys.valid) { draw_channels_view(); return; }
  const ChanKeys now = compute_chan_keys(snapshot);
  if (g_popup == PopupMode::channel_detail) {
    if (now.bar != g_chan_keys.bar) draw_channels_bar(snapshot);
    if (now.popup != g_chan_keys.popup) {
      if (g_popup_channel_hz != 0 && find_channel_row_index(g_popup_channel_hz) >= 0) {
        draw_channel_detail_popup();
      } else {
        g_popup = PopupMode::none;
        g_popup_channel_hz = 0;
        draw_channels_view();
      }
    }
    g_chan_keys = now;
    return;
  }
  size_t visible[kChannelListCapacity]{};
  const size_t total = collect_visible_channels(visible, kChannelListCapacity);
  const size_t pages = std::max<size_t>(1, (total + kChanRowsPerPage - 1) / kChanRowsPerPage);
  if (g_channels_page >= pages) g_channels_page = pages - 1;
  if (now.bar != g_chan_keys.bar) draw_channels_bar(snapshot);
  if (now.scope != g_chan_keys.scope) draw_channels_scope_bar(snapshot);
  if (now.filter != g_chan_keys.filter) draw_channels_filter_bar(snapshot);
  for (int r = 0; r < kChanRowsPerPage; ++r) {
    if (now.rows[r] != g_chan_keys.rows[r]) draw_channels_row(snapshot, r, visible, total);
  }
  g_chan_keys = now;
}
#endif

static constexpr const char* kGuide[kInfoPages][8] = {
    {
        "1. TABS & RECEIVER MODES",
        "LIVE: Newest page, earlier feed, 8-ch watchlist, and quick scan controls.",
        "PAGES: Up to 96 decoded pages in RAM with protocol filters, SAVE SD, and 2-tap CLEAR.",
        "CHANNELS: Full channel browser & watchlist editor across 7 scopes (Local DB to 931 MHz).",
        "CAPCODES: Observed pager IDs, hit counts, aliases, and latest session message.",
        "SIGNAL: 2-FSK soft decisions, codeword FEC strip, symbol lattice, and baud/polarity.",
        "Top Bar: Mode pill (SINGLE / WATCH N / SCAN / HOLD), quick SCAN/STOP, and KEYPAD.",
        "Tip: Tap MESSAGE DETAILS (or LIVE newest page) for a non-blocking full reader.",
    },
    {
        "2. SCANNING, BURST WATCH & CHANNELS",
        "SCAN ALL sweeps the scope; Dwell cycles FAST 6s / PAT 30s / DEEP 5m / EXT 30m.",
        "BURST 2.3M watches up to 64 ch across 2.304 MHz FFT + blind peaks via zero-retune DDC.",
        "CHANNELS filters: ALL, VERIFIED, ACTIVE, HIDDEN + FCC: PAGING ONLY / ALL + SORT.",
        "Tap any channel row for DETAILS: Tune, Watchlist, Rename, Notes, or Hide.",
        "Notes, custom labels, badges & hidden flags auto-save to /orcsdr/pocsag_channels.csv.",
        "SIGNAL -> RECENT CODEWORDS opens Activity; popups keep animations running live.",
        "Tap < PREV / NEXT > below to switch pages, or CLOSE / tap outside to return.",
    },
    {
        "3. CAPCODES & SD FILES",
        "CAPCODES ties each ID to its frequency (THIS FREQ / ALL FREQS filter).",
        "Use ALIAS, GROUP, WATCH, MUTE (hides from LIVE), and VIEW PAGES -> filtered PAGES.",
        "SAVE SD (PAGES) exports /orcsdr/pocsag_pages.csv; 2-tap CLEAR wipes RAM only.",
        "SD Auto-Save: /orcsdr/pocsag_channels.csv and /orcsdr/pocsag_capcodes.csv.",
        "Owner Keys: /orcsdr/pocsag_keys.cfg unlocks DECRYPTED for your own AES pagers.",
        "Local FCC DB: Built-in US county paging lookup labels known transmitters.",
        "Tap < PREV / NEXT > below to switch pages, or CLOSE / tap outside to return.",
    },
};

#if !ORCSDR_COMPACT_UI
constexpr int kInfoX = 100, kInfoY = 164, kInfoW = 1080, kInfoH = 468;
constexpr int kInfoBtnY = 574, kInfoBtnW = 150, kInfoBtnH = 42;
constexpr int kInfoPrevX = 130, kInfoNextX = 300, kInfoCloseX = 1000;

void draw_info_modal() {
  ink.fillRoundRect(kInfoX, kInfoY, kInfoW, kInfoH, 12, kPanel);
  ink.drawRoundRect(kInfoX, kInfoY, kInfoW, kInfoH, 12, kCyan);
  ink.drawRoundRect(kInfoX + 1, kInfoY + 1, kInfoW - 2, kInfoH - 2, 11, kCyan);
  ink.fillRoundRect(kInfoX + 2, kInfoY + 2, kInfoW - 4, 38, 10, 0x08a4);

  char hdr[64];
  snprintf(hdr, sizeof(hdr), "POCSAG / FLEX MONITOR GUIDE (%u/%u)",
           static_cast<unsigned>(g_info_page + 1), static_cast<unsigned>(kInfoPages));
  text(hdr, kInfoX + 24, kInfoY + 21, kCyan, 1, middle_left);

  for (int i = 0; i < 8; ++i) {
    const int y = kInfoY + 64 + i * 42;
    text(kGuide[g_info_page][i], kInfoX + 28, y, i == 0 ? kGreen : (i >= 6 ? kCyan : TFT_WHITE), 1, middle_left);
  }

  const bool can_prev = g_info_page > 0;
  ink.fillRoundRect(kInfoPrevX, kInfoBtnY, kInfoBtnW, kInfoBtnH, 8, can_prev ? 0x0928 : 0x1082);
  ink.drawRoundRect(kInfoPrevX, kInfoBtnY, kInfoBtnW, kInfoBtnH, 8, can_prev ? kCyan : kBorder);
  text("< PREV", kInfoPrevX + kInfoBtnW / 2, kInfoBtnY + kInfoBtnH / 2, can_prev ? TFT_WHITE : kMuted, 1);

  const bool can_next = (g_info_page + 1) < kInfoPages;
  ink.fillRoundRect(kInfoNextX, kInfoBtnY, kInfoBtnW, kInfoBtnH, 8, can_next ? 0x0928 : 0x1082);
  ink.drawRoundRect(kInfoNextX, kInfoBtnY, kInfoBtnW, kInfoBtnH, 8, can_next ? kCyan : kBorder);
  text("NEXT >", kInfoNextX + kInfoBtnW / 2, kInfoBtnY + kInfoBtnH / 2, can_next ? TFT_WHITE : kMuted, 1);

  ink.fillRoundRect(kInfoCloseX, kInfoBtnY, kInfoBtnW, kInfoBtnH, 8, 0x18E3);
  ink.drawRoundRect(kInfoCloseX, kInfoBtnY, kInfoBtnW, kInfoBtnH, 8, kCyan);
  text("CLOSE", kInfoCloseX + kInfoBtnW / 2, kInfoBtnY + kInfoBtnH / 2, TFT_WHITE, 1);
}

void redraw_content() {
  ink.fillRect(0, kBodyY - 4, 1280, kTabsY - kBodyY + 4, kBg);
  switch (g_view) {
    case View::live: draw_live(); break;
    case View::pages: draw_pages(); break;
    case View::channels: draw_channels_view(); break;
    case View::capcodes: draw_ids(); break;
    case View::signal: draw_signal(); break;
    default: break;
  }
  if (g_popup == PopupMode::message_detail) draw_message_popup();
  else if (g_popup == PopupMode::activity_stats) draw_activity_overlay();
  else if (g_popup == PopupMode::channel_detail) draw_channel_detail_popup();
  if (g_info_open) draw_info_modal();
  g_card_keys = compute_card_keys();
}
#endif

// MHz text from the numpad ("152.0075") to Hz, exactly (up to 6 decimals), inside the receiver's range.
bool parse_frequency_mhz(const char* entry, uint32_t minimum_hz, uint32_t maximum_hz, uint32_t* hz_out) {
  if (!entry || !entry[0] || !hz_out) return false;
  uint64_t integer = 0, fraction = 0;
  unsigned integer_digits = 0, fraction_digits = 0;
  bool decimal = false;
  for (const char* p = entry; *p; ++p) {
    if (*p == '.') {
      if (decimal) return false;
      decimal = true;
    } else if (*p >= '0' && *p <= '9') {
      if (decimal) {
        if (++fraction_digits > 6) return false;
        fraction = fraction * 10 + static_cast<uint64_t>(*p - '0');
      } else {
        if (++integer_digits > 4) return false;
        integer = integer * 10 + static_cast<uint64_t>(*p - '0');
      }
    } else {
      return false;
    }
  }
  if (integer_digits == 0) return false;
  for (unsigned i = fraction_digits; i < 6; ++i) fraction *= 10;
  const uint64_t hz = integer * 1000000u + fraction;
  if (hz < minimum_hz || hz > maximum_hz) return false;
  *hz_out = static_cast<uint32_t>(hz);
  return true;
}

constexpr char kKeypadTitle[] = "ENTER POCSAG FREQUENCY";
#if !ORCSDR_COMPACT_UI
constexpr int kHomeVfoX = 1076, kHomeVfoY = 276, kHomeVfoW = 184, kHomeVfoH = 76;
#endif

bool has_home_vfo() {
  const uint32_t hz = g_settings.home_vfo_frequency_hz;
  return hz != 0 && hz >= g_settings.min_frequency_hz && hz <= g_settings.max_frequency_hz;
}

#if !ORCSDR_COMPACT_UI
bool home_vfo_hit(int32_t x, int32_t y) {
  return has_home_vfo() && hit(x, y, kHomeVfoX, kHomeVfoY, kHomeVfoW, kHomeVfoH);
}

void draw_home_vfo() {
  if (!has_home_vfo()) return;
  card(kHomeVfoX, kHomeVfoY, kHomeVfoW, kHomeVfoH);
  text("USE HOME VFO", kHomeVfoX + kHomeVfoW / 2, kHomeVfoY + 23, kCyan, 1, middle_center);
  char saved[24];
  snprintf(saved, sizeof(saved), "%.6f MHz", g_settings.home_vfo_frequency_hz / 1000000.0);
  text(saved, kHomeVfoX + kHomeVfoW / 2, kHomeVfoY + 51, TFT_WHITE, 1, middle_center);
}
#endif
#if ORCSDR_COMPACT_UI
#include "pocsag_dashboard_compact.inc"   // the 480x480 view: drawing only, over the same state
#endif

void draw_keypad() {
  char hint[32];
  snprintf(hint, sizeof(hint), "%.3f - %.0f",
           g_settings.min_frequency_hz / 1000000.0, g_settings.max_frequency_hz / 1000000.0);
  freq_keypad::draw(kHeaderH, kBg, kKeypadTitle, hint, "MHz", g_entry);
  draw_home_vfo();
}

#if !ORCSDR_COMPACT_UI
void redraw() {
  if (g_text_edit != TextEditTarget::none && text_editor::active()) {
    text_editor::draw();
    return;
  }
  M5.Display.fillScreen(kBg);
  draw_header();
  if (g_keypad) {          // the numpad covers everything below the header, tabs included
    draw_keypad();
    return;
  }
  draw_receiver_row();
  redraw_content();
  draw_tabs();
}

void redraw_page() { redraw(); }
void reset_subpages() {}   // the 1280x720 tabs have none
#endif

}  // namespace

void enter(const Settings& settings_value) {
  g_settings = settings_value;
  g_view = View::live;
  g_keypad = false;
  g_info_open = false;
  g_info_page = 0;
  g_popup = PopupMode::none;
  g_popup_channel_hz = 0;
  g_text_edit = TextEditTarget::none;
  g_clear_confirm_until_ms = 0;
  g_capcode_page = 0;
  g_pages_capcode_filter = 0;
  g_pages_pinned_id = 0;
  g_channels_page = 0;
  g_chan_filter = ChannelFilter::all;
  g_chan_sort = ChannelSort::verified;
  g_entry_rejected = false;
  g_entry[0] = '\0';
  reset_subpages();
  ensure_painted();
  ensure_channel_store();
  ensure_capcode_store();
  if (!ensure_live_snapshot()) {
    g_active = false;
    g_live = false;
    return;
  }
  g_active = true;
  redraw();
}

void leave() {
  g_active = false;
  g_keypad = false;
  g_info_open = false;
  g_popup = PopupMode::none;
  g_popup_channel_hz = 0;
  if (g_text_edit != TextEditTarget::none) {
    text_editor::close();
    g_text_edit = TextEditTarget::none;
  }
  g_clear_confirm_until_ms = 0;
  M5.Display.setFont(nullptr);
  g_off.release();
  if (g_before_demo) {   // the sample pages must not be what the next entry shows
    live_snapshot() = *g_before_demo;
    g_live = g_live_before_demo;
    heap_caps_free(g_before_demo);
    g_before_demo = nullptr;
  }
}

void draw() {
  if (g_active) redraw();
}

uint32_t publish_interval_ms() { return g_active && g_view == View::signal ? kSignalAnimationMs : 500u; }

void update() {
  if (!g_active || !g_live || g_keypad) return;
  if (g_text_edit != TextEditTarget::none && text_editor::active()) return;
  if (g_view == View::signal) {
    static uint32_t last_animation_ms = 0;
    if (millis() - last_animation_ms >= kSignalAnimationMs) {
      last_animation_ms = millis();
      animate_signal();
    }
    // A setting changed over serial has no new snapshot behind it while reception is stopped.
    if (!g_info_open && g_popup == PopupMode::none) {
      const auto ctl = compute_sig_keys(live_snapshot()).ctl;
      if (ctl != g_sig_keys.ctl) {
        draw_sig_controls();
        g_sig_keys.ctl = ctl;
      }
    }
  }
  if (g_drawn_revision == live_snapshot().revision) return;
  static uint32_t last_draw_ms = 0;
  if (millis() - last_draw_ms < 1000) return;
  last_draw_ms = millis();
  g_drawn_revision = live_snapshot().revision;
  draw_header_live_values();
  {
    const Snapshot& live = live_snapshot();
    uint32_t hz = 0;
    const char* label = nullptr;
    bool from_page = false;
    resolve_receiver_row_display(live, &hz, &label, &from_page);
    if (hz != g_row_hz || live.scanning != g_row_scanning ||
        live.monitor_mode != g_row_mode || live.watchlist_count != g_row_wl_count ||
        live.scan_holding != g_row_holding || row_db_hash(label) != g_row_db_hash) {
      draw_receiver_row();
    }
  }
  // No view clears anything on screen here: each card that changes is composed off screen and copied over.
  if (g_info_open) return;
  if (g_view == View::channels) {
    update_channels_view();
  } else if (g_view == View::live) {
    if (g_popup == PopupMode::none) update_live();
  } else if (g_view == View::signal) {
    if (g_popup == PopupMode::activity_stats) update_cards();
    else update_signal();
  } else {
    update_cards();
  }
}

const Snapshot* current_snapshot() { return g_snapshot; }

void set_live_snapshot(const Snapshot& snapshot) {
  if (!ensure_live_snapshot()) return;
  live_snapshot() = snapshot;
  g_live = true;
  if (g_before_demo) {   // real data has replaced the sample pages: nothing left to restore
    heap_caps_free(g_before_demo);
    g_before_demo = nullptr;
  }
}

void set_channel_list(const ChannelRow* rows, size_t count, uint32_t revision) {
  if (!ensure_channel_store()) return;
  const size_t n = std::min(count, kChannelListCapacity);
  for (size_t i = 0; i < n; ++i) g_channel_store->rows[i] = rows[i];
  g_channel_store->count = n;
  g_channel_store->revision = revision;
}

void set_watchlist_chips(const WatchlistChip* chips, size_t count, uint32_t revision) {
  if (!ensure_channel_store()) return;
  const size_t n = std::min(count, kWatchlistDisplayCapacity);
  for (size_t i = 0; i < n; ++i) g_channel_store->watchlist[i] = chips[i];
  g_channel_store->watchlist_count = n;
  g_channel_store->watchlist_revision = revision;
}

void set_page_history(const DisplayMessage* pages, size_t count, uint32_t revision) {
  if (!ensure_page_history()) return;
  const size_t n = pages ? std::min(count, kPageHistoryCapacity) : 0;
  for (size_t i = 0; i < n; ++i) g_page_history->items[i] = pages[i];
  g_page_history->count = n;
  g_page_history->revision = revision;
}

void set_capcode_list(const IdentitySummary* items, size_t count, uint32_t revision) {
  if (!ensure_capcode_store()) return;
  const size_t n = items ? std::min(count, kCapcodeListCapacity) : 0;
  for (size_t i = 0; i < n; ++i) g_capcode_store->items[i] = items[i];
  g_capcode_store->count = n;
  g_capcode_store->revision = revision;
}

namespace {

// A touch while the shared text editor is open.
Action text_edit_touch(int32_t x, int32_t y) {
  const auto res = text_editor::handle_touch(x, y);
  if (res == text_editor::Result::cancelled) {
    text_editor::close();
    g_text_edit = TextEditTarget::none;
    redraw_page();
    return Action::none;
  }
  if (res == text_editor::Result::accepted) {
    snprintf(g_edited_text, sizeof(g_edited_text), "%s", text_editor::value());
    const TextEditTarget target = g_text_edit;
    text_editor::close();
    g_text_edit = TextEditTarget::none;
    redraw_page();
    if (target == TextEditTarget::channel_label) return Action::channel_renamed;
    if (target == TextEditTarget::channel_notes) return Action::channel_notes_changed;
    if (target == TextEditTarget::capcode_alias) return Action::capcode_alias_changed;
    if (target == TextEditTarget::capcode_group) return Action::capcode_group_changed;
  }
  return Action::none;
}

// A touch while the shared numpad is open.
Action keypad_touch(int32_t x, int32_t y) {
  if (home_vfo_hit(x, y)) {
    const auto hz = static_cast<unsigned long>(g_settings.home_vfo_frequency_hz);
    snprintf(g_entry, sizeof(g_entry), "%lu.%06lu", hz / 1000000ul, hz % 1000000ul);
    freq_keypad::show_entry(g_entry);  // The shared TUNE action still confirms the retune.
    if (g_entry_rejected) {
      freq_keypad::show_title(kKeypadTitle);
      g_entry_rejected = false;
    }
    return Action::none;
  }
  const auto result = freq_keypad::handle_touch(x, y, g_entry, sizeof(g_entry));
  if (result == freq_keypad::Result::cancelled) {
    g_keypad = false;
    g_entry_rejected = false;
    g_entry[0] = '\0';
    redraw_page();
    return Action::none;
  }
  if (result == freq_keypad::Result::submitted) {
    uint32_t hz = 0;
    if (parse_frequency_mhz(g_entry, g_settings.min_frequency_hz, g_settings.max_frequency_hz, &hz)) {
      g_settings.frequency_hz = hz;
      g_keypad = false;
      g_entry_rejected = false;
      g_entry[0] = '\0';
      redraw_page();
      return Action::tune_requested;   // the caller knows where the receiver is now
    }
    char range[40];
    snprintf(range, sizeof(range), "USE %.3f - %.0f MHz", g_settings.min_frequency_hz / 1000000.0,
             g_settings.max_frequency_hz / 1000000.0);
    freq_keypad::show_title(range, kRed);
    g_entry_rejected = true;
  } else if (result == freq_keypad::Result::changed && g_entry_rejected) {
    freq_keypad::show_title(kKeypadTitle);
    g_entry_rejected = false;
  }
#if ORCSDR_COMPACT_UI
  if (result == freq_keypad::Result::changed && !g_entry[0]) draw_home_vfo();   // the empty field shows it again
#endif
  return Action::none;
}

}  // namespace

#if ORCSDR_COMPACT_UI
#include "pocsag_dashboard_compact_touch.inc"   // handle_touch, self_check and interaction_check
#else
Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return Action::none;
  if (g_text_edit != TextEditTarget::none && text_editor::active()) return text_edit_touch(x, y);
  if (audio_header::home_hit(x, y)) return Action::exit;
  if (audio_header::settings_hit(x, y)) return Action::none;
  if (g_keypad) return keypad_touch(x, y);
  if (info_button::hit(x, y)) {
    g_info_open = !g_info_open;
    g_info_page = 0;
    g_popup = PopupMode::none;
    redraw();
    return Action::none;
  }
  if (g_info_open) {
    if (hit(x, y, kInfoPrevX, kInfoBtnY, kInfoBtnW, kInfoBtnH)) {
      if (g_info_page > 0) { --g_info_page; redraw(); }
      return Action::none;
    }
    if (hit(x, y, kInfoNextX, kInfoBtnY, kInfoBtnW, kInfoBtnH)) {
      if (g_info_page + 1 < kInfoPages) { ++g_info_page; redraw(); }
      return Action::none;
    }
    if (hit(x, y, kInfoCloseX, kInfoBtnY, kInfoBtnW, kInfoBtnH) ||
        !hit(x, y, kInfoX, kInfoY, kInfoW, kInfoH)) {
      g_info_open = false;
      redraw();
    }
    return Action::none;
  }
  if (g_popup == PopupMode::channel_detail) {
    if (y >= kTabsY && y < 720 && x >= 0 && x < 1280) {
      g_popup = PopupMode::none;
      g_popup_channel_hz = 0;
      g_view = static_cast<View>(std::clamp<int>((x * kTabCount) / 1280, 0, kTabCount - 1));
      redraw();
      return Action::none;
    }
    const int pidx = find_channel_row_index(g_popup_channel_hz);
    if (pidx < 0 || !hit(x, y, kChPopX, kChPopY, kChPopW, kChPopH) ||
        hit(x, y, kChPopBtnX2, kChPopBtnY2, kChPopBtnW, kChPopBtnH)) {
      g_popup = PopupMode::none;
      g_popup_channel_hz = 0;
      redraw_content();
      return Action::none;
    }
    const ChannelRow& prow = g_channel_store->rows[pidx];
    if (hit(x, y, kChPopBtnX0, kChPopBtnY1, kChPopBtnW, kChPopBtnH)) {
      g_settings.frequency_hz = prow.freq_hz;
      g_popup = PopupMode::none;
      g_popup_channel_hz = 0;
      g_view = View::live;
      redraw();
      return Action::tune_requested;
    }
    if (hit(x, y, kChPopBtnX1, kChPopBtnY1, kChPopBtnW, kChPopBtnH)) {
      g_toggled_wl_hz = prow.freq_hz;
      return Action::watchlist_toggled;
    }
    if (hit(x, y, kChPopBtnX2, kChPopBtnY1, kChPopBtnW, kChPopBtnH)) {
      g_edited_channel_hz = prow.freq_hz;
      g_text_edit = TextEditTarget::channel_label;
      text_editor::begin("CHANNEL LABEL", prow.label, 31, false, "SAVE");
      return Action::none;
    }
    if (hit(x, y, kChPopBtnX0, kChPopBtnY2, kChPopBtnW, kChPopBtnH)) {
      g_edited_channel_hz = prow.freq_hz;
      g_text_edit = TextEditTarget::channel_notes;
      text_editor::begin("CHANNEL NOTES", prow.notes, 47, false, "SAVE");
      return Action::none;
    }
    if (hit(x, y, kChPopBtnX1, kChPopBtnY2, kChPopBtnW, kChPopBtnH)) {
      g_edited_channel_hz = prow.freq_hz;
      if (!prow.hidden && g_chan_filter != ChannelFilter::hidden) {
        g_popup = PopupMode::none;
        g_popup_channel_hz = 0;
        redraw_content();
      }
      return Action::channel_hide_toggled;
    }
    return Action::none;
  }
  if (g_popup == PopupMode::message_detail) {
    if (y >= kTabsY && y < 720 && x >= 0 && x < 1280) {
      g_popup = PopupMode::none;
      g_view = static_cast<View>(std::clamp<int>((x * kTabCount) / 1280, 0, kTabCount - 1));
      redraw();
      return Action::none;
    }
    if (hit(x, y, kMsgPopX, kMsgPopY, kMsgPopW, kMsgPopH) &&
        !hit(x, y, kMsgPopCloseX, kMsgPopCloseY, kMsgPopCloseW, kMsgPopCloseH)) {
      bool handled = false;
      for (int i = 0; i < static_cast<int>(InspectView::count); ++i) {
        const int bx = kMsgPopTabX0 + i * (kMsgPopTabW + kMsgPopTabGap);
        if (hit(x, y, bx, kMsgPopTabY, kMsgPopTabW, kMsgPopTabH)) {
          g_inspect_view = static_cast<InspectView>(i);
          g_inspect_view_explicit = true;
          handled = true;
          break;
        }
      }
      if (!handled && hit(x, y, kMsgPopPrevX, kMsgPopProfY, kMsgPopPrevW, kMsgPopProfH)) {
        const int n = static_cast<int>(pager_app::InspectProfile::count);
        g_inspect_profile = static_cast<pager_app::InspectProfile>((static_cast<int>(g_inspect_profile) + n - 1) % n);
        handled = true;
      } else if (!handled && (hit(x, y, kMsgPopNextX, kMsgPopProfY, kMsgPopNextW, kMsgPopProfH) ||
                              hit(x, y, kMsgPopProfLblX, kMsgPopProfY, kMsgPopProfLblW, kMsgPopProfH))) {
        const int n = static_cast<int>(pager_app::InspectProfile::count);
        g_inspect_profile = static_cast<pager_app::InspectProfile>((static_cast<int>(g_inspect_profile) + 1) % n);
        handled = true;
      } else if (!handled && hit(x, y, kMsgPopRstX, kMsgPopProfY, kMsgPopRstW, kMsgPopProfH)) {
        g_inspect_view = InspectView::text;
        g_inspect_view_explicit = false;
        g_inspect_profile = pager_app::InspectProfile::auto_detect;
        handled = true;
      }
      if (handled) {
        draw_message_popup();
        return Action::none;
      }
    }
    g_popup = PopupMode::none;
    redraw_content();
    return Action::none;
  }
  if (g_popup != PopupMode::none) {
    if (y >= kTabsY && y < 720 && x >= 0 && x < 1280) {
      g_popup = PopupMode::none;
      g_view = static_cast<View>(std::clamp<int>((x * kTabCount) / 1280, 0, kTabCount - 1));
      redraw();
      return Action::none;
    }
    if (y >= kBodyY && y < kTabsY) {
      g_popup = PopupMode::none;
      redraw_content();
      return Action::none;
    }
    g_popup = PopupMode::none;
  }
  // Top receiver bar: mode pill opens CHANNELS, SCAN/STOP toggles discovery scan,
  // tapping anywhere else on the bar opens the frequency keypad (when not scanning).
  if (hit(x, y, kRowModeBtnX, kRowY, kRowModeBtnW, kRowH)) {
    g_view = View::channels;
    g_channels_page = 0;
    redraw();
    return Action::none;
  }
  if (hit(x, y, kRowScanBtnX, kRowY, kRowScanBtnW, kRowH)) {
    return live_snapshot().scanning ? Action::scan_cancelled : Action::scan_requested;
  }
  if (!live_snapshot().scanning && g_settings.max_frequency_hz > g_settings.min_frequency_hz &&
      hit(x, y, 20, kRowY, 1240, kRowH)) {
    g_keypad = true;
    g_entry[0] = '\0';
    redraw();
    return Action::none;
  }
  if (g_view == View::channels) {
    if (hit(x, y, kChanScanBtnX, kSaveBtnY, kChanScanBtnW, kSaveBtnH)) {
      const auto& snap = live_snapshot();
      return (snap.scanning && !snap.burst_watch) ? Action::scan_cancelled : Action::scan_requested;
    }
    if (hit(x, y, kChanBurstBtnX, kSaveBtnY, kChanBurstBtnW, kSaveBtnH)) {
      return Action::burst_watch_toggled;
    }
    if (hit(x, y, kChanDwellBtnX, kSaveBtnY, kChanDwellBtnW, kSaveBtnH)) {
      return Action::dwell_cycled;
    }
    if (hit(x, y, kSaveBtnX, kSaveBtnY, kSaveBtnW, kSaveBtnH)) {
      return Action::save_verified_requested;
    }
    for (int i = 0; i < kScopeCount; ++i) {
      const int bx = kChanX + i * (kScopeBtnW + kScopeBtnGap);
      if (hit(x, y, bx, kScopeBarY, kScopeBtnW, kScopeBarH)) {
        g_selected_scope = static_cast<uint8_t>(i);
        g_channels_page = 0;
        return Action::scope_changed;
      }
    }
    if (hit(x, y, kFiltAllX, kChanFilterBarY, kFiltAllW, kChanFilterBarH)) {
      g_chan_filter = ChannelFilter::all;
      g_channels_page = 0;
      update_channels_view();
      return Action::none;
    }
    if (hit(x, y, kFiltVerX, kChanFilterBarY, kFiltVerW, kChanFilterBarH)) {
      g_chan_filter = ChannelFilter::verified;
      g_channels_page = 0;
      update_channels_view();
      return Action::none;
    }
    if (hit(x, y, kFiltActX, kChanFilterBarY, kFiltActW, kChanFilterBarH)) {
      g_chan_filter = ChannelFilter::active;
      g_channels_page = 0;
      update_channels_view();
      return Action::none;
    }
    if (hit(x, y, kFiltHidX, kChanFilterBarY, kFiltHidW, kChanFilterBarH)) {
      g_chan_filter = ChannelFilter::hidden;
      g_channels_page = 0;
      update_channels_view();
      return Action::none;
    }
    if (hit(x, y, kPagingOnlyBtnX, kChanFilterBarY, kPagingOnlyBtnW, kChanFilterBarH)) {
      g_channels_page = 0;
      return Action::paging_only_toggled;
    }
    if (hit(x, y, kSortBtnX, kChanFilterBarY, kSortBtnW, kChanFilterBarH)) {
      g_chan_sort = static_cast<ChannelSort>((static_cast<uint8_t>(g_chan_sort) + 1u) %
                                             static_cast<uint8_t>(ChannelSort::count));
      g_channels_page = 0;
      update_channels_view();
      return Action::none;
    }
    size_t visible[kChannelListCapacity]{};
    const size_t total = collect_visible_channels(visible, kChannelListCapacity);
    const size_t pages = std::max<size_t>(1, (total + kChanRowsPerPage - 1) / kChanRowsPerPage);
    if (hit(x, y, kPrevBtnX, kSaveBtnY, kPageBtnW, kSaveBtnH) && g_channels_page > 0) {
      --g_channels_page;
      update_channels_view();
      return Action::none;
    }
    if (hit(x, y, kNextBtnX, kSaveBtnY, kPageBtnW, kSaveBtnH) && (g_channels_page + 1) < pages) {
      ++g_channels_page;
      update_channels_view();
      return Action::none;
    }
    if (x >= kChanX && x < kChanX + kChanW && y >= kChanRowY0 && y < kChanRowY0 + kChanRowsPerPage * kChanRowH) {
      const size_t r = static_cast<size_t>((y - kChanRowY0) / kChanRowH);
      const size_t vi = g_channels_page * static_cast<size_t>(kChanRowsPerPage) + r;
      if (g_channel_store && vi < total) {
        const uint32_t row_hz = g_channel_store->rows[visible[vi]].freq_hz;
        if (x < kChanX + kStarHitW) {
          g_toggled_wl_hz = row_hz;
          return Action::watchlist_toggled;
        }
        g_popup_channel_hz = row_hz;
        g_popup = PopupMode::channel_detail;
        draw_channel_detail_popup();
        g_chan_keys = compute_chan_keys(live_snapshot());
        return Action::none;
      }
      return Action::none;
    }
  }
  if (g_view == View::live &&
      hit(x, y, kMode1ChBtnX, kModeBtnY, kMode1ChBtnW, kModeBtnH))
    return Action::mode_single_requested;
  if (g_view == View::live &&
      hit(x, y, kModeWatchBtnX, kModeBtnY, kModeWatchBtnW, kModeBtnH))
    return Action::mode_watchlist_requested;
  if (g_view == View::live &&
      hit(x, y, kScanButtonX, kScanButtonY, kScanButtonW, kScanButtonH))
    return live_snapshot().scanning ? Action::scan_cancelled : Action::scan_requested;
  if (g_view == View::live &&
      hit(x, y, kMultiBtnX, kMultiBtnY, kMultiBtnW, kMultiBtnH))
    return Action::multipass_toggled;
  if (g_view == View::live &&
      hit(x, y, kChanBtnX, kChanBtnY, kChanBtnW, kChanBtnH)) {
    g_view = View::channels;
    g_channels_page = 0;
    redraw();
    return Action::none;
  }
  if (g_view == View::live &&
      hit(x, y, kWatchEditBtnX, kWatchEditBtnY, kWatchEditBtnW, kWatchEditBtnH)) {
    g_view = View::channels;
    g_channels_page = 0;
    redraw();
    return Action::none;
  }
  if (g_view == View::live &&
      hit(x, y, kHeroX, kHeroY, kHeroW, kHeroH)) {
    const Snapshot& snapshot = live_snapshot();
    if (!snapshot.scanning && snapshot.message_count > 0 && ensure_inspector()) {
      g_inspector->popup_msg = snapshot.messages[0];
      g_popup = PopupMode::message_detail;
      draw_message_popup();
    }
    return Action::none;
  }
  if (g_view == View::live && x >= kWatchGridX && y >= kWatchGridY &&
      y < kWatchGridY + 2 * kWatchChipH + kWatchGapY) {
    for (size_t i = 0; i < kWatchlistDisplayCapacity; ++i) {
      const int col = static_cast<int>(i % 4);
      const int row = static_cast<int>(i / 4);
      const int cx = kWatchGridX + col * (kWatchChipW + kWatchGapX);
      const int cy = kWatchGridY + row * (kWatchChipH + kWatchGapY);
      if (hit(x, y, cx, cy, kWatchChipW, kWatchChipH)) {
        if (g_channel_store && i < g_channel_store->watchlist_count && g_channel_store->watchlist[i].freq_hz != 0) {
          g_settings.frequency_hz = g_channel_store->watchlist[i].freq_hz;
          return Action::tune_requested;
        }
        g_view = View::channels;
        g_channels_page = 0;
        redraw();
        return Action::none;
      }
    }
  }
  if (g_view == View::signal) {
    Action signal_action = Action::none;
    if (signal_touch(x, y, &signal_action)) {
      if (g_popup == PopupMode::activity_stats) {
        draw_activity_overlay();
        g_card_keys = compute_card_keys();
      }
      return signal_action;
    }
  }
  if (g_view == View::capcodes) {
    const Snapshot& snapshot = live_snapshot();
    size_t src_count = 0;
    const IdentitySummary* src = capcode_source(&src_count);
    size_t filtered[kCapcodeListCapacity]{};
    const size_t total = collect_filtered_capcodes(snapshot, filtered, kCapcodeListCapacity);
    const size_t pages = std::max<size_t>(1, (total + kCapRowsPerPage - 1) / kCapRowsPerPage);

    if (hit(x, y, kCapFreqBtnX, kCapFreqBtnY, kCapFreqBtnW, kCapFreqBtnH)) {
      g_capcode_this_freq = !g_capcode_this_freq;
      g_capcode_page = 0;
      g_selected_id = 0;
      update_cards();
      return Action::none;
    }
    if (hit(x, y, kCapPrevX, kCapNavY, kCapNavW, kCapNavH) && g_capcode_page > 0) {
      --g_capcode_page;
      g_selected_id = g_capcode_page * kCapRowsPerPage;
      update_cards();
      return Action::none;
    }
    if (hit(x, y, kCapNextX, kCapNavY, kCapNavW, kCapNavH) && (g_capcode_page + 1) < pages) {
      ++g_capcode_page;
      g_selected_id = g_capcode_page * kCapRowsPerPage;
      update_cards();
      return Action::none;
    }
    if (x >= 30 && x < 590 && y >= kCapRowY0 && y < kCapRowY0 + kCapRowsPerPage * kCapRowPitch) {
      const size_t row = static_cast<size_t>((y - kCapRowY0) / kCapRowPitch);
      const size_t fi = g_capcode_page * kCapRowsPerPage + row;
      if (fi < total) {
        g_selected_id = fi;
        update_cards();
      }
      return Action::none;
    }
    if (total > 0) {
      g_selected_id = std::min(g_selected_id, total - 1);
      const IdentitySummary& sel = src[filtered[g_selected_id]];
      g_edited_capcode = sel.capcode;
      g_edited_capcode_freq_hz = sel.frequency_hz;
      if (hit(x, y, kCapAliasX, kCapBtnY1, kCapBtnW1, kCapBtnH)) {
        g_text_edit = TextEditTarget::capcode_alias;
        text_editor::begin("CAPCODE ALIAS", sel.alias, kIdentityAliasLen - 1, false, "SAVE");
        return Action::none;
      }
      if (hit(x, y, kCapGroupX, kCapBtnY1, kCapBtnW1, kCapBtnH)) {
        g_text_edit = TextEditTarget::capcode_group;
        text_editor::begin("CAPCODE GROUP", sel.group, kIdentityGroupLen - 1, false, "SAVE");
        return Action::none;
      }
      if (hit(x, y, kCapWatchX, kCapBtnY1, kCapWatchW, kCapBtnH)) {
        return Action::capcode_watch_toggled;
      }
      if (hit(x, y, kCapMuteX, kCapBtnY2, kCapBtnW1, kCapBtnH)) {
        return Action::capcode_mute_toggled;
      }
      if (hit(x, y, kCapViewPagesX, kCapBtnY2, kCapViewPagesW, kCapBtnH)) {
        g_pages_capcode_filter = sel.capcode;
        g_pages_page = 0;
        g_pages_selected = 0;
        g_view = View::pages;
        redraw();
        return Action::none;
      }
    }
  }
  if (g_view == View::pages) {
    if (g_pages_capcode_filter != 0 &&
        hit(x, y, kPagesCapFilterX, kPagesCapFilterY, kPagesCapFilterW, kPagesCapFilterH)) {
      g_pages_capcode_filter = 0;
      g_pages_page = 0;
      g_pages_selected = 0;
      g_pages_pinned_id = 0;
      update_cards();
      draw_receiver_row();
      return Action::none;
    }
    if (hit(x, y, kPagesAutoLogX, kPagesAutoLogY, kPagesAutoLogW, kPagesAutoLogH))
      return Action::autolog_toggled;
    if (hit(x, y, kPagesSaveX, kPagesSaveY, kPagesSaveW, kPagesSaveH))
      return Action::save_pages_requested;
    if (hit(x, y, kPagesClearX, kPagesClearY, kPagesClearW, kPagesClearH)) {
      size_t src_count = 0;
      uint32_t rev = 0;
      (void)pages_source(&src_count, &rev);
      if (src_count == 0) return Action::none;
      const uint32_t now_ms = millis();
      if (g_clear_confirm_until_ms != 0 && static_cast<int32_t>(g_clear_confirm_until_ms - now_ms) > 0) {
        g_clear_confirm_until_ms = 0;
        g_pages_page = 0;
        g_pages_selected = 0;
        g_pages_pinned_id = 0;
        update_cards();
        draw_receiver_row();
        return Action::clear_pages_requested;
      }
      g_clear_confirm_until_ms = now_ms + 3000u;
      update_cards();
      return Action::none;
    }
    if (hit(x, y, kPagesPrevX, kPagesNavY, kPagesNavW, kPagesNavH)) {
      if (g_pages_page > 0) {
        --g_pages_page;
        g_pages_selected = g_pages_page * kPagesRowsPerPage;
        g_pages_pinned_id = 0;
        update_cards();
        draw_receiver_row();
      }
      return Action::none;
    }
    if (hit(x, y, kPagesNextX, kPagesNavY, kPagesNavW, kPagesNavH)) {
      size_t filtered[kPageHistoryCapacity]{};
      const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
      const size_t page_count = std::max<size_t>(1, (total + kPagesRowsPerPage - 1) / kPagesRowsPerPage);
      if (g_pages_page + 1 < page_count) {
        ++g_pages_page;
        g_pages_selected = g_pages_page * kPagesRowsPerPage;
        g_pages_pinned_id = 0;
        update_cards();
        draw_receiver_row();
      }
      return Action::none;
    }
    for (int f = 0; f < kPagesFilterCount; ++f) {
      const int fx = kPagesFilterX0 + f * (kPagesFilterW + kPagesFilterGap);
      if (hit(x, y, fx, kPagesFilterY, kPagesFilterW, kPagesFilterH)) {
        if (g_pages_filter != static_cast<uint8_t>(f)) {
          g_pages_filter = static_cast<uint8_t>(f);
          g_pages_page = 0;
          g_pages_selected = 0;
          g_pages_pinned_id = 0;
          update_cards();
          draw_receiver_row();
        }
        return Action::none;
      }
    }
    if (x >= 30 && x < 750 && y >= kPagesRowY0 && y < kPagesRowY0 + kPagesRowsPerPage * kPagesRowPitch) {
      size_t src_count = 0;
      uint32_t rev = 0;
      const DisplayMessage* src = pages_source(&src_count, &rev);
      size_t filtered[kPageHistoryCapacity]{};
      const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
      const size_t r = static_cast<size_t>((y - kPagesRowY0) / kPagesRowPitch);
      const size_t idx = g_pages_page * kPagesRowsPerPage + r;
      if (idx < total) {
        g_pages_selected = idx;
        g_pages_pinned_id = page_select_key(src[filtered[idx]]);
        update_cards();
        draw_receiver_row();
      }
      return Action::none;
    }
    if (hit(x, y, 776, kBodyY, 484, kContentH)) {
      for (int i = 0; i < static_cast<int>(InspectView::count); ++i) {
        const int bx = kDetTabX0 + i * (kDetTabW + kDetTabGap);
        if (hit(x, y, bx, kDetTabY, kDetTabW, kDetTabH)) {
          g_inspect_view = static_cast<InspectView>(i);
          g_inspect_view_explicit = true;
          update_cards();
          return Action::none;
        }
      }
      if (hit(x, y, kDetPrevX, kDetProfY, kDetPrevW, kDetProfH)) {
        const int n = static_cast<int>(pager_app::InspectProfile::count);
        g_inspect_profile = static_cast<pager_app::InspectProfile>((static_cast<int>(g_inspect_profile) + n - 1) % n);
        update_cards();
        return Action::none;
      }
      if (hit(x, y, kDetNextX, kDetProfY, kDetNextW, kDetProfH) ||
          hit(x, y, kDetProfLblX, kDetProfY, kDetProfLblW, kDetProfH)) {
        const int n = static_cast<int>(pager_app::InspectProfile::count);
        g_inspect_profile = static_cast<pager_app::InspectProfile>((static_cast<int>(g_inspect_profile) + 1) % n);
        update_cards();
        return Action::none;
      }
      if (hit(x, y, kDetRstX, kDetProfY, kDetRstW, kDetProfH)) {
        g_inspect_view = InspectView::text;
        g_inspect_view_explicit = false;
        g_inspect_profile = pager_app::InspectProfile::auto_detect;
        update_cards();
        return Action::none;
      }
      size_t src_count = 0;
      uint32_t rev = 0;
      const DisplayMessage* src = pages_source(&src_count, &rev);
      size_t filtered[kPageHistoryCapacity]{};
      const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
      if (total > 0 && ensure_inspector()) {
        sync_pinned_page_selection(src, filtered, total);
        g_pages_selected = std::min(g_pages_selected, total - 1);
        g_inspector->popup_msg = src[filtered[g_pages_selected]];
        g_popup = PopupMode::message_detail;
        draw_message_popup();
      }
      return Action::none;
    }
  }
  if (y >= kTabsY && y < 720 && x >= 0 && x < 1280) {
    g_popup = PopupMode::none;
    g_clear_confirm_until_ms = 0;
    g_view = static_cast<View>(std::clamp<int>((x * kTabCount) / 1280, 0, kTabCount - 1));
    redraw();
    return Action::none;
  }
  return Action::none;
}
#endif

void load_demo_snapshot(uint32_t frequency_hz) {
  if (!ensure_live_snapshot()) return;
  Snapshot& snap = live_snapshot();
  if (!g_before_demo) {
    g_before_demo = static_cast<Snapshot*>(heap_caps_malloc(sizeof(Snapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_before_demo) return;   // no room to keep the real pages: show them rather than lose them
    *g_before_demo = snap;
    g_live_before_demo = g_live;
  }
  new (&snap) Snapshot();
  struct Demo { uint32_t capcode; uint8_t function; MessageType type; uint16_t baud; const char* text; uint16_t corrected;
                uint16_t bad; bool incomplete; bool inferred; uint32_t age_s; };
  static const Demo kDemo[] = {
      {1234563, 3, MessageType::alpha, 1200, "STATION 4 RESPOND: SMOKE ALARM, 120 EXAMPLE STREET, UNIT 2B. CALLER REPORTS A BURNING SMELL.", 0, 0, false, false, 9},
      {204551, 0, MessageType::numeric, 1200, "5551234 911", 0, 0, false, false, 41},
      {1234563, 3, MessageType::alpha, 1200, "STATION 4 ACKNOWLEDGED, EN ROUTE", 1, 0, false, false, 95},
      {77012, 1, MessageType::alpha, 1200, "TEST PAGE - PLEASE IGNORE", 0, 0, false, true, 310},
      {318800, 3, MessageType::alpha, 1200, "ON-CALL ROTA CHANGE", 0, 1, true, false, 1260},
      {204551, 0, MessageType::numeric, 1200, "0123456789", 0, 0, false, false, 3900},
      {9120, 2, MessageType::tone_only, 1200, "", 0, 0, false, false, 4200},
  };
  const uint32_t now = millis();
  for (const Demo& d : kDemo) {
    if (snap.message_count >= kRecentMessageCapacity) break;
    DisplayMessage& m = snap.messages[snap.message_count++];
    m.timestamp_ms = now - d.age_s * 1000u;
    m.capcode = d.capcode; m.function = d.function; m.type = d.type; m.baud = d.baud;
    m.corrected_bits = d.corrected; m.uncorrectable_words = d.bad; m.incomplete = d.incomplete;
    m.format_inferred = d.inferred;
    snprintf(m.text, sizeof(m.text), "%s", d.text);
    m.text_length = static_cast<uint16_t>(std::strlen(m.text));
  }
  Stats& st = snap.decoder_stats;
  st.lock = LockState::locked; st.detected_baud = 1200; st.inverted = true; st.narrow_filter = true;
  st.in_channel_ratio = 0.62f;
  st.messages_decoded = 41; st.codewords_valid = 1280; st.codewords_corrected = 14; st.codewords_uncorrectable = 3;
  st.batches_synced = 97; st.sync_losses = 1; st.codewords_total = 1297;
  for (size_t i = 0; i < Stats::kFecHistoryCapacity; ++i) {
    st.fec_history[i] = (i % 23 == 5) ? 1 : (i == 41 ? 2 : 0);
  }
  st.fec_history_count = Stats::kFecHistoryCapacity; st.fec_history_write = 0;
  struct DemoId { uint32_t capcode; const char* alias; const char* group; uint32_t hits; uint32_t age_s; };
  static const DemoId kIds[] = {{1234563, "Station 4", "Fire", 17, 9}, {204551, "", "", 9, 41},
                                {77012, "Test pager", "Admin", 2, 310}, {318800, "On-call", "Ops", 5, 1260},
                                {9120, "", "", 1, 4200}};
  for (const DemoId& d : kIds) {
    if (snap.identity_count >= kIdentityCapacity) break;
    IdentitySummary& id = snap.identities[snap.identity_count++];
    id.capcode = d.capcode;
    snprintf(id.alias, sizeof(id.alias), "%s", d.alias);
    snprintf(id.group, sizeof(id.group), "%s", d.group);
    id.hit_count = d.hits;
    id.last_seen_ms = now - d.age_s * 1000u;
  }
  snap.frequency_hz = frequency_hz;
  snap.candidate_count = 9;
  snap.receiving = true;
  snap.revision = 1;
  g_live = true;
}

void set_baud(uint16_t baud_bps) { g_settings.baud_bps = baud_bps; }
void set_polarity(uint8_t mode) { g_settings.polarity_mode = static_cast<decltype(g_settings.polarity_mode)>(mode); }
void set_charset(uint8_t charset) { g_settings.charset = charset; }

const Settings& settings() { return g_settings; }

uint8_t selected_scope() { return g_selected_scope; }

uint32_t toggled_watchlist_hz() { return g_toggled_wl_hz; }

uint32_t edited_channel_hz() { return g_edited_channel_hz; }

uint32_t edited_capcode() { return g_edited_capcode; }

uint32_t edited_capcode_freq_hz() { return g_edited_capcode_freq_hz; }

const char* edited_text() { return g_edited_text; }

uint8_t view() { return static_cast<uint8_t>(g_view); }

void set_view(View v) {
  if (static_cast<uint8_t>(v) >= static_cast<uint8_t>(View::count)) return;
  g_popup = PopupMode::none;
  g_popup_channel_hz = 0;
  g_info_open = false;
  g_clear_confirm_until_ms = 0;
  reset_subpages();
  g_view = v;
  if (g_active) redraw();
}

void set_info_guide(bool open, uint8_t page) {
  g_info_open = open;
  g_info_page = std::min<uint8_t>(page, kInfoPages - 1);
  g_popup = PopupMode::none;
  g_popup_channel_hz = 0;
  if (g_active) redraw();
}

void set_popup(uint8_t mode) {
  g_info_open = false;
  g_popup_channel_hz = 0;
  if (mode == 1) {
    if (!ensure_inspector()) {
      g_popup = PopupMode::none;
    } else if (g_view == View::pages) {
      size_t src_count = 0;
      uint32_t rev = 0;
      const DisplayMessage* src = pages_source(&src_count, &rev);
      size_t filtered[kPageHistoryCapacity]{};
      const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
      if (total == 0) {
        g_popup = PopupMode::none;
      } else {
        sync_pinned_page_selection(src, filtered, total);
        g_pages_selected = std::min(g_pages_selected, total - 1);
        g_inspector->popup_msg = src[filtered[g_pages_selected]];
        g_popup = PopupMode::message_detail;
      }
    } else {
      const Snapshot& snapshot = live_snapshot();
      if (snapshot.message_count == 0) {
        g_popup = PopupMode::none;
      } else {
        const size_t idx = (g_view == View::signal) ? sig_selected(snapshot) : 0;
        g_inspector->popup_msg = snapshot.messages[idx];
        g_popup = PopupMode::message_detail;
      }
    }
  } else if (mode == 2) {
    g_popup = PopupMode::activity_stats;
  } else {
    g_popup = PopupMode::none;
  }
  if (g_active) redraw_content();
}

void set_channel_filter(ChannelFilter f) {
  if (static_cast<uint8_t>(f) >= static_cast<uint8_t>(ChannelFilter::count)) return;
  g_chan_filter = f;
  g_channels_page = 0;
  if (g_active && g_view == View::channels) {
    g_popup = PopupMode::none;
    g_popup_channel_hz = 0;
    draw_channels_view();
  }
}

ChannelFilter channel_filter() { return g_chan_filter; }

void set_channel_sort(ChannelSort s) {
  if (static_cast<uint8_t>(s) >= static_cast<uint8_t>(ChannelSort::count)) return;
  g_chan_sort = s;
  g_channels_page = 0;
  if (g_active && g_view == View::channels) {
    g_popup = PopupMode::none;
    g_popup_channel_hz = 0;
    draw_channels_view();
  }
}

ChannelSort channel_sort() { return g_chan_sort; }

void set_page_filter(uint8_t filter) {
  if (filter >= kPagesFilterCount) return;
  g_pages_filter = filter;
  g_pages_page = 0;
  g_pages_selected = 0;
  g_pages_pinned_id = 0;
  if (g_active && g_view == View::pages) {
    update_cards();
    draw_receiver_row();
  }
}

// Serial commands reach the setters while Settings or another screen is up: keep the state, paint later.
static bool owns_display() { return g_active && orcsdr::screens::owns(orcsdr::screens::Id::pocsag); }

bool select_page(size_t index) {
  size_t src_count = 0;
  uint32_t rev = 0;
  const DisplayMessage* src = pages_source(&src_count, &rev);
  size_t filtered[kPageHistoryCapacity]{};
  const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
  if (index >= total) return false;
  g_pages_selected = index;
  g_pages_page = index / kPagesRowsPerPage;
  g_pages_pinned_id = page_select_key(src[filtered[index]]);
  if (owns_display() && g_view == View::pages) {
    update_cards();
    draw_receiver_row();
  }
  return true;
}

void set_inspect_view(InspectView v) {
  if (static_cast<uint8_t>(v) >= static_cast<uint8_t>(InspectView::count)) return;
  g_inspect_view = v;
  g_inspect_view_explicit = true;
  if (!owns_display()) return;
  if (g_popup == PopupMode::message_detail) draw_message_popup();
  else if (g_view == View::pages) update_cards();
}

InspectView inspect_view() { return g_inspect_view; }

void set_inspect_profile(pager_app::InspectProfile p) {
  if (static_cast<uint8_t>(p) >= static_cast<uint8_t>(pager_app::InspectProfile::count)) return;
  g_inspect_profile = p;
  if (!owns_display()) return;
  if (g_popup == PopupMode::message_detail) draw_message_popup();
  else if (g_view == View::pages) update_cards();
}

pager_app::InspectProfile inspect_profile() { return g_inspect_profile; }

void reset_inspector() {
  g_inspect_view = InspectView::text;
  g_inspect_view_explicit = false;
  g_inspect_profile = pager_app::InspectProfile::auto_detect;
  if (!owns_display()) return;
  if (g_popup == PopupMode::message_detail) draw_message_popup();
  else if (g_view == View::pages) update_cards();
}

void set_channel_detail_popup(uint32_t freq_hz) {
  g_info_open = false;
  if (freq_hz == 0 || find_channel_row_index(freq_hz) < 0) {
    g_popup = PopupMode::none;
    g_popup_channel_hz = 0;
    if (owns_display()) redraw_content();
    return;
  }
  g_popup_channel_hz = g_channel_store->rows[find_channel_row_index(freq_hz)].freq_hz;
  g_popup = PopupMode::channel_detail;
  if (owns_display()) {
    draw_channel_detail_popup();
    g_chan_keys = compute_chan_keys(live_snapshot());
  }
}

uint32_t channel_detail_popup_hz() {
  return (g_popup == PopupMode::channel_detail) ? g_popup_channel_hz : 0u;
}

bool info_open() { return g_info_open; }

uint8_t popup_mode() { return static_cast<uint8_t>(g_popup); }

bool active() { return g_active; }

bool keypad_open() { return g_active && g_keypad; }

#if !ORCSDR_COMPACT_UI
bool self_check() {
  // Runs before the splash: validate layout without drawing or seeding
  // the live dashboard with synthetic messages.
  return static_cast<uint8_t>(View::count) == kTabCount && tab_x(kTabCount) == 1280 &&
         kHeaderH < kTabsY && kTabsY < 720 && kContentH > 0 &&
         audio_header::self_check();
}

bool interaction_check() {
  if (!g_active) return false;
  const Settings saved = g_settings;
  const View saved_view = g_view;
  bool ok = self_check() && g_active && g_view == saved_view;
  for (int i = 0; i < kTabCount; ++i) {
    ok = handle_touch(tab_x(i) + tab_w(i) / 2, 680) == Action::none &&
         static_cast<int>(g_view) == i && ok;
  }
  (void)handle_touch(tab_x(4) + tab_w(4) / 2, 680);
  // Every segment selects its own value; tapping the one already selected changes nothing.
  for (int i = 3; i >= 0; --i) {
    const int x = kSgRX + 16 + i * (kSgBaudSegW + 6) + kSgBaudSegW / 2;
    const bool differs = g_settings.baud_bps != kBaudChoices[i];
    ok = handle_touch(x, kSgBaudY + kSgSegH / 2) == (differs ? Action::settings_changed : Action::none) && ok;
    ok = g_settings.baud_bps == kBaudChoices[i] && handle_touch(x, kSgBaudY + kSgSegH / 2) == Action::none && ok;
  }
  for (int i = 2; i >= 0; --i) {
    const int x = kSgRX + 16 + i * (kSgPolSegW + 6) + kSgPolSegW / 2;
    const bool differs = g_settings.polarity_mode != i;
    ok = handle_touch(x, kSgPolY + kSgSegH / 2) == (differs ? Action::settings_changed : Action::none) && ok;
    ok = g_settings.polarity_mode == i && ok;
  }
  (void)handle_touch(tab_x(0) + tab_w(0) / 2, 680);
  ok = handle_touch(kScanButtonX + 10, kScanButtonY + 10) ==
       (live_snapshot().scanning ? Action::scan_cancelled : Action::scan_requested) && ok;
  g_settings = saved;
  g_view = saved_view;
  redraw();
  return ok;
}
#endif

}  // namespace orcsdr::pocsag

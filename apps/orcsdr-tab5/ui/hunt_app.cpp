#include "hunt_app.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mbedtls/base64.h>

#include "dashboard_audio_control.hpp"
#include "hunt_capture.hpp"
#include "orcsdr_storage.hpp"
#include "screen_controller.hpp"
#include "waterfall_style.hpp"

namespace orcsdr::hunt_app {
namespace {

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint16_t>(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}
constexpr uint16_t kBg = 0, kPanel = rgb(0, 22, 18), kSelected = rgb(22, 34, 0), kCyan = rgb(0, 229, 255),
                   kLime = rgb(155, 255, 0), kWhite = 0xffff, kMuted = rgb(157, 184, 192), kDim = rgb(34, 66, 66),
                   kAmber = rgb(255, 200, 0), kRed = rgb(255, 80, 60);

struct Hunt {
  const char* slug;
  const char* name;
  const char* what;
  uint32_t hz;
  uint32_t rate;
  uint32_t seconds;
  uint32_t step_hz;      // 0 = fixed frequency
  uint32_t min_hz, max_hz;
  const char* card;      // start of the Signal Dex card id, "" when the Dex has none
};
constexpr Hunt kHunts[] = {
    {"adsb", "ADS-B", "Aircraft positions", 1090000000u, 2400000u, 3, 0, 0, 0,
     "automatic-dependent-surveillance"},
    {"acars", "ACARS", "Aircraft text messages", 131550000u, 240000u, 120, 25000, 129000000u, 137000000u,
     "aircraft-communications-addressing"},
    {"vdl2", "VDL Mode 2", "Aircraft data link", 136975000u, 240000u, 120, 25000, 136000000u, 137000000u,
     "vhf-data-link-mode-2"},
    {"airvoice", "Air voice", "Tower and approach, AM", 118300000u, 240000u, 120, 25000, 118000000u, 137000000u, ""},
    {"ais", "AIS", "Ship positions", 162000000u, 240000u, 120, 0, 0, 0,
     "automatic-identification-system"},
    {"radiosonde", "Radiosonde", "Weather balloon", 403000000u, 240000u, 300, 100000, 400000000u, 406000000u,
     "vaisala-rs41-sg"},
};
constexpr int kHuntCount = static_cast<int>(sizeof(kHunts) / sizeof(kHunts[0]));

enum class Page : uint8_t { board, brief, live, dex, log };
constexpr const char* kPageNames[] = {"board", "brief", "live", "dex", "log"};
constexpr const char* kTabs[] = {"Hunt board", "Hunt brief", "Capture", "Signal Dex", "My log"};
constexpr int kTabY = 640, kTabW = 240, kTabH = 68;

// Card pack: "SDEX", u32 version, u32 count, then `count` records, then the PNG files.
struct CardRecord {
  char id[72];
  char name[72];
  char frequency[36];
  char modulation[24];
  uint32_t offset;
  uint32_t length;   // 0 = the Dex has no art for this signal
};
static_assert(sizeof(CardRecord) == 212, "card pack layout");
constexpr char kPackPath[] = "/orcsdr/signaldex/signaldex.pak";
constexpr size_t kArtMax = 24 * 1024;

struct LogEntry {
  uint32_t seq, hz, rate, bytes, drops, epoch, ok;
  char slug[16];
};
constexpr int kLogKeep = 5;

constexpr int kSpecX = 40, kSpecY = 214, kSpecW = 820, kSpecH = 190, kFallH = 200, kBins = 1024;

Hooks g_hooks;
bool g_open = false;
Page g_page = Page::board;
int g_hunt = 0;
uint32_t g_hz[kHuntCount];
std::atomic<bool> g_radio_held{false};
std::atomic<uint32_t> g_rate{0};
std::atomic<uint32_t> g_guard_hz{0};   // centre of the running recording, for the DSP task; 0 = none
std::atomic<uint32_t> g_guard_epoch{0};   // its stay on that centre, taken from its first block; 0 = no block yet
std::atomic<bool> g_moved{false};      // the DSP task ended it because the receiver left that centre
bool g_tuned_ok = false;          // the tune request was accepted
bool g_on_frequency = false;      // the receiver really is on frequency,
uint32_t g_settled_from_ms = 0;   // and has been since then
uint32_t g_tune_ms = 0;           // when the receiver was last asked to go there
constexpr uint32_t kRetuneMs = 3000;  // a stream restart takes about 2 s; later than this, the request was lost or overridden
constexpr uint32_t kSettleMs = 300;   // blocks from the previous frequency still in the pipeline

CardRecord* g_cards = nullptr;
int g_card_count = 0;
uint8_t* g_art = nullptr;
int g_art_index = -1;
bool g_dex_mine = true;
int g_dex_page = 0;
int g_dex_selected = 0;   // position in the filtered list
constexpr int kDexMax = 2000;
int* g_dex_list = nullptr;

LogEntry g_log[kLogKeep];  // newest first
int g_log_count = 0;
uint32_t g_log_total = 0, g_next_seq = 1;
uint32_t g_done_mask = 0;  // hunts with a saved recording that has no gaps
uint64_t g_log_seconds_x10 = 0;

M5Canvas* g_spec = nullptr;
M5Canvas* g_fall = nullptr;
uint8_t* g_iq = nullptr;
float* g_power = nullptr;   // smoothed dB per bin
float g_snr_db = 0;
bool g_have_signal = false;
uint32_t g_last_fft_ms = 0, g_last_value_ms = 0;
bool g_recording_pending = false;   // a capture started and its log line is not written yet
struct {
  char slug[16];
  uint32_t hz, rate;
} g_rec{};                          // what that capture is, whatever the screen shows by the time it ends
bool g_log_loaded = false;
bool g_capture_ready = false;
char g_note[64] = "";

// What each changing value last showed, so a tick repaints only the ones that differ. Cleared when a page is painted.
enum Shown : uint8_t { shown_check, shown_state = shown_check + 3, shown_arc, shown_time, shown_figures, shown_button,
                       shown_note, shown_count };
char g_shown[shown_count][128];
bool changed(int slot, const char* now) {
  if (std::strncmp(g_shown[slot], now, sizeof(g_shown[slot]) - 1) == 0) return false;
  snprintf(g_shown[slot], sizeof(g_shown[slot]), "%s", now);
  return true;
}
void forget_shown() {
  for (auto& value : g_shown) value[0] = '\x01', value[1] = 0;   // equal to no real text
}

// ---------------------------------------------------------------- drawing helpers
void text(const char* s, int x, int y, uint16_t color, const lgfx::IFont* font = &fonts::DejaVu18,
          textdatum_t datum = middle_left) {
  M5.Display.setFont(font);
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(datum);
  M5.Display.setTextColor(color);
  M5.Display.drawString(s, x, y);
}
void panel(int x, int y, int w, int h, uint16_t edge = kCyan, uint16_t fill = kPanel) {
  M5.Display.fillRoundRect(x, y, w, h, 14, fill);
  M5.Display.drawRoundRect(x, y, w, h, 14, edge);
}
void button(int x, int y, int w, int h, const char* label, uint16_t color = kLime) {
  M5.Display.fillRoundRect(x, y, w, h, 12, color);
  text(label, x + w / 2, y + h / 2, kBg, &fonts::DejaVu24, middle_center);
}
bool inside(int32_t px, int32_t py, int x, int y, int w, int h) { return px >= x && px < x + w && py >= y && py < y + h; }
void hexagon(int cx, int cy, int r, uint16_t color) {
  const int dx = r * 866 / 1000, h = r / 2;
  const int xs[6] = {cx, cx + dx, cx + dx, cx, cx - dx, cx - dx};
  const int ys[6] = {cy - r, cy - h, cy + h, cy + r, cy + h, cy - h};
  for (int i = 0; i < 6; ++i) {
    M5.Display.drawLine(xs[i], ys[i], xs[(i + 1) % 6], ys[(i + 1) % 6], color);
    M5.Display.drawLine(xs[i], ys[i] + 1, xs[(i + 1) % 6], ys[(i + 1) % 6] + 1, color);
  }
}
void format_mhz(uint32_t hz, char* out, size_t size) {
  snprintf(out, size, "%u.%03u MHz", static_cast<unsigned>(hz / 1000000u), static_cast<unsigned>(hz / 1000u % 1000u));
}

// Painted only when this dashboard has the screen and nothing is over it. is_active(), not owns(): the full draw on
// opening, and on return from Settings, runs inside the screen transition.
bool can_draw() {
  return g_open && screens::is_active(screens::Id::signal_hunter) && !(g_hooks.overlay_open && g_hooks.overlay_open());
}
bool receiver_settled() {
  if (!g_tuned_ok) return false;
  if (!g_hooks.tuned) return true;
  if (!g_hooks.tuned(g_hz[g_hunt], kHunts[g_hunt].rate)) {
    g_on_frequency = false;
    return false;
  }
  const uint32_t now = millis();
  if (!g_on_frequency) {
    g_on_frequency = true;
    g_settled_from_ms = now;
  }
  return now - g_settled_from_ms >= kSettleMs;
}

// ---------------------------------------------------------------- cards
void load_cards() {
  if (g_cards || !g_hooks.sd_ready || !g_hooks.sd_ready()) return;
  File f = storage::filesystem().open(kPackPath, FILE_READ);
  if (!f) return;
  uint8_t head[12];
  uint32_t version = 0, count = 0;
  if (f.read(head, sizeof(head)) == sizeof(head) && std::memcmp(head, "SDEX", 4) == 0) {
    std::memcpy(&version, head + 4, 4);
    std::memcpy(&count, head + 8, 4);
  }
  if (version == 1 && count > 0 && count <= 2000) {
    const size_t bytes = count * sizeof(CardRecord);
    g_cards = static_cast<CardRecord*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM));
    if (g_cards && f.read(reinterpret_cast<uint8_t*>(g_cards), bytes) == bytes) {
      g_card_count = static_cast<int>(count);
      for (int i = 0; i < g_card_count; ++i) {
        g_cards[i].id[sizeof(g_cards[i].id) - 1] = 0;
        g_cards[i].name[sizeof(g_cards[i].name) - 1] = 0;
        g_cards[i].frequency[sizeof(g_cards[i].frequency) - 1] = 0;
        g_cards[i].modulation[sizeof(g_cards[i].modulation) - 1] = 0;
      }
    } else if (g_cards) {
      heap_caps_free(g_cards);
      g_cards = nullptr;
    }
  }
  f.close();
}
int find_card(const char* id) {
  if (!*id) return -1;
  for (int i = 0; i < g_card_count; ++i)
    if (std::strncmp(g_cards[i].id, id, std::strlen(id)) == 0) return i;
  return -1;
}
// The card's Turbo art centred on (cx, cy), 128 px times `scale`. Draws an empty hexagon when there is none.
void card_art(int card, int cx, int cy, float scale = 1.0f) {
  const int size = static_cast<int>(128 * scale);
  if (card >= 0 && g_cards[card].length > 0 && g_cards[card].length <= kArtMax && g_art) {
    if (g_art_index != card) {
      g_art_index = -1;
      File f = storage::filesystem().open(kPackPath, FILE_READ);
      if (f && f.seek(g_cards[card].offset) && f.read(g_art, g_cards[card].length) == g_cards[card].length)
        g_art_index = card;
      if (f) f.close();
    }
    if (g_art_index == card &&
        M5.Display.drawPng(g_art, g_cards[card].length, cx - size / 2, cy - size / 2, size, size, 0, 0, scale, scale))
      return;
  }
  hexagon(cx, cy, size / 2 - 4, kDim);
  text("NO ART", cx, cy, kMuted, scale < 0.7f ? &fonts::DejaVu9 : &fonts::DejaVu18, middle_center);
}

// ---------------------------------------------------------------- hunt log
void add_log(const LogEntry& entry, bool logged) {
  std::memmove(g_log + 1, g_log, sizeof(LogEntry) * (kLogKeep - 1));
  g_log[0] = entry;
  g_log_count = std::min(g_log_count + 1, kLogKeep);
  ++g_log_total;
  g_next_seq = std::max(g_next_seq, entry.seq + 1);
  if (!entry.ok) return;
  if (entry.rate) g_log_seconds_x10 += static_cast<uint64_t>(entry.bytes) * 5u / entry.rate;
  if (entry.drops || !logged) return;   // broken, or gone from the log after a restart: it does not count as this hunt
  for (int i = 0; i < kHuntCount; ++i)
    if (std::strcmp(kHunts[i].slug, entry.slug) == 0) g_done_mask |= 1u << i;
}
void load_log() {
  g_log_count = 0;
  g_log_total = 0;
  g_next_seq = 1;
  g_done_mask = 0;
  g_log_seconds_x10 = 0;
  if (!g_hooks.sd_ready || !g_hooks.sd_ready()) return;
  g_log_loaded = true;
  File f = storage::filesystem().open("/orcsdr/hunt/log.csv", FILE_READ);
  if (!f) return;
  char line[128];
  while (true) {
    size_t n = 0;
    uint8_t c = 0;
    bool ended = false;
    bool overflow = false;
    while (f.read(&c, 1) == 1) {
      if (c == '\n') {
        ended = true;
        break;
      }
      if (n < sizeof(line) - 1) line[n++] = static_cast<char>(c);
      else overflow = true;
    }
    if (!ended) break;
    if (overflow) continue;
    if (n > 0 && line[n - 1] == '\r') --n;
    line[n] = 0;
    LogEntry e{};
    unsigned seq, hz, rate, bytes, drops, epoch, ok;
    int consumed = 0;
    if (std::sscanf(line, "%u,%15[^,],%u,%u,%u,%u,%u,%u%n", &seq, e.slug, &hz, &rate, &bytes, &drops, &epoch, &ok,
                    &consumed) != 8 ||
        static_cast<size_t>(consumed) != n)
      continue;
    e.seq = seq; e.hz = hz; e.rate = rate; e.bytes = bytes; e.drops = drops; e.epoch = epoch; e.ok = ok;
    add_log(e, true);
  }
  f.close();
}
// A line cut short by a full card or a lost supply has no line end, also after a restart. Asked of the file before
// every append; an open line is closed with ",?\n" so an uncertain write cannot look complete after reload. A doubtful
// answer costs only an ignored marker line.
bool log_line_open() {
  if (!storage::filesystem().exists("/orcsdr/hunt/log.csv")) return false;
  File f = storage::filesystem().open("/orcsdr/hunt/log.csv", FILE_READ);
  if (!f) return true;
  const size_t size = f.size();
  uint8_t last = 0;
  const bool open = size && !(f.seek(size - 1) && f.read(&last, 1) == 1 && last == '\n');
  f.close();
  return open;
}
// Writes the log line for a capture that has ended.
void finish_recording() {
  if (!g_recording_pending) return;
  const auto s = hunt_capture::status();
  if (s.state != hunt_capture::State::done && s.state != hunt_capture::State::failed) return;
  LogEntry e{};
  e.seq = s.sequence;
  e.hz = g_rec.hz;
  e.rate = g_rec.rate;
  e.bytes = static_cast<uint32_t>(s.written_bytes);
  e.drops = s.dropped_blocks;
  e.epoch = g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0;
  e.ok = s.state == hunt_capture::State::done && s.written_bytes > 0;
  snprintf(e.slug, sizeof(e.slug), "%s", g_rec.slug);
  char row[128];
  const int length = snprintf(row, sizeof(row), "%s%u,%s,%u,%u,%u,%u,%u,%u\n", log_line_open() ? ",?\n" : "",
                              static_cast<unsigned>(e.seq), e.slug, static_cast<unsigned>(e.hz),
                              static_cast<unsigned>(e.rate), static_cast<unsigned>(e.bytes),
                              static_cast<unsigned>(e.drops), static_cast<unsigned>(e.epoch), static_cast<unsigned>(e.ok));
  File f = storage::filesystem().open("/orcsdr/hunt/log.csv", FILE_APPEND);
  bool logged = f && length > 0 && static_cast<size_t>(length) < sizeof(row) &&
                f.write(reinterpret_cast<const uint8_t*>(row), static_cast<size_t>(length)) ==
                    static_cast<size_t>(length);
  if (f) logged = f.close() && logged;
  add_log(e, logged);
  const bool moved = g_moved.exchange(false);
  g_guard_hz.store(0);
  if (e.ok && !logged)
    snprintf(g_note, sizeof(g_note), "Recording %04u saved, but not its log line: not counted.", static_cast<unsigned>(e.seq));
  else if (e.ok && e.drops)
    snprintf(g_note, sizeof(g_note), "Recording %04u has gaps: %u blocks lost.", static_cast<unsigned>(e.seq),
             static_cast<unsigned>(e.drops));
  else if (e.ok && moved)
    snprintf(g_note, sizeof(g_note), "Receiver changed: %04u ends there.", static_cast<unsigned>(e.seq));
  else if (e.ok) snprintf(g_note, sizeof(g_note), "Saved on card: recording %04u", static_cast<unsigned>(e.seq));
  else snprintf(g_note, sizeof(g_note), "Failed: %s", *s.error ? s.error : "no samples arrived");
  char report[192];
  snprintf(report, sizeof(report), "HUNT_SAVED seq=%u ok=%u bytes=%u dropped_blocks=%u logged=%u path=%s",
           static_cast<unsigned>(e.seq), static_cast<unsigned>(e.ok), static_cast<unsigned>(e.bytes),
           static_cast<unsigned>(e.drops), logged ? 1u : 0u, s.path);
  if (g_hooks.log) g_hooks.log(report);
  g_recording_pending = false;
  hunt_capture::acknowledge();
}

// ---------------------------------------------------------------- radio
void release_radio() {
  if (!g_radio_held.exchange(false)) return;
  if (g_hooks.release) g_hooks.release();
  g_tuned_ok = false;
  g_have_signal = false;
}
void tune_current() {
  const Hunt& hunt = kHunts[g_hunt];
  g_have_signal = false;
  g_snr_db = 0;
  g_on_frequency = false;
  g_tune_ms = millis();
  if (g_power)
    for (int i = 0; i < kBins; ++i) g_power[i] = -1000.0f;
  g_tuned_ok = g_capture_ready && g_hooks.device_ready && g_hooks.device_ready() && g_hooks.tune &&
               g_hooks.tune(g_hz[g_hunt], hunt.rate);
  if (g_tuned_ok) {
    g_rate.store(hunt.rate);
    g_radio_held.store(true);
  }
}

// Something else moved the receiver, or a restart overtook the request. Only a user action asks again, so an intended
// retune from elsewhere is not fought over.
bool retune_if_lost() {
  if (!g_radio_held.load() || g_recording_pending || receiver_settled() || g_on_frequency ||
      millis() - g_tune_ms < kRetuneMs)
    return false;
  tune_current();
  return true;
}

void fft(float* re, float* im) {
  for (int i = 1, j = 0; i < kBins; ++i) {
    int bit = kBins >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      std::swap(re[i], re[j]);
      std::swap(im[i], im[j]);
    }
  }
  for (int len = 2; len <= kBins; len <<= 1) {
    const float a = -6.2831853f / static_cast<float>(len);
    const float wr = cosf(a), wi = sinf(a);
    for (int i = 0; i < kBins; i += len) {
      float cr = 1.0f, ci = 0.0f;
      for (int k = i; k < i + len / 2; ++k) {
        const int m = k + len / 2;
        const float tr = re[m] * cr - im[m] * ci, ti = re[m] * ci + im[m] * cr;
        re[m] = re[k] - tr;
        im[m] = im[k] - ti;
        re[k] += tr;
        im[k] += ti;
        const float next = cr * wr - ci * wi;
        ci = cr * wi + ci * wr;
        cr = next;
      }
    }
  }
}
// New spectrum from the latest block: smoothed dB per bin and an SNR estimate (peak over median).
bool analyse() {
  if (!g_iq || !g_power || !hunt_capture::snapshot(g_iq)) return false;
  static float* work = nullptr;
  if (!work) work = static_cast<float*>(heap_caps_malloc(sizeof(float) * kBins * 3, MALLOC_CAP_SPIRAM));
  if (!work) return false;
  float *re = work, *im = work + kBins, *db = work + 2 * kBins;
  for (int i = 0; i < kBins; ++i) {
    const float window = 0.5f - 0.5f * cosf(6.2831853f * i / (kBins - 1));
    re[i] = (g_iq[2 * i] - 127.5f) / 127.5f * window;
    im[i] = (g_iq[2 * i + 1] - 127.5f) / 127.5f * window;
  }
  fft(re, im);
  for (int i = 0; i < kBins; ++i) {
    const int k = (i + kBins / 2) % kBins;
    const float p = 10.0f * log10f(re[k] * re[k] + im[k] * im[k] + 1e-9f);
    g_power[i] = g_power[i] < -900.0f ? p : g_power[i] * 0.6f + p * 0.4f;
  }
  // The dongle's own DC spike is not a signal.
  for (int i = kBins / 2 - 3; i <= kBins / 2 + 3; ++i) g_power[i] = g_power[kBins / 2 - 4];
  std::memcpy(db, g_power, sizeof(float) * kBins);
  std::nth_element(db, db + kBins / 2, db + kBins);
  const float floor_db = db[kBins / 2];
  g_snr_db = *std::max_element(g_power, g_power + kBins) - floor_db;
  g_have_signal = g_snr_db > 18.0f;
  return true;
}
void draw_scope() {
  if (!g_spec || !g_fall || !g_power || !can_draw()) return;
  float low = 1e9f;
  for (int i = 0; i < kBins; ++i) low = std::min(low, g_power[i]);
  if (low < -900.0f) return;
  low += 4.0f;
  g_spec->fillScreen(kBg);
  for (int i = 1; i < 10; ++i) g_spec->drawFastVLine(i * kSpecW / 10, 0, kSpecH, kDim);
  for (int i = 1; i < 4; ++i) g_spec->drawFastHLine(0, i * kSpecH / 4, kSpecW, kDim);
  g_fall->scroll(0, 2);
  int last = kSpecH - 1;
  for (int x = 0; x < kSpecW; ++x) {
    float peak = -1000.0f;
    for (int b = x * kBins / kSpecW; b <= (x + 1) * kBins / kSpecW - 1 && b < kBins; ++b) peak = std::max(peak, g_power[b]);
    const float level = std::clamp((peak - low) / 50.0f, 0.0f, 1.0f);
    const int y = kSpecH - 4 - static_cast<int>(level * (kSpecH - 10));
    g_spec->drawFastVLine(x, y, kSpecH - y, rgb(0, 62, 84));
    g_spec->drawLine(x ? x - 1 : 0, x ? last : y, x, y, kCyan);
    last = y;
    g_fall->drawFastVLine(x, 0, 2, waterfall_style::color565(static_cast<uint8_t>(6), level));
  }
  g_spec->pushSprite(&M5.Display, kSpecX, kSpecY);
  g_fall->pushSprite(&M5.Display, kSpecX, kSpecY + kSpecH);
}

// ---------------------------------------------------------------- pages
void draw_tabs() {
  for (int i = 0; i < 5; ++i) {
    const int x = 20 + i * 250;
    const bool on = static_cast<int>(g_page) == i;
    M5.Display.fillRect(x, kTabY, kTabW, kTabH, kBg);
    if (on) M5.Display.fillRoundRect(x, kTabY, kTabW, kTabH, 12, kLime);
    text(kTabs[i], x + kTabW / 2, kTabY + kTabH / 2, on ? kBg : kCyan, &fonts::DejaVu24, middle_center);
  }
}
void title(const char* left, const char* right) {
  text(left, 34, 132, kWhite, &fonts::DejaVu40);
  text(right, 1246, 134, kCyan, &fonts::DejaVu18, middle_right);
}

uint32_t planned_seconds(int index) {
  const Hunt& hunt = kHunts[index];
  // A fast stream is limited to what the ring holds, so the card's speed cannot drop samples.
  if (hunt.rate > 1000000u && hunt_capture::ring_bytes())
    return std::max<uint32_t>(1, std::min<uint32_t>(hunt.seconds, hunt_capture::ring_bytes() / (hunt.rate * 2u)));
  return hunt.seconds;
}
void draw_board_row(int i) {
  const int y = 168 + i * 76;
  const bool on = i == g_hunt, done = g_done_mask & (1u << i);
  panel(32, y, 700, 70, on ? kLime : kCyan, on ? kSelected : kPanel);
  char number[12], mhz[24];
  snprintf(number, sizeof(number), "%02d", i + 1);
  format_mhz(g_hz[i], mhz, sizeof(mhz));
  text(number, 52, y + 36, on ? kLime : kCyan, &fonts::DejaVu24);
  text(kHunts[i].name, 112, y + 23, kWhite, &fonts::DejaVu24);
  text(kHunts[i].what, 112, y + 51, kMuted);
  text(mhz, 560, y + 36, kMuted, &fonts::DejaVu18, middle_right);
  text(done ? "RECORDED" : "TO FIND", 712, y + 36, done ? kLime : kMuted, &fonts::DejaVu18, middle_right);
}
void draw_board_detail() {
  const Hunt& hunt = kHunts[g_hunt];
  panel(752, 168, 496, 450);
  text("SIGNAL", 778, 196, kLime);
  card_art(find_card(hunt.card), 1000, 292, 1.25f);
  text(hunt.name, 1000, 404, kWhite, &fonts::DejaVu40, middle_center);
  text(hunt.what, 1000, 448, kMuted, &fonts::DejaVu18, middle_center);
  char line[48];
  snprintf(line, sizeof(line), "Record %u s of raw IQ", static_cast<unsigned>(planned_seconds(g_hunt)));
  text(line, 1000, 486, kCyan, &fonts::DejaVu18, middle_center);
  button(778, 528, 444, 66, "View recording task");
}
void draw_board() {
  title("Choose your next hunt", g_cards ? "Aircraft first" : "Card art not on the SD card");
  for (int i = 0; i < kHuntCount; ++i) draw_board_row(i);
  draw_board_detail();
}

void draw_check(int row, const char* head, const char* detail, bool ok) {
  char now[128];
  snprintf(now, sizeof(now), "%d%s|%s", ok ? 1 : 0, head, detail);
  if (!changed(shown_check + row, now)) return;
  const int y = 236 + row * 88;
  M5.Display.fillRect(800, y - 30, 436, 72, kPanel);
  M5.Display.drawCircle(826, y, 22, ok ? kLime : kDim);
  M5.Display.drawCircle(826, y, 21, ok ? kLime : kDim);
  char n[2] = {static_cast<char>('1' + row), 0};
  text(n, 826, y, ok ? kLime : kMuted, &fonts::DejaVu18, middle_center);
  text(head, 864, y - 12, kWhite, &fonts::DejaVu24);
  text(detail, 864, y + 18, ok ? kMuted : kAmber);
}
void draw_brief_values() {
  if (!can_draw()) return;
  const bool device = g_hooks.device_ready && g_hooks.device_ready();
  const bool settled = receiver_settled();
  draw_check(0, "Receiver",
             !device ? "No RTL-SDR found" : settled ? "Tuned, check the antenna" : g_tuned_ok ? "Tuning..." : "Could not tune",
             device && settled);
  char detail[48];
  if (g_tuned_ok) snprintf(detail, sizeof(detail), "Peak %.0f dB over the floor", static_cast<double>(g_snr_db));
  else snprintf(detail, sizeof(detail), "Waiting for the receiver");
  draw_check(1, g_have_signal ? "Signal seen" : "Looking for signal", detail, g_have_signal);
  const bool card = storage::mounted();
  const uint64_t free = card ? storage::free_bytes() : 0;
  if (card) snprintf(detail, sizeof(detail), "%llu MB free", static_cast<unsigned long long>(free >> 20));
  else snprintf(detail, sizeof(detail), "Insert an SD card");
  draw_check(2, "SD card", detail, card && free > (64u << 20));
}
void draw_frequency() {
  char mhz[24];
  format_mhz(g_hz[g_hunt], mhz, sizeof(mhz));
  if (!can_draw()) return;
  M5.Display.fillRect(60, 226, 660, 70, kPanel);
  text(mhz, 62, 262, kWhite, &fonts::DejaVu56);
}
void draw_brief() {
  const Hunt& hunt = kHunts[g_hunt];
  char head[48], line[48];
  snprintf(head, sizeof(head), "%s recording", hunt.name);
  title(head, "Receive only / saved on this Tab5");
  panel(32, 176, 716, 444);
  text(hunt.what, 62, 206, kCyan, &fonts::DejaVu24);
  draw_frequency();
  if (hunt.step_hz) {
    button(62, 312, 110, 56, "-", kCyan);
    button(188, 312, 110, 56, "+", kCyan);
  }
  const uint32_t seconds = planned_seconds(g_hunt);
  snprintf(line, sizeof(line), "%u s", static_cast<unsigned>(seconds));
  text("Length", 62, 404, kMuted, &fonts::DejaVu24);
  text(line, 560, 404, kWhite, &fonts::DejaVu24, middle_right);
  snprintf(line, sizeof(line), "%u kS/s, about %u MB", static_cast<unsigned>(hunt.rate / 1000),
           static_cast<unsigned>((static_cast<uint64_t>(hunt.rate) * 2 * seconds) >> 20));
  text("Raw IQ", 62, 444, kMuted, &fonts::DejaVu24);
  text(line, 560, 444, kWhite, &fonts::DejaVu24, middle_right);
  card_art(find_card(hunt.card), 660, 424, 1.0f);
  button(62, 520, 656, 74, "Start recording");
  panel(772, 176, 476, 444);
  text("RECORDING CHECKLIST", 802, 196, kCyan);
  draw_brief_values();
}

void draw_live_values() {
  if (!can_draw()) return;
  const Hunt& hunt = kHunts[g_hunt];
  const auto s = hunt_capture::status();
  const bool busy = g_recording_pending;
  const float captured = static_cast<float>(s.captured_bytes) / (hunt.rate * 2.0f);
  const float planned = s.target_bytes ? static_cast<float>(s.target_bytes) / (hunt.rate * 2.0f) : planned_seconds(g_hunt);
  const float done = busy && s.target_bytes ? std::clamp(captured / planned, 0.0f, 1.0f) : 0.0f;
  const bool saving = busy && s.state == hunt_capture::State::saving;
  const char* state = busy ? (saving ? "SAVING" : "RECORDING") : "READY";
  if (changed(shown_state, state)) {
    M5.Display.fillRect(912, 174, 320, 34, kPanel);   // "READY" is shorter than "RECORDING"
    text(state, 924, 190, busy ? kAmber : kCyan, &fonts::DejaVu24);
  }
  char line[48], now[128];
  const int degrees = static_cast<int>(done * 360), before = std::atoi(g_shown[shown_arc]);   // 0 on a fresh page
  snprintf(now, sizeof(now), "%d", degrees);
  if (changed(shown_arc, now)) {   // the ring only; the time inside it has its own area
    const bool grows = before > 0 && degrees > before;   // progress adds to the ring, it does not blank it first
    if (!grows) M5.Display.fillArc(1060, 324, 100, 90, 0, 360, kDim);
    if (degrees > 0) M5.Display.fillArc(1060, 324, 100, 90, 270 + (grows ? before : 0), 270 + degrees, kCyan);
  }
  const unsigned secs = static_cast<unsigned>(busy ? captured : 0);
  const unsigned want = static_cast<unsigned>(planned + 0.5f);
  snprintf(now, sizeof(now), "%u/%u", secs, want);
  if (changed(shown_time, now)) {
    M5.Display.fillRect(988, 286, 144, 84, kPanel);   // stays inside the ring (inner radius 90)
    snprintf(line, sizeof(line), "%02u:%02u", secs / 60, secs % 60);
    text(line, 1060, 312, kWhite, &fonts::DejaVu40, middle_center);
    snprintf(line, sizeof(line), "of %02u:%02u", want / 60, want % 60);
    text(line, 1060, 356, kMuted, &fonts::DejaVu18, middle_center);
  }
  char peak[40], card[40], drops[40];
  snprintf(peak, sizeof(peak), "Peak over floor  %.0f dB", static_cast<double>(g_snr_db));
  snprintf(card, sizeof(card), "On card  %.1f MB", s.written_bytes / 1048576.0);
  snprintf(drops, sizeof(drops), "Dropped blocks  %u", static_cast<unsigned>(s.dropped_blocks));
  snprintf(now, sizeof(now), "%s%s%s", peak, card, drops);
  if (changed(shown_figures, now)) {
    M5.Display.fillRect(912, 436, 320, 84, kPanel);
    text(peak, 924, 448, kWhite);
    text(card, 924, 476, kWhite);
    text(drops, 924, 504, s.dropped_blocks ? kRed : kMuted);
  }
  const char* action = busy ? "Stop & save" : "Record";
  if (changed(shown_button, action)) button(924, 530, 296, 66, action, busy ? kCyan : kLime);
  const char* note = busy ? "Saved on this Tab5. Nothing is uploaded." : g_note[0] ? g_note : "Ready to record.";
  if (changed(shown_note, note)) {
    M5.Display.fillRect(34, 614, 610, 24, kBg);   // below the spectrum frame, left of the span caption
    text(note, 40, 626, kWhite, &fonts::DejaVu12);
  }
}
void draw_live() {
  const Hunt& hunt = kHunts[g_hunt];
  char mhz[24], line[48];
  format_mhz(g_hz[g_hunt], mhz, sizeof(mhz));
  text(mhz, 34, 160, kWhite, &fonts::DejaVu56);
  text(hunt.name, 860, 150, kCyan, &fonts::DejaVu24, middle_right);
  text(g_tuned_ok ? "Live" : "Receiver not available", 860, 184, g_tuned_ok ? kMuted : kRed, &fonts::DejaVu18,
       middle_right);
  M5.Display.drawRoundRect(kSpecX - 8, kSpecY - 6, kSpecW + 16, kSpecH + kFallH + 12, 14, kCyan);
  const unsigned half = hunt.rate / 2000;
  snprintf(line, sizeof(line), "%u kHz each side of centre", half);
  text(line, 860, 626, kMuted, &fonts::DejaVu12, middle_right);
  panel(894, 164, 354, 456);
  draw_live_values();
  if (g_have_signal) draw_scope();
}

int dex_list(int* out, int max) {   // card indices under the current filter
  int n = 0;
  if (g_dex_mine) {
    for (int i = 0; i < kHuntCount && n < max; ++i) {
      const int c = find_card(kHunts[i].card);
      if (c >= 0) out[n++] = c;
    }
  } else {
    for (int i = 0; i < g_card_count && n < max; ++i) out[n++] = i;
  }
  return n;
}
bool card_recorded(int card) {
  for (int i = 0; i < kHuntCount; ++i)
    if ((g_done_mask & (1u << i)) && *kHunts[i].card &&
        std::strncmp(g_cards[card].id, kHunts[i].card, std::strlen(kHunts[i].card)) == 0) return true;
  return false;
}
constexpr int kDexPerPage = 14;
void dex_cell(int slot, int* cx, int* cy) {   // honeycomb rows of 5, 4, 5
  const int row = slot < 5 ? 0 : slot < 9 ? 1 : 2;
  const int col = slot < 5 ? slot : slot < 9 ? slot - 5 : slot - 9;
  *cx = 108 + col * 164 + (row == 1 ? 82 : 0);
  *cy = 237 + row * 125;   // the selection outline stays inside the panel
}
void wrapped(const char* s, int x, int y, int chars, int lines, uint16_t color, const lgfx::IFont* font, int step) {
  char line[64];
  for (int i = 0; i < lines && *s; ++i) {
    int n = static_cast<int>(strlen(s));
    if (n > chars) {
      n = chars;
      while (n > chars / 2 && s[n] != ' ') --n;
    }
    snprintf(line, sizeof(line), "%.*s", n, s);
    text(line, x, y + i * step, color, font);
    s += n;
    while (*s == ' ') ++s;
  }
}
void draw_dex_detail(int index) {
  const CardRecord& card = g_cards[index];
  const bool recorded = card_recorded(index);
  panel(876, 164, 372, 462);
  text(recorded ? "RECORDED" : "TO FIND", 898, 190, recorded ? kLime : kCyan);
  card_art(index, 1062, 282, 1.25f);
  wrapped(card.name, 898, 388, 24, 3, kWhite, &fonts::DejaVu24, 32);
  text(card.frequency, 898, 494, kMuted);
  text(card.modulation, 898, 524, kMuted);
  button(898, 552, 328, 56, g_dex_mine ? "Show all cards" : "Show my hunts");
}
void select_card(const int* list, int pos) {
  if (pos == g_dex_selected) return;
  const int old = g_dex_selected;
  g_dex_selected = pos;
  if (!can_draw()) return;
  int cx, cy;
  dex_cell(old - g_dex_page * kDexPerPage, &cx, &cy);
  hexagon(cx, cy, 71, kPanel);
  dex_cell(pos - g_dex_page * kDexPerPage, &cx, &cy);
  hexagon(cx, cy, 71, kWhite);
  draw_dex_detail(list[pos]);
}
void draw_dex() {
  int* list = g_dex_list;
  const int count = g_cards && list ? dex_list(list, kDexMax) : 0;
  char right[48];
  snprintf(right, sizeof(right), "%d cards / %d recorded", g_card_count, __builtin_popcount(g_done_mask));
  title("Signal Dex", right);
  if (!count) {
    panel(32, 176, 1216, 444);
    if (!g_cards) {
      text("The card art is not on the SD card.", 640, 370, kWhite, &fonts::DejaVu24, middle_center);
      text("Copy signaldex.pak to /orcsdr/signaldex/", 640, 414, kMuted, &fonts::DejaVu18, middle_center);
      return;
    }
    text("None of your hunts is in this card pack.", 640, 370, kWhite, &fonts::DejaVu24, middle_center);
    button(898, 552, 328, 56, g_dex_mine ? "Show all cards" : "Show my hunts");
    return;
  }
  const int pages = (count + kDexPerPage - 1) / kDexPerPage;
  g_dex_page = std::clamp(g_dex_page, 0, pages - 1);
  g_dex_selected = std::clamp(g_dex_selected, 0, count - 1);
  panel(24, 164, 836, 396);
  for (int slot = 0; slot < kDexPerPage; ++slot) {
    const int pos = g_dex_page * kDexPerPage + slot;
    if (pos >= count) break;
    int cx, cy;
    dex_cell(slot, &cx, &cy);
    card_art(list[pos], cx, cy);
    if (card_recorded(list[pos])) hexagon(cx, cy, 67, kLime);
    if (pos == g_dex_selected) hexagon(cx, cy, 71, kWhite);
  }
  button(32, 570, 200, 56, "Previous", g_dex_page ? kCyan : kDim);
  button(652, 570, 200, 56, "Next", g_dex_page + 1 < pages ? kCyan : kDim);
  char line[48];
  snprintf(line, sizeof(line), "Page %d of %d", g_dex_page + 1, pages);
  text(line, 442, 598, kMuted, &fonts::DejaVu18, middle_center);

  draw_dex_detail(list[g_dex_selected]);
}

void draw_log() {
  title("My hunt log", "Saved on this Tab5 / not uploaded");
  panel(32, 176, 370, 444);
  hexagon(217, 272, 68, kLime);
  char line[64];
  snprintf(line, sizeof(line), "%u", static_cast<unsigned>(g_log_total));
  text(line, 217, 272, kLime, &fonts::DejaVu56, middle_center);
  text("recordings", 217, 372, kWhite, &fonts::DejaVu24, middle_center);
  snprintf(line, sizeof(line), "%.1f minutes of IQ", g_log_seconds_x10 / 600.0);
  text(line, 217, 424, kCyan, &fonts::DejaVu24, middle_center);
  snprintf(line, sizeof(line), "%d of %d hunts recorded", __builtin_popcount(g_done_mask), kHuntCount);
  text(line, 217, 476, kMuted, &fonts::DejaVu24, middle_center);
  if (!g_log_count) {
    panel(428, 176, 820, 444);
    text(storage::mounted() ? "No recordings yet. Start with a hunt." : "No SD card.", 838, 398, kWhite,
         &fonts::DejaVu24, middle_center);
    return;
  }
  for (int i = 0; i < g_log_count; ++i) {
    const LogEntry& e = g_log[i];
    const int y = 176 + i * 90;
    panel(428, y, 820, 82);
    const char* name = e.slug;
    for (const Hunt& hunt : kHunts)
      if (std::strcmp(hunt.slug, e.slug) == 0) name = hunt.name;
    char mhz[24];
    format_mhz(e.hz, mhz, sizeof(mhz));
    snprintf(line, sizeof(line), "%04u  %s", static_cast<unsigned>(e.seq), name);
    text(line, 452, y + 27, kWhite, &fonts::DejaVu24);
    snprintf(line, sizeof(line), "%s / %.1f MB / %u s", mhz, e.bytes / 1048576.0,
             static_cast<unsigned>(e.rate ? e.bytes / (e.rate * 2u) : 0));
    text(line, 452, y + 59, kMuted);
    text(!e.ok ? "FAILED" : e.drops ? "SAVED, GAPS" : "SAVED", 1226, y + 41, !e.ok ? kRed : e.drops ? kAmber : kLime,
         &fonts::DejaVu24, middle_right);
  }
}

// Entry to a page: the only place the content area is cleared.
void paint_page() {
  if (!g_open || !screens::is_active(screens::Id::signal_hunter)) return;
  forget_shown();
  M5.Display.fillRect(0, 100, 1280, 620, kBg);
  switch (g_page) {
    case Page::board: draw_board(); break;
    case Page::brief: draw_brief(); break;
    case Page::live: draw_live(); break;
    case Page::dex: draw_dex(); break;
    case Page::log: draw_log(); break;
  }
  draw_tabs();
}
void chrome() {
  M5.Display.fillScreen(kBg);
  audio_header::draw_brand("SIGNAL HUNT");
  if (g_hooks.header_controls) g_hooks.header_controls();
  paint_page();
}
bool go_page(Page page) {
  if (g_recording_pending && page != Page::live) return false;   // stay on the capture until it is saved
  const bool wants_radio = page == Page::brief || page == Page::live;
  g_page = page;
  if (wants_radio && !g_radio_held.load()) tune_current();
  else if (wants_radio) (void)retune_if_lost();
  if (!wants_radio) release_radio();
  g_note[0] = 0;
  if (!(g_hooks.overlay_open && g_hooks.overlay_open())) paint_page();
  return true;
}

}  // namespace

void install(const Hooks& hooks) { g_hooks = hooks; }

void open() {
  if (g_open) close();
  g_open = true;
  for (int i = 0; i < kHuntCount; ++i)
    if (!g_hz[i]) g_hz[i] = kHunts[i].hz;
  if (g_hooks.airband_hz) {
    const uint32_t hz = g_hooks.airband_hz();
    for (int i = 0; i < kHuntCount; ++i)
      if (std::strcmp(kHunts[i].slug, "airvoice") == 0 && hz >= kHunts[i].min_hz && hz < kHunts[i].max_hz) g_hz[i] = hz;
  }
  g_capture_ready = hunt_capture::begin();
  g_art = static_cast<uint8_t*>(heap_caps_malloc(kArtMax, MALLOC_CAP_SPIRAM));
  g_dex_list = static_cast<int*>(heap_caps_malloc(sizeof(int) * kDexMax, MALLOC_CAP_SPIRAM));
  g_iq = static_cast<uint8_t*>(heap_caps_malloc(hunt_capture::kSnapshotBytes, MALLOC_CAP_SPIRAM));
  g_power = static_cast<float*>(heap_caps_malloc(sizeof(float) * kBins, MALLOC_CAP_SPIRAM));
  if (g_power)
    for (int i = 0; i < kBins; ++i) g_power[i] = -1000.0f;
  g_spec = new M5Canvas(&M5.Display);
  g_fall = new M5Canvas(&M5.Display);
  g_spec->setPsram(true);
  g_fall->setPsram(true);
  g_spec->setColorDepth(16);
  g_fall->setColorDepth(16);
  if (!g_spec->createSprite(kSpecW, kSpecH) || !g_fall->createSprite(kSpecW, kFallH)) {
    delete g_spec;
    delete g_fall;
    g_spec = g_fall = nullptr;
  } else {
    g_fall->fillScreen(kBg);
  }
  g_page = g_recording_pending ? Page::live : Page::board;
  g_art_index = -1;
  g_log_loaded = false;
  screens::begin_transition(screens::Id::signal_hunter, millis());
  load_cards();
  load_log();
  chrome();
  screens::finish_transition();
}

void close() {
  if (!g_open) return;
  hunt_capture::stop();
  for (int i = 0; g_recording_pending && i < 2000; ++i) {
    finish_recording();
    if (g_recording_pending) vTaskDelay(pdMS_TO_TICKS(10));
  }
  release_radio();
  g_open = false;
  hunt_capture::end();
  finish_recording();   // end() waits longer than the loop above
  g_capture_ready = false;
  delete g_spec;
  delete g_fall;
  g_spec = g_fall = nullptr;
  for (void* p : {static_cast<void*>(g_art), static_cast<void*>(g_iq), static_cast<void*>(g_power),
                  static_cast<void*>(g_cards), static_cast<void*>(g_dex_list)})
    if (p) heap_caps_free(p);
  g_art = g_iq = nullptr;
  g_power = nullptr;
  g_cards = nullptr;
  g_dex_list = nullptr;
  g_card_count = 0;
}

void tick() {
  const bool was_pending = g_recording_pending;
  finish_recording();   // also after close(), when a slow card finished late
  if (!g_open) {
    const auto state = hunt_capture::status().state;
    if (hunt_capture::ring_bytes() && state != hunt_capture::State::recording && state != hunt_capture::State::saving)
      hunt_capture::end();   // buffers an earlier end() had to keep
    return;
  }
  // Samples are labelled with one frequency: if something else moves the receiver, the recording ends there.
  if (g_radio_held.load() && !receiver_settled() && g_recording_pending && !g_on_frequency &&
      hunt_capture::status().state == hunt_capture::State::recording) {
    g_moved.store(true);
    hunt_capture::stop();
  }
  if (!screens::owns(screens::Id::signal_hunter) || (g_hooks.overlay_open && g_hooks.overlay_open())) return;
  const uint32_t now = millis();
  if (was_pending && !g_recording_pending && g_page == Page::live) draw_live_values();
  if (g_page != Page::brief && g_page != Page::live) return;
  if (now - g_last_fft_ms >= 100) {
    g_last_fft_ms = now;
    if (analyse() && g_page == Page::live) draw_scope();
  }
  if (now - g_last_value_ms >= 500) {
    g_last_value_ms = now;
    if (!g_tuned_ok && g_hooks.device_ready && g_hooks.device_ready()) tune_current();   // dongle plugged in late
    if (g_page == Page::brief) draw_brief_values();
    else draw_live_values();
  }
}

void draw(bool static_panel) {
  if (g_open && static_panel) chrome();
}

bool start_recording() {
  if (!g_open || g_recording_pending) return false;
  if (g_page != Page::live) go_page(Page::live);
  const Hunt& hunt = kHunts[g_hunt];
  if (!g_tuned_ok || !g_hooks.sd_ready || !g_hooks.sd_ready()) {
    snprintf(g_note, sizeof(g_note), g_tuned_ok ? "No SD card." : "No receiver.");
    draw_live_values();
    return false;
  }
  if (!receiver_settled()) {
    snprintf(g_note, sizeof(g_note), retune_if_lost() ? "Receiver had moved: tuning back." : "Still tuning. Try again.");
    draw_live_values();
    return false;
  }
  if (!g_log_loaded) load_log();   // the card may have arrived after the dashboard opened
  hunt_capture::Request request;
  request.slug = hunt.slug;
  request.center_hz = g_hz[g_hunt];
  request.sample_rate = hunt.rate;
  request.seconds = planned_seconds(g_hunt);
  request.utc_epoch = g_hooks.utc_epoch ? g_hooks.utc_epoch() : 0;
  request.gain_tenth_db = g_hooks.gain_tenth_db ? g_hooks.gain_tenth_db() : hunt_capture::kGainAuto;
  request.lost_blocks = g_hooks.lost_blocks;
  g_moved.store(false);
  g_guard_epoch.store(0);
  g_guard_hz.store(request.center_hz);   // before the first block can be accepted
  if (!hunt_capture::start(request, g_next_seq)) {
    g_guard_hz.store(0);
    snprintf(g_note, sizeof(g_note), "Could not start the recording.");
    draw_live_values();
    return false;
  }
  g_recording_pending = true;
  snprintf(g_rec.slug, sizeof(g_rec.slug), "%s", hunt.slug);
  g_rec.hz = request.center_hz;
  g_rec.rate = hunt.rate;
  char report[160];
  snprintf(report, sizeof(report), "HUNT_REC_START seq=%u hunt=%s freq_hz=%u rate=%u seconds=%u ring_bytes=%u",
           static_cast<unsigned>(hunt_capture::status().sequence), hunt.slug, static_cast<unsigned>(request.center_hz),
           static_cast<unsigned>(hunt.rate), static_cast<unsigned>(request.seconds),
           static_cast<unsigned>(hunt_capture::ring_bytes()));
  if (g_hooks.log) g_hooks.log(report);
  draw_live_values();
  return true;
}
void stop_recording() { hunt_capture::stop(); }

bool step_frequency(int direction) {
  const Hunt& hunt = kHunts[g_hunt];
  if (!g_open || g_page != Page::brief || g_recording_pending || !hunt.step_hz) return false;
  const uint32_t next = direction < 0 ? g_hz[g_hunt] - hunt.step_hz : g_hz[g_hunt] + hunt.step_hz;
  if (next < hunt.min_hz || next > hunt.max_hz) return false;
  g_hz[g_hunt] = next;
  draw_frequency();
  tune_current();
  return true;
}

void touch(int32_t x, int32_t y) {
  if (!g_open) return;
  if (y >= kTabY && y < kTabY + kTabH) {
    const int tab = (x - 20) / 250;
    if (x >= 20 && tab < 5) go_page(static_cast<Page>(tab));
    return;
  }
  switch (g_page) {
    case Page::board:
      for (int i = 0; i < kHuntCount; ++i)
        if (inside(x, y, 32, 168 + i * 76, 700, 70)) {
          const int old = g_hunt;
          g_hunt = i;
          if (old != i && can_draw()) {
            draw_board_row(old);
            draw_board_row(i);
            draw_board_detail();
          }
          return;
        }
      if (inside(x, y, 778, 528, 444, 66)) go_page(Page::brief);
      break;
    case Page::brief: {
      const bool down = inside(x, y, 62, 312, 110, 56), up = inside(x, y, 188, 312, 110, 56);
      if (down || up) {
        step_frequency(down ? -1 : 1);
      } else if (inside(x, y, 62, 520, 656, 74)) {
        start_recording();
      }
      break;
    }
    case Page::live:
      if (inside(x, y, 924, 530, 296, 66)) {
        if (g_recording_pending) stop_recording();
        else start_recording();
      }
      break;
    case Page::dex: {
      int* list = g_dex_list;
      if (!g_card_count || !list) break;
      const int count = dex_list(list, kDexMax);
      if (inside(x, y, 32, 570, 200, 56) && g_dex_page > 0) {
        g_dex_selected = --g_dex_page * kDexPerPage;
        paint_page();
      } else if (inside(x, y, 652, 570, 200, 56) && (g_dex_page + 1) * kDexPerPage < count) {
        g_dex_selected = ++g_dex_page * kDexPerPage;
        paint_page();
      } else if (inside(x, y, 898, 552, 328, 56)) {
        g_dex_mine = !g_dex_mine;
        g_dex_page = g_dex_selected = 0;
        paint_page();
      } else {
        for (int slot = 0; slot < kDexPerPage; ++slot) {
          const int pos = g_dex_page * kDexPerPage + slot;
          int cx, cy;
          dex_cell(slot, &cx, &cy);
          if (pos < count && inside(x, y, cx - 64, cy - 64, 128, 128)) {
            select_card(list, pos);
            break;
          }
        }
      }
      break;
    }
    case Page::log: break;
  }
}

bool active() { return g_open; }
bool capturing() { return g_radio_held.load(std::memory_order_acquire); }
void offer_iq(const uint8_t* cu8, size_t bytes, uint32_t sample_rate, tune_stamp::Stamp tune) {
  // tick() sees a retune up to a screen update late; the recording must end before its first block. Only the block's own
  // stamp decides, and a new epoch means the receiver left in between, even if it is back.
  const uint32_t guard = g_guard_hz.load();
  uint32_t epoch = 0;
  const bool rate_ok = sample_rate == g_rate.load();
  if (!guard && !rate_ok) return;
  if (guard && (!rate_ok || tune.center_hz != guard ||
                (!g_guard_epoch.compare_exchange_strong(epoch, tune.epoch) && epoch != tune.epoch))) {
    if (hunt_capture::status().state == hunt_capture::State::recording) g_moved.store(true);
    hunt_capture::stop();
    return;
  }
  hunt_capture::offer(cu8, bytes);
}

bool show_page(const char* name, int hunt) {
  if (!g_open) return false;
  for (int i = 0; i < 5; ++i)
    if (strcasecmp(name, kPageNames[i]) == 0) {
      if (hunt >= 0 && hunt < kHuntCount && hunt != g_hunt) {
        if (g_recording_pending) return false;
        release_radio();
        g_hunt = hunt;
      }
      return go_page(static_cast<Page>(i));
    }
  return false;
}

void describe(char* out, size_t size) {
  const auto s = hunt_capture::status();
  snprintf(out, size,
           "HUNT_STATUS open=%d page=%s hunt=%s freq_hz=%u tuned=%d snr_db=%.1f recording=%d captured=%llu written=%llu "
           "dropped_blocks=%u ring_bytes=%u cards=%d log=%u sd=%d",
           g_open ? 1 : 0, kPageNames[static_cast<int>(g_page)], kHunts[g_hunt].slug,
           static_cast<unsigned>(g_hz[g_hunt]), g_tuned_ok ? 1 : 0, static_cast<double>(g_snr_db),
           g_recording_pending ? 1 : 0, static_cast<unsigned long long>(s.captured_bytes),
           static_cast<unsigned long long>(s.written_bytes), static_cast<unsigned>(s.dropped_blocks),
           static_cast<unsigned>(hunt_capture::ring_bytes()), g_card_count, static_cast<unsigned>(g_log_total),
           storage::mounted() ? 1 : 0);
}

void dump_screen(bool (*write_line)(const char* text)) {
  if (!can_draw()) {
    (void)write_line("HUNT_SHOT_REFUSED open Signal Hunt first");
    return;
  }
  constexpr int kW = 1280, kH = 720;
  auto* row = static_cast<uint16_t*>(heap_caps_malloc(kW * 2, MALLOC_CAP_SPIRAM));
  auto* rle = static_cast<uint16_t*>(heap_caps_malloc(kW * 4, MALLOC_CAP_SPIRAM));
  auto* out = static_cast<char*>(heap_caps_malloc(kW * 6 + 32, MALLOC_CAP_SPIRAM));
  if (row && rle && out) {
    bool sent = write_line("HUNT_SHOT_BEGIN 1280 720");
    for (int y = 0; sent && y < kH; ++y) {
      M5.Display.readRect(0, y, kW, 1, reinterpret_cast<lgfx::rgb565_t*>(row));
      int n = 0;
      for (int x = 0; x < kW;) {
        int run = 1;
        while (x + run < kW && row[x + run] == row[x]) ++run;
        rle[n++] = static_cast<uint16_t>(run);
        rle[n++] = row[x];
        x += run;
      }
      const int head = snprintf(out, 32, "HUNT_ROW %d ", y);
      size_t length = 0;
      mbedtls_base64_encode(reinterpret_cast<unsigned char*>(out + head), kW * 6, &length,
                            reinterpret_cast<const unsigned char*>(rle), static_cast<size_t>(n) * 2);
      out[head + length] = 0;
      sent = write_line(out);   // a host that stopped reading must not hold the main loop row after row
    }
    if (sent) (void)write_line("HUNT_SHOT_END");
  }
  for (void* p : {static_cast<void*>(row), static_cast<void*>(rle), static_cast<void*>(out)})
    if (p) heap_caps_free(p);
}

}  // namespace orcsdr::hunt_app

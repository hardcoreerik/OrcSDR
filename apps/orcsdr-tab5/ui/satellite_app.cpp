#include "satellite_app.hpp"

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_log.h>

#if defined(ESP_PLATFORM)
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>
#include <utility>

#include "acars_dirty_rects.hpp"
#include "ft8_map_source.hpp"
#include "ft8_world_projection.hpp"
#include "satellite_dashboard.hpp"
#include "satellite_model.hpp"
#include "satellite_ui.hpp"
#include "screen_controller.hpp"

namespace orcsdr::satellite_app {
namespace {

using satellite_dashboard::FetchState;
using satellite_dashboard::kRegionH;
using satellite_dashboard::kRegionY;
namespace L = satellite_ui::layout;

constexpr const char* kTag = "OrcSat";
constexpr const char* kDir = "/orcsdr/satellite";
// CelesTrak GP groups that hold every catalog satellite. FORMAT=csv is OMM (nine-digit catalog numbers).
constexpr const char* kGroups[] = {"amateur", "weather", "stations"};
constexpr size_t kGroupCount = sizeof(kGroups) / sizeof(kGroups[0]);
// CelesTrak updates GP data every 2 h and blocks repeated downloads; OrcSDR asks at most every 12 h.
constexpr uint32_t kMinFetchIntervalS = 12 * 3600;
constexpr size_t kFileCapacity = 512 * 1024;    // one group's CSV (amateur is the largest, well under this)
constexpr uint32_t kObserverRefreshMs = 10000;
constexpr uint32_t kTickPaintMs = 1000;
constexpr uint32_t kSpectrumPaintMs = 250;
constexpr size_t kMaxPushRects = 24;
constexpr int kWholeFramePercent = 55;

// Preference keys (NVS: at most 15 characters).
constexpr const char* kKeyMinEl = "sat_min_el";
constexpr const char* kKeyWindow = "sat_window";
constexpr const char* kKeyCategory = "sat_category";
constexpr const char* kKeyFlags = "sat_flags";
constexpr const char* kKeyFavourites = "sat_favs";
constexpr const char* kKeyFetchAt = "sat_fetch_at";
constexpr const char* kKeyView = "sat_view";

struct State {
  satellite::Model model;
  satellite_ui::Controller ui;
};

Hooks g_hooks;
State* g_state = nullptr;
bool g_active = false;
M5Canvas* g_canvas = nullptr;
M5Canvas* g_front = nullptr;
bool g_front_valid = false;
satellite_dashboard::Frame g_frame{};
uint32_t g_drawn_ui = 0;
uint32_t g_drawn_model = 0;
uint32_t g_drawn_spectrum = 0;
uint32_t g_last_paint_ms = 0;
uint32_t g_last_observer_ms = 0;
// MAP basemap: the shared map worker's firmware world (a 512 px Web Mercator square, as on FT8's MAP) remapped
// to the page's equirectangular plot. Allocated in PSRAM when MAP is first shown, released on close().
LGFX_Sprite* g_world = nullptr;
uint16_t* g_basemap = nullptr;
bool g_basemap_ready = false;
bool g_map_pending = false;
uint32_t g_map_revision_seen = 0xffffffffu;
uint32_t g_map_poll_ms = 0;
uint32_t g_basemap_version = 0;
uint32_t g_drawn_basemap = 0;
constexpr uint32_t kMapPollMs = 500;

// ---- element download (task -> UI task hand-off)
enum class FetchPhase : uint8_t { idle, running, done };
std::atomic<FetchPhase> g_fetch_phase{FetchPhase::idle};
char* g_fetch_buffer[kGroupCount] = {};
size_t g_fetch_bytes[kGroupCount] = {};
int g_fetch_status[kGroupCount] = {};

uint32_t now_ms() { return g_hooks.now_ms ? g_hooks.now_ms() : static_cast<uint32_t>(millis()); }

bool ensure_state() {
  if (g_state) return true;
  void* memory = heap_caps_malloc(sizeof(State), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!memory) memory = heap_caps_malloc(sizeof(State), MALLOC_CAP_8BIT);
  if (!memory) return false;
  g_state = new (memory) State();
  return true;
}

M5Canvas* make_canvas() {
  M5Canvas* c = new (std::nothrow) M5Canvas(&M5.Display);
  if (!c) return nullptr;
  c->setPsram(true);
  c->setColorDepth(16);
  if (!c->createSprite(L::kScreenW, kRegionH)) {
    delete c;
    return nullptr;
  }
  return c;
}

void free_canvases() {
  for (M5Canvas** c : {&g_canvas, &g_front}) {
    if (*c) {
      (*c)->deleteSprite();
      delete *c;
      *c = nullptr;
    }
  }
  g_front_valid = false;
}

// ---- preferences

void load_settings() {
  satellite::Settings s;
  if (g_hooks.store.get_u8) {
    s.min_peak_deg = g_hooks.store.get_u8(kKeyMinEl, s.min_peak_deg);
    s.window_hours = g_hooks.store.get_u8(kKeyWindow, s.window_hours);
    s.category = g_hooks.store.get_u8(kKeyCategory, s.category);
    const uint8_t flags = g_hooks.store.get_u8(kKeyFlags, 0x02);
    s.favourites_only = flags & 0x01;
    s.doppler = flags & 0x02;
  }
  if (g_hooks.store.get_u32) s.favourite_mask = g_hooks.store.get_u32(kKeyFavourites, 0);
  g_state->model.set_settings(s);
  if (g_hooks.store.get_u8) {
    const uint8_t view = g_hooks.store.get_u8(kKeyView, 0);
    if (view < static_cast<uint8_t>(satellite_ui::View::count))
      g_state->ui.select_view(static_cast<satellite_ui::View>(view));
  }
}

void save_settings() {
  const satellite::Settings& s = g_state->model.settings();
  if (g_hooks.store.put_u8) {
    g_hooks.store.put_u8(kKeyMinEl, s.min_peak_deg);
    g_hooks.store.put_u8(kKeyWindow, s.window_hours);
    g_hooks.store.put_u8(kKeyCategory, s.category);
    g_hooks.store.put_u8(kKeyFlags, static_cast<uint8_t>((s.favourites_only ? 0x01 : 0) | (s.doppler ? 0x02 : 0)));
    g_hooks.store.put_u8(kKeyView, static_cast<uint8_t>(g_state->ui.view()));
  }
  if (g_hooks.store.put_u32) g_hooks.store.put_u32(kKeyFavourites, s.favourite_mask);
}

// ---- clock and observer

bool clock_now(double* now) {
  uint32_t epoch = 0;
  if (!g_hooks.utc_now || !g_hooks.utc_now(&epoch) || epoch == 0) return false;
  *now = static_cast<double>(epoch);
  return true;
}

void refresh_observer() {
  double lat = 0, lon = 0;
  const bool valid = g_hooks.location && g_hooks.location(&lat, &lon);
  g_state->model.set_observer(satellite::Observer{lat, lon, 0.0}, valid);
}

// ---- elements from SD

size_t load_from_sd(bool report) {
  if (!g_hooks.read_file || !(g_hooks.sd_available && g_hooks.sd_available())) {
    if (report) std::snprintf(g_frame.fetch_note, sizeof(g_frame.fetch_note), "No SD card");
    return 0;
  }
  char* buffer = static_cast<char*>(heap_caps_malloc(kFileCapacity + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!buffer) return 0;
  double now = 0;
  (void)clock_now(&now);
  size_t gained = 0;
  static constexpr const char* kFiles[] = {"amateur.csv", "weather.csv", "stations.csv", "custom.csv", "custom.tle",
                                           "custom.txt"};
  for (const char* name : kFiles) {
    char path[64];
    std::snprintf(path, sizeof(path), "%s/%s", kDir, name);
    const size_t n = g_hooks.read_file(path, buffer, kFileCapacity);
    if (n == 0) continue;
    buffer[n] = '\0';
    gained += g_state->model.load_elements(buffer, n, satellite::ElementSource::sd_card, now);
  }
  heap_caps_free(buffer);
  if (report) {
    std::snprintf(g_frame.fetch_note, sizeof(g_frame.fetch_note), gained ? "Loaded %u satellites from SD"
                                                                         : "No element files in /orcsdr/satellite/",
                  static_cast<unsigned>(gained));
    g_frame.fetch = gained ? FetchState::ok : FetchState::failed;
  }
  return gained;
}

// ---- elements over Wi-Fi

#if defined(ESP_PLATFORM)
int http_get(const char* url, char* out, size_t capacity, size_t* received) {
  esp_http_client_config_t config{};
  config.url = url;
  config.timeout_ms = 20000;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.user_agent = "OrcSDR (+https://github.com/hardcoreerik/OrcSDR)";
  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (!client) return -1;
  int status = -1;
  size_t total = 0;
  if (esp_http_client_open(client, 0) == ESP_OK) {
    (void)esp_http_client_fetch_headers(client);
    status = esp_http_client_get_status_code(client);
    while (status == 200 && total < capacity) {
      const int got = esp_http_client_read(client, out + total, static_cast<int>(capacity - total));
      if (got <= 0) break;
      total += static_cast<size_t>(got);
    }
    if (status == 200 && !esp_http_client_is_complete_data_received(client)) status = -2;   // truncated
  }
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  *received = total;
  return status;
}

void fetch_worker(void*) {
  for (size_t i = 0; i < kGroupCount; ++i) {
    g_fetch_bytes[i] = 0;
    g_fetch_status[i] = -1;
    if (!g_fetch_buffer[i]) continue;
    char url[128];
    std::snprintf(url, sizeof(url), "https://celestrak.org/NORAD/elements/gp.php?GROUP=%s&FORMAT=csv", kGroups[i]);
    g_fetch_status[i] = http_get(url, g_fetch_buffer[i], kFileCapacity, &g_fetch_bytes[i]);
    ESP_LOGI(kTag, "elements group=%s status=%d bytes=%u", kGroups[i], g_fetch_status[i],
             static_cast<unsigned>(g_fetch_bytes[i]));
    if (g_fetch_status[i] != 200) break;   // any refusal: stop at once (CelesTrak firewalls repeated errors)
  }
  g_fetch_phase.store(FetchPhase::done, std::memory_order_release);
  vTaskDeleteWithCaps(nullptr);
}
#endif

void start_fetch() {
  if (g_fetch_phase.load(std::memory_order_acquire) != FetchPhase::idle) return;
  if (!g_hooks.wifi_connected || !g_hooks.wifi_connected()) {
    g_frame.fetch = FetchState::no_wifi;
    std::snprintf(g_frame.fetch_note, sizeof(g_frame.fetch_note), "Wi-Fi is not connected");
    return;
  }
  double now = 0;
  const uint32_t last = g_hooks.store.get_u32 ? g_hooks.store.get_u32(kKeyFetchAt, 0) : 0;
  if (clock_now(&now) && last != 0 && now - last < kMinFetchIntervalS && now >= last) {
    g_frame.fetch = FetchState::too_soon;
    const unsigned hours = static_cast<unsigned>((kMinFetchIntervalS - (now - last)) / 3600) + 1;
    std::snprintf(g_frame.fetch_note, sizeof(g_frame.fetch_note), "Updated recently: next update in %u h", hours);
    return;
  }
#if defined(ESP_PLATFORM)
  for (size_t i = 0; i < kGroupCount; ++i) {
    if (!g_fetch_buffer[i])
      g_fetch_buffer[i] = static_cast<char*>(heap_caps_malloc(kFileCapacity + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_fetch_buffer[i]) {
      g_frame.fetch = FetchState::failed;
      std::snprintf(g_frame.fetch_note, sizeof(g_frame.fetch_note), "Not enough memory to download");
      return;
    }
  }
  g_fetch_phase.store(FetchPhase::running, std::memory_order_release);
  // Stack in PSRAM: after Wi-Fi is up the internal DMA heap is reserved for Hosted and I2S (TAB5_BUILD_POLICY.md).
  if (xTaskCreatePinnedToCoreWithCaps(fetch_worker, "sat_elements", 12288, nullptr, 3, nullptr, 1,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    g_fetch_phase.store(FetchPhase::idle, std::memory_order_release);
    g_frame.fetch = FetchState::failed;
    std::snprintf(g_frame.fetch_note, sizeof(g_frame.fetch_note), "Could not start the download");
    return;
  }
  g_frame.fetch = FetchState::busy;
  g_frame.fetch_note[0] = '\0';
#endif
}

void finish_fetch() {
  if (g_fetch_phase.load(std::memory_order_acquire) != FetchPhase::done) return;
  double now = 0;
  const bool clock = clock_now(&now);
  size_t gained = 0, saved = 0;
  int failed_status = 200;
  for (size_t i = 0; i < kGroupCount; ++i) {
    if (g_fetch_status[i] != 200) {
      failed_status = g_fetch_status[i];
      break;
    }
    if (!g_fetch_buffer[i] || g_fetch_bytes[i] == 0) continue;
    g_fetch_buffer[i][g_fetch_bytes[i]] = '\0';
    gained += g_state ? g_state->model.load_elements(g_fetch_buffer[i], g_fetch_bytes[i],
                                                      satellite::ElementSource::network, now)
                      : 0;
    char path[64];
    std::snprintf(path, sizeof(path), "%s/%s.csv", kDir, kGroups[i]);
    if (g_hooks.write_file && g_hooks.write_file(path, g_fetch_buffer[i], g_fetch_bytes[i])) ++saved;
  }
  // Any answer from the server counts against the interval, so a refusal is never retried automatically.
  if (clock && g_hooks.store.put_u32) g_hooks.store.put_u32(kKeyFetchAt, static_cast<uint32_t>(now));
  if (failed_status != 200) {
    g_frame.fetch = failed_status == 403 ? FetchState::too_soon : FetchState::failed;
    if (failed_status == 403)
      std::snprintf(g_frame.fetch_note, sizeof(g_frame.fetch_note), "CelesTrak refused (already downloaded this cycle)");
    else
      std::snprintf(g_frame.fetch_note, sizeof(g_frame.fetch_note), "Download failed (%d)", failed_status);
  } else {
    g_frame.fetch = FetchState::ok;
    std::snprintf(g_frame.fetch_note, sizeof(g_frame.fetch_note), "Updated %u satellites, %u files saved to SD",
                  static_cast<unsigned>(gained), static_cast<unsigned>(saved));
  }
  for (char*& b : g_fetch_buffer) {
    if (b) heap_caps_free(b);
    b = nullptr;
  }
  g_fetch_phase.store(FetchPhase::idle, std::memory_order_release);
}

// ---- receiver hand-off

void apply_tune_request() {
  const satellite::TuneRequest request = g_state->model.take_tune_request();
  if (!request.pending) return;
  if (request.release) {
    if (g_hooks.release) g_hooks.release();
    return;
  }
  if (g_hooks.tune && !g_hooks.tune(request.frequency_hz))
    ESP_LOGW(kTag, "tune refused hz=%u", static_cast<unsigned>(request.frequency_hz));
}

// ---- MAP basemap

void free_basemap() {
  if (g_world) {
    g_world->deleteSprite();
    delete g_world;
    g_world = nullptr;
  }
  heap_caps_free(g_basemap);
  g_basemap = nullptr;
  g_basemap_ready = false;
  g_map_pending = false;
  g_map_revision_seen = 0xffffffffu;
  g_frame.basemap = nullptr;
}

void set_map_note(const char* text) {
  if (std::strcmp(g_frame.basemap_note, text) == 0) return;
  std::snprintf(g_frame.basemap_note, sizeof(g_frame.basemap_note), "%.*s",
                static_cast<int>(sizeof(g_frame.basemap_note) - 1), text);
  ++g_basemap_version;
}

// Remaps the Mercator square to the equirectangular plot; the polar caps beyond Mercator's limit stay dark.
void remap_basemap() {
  constexpr int kW = L::kMapImage.w, kH = L::kMapImage.h, kSide = ft8::world_map::kMercatorSide;
  static uint16_t source_row[kSide];
  const bool swap = g_world->getSwapBytes();
  g_world->setSwapBytes(true);   // native RGB565, whatever the sprite's byte order
  int previous = -1;
  for (int y = 0; y < kH; ++y) {
    uint16_t* out = g_basemap + static_cast<size_t>(y) * kW;
    int ignored = 0, src_y = 0;
    if (!ft8::world_map::source_pixel(0, y, kW, kH, &ignored, &src_y)) {
      std::memset(out, 0, kW * sizeof(uint16_t));
      continue;
    }
    if (src_y != previous) {
      g_world->readRect(0, src_y, kSide, 1, source_row);
      previous = src_y;
    }
    for (int x = 0; x < kW; ++x) out[x] = source_row[((2 * x + 1) * kSide) / (2 * kW)];
  }
  g_world->setSwapBytes(swap);
}

void service_basemap() {
  if (g_state->ui.view() != satellite_ui::View::map) return;
  if (!g_world) {
    g_world = new (std::nothrow) LGFX_Sprite();
    if (g_world) {
      g_world->setPsram(true);
      g_world->setColorDepth(16);
      if (!g_world->createSprite(ft8::world_map::kMercatorSide, ft8::world_map::kMercatorSide)) {
        delete g_world;
        g_world = nullptr;
      }
    }
  }
  if (!g_basemap)
    g_basemap = static_cast<uint16_t*>(heap_caps_malloc(static_cast<size_t>(L::kMapImage.w) * L::kMapImage.h * 2,
                                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_world || !g_basemap) {
    free_basemap();
    set_map_note("LOW MEMORY - GRID ONLY");
    return;
  }
  // Observe the worker generation before drawing, so a publication racing draw() is seen on the next poll.
  const uint32_t revision = ft8::map_source::revision();
  const uint32_t ms = now_ms();
  if (!g_map_pending && revision == g_map_revision_seen) return;
  if (g_map_pending && revision == g_map_revision_seen && ms - g_map_poll_ms < kMapPollMs) return;
  g_map_poll_ms = ms;
  const ft8::map_source::Result result = ft8::map_source::draw(*g_world, false);
  if (result.state == ft8::map_source::State::pending) {
    g_map_pending = true;
    g_map_revision_seen = revision;
    if (!g_basemap_ready) set_map_note("LOADING WORLD");
    return;
  }
  g_map_pending = false;
  g_map_revision_seen = revision;
  if (result.state == ft8::map_source::State::ready) {
    remap_basemap();
    g_basemap_ready = true;
    g_frame.basemap = g_basemap;
    set_map_note(result.credit[0] ? result.credit : "Made with Natural Earth");
    ++g_basemap_version;
  } else if (!g_basemap_ready) {
    set_map_note(result.low_memory ? "LOW MEMORY - GRID ONLY" : "NO BASEMAP - GRID ONLY");
  }
}

// ---- painting

void sync_frame() {
  g_frame.model = &g_state->model;
  g_frame.ui = &g_state->ui;
  g_frame.utc_offset_minutes = g_hooks.utc_offset_minutes ? g_hooks.utc_offset_minutes() : 0;
  g_frame.receiver_ready = g_hooks.receiver_ready && g_hooks.receiver_ready();
  g_frame.sd_available = g_hooks.sd_available && g_hooks.sd_available();
}

void draw_header() {
  M5.Display.fillRect(0, 0, L::kScreenW, L::kHeaderH, TFT_BLACK);
  M5.Display.drawFastHLine(20, L::kHeaderH - 1, 1240, 0x2350);
  if (g_hooks.header_controls) g_hooks.header_controls();
}

void paint(bool force_whole) {
  sync_frame();
  g_state->ui.clamp(g_state->model);
  if (!g_canvas) {
    satellite_dashboard::paint(M5.Display, 0, g_frame);
  } else {
    satellite_dashboard::paint(*g_canvas, kRegionY, g_frame);
    acars_ui::DirtyRect rects[kMaxPushRects];
    size_t count = 0;
    bool whole = force_whole || !g_front || !g_front_valid;
    if (!whole) {
      bool overflow = false;
      count = acars_ui::diff_rects(static_cast<const uint16_t*>(g_front->getBuffer()),
                                   static_cast<const uint16_t*>(g_canvas->getBuffer()), L::kScreenW, kRegionH, rects,
                                   kMaxPushRects, &overflow);
      whole = overflow ||
              acars_ui::rect_area(rects, count) * 100 > static_cast<int64_t>(L::kScreenW) * kRegionH * kWholeFramePercent;
    }
    if (whole) {
      // A whole-sprite push is slow on the rotated panel (~0.8 s); draw the frame natively instead.
      satellite_dashboard::paint(M5.Display, 0, g_frame);
    } else {
      for (size_t i = 0; i < count; ++i) {
        M5.Display.setClipRect(rects[i].x, kRegionY + rects[i].y, rects[i].w, rects[i].h);
        g_canvas->pushSprite(0, kRegionY);
      }
      M5.Display.clearClipRect();
    }
    if (g_front) {
      std::swap(g_canvas, g_front);
      g_front_valid = true;
    }
  }
  g_drawn_ui = g_state->ui.revision();
  g_drawn_model = g_state->model.revision();
  g_drawn_spectrum = g_state->model.spectrum_revision();
  g_drawn_basemap = g_basemap_version;
  g_last_paint_ms = now_ms();
}

void redraw_all() {
  g_front_valid = false;
  draw_header();
  paint(true);
}

}  // namespace

void install(const Hooks& hooks) { g_hooks = hooks; }

void open() {
  if (!ensure_state()) return;
  g_state->ui.reset();
  load_settings();
  refresh_observer();
  g_last_observer_ms = now_ms();
  if (g_state->model.sats_with_elements() == 0) (void)load_from_sd(false);
  double now = 0;
  const bool clock = clock_now(&now);
  g_state->model.service(now, clock);
  g_canvas = make_canvas();
  if (g_canvas) g_front = make_canvas();   // optional: without it frames are drawn whole
  g_active = true;
  screens::begin_transition(screens::Id::satellite, now_ms());
  redraw_all();
  screens::finish_transition();
}

void close() {
  if (!g_active) return;
  g_active = false;
  if (g_state) {
    g_state->model.disarm();
    g_state->model.set_listening(false);
    apply_tune_request();   // hands the receiver back
    save_settings();
  }
  free_canvases();
  free_basemap();
}

void tick() {
  if (!g_active || !g_state) return;
  finish_fetch();
  const uint32_t ms = now_ms();
  if (ms - g_last_observer_ms >= kObserverRefreshMs) {
    g_last_observer_ms = ms;
    refresh_observer();
  }
  double now = 0;
  const bool clock = clock_now(&now);
  // Sub-second time for smooth Doppler: interpolate within the RTC second.
  static uint32_t s_epoch_ms = 0;
  static double s_epoch = 0;
  if (clock && now != s_epoch) {
    s_epoch = now;
    s_epoch_ms = ms;
  }
  const double precise = clock ? s_epoch + std::min<uint32_t>(ms - s_epoch_ms, 999u) / 1000.0 : 0.0;
  g_state->model.service(precise, clock);
  apply_tune_request();

  if (!screens::owns(screens::Id::satellite)) return;
  screens::note_visible_update(screens::Id::satellite);
  if (g_hooks.overlay_open && g_hooks.overlay_open()) return;   // the volume tray owns those pixels
  service_basemap();
  const bool ui_changed = g_drawn_ui != g_state->ui.revision() || g_drawn_basemap != g_basemap_version;
  const bool model_changed = g_drawn_model != g_state->model.revision();
  const bool spectrum_changed = g_state->ui.view() == satellite_ui::View::receive &&
                                g_drawn_spectrum != g_state->model.spectrum_revision();
  if (ui_changed) {
    paint(false);
  } else if ((model_changed && ms - g_last_paint_ms >= kTickPaintMs) ||
             (spectrum_changed && ms - g_last_paint_ms >= kSpectrumPaintMs)) {
    paint(false);
  }
}

void draw(bool static_panel) {
  if (!g_active || !g_state) return;
  if (static_panel) {
    redraw_all();   // after Settings / Visualizer / the volume tray
    return;
  }
  if (!screens::may_draw(screens::Id::satellite)) return;
  paint(false);
}

void touch(int32_t x, int32_t y) {
  if (!g_active || !g_state || y < L::kHeaderH) return;
  const satellite_ui::Action action = g_state->ui.touch(x, y, g_state->model);
  switch (action.kind) {
    case satellite_ui::ActionKind::update_elements: start_fetch(); break;
    case satellite_ui::ActionKind::load_elements_sd: (void)load_from_sd(true); break;
    case satellite_ui::ActionKind::changed: save_settings(); break;
    default: break;
  }
  apply_tune_request();
  paint(false);
}

bool active() { return g_active; }

bool wants_spectrum() {
  return g_active && g_state && g_state->model.listening() && g_state->ui.view() == satellite_ui::View::receive &&
         screens::owns(screens::Id::satellite);
}

void feed_spectrum(const float* levels_db, size_t bins, uint32_t rate_sps) {
  if (!g_active || !g_state) return;
  const uint32_t center = g_hooks.tuned_center ? g_hooks.tuned_center() : g_state->model.tuned_hz();
  g_state->model.feed_spectrum(levels_db, bins, rate_sps, center);
}

void describe(char* out, size_t size) {
  if (!out || size == 0) return;
  if (!g_state) {
    std::snprintf(out, size, "RTL_SAT_UI open=0");
    return;
  }
  const satellite::Model& m = g_state->model;
  const satellite::CatalogEntry* e = satellite::catalog_entry(m.selected_sat());
  double oldest = -1, newest = -1;
  (void)m.element_age_range(&oldest, &newest);
  std::snprintf(out, size,
                "RTL_SAT_UI open=%d view=%s clock=%d observer=%d sats=%u/%u passes=%u predicting=%d selected=%s "
                "listening=%d tuned_hz=%u doppler_hz=%.0f armed=%d oldest_elements_d=%.1f fetch=%u",
                g_active ? 1 : 0, satellite_ui::view_label(g_state->ui.view()), m.clock_valid() ? 1 : 0,
                m.observer_valid() ? 1 : 0, static_cast<unsigned>(m.sats_with_elements()),
                static_cast<unsigned>(m.sat_count()), static_cast<unsigned>(m.visible_pass_count()),
                m.predicting() ? 1 : 0, e ? e->short_name : "?", m.listening() ? 1 : 0,
                static_cast<unsigned>(m.tuned_hz()), m.doppler_shift_hz(), m.armed() ? 1 : 0, oldest,
                static_cast<unsigned>(g_frame.fetch));
}

}  // namespace orcsdr::satellite_app

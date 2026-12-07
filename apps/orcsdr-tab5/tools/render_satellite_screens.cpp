// Host render of the Satellite dashboard's six pages with the real M5GFX renderer (satellite_dashboard.cpp)
// into a 1280x720 LGFX_Sprite, written out as PNG. These are host renders for review, not Tab5 screenshots:
// the shared OrcSDR header (badge, status bar, home / mute / settings) is drawn by main.cpp on the device and is
// only outlined here, and the orbital elements are a fixed demo set, not live CelesTrak data.
//
// Build and run: tools/render-satellite-screens.sh [out_dir]
#include <M5GFX.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "ft8_world_data.hpp"
#include "satellite_catalog.hpp"
#include "satellite_dashboard.hpp"
#include "satellite_model.hpp"
#include "satellite_orbit.hpp"
#include "satellite_ui.hpp"

using namespace orcsdr;
using satellite::ElementSource;
using satellite_ui::View;

namespace {

// Demo element set (OMM CSV, epoch 2026-12-07 12:00 UTC). Orbit shapes are typical of each satellite; the angles
// are arbitrary, so the passes are plausible but are not the real passes for that day.
const char* kDemoElements =
    "OBJECT_NAME,OBJECT_ID,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,RA_OF_ASC_NODE,ARG_OF_PERICENTER,"
    "MEAN_ANOMALY,EPHEMERIS_TYPE,CLASSIFICATION_TYPE,NORAD_CAT_ID,ELEMENT_SET_NO,REV_AT_EPOCH,BSTAR,"
    "MEAN_MOTION_DOT,MEAN_MOTION_DDOT\n"
    "ISS (ZARYA),1998-067A,2026-12-07T12:00:00,15.50,.0004,51.64,110,80,20,0,U,25544,999,1,.00025,.00012,0\n"
    "SAUDISAT 1C (SO-50),2002-058C,2026-12-07T12:00:00,14.82,.0076,64.55,300,150,210,0,U,27607,999,1,.00005,0,0\n"
    "FOX-1B (AO-91),2017-073E,2026-12-07T12:00:00,14.87,.0215,97.65,20,250,110,0,U,43017,999,1,.00009,0,0\n"
    "DIWATA-2B (PO-101),2018-084H,2026-12-07T12:00:00,15.03,.0010,97.90,60,30,330,0,U,43678,999,1,.00008,0,0\n"
    "RS-44 (DOSAAF-85),2019-096E,2026-12-07T12:00:00,12.80,.0216,82.52,160,300,60,0,U,44909,999,1,.00001,0,0\n"
    "OSCAR 7 (AO-7),1974-089B,2026-12-07T12:00:00,12.54,.0012,101.98,250,90,270,0,U,7530,999,1,.00002,0,0\n"
    "FO-29 (JAS-2),1996-046B,2026-12-07T12:00:00,13.53,.0349,98.53,200,200,160,0,U,24278,999,1,.00001,0,0\n"
    "METEOR-M2 3,2023-091A,2026-12-07T12:00:00,14.24,.0004,98.70,330,100,260,0,U,57166,999,1,.00002,0,0\n"
    "METEOR-M2 4,2024-039A,2026-12-07T12:00:00,14.24,.0007,98.69,60,120,90,0,U,59051,999,1,.00002,0,0\n"
    "ASRTU-1 (AO-123),2024-149A,2026-12-07T12:00:00,15.20,.0012,97.40,40,80,280,0,U,60209,999,1,.00030,0,0\n"
    "TEVEL-2 (SO-131),2023-185D,2026-12-07T12:00:00,15.10,.0013,97.50,350,20,180,0,U,101101,999,1,.00020,0,0\n"
    "NOAA 19,2009-005A,2026-12-07T12:00:00,14.13,.0013,99.00,10,60,300,0,U,33591,999,1,.00006,0,0\n";

// Synthetic receiver frame: FFT-shifted dB levels with a noise floor and the downlink carrier at its Doppler offset.
void feed_demo_spectrum(satellite::Model& model, uint32_t seed) {
  constexpr size_t kBins = 2048;
  constexpr uint32_t kRate = 1024000;
  static float levels[kBins];
  uint32_t state = seed * 2654435761u + 1u;
  const double tuned = model.tuned_hz() ? model.tuned_hz() : 437800000.0;
  const double carrier = model.corrected_hz() > 0 ? model.corrected_hz() : tuned;
  for (size_t i = 0; i < kBins; ++i) {
    state = state * 1664525u + 1013904223u;
    const float noise = static_cast<float>((state >> 9) & 0x3ff) / 1023.0f * 5.0f - 2.5f;
    const double hz = tuned + (static_cast<double>(i) - kBins / 2.0) * kRate / kBins;
    const double off = (hz - carrier) / 6000.0;   // ~12 kHz FM signal
    const float signal = off * off < 1.0 ? static_cast<float>(26.0 * (1.0 - off * off)) : 0.0f;
    levels[i] = -98.0f + noise + signal - 3.0f * static_cast<float>(std::fabs(static_cast<double>(i) - kBins / 2.0) / kBins);
  }
  model.feed_spectrum(levels, kBins, kRate, static_cast<uint32_t>(tuned));
}

// Shared header stand-in: on the device main.cpp draws the Orc badge, "SATELLITE" and the status bar here.
void draw_header_stub(lgfx::LovyanGFX& g) {
  namespace L = satellite_ui::layout;
  g.fillRect(0, 0, L::kScreenW, satellite_dashboard::kRegionY, TFT_BLACK);
  g.setTextDatum(textdatum_t::middle_left);
  g.setFont(&fonts::DejaVu24);
  g.setTextColor(0x04ff, TFT_BLACK);
  g.drawString("SATELLITE", 24, 40);
  g.setFont(&fonts::DejaVu12);
  g.setTextColor(0x8410, TFT_BLACK);
  g.drawString("host render (M5GFX) - shared header drawn by main.cpp on the Tab5", 24, 76);
  g.drawRect(L::kStatusBar.x, L::kStatusBar.y, L::kStatusBar.w, L::kStatusBar.h, 0x2945);
  g.setTextDatum(textdatum_t::middle_center);
  g.drawString("status bar", L::kStatusBar.x + L::kStatusBar.w / 2, L::kStatusBar.y + L::kStatusBar.h / 2);
}

// Stand-in basemap for host renders. On the Tab5 the MAP page shows the shared map worker's firmware world (as
// FT8 does); that worker does not run on a host, so the coarse Natural Earth outline from ft8_world_data is filled
// here instead (even-odd scanline fill of the land rings, then country borders).
void build_host_basemap(uint16_t* out) {
  constexpr int kW = satellite_ui::layout::kMapImage.w, kH = satellite_ui::layout::kMapImage.h;
  constexpr uint16_t kWater = 0x0866, kLandFill = 0x2a87, kCoast = 0x4bae, kBorder = 0x31a9;
  lgfx::LGFX_Sprite map;
  map.setColorDepth(16);
  if (!map.createSprite(kW, kH)) return;
  map.fillScreen(kWater);
  const auto px = [](int16_t lon) { return (lon / 100.0 + 180.0) / 360.0 * kW; };
  const auto py = [](int16_t lat) { return (90.0 - lat / 100.0) / 180.0 * kH; };
  for (int y = 0; y < kH; ++y) {
    const double yc = y + 0.5;
    double xs[512];
    int count = 0;
    for (size_t s = 0; s < ft8::kWorldSegmentCount; ++s) {
      const ft8::WorldSegment& seg = ft8::kWorldSegments[s];
      if (seg.kind != 0) continue;
      for (uint16_t k = 0; k + 1 < seg.count && count < 510; ++k) {
        const int16_t* a = &ft8::kWorldPoints[2 * (seg.start + k)];
        const int16_t* b = &ft8::kWorldPoints[2 * (seg.start + k + 1)];
        const double y0 = py(a[1]), y1 = py(b[1]);
        if ((y0 <= yc) == (y1 <= yc)) continue;
        xs[count++] = px(a[0]) + (px(b[0]) - px(a[0])) * (yc - y0) / (y1 - y0);
      }
    }
    std::sort(xs, xs + count);
    for (int i = 0; i + 1 < count; i += 2)
      map.drawFastHLine(static_cast<int>(xs[i]), y, static_cast<int>(xs[i + 1]) - static_cast<int>(xs[i]) + 1, kLandFill);
  }
  for (size_t s = 0; s < ft8::kWorldSegmentCount; ++s) {
    const ft8::WorldSegment& seg = ft8::kWorldSegments[s];
    for (uint16_t k = 1; k < seg.count; ++k) {
      const int16_t* a = &ft8::kWorldPoints[2 * (seg.start + k - 1)];
      const int16_t* b = &ft8::kWorldPoints[2 * (seg.start + k)];
      if (std::abs(a[0] - b[0]) > 18000) continue;
      map.drawLine(static_cast<int>(px(a[0])), static_cast<int>(py(a[1])), static_cast<int>(px(b[0])),
                   static_cast<int>(py(b[1])), seg.kind == 0 ? kCoast : kBorder);
    }
  }
  map.setSwapBytes(true);
  map.readRect(0, 0, kW, kH, out);
}

bool write_png(lgfx::LGFX_Sprite& sprite, const std::string& path) {
  size_t length = 0;
  void* png = sprite.createPng(&length, 0, 0, sprite.width(), sprite.height());
  if (!png) return false;
  FILE* file = std::fopen(path.c_str(), "wb");
  const bool ok = file && std::fwrite(png, 1, length, file) == length;
  if (file) std::fclose(file);
  std::free(png);
  return ok;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string out_dir = argc > 1 ? argv[1] : ".";
  static satellite::Model model;
  static satellite_ui::Controller ui;
  ui.reset();

  // Eugene, Oregon (CN84).
  model.set_observer(satellite::Observer{44.05, -123.09, 130.0}, true);
  satellite::Settings settings = model.settings();
  model.set_settings(settings);

  double t = 0;
  if (!satellite::parse_iso8601_utc("2026-12-07T18:00:00", t)) return 1;
  const size_t loaded = model.load_elements(kDemoElements, std::strlen(kDemoElements), ElementSource::test, t);
  std::printf("demo elements joined: %zu\n", loaded);
  while (model.predicting()) model.service(t, true);

  // Find the first ISS pass that climbs above 35 degrees; arm the pass before it so the log has an entry.
  const int iss = satellite::match_catalog(25544, "ISS");
  size_t target = model.visible_pass_count();
  for (size_t i = 0; i < model.visible_pass_count(); ++i) {
    const auto& item = model.visible_pass(i);
    if (item.sat == iss && item.pass.max_elevation_deg > 35) { target = i; break; }
  }
  if (target == model.visible_pass_count()) {
    std::fprintf(stderr, "no high ISS pass in the demo window\n");
    return 1;
  }
  const double iss_aos = model.visible_pass(target).pass.aos_unix;
  const double iss_tca = model.visible_pass(target).pass.tca_unix;
  if (target > 0 && model.visible_pass(target - 1).pass.los_unix < iss_aos - 120) model.arm_pass(target - 1);

  // Run the clock up to just before the ISS pass so earlier passes land in the log.
  for (; t < iss_aos - 600; t += 5) {
    model.service(t, true);
    if (model.listening()) feed_demo_spectrum(model, static_cast<uint32_t>(t));
    (void)model.take_tune_request();
  }
  // Listen to the ISS through its pass up to two minutes after the peak (waterfall history, Doppler).
  model.disarm();
  model.select_sat(static_cast<uint8_t>(iss));
  model.set_listening(true);
  for (; t < iss_tca + 120; t += 2) {
    model.service(t, true);
    feed_demo_spectrum(model, static_cast<uint32_t>(t));
    (void)model.take_tune_request();
  }
  ui.clamp(model);

  satellite_dashboard::Frame frame;
  frame.model = &model;
  frame.ui = &ui;
  frame.utc_offset_minutes = -8 * 60;   // PST
  frame.receiver_ready = true;
  frame.sd_available = true;
  frame.fetch = satellite_dashboard::FetchState::ok;
  std::snprintf(frame.fetch_note, sizeof(frame.fetch_note), "Demo element set (host render)");
  static uint16_t basemap[satellite_ui::layout::kMapImage.w * satellite_ui::layout::kMapImage.h];
  build_host_basemap(basemap);
  frame.basemap = basemap;
  std::snprintf(frame.basemap_note, sizeof(frame.basemap_note), "Host basemap: Natural Earth outline");

  lgfx::LGFX_Sprite sprite;
  sprite.setColorDepth(16);
  if (!sprite.createSprite(satellite_ui::layout::kScreenW, satellite_ui::layout::kScreenH)) return 1;
  static const char* kNames[] = {"1-next", "2-passes", "3-track", "4-receive", "5-map", "6-data"};
  for (int v = 0; v < static_cast<int>(View::count); ++v) {
    ui.select_view(static_cast<View>(v));
    ui.clamp(model);
    sprite.fillScreen(TFT_BLACK);
    draw_header_stub(sprite);
    satellite_dashboard::paint(sprite, 0, frame);
    const std::string path = out_dir + "/satellite-" + kNames[v] + ".png";
    if (!write_png(sprite, path)) {
      std::fprintf(stderr, "could not write %s\n", path.c_str());
      return 1;
    }
    std::printf("wrote %s\n", path.c_str());
  }
  return 0;
}

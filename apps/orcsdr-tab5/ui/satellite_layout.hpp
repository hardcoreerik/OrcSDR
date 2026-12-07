#pragma once
// Satellite dashboard geometry on the Tab5's 1280 x 720 landscape display. Pure constants (no M5GFX) so the same
// rectangles drive drawing, touch hit-testing and the host tests. Zones follow the other six-tab dashboards (ACARS, FT8):
//
//   y   0..104  shared OrcSDR header (brand left, status-bar reserve x420..866, battery + buttons right)
//   y 110..150  context strip: selected satellite, element age, observer grid, UTC
//   y 158..638  content
//   y 646..720  six tabs, 213 px each
//
// Touch targets are >= 48 px tall except list rows (46 px), per the field-use guidance in
// docs/research/satellite-competitor-review.md (section 9).
#include <cstdint>

namespace orcsdr::satellite_ui {

enum class View : uint8_t { next, passes, track, receive, map, data, count };

namespace layout {

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
  constexpr bool contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
  constexpr bool intersects(const Rect& o) const { return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h; }
  constexpr bool inside(const Rect& o) const { return x >= o.x && y >= o.y && x + w <= o.x + o.w && y + h <= o.y + o.h; }
};

constexpr int kScreenW = 1280;
constexpr int kScreenH = 720;
constexpr int kHeaderH = 104;
constexpr Rect kStatusBar{420, 12, 446, 54};   // mirrors audio_header::kStatusBar* (static_assert in the renderer)
constexpr Rect kContext{20, 110, 1240, 40};
constexpr Rect kContent{20, 158, 1240, 480};
constexpr int kTabsY = 646;
constexpr int kTabCount = 6;
constexpr Rect tab(int i) { return {i * 213, kTabsY, i == kTabCount - 1 ? 1280 - 5 * 213 : 213, 74}; }

// ---- NEXT: hero countdown, up-next list, 12-hour timeline
constexpr Rect kNextHero{20, 158, 800, 300};
constexpr Rect kNextTrack{44, 390, 240, 54};
constexpr Rect kNextArm{300, 390, 300, 54};
constexpr Rect kNextList{836, 158, 424, 300};
constexpr Rect next_row(int i) { return {844, 204 + i * 62, 408, 58}; }
constexpr int kNextRows = 4;
constexpr Rect kTimeline{20, 470, 1240, 168};
constexpr Rect kTimelinePlot{60, 516, 1170, 84};

// ---- PASSES: filters, list, selected-pass preview
constexpr Rect kFilters{20, 158, 1240, 56};
// ALL + five categories, each sized to its label.
constexpr int kCategoryX[] = {28, 104, 234, 310, 380, 492};
constexpr int kCategoryW[] = {70, 124, 70, 64, 106, 112};
constexpr Rect category_chip(int i) { return {kCategoryX[i], 162, kCategoryW[i], 48}; }
constexpr int kCategoryChips = 6;
constexpr Rect min_el_chip(int i) { return {620 + i * 84, 162, 78, 48}; }      // 0 / 10 / 30 degrees
constexpr int kMinElChips = 3;
constexpr Rect kFavChip{880, 162, 180, 48};
constexpr Rect kWindowChip{1066, 162, 186, 48};
constexpr Rect kPassList{20, 222, 800, 416};
constexpr int kPassRows = 7;
constexpr Rect pass_row(int i) { return {28, 266 + i * 46, 784, 46}; }
constexpr Rect kPassUp{660, 228, 70, 34};
constexpr Rect kPassDown{738, 228, 70, 34};
constexpr Rect kPassDetail{836, 222, 424, 416};
constexpr int kPreviewCx = 1048, kPreviewCy = 400, kPreviewR = 118;
constexpr Rect kDetailTrack{852, 574, 190, 54};
constexpr Rect kDetailArm{1054, 574, 190, 54};

// ---- TRACK: polar plot and antenna-holding numbers
constexpr Rect kPolarCard{20, 158, 500, 480};
constexpr int kPolarCx = 270, kPolarCy = 404, kPolarR = 206;
constexpr Rect kTrackBig{536, 158, 724, 210};
constexpr Rect track_tile(int i) { return {536 + (i % 3) * 244, 380 + (i / 3) * 132, 236, 124}; }
constexpr int kTrackTiles = 6;

// ---- RECEIVE: Doppler-following spectrum / waterfall, transmitter chips, receiver panel
constexpr Rect kRxScope{20, 158, 860, 402};
constexpr Rect kRxSpectrum{30, 192, 840, 130};
constexpr Rect kRxWaterfall{30, 326, 840, 200};
constexpr Rect kRxTxBar{20, 568, 860, 70};
constexpr Rect tx_chip(int i) { return {28 + i * 212, 576, 204, 54}; }
constexpr int kTxChips = 4;
constexpr Rect kRxPanel{896, 158, 364, 480};
constexpr Rect kRxListen{912, 470, 332, 58};
constexpr Rect kRxDoppler{912, 538, 196, 52};
constexpr Rect kRxArm{1116, 538, 128, 52};

// ---- MAP: equirectangular world with ground track and footprint
constexpr Rect kMapCard{20, 158, 1000, 480};
constexpr Rect kMapPlot{40, 162, 960, 472};   // 2:1 aside from 8 px of header/footer room
// The equirectangular world inside the map card (exactly 2:1); a basemap supplied to the renderer has this size.
constexpr Rect kMapImage{48, 162, 944, 472};
constexpr Rect kMapInfo{1036, 158, 224, 480};

// ---- DATA: catalog, orbit data, pass log
constexpr Rect kCatalog{20, 158, 640, 480};
constexpr int kCatalogRows = 8;
constexpr Rect catalog_row(int i) { return {28, 204 + i * 50, 624, 48}; }
constexpr Rect catalog_star(int i) { return {596, 204 + i * 50, 56, 48}; }
constexpr Rect kCatalogUp{502, 164, 70, 34};
constexpr Rect kCatalogDown{580, 164, 70, 34};
constexpr Rect kElements{676, 158, 584, 238};
constexpr Rect kUpdateNet{692, 330, 270, 54};
constexpr Rect kLoadSd{974, 330, 270, 54};
constexpr Rect kLog{676, 404, 584, 234};
constexpr int kLogRows = 4;

}  // namespace layout
}  // namespace orcsdr::satellite_ui

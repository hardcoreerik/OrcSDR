// Host test for the CoreP4X 480x480 Wi-Fi analysis geometry (pure headers, no M5GFX).
// Build: g++ -std=c++20 -Wall -Wextra -Werror -I apps/orcsdr-tab5/ui apps/orcsdr-tab5/tests/rf24_compact_layout_tests.cpp
#include "rf24_compact_layout.hpp"

#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>

using orcsdr::cui::Rect;
using namespace orcsdr::rf24::layout;

static bool within(const Rect& o, const Rect& r) {
  return r.x >= o.x && r.y >= o.y && r.x + r.w <= o.x + o.w && r.y + r.h <= o.y + o.h;
}

static void check(const char* page, std::vector<Rect> rects, size_t targets) {
  rects.insert(rects.begin(), kRescan);   // on every tab
  rects.push_back(kState);
  ++targets;
  for (size_t i = 0; i < rects.size(); ++i) {
    const Rect& a = rects[i];
    const bool ok = a.x >= 0 && a.x + a.w <= 480 && a.y >= orcsdr::cui::kHeaderH && a.y + a.h <= orcsdr::cui::kTabsY &&
                    (i >= targets || (a.w >= orcsdr::cui::kMinTarget && a.h >= orcsdr::cui::kMinTarget));
    if (!ok) std::printf("%s: bad rect %d,%d %dx%d\n", page, a.x, a.y, a.w, a.h);
    assert(ok);
    for (size_t j = i + 1; j < rects.size(); ++j) {
      if (a.intersects(rects[j])) std::printf("%s: %d,%d overlaps %d,%d\n", page, a.x, a.y, rects[j].x, rects[j].y);
      assert(!a.intersects(rects[j]));
    }
  }
}

int main() {
  check("overview", {kStatus, kHistogram, kTop}, 0);
  for (int i = 0; i < kTopRows; ++i) {
    assert(within(kTop, top_row(i)));
    if (i) assert(!top_row(i).intersects(top_row(i - 1)));
  }
  int right = kTop.x;
  for (const Column& c : kTopColumns) {
    assert(c.x >= right && c.x + c.w <= kTop.x + kTop.w);
    right = c.x + c.w;
  }
  for (int seen = 1; seen <= kChannels; ++seen)
    for (int i = 0; i < seen; ++i) {
      const Rect r = histogram_bar(i, seen);
      assert(within(kHistogram, r) && r.w >= 12);
      if (i) assert(!r.intersects(histogram_bar(i - 1, seen)));
    }

  check("channels", {kPlot, kPlotLabels, kOverlapTitle, kOverlapBars}, 0);
  for (const Rect& r : {kPlot, kPlotLabels, kOverlapTitle, kOverlapBars}) assert(within(kLandscape, r));
  assert(channel_x(1) - 8 >= kPlot.x && channel_x(kChannels) + 8 <= kPlot.x + kPlot.w);
  for (int n = 1; n <= kMaxAps; ++n) {
    assert(ap_pitch(n) >= 12);
    assert(ap_row_y(n - 1, n) + ap_pitch(n) <= kPlot.y + kPlot.h);
  }
  assert(footprint(6, 0).low == 4 && footprint(6, 0).high == 8);
  assert(footprint(6, 4).low == 4 && footprint(6, 4).high == 12);
  assert(footprint(6, -4).low == 0 && footprint(6, -4).high == 8);

  std::vector<Rect> devices{kPrev, kNext, kPager};
  for (int i = 0; i < kDeviceRows; ++i) devices.push_back(device_row(i));
  check("devices", devices, 2);
  for (const Rect& r : devices) assert(within(kDevices, r));
  assert(device_pages(0) == 1 && device_pages(5) == 1 && device_pages(6) == 2 && device_pages(kMaxAps) == 4);

  check("settings", {kConnectivity}, 1);
  assert(within(kInfo, kConnectivity));
  std::puts("rf24_compact_layout_tests OK");
}

#pragma once

#include <cstddef>
#include <cstdint>

// Pure 480x480 geometry for the CoreP4X compact home. No M5GFX/ESP-IDF
// headers: drawing and touch both consume this, and the host test
// (tests/compact_home_layout_tests.cpp) asserts it without hardware.
// Launcher = big-tile grid, 8 tiles/page (Erik decision 2026-12-21).
namespace orcsdr::compact_layout {

constexpr int kScreenW = 480;
constexpr int kScreenH = 480;
constexpr int kMargin = 12;
constexpr int kContentW = kScreenW - 2 * kMargin;  // 456
constexpr int kMinTarget = 44;

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
  constexpr bool contains(int px, int py) const {
    return px >= x && px < x + w && py >= y && py < y + h;
  }
  constexpr bool inside_screen() const {
    return x >= 0 && y >= 0 && x + w <= kScreenW && y + h <= kScreenH && w > 0 &&
           h > 0;
  }
  constexpr bool intersects(const Rect& o) const {
    return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h;
  }
  constexpr int cx() const { return x + w / 2; }
  constexpr int cy() const { return y + h / 2; }
};

enum class Page : uint8_t { receiver, dashboards, pending, keypad, bias_confirm, data };

enum class Target : uint8_t {
  none,
  freq_readout,     // receiver: tap readout -> keypad
  span_down,
  step_down,
  step_up,
  span_up,
  dashboards_open,
  gain_cycle,       // tap cycles AUTO -> gain steps -> AUTO
  home_button,      // header Home, shown for consistency with every other screen
  settings_open,    // header gear
  speaker,          // header speaker; the shared volume tray takes this tap before Home sees it
  bias_open,
  tile,             // index via tile_at()
  launcher_prev,
  launcher_next,
  launcher_back,
  pending_back,
  keypad_digit,     // index via keypad_key_at(): 0-9 digits, 10='.', 11=backspace
  keypad_unit,      // MHz/kHz entry-unit toggle
  keypad_tune,
  keypad_cancel,
  bias_confirm_on,
  bias_confirm_off,
  bias_cancel,
  data_home,        // data page footer: back to the receiver
  data_page,        // next page of rows (wraps to the top)
  data_action0,
  data_action1,
  data_action2,
  waterfall_palette,
  waterfall_speed,
  plot_tune,  // tap on the spectrum or waterfall: tune there
};

// Receiver page regions (header <= 48 px per the compact design).
constexpr Rect kHeader{kMargin, 4, kContentW, 44};
constexpr Rect kStatusLine{kMargin, 50, kContentW, 44};
constexpr Rect kSpectrum{kMargin, 100, kContentW, 104};
constexpr Rect kWaterfall{kMargin, 208, kContentW, 68};
constexpr Rect kFreqReadout{kMargin, 280, kContentW, 56};
// Tune row: [<< SPAN] [< STEP] [STEP >] [SPAN >>]
constexpr int kTuneRowY = 342;
constexpr int kTuneRowH = 56;
constexpr int kTuneBtnW = (kContentW - 3 * 8) / 4;  // 108
constexpr Rect tune_button(int index) {
  return {kMargin + index * (kTuneBtnW + 8), kTuneRowY, kTuneBtnW, kTuneRowH};
}
// Header buttons, at the shared dashboard header's positions (dashboard_audio_control.cpp).
constexpr Rect kHomeBtn{300, 2, 54, 44};
constexpr Rect kSpeakerBtn{360, 2, 54, 44};
constexpr Rect kSettingsBtn{420, 2, 54, 44};
// Bottom bar: [Dashboards] [Gain] [Palette] [Speed]
constexpr int kBottomY = 404;
constexpr int kBottomH = 60;
constexpr Rect kDashboardsBtn{kMargin, kBottomY, 128, kBottomH};
constexpr Rect kGainBtn{kMargin + 136, kBottomY, 108, kBottomH};
constexpr Rect kPaletteBtn{kMargin + 252, kBottomY, 108, kBottomH};
constexpr Rect kSpeedBtn{kMargin + 368, kBottomY, 88, kBottomH};
// Bias chip overlays the readout's right end (mode-pill spot) when bias is
// available (44 px target; tap_target checks it before the readout).
constexpr Rect kBiasChip{kScreenW - kMargin - 88, 286, 88, 44};
constexpr Rect kModePill{kScreenW - kMargin - 88, 286, 88, 44};

// Dashboard launcher: header, 2x4 big-tile grid, page dots, footer.
constexpr Rect kLauncherHeader{kMargin, 4, kContentW, 44};
constexpr int kTilesPerPage = 8;
constexpr int kTileY = 56;
constexpr int kTileW = (kContentW - 8) / 2;  // 224
constexpr int kTileH = 76;
constexpr int kTileGap = 8;
constexpr Rect tile(int index) {  // 0..7, row-major
  const int col = index % 2;
  const int row = index / 2;
  return {kMargin + col * (kTileW + kTileGap),
          kTileY + row * (kTileH + kTileGap), kTileW, kTileH};
}
constexpr int kLauncherFooterY = 404;
constexpr int kLauncherBtnW = 146;
constexpr Rect kLauncherBackBtn{kMargin, kLauncherFooterY, kLauncherBtnW, 60};
constexpr Rect kLauncherPrevBtn{kMargin + 155, kLauncherFooterY,
                                kLauncherBtnW, 60};
constexpr Rect kLauncherNextBtn{kMargin + 310, kLauncherFooterY,
                                kLauncherBtnW, 60};
constexpr int tile_page_count(int entries) {
  return entries <= 0 ? 1
                      : (entries + kTilesPerPage - 1) / kTilesPerPage;
}

// Pending page.
constexpr Rect kPendingTitle{kMargin, 96, kContentW, 56};
constexpr Rect kPendingBody{kMargin, 164, kContentW, 120};
constexpr Rect kPendingBackBtn{80, 368, 320, 72};

// Keypad page: header, entry field, 3x4 grid, Cancel | unit | TUNE.
constexpr Rect kKeypadHeader{kMargin, 4, kContentW, 44};
constexpr Rect kKeypadReadout{kMargin, 56, kContentW, 72};
constexpr int kKeypadGridY = 136;
constexpr int kKeypadKeyW = (kContentW - 2 * 8) / 3;  // 146
constexpr int kKeypadKeyH = 56;
constexpr int kKeypadKeyGap = 8;
constexpr Rect keypad_key(int index) {  // 0..11, row-major
  const int col = index % 3;
  const int row = index / 3;
  return {kMargin + col * (kKeypadKeyW + kKeypadKeyGap),
          kKeypadGridY + row * (kKeypadKeyH + kKeypadKeyGap), kKeypadKeyW,
          kKeypadKeyH};
}
constexpr int kKeypadFooterY = 392;
constexpr Rect kKeypadCancelBtn{kMargin, kKeypadFooterY, 146, 64};
constexpr Rect kKeypadUnitBtn{kMargin + 155, kKeypadFooterY, 146, 64};
constexpr Rect kKeypadTuneBtn{kMargin + 310, kKeypadFooterY, 146, 64};

// Data page (compact_dash): header, 3 status lines, 5 list rows, 5 footer buttons.
constexpr Rect kDataHeader{kMargin, 4, kContentW, 44};
constexpr Rect kDataStatus{kMargin, 52, kContentW, 72};
constexpr int kDataStatLineH = 24;
constexpr int kDataRowsY = 128;
constexpr int kDataRowH = 52;
constexpr int kDataVisibleRows = 5;
constexpr Rect kDataList{kMargin, kDataRowsY, kContentW, kDataRowH * kDataVisibleRows};
constexpr Rect data_row(int index) {
  return {kMargin, kDataRowsY + index * kDataRowH, kContentW, kDataRowH};
}
constexpr int kDataFooterY = 404;
constexpr int kDataBtnW = 84;
constexpr int kDataBtnGap = 9;
constexpr Rect data_button(int index) {  // 0 Home, 1 Page, 2..4 Actions 1-3
  return {kMargin + index * (kDataBtnW + kDataBtnGap), kDataFooterY, kDataBtnW, 60};
}

// Bias confirm page.
constexpr Rect kBiasTitle{kMargin, 72, kContentW, 56};
constexpr Rect kBiasBody{kMargin, 140, kContentW, 96};
constexpr Rect kBiasOnBtn{kMargin, 264, 216, 72};
constexpr Rect kBiasOffBtn{kMargin + 240, 264, 216, 72};
constexpr Rect kBiasCancelBtn{80, 368, 320, 64};

// Frequency under a plot tap: the centre column is the tuned frequency, the edges half a span away.
constexpr uint32_t plot_frequency(int x, uint32_t center_hz, uint32_t span_hz) {
  const int64_t hz = static_cast<int64_t>(center_hz) +
                     static_cast<int64_t>(x - kSpectrum.x) * span_hz / kSpectrum.w - span_hz / 2;
  return hz > 0 ? static_cast<uint32_t>(hz) : 0;
}

constexpr int tile_at(int x, int y) {
  for (int i = 0; i < kTilesPerPage; ++i)
    if (tile(i).contains(x, y)) return i;
  return -1;
}
constexpr int keypad_key_at(int x, int y) {
  for (int i = 0; i < 12; ++i)
    if (keypad_key(i).contains(x, y)) return i;
  return -1;
}

constexpr Target tap_target(Page page, int x, int y) {
  switch (page) {
    case Page::receiver:
      if (kBiasChip.contains(x, y)) return Target::bias_open;
      if (kPaletteBtn.contains(x, y)) return Target::waterfall_palette;
      if (kSpeedBtn.contains(x, y)) return Target::waterfall_speed;
      if (kFreqReadout.contains(x, y)) return Target::freq_readout;
      if (kSpectrum.contains(x, y) || kWaterfall.contains(x, y)) return Target::plot_tune;
      if (tune_button(0).contains(x, y)) return Target::span_down;
      if (tune_button(1).contains(x, y)) return Target::step_down;
      if (tune_button(2).contains(x, y)) return Target::step_up;
      if (tune_button(3).contains(x, y)) return Target::span_up;
      if (kDashboardsBtn.contains(x, y)) return Target::dashboards_open;
      if (kGainBtn.contains(x, y)) return Target::gain_cycle;
      if (kHomeBtn.contains(x, y)) return Target::home_button;
      if (kSettingsBtn.contains(x, y)) return Target::settings_open;
      if (kSpeakerBtn.contains(x, y)) return Target::speaker;
      return Target::none;
    case Page::dashboards:
      if (tile_at(x, y) >= 0) return Target::tile;
      if (kLauncherPrevBtn.contains(x, y)) return Target::launcher_prev;
      if (kLauncherNextBtn.contains(x, y)) return Target::launcher_next;
      if (kLauncherBackBtn.contains(x, y)) return Target::launcher_back;
      return Target::none;
    case Page::pending:
      return kPendingBackBtn.contains(x, y) ? Target::pending_back
                                            : Target::none;
    case Page::keypad:
      if (keypad_key_at(x, y) >= 0) return Target::keypad_digit;
      if (kKeypadTuneBtn.contains(x, y)) return Target::keypad_tune;
      if (kKeypadUnitBtn.contains(x, y)) return Target::keypad_unit;
      if (kKeypadCancelBtn.contains(x, y)) return Target::keypad_cancel;
      return Target::none;
    case Page::data:
      if (data_button(0).contains(x, y)) return Target::data_home;
      if (data_button(1).contains(x, y)) return Target::data_page;
      if (data_button(2).contains(x, y)) return Target::data_action0;
      if (data_button(3).contains(x, y)) return Target::data_action1;
      if (data_button(4).contains(x, y)) return Target::data_action2;
      return Target::none;
    case Page::bias_confirm:
      if (kBiasOnBtn.contains(x, y)) return Target::bias_confirm_on;
      if (kBiasOffBtn.contains(x, y)) return Target::bias_confirm_off;
      if (kBiasCancelBtn.contains(x, y)) return Target::bias_cancel;
      return Target::none;
  }
  return Target::none;
}

// Interactive rects per page, for overlap/target-size assertions.
constexpr size_t collect_rects(Page page, Rect* out, size_t capacity) {
  size_t n = 0;
  const auto add = [&](Rect r) {
    if (n < capacity) out[n] = r;
    ++n;
  };
  switch (page) {
    case Page::receiver:
      add(kFreqReadout);
      add(kPaletteBtn);
      add(kSpeedBtn);
      for (int i = 0; i < 4; ++i) add(tune_button(i));
      add(kDashboardsBtn);
      add(kGainBtn);
      add(kHomeBtn);
      add(kSpeakerBtn);
      add(kSettingsBtn);
      break;
    case Page::dashboards:
      for (int i = 0; i < kTilesPerPage; ++i) add(tile(i));
      add(kLauncherBackBtn);
      add(kLauncherPrevBtn);
      add(kLauncherNextBtn);
      break;
    case Page::pending:
      add(kPendingBackBtn);
      break;
    case Page::keypad:
      for (int i = 0; i < 12; ++i) add(keypad_key(i));
      add(kKeypadCancelBtn);
      add(kKeypadUnitBtn);
      add(kKeypadTuneBtn);
      break;
    case Page::data:
      for (int i = 0; i < 5; ++i) add(data_button(i));
      break;
    case Page::bias_confirm:
      add(kBiasOnBtn);
      add(kBiasOffBtn);
      add(kBiasCancelBtn);
      break;
  }
  return n;
}

}  // namespace orcsdr::compact_layout

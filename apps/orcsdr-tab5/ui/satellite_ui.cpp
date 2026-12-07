#include "satellite_ui.hpp"

#include <algorithm>

namespace orcsdr::satellite_ui {

using satellite::Category;
using satellite::Model;
using satellite::Settings;
namespace L = layout;

namespace {

constexpr uint8_t kMinElValues[L::kMinElChips] = {0, 10, 30};

Action changed() { return Action{ActionKind::changed}; }

}  // namespace

const char* view_label(View view) {
  switch (view) {
    case View::next: return "NEXT";
    case View::passes: return "PASSES";
    case View::track: return "TRACK";
    case View::receive: return "RECEIVE";
    case View::map: return "MAP";
    case View::data: return "DATA";
    default: return "";
  }
}

void Controller::reset() {
  view_ = View::next;
  pass_offset_ = selected_pass_ = catalog_offset_ = 0;
  bump();
}

void Controller::select_view(View view) {
  if (view >= View::count || view == view_) return;
  view_ = view;
  bump();
}

void Controller::clamp(const Model& model) {
  const size_t passes = model.visible_pass_count();
  if (selected_pass_ >= passes) selected_pass_ = passes ? passes - 1 : 0;
  const size_t max_offset = passes > L::kPassRows ? passes - L::kPassRows : 0;
  pass_offset_ = std::min(pass_offset_, max_offset);
  const size_t sats = model.sat_count();
  const size_t max_catalog = sats > L::kCatalogRows ? sats - L::kCatalogRows : 0;
  catalog_offset_ = std::min(catalog_offset_, max_catalog);
}

Action Controller::touch(int32_t x, int32_t y, Model& model) {
  if (y < L::kHeaderH) return {};
  for (int i = 0; i < L::kTabCount; ++i) {
    if (!L::tab(i).contains(x, y)) continue;
    const View before = view_;
    select_view(static_cast<View>(i));
    return before == view_ ? Action{} : changed();
  }
  clamp(model);
  switch (view_) {
    case View::next: return touch_next(x, y, model);
    case View::passes: return touch_passes(x, y, model);
    case View::receive: return touch_receive(x, y, model);
    case View::data: return touch_data(x, y, model);
    default: return {};
  }
}

Action Controller::touch_next(int x, int y, Model& model) {
  const int next = model.next_pass_index();
  if (next >= 0 && L::kNextTrack.contains(x, y)) {
    model.select_sat(model.visible_pass(static_cast<size_t>(next)).sat);
    select_view(View::track);
    return changed();
  }
  if (next >= 0 && L::kNextArm.contains(x, y)) {
    const auto& item = model.visible_pass(static_cast<size_t>(next));
    if (model.armed() && model.armed_sat() == item.sat && model.armed_aos() == item.pass.aos_unix)
      model.disarm();
    else
      model.arm_pass(static_cast<size_t>(next));
    return changed();
  }
  for (int i = 0; i < L::kNextRows; ++i) {
    const size_t index = static_cast<size_t>(i) + 1;   // row 0 lists the pass after the hero
    if (!L::next_row(i).contains(x, y) || index >= model.visible_pass_count()) continue;
    selected_pass_ = index;
    pass_offset_ = index >= L::kPassRows ? index - L::kPassRows + 1 : 0;
    model.select_sat(model.visible_pass(index).sat);
    select_view(View::passes);
    return changed();
  }
  return {};
}

Action Controller::touch_passes(int x, int y, Model& model) {
  Settings s = model.settings();
  for (int i = 0; i < L::kCategoryChips; ++i) {
    if (!L::category_chip(i).contains(x, y)) continue;
    s.category = i == 0 ? static_cast<uint8_t>(Category::count) : static_cast<uint8_t>(i - 1);
    model.set_settings(s);
    selected_pass_ = pass_offset_ = 0;
    bump();
    return changed();
  }
  for (int i = 0; i < L::kMinElChips; ++i) {
    if (!L::min_el_chip(i).contains(x, y)) continue;
    s.min_peak_deg = kMinElValues[i];
    model.set_settings(s);
    selected_pass_ = pass_offset_ = 0;
    bump();
    return changed();
  }
  if (L::kFavChip.contains(x, y)) {
    s.favourites_only = !s.favourites_only;
    model.set_settings(s);
    selected_pass_ = pass_offset_ = 0;
    bump();
    return changed();
  }
  if (L::kWindowChip.contains(x, y)) {
    s.window_hours = s.window_hours == 12 ? 24 : s.window_hours == 24 ? 48 : 12;
    model.set_settings(s);
    bump();
    return changed();
  }
  const size_t count = model.visible_pass_count();
  if (L::kPassUp.contains(x, y)) {
    pass_offset_ = pass_offset_ > L::kPassRows ? pass_offset_ - L::kPassRows : 0;
    bump();
    return changed();
  }
  if (L::kPassDown.contains(x, y)) {
    if (pass_offset_ + L::kPassRows < count) pass_offset_ += L::kPassRows;
    clamp(model);
    bump();
    return changed();
  }
  for (int i = 0; i < L::kPassRows; ++i) {
    const size_t index = pass_offset_ + static_cast<size_t>(i);
    if (!L::pass_row(i).contains(x, y) || index >= count) continue;
    selected_pass_ = index;
    model.select_sat(model.visible_pass(index).sat);
    bump();
    return changed();
  }
  if (selected_pass_ < count && L::kDetailTrack.contains(x, y)) {
    model.select_sat(model.visible_pass(selected_pass_).sat);
    select_view(View::track);
    return changed();
  }
  if (selected_pass_ < count && L::kDetailArm.contains(x, y)) {
    const auto& item = model.visible_pass(selected_pass_);
    if (model.armed() && model.armed_sat() == item.sat && model.armed_aos() == item.pass.aos_unix)
      model.disarm();
    else
      model.arm_pass(selected_pass_);
    return changed();
  }
  return {};
}

Action Controller::touch_receive(int x, int y, Model& model) {
  const auto* entry = satellite::catalog_entry(model.selected_sat());
  if (entry) {
    for (int i = 0; i < L::kTxChips && i < entry->transmitter_count; ++i) {
      if (!L::tx_chip(i).contains(x, y)) continue;
      model.select_transmitter(static_cast<uint8_t>(i));
      return changed();
    }
  }
  if (L::kRxListen.contains(x, y)) {
    const auto* tx = model.current_transmitter();
    if (!model.listening() && (!tx || tx->handling == satellite::Handling::not_receivable)) return {};
    model.set_listening(!model.listening());
    return changed();
  }
  if (L::kRxDoppler.contains(x, y)) {
    Settings s = model.settings();
    s.doppler = !s.doppler;
    model.set_settings(s);
    return changed();
  }
  if (L::kRxArm.contains(x, y)) {
    if (model.armed()) {
      model.disarm();
      return changed();
    }
    // Arm the selected satellite's next visible pass.
    for (size_t i = 0; i < model.visible_pass_count(); ++i) {
      if (model.visible_pass(i).sat != model.selected_sat()) continue;
      model.arm_pass(i);
      return changed();
    }
  }
  return {};
}

Action Controller::touch_data(int x, int y, Model& model) {
  if (L::kUpdateNet.contains(x, y)) return Action{ActionKind::update_elements};
  if (L::kLoadSd.contains(x, y)) return Action{ActionKind::load_elements_sd};
  if (L::kCatalogUp.contains(x, y)) {
    catalog_offset_ = catalog_offset_ > L::kCatalogRows ? catalog_offset_ - L::kCatalogRows : 0;
    bump();
    return changed();
  }
  if (L::kCatalogDown.contains(x, y)) {
    catalog_offset_ += L::kCatalogRows;
    clamp(model);
    bump();
    return changed();
  }
  for (int i = 0; i < L::kCatalogRows; ++i) {
    const size_t index = catalog_offset_ + static_cast<size_t>(i);
    if (index >= model.sat_count()) break;
    if (L::catalog_star(i).contains(x, y)) {
      model.toggle_favourite(static_cast<uint8_t>(index));
      return changed();
    }
    if (L::catalog_row(i).contains(x, y)) {
      model.select_sat(static_cast<uint8_t>(index));
      return changed();
    }
  }
  return {};
}

bool ui_self_check() {
  // Every tab and control lies inside the screen, below the header, and controls on one page never overlap.
  for (int i = 0; i < L::kTabCount; ++i)
    if (!L::tab(i).inside({0, 0, L::kScreenW, L::kScreenH})) return false;
  const L::Rect content{0, L::kHeaderH, L::kScreenW, L::kTabsY - L::kHeaderH};
  const L::Rect controls[] = {L::kNextTrack, L::kNextArm, L::kPassUp, L::kPassDown, L::kDetailTrack,
                              L::kDetailArm, L::kRxListen, L::kRxDoppler, L::kRxArm, L::kUpdateNet,
                              L::kLoadSd, L::kCatalogUp, L::kCatalogDown, L::kFavChip, L::kWindowChip};
  for (const auto& r : controls)
    if (!r.inside(content) || r.intersects(L::kStatusBar)) return false;
  if (L::kNextTrack.intersects(L::kNextArm) || L::kRxDoppler.intersects(L::kRxArm) ||
      L::kUpdateNet.intersects(L::kLoadSd) || L::kFavChip.intersects(L::kWindowChip))
    return false;
  for (int i = 0; i + 1 < L::kCategoryChips; ++i)
    if (L::category_chip(i).intersects(L::category_chip(i + 1))) return false;
  if (L::category_chip(L::kCategoryChips - 1).intersects(L::min_el_chip(0))) return false;
  if (L::min_el_chip(L::kMinElChips - 1).intersects(L::kFavChip)) return false;
  for (int i = 0; i < L::kPassRows; ++i)
    if (!L::pass_row(i).inside(L::kPassList)) return false;
  for (int i = 0; i < L::kCatalogRows; ++i)
    if (!L::catalog_row(i).inside(L::kCatalog)) return false;
  return L::kMapPlot.inside(L::kMapCard) && L::kRxSpectrum.inside(L::kRxScope) &&
         L::kRxWaterfall.inside(L::kRxScope) && !L::kRxSpectrum.intersects(L::kRxWaterfall);
}

}  // namespace orcsdr::satellite_ui

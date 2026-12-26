// Touch handling of the 480x480 pager dashboard. Included by pocsag_dashboard.cpp in namespace orcsdr::pocsag.
// Every tap that is not answered by a repaint at once is outlined until the next snapshot carries its result.

namespace {

void show_view(View v) {
  g_popup = PopupMode::none;
  g_popup_channel_hz = 0;
  g_info_open = false;
  g_clear_confirm_until_ms = 0;
  if (v == View::channels) g_channels_page = 0;
  reset_subpages();
  g_view = v;
  redraw_page();
}

// For actions the caller carries out: outline the control and have the next update repaint the page.
Action request(const Rect& r, Action action) {
  ack(r);
  g_drawn_revision = live_snapshot().revision - 1u;
  return action;
}

Action edit_text(TextEditTarget target, const char* title, const char* value, size_t limit) {
  g_text_edit = target;
  text_editor::begin(title, value, limit, false, "SAVE");
  text_editor::draw();
  return Action::none;
}

void close_popup() {
  g_popup = PopupMode::none;
  g_popup_channel_hz = 0;
  redraw_content();
}

void show_all_or_first_page() {
  g_pages_page = 0;
  g_pages_selected = 0;
  g_pages_pinned_id = 0;
}

Action info_touch(int32_t x, int32_t y) {
  if (on(guide_button(0), x, y)) {
    if (g_guide_second) g_guide_second = false;
    else if (g_info_page > 0) { --g_info_page; g_guide_second = true; }
  } else if (on(guide_button(1), x, y)) {
    if (!g_guide_second) g_guide_second = true;
    else if (g_info_page + 1 < kInfoPages) { ++g_info_page; g_guide_second = false; }
  } else if (on(guide_button(2), x, y) || !on(kBody, x, y)) {
    g_info_open = false;
    redraw_page();
    return Action::none;
  } else {
    return Action::none;
  }
  draw_info_modal();
  return Action::none;
}

Action reader_touch(int32_t x, int32_t y) {
  const int n = static_cast<int>(pager_app::InspectProfile::count);
  for (int i = 0; i < static_cast<int>(InspectView::count); ++i)
    if (on(read_tab(i), x, y)) {
      g_inspect_view = static_cast<InspectView>(i);
      g_inspect_view_explicit = true;
      draw_message_popup();
      return Action::none;
    }
  if (on(kProfPrev, x, y)) {
    g_inspect_profile = static_cast<pager_app::InspectProfile>((static_cast<int>(g_inspect_profile) + n - 1) % n);
  } else if (on(kProfNext, x, y) || on(kProfile, x, y)) {
    g_inspect_profile = static_cast<pager_app::InspectProfile>((static_cast<int>(g_inspect_profile) + 1) % n);
  } else if (on(kProfReset, x, y)) {
    g_inspect_view = InspectView::text;
    g_inspect_view_explicit = false;
    g_inspect_profile = pager_app::InspectProfile::auto_detect;
  } else if (on(kReadBody, x, y) && g_read_pages > 1) {
    g_read_page = (g_read_page + 1) % g_read_pages;
  } else {   // BACK, or anywhere that is not a control
    close_popup();
    return Action::none;
  }
  draw_message_popup();
  return Action::none;
}

Action channel_detail_touch(int32_t x, int32_t y) {
  const int index = find_channel_row_index(g_popup_channel_hz);
  if (index < 0 || on(chan_action(5), x, y)) {
    close_popup();
    return Action::none;
  }
  const ChannelRow& row = g_channel_store->rows[index];
  if (on(chan_action(0), x, y)) {
    g_settings.frequency_hz = row.freq_hz;
    show_view(View::live);
    return Action::tune_requested;
  }
  if (on(chan_action(1), x, y)) {
    g_toggled_wl_hz = row.freq_hz;
    return request(chan_action(1), Action::watchlist_toggled);
  }
  g_edited_channel_hz = row.freq_hz;
  if (on(chan_action(2), x, y)) return edit_text(TextEditTarget::channel_label, "CHANNEL LABEL", row.label, 31);
  if (on(chan_action(3), x, y)) return edit_text(TextEditTarget::channel_notes, "CHANNEL NOTES", row.notes, 47);
  if (on(chan_action(4), x, y)) {
    if (!row.hidden && g_chan_filter != ChannelFilter::hidden) close_popup();
    else ack(chan_action(4));
    g_drawn_revision = live_snapshot().revision - 1u;
    return Action::channel_hide_toggled;
  }
  return Action::none;
}

Action live_touch(int32_t x, int32_t y) {
  const Snapshot& snapshot = live_snapshot();
  for (int i = 0; i < 4; ++i)
    if (on(segment(i), x, y)) {
      g_live_page = static_cast<LivePage>(i);
      redraw_content();
      return Action::none;
    }
  switch (g_live_page) {
    case LivePage::pages:
      if (on(kHero, x, y) && !snapshot.scanning && snapshot.message_count > 0) open_reader(snapshot.messages[0]);
      break;
    case LivePage::receiver: break;
    case LivePage::watch:
      if (on(kWatchEdit, x, y)) show_view(View::channels);
      for (int i = 0; i < static_cast<int>(kWatchlistDisplayCapacity); ++i) {
        if (!on(watch_chip(i), x, y)) continue;
        if (g_channel_store && static_cast<size_t>(i) < g_channel_store->watchlist_count &&
            g_channel_store->watchlist[i].freq_hz != 0) {
          g_settings.frequency_hz = g_channel_store->watchlist[i].freq_hz;
          return request(watch_chip(i), Action::tune_requested);
        }
        show_view(View::channels);
        break;
      }
      break;
    case LivePage::scan:
      if (on(scan_mode(0), x, y)) return request(scan_mode(0), Action::mode_single_requested);
      if (on(scan_mode(1), x, y)) return request(scan_mode(1), Action::mode_watchlist_requested);
      if (on(scan_mode(2), x, y))
        return request(scan_mode(2), snapshot.scanning ? Action::scan_cancelled : Action::scan_requested);
      if (on(scan_more(0), x, y)) return request(scan_more(0), Action::multipass_toggled);
      if (on(scan_more(1), x, y)) show_view(View::channels);
      break;
  }
  return Action::none;
}

Action pages_touch(int32_t x, int32_t y) {
  if (g_filter_menu) {
    for (int i = 0; i < kPagesFilterCount; ++i)
      if (on(filter_button(i), x, y)) {
        if (g_pages_filter != static_cast<uint8_t>(i)) {
          g_pages_filter = static_cast<uint8_t>(i);
          show_all_or_first_page();
        }
        g_filter_menu = false;
        redraw_page();
        return Action::none;
      }
    if (on(kBack, x, y)) {
      g_filter_menu = false;
      redraw_content();
    }
    return Action::none;
  }
  size_t src_count = 0;
  uint32_t rev = 0;
  const DisplayMessage* src = pages_source(&src_count, &rev);
  if (on(pages_tool(0), x, y)) {
    g_filter_menu = true;
    redraw_content();
    return Action::none;
  }
  if (on(pages_tool(1), x, y)) return request(pages_tool(1), Action::autolog_toggled);
  if (on(pages_tool(2), x, y)) return request(pages_tool(2), Action::save_pages_requested);
  if (on(pages_tool(3), x, y)) {
    if (src_count == 0) return Action::none;
    if (pages_clear_armed(src_count)) {
      g_clear_confirm_until_ms = 0;
      show_all_or_first_page();
      redraw_page();
      return request(pages_tool(3), Action::clear_pages_requested);
    }
    g_clear_confirm_until_ms = millis() + 3000u;
    update_cards();
    return Action::none;
  }
  if (g_pages_capcode_filter != 0 && on(kNavCenter, x, y)) {
    g_pages_capcode_filter = 0;
    show_all_or_first_page();
    redraw_page();
    return Action::none;
  }
  size_t filtered[kPageHistoryCapacity]{};
  const size_t total = collect_filtered_pages(filtered, kPageHistoryCapacity);
  const size_t pages = std::max<size_t>(1, (total + kPagesRowsPerPage - 1) / kPagesRowsPerPage);
  const bool prev = on(kNavPrev, x, y) && g_pages_page > 0, next = on(kNavNext, x, y) && g_pages_page + 1 < pages;
  if (prev || next) {
    g_pages_page += next ? 1 : -1;
    g_pages_selected = g_pages_page * kPagesRowsPerPage;
    g_pages_pinned_id = 0;
    update_cards();
    draw_receiver_row();
    return Action::none;
  }
  for (int r = 0; r < kPagesRowsPerPage; ++r) {
    const size_t i = g_pages_page * kPagesRowsPerPage + static_cast<size_t>(r);
    if (i >= total || !on(list_row(r), x, y)) continue;
    g_pages_selected = i;
    g_pages_pinned_id = page_select_key(src[filtered[i]]);
    draw_receiver_row();
    open_reader(src[filtered[i]]);
    return Action::none;
  }
  return Action::none;
}

Action channels_touch(int32_t x, int32_t y) {
  const Snapshot& snapshot = live_snapshot();
  if (g_chan_menu) {
    if (on(option_top(0), x, y)) {
      g_chan_menu = false;
      redraw_content();
      return Action::none;
    }
    if (on(option_top(1), x, y)) return request(option_top(1), Action::save_verified_requested);
    if (on(option_top(2), x, y)) return request(option_top(2), Action::dwell_cycled);
    for (int i = 0; i < kScopeCount; ++i)
      if (on(scope_button(i), x, y)) {
        g_selected_scope = static_cast<uint8_t>(i);
        g_channels_page = 0;
        return request(scope_button(i), Action::scope_changed);
      }
    for (int i = 0; i < 4; ++i)
      if (on(chan_filter(i), x, y)) {
        g_chan_filter = static_cast<ChannelFilter>(i);
        g_channels_page = 0;
        draw_channels_view();
        return Action::none;
      }
    if (on(option_more(0), x, y)) {
      g_channels_page = 0;
      return request(option_more(0), Action::paging_only_toggled);
    }
    if (on(option_more(1), x, y)) {
      g_chan_sort = static_cast<ChannelSort>((static_cast<uint8_t>(g_chan_sort) + 1u) %
                                             static_cast<uint8_t>(ChannelSort::count));
      g_channels_page = 0;
      draw_channels_view();
    }
    return Action::none;
  }
  if (on(kChanScan, x, y))
    return request(kChanScan, (snapshot.scanning && !snapshot.burst_watch) ? Action::scan_cancelled : Action::scan_requested);
  if (on(kChanBurst, x, y)) return request(kChanBurst, Action::burst_watch_toggled);
  if (on(kChanOptions, x, y)) {
    g_chan_menu = true;
    redraw_content();
    return Action::none;
  }
  size_t visible[kChannelListCapacity]{};
  const size_t total = collect_visible_channels(visible, kChannelListCapacity);
  const size_t pages = std::max<size_t>(1, (total + kChanRowsPerPage - 1) / kChanRowsPerPage);
  const bool prev = on(kNavPrev, x, y) && g_channels_page > 0, next = on(kNavNext, x, y) && g_channels_page + 1 < pages;
  if (prev || next) {
    g_channels_page += next ? 1 : -1;
    draw_channels_view();
    return Action::none;
  }
  for (int r = 0; r < kChanRowsPerPage; ++r) {
    const size_t i = g_channels_page * static_cast<size_t>(kChanRowsPerPage) + static_cast<size_t>(r);
    if (!g_channel_store || i >= total) break;
    const uint32_t hz = g_channel_store->rows[visible[i]].freq_hz;
    if (on(star_box(r), x, y)) {
      g_toggled_wl_hz = hz;
      return request(star_box(r), Action::watchlist_toggled);
    }
    if (on(chan_text(r), x, y)) {
      g_popup_channel_hz = hz;
      g_popup = PopupMode::channel_detail;
      draw_channel_detail_popup();
      g_chan_keys = compute_chan_keys(snapshot);
      return Action::none;
    }
  }
  return Action::none;
}

Action capcodes_touch(int32_t x, int32_t y) {
  sync_capcode_detail();
  size_t src_count = 0;
  const IdentitySummary* src = capcode_source(&src_count);
  size_t filtered[kCapcodeListCapacity]{};
  const size_t total = collect_filtered_capcodes(live_snapshot(), filtered, kCapcodeListCapacity);
  if (g_cap_detail && total > 0) {
    g_selected_id = std::min(g_selected_id, total - 1);
    const IdentitySummary& id = src[filtered[g_selected_id]];
    if (on(kBack, x, y)) {
      g_cap_detail = false;
      redraw_content();
      return Action::none;
    }
    g_edited_capcode = id.capcode;
    g_edited_capcode_freq_hz = id.frequency_hz;
    if (on(cap_action(0), x, y))
      return edit_text(TextEditTarget::capcode_alias, "CAPCODE ALIAS", id.alias, kIdentityAliasLen - 1);
    if (on(cap_action(1), x, y))
      return edit_text(TextEditTarget::capcode_group, "CAPCODE GROUP", id.group, kIdentityGroupLen - 1);
    if (on(cap_action(2), x, y)) return request(cap_action(2), Action::capcode_watch_toggled);
    if (on(kCapMute, x, y)) return request(kCapMute, Action::capcode_mute_toggled);
    if (on(kCapView, x, y)) {
      g_pages_capcode_filter = id.capcode;
      g_pages_page = 0;
      g_pages_selected = 0;
      show_view(View::pages);
    }
    return Action::none;
  }
  if (on(kCapFreq, x, y)) {
    g_capcode_this_freq = !g_capcode_this_freq;
    g_capcode_page = 0;
    g_selected_id = 0;
    update_cards();
    return Action::none;
  }
  const size_t pages = std::max<size_t>(1, (total + kCapRowsPerPage - 1) / kCapRowsPerPage);
  const bool prev = on(kCapPrev, x, y) && g_capcode_page > 0, next = on(kCapNext, x, y) && g_capcode_page + 1 < pages;
  if (prev || next) {
    g_capcode_page += next ? 1 : -1;
    g_selected_id = g_capcode_page * kCapRowsPerPage;
    update_cards();
    return Action::none;
  }
  for (int r = 0; r < kCapRowsPerPage; ++r) {
    const size_t i = g_capcode_page * kCapRowsPerPage + static_cast<size_t>(r);
    if (i >= total || !on(cap_row(r), x, y)) continue;
    g_selected_id = i;
    g_cap_code = src[filtered[i]].capcode;
    g_cap_hz = src[filtered[i]].frequency_hz;
    g_cap_detail = true;
    redraw_content();
    break;
  }
  return Action::none;
}

Action signal_touch(int32_t x, int32_t y) {
  const Snapshot& snapshot = live_snapshot();
  for (int i = 0; i < 4; ++i)
    if (on(segment(i), x, y)) {
      g_signal_page = static_cast<SignalPage>(i);
      redraw_content();
      return Action::none;
    }
  if (g_signal_page == SignalPage::symbols && on(kCodewords, x, y)) {
    g_popup = PopupMode::activity_stats;
    redraw_content();
  } else if (g_signal_page == SignalPage::pages) {
    for (int r = 0; r < kSgRows; ++r) {
      if (!on(sig_row(r), x, y)) continue;
      const size_t index = painted_page(snapshot, g_painted ? g_painted->signal[r] : 0);   // the page seen under the finger
      if (index == SIZE_MAX) break;
      g_sig_selected = index;
      open_reader(snapshot.messages[index]);
      break;
    }
  } else if (g_signal_page == SignalPage::setup) {
    bool changed = false;
    for (int i = 0; i < 4; ++i)
      if (on(sig_baud(i), x, y) && g_settings.baud_bps != kBaudChoices[i]) {   // the same again would restart the decoder mid-page
        g_settings.baud_bps = kBaudChoices[i];
        changed = true;
      }
    for (int i = 0; i < 3; ++i)
      if (on(sig_polarity(i), x, y) && g_settings.polarity_mode != i) {
        g_settings.polarity_mode = static_cast<decltype(g_settings.polarity_mode)>(i);
        changed = true;
      }
    if (on(sig_polarity(3), x, y)) {
      g_settings.charset = static_cast<uint8_t>((g_settings.charset + 1) % 5);  // new pages only
      changed = true;
    }
    if (changed) {
      draw_sig_controls();
      g_sig_keys.ctl = compute_sig_keys(snapshot).ctl;
      return Action::settings_changed;
    }
  }
  return Action::none;
}

}  // namespace

Action handle_touch(int32_t x, int32_t y) {
  if (!g_active) return Action::none;
  if (g_text_edit != TextEditTarget::none && text_editor::active()) return text_edit_touch(x, y);
  if (audio_header::home_hit(x, y)) return Action::exit;
  if (audio_header::settings_hit(x, y)) return Action::none;
  if (g_keypad) return keypad_touch(x, y);
  const int tab = cui::tab_at(x, y, kTabCount);
  if (tab >= 0) {
    show_view(static_cast<View>(tab));
    return Action::none;
  }
  if (on(kInfoBtn, x, y)) {
    g_info_open = !g_info_open;
    g_info_page = 0;
    g_guide_second = false;
    g_popup = PopupMode::none;
    g_popup_channel_hz = 0;
    redraw_page();
    return Action::none;
  }
  if (g_info_open) return info_touch(x, y);
  if (on(kModePill, x, y)) {
    show_view(View::channels);
    return Action::none;
  }
  if (on(kStripScan, x, y))
    return request(kStripScan, live_snapshot().scanning ? Action::scan_cancelled : Action::scan_requested);
  if (on(kFreqBox, x, y)) {
    if (live_snapshot().scanning || g_settings.max_frequency_hz <= g_settings.min_frequency_hz) return Action::none;
    g_keypad = true;
    g_popup = PopupMode::none;
    g_popup_channel_hz = 0;
    g_entry[0] = '\0';
    redraw_page();
    return Action::none;
  }
  if (!on(kBody, x, y)) return Action::none;
  switch (g_popup) {
    case PopupMode::message_detail: return reader_touch(x, y);
    case PopupMode::channel_detail: return channel_detail_touch(x, y);
    case PopupMode::activity_stats: close_popup(); return Action::none;
    default: break;
  }
  switch (g_view) {
    case View::live: return live_touch(x, y);
    case View::pages: return pages_touch(x, y);
    case View::channels: return channels_touch(x, y);
    case View::capcodes: return capcodes_touch(x, y);
    case View::signal: return signal_touch(x, y);
    default: return Action::none;
  }
}

bool self_check() {
  // Runs before the splash: layout only, no drawing and no sample pages.
  return static_cast<uint8_t>(View::count) == kTabCount && kPage.y == kHeaderH && kPage.y + kPage.h == cui::kTabsY &&
         kStrip.y + kStrip.h <= kBody.y && kBody.y + kBody.h <= cui::kContentBottom && kBody.inside_screen() &&
         audio_header::self_check();
}

bool interaction_check() {
  if (!g_active) return false;
  const Settings saved = g_settings;
  const View saved_view = g_view;
  const auto tap = [](const Rect& r) { return handle_touch(r.cx(), r.cy()); };
  bool ok = self_check();
  for (int i = 0; i < kTabCount; ++i) ok = tap(cui::tab(i, kTabCount)) == Action::none && static_cast<int>(g_view) == i && ok;
  // SIGNAL > SETUP: every segment selects its own value; tapping the one already selected changes nothing.
  (void)tap(segment(3));
  for (int i = 3; i >= 0; --i) {
    const bool differs = g_settings.baud_bps != kBaudChoices[i];
    ok = tap(sig_baud(i)) == (differs ? Action::settings_changed : Action::none) && ok;
    ok = g_settings.baud_bps == kBaudChoices[i] && tap(sig_baud(i)) == Action::none && ok;
  }
  for (int i = 2; i >= 0; --i) {
    const bool differs = g_settings.polarity_mode != i;
    ok = tap(sig_polarity(i)) == (differs ? Action::settings_changed : Action::none) && g_settings.polarity_mode == i && ok;
  }
  // LIVE > SCAN: the caller is asked to start or stop, as on the 1280x720 screen.
  (void)tap(cui::tab(0, kTabCount));
  (void)tap(segment(3));
  ok = tap(scan_mode(2)) == (live_snapshot().scanning ? Action::scan_cancelled : Action::scan_requested) && ok;
  g_settings = saved;
  reset_subpages();
  g_view = saved_view;
  redraw();
  return ok;
}

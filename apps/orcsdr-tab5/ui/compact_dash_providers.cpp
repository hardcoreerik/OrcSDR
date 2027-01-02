#include "compact_dash_providers.hpp"

#include "adsb_dashboard.hpp"
#include "airband_catalog.hpp"
#include "compact_dash.hpp"
#include "lora_dashboard.hpp"
#include "pocsag_dashboard.hpp"
#include "pocsag_protocol_mask.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace orcsdr::compact_dash_providers {
namespace {

using compact_dash::Row;
using compact_dash::View;
using dashboards::Id;

constexpr uint16_t kGreen = 0x7784;
constexpr uint16_t kOrange = 0xFD20;
constexpr uint16_t kRed = 0xF800;
constexpr uint16_t kMuted = 0x8D71;
constexpr uint16_t kWhite = 0xFFFF;

Glue g_glue;

void chip(View& v, const char* text, uint16_t color) {
  strlcpy(v.chip, text, sizeof(v.chip));
  v.chip_color = color;
}

// ---- ADS-B -------------------------------------------------------------------------------------------
void adsb_fill(View& v) {
  const auto& s = adsb::current_snapshot();
  const auto& settings = adsb::settings();
  const bool live = s.revision != 0;
  chip(v, live ? (s.message_rate > 0.05f ? "LIVE" : "QUIET") : "STARTING",
       live && s.message_rate > 0.05f ? kGreen : kMuted);
  snprintf(v.stat[0], sizeof(v.stat[0]), "%u aircraft   %.1f msg/s", static_cast<unsigned>(s.aircraft_count),
           static_cast<double>(s.message_rate));
  snprintf(v.stat[1], sizeof(v.stat[1]), "1090 MHz   %lu frames   %.0f dBFS",
           static_cast<unsigned long>(s.total_messages), static_cast<double>(s.strongest_signal_dbfs));
  unsigned within = 0, located = 0;
  strlcpy(v.empty_text, "Listening for aircraft...", sizeof(v.empty_text));
  strlcpy(v.action[0], "Range", sizeof(v.action[0]));
  for (uint8_t i = 0; i < s.visible_count && v.row_count < compact_dash::kMaxRows; ++i) {
    const auto& a = s.aircraft[i];
    Row& r = v.rows[v.row_count++];
    char id[12];
    if (a.has_callsign && a.callsign[0]) strlcpy(id, a.callsign, sizeof(id));
    else snprintf(id, sizeof(id), "%06lX", static_cast<unsigned long>(a.icao));
    if (a.has_altitude) snprintf(r.main, sizeof(r.main), "%s   %d ft", id, a.altitude_ft);
    else snprintf(r.main, sizeof(r.main), "%s", id);
    char detail[56] = "";
    size_t n = 0;
    if (a.has_speed) n += snprintf(detail + n, sizeof(detail) - n, "%d kt  ", a.speed_kts);
    if (a.has_heading) n += snprintf(detail + n, sizeof(detail) - n, "%d deg  ", a.heading_deg);
    if (a.has_vertical_rate) n += snprintf(detail + n, sizeof(detail) - n, "%+d fpm  ", a.vertical_rate_fpm);
    bool in_range = false;
    if (settings.location_configured && a.has_position) {
      const float nm = airband::distance_nm(settings.latitude_e7, settings.longitude_e7, static_cast<int32_t>(a.latitude * 1e7),
                                            static_cast<int32_t>(a.longitude * 1e7));
      in_range = nm <= settings.radar_range_nm;
      ++located;
      if (in_range) ++within;
      n += snprintf(detail + n, sizeof(detail) - n, "%.0f nm  ", static_cast<double>(nm));
    }
    if (a.type[0] && n < sizeof(detail)) snprintf(detail + n, sizeof(detail) - n, "%s", a.type);
    strlcpy(r.sub, detail[0] ? detail : "no velocity yet", sizeof(r.sub));
    r.color = (settings.location_configured ? in_range : a.has_position) ? kGreen : kWhite;   // green = inside the range
  }
  if (settings.location_configured)
    snprintf(v.stat[2], sizeof(v.stat[2]), "Within %u nm: %u of %u located", static_cast<unsigned>(settings.radar_range_nm), within,
             located);
  else
    snprintf(v.stat[2], sizeof(v.stat[2]), "Range %u nm   set Location in Settings", static_cast<unsigned>(settings.radar_range_nm));
}

void adsb_action(int index) {
  if (index != 0) return;
  uint16_t next = adsb::kMapRangesNm[0];
  const uint16_t current = adsb::settings().radar_range_nm;
  for (size_t i = 0; i < std::size(adsb::kMapRangesNm); ++i)
    if (adsb::kMapRangesNm[i] == current) next = adsb::kMapRangesNm[(i + 1) % std::size(adsb::kMapRangesNm)];
  (void)adsb::set_map_range(next);
}

void adsb_publish(uint32_t now) {
  if (g_glue.adsb_publish) g_glue.adsb_publish(now);
}

// ---- POCSAG ------------------------------------------------------------------------------------------
const char* lock_name(pocsag::LockState lock) {
  switch (lock) {
    case pocsag::LockState::no_signal: return "NO SIGNAL";
    case pocsag::LockState::searching: return "SEARCHING";
    case pocsag::LockState::locked: return "LOCKED";
    default: return "?";
  }
}

void pocsag_fill(View& v) {
  const auto* s = pocsag::current_snapshot();
  strlcpy(v.empty_text, "Waiting for pages...", sizeof(v.empty_text));
  if (s == nullptr) {
    chip(v, "STARTING", kMuted);
    strlcpy(v.stat[0], "Starting pager decoder", sizeof(v.stat[0]));
    return;
  }
  const bool locked = s->decoder_stats.lock == pocsag::LockState::locked;
  chip(v, s->scanning ? "SCAN" : lock_name(s->decoder_stats.lock), locked || s->scanning ? kGreen : kMuted);
  snprintf(v.stat[0], sizeof(v.stat[0]), "%lu.%04lu MHz   %s", static_cast<unsigned long>(s->frequency_hz / 1000000),
           static_cast<unsigned long>((s->frequency_hz % 1000000) / 100),
           pocsag::protocol_name(s->decoder_stats.is_flex, s->decoder_stats.is_ermes));
  snprintf(v.stat[1], sizeof(v.stat[1]), "%lu pages   %u baud   %lu codewords",
           static_cast<unsigned long>(s->decoder_stats.messages_decoded),
           static_cast<unsigned>(s->decoder_stats.detected_baud),
           static_cast<unsigned long>(s->decoder_stats.codewords_valid));
  if (s->scanning)
    snprintf(v.stat[2], sizeof(v.stat[2]), "Scanning %u/%u", static_cast<unsigned>(s->scan_index + 1),
             static_cast<unsigned>(s->scan_count));
  else if (s->db_match[0])
    strlcpy(v.stat[2], s->db_match, sizeof(v.stat[2]));
  for (size_t i = 0; i < s->message_count && v.row_count < compact_dash::kMaxRows; ++i) {
    const auto& m = s->messages[i];
    Row& r = v.rows[v.row_count++];
    snprintf(r.main, sizeof(r.main), "%lu  %s", static_cast<unsigned long>(m.capcode),
             m.encrypted && !m.decrypted ? "ENCRYPTED" : pocsag::protocol_name(m.is_flex, m.is_ermes));
    if (m.encrypted && !m.decrypted) strlcpy(r.sub, "payload not readable", sizeof(r.sub));
    else strlcpy(r.sub, m.text[0] ? m.text : "(tone only)", sizeof(r.sub));
    r.color = m.encrypted && !m.decrypted ? kOrange : kGreen;
  }
}

void pocsag_publish(uint32_t now) {
  if (g_glue.pocsag_publish) g_glue.pocsag_publish(now);
}

// ---- LoRa --------------------------------------------------------------------------------------------
bool g_lora_nodes = true;

void lora_fill(View& v) {
  const lora::Snapshot* sp = g_glue.lora_snapshot ? g_glue.lora_snapshot() : nullptr;
  strlcpy(v.empty_text, g_lora_nodes ? "No nodes heard yet..." : "No packets yet...", sizeof(v.empty_text));
  strlcpy(v.action[0], g_lora_nodes ? "Traffic" : "Nodes", sizeof(v.action[0]));
  if (sp == nullptr) {
    chip(v, "STARTING", kMuted);
    return;
  }
  const lora::Snapshot& s = *sp;
  chip(v, s.running ? "LIVE" : "IDLE", s.running ? kGreen : kMuted);
  snprintf(v.stat[0], sizeof(v.stat[0]), "%lu.%03lu MHz   SF%u   %lu kHz",
           static_cast<unsigned long>(s.frequency_hz / 1000000),
           static_cast<unsigned long>((s.frequency_hz % 1000000) / 1000), static_cast<unsigned>(s.sf),
           static_cast<unsigned long>(s.bandwidth_hz / 1000));
  snprintf(v.stat[1], sizeof(v.stat[1]), "%lu frames   %lu CRC ok   %lu encrypted",
           static_cast<unsigned long>(s.decoded_frames), static_cast<unsigned long>(s.crc_ok),
           static_cast<unsigned long>(s.encrypted_frames));
  snprintf(v.stat[2], sizeof(v.stat[2]), "%u nodes   noise %.0f dBFS   %s", static_cast<unsigned>(s.node_count),
           static_cast<double>(s.noise_dbfs), s.region[0] ? s.region : "region ?");
  if (g_lora_nodes) {
    for (uint8_t i = 0; i < s.node_count && v.row_count < compact_dash::kMaxRows; ++i) {
      const auto& n = s.nodes[i];
      Row& r = v.rows[v.row_count++];
      if (n.name[0]) snprintf(r.main, sizeof(r.main), "%s", n.name);
      else snprintf(r.main, sizeof(r.main), "!%08lx", static_cast<unsigned long>(n.id));
      char detail[56] = "";
      size_t k = 0;
      if (n.signal_tenths != INT16_MAX)
        k += snprintf(detail + k, sizeof(detail) - k, "%.0f dBm  ", n.signal_tenths / 10.0);
      if (n.snr_tenths != INT16_MAX)
        k += snprintf(detail + k, sizeof(detail) - k, "SNR %.1f  ", n.snr_tenths / 10.0);
      if (n.battery_percent != UINT8_MAX && k < sizeof(detail))
        k += snprintf(detail + k, sizeof(detail) - k, "bat %u%%  ", static_cast<unsigned>(n.battery_percent));
      if (n.role[0] && k < sizeof(detail)) snprintf(detail + k, sizeof(detail) - k, "%s", n.role);
      strlcpy(r.sub, detail[0] ? detail : "no telemetry yet", sizeof(r.sub));
      r.color = n.favorite ? kOrange : kGreen;
    }
  } else {
    for (uint8_t i = 0; i < s.event_count && v.row_count < compact_dash::kMaxRows; ++i) {
      const auto& e = s.events[i];
      Row& r = v.rows[v.row_count++];
      snprintf(r.main, sizeof(r.main), "!%08lx > %s%s", static_cast<unsigned long>(e.sender),
               e.destination == 0xFFFFFFFFu ? "all" : "direct", e.encrypted ? "  ENC" : "");
      strlcpy(r.sub, e.text[0] ? e.text : (e.encrypted ? "encrypted payload" : "(no text)"), sizeof(r.sub));
      r.color = e.encrypted ? kOrange : kGreen;
    }
  }
}

void lora_action(int index) {
  if (index == 0) g_lora_nodes = !g_lora_nodes;
}

}  // namespace

void install(const Glue& glue) {
  g_glue = glue;
  compact_dash::register_provider({Id::adsb, adsb_fill, adsb_action, adsb_publish});
  compact_dash::register_provider({Id::pocsag, pocsag_fill, nullptr, pocsag_publish});
  compact_dash::register_provider({Id::lora, lora_fill, lora_action, nullptr});
}

}  // namespace orcsdr::compact_dash_providers

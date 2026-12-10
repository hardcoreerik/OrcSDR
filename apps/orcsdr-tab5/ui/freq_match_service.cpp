#include "freq_match_service.hpp"

#include <cstdio>
#include <cstring>
#include <new>

#include <esp_heap_caps.h>
#include <esp_partition.h>

#include "../core/fcc_state_db.hpp"
#include "../core/rf_database.hpp"
#include "orcsdr_storage.hpp"
#include "receiver_location.hpp"

namespace orcsdr::freq_match_service {
namespace {

using freq_match::Entry;
using freq_match::Kind;
using freq_match::Origin;

constexpr size_t kMaxStates = 8;
constexpr unsigned kMaxListLines = 4096;

struct Work {
  freq_match::Matcher matcher;
  freq_match::Report report;
  char county[32];
  bool have_point;
  int32_t lat_e4, lon_e4;
};
Work* g_work = nullptr;

const char* county_name(uint32_t county_fips) {
  rf_db::AreaInfo area{};
  rf_db::find_area_names(static_cast<uint8_t>(county_fips / 1000u), county_fips, &area);
  std::snprintf(g_work->county, sizeof(g_work->county), "%s", area.county_name);
  return g_work->county;
}

void add_listing(void*, const rf_db::Listing& item) {
  const rf_db::Match& m = item.match;
  Entry e{};
  e.freq_hz = m.freq_hz;
  e.county_fips = m.county_fips;
  e.state_fips = m.state_fips;
  switch (m.category) {
    case rf_db::Category::fm_broadcast: e.kind = Kind::fm; break;
    case rf_db::Category::am_broadcast: e.kind = Kind::am; break;
    case rf_db::Category::pocsag: e.kind = Kind::paging; break;
    case rf_db::Category::weather: e.kind = Kind::weather; break;
    default: e.kind = Kind::land_mobile; break;
  }
  if (m.mod_tag == rf_db::ModTag::p25) e.flags = freq_match::kEmissionP25;
  std::snprintf(e.name, sizeof(e.name), "%s", m.entity_name);
  if (m.source == rf_db::Source::sd_user_system) {
    // For SD systems the call sign column holds the protocol name.
    e.origin = Origin::user_card;
    e.nac = item.nac;
    if (std::strcmp(m.callsign, "DMR") == 0) e.flags = freq_match::kEmissionDmr;
    else if (std::strncmp(m.callsign, "NXDN", 4) == 0) e.flags = freq_match::kEmissionNxdn;
  } else {
    std::snprintf(e.callsign, sizeof(e.callsign), "%s", m.callsign);
    if (item.has_centroid && g_work->have_point) {
      e.distance_km = static_cast<int16_t>(
          freq_match::distance_km(g_work->lat_e4, g_work->lon_e4, item.lat_e4, item.lon_e4));
    }
  }
  g_work->matcher.add(e);
}

void add_state_record(void*, const fcc_state_db::Record& r) {
  Entry e{};
  e.freq_hz = r.freq_hz;
  e.county_fips = r.county_fips;
  e.state_fips = r.state_fips;
  e.origin = Origin::state_db;
  std::snprintf(e.name, sizeof(e.name), "%s", r.name);
  int32_t lat = 0, lon = 0;
  if (r.county_fips && g_work->have_point && rf_db::county_centroid(r.county_fips, &lat, &lon)) {
    e.distance_km = static_cast<int16_t>(freq_match::distance_km(g_work->lat_e4, g_work->lon_e4, lat, lon));
  }
  g_work->matcher.add(e);
}

bool read_partition(void* context, uint32_t offset, void* out, size_t length) {
  return esp_partition_read(static_cast<const esp_partition_t*>(context), offset, out, length) == ESP_OK;
}

freq_match::DataState data_state(fcc_state_db::Status status) {
  switch (status) {
    case fcc_state_db::Status::ok: return freq_match::DataState::ok;
    case fcc_state_db::Status::no_database: return freq_match::DataState::not_installed;
    case fcc_state_db::Status::state_missing: return freq_match::DataState::state_missing;
    case fcc_state_db::Status::no_memory: return freq_match::DataState::no_memory;
    case fcc_state_db::Status::damaged: break;
  }
  return freq_match::DataState::damaged;
}

// Adds the public safety records near the receiver and notes what could be read.
void search_state_data(const freq_match::Query& query, uint32_t lo_hz, uint32_t hi_hz, freq_match::Searched* searched) {
  const esp_partition_t* partition =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x41), "fccdb");
  if (!partition) return;
  uint8_t header[16];
  void* context = const_cast<esp_partition_t*>(partition);
  if (!read_partition(context, 0, header, sizeof(header))) {
    searched->state_data = freq_match::DataState::damaged;
    return;
  }
  if (std::memcmp(header, "OFDB", 4) != 0) return;
  searched->state_date =
      header[8] | (header[9] << 8) | (uint32_t(header[10]) << 16) | (uint32_t(header[11]) << 24);

  uint8_t states[kMaxStates]{query.state_fips};
  size_t count = 1;
  for (const uint8_t near : query.near_states)
    if (near && count < kMaxStates) states[count++] = near;
  for (size_t i = 0; i < count; ++i) {
    const auto status = fcc_state_db::scan_state(read_partition, context, states[i], lo_hz, hi_hz,
                                                 add_state_record, nullptr);
    if (i == 0) searched->state_data = data_state(status);
    else if (status == fcc_state_db::Status::damaged || status == fcc_state_db::Status::no_memory)
      searched->nearby_unread = true;
  }
}

// The website builder's channel lists. Returns true when at least one list is on the card.
bool search_lists() {
  if (!storage::mounted()) return false;
  bool found = false;
  const struct { const char* path; bool pocsag; } lists[] = {
      {"/orcsdr/lists/channels.csv", false}, {"/orcsdr/lists/pocsag.csv", true}};
  for (const auto& list : lists) {
    File file = storage::filesystem().open(list.path, FILE_READ);
    if (!file) continue;
    found = true;
    char line[256];
    freq_match::for_each_line([&](char* data, size_t size) { return file.readBytes(data, size); }, line,
                              sizeof(line), kMaxListLines, [&](const char* text) {
      Entry entry{};
      if (freq_match::parse_list_row(text, list.pocsag, &entry)) g_work->matcher.add(entry);
    });
    file.close();
  }
  return found;
}

}  // namespace

const freq_match::Report* run(uint32_t freq_hz, freq_match::Context context, uint8_t emission, uint16_t nac) {
  if (!g_work) {
    void* memory = heap_caps_calloc(1, sizeof(Work), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) return nullptr;
    g_work = new (memory) Work{};
  }
  const auto location = receiver_location::snapshot();
  freq_match::Query query{};
  query.freq_hz = freq_hz;
  query.context = context;
  query.emission = emission;
  query.nac = nac;
  query.state_fips = location.state_fips;
  query.county_fips = location.county_fips;

  g_work->have_point = location.configured &&
                       receiver_location::valid(true, location.latitude_e7, location.longitude_e7);
  if (g_work->have_point) {
    g_work->lat_e4 = location.latitude_e7 / 1000;
    g_work->lon_e4 = location.longitude_e7 / 1000;
  } else if (location.county_fips) {
    g_work->have_point = rf_db::county_centroid(location.county_fips, &g_work->lat_e4, &g_work->lon_e4);
  }
  g_work->matcher.reset(query);

  const uint32_t window = freq_match::adjacent_tolerance_hz(context, freq_hz);
  const uint32_t lo_hz = freq_hz > window ? freq_hz - window : 0u, hi_hz = freq_hz + window;
  freq_match::Searched what{};
  what.located = location.state_fips != 0;
  bool card_complete = true;
  what.builtin = freq_match::list_then_near(
      [&] { return rf_db::for_each_listing(lo_hz, hi_hz, add_listing, nullptr, &card_complete); },
      [&] {
        if (!g_work->have_point) return;
        uint8_t near[kMaxStates];
        const size_t n = rf_db::states_near(g_work->lat_e4, g_work->lon_e4, freq_match::kNearKm, near, kMaxStates);
        size_t used = 0;
        for (size_t i = 0; i < n && used < sizeof(query.near_states); ++i)
          if (near[i] != query.state_fips) query.near_states[used++] = near[i];
        g_work->matcher.set_near_states(query.near_states);
      });
  if (what.located) search_state_data(query, lo_hz, hi_hz, &what);
  const bool lists = search_lists();
  what.card = lists || rf_db::sd_user_record_count() != 0 || rf_db::sd_pack_has_names();
  what.card_partial = !card_complete;

  char searched[sizeof(freq_match::Report::searched)];
  freq_match::describe_search(what, searched, sizeof(searched));
  g_work->matcher.report(&g_work->report, county_name, searched);
  return &g_work->report;
}

}  // namespace orcsdr::freq_match_service

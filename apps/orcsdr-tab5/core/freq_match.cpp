#include "freq_match.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orcsdr::freq_match {
namespace {

bool in_fm_band(uint32_t hz) { return hz >= 87500000u && hz <= 108000000u; }
bool in_am_band(uint32_t hz) { return hz >= 520000u && hz <= 1710000u; }

uint32_t offset_of(uint32_t a, uint32_t b) { return a > b ? a - b : b - a; }

// Same licensee: broadcast by callsign, everyone else by the letters and digits of the name.
bool same_licensee(const Entry& a, const Entry& b) {
  if (a.freq_hz != b.freq_hz || (a.origin == Origin::user_card) != (b.origin == Origin::user_card)) return false;
  const bool broadcast = (a.kind == Kind::fm || a.kind == Kind::am) && a.callsign[0] && b.callsign[0];
  const char* x = broadcast ? a.callsign : a.name;
  const char* y = broadcast ? b.callsign : b.name;
  for (;;) {
    while (*x && !std::isalnum(static_cast<unsigned char>(*x))) ++x;
    while (*y && !std::isalnum(static_cast<unsigned char>(*y))) ++y;
    if (!*x || !*y) return !*x && !*y;
    if (std::tolower(static_cast<unsigned char>(*x++)) != std::tolower(static_cast<unsigned char>(*y++))) return false;
  }
}

// 2 = what this dashboard listens to, 1 = possible, 0 = another kind of service.
int service_fit(Context context, const Entry& e) {
  switch (context) {
    case Context::broadcast_fm: return e.kind == Kind::fm ? 2 : 0;
    case Context::broadcast_am: return e.kind == Kind::am ? 2 : 0;
    case Context::paging: return e.kind == Kind::paging ? 2 : e.kind == Kind::land_mobile ? 1 : 0;
    case Context::land_mobile: return e.kind == Kind::land_mobile ? 2 : e.kind == Kind::paging ? 1 : 0;
    case Context::any: return 1;
  }
  return 1;
}

// 2 = the licence lists the decoded mode, 1 = unknown, 0 = it lists other modes only.
int mode_fit(const Query& q, const Entry& e) {
  const uint8_t listed = e.flags;
  if (!q.emission || !listed) return 1;
  return (listed & q.emission) ? 2 : 0;
}

// 3 = own county or the user's own entry, 2 = within kNearKm, 1 = statewide, 0 = farther.
int place_tier(const Query& q, const Entry& e) {
  if (e.origin == Origin::user_card) return 3;
  if (e.county_fips != 0) {
    if (e.county_fips == q.county_fips) return 3;
    return e.distance_km >= 0 && e.distance_km <= kNearKm ? 2 : 0;
  }
  return e.state_fips == 0 || e.state_fips == q.state_fips ? 1 : -1;
}

bool exact(const Query& q, const Entry& e) {
  return offset_of(q.freq_hz, e.freq_hz) <= exact_tolerance_hz(q.context, q.freq_hz);
}

bool nac_match(const Query& q, const Entry& e) { return q.nac && e.nac == q.nac; }

void add_part(char* out, size_t cap, const char* part) {
  if (!part || !part[0]) return;
  const size_t used = std::strlen(out);
  std::snprintf(out + used, cap - used, "%s%s", used ? "  " : "", part);
}

const char* emission_text(uint8_t flags, char* out, size_t cap) {
  out[0] = '\0';
  if (flags & kEmissionFm) add_part(out, cap, "FM");
  if (flags & kEmissionP25) add_part(out, cap, "P25");
  if (flags & kEmissionDmr) add_part(out, cap, "DMR");
  if (flags & kEmissionNxdn) add_part(out, cap, "NXDN");
  return out;
}

void describe(const Query& q, const Entry& e, const char* (*county_name)(uint32_t), Row* row) {
  std::snprintf(row->name, sizeof(row->name), "%s", e.name[0] ? e.name : e.callsign);
  row->detail[0] = '\0';
  char part[40];
  add_part(row->detail, sizeof(row->detail), e.name[0] ? e.callsign : "");
  if (e.origin == Origin::user_card) {
    add_part(row->detail, sizeof(row->detail), "YOUR SD CARD");
  } else if (e.county_fips) {
    const char* county = county_name ? county_name(e.county_fips) : "";
    if (county && county[0]) {
      std::snprintf(part, sizeof(part), "%s Co.", county);
      add_part(row->detail, sizeof(row->detail), part);
    }
    if (e.county_fips != q.county_fips && e.distance_km >= 0) {
      std::snprintf(part, sizeof(part), "~%d km", e.distance_km);
      add_part(row->detail, sizeof(row->detail), part);
    }
  } else {
    add_part(row->detail, sizeof(row->detail), e.state_fips ? "statewide" : "national");
  }
  add_part(row->detail, sizeof(row->detail), emission_text(e.flags, part, sizeof(part)));
  if (e.freq_hz != q.freq_hz) {
    const double khz = (static_cast<double>(e.freq_hz) - static_cast<double>(q.freq_hz)) / 1000.0;
    std::snprintf(part, sizeof(part), "%+.2f kHz", khz);
    add_part(row->detail, sizeof(row->detail), part);
  }
}

// Split one CSV line into fields (RFC 4180 quoting), in place.
size_t split_csv(char* line, char** fields, size_t cap) {
  size_t n = 0;
  char* read = line;
  while (n < cap) {
    char* write = read;
    fields[n++] = write;
    bool quoted = *read == '"';
    if (quoted) ++read;
    while (*read && *read != '\r' && *read != '\n') {
      if (quoted && *read == '"') {
        if (read[1] == '"') ++read;
        else { quoted = false; ++read; continue; }
      } else if (!quoted && *read == ',') {
        break;
      }
      *write++ = *read++;
    }
    const bool more = *read == ',';
    *write = '\0';
    if (!more) break;
    ++read;
  }
  return n;
}

// Active State Licences in the FCC ULS land mobile data of 2026-11-27.
struct StateLicence {
  uint8_t fips;
  char abbr[3];
  char callsign[8];
};
constexpr StateLicence kStateLicences[] = {
    {1, "AL", "WPTZ783"},  {4, "AZ", "WPTZ765"},  {5, "AR", "WPTZ801"},  {6, "CA", "WPTZ774"},
    {8, "CO", "WPTZ761"},  {9, "CT", "WPTZ807"},  {10, "DE", "WPTZ791"}, {11, "DC", "WPTZ766"},
    {12, "FL", "WPTZ787"}, {13, "GA", "WPTZ768"}, {15, "HI", "WPTZ784"}, {16, "ID", "WPTZ800"},
    {17, "IL", "WPTZ798"}, {19, "IA", "WPTZ782"}, {20, "KS", "WPTZ799"}, {22, "LA", "WPTZ793"},
    {24, "MD", "WPTZ805"}, {25, "MA", "WPTZ789"}, {26, "MI", "WPTZ773"}, {28, "MS", "WPTZ808"},
    {29, "MO", "WPTZ785"}, {31, "NE", "WPTZ786"}, {32, "NV", "WPUC245"}, {33, "NH", "WPTZ790"},
    {34, "NJ", "WPTZ794"}, {35, "NM", "WPTZ778"}, {36, "NY", "WPTZ779"}, {37, "NC", "WPTZ771"},
    {38, "ND", "WPTZ763"}, {39, "OH", "WPTZ770"}, {41, "OR", "WPTZ796"}, {42, "PA", "WPTZ795"},
    {44, "RI", "WPTZ792"}, {45, "SC", "WPTZ777"}, {47, "TN", "WPTZ797"}, {48, "TX", "WPTZ776"},
    {49, "UT", "WPTZ788"}, {51, "VA", "WPTZ775"}, {53, "WA", "WPTZ781"}, {55, "WI", "WPTZ772"},
    {72, "PR", "WPTZ852"}};

// Rows for the state licences that could cover a state channel here, own state first.
void add_state_licences(const Query& q, Report* out) {
  if (q.context != Context::land_mobile && q.context != Context::any) return;
  if (!q.state_fips || !state_700mhz_channel(q.freq_hz)) return;
  uint8_t states[1 + sizeof(q.near_states)]{q.state_fips};
  std::memcpy(states + 1, q.near_states, sizeof(q.near_states));
  for (const uint8_t fips : states) {
    const char* abbr = "";
    const char* callsign = state_700mhz_licence(fips, &abbr);
    if (!callsign || out->row_count >= kRows) continue;
    Row& row = out->rows[out->row_count++];
    std::snprintf(row.name, sizeof(row.name), "%s state 700 MHz licence", abbr);
    std::snprintf(row.detail, sizeof(row.detail), "%s  statewide  no frequencies listed", callsign);
  }
}

}  // namespace

bool state_700mhz_channel(uint32_t freq_hz) {
  // First 6.25 kHz channel of each 12-channel state block; the 799 MHz side repeats the pattern.
  static constexpr uint16_t kBlocks[] = {25, 65, 105, 145, 185, 225, 265, 305,
                                         645, 685, 725, 765, 805, 845, 885, 925};
  uint32_t offset;
  if (freq_hz >= 769000000u && freq_hz < 775000000u) offset = freq_hz - 769000000u;
  else if (freq_hz >= 799000000u && freq_hz < 805000000u) offset = freq_hz - 799000000u;
  else return false;
  const uint32_t channel = offset / 6250u + 1u;
  for (const uint16_t first : kBlocks)
    if (channel >= first && channel < first + 12u) return true;
  return false;
}

const char* state_700mhz_licence(uint8_t state_fips, const char** state_abbr) {
  for (const StateLicence& licence : kStateLicences) {
    if (licence.fips != state_fips) continue;
    if (state_abbr) *state_abbr = licence.abbr;
    return licence.callsign;
  }
  return nullptr;
}

uint32_t exact_tolerance_hz(Context context, uint32_t freq_hz) {
  if (context == Context::broadcast_fm || in_fm_band(freq_hz)) return 100000u;
  if (context == Context::broadcast_am || in_am_band(freq_hz)) return 5000u;
  return context == Context::paging ? 2500u : 3000u;
}

uint32_t adjacent_tolerance_hz(Context context, uint32_t freq_hz) {
  if (context == Context::broadcast_fm || in_fm_band(freq_hz)) return 200000u;
  if (context == Context::broadcast_am || in_am_band(freq_hz)) return 10000u;
  return 12500u;
}

void Matcher::reset(const Query& query) {
  query_ = query;
  count_ = 0;
  overflow_ = false;
}

bool Matcher::before(const Entry& a, const Entry& b) const {
  const auto key = [this](const Entry& e, int* k) {
    const int tier = place_tier(query_, e);
    k[0] = exact(query_, e);
    k[1] = nac_match(query_, e);
    k[2] = e.origin == Origin::user_card;
    k[3] = service_fit(query_.context, e);
    k[4] = tier >= 2;
    k[5] = mode_fit(query_, e);
    k[6] = tier;
    k[7] = -(e.distance_km < 0 ? 32767 : e.distance_km);
    k[8] = -static_cast<int>(offset_of(query_.freq_hz, e.freq_hz));
  };
  int x[9], y[9];
  key(a, x);
  key(b, y);
  for (int i = 0; i < 9; ++i)
    if (x[i] != y[i]) return x[i] > y[i];
  return std::strcmp(a.name, b.name) < 0;
}

void Matcher::add(const Entry& entry) {
  if (offset_of(query_.freq_hz, entry.freq_hz) > adjacent_tolerance_hz(query_.context, query_.freq_hz)) return;
  const int tier = place_tier(query_, entry);
  // Another state only counts when it is close.
  if (tier < 0 || (tier == 0 && entry.state_fips != query_.state_fips)) return;
  for (size_t i = 0; i < count_; ++i) {
    if (!same_licensee(entries_[i], entry)) continue;
    const uint8_t flags = entries_[i].flags | entry.flags;
    const uint16_t nac = !entries_[i].nac || (query_.nac && entry.nac == query_.nac) ? entry.nac : entries_[i].nac;
    // The state data has no call signs: keep one from another source for the same licensee and county.
    const Entry old = entries_[i];
    if (before(entry, entries_[i])) entries_[i] = entry;
    if (!entries_[i].callsign[0] && old.county_fips == entry.county_fips) {
      std::memcpy(entries_[i].callsign, old.callsign[0] ? old.callsign : entry.callsign, sizeof(old.callsign));
    }
    entries_[i].flags = flags;
    entries_[i].nac = nac;
    return;
  }
  if (count_ < kEntries) {
    entries_[count_++] = entry;
    return;
  }
  overflow_ = true;
  size_t worst = 0;
  for (size_t i = 1; i < count_; ++i)
    if (before(entries_[worst], entries_[i])) worst = i;
  if (before(entry, entries_[worst])) entries_[worst] = entry;
}

void Matcher::report(Report* out, const char* (*county_name)(uint32_t), const char* searched) {
  if (!out) return;
  *out = {};
  std::sort(entries_, entries_ + count_, [this](const Entry& a, const Entry& b) { return before(a, b); });
  std::snprintf(out->searched, sizeof(out->searched), "%s", searched ? searched : "");

  size_t exact_count = 0, in_range = 0;
  const Entry* top = nullptr;
  for (size_t i = 0; i < count_; ++i) {
    const Entry& e = entries_[i];
    if (!exact(query_, e)) continue;
    if (!top) top = &e;
    ++exact_count;
    if (place_tier(query_, e) >= 2 && service_fit(query_.context, e) > 0 && mode_fit(query_, e) > 0 &&
        (e.origin == Origin::user_card) == (top->origin == Origin::user_card))
      ++in_range;
  }

  if (top) {
    if (nac_match(query_, *top)) out->confidence = Confidence::confirmed;
    else if (place_tier(query_, *top) < 2 || service_fit(query_.context, *top) == 0 || mode_fit(query_, *top) == 0)
      out->confidence = Confidence::weak;
    else if (in_range == 1 && place_tier(query_, *top) == 3) out->confidence = Confidence::likely;
    else out->confidence = Confidence::possible;
  } else {
    add_state_licences(query_, out);   // never a frequency match, so WEAK at best
    if (out->row_count) out->confidence = Confidence::weak;
  }

  std::snprintf(out->title, sizeof(out->title), "%.5f MHz   %s", query_.freq_hz / 1e6,
                confidence_name(out->confidence));
  if (!top && out->row_count) {
    std::snprintf(out->summary, sizeof(out->summary), "700 MHz state channel. Not a frequency match: the licence lists none.");
  } else if (!top) {
    std::snprintf(out->summary, sizeof(out->summary), "Nothing listed within %.1f kHz of this frequency here.",
                  exact_tolerance_hz(query_.context, query_.freq_hz) / 1000.0);
  } else if (out->confidence == Confidence::confirmed) {
    std::snprintf(out->summary, sizeof(out->summary), "The decoded NAC matches an entry on your SD card.");
  } else {
    std::snprintf(out->summary, sizeof(out->summary), "%u%s listed on this frequency. A licence is not proof of who is talking.",
                  static_cast<unsigned>(exact_count), overflow_ ? "+" : "");
  }

  for (size_t i = 0; i < count_; ++i) {
    const Entry& e = entries_[i];
    if (exact(query_, e)) {
      if (out->row_count < kRows) describe(query_, e, county_name, &out->rows[out->row_count++]);
    } else if (out->adjacent_count < kAdjacentRows) {
      Row row{};
      describe(query_, e, county_name, &row);
      const double khz = (static_cast<double>(e.freq_hz) - static_cast<double>(query_.freq_hz)) / 1000.0;
      std::snprintf(out->adjacent[out->adjacent_count++], sizeof(out->adjacent[0]), "Nearby %+.2f kHz: %.40s  %.11s",
                    khz, row.name, e.name[0] ? e.callsign : "");
    }
  }
}

bool parse_list_row(const char* line, bool pocsag_list, Entry* out) {
  if (!line || !out) return false;
  char buf[256];
  std::snprintf(buf, sizeof(buf), "%s", line);
  char* fields[8]{};
  const size_t n = split_csv(buf, fields, 8);
  const size_t label = pocsag_list ? 3 : 2;
  if (n <= label) return false;
  char* end = nullptr;
  const unsigned long hz = std::strtoul(fields[0], &end, 10);
  if (end == fields[0] || *end != '\0' || hz < 100000ul || hz > 1766000000ul) return false;
  *out = {};
  out->freq_hz = static_cast<uint32_t>(hz);
  out->origin = Origin::user_card;
  out->kind = pocsag_list ? Kind::paging : in_fm_band(out->freq_hz) ? Kind::fm
              : in_am_band(out->freq_hz) ? Kind::am : Kind::land_mobile;
  std::snprintf(out->name, sizeof(out->name), "%s", fields[label]);
  return out->name[0] != '\0';
}

int distance_km(int32_t lat1_e4, int32_t lon1_e4, int32_t lat2_e4, int32_t lon2_e4) {
  const float cos_lat = std::cos(static_cast<float>(lat1_e4) * 1e-4f * 0.0174533f);
  const float dy = (lat2_e4 - lat1_e4) * 1e-4f * 111.2f;
  const float dx = (lon2_e4 - lon1_e4) * 1e-4f * 111.2f * cos_lat;
  const float km = std::sqrt(dx * dx + dy * dy);
  return km > 32000.0f ? 32000 : static_cast<int>(km + 0.5f);
}

const char* confidence_name(Confidence confidence) {
  switch (confidence) {
    case Confidence::confirmed: return "CONFIRMED";
    case Confidence::likely: return "LIKELY";
    case Confidence::possible: return "POSSIBLE";
    case Confidence::weak: return "WEAK";
    case Confidence::not_listed: return "NOT LISTED";
  }
  return "NOT LISTED";
}

void describe_search(const Searched& s, char* out, size_t cap) {
  if (!out || cap == 0) return;
  if (!s.located) {
    std::snprintf(out, cap, "%s%s", s.builtin ? "Set a US location in Settings to search licences."
                                              : "Built-in list failed to load. Set a US location.",
                  s.card_partial ? " SD database not fully read." : "");
    return;
  }
  char data[48] = "";
  if (s.state_data == DataState::ok) {
    std::snprintf(data, sizeof(data), ", public safety %04u-%02u-%02u", static_cast<unsigned>(s.state_date / 10000),
                  static_cast<unsigned>(s.state_date / 100 % 100), static_cast<unsigned>(s.state_date % 100));
  }
  const char* problem = "";
  switch (s.state_data) {
    case DataState::ok: problem = s.nearby_unread ? ". A nearby state was not read" : ""; break;
    case DataState::not_installed: problem = ". Public safety data not installed"; break;
    case DataState::damaged: problem = ". Public safety data damaged: reflash"; break;
    case DataState::no_memory: problem = ". Public safety data skipped: low memory"; break;
    case DataState::state_missing: problem = ". No public safety data for this state"; break;
  }
  // Two gaps at once get one short line: the long form is cut off on Home before the second one.
  if (s.card_partial && s.state_data == DataState::ok && s.nearby_unread) {
    std::snprintf(out, cap, "%s. Not fully read: your SD card, a nearby state",
                  s.builtin ? "Searched: built-in list" : "BUILT-IN LIST FAILED TO LOAD");
    return;
  }
  // A failed built-in list goes first so a narrow panel cannot cut it off.
  const char* card = s.card ? (s.card_partial ? ", part of your SD card" : ", your SD card")
                            : (s.card_partial ? ". SD database not read" : "");
  std::snprintf(out, cap, "%s%s%s%s", s.builtin ? "Searched: built-in list" : "BUILT-IN LIST FAILED TO LOAD", data,
                card, problem);
}

}  // namespace orcsdr::freq_match

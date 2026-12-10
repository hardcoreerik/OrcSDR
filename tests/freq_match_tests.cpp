// "Match frequencies": ranking, the website builder's SD lists, the shipped per-state data and the
// database listing search. Usage:
//   freq_match_tests <orcsdr_us_fcc.ordb.z> <fcc_states.bin> <orcsdr_us_fcc.orpk>
// where the .orpk is the .ordb.z converted by tools/fcc_database/sd_pack_format.py.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "fcc_state_db.hpp"
#include "freq_match.hpp"
#include "orcsdr_storage.hpp"
#include "p25_decoder_core.hpp"
#include "picked_names.hpp"
#include "rf_database.hpp"

// rf_database.cpp links against the storage layer: a host directory stands in for the SD card
// so the SD pack (us_fcc.orpk) can be checked against the built-in search it replaces.
#include "host_stdio_storage.hpp"
#include "sd_pack_parity.hpp"
namespace orcsdr::p25core {
const char* modulation_name(Modulation) { return "auto"; }
}  // namespace orcsdr::p25core

namespace fm = orcsdr::freq_match;
namespace sdb = orcsdr::fcc_state_db;

static int failures = 0;
#define CHECK(x) \
  do { \
    if (!(x)) { \
      std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
      ++failures; \
    } \
  } while (0)

static std::vector<uint8_t> slurp(const char* path) {
  std::vector<uint8_t> out;
  FILE* f = std::fopen(path, "rb");
  if (!f) {
    std::fprintf(stderr, "cannot open %s\n", path);
    std::exit(2);
  }
  uint8_t chunk[65536];
  size_t n;
  while ((n = std::fread(chunk, 1, sizeof(chunk), f)) > 0) out.insert(out.end(), chunk, chunk + n);
  std::fclose(f);
  return out;
}

static bool read_image(void* context, uint32_t offset, void* out, size_t length) {
  const auto& image = *static_cast<const std::vector<uint8_t>*>(context);
  if (offset > image.size() || length > image.size() - offset) return false;
  std::memcpy(out, image.data() + offset, length);
  return true;
}

static fm::Entry entry(const char* name, uint32_t hz, uint32_t county, int km) {
  fm::Entry e{};
  e.freq_hz = hz;
  e.county_fips = county;
  e.state_fips = static_cast<uint8_t>(county / 1000u);
  e.distance_km = static_cast<int16_t>(km);
  e.origin = fm::Origin::state_db;
  std::snprintf(e.name, sizeof(e.name), "%s", name);
  return e;
}

static const char* county_name(uint32_t fips) { return fips == 41039 ? "Lane" : ""; }

static void ranking() {
  static fm::Matcher m;
  fm::Report r{};
  fm::Query q{};
  q.freq_hz = 154205000;
  q.context = fm::Context::land_mobile;
  q.state_fips = 41;
  q.county_fips = 41039;

  m.reset(q);
  m.report(&r, county_name, "x");
  CHECK(r.confidence == fm::Confidence::not_listed && r.row_count == 0);

  // One licence in the receiver's county is LIKELY, and a far one in the same state is listed after it.
  m.reset(q);
  m.add(entry("FAR DISTRICT", 154205000, 41011, 200));
  m.add(entry("SPRINGFIELD FIRE", 154205000, 41039, 5));
  m.report(&r, county_name, "x");
  CHECK(r.confidence == fm::Confidence::likely);
  CHECK(r.row_count == 2 && std::strcmp(r.rows[0].name, "SPRINGFIELD FIRE") == 0);

  // Two in range: only POSSIBLE. The same licensee twice is one row.
  m.reset(q);
  m.add(entry("SPRINGFIELD FIRE", 154205000, 41039, 5));
  m.add(entry("Springfield Fire", 154205000, 41039, 5));
  m.add(entry("EUGENE FIRE", 154205000, 41039, 8));
  m.report(&r, county_name, "x");
  CHECK(r.confidence == fm::Confidence::possible && r.row_count == 2);

  // A neighbouring channel is reported apart and never as a match.
  m.reset(q);
  m.add(entry("NEXT CHANNEL", 154212500, 41039, 5));
  m.report(&r, county_name, "x");
  CHECK(r.confidence == fm::Confidence::not_listed && r.row_count == 0 && r.adjacent_count == 1);
  CHECK(std::strcmp(r.adjacent[0], "Nearby +7.50 kHz: NEXT CHANNEL  ") == 0);

  // Another state counts only when close.
  m.reset(q);
  m.add(entry("OTHER STATE", 154205000, 53033, 300));
  m.report(&r, county_name, "x");
  CHECK(r.row_count == 0);

  // A matching NAC from the user's own system is CONFIRMED and goes first.
  q.nac = 0x293;
  m.reset(q);
  m.add(entry("LICENSEE", 154205000, 41039, 5));
  fm::Entry user{};
  user.freq_hz = 154205000;
  user.origin = fm::Origin::user_card;
  user.nac = 0x293;
  std::snprintf(user.name, sizeof(user.name), "My system");
  m.add(user);
  m.report(&r, county_name, "x");
  CHECK(r.confidence == fm::Confidence::confirmed && std::strcmp(r.rows[0].name, "My system") == 0);

  // The same system twice on the card with different NACs: the one heard survives the merge, in either order.
  for (int first_matches = 0; first_matches < 2; ++first_matches) {
    m.reset(q);
    user.nac = first_matches ? 0x293 : 0x111;
    m.add(user);
    user.nac = first_matches ? 0x111 : 0x293;
    m.add(user);
    m.report(&r, county_name, "x");
    CHECK(r.confidence == fm::Confidence::confirmed);
  }

  // More candidates than the table holds: the best one still comes first.
  q.nac = 0;
  m.reset(q);
  for (int i = 0; i < 200; ++i) {
    char name[16];
    std::snprintf(name, sizeof(name), "FAR %03d", i);
    m.add(entry(name, 154205000, 41011, 200));
  }
  m.add(entry("OURS", 154205000, 41039, 1));
  m.report(&r, county_name, "x");
  CHECK(std::strcmp(r.rows[0].name, "OURS") == 0 && r.confidence == fm::Confidence::likely);

  CHECK(fm::distance_km(440000, -1230000, 440000, -1230000) == 0);
  CHECK(fm::distance_km(440000, -1230000, 450000, -1230000) == 111);
}

// Statewide 700 MHz systems: the state licence lists no frequencies, so it is only ever a WEAK suggestion.
static void state_channels() {
  // Block edges (47 CFR 90.531(b)(5)): channels 25-36 are state channels, 23/24 and 37/38 are not.
  CHECK(!fm::state_700mhz_channel(769143750) && fm::state_700mhz_channel(769150000));
  CHECK(fm::state_700mhz_channel(769224999) && !fm::state_700mhz_channel(769225000));
  CHECK(fm::state_700mhz_channel(770206250) && fm::state_700mhz_channel(800206250));
  // Channel centres: channel n is 769.003125 + (n-1) x 0.00625 MHz, so block 25-36 runs 769.153125 to 769.221875.
  CHECK(!fm::state_700mhz_channel(769146875) && fm::state_700mhz_channel(769153125));
  CHECK(fm::state_700mhz_channel(769221875) && !fm::state_700mhz_channel(769228125));
  CHECK(!fm::state_700mhz_channel(769243750));   // channels 39-40, the 7CALL50 interoperability pair
  CHECK(!fm::state_700mhz_channel(771500000) && !fm::state_700mhz_channel(775000000) &&
        !fm::state_700mhz_channel(851012500));
  const char* abbr = "";
  CHECK(std::strcmp(fm::state_700mhz_licence(41, &abbr), "WPTZ796") == 0 && std::strcmp(abbr, "OR") == 0);
  CHECK(fm::state_700mhz_licence(2, nullptr) == nullptr);

  static fm::Matcher m;
  fm::Report r{};
  fm::Query q{};
  q.freq_hz = 774293750;
  q.context = fm::Context::land_mobile;
  q.state_fips = 41;
  q.county_fips = 41039;
  q.near_states[0] = 2;    // holds no state licence
  q.near_states[1] = 53;
  m.reset(q);
  m.report(&r, county_name, "x");
  CHECK(r.confidence == fm::Confidence::weak && r.row_count == 2);
  CHECK(std::strcmp(r.rows[0].name, "OR state 700 MHz licence") == 0);
  CHECK(std::strcmp(r.rows[1].name, "WA state 700 MHz licence") == 0);
  CHECK(std::strstr(r.summary, "Not a frequency match") != nullptr);

  // A listed licence on the frequency is the answer instead.
  m.reset(q);
  m.add(entry("SPRINGFIELD FIRE", 774293750, 41039, 5));
  m.report(&r, county_name, "x");
  CHECK(r.row_count == 1 && std::strcmp(r.rows[0].name, "SPRINGFIELD FIRE") == 0);

  // Not off the state channels, not for broadcast or paging, not without a location.
  q.freq_hz = 771500000;
  m.reset(q);
  m.report(&r, county_name, "x");
  CHECK(r.confidence == fm::Confidence::not_listed && r.row_count == 0);
  q.freq_hz = 774293750;
  q.context = fm::Context::paging;
  m.reset(q);
  m.report(&r, county_name, "x");
  CHECK(r.row_count == 0);
  q.context = fm::Context::land_mobile;
  q.state_fips = 0;
  m.reset(q);
  m.report(&r, county_name, "x");
  CHECK(r.row_count == 0);
}

// Names picked from a report: one P25 pick covers the system's channels, and survives the file round trip.
static void picked_names_table() {
  namespace pn = orcsdr::picked_names;
  static pn::Table t;
  pn::Channel control{770206250, 0x9254A, 0x00A}, voice{774293750, 0x9254A, 0x00A};
  CHECK(!t.find(control));
  t.pick(control, "State radio");
  CHECK(std::strcmp(t.find(voice), "State radio") == 0);                    // by system
  CHECK(!t.find(pn::Channel{774293750}));                                   // frequency not seen yet
  CHECK(t.note(voice) && !t.note(voice));
  CHECK(std::strcmp(t.find(pn::Channel{774293750}), "State radio") == 0);   // by frequency, system unknown
  CHECK(!t.find(pn::Channel{774293750, 0x12345, 0x001}));                   // another system on that channel
  t.pick(voice, "Renamed,\nwith a comma");                                  // renames the whole system, one line
  CHECK(std::strcmp(t.find(control), "Renamed,with a comma") == 0);
  t.pick(pn::Channel{154205000}, "Fire");
  CHECK(std::strcmp(t.find(pn::Channel{154205000}), "Fire") == 0 && t.size() == 3);
  t.pick(pn::Channel{154205000}, "");                                       // an empty name changes nothing
  CHECK(t.size() == 3);

  // Picked before the identity was decoded: noting the identified channel spreads it to the system.
  static pn::Table late;
  late.pick(pn::Channel{770206250}, "Early pick");
  CHECK(late.note(control) && !late.note(control) && std::strcmp(late.find(voice), "Early pick") == 0);

  static char text[pn::kFileBytes];
  const size_t n = t.serialize(text, sizeof(text));
  static pn::Table u;
  u.load(text, n);
  CHECK(u.size() == 3 && std::strcmp(u.find(control), "Renamed,with a comma") == 0);
  static const char junk[] = "freq_hz,wacn,sysid,name\nabc,,,x\n155000000,,,\n\n155100000,,,Hand written\r\n";
  u.load(junk, sizeof(junk) - 1);
  CHECK(u.size() == 1 && std::strcmp(u.find(pn::Channel{155100000}), "Hand written") == 0);

  // Full: the oldest goes, and the whole table still fits the file buffer.
  for (uint32_t i = 0; i < pn::kEntries + 5; ++i)
    t.pick(pn::Channel{851000000 + i * 12500, 0xFFFFF, 0xFFF}, "A name that is as long as allowed..");
  CHECK(t.size() == pn::kEntries);
  const size_t full = t.serialize(text, sizeof(text));
  u.load(text, full);
  CHECK(u.size() == pn::kEntries);
}

// The built-in list fails to load once and loads on a retry, whichever step makes the retry.
static void load_retry_order() {
  for (int first_good : {1, 2, 3, 99}) {   // the load attempt that succeeds
    int attempts = 0, listings = 0, nears = 0;
    bool loaded = false;
    const auto load = [&] { if (!loaded) loaded = ++attempts >= first_good; return loaded; };
    const bool ok = fm::list_then_near([&] { if (!load()) return false; ++listings; return true; },
                                       [&] { if (load()) ++nears; });
    CHECK(ok == (first_good <= 3) && listings == (first_good <= 3 ? 1 : 0));
    // Whenever the list loaded, the nearby states were named from it.
    CHECK((nears > 0) == (first_good <= 3));
  }
}

// Lines come out the same however the reads fall, with no newline needed at the end.
static void block_lines() {
  const std::string text = std::string("one\n\ntwo\r\n") + std::string(40, 'x') + "\nlast";
  const std::string want = "[one][][two\r][" + std::string(15, 'x') + "][last]";
  for (const size_t step : {size_t(1), size_t(3), size_t(256)}) {
    size_t at = 0;
    std::string got;
    char line[16];
    fm::for_each_line([&](char* data, size_t size) {
      size_t n = text.size() - at;
      if (n > step) n = step;
      if (n > size) n = size;
      std::memcpy(data, text.data() + at, n);
      at += n;
      return n;
    }, line, sizeof(line), 100, [&](const char* l) { got += std::string("[") + l + "]"; });
    CHECK(got == want);
  }
  unsigned seen = 0;
  char line[16];
  bool sent = false;
  fm::for_each_line([&](char* data, size_t) -> size_t {
    if (sent) return 0;
    sent = true;
    std::memcpy(data, "a\nb\nc\n", 6);
    return 6;
  }, line, sizeof(line), 2, [&](const char*) { ++seen; });
  CHECK(seen == 2);
}

static void sd_lists() {
  fm::Entry e{};
  CHECK(!fm::parse_list_row("freq_hz,freq_mhz,label,mode", false, &e));
  CHECK(fm::parse_list_row("154205000,154.205,\"Fire, \"\"Ops\"\" 1\",NFM\r", false, &e));
  CHECK(e.freq_hz == 154205000 && std::strcmp(e.name, "Fire, \"Ops\" 1") == 0);
  CHECK(e.origin == fm::Origin::user_card && e.kind == fm::Kind::land_mobile);
  CHECK(fm::parse_list_row("152345000,152.345,1200,Hospital pagers", true, &e));
  CHECK(e.kind == fm::Kind::paging && std::strcmp(e.name, "Hospital pagers") == 0);
  CHECK(!fm::parse_list_row("", false, &e));
  CHECK(!fm::parse_list_row("12,x,y", false, &e));
}

struct Found {
  uint32_t freq_hz;
  size_t count = 0, lane = 0;
  bool springfield = false, off_frequency = false;
};
static void on_state_record(void* context, const sdb::Record& r) {
  Found& f = *static_cast<Found*>(context);
  ++f.count;
  if (r.freq_hz != f.freq_hz) f.off_frequency = true;
  if (r.county_fips == 41039) {
    ++f.lane;
    if (std::strstr(r.name, "Springfield") || std::strstr(r.name, "SPRINGFIELD")) f.springfield = true;
  }
}

static void state_data(std::vector<uint8_t> image) {
  Found found{154205000};
  CHECK(sdb::scan_state(read_image, &image, 41, 154205000, 154205000, on_state_record, &found) == sdb::Status::ok);
  CHECK(found.count > 0 && found.lane > 1 && found.springfield && !found.off_frequency);
  CHECK(sdb::scan_state(read_image, &image, 99, 1, 2, on_state_record, &found) == sdb::Status::state_missing);

  std::vector<uint8_t> empty(64, 0xFF);  // an erased partition
  CHECK(sdb::scan_state(read_image, &empty, 41, 1, 2, on_state_record, &found) == sdb::Status::no_database);

  // Every state unpacks and passes its CRC.
  const unsigned states = image[6] | (image[7] << 8);
  for (unsigned i = 0; i < states; ++i) {
    const uint8_t fips = image[16 + 20 * i];
    CHECK(sdb::scan_state(read_image, &image, fips, 0, 0, on_state_record, &found) == sdb::Status::ok);
  }
  // Damage anywhere in a block is refused, not read.
  std::vector<uint8_t> damaged = image;
  const uint32_t offset = image[20] | (image[21] << 8) | (image[22] << 16);
  damaged[offset + 40] ^= 0x55;
  CHECK(sdb::scan_state(read_image, &damaged, image[16], 0, 0, on_state_record, &found) == sdb::Status::damaged);
  std::vector<uint8_t> cut(image.begin(), image.begin() + image.size() / 2);
  CHECK(sdb::scan_state(read_image, &cut, image[16 + 20 * (states - 1)], 0, 0, on_state_record, &found) !=
        sdb::Status::ok);
}

static void search_line() {
  char out[sizeof(fm::Report::searched)];
  fm::Searched s{};
  s.located = s.builtin = true;
  s.state_data = fm::DataState::ok;
  s.state_date = 20261204;
  fm::describe_search(s, out, sizeof(out));
  CHECK(std::strcmp(out, "Searched: built-in list, public safety 2026-12-04") == 0);
  s.state_data = fm::DataState::damaged;
  s.card = true;
  fm::describe_search(s, out, sizeof(out));
  CHECK(std::strstr(out, "damaged") && !std::strstr(out, "2026") && std::strstr(out, "SD card"));
  s.card_partial = true;
  fm::describe_search(s, out, sizeof(out));
  CHECK(std::strstr(out, "part of your SD card"));
  s.card = false;  // a pack that cannot be read, and nothing else on the card
  fm::describe_search(s, out, sizeof(out));
  CHECK(std::strstr(out, "SD database not read"));
  s.located = false;  // no state set: the card is still searched, so the warning still shows
  fm::describe_search(s, out, sizeof(out));
  CHECK(std::strstr(out, "SD database not fully read"));
  s.located = true;
  {
    fm::Searched both = s;
    both.state_data = fm::DataState::ok;
    both.nearby_unread = true;
    both.card_partial = true;
    fm::describe_search(both, out, sizeof(out));
    CHECK(std::strstr(out, "SD card") && std::strstr(out, "nearby state") && std::strlen(out) <= 72);
  }
  s.card_partial = false;
  fm::describe_search(s, out, sizeof(out));
  CHECK(!std::strstr(out, "SD "));
  s.card = true;
  s.builtin = false;
  fm::describe_search(s, out, sizeof(out));
  CHECK(std::strstr(out, "FAILED") && !std::strstr(out, "Searched: built-in"));
}

// A zlib stream of stored blocks, so a test can hand the reader any bytes it likes.
static std::vector<uint8_t> stored(const std::vector<uint8_t>& raw) {
  std::vector<uint8_t> z{0x78, 0x01};
  size_t at = 0;
  do {
    const size_t n = std::min<size_t>(raw.size() - at, 65535);
    z.push_back(at + n == raw.size() ? 1 : 0);
    for (unsigned v : {static_cast<unsigned>(n), static_cast<unsigned>(~n)}) {
      z.push_back(v & 0xFF);
      z.push_back((v >> 8) & 0xFF);
    }
    z.insert(z.end(), raw.begin() + at, raw.begin() + at + n);
    at += n;
  } while (at < raw.size());
  z.insert(z.end(), 4, 0);  // adler32 is not checked
  return z;
}

static std::vector<uint8_t> one_state(const std::vector<uint8_t>& raw) {
  const auto z = stored(raw);
  std::vector<uint8_t> image{'O', 'F', 'D', 'B', 2, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 41, 0, 0, 0};
  for (uint32_t v : {36u, static_cast<uint32_t>(z.size()), static_cast<uint32_t>(raw.size()),
                     orcsdr::rf_db::crc32(raw.data(), raw.size())})
    for (int b = 0; b < 4; ++b) image.push_back((v >> (8 * b)) & 0xFF);
  image.insert(image.end(), z.begin(), z.end());
  return image;
}

// A block that passes its CRC but holds nonsense must be refused, never read past.
static void mutated_blocks() {
  // pool "A\0", one group (service PW) with two records.
  const std::vector<uint8_t> good{2, 0, 0, 0, 1, 0, 0, 0, 'A', 0, 0, 'P', 'W', 2, 2, 39, 4, 39};
  Found found{1250};
  auto image = one_state(good);
  CHECK(sdb::scan_state(read_image, &image, 41, 0, UINT32_MAX, on_state_record, &found) == sdb::Status::ok);
  CHECK(found.count == 2);
  uint32_t seed = 1;
  for (int i = 0; i < 20000; ++i) {
    std::vector<uint8_t> raw = good;
    for (int k = 0; k <= i % 4; ++k) {
      seed = seed * 1103515245u + 12345u;
      raw[(seed >> 8) % raw.size()] = static_cast<uint8_t>(seed >> 20);
    }
    if (i % 7 == 0) raw.resize(8 + (seed >> 4) % (raw.size() - 7));
    image = one_state(raw);
    const auto status = sdb::scan_state(read_image, &image, 41, 0, UINT32_MAX, on_state_record, &found);
    CHECK(status == sdb::Status::ok || status == sdb::Status::damaged);
  }
}

static void listings(const std::vector<uint8_t>& builtin) {
  namespace db = orcsdr::rf_db;
  CHECK(db::init_builtin(builtin.data(), builtin.size()));
  struct Seen {
    size_t n = 0;
    bool outside = false, placed = false;
  } seen;
  CHECK(db::for_each_listing(88000000, 108000000, [](void* context, const db::Listing& item) {
    Seen& s = *static_cast<Seen*>(context);
    ++s.n;
    if (item.match.freq_hz < 88000000 || item.match.freq_hz > 108000000) s.outside = true;
    if (item.has_centroid) s.placed = true;
  }, &seen));
  CHECK(seen.n > 100 && !seen.outside && seen.placed);

  int32_t lat = 0, lon = 0;
  CHECK(db::county_centroid(41039, &lat, &lon) && lat > 420000 && lat < 460000 && lon < -1200000);
  CHECK(!db::county_centroid(99999, &lat, &lon));
  uint8_t states[8]{};
  const size_t n = db::states_near(455200, -1226800, 80.0f, states, 8);  // Portland: Oregon and Washington
  CHECK(std::find(states, states + n, 41) != states + n);
  CHECK(std::find(states, states + n, 53) != states + n);

  // The inflater gives back exactly the stated size or fails.
  const uint8_t packed[] = {0x78, 0x9c, 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x07, 0x00, 0x06, 0x2c, 0x02, 0x15};
  uint8_t out[8]{};
  CHECK(db::inflate_exact(packed, sizeof(packed), out, 5) && std::memcmp(out, "hello", 5) == 0);
  CHECK(!db::inflate_exact(packed, sizeof(packed), out, 4));
  CHECK(!db::inflate_exact(packed, sizeof(packed), out, 6));
  CHECK(db::crc32(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xCBF43926u);
}

// The SD pack, read a block at a time, answers exactly as the old whole-file pack did.
// RF_DB_SD_PARITY_ORDB / RF_DB_SD_PARITY_ORPK optionally add a second, larger data set (for
// example the full 195k-record SD pack and its conversion).
// alt_orpk (optional): the same list converted with another block size, for the replaced-file test.
static void sd_pack(const std::vector<uint8_t>& builtin, const char* builtin_orpk, const char* alt_orpk) {
  const auto r = sd_pack_parity::run(builtin, builtin_orpk, "builtin", alt_orpk ? alt_orpk : "");
  CHECK(r.failures == 0 && r.checks > 1000 && r.lookups_found > 0 && r.listings > 0 && r.area_rows > 0 &&
        r.pocsag_rows > 0);
  const char* big_ordb = std::getenv("RF_DB_SD_PARITY_ORDB");
  const char* big_orpk = std::getenv("RF_DB_SD_PARITY_ORPK");
  if (big_ordb && big_orpk && *big_ordb && *big_orpk) {
    const auto big = sd_pack_parity::run(slurp(big_ordb), big_orpk, "full");
    CHECK(big.failures == 0 && big.checks > 1000 && big.lookups_found > 0);
  }
}

int main(int argc, char** argv) {
  if (argc != 4 && argc != 5) {
    std::fprintf(stderr, "usage: %s <orcsdr_us_fcc.ordb.z> <fcc_states.bin> <orcsdr_us_fcc.orpk> [<other block size .orpk>]\n",
                 argv[0]);
    return 2;
  }
  ranking();
  state_channels();
  load_retry_order();
  block_lines();
  picked_names_table();
  sd_lists();
  state_data(slurp(argv[2]));
  search_line();
  mutated_blocks();
  listings(slurp(argv[1]));
  sd_pack(slurp(argv[1]), argv[3], argc == 5 ? argv[4] : nullptr);
  if (failures) return 1;
  std::puts("freq_match_tests PASS");
  return 0;
}

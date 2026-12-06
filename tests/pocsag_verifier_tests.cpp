#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "pocsag_verifier.hpp"
#include "rf_database.hpp"

// Stub storage symbols required when linking rf_database.cpp without full SD stack
#include "orcsdr_storage.hpp"
namespace orcsdr::storage {
struct File::State {};
File::File(std::shared_ptr<State> state) : state_(std::move(state)) {}
File::operator bool() const { return false; }
size_t File::read(uint8_t*, size_t) { return 0; }
size_t File::read(char*, size_t) { return 0; }
size_t File::readBytes(char*, size_t) { return 0; }
size_t File::readBytesUntil(char, char*, size_t) { return 0; }
size_t File::write(const uint8_t*, size_t) { return 0; }
size_t File::printf(const char*, ...) { return 0; }
size_t File::print(const char*) { return 0; }
bool File::available() const { return false; }
size_t File::size() const { return 0; }
size_t File::position() const { return 0; }
bool File::seek(size_t) { return false; }
bool File::flush() { return false; }
bool File::close() { return true; }
bool File::isDirectory() const { return false; }
const char* File::name() const { return ""; }
uint64_t File::getLastWrite() const { return 0; }
File File::openNextFile() { return {}; }
File FileSystem::open(const char*, const char*, bool) const { return {}; }
bool FileSystem::exists(const char*) const { return false; }
EntryStatus FileSystem::status(const char*) const { return EntryStatus::missing; }
bool FileSystem::mkdir(const char*) const { return false; }
bool FileSystem::remove(const char*) const { return false; }
bool FileSystem::rename(const char*, const char*) const { return false; }
}  // namespace orcsdr::storage

#include "p25_decoder_core.hpp"
namespace orcsdr::p25core {
const char* modulation_name(Modulation) { return "auto"; }
}  // namespace orcsdr::p25core

namespace {
[[noreturn]] void fail(const char* expr, int line) {
  std::fprintf(stderr, "POCSAG_VERIFIER_TEST FAIL line=%d check=%s\n", line, expr);
  std::exit(1);
}
#define CHECK(expr) do { if (!(expr)) fail(#expr, __LINE__); } while (false)

std::vector<uint8_t> read_file_bytes(const char* path) {
  FILE* f = std::fopen(path, "rb");
  CHECK(f != nullptr);
  std::fseek(f, 0, SEEK_END);
  const long sz = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  CHECK(sz > 0);
  std::vector<uint8_t> buf(static_cast<size_t>(sz));
  CHECK(std::fread(buf.data(), 1, buf.size(), f) == buf.size());
  std::fclose(f);
  return buf;
}
}  // namespace

int main(int argc, char** argv) {
  using namespace orcsdr::pocsag_verifier;
  using namespace orcsdr::rf_db;

  // 1. 4-tier classification (narrow in_channel_ratio >= 0.30f, NOT wideband AGC dbfs)
  CHECK(classify(0, 0, 1, 0.15f) == VerifyTier::verified);
  CHECK(classify(2, 0, 0, 0.15f) == VerifyTier::verified);
  CHECK(classify(1, 0, 0, 0.15f) == VerifyTier::weak);
  CHECK(classify(0, 3, 0, 0.15f) == VerifyTier::weak);
  CHECK(classify(0, 0, 0, 0.35f) == VerifyTier::rf_only);
  CHECK(classify(0, 0, 0, 0.15f) == VerifyTier::quiet);  // noise floor ~0.15 stays QUIET

  // 2. US candidate builder: DB local + scan.cfg + US defaults, deduped within 2.5 kHz
  Match db_matches[2]{};
  db_matches[0].freq_hz = 931137500u;
  db_matches[0].county_fips = 41039u;
  db_matches[0].state_fips = 41;
  db_matches[0].source = Source::sd_db_pack;
  std::snprintf(db_matches[0].callsign, sizeof(db_matches[0].callsign), "KNKP219");
  std::snprintf(db_matches[0].entity_name, sizeof(db_matches[0].entity_name), "ARCH WIRELESS");

  db_matches[1].freq_hz = 158700000u;
  db_matches[1].county_fips = 41019u;
  db_matches[1].state_fips = 41;
  db_matches[1].source = Source::sd_db_pack;
  std::snprintf(db_matches[1].callsign, sizeof(db_matches[1].callsign), "WQZ982");
  std::snprintf(db_matches[1].entity_name, sizeof(db_matches[1].entity_name), "DOUGLAS");

  const uint32_t cfg_freqs[] = {931138000u, 152840000u};  // 931.138 is within 2.5k of 931.1375 (DB wins!)
  const uint32_t defaults[] = {152007500u, 152840000u, 931937500u};
  Candidate cands[32]{};
  char summary[36]{};
  const size_t n_us = build_candidates(true, db_matches, 2, 41039u, cfg_freqs, 2, defaults, 3,
                                       TunerRange{}, cands, 32, summary, sizeof(summary));
  CHECK(n_us == 5);  // 931.1375 (DB), 158.7000 (DB), 152.8400 (cfg), 152.0075 (def), 931.9375 (def)
  CHECK(cands[0].freq_hz == 931137500u && cands[0].source == CandidateSource::db_local);
  CHECK(std::strcmp(cands[0].callsign, "KNKP219") == 0);
  CHECK(cands[1].freq_hz == 158700000u && cands[1].source == CandidateSource::db_nearby);
  CHECK(cands[2].freq_hz == 152840000u && cands[2].source == CandidateSource::scan_cfg);
  CHECK(std::strstr(summary, "Local DB") != nullptr);

  // 3. International guard: in_us == false NEVER injects US FCC DB or US defaults when scan.cfg exists
  const uint32_t intl_cfg[] = {153350000u, 466075000u};
  const size_t n_intl = build_candidates(false, db_matches, 2, 0u, intl_cfg, 2, defaults, 3,
                                         TunerRange{}, cands, 32, summary, sizeof(summary));
  CHECK(n_intl == 2);
  CHECK(cands[0].freq_hz == 153350000u && cands[1].freq_hz == 466075000u);
  CHECK(std::strcmp(summary, "pocsag_scan.cfg") == 0);

  // Outside US with empty scan.cfg falls back to defaults
  const size_t n_intl_empty = build_candidates(false, db_matches, 2, 0u, nullptr, 0, defaults, 3,
                                               TunerRange{}, cands, 32, summary, sizeof(summary));
  CHECK(n_intl_empty == 3);
  CHECK(std::strstr(summary, "No scan.cfg") != nullptr);

  // 4. Ranking order: verified > weak > rf_only > quiet
  ChannelState st[4]{};
  st[0].freq_hz = 152007500u; st[0].peak_in_channel_ratio = 0.14f; st[0].peak_dbfs = -80.0f;  // quiet
  st[1].freq_hz = 152840000u; st[1].peak_in_channel_ratio = 0.45f; st[1].peak_dbfs = -42.0f;  // rf_only
  st[2].freq_hz = 158700000u; st[2].corrected = 2; st[2].peak_in_channel_ratio = 0.20f;      // weak
  st[3].freq_hz = 931137500u; st[3].valid = 5; st[3].messages = 2; st[3].peak_in_channel_ratio = 0.62f; st[3].peak_dbfs = -50.0f;
  std::snprintf(st[3].callsign, sizeof(st[3].callsign), "KNKP219");
  std::snprintf(st[3].label, sizeof(st[3].label), "ARCH WIRELESS");
  size_t order[4]{};
  size_t ord_n = 0;
  rank_channels(st, 4, order, &ord_n, 4);
  CHECK(ord_n == 4);
  CHECK(order[0] == 3 && order[1] == 2 && order[2] == 1 && order[3] == 0);

  // 5. Merge-preserving pocsag_scan.cfg writer
  const char existing_cfg[] =
      "dwell_ms=5000\n"
      "# User custom pager\n"
      "153.3500\n"
      "931.1375\n";  // duplicate of verified channel -> should not appear twice
  char merged[1024]{};
  const size_t mlen = format_merged_scan_cfg(st, 4, existing_cfg, std::strlen(existing_cfg),
                                             5000, merged, sizeof(merged));
  CHECK(mlen > 0);
  CHECK(std::strstr(merged, "dwell_ms=5000") != nullptr);
  CHECK(std::strstr(merged, "931.1375  # KNKP219 ARCH WIRELESS (2 msgs, 5 valid)") != nullptr);
  CHECK(std::strstr(merged, "153.3500") != nullptr);
  const char* first_931 = std::strstr(merged, "931.1375");
  CHECK(first_931 != nullptr && std::strstr(first_931 + 8, "931.1375") == nullptr);

  // 6. Metadata-only CSV formatter sanitizes commas and omits message text
  char csv_row[160]{};
  st[3].passes = 2;
  const size_t clen = format_verified_csv_row(st[3], 1234u, "Lane, OR", csv_row, sizeof(csv_row));
  CHECK(clen > 0);
  CHECK(std::strstr(csv_row, "1234,931.1375,VERIFIED,KNKP219,ARCH WIRELESS,Lane  OR,2,5,0,2,-50.0") != nullptr);

  // 7. query_pocsag_nearby against built-in ORDB
  const char* db_path = argc > 1 ? argv[1] : "apps/orcsdr-tab5/main/orcsdr_us_fcc.ordb.z";
  const auto compressed = read_file_bytes(db_path);
  CHECK(init_builtin(compressed.data(), compressed.size()));
  Match lane_pocsag[32]{};
  const size_t n_lane = query_pocsag_nearby(41, 41039, 80.0f, TunerRange{}, lane_pocsag, 32);
  CHECK(n_lane > 0);
  // Outside US (0, 0) must return 0 FCC POCSAG records
  CHECK(query_pocsag_nearby(0, 0, 80.0f, TunerRange{}, lane_pocsag, 32) == 0);
  shutdown();

  // 8. Scopes: 931 MHz (40 ch annotated with DB), 929 MHz (40 ch), Intl/Amateur (zero US FCC)
  Candidate scope_out[64]{};
  char scope_sum[36]{};
  const size_t n_uhf = build_scope_candidates(DiscoverScope::us_uhf, true, db_matches, 2, 41039u,
                                              nullptr, 0, defaults, 3, nullptr, 0,
                                              TunerRange{}, scope_out, 64, scope_sum, sizeof(scope_sum));
  CHECK(n_uhf == 34);
  CHECK(scope_out[0].freq_hz == 462750000u && scope_out[7].freq_hz == 462925000u);
  CHECK(scope_out[8].freq_hz == 454025000u && scope_out[33].freq_hz == 454650000u);

  const size_t n_931 = build_scope_candidates(DiscoverScope::us_931, true, db_matches, 2, 41039u,
                                              nullptr, 0, defaults, 3, nullptr, 0,
                                              TunerRange{}, scope_out, 64, scope_sum, sizeof(scope_sum));
  CHECK(n_931 == 40);
  CHECK(scope_out[0].freq_hz == 931012500u && scope_out[39].freq_hz == 931987500u);
  bool found_knkp = false;
  for (size_t i = 0; i < n_931; ++i) {
    if (scope_out[i].freq_hz == 931137500u && std::strcmp(scope_out[i].callsign, "KNKP219") == 0) {
      found_knkp = true;
    }
  }
  CHECK(found_knkp);

  const size_t n_929 = build_scope_candidates(DiscoverScope::us_929, true, db_matches, 2, 41039u,
                                              nullptr, 0, defaults, 3, nullptr, 0,
                                              TunerRange{}, scope_out, 64, scope_sum, sizeof(scope_sum));
  CHECK(n_929 == 40 && scope_out[0].freq_hz == 929012500u);

  const size_t n_intl_scope = build_scope_candidates(DiscoverScope::intl_amateur, false, db_matches, 2, 0u,
                                                     nullptr, 0, defaults, 3, nullptr, 0,
                                                     TunerRange{}, scope_out, 64, scope_sum, sizeof(scope_sum));
  CHECK(n_intl_scope == 5);
  CHECK(scope_out[0].freq_hz == 439987500u);

  // 9. Watchlist helpers
  uint32_t wl[kWatchlistCapacity]{};
  size_t wl_n = seed_default_watchlist(true, db_matches, 2, cfg_freqs, 2, TunerRange{}, wl, 4);
  CHECK(wl_n == 3);  // 931.1375, 158.7000, 152.8400 (931.138 deduped)
  CHECK(watchlist_contains(wl, wl_n, 931137500u));
  CHECK(watchlist_toggle(wl, &wl_n, kWatchlistCapacity, 931137500u));  // remove
  CHECK(wl_n == 2 && !watchlist_contains(wl, wl_n, 931137500u));
  CHECK(watchlist_toggle(wl, &wl_n, kWatchlistCapacity, 931937500u));  // add
  CHECK(wl_n == 3 && watchlist_contains(wl, wl_n, 931937500u));
  char wl_cfg[256]{};
  CHECK(format_watchlist_cfg(wl, wl_n, wl_cfg, sizeof(wl_cfg)) > 0);
  CHECK(std::strstr(wl_cfg, "931.9375") != nullptr);

  // 10. FastScanner state machine:
  //     (a) 3 quiet channels cycle in 3 * 150 ms = 450 ms and wrap continuously in Watchlist mode
  FastScanner fs;
  const uint32_t wl_freqs[3] = {931137500u, 158700000u, 152840000u};
  fs.start(wl_freqs, 3, true, 0u, 1000u);
  CHECK(fs.active() && fs.index() == 0 && fs.pass() == 1);
  auto a = fs.tick(1100u, 0.14f, false, 0, 0, 0);
  CHECK(!a.retune && !a.record_sample);  // < 150 ms
  a = fs.tick(1150u, 0.15f, false, 0, 0, 0);
  CHECK(a.record_sample && a.sample_index == 0 && a.retune && a.retune_hz == 158700000u);
  a = fs.tick(1300u, 0.14f, false, 0, 0, 0);
  CHECK(a.record_sample && a.sample_index == 1 && a.retune && a.retune_hz == 152840000u);
  a = fs.tick(1450u, 0.14f, false, 0, 0, 0);
  CHECK(a.record_sample && a.sample_index == 2 && a.pass_completed && a.completed_pass == 1 &&
        a.retune && a.retune_hz == 931137500u && fs.pass() == 2);

  //     (b) Carrier trigger promotes to hold (6000 ms), extends (+3000 ms) on decoded page, and caps at max_hold_ms
  fs.start(wl_freqs, 3, false, kFastDiscoverHoldMaxMs, 2000u);
  a = fs.tick(2080u, 0.45f, false, 0, 0, 0);  // >= 60ms with ratio >= 0.30 -> hold!
  CHECK(!a.retune && fs.holding());
  a = fs.tick(6500u, 0.45f, true, 2, 0, 1);   // message arrives -> extends hold to 9500 ms
  CHECK(!a.retune && fs.holding());
  a = fs.tick(8200u, 0.15f, false, 2, 0, 1);  // still holding (until 9500 ms)
  CHECK(!a.retune && fs.holding());
  a = fs.tick(9500u, 0.15f, false, 2, 0, 1);  // hold expires -> advance!
  CHECK(a.record_sample && a.sample_index == 0 && a.retune && !fs.holding());

  std::printf("POCSAG_VERIFIER_TESTS PASS\n");
  return 0;
}

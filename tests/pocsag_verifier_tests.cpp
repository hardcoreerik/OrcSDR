#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "pocsag_verifier.hpp"
#include "pocsag_store.hpp"
#include "rf_database.hpp"

// A host directory stands in for the SD card, so the block-format SD pack can be checked.
#include "host_stdio_storage.hpp"
#include "sd_pack_parity.hpp"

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
  CHECK(n_us == 11);  // 2 DB + 1 cfg + 7 nationwide 929/931 + 152.0075 (931.9375 deduped)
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

  // 7b. The same POCSAG (and every other) query against the block-format SD pack of the same
  //     data must give the same rows: the pack is read a block at a time instead of whole.
  const char* orpk_path = argc > 2 ? argv[2] : nullptr;
  CHECK(orpk_path != nullptr);
  {
    const auto parity = sd_pack_parity::run(compressed, orpk_path, "pocsag");
    CHECK(parity.failures == 0 && parity.pocsag_rows > 0);
    // Lane County through the SD pack: identical rows, now marked as SD pack rows.
    CHECK(init_builtin(compressed.data(), compressed.size()));
    Match ref_rows[32]{};
    const size_t n_ref = query_pocsag_nearby(41, 41039, 80.0f, TunerRange{}, ref_rows, 32);
    namespace fs = std::filesystem;
    // A directory this run created: create_directory says false when the name is taken.
    fs::path root;
    do {
      root = fs::temp_directory_path() / ("orcsdr-pocsag-sdpack-" + std::to_string(std::random_device{}()));
    } while (!fs::create_directory(root));
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "orcsdr" / "db", ec);
    fs::copy_file(orpk_path, root / "orcsdr" / "db" / "us_fcc.orpk", ec);
    host_storage_root() = root.string();
    orcsdr::storage::FileSystem sd;
    CHECK(load_sd_overlay(sd, 41) && sd_pack_has_names());
    Match sd_rows[32]{};
    const size_t n_sd = query_pocsag_nearby(41, 41039, 80.0f, TunerRange{}, sd_rows, 32);
    CHECK(n_sd == n_ref && n_sd == n_lane);
    for (size_t i = 0; i < n_sd; ++i) {
      CHECK(sd_rows[i].source == Source::sd_db_pack && sd_pack_parity::same_match(sd_rows[i], ref_rows[i]));
    }
    shutdown();
    host_storage_root().clear();
    fs::remove_all(root, ec);
  }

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

  // 13. 5 honest badges (QUIET / RF ONLY / PLAIN / ENCRYPTED / MIXED)
  CHECK(classify_badge(0, 0, 0, 0, 0.12f) == ChannelBadge::quiet);
  CHECK(classify_badge(0, 0, 0, 0, 0.40f) == ChannelBadge::rf_only);
  CHECK(classify_badge(3, 0, 4, 0, 0.50f) == ChannelBadge::plain);
  CHECK(classify_badge(0, 2, 4, 0, 0.50f) == ChannelBadge::encrypted);
  CHECK(classify_badge(2, 1, 6, 0, 0.50f) == ChannelBadge::mixed);

  // 14. /orcsdr/pocsag_channels.csv round-trip + custom label preservation over FCC DB
  {
    ChannelState chs[2]{};
    chs[0].freq_hz = 931862500u;
    chs[0].plain_messages = 3;
    chs[0].encrypted_messages = 1;
    chs[0].messages = 4;
    chs[0].valid = 10;
    chs[0].passes = 2;
    chs[0].protocol_mask = kProtoFlex;
    chs[0].custom_label = true;
    chs[0].peak_in_channel_ratio = 0.72f;
    chs[0].peak_dbfs = -38.5f;
    std::snprintf(chs[0].label, sizeof(chs[0].label), "Spok, Multi-Hospital");

    char csv[1024]{};
    const size_t csv_len = format_channels_csv(chs, 2, csv, sizeof(csv));
    CHECK(csv_len > 0);
    ChannelState parsed[4]{};
    const size_t pn = parse_channels_csv(csv, csv_len, parsed, 4);
    CHECK(pn == 1);
    CHECK(parsed[0].freq_hz == 931862500u);
    CHECK(parsed[0].custom_label && std::strcmp(parsed[0].label, "Spok  Multi-Hospital") == 0);
    CHECK(parsed[0].plain_messages == 3 && parsed[0].encrypted_messages == 1);
    CHECK(parsed[0].protocol_mask == kProtoFlex);

    ChannelState fresh[1]{};
    fresh[0].freq_hz = 931862500u;
    std::snprintf(fresh[0].label, sizeof(fresh[0].label), "931 MHz paging");
    merge_saved_channels(fresh, 1, parsed, pn);
    CHECK(fresh[0].custom_label && std::strcmp(fresh[0].label, "Spok  Multi-Hospital") == 0);
    CHECK(fresh[0].protocol_mask == kProtoFlex);
  }

  // 15. Long dwell (PAT 30s) in FastScanner
  {
    FastScanner long_fs;
    long_fs.start(wl_freqs, 2, false, kFastDiscoverHoldMaxMs, 1000u, dwell_preset_ms(DwellPreset::patient_30s));
    auto la = long_fs.tick(10000u, 0.10f, false, 0, 0, 0);
    CHECK(!la.retune && !la.record_sample);  // still waiting during 30s dwell
    la = long_fs.tick(31000u, 0.10f, false, 0, 0, 0);
    CHECK(la.record_sample && la.retune && la.retune_hz == 158700000u);
  }

  // 16. Wideband 960 kHz burst block builder (931 MHz 40 channels -> 2 blocks) + FFT burst detection
  {
    uint32_t band931[40]{};
    for (uint32_t i = 0; i < 40; ++i) band931[i] = 931012500u + i * 25000u;
    WidebandBlock blocks[4]{};
    const size_t nb = build_wideband_blocks(band931, 40, blocks, 4, 720000u);
    CHECK(nb == 2);
    CHECK(blocks[0].member_count + blocks[1].member_count == 40);

    float power[2048]{};
    for (size_t b = 0; b < 2048; ++b) power[b] = 1.0f;
    // Noise only -> no burst
    auto nh = detect_wideband_burst(power, 2048, 960000u, blocks[0], band931, 40, 9.0f);
    CHECK(!nh.detected);
    // Inject +20 dB carrier on blocks[0]'s first member
    const uint32_t target_hz = band931[blocks[0].member_indices[0]];
    const int64_t off_hz = static_cast<int64_t>(target_hz) - static_cast<int64_t>(blocks[0].center_hz);
    const size_t tbin = static_cast<size_t>(1024 + static_cast<int>(static_cast<double>(off_hz) / (960000.0 / 2048.0)));
    power[tbin] = 100.0f;
    auto bh = detect_wideband_burst(power, 2048, 960000u, blocks[0], band931, 40, 9.0f);
    CHECK(bh.detected && bh.freq_hz == target_hz && bh.snr_db >= 19.0f);
  }

  // 17. Frequency-keyed pocsag_store::Table + CSV round-trip
  {
    CHECK(orcsdr::pocsag_store::Table::self_check());
    orcsdr::pocsag_store::Table tbl;
    CHECK(tbl.record_hit_freq(931862500u, 123456u, 5000u) == 0);
    CHECK(tbl.record_hit_freq(152007500u, 123456u, 6000u) == 1);  // same capcode on different freq = distinct entry!
    CHECK(tbl.set_alias_freq(931862500u, 123456u, "Hosp A"));
    CHECK(tbl.set_group_freq(931862500u, 123456u, "Med"));
    CHECK(tbl.set_watched_freq(931862500u, 123456u, true));
    CHECK(tbl.set_muted_freq(152007500u, 123456u, true));
    CHECK(!tbl.is_muted(931862500u, 123456u));
    CHECK(tbl.is_muted(152007500u, 123456u));
    char cap_csv[1024]{};
    const size_t clen = tbl.format_csv(cap_csv, sizeof(cap_csv));
    CHECK(clen > 0);
    orcsdr::pocsag_store::Table tbl2;
    CHECK(tbl2.load_csv(cap_csv, clen) == 2);
    CHECK(tbl2.is_muted(152007500u, 123456u));
    const int idx = tbl2.find_freq(931862500u, 123456u);
    CHECK(idx >= 0 && std::strcmp(tbl2.at(static_cast<size_t>(idx))->alias, "Hosp A") == 0);
  }

  // 18. Strict FCC Paging-Only filtering + CSV v2 hidden/notes persistence & v1 backward-compat
  {
    orcsdr::rf_db::Match matches[4]{};
    matches[0].freq_hz = 152007500u;
    std::snprintf(matches[0].service_code, sizeof(matches[0].service_code), "PW");
    std::snprintf(matches[0].entity_name, sizeof(matches[0].entity_name), "Hospital");
    matches[1].freq_hz = 454375000u;
    std::snprintf(matches[1].service_code, sizeof(matches[1].service_code), "CD");
    std::snprintf(matches[1].entity_name, sizeof(matches[1].entity_name), "Silke Voice");
    matches[2].freq_hz = 931137500u;
    std::snprintf(matches[2].service_code, sizeof(matches[2].service_code), "CD");
    std::snprintf(matches[2].entity_name, sizeof(matches[2].entity_name), "AMS 931 Pager");
    matches[3].freq_hz = 454900000u;
    std::snprintf(matches[3].service_code, sizeof(matches[3].service_code), "CG");
    std::snprintf(matches[3].entity_name, sizeof(matches[3].entity_name), "AirGround");

    CHECK(is_strict_paging_match(matches[0]));
    CHECK(!is_strict_paging_match(matches[1]));
    CHECK(is_strict_paging_match(matches[2]));
    CHECK(is_non_paging_service(matches[3].service_code));

    Candidate cands[16]{};
    char sum[40]{};
    const size_t n_strict = build_scope_candidates(
        DiscoverScope::local_db, true, matches, 4, 41039, nullptr, 0, nullptr, 0,
        nullptr, 0, orcsdr::rf_db::TunerRange{}, cands, 16, sum, sizeof(sum), true);
    CHECK(n_strict == 9);  // 2 strict DB + 7 US nationwide 929/931 presets
    CHECK(cands[0].freq_hz == 152007500u && std::strcmp(cands[0].service_code, "PW") == 0);
    CHECK(cands[1].freq_hz == 931137500u);

    const size_t n_all = build_scope_candidates(
        DiscoverScope::local_db, true, matches, 4, 41039, nullptr, 0, nullptr, 0,
        nullptr, 0, orcsdr::rf_db::TunerRange{}, cands, 16, sum, sizeof(sum), false);
    CHECK(n_all == 10);  // CG is always excluded (3 DB + 7 US nationwide presets)

    ChannelState st[2]{};
    st[0].freq_hz = 454375000u;
    st[0].hidden = true;
    std::snprintf(st[0].label, sizeof(st[0].label), "Silke Voice");
    std::snprintf(st[0].notes, sizeof(st[0].notes), "DMR voice repeater");
    st[1].freq_hz = 931862500u;
    st[1].plain_messages = 3;
    std::snprintf(st[1].notes, sizeof(st[1].notes), "Local hospital");

    char csv[1024]{};
    const size_t len = format_channels_csv(st, 2, csv, sizeof(csv));
    CHECK(len > 0);
    ChannelState parsed[4]{};
    const size_t pn = parse_channels_csv(csv, len, parsed, 4);
    CHECK(pn == 2);
    CHECK(parsed[0].hidden && std::strcmp(parsed[0].notes, "DMR voice repeater") == 0);
    CHECK(!parsed[1].hidden && std::strcmp(parsed[1].notes, "Local hospital") == 0);

    // Backward-compatible 11-column v1 row
    const char* v1 = "freq_hz,badge,proto,custom,passes,plain,enc,valid,peak_ratio_pct,peak_dbfs_x10,label\n"
                     "931862500,2,2,1,4,5,0,10,60,-420,Legacy Hospital\n";
    ChannelState v1p[2]{};
    CHECK(parse_channels_csv(v1, std::strlen(v1), v1p, 2) == 1);
    CHECK(!v1p[0].hidden && v1p[0].notes[0] == '\0' && std::strcmp(v1p[0].label, "Legacy Hospital") == 0);
  }

  // 19. Wideband 2.304 MHz single-block 929 MHz packing + snap + blind out-of-DB peak discovery
  {
    uint32_t band929[40]{};
    for (uint32_t i = 0; i < 40; ++i) band929[i] = 929012500u + i * 25000u;
    WidebandBlock blocks[4]{};
    const size_t nb = build_wideband_blocks(band929, 40, blocks, 4, 1920000u);
    CHECK(nb == 1);
    CHECK(blocks[0].member_count == 40);

    CHECK(snap_paging_channel_hz(929614000u) == 929612500u);
    CHECK(snap_paging_channel_hz(454372000u) == 454375000u);

    // Build a subset list missing 929.8125 MHz, inject a +20 dB peak at 929.8125 and DC spike at center
    uint32_t listed[2] = {band929[0], band929[1]};
    WidebandBlock b2{};
    b2.center_hz = 929500000u;
    b2.member_indices[0] = 0;
    b2.member_indices[1] = 1;
    b2.member_count = 2;

    float power[2048]{};
    for (size_t i = 0; i < 2048; ++i) power[i] = 1.0f;
    power[1024] = 500.0f;  // DC spike must be ignored
    const double hz_per_bin = 2304000.0 / 2048.0;
    const size_t blind_bin = static_cast<size_t>(1024 + static_cast<int>((929812500.0 - 929500000.0) / hz_per_bin));
    power[blind_bin] = 120.0f;

    auto bh = detect_wideband_burst(power, 2048, 2304000u, b2, listed, 2, 9.0f, true);
    CHECK(bh.detected && bh.unlisted && bh.freq_hz == 929812500u);

    // When excluded (e.g. cooldown / hidden), must NOT fire
    const uint32_t excl[1] = {929812500u};
    auto bh2 = detect_wideband_burst(power, 2048, 2304000u, b2, listed, 2, 9.0f, true, excl, 1);
    CHECK(!bh2.detected);
  }

  // 20. Option 4: FastScanner holds on frag_in_flight past initial/max hold and enforces kFastFragHoldMaxMs cap
  {
    FastScanner fs;
    const uint32_t chs[2] = {931862500u, 929612500u};
    fs.start(chs, 2, true, kFastDiscoverHoldMaxMs, 1000u, kFastProbeDwellMs);
    auto a = fs.tick(1100u, 0.50f, true, 1, 0, 0, true);
    CHECK(!a.retune && fs.holding());
    // Past kFastDiscoverHoldMaxMs (15s), still holding while frag_in_flight=true and < kFastFragHoldMaxMs (20s)
    a = fs.tick(18000u, 0.0f, false, 1, 0, 0, true);
    CHECK(!a.retune && fs.holding());
    // Once frag_in_flight clears after normal hold expired, retunes immediately
    a = fs.tick(18100u, 0.0f, false, 1, 0, 0, false);
    CHECK(a.retune && a.retune_hz == 929612500u);

    // Stuck frag_in_flight=true must still release at kFastFragHoldMaxMs (20s)
    fs.start(chs, 2, true, kFastDiscoverHoldMaxMs, 1000u, kFastProbeDwellMs);
    a = fs.tick(1100u, 0.50f, true, 1, 0, 0, true);
    CHECK(!a.retune && fs.holding());
    a = fs.tick(20900u, 0.0f, false, 1, 0, 0, true);
    CHECK(!a.retune);
    a = fs.tick(21100u, 0.0f, false, 1, 0, 0, true);
    CHECK(a.retune && a.retune_hz == 929612500u);
  }

  // 21. Option 3: 3.072 MS/s single-block packing of 929.1625..931.9375 MHz + edge-bin detection
  {
    const uint32_t wl8[8] = {
        929937500u, 931862500u, 929612500u, 931837500u,
        931887500u, 931912500u, 931937500u, 929162500u,
    };
    WidebandBlock blocks[4]{};
    const size_t nb = build_wideband_blocks(wl8, 8, blocks, 4, 2800000u);
    CHECK(nb == 1);
    CHECK(blocks[0].member_count == 8);
    CHECK(blocks[0].center_hz == 930550000u);

    float power[2048]{};
    const double hz_per_bin = 3072000.0 / 2048.0;
    for (uint32_t edge_hz : {929162500u, 931937500u}) {
      for (size_t i = 0; i < 2048; ++i) power[i] = 1.0f;
      const int bin = 1024 + static_cast<int>((static_cast<int64_t>(edge_hz) - 930550000ll) / hz_per_bin);
      CHECK(bin > 0 && bin < 2047);
      power[bin] = 100.0f;
      auto bh = detect_wideband_burst(power, 2048, 3072000u, blocks[0], wl8, 8, 9.0f, false);
      CHECK(bh.detected && !bh.unlisted && bh.freq_hz == edge_hz);
    }
  }

  // 22. Every member of every block is detectable, at both burst rates, including the edges after the DC shift
  {
    const uint32_t edge3[3] = {929012500u, 930412500u, 931812500u};  // 2.8 MHz span, middle channel on DC
    uint32_t raster[117]{};
    for (uint32_t i = 0; i < 117; ++i) raster[i] = 929012500u + i * 25000u;  // 929.0125..931.9125
    const uint32_t pair[2] = {931862500u, 931887500u};
    const uint32_t lone[1] = {152840000u};
    const uint32_t wide[3] = {929012500u, 929962500u, 930912500u};  // 1.9 MHz span, middle channel on DC
    const struct { const uint32_t* hz; size_t n; } sets[] = {
        {edge3, 3}, {raster, 117}, {pair, 2}, {lone, 1}, {wide, 3}};
    for (const uint32_t rate : {2304000u, 3072000u}) {
      for (const auto& set : sets) {
        WidebandBlock blocks[8]{};
        const size_t nb = build_wideband_blocks(set.hz, set.n, blocks, 8, wideband_span_cap_hz(rate));
        size_t members = 0;
        for (size_t k = 0; k < nb; ++k) {
          members += blocks[k].member_count;
          for (size_t m = 0; m < blocks[k].member_count; ++m) {
            const uint32_t f = set.hz[blocks[k].member_indices[m]];
            float power[2048];
            for (float& p : power) p = 1.0f;
            const double bin_hz = rate / 2048.0;
            power[1024 + static_cast<int>((static_cast<double>(f) - blocks[k].center_hz) / bin_hz)] = 100.0f;
            const auto hit = detect_wideband_burst(power, 2048, rate, blocks[k], set.hz, set.n, 9.0f);
            // Neighbouring raster channels share window edges, so any channel within 12.5 kHz counts.
            CHECK(hit.detected && !hit.unlisted);
            CHECK((hit.freq_hz > f ? hit.freq_hz - f : f - hit.freq_hz) <= 12500u);
          }
        }
        CHECK(members == set.n);
      }
    }
  }

  // 23. The DC guard still holds after a block is split, and a widely spaced list keeps every channel.
  {
    const uint32_t shrunk[] = {929012500u, 929490000u, 929962500u, 930912500u};
    WidebandBlock blocks[4]{};
    const size_t nb = build_wideband_blocks(shrunk, 4, blocks, 4, wideband_span_cap_hz(2304000u));
    size_t members = 0;
    for (size_t k = 0; k < nb; ++k) {
      for (size_t m = 0; m < blocks[k].member_count; ++m, ++members) {
        const uint32_t f = shrunk[blocks[k].member_indices[m]];
        const uint32_t d = f > blocks[k].center_hz ? f - blocks[k].center_hz : blocks[k].center_hz - f;
        CHECK(d >= kWidebandDcGuardHz && d <= wideband_span_cap_hz(2304000u) / 2u);
      }
    }
    CHECK(members == 4);

    uint32_t wide[48];
    for (uint32_t i = 0; i < 16; ++i) {
      wide[i * 3] = 150000000u + 4000000u * i;
      wide[i * 3 + 1] = wide[i * 3] + 950000u;
      wide[i * 3 + 2] = wide[i * 3] + 1900000u;
    }
    static WidebandBlock many[256];
    const size_t wide_nb = build_wideband_blocks(wide, 48, many, 256, wideband_span_cap_hz(2304000u));
    members = 0;
    for (size_t k = 0; k < wide_nb; ++k) members += many[k].member_count;
    CHECK(members == 48);
  }

  std::printf("POCSAG_VERIFIER_TESTS PASS\n");
  return 0;
}

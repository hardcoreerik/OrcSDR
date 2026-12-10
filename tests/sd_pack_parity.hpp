#pragma once
// SD pack parity: the block-format SD pack (/orcsdr/db/us_fcc.orpk, read a block at a time) must
// give exactly the results the old whole-file pack gave. The old pack was searched with the same
// in-PSRAM ORDB code that still serves the built-in database, so the reference is that code run
// on the same data: load an ORDB as the built-in list, record every answer, then load the
// converted .orpk of the same ORDB on a host "SD card" and ask again. Every SD answer must match
// the reference field for field, with source sd_db_pack in place of builtin_fcc.
// Needs host_stdio_storage.hpp linked in the same binary.

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "host_stdio_storage.hpp"
#include "rf_database.hpp"
#include "rf_sd_pack.hpp"

namespace sd_pack_parity {

namespace db = orcsdr::rf_db;

struct Result {
  size_t checks = 0;
  size_t failures = 0;
  size_t records = 0;
  size_t lookups_found = 0;
  size_t listings = 0;
  size_t area_rows = 0;
  size_t pocsag_rows = 0;
  size_t ram_bytes = 0;
};

// from_pack: `sd` came from the SD pack, so a built-in reference row must read sd_db_pack.
inline bool same_match(const db::Match& sd, const db::Match& ref, bool from_pack = true) {
  return sd.freq_hz == ref.freq_hz && sd.county_fips == ref.county_fips && sd.state_fips == ref.state_fips &&
         sd.category == ref.category && sd.mod_tag == ref.mod_tag && sd.out_of_range == ref.out_of_range &&
         std::strcmp(sd.callsign, ref.callsign) == 0 && std::strcmp(sd.entity_name, ref.entity_name) == 0 &&
         std::strcmp(sd.service_code, ref.service_code) == 0 && std::strcmp(sd.system_id, ref.system_id) == 0 &&
         ((from_pack && ref.source == db::Source::builtin_fcc && sd.source == db::Source::sd_db_pack) ||
          ((!from_pack || ref.source != db::Source::builtin_fcc) && sd.source == ref.source));
}

inline bool same_listing(const db::Listing& sd, const db::Listing& ref, bool from_pack = true) {
  return same_match(sd.match, ref.match, from_pack) && sd.nac == ref.nac && sd.has_centroid == ref.has_centroid &&
         sd.lat_e4 == ref.lat_e4 && sd.lon_e4 == ref.lon_e4;
}

struct Area {
  uint8_t state;
  uint32_t county;
};

inline std::vector<db::Listing> collect(uint32_t lo, uint32_t hi) {
  std::vector<db::Listing> out;
  db::for_each_listing(lo, hi, [](void* ctx, const db::Listing& item) {
    static_cast<std::vector<db::Listing>*>(ctx)->push_back(item);
  }, &out);
  return out;
}

// ordb_z: a zlib ORDB v1 (the built-in list or the old SD pack). orpk_path: the same data
// converted by tools/fcc_database/sd_pack_format.py. alt_orpk_path (optional): the same data
// converted with another block size, a different file of the same name, used to replace the pack
// on the card while it is loaded.
inline Result run(const std::vector<uint8_t>& ordb_z, const std::string& orpk_path, const char* label,
                  const std::string& alt_orpk_path = std::string()) {
  Result res;
  int shown = 0;
  const auto check = [&](bool ok, const char* what, size_t index) {
    ++res.checks;
    if (ok) return;
    ++res.failures;
    if (shown++ < 12) std::fprintf(stderr, "SD_PACK_PARITY[%s] mismatch: %s #%zu\n", label, what, index);
  };

  db::shutdown();
  host_storage_root().clear();
  if (!db::init_builtin(ordb_z.data(), ordb_z.size())) {
    check(false, "init_builtin reference", 0);
    return res;
  }
  res.records = db::builtin_record_count();

  // Sample frequencies and areas from the data itself.
  const std::vector<db::Listing> all = collect(0, UINT32_MAX);
  check(all.size() == res.records, "reference listing count", all.size());
  std::vector<uint32_t> freqs;
  const size_t fstep = std::max<size_t>(1, all.size() / 1200);
  for (size_t i = 0; i < all.size(); i += fstep) freqs.push_back(all[i].match.freq_hz);
  std::vector<Area> areas = {{41, 41039}, {41, 0}, {0, 41039}, {6, 6037}, {48, 48201}, {0, 0}};
  const size_t astep = std::max<size_t>(1, all.size() / 6);
  for (size_t i = astep / 2; i < all.size(); i += astep) {
    areas.push_back({all[i].match.state_fips, all[i].match.county_fips});
  }
  const bool big = res.records > 20000;
  const size_t area_queries = big ? 5 : areas.size();

  // Reference answers from the in-PSRAM ORDB search.
  const uint32_t offsets[] = {0u, 1000u, 0xFFFFFFFFu - 6249u};  // +0, +1 kHz, -6.25 kHz (wraps)
  const uint32_t tolerances[] = {2500u, 12500u};
  struct LookupRef {
    bool found;
    db::Match m;
  };
  struct LookupQuery {
    uint32_t freq, tol;
    Area area;
  };
  std::vector<LookupRef> lookups;
  std::vector<LookupQuery> queries;
  for (uint32_t f : freqs)
    for (uint32_t off : offsets)
      for (uint32_t tol : tolerances)
        for (size_t a = 0; a < 6; ++a) {
          LookupRef r{};
          r.found = db::lookup_by_freq(f + off, areas[a].state, areas[a].county, tol, &r.m);
          lookups.push_back(r);
          queries.push_back({f + off, tol, areas[a]});
        }

  struct Window {
    uint32_t lo, hi;
  };
  std::vector<Window> windows = {{88000000u, 108000000u}, {929000000u, 932000000u}, {150000000u, 151000000u}};
  if (!big) windows.push_back({0u, UINT32_MAX});
  for (size_t i = 0; i < freqs.size(); i += 4) windows.push_back({freqs[i] - 12500u, freqs[i] + 12500u});
  std::vector<std::vector<db::Listing>> listing_refs;
  for (const Window& w : windows) listing_refs.push_back(collect(w.lo, w.hi));

  db::TunerRange gap{};
  gap.has_e4000_gap = true;
  gap.min_hz = 500000u;
  struct AreaCfg {
    size_t cap;
    bool include_oor;
    const db::TunerRange* tuner;
  };
  const db::TunerRange plain{};
  const AreaCfg cfgs[] = {{48, true, &plain}, {600, false, &gap}};
  const db::ServiceFilter filters[] = {
      db::ServiceFilter::all, db::ServiceFilter::public_safety, db::ServiceFilter::pocsag,
      db::ServiceFilter::fm_broadcast, db::ServiceFilter::am_broadcast, db::ServiceFilter::airband,
      db::ServiceFilter::weather};
  std::vector<std::vector<db::Match>> area_refs;
  std::vector<db::Match> buf(600);
  for (size_t a = 0; a < area_queries; ++a)
    for (const db::ServiceFilter f : filters)
      for (const AreaCfg& c : cfgs) {
        const size_t n = db::query_by_area(areas[a].state, areas[a].county, f, *c.tuner, buf.data(), c.cap,
                                           c.include_oor);
        area_refs.emplace_back(buf.begin(), buf.begin() + n);
      }
  const float radii[] = {80.0f, 250.0f};
  const size_t pocsag_caps[] = {32, 256};
  std::vector<std::vector<db::Match>> pocsag_refs;
  for (const Area& a : areas)
    for (const float r : radii)
      for (const size_t c : pocsag_caps) {
        const size_t n = db::query_pocsag_nearby(a.state, a.county, r, plain, buf.data(), c);
        pocsag_refs.emplace_back(buf.begin(), buf.begin() + n);
      }

  // Put the converted pack on a host "SD card" and load it next to the same built-in list.
  namespace fs = std::filesystem;
  // A directory this run created: create_directory says false when the name is taken.
  fs::path root;
  do {
    root = fs::temp_directory_path() / ("orcsdr-sdpack-" + std::string(label) + "-" + std::to_string(std::random_device{}()));
  } while (!fs::create_directory(root));
  std::error_code ec;
  fs::create_directories(root / "orcsdr" / "db", ec);
  fs::copy_file(orpk_path, root / "orcsdr" / "db" / "us_fcc.orpk", fs::copy_options::overwrite_existing, ec);
  check(!ec, "copy pack", 0);
  host_storage_root() = root.string();
  orcsdr::storage::FileSystem sd;
  check(db::load_sd_overlay(sd, 0), "load_sd_overlay", 0);
  check(db::sd_pack_has_names(), "sd_pack_has_names", 0);
  check(db::sd_pack_record_count() == res.records, "sd_pack_record_count", db::sd_pack_record_count());
  res.ram_bytes = db::sd_pack_ram_bytes();
  // Resident PSRAM: the index (9 bytes a block), service codes, status line and lookup memo.
  check(res.ram_bytes > 0 && res.ram_bytes < 16u * 1024u, "pack PSRAM under 16 KB", res.ram_bytes);

  char status[192]{};
  db::sd_pack_status(status, sizeof(status));
  check(std::strstr(status, "counties shared with the built-in list") != nullptr, "county table shared", 0);

  // Pass 0: county centres from the built-in table (identical to the pack's, checked at load).
  // Pass 1: the pack's own county table read from SD per query, as when the two differ.
  for (int pass = 0; pass < 2; ++pass) {
    db::set_sd_pack_county_sharing(pass == 0);
    size_t k = 0;
    for (uint32_t f : freqs)
      for (uint32_t off : offsets)
        for (uint32_t tol : tolerances)
          for (size_t a = 0; a < 6; ++a, ++k) {
            if (pass == 1 && k % 16 != 0) continue;
            db::Match m{};
            const bool found = db::lookup_by_freq(f + off, areas[a].state, areas[a].county, tol, &m);
            const LookupRef& r = lookups[k];
            check(found == r.found && (!found || same_match(m, r.m)), "lookup_by_freq", k);
            if (pass == 0) res.lookups_found += found ? 1 : 0;
          }

    for (size_t w = 0; w < windows.size(); ++w) {
      const auto got = collect(windows[w].lo, windows[w].hi);
      const auto& ref = listing_refs[w];
      // The pack's listings come first, then the built-in list's own.
      bool ok = got.size() == 2 * ref.size();
      for (size_t i = 0; ok && i < ref.size(); ++i) {
        ok = same_listing(got[i], ref[i]) && same_listing(got[ref.size() + i], ref[i], false);
      }
      check(ok, "for_each_listing", w);
      if (pass == 0) res.listings += ref.size();
    }

    k = 0;
    for (size_t a = 0; a < area_queries; ++a)
      for (const db::ServiceFilter f : filters)
        for (const AreaCfg& c : cfgs) {
          const size_t n = db::query_by_area(areas[a].state, areas[a].county, f, *c.tuner, buf.data(), c.cap,
                                             c.include_oor);
          const auto& ref = area_refs[k];
          bool ok = n == ref.size();
          for (size_t i = 0; ok && i < n; ++i) ok = same_match(buf[i], ref[i]);
          check(ok, "query_by_area", k);
          if (pass == 0) res.area_rows += ref.size();
          ++k;
        }

    k = 0;
    for (const Area& a : areas)
      for (const float r : radii)
        for (const size_t c : pocsag_caps) {
          const size_t n = db::query_pocsag_nearby(a.state, a.county, r, plain, buf.data(), c);
          const auto& ref = pocsag_refs[k];
          bool ok = n == ref.size();
          for (size_t i = 0; ok && i < n; ++i) ok = same_match(buf[i], ref[i]);
          check(ok, "query_pocsag_nearby", k);
          if (pass == 0) res.pocsag_rows += ref.size();
          ++k;
        }

  }
  db::set_sd_pack_county_sharing(true);

  // A repeated lookup (a screen refreshing its label) is answered from the memo, identically.
  if (!lookups.empty()) {
    for (size_t i = 0; i < 3; ++i) {
      db::Match m{};
      const bool found = db::lookup_by_freq(freqs[0], areas[0].state, areas[0].county, tolerances[0], &m);
      check(found == lookups[0].found && (!found || same_match(m, lookups[0].m)), "memo repeat", i);
    }
  }

  // The card going away, a file replaced under a loaded pack, and the block cache. Two found
  // lookups far apart in frequency, so they sit in different blocks; `near` has a county.
  size_t near = SIZE_MAX, far = SIZE_MAX;
  for (size_t k = 0; k < queries.size(); ++k) {
    if (!lookups[k].found || queries[k].tol != tolerances[0] || queries[k].area.county == 0) continue;
    if (near == SIZE_MAX || queries[k].freq < queries[near].freq) near = k;
    if (far == SIZE_MAX || queries[k].freq > queries[far].freq) far = k;
  }
  const std::string card = root.string();
  const std::string no_card = (root / "no-card").string();
  const auto ask = [&](size_t k, const char* what) {
    db::set_sd_pack_county_sharing(true);  // also empties the lookup memo
    db::Match m{};
    const LookupQuery& q = queries[k];
    const bool found = db::lookup_by_freq(q.freq, q.area.state, q.area.county, q.tol, &m);
    check(found && same_match(m, lookups[k].m), what, k);
  };
  if (near != SIZE_MAX && far != SIZE_MAX && queries[far].freq - queries[near].freq > 50000000u) {
    // The pack file is opened once and kept. Alternating two blocks misses the one-block cache
    // every time, so each lookup reads the card, and none of them looks the file up by name.
    ask(far, "lookup that leaves far's block cached");
    const size_t opens_before = orcsdr::storage::host_detail::opens;
    for (size_t i = 0; i < 4; ++i) ask(i % 2 ? far : near, "uncached lookup on the open pack");
    check(orcsdr::storage::host_detail::opens == opens_before, "uncached lookups reuse the open pack",
          orcsdr::storage::host_detail::opens - opens_before);
    // A lookup whose block cannot be read is not remembered: once the card is back, the pack
    // answers (a remembered miss would leave the built-in list answering instead).
    ask(far, "lookup before card loss");  // the block cache now holds far's block
    host_storage_root() = no_card;
    {
      const LookupQuery& q = queries[near];
      db::Match m{};
      (void)db::lookup_by_freq(q.freq, q.area.state, q.area.county, q.tol, &m);
      check(m.source != db::Source::sd_db_pack, "no pack answer without the card", near);
      host_storage_root() = card;
      m = {};
      const bool found = db::lookup_by_freq(q.freq, q.area.state, q.area.county, q.tol, &m);
      check(found && same_match(m, lookups[near].m), "failed read not remembered", near);
    }
    // The block just read answers a repeat from the cache, with no card at all.
    host_storage_root() = no_card;
    ask(near, "lookup from the block cache");
    check(db::sd_pack_ram_bytes() < 32u * 1024u, "pack PSRAM with the block cache under 32 KB",
          db::sd_pack_ram_bytes());
    // The pack's own county table cannot be read (no card): the built-in centres stand in, so
    // the distance filter still applies and the answer is unchanged.
    db::set_sd_pack_county_sharing(false);
    {
      const LookupQuery& q = queries[near];
      db::Match m{};
      const bool found = db::lookup_by_freq(q.freq, q.area.state, q.area.county, q.tol, &m);
      check(found && same_match(m, lookups[near].m), "built-in county fallback", near);
    }
    // Same, where the 80 km filter decides the answer: no state given, a county given, nothing
    // licensed nearby but something elsewhere on that frequency. Without county centres the far
    // record would come back.
    host_storage_root() = card;
    // queries[k + 1] is the same frequency asked from Los Angeles County: found there.
    for (size_t k = 0; k + 1 < queries.size(); ++k) {
      const LookupQuery& q = queries[k];
      if (q.area.state != 0 || q.area.county == 0 || lookups[k].found) continue;
      if (queries[k + 1].area.county != 6037 || !lookups[k + 1].found) continue;
      db::set_sd_pack_county_sharing(true);
      db::Match m{};
      (void)db::lookup_by_freq(q.freq, 0, q.area.county, q.tol, &m);  // caches the block
      host_storage_root() = no_card;
      db::set_sd_pack_county_sharing(false);
      m = {};
      check(!db::lookup_by_freq(q.freq, 0, q.area.county, q.tol, &m), "built-in county fallback filters", k);
      host_storage_root() = card;
      break;
    }
    db::set_sd_pack_county_sharing(true);

    // The pack file replaced while loaded (same records, other block size): the next read sees
    // the change, opens the new file and answers from it.
    if (!alt_orpk_path.empty()) {
      const size_t blocks_before = db::sd_pack_ram_bytes();
      fs::copy_file(alt_orpk_path, root / "orcsdr" / "db" / "us_fcc.orpk", fs::copy_options::overwrite_existing, ec);
      check(!ec, "replace pack", 0);
      ask(far, "lookup after the file was replaced");
      db::sd_pack_status(status, sizeof(status));
      check(db::sd_pack_has_names() && db::sd_pack_record_count() == res.records &&
                db::sd_pack_ram_bytes() != blocks_before,
            "replaced pack reopened", db::sd_pack_ram_bytes());
      // And back again, noticed this time by a scan, which then delivers every listing once.
      fs::copy_file(orpk_path, root / "orcsdr" / "db" / "us_fcc.orpk", fs::copy_options::overwrite_existing, ec);
      const auto got = collect(windows[0].lo, windows[0].hi);
      const auto& ref = listing_refs[0];
      bool ok = got.size() == 2 * ref.size();
      for (size_t i = 0; ok && i < ref.size(); ++i) {
        ok = same_listing(got[i], ref[i]) && same_listing(got[ref.size() + i], ref[i], false);
      }
      check(ok, "scan after the file was replaced", 0);
    }
  } else {
    check(false, "card-loss test lookups", near);
  }

  // An upload over USB: the firmware says so, and the new file is in use at the next question
  // with no card read needed to notice (the memo and the block cache are dropped).
  if (near != SIZE_MAX && far != SIZE_MAX && !alt_orpk_path.empty()) {
    const auto card_file = root / "orcsdr" / "db" / "us_fcc.orpk";
    ask(near, "lookup before upload");
    const size_t ram_before = db::sd_pack_ram_bytes();
    fs::copy_file(alt_orpk_path, card_file, fs::copy_options::overwrite_existing, ec);
    db::note_sd_file_changed("/orcsdr/db/us_fcc.orpk");
    check(!db::sd_pack_has_names(), "upload drops the index at once", 0);
    ask(near, "lookup after upload");
    check(db::sd_pack_has_names() && db::sd_pack_ram_bytes() != ram_before, "uploaded pack in use", 0);

    // A replacement that cannot be used (cut short): no crash, the pack answers nothing, an area
    // query says it is incomplete, and a good file is picked up again without a reload.
    fs::copy_file(orpk_path, card_file, fs::copy_options::overwrite_existing, ec);
    fs::resize_file(card_file, 100, ec);
    db::set_sd_pack_county_sharing(true);
    {
      const LookupQuery& q = queries[far];
      db::Match m{};
      (void)db::lookup_by_freq(q.freq, q.area.state, 0, q.tol, &m);  // notices without a note
      (void)db::lookup_by_freq(q.freq, q.area.state, q.area.county, q.tol, &m);
      check(m.source != db::Source::sd_db_pack && !db::sd_pack_has_names(), "unusable replacement", far);
      db::Match rows[8]{};
      bool complete = true;
      (void)db::query_by_area(q.area.state, q.area.county, db::ServiceFilter::all, db::TunerRange{}, rows, 8,
                              true, &complete);
      check(!complete, "incomplete area query is reported", 0);
    }
    fs::copy_file(orpk_path, card_file, fs::copy_options::overwrite_existing, ec);
    ask(near, "lookup after a good file came back");
    check(db::sd_pack_has_names(), "pack recovered", 0);
    {
      db::Match rows[8]{};
      bool complete = false;
      (void)db::query_by_area(queries[near].area.state, queries[near].area.county, db::ServiceFilter::all,
                              db::TunerRange{}, rows, 8, true, &complete);
      check(complete, "complete area query is reported", 0);
    }
  }

  // Deferred (boot): nothing opens the pack until asked to, then it answers as when loaded at once.
  if (near != SIZE_MAX) {
    db::set_sd_pack_county_sharing(true);
    check(db::load_sd_overlay(sd, 0, true), "load_sd_overlay deferred", 0);
    const size_t opens_before = orcsdr::storage::host_detail::opens;
    const LookupQuery& q = queries[near];
    db::Match m{};
    (void)db::lookup_by_freq(q.freq, q.area.state, q.area.county, q.tol, &m);
    db::Match rows[8]{};
    bool complete = true;
    (void)db::query_by_area(41, 41039, db::ServiceFilter::all, db::TunerRange{}, rows, 8, true, &complete);
    check(m.source != db::Source::sd_db_pack && !complete && !db::sd_pack_has_names() &&
              orcsdr::storage::host_detail::opens == opens_before,
          "deferred pack is not opened by queries", 0);
    db::load_deferred_sd_pack();
    check(db::sd_pack_has_names(), "deferred pack loaded", 0);
    ask(near, "lookup after the deferred load");
  }

  // A card that cannot say whether the file is there (not "no such file") is an error, not a removal.
  {
    host_storage_root() = (root / "orcsdr" / "db" / "us_fcc.orpk").string();  // below a file: ENOTDIR
    const char* why = "";
    const auto p = db::sd_pack::Pack::open(sd, db::sd_pack::kPath, &why);
    check(!p && std::strcmp(why, "open") == 0, "unreadable card is not 'missing'", 0);
    host_storage_root() = (root / "no-card").string();
    const auto q = db::sd_pack::Pack::open(sd, db::sd_pack::kPath, &why);
    check(!q && std::strcmp(why, "missing") == 0, "absent file is 'missing'", 0);
    host_storage_root() = root.string();
  }

  // An old whole-file pack alone is never loaded, and the status line says why.
  fs::remove(root / "orcsdr" / "db" / "us_fcc.orpk", ec);
  fs::copy_file(orpk_path, root / "orcsdr" / "db" / "us_fcc.ordb.z", ec);
  check(db::load_sd_overlay(sd, 0), "load_sd_overlay legacy", 0);
  db::sd_pack_status(status, sizeof(status));
  check(!db::sd_pack_has_names() && db::sd_pack_record_count() == 0 && db::sd_pack_ram_bytes() == 0,
        "legacy pack not loaded", 0);
  check(std::strstr(status, "old whole-file format") != nullptr, "legacy status line", 0);

  // A damaged pack is rejected whole at load, never half-used.
  {
    std::vector<char> bytes;
    if (FILE* f = std::fopen(orpk_path.c_str(), "rb")) {
      char chunk[65536];
      size_t got = 0;
      while ((got = std::fread(chunk, 1, sizeof(chunk), f)) > 0) bytes.insert(bytes.end(), chunk, chunk + got);
      std::fclose(f);
    }
    if (bytes.size() > 200) {
      bytes[100] ^= 0x5A;  // inside the tables: the meta CRC no longer matches
      if (FILE* f = std::fopen((root / "orcsdr" / "db" / "us_fcc.orpk").string().c_str(), "wb")) {
        std::fwrite(bytes.data(), 1, bytes.size(), f);
        std::fclose(f);
      }
      check(db::load_sd_overlay(sd, 0), "load_sd_overlay damaged", 0);
      db::sd_pack_status(status, sizeof(status));
      check(!db::sd_pack_has_names() && std::strstr(status, "rejected (crc)") != nullptr, "damaged pack rejected", 0);
      // A pack that is there but unusable leaves area answers partial, until it is removed.
      db::Match rows[8]{};
      bool complete = true;
      (void)db::query_by_area(41, 41039, db::ServiceFilter::all, db::TunerRange{}, rows, 8, true, &complete);
      check(!complete, "rejected pack: area answer is partial", 0);
      fs::remove(root / "orcsdr" / "db" / "us_fcc.orpk", ec);
      db::note_sd_file_changed("/orcsdr/DB/US_FCC.ORPK");  // FAT: the same file
      (void)db::query_by_area(41, 41039, db::ServiceFilter::all, db::TunerRange{}, rows, 8, true, &complete);
      check(complete, "removed pack: area answer is complete", 0);
    }
  }

  db::shutdown();
  host_storage_root().clear();
  fs::remove_all(root, ec);
  std::printf("SD_PACK_PARITY[%s] records=%zu checks=%zu failures=%zu lookups_found=%zu listings=%zu "
              "area_rows=%zu pocsag_rows=%zu pack_psram=%zu B\n",
              label, res.records, res.checks, res.failures, res.lookups_found, res.listings, res.area_rows,
              res.pocsag_rows, res.ram_bytes);
  return res;
}

}  // namespace sd_pack_parity

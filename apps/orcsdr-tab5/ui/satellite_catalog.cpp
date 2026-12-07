#include "satellite_catalog.hpp"

#include <cctype>
#include <cstring>
#include <iterator>

namespace orcsdr::satellite {
namespace {

using C = Category;
using L = Liveness;
using M = Mode;
using H = Handling;
using D = DopplerPolicy;

// Sources (checked 2026-12-07; details and links in
// docs/research/satellite-user-needs.md section 4):
//   ARISS station status 2026-11-24, ANS-340 2026-12-06 (ISS),
//   AMSAT FM summary 2026-11-15, linear summary 2026-10-31,
//   digipeater list 2026-11-19, NOAA NESDIS/OSPO 2025 decommission notices,
//   WMO OSCAR and SatNOGS DB (Meteor-M N2-3 / N2-4).
// Catalog numbers are only filled in where they are long-established; newer
// objects join by alias until a number is curated.
constexpr CatalogEntry kCatalog[] = {
    {"METEOR-M2-3", 57166, {"METEOR-M2 3", "METEOR-M 2-3", nullptr}, C::weather, L::active,
     "LRPT 137.9 (alt 137.1); channels swap without notice",
     {{"LRPT", 137900000, 150000, M::lrpt, H::record_only, D::off, L::active},
      {"LRPT ALT", 137100000, 150000, M::lrpt, H::record_only, D::off, L::intermittent}},
     2, true},
    {"METEOR-M2-4", 59051, {"METEOR-M2 4", "METEOR-M 2-4", nullptr}, C::weather, L::active,
     "Shares 137.9 with M2-3 at times; occasional TX glitches",
     {{"LRPT", 137900000, 150000, M::lrpt, H::record_only, D::off, L::active},
      {"LRPT ALT", 137100000, 150000, M::lrpt, H::record_only, D::off, L::intermittent}},
     2, true},
    {"ISS", 25544, {"ISS (ZARYA)", "ISS", nullptr}, C::iss, L::active,
     "2026 radios are UHF; SSTV is event-based",
     {{"FM VOICE", 437800000, 12500, M::fm_voice, H::listen, D::track, L::active},
      {"APRS", 437825000, 12500, M::aprs, H::listen, D::track, L::active},
      {"SSTV", 437550000, 12500, M::sstv, H::listen, D::track, L::intermittent}},
     3, true},
    {"SO-50", 27607, {"SO-50", "SAUDISAT 1C", nullptr}, C::fm, L::active,
     "FM repeater, 67 Hz up",
     {{"FM", 436795000, 12500, M::fm_voice, H::listen, D::track, L::active}}, 1, true},
    {"AO-123", 0, {"AO-123", "ASRTU-1", nullptr}, C::fm, L::active, "FM repeater",
     {{"FM", 435400000, 12500, M::fm_voice, H::listen, D::track, L::active}}, 1, true},
    {"SO-131", 101101, {"SO-131", "UNNE-1B", nullptr}, C::fm, L::active,
     "New Nov 2026; OMM-only (no TLE)",
     {{"FM", 436888000, 12500, M::fm_voice, H::listen, D::track, L::active}}, 1, true},
    {"AO-91", 43017, {"AO-91", "FOX-1B", "RADFXSAT"}, C::fm, L::intermittent,
     "Sunlight only (battery)",
     {{"FM", 145960000, 12500, M::fm_voice, H::listen, D::track, L::intermittent}}, 1, true},
    {"PO-101", 43678, {"PO-101", "DIWATA-2B", "DIWATA-2"}, C::fm, L::intermittent,
     "Scheduled; reported failing",
     {{"FM", 145900000, 12500, M::fm_voice, H::listen, D::track, L::intermittent}}, 1, false},
    {"IO-86", 40931, {"IO-86", "LAPAN-A2", nullptr}, C::fm, L::intermittent,
     "Equatorial orbit; scheduled FM and APRS",
     {{"FM", 435880000, 12500, M::fm_voice, H::listen, D::track, L::intermittent},
      {"APRS", 145825000, 12500, M::aprs, H::listen, D::track, L::intermittent}},
     2, false},
    {"RS-44", 44909, {"RS-44", "DOSAAF-85", nullptr}, C::linear, L::active,
     "Linear USB 435.610-435.670; SSB demod not yet available",
     {{"BEACON CW", 435605000, 3000, M::cw_beacon, H::record_only, D::track, L::active},
      {"PASSBAND", 435640000, 60000, M::ssb, H::record_only, D::track, L::active}},
     2, true},
    {"AO-7", 7530, {"AO-7", "OSCAR 7", nullptr}, C::linear, L::intermittent,
     "Sunlight only; Mode B 145.925-145.975",
     {{"MODE B", 145950000, 50000, M::ssb, H::record_only, D::track, L::intermittent}}, 1, true},
    {"FO-29", 24278, {"FO-29", "JAS-2", nullptr}, C::linear, L::inactive,
     "Eclipse season silence from 17 Nov; back mid-Dec 2026",
     {{"BEACON CW", 435795000, 3000, M::cw_beacon, H::record_only, D::track, L::inactive},
      {"PASSBAND", 435850000, 100000, M::ssb, H::record_only, D::track, L::inactive}},
     2, true},
    {"AO-73", 39444, {"AO-73", "FUNCUBE-1", nullptr}, C::digital, L::active,
     "1k2 BPSK telemetry; transponder in eclipse",
     {{"TELEMETRY", 145935000, 3000, M::bpsk, H::record_only, D::track, L::active}}, 1, true},
    {"NO-44", 26931, {"NO-44", "PCSAT", nullptr}, C::digital, L::intermittent,
     "APRS digipeater 145.825",
     {{"APRS", 145825000, 12500, M::aprs, H::listen, D::track, L::intermittent}}, 1, true},
    {"SONATE-2", 0, {"SONATE-2", nullptr, nullptr}, C::digital, L::active,
     "APRS digipeater DP0SNX",
     {{"APRS", 145825000, 12500, M::aprs, H::listen, D::track, L::active}}, 1, true},
    {"AO-27", 22825, {"AO-27", "EYESAT A", nullptr}, C::fm, L::inactive,
     "Non-operational (AMSAT Feb 2026)",
     {{"FM", 436795000, 12500, M::fm_voice, H::listen, D::track, L::inactive}}, 1, false},
    {"NOAA 15", 25338, {"NOAA 15", nullptr, nullptr}, C::weather, L::decommissioned,
     "APT ended 19 Aug 2025",
     {{"APT", 137620000, 40000, M::apt, H::not_receivable, D::off, L::decommissioned}}, 1, false},
    {"NOAA 18", 28654, {"NOAA 18", nullptr, nullptr}, C::weather, L::decommissioned,
     "Decommissioned 6 Jun 2025",
     {{"APT", 137912500, 40000, M::apt, H::not_receivable, D::off, L::decommissioned}}, 1, false},
    {"NOAA 19", 33591, {"NOAA 19", nullptr, nullptr}, C::weather, L::decommissioned,
     "Decommissioned Aug 2025",
     {{"APT", 137100000, 40000, M::apt, H::not_receivable, D::off, L::decommissioned}}, 1, false},
};

bool equals_ignore_case(const char* a, const char* b) {
  for (; *a && *b; ++a, ++b)
    if (std::toupper(static_cast<unsigned char>(*a)) != std::toupper(static_cast<unsigned char>(*b)))
      return false;
  return *a == *b;
}

// Element-set names often carry suffixes such as "SO-50 [+]" or
// "ISS (ZARYA)"; match the alias as a whole-word prefix.
bool name_matches(const char* object_name, const char* alias) {
  if (!object_name || !alias) return false;
  while (*object_name == ' ') ++object_name;
  const size_t n = std::strlen(alias);
  for (size_t i = 0; i < n; ++i) {
    if (object_name[i] == '\0') return false;
    if (std::toupper(static_cast<unsigned char>(object_name[i])) !=
        std::toupper(static_cast<unsigned char>(alias[i])))
      return false;
  }
  const char next = object_name[n];
  return next == '\0' || next == ' ' || next == '(' || next == '[';
}

}  // namespace

const char* const kCatalogVerified = "2026-12-07";

size_t catalog_count() { return std::size(kCatalog); }

const CatalogEntry* catalog_entry(size_t index) {
  return index < std::size(kCatalog) ? &kCatalog[index] : nullptr;
}

const CatalogEntry* find_by_norad(uint32_t norad_id) {
  if (norad_id == 0) return nullptr;
  for (const auto& entry : kCatalog)
    if (entry.norad_id == norad_id) return &entry;
  return nullptr;
}

int match_catalog(uint32_t norad_id, const char* object_name) {
  for (size_t i = 0; i < std::size(kCatalog); ++i)
    if (norad_id != 0 && kCatalog[i].norad_id == norad_id) return static_cast<int>(i);
  // Alias join only for entries without a curated number, so a different
  // object that happens to share a name cannot capture a numbered entry.
  for (size_t i = 0; i < std::size(kCatalog); ++i) {
    if (kCatalog[i].norad_id != 0) continue;
    for (const char* alias : kCatalog[i].aliases)
      if (alias && (name_matches(object_name, alias) || (object_name && equals_ignore_case(object_name, alias))))
        return static_cast<int>(i);
  }
  return -1;
}

const char* category_label(Category category) {
  switch (category) {
    case Category::weather: return "WEATHER";
    case Category::iss: return "ISS";
    case Category::fm: return "FM";
    case Category::linear: return "LINEAR";
    case Category::digital: return "DIGITAL";
    default: return "ALL";
  }
}

const char* liveness_label(Liveness liveness) {
  switch (liveness) {
    case Liveness::active: return "ACTIVE";
    case Liveness::intermittent: return "SOMETIMES";
    case Liveness::inactive: return "SILENT";
    default: return "RETIRED";
  }
}

const char* mode_label(Mode mode) {
  switch (mode) {
    case Mode::fm_voice: return "FM";
    case Mode::aprs: return "APRS";
    case Mode::sstv: return "SSTV";
    case Mode::lrpt: return "LRPT";
    case Mode::apt: return "APT";
    case Mode::ssb: return "SSB";
    case Mode::cw_beacon: return "CW";
    case Mode::bpsk: return "BPSK";
    default: return "GMSK";
  }
}

const char* handling_label(Handling handling) {
  switch (handling) {
    case Handling::listen: return "LISTEN";
    case Handling::record_only: return "RECORD IQ";
    default: return "NOT RECEIVABLE";
  }
}

const Transmitter* primary_transmitter(const CatalogEntry& entry) {
  if (entry.transmitter_count == 0) return nullptr;
  for (uint8_t i = 0; i < entry.transmitter_count; ++i) {
    const Transmitter& tx = entry.transmitters[i];
    if (tx.liveness == Liveness::active && tx.handling != Handling::not_receivable) return &tx;
  }
  return &entry.transmitters[0];
}

bool catalog_self_check() {
  for (const auto& entry : kCatalog) {
    if (entry.transmitter_count == 0 || entry.transmitter_count > kMaxTransmitters) return false;
    if (entry.norad_id == 0 && entry.aliases[0] == nullptr) return false;
    for (uint8_t i = 0; i < entry.transmitter_count; ++i) {
      const Transmitter& tx = entry.transmitters[i];
      // RTL-SDR tuning range and a plausible channel width.
      if (tx.downlink_hz < 24000000u || tx.downlink_hz > 1766000000u) return false;
      if (tx.bandwidth_hz == 0 || tx.bandwidth_hz > 2000000u) return false;
      if (tx.mode == Mode::apt && entry.liveness != Liveness::decommissioned) return false;
    }
  }
  const CatalogEntry* iss = find_by_norad(25544);
  return iss && iss->transmitters[0].downlink_hz == 437800000u && match_catalog(0, "ASRTU-1") >= 0 &&
         match_catalog(25544, "ISS (ZARYA)") >= 0 && match_catalog(99999, "SO-50") < 0;
}

}  // namespace orcsdr::satellite

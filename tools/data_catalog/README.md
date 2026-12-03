# Data-catalog staging

Runtime radio databases are generated from archived/reviewed source snapshots;
the source dumps themselves are not committed to the firmware tree. Every
runtime artifact is validated against the parser that consumes it before it
can be marked installed.

## Worldwide aviation catalog

The preferred runtime file is `/orcsdr/data/aviation.idx` using **ORCAIR3**.
The catalog-v1 pack slot remains named `aviation`; firmware also accepts the
legacy manifest id `faa_aviation` and legacy runtime path
`/orcsdr/data/faa_aviation.idx`. ORCAIR2 and coordinate-bearing legacy
ORCCAT1 rows remain readable for migration, but new worldwide releases should
use ORCAIR3.

### What ORCAIR3 contains

Each communication row preserves:

- Airport coordinates, country, identifier and airport name.
- Published channel designator in Hz.
- Actual RF carrier frequency in Hz.
- Channel spacing: 8,333 Hz when the channel designator identifies an 8.33 kHz
  channel, or 0 when the source does not provide enough information. For
  25 kHz-grid values the carrier equals the channel, but spacing remains
  unknown because OurAirports does not publish the assigned channel spacing.
- Normalized service type.
- Source class, source name and display label.

The receiver tunes the RF carrier. User-facing aviation displays show the
published channel designator and show the carrier separately whenever they
differ. For 8.33 kHz channelization, the builder maps the 5 kHz channel
designator grid to the 8.333 kHz RF carrier grid; it does not simply tune the
displayed channel number. Unrecognized spacing is preserved unchanged and
marked unknown rather than guessed.

Controlled-service classes are TOWER, GROUND, APPROACH, DEPARTURE, CENTER and
CLEARANCE. CTAF, UNICOM, AFIS, flight information, flight service and radio
records remain available to AirBand, but are not mislabeled as controlled ATC.
ATIS and weather broadcasts are also retained as distinct service classes.

### Worldwide baseline — OurAirports

OurAirports publishes worldwide `airports.csv` and
`airport-frequencies.csv` exports as Public Domain. The generator tags these
records `COMMUNITY`: public-domain redistribution does not make a community
record an officially verified frequency.

For a reproducible worldwide release, download the source snapshots and run:

```bash
python tools/data_catalog/prepare_worldwide_aviation_pack.py \
  --output-dir artifacts/aviation
```

This produces:

- `aviation.idx` — ORCAIR3 runtime database for the Tab5.
- `aviation-source.zip` — exact CSV source snapshots, audit report and metadata.
- `aviation-sdcard.zip` — optional preseed package with the correct
  `orcsdr/data/aviation.idx` path and matching version marker; extract it to
  the Tab5 microSD root if in-device download is unavailable.
- `aviation-report.json` — record counts, service breakdown and country coverage.
- `aviation-pack-metadata.json` — source URLs, retrieval date, hashes, license
  statement, runtime size and coverage report.

For an offline/reproducible build from an already archived snapshot:

```bash
python tools/data_catalog/prepare_worldwide_aviation_pack.py \
  --source-dir path/to/ourairports-snapshot \
  --output-dir artifacts/aviation \
  --snapshot-date YYYY-MM-DD
```

The lower-level generator can still build country/region/radius subsets:

```bash
python tools/data_catalog/build_ourairports_aviation_index.py \
  --airports airports.csv \
  --frequencies airport-frequencies.csv \
  --country SG \
  --output aviation.idx
```

`--country` and `--region` are repeatable. `--center-lat`,
`--center-lon`, and `--radius-nm` can build a location-bounded pack. Omit
these filters for the single worldwide catalog intended for normal OrcSDR
installations.

### Measured worldwide snapshot — 2026-12-02

The December 2, 2026 OurAirports snapshot produced:

| Measurement | Result |
|---|---:|
| Airport source rows | 86,436 |
| Frequency source rows | 30,404 |
| Runtime VHF communication records | 27,772 |
| Airports with at least one VHF record | 11,127 |
| Airports with a controlled-service candidate | 6,152 |
| Countries with any VHF records | 236 |
| Countries with controlled-service candidates | 221 |
| 8.33 kHz channel-designator records | 1,222 |
| Records with unknown spacing | 26,550 |
| ORCAIR3 runtime size | 3,488,525 bytes |
| Source snapshot ZIP size | 4,142,174 bytes |
| Optional SD-card preseed ZIP | 579,512 bytes |

The 6,152 figure is a **service-classification candidate count**, not an
authoritative count of every airport with operational ATC. It is derived from
OurAirports' community type/description fields using explicit service rules.
Fifteen country/territory codes with VHF records had no controlled-service
candidate in this snapshot. Their codes are listed in
`countries_without_controlled_service` in the report. These are explicit
enrichment targets, not proof that those jurisdictions have no ATC. The source
data is not an official global AIP database and does not guarantee accuracy or
completeness. The report includes service and country breakdowns so missing
or weak regions can be targeted for official enrichment.

The report also lists 11 source country or territory codes with no usable VHF
records: AD, GS, HM, LI, MC, MS, PS, SM, TF, VA and XP. It includes
airport counts by source country and excludes 19 identical runtime records.

### Official enrichment

National AIP/eAIP or other authority feeds should normalize to ORCAIR3 and use
source class `OFFICIAL` only when the authority and redistribution terms
support that designation. Licensed feeds use `LICENSED`. Keep source URL,
effective/source date and redistribution terms in the release catalog/archive.
Do not scrape and redistribute an AIP merely because it is publicly viewable;
country-specific terms still apply.

### Legacy FAA pack

`faa_aviation_atc_lane_county.csv` and
`build_faa_aviation_index.py` remain for backward-compatible coordinate-
bearing ORCCAT1 generation. The generic ORCCAT1 JSON record index is not an
aviation catalog and must be rejected by the AirBand parser/installer.

## Device distribution

The worldwide runtime index is small enough to include in the standard Tab5
SD-card provisioning image. The signed catalog downloader also publishes the
same runtime pack so a device can download, hash-verify, validate and install
it directly over Wi-Fi into `/orcsdr/data/aviation.idx`. The source ZIP is
kept with the release for provenance; the firmware does not parse it.

A missing, corrupt or incompatible aviation catalog must never be presented
as an unexplained filename. The Tab5 should offer direct download/repair, show
when Wi-Fi or an SD card is required, and report progress/failure clearly.
Only a catalog that passes the AirBand row parser may be reported as installed.

The preparation script does not sign or publish a release. Merge the generated
runtime/source artifacts into the full catalog input and use the existing
signed catalog release process. The aviation pack input may also name the
optional `sdcard` ZIP; `build_catalog.py` copies it into the release directory
as a human-downloadable preseed asset, but deliberately does not put it in the
device manifest. The Tab5 downloads the runtime index and source archive
through the signed catalog instead. Do not commit signing keys or source CSV
dumps.

## Provenance rule

The runtime database is contextual metadata, not RF-decoded identity. OrcSDR
may display a nearby airport/service association alongside measured
frequency/signal, but it must not claim that a transmission belongs to an
airport/controller or aircraft solely because the frequency matches a database
record.

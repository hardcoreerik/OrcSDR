# OrcSDR data catalog

The Tab5 downloads signed `catalog-v1.json` from the `data-catalog-v1`
GitHub Release. The user can check for updates in **Settings → Data & Maps**,
or choose **Download** directly from a dashboard when required data is missing.
The direct-download path fetches and verifies the signed manifest, then installs
the selected pack without requiring a separate catalog-check step.

Catalog downloads are stored on the Tab5 microSD card under `/orcsdr/data/`.
OrcSDR never sends Wi-Fi credentials, receiver coordinates, private labels, or
live traffic data to the catalog service.

Each pack has a compact runtime index and a corresponding preserved source
archive. Both are streamed to `*.part`, SHA-256 checked and format-validated,
then activated together with on-SD `.bak` rollback copies. A failed update
leaves the previous complete pack in place. An aviation pack is not reported
as installed until the AirBand parser accepts its header and actual record
format. A generic record index with an aviation-looking filename is not enough.

Missing-data UI must always explain the recovery path:
- If Wi-Fi is disconnected, direct the user to Settings → Connectivity.
- If no microSD card is mounted, explain that one is required and show the
  intended SD path.
- If a pack is absent, offer direct download to the Tab5.
- If a pack is incompatible or damaged, offer replacement/repair.
- If the download fails or storage is insufficient, display the failure and
  the next useful action.
- Manual radio operation remains available where the feature supports it.

The five original built-in pack slots remain stable. The manifest may also
contain bounded `p25_...` packages. Their runtime file must validate as a
P25 profile and install only at the matching
`/orcsdr/p25/<pack-id>/profile.cfg` path.

## Worldwide aviation pack

The canonical pack ID is `aviation`; `faa_aviation` is accepted only as a
legacy manifest alias. The preferred runtime path is
`/orcsdr/data/aviation.idx`.

New worldwide releases use **ORCAIR3**. It stores:
- Airport coordinates, country, identifier and airport name.
- The published channel designator (`channel_hz`).
- The actual RF carrier (`carrier_hz`) that the receiver tunes.
- Channel spacing when known: 8,333 Hz, 25,000 Hz, or 0 when the source does
  not provide enough information.
- Normalized service class, provenance class, source name and display label.

For 8.33 kHz channelization, the published 5 kHz channel designator is mapped
to the corresponding 8.333 kHz RF carrier. The UI shows the channel designator
and also shows the carrier when they differ. OurAirports does not publish the
assigned channel spacing for its 25 kHz-grid records, so those rows retain
unknown spacing rather than being falsely labeled 25 kHz.

ORCAIR2 remains readable as a legacy global format. Coordinate-bearing
ORCCAT1 FAA-style ATC rows remain readable for compatibility. The generic
ORCCAT1 JSON record index produced by `build_record_index.py` is **not** an
aviation catalog and is rejected by AirBand and the installer.

### Worldwide baseline and coverage

The December 2, 2026 OurAirports snapshot produced:

| Measurement | Result |
|---|---:|
| Airport source rows | 86,436 |
| Frequency source rows | 30,404 |
| VHF communication records in ORCAIR3 | 27,791 |
| Airports with at least one VHF record | 11,127 |
| Airports with a controlled-service candidate | 6,152 |
| Countries represented | 236 |
| Countries with controlled-service candidates | 221 |
| Countries/territories with VHF records but no controlled-service candidate | 15 |
| 8.33 kHz channel-designator records | 1,225 |
| ORCAIR3 runtime | 3,490,904 bytes |
| Optional SD-card preseed ZIP | 579,589 bytes |

The 6,152 figure is a service-classification candidate count derived from
OurAirports' community type/description fields. It is not an authoritative
count of every airport with operational ATC. The records are marked
`COMMUNITY`, not `OFFICIAL`, and are not guaranteed accurate or complete.
The audit report includes service and country breakdowns to target future
official enrichment.

Prepare a reproducible global pack with:

~~~powershell
python ./tools/data_catalog/prepare_worldwide_aviation_pack.py --output-dir ./artifacts/aviation
~~~

For an offline build from an archived source snapshot:

~~~powershell
python ./tools/data_catalog/prepare_worldwide_aviation_pack.py --source-dir ./ourairports-snapshot --output-dir ./artifacts/aviation --snapshot-date 2026-12-02
~~~

The preparation script creates:
- `aviation.idx` — ORCAIR3 runtime index.
- `aviation-source.zip` — exact source CSV snapshots, report and metadata.
- `aviation-sdcard.zip` — optional preseed package containing
  `orcsdr/data/aviation.idx` and its matching `.ver` marker. Extract it to
  the root of the Tab5 microSD card.
- `aviation-report.json` — counts by service and country.
- `aviation-pack-metadata.json` — source URLs, hashes, retrieval date,
  redistribution statement and coverage report.

The on-device signed-catalog download is the preferred installation method.
The SD-card ZIP is a fallback for offline provisioning or bulk preparation.

OurAirports data is public domain. That permits redistribution but does not
turn community frequencies into officially verified records. National
AIP/eAIP or authority sources may enrich the baseline only after source
accuracy and redistribution terms are reviewed. Use `OFFICIAL` only when the
authority and terms support that designation; use `LICENSED` for licensed
feeds. Do not scrape and redistribute an AIP merely because it is publicly
viewable.

## Publishing a catalog

Keep the P-256 signing key outside the repository. Firmware embeds only
`apps/orcsdr-tab5/main/catalog_public_key.pem`.

Prepare normalized runtime files plus preserved source archives, update a copy
of `tools/data_catalog/catalog-input.example.json`, then run:

~~~powershell
python ./tools/data_catalog/build_catalog.py ./my-catalog-input.json --out ./artifacts/data-catalog-v1 --private-key F:/secure/orcsdr-catalog-signing-key.pem --verify-public-key ./apps/orcsdr-tab5/main/catalog_public_key.pem --release-base https://github.com/hardcoreerik/OrcSDR/releases/download/data-catalog-v1
~~~

The asset URL prefix is included before signing, so GitHub Release upload cannot
alter the signed manifest. Do not publish a pack until its source-rights entry
is complete. An aviation pack input may include an optional `sdcard` ZIP path;
the builder copies it into the release directory as a human-downloadable
preseed asset, but does not put it in the signed device manifest. The Tab5
downloads the runtime index and source archive through the signed catalog.

A P25 package represents one verified system. It needs a title, version,
source date, source URL, redistribution statement, a version-2 profile, and a
preserved ZIP source archive. The builder rejects other dynamic IDs or a P25
profile whose destination does not match its ID. Do not publish inferred or
third-party talkgroup labels without documented permission.

## Supported built-in pack IDs

| ID | Runtime data | Source archive | Refresh |
| --- | --- | --- | --- |
| `faa_aircraft` | ICAO/registration index | FAA Releasable Aircraft ZIP | daily source |
| `aviation` | Worldwide airport/VHF frequency index | OurAirports source snapshot | source snapshot |
| `noaa_weather` | NWR transmitter/SAME index | source capture | source-dependent |
| `fcc_broadcast` | FM/AM station index | FCC LMS dump | source-dependent |
| `lane_county_map` | Legacy regional map slot | legacy source archive | retired |

Additional signed IDs beginning with `p25_` are permitted after the source and
redistribution gate above. Maps are imported and validated separately. HF
schedules and LoRa regional profiles require a separate rights and format
review.

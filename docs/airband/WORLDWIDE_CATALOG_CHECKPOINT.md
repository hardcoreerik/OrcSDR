# Worldwide aviation catalog checkpoint

The feature branch is `codex/aviation-catalog-global-data-recovery`, based on
`43bc067caec1b2899c534eab92565fcb164a48cf`. The public release tag
`v0.6.0` predates ORCAIR3 support. Use a separately labeled preview until
distributed firmware supports ORCAIR3.

## Coverage and package verification

The December 2, 2026 OurAirports snapshot yielded 27,772 unique VHF rows at
11,127 airports in 236 country and territory codes. It includes 6,152 airports
with controlled-service candidates in 221 codes. Coverage is community data.
The source report includes 11 codes without VHF entries and 15 with VHF
entries but no controlled-service candidate, along with service totals,
source airport counts, and 2,613 unusable or out-of-band frequency rows.

The runtime is 3,488,525 bytes. Its SHA-256 is
`3bf982a335ffe083a0223d0a7365a316b9a7e259af3a84f9b2e6539f659ccefe`.
Two independent generations matched byte for byte. The SD ZIP was extracted
and both its runtime and version marker passed the checksums in the ZIP.

OurAirports publishes the input files under public-domain terms. FAA NASR
airport and frequency CSVs are a candidate for future US enrichment. Use
national AIP sources to verify specific gaps where the data terms permit
redistribution. EUROCONTROL's 8.33 kHz handbook confirms that 118.005
designates 118.000 MHz and 118.010 designates approximately 118.008333 MHz.

- https://ourairports.com/data/
- https://www.faa.gov/air_traffic/flight_info/aeronav/Aero_Data/NASR_Subscription/
- https://www.eurocontrol.int/archive_download/all/node/10364#page=89

## Implementation and tests

The change covers the AirBand catalog parser and storage, ADS-B and AirBand
navigation and tuning, ATC presets, catalog sync, Settings, release tooling,
and host tests. ADS-B and AirBand now request aviation installation by pack
ID. If activation was interrupted with the primary runtime missing, startup
attempts to restore a valid aviation runtime backup.

Python catalog tests passed 4/4 with Git OpenSSL on PATH. The radio-scan host
suite passed all nine targets in both optimized and ASan/UBSan builds,
including `airband_catalog_tests`. The ESP-IDF 5.5.4 Tab5 build succeeded with the repository M5GFX and ESP-Hosted patches. The app image leaves 5% of the smallest app slot free. Device results are recorded
separately from those host checks.

## Tab5 acceptance sequence

1. Verify the device and build identity over USB serial. Use a clean test card
   or back up the prior catalog first.
2. Open ADS-B and AirBand with the catalog absent. Capture both recovery
   screens. Exercise the no-card and no-Wi-Fi states.
3. Connect Wi-Fi, initiate the signed install, and confirm progress, the
   version marker and the status in Data & Maps. An ORCAIR3 device install
   requires a signed endpoint carrying the ORCAIR3 assets.
4. Find a local airport and an international airport. Check tower and ground
   results, then compare an 8.33 kHz displayed channel with the tuned carrier.
5. Open AirBand from an ADS-B selection using manual listening, verify the
   receiver mode, and return to ADS-B.
6. Break a test catalog and verify repair. Interrupt a replacement while
   downloading, then check that the prior catalog still loads. Exercise a
   power interruption during activation on a disposable test card.
7. Capture the relevant screens and serial logs alongside the build identity.

Publish the runtime, source ZIP, SD ZIP, country report, metadata and hashes
under a versioned preview tag. Confirm anonymous download and verify hashes
before linking to the preview. Use the signed production manifest only after
the firmware compatibility gate has passed.

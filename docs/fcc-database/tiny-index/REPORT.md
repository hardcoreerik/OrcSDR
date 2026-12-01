# US Land Mobile Tiny Static Index — Measurement & Build Report

- **Branch:** `antigravity/fcc-tiny-index` (branched off `antigravity/fcc-acquisition` @ `3d1949e95d19fee1b9f659ba17fa828f2c585ed7`; PR #272 left untouched as draft)
- **Builder:** `tools/fcc_database/research/tiny_index/build_tiny_index.py`
- **Privacy scanner:** `tools/fcc_database/research/tiny_index/privacy_scan.py`
- **External output directory (outside Git):** `F:\Ai\OrcSDR-data\fcc-database\derived\us-landmobile\`
- **Execution log:** `F:\Ai\OrcSDR-data\fcc-database\logs\tiny_index_build.log`
- **Sample shard in Git (<= 100 KB):** [sample_shard.json](./sample_shard.json) (`770–771 MHz` Public Safety, `3,040` records, `84,842` B raw / `18,581` B gzipped)

> **Attribution & Licence:** FCC ULS data is U.S. Government public domain (17 U.S.C. 105). Individual/person licensees and all street addresses, phone numbers, emails, FRNs, contact names, and exact lat/lon coordinates have been stripped.

---

## 1. Targets vs. Measured Results

| Target | Limit | Measured Result | Status |
|---|---|---|---|
| Per-file gzipped size | `<= 300 KB` (`307,200` B) | **`253,826` B** (`247.9 KiB`) max across all 233 files | **PASS** |
| Whole index gzipped size | `<= 20 MB` (`20,971,520` B) | **`15,781,248` B** (`15.05 MiB`) incl. `by_area` + `cs` + `shards` + `index` | **PASS** |
| Cloudflare Pages file count | `~20,000` max | **`233` files** (`153` freq + `17` callsign + `61` `by_area` + `index.json` + `metadata.json`) | **PASS** |
| `by_area` lookup budget | `< 3 MB` (`3,145,728` B) gz | **`1,518,157` B** (`1.45 MiB`) gz across 61 states/territories | **PASS (included)** |
| Privacy scan (`privacy_scan.py`) | `0` violations | **`0` violations** across all `233` JSON files + `sample_shard.json` | **PASS** |

---

## 2. Step 1: Stage-by-Stage Funnel & What Did the Shrinking

| Stage | Description | Row Count | Gzipped Estimate / Actual (Bytes) | Reduction Driver |
|---|---|---:|---:|---|
| **1** | All active ULS `FR` rows (all 14 `l_*.zip`, `HD.status == 'A'`) | `5,274,763` | `~81,101,826` (`77.3 MiB`) | Baseline active ULS frequency rows |
| **2** | Land Mobile `radio_service_code` allowlist (`l_LMpriv` + `l_LMcomm`, 39 codes) | `2,773,402` | `~42,642,289` (`40.7 MiB`) | **-47.4% rows**: drops amateur, GMRS, microwave, market, ship, aircraft, paging |
| **3** | Drop `FX*` fixed/point-to-point classes (`326,297`) + invalid/reversed freqs (`481`) | `2,446,624` | `~37,617,932` (`35.9 MiB`) | **-11.8% rows**: removes fixed point-to-point links & invalid freqs |
| **4** | Remove individual/person licensees & embedded-PII `entity_name`s | `2,327,853` | `~35,628,802` (`34.0 MiB`) | **-4.9% rows**: privacy gate (`I`, `T`, blank, `first/last_name`, person/FRN/address patterns) |
| **5** | Deduplicate by `(frequency, callsign, state, county_fips)` | `1,864,171` | `~23,707,653` (`22.6 MiB`) | **-19.9% rows**: collapses repeated antenna/location rows |
| **6a** | Unnormalized v1 shards (repeating `ent` string table per band shard) | `1,864,171` | `24,066,453` (`22.95 MiB`) | Exceeded 20 MB target (`22.95 MiB > 20 MB`) |
| **6b** | **Normalized v2 shards** (shared `cs/cs_*.json` callsign->entity + `shards/` + `by_area/`) | **`1,864,171`** | **`15,781,248` (`15.05 MiB`)** | **-34.4% bytes**: eliminates repeating entity names across frequency shards (`0` callsign conflicts) |

**Why Step 6b solved the 20 MB constraint without dropping licensee names:** In v1, repeating `150,871` unique entity names across 216 frequency-band string tables inflated gzipped size to `22.95 MiB` (even TSV was `21.46 MiB`). Separating `callsign -> (svc, entity_name)` into 17 alphabetical range shards (`cs/cs_000.json`..`cs_016.json`, `3.30 MiB` gz total, `0` conflicts across all `288,587` callsigns) reduced the frequency shards to `10.29 MiB` gz (`153` shards) and brought the complete index including `by_area` (`1.45 MiB` gz) to **`15.05 MiB` gz**.

---

## 3. FCC `radio_service_code` Scope (from `pa_intro24.pdf` pp. 9–10)

**Included (39 Land Mobile codes across `l_LMpriv.zip` and `l_LMcomm.zip`):**
- **Public Safety / Local Government (13):** `PW`, `YW`, `GE`, `YE`, `GF`, `YF`, `GP`, `YP`, `SG`, `SY`, `SL`, `SP`, `QM`
- **Industrial / Business & Land Transportation (14):** `IG`, `YG`, `IK`, `YK`, `GB`, `YB`, `GU`, `YU`, `GI`, `YI`, `GO`, `YO`, `GJ`, `YJ`
- **Trunked / Conventional SMR & 220 MHz LMR (12):** `GL`, `GM`, `GR`, `GX`, `YL`, `YM`, `YS`, `YX`, `QT`, `NC`, `QD`, `QO`

**Excluded services (1-line rationale each):**
- **Amateur (`HA`, `HV`):** Individual hobbyist operator licenses without fixed channelized commercial/public-safety assignments.
- **GMRS (`ZA`):** Personal/family radio service dominated by individual (`I`) licensees.
- **Ship (`SA`, `SB`, `SE`) & Maritime Coast / Aviation Ground (`AA`, `AF`, `AR`, `MA`, `MC`, `MK`, `MR`):** Maritime and aeronautical-ground bands, not land mobile.
- **Aircraft (`AC`):** Airborne station licenses without land mobile site assignments.
- **Commercial / Restricted Operators (`CM`, `RR`):** Operator certificates, not frequency authorizations.
- **Cellular (`CL`) & Market-Based (`l_market.zip`: `AW`, `CW`, `WY`, `WZ`, `WU`, etc.):** Geographic market-area broadband/cellular blocks rather than site-based land mobile.
- **Broadcast (`LMS` + `l_LMbcast.zip`: `RP`, `LP`, `LV`) & BRS/EBS (`BR`, `ED`):** AM/FM/TV broadcast and auxiliary video/studio links.
- **Microwave / Fixed Point-to-Point (`l_micro.zip`: `MG`, `CF`, `MW`, etc.):** Fixed directional backhaul links (plus all `FX*` fixed station classes dropped inside LMR).
- **Paging (`l_paging.zip` + `GS`):** Dedicated one-way paging networks rather than two-way land mobile.
- **Non-LMR Part 90 (`PA`, `PB`, `IQ`, `QQ`, `LN`, `LW`, `RS`):** 4.9 GHz broadband/fixed, 5.9 GHz DSRC/ITS, 902–928 MHz location/AVM, and radiolocation.

---

## 4. Privacy & County FIPS Results

- **Entity privacy filter (`privacy_scan.is_public_entity`):** Requires `EN.entity_type == 'L'`, non-individual `applicant_type_code` in `{C,G,L,P,U,F,D,E,H,N,O}` (dropping `13,899` `I`, `162` `T`, `7` blank, and `1,459` `L` / `3,655` `C` / `1,234` `G` etc. that had non-blank `first_name`/`last_name` or personal/address/FRN patterns in `entity_name`, including two raw FRNs `0023990724` and `0011470499` stuffed into `entity_name`).
- **County FIPS crosswalk:** Official US Census 2020 `national_county2020.txt` (SHA-256 `9f6e5f6eb6ac2f5e9a36d5fd01dec77991bddc75118f748a069441a4782970d6`). Out of `2,446,624` LMR `FR` rows: `1,563,777` matched a 5-digit FIPS, `775,200` had no `LO` state (itinerant/mobile-only), `102,143` had state with blank county, and `5,504` (`0.35%` of county-bearing rows, e.g. `LA SALLE`, `LA PORTE`, `DE KALB`, `DONA ANA`, `VALDEZ-CORDOVA`, `GM/GULF OF MEXICO`, `PR`/`VI` diacritics) were left blank (`""`) rather than inventing FIPS codes.
- **Output privacy scan:** `privacy_scan.scan_output_dir` scanned all `233` output JSON files and `sample_shard.json` for prohibited keys, emails, phones, street addresses, PO boxes, 10-digit FRNs, decimal lat/lon, and personal-name prose — **`0` violations**.

---

## 5. Static Sharded Schema (`v: 2`)

- `index.json` (`6,347` B gz): maps `shards[]` (`band_lo_hz`, `band_hi_hz`, `kind`, `file`, `records`, `gzip_bytes`), `callsign_shards[]` (`lo`, `hi`, `file`), and `by_area_shards[]` (`state`, `file`).
- `shards/*.json` (`153` files, `10.29 MiB` gz): `{v:2, lo, hi, kind, st[], fips[], cs[], f[], b[], c[], t[], k[]}` (plus `u[]` in `block` shards). `f` is integer Hz; `b` is `0` (point) or `1` (continuous block).
- `cs/cs_*.json` (`17` files, `3.30 MiB` gz): `{v:2, lo, hi, svc[], ent[], cs[], s[], e[]}` sorted alphabetically by callsign.
- `by_area/<ST>.json` (`61` files, `1.45 MiB` gz): `{county_fips: [sorted distinct freq_hz]}`.
- **Inputs (SHA-256):**
  - `uls-l-LMpriv`: `0f8ff0428d39468f2691707a2216adca0151499849d1bdfad0e0be1e1d5b89d7` (`2026-11-22`)
  - `uls-l-LMcomm`: `a678e0bf90fcb019a97ec924db22b0fea31ffa5ffbc7789c33421377f8953cb0` (`2026-11-22`)

---

## 6. Phase 2 Size Estimates (Report Only — Not Built)

| Country / Source | Raw LM Rows | Valid Freq Rows | After Person Strip | After Dedupe | Est. Gzipped Size | Privacy & Attribution Notes |
|---|---:|---:|---:|---:|---:|---|
| **Canada (ISED)** `TAFL_LandMobile` (subset of `TAFL_LTAF.zip`) | `665,740` | `665,573` | `662,981` | `228,720` | **`~1.53 MB`** (`1,530,249` B) | Deduplicated by `(freq_hz, callsign, area)`; excludes blank/person licensees. |
| **Australia (ACMA)** `spectra_rrl.zip` (`Granted`, `SV_ID=3` Land Mobile) | `191,940` (`79,838` licences) | — | `187,991` | `115,456` | **`~700 KB`** (`699,885` B) | Strips all `CLIENT_TYPE_ID=7` (`Person`) licensees per ACMA Clause 8. Must retain attribution: `"Based on Australian Communications and Media Authority information"`. |

Both Phase 2 estimates easily fit inside the `300 KB` per-shard / `20 MB` total targets when sharded.

---

## 7. Reproducible Commands

```powershell
# Unit tests (privacy filter, FIPS matching, v2 columnar round-trip, privacy scanner)
cd F:\AI\OrcSDR-Temp\fcc-tiny-index\tools\fcc_database\research\tiny_index
python -m unittest -v test_tiny_index

# Build derived US Land Mobile index (writes outside Git) + Phase 2 estimates
python build_tiny_index.py

# Independent privacy scan of derived output and committed sample shard
python privacy_scan.py F:\Ai\OrcSDR-data\fcc-database\derived\us-landmobile docs\fcc-database\tiny-index\sample_shard.json
```

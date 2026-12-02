# Static Pre-Projected Map Data Report (Phase 1: US + World, Phase 2: FR/CA/AU)

- **Branch:** `antigravity/fcc-map-data` (off `antigravity/fcc-tiny-index` @ `33b598235fc05a2849a9656951954f9703b11a9a`; PR #272, PR #274, PR #275 left untouched as drafts)
- **External derived output (outside Git):** `F:\Ai\OrcSDR-data\fcc-database\derived\geo\`
- **Tools:** `tools/fcc_database/research/tiny_index/{build_map_data.py,check_map_data.py,test_map_data.py,map_preview.html,strings.json}`
- **Small samples in Git:** [sample_geo_index.json](./sample_geo_index.json), [sample_us_attribution.txt](./sample_us_attribution.txt)

---

## 1. Phase 1 Measured File Sizes & Targets (US + World)

| File | Location | Raw Bytes | Gzipped Bytes | Target | Status |
|---|---|---:|---:|---|---|
| `geo/world.json` | Derived (`177` countries, Natural Earth 110m) | `67,955` | **`22,316`** (`21.8 KiB`) | `<= 150 KB` gz | **PASS** |
| `geo/us/regions.json` | Derived (`56` states/territories + `3,234` counties, Albers USA + insets) | `503,972` | **`134,100`** (`131.0 KiB`) | `<= 600 KB` gz | **PASS** |
| `geo/us/counts.json` | Derived (`56` states + `3,193` counties with LMR data) | `134,699` | **`21,817`** (`21.3 KiB`) | `<= 150 KB` gz | **PASS** |
| `geo/us/ATTRIBUTION.txt` | Derived + Git sample | `800` | — | — | **PASS** |
| `geo/index.json` | Derived + Git sample | `993` | `507` | — | **PASS** |
| `map_preview.html` | Git (`tools/fcc_database/research/tiny_index/`) | **`8,810`** (`8.6 KiB`) | `3,360` | `<= 20 KB` raw | **PASS** |
| `strings.json` | Git (`tools/fcc_database/research/tiny_index/`, `en` + `fr`) | `1,570` | — | — | **PASS** |

Nothing missed a target; every file is well below its budget and uses zero external requests, zero frameworks, and zero CDNs.

---

## 2. Input Sources & Provenance

| Input | Official URL | Last-Modified | Acquired UTC | SHA-256 | Licence |
|---|---|---|---|---|---|
| `cb_2020_us_state_5m.zip` | https://www2.census.gov/geo/tiger/GENZ2020/shp/cb_2020_us_state_5m.zip | `Fri, 19 May 2023 00:17:52 GMT` | `2026-12-02T05:58:52.692209+00:00` | `aedc60e0d1924a9030ee6d39ff0ed27ad7d1b0bc86807ea809391a6b9008ffb3` | Public Domain (17 U.S.C. 105) |
| `cb_2020_us_county_5m.zip` | https://www2.census.gov/geo/tiger/GENZ2020/shp/cb_2020_us_county_5m.zip | `Fri, 19 May 2023 00:19:28 GMT` | `2026-12-02T05:58:52.419670+00:00` | `187e7118304428e5450083beb375e67c2c516c58a01ce52db95aaf24f18df3ba` | Public Domain (17 U.S.C. 105) |
| `ne_110m_admin_0_countries.zip` | https://naciscdn.org/naturalearth/110m/cultural/ne_110m_admin_0_countries.zip | `Fri, 13 May 2022 05:22:22 GMT` | `2026-12-02T05:58:52.980232+00:00` | `0f243aeac8ac6cf26f0417285b0bd33ac47f1b5bdb719fd3e0df37d03ea37110` | Public Domain (Natural Earth) |

---

## 3. FIPS Matching & Mismatches (vs. PR #274 `by_area/*.json`)

- **5-digit County FIPS matched:** **`3,193` / `3,193` (`0` mismatches)** across all 50 states, DC, PR (`72`), GU (`66`), and MP (`69`).
- **Non-FIPS / non-geographic entries (not invented, recorded in `counts.json["unmapped"]`):**
  - `by_area` pseudo-state `STATEWIDE` buckets with no 2-letter Census state/territory code: `$:STATEWIDE` (`16` freqs), `AP:STATEWIDE` (`2`), `GM:STATEWIDE` (`564`, Gulf of Mexico), `UM:STATEWIDE` (`7`, US Minor Outlying Islands — not in `cb_2020_us_state_5m`), `US:STATEWIDE` (`1,513`, nationwide).
  - Shard record state codes with no Census state boundary: `(blank)` (`623,208` itinerant/mobile records), `US` (`2,459`), `GM` (`1,132`), `$` (`16`), `UM` (`7`), `AP` (`2`).

---

## 4. Phase 2 Boundary Sources (Report Only — Not Built)

| Country | Recommended Open Source | Levels & Counts | Licence | Required Attribution Text | Est. Simplified SVG Size |
|---|---|---|---|---|---|
| **France (`FR`)** | **Etalab `contours-administratifs`** (derived from IGN Admin Express; `regions-1000m.geojson` & `departements-1000m.geojson`: https://etalab-datasets.geo.data.gouv.fr/contours-administratifs/latest/geojson/) | `26` régions + `109` départements (incl. 5 DROMs `971–974, 976` & 8 COM/TAAF/Clipperton `975, 977, 978, 984, 986–989`) | Licence Ouverte 2.0 (`lov2`) | `"Etalab / IGN Admin Express — Contours administratifs (data.gouv.fr), mise à jour 2026-05-04"` | **`~35–60 KB` gz** (pre-projected SVG with DOM-TOM insets; raw GeoJSON `138.6 KiB` gz) |
| **Canada (`CA`)** | **Statistics Canada 2021 Census Cartographic Boundary Files** (https://www12.statcan.gc.ca/census-recensement/2021/geo/sip-pis/boundary-limites/index2021-eng.cfm) | `13` Provinces/Territories + `293` Census Divisions | Open Government Licence – Canada | `"Adapted from Statistics Canada, 2021 Census Boundary Files. This does not constitute an endorsement by Statistics Canada of this product."` | **`~150–300 KB` gz** (Lambert Conformal Conic SVG) |
| **Australia (`AU`)** | **ABS ASGS Edition 3 Digital Boundary Files** (Australian Bureau of Statistics, States/Territories & Local Government Areas) | `9` States/Territories + `~547` LGAs | Creative Commons Attribution 4.0 (`CC BY 4.0`) | `"Based on Australian Bureau of Statistics (ABS) ASGS Edition 3 boundary data (CC BY 4.0)."` | **`~200–350 KB` gz** (GDA2020 / Albers Australia SVG) |

---

## 5. Verification & Reproducible Commands

```powershell
cd F:\AI\OrcSDR-Temp\fcc-map-data\tools\fcc_database\research\tiny_index

# 1. Unit tests (build_map_data, check_map_data, tiny_index, privacy_scan)
python -m unittest -v test_map_data test_tiny_index

# 2. Build geo/ derived outputs outside Git
python build_map_data.py

# 3. Validate SVG paths, unique IDs, parent IDs, by_area FIPS, gzipped targets & privacy
python check_map_data.py F:\Ai\OrcSDR-data\fcc-database\derived\geo F:\Ai\OrcSDR-data\fcc-database\derived\us-landmobile\by_area

# 4. Standalone privacy scan
python privacy_scan.py F:\Ai\OrcSDR-data\fcc-database\derived\geo strings.json
```

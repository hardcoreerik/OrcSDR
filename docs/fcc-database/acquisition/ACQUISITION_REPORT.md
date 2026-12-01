# OrcSDR Regulatory Dataset Acquisition & Characterization Report

- **Date (UTC):** `2026-12-01T08:11:32Z`
- **Repository:** `hardcoreerik/OrcSDR`
- **Research pin:** `bff713a39d46f135790057be1f39813786a14906` (`research/fcc-database`, PR #269)
- **Coordinator ref:** `abc5ca6d189fade23b0afd25d0774a614c09eeab` (`feature/fcc-database`)
- **Acquisition branch:** `antigravity/fcc-acquisition`
- **External raw storage (NEWCOREPC):** `F:\Ai\OrcSDR-data\fcc-database\` (`raw/`, `logs/`, `catalog/`, `analysis/`) on `F:\` (NTFS, ~641 GB free before acquisition; ~40.9 GB expanded total across all acquired archives)

> **Integrity & privacy notice:** Every self-computed SHA-256 in [acquisition_manifest.json](../../tools/fcc_database/research/acquisition/acquisition_manifest.json) is a local integrity pin, not independent publisher authentication (no publisher-supplied SHA-256 digests were found on FCC, ISED, or ACMA endpoints). All raw archives are preserved immutably outside Git. All committed files and logs are redacted and contain zero PII.

---

## 1. Acquisition Summary & Nationwide Storage

- **Total acquired items:** `82` (`42` US, `16` CA, `1` AU, `23` official schema/terms/catalog docs)
- **Total blocked probes logged:** `4` (`us-icfs`, `us-els`, `jp-mic-musen`, `au-acma-portal`)
- **Measured storage:**

| Group | Items | Compressed Bytes | Expanded Bytes | Location under `F:\Ai\OrcSDR-data\fcc-database\raw\` |
|---|---:|---:|---:|---|
| **US** (`uls-complete`, `lms`, `fss`, `ibfs-legacy`) | 42 | 5,545,135,151 (5.55 GB) | 38,202,341,444 (38.20 GB) | `us\uls-complete\`, `us\lms\`, `us\fss\`, `us\ibfs-legacy\` |
| **CA** (`ised`) | 16 | 201,090,827 (201.1 MB) | 2,121,361,257 (2.12 GB) | `ca\ised\` |
| **AU** (`acma`) | 1 | 72,061,041 (72.1 MB) | 607,184,238 (607.2 MB) | `au\acma\` |
| **Docs & Catalogs** | 23 | 10,254,011 (10.3 MB) | 10,254,011 (10.3 MB) | `docs\` |
| **Total** | **82** | **5,828,541,030 (5.83 GB)** | **40,941,140,950 (40.94 GB)** | |

- **Estimated normalized binary footprint:** Raw expanded archives total ~40.94 GB (dominated by ULS `a_*.zip` application history and LMS Form 399 financial tables >2 GB). Normalized active+historical frequency/site/license tables excluding application/financial blobs are estimated at ~1.5–3.0 GB uncompressed / ~400–800 MB indexed binary across US+CA+AU (exact size pending v2 builder).

---

## 2. Dataset Characterization (Measured from Raw Archives)

Machine-readable full metrics are in [aggregate_stats.json](../../tools/fcc_database/research/acquisition/aggregate_stats.json).

### 2.1 US FCC ULS Complete (`l_*.zip`, 14 License Snapshots)

Strictly separated from the `19` `a_*.zip` application snapshots and `5` supplemental/ASR archives (`vs_market`, `vs_site`, `owner`, `r_tower`, `d_tower`). Note: `a_mk.zip` on `data.fcc.gov` is a 36-byte plain-text migration marker (`zipper migration to lprd-ulsbatch01`, Last-Modified `2026-07-25`), preserved as `uls-a-mk-marker`.

- **Licenses (`HD.dat`):** `5,265,184` rows across 14 `l_*.zip` archives; **`0` cross-archive `unique_system_id` overlaps** (`5,265,184` distinct `unique_system_id`s).
  - Status breakdown: `A` (Active) `2,801,521`; `E` (Expired) `1,747,497`; `C` (Canceled) `619,566`; `T` (Terminated) `95,724`; `P` `857`; `X` `15`; `c` `1`; `(blank)` `1`.
- **Other core tables (all 14 `l_*.zip`):**
  - `EN.dat`: `6,661,963` rows (`57` rows deviate from 2018 30-col width; `0` non-UTF-8)
  - `LO.dat`: `3,271,534` rows (`51` cols all rows; `0` missing `unique_system_id + location_number` at 0-based `cols[1], cols[8]`; `118` duplicate keys)
  - `AN.dat`: `3,901,095` rows (`38` cols all rows; note `characterize.py` initially checked `cols[5]`/`cols[6]` while live `AN.dat` places `antenna_number`/`location_number` at `cols[6]`/`cols[7]` and `cols[5]` is `antenna_action_performed`)
  - `FR.dat`: `11,456,911` rows (`30` cols all rows; `15` missing keys, `258` duplicate keys)
  - `EM.dat`: `19,361,225` rows (`16` cols all rows; `22` missing keys, `2,835` duplicate keys)
  - `HD.dat` had `15` rows deviating from 59 columns (`60`:10, `33`:2, `27`:2, `61`:1) and `2` missing keys.
- **FR Frequency Statistics (All 11,456,911 rows vs Active-only 5,274,763 rows):**
  - **All `FR`:** `10,944,615` point records (`28,530` unique discrete Hz; multiplicity `min=1, p50=12, p90=670, p95=1,955, p99=7,098, p99.9=24,192, max=79,613`), `509,470` continuous blocks (`1,585` unique `(lo, hi)` blocks; `min=1, p50=2, p90=167, p95=330, p99=5,073, p99.9=38,976, max=50,299`), `2,551` invalid, `155` blank, `100` reversed, `16` upper-invalid, **`4` fractional-Hz** (sub-Hz beyond 6 MHz decimals). Raw MHz precision: `11,454,205` with `8+` decimals, `2,706` unparseable.
  - **Active-only (`HD.status == 'A'`):** `4,970,399` point records (`21,776` unique discrete Hz; `min=1, p50=12, p90=388, p95=966, p99=2,429, p99.9=16,762, max=70,357`), `303,551` continuous blocks (`704` unique blocks; `max=29,803`), `796` invalid, `12` reversed, `4` upper-invalid, `1` blank, `0` fractional-Hz.
- **FR vs EM Join Reconciliation (19,361,225 EM rows):**
  - `exact_match`: `19,358,050`
  - `malformed_or_non_int_em`: `2,556`
  - `orphan_em`: `247`
  - `mismatch`: `238`
  - `blank_em`: `93`
  - `uncomparable_fr`: `19`
- **Non-PII Technical Check — `WQFV834` (`l_LMpriv.zip`):**
  - Present: `unique_system_id=2852043`, `license_status=A`, `radio_service_code=YG`, `grant_date=09/25/2026`, `expired_date=10/17/2036`.
  - Locations include `LANE, OR` (loc 1, 3) and `COOS, OR` (loc 4); `463.40000000 MHz` appears on locs 1, 2, 3, 4 (plus `451.825`, `452.100`, `453.000`, `456.825`, `457.100`, `458.000`, `461.725`, `466.725`, `468.400 MHz`) with `EM` emission records.

### 2.2 US FCC LMS (`Current_LMS_Dump.zip`)

- **156 `.dat` members** (`^|`-terminated records with header row and trailing empty field after final `|`).
- **`facility.dat`:** `182,030` rows (`182,030` unique `facility_id`s, `0` missing/dup). Top statuses: `CPAPP` `71,951`, `LICEN` `32,739`, `FVOID` `26,432`, `UNKNO` `20,514`, `PRCAN` `12,423`, `LICAN` `11,660`, `EXPER` `3,875`.
  - **Schema observation (mixed units):** `facility.dat` `frequency` column stores AM in **kHz** (`16,983` rows inferred kHz) and FM in **MHz** (`57,604` rows inferred MHz), while TV relies primarily on `channel` (`39,825` rows with channel; `107,422` blank frequency). Combined discrete frequencies: `399` unique Hz (`74,587` records; `max=1,123`).
- **`app_antenna_frequency.dat`:** `345,241` rows (`0` missing/dup keys); `aafq_frequency_assigned_mhz` is populated on only `381` rows (`61` unique frequencies) and blank on `344,860` rows (TV/FM channel assignments live primarily in `facility.dat` / `app_dtv_channel_assignment.dat` / `fm_allotment.dat`).
- **`app_location.dat`:** `409,862` rows (`403,540` with DMS lat/lon). **`app_antenna.dat`:** `345,242` rows. **`app_dtv_channel_assignment.dat`:** `3,331` rows. **`fm_allotment.dat`:** `15,275` rows.

### 2.3 US Protected FSS (`acbv-jbb4`) & Legacy IBFS (`IBFS.zip`)

- **Protected FSS (`acbv-jbb4`):** `469` rows (`469` unique Registration Numbers, `0` missing/dup). All `469` rows are continuous frequency blocks (`Lower Frequency (MHz)` / `Upper Frequency (MHz)` formatted with thousands commas, e.g. `3,600` / `4,200`), yielding `18` unique blocks (`max=237`).
- **Legacy IBFS (`IBFS.zip`, historical only — NOT current ICFS):** `71` `.dat` tables (`|^|` terminated); `freq.dat` has `378,597` continuous blocks (`3,566` unique) and `10,183` point frequencies (`390` unique); `main.dat` spans `1901`–`2025` (proving legacy snapshot staleness vs ServiceNow ICFS).

### 2.4 Canada ISED (`TAFL_LTAF.zip` + Supplemental)

- **`TAFL_LTAF.zip`:** `899,822` rows (`0` non-UTF-8; UTF-8 BOM stripped; `899,821` with `61` cols, `1` with `60` cols).
  - Direction: `TX` `453,689`, `RX` `446,133`.
  - Unique `authorization_id`: `145,306` (`0` missing; `754,516` multi-row repeats per authorization).
  - Coordinates present (`lat` & `lon` non-blank): `831,749` of `899,822` (`92.4%`).
  - Frequencies: `898,973` valid discrete (`16,519` unique Hz; `min=1, p50=8, p90=157, p95=246, p99=586, p99.9=1,296, max=4,140`), `712` invalid, `128` zero/neg, `9` fractional-Hz.
- **Exact Overlap Proof:** The 6 individual service ZIPs (`aero` 40,623 + `fixed` 109,754 + `maritime` 9,496 + `satellite` 4,786 + `broadcast` 4,943 + `landmobile` 665,740) sum to `835,342` rows vs `899,822` in `TAFL_LTAF.zip` (delta `+64,480` rows in `TAFL_LTAF.zip`). **Policy:** Ingest `TAFL_LTAF.zip` only; never double-import the per-service ZIPs.
- **Supplemental / Site Extracts:** `Site_Data_Extract_FX.csv` (`2,110,290` rows), `Site_Data_Extract_ES.csv` (`3,064` rows), `Antenna_extract.csv` (`648,571` rows), `Stations_Data_Extracts.csv` (AFC, `8,037` rows), `FIXED_SERVICE_RADIO_EXTRACT.csv` (`2,561` rows).

### 2.5 Australia ACMA RRL (`spectra_rrl.zip`)

- **`licence.csv`:** `164,553` licences (`0` duplicates; `162,843` Granted, `1,511` Expired, `146` Not Granted, `53` Surrendered).
- **`device_details.csv`:** `2,188,048` rows (`1,099,486` `T`, `1,083,104` `R`, `5,458` blank). Units verified as **Hz** in `Summary_of_Spectra_RRL_Format.xlsx` and live rows (`2,182,590` valid discrete frequencies, `20,056` unique Hz; `min=1, p50=6, p90=33, p95=100, p99=1,209, p99.9=22,076, max=74,572`).
- **`auth_spectrum_freq.csv`:** `3,511` rows yielding `3,665` band blocks (`381` unique `(lo, hi)` blocks in Hz; `max=858`).
- **`site.csv`:** `130,307` sites (`130,307` with coordinates). **`antenna.csv`:** `8,735` antenna models.
- **ACMA Clause 8 PII Audit (Aggregate Counts Only):** `client.csv` has `14,228` rows (`Company`: 7,617; **`Person`: 2,875**; `Community or Volunteer Group`: 2,541; `State Government`: 573; `Local Government`: 556; `Other Commonwealth Agency`: 60; `Commonwealth Department`: 6). Under **Clause 8** of `LICENCE.TXT`, natural-person `Client Information` (`client.csv:LICENCEE`, `TRADING_NAME`, `ACN`, `ABN`, `POSTAL_STREET`, `POSTAL_SUBURB`, `POSTAL_POSTCODE`) **MUST be stripped** before generating any redistributable derivative artifact, and attribution `"Based on Australian Communications and Media Authority information"` must be retained.

---

## 3. Remaining Acquisition Failures / Blockers

1. **US FCC ICFS (Current Space & Earth Station Authorizations):** `www.fcc.gov/icfs` returned HTTP 403 (`AkamaiGHost`); `fccprod.servicenowservices.com/icfs` is a ServiceNow SPA with no public bulk database dump or documented unauthenticated bulk export API; `opendata.fcc.gov` `ICFS` search returns `0` datasets. Legacy `IBFS.zip` and live Protected FSS (`acbv-jbb4`) were acquired as partial/historical references only.
2. **US FCC ELS (Experimental Licensing):** `www.fcc.gov/els` returned HTTP 403 (`AkamaiGHost`); `apps.fcc.gov/oetcf/els/reports/GenericSearch.cfm` returned HTTP 503 (`AkamaiNetStorage`); `opendata.fcc.gov` returns `0` datasets; no official bulk snapshot archive exists.
3. **Japan MIC (`tele.soumu.go.jp`):** All Web-API and spec URLs (`/j/musen/webapi/`, `/musen/num`, `/musen/list`) returned HTTP 403 (`X-Cache: Error from cloudfront`, PoP `SEA73-P1`, static S3 error page). The e-Gov API catalog entry #46 was archived (`doc-jp-egov-apicatalog-46`). Requires Japan-origin authorized access or a direct MIC offline bulk request.
4. **Australia `www.acma.gov.au`:** Portal HTTPS timed out from this host, resolved cleanly via official CDN `https://cdn.acma.gov.au/rrl/spectra_rrl.zip` and `https://cdn.acma.gov.au/offline-rrl/`.

---

## 4. Private, Owner-Approved Sandbox Data Sharing Options

1. **Fleet LAN / Tailscale Direct Share (Available Now on NEWCOREPC):** `\\NEWCOREPC\F\Ai\OrcSDR-data\fcc-database\raw` (or `ssh newcorepc`) gives local fleet machines immediate read-only access to all 5.83 GB of verified archives without external upload.
2. **Private Owner-Approved Object Store or Private GitHub Release (Pending Owner Approval):** Every individual archive is `<= 1.655 GB` (below GitHub's 2 GB per-asset limit). **Only** after explicit owner approval and privacy clearance (never public upload, and respecting ACMA Clause 8), selected archives or stripped staging packages can be staged in a private bucket/release for cloud sandboxes.
3. **Local Execution Handoff (Zero-Transfer Fallback):** For network-isolated sandboxes, run schema/index builders on NEWCOREPC against `F:\Ai\OrcSDR-data\fcc-database\raw\` using the pinned SHA-256 manifests.

---

## 5. Reproducible Commands & Logs

- Fetch wrapper: [fetch.py](../../tools/fcc_database/research/acquisition/fetch.py) (wraps unmodified [acquire.py](../../tools/fcc_database/research/acquire.py))
- Characterization tool: [characterize.py](../../tools/fcc_database/research/acquisition/characterize.py)
- Unit tests: `python -m unittest -v` in `tools/fcc_database/research/` (`test_acquire`, `test_ised_probe`) and `tools/fcc_database/research/acquisition/` (`test_acquisition`)
- Raw execution logs on NEWCOREPC:
  - `F:\Ai\OrcSDR-data\fcc-database\logs\acquisition.jsonl`
  - `F:\Ai\OrcSDR-data\fcc-database\logs\uls_batch_console.log`
  - `F:\Ai\OrcSDR-data\fcc-database\logs\characterize.log`
  - `F:\Ai\OrcSDR-data\fcc-database\analysis\acquisition_manifest_full.json` & `aggregate_stats_full.json`

---

## 6. Coordination Handoff

- **To Research Agent (PR #269 / `research/fcc-database`):** Real national schemas and record distributions are now measured. Note `FR` (`11.46M` rows, `28,530` unique discrete Hz, `1,585` unique blocks, `4` fractional-Hz rows), `EM` (`238` mismatches, `247` orphans), LMS mixed kHz/MHz `facility.dat` units, ISED `TAFL_LTAF` overlap (`+64,480` over 6-subset sum), and ACMA Clause 8 PII stripping (`client.csv`).
- **To Independent Testing Agent:** Independently verify `characterize.py` on `l_LMpriv` (`WQFV834` / `463.400 MHz`), verify `TAFL_LTAF` vs 6-subset row counts, verify `AN.dat` `cols[6]/cols[7]` key mapping, and enforce ACMA Clause 8 PII-absence checks on any derivative build.
- **To Coordinator (`feature/fcc-database`):** US (ULS + LMS + FSS + legacy IBFS), CA (ISED), and AU (ACMA) national datasets are acquired and characterized; US ICFS, US ELS, and JP MIC remain blocked as documented above.

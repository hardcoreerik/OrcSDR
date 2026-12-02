# France Regulatory Frequency & Boundary Data Research Report

- **Access Date:** `2026-12-02 UTC` (`2026-12-01` Pacific)
- **Branch:** `antigravity/intl-research` (off `antigravity/fcc-tiny-index` @ `33b598235fc05a2849a9656951954f9703b11a9a`; PR #272 and PR #274 left untouched as drafts)
- **Scope:** Research only — no builds, no raw/derived bulk data committed or uploaded.

---

## Executive Summary

France publishes high-value open radio-site data (`ANFR > 5 W` installations under **Licence Ouverte / Open Licence 2.0**) and official simplified administrative boundaries (**Etalab `contours-administratifs`** under **Licence Ouverte 2.0**, including all **DOM-TOM**), plus authoritative **ARCEP** regulatory decisions for national **e\*Message POCSAG** channels (`466.050`, `466.175`, `466.20625 MHz`, extended through `2030-12-31`).

However, **France does NOT publish an FCC-style national discrete-channel licensee database**:
1. **ANFR `> 5 W` open data (`65.0 MB` ZIP)** records **broad frequency band intervals** (e.g., `466–470 MHz`, `169.4–173.5 MHz`), **not** individual discrete channels or callsigns, and **excludes** stations `<= 5 W`, **Aviation Civile**, **Ministère de la Défense**, and **Ministère de l'Intérieur** (`RUBIS`, `INPT`, `ANTARES`).
2. **Hospital and industrial POCSAG/PMR** sites appear in ANFR `> 5 W` only when `> 5 W` and with operator anonymized as `RESEAU PRIVE` (`ADM_ID=2`) and band-only ranges. There is no public ARCEP bulk CSV of private 2RP channel assignments.
3. **A tiny static France package** (ANFR `> 5 W` PMR/TETRA/RMU-POCSAG/GSM-R + ARCEP verified e\*Message POCSAG channels + Etalab `1000m` régions/départements/DOM-TOM) fits comfortably in **`~150–450 KiB` gzipped** total on free Cloudflare Pages with **100% Licence Ouverte 2.0 / public-act clearance** and zero PII.

---

## Verbatim Licence Texts

### 1. Licence Ouverte / Open Licence 2.0 (Etalab)
- **Official PDF:** https://www.etalab.gouv.fr/wp-content/uploads/2017/04/ETALAB-Licence-Ouverte-v2.0.pdf
- **Official Markdown (FR):** https://raw.githubusercontent.com/etalab/licence-ouverte/master/LO.md
- **Official Markdown (EN):** https://raw.githubusercontent.com/etalab/licence-ouverte/master/open-licence.md

**Exact French text (reuse, attribution, personal data):**
> Le « Concédant » concède au « Réutilisateur » un droit non exclusif et gratuit de libre « Réutilisation » de l’« Information » objet de la présente licence, à des fins commerciales ou non, dans le monde entier et pour une durée illimitée, dans les conditions exprimées ci-dessous.
>
> **Le « Réutilisateur » est libre de réutiliser l’« Information » :**
> - de la communiquer, la reproduire, la copier ;
> - de l’adapter, la modifier, l’extraire et la transformer, notamment pour créer des « Informations dérivées » ;
> - de la diffuser, la redistribuer, la publier et la transmettre, de l’exploiter à titre commercial, par exemple en la combinant avec d’autres informations, ou en l’incluant dans votre propre produit ou application.
>
> **Sous réserve de :**
> - mentionner la paternité de l’« Information » : sa source (a minima le nom du « Concédant ») et la date de la dernière mise à jour de l’« Information » réutilisée.
>
> Cette mention de paternité ne doit ni conférer un caractère officiel à la « Réutilisation » de l’« Information », ni suggérer une quelconque reconnaissance ou caution par le « Concédant », ou par toute autre entité publique, du « Réutilisateur » ou de sa « Réutilisation ».
>
> **Données à caractère personnel :** L’« Information » mise à disposition peut contenir des « Données à caractère personnel » pouvant faire l’objet d’une « Réutilisation ». Alors, le « Concédant » informe le « Réutilisateur » (par tous moyens) de leur présence, l’« Information » peut être librement réutilisée, sans faire obstacle aux libertés accordées par la présente licence, à condition de respecter le cadre légal relatif à la protection des données à caractère personnel.

**Exact English text (attribution example):**
> **Subject to:** An acknowledgement of the authorship of the "Information": its source (at least, the name of the "Grantor") and the date of the most recent update of the reused "Information".
> Specifically, the "Reuser" may satisfy this condition by pointing, via a hypertext link, to the source of the "Information" and so supplying an actual acknowledgement of its authorship.
> **For example:** `"Ministry of xxx—Original data downloaded from http://www.data.gouv.fr/fr/datasets/xxx/, updated on 14 February 2017".`

### 2. Natural Earth Terms of Use (Public Domain)
- **Official URL:** https://www.naturalearthdata.com/about/terms-of-use/
- Natural Earth vector data is in the **public domain** (no attribution legally required, though appreciated; no redistribution restrictions).

---

## Summary Table of Sources

| URL | Dataset | Licence | Attribution text required | Personal-data risk | Size | Redistribution verdict | Recommendation |
|---|---|---|---|---|---|---|---|
| https://www.data.gouv.fr/api/1/datasets/donnees-sur-les-installations-radioelectriques-de-plus-de-5-watts-1/ (ZIPs on `static.data.gouv.fr`) | **ANFR — Installations radioélectriques > 5 W** (`2026-10-31`, pub `2026-11-06`, monthly) | Licence Ouverte 2.0 (`lov2`) | `"ANFR — Données sur les installations radioélectriques de plus de 5 watts (data.gouv.fr), mise à jour 2026-11-06"` | **Medium:** `TPO_ID=22` (`Particulier`, `2,072` supports), street addresses (`ADR_LB_*`), exact lat/lon, `STA_NM_USER` | `65.0 MB` data ZIP (`375 MB` expanded) + `4.8 KB` ref ZIP | **Yes** (strip `TPO_ID=22`, addresses, exact coords, `STA_NM_USER`; keep `COM_CD_INSEE`) | **Primary source** for French PMR/TETRA/RMU-POCSAG/GSM-R site bands |
| https://www.cartoradio.fr/ | **ANFR Cartoradio** (interactive map viewer) | Same underlying ANFR `> 5 W` open data | Same as above | Same as above | Web app | **No** (use `data.gouv.fr` bulk ZIP instead of scraping viewer) | Reference UI only |
| https://www.anfr.fr/planifier/le-tnrbf/le-tnrbf (`TNRBF_2026-03-16.pdf`) | **ANFR — TNRBF** (National Frequency Allocation Table, `2026-03-16`) | French regulatory text / ANFR public doc | Cite `ANFR — TNRBF (2026-03-16)` + URL | **None** (band-level allocation rules only) | `7.28 MB` PDF | **Yes** (reference/extracted allocation table) | **Use** as band-plan lookup reference |
| https://data.anfr.fr/visualisation/information/?id=radioamateurs (`744269eb-7088-4583-b509-c398bba58f77`) | **ANFR — Observatoire des radioamateurs** | Licence Ouverte 2.0 | `"ANFR — Observatoire des radioamateurs (data.anfr.fr), mise à jour 2026-12-02"` | **Low** (aggregate counts/ages/departments only; `1,044` rows) | `< 200 KB` | **Yes** | **Skip for lookup** (no callsigns, no repeaters, no frequencies) |
| https://www.data.gouv.fr/api/1/datasets/donnees-radiomaritimes/ | **ANFR — Données radiomaritimes** (monthly, `2026-11-13`) | Licence Ouverte 2.0 (`lov2`) | `"ANFR — Données radiomaritimes (data.gouv.fr), mise à jour 2026-11-13"` | **High (GDPR):** vessel names, MMSI, callsigns, registration IDs (incl. pleasure craft) | `7.07 MB` ZIP | **Unclear / Risky** without GDPR filtering | **Skip** (out of POCSAG/LMR scope) |
| https://www.data.gouv.fr/api/1/datasets/donnees-sur-les-reseaux-mobiles/ | **ANFR — Données sur les réseaux mobiles** (weekly, `2026-11-26`) | Licence Ouverte 2.0 (`lov2`) | `"ANFR — Données sur les réseaux mobiles (data.gouv.fr), mise à jour 2026-11-26"` | **Low** (commercial MNO 2G/3G/4G/5G cell sites) | `19.87 MB` ZIP | **Yes** | **Skip** (cellular only, not POCSAG/LMR) |
| https://www.arcep.fr/uploads/tx_gsavis/25-0694.pdf | **ARCEP Décision n° 2025-0694** (`2025-04-15`, extending `2016-0349`) | Official French administrative decision (public regulatory act) | Cite `ARCEP Décision n° 2025-0694 (15 avril 2025)` + URL | **None** | `236 KB` PDF | **Yes** (factual regulatory channel parameters) | **Primary authoritative source** for e\*Message 466 MHz POCSAG channels |
| https://www.data.gouv.fr/api/1/organizations/autorite-de-regulation-des-communications-electroniques-des-postes-et-de-la-distribution-de-la-presse-arcep/datasets/ | **ARCEP `data.gouv.fr` catalog** (`18` datasets) | `fr-lo` / `lov2` (`odc-odbl` for COM Admin-Express) | Per dataset | **None** | Varies | **Yes** | **Skip** (mobile QoS, 5G trials, outages; no 2RP/PMR frequency dump) |
| https://etalab-datasets.geo.data.gouv.fr/contours-administratifs/latest/geojson/ | **Etalab `contours-administratifs`** (`regions-1000m`, `departements-1000m`, `2026-05-04`) | Licence Ouverte 2.0 (derived from IGN Admin Express) | `"Etalab / IGN Admin Express — Contours administratifs (data.gouv.fr), mise à jour 2026-05-04"` | **None** | `148 KB` (`41.4 KiB` gz) + `338 KB` (`97.2 KiB` gz) | **Yes** | **Primary boundary source** (includes full DOM-TOM, tiny gz size) |
| https://github.com/gregoiredavid/france-geojson | **`france-geojson`** (community IGN Admin Express simplification) | Licence Ouverte (Etalab) | `"IGN Admin Express / gregoiredavid/france-geojson"` | **None** | `225 KB` + `569 KB` raw | **Yes** | **Backup** (prefer official Etalab `1000m` endpoint) |
| https://geoservices.ign.fr/adminexpress | **IGN ADMIN EXPRESS** (raw full-res) | Licence Ouverte 2.0 (`cartes.gouv.fr/cgu/`) | `"IGN — ADMIN EXPRESS"` | **None** | Tens/hundreds of MB | **Yes** | **Skip** (too large unsimplified; use Etalab `1000m`) |
| https://www.naturalearthdata.com/about/terms-of-use/ | **Natural Earth `ne_10m_admin_1_states_provinces`** | Public Domain | None required | **None** | Multi-MB global | **Yes** | **Skip** (`50m` omits France; `10m` DOM-TOM handling is patchy) |
| Community repeater lists (e.g. `r-e-f.org`, RepeaterBook) | Amateur repeater directories | Proprietary / unclear | Varies / not open | Possible operator callsigns | Small | **No / Unclear** | **Do not redistribute** without explicit owner/publisher permission |

---

## Detailed Answers (Questions 1–5)

### Q1. What ANFR & ARCEP Publish as Open Data
1. **ANFR `> 5 W` Installations (`donnees-sur-les-installations-radioelectriques-de-plus-de-5-watts-1`, monthly, `lov2`):**
   - Inspected actual `20261031-export-etalab-data.zip` (`64,998,169` B) + `20261031-export-etalab-ref.zip` (`4,810` B), semicolon-delimited Latin-1 text:
     - `SUP_STATION.txt` (`198,174` rows): `STA_NM_ANFR;ADM_ID;DEM_NM_COMSIS;DTE_IMPLANTATION;DTE_MODIF;DTE_EN_SERVICE;STA_NM_USER`
     - `SUP_SUPPORT.txt` (`199,290` rows): `SUP_ID;STA_NM_ANFR;NAT_ID;COR_NB_DG_LAT;COR_NB_MN_LAT;COR_NB_SC_LAT;COR_CD_NS_LAT;COR_NB_DG_LON;COR_NB_MN_LON;COR_NB_SC_LON;COR_CD_EW_LON;SUP_NM_HAUT;TPO_ID;ADR_LB_LIEU;ADR_LB_ADD1;ADR_LB_ADD2;ADR_LB_ADD3;ADR_NM_CP;COM_CD_INSEE`
     - `SUP_ANTENNE.txt` (`674,802` rows): `STA_NM_ANFR;AER_ID;TAE_ID;AER_NB_DIMENSION;AER_FG_RAYON;AER_NB_AZIMUT;AER_NB_ALT_BAS;SUP_ID`
     - `SUP_EMETTEUR.txt` (`2,464,000` rows): `EMR_ID;EMR_LB_SYSTEME;STA_NM_ANFR;AER_ID;EMR_DT_SERVICE`
     - `SUP_BANDE.txt` (`4,734,030` rows): `STA_NM_ANFR;BAN_ID;EMR_ID;BAN_NB_F_DEB;BAN_NB_F_FIN;BAN_FG_UNITE`
   - **Relevant LMR / Paging / PMR systems measured in `SUP_EMETTEUR.txt`:**
     - `PMR`: `14,517` emitters (`ADM_ID=2 RESEAU PRIVE`: `12,298`; `ADM_ID=283 Conseils Départementaux`: `1,123`; `ADM_ID=215 Direction Des Routes`: `724`; `ADM_ID=166 Gouv Nelle Calédonie (OPT)`: `263`; `ADM_ID=167 DGEN`: `83`; `ADM_ID=202 SNCF Réseau`: `25`; `ADM_ID=228 BPT/SPT`: `1`)
     - `GSM R`: `7,834` emitters (primarily `SNCF Réseau`)
     - `TETRA`: `901` emitters (`SNCF Réseau` `679`, `EDF` `186`, `RESEAU PRIVE` `30`, `OPT` `6`)
     - `RMU-POCSAG`: `375` emitters (100% `ADM_ID=139 E*MESSAGE`)
     - `TETRAPOL`: `1` emitter (`SNCF Réseau`)
   - **Critical limitation — Band-only granularity:** `SUP_BANDE.txt` stores **band intervals**, not discrete channels (e.g., all `375` `RMU-POCSAG` transmitters appear as `466–470 MHz` (`369` rows), `456–460 MHz` (`15`), `466–466.2 MHz` (`3`), `456–470 MHz` (`2`); `PMR` appears as `34.9–36.6 MHz`, `39.5–40 MHz`, `466–470 MHz`, `424.5–430 MHz`, `414.5–420 MHz`, `169.4–173.5 MHz`, etc.).
   - **Public safety (`RUBIS`, `INPT`, `ANTARES`):** **Excluded by law/policy** from ANFR `> 5 W` open data (`"hormis celles de l'Aviation Civile et des ministères de la Défense et de l'Intérieur"`).
   - **Amateur repeaters:** Not in ANFR `> 5 W` (`0` amateur rows in `EMR_LB_SYSTEME`) and `data.anfr.fr` `radioamateurs` (`1,044` rows) only contains aggregate statistics by department/year/age.
   - **Redistribution:** **Yes** under `Licence Ouverte 2.0`, provided attribution + update date are retained and personal data is stripped/GDPR-compliant.

### Q2. Personal-Data Risk & Fields to Strip
- **ANFR `> 5 W`:** Contains `TPO_ID=22` (`Particulier`, `2,072` supports, incl. `287` `PMR` and `28` `GSM R`), street-level addresses (`ADR_LB_LIEU`, `ADR_LB_ADD1`, `ADR_LB_ADD2`, `ADR_LB_ADD3`, `ADR_NM_CP`), exact DMS coordinates (`COR_NB_*`), and `STA_NM_USER`.
  - **Strip rules:** Drop all `TPO_ID == 22` (`Particulier`) rows; drop `ADR_LB_*`, `ADR_NM_CP`, `COR_NB_*`, and `STA_NM_USER`. Retain only 5-digit `COM_CD_INSEE` / département code + `ADM_ID` + `TPO_ID` + `EMR_LB_SYSTEME` + band bounds.
- **ANFR `Données radiomaritimes`:** Contains vessel names, MMSI, callsigns, and registration numbers (including private pleasure craft) — GDPR risk; skip.
- **Amateur callsigns:** Not available as bulk open data; ANFR's online directory omits CNIL "liste orange" opt-outs and returned `404` on `annuaire-amateurs.anfr.fr` / `annuaire-radioamateurs.anfr.fr`.

### Q3. Authoritative French POCSAG Frequencies (No Guessing)
1. **National Public/Professional POCSAG (`e*Message`, metropolitan France excl. Corsica):**
   - **Authoritative source:** **ARCEP Décision n° 2025-0694** (`15 avril 2025`, extending Décision `n° 2016-0349`, valid `2023-03-28` to **`2030-12-31`**; https://www.arcep.fr/uploads/tx_gsavis/25-0694.pdf, Article 1):
     - **Canal 2:** `466.0375 – 466.0625 MHz` (center `466.050 MHz`, 25 kHz)
     - **Canal 7:** `466.1625 – 466.1875 MHz` (center `466.175 MHz`, 25 kHz)
     - **Canal 8:** `466.19375 – 466.21875 MHz` (center `466.20625 MHz`, 25 kHz)
   - *Note:* Older hobby lists often cite `466.075 MHz` (Canal 3), `466.025 MHz`, or `466.23125 MHz`; Canal 3 was subject to restitution/modification in `21-0477` and **only Canals 2, 7, and 8 appear in Article 1 of Décision n° 2025-0694**.
2. **Fire / SDIS & Hospitals / Industry:**
   - **There is NO authoritative public open-data source listing discrete POCSAG channels for French SDIS, hospitals, or industrial sites.**
   - SDIS operational/alerting networks under the Ministère de l'Intérieur (including `ANTARES` and legacy VHF `~173 MHz` local alerting) are legally excluded from ANFR `> 5 W` open data.
   - Hospital (`TPO_ID=14`: `369` PMR, `9` RMU-POCSAG in ANFR `> 5 W`) and industrial on-site paging systems operate under individual ARCEP 2RP authorizations (often `<= 5 W`, below ANFR's threshold) or appear only as `RESEAU PRIVE` band intervals (e.g., `466–470 MHz`, `169.4–173.5 MHz`) in ANFR `> 5 W`.

### Q4. Boundaries & DOM-TOM Handling
- **Recommended Source:** **Etalab `contours-administratifs`** (`https://etalab-datasets.geo.data.gouv.fr/contours-administratifs/latest/geojson/`, last modified `2026-05-04`, **Licence Ouverte 2.0**, derived from IGN Admin Express):
  - `regions-1000m.geojson`: **`26` features**, `147,941` B raw / **`42,399` B (`41.4 KiB`) gzipped**
  - `departements-1000m.geojson`: **`109` features**, `337,867` B raw / **`99,553` B (`97.2 KiB`) gzipped**
  - `regions-100m.geojson`: `1,564,631` B raw / `452,034` B gz; `departements-100m.geojson`: `2,754,761` B raw / `806,754` B gz.
- **DOM-TOM coverage verified directly in `departements-1000m.geojson` (`109` features):** Includes all `96` Metropolitan départements (`01–95`, `2A`, `2B`), all `5` DROMs (`971` Guadeloupe, `972` Martinique, `973` Guyane, `974` La Réunion, `976` Mayotte), and `8` COM/TAAF/Clipperton territories (`975` Saint-Pierre-et-Miquelon, `977` Saint-Barthélemy, `978` Saint-Martin, `984` TAAF, `986` Wallis-et-Futuna, `987` Polynésie française, `988` Nouvelle-Calédonie, `989` Île de Clipperton).
- **UI Note:** Because DROM/COM span the globe, render them in separate map inset boxes (or a territory selector) rather than one unprojected world bounding box.

### Q5. Restricted / Missing / Unavailable Sources
- **Legally excluded:** Défense, Intérieur (`RUBIS`, `INPT`, `ANTARES`), Aviation Civile from ANFR `> 5 W`; stations `<= 5 W`; individual 2RP hospital/industrial channel grants (no public ARCEP bulk CSV).
- **HTTP `404` / DNS failures observed (`2026-12-02 UTC`):** `annuaire-amateurs.anfr.fr` (HTTP `404`), `annuaire-radioamateurs.anfr.fr` (DNS error `11001`), `anfr.fr/gerer/radioamateurs/les-relais-et-balises` (HTTP `404`), `data.anfr.fr/api/explore/v2.1/...` (HTTP `404` — portal uses `/d4c/api/datasets/1.0/...` instead).
- **No geo-blocks or WAF blocks** were encountered on `data.gouv.fr`, `data.anfr.fr`, `anfr.fr`, `arcep.fr`, or `etalab-datasets.geo.data.gouv.fr`.

---

## What We Can Build for France in a Tiny Static Index

1. **Authoritative e\*Message POCSAG Preset (`< 1 KiB` gz):** The 3 active ARCEP Décision `n° 2025-0694` channels (`466.050`, `466.175`, `466.20625 MHz`, ±4.5 kHz FSK, 512/1200/2400 baud) for the ESP32 POCSAG dashboard and web lookup — explicitly labeled *Metropolitan France excl. Corsica, valid through 2030-12-31*.
2. **ANFR `> 5 W` Stripped PMR/TETRA/POCSAG/GSM-R Band Index (`7.2 KiB` – `~300 KiB` gz):**
   - Measured directly from `20261031-export-etalab-data.zip` (dropping `TPO_ID=22 Particulier`, addresses, exact coordinates, and `STA_NM_USER`):
     - **Département-level `(band_deb, band_fin, system, operator, dept)`:** `2,645` unique rows = `94,234` B raw / **`7,386` B (`7.2 KiB`) gzipped**.
     - **Commune-level `(band_deb, band_fin, system, operator, COM_CD_INSEE)`:** estimated **`~150–300 KiB` gzipped** across `~23.6k` emitters.
   - Must be labeled **band-level site authorizations > 5 W (excludes Défense/Intérieur/Aviation/<=5 W)** so users never mistake a `466–470 MHz` band entry for a discrete channel.
3. **Etalab `1000m` Boundaries (`138.6 KiB` gz combined):** `regions-1000m.geojson` (`41.4 KiB` gz) + `departements-1000m.geojson` (`97.2 KiB` gz) covering Metropolitan France + all DOM-TOM.

**Total France Static Cloudflare Pages Bundle:** **`~150–450 KiB` gzipped** (1–4 static JSON/GeoJSON files, 100% `Licence Ouverte 2.0` + ARCEP public regulatory act, zero PII).

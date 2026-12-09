# Match frequencies: audit and design

Date: 2026-12-07. Base: `11fcddab`. Read-only audit: no firmware code changed,
nothing built, nothing flashed. Numbers come from parsing the data files and
reading the code; nothing here was measured on a device.

## 0. As built (2026-12-08)

Sections 1 to 4 below are the audit and the design as proposed. Where they differ
from this section, this section is what the code does.

- **MATCH** is on Home (top right of the spectrum panel) and Digital Voice (end of
  the context strip). Any tap closes the Home report; CLOSE or a tab closes the
  Digital Voice one. POCSAG, FM, AM and RF Lab do not have it yet.
- **Built-in list:** unchanged and still inside the app.
- **Added data:** public safety only, all states, from the website builder's data:
  298,717 records, 0.90 MiB, in a `fccdb` partition at 0x790000. It has no call
  signs (they would add 0.55 MiB) and no emission or station class (the website
  data has none). Rebuild with `tools/fcc_database/build_state_db.py`.
- **When something is wrong:** the report's last line says what was read. A built-in
  list that did not load, or state data that is missing, damaged or skipped for lack
  of memory, is named there. The name filter is a rule of thumb, not a name
  classifier: review new builds. The website data itself still holds the contact
  lines and individual names that this build drops.
- **On a Tab5 (2026-12-08):** reports on Home and Digital Voice, with the public safety
  data read from flash. The main loop was held 0.68 to 0.76 s per search (46 ms idle);
  internal RAM was unchanged by repeated searches. The C6 reinstall from the compressed
  image completed and Wi-Fi reconnected. Not covered: flicker by eye, POCSAG, a damaged
  or missing data area on the device, and a card with the website builder's lists.
- **SD:** website builder systems and `/orcsdr/lists/channels.csv` and
  `pocsag.csv` are searched; the `by_area` fallback is fixed (it stopped after
  4096 entries), not removed. Area files have no names, so MATCH ignores them.
- **Digital Voice:** the talkgroup field shows only names from the SD card. The
  licensee shows as "likely system (directory)" on LIVE, and as the Last Heard
  label when there is no talkgroup name.
- **Size cuts made alongside:** the C6 update image is stored compressed (about
  536 KB), the SSTV self-test picture is drawn instead of stored (230 KB), and
  `RTL_DISPLAY_BENCH` needs `-D ORCSDR_DISPLAY_BENCH=1` (about 14 KB).
- **Updating:** the partition table gained an entry, so an update has to write the
  partition table and 0x790000 as well as the app. The installers here do. The
  web flasher on theorc.dev does not yet; without the data MATCH still searches
  the built-in list and the SD card.
- **Checked on a Tab5:** the report screens, a search time of about 0.75 s, and
  one C6 reinstall from the compressed image. **Not measured:** PSRAM and stack
  use, and the search with large SD channel lists.

## 1. Audit

### 1.1 Three data sets

| | Built-in | SD pack | Website |
|---|---|---|---|
| File | `main/orcsdr_us_fcc.ordb.z` | `sd-pack/us_fcc.ordb.z` | `public/db/` shards |
| Records | 9,667 | 195,000 | 1,864,171 |
| Size, compressed / raw | 185 KiB / 405 KiB | 1.8 MiB / 4.9 MiB | ~16 MB |
| Public safety | 3,243 | 162,039 | all land mobile services |
| Paging | 1,616 | 7,068 | - |
| FM / AM / weather | 2,919 / 1,882 / 7 | 21,791 / 4,095 / 7 | none |
| Business and industrial | none | none | yes |
| Oregon records | 131 | 3,279 | 20,596 |
| Lane County records | 4 | 146 | 1,546 (1,068 frequencies) |

**Trimming of the built-in list** (`tools/fcc_database/build_firmware_db.py`):
185 KiB compressed budget; one record per county per category, then up to three
extras per county as space allows; public safety prefers trunked and 700 MHz
and up; only active, non-individual licensees; no names of people, addresses or
coordinates; fixed-link (`FX`) rows dropped. The SD pack keeps all broadcast and
paging, and public safety up to the 195,000 cap. Neither keeps the emission
designator or the station class (base, mobile).

**The built-in list cannot answer the Lane County fire example.** Its only Lane
public safety record is the Sheriff on 806.1625 MHz. The website data has
Springfield Fire and Lane Fire Authority VHF channels, for example 154.205 MHz,
which both are licensed on.

**The four Phase II frequencies** (770.20625, 773.81875, 774.29375, 769.91875)
have no Oregon record in any of the three. Same-frequency records exist in
Idaho, Tennessee and Oklahoma only. Area licensing as the reason is unverified.

### 1.2 Receiver location

NVS `loc_point` (latitude and longitude, e7) and `loc_area` (country, state
FIPS, county FIPS, label). Read through `receiver_location::snapshot()`. The
county is picked by the user or derived as the nearest county bounding-box
centre. Lookup uses only the county, not the exact position.

### 1.3 Dashboards and the identity text they show now

| Dashboard | Text today | Tolerance |
|---|---|---|
| Home | band name + `CALLSIGN ENTITY [SOURCE]` | 100 kHz FM, 5 kHz AM, else 12.5 kHz |
| FM | database line, RDS beside it | 100 kHz |
| AM | database line | 5 kHz |
| POCSAG | hero line and per-channel callsign / label | 12.5 kHz line, 2.5 kHz list |
| RF Lab | line on the spectrum | 12.5 kHz |
| Digital Voice | licensee in the TALKGROUP / DESTINATION fact | 12.5 kHz |
| P25 | SD profile system name; no database lookup | - |
| Airband | its own airport catalog | - |
| Weather, marine, CB, shortwave | channel plans or own library | - |

### 1.4 Problems found in the current lookup

1. It returns one answer. Other licensees on the same frequency are never shown
   (in Lane, 250 of 1,068 frequencies have two or more licensee names, case
   variants included).
2. 12.5 kHz is wider than narrowband channel spacing, so a neighbouring
   channel's licensee can be shown as a match. A same-county record 4 kHz or
   more off also beats an exact one in the next county (county +10000, offset
   penalty capped at 4000).
3. Digital Voice puts the licensee in the talkgroup field, cut to 14
   characters (callsign plus a few letters). It reads as the talkgroup's name,
   and appears only when a talkgroup was decoded.
4. The SD `by_area/<ST>.json.gz` fallback stops at 4,096 entries. Oregon has
   13,172 and Lane starts at entry 5,427, so a Springfield user would get no
   Lane records. It also has no names. (Code and file reading; not run.)
5. Records outside the receiver's state are skipped, so a receiver near a state
   line misses the other side.
6. The full SD pack would hold about 9 MB of PSRAM permanently, more while
   loading. Unproven on device.

## 2. Design

### 2.1 Behaviour

A MATCH action opens a read-only panel for the tuned (or selected) frequency.
It never retunes, changes presets or writes labels by itself. The radio keeps
running. The panel shows up to five candidates, each with callsign, licensee,
county, distance, offset in kHz, source, and the reasons it ranked there.

### 2.2 Modules

- `core/freq_match.{hpp,cpp}`: pure ranking, host-tested. Input: frequency,
  dashboard context, receiver position, decoded on-air identity. Output:
  candidates, confidence, what was searched.
- `core/rf_database`: add a "all records within tolerance" query.
- `ui/freq_match_view.{hpp,cpp}`: the panel.
- `main.cpp`: only the call that opens it.

### 2.3 Ranking

Gate first, then order. No summed "probability".

1. **Frequency.** Land mobile ±3 kHz, paging ±2.5 kHz, AM ±5 kHz, FM ±100 kHz.
   Anything wider but within one channel is listed separately as "adjacent".
2. **On-air identity.** Protocol, NAC / WACN / system ID, colour code, RAN or
   talkgroup that equals an entry in the user's SD profile or a learned entry
   ranks first. FCC data carries none of these.
3. **Service fit** to the dashboard: paging on POCSAG, broadcast on FM and AM,
   land mobile on Digital Voice, everything on Home and RF Lab.
4. **Mode fit** (needs rebuilt data): emission designator against the decoded
   mode (analog FM, P25, DMR, NXDN), and base or repeater above mobile.
5. **Place.** Distance from the receiver to the county centre: own county, then
   up to 80 km (across state lines), then statewide, then farther. Site
   coordinates are not stored, so distance is coarse and is shown as such.

Case variants of one licensee are merged.

### 2.4 Confidence wording

| Label | Meaning |
|---|---|
| CONFIRMED | decoded identity equals a profile or learned entry |
| LIKELY | exact frequency, one licensee in range, service fits |
| POSSIBLE | several licensees fit, or only a nearby county |
| WEAK | statewide or distant licence only |
| NOT LISTED | nothing within tolerance; shows what was searched |

A licence is never presented as proof of who is transmitting. NOT LISTED says
which pack, state and radius were searched, so "no data" and "not in the data"
are different messages ("only built-in list installed" is its own case).

### 2.5 Data (revised 2026-12-07 after owner direction)

**Shipped with the firmware, split by state.** A read-only flash partition holds
an index and one compressed block per state. The firmware loads only the
receiver's state, plus a neighbouring state when its counties are in range.
The 16 MB flash has about 8.4 MiB unallocated after `coredump` (0x790000 up).

Measured from the website's data (land mobile, frequencies up to 1766 MHz, one
record per frequency, county and licensee name; names cut to 40 characters):

| Content | Records | All states, compressed | Oregon: flash / PSRAM | California: flash / PSRAM |
|---|---|---|---|---|
| All land mobile | 1,107,249 | 6.95 MiB | 122 KiB / 0.28 MiB | 567 KiB / 1.4 MiB |
| Public safety only | 297,149 | 1.88 MiB | 34 KiB / 0.08 MiB | 108 KiB / 0.26 MiB |

Not in the measurement: broadcast and paging (a few hundred KiB at most) and
emission and station class (estimated 0.5 to 1 MiB for all land mobile). The
firmware builder's privacy filter is stricter than the website's, so a build
through it should be smaller; that also drops some business names.

On Lane 154.205 MHz this data has Springfield, Lane Fire Authority, Eugene and
others. Neither the current built-in list nor the 195,000-record SD pack has any
Lane record there. FCC data cannot tell which of them is transmitting, or that a
channel is called "Fire Com"; that name has to come from the user's card.

**Supplemental, on SD:** what [theorc.dev/sdr/database](https://theorc.dev/sdr/database/)
already writes: `/orcsdr/systems/<id>/` (read today for control channels and
talkgroup names) and `/orcsdr/lists/channels.csv` and `pocsag.csv` (not read by
the firmware yet; the match panel should read them). User entries rank above
shipped records. No second SD database format is added.

**Consequences.** The partition table changes, so the first update needs a full
flash (web flasher or M5Burner), the theorc.dev flasher's pinned layouts need
the same change, and the merged image grows by about 7 MiB. The current
embedded list stays in the app unchanged (owner decision): OrcSDR ships with a
built-in FCC database, and the per-state data is added to it, not swapped in.

Learned entries (a later step): on user confirmation, store frequency, decoded
identity and chosen name in an SD file. IDs only, never audio or traffic. This
is the route for 700 MHz systems that FCC data does not list per frequency.

**Picked names (built 2026-12-08).** The learned entries above, as built: USE
in the Digital Voice report stores frequency, P25 WACN and System ID when
identified, and the chosen name in `/orcsdr/dv_picked.csv` (64 channels,
`core/picked_names.cpp`). Home's report has no USE.

**Statewide 700 MHz systems (added 2026-12-08).** A state's own licence (radio
service SL) covers the channels of 47 CFR 90.531(b)(5) and lists no
frequencies. When nothing is listed on one of those channels, MATCH offers the
licence of the receiver's state, and of states within 80 km, as WEAK and "not a
frequency match". The 41 active licences are a table in `core/freq_match.cpp`,
taken from the ULS land mobile data of 2026-11-27. A state that did not meet the
build-out terms of 90.529 may now cover less than the whole state.

### 2.6 Cost (estimates, not measured)

| Resource | Cost |
|---|---|
| App partition | 15 to 25 KiB of code; the 185 KiB embedded list stays as it is |
| Data partition | about 7.5 to 8 MiB for all land mobile |
| PSRAM, while the panel loads | the state's block, 0.3 MiB Oregon to 1.4 MiB California; freed afterwards |
| PSRAM, held | under 4 KB for results |
| Internal RAM | target under 100 bytes of statics; no new task |

Rules for the implementation: no new static `OrdbStore` (its service table
alone is 2 KB of internal `.bss`); load on demand; measure load time and
main-task stack on a Tab5 before calling it done.

## 3. Decisions

Accepted 2026-12-07: MATCH on Home and Digital Voice first; the Digital Voice
licensee moves out of the talkgroup field; existing labels get the tighter
tolerances; learned entries later; the `by_area` fallback is removed.

Changed by the owner: the FCC database ships with the firmware, separated by
state; SD data is supplemental and comes from the website builder.

Open:

1. **What ships:** all land mobile (recommended) or public safety only.
2. **Partition change** and the one-time full flash: accept?

## 4. Compatibility with the website database builder

Reviewed 2026-12-07 against `theorc-site` `origin/main`.

**Works today:** state and county are the same Census FIPS codes on both sides.
The page writes `/orcsdr/systems/<id>/` (`system.cfg` version 3, `sites.csv`,
`talkgroups.csv`) and a legacy `p25-import.cfg`, by ZIP, card write or the
firmware's `SD_PUT_*` USB commands. The firmware reads those. None of this may
change without changing both sides.

**Gaps:**

- `/orcsdr/lists/channels.csv` and `pocsag.csv` are not read by the firmware.
- FCC rows staged on the page become a P25 system (first 8 as control
  channels). Analog channels only stay analog if switched to Conventional,
  which writes the unread list.
- `by_area/<ST>.json.gz` is the website's format. Its firmware reader should be
  fixed (4,096 cap), not removed; this replaces the earlier decision.
- The website data (`/db`) is built by `build_tiny_index.py` (branch
  `antigravity/fcc-tiny-index`) plus a later name scrub in the site repo; the
  firmware lists use a different privacy filter. They can disagree.

**State and county selection:** every record in the embedded list already
carries both, and `rf_db::query_by_area` filters on the location picked in
Settings. What the embedded list lacks is depth, not a way to split it.

**Trial per-state image** from the raw FCC files with the firmware's filter:
56 states, 761,390 records, 5.17 MiB (61% of the proposed partition). It is not
committed and nothing reads it yet.

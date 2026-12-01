# Prompt for the web database builder (hand to Grok)

Status: draft, 2026-11-30 (owner decision: no zip decompression on the tablet). The tablet reads plain files from the SD card; the zip is only a convenience for the user's computer, who extracts it at the root of the SD card. The tablet side of this format (`system.cfg`, CSV tables, scanning `/orcsdr/systems/`) is NOT built yet; this prompt defines the target so the web page and the firmware are built to the same spec. Until that exists, the builder must also be able to export a single legacy `profile.cfg` that today's firmware accepts (section 4).

---

## PROMPT START

You are building a client-side web page, the **OrcSDR System Database Builder**, for the OrcSDR project (theorc.dev, owned by Oregon Radio Company LLC). Users create a small database of radio systems for their M5Stack Tab5 scanner and download it as a `.zip`, then **extract it at the root of the Tab5's SD card** (or, in Chrome or Edge, write the folders straight onto the card from the page). The tablet reads the resulting plain files and folders; it never opens a zip. Your job is the page and the file format it writes. The firmware side is written separately, to the same format, so follow section 3 exactly and flag anything ambiguous instead of guessing.

### 1. Constraints (hard)

- **Static site, no server of ours.** The site is hand-written HTML/CSS/JS on Cloudflare Pages (free tier; files under 25 MB; no build step required, no framework required). Everything runs in the browser. No accounts, no uploads of user data to any server we run. A user's database never leaves their computer.
- **Do not host data.** We do not store or serve radio databases. Any lookup happens from the user's browser to a public source, on demand, with results cached locally (IndexedDB) so the same lookup is not repeated.
- **Brand:** lime or neon green, black, white, waterfall blue and cyan; no purple or orange. Saira Expanded for headings, system fonts otherwise. Dark theme, works on a phone-width screen, keyboard accessible.
- **Privacy:** the page must not send the user's home address, location, callsigns or talkgroup lists anywhere except the specific public lookup the user asks for. No analytics that include their data.
- **Licensing of data:** only these sources, nothing scraped:
  - **FCC ULS public data** (US government records, public domain) through the public FCC open data API at opendata.fcc.gov (the ULS dataset id is `x28i-i4z4`). Verify in a test that the browser can call it directly (CORS) and what the rate limit is. If it cannot, say so and propose the smallest possible Cloudflare Worker proxy with caching, still storing no data of ours.
  - **The user's own files:** CSV they export from a source they have rights to (for example their own RadioReference premium export, RepeaterBook or RadioID exports), and anything typed in by hand. Do NOT scrape RadioReference, and do not embed any third party talkgroup lists in the page.
- **No real local data in the repository or in examples.** Use made-up placeholders (for example "Example County Fire", TGID 12345).

### 2. What the page does

1. **Create or edit a system** (one folder in the zip). Fields: id (short, `a-z 0-9 - _`), display name, protocol (`p25`, `dmr`, `nxdn`), optional identity (NAC, WACN, system ID, RFSS, site for P25; color code and network for DMR), notes.
2. **Frequencies / sites.** Add control-channel candidates and voice channels by hand, by pasting a list, or by **FCC lookup**: the user enters an FCC callsign (for example the callsigns of a trunked system) or a licensee name, the page asks the public FCC API for that callsign's licensed frequencies and shows them for selection. State clearly that the FCC record gives licensed frequencies and licensee, NOT which frequency is the control channel and NOT talkgroups: the tablet's survey finds the live control channel from the candidates. Mark each frequency's source (hand, paste, fcc:<callsign>).
3. **Talkgroups / contacts.** Table editor with import from CSV (column mapping UI) and export. Thousands of rows must stay fast (virtualized table). Columns: ID, label, optional category, optional "encrypted" flag, optional priority.
4. **Validation** against section 3 limits, shown inline, with a clear message per problem. Never silently truncate.
5. **Export** in three ways: (a) a `.zip` whose internal paths start with `orcsdr/` so that extracting at the SD card root puts every file in place (section 3); (b) in Chrome or Edge, write the same folders directly to a folder the user picks (the File System Access API; the user selects the SD card root once). Verify this works in a real browser and fall back to the zip when the API is missing (Firefox, Safari, phones); (c) a "legacy single profile" export (section 4). Show a summary (systems, sites, frequencies, talkgroups, size) and plain instructions: extract at the root of the SD card, merge with the existing `orcsdr` folder, then press Reload on the Tab5 Systems page. Warn when the user extracts into a subfolder by mistake (explain how the result should look).
6. **Import** an existing zip (round trip) and the legacy `profile.cfg`, so users can edit what they already have.
7. Offline friendly: after the first load the page works without a network except for FCC lookups.

### 3. Target import format (version 3)

Layout on the SD card, and therefore inside the zip (paths relative to the SD root, ASCII, forward slashes, no `..`):

```
orcsdr/systems/manifest.json
orcsdr/systems/<system-id>/system.cfg
orcsdr/systems/<system-id>/sites.csv          (optional)
orcsdr/systems/<system-id>/talkgroups.csv     (optional)
```

Extracting the zip at the SD card root merges into any existing `orcsdr` folder. A system folder that already exists is replaced file by file. Never write outside `orcsdr/systems/`. The tablet does not read the zip; it scans `orcsdr/systems/` for folders containing a `system.cfg`. The `manifest.json` is informational (what was exported, when, by which version); the tablet may ignore it and must work without it.

`manifest.json`:

```json
{
  "format": "orcsdr-systems",
  "version": 3,
  "created": "2026-11-30T12:00:00Z",
  "generator": "orcsdr-db-builder 1.0",
  "systems": ["example-county", "example-state"]
}
```

`system.cfg` is one `key=value` per line (UTF-8 without BOM is accepted but keep ASCII; LF or CRLF; blank lines and lines starting with `#` or `;` allowed; each line at most 126 bytes before the newline):

```ini
version=3
protocol=p25            ; p25 | dmr | nxdn
system_name=Example County Public Safety
# optional identity, decimal numbers (convert hex before writing)
nac=496
wacn=781824
system_id=499
rfss=1
site=1
# P25 receiver options (optional, defaults shown)
modulation=auto         ; auto | c4fm | cqpsk
auto_follow=true
encryption_skip=true
# candidate control channels, whole-number Hz, repeat as needed
control_channel_hz=453925000
control_channel_hz=453812500
```

`sites.csv` (header row required, comma separated, RFC 4180 quoting):

```
site,name,rfss,nac,kind,frequency_hz,source
1,Example Simulcast,1,496,control,453925000,hand
1,Example Simulcast,1,496,voice,453237500,fcc:WQXX123
```

`kind` is `control` or `voice`. Frequencies are integer Hz.

`talkgroups.csv` (header row required):

```
id,label,category,flags
12345,Example Fire Dispatch,fire,
12346,Example Police Dispatch,law,enc
```

`flags` is a space separated list; `enc` marks an encrypted talkgroup (name shown, audio muted by the tablet).

**Rules the validator must enforce (the firmware enforces the same):**
- System id: 1 to 31 characters of `a-z A-Z 0-9 - _`, unique in the zip.
- Display name: 1 to 47 ASCII characters. Talkgroup label: 1 to 31 ASCII characters (the firmware limit is expected to rise; make the limit a single constant in the page).
- Frequencies: whole-number Hz from 24,000,000 to 1,766,000,000. No duplicates within one system's control list.
- Talkgroup IDs: decimal 1 to 65535 for P25 and NXDN, 1 to 16777215 for DMR; unique within a system.
- Counts: no small fixed caps. Plan for thousands of talkgroups and sites per system and many systems; warn (do not block) above 20,000 rows per file or a 20 MB zip.
- Names are per system. The same talkgroup number can mean different things on different systems, so never merge talkgroup tables across systems.
- Never invent a label. Unknown stays unknown.

### 4. Legacy export (works with today's firmware)

Today's firmware reads `/orcsdr/p25-import.cfg` (one system) in this exact format, with hard limits: at most **8** control channels, **8** `talkgroup` lines, labels at most 31 ASCII characters, name at most 47:

```ini
version=2
system_name=Example County Public Safety
control_channel_hz=453925000
control_channel_hz=453812500
auto_follow=true
encryption_skip=true
modulation=auto
talkgroup=12345,Example Fire Dispatch
talkgroup=12346,Example Police Dispatch
```

Optional numeric fields `nac`, `wacn`, `system_id`, `rfss`, `site` (decimal) may be added. When a system has more than 8 control channels or 8 talkgroups, the legacy export must split it into several numbered files (`p25-import-1.cfg`, `p25-import-2.cfg`, ...) and tell the user to import them one at a time, never truncate silently.

### 5. Deliverables and acceptance

- The page (HTML/CSS/JS, no build step needed) under `public/sdr/database/` in the site repo, linked from the SDR section.
- A format document (this section 3 and 4 as a standalone page) so firmware and web stay in sync.
- Unit tests for the validator and the zip writer (runnable in a browser or Node). Include: a zip that round trips; each validation rule failing with the right message; a 5,000 talkgroup file; a legacy export split into three files; names with non-ASCII characters rejected with a clear message.
- A test with a recorded (mock) FCC API response, and a real call documented with the date, to show the lookup works and what the rate limit is.
- Report honestly: what you verified in a browser, what you did not, and anything in the spec you could not follow.

### 6. Do not

- Do not scrape or bundle RadioReference data, do not store user data server side, do not add accounts or tracking.
- Do not change the firmware format without asking; propose changes in writing.
- Do not add or promise any zip handling on the tablet. The zip is for the user's computer only.
- Do not claim the tablet reads the version 3 folders until the firmware side exists.

## PROMPT END

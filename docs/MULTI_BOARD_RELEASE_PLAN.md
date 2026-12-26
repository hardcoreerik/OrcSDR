# Multi-board release plan

Status: **proposed**, written 2026-12-24. Nothing below is built unless it says so.

## Goal

One OrcSDR version that can be released, flashed and described correctly for more than one ESP32-P4 board.

## Where things stand

| Board | Screen | P4 silicon the build targets | Code | Releases and web flasher |
|---|---|---|---|---|
| M5Stack Tab5 | Tab5 layouts | before v3.0 | `main` | Yes |
| Waveshare ESP32-P4-WIFI6-Touch-LCD-4B | 480x480 layouts scaled to 720x720 | before v3.0 (tested units are v1.3) | draft PR 312 | No |
| M5Stack CoreP4X | 480x480 layouts | v3.0 and later | draft PR 310 | No |

Other ports (LilyGO T-Display-P4, Raspberry Pi, the headless P4 web console) are in separate open work and were not
reviewed for this plan. Each enters through the board list below.

Releases today carry Tab5 files only. The web flasher at theorc.dev takes `OrcSDR-Tab5-<tag>.bin`, splits it, and is
updated by an hourly job in the site repository.

## Rules

1. One codebase, one version number, one GitHub release per version.
2. One firmware file per board. A file built for one board is never offered for another.
3. The Tab5 C6 image is never written to another board.
4. A board is described by what was checked on real hardware, not by what builds.

## Board list

Add `boards/boards.json` as the single source of truth for CI, release packaging and the website. Proposed fields:

| Field | Example |
|---|---|
| `id` | `ws4b` |
| `name` | Waveshare ESP32-P4 4B |
| `support` | `supported`, `beta` or `community` |
| `build` | `apps/orcsdr-tab5/tools/build-ws4b-idf.ps1` (plus the Linux CI equivalent) |
| `chip_rev` | `<3.0` or `>=3.0` |
| `flash_mb` | 32 |
| `asset` | `OrcSDR-WS4B-{tag}.bin` |
| `c6` | `embedded-update`, `separate-updater`, `vendor` or `none` |
| `flash_notes` | which USB port, button presses, serial speed |

A host test should check that every entry's build script and settings file exist and agree on `chip_rev`.

### Support levels

- **Supported:** released, in the web flasher, checked on hardware before each release. Today: Tab5.
- **Beta:** released and marked beta; some screens or functions not checked. Proposed: 4B and CoreP4X.
- **Community:** someone else's port. Built by CI if it can be; no promise it was run.

A release must not be blocked by a beta or community board failing. It drops that board's file and says so in the notes.

## GitHub releases

- Files: `OrcSDR-Tab5-<tag>.bin`, `OrcSDR-WS4B-<tag>.bin`, `OrcSDR-CoreP4X-<tag>.bin`, one `SHA256SUMS.txt`.
- Keep the Tab5 name exactly as it is: the site's sync job matches it.
- Release notes open with a short table: board, support level, file, what was checked for this version.
- `tools/release/build-m5burner.ps1` stays Tab5-only (M5Burner is for M5Stack boards; whether to publish a CoreP4X
  package there is an open question). Add a board-neutral packaging script for the merged images.
- Nightly and pull-request CI build every board in the list. CoreP4X and 4B currently build from PowerShell scripts;
  `tools/ci/` needs a Linux build for each.

## Web flasher

The installer can see that the chip is an ESP32-P4. It cannot tell which board the chip is on, so the person must
choose.

- Start the page with **Which board do you have?** and a photo of each.
- Each board gets its own manifest and install button, with its own steps and warnings.
- Keep **Erase device** off by default, as now.
- Generate the board choices from `boards.json`, so the site cannot offer a file that was not released.
- The site's sync job needs hand changes for this (it expects one Tab5 asset).

A second safeguard worth adding: firmware checks at start-up for hardware that should be there (touch controller,
audio codec) and prints a plain "wrong board for this firmware" message on serial. A wrong image may leave the screen
black, so the message cannot be relied on to be seen.

## Flashing instructions

One page per board under `docs/user-guide/boards/`, all with the same headings: what you need, which port, flash from
the browser, flash by command line, set up Wi-Fi, what works, what does not. The getting-started page links to them.
`README.md` gets the board table above with support levels.

## Wi-Fi (C6) on each board

| Board | Situation | Needed before release |
|---|---|---|
| Tab5 | Image embedded, optional update in the app; factory 2.12.6 also works | Nothing |
| 4B | Factory firmware (reports 0.0.0) does not work. Both tested units were updated to stock ESP-Hosted 3.0.6 with a temporary updater that is **not in the repository** | Put the updater in the repo, build it reproducibly, and publish it with instructions (or add the update to OrcSDR itself). Wi-Fi only: no Bluetooth, no OrcDial |
| CoreP4X | The add-on C6 runs its own firmware; no pinned update image | Document the minimum version that works |

## Wording

Do not say "works with any ESP32-P4". Each board needs its own display, touch, audio and Wi-Fi wiring; builds for
silicon before v3.0 and for v3.0 and later are not interchangeable; flash and memory sizes differ.

Proposed line: **"Built for the ESP32-P4. Runs on the M5Stack Tab5, with more boards in beta."**

Alongside it:

- a porting guide for a new board (display, touch, audio, storage, Wi-Fi, chip revision). `docs/PORTING.md` covers the
  receiver driver, not the application, so this is new;
- a "request a board" issue template asking for the exact model, chip revision and a boot log.

A screenless build driven from a web browser would reach the most boards. It still needs network and USB wiring set
for each board, and it depends on the separate web console work.

## Order of work

| Step | Work | Done when |
|---|---|---|
| 1 | Land PR 310, then PR 312 (each merge needs the owner's approval) | Both boards build from `main` |
| 2 | `boards.json` and its test; CI builds every board | A pull request that breaks one board shows which one |
| 3 | C6 updater for the 4B | A factory 4B gets Wi-Fi by following the public instructions only |
| 4 | Per-board packaging and release files | A release candidate has all files and checksums |
| 5 | Web flasher board picker and site sync | Each board installs from the site onto real hardware |
| 6 | Board pages, README, porting guide, issue template | A new user can go from the README to a working board |

## To check or decide

- The web flasher installs three parts (bootloader, partition table, app). The release package also writes
  `fcc_states.bin` at `0x790000`. Confirm whether the browser install should include it.
- Which dashboards must pass on a 4B and CoreP4X before they leave beta.
- Whether the 4B should use all 32 MB of flash (it uses the Tab5's 16 MB layout today).
- Whether CoreP4X goes on M5Burner.

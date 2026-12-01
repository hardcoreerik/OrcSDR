# Unified digital voice scanner: moving P25 into the Digital Voice dashboard

Status: plan, approved by the owner on 2026-11-30. Nothing in this plan is built yet.

## Goal

One Digital Voice dashboard that scans, follows and decodes all digital voice modes: DMR, NXDN, P25 now, D-STAR, YSF and others later. The P25 dashboard is phased out only after the Digital Voice dashboard does everything it did. No decoder or demodulator is rewritten.

## Decisions already made

- **Coexist.** P25 control-channel following and DMR scanning share one receiver and one dashboard. P25 is not a separate mode.
- **No small fixed limits.** Systems, aliases and scan entries scale to thousands where appropriate. The P25 limits (16 profiles, 8 aliases, 8 control channels) and our own 128 caps are design choices, not hardware limits.
- **Real data is honored.** A name captured from RF or typed in a profile is shown as given. Nothing is invented. A name belongs to its system, so the same talkgroup number can mean different things on two systems. A global fallback is used only when the user marks an entry global.
- **P25 settings live in SETUP** (modulation, timing and carrier gains).
- **P25 voice level is fixed** (see Audio).

## What exists today (verified by reading the code)

| Piece | Where | Notes |
|---|---|---|
| P25 receiver core | `p25_decoder_core.{hpp,cpp}` | Hardware independent. `process_cu8` takes raw IQ; `process_channel_iq` takes the shared 48 kS/s channel stream, the same stream `dv_radio` produces after its channelizer. Phase 1 C4FM and CQPSK, Phase 2 grant and control parsing only (no Phase 2 voice). |
| P25 voice | `p25_voice.cpp` | IMBE through mbelib (ISC). Output is attenuated and clipped (see Audio). |
| P25 dashboard | `p25_dashboard.cpp`, `p25_actions.cpp`, `p25_config.cpp` | Monitor, Spectrum, Talkgroups, Systems, RF Health. Profiles are SD files `/orcsdr/p25/<id>/profile.cfg`. |
| DV receiver | `dv_radio.cpp` | One 240 kS/s stream, channelizer to 48 kS/s, decoders chosen by `set_protocol_mask`. Measured cost on the Tab5: DMR 0.26, NXDN96 0.85, NXDN48 1.29 of one core. |
| DV model | `digital_voice_dashboard_model.hpp` | `Protocol` already lists `p25_phase1`, `p25_phase2`, `dstar`, `ysf`. |
| DV stores | `dv_discovery.hpp`, `dv_scanner.hpp` | 128 systems, 128 talkgroups, 256 subscribers, 128 scan channels. |

The P25 talkgroup names (for example Firecom 1) are lines in the SD profile, not IQ, NVS or firmware. Network identity (NAC, WACN, system ID) comes from the air.

## Status 2026-12-01 (P25 absorbed into Digital Voice; measured on COM17 only)

Built and verified on a Tab5 against the live Lane County system:
- **P25 decoder inside the DV receiver** (`dv_p25.cpp`): the unchanged `p25core` receiver on the shared 48 kS/s channel stream; identity and grant events use the same `dv_radio::Event` ring as DMR and NXDN (LIVE, LAST HEARD, SYSTEMS, discovery database); about 10 percent of one core.
- **P25 voice through the DV audio path**: IMBE (mbelib) to the same engine as DMR (speech AGC, user gain, resampler, playout ring); frames are held until the call's own encryption sync says clear, so encrypted calls never leak noise. Measured raw IMBE level is low (peaks mostly under 6000 of 32767); the AGC brings it up, no clipping.
- **Scanner coexistence**: P25 rides with the DMR window of the decoder rotation; a P25 control channel is pinned and followed (`dv_p25_follow.hpp`, host-tested): clear grant to the voice channel, back after the call (hang 1.8 s, no voice 3 s, encrypted skipped 30 s, Phase 2 never followed). The scan moves on after 30 s on a control channel. In 4 minutes on the Lane system: 26 calls followed, all returns, 0 ring drops, 0 IQ loss.
- **Names**: `dv_names` reads the active P25 profile's `talkgroup=` lines (no cap of 8) and an optional `talkgroups.csv` next to it, sorted in PSRAM, tested with 20,000 entries. Shown on LIVE and LAST HEARD only when a file has a name (for example `TG 38130 OSP Springfield`).
- **SETUP**: P25 FOLLOW, P25 SKIP ENC, P25 DEMOD (AUTO, C4FM, CQPSK), P25 ADD CHANNELS (adds the profile's control channels to the saved scan list).
- **Home**: the P25 tile opens Digital Voice. The standalone P25 screen has been deleted (2026-12-01, owner decision): `p25_dashboard`, `p25_actions`, their `main.cpp` hooks, the P25 documentation-screenshot views, `RTL_UI ACTION P25` and the P25 help media entries are gone. The P25 receiver, voice code, profile store and the `RTL_P25_*` serial commands remain (the headless P25 band is used by the serial tools).

SETUP also cycles the installed P25 system profiles (the button shows the active one) and reloads its names.

Also done: HOLD binds a P25 talkgroup (playing, or next), SETUP IMP and DEL (two taps) manage P25 profiles, SIGNAL diagnostics show P25 lock, modulation and control message counts, and every entry point (Home tile, `RTL_UI OPEN P25`) opens Digital Voice. A control-channel survey is the scan itself: the saved list holds the system's control channels and the scanner settles on the one that decodes. Profile export and rename remain serial commands (`RTL_P25_PROFILE_EXPORT`, `RTL_P25_PROFILE_RENAME`).

Version 3 system folders are read now: the P25 store lists `/orcsdr/systems/<id>/system.cfg` (`version=3`, `protocol=p25`; other protocols are ignored here) next to the original `/orcsdr/p25/<id>/profile.cfg` (an id in both is listed once, from the folder), and the names loader prefers `/orcsdr/systems/<id>/talkgroups.csv` and `system.cfg` over the profile copies. Names are per system because the table is reloaded for the active system. P25 ADD CHANNELS also reads the control channels (kind control) of the folder's `sites.csv`, any number of them (the scan list holds 128), so a web-built system is not limited to the 8 control channels of the old profile format. The P25 profile list now holds 128 systems (it was 16; the live store moved from internal RAM to PSRAM). A SETUP button sets the control channel dwell (15 s, 30 s, 60 s, 120 s or never; default 30 s).

Version 3 folders were also checked on a real card (COM17, 2026-12-01): a test system (`system.cfg`, `talkgroups.csv`, `sites.csv`) copied with SD_PUT (which now creates missing parent folders below /orcsdr/) appeared in the P25 system list, was selectable in SETUP, its talkgroup names came from `talkgroups.csv` (for example 20391 shown as the CSV label), and P25 ADD CHANNELS added the two new control channels from `sites.csv` while skipping duplicates. The test files were removed afterwards.

Checked on the air: forcing the CQPSK demodulator on the Lane County control channel (a C4FM signal) decodes nothing, as expected, while C4FM and AUTO decode about 53 control messages a second. A real CQPSK (simulcast LSM) site has not been available, so CQPSK on the air is still unverified.

Still open (not done, not claimed): Phase 2 voice (the receiver parses Phase 2 control and bursts but no Phase 2 voice decoder exists in the project), CQPSK on a real LSM site, DMR and NXDN systems from the version 3 folders, deleting a version 3 system from the tablet (DEL only removes P25 profiles).

## Phases

Each phase ends with a working, flashed, measured state. Nothing is removed until the last phase.

### Phase 0: measure before wiring (no behavior change)
- Run the P25 core on the 48 kS/s channel stream inside the DV receiver as a measurement build, using the retained Lane County capture replay (`RTL_P25_REPLAY`). Record worker load, block time, ring drops, internal-RAM and PSRAM use.
- Rule: no DSP stage over 100% of one core; target 40% or less per stage. Auto modulation runs C4FM and CQPSK together until one locks. Measure that cost separately.
- Output: a table in this file with the numbers, and the decision on how P25 is scheduled in the protocol mask.

#### Phase 0 results (COM17, 2026-11-30, follow 453.925 MHz, the Lane County control channel)
The unchanged `p25core` Phase 1 receiver was fed from the DV channelizer's 48 kS/s stream (new mask bit 8, off by default; `RTL_DV MASK 8..15`, `RTL_DV P25`).

| Run | Worker busy | Block time avg | Ring drops, gaps, IQ loss | P25 result |
|---|---|---|---|---|
| DMR only (mask 1) | 24.1 % | 9.7 ms | 0, 0, 0 | not run |
| P25 only (mask 8) | 6.7 % | 9.7 ms | 0, 0, 0 | locked, C4FM |
| DMR + P25 (mask 9) | 30.3 % | 9.6 ms | 0, 0, 0 | locked, C4FM |

- **Cost:** P25 takes about 1.30 us per 48 kS/s sample, which is 6.2 percent of one core (30.3 minus 24.1). Far below the 40 percent per-stage target and far below NXDN48 (about 1.29 cores at full rate).
- **Function:** with the shared channelizer feeding it, P25 decoded NAC 1F0, WACN BEE00, system 1F3, 2,635 good control messages and 0 failed in 50 s (about 53 per second) and saw grants (TG 20001, 20003, 20051 over time). Auto modulation selected C4FM.
- **Stack:** the decode task's 12 KB stack overflowed with P25 on (stack protection fault, reboot). P25 plus DMR needs about 12.6 KB; the task now has a 28 KB PSRAM stack and about 16 KB stays free.
- **Not yet measured:** CQPSK (simulcast) systems, voice decode (IMBE) while following a grant, and a scan that alternates DMR and P25 entries. 453.2375 MHz (an active clear P25 voice channel) is the next test.
- **Conclusion:** P25 fits inside the DMR receiver with room to spare. No scheduling by protocol is needed for the decoder itself; the protocol mask is still useful to avoid wasting CPU on idle protocols.

### Phase 1: one store for systems and names
- Replace the fixed arrays with a store in PSRAM, loaded from and saved to the SD card in pages, with sorted lookup. Target: thousands of systems and tens of thousands of aliases. Nothing large in internal RAM (the boot pool is nearly full).
- Alias key is system plus talkgroup. Lookup order: profile or user entry for that system, then RF-captured, then an entry marked global, then "Unknown".
- Import the existing P25 `profile.cfg` format without change, and keep exporting it. Raise the parser caps (control channels, aliases per system) and stream the file instead of holding it in a fixed buffer.
- Migrate the DMR discovery database (128 systems) into the same store.
- **File layout on the SD card (owner decision 2026-11-30):** one folder per system under `/orcsdr/systems/<id>/` with `system.cfg` (key=value, version 3, `protocol=p25|dmr|nxdn`), optional `sites.csv` and `talkgroups.csv`. The tablet scans that folder (a Reload button on the Systems page); it never decompresses a zip. A web database builder (separate project, prompt in WEB_DATABASE_BUILDER_PROMPT.md) writes a zip the user extracts at the SD root, or writes the folders directly from Chrome. Old `/orcsdr/p25/<id>/profile.cfg` files keep loading and are migrated.
- Tests: host tests for lookup, paging, import and export round trip; a test with thousands of entries; an on-device load and save timing.

**Sizing reference (owner note, 2026-11-30):** a typical consumer DMR handheld (for example the Baofeng DM-32UV) holds 4,000 channels and 50,000 contacts. The store should hold at least that many channels and contact (radio ID) names so a user can load a handheld-class codeplug, and more for DX use.

### Phase 2: P25 as a decoder in the DV receiver
- Add a P25 decoder to `dv_radio` fed from the 48 kS/s channel stream, with its own bit in the protocol mask. The P25 core is reused as is.
- Convert P25 grants, identities and encryption state into the existing DV event types, so LIVE, LAST HEARD and SYSTEMS show P25 with no special case.
- Voice: route IMBE audio through `dv_voice_service` (speech AGC, user gain) instead of the separate P25 voice task.
- The legacy P25 dashboard keeps working on the old path until Phase 5. Do not run both on the same stream at the same time.

### Phase 3: coexistence in the scanner
- One tuner, so coexistence means time sharing. A P25 system is a scan entry with its control channels. The scanner dwells on a control channel long enough to catch grants, follows a clear grant to the voice channel, then returns.
- DMR and NXDN entries in the same scan list keep their current behavior. The protocol mask is set per scan entry so only the needed decoders run.
- Wideband DISCOVER recognizes P25 control-channel signatures and adds them to the store.
- Encrypted calls: show algorithm and key ID, mute, and honor Skip Encrypted. No decryption.
- Test with both radios. Report decode, grant-follow and return rates, not just "works".

#### What the P25 board does well in scanning (borrow list, from `main.cpp` and `p25_actions.cpp`)
- **Survey with the shared scan engine.** The P25 survey runs the common `scan::Engine` in channel-list mode over the profile's control channels, 1500 ms per candidate, and records for each one the level and the count of good control messages (TSBK).
- **Choose by decoding, not by level.** Best candidate = most good TSBKs; the strongest signal is used only when nothing decoded. A strong carrier that does not decode is not preferred.
- **Remember the winner.** The best control channel is saved in the profile (`last_control_channel_hz`) and tried first next time, so re-acquisition is fast. (Check: the per-candidate TSBK count is read from the decoder's running total, so the decoder must be reset between candidates or the later ones look better. Verify when wiring.)
- **Hot retune.** Moves to a grant's voice channel and back with a hot retune, not a receiver restart.
- **Follow state machine with timeouts.** Control channel, then voice (grant seen within 1500 ms), then return. Never-acquired timeout 3000 ms, hang time 1800 ms after the last voice frame, Phase 2 probe 3000 ms.
- **Encrypted calls.** Mute, return to the control channel, and skip that talkgroup for 30 s, with the algorithm and key ID shown.
- **HOLD NEXT.** With nothing playing, HOLD binds to the next eligible talkgroup and shows its ID.
- **Compact survey display.** Candidate list with level and decode state, and previous and next channel buttons.

These timings are the starting values for the unified scanner; make them tunable in SETUP.

### Phase 4: dashboard parity and SETUP
- SYSTEMS: profile list (import, export, rename, delete, select) for all protocols, paged for large lists.
- LIVE and LAST HEARD: P25 talkgroup names, source IDs, encrypted state.
- Tap a talkgroup row to HOLD or release.
- Control-channel survey of a profile's candidates.
- RF Health tiles (effective rate, drops, DSP max time, IMBE frames and errors) as a SETUP or SIGNAL section.
- SETUP: P25 modulation (auto, C4FM, CQPSK) and the timing and carrier gains, with the current defaults.
- The P25 spectrum page is dropped; SIGNAL already covers it.
- Follow the rendering standard: retained widgets, diff painting, no flicker.

### Phase 5: phase out the P25 dashboard
- Entry criteria (all must hold): every feature above works in the DV dashboard on both Tab5s; the Phase 0 measurements stay within budget while scanning; the Lane County replay decodes the same NAC, WACN, system, RFSS, site and TSBK counts as before.
- Steps: hide the P25 entry point from Home, keep serial commands and profile files compatible for one release, then delete the P25 dashboard files. The decoder core, voice code and config parser stay (they are now shared).
- Update docs, the user guide, CHANGELOG and the serial route table.

## Audio

`p25_voice.cpp` multiplies each sample by 3/5 (about -4.4 dB) and hard-clips at plus or minus 10000 of 32767 (about -10 dBFS). There is no AGC. DMR playback has speech AGC and a user gain of 0.25 to 16 times. Result: P25 is quiet and loud peaks distort.
- Fix: P25 uses the DV voice path (AGC and gain), with only a safety clip near full scale.
- Verify: log peak and RMS of P25 and DMR PCM side by side on a clear call, before and after. This was not measured on the air yet (COM17 grants were encrypted when checked).

## Risks

- **CPU.** NXDN48 already costs more than one core at full rate (run at half rate). Adding P25 must be measured, and scheduling by protocol mask may be required.
- **Internal RAM.** Anything new that is large goes in PSRAM. Check ELF section sizes after every change.
- **Single tuner.** P25 control-channel following and a DMR scan cannot listen to two frequencies at once unless both fit one wideband capture. Time sharing costs latency; dwell times must be tunable.
- **Phase 2.** Phase 2 voice is not decoded. The dashboard must say so rather than imply it.
- **Licensing.** No GPL code. The IMBE path uses the ISC mbelib subset. Codec patent status should be reviewed by the owner before release.

## Not in scope

- D-STAR, YSF and other new decoders (a separate hand-off prompt exists).
- Decryption of any kind.
- Changing the DMR decoders.

## Open questions for the owner

1. Should a scan entry be able to mix protocols on one frequency (for example a site that carries both), or one protocol per entry?
2. Default dwell on a P25 control channel before the scanner moves on.
3. Where the per-system alias editor lives: only as SD files, or editable on the tablet and in the web interface.

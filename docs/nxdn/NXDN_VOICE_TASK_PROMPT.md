# Task prompt: make OrcSDR play NXDN voice

Paste everything below the line into a new session.

---

## Goal

Make OrcSDR **play clear NXDN voice audibly on the Tab5**, receive only. Done means: a known NXDN voice transmission, sent over a cable, comes
out of the tablet's speaker as intelligible speech, a person has listened to it and said so, and every claim in the docs is backed by a
measurement you can show. Today OrcSDR detects NXDN signalling and plays nothing.

Scope: NXDN48 and NXDN96, **half-rate (AMBE+2) voice only**. Out of scope: full-rate (EFR) voice, encrypted or scrambled calls (never attempt
to recover them), talkgroup/radio identities beyond what is verified, CAC and trunk following, any transmit feature in the firmware.

## Read first, then report what you found before writing code

- `docs/nxdn/RESEARCH_ASSESSMENT_2026-11-25.md` (gates A to E, real recordings, hashes, audit of the old voice branch)
- `docs/nxdn/DECODER_STATUS.md` (dated: it says NXDN is not on the Tab5; `apps/orcsdr-tab5/ui/dv_radio.cpp` now runs it)
- Branch `origin/agents/orcsdr-nxdn-voice-proof-20261124`: `docs/nxdn/VOICE_BACKEND_HANDOFF.md`, `components/orcsdr_nxdn_voice/`,
  `tools/nxdn_voice/`, `tests/nxdn_voice/`. When this was written it was 4 commits ahead of and 128 behind `origin/main`.
- `docs/digital-voice/NATIVE_VOICE_AUDIO_INTEGRATION.md` and `EFFICIENCY_ACCEPTANCE_2026-11-27.md` (how DMR voice reached the speaker)
- `components/orcsdr_nxdn/`, `components/orcsdr_vocoder/`, `components/mbelib/` (`COPYRIGHT`, `UPSTREAM.md`), `tests/digital_voice_live/`
- `tools/dmr_pluto/README.md` and `tools/dv_pluto/README.md` (cabled test kit). They are on branch
  `claude/dstar-ysf-pluto-sdr-kit-60f8e5`, not yet merged into `main` when this was written; check whether they have landed.

Verify every statement in this prompt against the code. Where it is wrong or stale, say so and follow the code.

## What was true when this was written (2026-12-03)

- Working: 48 kS/s IQ to NXDN48/96 4FSK dibits, frame sync, descrambling, LICH, CRC6-checked SACCH with the access number (RAN), raw 72-bit
  voice candidates. NXDN48 runs at half rate on the Tab5 because full rate exceeded one core.
- Missing: Golay correction, 49-bit AMBE+2 frames, FACCH1, any voice gate, any connection to the voice engine.
- Real recordings (private REA-Results repo, never commit them): NXDN48 voice 1.2 s, NXDN96 voice 0.8 s, NXDN96 control 1.0 s.
- The old branch claims, from a Python extractor and not from the production frontend: NXDN48 16 voice frames (0.32 s), NXDN96 32 frames
  (0.64 s, 3 Golay corrections), control recording 0. Nobody has recorded listening to them.
- Its FACCH1 voice-call parser (layout, CRC12, interleaver, puncturing, source/destination/cipher offsets) cites NXDN TS 1-A, **which the
  project does not hold**. Treat it as unverified. Its source ID 8814 is not independently confirmed.
- The two longer public recordings (11.8 s, 15.3 s) do not decode and their format is unproven.

## Ask the owner before the dependent work (one message, with your recommendation)

1. Can the owner obtain NXDN TS 1-A legitimately? If not: may voice be released on an unaudited call-type/cipher parser? This decides how
   "clear call" is proven. Without a proven clear indication, the default is **silence**.
2. May an external GPL decoder (for example DSD-neo or DSDcc) be run as a separate program, outside the repo, purely as a reference? No GPL
   source is to be read into, copied into or adapted for OrcSDR.
3. Can the owner record longer real NXDN voice (candidates seen locally: NXDN48 463.250 MHz RAN 1)? A second independent source is needed.
4. AMBE+2 patent and licence review is the owner's call before any release. Say so in the docs; do not claim it is settled.

## Phases and gates (do not start a phase until the previous gate passes)

**1. Reproduce (host).** Replay the three recordings through the current production frontend and the old branch's gate and vocoder. Port by
hand into the current tree; do not merge the old branch. Reformat its dense code into reviewable modules.
Gate: frame counts, Golay corrections and PCM hashes reported per recording; differences from the old claims explained.

**2. Voice frame extraction (host).** From the production frontend's frames: de-interleave, Golay, 49-bit frames, for both rates. Expose all
information dibits and validated SACCH fields in one coherent frame event.
Gate: compared frame by frame against an independent reference on every real recording; control, DMR, P25, noise and idle-channel inputs
produce **zero** voice frames; chunk sizes 1, 37 and 4096 give identical output; Release and ASan/UBSan pass.

**3. Voice gate and audio (host).** A pure module that releases audio only for a validated, clear, half-rate call: handles NXDN48 four-part
SACCH assembly and NXDN96 FACCH1 confirmation, resets on retune, mode change, epoch or gap, and stays silent on unknown, protected,
unsupported or mixed-stealing frames. Reuse the existing vocoder engine, call manager pattern, resampler and audio path. No second codec,
audio owner, tuner or dashboard.
Gate: unit tests for every silent case and every single-bit control-field error; a WAV from each real voice recording, sent to the owner to
listen to.

**4. A known signal long enough to hear.** The real clips are under 1.3 s. Build an NXDN voice encoder and modulator in `tools/` from our own
reading of the sources (the speech encoder stays outside the repo, as in the existing kit). An encoder written by the same hand as the decoder
proves only self-consistency, so also decode its output with the independent reference.
Gate: a 6 s speech clip round-trips through the production chain with frame counts and bit errors reported, at carrier offsets, noise, clock
drift and burst loss.

**5. Tab5 (only after the owner approves flashing).** Wire the gate into the Digital Voice receive chain through a narrow hook. Measure CPU
first: no DSP stage over 100 % of a core, target 40 % or less per stage; report per-block time, queue drops, heap and PSRAM before and after.
Do not add large internal-RAM statics (the boot pool is nearly full). Show state and counters on existing Digital Voice pages without changing
their layout or behaviour unless the owner agrees; no flicker.
Gate: DMR and P25 voice and the existing scan behave as before; replayed and cabled NXDN calls play; no drops or underruns over a 30 minute run.

**6. Cabled and real-air proof.** Cable test with the Pluto kit, then real air only with the owner's own receive setup.
Gate: frames decoded versus frames sent, error counts, and the owner's statement that the speech is intelligible. Only then may the docs say
OrcSDR plays NXDN voice, and for which rates.

## Hard rules

- Never transmit from the Pluto unless the owner asked for that specific transmission. Before every one, ask what is physically between TX1 and
  the receiver and use only confirmed values. Cable and attenuators only, never an antenna; keep them connected for the whole run. For clips
  over 1.7 s use `pluto_tx.py --chip-fir` (about 6.9 s maximum). Never engage the FPGA's transmit interpolator.
- COM17 (M5Stack Tab5, development unit) is the only test device. Never open or flash COM39 (Tab5 baseline unit). Never auto-detect ports.
  No flashing, reboot or device tests without a yes. Keep the bias tee off.
- No GPL code in the repo. Preserve existing mbelib attribution.
- Captures, dibits, decoded speech and heard identities never go into git, CI artifacts or public text.
- Do not grow `main.cpp`; new work goes in its own modules.
- Never invent a protocol field, CRC, identity or talkgroup name. Unknown stays unknown. A destination of 0 is not a talkgroup.
- Every change gets a `CHANGELOG.md` entry. Work on a new branch from `origin/main`. Commit, push or open a PR only when the owner says so.
- Label every result: synthetic, replayed real recording, cabled, or live air. Report failures and what you could not verify.

## Final report

What plays and what does not, per rate; the evidence for each gate with exact numbers and commands; CPU and memory before and after; open
questions for the owner; and anything in this prompt that turned out to be wrong.

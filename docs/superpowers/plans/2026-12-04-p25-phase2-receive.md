# P25 Phase II Receive Implementation Plan

> **For agentic workers:** Use subagent-driven development or executing-plans. Check off only gates with captured evidence.

**Goal:** On the Tab5, receive confirmed-clear P25 Phase II downlink speech from the conducted Pluto test bench without regressing Phase I.

**Architecture:** Preserve the existing Phase I control and IMBE path. Split the Phase II path into streaming burst alignment, slot-aware payload decoding, and clear-call-gated playout in the shared Digital Voice service. A frame that lacks confirmed alignment, system/slot identity, or clear-call evidence must never reach the speaker.

**Baseline:** OrcSDR main 43bc067caec1b2899c534eab92565fcb164a48cf (PR #278). PR #279's AMBE+2 parameter-level synthesis and conducted harness are reference integration points, not evidence that Phase II works.

## Work boundaries

- [ ] Framing lane: implement a bounded, hardware-independent framer for already sliced dibits. Establish polarity, cadence, ISCH, burst index, and slot provenance; test both slots and loss/relock. Never infer verified identity from a lone sync hit.
- [ ] Fixture lane: independently source or produce synthetic, known-clear two-slot downlink vectors; pin and verify the external oracle, input hashes and expected results. Do not transplant external implementation code or publish private captures.
- [ ] Payload lane: add the TDMA over-the-air descrambler, integrity-aware payload handling, and bounded clear AMBE+2 parameter output. This descrambler is not encryption handling. No keys, decryption, or encrypted/unknown playout.
- [ ] Integration: connect the existing diagnostic acquisition path first, retain distinct Phase I and Phase II counters, and preserve control return and timeout. Only then enable selected clear-slot following. Invalidate state on retune, dropped alignment, session changes, and late/truncated bursts.
- [ ] Audio: independently compare the extracted parameters before forwarding to an authorized AMBE+2 synthesizer; fence queued samples on call end or loss of clear evidence.
- [ ] Acceptance: host tests (optimized and sanitizers), default native ESP-IDF Tab5 firmware, app-size budget, and cabled Pluto-to-Tab5 run with a verified waveform, compatible receiver, attenuation and no antenna. One operator owns hardware. Verify wrong-slot/encrypted mute and Phase I regression. A human listening to speech and a successful build are distinct evidence gates.

## First-release boundary

No changes to release or production branches, no off-cable transmission, and no change to the firmware's advertised Phase II voice capability before acceptance. The unmodified Phase I Pluto fixture is a regression control, not a Phase II test.

## Verified checkpoint, 2026-12-04

- The independent Phase II fixture and OrcSDR offline dibit replay recovered
  216 parameter words from each of the two original bench clips, with four
  exact FACCH call events and no corrections. Private WAV and IQ are not in
  this branch. The negative replay corrupts one clear-call start at a time
  and verifies the unaffected slot can still produce its expected words.
- The diagnostic framer distinguishes physical slot parity from logical
  channel, corroborates alignment before publishing provenance, and clears it
  on erasure or lost cadence. A traced grant must match the aligned logical
  channel, rather than the old first-burst counter.
- The half-rate VCH and strict FACCH decoders independently pass host tests.
  Those primitives and the offline replay do not by themselves provide a
  production call gate, normal trunk following or Tab5 speaker audio.
- The conducted kit starts at the traffic channel. A bounded authenticated
  bench-only acquisition entry, or an independently verified control-to-traffic
  fixture, is required before using it to validate the Tab5 firmware path.

### Standalone prerequisites for the next integration checkpoint

- Clear-call gate: verified PTT binding, full voice-cycle clear ESS, gap/epoch
  invalidation, and matching call end. The gate releases only the historical
  verified cycle, never a promise to accept future voice. The independently
  generated positive case uses integrity-checked SACCH MAC_ACTIVE in 10/11;
  the initial Pluto fixture's DATCH filler is not the strict production case.
- Audio adapter: verified against PR #279 head 14a5b83beece3929194f476aec6c7948013d0be5
  in the host build. Not wired or compiled into main. Keep conducted playback
  speaker-only; the standard digital voice PCM tap also feeds web/recording.
- Bench lease: host-tested frequency and slot binding, timeout, driver-confirmed
  tuning and stop/reset. Not routed through serial or enabled in firmware.

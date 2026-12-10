# P25 Phase II receive: engineering checkpoint

Last updated 2026-12-07. Branch `claude/p25-phase2-rx`. Receive only: no transmit, no keys, no decryption.

**Full Phase II support is not claimed.** Live audio is a build option, off by default
(`-D ORCSDR_P25P2_LIVE_AUDIO=ON`), and the open gates below still apply.

## Commits

| SHA | Content |
|---|---|
| `11fcddab` | Starting point on `main` |
| `6d5029d1` | H-DQPSK demodulator and slot framer |
| `9f6ff84c` | Message layer (scrambler, ISCH sync, Reed-Solomon, CRC, MAC) and the call gate |
| `91ef3fbb` | Hardening of demodulator, framer and gate; tests; replay tool |
| `76313d36` | Digital Voice grant following and voice path |

Code: `apps/orcsdr-tab5/ui/p25p2_*.hpp`, `dv_p25p2.{hpp,cpp}`, `dv_p25_follow.hpp`.
Reference used: the clean-room implementation note from the REA comparison (revision `90755cb`).
No GPL source or tables, and nothing from the `codex/p25-phase2-receive` branch is in this code.

## Superframe position and logical slot

The standard way to learn a slot's position is the I-ISCH word. We have no I-ISCH generator whose
source is documented well enough to ship, so none is implemented.

Used instead: descramble a scrambled ACCH burst at each of the 12 possible positions and accept a
position only when Reed-Solomon and the CRC pass, twice. The owner approved this method for live
audio on 2026-12-07. S-ISCH cadence alone is never treated as a position.

Cross-check on the recordings: against the I-ISCH decoder on `codex/p25-phase2-receive` (compiled in
a scratch folder only), the two methods agreed on 872 of 872 positions.

### I-ISCH words learned from our own recordings (2026-12-07)

`tools/p25p2_iisch_table.txt` holds 24 words, each with the one position it was heard at, learned from
the 8 development files and committed (`7eb186d2`) before the held-out recording was made. No outside
table or generator was used. The closest pair is 16 bits apart.

| Data | I-ISCH slots | Agree with the checksum position | Disagree | Not recognised | Sync slots wrongly decoded |
|---|---|---|---|---|---|
| Development (8 files) | 872 | 872 | 0 | 0 | 0 of 880 |
| Held out (12 files, new traffic) | 531 | 499 | 0 | 32 | 0 of 529 |

The 32 unrecognised words are 12 to 18 bits from every table word, as noise would be; labelled slots
include some just before or after a transmission. A table learned from the held-out files alone holds
the same 24 words. Limit: one radio system, and the channel type and access fields never changed, so
another system may send words this table does not know. The firmware does not use the table.

## Test evidence

Host tests, all passing (re-run with the serial counter line added):

```
wsl bash ./tools/test-p25-core.sh                  # core, Phase II message, demodulator, voice
cmake/ctest in tests/digital_voice_dashboard_preview   # 5 of 5
cmake/ctest in tests/digital_voice_live                # 24 of 24, with sanitizers
```

Synthetic demodulator signal (dibit errors / dibits compared; SNR in the 48 kS/s stream): no errors
for carrier offset within 900 Hz, any start phase, clock error within 60 ppm, inverted spectrum, weak
level, 8 dB level swing, SNR of 6 dB or more, and an echo up to 0.6 at 0.30 symbol. SNR 2 dB:
122/5940. 0 dB: 507/5760. -2 dB: 770/3960. -4 dB: no lock. Echo 0.6 at 0.50 symbol: 66/3960.
60 s of noise: no false sync.

Recorded IQ (8 channel files, 48 kS/s complex float32, kept outside git): 1752 of 1752 slots with a
readable burst type, 1081 of 1081 control messages passing, 2298 of 2424 voice frames released (the
rest withheld until the call was confirmed clear), none rejected. All 8 files were also used while
developing. A held-out set was recorded afterwards (below).

```
bash ./tools/p25p2-replay.sh 9254A 00A 006,00B -o <outside the repo> <channels/*.f32>
```

| File | SHA-256 |
|---|---|
| `p2_769693750_210512_00.0s` | `0ed3c5c3f7373f9959c1ac958139192aeb641ab8f83c4f46cf81177234a24ed0` |
| `p2_769918750_210512_13.9s` | `9b1cffcf80f67fdaca32047e4a309916e0f69b86f326a82d61a6e8ede4d141ac` |
| `p2_770431250_205928_06.8s` | `a192642030e503ea8e14b3ccd0ae6eb3b69eb7b9234b716d380e5e04ddcd6c22` |
| `p2_770431250_210512_13.9s` | `eb24e434eeda68451fd82c10d485221db03b8aa24c33e104f3a0f86da3850a20` |
| `p2_770706250_205748_17.7s` | `eebc984c75feb8f7f056884884f53a61e1dc96ceeb55c47c65350b21c5ca29ce` |
| `p2_774293750_210103_01.3s` | `f472c137c0fe0877936d4883b1e2ec2e1e76f1d91c811b27b8ce414e03fc23d0` |
| `p2_774793750_210103_05.3s` | `b9cdddb901a8702f1691a20c20b68cc9267d10562e213d2398517ea73f4cc89b` |
| `p2_774793750_210103_16.1s` | `f7f75c06cb5e920024c8dca0a3bbd5e925163033a19205ed5b6b318a91f04ac9` |

The decoded audio is third-party public-safety traffic: never commit, share or transcribe it.

## Weak signals (2026-12-07/08)

`tools/p25p2_degrade.py` adds seeded noise to a channel file (SNR is signal over noise in 12.5 kHz) and
`tools/p25p2-bench.sh` replays each level. Five changes were chosen on the development files: more
weight on the newest symbol in the phase reference, a soft second try for the burst type, up to 8 bit
errors for a sync word that falls where the grid expects one, erasures for the encryption sync, and
finer erasure steps for control messages.

Voice frames released, before and after:

| SNR | Development, before | after | Held out, before | after |
|---|---|---|---|---|
| 3 dB | 0 | 106 | 48 | 100 |
| 4 dB | 832 | 1766 | 440 | 866 |
| 5 dB | 1930 | 2246 | 980 | 1078 |
| 6 dB | 2238 | | 1016 | 1078 |
| clean / 20 dB | 2298 | | 1078 | 1078 |

On the development files at 3 to 5 dB, no released voice burst differed in position or type from the
clean decode. 200,000 random encryption-sync words produced none that read as clear. This is added
white noise on strong recordings; it is not fading, multipath or a weak signal off the air.

## Comparison with OP25 (2026-12-08)

OP25 (boatbod, `a43e6cd8`, 2026-11-30) was built in a container and run as a black box with its
trunking application and example-config settings on the held-out wideband captures. Its source was not
read for this. Six Phase II calls, one system, recorded with the PC dongle.

- Both decoders got the same file, shifted by -1000 Hz (the dongle reads high and OP25 does best there).
- Noise was added only inside the voice channels, so both followed the same control channel.
- OP25 varies from run to run; its best of three counts. OrcSDR gives the same result every time.
- OrcSDR used the PC channelizer, not the Tab5's.
- The count is 20 ms voice frames handed to audio. It is not a measure of how the speech sounds. The
  voice decoder rejected none of OrcSDR's frames.

| SNR | OrcSDR, noise draw A | OP25 | OP25, draw A again | OrcSDR, noise draw B | OP25 |
|---|---|---|---|---|---|
| clean | 516 | 534 | | | |
| 8 dB | 516 | 522 | | | |
| 6 dB | 516 | 442 | 440 | 516 | 428 |
| 5 dB | 498 | 342 | 348 | 498 | 394 |
| 4 dB | 362 | 180 | 190 | 294 | 48 |

At 6 dB and below OrcSDR released more voice in total in every run. Single calls can go the other way
(for example 34 against 42 at 4 dB, 80 against 82 at 5 dB).

**On a clean signal OP25 is ahead by 18 frames (0.36 s), and by 6 at 8 dB.** The clean difference is
one call that was already in progress when the capture began. The trace shows its first voice group
(18 frames) withheld: no call start was seen, so nothing had yet proved the call unencrypted. The
behaviour note says an encryption sync applies to the following group and earlier speech must never be
released on the strength of it. That rule is kept. Changing it is an owner decision.

SDRTrunk has not been compared.

## Firmware

Same options for all three builds (ESP-IDF 5.5.4, embedded C6 firmware and map catalog included).

| Build | Image size | Free in the 6400 KiB app partition |
|---|---|---|
| `main` `11fcddab` | `0x609d00` | `0x36300` (217 KiB) |
| `76313d36`, live audio off | `0x60d4a0` | `0x32b60` (203 KiB) |
| `76313d36`, live audio on | `0x60d4a0` | `0x32b60` (203 KiB) |
| with the serial counter line, live audio on | `0x60d5b0` | `0x32a50` (202 KiB) |

Flash growth to `76313d36` is 14,240 bytes (13.9 KiB). Static internal RAM with live audio on is 312 bytes lower than
on `main` (375,844 against 376,156). Phase II state is allocated in PSRAM.

## Device

The live-audio build was flashed to the second Tab5 (COM39) on 2026-12-07 with the owner's approval.
It boots without a crash, the C6 comes up and the dongle streams. Sound on that unit was switched off;
it was turned on with `RTL_SOUND ON` for the test.

On air, Digital Voice scanning 770.20625 MHz (typed in over serial; control channel decode 1250 of
1250 blocks in the first minute). Totals after a 15 minute listen:

```
calls=47 ret_encrypted=30 ret_hang=12 ret_no_voice=4
follows=13 slots=1243 checked=166 voice_bursts=427 released=1246 withheld=83 dropped=0 no_memory=0
audio: frames=1240 speech=1240 errors=0 underruns=0 overruns=0 clipped=0
```

About 25 s of Phase II speech was played, and the owner reported voice from the Tab5. Calls flagged
encrypted were left without audio.

The P25 stage (control channel and voice together) averaged at most 1.77 us per 48 kS/s sample, about
9% of one core. This is an average over mostly control-channel time, not a worst case, and it leaves
out the vocoder. Lowest free internal RAM seen: 38,643 bytes.

## Live audio on by default (2026-12-08)

`ORCSDR_P25P2_LIVE_AUDIO` is now ON by default and the two Digital Voice labels say so. Done on the
owner's instruction to complete Phase II; nothing is merged.

The end of each call is no longer cut. A normal END_PTT, IDLE or HANGTIME used to move the permission
stamp, which dropped about 0.25 to 0.3 s of confirmed-clear speech still queued. It now plays out.
Encryption, another talkgroup, lost or stale timing, retune and disarm still drop queued speech. The
behaviour note says to "flush pending speech" on END_PTT, marked there as an inferred default; this
reads its hard rule (nothing from a forbidden interval is heard) as the requirement.

The I-ISCH words were tried as a way to find the position sooner: no extra voice frame at 4, 5, 6 or
20 dB, so they are not used. What is withheld at the start of a call is the wait for proof that the
call is clear.

On COM39 with the weak-signal changes (`3e8c5d85`, 10 minutes at night, 770.20625): control channel
2026 of 2026 blocks, 21 calls of which 19 encrypted and silent, one clear Phase II call followed
(52 frames played, 0 errors, 0 underruns), lowest free internal RAM 38,039 bytes, no reset.

## Processor load (2026-12-08)

`RTL_DV P25` prints `RTL_DV_P25P2_LOAD`. COM39, `398ad88b`, 40 minutes on air before dawn on
770.20625: 26 TDMA grants followed, 5268 voice frames (105 s of speech) played.

| Stage | Average | Slowest single piece |
|---|---|---|
| Phase II decode (48 kS/s) | 2.23 us per sample, about 11% of one core | 5.9 ms for a 512-sample chunk (10.7 ms of signal), 55% |
| Voice synthesis | 7.0 ms per 20 ms frame, about 35% of one core | 25.8 ms for one frame, longer than the frame |

Times are wall time, so interruption by other tasks is included. No voice frame was dropped, no
sample ring overflowed, no audio error, no reset; lowest free internal RAM 32,347 bytes. Both stages
are inside the 40% per stage target on average. The one slow synthesis frame is covered by the 250 ms
playout buffer.

That run counted 24 audio underruns. The audio engine counted the silence after each finished call as
a gap, because nothing told it the call was over. It is now told when the talkspurt ends. With that
change (`b9fadbad`, 30 minutes, a quieter hour): 4 TDMA grants followed, 266 voice frames played, 0
underruns, 0 errors, lowest free internal RAM 38,055 bytes. Four calls is a small sample.

## Automated listening run (2026-12-08)

COM39, `b9fadbad`, about 4.5 hours. Speaker-path audio was recorded in fixed 12 s windows (60 full,
1 partial) and measured. **Nobody has listened to it**, and windows do not show that a call was heard
start to finish. Recordings stay local and are not in the repository.

- 306 TDMA grants followed, 44,194 voice frames released (about 884 s). 0 decode errors, drops, IQ
  gaps or overruns; 1 audio underrun in each of the two sessions.
- Load about 11% of a core for decode and 34% for synthesis. The longest decode chunk took 39.7 ms for
  10.7 ms of signal; no error was counted from it.
- No clipped samples, holes or repeated frames.
- Level is high: median -14 dBFS against -30 dBFS in eight PC reference decodes (different calls and
  gain). 73 of 78 flagged clicks are loud peaks flattened at the output limiter, which may sound harsh.
- 23 places go from loud (above 0.2 of full scale) straight to silence, which may sound like a tick.
- About 11:34 to 11:52 no call produced voice while following continued, mostly encrypted calls. Voice
  returned after a restart. Probably quiet traffic; a receive stall is not ruled out.
- One reset before the main run is unexplained; no panic text was captured.

## Known limits

- While unpositioned, each control slot can cost up to 12 Reed-Solomon decodes. This is inside the
  decode figures above but has not been measured on its own.
- The Phase II counters are on serial only (`RTL_DV P25`), not on any screen.
- Digital Voice was left for Home once during an earlier ten minute run. The cause is not known; a
  touch on the screen is the likely one.
- Only Digital Voice follows TDMA grants. The older P25 dashboard still refuses them.


Digital Voice now has the tower side of the trunked bands (769-775, 851-869, 935-940 MHz); they are not
picked by default. Both band pickers were checked by screenshot on COM39. A Discover run over the new
bands has not been done.

## Open gates

1. Longer listening: several calls heard start to finish, with speech quality judged by ear.
2. Processor load in a busier hour, and with a weak signal that keeps losing position.
3. Comparison with a second decoder (SDRTrunk), and a comparison on signals that are weak off the air.
4. Whether to use the learned I-ISCH words in the firmware to find the position sooner.
5. Owner review of live audio being on by default before any merge.

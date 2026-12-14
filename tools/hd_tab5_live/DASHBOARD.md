# HD Radio in the OrcSDR FM dashboard

This is an experimental Tab5 receiver for the local RTL-SDR Blog V4L profile.
It uses the FM dashboard header, orientation and shared speaker. The main
program is selected automatically once FM tuning settles. Open HD Radio for
program information, select HD2 for the additional service, or choose Analog FM
to stop HD reception. No saved recording, PC playback or FPGA is involved.

The header distinguishes analog FM, acquisition, buffering and live HD audio.
A mono FM monitor covers HD1 acquisition after the tuner changes rate. There
can still be a short interruption at the rate change. Service changes use the
same tuner and drain queued audio before the new program is heard.

## Build and operation

In a configured native ESP-IDF Tab5 build, set ORC_HD_CODEC to an external
component directory named faad providing NeAACDecInitHDC. Standard builds
leave this unset. The private HDC codec, firmware images and RF samples are
excluded. Do not publish a combined build without resolving redistribution
rights. See [receiver sources](../../docs/HD_RADIO_SOURCES.md).

Authenticated commands while FM is open are RTL_FM HD STATUS, RTL_FM HD 1,
RTL_FM HD 2 and RTL_FM HD STOP (or FM). Status includes the current service,
live speaker state, accepted frames, underruns and decoded station and text.
In the updated status, `requested` is the desired HD service and
`speaker_hd` is the program at the front of the speaker queue. Zero means
no live digital output. During a change, `requested=2 speaker_hd=1` means
HD1 samples are still draining. Each block contains one service only.
Use authenticated `RTL_FM HD SERVICES` for per-program rows and a final
bit mask (bit zero means HD1). SIS and SIG identify advertised services.
The packets flag indicates that the latest accepted P1 multiplex included
a packet table for this service. Type -1 means unavailable. The label is
broadcast text. These fields cannot confirm that the speaker is playing a
program. The HD page adds keys for extra programs when their packet tables are
present. Authenticated `RTL_FM HD 3` through `RTL_FM HD 8` select those
programs using the same receiver action as touch. A missing table returns
`RTL_FM_HD unavailable`. The highlighted number is the request. Check
`speaker_hd` for playback. `RTL_FM HD 4` selects HD4 and `RTL_FM HD FM`
selects analog FM. Only the supported P1 audio format is handled.

The rolling PCM ring holds at most 14 stereo blocks of 16,384 frames at 48 kHz.
The receiver retains its allocated workspaces for reuse until reboot.

## Automatic acquisition check

Start on the muted FM page at the desired frequency with automatic HD enabled.
Run `python tools/hd_tab5_live/soak.py --port COM17 --pairing-key <private-key-path> --seconds 300 --log <new-local-log>`.
The default test waits up to ten seconds for a receiver start after enabling
sound at zero volume. It records the first observed live service time in
`TEST_ACQUIRED` and selects HD2 halfway through. Use `--navigation` for
tab and button checks. The optional `--manual` mode permits an explicit HD1
request and cannot establish automatic acquisition. Logs from earlier runs
without the mode marker also cannot establish automatic acquisition.
Run `python tools/hd_tab5_live/check_soak.py` to check the harness without hardware.

## Startup timing

For each decoder open, the first three `HD_DECODE` records separate total
frame time, elapsed time inside codec calls and estimated time scheduled
inside those calls. The latter uses interrupted task samples at the local
tick rate and can include interrupt time. An unavailable hook suppresses
the records. Handle and first PCM location codes are 0 unknown, 1 internal
and 2 external. The before/after heap totals include other tasks. They do
not identify all the decoder's internal allocations. Compare equal services
and frame sizes across cold start and reacquisition.

## Bench checkpoint

On 2026-12-12, the integrated application on COM17 tuned KRVM 91.9 MHz,
automatically acquired HD1, then switched to HD2 without restarting the tuner.
The 97-second command sequence ended with 62 accepted transmission frames,
HD2 live and zero reported speaker underruns. The broadcast supplied title
and artist information. The antenna is unknown. Earlier trials had underruns
and rejected varying packet layouts. A zero counter does not guarantee clean
sound or a gapless switch. The final hardware test preceded a host compatibility
update to the program-text parser interface.

Live testing covers HD1 and HD2 on one station. The limited P1 path can
assemble song art and a selected service logo. The display prefers song art.
`art_bytes` reports assembled song bytes and `station_logo=1` marks a published
fallback logo. `art_render` reports the result for the current revision.
`none` means no published image, `pending` means the HD view has yet to
report a draw, `drawn` means M5GFX returned success and `failed` means
the decoder returned failure. Physical display verification is separate. KRVM advertised no image port
in the tested guide. Live artwork and additional service profiles remain unverified.

Use `soak.py --observe` with the usual port, pairing key, duration and new log
path to sample the current receiver without changing playback. The live sample
count is diagnostic only. A failed acquisition reports the timing estimate at
the cutoff in `HD_NO_LOCK`. It describes one window, not the whole attempt.

## Live synchronization diagnostics

`HD_LEVEL` reports sampled input RMS per unsigned 8-bit component after
subtracting 128, counts at either rail, and V4L gain in tenths of a dB.
In automatic mode a new frequency starts at 125. The next attempt on
that frequency can step down for clipping or up for very low levels.
Manual mode uses the tuner setting read before the HD session.

`HD_SYNC` counts the first 37 windows by rejection reason. The live
build skips the old timing threshold but still requires enough history.
`HD_REF` reports the winning bin, phase, and lower and upper reference
scores before lock. A dominant side must reach 0.46 with combined support
of at least 0.22 and exceed its partner by more than 0.20. Its ranking
score includes a 0.06 penalty. Block parity, consecutive block number,
epoch and carrier agreement remain required. Verify transport, live PCM
and speaker status separately. A valid reference alone proves none of these.

## Focused checks

Run python3 tests/fm_render_probe.py from the repository root. Build
tests/fm_deadline_tests.cpp with C++17 and -Iapps/orcsdr-tab5/dsp.
In tools/hd_tab5_live, build check_units.cpp and check_text.cpp with C++17.
Invoke python3 check_units.py BINARY PRIVATE_PAIR_DIRECTORY and the corresponding
check_text.py command with the private paired frames. The latest host run
checked 630 audio units and 32 messages including 10 split messages.

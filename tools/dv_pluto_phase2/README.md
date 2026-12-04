# OrcSDR P25 Phase II conducted test kit

This is **not** the Phase I C4FM/IMBE harness. It constructs an outbound
two-logical-channel H-DQPSK lab waveform. Each logical channel is given
different known speech and synthetic source/group IDs. This is a traffic
waveform, not a control channel or a full trunked-system simulator.

## Build the fixture offline

1. Use the original 8 kHz mono WAVs from the digital-voice bench and their
   already generated external `.ambe49` files. If the external encodes are
   missing, rerun the separately maintained speech encoder. The kit verifies
   filename correspondence, PCM frame counts, input hashes, and the selected
   word stream. It does not itself re-encode the WAV.
2. Run `pack.py prepare --wav SLOT0.wav SLOT1.wav --params SLOT0.ambe49 SLOT1.ambe49 --frames 216 --out PRIVATE/input`.
   The 216-word selection is the first 4.32 seconds of each original clip,
   without creating substitute audio. Pick two clips so a slot swap is audible.
3. Check out [GopherTrunk](https://github.com/MattCheramie/GopherTrunk) separately,
   pinned to `bd43e0545023f5805bf4f2ec58224fbad873f0b0` (Apache-2.0). Copy
   `generate_speech_external.go` to `cmd/orc-speech-fixture/main.go` in that
   external checkout so it can access its internal protocol packages.
   Run `go run ./cmd/orc-speech-fixture PRIVATE/input/slot0.49 PRIVATE/input/slot1.49 PRIVATE/waveform`.
   Use absolute paths if running from the external checkout. No GopherTrunk
   code, encoder implementation, or speech is bundled in OrcSDR.
4. From OrcSDR root build the independent replay:
   ```sh
   g++ -O2 -std=c++17 -Wall -Wextra -Werror -pedantic -Iapps/orcsdr-tab5/ui \
     tools/dv_pluto_phase2/replay.cpp apps/orcsdr-tab5/ui/p25_phase2_framing.cpp \
     apps/orcsdr-tab5/ui/p25_phase2_vch.cpp -o /tmp/p25p2-replay
   python3 tools/dv_pluto_phase2/verify.py /tmp/p25p2-replay PRIVATE/waveform
   ```
   Require exact parameter order and independent PTT/END events for both
   channels, zero corrections on the clean bit fixture, and no alignment loss.
   This gate starts from dibits, not from live receiver IQ, and generates no PCM.
5. Run `pack.py pack --fixture PRIVATE/waveform --prepared PRIVATE/input --out PRIVATE/p25p2-two-slot.npz`.
   Packaging requires the generated manifest's words to match both selected
   clips exactly. It checks 48 kS/s IQ length and fingerprints the waveform.

## Rehearse before connecting hardware

Use the existing conducted Pluto runner that provides chip-FIR and cyclic
buffer bounds, e.g. OrcSDR PR #279 at
`fe5774e1915b0d88850aa5f3435ea17735569778`, in its own checkout.
Its `pluto_tx.py PRIVATE/p25p2-two-slot.npz --dry-run --chip-fir` plan
must fit the clone's buffer without truncation. The 216-frame default uses 18
TDMA superframes including idle, start/end, and voice; at 600 kS/s the
0.5-second default gap should fit the clone's 16 MiB cyclic limit.
Do not silently shorten the sample or bypass the size guard.

Only a single operator should own the Pluto and Tab5. Use a conducted
attenuated chain with no transmit antenna and positively verify the bench
is free before starting. A dry run neither contacts the radio nor establishes
physical wiring, power, receiver continuity or audio intelligibility.
Confirm that the receiver is running a compatible Phase II diagnostics build:
the standard Phase I follower deliberately skips TDMA grants.
No private WAV, voice vectors, RF capture, IQ or logs belong in Git.

## Confirmed-clear playback (bench builds only)

The optional Tab5 build setting `-D ORCSDR_P25_PHASE2_BENCH_HZ=915000000`
sets one exact local USB receiver centre; the default, zero, does not compile
the speaker path or command. Tune the existing P25 receiver to that exact
centre before starting (authenticated `RTL_TUNE P25 915000000` for this
example). The bench command will neither tune nor transmit. With the
conducted setup confirmed, use authenticated serial
`RTL_P25_PHASE2_BENCH START 0 30` (or slot 1), `STATUS`, and `STOP`.
Start requires a running local receiver with no follower, trace, recording or
survey. The bounded run fixes the lab identity, source and talkgroup from this
fixture. A retune, ownership loss, IQ drop or expiry ends the run. Local user
mute still applies. The path is speaker-only; no PCM is posted to the web or
added to a recording.

The test fixture has a verified empty SACCH MAC_ACTIVE in positions 10 and
11. Voice is buffered until the matching MAC_PTT and complete, exact
Reed–Solomon-checked clear ESS qualify the five historical bursts. A later
voice cycle is not automatically qualified. When the gate closes, pending
playback is dropped. With a closely following MAC_END, the last queued frames
may intentionally be dropped on the device. This does not enable normal
Phase II trunk following or advertise a production decoder.

The host `p25_phase2_playback_replay` target in `tests/digital_voice_live`
accepts `dibits PRIVATE/lab.dibits SLOT` or `cs16 PRIVATE/lab.cs16 SLOT`.
Both checked inputs emit one packed AMBE49 word per line; pass an extra
private output filename to keep the 8 kHz PCM locally. Compare these words
against the independently generated `expected.json` for each logical channel.
Offline replay is not a Tab5 speaker test.

`python3 tools/dv_pluto_phase2/verify_playback.py PLAYBACK_REPLAY PRIVATE/waveform`
runs both inputs and both logical channels, checks exact AMBE49 and non-silent
PCM, and corrupts each slot's PTT in turn to require that slot to emit no PCM
while the other retains its exact results. PCM from this verification is
temporary and is not published.

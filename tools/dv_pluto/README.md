# NXDN known-clear speech bench (host-only)
Receive-side experimental qualification for NXDN48 / NXDN96 EHR. The generator has no hardware access. It is not a radio firmware transmitter, general call generator, or encrypted-call tool. Use only owner-created known-clear speech; keep all generated voice files, captures, identifiers and logs private and outside Git.

The existing separate external encoder produces one nine-byte AMBE+2 wire word per line (`*.dmr.frames`) and an independent 49-bit parameter reference (`*.ambe49`). The encoder's GPL source and wrappers stay outside OrcSDR. The generator implements a narrow lab pattern with fixed synthetic identities, duplicate FACCH1 VCALLs, SACCH fragments, and pulse shaping. It is not yet a full normative conformance vector.

## Host build and replay
From the repo root, with Python 3 and NumPy plus a C/C++ compiler and CMake:
```sh
cmake -S tests/digital_voice_live -B /var/tmp/orc-nxdn-lab -DCMAKE_BUILD_TYPE=Release
cmake --build /var/tmp/orc-nxdn-lab -j6
ctest --test-dir /var/tmp/orc-nxdn-lab --output-on-failure
# Use a private output directory, never the repository.
python tools/dv_pluto/nxdn_gen.py 48 /private/original.dmr.frames /private/nxdn48.npz
python tools/dv_pluto/nxdn_gen.py 96 /private/original.dmr.frames /private/nxdn96.npz
/var/tmp/orc-nxdn-lab/nxdn_lab_replay 48 /private/nxdn48.cs16 /private/48.bits /private/48.pcm 4096 compact
/var/tmp/orc-nxdn-lab/nxdn_lab_replay 96 /private/nxdn96.cs16 /private/96.bits /private/96.pcm 4096 compact
# Host-only existing audio engine integration contract (no IQ in this test):
/var/tmp/orc-nxdn-lab/nxdn_playout_tests /private/original.dmr.frames /private/48-playout.pcm /private/96-playout.pcm
```
Replay the same IQ with chunks 1, 37 and 4096; compare parameter and 8 kHz PCM output byte-for-byte. Compare 49-bit lines against the independently encoded source, not only correction counters. The playout test produces 48 kHz mono signed 16-bit LE; the IQ replay produces 8 kHz mono signed 16-bit LE. The playout test only models bounded synthesis and a simulated 5 ms pump clock. It does not attach to the live queue or measure device timing.

## Device serial log
`serial_watch.py` keeps every line a Tab5 prints during a run and sends only status queries; `python -m unittest test_serial_watch` (run in this folder) tests it without a device. Procedure: [STREAM_STOP_REPRODUCTION.md](../../docs/nxdn/STREAM_STOP_REPRODUCTION.md).

## Pluto
Use the existing DMR/DV conducted test kit at commit ba8553bb (separate development worktree). Its chip-FIR dry-run mode accepts these NPZs without contacting hardware. For the 304-word rev3 lab waveforms, a 0.15 s repeat gap gives 16,476,000 bytes for NXDN48 and 16,278,000 bytes for NXDN96, both under 16 MiB. These dry-run buffers were verified on 2026-12-03. Attenuation was a hypothetical 30 dB physical pad and 60 dB programmed, not a physical power measurement. No real TX has occurred in this NXDN worktree.

Actual transmission remains separately authorized and requires full confirmed conducted wiring, no antennas, terminated unused TX output, receiver bias tee disabled, and the existing bounded safe-mute harness. No transmit feature in Tab5 firmware. No device flash until the voice/conformance and device-integration gates have passed.

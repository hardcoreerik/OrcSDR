# OrcSDR P25 receive core

This component contains the hardware-independent P25 receive/protocol core previously compiled directly from the Tab5 UI directory.

## Scope

- Input: RTL-SDR unsigned 8-bit interleaved complex IQ at 960 kS/s.
- Internal channel stream: 48 kS/s complex samples.
- Phase I: C4FM and CQPSK/LSM demodulation, frame synchronization, NID/BCH, TSBK decoding, trunking identity/grants and clear/encrypted LDU2 metadata.
- Phase II foundation: grant/channel mapping, 6,000-symbol/s traffic-burst synchronization, complete-burst retention and DUID correction/classification.
- Fixed-memory receive path; the core owns one receiver instance and does not allocate heap memory in its processing path.

This is not a claim of complete P25 Phase II payload/MAC/audio support. Phase II descrambling, MAC decode and AMBE+2 audio remain separate unfinished gates. Encrypted traffic is detected and muted; this component does not decrypt it.

## Boundaries

- `p25_decoder_core.*` is the portable core and has no ESP-IDF, M5GFX, USB, SD-card, UI, task or audio-device dependency.
- The Tab5 device adapter remains in `apps/orcsdr-tab5/ui/p25_decoder.*`; it owns the synchronized public snapshot and bounded voice-frame queue.
- Phase I IMBE synthesis remains in `apps/orcsdr-tab5/ui/p25_voice.*` and the existing `mbelib` dependency.
- The P25 dashboard, `p25_config` profile store, dashboard actions and `serial_p25` command family remain in the application. Their public behavior and file schema are intentionally unchanged by this extraction.

## Profile import/export compatibility

The existing Systems-page profile functions remain application-owned:

- Import source: `/orcsdr/p25-import.cfg`
- Export destination: `/orcsdr/exports/p25-profile.cfg`
- Stored profiles: `/orcsdr/p25/<profile-id>/profile.cfg`
- Active profile pointer: `/orcsdr/p25/active.txt`
- Legacy `/orcsdr/P25.cfg` is imported once and preserved.
- Profile schema version 2 remains current; version 1 is still accepted and migrated on save.
- Up to 16 profiles, 8 control channels and 8 talkgroup aliases per profile.

Import/export, select, rename, delete, legacy migration, validation, identity-conflict protection and authenticated serial profile commands remain covered by the existing P25 config/action/serial tests. Profile export now verifies the full serialized configuration before replacing the destination and checks short writes, filesystem sync and close results.

See [P25 profile import/export compatibility contract](../../docs/P25_PROFILE_IMPORT_EXPORT.md) for the full dashboard, file-format, SD path, serial API and regression-preservation checklist.

## Host verification

Run from the repository root:

```sh
cmake -S components/orcsdr_p25 -B build/p25-component -DCMAKE_BUILD_TYPE=Release
cmake --build build/p25-component --parallel 2
ctest --test-dir build/p25-component --output-on-failure
bash tools/test-p25-core.sh
```

The component's own CTest checks the public self-check. The larger P25 host script exercises recorded control-channel IQ, C4FM/CQPSK, Phase II transport/DUID, voice-frame bounds, allocation-free stress, profile parsing/migration/import/export and sanitizer builds.

A passing host test does not replace ESP-IDF build, Tab5 memory/CPU profiling or real-RF acceptance.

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
The rolling PCM ring holds at most 14 stereo blocks of 16,384 frames at 48 kHz.
The receiver retains its allocated workspaces for reuse until reboot.

## Bench checkpoint

On 2026-12-12, the integrated application on COM17 tuned KRVM 91.9 MHz,
automatically acquired HD1, then switched to HD2 without restarting the tuner.
The 97-second command sequence ended with 62 accepted transmission frames,
HD2 live and zero reported speaker underruns. The broadcast supplied title
and artist information. The antenna is unknown. Earlier trials had underruns
and rejected varying packet layouts. A zero counter does not guarantee clean
sound or a gapless switch. The final hardware test preceded a host compatibility
update to the program-text parser interface.

Only the tested two-service mode-zero transport is supported. Fixed-data artwork
and other advanced services are not decoded. The dashboard shows an empty
image state. Additional station profiles, long-duration stability, physical
listening quality and audio continuity during tuning need more testing.

## Focused checks

Run python3 tests/fm_render_probe.py from the repository root. Build
tests/fm_deadline_tests.cpp with C++17 and -Iapps/orcsdr-tab5/dsp.
In tools/hd_tab5_live, build check_units.cpp and check_text.cpp with C++17.
Invoke python3 check_units.py BINARY PRIVATE_PAIR_DIRECTORY and the corresponding
check_text.py command with the private paired frames. The latest host run
checked 630 audio units and 32 messages including 10 split messages.

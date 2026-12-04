# NXDN48 receiver stops: what is known and how to reproduce with a full log

## What happened

In the December 3 conducted NXDN48 run (`rf48-1-rx.jsonl`) the RTL stream stopped three times, roughly 14, 18 and 35 s after the first snapshot, and was started again about 16, 26 and 40 s after it. The driver went through `STARTING` and `IDLE` with its block count reset; the DV receiver reported `link=stalled` and its stream epoch advanced. The tablet received 111 frames and released 400 words, under half of what the 20 s transmission offered. Snapshot times are good to about 3 s.

The NXDN96 run that followed shows one uninterrupted stream.

## What the existing records exclude

- No reboot. Driver overruns and drops, DV sample loss and decoder-ring drops stayed at zero.
- No DV retune (`tune=1/0`), and the receiver was still enumerated at each sample (`stalled`, not `no_receiver`).
- The USB stall watchdog (`RTL_STREAM_STALL`) needs about 4 s without new bytes. That does not fit the first two stops: the first went straight to `STARTING`, and the second stream had lived under 2 s and was `IDLE` a few seconds later.
- In the pinned driver, `IDLE` with a profile still present follows an unplug, an install, a requested stop, a failed start or a reset. With the receiver still present, an application stop is the likeliest.

## Best supported explanation, not proven

An application path stopped the stream, held the radio for several seconds, then resumed it. `pause_radio_for_io` behaves like that and prints nothing when it succeeds; its clients are Wi-Fi connect, reconnect, scan, off and link recovery, the C6 probe, the OrcDial radio start, setup and catalog work. Wi-Fi retries appear in the boot log, but the status snapshots show the network connected before and after the stop window and the boot retry schedule does not line up with it. Other callers of the receiver stop have not been excluded either.

The earlier bench script kept only status rows, so the lines that would decide this were discarded.

## Attempt on the review build: not reproduced

With the full serial log running on COM17: 126 s idle, three 20 s NXDN48 transmissions and one NXDN96 transmission, with no stream stop, restart or gap during them. The build differs from the December 3 one, and the December 3 stops are still unexplained. While the PC was restarting between runs, nothing was logging; on reconnect the DV receiver showed 5 IQ gaps and a later stream epoch, cause unknown.

## Reproduction run

Needs Erik's approval before the port is opened, and a separate approval for the transmission after Erik states what is physically between Pluto TX1 and the receiver. COM17 only; never COM39. No flash is needed: the unit keeps the build it has.

1. Close every other program that holds the port.
2. Start the log (opening the port may reset the Tab5):

   ```powershell
   python tools/dv_pluto/serial_watch.py --port COM17 --out F:\AI\OrcSDR-data\digital-voice\<run-folder>\nxdn48-serial.log
   ```

3. Wait for boot. On the screen, set up the receiver as in the December 3 run (NXDN48 only, the test frequency, gain AUTO, bias off, sound on). Check the status rows in the log.
4. Idle for 120 s without transmitting. This is the control: stops here do not depend on the signal.
5. Run the bounded NXDN48 transmission from a second terminal with the existing harness (commit `ba8553bb`), with its attenuation and wiring statements as confirmed for this run. Do not run a script that opens the serial port itself.
6. Keep logging for 60 s afterwards, then Ctrl+C. Confirm both Pluto TX gains read back muted.
7. Repeat once, so a single quiet run is not taken as a fix.

The watcher sends only `RTL_DV STATUS`, `RTL_DV AUDIO STATUS` and `RTL_DRIVER STATUS`, writes every received line with a timestamp, and prints stops, starts, state changes and counter resets as they happen. The log can contain the network name and radio identities: keep it out of Git.

## Reading the result

| Lines before a stop | Meaning |
|---|---|
| `RTL_WIFI_*`, then `RTL_STOP_REQUESTED` | A Wi-Fi path paused the radio |
| `RTL_SETUP_PAUSE` or `RTL_RADIO_PAUSE_FAILED` | A pause client |
| `RTL_STREAM_STALL` | USB byte progress stopped; look at USB, power and the driver |
| `RTL_HOTPLUG_RESUME`, `RTL_SDR_PROBE_OK`, `reason=disconnect` | The receiver dropped off USB |
| `rst:`, panic text | The tablet restarted |
| `RTL_STOP_REQUESTED` alone | A silent caller; the next step is a build that logs a reason code at every stop request (needs a flash and its own approval) |
| No stop in either run | Not reproduced; cause stays open |

# IQ recording sessions (OrcSDR Pi web server)

The web server records raw IQ from the receiver to files on the device, on a
list of steps or on a repeating wall-clock timetable, and serves the files back
over HTTP with their sha256. It is receive-only: a session never sends a bias tee
command, and refuses to record if the bias tee is on.

Open it from the console menu: **IQ Recorder** (`/#/recorder`).

## Where the files go

`$ORCSDR_RECORDINGS_DIR`, or `$ORCSDR_DATA_DIR/captures`, or `~/orcsdr/captures`.
Nothing is written anywhere else except `~/orcsdr/settings.json` (the rtl_tcp
setting). A session refuses to start with less than 256 MiB free.

Per recording:

| File | What it is |
|---|---|
| `<name>.cu8` | Interleaved unsigned 8-bit I/Q, as the RTL2832U sends it. Written as `.cu8.part` and renamed when closed. |
| `<name>.json` | The sidecar, below. |

Per session: `<session-id>.session.json`, the spec and a list of the recordings.

`<name>` is `<session-id>_<index>_<label>_<centre>Hz_<rate>sps_<UTC start>`, for
example `20261218T055900Z_002_noaa_wx_162475000Hz_1024000sps_20261218T060300Z`.
Names sort by time.

## Sidecar (`format: "orcsdr-iq-recording/1"`)

| Field | Meaning |
|---|---|
| `center_hz`, `sample_rate_sps` | What the receiver reported after tuning (not just what was asked). |
| `requested` | The step as asked: frequency, rate, gain, seconds. |
| `gain_mode`, `gain_tenths_db` | `manual` with the gain in tenths of a dB, or `auto` with `null`. |
| `ppm`, `bias_tee` | Correction in use; `bias_tee` is always `false`. |
| `utc_start`, `utc_end` | ISO-8601 UTC. `utc_start` is the arrival time of the first chunk minus its own duration: good to about ±50 ms, not a GPS timestamp. |
| `seconds`, `bytes`, `samples` | What is in the file. |
| `sha256` | Hex sha256 of the `.cu8`, computed while writing. |
| `drops.ring_overrun_bytes` | IQ the receiver produced that no reader took during the recording (the bridge ring's overrun counter; shared with an rtl_tcp client if one ran). 0 means no gap. |
| `drops.short_samples` | Samples asked for and not received (a stopped or slow recording). |
| `device` | `manufacturer`, `product`, `serial`, `tuner` from the dongle. |
| `session` | `id`, `name`, `index`, `cycle`, `step`, `label`. |
| `status` | `complete`, `short`, `stopped` or `failed`. |
| `host` | The device's hostname. |

## API

All POSTs are same-origin only, like `/api/action`.

```
POST /api/record/start   body: session spec (JSON)   202 + state | 400 {error}
POST /api/record/stop                                state (the file in progress is kept, status "stopped")
GET  /api/record/status                              state
GET  /api/recordings                                 { directory, recordings: [{ file, bytes, sidecar }] }
GET  /api/recordings/<file>                          .cu8 or .json; HEAD for headers only
GET  /api/settings/rtl-tcp                           { enabled, bind, choices, live }
POST /api/settings/rtl-tcp  body: { enabled, bind }  restarts the bridge; 409 while a session runs
```

Download headers: `X-Content-SHA256: <hex>`, `Digest: sha-256=<base64>`,
`Repr-Digest: sha-256=:<base64>:`, `Content-Length`. The digest is the sidecar's
when the sizes agree, otherwise computed at request time.

While a session runs, `/api/action` answers 409 so a dial on another page cannot
retune the receiver mid-file.

### Session spec

```json
{
  "name": "test",
  "settle_ms": 1000,
  "repeat": 1,
  "steps": [
    { "label": "noaa_wx", "frequency_hz": 162475000, "sample_rate_sps": 240000,
      "gain_tenths_db": 297, "seconds": 10 }
  ]
}
```

- `gain_tenths_db`: 0..600 or `"auto"`. Rates 225001..300000 and
  900001..2560000 S/s (the RTL2832U has none in between), frequencies up to
  1766 MHz, up to 3600 s a step, 64 steps. What the dongle can't tune fails the
  step.
- Back to back: steps run in order, `repeat` times (1..1000). `start_utc` delays
  the first step.
- Repeating schedule: `period_s` with `start_utc` (the epoch of period 0) and
  optionally `end_utc` or `repeat`. A step with `offset_s` starts that many
  seconds into each period. Slots that have already started are skipped; a late
  start does not shift later slots, so several receivers keep the same timetable.
  The receiver is tuned `settle_ms` before each slot.

The c4 cohort timetable (`cohort_slots.py`: 90 s slots from 22:00, 60 s each, 11
targets) is the **c4 cohort slots** preset on the page: `period_s` 990, step *k*
at `offset_s` 90·*k*.

### Example from a PC

```powershell
curl.exe --noproxy '*' -H "Content-Type: application/json" -d '{\"steps\":[{\"label\":\"noaa\",\"frequency_hz\":162475000,\"sample_rate_sps\":240000,\"gain_tenths_db\":297,\"seconds\":10}]}' http://192.168.1.218:3000/api/record/start
curl.exe --noproxy '*' http://192.168.1.218:3000/api/recordings
curl.exe --noproxy '*' -OJ -D - http://192.168.1.218:3000/api/recordings/<file>.cu8
```

Compare `X-Content-SHA256` with `Get-FileHash -Algorithm SHA256 <file>.cu8`.

## How it gets the IQ

The server asks the bridge for
IQ (`IQ? <bytes>`) every 10 ms, sized at 5x real time, and taps every IQ line as
it arrives, before the spectrum reader drains it. Before and after each file it
asks `STATUS?` for the tuned frequency, rate, gain, device and the ring overrun
counter.

A step fails, and its data is thrown away, when the receiver is not on the asked
frequency and rate before, during or after it, when an rtl_tcp client takes the
receiver, or when the disk refuses the data. A session ends early when less than
256 MB is free. On a tune the bridge throws away the IQ it already had, so nothing
from before the tune reaches the file.

The IQ line protocol is base64, so 2.4 MS/s is about 6.4 MB/s of text on
loopback; it is comfortable at 1 MS/s on a Pi 4 and has not yet been measured at
2.4 MS/s on hardware. Check `drops` in the sidecar.

## rtl_tcp on the LAN

Off by default, bound to 127.0.0.1. The page (or `POST /api/settings/rtl-tcp`)
can turn it on and choose where it listens: `127.0.0.1` or one of the
device's own LAN addresses, never every network at once (`0.0.0.0`). Saving writes `~/orcsdr/settings.json` and restarts
the bridge with `--rtl-tcp on --rtl-tcp-bind <addr>`. The default passes no flags
at all, so an older bridge binary keeps working. rtl_tcp has no authentication:
never forward the port. A remote client still cannot switch the bias tee.

## Portability

Everything is in the Node server plus one bridge flag. It needs only the bridge's
line protocol (`tune=`, `rate=`, `gain=`, `gain_mode=`, `STATUS?`, `IQ?`), so any
OrcSDR device that runs this server against a bridge speaking that protocol gets
the same feature. Paths come from environment variables with home-folder
defaults; nothing is Pi-specific.

## Proposed: the same commands on the Tab5 serial console

Not implemented and not flashed anywhere (COM17 and COM28 are never flashed).
These would sit next to the existing `RTL_REC_*` (audio) commands in
`apps/orcsdr-tab5/ui/serial_rec.cpp`, writing to `/orcsdr/captures` with the same
sidecar format:

```
RTL_IQREC_START <hz> <sps> <gain_tenths|auto> <seconds> [label]
    -> RTL_IQREC_STARTED file=<name>.cu8
RTL_IQREC_PLAN <period_s> <start_epoch_s> <end_epoch_s>
RTL_IQREC_STEP <offset_s> <hz> <sps> <gain_tenths|auto> <seconds> [label]   (repeat per step)
RTL_IQREC_RUN
    -> RTL_IQREC_PLANNED n=<count> next=<epoch>
RTL_IQREC_STOP
    -> RTL_IQREC_STOPPED file=<name>.cu8 bytes=<n>
RTL_IQREC_STATUS
    -> RTL_IQREC_STATUS state=<idle|waiting|recording> file=<name> bytes=<n>/<expected> drops=<n>
RTL_IQREC_LIST
    -> RTL_IQREC_FILE <name>.cu8 <bytes> <sha256>   (one per file) then RTL_IQREC_END
```

The Tab5 clock is only as good as its NTP sync, so its sidecar should also carry
`clock_source` (`ntp` or `rtc`). Bulk download over serial is slow (about 1 MB per
10 s at 921600 baud); the web console's HTTP download is the better path for
files, the serial commands for control.

# Live ATSC television on the CardPuter Zero — result and evidence

Status: **live over-the-air ATSC 1.0 video decoded and displayed on the device.**

This document records the evidence so the result can be checked rather than taken on
trust, and so the mistakes that delayed it are not repeated.

## The chain

```
outdoor horizontal dipole (RX1)
  -> FISH Ball PlutoSDR Rev.A (AD9363, Zynq-7020), Debian 13, armv7l
  -> libiio capture, 6.25 MS/s, 6 MHz analogue bandwidth, channel 28 = 557 MHz
  -> GNU Radio 3.10.12 + gr-dtv  dtv.atsc_rx(input_rate, sps = 1.5)
  -> MPEG-2 transport stream
  -> ffmpeg  ->  1920x1080 / 720x480 pictures
  -> RGB565 at 320x170  ->  /dev/fb0 on the CardPuter Zero
```

## Evidence

Capture and decode were verified at three independent levels.

**1. Transport structure (CRC, not framing).** `tools/pluto/psi_check.py` reassembles
PSI sections and validates the MPEG-2 CRC-32:

```text
sync errors 0 | TEI 865 | null packets 187 | distinct PIDs 429
continuity: 36717 sequential, 191 breaks (0.5% bad)
PID 0x0000: 38 sections, 38 CRC-valid, 0 bad CRC
PID 0x1FFB: 36 sections, 36 CRC-valid, 0 bad CRC
CRC-valid PAT: 4 programs -> PMT 0x0030 / 0x0040 / 0x0050 / 0x0060
```

**2. Independent tool.** `ffprobe` on the same file reports real programme structure:

```text
program 3: mpeg2video 1920x1080 + ac3 audio (x2)
program 4: mpeg2video  720x480  + ac3 audio
```

**3. Decoded pictures.** Frames extracted with `ffmpeg`, and the clip played on the
device framebuffer with `tools/pluto/fb_play.py`:

- 1920x1080 still, 68-frame 2.54 s HD clip
- 720x480 clip, 67 frames, 2.34 s
- playback on the Zero at 320x170, 76 frames, verified by screenshot

A false lock cannot produce 38 consecutive CRC-valid PAT sections, nor can ffprobe
derive a coherent 1080i + 480i programme structure from noise.

## Reproduce

```sh
# on the Pluto (needs SSH over the USB RNDIS interface)
iio_attr -u local: -c ad9361-phy voltage0 gain_control_mode slow_attack
iio_attr -u local: -c ad9361-phy altvoltage0 frequency 557000000
iio_attr -u local: -c ad9361-phy voltage0 rf_bandwidth 6000000
iio_attr -u local: -c ad9361-phy voltage0 sampling_frequency 6250000
iio_readdev -u local: -b 65536 cf-ad9361-lpc voltage0 voltage1 > /tmp/cap.iq

# decode on the Pluto or the Zero
python3 tools/pluto/decode_iq.py /tmp/cap.iq 6250000 /tmp/cap.ts 1.5
python3 tools/pluto/psi_check.py /tmp/cap.ts

# pictures
ffmpeg -err_detect ignore_err -fflags +discardcorrupt -i /tmp/cap.ts \
       -map 0:v:1 -frames:v 1 frame.png

# on the Zero: play on the framebuffer
ffmpeg -i clip.mp4 -vf scale=320:170 -pix_fmt rgb565le -f rawvideo -y frames.raw
python3 tools/pluto/fb_play.py frames.raw 20 4
```

## Why this took far longer than it should have

The receiver worked. Three of my own measurement tools reported failure on a working
signal, and each time the tool was believed over the evidence:

1. **`verify_ts.py` counted continuity breaks without allowing duplicates,
   adaptation-only packets or the discontinuity indicator**, and treated `0x47`
   framing as the only integrity test. It reported 91-99% breaks on a stream whose
   real figure is 0.5%. This is the single most expensive mistake in the project: it
   manufactured confident false negatives and sent the investigation into RF, antenna
   and gain for weeks.
2. **A capture-failure investigation blamed the AD9361's filter bandwidth** when the
   real cause was `/tmp` on the Pluto being a 501 MB tmpfs that had filled. The
   retraction is recorded in `docs/atsc_reference.md`.
3. **A channel-shape/SNR metric was not repeatable**: four consecutive captures of an
   unchanged configuration varied by 28 dB in pilot strength. Conclusions drawn from
   it were withdrawn.

The rule that would have saved the time: **validate the instrument against a
known-good input before trusting it to condemn a signal.** A verifier that has never
been checked against ground truth is worse than no verifier, because it produces
numbers that look authoritative.

## Limitations, stated plainly

- Only about 2.5 seconds of clean video exists in the captured file; the rest has
  damaged video packets. A longer capture would need a working Pluto.
- **Audio is not decoded.** AC-3 streams are present in the PMT but nothing routes
  them to the codec.
- **Playback is not live.** The device plays a decoded clip from RAM; a continuous
  tune-decode-display pipeline is not implemented, and sustaining 1080i decode on
  4x Cortex-A53 is unlikely. The 720x480 programme, or downscaling, is the realistic
  path.
- The Pluto's USB gadget wedges after some reboots (RNDIS up without an address, IIO
  function unbound). Recovery is a power cycle; see `docs/pluto_on_zero.md`.

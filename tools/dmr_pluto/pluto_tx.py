#!/usr/bin/env python3
"""Conducted DMR test transmission from the lab Pluto, through OrcAnomaly's safety layer (band limit, attenuation floor, readback, silence on
every exit). CABLE ONLY: TX1 -> attenuator(s) -> receiver input. Never an antenna on the TX port. The script refuses to transmit unless the
operator states, on the command line, exactly what is between TX1 and the receiver, and shows the expected level first.

  --dry-run                       build the buffer, print the plan and the expected level, transmit nothing (needs no Pluto, no iio)
  real run (needs all of):        --wiring "TX1 -> 30 dB pad -> SMA cable -> V4L"  --physical-pad-db 30  --atten-db 60  --seconds 30
                                  --yes-conducted-no-antenna
  --once                          stream the call exactly once instead of repeating a buffer. It has not played a long call on the board
                                  yet: for a call over 16 MiB (about 1.7 s; a longer repeating buffer is refused) use --chip-fir or a
                                  shorter call.
  a mixed file from inject.py     holds a finished 600 kS/s buffer (recorded background plus calls); it needs --chip-fir, and the level
                                  limit is checked against its peak.
  --chip-fir                      run the board at 600 kS/s through the AD9361's own FIR, so a repeating buffer holds about 6.9 s.
                                  Offset defaults to 100 kHz and the gap to 0.5 s. The rate and filter are put back afterwards.

Frequency: any carrier the board can tune. These tests are always cabled (owner, 2026-12-04), so no band window is imposed; the wiring
statement, the attenuation floor, the level check at the receiver and silence on exit remain. LO feedthrough lands --offset-hz below the
carrier, the image twice that.
"""
import argparse, hashlib, json, math, sys, time
from pathlib import Path
import numpy as np
from scipy.signal import resample_poly

sys.path.insert(0, str(Path(__file__).resolve().parent))
import chip_fir, stream_tx

FS = 2_400_000
TUNE_RANGE = (70e6, 6000e6)      # what the board tunes; not a band plan
MIN_ATTEN_DB = 20.0
PA_DBM = 19.0            # this board's onboard PA, about +19 dBm at 0 dB attenuation (memory: feedback_pluto_tx_safety)
BACKOFF_DB = 6.0         # waveform at half DAC full scale
MAX_SECONDS = 60.0       # cyclic transmit is bounded to 60 s unattended by the firmware

def build_buffer(baseband48, offset_hz, gap_s=1.0, level=0.5, fs=FS):
    g = math.gcd(fs, 48000)
    x = resample_poly(baseband48, fs // g, 48000 // g).astype(np.complex64)
    n = np.arange(len(x))
    x = x * np.exp(2j * np.pi * offset_hz * n / fs).astype(np.complex64)
    x = np.concatenate([x, np.zeros(int(gap_s * fs), np.complex64)])     # a quiet gap between calls
    # A length that is not a multiple of 8 samples played nothing on the lab board while reporting success; pad the gap.
    x = np.concatenate([x, np.zeros(-len(x) % 8, np.complex64)])
    iq = np.empty(2 * len(x), np.int16)
    iq[0::2] = np.round(x.real * level * 32767); iq[1::2] = np.round(x.imag * level * 32767)   # TX full scale is +-32767
    return iq

def prebuilt_buffer(d, label, a, fs):
    """A finished buffer from inject.py: (int16 IQ, peak as a fraction of full scale)."""
    if not a.chip_fir or label.get('fs') != fs: sys.exit('refused: a mixed buffer is made for 600 kS/s; use --chip-fir')
    if a.gap_s is not None: sys.exit('refused: --gap-s does not apply to a mixed buffer')
    iq = d['iq']
    if iq.dtype != np.int16 or iq.ndim != 1 or not len(iq) or len(iq) % 16: sys.exit('refused: the mixed buffer is not int16 IQ in a multiple of 8 samples')
    return iq, max(int(np.abs(iq.astype(np.int32)).max()), 1) / 32767

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('call'); ap.add_argument('--channel-hz', type=float, default=915.0e6)
    ap.add_argument('--offset-hz', type=float, default=None); ap.add_argument('--atten-db', type=float, default=60.0)
    ap.add_argument('--physical-pad-db', type=float, default=None); ap.add_argument('--wiring', default=None)
    ap.add_argument('--seconds', type=float, default=30.0); ap.add_argument('--uri', default='ip:192.168.2.1')
    ap.add_argument('--yes-conducted-no-antenna', action='store_true'); ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--log', default=None)
    ap.add_argument('--gap-s', type=float, default=None, help='quiet time between repeats; shorten it to fit a long call in the board buffer')
    ap.add_argument('--once', action='store_true', help='stream the call exactly once instead of repeating a buffer for --seconds')
    ap.add_argument('--chip-fir', action='store_true', help='600 kS/s through the AD9361 FIR, so a longer repeating buffer fits')
    a = ap.parse_args()
    if a.chip_fir and a.once: sys.exit('refused: use --chip-fir or --once, not both')
    fs = chip_fir.RATE if a.chip_fir else FS
    d = np.load(a.call, allow_pickle=False)
    label = json.loads(str(d['label']))
    prebuilt = 'iq' in d.files
    if prebuilt: iq, peak = prebuilt_buffer(d, label, a, fs)
    if a.offset_hz is None: a.offset_hz = chip_fir.DEFAULT_OFFSET_HZ if a.chip_fir else 150e3
    if a.gap_s is None: a.gap_s = chip_fir.DEFAULT_GAP_S if a.chip_fir else 1.0
    if a.chip_fir and abs(a.offset_hz) > 120e3: sys.exit('refused: with --chip-fir the offset must be within 120 kHz')
    if not 0.0 <= a.gap_s <= 5.0: sys.exit('refused: --gap-s must be 0..5')
    lo = a.channel_hz - a.offset_hz
    if not (TUNE_RANGE[0] <= lo <= TUNE_RANGE[1] and TUNE_RANGE[0] <= a.channel_hz <= TUNE_RANGE[1]):
        sys.exit(f'refused: carrier {a.channel_hz/1e6:.4f} MHz / LO {lo/1e6:.4f} MHz outside the tuning range {TUNE_RANGE[0]/1e6:.0f}-{TUNE_RANGE[1]/1e6:.0f} MHz')
    if a.atten_db < MIN_ATTEN_DB: sys.exit(f'refused: attenuation {a.atten_db} dB below the {MIN_ATTEN_DB} dB floor')
    if a.seconds > MAX_SECONDS or a.seconds <= 0: sys.exit(f'refused: --seconds must be 0..{MAX_SECONDS}')
    if not prebuilt: iq = build_buffer(d['baseband'], a.offset_hz, 0.0 if a.once else a.gap_s, fs=fs)
    sha = hashlib.sha256(iq.tobytes()).hexdigest()
    pad = a.physical_pad_db if a.physical_pad_db is not None else 0.0
    level = PA_DBM - a.atten_db - pad + (20 * math.log10(peak) if prebuilt else -BACKOFF_DB)     # a mix is judged by its peak
    cycle_s = len(iq) / 2 / fs
    content = (dict(mixed_calls=[dict(c, level_at_receiver_dbm_estimate=round(PA_DBM - a.atten_db - pad + 20 * math.log10(c['amplitude']), 1)) for c in label['calls']])
               if prebuilt else dict(src=label['src'], dst=label['dst'], cc=label['cc'], slot=label['slot'], frames_per_call=len(label['frames_sent'])))
    plan = dict(tx_sample_rate=fs, offset_khz=a.offset_hz / 1e3, call_seconds=label['seconds'], cycle_seconds=round(cycle_s, 3), calls_in_run=int(a.seconds // cycle_s),
                channel_mhz=a.channel_hz / 1e6, lo_mhz=lo / 1e6, atten_db=a.atten_db, physical_pad_db=a.physical_pad_db,
                expected_level_at_receiver_dbm_estimate=round(level, 1), buffer_bytes=len(iq) * 2, buffer_sha256=sha, **content)
    if a.once:
        plan.update(mode='once', cycle_seconds=None, calls_in_run=1)
    print(json.dumps(plan, indent=1))
    if not a.once and plan['buffer_bytes'] > stream_tx.CYCLIC_LIMIT_BYTES:
        sys.exit(f"refused: a repeating buffer of {plan['buffer_bytes']} bytes is over 16 MiB and the board would play only its start; use --chip-fir or a shorter call (--once has not worked on the board yet)")
    print('NOTE: the level is an estimate (PA about +19 dBm at 0 dB, waveform 6 dB below full scale, minus programmed attenuation and the pad).')
    if a.dry_run:
        print('dry run: nothing transmitted'); return
    if not a.yes_conducted_no_antenna or not a.wiring or a.physical_pad_db is None:
        sys.exit('refused: state the wiring (--wiring "...", --physical-pad-db N) and pass --yes-conducted-no-antenna. TX1 goes through a cable and attenuation to the receiver, never to an antenna.')
    if level > -20.0:
        sys.exit(f'refused: expected {level:.1f} dBm at the receiver is above -20 dBm; add attenuation (RTL-SDR input must stay far below +2.5 dBm)')
    sys.path.insert(0, r'F:\Ai\OrcAnomaly')
    from siggen.radio import Pluto, TransmitRefused           # OrcAnomaly's safety layer: band, floor, readback, silence on exit
    radio = Pluto(a.uri, FS, TUNE_RANGE, MIN_ATTEN_DB, tx_buffer_bytes=stream_tx.BLOCK_SAMPLES * 4 if a.once else len(iq) * 2)
    t0 = time.time()
    sdr = None
    try:
        print('Pluto identity:', json.dumps(radio.identity()))
        radio.retune(lo)
        if a.chip_fir:
            import adi
            sdr = adi.ad9361(a.uri)
            chip_fir.enter(radio, sdr)
        elif '1' in (str(radio.tx_v0.attrs['filter_fir_en'].value).strip(), str(radio.rx_v0.attrs['filter_fir_en'].value).strip()):
            chip_fir.filter_off(radio, FS)                                  # left on by an interrupted run
        stream_tx.require_full_dac_rate(radio, fs)
        if a.once:
            import iio
            print(time.strftime('%H:%M:%S'), 'TRANSMITTING (conducted) once,', round(cycle_s, 2), 's', flush=True)
            res = stream_tx.play_once(radio, iq, a.atten_db, FS, iio)
        else:
            radio.set_cyclic_bound_s(min(MAX_SECONDS, a.seconds + 5))
            on = radio.transmit(iq, a.atten_db)
            print(time.strftime('%H:%M:%S'), 'TRANSMITTING (conducted) for', a.seconds, 's; calls start every', round(cycle_s, 2), 's')
            res = radio.hold(a.seconds)
        print('result:', json.dumps(res, default=str)[:300])
    finally:
        radio.silence()
        if sdr is not None:
            try:
                chip_fir.leave(radio, sdr, FS); print('rate and filter restored')
            except Exception as e:
                print('WARNING: rate/filter not restored (a Pluto reboot clears it):', e)
        try: radio.restore_cyclic_bound()
        except Exception: pass
        radio.close()
        print(time.strftime('%H:%M:%S'), 'transmitter silenced')
    rec = dict(plan, result=res, wiring=a.wiring, started=t0, ended=time.time(), uri=a.uri, call_file=str(a.call))
    if a.log:
        with open(a.log, 'a') as f: f.write(json.dumps(rec) + '\n')
    if a.once and not res.get('completed'):
        sys.exit('the one-shot transmission did not complete')

if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""No-RF proof for generated basebands. D-STAR and YSF: a plain FM discriminator and slicer, then OrcSDR's own hard-bit receivers
(orcsdr_dv_rx_cli). This demodulator is a test aid with ideal conditions, not the missing on-device IQ front end.

  verify.py dstar|ysf call.npz path/to/orcsdr_dv_rx_cli [--bits-out file]
  verify.py ysf call.npz path/to/orcsdr_ysf_iq_cli --front-end [--bits-out file]

With --front-end (YSF only) the complex baseband goes unchanged to OrcSDR's own IQ front end instead of the test discriminator.
"""
import argparse, json, os, subprocess, sys, tempfile
import numpy as np

SPS = 10

def discriminate(bb):
    return np.angle(bb[1:] * np.conj(bb[:-1])) * 48000 / (2 * np.pi)

def slice_symbols(f, mode, phase):
    s = f[phase::SPS]
    if mode == 'dstar': return (s > 0).astype(np.uint8)
    d = np.where(s >= 0, 0, 2) + np.where(np.abs(s) > 1800, 1, 0)       # 00 +900, 01 +2700, 10 -900, 11 -2700
    return d.astype(np.uint8)

def to_bits(sym, mode):
    if mode == 'dstar': return sym
    b = np.empty(2 * len(sym), np.uint8); b[0::2] = sym >> 1; b[1::2] = sym & 1
    return b

def front_end(bb, cli, bits_out):
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, 'call.cf32')
        np.asarray(bb, np.complex64).tofile(path)
        run = subprocess.run([cli, path] + (['--bits-out', bits_out] if bits_out else []), capture_output=True)
    events = run.stdout.decode().splitlines()
    print(f'ysf front end: {len(events)} validated events')
    for e in events[:3]: print(' ', e)
    print(' ', run.stderr.decode().strip())
    return 0 if run.returncode == 0 and events else 1

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('mode', choices=('dstar', 'ysf')); ap.add_argument('call'); ap.add_argument('cli'); ap.add_argument('--bits-out')
    ap.add_argument('--front-end', action='store_true')
    a = ap.parse_args()
    d = np.load(a.call, allow_pickle=False)
    if a.front_end:
        if a.mode != 'ysf': ap.error('--front-end is YSF only')
        return front_end(d['baseband'], a.cli, a.bits_out)
    f = discriminate(d['baseband'])
    on = np.flatnonzero(np.abs(f) > 200)
    if not on.size:
        print(f'{a.mode}: no modulation found, 0 validated events')
        return 1
    f = f[on[0]:on[-1] + 1]
    best, failed = None, []
    for polarity in (1, -1):
        for phase in range(SPS):
            bits = to_bits(slice_symbols(polarity * f, a.mode, phase), a.mode)
            run = subprocess.run([a.cli, a.mode], input=bits.tobytes(), capture_output=True)
            if run.returncode:
                failed.append(f'phase {phase} polarity {polarity}: exit {run.returncode} {run.stderr.decode().strip()}')
                continue
            events = run.stdout.decode().splitlines()
            eye = np.mean(np.abs(f[phase::SPS]))
            if best is None or (len(events), eye) > (len(best[0]), best[1]): best = (events, eye, phase, bits, polarity)
    if failed: print(f'{a.mode}: {len(failed)} of {2 * SPS} trials failed; first: {failed[0]}')
    if best is None:
        print(f'{a.mode}: no trial ran, 0 validated events')
        return 1
    events, _, phase, bits, polarity = best
    print(f'{a.mode}: phase {phase}{", inverted" if polarity < 0 else ""}, {len(events)} validated events')
    for e in events[:3]: print(' ', e)
    if a.bits_out: bits.tofile(a.bits_out)
    return 0 if events else 1

if __name__ == '__main__':
    sys.exit(main())

#!/usr/bin/env python3
"""Turn already-encoded digital voice streams into 48 kS/s complex baseband for conducted (cabled) tests. Hardware is never touched here.

There is NO voice encoder in this repository. DMR takes 18-hex-digit AMBE+2 frames; D-STAR takes 96-bit frames (72 voice + 24 data,
one per line); YSF and P25 take the on-air dibit stream. All of these come from an encoder that lives outside the repository.

  dv_modes.py dmr   frames.txt  out.npz [--src N --dst N --cc N --slot N]
  dv_modes.py dstar frames.bits out.npz [--my CALL --ur CALL]
  dv_modes.py ysf   frames.dibits out.npz
  dv_modes.py p25   stream.dibits out.npz
"""
import argparse, hashlib, json, math, sys
from pathlib import Path
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'dmr_pluto'))
import dmr_gen

FS = 48000
SPS = 10                                          # 4800 symbols per second
DMR_SILENCE = 'B9E881526173002A6B'
C4FM_LEVEL = np.array([1 / 3, 1.0, -1 / 3, -1.0])  # dibit 00, 01, 10, 11 as a fraction of the outer deviation
LEAD_S = 0.2                                      # unmodulated carrier before and after

def fm(freq_hz):
    pad = np.zeros(int(LEAD_S * FS))
    f = np.concatenate([pad, freq_hz, pad])
    return np.exp(1j * np.cumsum(2 * np.pi * f / FS)).astype(np.complex64)

def shape_c4fm(dibits, outer_hz, kind):
    """Nyquist shaping designed in the frequency domain. 'p25': raised cosine (flat to 1920 Hz) times the inverse sinc of TIA-102.BAAA.
    'ysf': root raised cosine, roll-off 0.2."""
    n = 4800                                      # 0.1 s design grid, 10 Hz bins
    f = np.fft.rfftfreq(n, 1 / FS)
    h = np.zeros_like(f)
    if kind == 'p25':
        h[f < 1920] = 1.0
        band = (f >= 1920) & (f <= 2880)
        h[band] = 0.5 + 0.5 * np.cos(2 * np.pi * f[band] / 1920.0)
        x = np.pi * f / 4800.0
        h *= np.where(x == 0, 1.0, x / np.where(x == 0, 1.0, np.sin(x)))
    else:
        a, t = 0.2, 1 / 4800.0
        lo, hi = (1 - a) / (2 * t), (1 + a) / (2 * t)
        h[f <= lo] = 1.0
        band = (f > lo) & (f <= hi)
        h[band] = np.cos(np.pi * t / (2 * a) * (f[band] - lo))
    taps = np.roll(np.fft.irfft(h, n), 80)[:161]
    taps *= SPS / taps.sum()                      # a long run of one symbol sits at that symbol's deviation
    imp = np.zeros(len(dibits) * SPS + len(taps))
    imp[:len(dibits) * SPS:SPS] = C4FM_LEVEL[np.asarray(dibits, int)] * outer_hz
    return np.convolve(imp, taps)[80:80 + len(dibits) * SPS + 80]

def shape_gmsk(bits, deviation_hz=1200.0, bt=0.5, invert=False):
    nrz = np.repeat(np.where(np.asarray(bits, int) > 0, 1.0, -1.0), SPS)
    sigma = math.sqrt(math.log(2)) / (2 * math.pi * bt) * SPS
    t = np.arange(-2 * SPS, 2 * SPS + 1)
    g = np.exp(-t * t / (2 * sigma * sigma)); g /= g.sum()
    return np.convolve(nrz, g, mode='same') * deviation_hz * (-1 if invert else 1)

# ---- D-STAR radio header (JARL STD7.0): CRC, K=3 convolutional code, 24-row interleave, x^7+x^4+1 scrambler ----
def x25(data):
    c = 0xFFFF
    for b in data:
        c ^= b
        for _ in range(8): c = (c >> 1) ^ (0x8408 if c & 1 else 0)
    return c ^ 0xFFFF

def dstar_header_bits(my, ur='CQCQCQ', rpt1='DIRECT', rpt2='DIRECT', suffix='ORC'):
    def pad(s, n): return s.upper()[:n].ljust(n).encode('ascii')
    raw = bytes(3) + pad(rpt2, 8) + pad(rpt1, 8) + pad(ur, 8) + pad(my, 8) + pad(suffix, 4)
    crc = x25(raw); raw += bytes([crc & 255, crc >> 8])
    bits = [(b >> i) & 1 for b in raw for i in range(8)] + [0, 0]
    coded, mem = [], 0
    for b in bits:
        coded += [b ^ (mem & 1) ^ ((mem >> 1) & 1), b ^ ((mem >> 1) & 1)]
        mem = ((mem << 1) | b) & 3
    out = [coded[r + 24 * c] for r in range(24) for c in range(28) if r + 24 * c < 660]
    s = 0x7F
    for i in range(660):
        out[i] ^= (s >> 6) & 1
        s = ((s << 1) | (((s >> 6) ^ (s >> 3)) & 1)) & 0x7F
    return out

def dstar_stream(frames, my, ur):
    """Bit sync, frame sync, header, voice/data frames, end pattern."""
    bits = [1, 0] * 32 + [int(c) for c in '111011001010000'] + dstar_header_bits(my, ur)
    for fr in frames:
        if len(fr) != 96 or set(fr) - {'0', '1'}: raise SystemExit('D-STAR frames must be 96 characters of 0/1')
        bits += [int(c) for c in fr]
    bits += [1, 0] * 16 + [int(c) for c in '000100110101111'] + [0]
    return bits

def build(mode, text, a):
    label = dict(mode=mode, src=a.src, dst=a.dst, cc=a.cc, slot=a.slot, my=a.my, ur=a.ur)
    if mode == 'dmr':
        fr = text.split()
        if not fr or any(len(x) != 18 for x in fr): raise SystemExit('DMR input must be 18-hex-digit frames')
        sf = math.ceil(len(fr) / 18)
        fr += [DMR_SILENCE] * (sf * 18 - len(fr))
        dib, lab = dmr_gen.build_call([bytes.fromhex(x) for x in fr], a.src, a.dst, a.cc, a.slot, sf)
        bb = dmr_gen.modulate48(dib)
        if a.invert: bb = np.conj(bb)
        label.update(frames_sent=lab['frames_sent'], symbols=len(dib))
    elif mode == 'dstar':
        bits = dstar_stream(text.split(), a.my, a.ur)
        bb = fm(shape_gmsk(bits, invert=a.invert))
        label.update(frames_sent=text.split(), symbols=len(bits))
    else:
        s = ''.join(text.split())
        if not s or set(s) - set('0123'): raise SystemExit('input must be a stream of dibits 0..3')
        dib = [int(c) for c in s]
        f = shape_c4fm(dib, 2700.0 if mode == 'ysf' else 1800.0, mode)
        bb = fm(-f if a.invert else f)
        label.update(frames_sent=[], symbols=len(dib))
    label['seconds'] = len(bb) / FS
    label['baseband_rate'] = FS
    label['baseband_sha256'] = hashlib.sha256(bb.tobytes()).hexdigest()
    return bb, label

def parser():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('mode', choices=('dmr', 'dstar', 'ysf', 'p25')); ap.add_argument('input'); ap.add_argument('out')
    ap.add_argument('--src', type=int, default=1); ap.add_argument('--dst', type=int, default=1)
    ap.add_argument('--cc', type=int, default=1); ap.add_argument('--slot', type=int, choices=(1, 2), default=1)
    ap.add_argument('--my', default='N0CALL'); ap.add_argument('--ur', default='CQCQCQ'); ap.add_argument('--invert', action='store_true')
    return ap

def main(argv=None):
    a = parser().parse_args(argv)
    bb, label = build(a.mode, Path(a.input).read_text(), a)
    np.savez(a.out, baseband=bb, label=json.dumps(label))
    print(json.dumps({k: v for k, v in label.items() if k != 'frames_sent'}))

if __name__ == '__main__':
    main()

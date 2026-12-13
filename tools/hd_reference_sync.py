"""Host MP1 reference acquisition. No orientation, SIS, or service lock claim."""

import numpy as np
from scipy.fft import fft

RATE = 744187.5
FFT = 2048
SYMBOL = 2160
BIN = RATE / FFT
BLOCK = 32 * SYMBOL
# Differential sync positions from SY_IDD_1011s, table 11-1 (MSB first).
# The first symbol has no within-block predecessor and is excluded.
SYNC = np.array([1, 2, 3, 4, 5, 6, 9, 14, 21, 22])
SIGNS = np.array([-1, -1, 1, 1, -1, 1, -1, 1, -1, -1], dtype=np.float32)
OFFSETS = np.arange(-8, 9)
PILOTS = np.outer([-1, 1], 356 + 19 * np.arange(11)).ravel()
CARRIERS = (OFFSETS[:, None] + PILOTS) % FFT
ROTATE = np.exp(-2j * np.pi * OFFSETS * SYMBOL / FFT)
SHIFTS = (np.arange(32)[:, None] + SYNC) % 32


def observe(iq, end, phase, residual):
    """Use only past IQ. Estimate frequency and frame origin from primary pilot votes."""
    # Start the FFT halfway through the guard and end the last transform
    # as late as possible. One previous symbol supplies differential signs.
    last = end - FFT - ((end - FFT - int(phase) - 56) % SYMBOL)
    start = last - 36 * SYMBOL
    if start < 0:
        return None
    osc = np.exp(-2j * np.pi * residual * np.arange(FFT, dtype=np.float32) / RATE)
    # Keep only adjacent reference vectors. Four extra differences ensure
    # the five count/parity signs are contiguous at every starting phase.
    rotation = np.exp(-2j * np.pi * residual * SYMBOL / RATE) * ROTATE[:, None].astype(
        np.complex64
    )
    votes = np.empty((len(OFFSETS), 36), np.float32)
    previous = None
    work = np.empty(FFT, np.complex64)
    for j in range(37):
        off = start + j * SYMBOL
        span = iq[off : off + FFT]
        work.real = span[:, 0]
        work.imag = span[:, 1]
        work *= osc
        spectrum = fft(work, overwrite_x=True)
        current = spectrum[CARRIERS]
        if previous is not None:
            delta = current * previous.conj() * rotation
            votes[:, j - 1] = (delta.real / np.maximum(abs(delta), 1e-12)).mean(axis=1)
        previous = current
    score = (votes[:, SHIFTS] * SIGNS).mean(axis=2)
    k, shift = np.unravel_index(score.argmax(), score.shape)
    best = score[k, shift]
    runner = np.partition(score.ravel(), -2)[-2]
    if best < 0.72 or best - runner < 0.08:
        return None
    row = votes[k]
    # Count and its parity are consecutive. Never splice two control words.
    pos = (shift + 16) % 32
    bc = row[pos : pos + 5]
    if min(abs(bc)) < 0.35 or (bc < 0).sum() % 2:
        return None
    number = int((bc[:4] < 0) @ [8, 4, 2, 1])
    # Label the frame by the physical sample index of its first guard.
    epoch = (start + SYMBOL - 56 + (pos - 16 - number * 32) * SYMBOL) % (16 * BLOCK)
    return (float(residual + OFFSETS[k] * BIN), int(epoch), number, float(best))


def observations(iq, rows):
    prior = None
    for end, phase, strength, prominence, residual in rows:
        lock = None
        result = None
        if strength >= 0.12 and prominence >= 3:
            result = observe(iq, int(end), phase, residual)
        if result is not None and prior is not None:
            df = abs(result[0] - prior[0])
            dt = abs((result[1] - prior[1] + 8 * BLOCK) % (16 * BLOCK) - 8 * BLOCK)
            if df <= 30 and dt <= 24 and (result[2] - prior[2]) % 16 == 1:
                lock = result
        prior = result
        yield int(end), lock


def acquire(iq, rows):
    for end, lock in observations(iq, rows):
        if lock is not None:
            yield end, *lock

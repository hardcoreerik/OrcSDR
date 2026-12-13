"""Independent host MP1 station-information experiment. Native CS16 input only."""

import numpy as np
from hd_reference_sync import BLOCK, FFT, RATE, SYMBOL, observations
from scipy.fft import fft

# SY_IDD_1011s primary-main partition numbering and interleaver II.
# Paired partitions are visited even first, then odd.
_ORDER = np.array([5, 1, 9, 3, 7, 4, 8, 0, 6, 2])
PARTITIONS = np.concatenate((2 * _ORDER, 2 * _ORDER + 1))
LOW_EDGE = np.r_[np.arange(-546, -356, 19), np.arange(356, 546, 19)][PARTITIONS]
REFS = np.stack((LOW_EDGE, LOW_EDGE + 19))
RSID = ((abs(REFS) - 356) // 19) % 4
FIRST = 365440 // (20 * 16)
INDICES = np.arange(FIRST, FIRST + 10)
ROWS = 11 * INDICES % 32
COLS = (11 * INDICES + INDICES // 288) % 36
CARRIERS = LOW_EDGE[None, :] + 1 + COLS[:, None] // 2
DELAY = 56
CORRECT = np.exp(-2j * np.pi * DELAY * np.arange(FFT) / FFT).astype(np.complex64)


def pilot(block, rows=ROWS):
    # Differential primary reference for a basic FM MP1 waveform.
    control = np.zeros((32, 2, 20), np.uint8)
    control[[1, 2, 5, 9, 21, 22, 23, 30]] = 1
    control[10] = RSID >> 1
    control[11] = RSID & 1
    control[13] = control[10] ^ control[11]
    for bit in range(4):
        control[19 - bit] = (block >> bit) & 1
    control[20] = block.bit_count() & 1
    return (
        np.bitwise_xor.accumulate(control, axis=0)[rows].astype(np.float32) * 2 - 1
    ) * (1 + 1j)


def extract(iq, start, hz, block):
    """Only ten rows contain PIDS. Estimate the channel at both bounding pilots."""
    if start < 0 or start + BLOCK - DELAY > len(iq):
        raise ValueError("incomplete block")
    expected = pilot(int(block))
    osc = np.exp(-2j * np.pi * hz * np.arange(FFT) / RATE).astype(np.complex64)
    soft = np.empty((2, 10, 20), np.float32)
    for i, row in enumerate(ROWS):
        offset = start + row * SYMBOL + DELAY
        span = iq[offset : offset + FFT]
        work = np.empty(FFT, np.complex64)
        work.real = span[:, 0]
        work.imag = span[:, 1]
        work *= osc
        bins = fft(work, overwrite_x=True) * CORRECT
        for flip, sign in enumerate((-1, 1)):
            anchors = bins[sign * REFS]
            points = bins[sign * CARRIERS[i]]
            if sign < 0:
                anchors = anchors.conj()
                points = points.conj()
            channel = anchors * expected[i].conj() * 0.5
            fraction = (1 + COLS[i] // 2) / 19
            gain = channel[0] * (1 - fraction) + channel[1] * fraction
            z = points * gain.conj()
            soft[flip, i] = z.imag if COLS[i] & 1 else z.real
    return soft.reshape(2, 200)


def whitening():
    sequence = [1] * 10 + [0]
    for i in range(80):
        sequence.append(sequence[i] ^ sequence[i + 9])
    return np.array(sequence[11:], np.uint8)


MASK = whitening()
STATES = np.arange(64)
PARENT = STATES % 32 * 2
BRANCH = np.array(
    [
        [1 if (word & g).bit_count() % 2 else -1 for g in (0o133, 0o171, 0o165)]
        for word in range(128)
    ],
    np.float32,
)


def decode(soft):
    # Rate 2/5. Insert an erasure at each missing sixth transmitted position.
    metrics = np.zeros((40, 6), np.float32)
    metrics[:, :5] = soft.reshape(40, 5)
    weights = metrics.reshape(80, 3) @ BRANCH[::2].T
    # Warm up with one circular traversal. Both predecessor branches are complements.
    scores = np.zeros(64, np.float32)
    decisions = np.empty((80, 64), np.bool_)
    for _ in range(2):
        for i, w in enumerate(weights):
            a = scores[PARENT] + w
            b = scores[PARENT + 1] - w
            decisions[i] = b > a
            np.maximum(a, b, out=scores)
    state = final = int(scores.argmax())
    bits = np.empty(80, np.uint8)
    for i in range(79, -1, -1):
        bits[i] = state >> 5
        state = int(PARENT[state]) + int(decisions[i, state])
    if state != final:
        return None
    return (bits ^ MASK).reshape(10, 8)[:, ::-1].flatten()


def number(bits):
    return int("".join(str(int(x)) for x in bits), 2)


def crc(body):
    # Polynomial division in forward register order, reflect at the interface.
    value = number(body[::-1]) << 16
    while value.bit_length() > 16:
        value ^= 0x1080B << (value.bit_length() - 17)
    return (int(f"{value:016b}"[::-1], 2) ^ 0x955) & 4095


def checked(bits):
    return bits is not None and len(bits) == 80 and crc(bits[:68]) == number(bits[68:])


def identity(bits):
    """Only the tested compact short-name plus station-ID message combination."""
    if (
        not checked(bits)
        or number(bits[:6]) != 17
        or number(bits[26:32])
        or number(bits[42:45])
    ):
        return None
    letters = [number(bits[i : i + 5]) for i in (6, 11, 16, 21, 32, 37)]
    if max(letters) > 25:
        return None
    text = "".join(chr(65 + i) for i in letters)
    return text[:4], text[4:], number(bits[45:64])


def blocks(iq, rows):
    """New stream per tune. Return a unique CRC-valid word alongside the confirmed station."""
    pending = active = None
    previous = last = 0
    for end, lock in observations(iq, rows):
        if lock is None:
            pending = active = None
            yield end, None, None, None, None
            continue
        hz, epoch, _, _ = lock
        n = (end + 32 - epoch) // BLOCK - 1
        start = epoch + n * BLOCK
        if abs(start - previous - BLOCK) > 24 or end - last >= 16 * BLOCK:
            pending = active = None
        previous = start
        candidates = []
        if start >= 0:
            for side, soft in enumerate(extract(iq, start, hz, n % 16)):
                bits = decode(soft)
                if checked(bits):
                    candidates.append((side, bits))
        side = None
        if len(candidates) == 1:
            side, bits = candidates[0]
            if pending and pending[0] != side:
                pending = active = None
            item = identity(bits)
            if item is not None:
                key = (side, *item)
                active = key if key == pending else None
                pending = key
                last = end
        yield end, side, active, bits if side is not None else None, (start, hz, n % 16)


def receive_frames(iq, rows):
    for end, side, station, word, _ in blocks(iq, rows):
        yield end, side, station, word


def receive(iq, rows):
    for end, side, station, _ in receive_frames(iq, rows):
        yield end, side, station

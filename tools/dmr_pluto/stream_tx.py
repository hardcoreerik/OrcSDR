#!/usr/bin/env python3
"""Play a transmit buffer exactly once, as a stream of small blocks, through OrcAnomaly's Pluto object.

Why: the lab board (firmware v2.3) plays only the first 16 MiB (1.75 s at 2.4 MS/s) of a longer cyclic buffer and then goes quiet while
every attribute still reads "transmitting". Found 2026-12-03 on a cabled test.

The firmware's starve watchdog (tx_starve_timeout_ms, 250 ms) stays armed. Blocks are short enough that a healthy stream feeds it in time, so a
stalled or killed host is muted by the board itself. The same watchdog ends the transmission, which is why silent blocks follow the data:
what it cuts off is silence. This module relies on the caller having tuned the radio; it never changes the watchdog setting.
"""
import time

import numpy as np

CYCLIC_LIMIT_BYTES = 16 * 1024 * 1024   # longest cyclic buffer that plays completely on the lab board
BLOCK_SAMPLES = 1 << 18                 # 109 ms at 2.4 MS/s, well inside the 250 ms watchdog
KERNEL_BLOCKS = 16                      # about 1.7 s queued, to ride out network jitter
MAX_SECONDS = 60.0
ATTEN_TOLERANCE_DB = 0.3


class StreamRefused(RuntimeError):
    """A safety rule was broken; the transmitter has been silenced or was never started."""


def require_full_dac_rate(radio, converter_rate):
    """Refuses to go on if the DAC core is set to an eighth of the converter rate. That engages the FPGA's transmit interpolator, which does not
    work on this board: TX1 emits nothing (devkit docs/block-design.md; confirmed here 2026-12-03)."""
    got = str(radio.dma[0].attrs['sampling_frequency'].value).strip()
    if abs(int(got) - converter_rate) > 10:
        raise StreamRefused(f'DAC core is at {got} S/s, not {converter_rate}: the transmit interpolator is engaged and TX1 would emit nothing')


def blocks_for(iq_int16,block=BLOCK_SAMPLES, kernel_blocks=KERNEL_BLOCKS):
    """(data blocks, silent blocks): the data padded to whole blocks, then enough silence to cover everything still queued."""
    n = len(iq_int16) // 2
    count = (n + block - 1) // block
    padded = np.zeros(count * block * 2, np.int16)
    padded[:n * 2] = iq_int16[:n * 2]
    data = [padded[i * block * 2:(i + 1) * block * 2] for i in range(count)]
    silent = [np.zeros(block * 2, np.int16) for _ in range(kernel_blocks + 4)]
    return data, silent


def play_once(radio, iq_int16, atten_db, rate, iio_module, block=BLOCK_SAMPLES, kernel_blocks=KERNEL_BLOCKS, clock=time.time):
    """Streams the data once and silences the transmitter. Returns a result dict; completed=False means part of the data was not sent."""
    if radio.lo_hz is None or not (radio.band[0] <= radio.lo_hz <= radio.band[1]):
        raise StreamRefused('LO not set inside the permitted band')
    if atten_db < radio.min_atten:
        raise StreamRefused(f'atten {atten_db} dB below floor {radio.min_atten}')
    if block / rate > 0.2:
        raise StreamRefused('block longer than 0.2 s would trip the 250 ms watchdog')
    data, silent = blocks_for(iq_int16, block, kernel_blocks)
    seconds = len(data) * block / rate
    if seconds > MAX_SECONDS:
        raise StreamRefused(f'{seconds:.1f} s is longer than the {MAX_SECONDS:.0f} s bound')
    sent, reason, started = 0, None, None
    before = after = (None, None)
    try:
        radio.silence()
        for ch in radio.dma:
            ch.enabled = True
        radio.txdev.set_kernel_buffers_count(kernel_blocks)
        buf = iio_module.Buffer(radio.txdev, block, False)
        for index, chunk in enumerate(data + silent):
            buf.write(bytearray(chunk.tobytes()))
            if index == 0:
                radio._set_atten(atten_db)      # before and after the first push: starting a buffer restores a cached attenuation
            buf.push()
            if index == 0:
                radio.tx_lo.attrs['powerdown'].value = '0'
                radio._set_atten(atten_db)
                started, before = clock(), radio.dma_counters()
            got = radio.tx_atten_db()
            if got is None:
                raise StreamRefused('attenuation unreadable; transmitter silenced')
            if got + ATTEN_TOLERANCE_DB < radio.min_atten:
                raise StreamRefused(f'board reports {got} dB, below the {radio.min_atten} dB floor; transmitter silenced')
            if got > atten_db + ATTEN_TOLERANCE_DB:
                if index < len(data):
                    reason = f'muted by the board after {index} of {len(data)} data blocks (attenuation reads {got} dB)'
                break
            if got < atten_db - ATTEN_TOLERANCE_DB:
                raise StreamRefused(f'board reports {got} dB, planned {atten_db} dB; transmitter silenced')
            if index < len(data):
                sent = index + 1
            if clock() - started > MAX_SECONDS:
                reason = 'time bound reached'
                break
        after = radio.dma_counters()
    finally:
        radio.silence()
    underflows = None if before[1] is None or after[1] is None else after[1] - before[1]
    return {'completed': reason is None and sent == len(data), 'reason': reason, 'data_blocks': len(data), 'data_blocks_sent': sent,
            'seconds': round(seconds, 3), 'dma_underflows': underflows}

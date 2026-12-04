#!/usr/bin/env python3
"""Run the lab Pluto at 600 kS/s through the AD9361's own FIR, so a repeating buffer under 16 MiB holds about 6.9 s.

This is the devkit's route below 2.083 MS/s (never the FPGA's 8x interpolator, which emits nothing on this board). The filter is loaded by
pyadi-iio's sample-rate setter, which also turns it on. Leaving puts the rate back first and only then turns the filter off; the other order is
invalid below 2.083 MS/s (devkit references/talking-to-the-board.md). The filter is turned off with the one combined switch (phy channel
"out"): switching transmit and receive off one at a time left receive on and failed with EINVAL on 2026-12-03. Both steps run with the transmitter silenced; changing the rate makes the
AD9361 recalibrate, as every retune already does. The loaded coefficients stay in the chip, disabled, until the next reboot.
"""
import gc

RATE = 600_000                  # converter and host rate
DEFAULT_OFFSET_HZ = 100_000     # carrier above the LO; inside the filter's flat part, LO leak 100 kHz away
DEFAULT_GAP_S = 0.5


class FilterRefused(RuntimeError):
    """The board did not end up at the asked-for rate or filter state."""


def _check(radio, rate, enabled):
    got = int(str(radio.tx_v0.attrs['sampling_frequency'].value).strip())
    fir = str(radio.tx_v0.attrs['filter_fir_en'].value).strip()
    if abs(got - rate) > 10:
        raise FilterRefused(f'board is at {got} S/s, not {rate}')
    if fir != ('1' if enabled else '0'):
        raise FilterRefused(f'filter_fir_en reads {fir}, expected {int(enabled)}')


def filter_off(radio, converter_rate):
    """Turns the filter off for transmit and receive together, then writes the converter rate again (it reads 1 S/s low while the filter is on)."""
    radio.phy.find_channel('out', False).attrs['voltage_filter_fir_en'].value = '0'
    radio.tx_v0.attrs['sampling_frequency'].value = str(converter_rate)


def enter(radio, sdr, rate=RATE):
    """sdr: a pyadi-iio AD9361 object on the same board."""
    radio.silence()
    radio.rxbuf = None
    gc.collect()
    sdr.sample_rate = rate
    radio.silence()
    _check(radio, rate, True)


def leave(radio, sdr, converter_rate):
    radio.silence()
    sdr.sample_rate = converter_rate
    filter_off(radio, converter_rate)
    radio.silence()
    _check(radio, converter_rate, False)
    if str(radio.rx_v0.attrs['filter_fir_en'].value).strip() != '0':
        raise FilterRefused('receive filter is still on')

"""Host tests for stream_tx.py with a stand-in radio. No hardware, no iio."""
import numpy as np
import pytest

import stream_tx as s


class Attr:
    value = '1'


class Chan:
    enabled = False


class Radio:
    lo_hz, band, min_atten = 914.85e6, (902.2e6, 927.8e6), 20.0

    def __init__(self, mute_after=None, louder_after=None):
        self.dma = [Chan(), Chan()]
        self.tx_lo = type('L', (), {'attrs': {'powerdown': Attr()}})()
        self.txdev = type('D', (), {'set_kernel_buffers_count': lambda _self, n: None})()
        self.atten, self.pushed, self.silenced, self.mute_after, self.louder_after = 89.75, [], 0, mute_after, louder_after

    def silence(self):
        self.silenced += 1
        self.atten = 89.75

    def _set_atten(self, a):
        self.atten = a

    def tx_atten_db(self):
        if self.louder_after is not None and len(self.pushed) > self.louder_after:
            return 5.0
        if self.mute_after is not None and len(self.pushed) > self.mute_after:
            return 89.75
        return self.atten

    def dma_counters(self):
        return (0, 0)


def fake_iio(radio):
    class Buffer:
        def __init__(self, dev, n, cyclic):
            assert cyclic is False
            self.n = n

        def write(self, b):
            assert len(b) == self.n * 4
            self.last = np.frombuffer(bytes(b), np.int16)

        def push(self):
            radio.pushed.append(self.last.copy())
    return type('M', (), {'Buffer': Buffer})


def iq(samples):
    return np.arange(1, samples * 2 + 1, dtype=np.int16)


def run(radio, samples=2500, atten=40.0):
    return s.play_once(radio, iq(samples), atten, 2_400_000, fake_iio(radio), block=1000, kernel_blocks=4)


def test_every_sample_sent_once_then_silence():
    r = Radio()
    res = run(r)
    assert res['completed'] and res['data_blocks_sent'] == res['data_blocks'] == 3
    sent = np.concatenate(r.pushed)
    assert np.array_equal(sent[:5000], iq(2500)) and not sent[5000:].any()
    assert len(r.pushed) == 3 + 4 + 4 and r.atten == 89.75


def test_board_mute_during_data_is_reported():
    r = Radio(mute_after=1)
    res = run(r)
    assert not res['completed'] and 'muted by the board' in res['reason'] and r.atten == 89.75


def test_board_mute_in_the_silent_tail_is_the_normal_end():
    r = Radio(mute_after=5)
    assert run(r)['completed']


def test_louder_than_floor_silences_and_raises():
    r = Radio(louder_after=1)
    with pytest.raises(s.StreamRefused):
        run(r)
    assert r.atten == 89.75


def test_refusals_before_anything_is_pushed():
    for kwargs, radio in (({'atten': 10.0}, Radio()), ({}, Radio())):
        if not kwargs:
            radio.lo_hz = 433e6
        with pytest.raises(s.StreamRefused):
            run(radio, **kwargs)
        assert not radio.pushed


def test_longer_than_bound_refused():
    r = Radio()
    with pytest.raises(s.StreamRefused):
        s.play_once(r, iq(2500), 40.0, 40, fake_iio(r), block=8, kernel_blocks=4)
    assert not r.pushed


def test_real_block_size_feeds_the_watchdog():
    assert s.BLOCK_SAMPLES / 2_400_000 < 0.2


class RateAttr:
    def __init__(self, value):
        self.value = value


def test_engaged_interpolator_is_refused():
    r = Radio()
    r.dma[0].attrs = {'sampling_frequency': RateAttr('2399999')}
    s.require_full_dac_rate(r, 2_400_000)
    r.dma[0].attrs['sampling_frequency'].value = '299999'
    with pytest.raises(s.StreamRefused):
        s.require_full_dac_rate(r, 2_400_000)

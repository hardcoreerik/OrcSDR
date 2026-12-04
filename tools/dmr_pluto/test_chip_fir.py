"""Host tests for chip_fir.py with stand-ins for the radio and pyadi. No hardware."""
import pytest

import chip_fir as c


class Attr:
    def __init__(self, value):
        self.value = value


class Channel:
    def __init__(self):
        self.attrs = {'sampling_frequency': Attr('2399999'), 'filter_fir_en': Attr('0')}


class Combined:
    """The phy "out" channel: one switch for both directions, as on the board."""
    def __init__(self, radio):
        self.attrs = {'voltage_filter_fir_en': self}
        self.radio = radio

    def _set(self, v):
        for ch in (self.radio.tx_v0, self.radio.rx_v0):
            ch.attrs['filter_fir_en'].value = v

    value = property(None, _set)


class Radio:
    def __init__(self):
        self.tx_v0, self.rx_v0, self.rxbuf, self.log = Channel(), Channel(), object(), []
        combined = Combined(self)
        self.phy = type('P', (), {'find_channel': lambda _s, name, out: combined if (name, out) == ('out', False) else None})()

    def silence(self):
        self.log.append('silence')


class Sdr:
    """Like pyadi's setter: changes the rate and leaves the filter on."""
    def __init__(self, radio, sticks=True):
        self.radio, self.sticks = radio, sticks

    def _set(self, rate):
        self.radio.log.append(f'rate {rate}')
        if self.sticks:
            self.radio.tx_v0.attrs['sampling_frequency'].value = str(rate - 1)
            for ch in (self.radio.tx_v0, self.radio.rx_v0):
                ch.attrs['filter_fir_en'].value = '1'

    sample_rate = property(None, _set)


def test_enter_then_leave_restores_rate_and_filter_with_tx_silent_around_changes():
    r = Radio()
    sdr = Sdr(r)
    c.enter(r, sdr)
    assert r.rxbuf is None and r.log == ['silence', 'rate 600000', 'silence']
    c.leave(r, sdr, 2_400_000)
    assert r.tx_v0.attrs['filter_fir_en'].value == '0' == r.rx_v0.attrs['filter_fir_en'].value
    assert r.tx_v0.attrs['sampling_frequency'].value == '2400000' and r.log[-1] == 'silence'


def test_enter_refuses_a_board_that_kept_its_rate():
    r = Radio()
    with pytest.raises(c.FilterRefused):
        c.enter(r, Sdr(r, sticks=False))


def test_the_default_call_buffer_fits():
    seconds = 6.365 + c.DEFAULT_GAP_S
    assert seconds * c.RATE * 4 < 16 * 1024 * 1024

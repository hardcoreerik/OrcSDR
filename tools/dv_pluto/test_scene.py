"""Host tests for scene.py and the NXDN generator's identities. No external encoder, no hardware."""
import numpy as np
import pytest

import nxdn_gen
import scene

import inject


def test_two_stations_of_each_mode_each_with_its_own_channel_and_identity():
    modes = sorted(s["mode"].rstrip("0123456789") if s["mode"].startswith("nxdn") else s["mode"] for s in scene.STATIONS)
    assert modes == sorted(["dmr", "nxdn", "p25", "ysf", "dstar"] * 2)
    assert {s["mode"] for s in scene.STATIONS if s["mode"].startswith("nxdn")} == {"nxdn48", "nxdn96"}
    offsets = sorted(s["offset_hz"] for s in scene.STATIONS)
    assert np.all(np.diff(offsets) == 25_000) and max(map(abs, offsets)) <= inject.MAX_OFFSET_HZ and 0 not in offsets
    assert len({repr(sorted(s["id"].items())) for s in scene.STATIONS}) == len(scene.STATIONS)
    assert len({s["speech"] for s in scene.STATIONS}) == len(scene.STATIONS)


def test_the_scan_strings_list_every_channel_in_order():
    strings = scene.scan_strings()
    assert strings["range"] == "RTL_DV RANGE 444.8875 445.1125 25"
    entries = strings["plan"].split(" ", 2)[2].split(",")
    assert len(entries) == 10 and entries == sorted(entries) and entries[0] == "444.8875:dmr" and entries[-1] == "445.1125:dstar"


def test_a_station_cut_out_of_a_mix_comes_back_without_its_neighbour():
    tone = np.exp(2j * np.pi * 1000 * np.arange(48000) / 48000)
    calls = [dict(baseband=tone, offset_hz=12_500.0, start_s=0.5, snr_db=30.0, name="a"),
             dict(baseband=tone, offset_hz=37_500.0, start_s=0.5, snr_db=30.0, name="b")]
    r, n = np.random.default_rng(1), 2 * inject.FS
    iq, label = inject.mix((r.standard_normal(n) + 1j * r.standard_normal(n)), calls)
    y = scene.cut_out(iq, label["calls"][0])[9600:38400]
    spectrum = np.abs(np.fft.fft(y)) ** 2
    peak = np.fft.fftfreq(len(y), 1 / 48000)[np.argmax(spectrum)]
    assert abs(peak - 1000) < 5 and abs(np.mean(np.abs(y)) - 1) < 0.1
    assert spectrum.max() / spectrum.sum() > 0.97


@pytest.mark.parametrize("rate", [48, 96])
def test_nxdn_identity_changes_the_air_bits_and_defaults_do_not_move(rate):
    words = [bytes(range(9))] * 16
    plain = nxdn_gen.build(rate, words)
    assert plain == nxdn_gen.build(rate, words, 1, 2, 1)
    other = nxdn_gen.build(rate, words, 3001, 4001, 3)
    assert len(other) == len(plain) and other != plain
    with pytest.raises(ValueError):
        nxdn_gen.build(rate, words, 0, 2, 1)

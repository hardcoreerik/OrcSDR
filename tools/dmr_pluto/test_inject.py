"""Host tests for inject.py and the mixed-buffer path of pluto_tx.py. Synthetic background; no hardware."""
import json
import subprocess
import sys
from pathlib import Path

import numpy as np
import pytest
from scipy.signal import resample_poly

import dmr_gen
import inject

HERE = Path(__file__).resolve().parent


def noise(seconds=3.0, rms=0.004, seed=1):
    r = np.random.default_rng(seed)
    n = int(seconds * inject.FS)
    return ((r.standard_normal(n) + 1j * r.standard_normal(n)) * rms / np.sqrt(2)).astype(np.complex64)


@pytest.fixture(scope="module")
def baseband():
    dibits, _ = dmr_gen.build_call(dmr_gen.read_frames(HERE / "test_frames_18.txt"), 4106008, 6011885, 8, 1, 1)
    return dmr_gen.modulate48(dibits)


def call(baseband, **over):
    return dict(dict(baseband=baseband, offset_hz=100_000.0, start_s=0.5, snr_db=20.0, name="c.npz"), **over)


def as_complex(iq):
    return (iq[0::2].astype(np.float64) + 1j * iq[1::2]) / 32767


def test_the_injected_call_has_the_asked_snr_place_and_time(baseband):
    bg = noise()
    iq, label = inject.mix(bg, [call(baseband)])
    plain, _ = inject.mix(bg, [])
    added = as_complex(iq) - as_complex(plain)
    truth = label["calls"][0]
    first, length = int(0.5 * inject.FS), int(truth["seconds"] * inject.FS)
    assert np.abs(added[:first - 10]).max() < 1e-4 and np.abs(added[first + length + 10:]).max() < 1e-4
    inside = added[first + 1000:first + length - 1000]
    snr = 10 * np.log10(np.mean(np.abs(inside) ** 2) / inject.noise_power(as_complex(plain)))
    assert abs(snr - 20.0) < 0.5
    assert inject.channel_power(inside, 100_000.0) > 0.95 * np.mean(np.abs(inside) ** 2)
    assert abs(truth["background_in_channel_db"]) < 1.5           # white noise: nothing else in the channel


def test_the_background_is_scaled_and_its_dc_removed(baseband):
    iq, label = inject.mix(noise() + 0.05, [], bg_dbfs=-30.0)
    x = as_complex(iq)
    assert abs(20 * np.log10(np.sqrt(np.mean(np.abs(x) ** 2))) + 30.0) < 0.2
    assert abs(x.mean()) < 1e-4
    assert len(iq) % 16 == 0 and len(iq) * 2 <= inject.stream_tx.CYCLIC_LIMIT_BYTES


def test_a_long_capture_is_cut_to_what_plays_back_whole():
    iq, label = inject.mix(noise(8.0), [])
    assert len(iq) * 2 <= inject.stream_tx.CYCLIC_LIMIT_BYTES and label["seconds"] > 6.9


@pytest.mark.parametrize("over, words", [(dict(start_s=2.5), "does not fit"), (dict(offset_hz=150_000.0), "beyond"),
                                         (dict(snr_db=70.0), "clip")])
def test_refusals(baseband, over, words):
    with pytest.raises(inject.Refused, match=words):
        inject.mix(noise(), [call(baseband, **over)])


def test_silence_is_refused():
    with pytest.raises(inject.Refused, match="silent"):
        inject.mix(np.zeros(inject.FS, np.complex64), [])


def test_files_stay_outside_the_repository():
    with pytest.raises(inject.Refused, match="inside the repository"):
        inject.outside_repository(HERE / "bg.npz")


def test_mixed_file_plays_through_the_transmit_tool(tmp_path, baseband):
    np.savez(tmp_path / "bg.npz", background=noise(), label=json.dumps(dict(kind="background", fs=inject.FS, rx_lo_hz=444.9e6, rx_gain_db=40)))
    np.savez(tmp_path / "call.npz", baseband=baseband, label="{}")
    inject.main(["mix", str(tmp_path / "bg.npz"), "--call", f"{tmp_path / 'call.npz'}:100000:0.5:20", "--out", str(tmp_path / "mix.npz")])
    base = [sys.executable, str(HERE / "pluto_tx.py"), str(tmp_path / "mix.npz"), "--dry-run", "--channel-hz", "445.0e6", "--atten-db", "40",
            "--physical-pad-db", "30"]
    ok = subprocess.run(base + ["--chip-fir"], capture_output=True, text=True)
    assert ok.returncode == 0, ok.stderr
    plan = json.loads(ok.stdout.split("NOTE")[0])
    peak = np.abs(np.load(tmp_path / "mix.npz")["iq"].astype(np.int32)).max() / 32767
    assert plan["expected_level_at_receiver_dbm_estimate"] == round(19 - 40 - 30 + 20 * np.log10(peak), 1)
    assert plan["mixed_calls"][0]["level_at_receiver_dbm_estimate"] < plan["expected_level_at_receiver_dbm_estimate"]
    refused = subprocess.run(base, capture_output=True, text=True)
    assert refused.returncode != 0 and "--chip-fir" in refused.stderr

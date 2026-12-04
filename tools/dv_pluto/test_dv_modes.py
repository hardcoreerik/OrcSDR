#!/usr/bin/env python3
"""Host checks for dv_modes.py (no radio, no external encoder). Run: python tools/dv_pluto/test_dv_modes.py"""
import unittest
import numpy as np
import cu8_to_cf32
import disc_wav_to_cf32
import dv_modes as m

def slice4(f, outer):
    s = f / outer
    return np.where(s >= 0, np.where(s > 2 / 3, 1, 0), np.where(s < -2 / 3, 3, 2))

class Modes(unittest.TestCase):
    def test_capture_conversion_moves_the_carrier_to_zero(self):
        n = np.arange(96000)
        tone = 60 * np.exp(2j * np.pi * 251000 * n / 960000)      # 1 kHz above the stated offset
        raw = np.empty(2 * len(n), np.uint8)
        raw[0::2] = np.round(tone.real + 127.4); raw[1::2] = np.round(tone.imag + 127.4)
        y = cu8_to_cf32.convert(raw, 960000, 250000)[100:-100]
        self.assertEqual(len(y), 4800 - 200)
        step = np.angle(y[1:] * np.conj(y[:-1])) * 48000 / (2 * np.pi)
        self.assertAlmostEqual(float(np.median(step)), 1000.0, delta=20.0)

    def test_x25_check_value(self):
        self.assertEqual(m.x25(b'123456789'), 0x906E)

    def test_c4fm_eye_is_open_for_both_shapes(self):
        dib = np.random.default_rng(1).integers(0, 4, 2000)
        for kind, outer in (('p25', 1800.0), ('ysf', 2700.0)):
            f = m.shape_c4fm(dib, outer, kind)
            if kind == 'p25':                       # the receiver's half of the P25 pair is an integrate-and-dump
                f = np.convolve(f, np.ones(10) / 10, 'same')
            errors = min(int((slice4(np.roll(f, -d)[:len(dib) * 10:10], outer)[20:-20] != dib[20:-20]).sum()) for d in range(-5, 6))
            self.assertEqual(errors, 0, kind)

    def test_dstar_stream_layout(self):
        frames = ['01' * 48, '10' * 48]
        bits = m.dstar_stream(frames, 'N0CALL', 'CQCQCQ')
        self.assertEqual(''.join(map(str, bits[64:79])), '111011001010000')
        self.assertEqual(len(bits), 64 + 15 + 660 + 2 * 96 + 32 + 16)
        self.assertEqual(''.join(map(str, bits[739:835])), frames[0])

    def test_dstar_gmsk_recovers_bits(self):
        bits = np.random.default_rng(2).integers(0, 2, 1000)
        f = m.shape_gmsk(bits)
        self.assertTrue(np.array_equal((f[5::10] > 0).astype(int), bits))

    def test_bad_input_is_refused(self):
        a = m.parser().parse_args(['p25', 'x', 'y'])
        for mode, text in (('p25', '01249'), ('dmr', 'ABCD'), ('dstar', '0101')):
            with self.assertRaises(SystemExit):
                m.build(mode, text, a)

    def test_label_has_what_pluto_tx_needs(self):
        a = m.parser().parse_args(['ysf', 'x', 'y'])
        bb, label = m.build('ysf', '0123' * 120, a)
        for key in ('seconds', 'src', 'dst', 'cc', 'slot', 'frames_sent'):
            self.assertIn(key, label)
        self.assertTrue(np.allclose(np.abs(bb), 1.0, atol=1e-5))

class DiscriminatorWav(unittest.TestCase):
    def test_tone_returns_as_fm_deviation(self):
        t = np.arange(44100) / 44100
        pcm = np.round((0.01 + 0.2 * np.sin(2 * np.pi * 300 * t)) * (2 ** 23 - 1)).astype(np.int32)
        y = disc_wav_to_cf32.convert(disc_wav_to_cf32.pcm24(pcm.astype('<i4').view(np.uint8).reshape(-1, 4)[:, :3].tobytes()), 44100)
        hz = np.angle(y[1:] * np.conj(y[:-1])) * 48000 / (2 * np.pi)
        hz = hz[1000:-1000]
        self.assertEqual(len(y), 48000)
        self.assertLess(abs(np.mean(hz)), 20)  # the DC offset is removed
        self.assertAlmostEqual(np.percentile(np.abs(hz), 95), 2700, delta=40)


if __name__ == '__main__':
    unittest.main()

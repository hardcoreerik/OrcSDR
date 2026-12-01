"""Unit tests for acquisition fetch and characterization helpers."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import characterize  # noqa: E402
import fetch  # noqa: E402


class AcquisitionTests(unittest.TestCase):
    def test_parse_mhz_to_hz_exact(self):
        self.assertEqual(characterize.parse_mhz_to_hz('463.400'), (463_400_000, 3, 'ok'))
        self.assertEqual(characterize.parse_mhz_to_hz('00003700.00000000'), (3_700_000_000, 8, 'ok'))
        self.assertEqual(characterize.parse_mhz_to_hz('100.000001'), (100_000_001, 6, 'ok'))
        self.assertEqual(characterize.parse_mhz_to_hz('100.0000005'), (None, 7, 'fractional_hz'))
        self.assertEqual(characterize.parse_mhz_to_hz(''), (None, None, 'blank'))
        self.assertEqual(characterize.parse_mhz_to_hz('0'), (None, 0, 'zero_or_neg'))
        self.assertEqual(characterize.parse_mhz_to_hz('bad'), (None, None, 'invalid'))

    def test_parse_hz_int(self):
        self.assertEqual(characterize.parse_hz_int('778000000'), (778_000_000, 'ok'))
        self.assertEqual(characterize.parse_hz_int('100.5'), (None, 'fractional_hz'))
        self.assertEqual(characterize.parse_hz_int('0'), (None, 'zero_or_neg'))

    def test_classify_fr_em(self):
        self.assertEqual(characterize.classify_fr_em('463.4', '', '463.400'), 'exact_match')
        self.assertEqual(characterize.classify_fr_em('100.0', '101.0', '100.5'), 'in_block')
        self.assertEqual(characterize.classify_fr_em('100.0', '101.0', '102.0'), 'mismatch')
        self.assertEqual(characterize.classify_fr_em('100.0', '', ''), 'blank_em')
        self.assertEqual(characterize.classify_fr_em('100.0', '', 'abc'), 'malformed_or_non_int_em')

    def test_distribution_stats(self):
        d = characterize.distribution_stats({1: 1, 2: 3, 3: 10, 4: 500})
        self.assertEqual(d['unique_keys'], 4)
        self.assertEqual(d['total_records'], 514)
        self.assertEqual(d['quantiles']['min'], 1)
        self.assertEqual(d['quantiles']['max'], 500)
        self.assertEqual(d['histogram']['1'], 1)
        self.assertEqual(d['histogram']['2_5'], 1)
        self.assertEqual(d['histogram']['6_20'], 1)
        self.assertEqual(d['histogram']['101_1000'], 1)

    def test_fetch_ua_constant(self):
        self.assertIn('OrcSDR-research-acquisition', fetch.UA)


if __name__ == '__main__':
    unittest.main()

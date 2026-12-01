"""Unit tests for tiny_index builder, FIPS matching, and privacy scanner."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_tiny_index as bti  # noqa: E402
import privacy_scan  # noqa: E402


class TinyIndexTests(unittest.TestCase):
    def test_parse_mhz_to_hz_and_invalid_cases(self):
        self.assertEqual(bti.parse_mhz_to_hz('463.40000000'), (463_400_000, 'ok'))
        self.assertEqual(bti.parse_mhz_to_hz('155.160'), (155_160_000, 'ok'))
        self.assertEqual(bti.parse_mhz_to_hz('463.4000005'), (None, 'fractional_hz'))
        self.assertEqual(bti.parse_mhz_to_hz(''), (None, 'blank'))
        self.assertEqual(bti.parse_mhz_to_hz('0'), (None, 'zero_or_neg'))
        self.assertEqual(bti.parse_mhz_to_hz('-150.0'), (None, 'invalid'))

    def test_privacy_entity_filter(self):
        self.assertFalse(privacy_scan.is_public_entity('L', 'I', '', 'SMITH, JOHN', 'JOHN', 'SMITH'))
        self.assertFalse(privacy_scan.is_public_entity('L', 'T', '', 'DOE FAMILY TRUST', '', ''))
        self.assertFalse(privacy_scan.is_public_entity('L', '', '', 'UNKNOWN ENTITY', '', ''))
        self.assertFalse(privacy_scan.is_public_entity('CL', 'C', '', 'ACME CORP', '', ''))
        self.assertFalse(privacy_scan.is_public_entity('L', 'C', '', 'JONES, ROBERT A', '', ''))
        self.assertFalse(privacy_scan.is_public_entity('L', 'O', 'SOLE PROPRIETOR', 'BOB RADIO', '', ''))
        self.assertFalse(privacy_scan.is_public_entity('L', 'C', '', '0022030878', '', ''))
        self.assertFalse(privacy_scan.is_public_entity('L', 'G', '', 'COUNTY ROAD DEPT PO BOX 550', '', ''))
        self.assertTrue(privacy_scan.is_public_entity('L', 'G', '', 'LANE, COUNTY OF', '', ''))
        self.assertTrue(privacy_scan.is_public_entity('L', 'G', '', 'CITY OF EUGENE', '', ''))
        self.assertTrue(privacy_scan.is_public_entity('L', 'G', '', '911 Center Basement of Court House', '', ''))
        self.assertTrue(privacy_scan.is_public_entity('L', 'G', '', 'PUBLIC WATER SUPPLY DISTRICT #2 OF ST CHARLES COUNTY', '', ''))

    def test_county_fips_normalization(self):
        fips_map = {('OR', 'LANE'): '41039', ('MO', 'SAINT LOUIS'): '29189', ('VA', 'FAIRFAX'): '51059'}
        city_map = {('VA', 'FAIRFAX CITY'): '51600'}
        self.assertEqual(bti.resolve_fips('OR', 'LANE', fips_map, city_map), '41039')
        self.assertEqual(bti.resolve_fips('MO', 'ST. LOUIS', fips_map, city_map), '29189')
        self.assertEqual(bti.resolve_fips('VA', 'FAIRFAX CITY', fips_map, city_map), '51600')
        self.assertEqual(bti.resolve_fips('OR', 'NONEXISTENT', fips_map, city_map), '')

    def test_v2_columnar_and_callsign_shard_roundtrip(self):
        rows = [
            (463_400_000 + i * 12500, 463_400_000 + i * 12500, 0, 'YG', f'WQF{i:04d}', 'LANE COUNTY', 'OR', '41039')
            for i in range(10)
        ]
        f_raw, f_gz = bti.encode_freq_shard_v2(463_000_000, 463_999_999, 'point', rows)
        cs_items = sorted((r[4], r[3], r[5]) for r in rows)
        c_raw, c_gz = bti.encode_callsign_shard(cs_items)
        self.assertGreater(f_gz, 0)
        self.assertGreater(c_gz, 0)
        decoded = bti.decode_joined_records(json.loads(f_raw.decode('utf-8')), [json.loads(c_raw.decode('utf-8'))])
        self.assertEqual(decoded, rows)

    def test_privacy_scanner_catches_leaks(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / 'bad.json'
            p.write_text(json.dumps({'ent': ['user@example.com']}), encoding='utf-8')
            with self.assertRaises(privacy_scan.PrivacyViolationError):
                privacy_scan.scan_output_dir(td)

            p.write_text(json.dumps({'ent': ['123 MAIN STREET']}), encoding='utf-8')
            with self.assertRaises(privacy_scan.PrivacyViolationError):
                privacy_scan.scan_output_dir(td)

            p.write_text(json.dumps({'ent': ['0022030878']}), encoding='utf-8')
            with self.assertRaises(privacy_scan.PrivacyViolationError):
                privacy_scan.scan_output_dir(td)

            p.write_text(json.dumps({'lat': [44.0582]}), encoding='utf-8')
            with self.assertRaises(privacy_scan.PrivacyViolationError):
                privacy_scan.scan_output_dir(td)

            p.write_text(json.dumps({'ent': ['911 Center Basement of Court House', 'PUBLIC WATER SUPPLY DISTRICT #2 OF ST CHARLES COUNTY']}), encoding='utf-8')
            self.assertEqual(privacy_scan.scan_output_dir(td), 1)


if __name__ == '__main__':
    unittest.main()

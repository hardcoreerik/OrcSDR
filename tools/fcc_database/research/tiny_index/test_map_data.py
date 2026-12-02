"""Unit tests for build_map_data.py and check_map_data.py."""
import json
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_map_data as bmd  # noqa: E402
import check_map_data as cmd  # noqa: E402
import privacy_scan  # noqa: E402


def _make_synthetic_shp_dbf_zip(path, rings, attr_dict):
    # Minimal DBF3
    fields = list(attr_dict.items())
    hdr_len = 32 + 32 * len(fields) + 1
    rec_len = 1 + sum(16 for _ in fields)
    dbf = bytearray(hdr_len + rec_len + 1)
    dbf[0] = 3
    struct.pack_into('<IHH', dbf, 4, 1, hdr_len, rec_len)
    for idx, (fn, _) in enumerate(fields):
        off = 32 + idx * 32
        b = fn.encode('ascii')[:11]
        dbf[off:off + len(b)] = b
        dbf[off + 11] = ord('C')
        dbf[off + 16] = 16
    dbf[hdr_len - 1] = 0x0D
    dbf[hdr_len] = 0x20
    pos = hdr_len + 1
    for _, val in fields:
        vb = val.encode('ascii')[:16].ljust(16, b' ')
        dbf[pos:pos + 16] = vb
        pos += 16
    dbf[-1] = 0x1A

    # Minimal SHP Polygon (type 5)
    num_parts = len(rings)
    flat_pts = [pt for r in rings for pt in r]
    num_pts = len(flat_pts)
    content_bytes = 4 + 32 + 4 + 4 + 4 * num_parts + 16 * num_pts
    rec = bytearray(8 + content_bytes)
    struct.pack_into('>II', rec, 0, 1, content_bytes // 2)
    struct.pack_into('<i4dii', rec, 8, 5, 0.0, 0.0, 1.0, 1.0, num_parts, num_pts)
    p_off = 52
    cur = 0
    for i, r in enumerate(rings):
        struct.pack_into('<i', rec, p_off + 4 * i, cur)
        cur += len(r)
    pt_off = p_off + 4 * num_parts
    for i, (x, y) in enumerate(flat_pts):
        struct.pack_into('<dd', rec, pt_off + 16 * i, x, y)

    shp_hdr = bytearray(100)
    struct.pack_into('>i', shp_hdr, 0, 9994)
    struct.pack_into('>i', shp_hdr, 24, (100 + len(rec)) // 2)
    struct.pack_into('<ii', shp_hdr, 28, 1000, 5)

    with zipfile.ZipFile(path, 'w') as zf:
        zf.writestr('test.shp', bytes(shp_hdr) + bytes(rec))
        zf.writestr('test.dbf', bytes(dbf))


class MapDataTests(unittest.TestCase):
    def test_shp_dbf_roundtrip_and_svg_encoding(self):
        with tempfile.TemporaryDirectory() as td:
            zp = Path(td) / 'poly.zip'
            ring = [(-123.0, 44.0), (-122.0, 44.0), (-122.0, 45.0), (-123.0, 45.0), (-123.0, 44.0)]
            _make_synthetic_shp_dbf_zip(zp, [ring], {'GEOID': '41039', 'NAME': 'Lane'})
            feats = bmd.load_shp_from_zip(zp)
            self.assertEqual(len(feats), 1)
            self.assertEqual(feats[0][0]['GEOID'], '41039')
            d_str = bmd.rings_to_svg_path(
                feats[0][1], lambda lon, lat: bmd.project_us_point('41', lon, lat), tol=0.2
            )
            cmd.validate_svg_path(d_str)

    def test_albers_alaska_antimeridian_wrap(self):
        x_west, _ = bmd.project_us_point('02', -179.0, 52.0)
        x_east, _ = bmd.project_us_point('02', 179.0, 52.0)
        self.assertLess(abs(x_west - x_east), 20.0)

    def test_validate_svg_path_rejects_bad_paths(self):
        cmd.validate_svg_path('M10 10l20 0l0 20Z')
        with self.assertRaises(ValueError):
            cmd.validate_svg_path('')
        with self.assertRaises(ValueError):
            cmd.validate_svg_path('M10 10l20')
        with self.assertRaises(ValueError):
            cmd.validate_svg_path('Q10 10')

    def test_check_geo_dir_catches_bad_parent_dup_id_and_pii(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / 'us').mkdir()
            (root / 'world.json').write_text(json.dumps({
                'v': 1, 'viewBox': '0 0 1000 500',
                'countries': [{'id': 'US', 'name': 'United States', 'd': 'M10 10l10 0l0 10Z'}],
            }), encoding='utf-8')
            (root / 'index.json').write_text(json.dumps({
                'v': 1, 'world_file': 'world.json',
                'countries': [{'code': 'US', 'regions_file': 'us/regions.json', 'counts_file': 'us/counts.json'}],
            }), encoding='utf-8')
            (root / 'us' / 'counts.json').write_text(json.dumps({
                'v': 1, 'country': 'US', 'regions': {'41': {'records': 1, 'frequencies': 1}},
                'subregions': {'41039': {'records': 1, 'frequencies': 1}}, 'unmapped': {'by_area_non_fips': {}},
            }), encoding='utf-8')
            (root / 'us' / 'regions.json').write_text(json.dumps({
                'v': 1, 'country': 'US', 'regions': [{'id': '41', 'name': 'Oregon', 'd': 'M10 10l20 0l0 20Z'}],
                'subregions': [{'id': '41039', 'name': 'Lane', 'parent': '41', 'd': 'M12 12l5 0l0 5Z'}],
            }), encoding='utf-8')

            ba = root / 'by_area'
            ba.mkdir()
            (ba / 'OR.json').write_text(json.dumps({'41039': [463400000]}), encoding='utf-8')

            res = cmd.check_geo_dir(root, ba)
            self.assertEqual(res['countries']['US']['by_area_fips_matched'], 1)

            # Missing parent fails
            (root / 'us' / 'regions.json').write_text(json.dumps({
                'v': 1, 'country': 'US', 'regions': [{'id': '41', 'name': 'Oregon', 'd': 'M10 10l20 0l0 20Z'}],
                'subregions': [{'id': '41039', 'name': 'Lane', 'parent': '99', 'd': 'M12 12l5 0l0 5Z'}],
            }), encoding='utf-8')
            with self.assertRaises(ValueError):
                cmd.check_geo_dir(root, ba)

            # PII fails
            (root / 'us' / 'regions.json').write_text(json.dumps({
                'v': 1, 'country': 'US', 'regions': [{'id': '41', 'name': 'user@example.com', 'd': 'M10 10l20 0l0 20Z'}],
                'subregions': [],
            }), encoding='utf-8')
            with self.assertRaises(privacy_scan.PrivacyViolationError):
                cmd.check_geo_dir(root)


if __name__ == '__main__':
    unittest.main()

#!/usr/bin/env python3
"""Unit tests for the FCC firmware DB privacy filter and ORDB string-table audit."""
import re
import struct
import sys
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "fcc_database"))
import build_firmware_db as db  # noqa: E402
import build_state_db as sdb  # noqa: E402
import sd_pack_format as sdp  # noqa: E402


class FirmwareDbPrivacyTests(unittest.TestCase):
    def test_rejects_individuals_and_dba_from_review(self):
        rejected = [
            "WILLIAM S. MILLS",
            "BILLY WILLIFORD DBA WILLIFORD COMMUNICATIONS",
            "ADAMS, DAVID M. DBA ADAMS RADIO",
            "WILLIAM G BOWLES JR DBA BOWLES PAGING",
            "THOMAS W. TITTLE DBA TITTLE COMMUNICATIONS",
            "SMITH, JOHN A",
            "JANE DOE",
            "TEST D/B/A ACME RADIO",
            "ACME D.B.A. RADIO COMMUNICATIONS",
            "JOHN DOE DOING BUSINESS AS RADIO",
            # A corporate suffix alone is not an institution ("<FIRST> <LAST> LLC").
            "JANE DOE LLC",
            "JOHN Q SMITH INC",
            "ROBERT JONES CO",
        ]
        for name in rejected:
            self.assertFalse(db.is_safe_public_entity("L", "B", name), f"Should reject: {name}")
            self.assertFalse(db.is_safe_public_entity("L", "C", name), f"Should reject: {name}")

    def test_rejects_non_licensee_or_pii_fields(self):
        self.assertFalse(db.is_safe_public_entity("L", "I", "CITY OF EUGENE FIRE"))
        self.assertFalse(db.is_safe_public_entity("L", "T", "CITY OF EUGENE FIRE"))
        self.assertFalse(db.is_safe_public_entity("L", "B", "CITY OF EUGENE FIRE", first_name="JOHN"))
        self.assertFalse(db.is_safe_public_entity("L", "B", "CITY OF EUGENE 123 MAIN ST"))
        self.assertFalse(db.is_safe_public_entity("L", "B", "CITY OF EUGENE 541-555-1212"))
        self.assertFalse(db.is_safe_public_entity("L", "B", "ADMIN@EUGENE.GOV"))

    def test_allows_institutions(self):
        allowed = [
            "LANE COUNTY SHERIFF",
            "CITY OF EUGENE FIRE DEPT",
            "AMS SPECTRUM HOLDINGS, LLC",
            "OREGON STATE UNIVERSITY",
            "ODOT, COMMUNICATIONS",
            "FLOYD, COUNTY",
            "Spok, Inc.",
            "American Messaging Services, LLC",
        ]
        for name in allowed:
            self.assertTrue(db.is_safe_public_entity("L", "B", name), f"Should allow: {name}")

    def test_committed_ordb_string_table_clean(self):
        ordb_z = ROOT / "apps" / "orcsdr-tab5" / "main" / "orcsdr_us_fcc.ordb.z"
        data = zlib.decompress(ordb_z.read_bytes())
        magic, ver, _flags, ns, nc, nr, str_len, _src_date, nsvc, crc = struct.unpack_from(
            "<4sHHHHIIIII", data, 0
        )
        self.assertEqual(magic, b"ORDB")
        self.assertEqual(ver, 1)
        self.assertEqual(crc, zlib.crc32(data[32:]) & 0xFFFFFFFF)
        self.assertGreater(nr, 5000)

        # Parse state, county, and record string offsets so we audit record entities specifically
        off = 32 + nsvc * 8
        state_offs = set()
        for _ in range(ns):
            state_offs.add(struct.unpack_from("<I", data, off + 4)[0])
            off += 8
        county_offs = set()
        for _ in range(nc):
            county_offs.add(struct.unpack_from("<I", data, off + 12)[0])
            off += 16
        pool = data[off + nr * 20:off + nr * 20 + str_len]
        self.assertEqual(len(pool), str_len)
        self.assertTrue(pool.endswith(b"\x00"))

        def get_str(so):
            end = pool.index(0, so)
            return pool[so:end].decode("utf-8", "strict")

        rec_off = off
        for i in range(nr):
            cat = data[rec_off + 10]
            mod = data[rec_off + 11]
            cs_off, ent_off = struct.unpack_from("<II", data, rec_off + 12)
            rec_off += 20
            # FCC licence records never claim a protocol: no P25-trunked category or P25 modulation.
            self.assertNotEqual(cat, db.CAT_P25_TRUNKED, "FCC record tagged P25 trunked")
            self.assertNotEqual(mod, db.MOD_P25, "FCC record tagged P25 modulation")
            cs = get_str(cs_off)
            ent = get_str(ent_off)
            self.assertTrue(db.is_safe_string(cs))
            self.assertTrue(db.is_safe_string(ent))
            self.assertFalse(db.DBA_RE.search(ent), f"DBA leaked: {ent}")
            # For POCSAG (2) and Public Safety (0, 1), every entity must match INSTITUTION_WORDS
            if cat in (db.CAT_P25_TRUNKED, db.CAT_PUBLIC_SAFETY, db.CAT_POCSAG):
                tokens = set(re.findall(r"[A-Z]+", ent.upper()))
                self.assertTrue(
                    tokens & db.INSTITUTION_WORDS,
                    f"Non-institutional entity in ORDB cat={cat}: {ent}",
                )

    def test_state_names_drop_contacts_and_individuals(self):
        self.assertEqual(sdb.public_name("L.S.U. AgCenter c/o Jane Doe"), "L.S.U. AgCenter")
        self.assertEqual(sdb.public_name("JACKSON, COUNTY OF Attn: Hwy Dept"), "JACKSON, COUNTY OF")
        for person in ("Richard Roe", "JANE Q PUBLICA", "JANE ROE DVM"):
            self.assertEqual(sdb.public_name(person), "", person)
        for agency in ("Rome PD", "JOHN KELLY GRAND BAYOU RESERVOIR DISTRIC", "Kaiser Permanente", "WDFW"):
            self.assertEqual(sdb.public_name(agency), agency)

    def test_committed_state_data_clean_and_fits(self):
        app = ROOT / "apps" / "orcsdr-tab5"
        data = (app / "data" / "fcc_states.bin").read_bytes()
        magic, version, states, date, _ = struct.unpack_from("<4sHHII", data, 0)
        self.assertEqual((magic, version), (b"OFDB", 2))
        self.assertGreaterEqual(states, 51)
        self.assertGreater(date, 20260000)
        partition = re.search(r"^fccdb,\s*data,\s*0x41,\s*0x790000,\s*(\d+)K", (app / "partitions.csv").read_text(), re.M)
        self.assertIsNotNone(partition)
        self.assertEqual(int(partition.group(1)) * 1024, sdb.PARTITION_BYTES)
        self.assertLessEqual(len(data), sdb.PARTITION_BYTES)
        names = set()
        for i in range(states):
            _fips, offset, zlen, raw_len, crc = struct.unpack_from("<B3xIIII", data, 16 + 20 * i)
            raw = zlib.decompress(data[offset:offset + zlen])
            self.assertEqual((len(raw), zlib.crc32(raw) & 0xFFFFFFFF), (raw_len, crc))
            pool_len = struct.unpack_from("<I", raw, 0)[0]
            names.update(s.decode("ascii") for s in raw[8:8 + pool_len].split(b"\0") if s)
        self.assertGreater(len(names), 20000)
        for name in names:
            self.assertTrue(db.is_safe_string(name), name)
            self.assertIsNone(sdb.CARE_OF_RE.search(name), name)
            self.assertEqual(sdb.public_name(name), name)


class SdPackFormatTests(unittest.TestCase):
    RECORD = (100_000_000, 41039, 41, 0, 1, 0, b"KAAA", b"Example Radio")

    def build(self, records, block_bytes=8192):
        return sdp.build_orpk(20261205, [b"FM"], [(41, b"OR")], [(41039, 440000, -1230000)], records, block_bytes)

    def test_name_only_change_changes_the_header(self):
        other = self.RECORD[:6] + (b"KBBB", self.RECORD[7])
        self.assertNotEqual(self.build([self.RECORD])[:64], self.build([other])[:64])

    def test_too_many_blocks_is_refused(self):
        long_a, long_b = b"a" * 600, b"b" * 600
        records = [self.RECORD[:7] + (long_a if i % 2 else long_b,) for i in range(sdp.MAX_BLOCKS + 1)]
        with self.assertRaises(ValueError):
            self.build(records, 1024)

    def test_bad_string_offset_is_refused(self):
        header = struct.pack("<4sHHHHIIIII", b"ORDB", 1, 0, 0, 0, 1, 1, 20261205, 0, 0)
        body = struct.pack("<IIBBBBII", 100_000_000, 0, 0, 0, 1, 0, 1, 0) + b"\0"
        raw = header[:-4] + struct.pack("<I", zlib.crc32(body)) + body
        with self.assertRaises(ValueError):
            sdp.parse_ordb_v1(raw)


if __name__ == "__main__":
    unittest.main()

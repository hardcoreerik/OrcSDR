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


if __name__ == "__main__":
    unittest.main()

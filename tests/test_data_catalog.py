#!/usr/bin/env python3
import csv
import importlib.util
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
BUILDER = ROOT / "tools" / "data_catalog" / "build_catalog.py"
AIRBAND_BUILDER = ROOT / "tools" / "data_catalog" / "build_ourairports_aviation_index.py"


class P25CatalogTest(unittest.TestCase):
    def test_signed_p25_pack_and_destination_gate(self):
        openssl = shutil.which("openssl")
        self.assertIsNotNone(openssl)
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            profile = work / "profile.cfg"
            profile.write_text(
                "version=2\nsystem_name=Catalog Test\ncontrol_channel_hz=851012500\n",
                encoding="utf-8",
            )
            archive = work / "source.zip"
            with zipfile.ZipFile(archive, "w") as bundle:
                bundle.writestr("SOURCE.txt", "test provenance")
            key, public = work / "key.pem", work / "public.pem"
            subprocess.run(
                [openssl, "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", key],
                check=True, capture_output=True,
            )
            subprocess.run(
                [openssl, "ec", "-in", key, "-pubout", "-out", public],
                check=True, capture_output=True,
            )
            spec = {
                "schema": "catalog-input-v1",
                "generated_at": "2026-09-06",
                "minimum_firmware": "0.2.0",
                "packs": [{
                    "id": "p25_catalog_test",
                    "title": "CATALOG TEST",
                    "version": "2026-09-06",
                    "source_date": "2026-09-06",
                    "source_url": "https://example.invalid/source",
                    "redistribution": "test only",
                    "runtime": str(profile),
                    "archive": str(archive),
                    "runtime_destination": "/orcsdr/p25/p25_catalog_test/profile.cfg",
                    "archive_destination": "/orcsdr/data/p25_catalog_test_source.zip",
                }],
            }
            source = work / "input.json"
            source.write_text(json.dumps(spec), encoding="utf-8")
            command = [
                sys.executable, str(BUILDER), str(source), "--out", str(work / "out"),
                "--private-key", str(key), "--verify-public-key", str(public),
                "--release-base", "https://example.invalid/release", "--openssl", openssl,
            ]
            subprocess.run(command, check=True, capture_output=True, text=True)
            catalog = json.loads((work / "out" / "catalog-v1.json").read_text(encoding="utf-8"))
            self.assertEqual(catalog["packs"][0]["title"], "CATALOG TEST")

            profile.write_text(
                "system_name=version=2\nnote=control_channel_hz=851012500\n",
                encoding="utf-8",
            )
            rejected = subprocess.run(command, capture_output=True, text=True)
            self.assertNotEqual(rejected.returncode, 0)

            profile.write_text(
                "version=2\nsystem_name=Catalog Test\ncontrol_channel_hz=851012500\n",
                encoding="utf-8",
            )
            spec["packs"][0]["runtime_destination"] = "/orcsdr/p25/wrong/profile.cfg"
            source.write_text(json.dumps(spec), encoding="utf-8")
            rejected = subprocess.run(command, capture_output=True, text=True)
            self.assertNotEqual(rejected.returncode, 0)


    def test_global_aviation_schema_and_legacy_alias(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            module_spec = importlib.util.spec_from_file_location("orcsdr_catalog_builder", BUILDER)
            module = importlib.util.module_from_spec(module_spec)
            module_spec.loader.exec_module(module)
            runtime = work / "aviation.idx"
            runtime.write_text(
                "ORCAIR3\n"
                "COM\t135019000\t1039940000\t118075000\t118080000\t8333\tAPPROACH\tSG\tWSSS\t"
                "Singapore Changi Airport\t\tCOMMUNITY\tOURAIRPORTS\tWSSS Approach\n",
                encoding="ascii", newline="\n",
            )
            module.validate_artifact("aviation", runtime, False)
            module.validate_artifact("faa_aviation", runtime, False)
            runtime.write_text(
                "ORCAIR3\n"
                "COM\t135019000\t1039940000\t118000000\t118000000\t8333\tAPPROACH\tSG\tWSSS\t"
                "Singapore Changi Airport\t\tCOMMUNITY\tOURAIRPORTS\tWSSS Approach\n",
                encoding="ascii", newline="\n",
            )
            module.validate_artifact("aviation", runtime, False)
            runtime.write_text(
                "ORCAIR3\n"
                "COM\t135019000\t1039940000\t118600000\t118600000\t25000\tTOWER\tSG\tWSSS\t"
                "Singapore Changi Airport\t\tCOMMUNITY\tOURAIRPORTS\tWSSS TOWER\n",
                encoding="ascii", newline="\n",
            )
            module.validate_artifact("aviation", runtime, False)
            runtime.write_text(
                "ORCAIR2\n"
                "COM\t135019000\t1039940000\t118600000\tTOWER\tSG\tWSSS\t"
                "Singapore Changi Airport\t\tCOMMUNITY\tOURAIRPORTS\tWSSS TOWER\n",
                encoding="ascii", newline="\n",
            )
            module.validate_artifact("aviation", runtime, False)
            runtime.write_text(
                "ORCCAT1\nATC 441246000 -1232119000 124150000 KEUG TOWER\n",
                encoding="ascii", newline="\n",
            )
            module.validate_artifact("aviation", runtime, False)
            runtime.write_text(
                "ORCCAT1\n{\"airport\":\"WSSS\",\"frequency\":118600000}\n",
                encoding="ascii", newline="\n",
            )
            with self.assertRaises(ValueError):
                module.validate_artifact("aviation", runtime, False)
            runtime.write_text("BADSCHEMA\n", encoding="ascii", newline="\n")
            with self.assertRaises(ValueError):
                module.validate_artifact("aviation", runtime, False)

    def test_ourairports_country_normalizer(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            airports = work / "airports.csv"
            frequencies = work / "airport-frequencies.csv"
            with airports.open("w", encoding="utf-8", newline="") as stream:
                writer = csv.DictWriter(stream, fieldnames=[
                    "ident", "name", "latitude_deg", "longitude_deg",
                    "iso_country", "iso_region"])
                writer.writeheader()
                writer.writerows([
                    {"ident": "KEUG", "name": "Mahlon Sweet Field",
                     "latitude_deg": "44.1246", "longitude_deg": "-123.2119",
                     "iso_country": "US", "iso_region": "US-OR"},
                    {"ident": "WSSS", "name": "Singapore Changi Airport",
                     "latitude_deg": "1.35019", "longitude_deg": "103.994",
                     "iso_country": "SG", "iso_region": "SG-01"},
                ])
            with frequencies.open("w", encoding="utf-8", newline="") as stream:
                writer = csv.DictWriter(stream, fieldnames=[
                    "airport_ident", "type", "description", "frequency_mhz"])
                writer.writeheader()
                writer.writerows([
                    {"airport_ident": "KEUG", "type": "TWR",
                     "description": "Tower", "frequency_mhz": "124.150"},
                    {"airport_ident": "WSSS", "type": "GND",
                     "description": "Ground", "frequency_mhz": "124.300"},
                    {"airport_ident": "WSSS", "type": "TWR",
                     "description": "Tower", "frequency_mhz": "118.600"},
                    {"airport_ident": "WSSS", "type": "APP",
                     "description": "Approach", "frequency_mhz": "118.080"},
                ])
            output = work / "aviation.idx"
            report = work / "aviation-report.json"
            run = subprocess.run(
                [sys.executable, str(AIRBAND_BUILDER),
                 "--airports", str(airports), "--frequencies", str(frequencies),
                 "--country", "SG", "--output", str(output), "--report-json", str(report)],
                check=True, capture_output=True, text=True)
            self.assertIn("wrote 3 ORCAIR3 records", run.stdout)
            text_value = output.read_text(encoding="ascii")
            self.assertTrue(text_value.startswith("ORCAIR3\n"))
            self.assertIn("\t118075000\t118080000\t8333\tAPPROACH\tSG\tWSSS\t", text_value)
            self.assertIn("\tCOMMUNITY\tOURAIRPORTS\t", text_value)
            self.assertEqual(json.loads(report.read_text(encoding="utf-8"))["unique_airports_with_controlled_service"], 1)
            self.assertNotIn("KEUG", text_value)

            with frequencies.open("a", encoding="utf-8", newline="") as stream:
                csv.writer(stream).writerow(["WSSS", "APP", "Approach", "118.080"])
                csv.writer(stream).writerow(["KEUG", "TWR", "Invalid", "999.000"])
            packer = AIRBAND_BUILDER.with_name("prepare_worldwide_aviation_pack.py")
            first, second = work / "pack-a", work / "pack-b"
            for target in (first, second):
                subprocess.run([sys.executable, str(packer), "--source-dir", str(work),
                                "--output-dir", str(target), "--snapshot-date", "2026-12-02"],
                               check=True, capture_output=True, text=True)
            for artifact in first.iterdir():
                self.assertEqual(artifact.read_bytes(), (second / artifact.name).read_bytes(),
                                 artifact.name)
            world_report = json.loads((first / "aviation-report.json").read_text(encoding="utf-8"))
            self.assertEqual(world_report["frequency_records_in_catalog"], 4)
            self.assertEqual(world_report["duplicate_frequency_rows"], 1)
            self.assertEqual(world_report["invalid_or_out_of_band_rows"], 1)

    def test_ourairports_service_normalization_and_833_channel_mapping(self):
        module_spec = importlib.util.spec_from_file_location("orcsdr_airband_builder", AIRBAND_BUILDER)
        module = importlib.util.module_from_spec(module_spec)
        module_spec.loader.exec_module(module)
        self.assertEqual(module.channel_to_carrier(118080000), (118075000, 8333))
        self.assertEqual(module.channel_to_carrier(118010000), (118008333, 8333))
        self.assertEqual(module.channel_to_carrier(118025000), (118025000, 0))
        self.assertEqual(module.service("A/D", "Minneapolis CNTR"), "CENTER")
        self.assertEqual(module.service("A/D", "APP/DEP"), "APPROACH")
        self.assertEqual(module.service("AFIS", "Aerodrome Flight Information Service"), "AFIS")

if __name__ == "__main__":
    unittest.main()

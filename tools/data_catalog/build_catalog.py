#!/usr/bin/env python3
"""Build and sign one reproducible OrcSDR catalog-v1 GitHub Release directory.

The input file names the already-normalized runtime index and the untouched
source archive for each approved data pack, including the worldwide aviation
catalog. This script never puts a private key in the repository or uploads a
release.
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import json
import shutil
import subprocess
from pathlib import Path

PACK_IDS = ("faa_aircraft", "aviation", "faa_aviation", "noaa_weather", "fcc_broadcast", "lane_county_map")


def canonical_pack_id(pack_id: str) -> str:
    return "aviation" if pack_id == "faa_aviation" else pack_id


def is_p25_pack(pack_id: str) -> bool:
    return (pack_id.startswith("p25_") and len(pack_id) < 20 and
            all(character.isalnum() or character in "-_" for character in pack_id))


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def validate_aviation_runtime(source: Path) -> None:
    with source.open(encoding="ascii", newline="") as stream:
        header = stream.readline().strip()
        if header not in {"ORCAIR3", "ORCAIR2", "ORCCAT1"}:
            raise ValueError(f"aviation runtime index has unsupported header: {source}")
        valid_rows = 0
        for line_number, raw_line in enumerate(stream, start=2):
            line = raw_line.rstrip("\r\n")
            if not line:
                continue
            if len(line) >= 320:
                raise ValueError(f"aviation row exceeds firmware parser limit at {source}:{line_number}")
            try:
                if header == "ORCCAT1":
                    fields = line.split(None, 4)
                    if len(fields) != 5 or fields[0] != "ATC":
                        raise ValueError("expected coordinate-bearing ATC row")
                    lat, lon, carrier = int(fields[1]), int(fields[2]), int(fields[3])
                    if not -900000000 <= lat <= 900000000 or not -1800000000 <= lon <= 1800000000:
                        raise ValueError("coordinates out of range")
                    if not 118000000 <= carrier <= 136975000 or not fields[4].strip():
                        raise ValueError("frequency or label invalid")
                else:
                    fields = line.split("\t")
                    expected = 14 if header == "ORCAIR3" else 12
                    if len(fields) != expected or fields[0] != "COM":
                        raise ValueError(f"expected COM row with {expected} tab-separated fields")
                    lat, lon = int(fields[1]), int(fields[2])
                    if not -900000000 <= lat <= 900000000 or not -1800000000 <= lon <= 1800000000:
                        raise ValueError("coordinates out of range")
                    carrier = int(fields[3])
                    if not 118000000 <= carrier <= 136975000:
                        raise ValueError("carrier outside civil VHF airband")
                    if header == "ORCAIR3":
                        channel, spacing = int(fields[4]), int(fields[5])
                        if not 118000000 <= channel <= 136975000:
                            raise ValueError("channel outside civil VHF airband")
                        if spacing not in (0, 8333, 25000):
                            raise ValueError("unsupported channel spacing")
                        if spacing == 8333:
                            remainder = channel % 25000
                            base = channel - remainder
                            expected_carrier = {0: base, 5000: base, 10000: base + 8333,
                                                15000: base + 16667}.get(remainder)
                            if expected_carrier != carrier:
                                raise ValueError("8.33 kHz channel/carrier mapping mismatch")
                        elif carrier != channel:
                            raise ValueError("25 kHz/unknown spacing must preserve carrier")
                        if not fields[13].strip():
                            raise ValueError("missing aviation label")
                    elif not fields[11].strip():
                        raise ValueError("missing aviation label")
                valid_rows += 1
            except (ValueError, IndexError) as error:
                raise ValueError(f"invalid aviation row at {source}:{line_number}: {error}") from error
        if valid_rows == 0:
            raise ValueError(f"aviation runtime index contains no usable records: {source}")


def validate_artifact(pack_id: str, source: Path, archive: bool) -> None:
    with source.open("rb") as stream:
        prefix = stream.read(8)
    if archive:
        if prefix[:4] not in (b"PK\x03\x04", b"PK\x05\x06"):
            raise ValueError(f"{pack_id} source archive must be a ZIP: {source}")
    elif is_p25_pack(pack_id):
        fields: dict[str, list[str]] = {}
        for raw_line in source.read_text(encoding="utf-8").splitlines():
            line = raw_line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            key, value = (part.strip() for part in line.split("=", 1))
            fields.setdefault(key, []).append(value)
        channels = fields.get("control_channel_hz", [])
        if fields.get("version") != ["2"] or not channels or any(
                not value.isdecimal() for value in channels):
            raise ValueError(f"{pack_id} runtime must be a version-2 P25 profile: {source}")
    elif pack_id == "faa_aircraft":
        if prefix != b"ORCADSB1":
            raise ValueError(f"{pack_id} runtime index must start with ORCADSB1: {source}")
    elif pack_id == "lane_county_map":
        if prefix != b"ORCMAP1\n":
            raise ValueError(f"{pack_id} runtime index must start with ORCMAP1: {source}")
    elif canonical_pack_id(pack_id) == "aviation":
        validate_aviation_runtime(source)
    elif prefix != b"ORCCAT1\n":
        raise ValueError(f"{pack_id} runtime index must start with ORCCAT1: {source}")


def copy_artifact(source: Path, release_dir: Path, release_base: str, name: str) -> dict[str, object]:
    if not source.is_file():
        raise ValueError(f"missing artifact: {source}")
    target = release_dir / name
    shutil.copy2(source, target)
    return {"url": f"{release_base.rstrip('/')}/{target.name}", "bytes": target.stat().st_size,
            "sha256": sha256(target)}


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path, help="approved pack-input JSON")
    parser.add_argument("--out", type=Path, required=True, help="release-asset directory")
    parser.add_argument("--private-key", type=Path, required=True,
                        help="offline P-256 PEM key; never commit it")
    parser.add_argument("--verify-public-key", type=Path,
                        help="optional PEM key used to verify the generated signature")
    parser.add_argument("--release-base", required=True,
                        help="final GitHub Release asset URL prefix")
    parser.add_argument("--openssl", default="openssl")
    args = parser.parse_args()

    spec = json.loads(args.input.read_text(encoding="utf-8"))
    if spec.get("schema") != "catalog-input-v1":
        raise ValueError("expected catalog-input-v1")
    packs = spec.get("packs", [])
    ids = [pack.get("id") for pack in packs]
    slots = [canonical_pack_id(pack_id) if isinstance(pack_id, str) else pack_id for pack_id in ids]
    if (not ids or len(set(ids)) != len(ids) or len(set(slots)) != len(slots) or
            any(pack_id not in PACK_IDS and not is_p25_pack(pack_id) for pack_id in ids) or
            len(ids) > 16):
        raise ValueError("packs must use unique supported IDs/slots")
    args.out.mkdir(parents=True, exist_ok=True)
    catalog_packs = []
    sdcard_assets: list[str] = []
    for pack in packs:
        runtime_source = Path(pack["runtime"])
        archive_source = Path(pack["archive"])
        validate_artifact(pack["id"], runtime_source, False)
        validate_artifact(pack["id"], archive_source, True)
        runtime = copy_artifact(runtime_source, args.out, args.release_base,
                                f"{pack['id']}-runtime{runtime_source.suffix}")
        archive = copy_artifact(archive_source, args.out, args.release_base,
                                f"{pack['id']}-source{archive_source.suffix}")
        sdcard_source_value = pack.get("sdcard")
        if sdcard_source_value:
            sdcard_source = Path(sdcard_source_value)
            validate_artifact(pack["id"], sdcard_source, True)
            sdcard_asset = copy_artifact(sdcard_source, args.out, args.release_base,
                                         f"{pack['id']}-sdcard{sdcard_source.suffix}")
            sdcard_assets.append(sdcard_asset["url"])
        runtime["destination"] = pack["runtime_destination"]
        archive["destination"] = pack["archive_destination"]
        catalog_pack = {
            "id": pack["id"], "version": pack["version"],
            "source_date": pack["source_date"], "source_url": pack["source_url"],
            "redistribution": pack["redistribution"],
            "artifacts": {"runtime": runtime, "archive": archive},
        }
        if is_p25_pack(pack["id"]):
            expected_destination = f"/orcsdr/p25/{pack['id']}/profile.cfg"
            if pack["runtime_destination"] != expected_destination or not pack.get("title"):
                raise ValueError(f"{pack['id']} requires title and runtime_destination {expected_destination}")
            catalog_pack["title"] = pack["title"]
        catalog_packs.append(catalog_pack)
    catalog = {"schema": "catalog-v1", "generated_at": spec["generated_at"],
               "minimum_firmware": spec["minimum_firmware"], "packs": catalog_packs}
    catalog_path = args.out / "catalog-v1.json"
    catalog_path.write_text(json.dumps(catalog, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    der_path = args.out / "catalog-v1.sig.der"
    subprocess.run([args.openssl, "dgst", "-sha256", "-sign", str(args.private_key),
                    "-out", str(der_path), str(catalog_path)], check=True)
    if args.verify_public_key:
        subprocess.run([args.openssl, "dgst", "-sha256", "-verify", str(args.verify_public_key),
                        "-signature", str(der_path), str(catalog_path)], check=True)
    (args.out / "catalog-v1.sig").write_bytes(base64.b64encode(der_path.read_bytes()) + b"\n")
    der_path.unlink()
    print(json.dumps({"catalog": str(catalog_path), "sha256": sha256(catalog_path),
                      "signature": str(args.out / "catalog-v1.sig"),
                      "optional_sdcard_assets": sdcard_assets}, indent=2))


if __name__ == "__main__":
    main()

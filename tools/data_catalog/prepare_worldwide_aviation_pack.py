#!/usr/bin/env python3
"""Download OurAirports sources and prepare a reproducible worldwide aviation pack.

This produces the ORCAIR3 runtime index for /orcsdr/data/aviation.idx plus a
source ZIP for release provenance. It does not sign or publish a catalog.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import urllib.request
import zipfile
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILDER = Path(__file__).with_name("build_ourairports_aviation_index.py")
SOURCES = {
    "airports.csv": "https://ourairports.com/data/airports.csv",
    "airport-frequencies.csv": "https://ourairports.com/data/airport-frequencies.csv",
}


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def write_zip_entry(bundle: zipfile.ZipFile, name: str, data: bytes | str) -> None:
    entry = zipfile.ZipInfo(name)
    entry.create_system = 3
    entry.external_attr = 0o100644 << 16
    bundle.writestr(entry, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)


def download(url: str, destination: Path) -> dict[str, str]:
    request = urllib.request.Request(
        url, headers={"User-Agent": "OrcSDR-Worldwide-Aviation-Catalog/1.0"}
    )
    with urllib.request.urlopen(request, timeout=90) as response:
        destination.write_bytes(response.read())
        return {
            "url": url,
            "last_modified": response.headers.get("Last-Modified", ""),
            "etag": response.headers.get("ETag", ""),
            "content_type": response.headers.get("Content-Type", ""),
        }


def load_builder():
    spec = importlib.util.spec_from_file_location("orcsdr_ourairports_builder", BUILDER)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"could not load aviation generator: {BUILDER}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--source-dir", type=Path,
                        help="Use an existing source snapshot instead of downloading")
    parser.add_argument("--snapshot-date", default=datetime.now(timezone.utc).date().isoformat())
    args = parser.parse_args()

    output_dir = args.output_dir.resolve()
    source_dir = (args.source_dir or (output_dir / "source")).resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    source_dir.mkdir(parents=True, exist_ok=True)

    source_metadata: dict[str, dict[str, str]] = {}
    if args.source_dir is None:
        for filename, url in SOURCES.items():
            source_metadata[filename] = download(url, source_dir / filename)
    else:
        for filename, url in SOURCES.items():
            source_path = source_dir / filename
            if not source_path.is_file():
                raise FileNotFoundError(f"source snapshot missing {source_path}")
            source_metadata[filename] = {"url": url, "last_modified": "",
                                         "etag": "", "content_type": "local snapshot"}

    runtime = output_dir / "aviation.idx"
    report_path = output_dir / "aviation-report.json"
    builder = load_builder()
    namespace = argparse.Namespace(
        airports=source_dir / "airports.csv",
        frequencies=source_dir / "airport-frequencies.csv",
        output=runtime,
        report_json=report_path,
        country=[],
        region=[],
        center_lat=None,
        center_lon=None,
        radius_nm=None,
        max_records=None,
    )
    record_count, report = builder.build(namespace)
    runtime_hash = sha256(runtime)
    source_hashes = {
        filename: sha256(source_dir / filename) for filename in SOURCES
    }
    metadata = {
        "schema": "orcsdr-worldwide-aviation-pack-v1",
        "version": args.snapshot_date,
        "source_date": args.snapshot_date,
        "source": "OurAirports",
        "source_url": "https://ourairports.com/data/",
        "redistribution": "OurAirports data is public domain; records remain classified COMMUNITY and are not represented as officially verified.",
        "runtime_filename": runtime.name,
        "runtime_bytes": runtime.stat().st_size,
        "runtime_sha256": runtime_hash,
        "source_files": source_metadata,
        "source_sha256": source_hashes,
        "report": report,
    }
    metadata_path = output_dir / "aviation-pack-metadata.json"
    metadata_path.write_text(json.dumps(metadata, ensure_ascii=True, indent=2) + "\n",
                             encoding="utf-8")

    version_file = output_dir / "aviation.idx.ver"
    version_file.write_text(args.snapshot_date + "\n", encoding="ascii")
    sdcard_zip = output_dir / "aviation-sdcard.zip"
    sdcard_readme = (
        "OrcSDR worldwide aviation catalog\n"
        "Extract this ZIP to the root of the Tab5 microSD card.\n"
        "It installs /orcsdr/data/aviation.idx and its version marker.\n"
        "In-device download from Settings > Data & Maps is preferred when Wi-Fi is available.\n"
        "OurAirports records are COMMUNITY data, not officially verified frequencies.\n"
    )
    with zipfile.ZipFile(sdcard_zip, "w", compression=zipfile.ZIP_DEFLATED,
                         compresslevel=9) as bundle:
        write_zip_entry(bundle, "orcsdr/data/aviation.idx", runtime.read_bytes())
        write_zip_entry(bundle, "orcsdr/data/aviation.idx.ver", version_file.read_bytes())
        write_zip_entry(bundle, "README.txt", sdcard_readme)
        write_zip_entry(
            bundle, "SHA256SUMS.txt",
            f"{runtime_hash}  orcsdr/data/aviation.idx\n"
            f"{sha256(version_file)}  orcsdr/data/aviation.idx.ver\n",
        )

    archive = output_dir / "aviation-source.zip"
    with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED,
                         compresslevel=9) as bundle:
        for filename in SOURCES:
            write_zip_entry(bundle, filename, (source_dir / filename).read_bytes())
        write_zip_entry(bundle, report_path.name, report_path.read_bytes())
        write_zip_entry(bundle, metadata_path.name, metadata_path.read_bytes())

    print(f"runtime: {runtime} ({runtime.stat().st_size} bytes, sha256 {runtime_hash})")
    print(f"source archive: {archive} ({archive.stat().st_size} bytes)")
    print(f"SD-card package: {sdcard_zip} ({sdcard_zip.stat().st_size} bytes)")
    print(f"records: {record_count}")
    print(f"airports with any VHF: {report['unique_airports_with_any_vhf']}")
    print(f"airports with controlled-service candidates: "
          f"{report['unique_airports_with_controlled_service']}")
    print(f"countries represented: {report['countries_with_vhf']}")
    print(f"8.33 kHz channel records: {report['channel_spacing_records'].get('8333', 0)}")
    print("This command does not sign or publish the pack; merge these artifacts into the signed catalog release input.")


if __name__ == "__main__":
    main()

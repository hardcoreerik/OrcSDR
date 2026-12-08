#!/usr/bin/env python3
"""Build the per-state FCC database image for the Tab5 `fccdb` flash partition.

The input is the website database builder's published data (theorc-site `public/db/us`), so the
Tab5 and theorc.dev/sdr/database name the same licensees. One zlib block per state, so the firmware
only unpacks the state it is in. Paging, broadcast and weather stay in the embedded list.
Format: see apps/orcsdr-tab5/core/fcc_state_db.hpp.

Get the input from the site repository without touching its checkout:

    git -C <theorc-site> archive -o db.tar origin/main public/db/us
    tar -xf db.tar -C <empty folder>
    python tools/fcc_database/build_state_db.py --site-db <empty folder>/public/db/us
"""
import argparse
import gzip
import json
import struct
import sys
import zlib
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_firmware_db as fw  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
OUT_DEFAULT = REPO / "apps" / "orcsdr-tab5" / "data" / "fcc_states.bin"
EMBEDDED = REPO / "apps" / "orcsdr-tab5" / "main" / "orcsdr_us_fcc.ordb.z"
PARTITION_BYTES = 0x870000
MAX_HZ = 1_766_000_000


def state_codes(embedded: Path):
    """{"OR": 41, ...} from the embedded list's own state table."""
    raw = zlib.decompress(embedded.read_bytes())
    _m, _v, _f, states, _c, _r, _s, _d, services = struct.unpack_from("<4sHHHHIIII", raw, 0)
    offset = 32 + 8 * services
    return {raw[offset + 8 * i + 1: offset + 8 * i + 3].decode(): raw[offset + 8 * i] for i in range(states)}


def pack_state(records):
    """records: {(freq, county, NAME): [callsign, service, name, flags]} -> raw block."""
    names, pool, licences, lic_buf, rec_buf = {}, bytearray(), {}, bytearray(), bytearray()
    for (hz, cfips, upper), (call, svc, name, flags) in sorted(records.items()):
        if upper not in names:
            names[upper] = len(pool)
            pool += name.encode("ascii", "replace") + b"\x00"
        key = (call, svc, upper)
        if key not in licences:
            licences[key] = len(licences)
            lic_buf += call.encode("ascii")[:8].ljust(8, b"\x00") + svc.encode("ascii")[:2].ljust(2, b"\x00")
            lic_buf += names[upper].to_bytes(3, "little")
        rec_buf += struct.pack("<IH", hz, cfips % 1000) + licences[key].to_bytes(3, "little") + bytes((flags,))
    return struct.pack("<III", len(records), len(licences), len(pool)) + rec_buf + lic_buf + pool


def build_image(states, source_date):
    """states: {state_fips: records} -> partition image bytes."""
    blocks = []
    for sfips in sorted(states):
        raw = pack_state(states[sfips])
        blocks.append((sfips, zlib.compress(raw, 9), len(raw), zlib.crc32(raw) & 0xFFFFFFFF))
    offset = 16 + 20 * len(blocks)
    index, body = bytearray(), bytearray()
    for sfips, z, raw_len, crc in blocks:
        index += struct.pack("<B3xIIII", sfips, offset + len(body), len(z), raw_len, crc)
        body += z
    return struct.pack("<4sHHII", b"OFDB", 1, len(blocks), source_date, 0) + index + body


def add_record(states, sfips, cfips, hz, call, svc, name):
    if not fw.is_safe_string(name):
        return False
    key = (hz, cfips, name.upper())
    if key not in states[sfips]:
        states[sfips][key] = [call, svc, name, 0]
    return True


def load_json(path: Path):
    opener = gzip.open if path.suffix == ".gz" else open
    with opener(path, "rt", encoding="utf-8") as handle:
        return json.load(handle)


def read_site_db(site_db: Path, codes):
    """Point licences from the website shards. Block (frequency range) licences are not included."""
    licences = {}
    for path in sorted((site_db / "cs").glob("*.json.gz")):
        shard = load_json(path)
        for i, call in enumerate(shard["cs"]):
            licences[call] = (shard["svc"][shard["s"][i]], shard["ent"][shard["e"][i]])
    states, dropped = defaultdict(dict), 0
    for path in sorted((site_db / "shards").glob("point_*.json.gz")):
        shard = load_json(path)
        for i, hz in enumerate(shard["f"]):
            sfips = codes.get(shard["st"][shard["t"][i]], 0)
            if not sfips or hz > MAX_HZ:
                continue
            county = shard["fips"][shard["k"][i]]
            cfips = int(county) if county.isdigit() and int(county) // 1000 == sfips else 0
            call = shard["cs"][shard["c"][i]]
            svc, name = licences.get(call, ("", ""))
            name = fw.clean_ascii(name, 40)
            if name and not add_record(states, sfips, cfips, hz, call[:8], svc, name):
                dropped += 1
    return states, dropped


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--site-db", type=Path, required=True, help="theorc-site public/db/us folder")
    ap.add_argument("--out", type=Path, default=OUT_DEFAULT)
    args = ap.parse_args()
    generated = load_json(args.site_db / "metadata.json").get("generated_utc", "")
    source_date = int(generated[:10].replace("-", "") or 0)
    states, dropped = read_site_db(args.site_db, state_codes(EMBEDDED))
    image = build_image(states, source_date)
    total = sum(len(r) for r in states.values())
    if total == 0:
        raise SystemExit("no records read; wrong --site-db folder?")
    if len(image) > PARTITION_BYTES:
        raise SystemExit(f"image {len(image)} bytes does not fit the {PARTITION_BYTES} byte partition")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(image)
    print(f"FCCDB_OK states={len(states)} records={total} dropped_by_name_filter={dropped} date={source_date} "
          f"bytes={len(image)} ({len(image) / 2**20:.2f} MiB, {len(image) * 100 // PARTITION_BYTES}% of partition) "
          f"out={args.out}")


if __name__ == "__main__":
    main()

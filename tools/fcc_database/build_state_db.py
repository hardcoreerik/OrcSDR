#!/usr/bin/env python3
"""Build the per-state FCC database image for the Tab5 `fccdb` flash partition.

One zlib block per state, so the firmware only unpacks the state it is in.
Same privacy gate as build_firmware_db.py (no individuals, addresses or coordinates).
Format: see apps/orcsdr-tab5/core/fcc_state_db.hpp.
"""
import argparse
import io
import struct
import sys
import zipfile
import zlib
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_firmware_db as fw  # noqa: E402

OUT_DEFAULT = Path(__file__).resolve().parents[2] / "apps" / "orcsdr-tab5" / "data" / "fcc_states.bin"
PARTITION_BYTES = 0x870000
MAX_HZ = 1_766_000_000
SOURCE_DATE = 20261122

# Record flags
EM_FM, EM_P25, EM_DMR, EM_NXDN, EM_OTHER = 1, 2, 4, 8, 16
ST_BASE, ST_MOBILE, REC_PAGING = 32, 64, 128

PART90_PAGING_HZ = frozenset({
    152_007_500, 157_450_000, 163_250_000, 462_750_000, 462_775_000, 462_800_000,
    462_825_000, 462_850_000, 462_875_000, 462_900_000, 462_925_000,
})


def emission_flag(designator: str) -> int:
    d = designator.strip().upper()
    if len(d) < 7:
        return 0
    width, cls = d[:4], d[4:7]
    if cls in ("F3E", "G3E"):
        return EM_FM
    if (width == "8K10" and cls in ("F1E", "F1D", "F1W", "F7W")) or d[:7] in ("9K80D7W", "8K70D1W"):
        return EM_P25
    if width == "7K60" and cls.startswith("F"):
        return EM_DMR
    if width in ("4K00", "8K30") and cls in ("F1E", "F1D", "F1W", "F7W", "F2D"):
        return EM_NXDN
    return EM_OTHER


def lines(zf, name):
    with zf.open(name) as f:
        for raw in io.TextIOWrapper(f, encoding="latin-1", errors="replace"):
            yield raw.rstrip("\r\n").split("|")


def read_uls(zip_path, abbr_to_sfips, name_to_cfips, add):
    with zipfile.ZipFile(zip_path) as zf:
        names = set(zf.namelist())
        if not {"HD.dat", "EN.dat", "LO.dat", "FR.dat"}.issubset(names):
            raise SystemExit(f"{zip_path}: missing ULS tables")
        active = {p[1].strip(): p[6].strip().upper() for p in lines(zf, "HD.dat")
                  if len(p) > 6 and p[5].strip() == "A"}
        entities = {}
        for p in lines(zf, "EN.dat"):
            if len(p) <= 23 or p[1].strip() not in active:
                continue
            name = fw.clean_ascii(p[7], 40)
            if fw.is_safe_public_entity(p[5].strip(), p[23].strip(), name, p[8].strip(), p[10].strip()):
                entities[p[1].strip()] = name
        locs = {}
        for p in lines(zf, "LO.dat"):
            if len(p) <= 14 or p[1].strip() not in entities:
                continue
            st = p[14].strip().upper()
            if st not in abbr_to_sfips:
                continue
            county = p[13].strip()
            cfips = name_to_cfips.get((st, fw.normalize_county_name(county)), 0) if county else 0
            locs[(p[1].strip(), p[8].strip())] = (abbr_to_sfips[st], cfips)
        emissions = defaultdict(int)
        if "EM.dat" in names:
            for p in lines(zf, "EM.dat"):
                if len(p) <= 9 or p[1].strip() not in entities:
                    continue
                hz = fw.parse_mhz_to_hz(p[7])
                if hz is not None:
                    emissions[(p[1].strip(), p[5].strip(), hz)] |= emission_flag(p[9])
        for p in lines(zf, "FR.dat"):
            if len(p) <= 10:
                continue
            usi = p[1].strip()
            name = entities.get(usi)
            if not name:
                continue
            call = fw.clean_ascii(p[4], 8).upper()
            sclass = p[8].strip().upper()
            hz = fw.parse_mhz_to_hz(p[10])
            if not call or sclass.startswith("FX") or hz is None or hz > MAX_HZ:
                continue
            sfips, cfips = locs.get((usi, p[6].strip()), (0, 0))
            if not sfips:
                continue
            flags = emissions.get((usi, p[6].strip(), hz), 0)
            if sclass.startswith("FB"):
                flags |= ST_BASE
            elif sclass.startswith("MO"):
                flags |= ST_MOBILE
            add(sfips, cfips, hz, call, active[usi], name, flags)


def paging_keys(raw_root, abbr_to_sfips, name_to_cfips):
    """The same POCSAG selection as the embedded list, as (freq_hz, state, county)."""
    pag = next((raw_root / "us" / "uls-complete").glob("uls-l-paging-*/payload.zip"), None) or raw_root / "us" / "l_paging.zip"
    rows = [r for r in fw.parse_uls_zip(pag, {"CD", "CP", "CZ", "GC", "GS", "IK", "PW"}, abbr_to_sfips,
                                        name_to_cfips, require_digital_paging=True)
            if 152_000_000 <= r[0] <= 159_000_000 or 454_000_000 <= r[0] <= 455_000_000
            or 929_000_000 <= r[0] <= 932_000_000]
    for z in ("l_LMpriv.zip", "l_LMcomm.zip"):
        rows += fw.parse_uls_zip(raw_root / "us" / z, None, abbr_to_sfips, name_to_cfips,
                                 freq_filter=lambda hz: hz in PART90_PAGING_HZ or 929_000_000 <= hz <= 930_000_000,
                                 require_digital_paging=True)
    return rows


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


def build_image(states):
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
    return struct.pack("<4sHHII", b"OFDB", 1, len(blocks), SOURCE_DATE, 0) + index + body


def add_record(states, sfips, cfips, hz, call, svc, name, flags):
    if not fw.is_safe_string(name):
        return
    key = (hz, cfips, name.upper())
    rec = states[sfips].get(key)
    if rec is None:
        states[sfips][key] = [call, svc, name, flags]
    else:
        if flags & ST_BASE and not rec[3] & ST_BASE:
            rec[0], rec[1] = call, svc
        rec[3] |= flags


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--raw", type=Path, default=fw.RAW_DEFAULT)
    ap.add_argument("--out", type=Path, default=OUT_DEFAULT)
    args = ap.parse_args()
    _states, counties, abbr_to_sfips, name_to_cfips = fw.load_geo_tables(args.raw)
    states = defaultdict(dict)

    def add(*row):
        add_record(states, *row)

    for z in ("l_LMpriv.zip", "l_LMcomm.zip", "l_paging.zip"):
        print("reading", z, flush=True)
        read_uls(args.raw / "us" / z, abbr_to_sfips, name_to_cfips, add)
    print("marking paging", flush=True)
    for hz, cfips, sfips, svc, call, name in paging_keys(args.raw, abbr_to_sfips, name_to_cfips):
        add(sfips, cfips, hz, call[:8], svc, name, REC_PAGING)

    print("reading broadcast", flush=True)
    primary, per_state = {}, defaultdict(list)
    for cfips, lat, lon, _name in counties:
        primary.setdefault(cfips // 1000, cfips)
        per_state[cfips // 1000].append((cfips, lat, lon))
    lms = next((args.raw / "us" / "lms").glob("*/archive.zip"))
    fm, am = fw.parse_lms_broadcast(lms, abbr_to_sfips, primary, per_state)
    for hz, cfips, sfips, svc, call, name in fm + am:
        add(sfips, cfips, hz, call[:8], "AM" if svc == "AM" else "FM", name, 0)

    image = build_image(states)
    total = sum(len(r) for r in states.values())
    if len(image) > PARTITION_BYTES:
        raise SystemExit(f"image {len(image)} bytes does not fit the {PARTITION_BYTES} byte partition")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(image)
    print(f"FCCDB_OK states={len(states)} records={total} bytes={len(image)} "
          f"({len(image) / 2**20:.2f} MiB, {len(image) * 100 // PARTITION_BYTES}% of partition) out={args.out}")


if __name__ == "__main__":
    main()

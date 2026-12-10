#!/usr/bin/env python3
"""OrcSDR SD-card FCC pack, block format ("ORPK" v1), and a converter from the old ORDB v1 pack.

The firmware reads this file from /orcsdr/db/us_fcc.orpk a block at a time and keeps only the
a compact block index in PSRAM (about 10 KB for the full 195k-record US pack; the county table
is shared with the built-in list when identical, else read per query).
The old whole-file /orcsdr/db/us_fcc.ordb.z pack is ignored by the firmware; convert it with

    python tools/fcc_database/sd_pack_format.py us_fcc.ordb.z us_fcc.orpk

Layout (all integers little-endian):

  Header, 64 bytes
     0 magic "ORPK"          4 u16 version (1)       6 u16 header_bytes (64)
     8 u32 block_bytes      12 u32 block_count      16 u32 record_count
    20 u32 source_date      24 u16 service_count    26 u16 state_count
    28 u16 county_count     30 u16 content_tag (CRC of the block CRCs; the firmware compares the
                                                 whole header to notice a replaced file)
    32 u32 tables_offset    36 u32 tables_bytes     40 u32 index_offset
    44 u32 index_bytes      48 u32 blocks_offset    52 u32 file_bytes
    56 u32 meta_crc32 (over bytes [tables_offset, index_offset + index_bytes))
    60 u32 header_crc32 (over header bytes 0..59)
  Tables at tables_offset
    services  service_count x 8   NUL-padded ASCII service code
    states    state_count   x 4   u8 fips, 2 ASCII abbreviation, u8 0
    counties  county_count  x 12  u32 fips, i32 lat_e4, i32 lon_e4
  Index at index_offset, one 16-byte entry per block
    u32 first_freq_hz, u32 last_freq_hz, u32 first_record, u16 record_count,
    u8 category_mask (bit 1 << category; 0xFF when a record has category >= 8), u8 0
  Blocks at blocks_offset (a multiple of block_bytes), each exactly block_bytes long
     0 u16 record_count     2 u16 string_bytes
     4 records, 16 bytes each:
         u32 freq_hz, u32 county_fips, u8 state_fips, u8 service_idx, u8 category, u8 mod_tag,
         u16 callsign_off, u16 entity_off   (offsets into this block's strings)
       strings: NUL-terminated, de-duplicated within the block
       zero padding
     block_bytes - 4: u32 crc32 over the block's bytes [0, block_bytes - 4)

Records keep the ORDB v1 order (frequency ascending, ties in builder order), so a search over the
blocks visits records in exactly the order the old whole-file search did.
"""
import argparse
import struct
import sys
import zlib
from pathlib import Path

MAGIC = b"ORPK"
VERSION = 1
HEADER_BYTES = 64
DEFAULT_BLOCK_BYTES = 8192
RECORD_BYTES = 16
INDEX_ENTRY_BYTES = 16
BLOCK_HEAD_BYTES = 4
BLOCK_CRC_BYTES = 4


def _crc(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def parse_ordb_v1(raw: bytes):
    """Return (source_date, services, states, counties, records) from an ORDB v1 buffer.

    services: [bytes(8)], states: [(fips, abbr2)], counties: [(fips, lat_e4, lon_e4)],
    records: [(freq, county, state, svc_idx, cat, mod, callsign_bytes, entity_bytes)] in file order.
    """
    if len(raw) < 32 or raw[:4] != b"ORDB":
        raise ValueError("not an ORDB buffer")
    (_magic, ver, _flags, state_n, county_n, rec_n, str_bytes, src_date, svc_n,
     crc) = struct.unpack_from("<4sHHHHIIIII", raw, 0)
    if ver != 1:
        raise ValueError(f"ORDB version {ver} not supported")
    need = 32 + svc_n * 8 + state_n * 8 + county_n * 16 + rec_n * 20 + str_bytes
    if need != len(raw):
        raise ValueError(f"ORDB size {len(raw)} != header size {need}")
    if _crc(raw[32:]) != crc:
        raise ValueError("ORDB crc mismatch")
    off = 32
    services = [raw[off + i * 8:off + i * 8 + 8] for i in range(svc_n)]
    off += svc_n * 8
    states = []
    for i in range(state_n):
        fips, abbr, _pad, _noff = struct.unpack_from("<B2sBI", raw, off + i * 8)
        states.append((fips, abbr))
    off += state_n * 8
    counties = []
    for i in range(county_n):
        fips, lat, lon, _noff = struct.unpack_from("<IiiI", raw, off + i * 16)
        counties.append((fips, lat, lon))
    off += county_n * 16
    pool = raw[off + rec_n * 20:]

    def s(o: int) -> bytes:
        if o >= len(pool):
            raise ValueError(f"ORDB string offset {o} is outside the {len(pool)} byte pool")
        end = pool.index(b"\x00", o)
        return pool[o:end]

    records = []
    prev = 0
    for i in range(rec_n):
        hz, cf, sf, svc, cat, mod, cs, ent = struct.unpack_from("<IIBBBBII", raw, off + i * 20)
        if hz < prev:
            raise ValueError("ORDB records are not frequency-sorted")
        prev = hz
        records.append((hz, cf, sf, svc, cat, mod, s(cs), s(ent)))
    return src_date, services, states, counties, records


MAX_BLOCKS = 16384  # kMaxBlocks in rf_sd_pack.cpp


def _category_bit(cat: int) -> int:
    return (1 << cat) if cat < 8 else 0xFF


def _pack_blocks(records, block_bytes: int):
    """Greedy fill: each block takes records in order until the next one (and its new strings)
    would not fit. Returns a list of (records_in_block, block_bytes_payload)."""
    limit = block_bytes - BLOCK_CRC_BYTES
    blocks = []
    cur = []
    strings = {}
    pool = bytearray()
    used = BLOCK_HEAD_BYTES

    def cost(rec, known):
        add = RECORD_BYTES
        cs, ent = rec[6], rec[7]
        if cs not in known:
            add += len(cs) + 1
        if ent not in known and ent != cs:
            add += len(ent) + 1
        return add

    def flush():
        if len(blocks) >= MAX_BLOCKS:  # before padding another block into memory
            raise ValueError(f"more than {MAX_BLOCKS} blocks, the most the firmware loads: "
                             f"use a larger --block-bytes than {block_bytes}")
        head = struct.pack("<HH", len(cur), len(pool))
        body = bytearray(head)
        for rec, cs_off, ent_off in cur:
            hz, cf, sf, svc, cat, mod, _cs, _ent = rec
            body += struct.pack("<IIBBBBHH", hz, cf, sf, svc, cat, mod, cs_off, ent_off)
        body += pool
        if len(body) > limit:
            raise AssertionError("block overflow")
        body += b"\x00" * (limit - len(body))
        body += struct.pack("<I", _crc(bytes(body)))
        blocks.append(([r for r, _a, _b in cur], bytes(body)))

    for rec in records:
        need = cost(rec, strings)
        if cur and used + need > limit:
            flush()
            cur, strings, pool, used = [], {}, bytearray(), BLOCK_HEAD_BYTES
            need = cost(rec, strings)
        if used + need > limit:
            raise ValueError("a single record does not fit in a block")
        offs = []
        for t in (rec[6], rec[7]):
            o = strings.get(t)
            if o is None:
                o = len(pool)
                if o > 0xFFFF:
                    raise AssertionError("string offset overflow")
                pool += t + b"\x00"
                strings[t] = o
            offs.append(o)
        cur.append((rec, offs[0], offs[1]))
        used += need
    if cur:
        flush()
    return blocks


def build_orpk(source_date, services, states, counties, records,
               block_bytes: int = DEFAULT_BLOCK_BYTES) -> bytes:
    if block_bytes < 1024 or block_bytes > 65536 or block_bytes % 512:
        raise ValueError("block_bytes must be 1024..65536 and a multiple of 512")
    if len(services) > 256 or len(states) > 128 or len(counties) > 4096:
        raise ValueError("table too large")
    blocks = _pack_blocks(records, block_bytes)
    # Differs whenever any block's content does, so a replaced file has a different header.
    content_tag = _crc(b"".join(body[-BLOCK_CRC_BYTES:] for _recs, body in blocks)) & 0xFFFF

    tables = bytearray()
    for svc in services:
        tables += bytes(svc[:8]).ljust(8, b"\x00")
    for fips, abbr in states:
        tables += struct.pack("<B2sB", fips, bytes(abbr[:2]).ljust(2, b"\x00"), 0)
    for fips, lat, lon in counties:
        tables += struct.pack("<Iii", fips, lat, lon)

    index = bytearray()
    first_record = 0
    for recs, _body in blocks:
        mask = 0
        for r in recs:
            mask |= _category_bit(r[4])
        index += struct.pack("<IIIHBB", recs[0][0], recs[-1][0], first_record, len(recs), mask, 0)
        first_record += len(recs)

    tables_offset = HEADER_BYTES
    index_offset = tables_offset + len(tables)
    meta_end = index_offset + len(index)
    blocks_offset = (meta_end + block_bytes - 1) // block_bytes * block_bytes
    file_bytes = blocks_offset + len(blocks) * block_bytes
    if file_bytes > 0xFFFFFFFF:
        raise ValueError("pack too large")
    meta = bytes(tables) + bytes(index)
    head = struct.pack(
        "<4sHHIIIIHHHHIIIIIII",
        MAGIC, VERSION, HEADER_BYTES, block_bytes, len(blocks), len(records), source_date,
        len(services), len(states), len(counties), content_tag,
        tables_offset, len(tables), index_offset, len(index), blocks_offset, file_bytes,
        _crc(meta),
    )
    assert len(head) == 60
    head += struct.pack("<I", _crc(head))
    out = bytearray(head)
    out += meta
    out += b"\x00" * (blocks_offset - len(out))
    for _recs, body in blocks:
        out += body
    assert len(out) == file_bytes
    return bytes(out)


def ordb_v1_to_orpk(raw_ordb: bytes, block_bytes: int = DEFAULT_BLOCK_BYTES) -> bytes:
    src_date, services, states, counties, records = parse_ordb_v1(raw_ordb)
    return build_orpk(src_date, services, states, counties, records, block_bytes)


def main(argv=None):
    ap = argparse.ArgumentParser(description="Convert an ORDB v1 pack (.ordb.z or raw) to the ORPK block format.")
    ap.add_argument("src", type=Path, help="us_fcc.ordb.z (zlib) or a raw ORDB v1 file")
    ap.add_argument("out", type=Path, help="output us_fcc.orpk")
    ap.add_argument("--block-bytes", type=int, default=DEFAULT_BLOCK_BYTES)
    args = ap.parse_args(argv)
    data = args.src.read_bytes()
    if data[:4] != b"ORDB":
        data = zlib.decompress(data)
    pack = ordb_v1_to_orpk(data, args.block_bytes)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(pack)
    block_count, rec_count = struct.unpack_from("<II", pack, 12)
    print(f"ORPK_OK out={args.out} bytes={len(pack)} blocks={block_count} records={rec_count} "
          f"block_bytes={args.block_bytes}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

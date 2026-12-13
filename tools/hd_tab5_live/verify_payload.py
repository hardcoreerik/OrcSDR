"""Offline regression for the recorded P1 experiments, without audio output."""
import argparse
import sys
import zlib
from pathlib import Path

from verify import fields, require
from verify_sis import examine

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from hd_fragments import Boundary, units
from hd_transport import (
    Invalid,
    metadata,
    packet_crc,
    payload,
    repair,
    split_pci,
    unwrap,
)


def inspect_frame(raw, *, boundaries=None):
    """Check only the observed KRVM profile. Lengths exclude the unparsed tail."""
    pci, data = split_pci(raw)
    require(pci == 0xE3634C, "unexpected PCI")
    offset = 0
    sequences = []
    programs = []
    streams = []
    packets = 0
    for extent, extension in ((12113, b"\x90\xa0\x16"), (5937, b"\x92\xa0\x00")):
        fixed = repair(data[offset:offset + 96])
        require(fixed is not None and fixed[1] == 0, "expected clean RS header")
        h = fixed[0]
        require(h[8] & 63 == 0 and h[11] & 6 == 6, "expected fragmented mode zero")
        sequences.append((h[8] >> 6) | ((h[9] & 1) << 2))
        count = (h[12] >> 1) & 63
        ext = 14 + 2 * count
        require(h[12] & 128 and count in (32, 33, 34) and h[ext:ext+3] == extension, "entries or HEF")
        packets += count
        start = h[13] + 1
        require(start == ext + 128, "first packet")
        streams.append(data[offset+ext+3:offset+start])
        pieces = []
        for j in range(14, ext, 2):
            end = 1 + int.from_bytes(h[j:j+2], "little")
            require(start + 1 < end <= extent, "locator")
            require(packet_crc(data[offset + start:offset + end]) == 0, "packet CRC")
            if boundaries is not None:
                pieces.append(memoryview(data)[offset + start:offset + end - 1])
            start = end
        if boundaries is not None:
            first_full = (h[11] >> 3) | ((h[12] & 1) << 5)
            programs.append(Boundary(len(sequences), sequences[-1], first_full, tuple(pieces)))
        require(start == extent, "program extent")
        offset += extent
    require(len(data) - offset == 219, "tail")
    if boundaries is not None:
        boundaries.extend(programs)
    return sequences, streams, packets


def check_text(first, second, *, hd1_suffix=b""):
    for i in range(2):
        require(second[0][i] == (first[0][i] ^ 1), "PDU sequence")
        wire = first[1][i] + second[1][i]
        messages = []
        for m in wire.split(b"\x7e")[1:-1]:
            if not m:
                continue
            data = unwrap(b"\x7e" + m + b"\x7e")
            if not i and hd1_suffix:
                # Capture-specific bytes outside ID3, covered by the wire FCS.
                require(data.endswith(hd1_suffix), "unexpected HD1 suffix")
                data = data[:-len(hd1_suffix)]
            messages.append(metadata(data, i, 0, live=True))
        require(len(messages) >= 2, "missing PSD repeats")
        require(all(m.title and bool(m.artist) == bool(i) for m in messages), "PSD fields")
        print("HD", i+1, "valid PSD messages", len(messages), "artist present", bool(i))


def check(folder, case, raw_dir):
    path = folder / f"hd-live-{case}.log"
    positive = not case.endswith("control")
    stored = case.startswith(("stored", "pie"))
    missing = {"stored1": [1, 2, 3], "stored2": [1, 2, 3, 12]}.get(case)
    examine(path, positive, device_directory=True, missing=missing)
    lines = path.read_text().splitlines()
    if case.startswith("pie"):
        start_info = fields(lines[1], "HD_START")
        require(start_info["pie_checks"] == 520 and start_info["staged"] == 1
                and start_info["first_offset"] == 1, "unexpected vector preflight")
    banks = [fields(s, "HD_BANKS") for s in lines if s.startswith("HD_BANKS ")]
    count = 2 if positive else 0
    workspace = 1925984 if stored else 781664
    require(banks == [{"count": count, "broken": 0, "workspace": workspace}], "bank accounting")
    fec = [s.split() for s in lines if s.startswith("HD_FEC ")]
    require(len(fec) == count, "missing FEC")
    guards = []
    frames = []
    audio = []
    for i, row in enumerate(fec):
        item = dict(x.split("=") for x in row[1:])
        require(int(item["bank"]) == i and item["closed"] == "1" and
                int(item["steps"]) == (286 if stored else 144),
                "incomplete traceback")
        if stored:
            require(int(item["forward"]) + int(item["reverse"]) == int(item["us"]),
                    "stage times")
        guards.append(int(item["guard"]))
        print(case, i, "FEC core %", round(100 * int(item["us"]) / (512 * 2160e6 / 744187.5), 2))
        if raw_dir:
            raw = (raw_dir / f"{case}.{i}.p1").read_bytes()
            require(zlib.crc32(raw) == int(item["crc"], 16), "transfer CRC")
            try:
                payload(raw)
            except Invalid as err:
                require(str(err) == "unsupported PCI", "wrong rejection")
            else:
                raise ValueError("lab parser accepted live format")
            programs = []
            frames.append(inspect_frame(raw, boundaries=programs))
            audio.append((guards[-1], programs))
            print(frames[-1][2], "CRC passes, HD1/HD2 sequences", frames[-1][0])
            damaged = bytearray(raw)
            damaged[222] ^= 1
            try:
                inspect_frame(damaged)
            except ValueError as err:
                require(str(err) == "packet CRC", "wrong corruption rejection")
            else:
                raise ValueError("accepted corrupted packet")
    if positive:
        delta = guards[1] - guards[0]
        periods = 2 if case == "payload3" else 1
        require(abs(delta - periods * 512 * 2160) <= 24, "guard separation")
        print("skipped frames", periods - 1)
        if stored:
            # Exclude windows that overlap the start or end of collection.
            start = guards[0] - 511 * 2160
            active = [sum(map(int, s[-3:-1])) for s in map(str.split, lines)
                      if s[0] == "HD_OBS" and start + 38*2160 <= int(s[1])*69120 <= guards[1]]
            require(len(active) == (30 if case == "piediag" else 31), "active windows")
            convert = fields(lines[-1], "HD_END")["convert"] / 128
            decode = sum(int(dict(v.split("=") for v in r[1:])["us"]) for r in fec) / 32
            analysis = sum(active) / len(active)
            scale = 100 * 744187.5 / 69120e6
            print("active analysis %, estimated total %", round(analysis * scale, 2),
                  round((convert + analysis + decode) * scale, 2))
        if raw_dir and periods == 1:
            verify_units(audio)
            check_text(*frames, hd1_suffix=b"\x00S" if case.startswith("pie") else b"")
        elif raw_dir:
            try:
                list(units(audio))
            except Invalid as err:
                require(str(err) == "guard gap", "unexpected gap rejection")
            else:
                raise ValueError("joined nonadjacent frames")
            print("rejected audio gap")


def verify_units(audio):
    counts = [0, 0]
    last = [None, None]
    peak = 0
    for hd, seq, data in units(audio):
        i = hd - 1
        require(last[i] is None or seq == (last[i]+1) % 64, "output discontinuity")
        last[i] = seq
        counts[i] += 1
        peak = max(peak, len(data))
    for i, count in enumerate(counts):
        expected = sum(len(ps[i].packets)-1 for _, ps in audio) - 1
        require(count == expected, "unit count")
    print("complete units HD1 HD2", *counts, "max bytes", peak)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("folder", type=Path)
    parser.add_argument("--raw-dir", type=Path, help="private P1 bank directory for packet checks")
    args = parser.parse_args()
    if not args.raw_dir:
        print("Logs only. Skipping transfer and packet checks.")
    for name in ("payload2", "payloadcontrol", "payload3", "stored1", "storedcontrol", "stored2",
                 "piediag", "piecontrol", "pie2"):
        check(args.folder, name, args.raw_dir)

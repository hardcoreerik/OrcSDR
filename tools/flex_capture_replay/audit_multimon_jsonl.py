#!/usr/bin/env python3
"""Privacy-safe structural audit of multimon-ng FLEX_NEXT JSONL output.

Never prints message bodies, subscriber identifiers, or capcodes.
"""
import collections
import json
import sys
from pathlib import Path


def unpack_6bit_lsb(s: str):
    if not s or any(ord(c) < 0x30 or ord(c) > 0x6F for c in s) or (len(s) % 4) == 1:
        return None
    acc = 0
    bits = 0
    out = bytearray()
    for c in s:
        acc |= (ord(c) - 0x30) << bits
        bits += 6
        if bits >= 8:
            out.append(acc & 0xFF)
            acc >>= 8
            bits -= 8
    if bits > 0 and acc != 0:
        return None
    return bytes(out)


def main() -> int:
    path = Path(
        sys.argv[1]
        if len(sys.argv) > 1
        else r"F:\AI\RSA-Sandbox\targets\flex-9318625-189s-22050-wav\build\multimon-flex-next.jsonl"
    )
    recs = [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines() if line.strip()]
    aln = [r for r in recs if r.get("msg_type") == "alphanumeric"]
    full = [r for r in aln if r.get("fragment") in ("complete", "reassembled")]

    armor_full = []
    plain_full = []
    cap_modes = collections.defaultdict(lambda: [0, 0])
    for r in full:
        msg = r.get("message", "")
        cc = r.get("capcode")
        is_armor = len(msg) >= 16 and " " not in msg and all(0x30 <= ord(c) <= 0x6F for c in msg)
        if is_armor:
            armor_full.append(r)
            cap_modes[cc][1] += 1
        else:
            plain_full.append(r)
            cap_modes[cc][0] += 1

    unique_all = {}
    for r in armor_full:
        unique_all.setdefault(r["message"], []).append(r)
    valid_unique = [
        (m, rl)
        for m, rl in unique_all.items()
        if any(r.get("sig_ok") and r.get("k_ok") for r in rl)
    ]
    lsb_ok = sum(1 for m, _ in valid_unique if unpack_6bit_lsb(m) is not None)
    aligned16 = sum(
        1
        for m, _ in valid_unique
        if (b := unpack_6bit_lsb(m)) is not None and (len(b) % 16) == 0
    )

    out = {
        "total_jsonl_records": len(recs),
        "alphanumeric_records": len(aln),
        "full_logical_messages": len(full),
        "plain_logical_messages": len(plain_full),
        "armor_0x30_6f_total": len(armor_full),
        "armor_0x30_6f_unique": len(unique_all),
        "armor_0x30_6f_valid_unique": len(valid_unique),
        "armor_lsb_pad_zero": lsb_ok,
        "armor_aligned16": aligned16,
        "capcodes_plain_only": sum(1 for p, o in cap_modes.values() if p > 0 and o == 0),
        "capcodes_opaque_only": sum(1 for p, o in cap_modes.values() if p == 0 and o > 0),
        "capcodes_mixed": sum(1 for p, o in cap_modes.values() if p > 0 and o > 0),
    }
    print(json.dumps(out, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

#!/usr/bin/env python3
"""Build signaldex.pak, the Signal Dex card pack the Tab5 reads from /orcsdr/signaldex/ on its SD card.

The art is not part of this repository (its redistribution rights are not confirmed), so point this at a local
Signal Dex folder: either OrcSignalHunter's Artwork/SignalDex (cards.json + png-turbo/) or an extracted
SignalDex reference library (catalog.json + turbo/png/).

Layout: "SDEX", u32 version, u32 count, `count` records of 212 bytes (id 72, name 72, frequency 36,
modulation 24, u32 offset, u32 length), then the PNG files. Little-endian. Length 0 means no art.
"""
import argparse
import json
import struct
from pathlib import Path

RECORD = struct.Struct("<72s72s36s24sII")
ART_MAX = 24 * 1024
CARD_MAX = 2000  # hunt_app.cpp


def text(value, size):
    """UTF-8, cut to fit with a terminating zero. Dashes are normalised: the device font is ASCII."""
    plain = str(value or "").replace("\u2013", "-").replace("\u2014", "-")
    return plain.encode("ascii", "replace")[: size - 1]


def read_cards(root):
    if (root / "cards.json").exists():
        data = json.loads((root / "cards.json").read_text(encoding="utf-8"))
        for card in data if isinstance(data, list) else data["cards"]:
            radio, kind = card.get("radio") or {}, card.get("classification") or {}
            yield (card["id"], card["name"], radio.get("frequencies_raw"), kind.get("modulation"),
                   root / "png-turbo" / f"{card['id']}.png")
    else:
        data = json.loads((root / "catalog.json").read_text(encoding="utf-8"))
        for card in data if isinstance(data, list) else data["entries"]:
            yield (card["id"], card["name"], card.get("frequency"), card.get("modulation"),
                   root / "turbo" / "png" / f"{card['id']}.png")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    cards = sorted(read_cards(args.source), key=lambda c: c[1].lower())
    if len(cards) > CARD_MAX:
        raise SystemExit(f"{len(cards)} cards: the Tab5 reads at most {CARD_MAX}")
    offset = 12 + RECORD.size * len(cards)
    records, blobs, drawn = [], [], 0
    for card_id, name, frequency, modulation, png in cards:
        blob = png.read_bytes() if png.exists() else b""
        if len(blob) > ART_MAX:
            raise SystemExit(f"{png.name} is over {ART_MAX} bytes")
        records.append(RECORD.pack(text(card_id, 72), text(name, 72), text(frequency, 36), text(modulation, 24),
                                   offset, len(blob)))
        blobs.append(blob)
        offset += len(blob)
        drawn += bool(blob)
    args.output.write_bytes(b"SDEX" + struct.pack("<II", 1, len(cards)) + b"".join(records) + b"".join(blobs))
    print(f"{args.output}: {len(cards)} cards, {drawn} with art, {args.output.stat().st_size} bytes")


if __name__ == "__main__":
    main()

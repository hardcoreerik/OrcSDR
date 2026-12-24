#!/usr/bin/env python3
"""Copy the GSL3680 touch firmware out of a Guition JC8012P4A1's own factory flash image.

The touch controller has no flash, so the host must load its program at every start. That program carries no licence
that would allow OrcSDR to distribute it, so it is never committed: read it from the board you own, before flashing.

    esptool --port COMx --baud 921600 read-flash 0x0 0x570000 factory.bin
    python tools/extract-gsl3680-firmware.py factory.bin

Output (ignored by git): local/gsl3680_fw.bin, 5 bytes per entry: register, then a little-endian 32-bit value.
"""
import pathlib
import struct
import sys

APP_OFFSET = 0x20000
PAGE_REGISTER = 0xF0


def find_table(image: bytes) -> list[tuple[int, int]]:
    """The longest run of {u32 register, u32 value} rows: page selects (0xF0) and word registers 0x00..0x7C."""
    best: list[tuple[int, int]] = []
    for phase in (0, 4):
        run: list[tuple[int, int]] = []
        for register, value in struct.iter_unpack("<II", image[phase : phase + (len(image) - phase) // 8 * 8]):
            page = register == PAGE_REGISTER and value < 0x200
            if page or (run and register < 0x80 and register % 4 == 0):
                run.append((register, value))
                continue
            if len(run) > len(best):
                best = run
            run = []
        if len(run) > len(best):
            best = run
    # Each page is one select followed by its 32 words; drop anything that only looked like a row at the end.
    return best[: len(best) // 33 * 33]


def valid(table: list[tuple[int, int]]) -> bool:
    return len(table) >= 33 * 64 and all(
        register == (PAGE_REGISTER if i % 33 == 0 else (i % 33 - 1) * 4) for i, (register, _) in enumerate(table)
    )


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    table = find_table(pathlib.Path(sys.argv[1]).read_bytes()[APP_OFFSET:])
    if not valid(table):
        print("No GSL3680 firmware table found: is this the factory image of a JC8012P4A1?", file=sys.stderr)
        return 1
    out = pathlib.Path(__file__).resolve().parent.parent / "local" / "gsl3680_fw.bin"
    out.parent.mkdir(exist_ok=True)
    out.write_bytes(b"".join(struct.pack("<BI", register, value) for register, value in table))
    print(f"{out}: {len(table)} entries, {len(table) // 33} pages")
    return 0


if __name__ == "__main__":
    sys.exit(main())

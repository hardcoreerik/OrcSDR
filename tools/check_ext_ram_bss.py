#!/usr/bin/env python3
"""Fail the build when a PSRAM .bss object has a starting value.

The linker places .ext_ram.bss in a NOBITS section: nothing loads it, so an
object declared with EXT_RAM_BSS_ATTR starts as all zero bytes whatever its
initialiser says. The compiler gives no warning. This reads the built static
libraries and reports every .ext_ram.bss input section that holds a non-zero
byte or a relocation (a pointer or vtable starting value).

Fix a reported object with ORCSDR_EXT_RAM_OBJECT (ui/ext_ram_object.hpp).
"""

import argparse
import pathlib
import struct
import subprocess
import sys

SHT_SYMTAB, SHT_RELA, SHT_NOBITS, SHT_REL = 2, 4, 8, 9


def archive_members(path):
    data = path.read_bytes()
    if data[:8] != b"!<arch>\n":
        raise ValueError(f"{path}: not an ar archive")
    offset, long_names = 8, b""
    while offset + 60 <= len(data):
        name = data[offset:offset + 16].decode("ascii").rstrip()
        size = int(data[offset + 48:offset + 58])
        body = data[offset + 60:offset + 60 + size]
        offset += 60 + size + (size & 1)
        if name == "//":
            long_names = body
        elif name not in ("/", "/SYM64/"):
            if name.startswith("/"):
                name = long_names[int(name[1:]):].split(b"\n", 1)[0].decode("utf-8")
            yield name.rstrip("/"), body


def lost_objects(elf):
    """Yield (symbol, size) for every object whose starting value would be lost."""
    if elf[:6] != b"\x7fELF\x01\x01":  # ELF32 little-endian
        return
    shoff, = struct.unpack_from("<I", elf, 32)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", elf, 46)
    if shnum == 0 and shoff:  # extended numbering
        shnum, = struct.unpack_from("<I", elf, shoff + 20)
    if shstrndx == 0xFFFF:
        shstrndx, = struct.unpack_from("<I", elf, shoff + 24)
    sections = [struct.unpack_from("<10I", elf, shoff + i * shentsize) for i in range(shnum)]

    def text(table, at):
        start = sections[table][4] + at
        return elf[start:elf.index(b"\0", start)].decode("utf-8", "replace")

    psram = {i for i, s in enumerate(sections)
             if text(shstrndx, s[0]).startswith(".ext_ram.bss")}
    lost = {i for i in psram
            if sections[i][1] != SHT_NOBITS
            and any(elf[sections[i][4]:sections[i][4] + sections[i][5]])}
    lost |= {s[7] for s in sections if s[1] in (SHT_RELA, SHT_REL) and s[5] and s[7] in psram}
    if not lost:
        return

    named = set()
    for section in sections:
        if section[1] != SHT_SYMTAB:
            continue
        for at in range(section[4], section[4] + section[5], section[9]):
            name, _value, size, info, _other, index = struct.unpack_from("<IIIBBH", elf, at)
            if index in lost and info & 0xF == 1:  # STT_OBJECT
                named.add(index)
                yield text(section[6], name), size
    for index in lost - named:
        yield text(shstrndx, sections[index][0]), sections[index][5]


def demangle(names, cxxfilt):
    if not cxxfilt or not names:
        return names
    try:
        out = subprocess.run([cxxfilt], input="\n".join(names) + "\n", text=True,
                             capture_output=True, check=True).stdout.splitlines()
    except (OSError, subprocess.CalledProcessError):
        return names
    return out if len(out) == len(names) else names


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("build", type=pathlib.Path, help="ESP-IDF build directory")
    parser.add_argument("--cxxfilt", help="c++filt for readable names")
    args = parser.parse_args()

    # Archives, not loose objects: a deleted source leaves its .obj behind.
    archives = sorted((args.build / "esp-idf").rglob("lib*.a"))
    if not archives:
        print(f"check_ext_ram_bss: no libraries under {args.build}", file=sys.stderr)
        return 2
    found = [(archive.name, member, symbol, size)
             for archive in archives
             for member, body in archive_members(archive)
             for symbol, size in lost_objects(body)]
    if not found:
        return 0
    names = demangle([f[2] for f in found], args.cxxfilt)
    print("check_ext_ram_bss: these PSRAM .bss objects lose their starting values "
          "(they boot as zeros):", file=sys.stderr)
    for (archive, member, _symbol, size), name in zip(found, names):
        print(f"  {archive}({member}): {name} [{size} bytes]", file=sys.stderr)
    print("Declare each with ORCSDR_EXT_RAM_OBJECT from ui/ext_ram_object.hpp.", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())

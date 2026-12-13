"""Bounded MP1 SIS advertisements. This path has no audio or PSD decoder."""

from typing import NamedTuple

from hd_pids import BLOCK, checked, number, receive_frames


class Advertisement(NamedTuple):
    hd: int
    restricted: bool
    program_type: int
    sound: int


def descriptors(bits):
    """SY_IDD_1020s section 4.6. Only service-first words are supported."""
    if not checked(bits) or bits[0] or number(bits[2:6]) != 6:
        return ()
    found = {}
    for offset in (2, 33) if bits[1] else (2,):
        if number(bits[offset : offset + 4]) != 6:
            break
        fields = bits[offset + 4 : offset + 31]
        if number(fields[:2]) != 0 or number(fields[17:22]):
            continue
        p = number(fields[3:9])
        if p >= 8:
            continue
        item = Advertisement(
            p + 1, bool(fields[2]), number(fields[9:17]), number(fields[22:27])
        )
        if p in found and item != found[p]:
            return ()
        found[p] = item
    return tuple(found.values())


class Directory:
    """Per-tune state. Require matching advertisements in two distinct blocks."""

    def __init__(self):
        self.station = None
        self.slots = [None] * 8
        self.end = 0

    def update(self, end, station, bits):
        if station is None or station != self.station or end != self.end + BLOCK:
            self.slots = [None] * 8
        self.end = end
        self.station = station
        if station is None:
            return ()
        # A matching advertisement at the last allowed block refreshes
        # the entry. Expire it on this same block if the repeat is absent.
        for item in descriptors(bits):
            k = item.hd - 1
            old = self.slots[k]
            self.slots[k] = (item, end, old is not None and item == old[0])
        for k, entry in enumerate(self.slots):
            if entry and end - entry[1] >= 16 * BLOCK:
                self.slots[k] = None
        return tuple(entry[0] for entry in self.slots if entry and entry[2])


def discover(iq, rows):
    directory = Directory()
    for end, side, station, bits in receive_frames(iq, rows):
        yield end, side, station, directory.update(end, station, bits)

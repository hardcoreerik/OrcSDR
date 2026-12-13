"""Offline FM MP1 CW0 subset. No audio decoding or fragmented PDUs."""

from typing import NamedTuple

from hd_rs import repair


class Invalid(ValueError):
    """Reject the complete candidate rather than publishing partial metadata."""


class Program(NamedTuple):
    hd: int
    packets: int
    sequence: int
    title: str
    artist: str


def require(condition, field):
    if not condition:
        raise Invalid(field)


def split_pci(frame):
    """Remove 24 dispersed PCI bits without expanding the full frame to bits."""
    require(len(frame) == 18272, "P1 size")
    out = bytearray()
    pci = 0
    next_bit = 116176
    used = value = 0
    for pos, byte in enumerate(frame):
        offset = next_bit - 8 * pos
        width = 8
        if next_bit < 116176 + 24 * 1248 and 0 <= offset < 8:
            low = 7 - offset
            pci = (pci << 1) | ((byte >> low) & 1)
            next_bit += 1248
            byte = ((byte >> (low + 1)) << low) | (byte & ((1 << low) - 1))
            width = 7
        value = (value << width) | byte
        used += width
        if used >= 8:
            used -= 8
            out.append(value >> used)
            value &= (1 << used) - 1
    require(not used and len(out) == 18269, "PCI extent")
    return pci, out


def payload(frame):
    pci, out = split_pci(frame)
    require(pci == 0x38D8D3, "unsupported PCI")
    return out


def packet_crc(packet):
    reg = 255
    for byte in packet:
        reg ^= byte
        for _ in range(8):
            reg = ((reg << 1) ^ (0x31 if reg & 128 else 0)) & 255
    return reg


def unwrap(wire):
    require(wire[0] == wire[-1] == 126, "flags")
    chunks = [v for v in wire.split(b"\x7e") if v]
    require(len(chunks) == 1, "PSD boundary")
    data = bytearray()
    escaped = False
    crc = 65535
    for byte in chunks[0]:
        if escaped:
            require(byte in (0x5D, 0x5E), "escape")
            byte ^= 32
            escaped = False
        elif byte == 125:
            escaped = True
            continue
        data.append(byte)
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0x8408 if crc & 1 else 0)
    require(not escaped and len(data) >= 19 and crc == 0xF0B8, "PSD FCS")
    return data[:-2]


def metadata(data, program, count, *, live=False):
    port = 0x5100 if not program else 0x5200 + program
    require(
        len(data) >= 17
        and data[0] == 33
        and int.from_bytes(data[1:3], "little") == port,
        "PSD route",
    )
    seq = int.from_bytes(data[3:5], "little")
    trailer = 0 if live else 2
    require(data[5:11] == b"ID3\x03\0\0" and (live or data[-2:] == b"UF"), "ID3 format")
    size = 0
    for byte in data[11:15]:
        require(byte < 128, "synchsafe")
        size = size * 128 + byte
    require(15 + size + trailer == len(data), "ID3 length")
    fields = {}
    i = 15
    end = i + size
    while i < end:
        require(end - i >= 10, "field header")
        key = bytes(data[i : i + 4])
        length = int.from_bytes(data[i + 4 : i + 8], "big")
        require(
            data[i + 8 : i + 10] == b"\0\0" and 0 < length <= end - i - 10,
            "field extent",
        )
        i += 10
        if key in (b"TIT2", b"TPE1"):
            require(key not in fields and data[i] == 0, "text encoding or duplicate")
            text = data[i + 1 : i + length].decode("latin1").rstrip("\0")
            require((text or live) and text.isprintable(), "text content")
            fields[key] = text
        i += length
    require(any(fields.values()), "missing text")
    return Program(
        program + 1, count, seq, fields.get(b"TIT2", ""), fields.get(b"TPE1", "")
    )


class Multiplex(NamedTuple):
    sequence: int
    streams: dict
    repairs: dict
    audio: dict


def multiplex(data, *, audio=False):
    """Validate a complete public, mode-zero, 16-bit-locator audio multiplex."""
    require(len(data) == 18269, "payload size")
    offset = 0
    result = {}
    programs = {}
    repairs = {}
    sequence = None
    while offset < len(data):
        if audio and result and not any(memoryview(data)[offset:]):
            # Our lab encoder zero-fills unused CW0 capacity.
            break
        require(len(result) < 8 and len(data) - offset >= 96, "program extent")
        fixed = repair(data[offset : offset + 96])
        require(fixed is not None, "RS syndrome")
        head, count_fixed = fixed
        require(
            not head[8] & 63
            and not head[9] & 1
            and not head[11] & 6
            and head[12] & 128,
            "mode or fragmentation",
        )
        seq = head[8] >> 6
        if sequence is None:
            sequence = seq
        require(seq == sequence and seq <= 1, "PDU sequence")
        count = (head[12] >> 1) & 63
        ext = 14 + 2 * count
        first_packet = head[13] + 1
        require(
            0 < count <= 32
            and ext + 3 < first_packet
            and offset + first_packet < len(data),
            "locator table",
        )
        require(
            head[ext] & 0xF1 == 0x90
            and head[ext + 1] & 0xFE == 0xA0
            and head[ext + 2] < 128,
            "HEF",
        )
        p = (head[ext] >> 1) & 7
        require(p not in result, "duplicate program")
        repairs[p + 1] = count_fixed
        start = first_packet
        packets = []
        for j in range(14, ext, 2):
            stop = 1 + int.from_bytes(head[j : j + 2], "little")
            require(start + 1 < stop <= len(data) - offset, "packet extent")
            require(
                packet_crc(region(data, offset, head, start, stop)) == 0, "packet CRC"
            )
            if audio:
                packets.append(bytes(region(data, offset, head, start, stop - 1)))
            start = stop
        wire = region(data, offset, head, ext + 3, first_packet)
        if audio:
            programs[p + 1] = tuple(packets)
        result[p] = (wire, count)
        offset += start
    return Multiplex(sequence, result, repairs, programs)


def regions(data, *, selected=None):
    mux = multiplex(data, audio=selected is not None)
    if selected is not None:
        require(selected in mux.audio, "missing program")
        return mux.sequence, mux.audio[selected], mux.repairs
    return mux.sequence, mux.streams, mux.repairs


def parse_report(data):
    seq, streams, repairs = regions(data)
    return (
        seq,
        tuple(
            metadata(unwrap(wire), p, count)
            for p, (wire, count) in sorted(streams.items())
        ),
        repairs,
    )


def region(data, offset, head, start, stop):
    # The parity-protected region can extend into the PSD or first packet.
    if start >= 96:
        return data[offset + start : offset + stop]
    return head[start:stop] + data[offset + 96 : offset + max(96, stop)]


def parse(data):
    return parse_report(data)[:2]


def decode(frame):
    return parse(payload(frame))


class Fragments:
    """One bounded encoded HDLC fragment per public program, indexed from zero."""

    limit = 1024

    def __init__(self):
        self.parts = {}

    def feed(self, p, wire, count):
        part = self.parts.get(p)
        messages = []
        for b in wire:
            if b == 126:
                if part:
                    messages.append(metadata(unwrap(b"~" + part + b"~"), p, count))
                part = bytearray()
            elif part is not None:
                require(len(part) < self.limit, "PSD overflow")
                part.append(b)
        if part is not None:
            self.parts[p] = part
        return messages


class NowPlaying:
    """Per tune. Call on each reporting window, including gaps and lost lock."""

    def __init__(self):
        self.station = None
        self.last = None
        self.entries = {}
        self.seen = {}
        self.sequence = None
        self.fragments = Fragments()
        self.frame_window = None
        self.repairs = {}
        self.invalid_programs = set()
        self.status = "searching"

    def update(self, window, station, advertised, frame=None):
        if station is None or station != self.station or self.last != window - 1:
            self.__init__()
        self.station = station
        self.last = window
        if station is None:
            return ()
        if self.status == "searching":
            self.status = "waiting"
        for hd, (_, updated) in list(self.entries.items()):
            if hd not in advertised or window - updated >= 32:
                del self.entries[hd]
                if not self.entries:
                    self.status = "expired" if hd in advertised else "waiting"
        for p in list(self.fragments.parts):
            if p + 1 not in advertised:
                self.fragments.parts.pop(p)
        if self.frame_window is not None and window - self.frame_window > 16:
            self.fragments = Fragments()
        if frame is not None:
            try:
                if isinstance(frame, Multiplex):
                    seq, streams, repairs = frame.sequence, frame.streams, frame.repairs
                else:
                    seq, streams, repairs = regions(payload(frame))
            except Invalid:
                self.fragments = Fragments()
                self.repairs = {}
                self.entries.clear()
                self.status = "invalid"
            else:
                if seq != self.sequence:
                    if self.frame_window != window - 16:
                        self.fragments = Fragments()
                    self.frame_window = window
                    self.sequence = seq
                    self.repairs = repairs
                    self.invalid_programs.clear()
                    for p in list(self.fragments.parts):
                        if p not in streams:
                            self.fragments.parts.pop(p)
                    for p, (wire, count) in streams.items():
                        if p + 1 not in advertised:
                            continue
                        try:
                            messages = self.fragments.feed(p, wire, count)
                        except Invalid:
                            self.fragments.parts.pop(p, None)
                            self.entries.pop(p + 1, None)
                            self.invalid_programs.add(p + 1)
                            continue
                        for item in messages:
                            if self.seen.get(item.hd) != item.sequence:
                                self.seen[item.hd] = item.sequence
                                self.entries[item.hd] = (item, window)
                    if self.invalid_programs:
                        self.status = "invalid"
                    elif not self.entries and any(self.fragments.parts.values()):
                        self.status = "assembling"
        if self.entries:
            self.status = "current"
        return tuple(self.entries[hd][0] for hd in sorted(self.entries))

"""Host-only, mode-zero, both-edge-fragmented MP1 profile. No codec."""
from typing import NamedTuple

from hd_transport import require


class Boundary(NamedTuple):
    service: int
    pdu: int
    first_full: int
    packets: tuple


def units(frames):
    """Yield (HD number, six-bit sequence, bytes) from one uninterrupted tune.

    Input frames contain an end-guard sample index and CRC-checked programs.
    Do not infer continuity from wrapping header counters alone.
    """
    previous = {}
    last_guard = None
    for guard, programs in frames:
        if last_guard is not None:
            require(abs(guard - last_guard - 512 * 2160) <= 24, "guard gap")
        current = {}
        for p in programs:
            require(1 <= p.service <= 8 and p.service not in current, "service identity")
            require(p.pdu in (0, 1) and 0 <= p.first_full < 64, "sequence range")
            require(32 <= len(p.packets) <= 34 and all(p.packets), "packet count or length")
            current[p.service] = p
        require(current and (not previous or previous.keys() == current.keys()), "service change")
        # Validate every service before publishing any data from this frame.
        for hd, (pdu, seq, _) in previous.items():
            p = current[hd]
            require(p.pdu == (pdu ^ 1), "PDU discontinuity")
            require((p.first_full - 1) % 64 == seq, "audio sequence discontinuity")
        for hd, p in current.items():
            if hd in previous:
                _, seq, tail = previous[hd]
                yield hd, seq, tail + bytes(p.packets[0])
            for j in range(1, len(p.packets) - 1):
                yield hd, (p.first_full + j - 1) % 64, bytes(p.packets[j])
            # Copy only the tail, so it cannot retain the full input bank.
            previous[hd] = (p.pdu, (p.first_full + len(p.packets) - 2) % 64,
                            bytes(p.packets[-1]))
        last_guard = guard
    # The orphan leading and trailing fragments have no complete audio unit.

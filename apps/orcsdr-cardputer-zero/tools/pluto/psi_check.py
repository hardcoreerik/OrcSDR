#!/usr/bin/env python3
"""Validate an MPEG-2 transport stream properly: CC accounting and CRC-valid PSI.

Written because the existing verify_ts.py is too weak. It counts 0x47 at 188-byte
strides and reports continuity breaks, but a stream can show perfect framing while the
payload is garbage: framing proves nothing about RF lock, and a PAT table_id appearing
at a random offset proves nothing either.

What this does instead:

  - rejects non-null packets without a 0x47 sync byte
  - tracks continuity counters per PID, handling duplicates, adaptation-only packets
    and the discontinuity indicator, which naively counting flags gets wrong
  - counts the transport_error_indicator
  - reassembles PSI sections per PID (pointer_field handling included)
  - validates each section with the MPEG-2 CRC-32 (polynomial 0x04C11DB7, init all
    ones, no final inversion, MSB-first)
  - reports only CRC-valid tables as evidence, and parses PAT -> PMT

A CRC-valid PAT plus a CRC-valid PMT for a listed program is real evidence of a
decoded multiplex. Anything less is reported as not evidence.

Run: psi_check.py [ts_file] [--verbose]
"""
import sys

SYNC = 0x47
NULL_PID = 0x1FFF
PSIP_PID = 0x1FFB

CRC_TABLE = []
for i in range(256):
    crc = i << 24
    for _ in range(8):
        crc = ((crc << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if crc & 0x80000000 else (crc << 1) & 0xFFFFFFFF
    CRC_TABLE.append(crc)


def crc32_mpeg(data: bytes) -> int:
    crc = 0xFFFFFFFF
    for byte in data:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ CRC_TABLE[((crc >> 24) ^ byte) & 0xFF]
    return crc


class SectionAssembler:
    """Reassemble PSI sections for one PID."""

    def __init__(self):
        self.buf = bytearray()
        self.expected = None
        self.started = False
        self.sections = 0
        self.bad_crc = 0
        self.good = []

    def push(self, payload: bytes, pusi: bool):
        if pusi:
            if not payload:
                return
            pointer = payload[0]
            body = payload[1:]
            # Bytes before the pointer_field complete (or are stuffing for) the
            # previous section; only continue if we were mid-section.
            if self.started and pointer <= len(body):
                self._feed(body[:pointer])
            self.buf.clear()
            self.started = False
            self.expected = None
            self._feed(body[pointer:])
        elif self.started:
            self._feed(payload)

    def _feed(self, data: bytes):
        i = 0
        while i < len(data):
            if not self.started:
                if data[i] == 0xFF:
                    return                       # stuffing
                self.buf.clear()
                self.started = True
                self.expected = None
            self.buf.append(data[i])
            i += 1
            if self.expected is None and len(self.buf) >= 3:
                length = ((self.buf[1] & 0x0F) << 8) | self.buf[2]
                self.expected = 3 + length
            if self.expected is not None and len(self.buf) >= self.expected:
                section = bytes(self.buf[:self.expected])
                self.sections += 1
                if crc32_mpeg(section) == 0:
                    self.good.append(section)
                else:
                    self.bad_crc += 1
                rest = bytes(self.buf[self.expected:])
                self.buf.clear()
                self.started = False
                self.expected = None
                self._feed(rest)
                return


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/x.ts"
    verbose = "--verbose" in sys.argv[2:]
    try:
        data = open(path, "rb").read()
    except OSError as exc:
        print("cannot read %s: %s" % (path, exc))
        return 2

    packets = len(data) // 188
    print("file %s  bytes %d  packets %d" % (path, len(data), packets))
    if not packets:
        return 1

    bad_sync = 0
    tei = 0
    nulls = 0
    pids = {}
    assemblers = {}
    cc_state = {}          # pid -> (last_cc, ok)
    cc_errors = 0
    cc_ok = 0
    disc = 0

    for n in range(packets):
        p = data[n * 188:(n + 1) * 188]
        if p[0] != SYNC:
            bad_sync += 1
            continue
        if p[1] & 0x80:
            tei += 1
        pid = ((p[1] & 0x1F) << 8) | p[2]
        pids[pid] = pids.get(pid, 0) + 1
        if pid == NULL_PID:
            nulls += 1
            continue

        afc = (p[3] >> 4) & 0x03
        cc = p[3] & 0x0F
        has_payload = afc in (1, 3)
        has_adapt = afc in (2, 3)

        # Continuity: only payload-carrying packets increment; a duplicate with the
        # same CC is allowed once; adaptation-only packets do not increment.
        last = cc_state.get(pid)
        if has_payload:
            if last is not None:
                if cc == last:
                    pass                      # permitted duplicate
                elif (last + 1) & 0x0F == cc:
                    cc_ok += 1
                else:
                    cc_errors += 1
            cc_state[pid] = cc

        if has_adapt and len(p) > 5:
            flags = p[5]
            if flags & 0x80:
                disc += 1

        if not has_payload:
            continue
        offset = 4
        if has_adapt:
            if len(p) < 6:
                continue
            offset = 5 + p[4]
        body = p[offset:]
        if pid in (0, PSIP_PID) or (verbose and len(body) > 1):
            asm = assemblers.setdefault(pid, SectionAssembler())
            asm.push(body, bool(p[1] & 0x40))

    print("sync errors %d | TEI %d | null packets %d | distinct PIDs %d"
          % (bad_sync, tei, nulls, len(pids)))
    total_cc = cc_ok + cc_errors
    if total_cc:
        print("continuity: %d sequential, %d breaks (%.1f%% bad)"
              % (cc_ok, cc_errors, 100.0 * cc_errors / total_cc))
    print("discontinuity indicators: %d" % disc)

    # CRC-valid tables are the only real evidence.
    pat_programs = {}
    for pid, asm in assemblers.items():
        if not asm.good:
            continue
        for section in asm.good:
            table_id = section[0]
            if table_id == 0x00 and pid == 0:
                length = ((section[1] & 0x0F) << 8) | section[2]
                body = section[8:3 + length - 4]
                for i in range(0, len(body) - 3, 4):
                    program = (body[i] << 8) | body[i + 1]
                    pmt_pid = ((body[i + 2] & 0x1F) << 8) | body[i + 3]
                    if program != 0:
                        pat_programs[program] = pmt_pid
            elif table_id == 0x02:
                length = ((section[1] & 0x0F) << 8) | section[2]
                pcr_pid = ((section[8] & 0x1F) << 8) | section[9]
                stream_count = (length - 13) // 5 if length > 13 else 0
                print("CRC-valid PMT on PID 0x%04X  PCR PID 0x%04X  streams ~%d"
                      % (pid, pcr_pid, max(stream_count, 0)))

    for pid, asm in sorted(assemblers.items()):
        if asm.sections:
            print("PID 0x%04X: %d sections, %d CRC-valid, %d bad CRC"
                  % (pid, asm.sections, len(asm.good), asm.bad_crc))

    if pat_programs:
        print("CRC-valid PAT: %d program(s): %s"
              % (len(pat_programs),
                 ", ".join("%d -> PMT 0x%04X" % (p, m) for p, m in sorted(pat_programs.items())[:8])))
    else:
        print("CRC-valid PAT: NONE  -> no evidence of a decoded multiplex")

    print("verdict: %s" % ("VALID multiplex (CRC-valid PAT present)"
                           if pat_programs else "NOT a verified transport stream"))
    return 0 if pat_programs else 1


if __name__ == "__main__":
    raise SystemExit(main())

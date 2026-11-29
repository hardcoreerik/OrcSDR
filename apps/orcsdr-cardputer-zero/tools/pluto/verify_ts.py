"""Verify a recovered ATSC transport stream is genuinely decoded content.

Framing alone is not proof: a false lock produces correctly framed packets with wrong
payload. What distinguishes them is structure - a real ATSC multiplex has a PAT on
PID 0x0000, at least one PMT, and PSIP tables (MGT/TVCT) on 0x1FFB, with each PID's
continuity counter advancing monotonically.
"""
import sys

PATH = sys.argv[1] if len(sys.argv) > 1 else "/tmp/dz.ts"

data = open(PATH, "rb").read()
packets = len(data) // 188
if packets == 0:
    print("no packets")
    raise SystemExit(1)

sync = sum(1 for i in range(packets) if data[i * 188] == 0x47)
print("bytes %d  packets %d  sync %d (%.2f%%)"
      % (len(data), packets, sync, 100.0 * sync / packets))

pids = {}
cc_bad = 0
cc_last = {}
for i in range(packets):
    p = data[i * 188:(i + 1) * 188]
    if p[0] != 0x47:
        continue
    pid = ((p[1] & 0x1F) << 8) | p[2]
    pids[pid] = pids.get(pid, 0) + 1
    if p[3] & 0x10:                       # payload present
        cc = (p[3] >> 4) & 0x0F
        if pid in cc_last and (cc_last[pid] + 1) & 0x0F != cc:
            cc_bad += 1
        cc_last[pid] = cc

print("distinct PIDs %d" % len(pids))
for pid, count in sorted(pids.items(), key=lambda kv: -kv[1])[:6]:
    print("  PID 0x%04X  %6d packets" % (pid, count))
print("continuity-counter breaks: %d" % cc_bad)

# A PAT exists if PID 0 carries a table_id 0x00 section.
pat = False
for i in range(packets):
    p = data[i * 188:(i + 1) * 188]
    if p[0] != 0x47:
        continue
    pid = ((p[1] & 0x1F) << 8) | p[2]
    if pid == 0 and (p[3] & 0x10):
        offset = 4 + (p[4] + 1 if (p[3] & 0x20) else 0)
        if offset < 188 and p[offset] == 0x00:
            pat = True
            break
print("PAT present (table_id 0x00 on PID 0): %s" % ("yes" if pat else "no"))
print("PSIP PID 0x1FFB present: %s" % ("yes" if 0x1FFB in pids else "no"))

#!/usr/bin/env python3
"""Build the per-state public safety image for the Tab5 `fccdb` flash partition.

The input is the website database builder's published data (theorc-site `public/db/us`), so the
Tab5 and theorc.dev/sdr/database name the same licensees. Public safety radio services only, one
zlib block per state, so the firmware unpacks just the state it is in. Call signs are not stored
(they would add 0.55 MiB). The built-in list is unchanged and still ships inside the app.
Format: see apps/orcsdr-tab5/core/fcc_state_db.hpp.

Get the input from the site repository without touching its checkout:

    git -C <theorc-site> archive -o db.tar origin/main public/db/us
    tar -xf db.tar -C <empty folder>
    python tools/fcc_database/build_state_db.py --site-db <empty folder>/public/db/us
"""
import argparse
import gzip
import json
import re
import struct
import sys
import zlib
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_firmware_db as fw  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
OUT_DEFAULT = REPO / "apps" / "orcsdr-tab5" / "data" / "fcc_states.bin"
EMBEDDED = REPO / "apps" / "orcsdr-tab5" / "main" / "orcsdr_us_fcc.ordb.z"
PARTITION_BYTES = 0x180000
MAX_HZ = 1_766_000_000
STEP_HZ = 1250
# Radio service codes for state and local public safety (police, fire, EMS, 700/800 MHz public safety).
PUBLIC_SAFETY = frozenset("PW YW GE YE GF YF GP YP SG SY SL SP QM".split())


# A public safety licence is sometimes filed with a contact ("... c/o NAME") or by one person.
CARE_OF_RE = re.compile(r"[\s,;:(-]*(?:\bC\s*/\s*O\b|\bATTN\b|\bATTENTION\b).*$", re.I)
PERSON_SUFFIX = frozenset("DVM DDS DMD ESQ PHD MD JR SR".split())
GIVEN_NAMES = frozenset("""AARON ADAM ALAN ALICE AMANDA AMY ANDREA ANDREW ANGELA ANN ANNA ANTHONY ARTHUR ASHLEY
BARBARA BENJAMIN BETTY BILL BILLY BOB BRANDON BRENDA BRIAN BRUCE BRYAN CARL CAROL CAROLYN CATHERINE CHARLES
CHERYL CHRIS CHRISTINE CHRISTOPHER CINDY CRAIG CYNTHIA DALE DANIEL DAVE DAVID DEBORAH DEBRA DENISE DENNIS DIANE
DONALD DONNA DOROTHY DOUG DOUGLAS DUSTIN DYLAN EDWARD ELIZABETH EMILY ERIC EUGENE EVELYN FRANK GARY GEORGE
GERALD GLENN GORDON GREG GREGORY HAROLD HEATHER HELEN HENRY JACK JACOB JAMES JANE JANET JANICE JASON JEAN JEFF
JEFFREY JENNIFER JENNY JEREMY JERRY JESSE JESSICA JIM JOAN JOE JOHN JONATHAN JOSE JOSEPH JOSHUA JOYCE JUAN
JUDITH JUDY JULIA JULIE JUSTIN KAREN KATHERINE KATHLEEN KATHRYN KAYLA KEITH KELLY KENNETH KEVIN KIMBERLY KYLE
LARRY LAURA LAUREN LAWRENCE LINDA LISA LOIS LORI LOUIS LUCAS LUIS MARGARET MARIA MARIE MARILYN MARK MARTHA
MARTIN MARY MATTHEW MEGAN MELISSA MICHAEL MICHELLE MIGUEL MIKE NANCY NATHAN NICHOLAS NICOLE PAMELA PATRICIA
PATRICK PAUL PETER PHILIP RACHEL RALPH RANDY RAYMOND REBECCA RICHARD RICK ROBERT ROBIN RODNEY ROGER RONALD ROY
RUSSELL RUTH RYAN SAMANTHA SAMUEL SANDRA SARA SARAH SCOTT SEAN SHARON SHIRLEY SHAWN STEPHANIE STEPHEN STEVE
STEVEN SUSAN TERESA TERRY THERESA THOMAS TIFFANY TIM TIMOTHY TODD TOM TRAVIS TYLER VICTORIA VINCENT VIRGINIA
WALTER WAYNE WENDY WILLIAM WILLIE ZACHARY""".split())
# Words that make a name an agency even when it starts like a person's ("JOHN KELLY RESERVOIR DISTRICT").
AGENCY_WORDS = fw.INSTITUTION_WORDS | frozenset(
    "VFD VFC FD FPD RFPD RFD PD ISD CISD USD CSD TWP BORO PSA EMA ECC HEALTHCARE HOSPITALS PARAMEDICS "
    "DISTRIC SCHOO RESORT RESERVATION AUTHORITY".split())


def public_name(name: str) -> str:
    """The licensee name with any contact line removed; "" when what is left looks like one person."""
    name = CARE_OF_RE.sub("", name).strip(" ,;:-")
    words = re.findall(r"[A-Z0-9]+", name.upper())
    if not words or set(words) & AGENCY_WORDS:
        return name
    if len(words) > 1 and (words[-1] in PERSON_SUFFIX or (words[0] in GIVEN_NAMES and len(words) <= 4)):
        return ""
    return name


def state_codes(embedded: Path):
    """{"OR": 41, ...} from the embedded list's own state table."""
    raw = zlib.decompress(embedded.read_bytes())
    _m, _v, _f, states, _c, _r, _s, _d, services = struct.unpack_from("<4sHHHHIIII", raw, 0)
    offset = 32 + 8 * services
    return {raw[offset + 8 * i + 1: offset + 8 * i + 3].decode(): raw[offset + 8 * i] for i in range(states)}


def varint(value):
    out = bytearray()
    while value > 0x7F:
        out.append((value & 0x7F) | 0x80)
        value >>= 7
    out.append(value)
    return out


def pack_state(records):
    """records: {(freq, county, NAME, service): name} -> raw block."""
    groups = defaultdict(list)
    for (hz, cfips, upper, svc), name in records.items():
        groups[(upper, svc)].append((hz, cfips % 1000, name))
    offsets, pool, body = {}, bytearray(), bytearray()
    for (upper, svc), rows in sorted(groups.items()):
        rows.sort()
        if upper not in offsets:
            offsets[upper] = len(pool)
            pool += rows[0][2].encode("ascii", "replace") + b"\x00"
        body += varint(offsets[upper]) + svc.encode("ascii", "replace")[:2].ljust(2, b"\x00") + varint(len(rows))
        previous = 0
        for hz, county, _name in rows:
            units, rest = divmod(hz, STEP_HZ)
            body += varint((units - previous) * 2 + (1 if rest else 0))
            if rest:
                body += varint(rest)
            body += varint(county)
            previous = units
    return struct.pack("<II", len(pool), len(groups)) + pool + body


def build_image(states, source_date):
    """states: {state_fips: records} -> partition image bytes."""
    blocks = []
    for sfips in sorted(states):
        raw = pack_state(states[sfips])
        blocks.append((sfips, zlib.compress(raw, 9), len(raw), zlib.crc32(raw) & 0xFFFFFFFF))
    offset = 16 + 20 * len(blocks)
    index, body = bytearray(), bytearray()
    for sfips, z, raw_len, crc in blocks:
        index += struct.pack("<B3xIIII", sfips, offset + len(body), len(z), raw_len, crc)
        body += z
    return struct.pack("<4sHHII", b"OFDB", 2, len(blocks), source_date, 0) + index + body


def add_record(states, sfips, cfips, hz, svc, name):
    if not fw.is_safe_string(name):
        return False
    states[sfips].setdefault((hz, cfips, name.upper(), svc), name)
    return True


def load_json(path: Path):
    opener = gzip.open if path.suffix == ".gz" else open
    with opener(path, "rt", encoding="utf-8") as handle:
        return json.load(handle)


def read_site_db(site_db: Path, codes):
    """Point licences from the website shards. Block (frequency range) licences are not included."""
    licences = {}
    for path in sorted((site_db / "cs").glob("*.json.gz")):
        shard = load_json(path)
        for i, call in enumerate(shard["cs"]):
            licences[call] = (shard["svc"][shard["s"][i]], shard["ent"][shard["e"][i]])
    states, dropped = defaultdict(dict), 0
    for path in sorted((site_db / "shards").glob("point_*.json.gz")):
        shard = load_json(path)
        for i, hz in enumerate(shard["f"]):
            sfips = codes.get(shard["st"][shard["t"][i]], 0)
            if not sfips or hz > MAX_HZ:
                continue
            county = shard["fips"][shard["k"][i]]
            cfips = int(county) if county.isdigit() and int(county) // 1000 == sfips else 0
            call = shard["cs"][shard["c"][i]]
            svc, name = licences.get(call, ("", ""))
            if svc not in PUBLIC_SAFETY:
                continue
            # Filter the whole name before cutting it, so a cut cannot hide a contact line.
            full = fw.clean_ascii(name, 200)
            kept = public_name(full)[:40].strip(" ,;:-")
            if full and (not kept or not add_record(states, sfips, cfips, hz, svc, kept)):
                dropped += 1
    return states, dropped


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--site-db", type=Path, required=True, help="theorc-site public/db/us folder")
    ap.add_argument("--out", type=Path, default=OUT_DEFAULT)
    args = ap.parse_args()
    generated = load_json(args.site_db / "metadata.json").get("generated_utc", "")
    source_date = int(generated[:10].replace("-", "") or 0)
    states, dropped = read_site_db(args.site_db, state_codes(EMBEDDED))
    image = build_image(states, source_date)
    total = sum(len(r) for r in states.values())
    if total == 0:
        raise SystemExit("no records read; wrong --site-db folder?")
    if len(image) > PARTITION_BYTES:
        raise SystemExit(f"image {len(image)} bytes does not fit the {PARTITION_BYTES} byte partition")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(image)
    print(f"FCCDB_OK states={len(states)} records={total} dropped_by_name_filter={dropped} date={source_date} "
          f"bytes={len(image)} ({len(image) / 2**20:.2f} MiB, {len(image) * 100 // PARTITION_BYTES}% of partition) "
          f"out={args.out}")


if __name__ == "__main__":
    main()

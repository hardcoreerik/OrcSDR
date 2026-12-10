#!/usr/bin/env python3
"""Build compact, privacy-stripped built-in US FCC database (orcsdr_us_fcc.ordb.z)
for embedding in OrcSDR Tab5 firmware.

Outputs:
  apps/orcsdr-tab5/main/orcsdr_us_fcc.ordb.z  (zlib-compressed ORDB v1 binary, <= 850 KB)
  --sd-pack: us_fcc.orpk for /orcsdr/db/ on the SD card (block format, read a block at a time;
             see sd_pack_format.py). The old whole-file us_fcc.ordb.z SD pack is no longer loaded.

Privacy hard rule:
  Zero personal names (including business-filed "LAST, FIRST M"), zero street addresses,
  zero phone numbers, zero emails, zero FRNs, zero exact site coordinates.
"""
import argparse
import csv
import io
import math
import os
import re
import struct
import sys
import zipfile
import zlib
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from sd_pack_format import ordb_v1_to_orpk  # noqa: E402

RAW_DEFAULT = Path(r"F:\Ai\OrcSDR-data\fcc-database\raw")
OUT_DEFAULT = Path(__file__).resolve().parents[2] / "apps" / "orcsdr-tab5" / "main" / "orcsdr_us_fcc.ordb.z"

MAX_Z_BYTES = 185 * 1024
MAX_RAW_BYTES = 3_200 * 1024

# Categories
# CAT_P25_TRUNKED is reserved for user SD systems that are really P25 (firmware sets it at load time).
# FCC license records never claim a protocol: they use CAT_PUBLIC_SAFETY / MOD_UNSPEC.
CAT_P25_TRUNKED = 0
CAT_PUBLIC_SAFETY = 1
CAT_POCSAG = 2
CAT_FM_BROADCAST = 3
CAT_AM_BROADCAST = 4
CAT_AIRBAND = 5
CAT_WEATHER = 6
CAT_LMR = 7

# Modulation / band tags
MOD_NFM = 0
MOD_P25 = 1  # SD user systems only; never written for FCC records
MOD_WFM = 2
MOD_AM = 3
MOD_POCSAG = 4
MOD_UNSPEC = 5  # FCC public-safety licences: modulation not known from the licence

PUBLIC_SAFETY_CODES = frozenset({
    "PW", "YW", "GE", "YE", "GF", "YF", "GP", "YP", "SG", "SY", "SL", "SP", "QM",
})
TRUNKED_PS_CODES = frozenset({"YW", "YE", "YF", "YP", "SY"})

SD_PACK_MAX_BYTES = 16 * 1024 * 1024  # the .orpk file written for the card

# Privacy patterns
EMAIL_RE = re.compile(r"[A-Z0-9._%+-]+@[A-Z0-9.-]+\.[A-Z]{2,}", re.I)
PHONE_RE = re.compile(r"(?:\+?1[-.\s]?)?\(?\d{3}\)?[-.\s]\d{3}[-.\s]\d{4}\b")
FRN_RE = re.compile(r"\b00\d{8}\b")
STREET_RE = re.compile(
    r"\b\d{1,5}\s+[A-Z0-9.\s]{2,25}\b(?:ST|STREET|AVE|AVENUE|RD|ROAD|BLVD|DR|DRIVE|LN|LANE|CT|WAY|HWY|PKWY)\b",
    re.I,
)
POBOX_RE = re.compile(r"\bP\.?\s*O\.?\s*BOX\b", re.I)
# Reject DBA / D/B/A and personal names; require institutional keywords
DBA_RE = re.compile(r"\b(?:D\.?\s*/?\s*B\.?\s*/?\s*A\.?|DOING\s+BUSINESS\s+AS)\b", re.I)
# Reject "LAST, FIRST" or "LAST, FIRST M" personal names unless institutional keywords appear
LAST_FIRST_RE = re.compile(r"^[A-Z][A-Z'\-]{1,20},\s+[A-Z][A-Z'\-]{1,20}(?:\s+[A-Z]\.?)?$")
CITY_STATE_RE = re.compile(r"^.+,\s+(?:[A-Z]{2})$")
MUNICIPAL_LAST_FIRST_WORDS = frozenset({
    "CITY", "COUNTY", "STATE", "TOWN", "VILLAGE", "BOROUGH", "TOWNSHIP", "PARISH", "ODOT", "COMMUNICATIONS",
})
INSTITUTION_WORDS = frozenset({
    "CITY", "COUNTY", "STATE", "TOWN", "VILLAGE", "BOROUGH", "TOWNSHIP", "PARISH",
    "UNIVERSITY", "COLLEGE", "SCHOOL", "SCHOOLS", "DISTRICT", "HOSPITAL", "MEDICAL", "CLINIC", "HEALTH",
    "FIRE", "POLICE", "SHERIFF", "DEPARTMENT", "DEPT", "AUTHORITY", "COMMISSION",
    "CORP", "CORPORATION", "INC", "LLC", "LLP", "LTD", "CO", "COMPANY", "ASSOCIATES",
    "BROADCASTING", "RADIO", "COMMUNICATIONS", "COMM", "TELECOM", "WIRELESS", "SYSTEMS", "NETWORK",
    "TRANSIT", "WATER", "POWER", "ELECTRIC", "UTILITY", "UTILITIES", "ENERGY", "RAILROAD", "RAILWAY",
    "AIRPORT", "PORT", "CHURCH", "MINISTRIES", "FOUNDATION", "INSTITUTE",
    "COMMONWEALTH", "UNITED", "GOVERNMENT", "AGENCY", "BOARD", "BUREAU",
    "SERVICES", "SERVICE", "SOLUTIONS", "TECHNOLOGIES", "ENTERPRISES", "GROUP", "HOLDINGS",
    "EMERGENCY", "AMBULANCE", "RESCUE", "EMS", "DISPATCH", "PUBLIC", "SAFETY",
    "MUNICIPAL", "REGIONAL", "METRO", "METROPOLITAN", "TRIBE", "TRIBAL", "NATION",
    "PARK", "PARKS", "FOREST", "HIGHWAY", "TRANSPORTATION", "DOT", "ODOT", "PATROL",
    "CORRECTIONS", "FEDERAL", "NATIONAL", "CIVIC", "CENTER", "ASSOCIATION", "COUNCIL",
    "SOCIETY", "ACADEMY", "TRUST", "PARTNERS", "INDUSTRIES", "AVIATION", "AIRLINES",
    "MARINE", "SECURITY", "PAGING", "CELLULAR", "SPECTRUM", "TOWER", "MEDIA",
    "REFINING", "PIPELINE", "MINING", "TIMBER", "LOGGING", "AGRICULTURAL", "FARM",
    "CLUB", "LEAGUE", "MUSEUM", "LIBRARY", "THEATER", "ARENA", "STADIUM",
    "SPOK", "MESSAGING",
})
CORPORATE_SUFFIXES = frozenset({"CORP", "CORPORATION", "INC", "LLC", "LLP", "LTD", "CO", "COMPANY"})
MHZ_RE = re.compile(r"^0*([0-9]+)(?:\.([0-9]+))?$")


def is_safe_public_entity(entity_type: str, applicant_type: str, entity_name: str,
                          first_name: str = "", last_name: str = "") -> bool:
    """Strict privacy gate: drop DBA and individuals; require institutional keywords.

    Known limit: this is an allowlist of words, not a name classifier. A personal name that
    happens to contain an institution word (e.g. "JOHN CHURCH") passes. Corporate suffixes
    (LLC, INC, CO...) alone do not qualify. Review new builds with the string-table audit.
    """
    if entity_type.strip().upper() != "L":
        return False
    app = applicant_type.strip().upper()
    if app in ("I", "T", ""):
        return False
    if first_name.strip() or last_name.strip():
        return False
    name = " ".join(entity_name.split()).strip()
    if not name or len(name) < 2:
        return False
    upper = name.upper()
    if DBA_RE.search(upper):
        return False
    if EMAIL_RE.search(name) or PHONE_RE.search(name) or FRN_RE.search(name):
        return False
    if STREET_RE.search(name) or POBOX_RE.search(name):
        return False
    tokens = set(re.findall(r"[A-Z]+", upper))
    if LAST_FIRST_RE.match(upper) and not (tokens & MUNICIPAL_LAST_FIRST_WORDS):
        return False
    # A corporate suffix alone ("JANE DOE LLC") is not evidence of an institution.
    if not (tokens & (INSTITUTION_WORDS - CORPORATE_SUFFIXES)):
        return False
    return True


def is_safe_string(s: str) -> bool:
    if not s:
        return True
    if DBA_RE.search(s) or EMAIL_RE.search(s) or PHONE_RE.search(s) or FRN_RE.search(s) or POBOX_RE.search(s):
        return False
    if CITY_STATE_RE.match(s):
        return True
    upper = s.upper()
    if LAST_FIRST_RE.match(upper):
        tokens = set(re.findall(r"[A-Z]+", upper))
        if not (tokens & MUNICIPAL_LAST_FIRST_WORDS):
            return False
    return True


def parse_mhz_to_hz(s: str):
    s = s.strip()
    m = MHZ_RE.match(s)
    if not m:
        return None
    whole = int(m.group(1))
    frac = m.group(2) or ""
    if len(frac) > 6 and any(c != "0" for c in frac[6:]):
        return None
    hz = whole * 1_000_000 + int(frac[:6].ljust(6, "0"))
    return hz if 100_000 <= hz <= 2_500_000_000 else None


def normalize_county_name(name: str) -> str:
    s = name.upper().strip()
    s = re.sub(r"\s+", " ", s)
    s = s.replace("ST.", "SAINT ").replace("STE.", "SAINTE ")
    s = re.sub(r"\s+", " ", s).strip()
    for suffix in (
        " COUNTY", " PARISH", " BOROUGH", " CENSUS AREA", " MUNICIPALITY",
        " CITY AND BOROUGH", " MUNICIPIO",
    ):
        if s.endswith(suffix):
            s = s[:-len(suffix)].strip()
    s = re.sub(r"[^A-Z0-9 ]+", "", s)
    return re.sub(r"\s+", " ", s).strip()


def read_dbf(dbf_bytes: bytes):
    nrec, hdr_len, rec_len = struct.unpack("<IHH", dbf_bytes[4:12])
    fields = []
    pos = 32
    while pos < hdr_len - 1 and dbf_bytes[pos] != 0x0D:
        name = dbf_bytes[pos:pos + 11].split(b"\x00", 1)[0].decode("ascii", "replace")
        flen = dbf_bytes[pos + 16]
        fields.append((name, flen))
        pos += 32
    rows = []
    for i in range(nrec):
        rec = dbf_bytes[hdr_len + i * rec_len:hdr_len + (i + 1) * rec_len]
        if not rec or rec[0:1] == b"*":
            continue
        off = 1
        d = {}
        for fn, fl in fields:
            raw = rec[off:off + fl].split(b"\x00", 1)[0]
            try:
                val = raw.decode("utf-8").strip()
            except UnicodeDecodeError:
                val = raw.decode("latin-1", "replace").strip()
            d[fn] = val
            off += fl
        rows.append(d)
    return rows


def read_shp_bboxes(shp_bytes: bytes):
    """Return list of (min_x, min_y, max_x, max_y) bounding-box centers from ESRI Polygon records."""
    centers = []
    pos = 100
    total = len(shp_bytes)
    while pos + 8 <= total:
        _rec_num, content_words = struct.unpack(">II", shp_bytes[pos:pos + 8])
        pos += 8
        content_len = content_words * 2
        rec = shp_bytes[pos:pos + content_len]
        pos += content_len
        if len(rec) < 36:
            centers.append((0.0, 0.0))
            continue
        stype = struct.unpack("<i", rec[0:4])[0]
        if stype == 0:
            centers.append((0.0, 0.0))
            continue
        xmin, ymin, xmax, ymax = struct.unpack("<4d", rec[4:36])
        centers.append((0.5 * (xmin + xmax), 0.5 * (ymin + ymax)))
    return centers


def load_geo_tables(raw_root: Path):
    """Load states (56), counties (3234) with centroids, and lookup maps."""
    state_zip = next((raw_root / "geo").glob("geo-us-cb2020-state-5m-*/*.zip"))
    county_zip = next((raw_root / "geo").glob("geo-us-cb2020-county-5m-*/*.zip"))

    states = []
    abbr_to_sfips = {}
    with zipfile.ZipFile(state_zip) as zf:
        dbf = next(n for n in zf.namelist() if n.lower().endswith(".dbf"))
        for row in read_dbf(zf.read(dbf)):
            sfips = int(row["STATEFP"])
            abbr = row["STUSPS"].strip().upper()
            name = row["NAME"].strip()
            states.append((sfips, abbr, name))
            abbr_to_sfips[abbr] = sfips
    states.sort(key=lambda x: x[0])

    counties = []
    name_to_cfips = {}
    city_to_cfips = {}
    with zipfile.ZipFile(county_zip) as zf:
        dbf = next(n for n in zf.namelist() if n.lower().endswith(".dbf"))
        shp = next(n for n in zf.namelist() if n.lower().endswith(".shp"))
        drows = read_dbf(zf.read(dbf))
        centers = read_shp_bboxes(zf.read(shp))
        for row, (lon, lat) in zip(drows, centers):
            sfips = int(row["STATEFP"])
            cfips = int(row["GEOID"])
            abbr = row.get("STUSPS", "").strip().upper()
            cname = row["NAME"].strip()
            lat_e4 = int(round(lat * 10000.0))
            lon_e4 = int(round(lon * 10000.0))
            counties.append((cfips, lat_e4, lon_e4, cname))
            norm = normalize_county_name(cname)
            if abbr:
                name_to_cfips[(abbr, norm)] = cfips
                city_to_cfips[(abbr, norm)] = cfips

    # Also load national_county2020.txt for exact alias matching (cities, parishes, etc.)
    fips_txt = next((raw_root / "docs").glob("doc-census-county-fips-2020-*/payload.txt"))
    with fips_txt.open("r", encoding="utf-8") as f:
        for row in csv.DictReader(f, delimiter="|"):
            st = row["STATE"].strip().upper()
            cfips = int(row["STATEFP"].strip()) * 1000 + int(row["COUNTYFP"].strip())
            norm = normalize_county_name(row["COUNTYNAME"].strip())
            name_to_cfips.setdefault((st, norm), cfips)

    counties.sort(key=lambda x: x[0])
    return states, counties, abbr_to_sfips, name_to_cfips


def clean_ascii(s: str, maxlen: int) -> str:
    s = " ".join(s.split()).strip()
    out = "".join(ch if 0x20 <= ord(ch) <= 0x7E else " " for ch in s)
    out = " ".join(out.split()).strip()
    return out[:maxlen]


def parse_uls_zip(
    zip_path: Path,
    allowed_services,
    abbr_to_sfips,
    name_to_cfips,
    freq_filter=None,
    require_digital_paging=False,
):
    """Extract [(freq_hz, cfips, sfips, svc, cs, ent), ...] from a ULS license ZIP."""
    with zipfile.ZipFile(zip_path) as zf:
        names = set(zf.namelist())
        if not {"HD.dat", "EN.dat", "LO.dat", "FR.dat"}.issubset(names):
            return []
        active_svc = {}
        with zf.open("HD.dat") as f:
            for raw in io.TextIOWrapper(f, encoding="latin-1", errors="replace"):
                p = raw.rstrip("\r\n").split("|")
                if len(p) > 6 and p[5].strip() == "A":
                    svc = p[6].strip().upper()
                    if allowed_services is None or svc in allowed_services:
                        active_svc[p[1].strip()] = svc

        entities = {}
        with zf.open("EN.dat") as f:
            for raw in io.TextIOWrapper(f, encoding="latin-1", errors="replace"):
                p = raw.rstrip("\r\n").split("|")
                if len(p) <= 23:
                    continue
                usi = p[1].strip()
                if usi not in active_svc:
                    continue
                ent_type = p[5].strip()
                ent_name = clean_ascii(p[7], 40)
                first_n = p[8].strip()
                last_n = p[10].strip()
                app_type = p[23].strip()
                if is_safe_public_entity(ent_type, app_type, ent_name, first_n, last_n):
                    entities[usi] = ent_name

        locs = {}
        with zf.open("LO.dat") as f:
            for raw in io.TextIOWrapper(f, encoding="latin-1", errors="replace"):
                p = raw.rstrip("\r\n").split("|")
                if len(p) <= 14:
                    continue
                usi = p[1].strip()
                if usi not in entities:
                    continue
                loc_num = p[8].strip()
                cnty = p[13].strip()
                st = p[14].strip().upper()
                if st not in abbr_to_sfips:
                    continue
                sfips = abbr_to_sfips[st]
                cfips = name_to_cfips.get((st, normalize_county_name(cnty)), 0) if cnty else 0
                locs[(usi, loc_num)] = (sfips, cfips)

        em_seen = set()
        em_has_data = set()
        em_seen_usi = set()
        em_has_data_usi = set()
        if require_digital_paging and "EM.dat" in names:
            with zf.open("EM.dat") as f:
                for raw in io.TextIOWrapper(f, encoding="latin-1", errors="replace"):
                    p = raw.rstrip("\r\n").split("|")
                    if len(p) <= 9:
                        continue
                    usi = p[1].strip()
                    if usi not in entities:
                        continue
                    hz = parse_mhz_to_hz(p[7])
                    if hz is None:
                        continue
                    loc_num = p[5].strip()
                    em = p[9].strip().upper()
                    if not em:
                        continue
                    em_seen.add((usi, loc_num, hz))
                    em_seen_usi.add((usi, hz))
                    if em.endswith("D"):
                        em_has_data.add((usi, loc_num, hz))
                        em_has_data_usi.add((usi, hz))

        rows = []
        with zf.open("FR.dat") as f:
            for raw in io.TextIOWrapper(f, encoding="latin-1", errors="replace"):
                p = raw.rstrip("\r\n").split("|")
                if len(p) <= 10:
                    continue
                usi = p[1].strip()
                ent = entities.get(usi)
                if not ent:
                    continue
                cs = clean_ascii(p[4], 10).upper()
                if not cs:
                    continue
                svc = active_svc[usi]
                sclass = p[8].strip().upper()
                if sclass.startswith("FX"):
                    continue
                hz = parse_mhz_to_hz(p[10])
                if hz is None:
                    continue
                if freq_filter is not None and not freq_filter(hz):
                    continue
                loc_num = p[6].strip()
                if require_digital_paging:
                    if (usi, loc_num, hz) in em_seen:
                        if (usi, loc_num, hz) not in em_has_data:
                            continue
                    elif (usi, hz) in em_seen_usi:
                        if (usi, hz) not in em_has_data_usi:
                            continue
                    elif hz < 900_000_000 and svc == "CD":
                        # Part 22 CD <900 MHz without explicit F1D/F2D EM data is commonly FM/DMR voice.
                        continue
                sfips, cfips = locs.get((usi, loc_num), (0, 0))
                if sfips == 0:
                    continue
                rows.append((hz, cfips, sfips, svc, cs, ent))
        return rows


def dms_to_deg(deg_s: str, min_s: str, sec_s: str, dir_s: str):
    try:
        d = float(deg_s)
        m = float(min_s or 0.0)
        s = float(sec_s or 0.0)
    except ValueError:
        return None
    val = abs(d) + m / 60.0 + s / 3600.0
    if dir_s.strip().upper() in ("S", "W"):
        val = -val
    return val


def nearest_county_in_state(lat: float, lon: float, state_county_list, fallback_cfips: int) -> int:
    if not state_county_list:
        return fallback_cfips
    cos_lat = math.cos(math.radians(lat))
    best_cfips = fallback_cfips
    best_d2 = 1e18
    for cfips, lat_e4, lon_e4 in state_county_list:
        dlat = lat - (lat_e4 / 10000.0)
        dlon = (lon - (lon_e4 / 10000.0)) * cos_lat
        d2 = dlat * dlat + dlon * dlon
        if d2 < best_d2:
            best_d2 = d2
            best_cfips = cfips
    return best_cfips


def parse_lms_broadcast(lms_zip: Path, abbr_to_sfips, state_primary_cfips, state_counties):
    """Extract active FM (87.9-107.9 MHz) and AM (530-1700 kHz) stations with county FIPS."""
    fm_rows = []
    am_rows = []
    with zipfile.ZipFile(lms_zip) as zf:
        fac_app = {}
        with zf.open("application_facility.dat") as f:
            for row in csv.DictReader(io.TextIOWrapper(f, encoding="utf-8", errors="replace"), delimiter="|"):
                if row.get("active_ind", "").strip() == "Y" and row.get("afac_facility_id", "").strip():
                    fac_app[row["afac_application_id"].strip()] = row["afac_facility_id"].strip()

        fac_ll = {}
        with zf.open("app_location.dat") as f:
            for row in csv.DictReader(io.TextIOWrapper(f, encoding="utf-8", errors="replace"), delimiter="|"):
                fid = fac_app.get(row.get("aloc_aapp_application_id", "").strip())
                if not fid or fid in fac_ll:
                    continue
                if row.get("aloc_lat_deg", "").strip() and row.get("aloc_long_deg", "").strip():
                    lat = dms_to_deg(row["aloc_lat_deg"], row.get("aloc_lat_mm", "0"),
                                     row.get("aloc_lat_ss", "0"), row.get("aloc_lat_dir", "N"))
                    lon = dms_to_deg(row["aloc_long_deg"], row.get("aloc_long_mm", "0"),
                                     row.get("aloc_long_ss", "0"), row.get("aloc_long_dir", "W"))
                    if lat is not None and lon is not None and -90.0 <= lat <= 90.0 and -180.0 <= lon <= 180.0:
                        fac_ll[fid] = (lat, lon)

        with zf.open("facility.dat") as f:
            reader = csv.reader(io.TextIOWrapper(f, encoding="utf-8", errors="replace"), delimiter="|")
            hdr = next(reader)
            col = {h.strip(): i for i, h in enumerate(hdr)}
            for p in reader:
                if len(p) <= col["service_code"]:
                    continue
                if p[col["active_ind"]].strip() != "Y":
                    continue
                if p[col["facility_status"]].strip() != "LICEN":
                    continue
                svc = p[col["service_code"]].strip().upper()
                if svc not in ("FM", "AM", "FL", "FX", "FB", "FT"):
                    continue
                st = p[col["community_served_state"]].strip().upper()
                sfips = abbr_to_sfips.get(st, 0)
                if sfips == 0:
                    continue
                cs = clean_ascii(p[col["callsign"]], 10).upper()
                if not cs:
                    continue
                city = clean_ascii(p[col["community_served_city"]], 28).title()
                if not city or not is_safe_string(city):
                    continue
                freq_s = p[col["frequency"]].strip()
                if not freq_s:
                    continue
                try:
                    fval = float(freq_s)
                except ValueError:
                    continue
                fid = p[col["facility_id"]].strip()
                cfips = state_primary_cfips.get(sfips, 0)
                if fid in fac_ll:
                    lat, lon = fac_ll[fid]
                    cfips = nearest_county_in_state(lat, lon, state_counties.get(sfips), cfips)
                if svc in ("FM", "FL", "FX", "FB", "FT"):
                    hz = int(round(fval * 1_000_000.0))
                    if 87_900_000 <= hz <= 107_900_000:
                        label = clean_ascii(f"{city}, {st}", 40)
                        fm_rows.append((hz, cfips, sfips, svc, cs, label))
                elif svc == "AM":
                    hz = int(round(fval * 1_000.0))
                    if 530_000 <= hz <= 1_700_000:
                        label = clean_ascii(f"{city}, {st}", 40)
                        am_rows.append((hz, cfips, sfips, "AM", cs, label))
    return fm_rows, am_rows


def build_ordb(states, counties, records, source_date_yyyymmdd: int) -> bytes:
    services = sorted({r[3] for r in records})
    svc_idx = {s: i for i, s in enumerate(services)}

    pool = bytearray()
    str_cache = {}

    def intern(s: str) -> int:
        off = str_cache.get(s)
        if off is not None:
            return off
        off = len(pool)
        pool.extend(s.encode("ascii", "replace") + b"\x00")
        str_cache[s] = off
        return off

    state_buf = bytearray()
    for sfips, abbr, name in states:
        noff = intern(clean_ascii(name, 32))
        state_buf.extend(struct.pack("<B2sBI", sfips, abbr.encode("ascii")[:2], 0, noff))

    county_buf = bytearray()
    for cfips, lat_e4, lon_e4, name in counties:
        noff = intern(clean_ascii(name, 32))
        county_buf.extend(struct.pack("<IiiI", cfips, lat_e4, lon_e4, noff))

    records_sorted = sorted(records, key=lambda r: (r[0], r[2], r[1], r[4]))
    rec_buf = bytearray()
    for hz, cfips, sfips, svc, cs, ent, cat, mod_tag in records_sorted:
        cs_off = intern(cs)
        ent_off = intern(ent)
        rec_buf.extend(struct.pack("<IIBBBBII", hz, cfips, sfips, svc_idx[svc], cat, mod_tag, cs_off, ent_off))

    svc_buf = bytearray()
    for s in services:
        svc_buf.extend(s.encode("ascii")[:8].ljust(8, b"\x00"))

    body = bytes(svc_buf) + bytes(state_buf) + bytes(county_buf) + bytes(rec_buf) + bytes(pool)
    crc = zlib.crc32(body) & 0xFFFFFFFF
    hdr = struct.pack(
        "<4sHHHHIIII",
        b"ORDB", 1, 0, len(states), len(counties), len(records_sorted),
        len(pool), source_date_yyyymmdd, len(services),
    )
    # Append payload_crc32 to make a 32-byte header (4+2+2+2+2+4+4+4+4 = 28 + 4 = 32)
    full = hdr + struct.pack("<I", crc) + body

    # Post-build privacy audit on every interned string
    for s in str_cache:
        if not is_safe_string(s):
            raise RuntimeError(f"Privacy audit failed on string: {s!r}")

    return full


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--raw", type=Path, default=RAW_DEFAULT)
    ap.add_argument("--out", type=Path, default=OUT_DEFAULT)
    ap.add_argument("--max-bytes", type=int, default=None)
    ap.add_argument("--sd-pack", action="store_true", help="Build the full SD-card pack (/orcsdr/db/us_fcc.orpk, block format) of up to 195k records; needs --out")
    args = ap.parse_args()
    if args.sd_pack and (args.out == OUT_DEFAULT or args.out.suffix != ".orpk"):
        ap.error("--sd-pack needs an --out ending in .orpk, for example --out sd-pack/us_fcc.orpk")

    states, counties, abbr_to_sfips, name_to_cfips = load_geo_tables(args.raw)
    state_primary_cfips = {}
    state_counties = defaultdict(list)
    for cfips, lat_e4, lon_e4, _name in counties:
        sf = cfips // 1000
        state_primary_cfips.setdefault(sf, cfips)
        state_counties[sf].append((cfips, lat_e4, lon_e4))

    # 1. FM & AM Broadcast (LMS)
    lms_zip = next((args.raw / "us" / "lms").glob("*/archive.zip"))
    fm_raw, am_raw = parse_lms_broadcast(lms_zip, abbr_to_sfips, state_primary_cfips, state_counties)

    # Deduplicate FM & AM by (freq_hz, callsign, county_fips)
    fm_dedup = {}
    for hz, cfips, sfips, svc, cs, ent in fm_raw:
        fm_dedup[(hz, cs, cfips)] = (hz, cfips, sfips, svc, cs, ent, CAT_FM_BROADCAST, MOD_WFM)
    am_dedup = {}
    for hz, cfips, sfips, svc, cs, ent in am_raw:
        am_dedup[(hz, cs, cfips)] = (hz, cfips, sfips, svc, cs, ent, CAT_AM_BROADCAST, MOD_AM)

    # 2. POCSAG Paging (uls-l-paging + Part 90.20/90.35 paging in LMpriv/LMcomm)
    pag_zip = next((args.raw / "us" / "uls-complete").glob("uls-l-paging-*/payload.zip"), None)
    if pag_zip is None:
        pag_zip = args.raw / "us" / "l_paging.zip"
    pag_raw = parse_uls_zip(
        pag_zip, {"CD", "CP", "CZ", "GC", "GS", "IK", "PW"}, abbr_to_sfips, name_to_cfips,
        require_digital_paging=True
    )
    pag_dedup = {}
    for hz, cfips, sfips, svc, cs, ent in pag_raw:
        if (152_000_000 <= hz <= 159_000_000) or (454_000_000 <= hz <= 455_000_000) or (929_000_000 <= hz <= 932_000_000):
            pag_dedup.setdefault((hz, cfips or sfips * 1000), (hz, cfips, sfips, svc, cs, ent, CAT_POCSAG, MOD_POCSAG))

    # 3. Public Safety (uls-l-LMpriv + uls-l-LMcomm)
    lm_priv = next((args.raw / "us" / "uls-complete").glob("uls-l-LMpriv-*/payload.zip"), None) or (args.raw / "us" / "l_LMpriv.zip")
    lm_comm = next((args.raw / "us" / "uls-complete").glob("uls-l-LMcomm-*/payload.zip"), None) or (args.raw / "us" / "l_LMcomm.zip")

    PART90_PAGING_HZ = frozenset({
        152_007_500, 157_450_000, 163_250_000,
        462_750_000, 462_775_000, 462_800_000, 462_825_000,
        462_850_000, 462_875_000, 462_900_000, 462_925_000,
    })
    for z in (lm_priv, lm_comm):
        p90_rows = parse_uls_zip(
            z,
            None,
            abbr_to_sfips,
            name_to_cfips,
            freq_filter=lambda hz: (hz in PART90_PAGING_HZ) or (929_000_000 <= hz <= 930_000_000),
            require_digital_paging=True,
        )
        for hz, cfips, sfips, svc, cs, ent in p90_rows:
            pag_dedup.setdefault((hz, cfips or sfips * 1000), (hz, cfips, sfips, svc, cs, ent, CAT_POCSAG, MOD_POCSAG))

    ps_rows = []
    for z in (lm_priv, lm_comm):
        ps_rows.extend(parse_uls_zip(z, PUBLIC_SAFETY_CODES, abbr_to_sfips, name_to_cfips))

    # Prioritize trunked (Y*) & 700/800 MHz control/dispatch per county, capping per county so total <= 850 KB
    ps_dedup = {}
    for hz, cfips, sfips, svc, cs, ent in ps_rows:
        key = (hz, cfips or sfips * 1000)
        if key in pag_dedup:
            continue
        cat = CAT_PUBLIC_SAFETY
        mod = MOD_UNSPEC
        prev = ps_dedup.get(key)
        if prev is None or (svc in TRUNKED_PS_CODES and prev[3] not in TRUNKED_PS_CODES):
            ps_dedup[key] = (hz, cfips, sfips, svc, cs, ent, cat, mod)

    # 5. NOAA Weather Radio (standard 7 national channels)
    wx_records = [
        (hz, 0, 0, "WX", f"WX{idx}", "NOAA WEATHER RADIO", CAT_WEATHER, MOD_NFM)
        for idx, hz in enumerate(
            (162_400_000, 162_425_000, 162_450_000, 162_475_000, 162_500_000, 162_525_000, 162_550_000),
            start=1,
        )
    ]

    def spread(clist, k):
        """k items evenly spaced through a frequency-sorted list (not just the lowest)."""
        if k >= len(clist):
            return list(clist)
        if k == 1:
            return [clist[len(clist) // 2]]
        return [clist[round(i * (len(clist) - 1) / (k - 1))] for i in range(k)]

    def cap_by_county(records_iter, limit, sort_key, spread_pick=False):
        if limit is None:
            return list(records_iter)
        grouped = defaultdict(list)
        for rec in records_iter:
            grouped[(rec[2], rec[1])].append(rec)
        selected = []
        for _ck, clist in grouped.items():
            clist.sort(key=sort_key)
            if spread_pick:
                # Primary-county stations first, spread across the band; then others.
                prim = [r for r in clist if r[3] in ("FM", "AM")]
                rest = [r for r in clist if r[3] not in ("FM", "AM")]
                picked = spread(prim, limit)
                if len(picked) < limit:
                    picked += spread(rest, limit - len(picked))
                selected.extend(picked)
            else:
                selected.extend(clist[:limit])
        return selected

    fm_vals = list(fm_dedup.values())
    am_vals = list(am_dedup.values())
    pag_vals = list(pag_dedup.values())
    ps_vals = list(ps_dedup.values())

    ps_sort = lambda r: (0 if r[3] in TRUNKED_PS_CODES else 1, 0 if r[0] >= 700_000_000 else 1, r[0])
    bcast_sort = lambda r: (0 if r[3] in ("FM", "AM") else 1, r[0])
    freq_sort = lambda r: r[0]
    def pag_priority_sort(r):
        hz, _cf, _sf, svc = r[0], r[1], r[2], r[3]
        if (929_000_000 <= hz <= 932_000_000) or svc in ("CP", "CZ", "GC", "GS", "PW", "IK"):
            prio = 0
        elif svc == "IG":
            prio = 1
        else:
            prio = 2
        return (prio, hz)

    # --max-bytes, when given, also bounds the file written to the card.
    explicit_max = args.max_bytes is not None
    if not explicit_max:
        args.max_bytes = MAX_Z_BYTES
    orpk_cap = args.max_bytes if explicit_max else SD_PACK_MAX_BYTES
    if args.sd_pack:
        max_z = args.max_bytes if explicit_max else 3_800 * 1024
        max_raw = 7_800 * 1024
        max_rec = 195_000
        max_str = 3_800 * 1024
        fm_sel = list(fm_vals)
        am_sel = list(am_vals)
        pag_sel = list(pag_vals)
        ps_base = cap_by_county(ps_vals, 2, ps_sort)
        taken_ps = {id(r) for r in ps_base}
        grouped_ps = defaultdict(list)
        for rec in ps_vals:
            if id(rec) not in taken_ps:
                grouped_ps[(rec[2], rec[1])].append(rec)
        ps_cols = [sorted(v, key=ps_sort) for _k, v in sorted(grouped_ps.items())]
        ps_pool = []
        max_col = max((len(c) for c in ps_cols), default=0)
        for j in range(max_col):
            for c in ps_cols:
                if j < len(c):
                    ps_pool.append(c[j])
        base_fixed = fm_sel + am_sel + pag_sel + ps_base + wx_records
        max_extra = max(0, max_rec - len(base_fixed))

        def build_sd(n_extra):
            recs = base_fixed + ps_pool[:n_extra]
            raw = build_ordb(states, counties, recs, 20261122)
            return recs, raw, zlib.compress(raw, level=9)

        def fits_sd(recs, raw, z):
            str_len = struct.unpack_from("<I", raw, 16)[0]
            ok = len(recs) <= max_rec and len(raw) <= max_raw and str_len <= max_str and len(z) <= max_z
            # A budget given on the command line is for the file written, which is not compressed.
            return ok and (not explicit_max or len(ordb_v1_to_orpk(raw)) <= orpk_cap)

        lo, hi = 0, min(len(ps_pool), max_extra)
        best = build_sd(0)
        if not fits_sd(*best):
            raise SystemExit("SD pack base set exceeds caps (is --max-bytes too small?)")
        while lo < hi:
            mid = (lo + hi + 1) // 2
            trial = build_sd(mid)
            if fits_sd(*trial):
                lo, best = mid, trial
            else:
                hi = mid - 1
        all_records, raw_ordb, z_ordb = best
        ps_sel = ps_base + ps_pool[:lo]
        chosen_caps = f"sd-pack all(fm,am,pocsag,wx) + ps={len(ps_sel)}/{len(ps_vals)}"
        args.max_bytes = max_z
        raw_cap = max_raw
    else:
        raw_cap = MAX_RAW_BYTES
        # Flash budget is tight (MAX_Z_BYTES). Base set = 1 record per category per county.
        # Leftover budget is spent on extra records (up to 3 more per county per category, spread
        # across the band), largest counties first, interleaved across categories, by bisection.
        fm_sel = cap_by_county(fm_vals, 1, bcast_sort, spread_pick=True)
        am_sel = cap_by_county(am_vals, 1, bcast_sort, spread_pick=True)
        pag_sel = []
        ps_sel = cap_by_county(ps_vals, 1, ps_sort)

        # Rank 1-per-county paging candidates by county paging density so populated counties
        # enter the 185 KiB built-in flash DB first without blowing the base budget.
        pag_grouped = defaultdict(list)
        for rec in pag_vals:
            pag_grouped[(rec[2], rec[1])].append(rec)
        pag_rank1 = []
        for _ck, clist in sorted(pag_grouped.items(), key=lambda kv: (-len(kv[1]), kv[0])):
            clist_sorted = sorted(clist, key=pag_priority_sort)
            pag_rank1.append(clist_sorted[0])

        def extras(vals, base_sel, sort_key, n_each=3):
            taken = {id(r) for r in base_sel}
            grouped = defaultdict(list)
            for rec in vals:
                grouped[(rec[2], rec[1])].append(rec)
            per_rank = [[] for _ in range(n_each)]
            for _ck, clist in sorted(grouped.items(), key=lambda kv: (-len(kv[1]), kv[0])):
                rest = sorted((r for r in clist if id(r) not in taken), key=sort_key)
                for rank, rec in enumerate(spread(rest, min(n_each, len(rest)))):
                    per_rank[rank].append(rec)
            return [r for rank_list in per_rank for r in rank_list]

        ex = [
            extras(fm_vals, fm_sel, freq_sort),
            extras(ps_vals, ps_sel, ps_sort),
            extras(pag_vals, pag_rank1, pag_priority_sort),
            extras(am_vals, am_sel, freq_sort),
        ]
        pool, tags = list(pag_rank1), [2] * len(pag_rank1)
        for j in range(max(len(e) for e in ex)):
            for ci, e in enumerate(ex):
                if j < len(e):
                    pool.append(e[j])
                    tags.append(ci)

        def build(n_extra):
            recs = fm_sel + am_sel + pag_sel + ps_sel + wx_records + pool[:n_extra]
            raw = build_ordb(states, counties, recs, 20261122)
            return recs, raw, zlib.compress(raw, level=9)

        def fits(z, raw):
            return len(z) <= args.max_bytes and len(raw) <= raw_cap

        lo, hi = 0, len(pool)
        best = build(0)
        assert fits(best[2], best[1]), "base set does not fit the flash budget"
        while lo < hi:
            mid = (lo + hi + 1) // 2
            trial = build(mid)
            if fits(trial[2], trial[1]):
                lo, best = mid, trial
            else:
                hi = mid - 1
        all_records, raw_ordb, z_ordb = best
        n_extra = lo
        extra_counts = [tags[:n_extra].count(ci) for ci in range(4)]
        fm_sel = fm_sel + [r for r, t in zip(pool[:n_extra], tags) if t == 0]
        ps_sel = ps_sel + [r for r, t in zip(pool[:n_extra], tags) if t == 1]
        pag_sel = pag_sel + [r for r, t in zip(pool[:n_extra], tags) if t == 2]
        am_sel = am_sel + [r for r, t in zip(pool[:n_extra], tags) if t == 3]
        chosen_caps = f"base=1/county + {n_extra} extras (fm,ps,pocsag,am)={extra_counts}"

    assert len(z_ordb) <= args.max_bytes, f"Compressed ORDB too large: {len(z_ordb)} > {args.max_bytes}"
    assert len(raw_ordb) <= raw_cap, f"Raw ORDB too large: {len(raw_ordb)}"

    out_path, payload = args.out, z_ordb
    if args.sd_pack:
        # Same record selection (and caps) as the old whole-file pack, written in the block format
        # the firmware reads a block at a time. Record order and content are unchanged.
        payload = ordb_v1_to_orpk(raw_ordb)
        if len(payload) > orpk_cap:  # not an assert: python -O must not write an oversized file
            raise SystemExit(f"SD pack file too large: {len(payload)} > {orpk_cap} bytes")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(payload)
    if args.sd_pack:
        print(f"ORPK_OK out={out_path} bytes={len(payload)} (copy to /orcsdr/db/us_fcc.orpk on the SD card)")
    print(
        f"ORDB_OK out={out_path} raw={len(raw_ordb)} B ({len(raw_ordb)/1024:.1f} KiB) "
        f"zlib={len(z_ordb)} B ({len(z_ordb)/1024:.1f} KiB) caps={chosen_caps} "
        f"counts={{fm:{len(fm_sel)}, am:{len(am_sel)}, pocsag:{len(pag_sel)}, "
        f"ps:{len(ps_sel)}, wx:{len(wx_records)}, total:{len(all_records)}}}"
    )


if __name__ == "__main__":
    main()

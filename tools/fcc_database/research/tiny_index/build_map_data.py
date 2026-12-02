"""Build country-agnostic static pre-projected SVG map data (Phase 1: US + World).

Pure Python stdlib (no GDAL/shapely/pyshp). Reads ESRI Shapefiles (.shp + .dbf) from
immutable ZIPs, projects US states/territories & counties via Albers USA (with AK/HI/PR/VI/GU/AS/MP
insets), simplifies with Douglas-Peucker, aggregates counts from derived us-landmobile shards
and by_area/*.json, and writes static JSON/TXT under F:\\Ai\\OrcSDR-data\\fcc-database\\derived\\geo\\.
"""
import argparse
import gzip
import json
import math
import shutil
import struct
import sys
import zipfile
from collections import Counter, defaultdict
from datetime import datetime, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import privacy_scan  # noqa: E402

RAW_GEO_DEFAULT = Path(r'F:\Ai\OrcSDR-data\fcc-database\raw\geo')
LMR_DIR_DEFAULT = Path(r'F:\Ai\OrcSDR-data\fcc-database\derived\us-landmobile')
OUT_GEO_DEFAULT = Path(r'F:\Ai\OrcSDR-data\fcc-database\derived\geo')

WORLD_GZIP_MAX = 150 * 1024
US_REGIONS_GZIP_MAX = 600 * 1024
US_COUNTS_GZIP_MAX = 150 * 1024


# ---------------------------------------------------------------------------
# Pure-Python ESRI Shapefile (.shp) + DBF3 (.dbf) reader
# ---------------------------------------------------------------------------

def read_dbf(dbf_bytes):
    """Parse DBF3 bytes into list of dicts (stripping NUL padding and whitespace)."""
    nrec, hdr_len, rec_len = struct.unpack('<IHH', dbf_bytes[4:12])
    fields = []
    pos = 32
    while pos < hdr_len - 1 and dbf_bytes[pos] != 0x0D:
        name = dbf_bytes[pos:pos + 11].split(b'\x00', 1)[0].decode('ascii', 'replace')
        flen = dbf_bytes[pos + 16]
        fields.append((name, flen))
        pos += 32
    rows = []
    for i in range(nrec):
        rec = dbf_bytes[hdr_len + i * rec_len:hdr_len + (i + 1) * rec_len]
        if not rec or rec[0:1] == b'*':
            continue
        off = 1
        d = {}
        for fn, fl in fields:
            raw = rec[off:off + fl].split(b'\x00', 1)[0]
            try:
                val = raw.decode('utf-8').strip()
            except UnicodeDecodeError:
                val = raw.decode('latin-1', 'replace').strip()
            d[fn] = val
            off += fl
        rows.append(d)
    return rows


def read_shp_polygons(shp_bytes):
    """Parse ESRI Polygon (type 5/15/25) records into list of lists of (x, y) rings."""
    records = []
    pos = 100
    total = len(shp_bytes)
    while pos + 8 <= total:
        _rec_num, content_words = struct.unpack('>II', shp_bytes[pos:pos + 8])
        pos += 8
        content_len = content_words * 2
        rec = shp_bytes[pos:pos + content_len]
        pos += content_len
        if len(rec) < 4:
            records.append([])
            continue
        stype = struct.unpack('<i', rec[0:4])[0]
        if stype == 0:
            records.append([])
            continue
        if stype not in (5, 15, 25):
            raise ValueError(f'Unsupported shapefile geometry type: {stype}')
        num_parts, num_points = struct.unpack('<ii', rec[36:44])
        parts_end = 44 + 4 * num_parts
        parts = list(struct.unpack(f'<{num_parts}i', rec[44:parts_end]))
        pts_raw = struct.unpack(f'<{2 * num_points}d', rec[parts_end:parts_end + 16 * num_points])
        pts = [(pts_raw[2 * i], pts_raw[2 * i + 1]) for i in range(num_points)]
        rings = []
        for pi in range(num_parts):
            s_idx = parts[pi]
            e_idx = parts[pi + 1] if pi + 1 < num_parts else num_points
            rings.append(pts[s_idx:e_idx])
        records.append(rings)
    return records


def load_shp_from_zip(zip_path):
    """Read (attrs, rings) pairs from a zipped shapefile."""
    with zipfile.ZipFile(zip_path) as zf:
        shp_name = [n for n in zf.namelist() if n.lower().endswith('.shp')][0]
        dbf_name = [n for n in zf.namelist() if n.lower().endswith('.dbf')][0]
        attrs = read_dbf(zf.read(dbf_name))
        polys = read_shp_polygons(zf.read(shp_name))
    if len(attrs) != len(polys):
        raise ValueError(f'DBF/SHP record count mismatch: {len(attrs)} vs {len(polys)}')
    return list(zip(attrs, polys))


# ---------------------------------------------------------------------------
# Projections (Albers Equal-Area Conic + Albers USA Insets + Equirectangular)
# ---------------------------------------------------------------------------

def albers_raw(lon, lat, lat1=29.5, lat2=45.5, lat0=37.5, lon0=-96.0):
    """Project (lon, lat) degrees to unscaled Albers Equal-Area Conic (x, y)."""
    p1, p2, p0, l0 = map(math.radians, (lat1, lat2, lat0, lon0))
    phi = math.radians(max(-89.9, min(89.9, lat)))
    lam = math.radians(lon)
    n = 0.5 * (math.sin(p1) + math.sin(p2))
    c = math.cos(p1) ** 2 + 2.0 * n * math.sin(p1)
    rho0 = math.sqrt(max(0.0, c - 2.0 * n * math.sin(p0))) / n
    rho = math.sqrt(max(0.0, c - 2.0 * n * math.sin(phi))) / n
    theta = n * (lam - l0)
    return rho * math.sin(theta), rho0 - rho * math.cos(theta)


def _fit_box(lon, lat, lon0, lat0, lat1, lat2, cx, cy, scale_x, scale_y=None):
    if scale_y is None:
        scale_y = scale_x
    x, y = albers_raw(lon, lat, lat1=lat1, lat2=lat2, lat0=lat0, lon0=lon0)
    return cx + x * scale_x, cy - y * scale_y


def project_us_point(statefp, lon, lat):
    """Project (lon, lat) into Albers USA viewBox 0..1000 x 0..620 with territory insets."""
    if statefp == '02':  # Alaska (wrap Aleutians across 180E)
        if lon > 0:
            lon -= 360.0
        return _fit_box(lon, lat, -154.0, 50.0, 55.0, 65.0, 130.0, 575.0, 390.0)
    if statefp == '15':  # Hawaii
        if lon > 0:
            lon -= 360.0
        return _fit_box(lon, lat, -157.0, 13.0, 8.0, 18.0, 290.0, 585.0, 900.0)
    if statefp == '72':  # Puerto Rico
        return _fit_box(lon, lat, -66.5, 18.2, 17.7, 18.7, 730.0, 565.0, 1800.0)
    if statefp == '78':  # US Virgin Islands
        return _fit_box(lon, lat, -64.8, 18.0, 17.6, 18.5, 815.0, 565.0, 2200.0)
    if statefp == '66':  # Guam
        return _fit_box(lon, lat, 144.8, 13.4, 13.2, 13.7, 875.0, 565.0, 2600.0)
    if statefp == '69':  # Northern Mariana Islands
        return _fit_box(lon, lat, 145.7, 15.2, 14.0, 20.5, 920.0, 565.0, 700.0)
    if statefp == '60':  # American Samoa
        if lon > 0:
            lon -= 360.0
        return _fit_box(lon, lat, -170.5, -14.3, -14.6, -14.0, 965.0, 565.0, 1800.0)
    # CONUS (01..56 excl. 02, 15)
    return _fit_box(lon, lat, -96.0, 37.5, 29.5, 45.5, 500.0, 290.0, 1080.0)


def project_world_point(lon, lat):
    """Equirectangular projection into 0..1000 x 0..500."""
    x = (lon + 180.0) * (1000.0 / 360.0)
    y = (90.0 - lat) * (500.0 / 180.0)
    return x, y


# ---------------------------------------------------------------------------
# Douglas-Peucker Simplification & SVG Path Encoding
# ---------------------------------------------------------------------------

def _perp_dist(p, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    if dx == 0.0 and dy == 0.0:
        return math.hypot(p[0] - a[0], p[1] - a[1])
    t = ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / (dx * dx + dy * dy)
    t = max(0.0, min(1.0, t))
    return math.hypot(p[0] - (a[0] + t * dx), p[1] - (a[1] + t * dy))


def simplify_ring(pts, tol):
    """Iterative Douglas-Peucker on a closed or open ring, keeping >= 3 unique points if valid."""
    if len(pts) <= 4 or tol <= 0.0:
        return pts
    keep = [False] * len(pts)
    keep[0] = True
    keep[-1] = True
    stack = [(0, len(pts) - 1)]
    while stack:
        s, e = stack.pop()
        if e - s <= 1:
            continue
        max_d = -1.0
        idx = -1
        a, b = pts[s], pts[e]
        for i in range(s + 1, e):
            d = _perp_dist(pts[i], a, b)
            if d > max_d:
                max_d = d
                idx = i
        if max_d > tol and idx != -1:
            keep[idx] = True
            stack.append((s, idx))
            stack.append((idx, e))
    out = [p for i, p in enumerate(pts) if keep[i]]
    return out


def rings_to_svg_path(rings, proj_fn, tol=0.6, decimals=1):
    """Project, simplify, and encode polygon rings into a compact relative SVG path string."""
    parts = []
    scale = 10 ** decimals

    def fmt(v):
        if decimals == 0:
            return str(int(round(v)))
        iv = int(round(v * scale))
        if iv % scale == 0:
            return str(iv // scale)
        return f'{iv / scale:.{decimals}f}'.rstrip('0').rstrip('.')

    for ring in rings:
        if len(ring) < 3:
            continue
        proj = [proj_fn(lon, lat) for lon, lat in ring]
        simp = simplify_ring(proj, tol)
        # Round coordinates and drop consecutive duplicates
        qpts = []
        for x, y in simp:
            qx = round(x, decimals)
            qy = round(y, decimals)
            if not qpts or (qx != qpts[-1][0] or qy != qpts[-1][1]):
                qpts.append((qx, qy))
        if len(qpts) > 1 and qpts[0] == qpts[-1]:
            qpts.pop()
        if len(qpts) < 3:
            continue
        seg = [f'M{fmt(qpts[0][0])} {fmt(qpts[0][1])}']
        px, py = qpts[0]
        for nx, ny in qpts[1:]:
            dx = round(nx - px, decimals)
            dy = round(ny - py, decimals)
            if dx == 0 and dy == 0:
                continue
            seg.append(f'l{fmt(dx)} {fmt(dy)}')
            px, py = nx, ny
        if len(seg) >= 3:
            seg.append('Z')
            parts.append(''.join(seg))
    return ''.join(parts)


# ---------------------------------------------------------------------------
# Builders
# ---------------------------------------------------------------------------

def _meta_for(raw_geo_dir, prefix):
    d = next(raw_geo_dir.glob(prefix + '-*'))
    m = json.loads((d / 'manifest.json').read_text(encoding='utf-8'))
    acq = json.loads((d / 'acquisition.json').read_text(encoding='utf-8'))
    return d / 'archive.zip', m, acq


def build_world(raw_geo_dir, out_geo_dir):
    zp, m, acq = _meta_for(raw_geo_dir, 'geo-world-ne-110m-countries')
    feats = load_shp_from_zip(zp)
    seen = set()
    countries = []
    for attr, rings in feats:
        iso = attr.get('ISO_A2', '').strip()
        if not iso or iso == '-99':
            iso = attr.get('ISO_A2_EH', '').strip()
        if not iso or iso == '-99':
            iso = attr.get('ADM0_A3', '').strip()
        if not iso or iso in seen:
            continue
        seen.add(iso)
        name = attr.get('ADMIN') or attr.get('NAME') or iso
        d_str = rings_to_svg_path(rings, project_world_point, tol=0.4, decimals=1)
        if d_str:
            countries.append(dict(id=iso, name=name, d=d_str))
    countries.sort(key=lambda c: c['id'])
    obj = dict(v=1, viewBox='0 0 1000 500', countries=countries)
    raw_b = json.dumps(obj, separators=(',', ':'), ensure_ascii=False).encode('utf-8')
    gz_b = len(gzip.compress(raw_b, compresslevel=9))
    (out_geo_dir / 'world.json').write_bytes(raw_b)
    return len(raw_b), gz_b, m, acq


def build_us(raw_geo_dir, lmr_dir, out_geo_dir):
    us_dir = out_geo_dir / 'us'
    us_dir.mkdir(parents=True, exist_ok=True)

    st_zp, st_m, st_acq = _meta_for(raw_geo_dir, 'geo-us-cb2020-state-5m')
    co_zp, co_m, co_acq = _meta_for(raw_geo_dir, 'geo-us-cb2020-county-5m')

    states_raw = load_shp_from_zip(st_zp)
    counties_raw = load_shp_from_zip(co_zp)

    # Auto-tune simplification tolerance if needed to stay <= US_REGIONS_GZIP_MAX
    for tol_st, tol_co, dec in ((0.5, 0.55, 1), (0.8, 0.9, 1), (1.0, 1.2, 0)):
        regions = []
        state_ids = set()
        for attr, rings in states_raw:
            sid = attr['STATEFP'].strip().zfill(2)
            state_ids.add(sid)
            d_str = rings_to_svg_path(
                rings, lambda lon, lat, sf=sid: project_us_point(sf, lon, lat), tol=tol_st, decimals=dec
            )
            if not d_str:
                d_str = rings_to_svg_path(
                    rings, lambda lon, lat, sf=sid: project_us_point(sf, lon, lat), tol=0.0, decimals=1
                )
            regions.append(dict(
                id=sid, code=attr['STUSPS'].strip(), name=attr['NAME'].strip(),
                level=1, parent=None, d=d_str,
            ))
        regions.sort(key=lambda r: r['id'])

        subregions = []
        county_ids = set()
        for attr, rings in counties_raw:
            sid = attr['STATEFP'].strip().zfill(2)
            gid = attr['GEOID'].strip().zfill(5)
            county_ids.add(gid)
            d_str = rings_to_svg_path(
                rings, lambda lon, lat, sf=sid: project_us_point(sf, lon, lat), tol=tol_co, decimals=dec
            )
            if not d_str:
                d_str = rings_to_svg_path(
                    rings, lambda lon, lat, sf=sid: project_us_point(sf, lon, lat), tol=0.0, decimals=1
                )
            subregions.append(dict(
                id=gid, name=attr['NAME'].strip(), level=2, parent=sid, d=d_str,
            ))
        subregions.sort(key=lambda r: r['id'])

        reg_obj = dict(
            v=1, country='US', projection='albers_usa', viewBox='0 0 1000 620',
            levels=['State', 'County'], regions=regions, subregions=subregions,
        )
        reg_raw = json.dumps(reg_obj, separators=(',', ':'), ensure_ascii=False).encode('utf-8')
        reg_gz = len(gzip.compress(reg_raw, compresslevel=9))
        if reg_gz <= US_REGIONS_GZIP_MAX:
            break

    (us_dir / 'regions.json').write_bytes(reg_raw)

    # Aggregate counts from PR #274 shards + by_area/*.json
    st_to_fips = {r['code']: r['id'] for r in regions}
    rec_by_county = Counter()
    rec_by_state = Counter()
    unmapped_records = Counter()

    idx = json.loads((lmr_dir / 'index.json').read_text(encoding='utf-8'))
    for s in idx['shards']:
        sobj = json.loads((lmr_dir / s['file']).read_text(encoding='utf-8'))
        st_list = sobj['st']
        fips_list = sobj['fips']
        for ti, ki in zip(sobj['t'], sobj['k']):
            st_code = st_list[ti]
            cfips = fips_list[ki]
            sfips = st_to_fips.get(st_code)
            if sfips:
                rec_by_state[sfips] += 1
            else:
                unmapped_records[f'state:{st_code or "(blank)"}'] += 1
            if cfips and cfips in county_ids:
                rec_by_county[cfips] += 1
            elif cfips:
                unmapped_records[f'fips:{cfips}'] += 1

    freq_by_county = {}
    state_freq_sets = defaultdict(set)
    unmapped_by_area = {}
    for ba_p in sorted((lmr_dir / 'by_area').glob('*.json')):
        st_code = ba_p.stem
        ba_obj = json.loads(ba_p.read_text(encoding='utf-8'))
        sfips = st_to_fips.get(st_code)
        for k, freqs in ba_obj.items():
            if k == 'STATEWIDE':
                if sfips:
                    state_freq_sets[sfips].update(freqs)
                else:
                    unmapped_by_area[f'{st_code}:STATEWIDE'] = len(freqs)
            elif k in county_ids:
                freq_by_county[k] = len(freqs)
                if sfips:
                    state_freq_sets[sfips].update(freqs)
            else:
                unmapped_by_area[f'{st_code}:{k}'] = len(freqs)

    counts_obj = dict(
        v=1,
        country='US',
        regions={
            sid: {'records': rec_by_state.get(sid, 0), 'frequencies': len(state_freq_sets.get(sid, ()))}
            for sid in sorted(state_ids)
        },
        subregions={
            gid: {'records': rec_by_county.get(gid, 0), 'frequencies': freq_by_county.get(gid, 0)}
            for gid in sorted(county_ids)
            if rec_by_county.get(gid, 0) > 0 or freq_by_county.get(gid, 0) > 0
        },
        unmapped=dict(
            by_area_non_fips=unmapped_by_area,
            shard_records_non_fips=dict(unmapped_records),
        ),
    )
    cnt_raw = json.dumps(counts_obj, separators=(',', ':')).encode('utf-8')
    cnt_gz = len(gzip.compress(cnt_raw, compresslevel=9))
    (us_dir / 'counts.json').write_bytes(cnt_raw)

    attr_txt = (
        'United States Cartographic Boundaries (States & Counties)\n'
        'Source: U.S. Census Bureau, 2020 Cartographic Boundary Files (1:5,000,000)\n'
        'Licence: U.S. Government Public Domain (17 U.S.C. 105)\n'
        'Attribution: Based on U.S. Census Bureau 2020 Cartographic Boundary Files.\n'
        f'State URL: {st_acq.get("requested_url")}\n'
        f'State Last-Modified: {st_m.get("http_last_modified") or (st_acq.get("http_headers") or {}).get("Last-Modified")}\n'
        f'State Acquired UTC: {st_m.get("received_utc")}\n'
        f'State SHA-256: {st_m.get("archive_sha256")}\n'
        f'County URL: {co_acq.get("requested_url")}\n'
        f'County Last-Modified: {co_m.get("http_last_modified") or (co_acq.get("http_headers") or {}).get("Last-Modified")}\n'
        f'County Acquired UTC: {co_m.get("received_utc")}\n'
        f'County SHA-256: {co_m.get("archive_sha256")}\n'
    )
    (us_dir / 'ATTRIBUTION.txt').write_text(attr_txt, encoding='utf-8')

    return dict(
        regions_bytes=len(reg_raw),
        regions_gzip_bytes=reg_gz,
        counts_bytes=len(cnt_raw),
        counts_gzip_bytes=cnt_gz,
        attribution_bytes=len(attr_txt.encode('utf-8')),
        state_count=len(regions),
        county_count=len(subregions),
        counties_with_data=len(counts_obj['subregions']),
        unmapped_by_area_count=len(unmapped_by_area),
        tolerance_used=(tol_st, tol_co, dec),
    )


def build_all(raw_geo_dir, lmr_dir, out_geo_dir):
    if out_geo_dir.exists():
        shutil.rmtree(out_geo_dir)
    out_geo_dir.mkdir(parents=True, exist_ok=True)

    w_raw, w_gz, w_m, w_acq = build_world(raw_geo_dir, out_geo_dir)
    us_stats = build_us(raw_geo_dir, lmr_dir, out_geo_dir)

    index_obj = dict(
        v=1,
        generated_utc=datetime.now(timezone.utc).isoformat(),
        world_file='world.json',
        world_bytes=w_raw,
        world_gzip_bytes=w_gz,
        world_source=dict(
            url=w_acq.get('requested_url'),
            licence='Public Domain (Natural Earth)',
            acquired_utc=w_m.get('received_utc'),
            sha256=w_m.get('archive_sha256'),
        ),
        countries=[
            dict(
                code='US',
                name_en='United States',
                name_native='United States',
                levels=['State', 'County'],
                viewBox='0 0 1000 620',
                bounds=dict(w=1000, h=620),
                regions_file='us/regions.json',
                counts_file='us/counts.json',
                attribution_file='us/ATTRIBUTION.txt',
                regions_bytes=us_stats['regions_bytes'],
                regions_gzip_bytes=us_stats['regions_gzip_bytes'],
                counts_bytes=us_stats['counts_bytes'],
                counts_gzip_bytes=us_stats['counts_gzip_bytes'],
            )
        ],
    )
    idx_raw = json.dumps(index_obj, indent=2).encode('utf-8')
    idx_gz = len(gzip.compress(idx_raw, compresslevel=9))
    (out_geo_dir / 'index.json').write_bytes(idx_raw)

    scanned = privacy_scan.scan_output_dir(out_geo_dir)
    return dict(
        world_bytes=w_raw,
        world_gzip_bytes=w_gz,
        index_bytes=len(idx_raw),
        index_gzip_bytes=idx_gz,
        us=us_stats,
        privacy_scan_files=scanned,
    )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--raw-geo', type=Path, default=RAW_GEO_DEFAULT)
    p.add_argument('--lmr-dir', type=Path, default=LMR_DIR_DEFAULT)
    p.add_argument('--out', type=Path, default=OUT_GEO_DEFAULT)
    a = p.parse_args()
    res = build_all(a.raw_geo, a.lmr_dir, a.out)
    print(json.dumps(res, indent=2))


if __name__ == '__main__':
    main()

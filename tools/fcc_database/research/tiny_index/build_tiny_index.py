"""Build a tiny, public-safe, static sharded US Land Mobile frequency index.

Reads immutable raw archives from F:\\Ai\\OrcSDR-data\\fcc-database\\raw\\ without modifying them,
reports Step 1 stage-by-stage row counts and gzipped size estimates, builds normalized sharded
columnar JSON files (frequency shards + shared callsign->entity shards + state by_area shards)
under F:\\Ai\\OrcSDR-data\\fcc-database\\derived\\us-landmobile\\, runs the strict privacy scanner,
and computes Phase 2 size estimates for CA (ISED) and AU (ACMA).
"""
import argparse
import csv
import gzip
import io
import json
import re
import shutil
import sys
import zipfile
from collections import Counter, defaultdict
from datetime import datetime, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import privacy_scan  # noqa: E402

RAW_DEFAULT = Path(r'F:\Ai\OrcSDR-data\fcc-database\raw')
OUT_DEFAULT = Path(r'F:\Ai\OrcSDR-data\fcc-database\derived\us-landmobile')
ANALYSIS_DEFAULT = Path(r'F:\Ai\OrcSDR-data\fcc-database\analysis')
MANIFEST_DEFAULT = Path(__file__).resolve().parent.parent / 'acquisition' / 'acquisition_manifest.json'

SHARD_GZIP_SOFT_MAX = 250 * 1024
SHARD_GZIP_HARD_MAX = 300 * 1024
INDEX_GZIP_HARD_MAX = 20 * 1024 * 1024
BY_AREA_GZIP_HARD_MAX = 3 * 1024 * 1024

MHZ_RE = re.compile(r'^0*([0-9]+)(?:\.([0-9]+))?$')

# Built from FCC ULS pa_intro24.pdf pp. 9-10 (Public Safety, Industrial/Business, SMR, 220 MHz LMR)
LMR_SERVICE_CODES = frozenset({
    # Public Safety / Local Gov
    'PW', 'YW', 'GE', 'YE', 'GF', 'YF', 'GP', 'YP', 'SG', 'SY', 'SL', 'SP', 'QM',
    # Industrial / Business & Land Transportation
    'IG', 'YG', 'IK', 'YK', 'GB', 'YB', 'GU', 'YU', 'GI', 'YI', 'GO', 'YO', 'GJ', 'YJ',
    # Trunked / Conventional SMR & 220 MHz LMR
    'GL', 'GM', 'GR', 'GX', 'YL', 'YM', 'YS', 'YX', 'QT', 'NC', 'QD', 'QO',
})


def parse_mhz_to_hz(s):
    """Parse MHz string to exact integer Hz. Rejects blank, invalid, <=0, and fractional-Hz."""
    s = s.strip()
    if not s:
        return None, 'blank'
    m = MHZ_RE.match(s)
    if not m:
        return None, 'invalid'
    whole_s, frac_s = m.group(1), m.group(2) or ''
    if len(frac_s) > 6 and any(c != '0' for c in frac_s[6:]):
        return None, 'fractional_hz'
    hz = int(whole_s) * 1_000_000 + int((frac_s[:6]).ljust(6, '0'))
    if hz <= 0:
        return None, 'zero_or_neg'
    if hz > (1 << 64) - 1:
        return None, 'overflow_u64'
    return hz, 'ok'


def normalize_county_name(name):
    """Normalize a US county/parish/borough name for Census FIPS lookup."""
    s = name.upper().strip()
    s = re.sub(r'\s+', ' ', s)
    s = s.replace('ST.', 'SAINT ').replace('STE.', 'SAINTE ')
    s = re.sub(r'\s+', ' ', s).strip()
    for suffix in (
        ' COUNTY', ' PARISH', ' BOROUGH', ' CENSUS AREA', ' MUNICIPALITY',
        ' CITY AND BOROUGH', ' MUNICIPIO',
    ):
        if s.endswith(suffix):
            s = s[:-len(suffix)].strip()
    s = re.sub(r'[^A-Z0-9 ]+', '', s)
    return re.sub(r'\s+', ' ', s).strip()


def load_census_fips(raw_root):
    """Load Census 2020 county FIPS crosswalk -> {(state_abbr, norm_name): 5-digit fips}."""
    p = next((raw_root / 'docs').glob('doc-census-county-fips-2020-*/payload.txt'))
    mapping = {}
    exact_city = {}
    with p.open('r', encoding='utf-8') as f:
        r = csv.DictReader(f, delimiter='|')
        for row in r:
            st = row['STATE'].strip().upper()
            fips = row['STATEFP'].strip().zfill(2) + row['COUNTYFP'].strip().zfill(3)
            cname = row['COUNTYNAME'].strip()
            norm = normalize_county_name(cname)
            if cname.upper().endswith(' CITY'):
                exact_city[(st, norm)] = fips
            else:
                mapping[(st, norm)] = fips
    for k, v in exact_city.items():
        mapping.setdefault(k, v)
        mapping[(k[0], k[1].removesuffix(' CITY').strip() + ' CITY')] = v
    return mapping, exact_city, p


def resolve_fips(state, county_raw, fips_map, city_map):
    st = state.strip().upper()
    if not st or not county_raw.strip():
        return ''
    cu = county_raw.strip().upper()
    if cu.endswith(' CITY') and (st, normalize_county_name(cu)) in city_map:
        return city_map[(st, normalize_county_name(cu))]
    norm = normalize_county_name(cu)
    if (st, norm) in fips_map:
        return fips_map[(st, norm)]
    if st == 'DC' and 'COLUMBIA' in norm:
        return '11001'
    return ''


def encode_unnormalized_shard(band_lo_hz, band_hi_hz, kind, rows):
    """Encode v1 unnormalized shard (with ent/svc per row) for Step 1 comparison."""
    svc_map, svc_list = {}, []
    cs_map, cs_list = {}, []
    ent_map, ent_list = {}, []
    st_map, st_list = {}, []
    fips_map, fips_list = {}, []

    def intern(m, lst, val):
        idx = m.get(val)
        if idx is None:
            idx = len(lst)
            m[val] = idx
            lst.append(val)
        return idx

    f_col, u_col, b_col, s_col, c_col, e_col, t_col, k_col = [], [], [], [], [], [], [], []
    has_block = False
    for f_hz, u_hz, is_blk, svc, cs, ent, st, fips in rows:
        f_col.append(f_hz)
        u_col.append(u_hz)
        b_col.append(is_blk)
        if is_blk:
            has_block = True
        s_col.append(intern(svc_map, svc_list, svc))
        c_col.append(intern(cs_map, cs_list, cs))
        e_col.append(intern(ent_map, ent_list, ent))
        t_col.append(intern(st_map, st_list, st))
        k_col.append(intern(fips_map, fips_list, fips))

    obj = dict(v=1, lo=band_lo_hz, hi=band_hi_hz, kind=kind,
               svc=svc_list, cs=cs_list, ent=ent_list, st=st_list, fips=fips_list,
               f=f_col, b=b_col, s=s_col, c=c_col, e=e_col, t=t_col, k=k_col)
    if has_block:
        obj['u'] = u_col
    raw_b = json.dumps(obj, separators=(',', ':'), ensure_ascii=False).encode('utf-8')
    return raw_b, len(gzip.compress(raw_b, compresslevel=9))


def encode_freq_shard_v2(band_lo_hz, band_hi_hz, kind, rows):
    """Encode normalized v2 frequency shard (callsign->entity lives in cs/ shards)."""
    cs_map, cs_list = {}, []
    st_map, st_list = {}, []
    fips_map, fips_list = {}, []

    def intern(m, lst, val):
        idx = m.get(val)
        if idx is None:
            idx = len(lst)
            m[val] = idx
            lst.append(val)
        return idx

    f_col, u_col, b_col, c_col, t_col, k_col = [], [], [], [], [], []
    has_block = False
    for f_hz, u_hz, is_blk, _svc, cs, _ent, st, fips in rows:
        f_col.append(f_hz)
        u_col.append(u_hz)
        b_col.append(is_blk)
        if is_blk:
            has_block = True
        c_col.append(intern(cs_map, cs_list, cs))
        t_col.append(intern(st_map, st_list, st))
        k_col.append(intern(fips_map, fips_list, fips))

    obj = dict(v=2, lo=band_lo_hz, hi=band_hi_hz, kind=kind,
               st=st_list, fips=fips_list, cs=cs_list,
               f=f_col, b=b_col, c=c_col, t=t_col, k=k_col)
    if has_block:
        obj['u'] = u_col
    raw_b = json.dumps(obj, separators=(',', ':'), ensure_ascii=False).encode('utf-8')
    return raw_b, len(gzip.compress(raw_b, compresslevel=9))


def encode_callsign_shard(items):
    """Encode sorted [(cs, svc, ent), ...] into a compact range shard."""
    svc_map, svc_list = {}, []
    ent_map, ent_list = {}, []
    cs_col, s_col, e_col = [], [], []
    for cs, svc, ent in items:
        cs_col.append(cs)
        si = svc_map.get(svc)
        if si is None:
            si = len(svc_list)
            svc_map[svc] = si
            svc_list.append(svc)
        ei = ent_map.get(ent)
        if ei is None:
            ei = len(ent_list)
            ent_map[ent] = ei
            ent_list.append(ent)
        s_col.append(si)
        e_col.append(ei)
    obj = dict(v=2, lo=cs_col[0], hi=cs_col[-1], svc=svc_list, ent=ent_list, cs=cs_col, s=s_col, e=e_col)
    raw_b = json.dumps(obj, separators=(',', ':'), ensure_ascii=False).encode('utf-8')
    return raw_b, len(gzip.compress(raw_b, compresslevel=9))


def split_callsign_shards(items):
    """Split sorted callsign items into shards <= SHARD_GZIP_SOFT_MAX."""
    raw_b, gz_b = encode_callsign_shard(items)
    if gz_b <= SHARD_GZIP_SOFT_MAX or len(items) <= 1:
        return [(items[0][0], items[-1][0], len(items), raw_b, gz_b)]
    mid = len(items) // 2
    return split_callsign_shards(items[:mid]) + split_callsign_shards(items[mid:])


def decode_joined_records(freq_obj, cs_objs_by_callsign):
    """Decode v2 frequency shard + callsign lookup back into full 8-tuples (for testing)."""
    u_col = freq_obj.get('u')
    cs_cache = {}
    for cobj in cs_objs_by_callsign:
        for i, cs in enumerate(cobj['cs']):
            cs_cache[cs] = (cobj['svc'][cobj['s'][i]], cobj['ent'][cobj['e'][i]])
    out = []
    for i in range(len(freq_obj['f'])):
        f_hz = freq_obj['f'][i]
        u_hz = u_col[i] if u_col is not None else f_hz
        cs = freq_obj['cs'][freq_obj['c'][i]]
        svc, ent = cs_cache[cs]
        out.append((
            f_hz,
            u_hz,
            freq_obj['b'][i],
            svc,
            cs,
            ent,
            freq_obj['st'][freq_obj['t'][i]],
            freq_obj['fips'][freq_obj['k'][i]],
        ))
    return out


def split_bucket_adaptive(lo_hz, hi_hz, kind, rows):
    """Adaptively split a band until every v2 shard's gzipped size <= SHARD_GZIP_SOFT_MAX."""
    raw_b, gz_b = encode_freq_shard_v2(lo_hz, hi_hz, kind, rows)
    if gz_b <= SHARD_GZIP_SOFT_MAX or len(rows) <= 1:
        return [(lo_hz, hi_hz, kind, len(rows), raw_b, gz_b)]
    span = hi_hz - lo_hz
    if span > 1000:
        mid = lo_hz + (span // 2)
        left = [r for r in rows if r[0] < mid]
        right = [r for r in rows if r[0] >= mid]
        if left and right:
            return split_bucket_adaptive(lo_hz, mid - 1, kind, left) + split_bucket_adaptive(mid, hi_hz, kind, right)
    mid_i = len(rows) // 2
    return split_bucket_adaptive(lo_hz, hi_hz, kind, rows[:mid_i]) + split_bucket_adaptive(lo_hz, hi_hz, kind, rows[mid_i:])


def estimate_stage_gzip(rows, target_count=None):
    """Estimate gzipped v1 unnormalized columnar size for a list of rows (even strided sample)."""
    if not rows:
        return 0
    if len(rows) <= 300_000:
        _, gz = encode_unnormalized_shard(0, 0, 'est', rows)
        est = gz
    else:
        step = max(1, len(rows) // 200_000)
        sample = rows[::step]
        _, gz_sample = encode_unnormalized_shard(0, 0, 'est', sample)
        est = int(gz_sample * (len(rows) / len(sample)))
    if target_count is not None and len(rows) > 0:
        return int(est * (target_count / len(rows)))
    return est


def build_us_landmobile(raw_root, out_dir, manifest_path):
    uls_dir = raw_root / 'us' / 'uls-complete'
    fips_map, city_map, _ = load_census_fips(raw_root)

    all_active_fr = 0
    for lp in sorted(uls_dir.glob('uls-l-*/archive.zip')):
        with zipfile.ZipFile(lp) as zf:
            active_ids = set()
            with zf.open('HD.dat') as f:
                for line in f:
                    c = line.rstrip(b'\r\n').split(b'|')
                    if len(c) > 6 and c[5] == b'A':
                        active_ids.add(c[1])
            if 'FR.dat' in zf.namelist():
                with zf.open('FR.dat') as f:
                    for line in f:
                        c = line.rstrip(b'\r\n').split(b'|')
                        if len(c) > 1 and c[1] in active_ids:
                            all_active_fr += 1

    lm_zips = [
        next(uls_dir.glob('uls-l-LMpriv-*/archive.zip')),
        next(uls_dir.glob('uls-l-LMcomm-*/archive.zip')),
    ]

    stage_counts = Counter()
    stage_counts['1_all_active_uls_fr'] = all_active_fr
    freq_drop_reasons = Counter()
    fips_stats = Counter()
    unmatched_counties = Counter()
    privacy_drop_reasons = Counter()

    after_fx_freq_rows = []
    after_privacy_rows = []

    for zp in lm_zips:
        print(f'[US-LMR] reading {zp.parent.name} ...', flush=True)
        with zipfile.ZipFile(zp) as zf:
            hd_active = {}
            with zf.open('HD.dat') as f:
                for line in f:
                    c = line.rstrip(b'\r\n').split(b'|')
                    if len(c) > 6 and c[5] == b'A':
                        svc = c[6].decode('ascii', 'replace')
                        if svc in LMR_SERVICE_CODES:
                            hd_active[c[1]] = (svc, c[4].strip().decode('ascii', 'replace'))

            en_entities = {}
            with zf.open('EN.dat') as f:
                for line in f:
                    c = line.rstrip(b'\r\n').split(b'|')
                    if len(c) > 24 and c[1] in hd_active:
                        etype = c[5].decode('ascii', 'replace')
                        if etype != 'L':
                            continue
                        atc = c[23].decode('ascii', 'replace')
                        ato = c[24].decode('latin-1', 'replace')
                        ename = c[7].decode('latin-1', 'replace')
                        fname = c[8].decode('latin-1', 'replace')
                        lname = c[10].decode('latin-1', 'replace')
                        if privacy_scan.is_public_entity(etype, atc, ato, ename, fname, lname):
                            en_entities[c[1]] = re.sub(r'\s+', ' ', ename.strip())
                        else:
                            privacy_drop_reasons[atc or '(blank)'] += 1

            lo_map = {}
            with zf.open('LO.dat') as f:
                for line in f:
                    c = line.rstrip(b'\r\n').split(b'|')
                    if len(c) > 14 and c[1] in hd_active:
                        loc_num = c[8].strip()
                        st = c[14].strip().decode('ascii', 'replace').upper()
                        cnty = c[13].strip().decode('latin-1', 'replace')
                        lo_map[(c[1], loc_num)] = (st, cnty)

            with zf.open('FR.dat') as f:
                for line in f:
                    c = line.rstrip(b'\r\n').split(b'|')
                    if len(c) < 12 or c[1] not in hd_active:
                        continue
                    stage_counts['2_lmr_services_active_fr'] += 1
                    svc, cs_hd = hd_active[c[1]]
                    cs = c[4].strip().decode('ascii', 'replace') or cs_hd
                    cls = c[8].strip().decode('ascii', 'replace')
                    lo_s = c[10].strip().decode('ascii', 'replace')
                    hi_s = c[11].strip().decode('ascii', 'replace')

                    if cls.startswith('FX'):
                        freq_drop_reasons['dropped_fixed_fx'] += 1
                        continue

                    lo_hz, lo_st = parse_mhz_to_hz(lo_s)
                    if lo_st != 'ok':
                        freq_drop_reasons['dropped_' + lo_st] += 1
                        continue
                    if hi_s:
                        hi_hz, hi_st = parse_mhz_to_hz(hi_s)
                        if hi_st != 'ok':
                            freq_drop_reasons['dropped_upper_' + hi_st] += 1
                            continue
                        if hi_hz < lo_hz:
                            freq_drop_reasons['dropped_reversed'] += 1
                            continue
                    else:
                        hi_hz = lo_hz
                    is_blk = 1 if hi_hz > lo_hz else 0

                    loc_num = c[6].strip()
                    st_raw, cnty_raw = lo_map.get((c[1], loc_num), ('', ''))
                    if not st_raw:
                        fips_stats['missing_lo_or_state'] += 1
                        fips = ''
                    elif not cnty_raw:
                        fips_stats['blank_county'] += 1
                        fips = ''
                    else:
                        fips = resolve_fips(st_raw, cnty_raw, fips_map, city_map)
                        if fips:
                            fips_stats['matched'] += 1
                        else:
                            fips_stats['unmatched_county'] += 1
                            unmatched_counties[(st_raw, cnty_raw)] += 1

                    row_tuple = (lo_hz, hi_hz, is_blk, svc, cs, en_entities.get(c[1], ''), st_raw, fips)
                    stage_counts['3_after_drop_fx_and_bad_freq'] += 1
                    after_fx_freq_rows.append(row_tuple)

                    if c[1] not in en_entities:
                        continue
                    stage_counts['4_after_individual_removal'] += 1
                    after_privacy_rows.append(row_tuple)

    dedup = {}
    for lo_hz, hi_hz, is_blk, svc, cs, ent, st, fips in after_privacy_rows:
        dk = (lo_hz, is_blk, cs, st, fips)
        prev = dedup.get(dk)
        if prev is None or hi_hz > prev[1]:
            dedup[dk] = (lo_hz, hi_hz, is_blk, svc, cs, ent, st, fips)
    dedup_rows = sorted(dedup.values(), key=lambda r: (r[0], r[4], r[7]))
    stage_counts['5_after_dedupe'] = len(dedup_rows)

    stage_gzip_est = {
        '1_all_active_uls_fr': estimate_stage_gzip(after_fx_freq_rows, all_active_fr),
        '2_lmr_services_active_fr': estimate_stage_gzip(after_fx_freq_rows, stage_counts['2_lmr_services_active_fr']),
        '3_after_drop_fx_and_bad_freq': estimate_stage_gzip(after_fx_freq_rows),
        '4_after_individual_removal': estimate_stage_gzip(after_privacy_rows),
        '5_after_dedupe_unnormalized': estimate_stage_gzip(dedup_rows),
    }

    if out_dir.exists():
        shutil.rmtree(out_dir)
    (out_dir / 'shards').mkdir(parents=True, exist_ok=True)
    (out_dir / 'cs').mkdir(parents=True, exist_ok=True)

    cs_map_uniq = {}
    cs_conflicts = 0
    for _lo, _hi, _blk, svc, cs, ent, _st, _fips in dedup_rows:
        prev = cs_map_uniq.get(cs)
        if prev is None:
            cs_map_uniq[cs] = (svc, ent)
        elif prev != (svc, ent):
            cs_conflicts += 1
    cs_items = sorted((cs, v[0], v[1]) for cs, v in cs_map_uniq.items())
    cs_shard_specs = split_callsign_shards(cs_items)

    callsign_shards = []
    total_raw = 0
    total_gz = 0
    for idx_n, (lo_cs, hi_cs, cnt, raw_b, gz_b) in enumerate(cs_shard_specs):
        fname = f'cs/cs_{idx_n:03d}.json'
        (out_dir / fname).write_bytes(raw_b)
        total_raw += len(raw_b)
        total_gz += gz_b
        callsign_shards.append(dict(
            id=f'cs_{idx_n:03d}',
            lo=lo_cs,
            hi=hi_cs,
            file=fname,
            records=cnt,
            bytes=len(raw_b),
            gzip_bytes=gz_b,
        ))

    block_rows = [r for r in dedup_rows if r[2] == 1]
    point_rows = [r for r in dedup_rows if r[2] == 0]

    shard_specs = []
    if block_rows:
        shard_specs.extend(split_bucket_adaptive(min(r[0] for r in block_rows), max(r[1] for r in block_rows), 'block', block_rows))

    by_mhz = defaultdict(list)
    for r in point_rows:
        by_mhz[r[0] // 1_000_000].append(r)

    mhz_keys = sorted(by_mhz)
    i = 0
    while i < len(mhz_keys):
        m = mhz_keys[i]
        rows = by_mhz[m]
        lo_h, hi_h = m * 1_000_000, (m + 1) * 1_000_000 - 1
        _, gz = encode_freq_shard_v2(lo_h, hi_h, 'point', rows)
        if gz < 10 * 1024 and i + 1 < len(mhz_keys):
            grp = list(rows)
            end_m = m
            j = i + 1
            while j < len(mhz_keys) and mhz_keys[j] - m < 5:
                cand = grp + by_mhz[mhz_keys[j]]
                _, cgz = encode_freq_shard_v2(lo_h, (mhz_keys[j] + 1) * 1_000_000 - 1, 'point', cand)
                if cgz <= 150 * 1024:
                    grp = cand
                    end_m = mhz_keys[j]
                    j += 1
                else:
                    break
            shard_specs.extend(split_bucket_adaptive(lo_h, (end_m + 1) * 1_000_000 - 1, 'point', grp))
            i = j
        else:
            shard_specs.extend(split_bucket_adaptive(lo_h, hi_h, 'point', rows))
            i += 1

    index_shards = []
    for idx_n, (lo_h, hi_h, kind, cnt, raw_b, gz_b) in enumerate(shard_specs):
        fname = f'shards/{kind}_{lo_h // 1000}_{hi_h // 1000}_{idx_n:03d}.json'
        (out_dir / fname).write_bytes(raw_b)
        total_raw += len(raw_b)
        total_gz += gz_b
        index_shards.append(dict(
            id=f'{kind}_{idx_n:03d}',
            kind=kind,
            band_lo_hz=lo_h,
            band_hi_hz=hi_h,
            file=fname,
            records=cnt,
            bytes=len(raw_b),
            gzip_bytes=gz_b,
        ))

    area_map = defaultdict(lambda: defaultdict(set))
    for lo_hz, _hi, _blk, _svc, _cs, _ent, st, fips in dedup_rows:
        if st:
            area_map[st][fips or 'STATEWIDE'].add(lo_hz)

    by_area_shards = []
    by_area_raw_tot = 0
    by_area_gz_tot = 0
    area_blobs = {}
    for st, cnts in sorted(area_map.items()):
        obj = {fp: sorted(freqs) for fp, freqs in sorted(cnts.items())}
        raw_b = json.dumps(obj, separators=(',', ':')).encode('utf-8')
        gz_b = len(gzip.compress(raw_b, compresslevel=9))
        area_blobs[st] = (raw_b, gz_b)
        by_area_raw_tot += len(raw_b)
        by_area_gz_tot += gz_b

    by_area_included = by_area_gz_tot < BY_AREA_GZIP_HARD_MAX
    if by_area_included:
        (out_dir / 'by_area').mkdir(parents=True, exist_ok=True)
        for st, (raw_b, gz_b) in area_blobs.items():
            fname = f'by_area/{st}.json'
            (out_dir / fname).write_bytes(raw_b)
            total_raw += len(raw_b)
            total_gz += gz_b
            by_area_shards.append(dict(state=st, file=fname, bytes=len(raw_b), gzip_bytes=gz_b))

    manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
    lm_inputs = [
        {k: s[k] for k in ('source_id', 'publisher_last_modified', 'sha256', 'compressed_bytes')}
        for s in manifest['sources']
        if s['source_id'] in ('uls-l-LMpriv', 'uls-l-LMcomm')
    ]
    fips_sha = [
        s['sha256'] for s in manifest['sources'] if s['source_id'] == 'doc-census-county-fips-2020'
    ]

    index_obj = dict(
        v=2,
        country='US',
        scope='land_mobile_active_entities_only',
        records=len(dedup_rows),
        unique_callsigns=len(cs_items),
        freq_shard_count=len(index_shards),
        callsign_shard_count=len(callsign_shards),
        by_area_included=by_area_included,
        by_area_gzip_bytes=by_area_gz_tot,
        metadata_file='metadata.json',
        shards=index_shards,
        callsign_shards=callsign_shards,
        by_area_shards=by_area_shards,
    )
    index_raw = json.dumps(index_obj, separators=(',', ':')).encode('utf-8')
    index_gz = len(gzip.compress(index_raw, compresslevel=9))
    (out_dir / 'index.json').write_bytes(index_raw)
    total_raw += len(index_raw)
    total_gz += index_gz

    all_gz_sizes = (
        [s['gzip_bytes'] for s in index_shards]
        + [s['gzip_bytes'] for s in callsign_shards]
        + [s['gzip_bytes'] for s in by_area_shards]
        + [index_gz]
    )

    meta_obj = dict(
        generated_utc=datetime.now(timezone.utc).isoformat(),
        generator='tools/fcc_database/research/tiny_index/build_tiny_index.py',
        schema_version=2,
        license_and_attribution=(
            'FCC ULS data is U.S. Government public domain (17 U.S.C. 105). '
            'Individual/person licensees (EN entity/applicant type I, T, and person-name heuristics) '
            'and all street addresses, phones, emails, FRNs, contact names, and exact coordinates have been stripped.'
        ),
        included_radio_service_codes=sorted(LMR_SERVICE_CODES),
        inputs=lm_inputs,
        census_fips_sha256=fips_sha[0] if fips_sha else None,
        stage_counts=dict(stage_counts),
        stage_gzip_estimates=stage_gzip_est,
        freq_drop_reasons=dict(freq_drop_reasons),
        privacy_drop_by_applicant_type=dict(privacy_drop_reasons),
        fips_stats=dict(fips_stats),
        top_unmatched_counties=[{'state': k[0], 'county': k[1], 'count': v} for k, v in unmatched_counties.most_common(15)],
        callsign_conflicts=cs_conflicts,
        freq_shard_count=len(index_shards),
        callsign_shard_count=len(callsign_shards),
        by_area_shard_count=len(by_area_shards),
        total_file_count=len(index_shards) + len(callsign_shards) + len(by_area_shards) + 2,
        freq_shards_gzip_bytes=sum(s['gzip_bytes'] for s in index_shards),
        callsign_shards_gzip_bytes=sum(s['gzip_bytes'] for s in callsign_shards),
        largest_file_gzip_bytes=max(all_gz_sizes, default=0),
        by_area_included=by_area_included,
        by_area_raw_bytes=by_area_raw_tot,
        by_area_gzip_bytes=by_area_gz_tot,
        index_gzip_bytes=index_gz,
        total_raw_bytes=total_raw,
        total_gzip_bytes=total_gz,
    )
    (out_dir / 'metadata.json').write_text(json.dumps(meta_obj, indent=2) + '\n', encoding='utf-8')

    scanned_files = privacy_scan.scan_output_dir(out_dir)
    meta_obj['privacy_scan'] = dict(files_scanned=scanned_files, violations=0)
    (out_dir / 'metadata.json').write_text(json.dumps(meta_obj, indent=2) + '\n', encoding='utf-8')
    return meta_obj


def estimate_phase2_ca_au(raw_root):
    """Report-only size estimation for Canada (ISED) and Australia (ACMA) under identical rules."""
    ised_dir = raw_root / 'ca' / 'ised'
    lm_zp = next(ised_dir.glob('ised-tafl-landmobile-*/archive.zip'))
    ca_raw_rows = 0
    ca_valid = 0
    ca_non_person = 0
    ca_dedup = set()
    ca_sample = []
    with zipfile.ZipFile(lm_zp) as zf:
        csv_name = [n for n in zf.namelist() if n.lower().endswith('.csv')][0]
        with zf.open(csv_name) as f:
            b = f.read()
            if b.startswith(b'\xef\xbb\xbf'):
                b = b[3:]
            for line in b.decode('utf-8', 'replace').splitlines():
                row = next(csv.reader([line]))
                ca_raw_rows += 1
                if len(row) < 55:
                    continue
                hz, st = parse_mhz_to_hz(row[1])
                if st != 'ok':
                    continue
                ca_valid += 1
                lic = row[54].strip() if len(row) > 54 else ''
                if not lic or privacy_scan.PERSON_NAME_RE.search(lic):
                    continue
                ca_non_person += 1
                cs = row[33].strip()
                prov = row[39].strip() if len(row) > 39 else ''
                dk = (hz, cs, prov)
                if dk not in ca_dedup:
                    ca_dedup.add(dk)
                    if len(ca_sample) < 150_000:
                        ca_sample.append((hz, hz, 0, row[3].strip(), cs, lic, prov, ''))
    ca_gz_est = int(estimate_stage_gzip(ca_sample) * (len(ca_dedup) / max(1, len(ca_sample))))

    au_zp = next((raw_root / 'au' / 'acma').glob('acma-spectra-rrl-*/archive.zip'))
    au_lm_licences = {}
    au_person_clients = set()
    au_org_clients = {}
    au_site_state = {}
    with zipfile.ZipFile(au_zp) as zf:
        with zf.open('client.csv') as f:
            r = csv.DictReader(io.TextIOWrapper(f, encoding='utf-8', errors='replace'))
            for row in r:
                cno = row['CLIENT_NO'].strip()
                if row['CLIENT_TYPE_ID'].strip() == '7':
                    au_person_clients.add(cno)
                else:
                    name = row['LICENCEE'].strip()
                    if name and not privacy_scan.PERSON_NAME_RE.search(name):
                        au_org_clients[cno] = name
        with zf.open('licence.csv') as f:
            r = csv.DictReader(io.TextIOWrapper(f, encoding='utf-8', errors='replace'))
            for row in r:
                if row['STATUS_TEXT'].strip() == 'Granted' and row['SV_ID'].strip() == '3':
                    au_lm_licences[row['LICENCE_NO'].strip()] = row['CLIENT_NO'].strip()
        with zf.open('site.csv') as f:
            r = csv.DictReader(io.TextIOWrapper(f, encoding='utf-8', errors='replace'))
            for row in r:
                au_site_state[row['SITE_ID'].strip()] = (row['STATE'].strip(), row['LICENSING_AREA_ID'].strip())

        au_raw_dev = 0
        au_non_person_dev = 0
        au_dedup = set()
        au_sample = []
        with zf.open('device_details.csv') as f:
            r = csv.DictReader(io.TextIOWrapper(f, encoding='utf-8', errors='replace'))
            for row in r:
                lno = row['LICENCE_NO'].strip()
                if lno not in au_lm_licences:
                    continue
                au_raw_dev += 1
                cno = au_lm_licences[lno]
                if cno in au_person_clients or cno not in au_org_clients:
                    continue
                fs = row['FREQUENCY'].strip()
                if not fs.isdigit() or int(fs) <= 0:
                    continue
                hz = int(fs)
                au_non_person_dev += 1
                st, area = au_site_state.get(row['SITE_ID'].strip(), ('', ''))
                cs = row['CALL_SIGN'].strip() or lno
                dk = (hz, cs, st, area)
                if dk not in au_dedup:
                    au_dedup.add(dk)
                    if len(au_sample) < 150_000:
                        au_sample.append((hz, hz, 0, 'LM', cs, au_org_clients[cno], st, area))
    au_gz_est = int(estimate_stage_gzip(au_sample) * (len(au_dedup) / max(1, len(au_sample))))

    return dict(
        canada_ised_landmobile=dict(
            raw_rows=ca_raw_rows,
            valid_freq_rows=ca_valid,
            after_person_filter=ca_non_person,
            after_dedupe=len(ca_dedup),
            estimated_gzip_bytes=ca_gz_est,
            note='Measured from TAFL_LandMobile-LTAF_MobileTerrestre.zip (subset of TAFL_LTAF.zip); report-only estimate.',
        ),
        australia_acma_landmobile=dict(
            granted_lm_licences=len(au_lm_licences),
            raw_lm_device_rows=au_raw_dev,
            after_clause8_person_strip=au_non_person_dev,
            after_dedupe=len(au_dedup),
            estimated_gzip_bytes=au_gz_est,
            attribution_required='Based on Australian Communications and Media Authority information',
            note='Strips all CLIENT_TYPE_ID=7 (Person) licensees per ACMA Clause 8; report-only estimate.',
        ),
    )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--raw', type=Path, default=RAW_DEFAULT)
    p.add_argument('--out', type=Path, default=OUT_DEFAULT)
    p.add_argument('--manifest', type=Path, default=MANIFEST_DEFAULT)
    p.add_argument('--metrics-out', type=Path, default=ANALYSIS_DEFAULT / 'tiny_index_metrics.json')
    p.add_argument('--skip-phase2', action='store_true')
    a = p.parse_args()

    us_meta = build_us_landmobile(a.raw, a.out, a.manifest)
    phase2 = {} if a.skip_phase2 else estimate_phase2_ca_au(a.raw)
    result = dict(us_phase1=us_meta, phase2_estimates=phase2)
    a.metrics_out.parent.mkdir(parents=True, exist_ok=True)
    a.metrics_out.write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(f'[DONE] US files={us_meta["total_file_count"]} total_gz={us_meta["total_gzip_bytes"]:,} '
          f'largest_gz={us_meta["largest_file_gzip_bytes"]:,} by_area_included={us_meta["by_area_included"]}', flush=True)


if __name__ == '__main__':
    main()

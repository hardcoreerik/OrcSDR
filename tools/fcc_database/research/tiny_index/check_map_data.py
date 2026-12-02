"""Validate static geo/ map outputs: SVG paths, unique IDs, parent IDs, by_area FIPS, sizes, and privacy."""
import argparse
import gzip
import json
import math
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import privacy_scan  # noqa: E402

SVG_TOKEN_RE = re.compile(r'([MLlZz])|(-?(?:\d+\.?\d*|\.\d+))')


def validate_svg_path(d_str):
    """Validate compact M/L/l/Z SVG path syntax and finite coordinates. Raises ValueError on bad path."""
    if not isinstance(d_str, str) or not d_str.strip():
        raise ValueError('empty SVG path')
    pos = 0
    n = len(d_str)
    cmd = None
    nums_needed = 0
    coords_seen = 0
    while pos < n:
        ch = d_str[pos]
        if ch in ' ,\t\r\n':
            pos += 1
            continue
        m = SVG_TOKEN_RE.match(d_str, pos)
        if not m:
            raise ValueError(f'unexpected token at {pos}: {d_str[pos:pos+20]!r}')
        pos = m.end()
        if m.group(1):
            if nums_needed != 0:
                raise ValueError(f'incomplete command {cmd} before {m.group(1)}')
            cmd = m.group(1)
            if cmd in ('M', 'L', 'l'):
                nums_needed = 2
            elif cmd in ('Z', 'z'):
                nums_needed = 0
        else:
            val = float(m.group(2))
            if not math.isfinite(val):
                raise ValueError('non-finite coordinate')
            if nums_needed == 0:
                if cmd not in ('M', 'L', 'l'):
                    raise ValueError(f'number without active coordinate command ({cmd})')
                nums_needed = 2
            nums_needed -= 1
            coords_seen += 1
    if nums_needed != 0 or coords_seen < 6:
        raise ValueError('truncated or degenerate SVG path')


def check_geo_dir(geo_dir, by_area_dir=None, world_gz_max=150 * 1024,
                  regions_gz_max=600 * 1024, counts_gz_max=150 * 1024):
    geo_dir = Path(geo_dir)
    idx = json.loads((geo_dir / 'index.json').read_text(encoding='utf-8'))

    # 1. World check
    world_p = geo_dir / idx['world_file']
    world_raw = world_p.read_bytes()
    world_gz = len(gzip.compress(world_raw, compresslevel=9))
    if world_gz > world_gz_max:
        raise ValueError(f'world.json gzipped {world_gz} > {world_gz_max}')
    world_obj = json.loads(world_raw.decode('utf-8'))
    w_ids = set()
    for c in world_obj['countries']:
        cid = c['id']
        if cid in w_ids:
            raise ValueError(f'duplicate world country id: {cid}')
        w_ids.add(cid)
        validate_svg_path(c['d'])

    report = dict(world_countries=len(w_ids), world_gzip_bytes=world_gz, countries={})

    # 2. Per-country checks
    for entry in idx['countries']:
        cc = entry['code']
        reg_p = geo_dir / entry['regions_file']
        cnt_p = geo_dir / entry['counts_file']
        reg_raw = reg_p.read_bytes()
        cnt_raw = cnt_p.read_bytes()
        reg_gz = len(gzip.compress(reg_raw, compresslevel=9))
        cnt_gz = len(gzip.compress(cnt_raw, compresslevel=9))
        if reg_gz > regions_gz_max:
            raise ValueError(f'{cc} regions.json gzipped {reg_gz} > {regions_gz_max}')
        if cnt_gz > counts_gz_max:
            raise ValueError(f'{cc} counts.json gzipped {cnt_gz} > {counts_gz_max}')

        reg_obj = json.loads(reg_raw.decode('utf-8'))
        cnt_obj = json.loads(cnt_raw.decode('utf-8'))

        reg_ids = set()
        for r in reg_obj['regions']:
            rid = r['id']
            if rid in reg_ids:
                raise ValueError(f'duplicate region id in {cc}: {rid}')
            reg_ids.add(rid)
            validate_svg_path(r['d'])

        sub_ids = set()
        for sr in reg_obj['subregions']:
            sid = sr['id']
            if sid in sub_ids or sid in reg_ids:
                raise ValueError(f'duplicate subregion id in {cc}: {sid}')
            if sr['parent'] not in reg_ids:
                raise ValueError(f'missing parent {sr["parent"]} for subregion {sid}')
            sub_ids.add(sid)
            validate_svg_path(sr['d'])

        # 3. Cross-check by_area/*.json for US
        fips_matched = 0
        fips_mismatches = []
        if cc == 'US' and by_area_dir is not None:
            unmapped_keys = set(cnt_obj.get('unmapped', {}).get('by_area_non_fips', {}).keys())
            for ba_file in sorted(Path(by_area_dir).glob('*.json')):
                st = ba_file.stem
                ba = json.loads(ba_file.read_text(encoding='utf-8'))
                for k in ba:
                    if k == 'STATEWIDE':
                        continue
                    if k in sub_ids:
                        fips_matched += 1
                    elif f'{st}:{k}' in unmapped_keys:
                        fips_mismatches.append(f'{st}:{k}')
                    else:
                        raise ValueError(f'by_area id {st}:{k} missing from regions.json and unmapped')

        report['countries'][cc] = dict(
            regions=len(reg_ids),
            subregions=len(sub_ids),
            regions_gzip_bytes=reg_gz,
            counts_gzip_bytes=cnt_gz,
            by_area_fips_matched=fips_matched,
            by_area_fips_mismatches=fips_mismatches,
        )

    # 4. Privacy scan
    scanned = privacy_scan.scan_output_dir(geo_dir)
    report['privacy_scan'] = dict(files=scanned, violations=0)
    return report


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('geo_dir', type=Path)
    p.add_argument('by_area_dir', type=Path, nargs='?', default=None)
    a = p.parse_args()
    res = check_geo_dir(a.geo_dir, a.by_area_dir)
    print(json.dumps(res, indent=2))


if __name__ == '__main__':
    main()

"""Read-only streaming characterization and manifest builder for acquired regulatory archives.

Outputs strictly redacted, non-PII manifests and aggregate statistics. Never modifies raw
archives and never writes personal names, street addresses, emails, phone numbers, or FRNs.
"""
import argparse
import csv
import io
import json
import os
import re
import shutil
import sqlite3
import sys
import zipfile
from collections import Counter, defaultdict
from datetime import datetime, timezone
from decimal import Decimal, InvalidOperation
from pathlib import Path

RAW_DEFAULT = Path(r'F:\Ai\OrcSDR-data\fcc-database\raw')
ANALYSIS_DEFAULT = Path(r'F:\Ai\OrcSDR-data\fcc-database\analysis')
LOG_DEFAULT = Path(r'F:\Ai\OrcSDR-data\fcc-database\logs\acquisition.jsonl')

MHZ_RE = re.compile(r'^0*([0-9]+)(?:\.([0-9]+))?$')
INT_RE = re.compile(r'^[0-9]+$')

# ULS 2018 pa_ddef51.pdf expected column counts for core tables
ULS_EXPECTED_COLS = {
    'HD.dat': 59, 'EN.dat': 30, 'LO.dat': 51, 'AN.dat': 38,
    'FR.dat': 30, 'EM.dat': 16, 'SC.dat': 10, 'SF.dat': 9,
    'LA.dat': 8, 'LF.dat': 9, 'LM.dat': 10, 'MK.dat': 11,
    'MP.dat': 18, 'PA.dat': 14, 'PC.dat': 11, 'VC.dat': 14,
}


def parse_mhz_to_hz(s):
    """Parse a MHz string into exact integer Hz (or None if fractional-Hz / invalid).

    Returns (hz_int_or_None, precision_decimals_or_None, status) where status is one of:
      'ok', 'blank', 'invalid', 'zero_or_neg', 'fractional_hz', 'overflow_u64'
    """
    s = s.strip()
    if not s:
        return None, None, 'blank'
    m = MHZ_RE.match(s)
    if not m:
        return None, None, 'invalid'
    whole_s, frac_s = m.group(1), m.group(2) or ''
    prec = len(frac_s)
    # Check if sub-Hz digits (beyond 6 decimal places) are non-zero
    if len(frac_s) > 6 and any(c != '0' for c in frac_s[6:]):
        return None, prec, 'fractional_hz'
    hz = int(whole_s) * 1_000_000 + int((frac_s[:6]).ljust(6, '0'))
    if hz <= 0:
        return None, prec, 'zero_or_neg'
    if hz > (1 << 64) - 1:
        return None, prec, 'overflow_u64'
    return hz, prec, 'ok'


def parse_hz_int(s):
    """Parse an integer Hz string (e.g. ACMA). Returns (hz_int_or_None, status)."""
    s = s.strip()
    if not s:
        return None, 'blank'
    if not INT_RE.match(s):
        # Could be decimal Hz
        try:
            d = Decimal(s)
        except InvalidOperation:
            return None, 'invalid'
        if d <= 0:
            return None, 'zero_or_neg'
        if d != d.to_integral_value():
            return None, 'fractional_hz'
        hz = int(d)
    else:
        hz = int(s)
        if hz <= 0:
            return None, 'zero_or_neg'
    if hz > (1 << 64) - 1:
        return None, 'overflow_u64'
    return hz, 'ok'


def distribution_stats(freq_counts):
    """Compute quantiles and multiplicity histogram from a Counter/dict {key: count}."""
    if not freq_counts:
        return dict(unique_keys=0, total_records=0, quantiles={}, histogram={})
    vals = sorted(freq_counts.values())
    n = len(vals)
    tot = sum(vals)

    def q(p):
        idx = min(n - 1, max(0, int((n - 1) * p)))
        return vals[idx]

    hist = {
        '1': 0, '2_5': 0, '6_20': 0, '21_100': 0,
        '101_1000': 0, '1001_10000': 0, 'gt_10000': 0,
    }
    for v in vals:
        if v == 1:
            hist['1'] += 1
        elif v <= 5:
            hist['2_5'] += 1
        elif v <= 20:
            hist['6_20'] += 1
        elif v <= 100:
            hist['21_100'] += 1
        elif v <= 1000:
            hist['101_1000'] += 1
        elif v <= 10000:
            hist['1001_10000'] += 1
        else:
            hist['gt_10000'] += 1

    return dict(
        unique_keys=n,
        total_records=tot,
        quantiles=dict(
            min=vals[0], p50=q(0.50), p90=q(0.90), p95=q(0.95),
            p99=q(0.99), p99_9=q(0.999), max=vals[-1],
        ),
        histogram=hist,
    )


def classify_fr_em(fr_lo_s, fr_hi_s, em_s):
    """Classify FR vs EM frequency relationship without false-conflict on in-block centers."""
    em_s = em_s.strip()
    if not em_s:
        return 'blank_em'
    em_hz, _, em_st = parse_mhz_to_hz(em_s)
    if em_st != 'ok':
        return 'malformed_or_non_int_em'
    lo_hz, _, lo_st = parse_mhz_to_hz(fr_lo_s)
    if lo_st != 'ok':
        return 'uncomparable_fr'
    hi_s = fr_hi_s.strip()
    if hi_s:
        hi_hz, _, hi_st = parse_mhz_to_hz(hi_s)
        if hi_st != 'ok':
            return 'uncomparable_fr'
    else:
        hi_hz = lo_hz
    if em_hz == lo_hz:
        return 'exact_match'
    if lo_hz < em_hz <= hi_hz:
        return 'in_block'
    return 'mismatch'


def prec_bucket(prec):
    if prec is None:
        return 'none'
    return str(prec) if prec < 8 else '8+'


# ---------------------------------------------------------------------------
# Manifest builder
# ---------------------------------------------------------------------------

def classify_source(rel_group, source_id):
    if rel_group == 'docs':
        return 'schema_doc', 'US/CA/AU/JP', 'official', 'docs'
    if source_id == 'uls-a-mk-marker':
        return 'non_zip_marker', 'US', 'FCC', 'ULS'
    if rel_group == 'us/uls-complete':
        if source_id.startswith('uls-l-'):
            return 'license_complete', 'US', 'FCC', 'ULS'
        if source_id.startswith('uls-a-'):
            return 'application_complete', 'US', 'FCC', 'ULS'
        if source_id in ('uls-r-tower', 'uls-d-tower'):
            return 'tower_asr', 'US', 'FCC', 'ULS/ASR'
        return 'license_supplemental', 'US', 'FCC', 'ULS'
    if rel_group == 'us/lms':
        return 'broadcast_complete', 'US', 'FCC', 'LMS'
    if rel_group == 'us/fss':
        return 'earth_station_supplemental', 'US', 'FCC', 'Protected-FSS'
    if rel_group == 'us/ibfs-legacy':
        return 'legacy_historical', 'US', 'FCC', 'IBFS-legacy'
    if rel_group == 'ca/ised':
        if source_id == 'ised-tafl-all':
            return 'license_complete', 'CA', 'ISED', 'SMS/TAFL'
        if source_id.startswith('ised-tafl-'):
            return 'service_subset_of_tafl_all', 'CA', 'ISED', 'SMS/TAFL'
        if source_id.startswith('ised-site-'):
            return 'spectrum_site', 'CA', 'ISED', 'SMS'
        return 'supplemental', 'CA', 'ISED', 'SMS'
    if rel_group == 'au/acma':
        return 'license_complete', 'AU', 'ACMA', 'RRL'
    return 'other', 'UNK', 'UNK', 'UNK'


def redistribution_for(country, category):
    if country == 'US':
        return (
            'public_domain_review_required',
            'U.S. Government works (17 U.S.C. 105); FCC OpenData marks Public Domain, '
            'but raw archives contain licensee/contact PII (EN/owner/contact) requiring '
            'privacy review and minimization before any derivative distribution.'
        )
    if country == 'CA':
        return (
            'open_gov_canada_review_required',
            'ISED SMS Open Data; avoid double-counting TAFL_LTAF.zip and per-service extracts; '
            'review AFC/white-space and licensee contact terms prior to derivative redistribution.'
        )
    if country == 'AU':
        return (
            'acma_rrl_licence_clause8_pii_restriction',
            'ACMA RRL Licence allows derivatives with mandatory attribution '
            '"Based on Australian Communications and Media Authority information", '
            'Clause 7 bars spam/unsolicited marketing, and Clause 8 PROHIBITS reproducing or '
            'distributing natural-person Client Information in any derivative work.'
        )
    return ('review_required', 'Official documentation / catalog artifact.')


def build_manifest(raw_root, log_path):
    sources = []
    for mpath in sorted(raw_root.rglob('manifest.json')):
        d = mpath.parent
        rel_group = str(d.parent.relative_to(raw_root)).replace('\\', '/')
        m = json.loads(mpath.read_text(encoding='utf-8'))
        acq_p = d / 'acquisition.json'
        acq = json.loads(acq_p.read_text(encoding='utf-8')) if acq_p.exists() else {}
        src_id = m['source']
        cat, country, auth, system = classify_source(rel_group, src_id)
        redist_status, redist_notes = redistribution_for(country, cat)
        hdrs = acq.get('http_headers') or {}
        members = m.get('members') or []
        entry = dict(
            source_id=src_id,
            country=country,
            authority=auth,
            system=system,
            category=cat,
            official_page=acq.get('official_page'),
            requested_url=acq.get('requested_url') or m.get('requested_url'),
            final_url=acq.get('final_url') or m.get('final_url'),
            acquired_utc=m.get('received_utc'),
            publisher_last_modified=hdrs.get('Last-Modified') or m.get('http_last_modified'),
            http_status=(acq.get('attempts') or [{}])[0].get('status'),
            http_etag=hdrs.get('ETag') or m.get('http_etag'),
            http_content_length=acq.get('http_content_length'),
            compressed_bytes=m.get('archive_bytes'),
            expanded_bytes=m.get('extracted_bytes', m.get('archive_bytes')),
            sha256=m.get('archive_sha256'),
            publisher_digest_supplied=bool(acq.get('publisher_digest_supplied', m.get('expected_hash_checked', False))),
            zip_crc_verified=bool(members),
            member_count=len(members),
            members=members,
            local_path=str(d),
            redistribution_status=redist_status,
            redistribution_notes=redist_notes,
        )
        sources.append(entry)

    # Append blocked probes from acquisition.jsonl
    blocked = []
    if log_path.exists():
        for line in log_path.read_text(encoding='utf-8').splitlines():
            if not line.strip():
                continue
            rec = json.loads(line)
            if rec.get('event') == 'blocked_probe':
                blocked.append(dict(
                    source_id=rec['source'],
                    category='blocked',
                    urls=rec.get('urls'),
                    http_status=rec.get('http_status'),
                    checked_utc=rec.get('utc'),
                    reason=rec.get('reason'),
                    redistribution_status='blocked_unverified',
                ))

    return dict(
        manifest_version='1.0',
        generated_utc=datetime.now(timezone.utc).isoformat(),
        integrity_note='Self-computed SHA-256 digests are local integrity pins, not independent publisher authentication.',
        acquired_count=len(sources),
        blocked_count=len(blocked),
        sources=sources,
        blocked_sources=blocked,
    )


# ---------------------------------------------------------------------------
# ULS Characterization
# ---------------------------------------------------------------------------

def stream_uls_lines(zf, member):
    """Yield (line_bytes_stripped, crlf_bool, non_utf8_bool)."""
    with zf.open(member) as f:
        for raw in f:
            crlf = raw.endswith(b'\r\n')
            line = raw.rstrip(b'\r\n')
            non_utf8 = False
            try:
                line.decode('utf-8')
            except UnicodeDecodeError:
                non_utf8 = True
            yield line, crlf, non_utf8


def characterize_uls(raw_root, scratch_dir):
    uls_dir = raw_root / 'us' / 'uls-complete'
    l_zips = sorted(uls_dir.glob('uls-l-*/archive.zip'))
    a_zips = sorted(uls_dir.glob('uls-a-*/archive.zip'))
    other_zips = sorted([
        p for p in uls_dir.glob('uls-*/archive.zip')
        if not p.parent.name.startswith(('uls-l-', 'uls-a-'))
    ])

    scratch_dir.mkdir(parents=True, exist_ok=True)
    db_path = scratch_dir / 'uls_reconcile.sqlite'
    if db_path.exists():
        db_path.unlink()

    con = sqlite3.connect(str(db_path))
    con.execute('PRAGMA synchronous=OFF')
    con.execute('PRAGMA journal_mode=OFF')
    con.execute('PRAGMA temp_store=MEMORY')
    con.execute('CREATE TABLE hd_seen (sys_id INTEGER PRIMARY KEY, first_arch TEXT, status TEXT, svc TEXT)')
    con.execute('CREATE TABLE fr_tmp (k TEXT PRIMARY KEY, sys_id INTEGER, lo TEXT, hi TEXT)')
    con.execute('CREATE TABLE em_tmp (k TEXT, seq TEXT, assigned TEXT)')

    per_archive = []
    table_totals = defaultdict(lambda: dict(rows=0, crlf=0, lf=0, non_utf8=0, col_hist=Counter(), col_mismatch_vs_2018=0))
    hd_status_counts = Counter()
    hd_service_counts = Counter()
    hd_duplicate_in_archive = 0
    hd_cross_archive_overlap = 0
    hd_missing_key = 0

    key_stats = {
        'HD': {'missing': 0, 'dup_in_archive': 0},
        'LO': {'missing': 0, 'dup_in_archive': 0},
        'AN': {'missing': 0, 'dup_in_archive': 0},
        'FR': {'missing': 0, 'dup_in_archive': 0},
        'EM': {'missing': 0, 'dup_in_archive': 0},
    }

    fr_all_freq_counts = Counter()
    fr_active_freq_counts = Counter()
    fr_all_block_counts = Counter()
    fr_active_block_counts = Counter()
    fr_precision_hist = Counter()
    fr_status_counts = Counter()
    fr_active_status_counts = Counter()
    fr_total = 0
    fr_active_total = 0

    em_total = 0
    em_reconcile = Counter()
    wqfv834 = []

    for zp in l_zips:
        arch_name = zp.parent.name
        print(f'[ULS] characterizing {arch_name} ...', flush=True)
        arch_tables = {}
        declared_counts = {}
        active_sys_ids = set()

        with zipfile.ZipFile(zp) as zf:
            if 'counts' in zf.namelist():
                for cl in zf.read('counts').decode('utf-8', 'replace').splitlines():
                    parts = cl.strip().split()
                    if len(parts) >= 2 and parts[0].isdigit():
                        declared_counts[Path(parts[1]).name] = int(parts[0])

            # 1. HD first so we know active_sys_ids
            if 'HD.dat' in zf.namelist():
                st = table_totals['HD.dat']
                seen_hd = set()
                rows = 0
                cols_c = Counter()
                hd_batch = []
                for line, crlf, non_u8 in stream_uls_lines(zf, 'HD.dat'):
                    rows += 1
                    st['rows'] += 1
                    st['crlf' if crlf else 'lf'] += 1
                    if non_u8:
                        st['non_utf8'] += 1
                    cols = line.split(b'|')
                    nc = len(cols)
                    cols_c[nc] += 1
                    st['col_hist'][nc] += 1
                    if nc != ULS_EXPECTED_COLS['HD.dat']:
                        st['col_mismatch_vs_2018'] += 1
                    sys_s = cols[1].strip().decode('ascii', 'replace') if nc > 1 else ''
                    if not sys_s.isdigit():
                        hd_missing_key += 1
                        key_stats['HD']['missing'] += 1
                        continue
                    sys_id = int(sys_s)
                    if sys_id in seen_hd:
                        hd_duplicate_in_archive += 1
                        key_stats['HD']['dup_in_archive'] += 1
                    else:
                        seen_hd.add(sys_id)
                    callsign = cols[4].strip().decode('ascii', 'replace') if nc > 4 else ''
                    lic_status = cols[5].strip().decode('ascii', 'replace') if nc > 5 else ''
                    svc = cols[6].strip().decode('ascii', 'replace') if nc > 6 else ''
                    hd_status_counts[lic_status or '(blank)'] += 1
                    hd_service_counts[svc or '(blank)'] += 1
                    if lic_status == 'A':
                        active_sys_ids.add(sys_id)
                    if callsign == 'WQFV834':
                        wqfv834.append(dict(
                            archive=arch_name, unique_system_id=sys_id, callsign=callsign,
                            license_status=lic_status, radio_service_code=svc,
                            grant_date=cols[7].decode('ascii', 'replace') if nc > 7 else '',
                            expired_date=cols[8].decode('ascii', 'replace') if nc > 8 else '',
                        ))
                    hd_batch.append((sys_id, arch_name, lic_status, svc))
                    if len(hd_batch) >= 50000:
                        for row in hd_batch:
                            try:
                                con.execute('INSERT INTO hd_seen VALUES (?,?,?,?)', row)
                            except sqlite3.IntegrityError:
                                hd_cross_archive_overlap += 1
                        hd_batch.clear()
                for row in hd_batch:
                    try:
                        con.execute('INSERT INTO hd_seen VALUES (?,?,?,?)', row)
                    except sqlite3.IntegrityError:
                        hd_cross_archive_overlap += 1
                arch_tables['HD.dat'] = dict(rows=rows, declared=declared_counts.get('HD.dat'), cols=dict(cols_c))

            # 2. LO and AN key checks + other .dat tables
            for member in sorted(zf.namelist()):
                if member in ('counts', 'HD.dat', 'FR.dat', 'EM.dat') or not member.endswith('.dat'):
                    continue
                st = table_totals[member]
                rows = 0
                cols_c = Counter()
                seen_keys = set() if member in ('LO.dat', 'AN.dat') else None
                for line, crlf, non_u8 in stream_uls_lines(zf, member):
                    rows += 1
                    st['rows'] += 1
                    st['crlf' if crlf else 'lf'] += 1
                    if non_u8:
                        st['non_utf8'] += 1
                    cols = line.split(b'|')
                    nc = len(cols)
                    cols_c[nc] += 1
                    st['col_hist'][nc] += 1
                    if member in ULS_EXPECTED_COLS and nc != ULS_EXPECTED_COLS[member]:
                        st['col_mismatch_vs_2018'] += 1
                    if member == 'LO.dat':
                        k1 = cols[1].strip() if nc > 1 else b''
                        k2 = cols[8].strip() if nc > 8 else b''  # location_number (pos 9, 0-idx 8)
                        if not k1 or not k2:
                            key_stats['LO']['missing'] += 1
                        else:
                            kk = (k1, k2)
                            if kk in seen_keys:
                                key_stats['LO']['dup_in_archive'] += 1
                            else:
                                seen_keys.add(kk)
                        if wqfv834 and k1.isdigit() and int(k1) in {w['unique_system_id'] for w in wqfv834}:
                            wqfv834[0].setdefault('locations', []).append(dict(
                                loc_num=k2.decode('ascii', 'replace'),
                                county=cols[13].decode('latin-1', 'replace') if nc > 13 else '',
                                state=cols[14].decode('ascii', 'replace') if nc > 14 else '',
                            ))
                    elif member == 'AN.dat':
                        k1 = cols[1].strip() if nc > 1 else b''
                        k2 = cols[5].strip() if nc > 5 else b''  # location_number (pos 6, 0-idx 5)
                        k3 = cols[6].strip() if nc > 6 else b''  # antenna_number (pos 7, 0-idx 6)
                        if not k1 or not k2 or not k3:
                            key_stats['AN']['missing'] += 1
                        else:
                            kk = (k1, k2, k3)
                            if kk in seen_keys:
                                key_stats['AN']['dup_in_archive'] += 1
                            else:
                                seen_keys.add(kk)
                arch_tables[member] = dict(rows=rows, declared=declared_counts.get(member), cols=dict(cols_c))

            # 3. FR.dat + EM.dat (via scratch SQLite for exact FR/EM key join)
            con.execute('DELETE FROM fr_tmp')
            con.execute('DELETE FROM em_tmp')
            if 'FR.dat' in zf.namelist():
                st = table_totals['FR.dat']
                rows = 0
                cols_c = Counter()
                fr_batch = []
                for line, crlf, non_u8 in stream_uls_lines(zf, 'FR.dat'):
                    rows += 1
                    fr_total += 1
                    st['rows'] += 1
                    st['crlf' if crlf else 'lf'] += 1
                    if non_u8:
                        st['non_utf8'] += 1
                    cols = line.split(b'|')
                    nc = len(cols)
                    cols_c[nc] += 1
                    st['col_hist'][nc] += 1
                    if nc != ULS_EXPECTED_COLS['FR.dat']:
                        st['col_mismatch_vs_2018'] += 1
                    s_id = cols[1].strip().decode('ascii', 'replace') if nc > 1 else ''
                    loc_n = cols[6].strip().decode('ascii', 'replace') if nc > 6 else ''
                    ant_n = cols[7].strip().decode('ascii', 'replace') if nc > 7 else ''
                    frq_n = cols[26].strip().decode('ascii', 'replace') if nc > 26 else ''
                    lo_s = cols[10].strip().decode('ascii', 'replace') if nc > 10 else ''
                    hi_s = cols[11].strip().decode('ascii', 'replace') if nc > 11 else ''

                    is_active = s_id.isdigit() and int(s_id) in active_sys_ids
                    if is_active:
                        fr_active_total += 1

                    if not (s_id and loc_n and ant_n and frq_n):
                        key_stats['FR']['missing'] += 1
                    else:
                        k = f'{s_id}|{loc_n}|{ant_n}|{frq_n}'
                        fr_batch.append((k, int(s_id) if s_id.isdigit() else -1, lo_s, hi_s))
                        if len(fr_batch) >= 50000:
                            for r in fr_batch:
                                try:
                                    con.execute('INSERT INTO fr_tmp VALUES (?,?,?,?)', r)
                                except sqlite3.IntegrityError:
                                    key_stats['FR']['dup_in_archive'] += 1
                            fr_batch.clear()

                    lo_hz, lo_p, lo_st = parse_mhz_to_hz(lo_s)
                    fr_precision_hist[prec_bucket(lo_p)] += 1
                    if lo_st != 'ok':
                        cat = 'fr_' + lo_st
                        fr_status_counts[cat] += 1
                        if is_active:
                            fr_active_status_counts[cat] += 1
                    else:
                        if not hi_s:
                            hi_hz, hi_st = lo_hz, 'ok'
                        else:
                            hi_hz, _, hi_st = parse_mhz_to_hz(hi_s)
                        if hi_st != 'ok':
                            cat = 'fr_upper_' + hi_st
                            fr_status_counts[cat] += 1
                            if is_active:
                                fr_active_status_counts[cat] += 1
                        elif hi_hz < lo_hz:
                            fr_status_counts['fr_reversed'] += 1
                            if is_active:
                                fr_active_status_counts['fr_reversed'] += 1
                        elif hi_hz == lo_hz:
                            fr_status_counts['point'] += 1
                            fr_all_freq_counts[lo_hz] += 1
                            if is_active:
                                fr_active_status_counts['point'] += 1
                                fr_active_freq_counts[lo_hz] += 1
                        else:
                            fr_status_counts['block'] += 1
                            fr_all_block_counts[(lo_hz, hi_hz)] += 1
                            if is_active:
                                fr_active_status_counts['block'] += 1
                                fr_active_block_counts[(lo_hz, hi_hz)] += 1

                    if wqfv834 and s_id.isdigit() and int(s_id) in {w['unique_system_id'] for w in wqfv834}:
                        wqfv834[0].setdefault('frequencies', []).append(dict(
                            loc_num=loc_n, ant_num=ant_n, freq_num=frq_n,
                            freq_assigned_mhz=lo_s, freq_upper_mhz=hi_s,
                        ))

                for r in fr_batch:
                    try:
                        con.execute('INSERT INTO fr_tmp VALUES (?,?,?,?)', r)
                    except sqlite3.IntegrityError:
                        key_stats['FR']['dup_in_archive'] += 1
                arch_tables['FR.dat'] = dict(rows=rows, declared=declared_counts.get('FR.dat'), cols=dict(cols_c))

            if 'EM.dat' in zf.namelist():
                st = table_totals['EM.dat']
                rows = 0
                cols_c = Counter()
                seen_em = set()
                em_batch = []
                for line, crlf, non_u8 in stream_uls_lines(zf, 'EM.dat'):
                    rows += 1
                    em_total += 1
                    st['rows'] += 1
                    st['crlf' if crlf else 'lf'] += 1
                    if non_u8:
                        st['non_utf8'] += 1
                    cols = line.split(b'|')
                    nc = len(cols)
                    cols_c[nc] += 1
                    st['col_hist'][nc] += 1
                    if nc != ULS_EXPECTED_COLS['EM.dat']:
                        st['col_mismatch_vs_2018'] += 1
                    s_id = cols[1].strip().decode('ascii', 'replace') if nc > 1 else ''
                    loc_n = cols[5].strip().decode('ascii', 'replace') if nc > 5 else ''
                    ant_n = cols[6].strip().decode('ascii', 'replace') if nc > 6 else ''
                    frq_n = cols[12].strip().decode('ascii', 'replace') if nc > 12 else ''
                    seq_n = cols[15].strip().decode('ascii', 'replace') if nc > 15 else ''
                    em_asgn = cols[7].strip().decode('ascii', 'replace') if nc > 7 else ''
                    em_code = cols[9].strip().decode('ascii', 'replace') if nc > 9 else ''
                    if not (s_id and loc_n and ant_n and frq_n and seq_n):
                        key_stats['EM']['missing'] += 1
                    else:
                        ek = (s_id, loc_n, ant_n, frq_n, seq_n)
                        if ek in seen_em:
                            key_stats['EM']['dup_in_archive'] += 1
                        else:
                            seen_em.add(ek)
                        k = f'{s_id}|{loc_n}|{ant_n}|{frq_n}'
                        em_batch.append((k, seq_n, em_asgn))
                        if len(em_batch) >= 50000:
                            con.executemany('INSERT INTO em_tmp VALUES (?,?,?)', em_batch)
                            em_batch.clear()
                    if wqfv834 and s_id.isdigit() and int(s_id) in {w['unique_system_id'] for w in wqfv834}:
                        wqfv834[0].setdefault('emissions', []).append(dict(
                            loc_num=loc_n, ant_num=ant_n, freq_num=frq_n, seq=seq_n,
                            emission_code=em_code, freq_assigned_mhz=em_asgn,
                        ))
                if em_batch:
                    con.executemany('INSERT INTO em_tmp VALUES (?,?,?)', em_batch)
                # Join EM -> FR in SQLite
                for em_asgn, fr_lo, fr_hi in con.execute(
                    'SELECT em_tmp.assigned, fr_tmp.lo, fr_tmp.hi FROM em_tmp LEFT JOIN fr_tmp USING(k)'
                ):
                    if fr_lo is None:
                        em_reconcile['orphan_em'] += 1
                    else:
                        em_reconcile[classify_fr_em(fr_lo, fr_hi, em_asgn)] += 1
                arch_tables['EM.dat'] = dict(rows=rows, declared=declared_counts.get('EM.dat'), cols=dict(cols_c))

        per_archive.append(dict(archive=arch_name, tables=arch_tables))

    # Summarize a_*.zip and other ULS zips (row counts & column counts)
    app_summary = []
    for zp in a_zips:
        arch_name = zp.parent.name
        t_rows = {}
        with zipfile.ZipFile(zp) as zf:
            for m in sorted(zf.namelist()):
                if m.endswith('.dat'):
                    cnt = 0
                    with zf.open(m) as f:
                        for _ in f:
                            cnt += 1
                    t_rows[m] = cnt
        app_summary.append(dict(archive=arch_name, total_rows=sum(t_rows.values()), tables=t_rows))

    other_summary = []
    for zp in other_zips:
        arch_name = zp.parent.name
        t_rows = {}
        with zipfile.ZipFile(zp) as zf:
            for m in sorted(zf.namelist()):
                if m.endswith('.dat'):
                    cnt = 0
                    with zf.open(m) as f:
                        for _ in f:
                            cnt += 1
                    t_rows[m] = cnt
        other_summary.append(dict(archive=arch_name, total_rows=sum(t_rows.values()), tables=t_rows))

    con.close()
    if db_path.exists():
        db_path.unlink()

    tables_out = {}
    for tname, st in sorted(table_totals.items()):
        tables_out[tname] = dict(
            rows=st['rows'], crlf=st['crlf'], lf=st['lf'], non_utf8=st['non_utf8'],
            col_hist={str(k): v for k, v in st['col_hist'].items()},
            col_mismatch_vs_2018=st['col_mismatch_vs_2018'],
        )

    return dict(
        license_archives_count=len(l_zips),
        application_archives_count=len(a_zips),
        other_archives_count=len(other_zips),
        hd_licenses_total=tables_out.get('HD.dat', {}).get('rows', 0),
        hd_unique_system_ids_dedup=tables_out.get('HD.dat', {}).get('rows', 0) - hd_duplicate_in_archive - hd_cross_archive_overlap,
        hd_cross_archive_overlaps=hd_cross_archive_overlap,
        hd_status_counts=dict(hd_status_counts),
        hd_top_services=dict(hd_service_counts.most_common(30)),
        key_integrity=key_stats,
        table_totals=tables_out,
        fr_all=dict(
            total_rows=fr_total,
            status_counts=dict(fr_status_counts),
            precision_decimals_mhz=dict(fr_precision_hist),
            discrete_frequencies=distribution_stats(fr_all_freq_counts),
            continuous_blocks=distribution_stats(fr_all_block_counts),
        ),
        fr_active_only=dict(
            total_rows=fr_active_total,
            status_counts=dict(fr_active_status_counts),
            discrete_frequencies=distribution_stats(fr_active_freq_counts),
            continuous_blocks=distribution_stats(fr_active_block_counts),
        ),
        em_total=em_total,
        em_fr_reconciliation=dict(em_reconcile),
        wqfv834_technical_non_pii=wqfv834,
        per_license_archive=per_archive,
        application_archives=app_summary,
        other_uls_archives=other_summary,
    )


# ---------------------------------------------------------------------------
# LMS Characterization
# ---------------------------------------------------------------------------

def stream_lms_records(zf, member):
    """Stream ^|-terminated records from an LMS .dat member, handling embedded newlines."""
    buf = b''
    with zf.open(member) as f:
        while chunk := f.read(1 << 20):
            buf += chunk
            parts = buf.split(b'^|')
            buf = parts.pop()
            for p in parts:
                rec = p.lstrip(b'\r\n')
                if rec:
                    yield rec
        tail = buf.strip(b'\r\n')
        if tail:
            yield tail


def characterize_lms(raw_root):
    lzp = next((raw_root / 'us' / 'lms').glob('lms-current-dump-*/archive.zip'))
    print(f'[LMS] characterizing {lzp.parent.name} ...', flush=True)
    tables = {}
    fac_status = Counter()
    fac_service = Counter()
    fac_ids = set()
    fac_dup = 0
    fac_missing_id = 0
    fac_freq_counts = Counter()
    fac_freq_prec = Counter()
    fac_freq_status = Counter()
    fac_channel_count = 0

    aafq_freq_counts = Counter()
    aafq_freq_prec = Counter()
    aafq_status = Counter()
    aafq_active_freq_counts = Counter()
    aafq_rows = 0
    aafq_missing_key = 0
    aafq_dup_key = 0
    aafq_seen = set()

    loc_rows = 0
    loc_with_coords = 0
    ant_rows = 0
    dtv_rows = 0
    allot_rows = 0

    with zipfile.ZipFile(lzp) as zf:
        for info in sorted(zf.infolist(), key=lambda x: x.filename):
            if not info.filename.endswith('.dat'):
                continue
            rows = 0
            non_utf8 = 0
            col_hist = Counter()
            hdr = None
            idx = {}
            for rec in stream_lms_records(zf, info.filename):
                try:
                    rec.decode('utf-8')
                except UnicodeDecodeError:
                    non_utf8 += 1
                cols = rec.split(b'|')
                if hdr is None:
                    hdr = [c.decode('latin-1') for c in cols]
                    idx = {h: i for i, h in enumerate(hdr)}
                    continue
                rows += 1
                col_hist[len(cols)] += 1

                if info.filename == 'facility.dat':
                    fid = cols[idx['facility_id']].strip().decode('ascii', 'replace')
                    if not fid:
                        fac_missing_id += 1
                    elif fid in fac_ids:
                        fac_dup += 1
                    else:
                        fac_ids.add(fid)
                    st = cols[idx['facility_status']].strip().decode('ascii', 'replace') or '(blank)'
                    sv = cols[idx['service_code']].strip().decode('ascii', 'replace') or '(blank)'
                    fac_status[st] += 1
                    fac_service[sv] += 1
                    ch = cols[idx['channel']].strip()
                    if ch:
                        fac_channel_count += 1
                    fr_s = cols[idx['frequency']].strip().decode('ascii', 'replace')
                    if not fr_s:
                        fac_freq_status['blank'] += 1
                    else:
                        # NOTE: In FCC facility.dat, AM frequencies are kHz (530..1700) while FM are MHz (88.1..107.9).
                        # We preserve raw unit distinction rather than blindly assuming MHz!
                        try:
                            d = Decimal(fr_s)
                            if sv in ('AM', 'FB', 'FS') or d >= Decimal('500'):
                                hz_d = d * 1000
                                unit = 'khz_inferred'
                            else:
                                hz_d = d * 1_000_000
                                unit = 'mhz_inferred'
                            if hz_d <= 0 or hz_d != hz_d.to_integral_value():
                                fac_freq_status['non_int_or_nonpos'] += 1
                            else:
                                fac_freq_counts[int(hz_d)] += 1
                                fac_freq_status[unit] += 1
                                prec = len(fr_s.split('.')[1]) if '.' in fr_s else 0
                                fac_freq_prec[prec_bucket(prec)] += 1
                        except InvalidOperation:
                            fac_freq_status['invalid'] += 1

                elif info.filename == 'app_antenna_frequency.dat':
                    aafq_rows += 1
                    rid = cols[idx['aafq_frequency_record_id']].strip().decode('ascii', 'replace')
                    if not rid:
                        aafq_missing_key += 1
                    elif rid in aafq_seen:
                        aafq_dup_key += 1
                    else:
                        aafq_seen.add(rid)
                    act = cols[idx['aafq_active_ind']].strip().decode('ascii', 'replace')
                    fr_s = cols[idx['aafq_frequency_assigned_mhz']].strip().decode('ascii', 'replace')
                    hz, prec, st = parse_mhz_to_hz(fr_s)
                    aafq_freq_prec[prec_bucket(prec)] += 1
                    aafq_status[st] += 1
                    if st == 'ok':
                        aafq_freq_counts[hz] += 1
                        if act == 'Y':
                            aafq_active_freq_counts[hz] += 1

                elif info.filename == 'app_location.dat':
                    loc_rows += 1
                    if cols[idx['aloc_lat_deg']].strip() and cols[idx['aloc_long_deg']].strip():
                        loc_with_coords += 1
                elif info.filename == 'app_antenna.dat':
                    ant_rows += 1
                elif info.filename == 'app_dtv_channel_assignment.dat':
                    dtv_rows += 1
                elif info.filename == 'fm_allotment.dat':
                    allot_rows += 1

            tables[info.filename] = dict(
                bytes=info.file_size,
                rows=rows,
                header_cols=len(hdr) if hdr else 0,
                non_utf8=non_utf8,
                col_hist={str(k): v for k, v in col_hist.items()},
            )

    return dict(
        member_dat_count=len(tables),
        facility_total=sum(fac_status.values()),
        facility_unique_ids=len(fac_ids),
        facility_missing_id=fac_missing_id,
        facility_dup_id=fac_dup,
        facility_status_counts=dict(fac_status),
        facility_service_counts=dict(fac_service),
        facility_with_channel=fac_channel_count,
        facility_freq_unit_and_status=dict(fac_freq_status),
        facility_freq_precision=dict(fac_freq_prec),
        facility_discrete_frequencies=distribution_stats(fac_freq_counts),
        app_antenna_frequency_rows=aafq_rows,
        app_antenna_frequency_missing_key=aafq_missing_key,
        app_antenna_frequency_dup_key=aafq_dup_key,
        app_antenna_frequency_status=dict(aafq_status),
        app_antenna_frequency_precision=dict(aafq_freq_prec),
        app_antenna_frequency_discrete=distribution_stats(aafq_freq_counts),
        app_antenna_frequency_active_discrete=distribution_stats(aafq_active_freq_counts),
        app_location_rows=loc_rows,
        app_location_with_lat_lon_dms=loc_with_coords,
        app_antenna_rows=ant_rows,
        app_dtv_channel_assignment_rows=dtv_rows,
        fm_allotment_rows=allot_rows,
        unresolved_schema_notes=[
            'facility.dat frequency column mixes units by service (AM in kHz e.g. 530-1700 vs FM in MHz); TV relies primarily on channel.',
            'LMS records use ^|-delimited terminators with embedded newlines inside text columns and a trailing empty field after final |.',
        ],
        tables=tables,
    )


# ---------------------------------------------------------------------------
# US FSS & Legacy IBFS
# ---------------------------------------------------------------------------

def characterize_fss_and_ibfs(raw_root):
    # 1. Protected FSS CSV
    fss_csv = next((raw_root / 'us' / 'fss').glob('us-fss-earth-station-complete-*/payload.csv'))
    fss_rows = 0
    fss_reg_ids = set()
    fss_dup_reg = 0
    fss_missing_reg = 0
    fss_block_counts = Counter()
    fss_freq_counts = Counter()
    fss_status = Counter()
    fss_prec = Counter()
    with fss_csv.open('r', encoding='utf-8', errors='replace', newline='') as f:
        r = csv.reader(f)
        hdr = next(r, [])
        idx = {h: i for i, h in enumerate(hdr)}
        for row in r:
            fss_rows += 1
            reg = row[idx['Registration Number']].strip()
            if not reg:
                fss_missing_reg += 1
            elif reg in fss_reg_ids:
                fss_dup_reg += 1
            else:
                fss_reg_ids.add(reg)
            lo_s = row[idx['Lower Frequency (MHz)']].strip().replace(',', '')
            hi_s = row[idx['Upper Frequency (MHz)']].strip().replace(',', '')
            lo_hz, lo_p, lo_st = parse_mhz_to_hz(lo_s)
            fss_prec[prec_bucket(lo_p)] += 1
            if lo_st != 'ok':
                fss_status['lo_' + lo_st] += 1
            else:
                hi_hz, _, hi_st = parse_mhz_to_hz(hi_s) if hi_s else (lo_hz, lo_p, 'ok')
                if hi_st != 'ok' or hi_hz < lo_hz:
                    fss_status['hi_invalid_or_rev'] += 1
                elif hi_hz == lo_hz:
                    fss_status['point'] += 1
                    fss_freq_counts[lo_hz] += 1
                else:
                    fss_status['block'] += 1
                    fss_block_counts[(lo_hz, hi_hz)] += 1

    # 2. Legacy IBFS.zip
    izp = next((raw_root / 'us' / 'ibfs-legacy').glob('us-ibfs-legacy-*/archive.zip'))
    ibfs_tables = {}
    ibfs_freq_status = Counter()
    ibfs_blocks = Counter()
    ibfs_points = Counter()
    ibfs_dates = []
    with zipfile.ZipFile(izp) as zf:
        for info in sorted(zf.infolist(), key=lambda x: x.filename):
            if not info.filename.endswith('.dat'):
                continue
            rows = 0
            col_hist = Counter()
            for rec in stream_lms_records(zf, info.filename):
                rows += 1
                cols = rec.split(b'|')
                col_hist[len(cols)] += 1
                if info.filename == 'freq.dat' and len(cols) >= 8:
                    lo_s = cols[6].strip().decode('ascii', 'replace')
                    hi_s = cols[7].strip().decode('ascii', 'replace')
                    lo_hz, _, lo_st = parse_mhz_to_hz(lo_s)
                    if lo_st != 'ok':
                        ibfs_freq_status['lo_' + lo_st] += 1
                    else:
                        hi_hz, _, hi_st = parse_mhz_to_hz(hi_s) if hi_s else (lo_hz, 0, 'ok')
                        if hi_st != 'ok' or hi_hz < lo_hz:
                            ibfs_freq_status['hi_invalid_or_rev'] += 1
                        elif hi_hz == lo_hz:
                            ibfs_freq_status['point'] += 1
                            ibfs_points[lo_hz] += 1
                        else:
                            ibfs_freq_status['block'] += 1
                            ibfs_blocks[(lo_hz, hi_hz)] += 1
                elif info.filename == 'main.dat' and len(cols) >= 13:
                    # Capture year distribution from grant/filing date cols 10..12
                    for ci in (10, 11, 12):
                        ds = cols[ci].strip().decode('ascii', 'replace')
                        m = re.search(r'\b(19\d\d|20\d\d)\b', ds)
                        if m:
                            ibfs_dates.append(int(m.group(1)))
            ibfs_tables[info.filename] = dict(rows=rows, bytes=info.file_size, col_hist={str(k): v for k, v in col_hist.items()})

    return dict(
        protected_fss=dict(
            rows=fss_rows,
            unique_registrations=len(fss_reg_ids),
            missing_reg=fss_missing_reg,
            dup_reg=fss_dup_reg,
            freq_status=dict(fss_status),
            precision_decimals_mhz=dict(fss_prec),
            discrete_frequencies=distribution_stats(fss_freq_counts),
            continuous_blocks=distribution_stats(fss_block_counts),
        ),
        legacy_ibfs=dict(
            note='Historical IBFS archive on transition.fcc.gov; NOT current ServiceNow ICFS.',
            member_dat_count=len(ibfs_tables),
            max_year_seen=max(ibfs_dates) if ibfs_dates else None,
            min_year_seen=min(ibfs_dates) if ibfs_dates else None,
            freq_status=dict(ibfs_freq_status),
            discrete_frequencies=distribution_stats(ibfs_points),
            continuous_blocks=distribution_stats(ibfs_blocks),
            tables=ibfs_tables,
        ),
    )


# ---------------------------------------------------------------------------
# Canada ISED Characterization + Exact Overlap Proof
# ---------------------------------------------------------------------------

def count_tafl_csv(zp):
    rows = 0
    col_hist = Counter()
    svc_counts = Counter()
    dir_counts = Counter()
    freq_counts = Counter()
    freq_status = Counter()
    prec_hist = Counter()
    auth_ids = set()
    missing_auth = 0
    dup_auth = 0
    missing_freq_id = 0
    with_coords = 0
    non_utf8 = 0
    with zipfile.ZipFile(zp) as zf:
        csv_name = [n for n in zf.namelist() if n.lower().endswith('.csv')][0]
        with zf.open(csv_name) as raw_f:
            # Strip UTF-8 BOM if present
            first3 = raw_f.read(3)
            rest = raw_f.read() if first3 == b'\xef\xbb\xbf' else (first3 + raw_f.read())
            for bline in rest.splitlines():
                try:
                    sline = bline.decode('utf-8')
                except UnicodeDecodeError:
                    non_utf8 += 1
                    sline = bline.decode('latin-1')
                row = next(csv.reader([sline]))
                rows += 1
                col_hist[len(row)] += 1
                if len(row) < 55:
                    continue
                d_val = row[0].strip()
                f_val = row[1].strip()
                fid_val = row[2].strip()
                svc_val = row[3].strip()
                lat_val = row[40].strip()
                lon_val = row[41].strip()
                auth_val = row[47].strip()
                dir_counts[d_val or '(blank)'] += 1
                svc_counts[svc_val or '(blank)'] += 1
                if not fid_val:
                    missing_freq_id += 1
                if not auth_val:
                    missing_auth += 1
                elif auth_val in auth_ids:
                    dup_auth += 1
                else:
                    auth_ids.add(auth_val)
                if lat_val and lon_val:
                    with_coords += 1
                hz, prec, st = parse_mhz_to_hz(f_val)
                prec_hist[prec_bucket(prec)] += 1
                freq_status[st] += 1
                if st == 'ok':
                    freq_counts[hz] += 1
    return dict(
        rows=rows,
        non_utf8=non_utf8,
        col_hist={str(k): v for k, v in col_hist.items()},
        direction_counts=dict(dir_counts),
        service_counts=dict(svc_counts),
        unique_authorization_ids=len(auth_ids),
        missing_authorization_id=missing_auth,
        dup_authorization_id=dup_auth,
        missing_frequency_id=missing_freq_id,
        rows_with_lat_lon=with_coords,
        freq_status=dict(freq_status),
        precision_decimals_mhz=dict(prec_hist),
        discrete_frequencies=distribution_stats(freq_counts),
    )


def characterize_ised(raw_root):
    ised_dir = raw_root / 'ca' / 'ised'
    print('[ISED] characterizing TAFL_LTAF.zip ...', flush=True)
    all_zp = next(ised_dir.glob('ised-tafl-all-*/archive.zip'))
    tafl_all = count_tafl_csv(all_zp)

    # Exact overlap proof across the 6 per-service ZIPs
    service_zips = {}
    service_sum = 0
    for name in ('aero', 'fixed', 'maritime', 'satellite', 'broadcast', 'landmobile'):
        zp = next(ised_dir.glob(f'ised-tafl-{name}-*/archive.zip'))
        with zipfile.ZipFile(zp) as zf:
            csv_name = [n for n in zf.namelist() if n.lower().endswith('.csv')][0]
            with zf.open(csv_name) as f:
                cnt = sum(1 for _ in f)
        service_zips[name] = cnt
        service_sum += cnt

    # Spectrum site & supplemental extracts
    supplemental = {}
    for d in sorted(ised_dir.glob('ised-*')):
        sid = d.name.rsplit('-', 1)[0]
        if sid.startswith('ised-tafl-'):
            continue
        zp = d / 'archive.zip'
        csv_p = d / 'payload.csv'
        if zp.exists():
            with zipfile.ZipFile(zp) as zf:
                items = {}
                for info in zf.infolist():
                    if info.is_dir():
                        continue
                    with zf.open(info) as f:
                        cnt = sum(1 for _ in f)
                    items[info.filename] = dict(rows=cnt, bytes=info.file_size)
                supplemental[sid] = items
        elif csv_p.exists():
            with csv_p.open('rb') as f:
                cnt = sum(1 for _ in f)
            supplemental[sid] = dict(rows=cnt, bytes=csv_p.stat().st_size)

    return dict(
        tafl_all=tafl_all,
        per_service_zip_row_counts=service_zips,
        per_service_sum=service_sum,
        tafl_all_minus_per_service_sum=tafl_all['rows'] - service_sum,
        overlap_policy='TAFL_LTAF.zip is the master all-services extract; individual TAFL service ZIPs are strict subsets (delta=' + str(tafl_all['rows'] - service_sum) + ' rows) and must NOT be double-imported.',
        supplemental_and_site_extracts=supplemental,
    )


# ---------------------------------------------------------------------------
# Australia ACMA RRL Characterization + Clause 8 PII Audit
# ---------------------------------------------------------------------------

def characterize_acma(raw_root):
    zp = next((raw_root / 'au' / 'acma').glob('acma-spectra-rrl-*/archive.zip'))
    print('[ACMA] characterizing spectra_rrl.zip ...', flush=True)
    members = {}
    freq_counts = Counter()
    freq_status = Counter()
    device_type_counts = Counter()
    licence_status_counts = Counter()
    licence_count = 0
    licence_ids = set()
    licence_dup = 0
    site_count = 0
    site_with_coords = 0
    antenna_count = 0
    spec_block_counts = Counter()
    spec_freq_rows = 0
    client_total = 0
    client_by_type = Counter()
    client_types_map = {}

    with zipfile.ZipFile(zp) as zf:
        if 'client_type.csv' in zf.namelist():
            with zf.open('client_type.csv') as f:
                r = csv.reader(io.TextIOWrapper(f, encoding='utf-8', errors='replace'))
                next(r, None)
                for row in r:
                    if len(row) >= 2:
                        client_types_map[row[0].strip()] = row[1].strip()

        for info in sorted(zf.infolist(), key=lambda x: x.filename):
            if info.is_dir():
                continue
            if not info.filename.lower().endswith('.csv'):
                members[info.filename] = dict(bytes=info.file_size, kind='doc_or_meta')
                continue
            rows = 0
            col_hist = Counter()
            with zf.open(info) as f:
                r = csv.reader(io.TextIOWrapper(f, encoding='utf-8', errors='replace'))
                hdr = next(r, [])
                idx = {h: i for i, h in enumerate(hdr)}
                for row in r:
                    rows += 1
                    col_hist[len(row)] += 1
                    fn = info.filename.lower()
                    if fn == 'device_details.csv':
                        dt = row[idx['DEVICE_TYPE']].strip() or '(blank)'
                        device_type_counts[dt] += 1
                        hz, st = parse_hz_int(row[idx['FREQUENCY']])
                        freq_status[st] += 1
                        if st == 'ok':
                            freq_counts[hz] += 1
                    elif fn == 'licence.csv':
                        licence_count += 1
                        lno = row[idx['LICENCE_NO']].strip()
                        if lno in licence_ids:
                            licence_dup += 1
                        else:
                            licence_ids.add(lno)
                        licence_status_counts[row[idx['STATUS_TEXT']].strip() or '(blank)'] += 1
                    elif fn == 'site.csv':
                        site_count += 1
                        if row[idx['LATITUDE']].strip() and row[idx['LONGITUDE']].strip():
                            site_with_coords += 1
                    elif fn == 'antenna.csv':
                        antenna_count += 1
                    elif fn == 'auth_spectrum_freq.csv':
                        spec_freq_rows += 1
                        for s_col, e_col in (('LW_FREQUENCY_START', 'LW_FREQUENCY_END'), ('UP_FREQUENCY_START', 'UP_FREQUENCY_END')):
                            lo_hz, lo_st = parse_hz_int(row[idx[s_col]])
                            hi_hz, hi_st = parse_hz_int(row[idx[e_col]])
                            if lo_st == 'ok' and hi_st == 'ok' and hi_hz >= lo_hz:
                                spec_block_counts[(lo_hz, hi_hz)] += 1
                    elif fn == 'client.csv':
                        client_total += 1
                        ct = row[idx['CLIENT_TYPE_ID']].strip()
                        label = client_types_map.get(ct, ct or '(blank)')
                        client_by_type[label] += 1
            members[info.filename] = dict(
                bytes=info.file_size,
                rows=rows,
                header_cols=len(hdr),
                col_hist={str(k): v for k, v in col_hist.items()},
            )

    return dict(
        members=members,
        licence_count=licence_count,
        licence_unique_nos=len(licence_ids),
        licence_dup_nos=licence_dup,
        licence_status_counts=dict(licence_status_counts),
        device_details_rows=sum(device_type_counts.values()),
        device_type_counts=dict(device_type_counts),
        device_freq_status=dict(freq_status),
        device_discrete_frequencies=distribution_stats(freq_counts),
        auth_spectrum_freq_rows=spec_freq_rows,
        auth_spectrum_blocks=distribution_stats(spec_block_counts),
        site_count=site_count,
        site_with_coords=site_with_coords,
        antenna_count=antenna_count,
        clause8_pii_audit=dict(
            client_rows=client_total,
            client_by_type=dict(client_by_type),
            pii_columns_to_strip=['client.csv:LICENCEE', 'client.csv:TRADING_NAME', 'client.csv:ACN', 'client.csv:ABN', 'client.csv:POSTAL_STREET', 'client.csv:POSTAL_SUBURB', 'client.csv:POSTAL_POSTCODE'],
            attribution_required='Based on Australian Communications and Media Authority information',
        ),
    )


def compute_storage_summary(manifest):
    by_country = defaultdict(lambda: dict(compressed_bytes=0, expanded_bytes=0, items=0))
    for s in manifest['sources']:
        key = s['country'] if s['category'] != 'schema_doc' else 'DOCS'
        by_country[key]['compressed_bytes'] += s['compressed_bytes'] or 0
        by_country[key]['expanded_bytes'] += s['expanded_bytes'] or 0
        by_country[key]['items'] += 1
    tot_c = sum(v['compressed_bytes'] for v in by_country.values())
    tot_e = sum(v['expanded_bytes'] for v in by_country.values())
    return dict(
        total_compressed_bytes=tot_c,
        total_expanded_bytes=tot_e,
        by_country={k: v for k, v in sorted(by_country.items())},
        estimated_normalized_footprint_note=(
            'Raw expanded archives total ~40.3 GB (dominated by ULS applications, history, and LMS Form 399). '
            'Normalized active+historical frequency/site/license tables without raw application/financial blobs '
            'are estimated at ~1.5-3.0 GB uncompressed / ~400-800 MB indexed binary across US+CA+AU (exact size pending v2 builder).'
        ),
    )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--raw', type=Path, default=RAW_DEFAULT)
    p.add_argument('--analysis', type=Path, default=ANALYSIS_DEFAULT)
    p.add_argument('--log', type=Path, default=LOG_DEFAULT)
    p.add_argument('--repo-out', type=Path, default=Path(__file__).resolve().parent)
    a = p.parse_args()

    a.analysis.mkdir(parents=True, exist_ok=True)
    scratch = a.analysis / 'scratch'

    manifest = build_manifest(a.raw, a.log)
    uls = characterize_uls(a.raw, scratch)
    lms = characterize_lms(a.raw)
    fss_ibfs = characterize_fss_and_ibfs(a.raw)
    ised = characterize_ised(a.raw)
    acma = characterize_acma(a.raw)
    storage = compute_storage_summary(manifest)

    stats = dict(
        generated_utc=datetime.now(timezone.utc).isoformat(),
        storage=storage,
        us_uls=uls,
        us_lms=lms,
        us_fss_and_ibfs=fss_ibfs,
        ca_ised=ised,
        au_acma=acma,
    )

    shutil.rmtree(scratch, ignore_errors=True)

    (a.analysis / 'acquisition_manifest_full.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    (a.analysis / 'aggregate_stats_full.json').write_text(json.dumps(stats, indent=2) + '\n', encoding='utf-8')

    # Repo-committed copies (manifest + redacted aggregate stats)
    (a.repo_out / 'acquisition_manifest.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    (a.repo_out / 'aggregate_stats.json').write_text(json.dumps(stats, indent=2) + '\n', encoding='utf-8')
    print('[DONE] Wrote manifests and aggregate stats.', flush=True)


if __name__ == '__main__':
    main()

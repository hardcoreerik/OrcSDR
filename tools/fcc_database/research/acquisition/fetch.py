"""Network acquisition wrapper around research acquire.py (developer-only, no package ABI).

Adds what acquire.py lacks for national-scale downloads: honest User-Agent, bounded retries,
HTTP Range resume guarded by If-Range on the original validator, Content-Length verification,
full HTTP metadata capture and an append-only JSONL execution log (successes and failures).
ZIP payloads are then inventoried by the unmodified acquire.acquire() (CRC via full reads,
per-member SHA-256, unsafe/duplicate member rejection). Non-ZIP payloads are stored
content-addressed with a manifest. A self-computed SHA-256 is an integrity pin only.
"""
import argparse
import hashlib
import json
import os
import shutil
import sys
import time
from datetime import datetime, timezone
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.parse import urlsplit
from urllib.request import Request, urlopen

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import acquire  # noqa: E402  (pinned research tool, unmodified)

UA = 'OrcSDR-research-acquisition/0.1 (+https://github.com/hardcoreerik/OrcSDR; regulatory dataset research)'
CHUNK = 1 << 20
LIBRARY_UA = False


def now():
    return datetime.now(timezone.utc).isoformat()


def log(path, **rec):
    rec.setdefault('utc', now())
    with open(path, 'a', encoding='utf-8') as f:
        f.write(json.dumps(rec, sort_keys=True) + '\n')


def download(url, dest, logpath, source, retries=6, timeout=120):
    attempts = []
    validator = None
    total = None
    first_headers = None
    final_url = None
    for attempt in range(1, retries + 1):
        have = dest.stat().st_size if dest.exists() else 0
        # LIBRARY_UA: send Python's own unmodified default User-Agent (honest client identity, not a
        # browser impersonation). Used only where a publisher WAF rejected the descriptive UA above.
        hdrs = {} if LIBRARY_UA else {'User-Agent': UA}
        if have and validator:
            hdrs['Range'] = 'bytes=%d-' % have
            hdrs['If-Range'] = validator
        rec = dict(attempt=attempt, start_utc=now(), resume_from=have)
        try:
            with urlopen(Request(url, headers=hdrs), timeout=timeout) as r:
                final_url = r.geturl()
                if urlsplit(final_url).scheme != 'https':
                    raise ValueError('non-HTTPS final URL ' + final_url)
                h = dict(r.headers.items())
                rec.update(status=r.status, headers=h, final_url=final_url)
                if r.status == 200:
                    mode = 'wb'
                    have = 0
                    total = int(h['Content-Length']) if 'Content-Length' in h else None
                    validator = h.get('ETag') or h.get('Last-Modified')
                    first_headers = h
                elif r.status == 206:
                    mode = 'ab'
                else:
                    raise ValueError('unexpected status %s' % r.status)
                with open(dest, mode) as out:
                    while chunk := r.read(CHUNK):
                        out.write(chunk)
            got = dest.stat().st_size
            rec.update(end_utc=now(), bytes_on_disk=got)
            attempts.append(rec)
            if total is None or got == total:
                log(logpath, source=source, event='download_complete', url=url, attempt=rec)
                return dict(attempts=attempts, headers=first_headers, final_url=final_url,
                            content_length=total, bytes=got)
            raise IOError('short read %d/%d' % (got, total))
        except HTTPError as e:
            rec.update(end_utc=now(), status=e.code, error=str(e), headers=dict(e.headers.items()) if e.headers else None)
            attempts.append(rec)
            log(logpath, source=source, event='download_error', url=url, attempt=rec)
            if e.code in (401, 403, 404, 410):
                raise RuntimeError('HTTP %d (not retried): %s' % (e.code, url)) from e
        except (URLError, IOError, ValueError, TimeoutError, ConnectionError) as e:
            rec.update(end_utc=now(), error=repr(e))
            attempts.append(rec)
            log(logpath, source=source, event='download_error', url=url, attempt=rec)
        time.sleep(min(60, 5 * attempt))
    raise RuntimeError('retries exhausted: ' + url)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source')
    p.add_argument('--url', required=True)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--log', type=Path, required=True)
    p.add_argument('--kind', choices=['zip', 'file'], default='zip')
    p.add_argument('--ext', default='bin')
    p.add_argument('--official-page', default=None, help='official catalog/landing page for provenance')
    p.add_argument('--sha256', default=None, help='publisher digest only; never invented')
    p.add_argument('--library-ua', action='store_true',
                   help="send Python urllib's default User-Agent instead of the descriptive one")
    a = p.parse_args()
    global LIBRARY_UA
    LIBRARY_UA = a.library_ua
    if urlsplit(a.url).scheme != 'https':
        sys.exit('HTTPS required')
    a.output.mkdir(parents=True, exist_ok=True)
    staging = a.output / '.staging'
    staging.mkdir(exist_ok=True)
    part = staging / (a.source + '.part')
    started = now()
    log(a.log, source=a.source, event='start', url=a.url)
    try:
        info = download(a.url, part, a.log, a.source)
        if a.kind == 'zip':
            final = acquire.acquire(a.source, a.output, local=part, expected=a.sha256)
        else:
            h = hashlib.sha256()
            with open(part, 'rb') as f:
                while c := f.read(CHUNK):
                    h.update(c)
            sha = h.hexdigest()
            if a.sha256 and sha != a.sha256.lower():
                raise ValueError('SHA-256 mismatch vs publisher digest')
            final = a.output / (a.source + '-' + sha)
            if final.exists():
                raise FileExistsError(final)
            final.mkdir()
            shutil.copyfile(part, final / ('payload.' + a.ext))
            (final / 'manifest.json').write_text(json.dumps(dict(
                source=a.source, archive_bytes=info['bytes'], archive_sha256=sha,
                received_utc=now(), redistribution='not_reviewed'), indent=2) + '\n', encoding='utf-8')
        acq = dict(source=a.source, requested_url=a.url, final_url=info['final_url'],
                   official_page=a.official_page, started_utc=started, completed_utc=now(),
                   http_content_length=info['content_length'], http_headers=info['headers'],
                   attempts=info['attempts'], publisher_digest_supplied=bool(a.sha256),
                   tool='tools/fcc_database/research/acquisition/fetch.py + acquire.py',
                   note='self-computed SHA-256 is an integrity pin, not publisher authentication')
        (final / 'acquisition.json').write_text(json.dumps(acq, indent=2) + '\n', encoding='utf-8')
        part.unlink()
        log(a.log, source=a.source, event='success', final_dir=str(final))
        print(final)
    except BaseException as e:
        log(a.log, source=a.source, event='failure', error=repr(e))
        raise


if __name__ == '__main__':
    main()

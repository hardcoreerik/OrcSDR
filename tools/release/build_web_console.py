#!/usr/bin/env python3
"""Build the OrcSDR web console release packages.

  python3 tools/release/build_web_console.py --version v0.8.0 --out dist/web-console
  python3 tools/release/build_web_console.py --version nightly-abc1234 --dry-run

Reads tools/release/web-console-release.json. For each platform it stages:

  orcsdr-web-<ver>-<platform>/
    app/server.mjs           the bundled server (npm run bundle)
    app/dist/                the built console (vite build)
    app/assets/apps/...      the Tab5 assets the server serves
    app/bin/orcsdr-pi-bridge linux-arm64 only, when --bridge is given
    runtime/node[.exe]       pinned Node, checksum-checked, with its LICENSE
    start/install scripts    from tools/release/web-console/
    build-info.json

and writes a .zip (Windows) or .tar.gz (Linux), SHA256SUMS-web-console.txt and
build-info-web-console.json. Node downloads are cached in .orcsdr-cache/node and
verified against the pinned sha256 every time. Nothing is uploaded.
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import io
import json
import os
import pathlib
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import urllib.request
import zipfile

REPO = pathlib.Path(__file__).resolve().parents[2]
PIN = REPO / "tools" / "release" / "web-console-release.json"
SCRIPTS = REPO / "tools" / "release" / "web-console"
COMPONENT = REPO / "components" / "orcsdr-web"
VERSION_RE = re.compile(r"^(v\d+\.\d+\.\d+(-(alpha|beta|rc)\.\d+)?|nightly-[0-9a-f]{7,40}|v0\.0\.0-dev)$")

PLATFORM_FILES = {
    "windows-x64": ["Start OrcSDR Web.cmd", "install-autostart.ps1", "settings.env", "README.txt"],
    "linux-x64": ["start.sh", "install.sh", "orcsdr-web.service", "orcsdr-web.env", "README.txt"],
    "linux-arm64": ["start.sh", "install.sh", "orcsdr-web.service", "orcsdr-web.env", "README.txt"],
}
EXECUTABLE = {"start.sh", "install.sh", "node", "orcsdr-pi-bridge"}
# Fixed timestamp inside archives so a rebuild of the same inputs is byte-identical.
EPOCH = 1_700_000_000


def sha256(path: pathlib.Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def git(*args: str) -> str:
    try:
        return subprocess.check_output(["git", *args], cwd=REPO, text=True, stderr=subprocess.DEVNULL).strip()
    except (subprocess.CalledProcessError, FileNotFoundError):
        return ""


def run(cmd: list[str], cwd: pathlib.Path) -> None:
    print("+", " ".join(cmd), flush=True)
    exe = shutil.which(cmd[0]) or cmd[0]
    subprocess.check_call([exe, *cmd[1:]], cwd=cwd)


def fetch_node(pin: dict, plat: dict, cache: pathlib.Path, no_download: bool) -> pathlib.Path:
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / plat["node_file"]
    if not path.exists():
        if no_download:
            raise SystemExit(f"{path.name} is not cached and --no-download was given")
        url = pin["node"]["source"] + plat["node_file"]
        print(f"downloading {url}", flush=True)
        tmp = path.with_suffix(path.suffix + ".part")
        with urllib.request.urlopen(url, timeout=120) as r, tmp.open("wb") as f:
            shutil.copyfileobj(r, f)
        tmp.replace(path)
    got = sha256(path)
    if got != plat["node_sha256"]:
        path.unlink()
        raise SystemExit(f"checksum mismatch for {plat['node_file']}: got {got}, pinned {plat['node_sha256']}")
    return path


def extract_node(archive: pathlib.Path, dest: pathlib.Path) -> None:
    """Copies only the node binary and its LICENSE into dest/runtime."""
    rt = dest / "runtime"
    rt.mkdir(parents=True, exist_ok=True)
    if archive.name.endswith(".zip"):
        with zipfile.ZipFile(archive) as z:
            for name in z.namelist():
                base = name.rsplit("/", 1)[-1]
                if base in ("node.exe", "LICENSE") and name.count("/") == 1:
                    (rt / base).write_bytes(z.read(name))
    else:
        with tarfile.open(archive, "r:xz") as t:
            for m in t.getmembers():
                parts = m.name.split("/")
                if (len(parts) == 3 and parts[1] == "bin" and parts[2] == "node") or (len(parts) == 2 and parts[1] == "LICENSE"):
                    f = t.extractfile(m)
                    if f is None:
                        continue
                    out = rt / parts[-1]
                    out.write_bytes(f.read())
    want = "node.exe" if archive.name.endswith(".zip") else "node"
    if not (rt / want).exists():
        raise SystemExit(f"{want} not found in {archive.name}")


def stage(name: str, plat_key: str, pin: dict, version: str, args, node_archive: pathlib.Path | None) -> pathlib.Path:
    root = args.work / name
    if root.exists():
        shutil.rmtree(root)
    app = root / "app"
    (app / "dist").parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(COMPONENT / "build" / "app" / "server.mjs", app / "server.mjs")
    legal = COMPONENT / "build" / "app" / "server.mjs.LEGAL.txt"
    if legal.exists():
        shutil.copy2(legal, app / "THIRD-PARTY-LICENSES.txt")
    shutil.copytree(COMPONENT / "dist", app / "dist")
    for rel in pin["tab5_assets"]:
        dst = app / "assets" / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(REPO / rel, dst)
    if plat_key == "linux-arm64" and args.bridge:
        (app / "bin").mkdir(exist_ok=True)
        shutil.copy2(args.bridge, app / "bin" / "orcsdr-pi-bridge")
    for f in PLATFORM_FILES[plat_key]:
        src = SCRIPTS / ("windows" if plat_key.startswith("windows") else "linux") / f
        data = src.read_bytes()
        # Line endings by target, whatever git's autocrlf did to the checkout.
        data = data.replace(b"\r\n", b"\n")
        if plat_key.startswith("windows"):
            data = data.replace(b"\n", b"\r\n")
        (root / f).write_bytes(data)
    shutil.copy2(REPO / "LICENSE", root / "LICENSE.txt")
    if node_archive is not None:
        extract_node(node_archive, root)
    info = {
        "schema": 1,
        "component": "orcsdr-web",
        "version": version,
        "platform": plat_key,
        "commit": git("rev-parse", "HEAD"),
        "node": pin["node"]["version"],
        "bridge_included": bool(plat_key == "linux-arm64" and args.bridge),
        "built_at": datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0).isoformat().replace("+00:00", "Z"),
    }
    (root / "build-info.json").write_bytes((json.dumps(info, indent=2) + "\n").encode())
    return root


def files_under(root: pathlib.Path) -> list[pathlib.Path]:
    return sorted(p for p in root.rglob("*") if p.is_file())


def write_zip(root: pathlib.Path, out: pathlib.Path) -> None:
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in files_under(root):
            arc = f"{root.name}/{p.relative_to(root).as_posix()}"
            zi = zipfile.ZipInfo(arc, date_time=datetime.datetime.fromtimestamp(EPOCH, datetime.timezone.utc).timetuple()[:6])
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = (0o644 & 0xFFFF) << 16
            z.writestr(zi, p.read_bytes())


def write_targz(root: pathlib.Path, out: pathlib.Path) -> None:
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w", format=tarfile.PAX_FORMAT) as t:
        dirs = sorted({root.name, *(f"{root.name}/{d.relative_to(root).as_posix()}" for d in root.rglob("*") if d.is_dir())})
        for d in dirs:
            ti = tarfile.TarInfo(d)
            ti.type, ti.mode, ti.mtime, ti.uname, ti.gname = tarfile.DIRTYPE, 0o755, EPOCH, "root", "root"
            t.addfile(ti)
        for p in files_under(root):
            data = p.read_bytes()
            ti = tarfile.TarInfo(f"{root.name}/{p.relative_to(root).as_posix()}")
            ti.size, ti.mtime, ti.uname, ti.gname = len(data), EPOCH, "root", "root"
            ti.mode = 0o755 if p.name in EXECUTABLE else 0o644
            t.addfile(ti, io.BytesIO(data))
    import gzip

    with out.open("wb") as f, gzip.GzipFile(filename="", mode="wb", fileobj=f, mtime=EPOCH, compresslevel=9) as gz:
        gz.write(raw.getvalue())


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", required=True, help="v1.2.3, v1.2.3-beta.1, nightly-<sha> or v0.0.0-dev")
    ap.add_argument("--out", type=pathlib.Path, default=REPO / "dist" / "web-console")
    ap.add_argument("--work", type=pathlib.Path, default=None, help="staging folder (default <out>/stage)")
    ap.add_argument("--platforms", nargs="*", default=None)
    ap.add_argument("--bridge", type=pathlib.Path, help="orcsdr-pi-bridge built for linux-arm64, added to that package")
    ap.add_argument("--cache", type=pathlib.Path, default=REPO / ".orcsdr-cache" / "node")
    ap.add_argument("--skip-build", action="store_true", help="use the existing dist/ and build/app/server.mjs")
    ap.add_argument("--no-download", action="store_true")
    ap.add_argument("--dry-run", action="store_true", help="print the asset names and exit")
    args = ap.parse_args()

    if not VERSION_RE.match(args.version):
        raise SystemExit(f"bad --version {args.version!r}")
    pin = json.loads(PIN.read_text())
    plats = args.platforms or list(pin["platforms"])
    for p in plats:
        if p not in pin["platforms"]:
            raise SystemExit(f"unknown platform {p}")
    prefix = pin["asset_prefix"]
    names = {p: f"{prefix}-{args.version}-{p}" for p in plats}
    assets = [f"{names[p]}.{pin['platforms'][p]['archive']}" for p in plats]
    if args.dry_run:
        for a in [*assets, pin["checksums_file"], pin["build_info_file"]]:
            print(a)
        return 0
    if args.bridge and not args.bridge.is_file():
        raise SystemExit(f"--bridge {args.bridge} is not a file")

    if not args.skip_build:
        npm = "npm.cmd" if os.name == "nt" else "npm"
        run([npm, "run", "build"], COMPONENT)
        run([npm, "run", "bundle"], COMPONENT)
    for need in (COMPONENT / "dist" / "index.html", COMPONENT / "build" / "app" / "server.mjs"):
        if not need.exists():
            raise SystemExit(f"missing {need}; run npm run build && npm run bundle in {COMPONENT}")

    args.out.mkdir(parents=True, exist_ok=True)
    args.work = args.work or (args.out / "stage")
    args.work.mkdir(parents=True, exist_ok=True)
    sums: list[tuple[str, str]] = []
    built: list[dict] = []
    for p in plats:
        plat = pin["platforms"][p]
        node = fetch_node(pin, plat, args.cache, args.no_download)
        root = stage(names[p], p, pin, args.version, args, node)
        out = args.out / f"{names[p]}.{plat['archive']}"
        (write_zip if plat["archive"] == "zip" else write_targz)(root, out)
        digest = sha256(out)
        sums.append((digest, out.name))
        built.append({"platform": p, "asset": out.name, "size": out.stat().st_size, "sha256": digest,
                      "bridge_included": bool(p == "linux-arm64" and args.bridge)})
        print(f"{out.name}  {out.stat().st_size} bytes  {digest}")

    (args.out / pin["checksums_file"]).write_bytes("".join(f"{d} *{n}\n" for d, n in sums).encode())
    info = {
        "schema": 1, "component": "orcsdr-web", "version": args.version, "commit": git("rev-parse", "HEAD"),
        "node": pin["node"]["version"], "assets": built,
        "built_at": datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0).isoformat().replace("+00:00", "Z"),
    }
    (args.out / pin["build_info_file"]).write_bytes((json.dumps(info, indent=2) + "\n").encode())
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Shared macOS/POSIX serial, authentication, and SD transfer library for OrcSDR.

Also usable as a CLI for common board interactions:
  orcsdr_serial.py ports
  orcsdr_serial.py check-hosted [--port DEV] [--required 3.0.6] [--wait 25]
  orcsdr_serial.py send [--port DEV] [--baud 115200] [--auth] [--pairing-key PATH] CMD [CMD...]
  orcsdr_serial.py sd-list [--port DEV]
  orcsdr_serial.py sd-get [--port DEV] [--latest-recording] [REMOTE_PATH] [DEST]
  orcsdr_serial.py sd-put [--port DEV] LOCAL_PATH [REMOTE_DEST]
"""

from __future__ import annotations

import argparse
import base64
import errno
import glob
import hashlib
import hmac
import json
import os
import re
import secrets
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Iterable, Sequence

REPO_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_PAIRING_KEY = REPO_ROOT / ".orclink" / "ui-doc.key"

FATAL_RE = re.compile(
    r"Guru Meditation|panic(?:ked|'ed)?|assert failed|abort\(|"
    r"task watchdog|interrupt wdt|brownout detector|ESP-ROM:esp32p4|"
    r"rst:0x|out of memory|alloc(?:ation)? failed|heap corruption",
    re.IGNORECASE,
)

PORT_PATTERNS = (
    "/dev/cu.usbmodem*",
    "/dev/cu.wchusbserial*",
    "/dev/cu.usbserial*",
    "/dev/cu.SLAB_USBtoUART*",
    "/dev/ttyACM*",
    "/dev/ttyUSB*",
)


def _import_serial():
    try:
        import serial  # type: ignore
        return serial
    except ImportError as exc:
        raise RuntimeError(
            "pyserial is required. Run via the .sh wrapper (which automatically uses "
            "the ESP-IDF Python venv) or install with: pip install pyserial"
        ) from exc


def list_serial_ports() -> list[str]:
    found: list[str] = []
    for pattern in PORT_PATTERNS:
        for path in sorted(glob.glob(pattern)):
            if path not in found:
                found.append(path)
    return found


def resolve_port(requested: str | None = None, *, allow_missing: bool = False) -> str:
    port = requested or os.environ.get("ORCSDR_PORT") or ""
    if port:
        if not allow_missing and not os.path.exists(port):
            avail = list_serial_ports()
            hint = f" Available: {', '.join(avail)}" if avail else " No USB serial devices found."
            raise FileNotFoundError(f"Serial port does not exist: {port}.{hint}")
        return port
    ports = list_serial_ports()
    if len(ports) == 1:
        print(f"Auto-detected serial port: {ports[0]}", file=sys.stderr)
        return ports[0]
    if not ports:
        raise RuntimeError(
            "No USB serial port detected. Connect the ESP32-P4 board and pass --port <device>."
        )
    raise RuntimeError(
        "Multiple USB serial ports detected; specify --port explicitly: " + ", ".join(ports)
    )


def protect_log_line(line: str) -> str:
    return re.sub(r"^AUTH_OK\s+\S+", "AUTH_OK [redacted]", line)


def is_fatal_line(line: str) -> bool:
    return bool(FATAL_RE.search(line))


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def _find_idf_nvs_tool(idf_path: Path | None = None) -> Path | None:
    candidates: list[Path] = []
    if idf_path:
        candidates.append(idf_path)
    env_idf = os.environ.get("IDF_PATH")
    if env_idf:
        candidates.append(Path(env_idf))
    eim_json = Path.home() / ".espressif" / "tools" / "eim_idf.json"
    if eim_json.is_file():
        try:
            data = json.loads(eim_json.read_text(encoding="utf-8"))
            for entry in data.get("idfInstalled", []):
                p = entry.get("path")
                if p:
                    candidates.append(Path(p))
        except Exception:
            pass
    for root in candidates:
        tool = root / "components" / "nvs_flash" / "nvs_partition_tool" / "nvs_tool.py"
        if tool.is_file():
            return tool
    return None


def read_pairing_key(
    key_path: Path | None = None,
    *,
    create: bool = False,
    backup_path: Path | None = None,
    idf_path: Path | None = None,
    log_fn: Callable[[str], None] | None = None,
) -> bytes:
    if key_path and key_path.is_file():
        text = key_path.read_text(encoding="ascii").strip()
        if not re.fullmatch(r"[0-9A-Fa-f]{64}", text):
            raise ValueError("Pairing key file must contain exactly 32 hexadecimal bytes.")
        return bytes.fromhex(text)

    if backup_path and backup_path.is_file():
        nvs_tool = _find_idf_nvs_tool(idf_path)
        if not nvs_tool:
            raise RuntimeError("ESP-IDF nvs_tool.py was not found; pass --idf-path or --pairing-key.")
        raw = backup_path.read_bytes()
        if len(raw) < 0xF000:
            raise ValueError("Backup is too small to contain OrcSDR NVS.")
        nvs_slice = raw[0x9000:0xF000]
        with tempfile.NamedTemporaryFile(prefix="orcsdr-nvs-", suffix=".bin", delete=False) as tmp:
            tmp.write(nvs_slice)
            tmp_path = Path(tmp.name)
        try:
            out = subprocess.check_output(
                [sys.executable, str(nvs_tool), "-d", "minimal", "-f", "json", str(tmp_path)],
                stderr=subprocess.DEVNULL,
                text=True,
            )
            entries = json.loads(out)
            for entry in entries:
                if entry.get("namespace") == "orclink" and entry.get("key") == "pair_key":
                    key = base64.b64decode(entry["data"])
                    if len(key) != 32:
                        raise ValueError("The backup pairing key is invalid.")
                    return key
            raise RuntimeError("The backup has no OrcSDR pairing key.")
        finally:
            tmp_path.unlink(missing_ok=True)

    if create and key_path is not None:
        if log_fn:
            log_fn(f"PAIR_KEY generating new key at {key_path} (first pairing on this device)")
        key = secrets.token_bytes(32)
        if not key_path.parent.exists():
            key_path.parent.mkdir(parents=True, mode=0o700, exist_ok=True)
            try:
                os.chmod(key_path.parent, 0o700)
            except OSError:
                pass
        fd = os.open(str(key_path), os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        try:
            try:
                os.fchmod(fd, 0o600)
            except (AttributeError, OSError):
                pass
            with os.fdopen(fd, "w", encoding="ascii") as fh:
                fh.write(key.hex().upper())
        except BaseException:
            key_path.unlink(missing_ok=True)
            raise
        return key

    raise FileNotFoundError(
        f"Pairing key not found at {key_path}. Provide a valid --pairing-key"
        + (" or --backup-path." if backup_path is not None else ".")
    )


@dataclass
class SdEntry:
    path: str
    bytes: int
    modified: int


class OrcSerial:
    """Thin, safe pyserial wrapper matching OrcSDR's PowerShell serial conventions."""

    def __init__(
        self,
        port: str,
        baud: int = 115200,
        *,
        read_timeout: float = 0.25,
        write_timeout: float = 5.0,
        on_line: Callable[[str], None] | None = None,
    ) -> None:
        serial = _import_serial()
        self.port = port
        self.baud = baud
        self.on_line = on_line
        self.lines_seen = 0
        self._last_ping = 0.0
        s = serial.Serial(None, baud, timeout=read_timeout, write_timeout=write_timeout)
        s.dtr = False
        s.rts = False
        s.port = port
        s.open()
        self.ser = s

    def __enter__(self) -> "OrcSerial":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()

    def close(self) -> None:
        if getattr(self, "ser", None) is not None and self.ser.is_open:
            self.ser.close()

    def discard_input(self) -> None:
        self.ser.reset_input_buffer()

    def write_line(self, command: str) -> None:
        self.ser.write((command + "\n").encode("ascii"))
        self.ser.flush()

    def write_bytes(self, data: bytes) -> None:
        self.ser.write(data)
        self.ser.flush()

    def read_line(self) -> str | None:
        raw = self.ser.readline()
        if not raw:
            return None
        line = raw.decode("utf-8", "replace").strip()
        if not line:
            return None
        self.lines_seen += 1
        if self.on_line:
            self.on_line(line)
        return line

    def read_exact(self, count: int, timeout: float = 15.0) -> bytes:
        buf = bytearray()
        deadline = time.monotonic() + timeout
        while len(buf) < count:
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Serial transfer timed out after {len(buf)}/{count} bytes.")
            chunk = self.ser.read(count - len(buf))
            if chunk:
                buf.extend(chunk)
        return bytes(buf)

    def read_binary_line(self, timeout: float = 10.0) -> str:
        """Read one ASCII protocol line byte-by-byte without over-reading binary payload."""
        deadline = time.monotonic() + timeout
        buf = bytearray()
        while time.monotonic() < deadline:
            b = self.ser.read(1)
            if not b:
                continue
            val = b[0]
            if val == 10:
                return buf.decode("ascii", "replace")
            if val != 13:
                buf.append(val)
            if len(buf) > 4096:
                raise RuntimeError("Binary protocol line exceeded 4096 bytes.")
        raise TimeoutError("Timed out waiting for binary protocol line.")

    def wait_matching(
        self,
        pattern: str | re.Pattern[str],
        timeout: float = 8.0,
        *,
        keepalive_s: float | None = 1.0,
        check_fatal: bool = True,
        extra_hook: Callable[[str], None] | None = None,
    ) -> str:
        rx = re.compile(pattern) if isinstance(pattern, str) else pattern
        deadline = time.monotonic() + timeout
        next_ping = time.monotonic() + keepalive_s if keepalive_s else float("inf")
        while time.monotonic() < deadline:
            now = time.monotonic()
            if keepalive_s and now >= next_ping:
                try:
                    self.write_line("PING")
                except Exception:
                    pass
                next_ping = now + keepalive_s
            line = self.read_line()
            if not line:
                continue
            if extra_hook:
                extra_hook(line)
            if check_fatal and is_fatal_line(line):
                raise RuntimeError(f"Device crash/reset detected: {line}")
            if rx.search(line):
                return line
        raise TimeoutError(f"Timed out waiting for device response: {rx.pattern}")

    def wait_prefixes(
        self,
        prefixes: Sequence[str],
        timeout: float = 15.0,
        *,
        keepalive_s: float | None = None,
        check_fatal: bool = False,
    ) -> str:
        deadline = time.monotonic() + timeout
        next_ping = time.monotonic() + keepalive_s if keepalive_s else float("inf")
        while time.monotonic() < deadline:
            now = time.monotonic()
            if keepalive_s and now >= next_ping:
                try:
                    self.write_line("PING")
                except Exception:
                    pass
                next_ping = now + keepalive_s
            line = self.read_line()
            if not line:
                continue
            if check_fatal and is_fatal_line(line):
                raise RuntimeError(f"Device crash/reset detected: {line}")
            for prefix in prefixes:
                if line.startswith(prefix):
                    return line
        raise TimeoutError(f"Timed out waiting for {prefixes}.")

    def send_and_wait(
        self,
        command: str,
        pattern: str | re.Pattern[str],
        timeout: float = 8.0,
        *,
        keepalive_s: float | None = 1.0,
        check_fatal: bool = True,
        extra_hook: Callable[[str], None] | None = None,
    ) -> str:
        self.write_line(command)
        return self.wait_matching(
            pattern,
            timeout,
            keepalive_s=keepalive_s,
            check_fatal=check_fatal,
            extra_hook=extra_hook,
        )

    def wait_device_ready(self, timeout: float = 60.0, min_uptime_ms: int = 0) -> str:
        deadline = time.monotonic() + timeout
        next_probe = 0.0
        while time.monotonic() < deadline:
            now = time.monotonic()
            if now >= next_probe:
                self.write_line("RTL_HEALTH")
                next_probe = now + 1.0
            line = self.read_line()
            if not line:
                continue
            if is_fatal_line(line):
                raise RuntimeError(f"Device crash/reset detected: {line}")
            m = re.match(r"^RTL_HEALTH_STATUS uptime_ms=(\d+)", line)
            if m and int(m.group(1)) >= min_uptime_ms:
                return line
        raise TimeoutError("Timed out waiting for device readiness.")

    def drain(self, quiet_s: float = 0.3, max_s: float = 2.5, *, check_fatal: bool = True) -> None:
        now = time.monotonic()
        deadline = now + max_s
        quiet_until = now + quiet_s
        while time.monotonic() < deadline and time.monotonic() < quiet_until:
            line = self.read_line()
            if not line:
                continue
            if check_fatal and is_fatal_line(line):
                raise RuntimeError(f"Device crash/reset detected: {line}")
            quiet_until = time.monotonic() + quiet_s

    def authenticate(
        self,
        key_path: Path | None = DEFAULT_PAIRING_KEY,
        *,
        create_key: bool = False,
        send_pair: bool = True,
        backup_path: Path | None = None,
        idf_path: Path | None = None,
        timeout: float = 8.0,
    ) -> bytes:
        key = read_pairing_key(
            key_path,
            create=create_key,
            backup_path=backup_path,
            idf_path=idf_path,
            log_fn=self.on_line,
        )
        if send_pair:
            pair = self.send_and_wait(
                f"PAIR {key.hex().upper()}",
                r"^PAIR_(?:OK|LOCKED|INVALID)$",
                timeout=timeout,
            )
            if pair != "PAIR_OK":
                raise RuntimeError(f"Device pairing failed: {pair}")

        challenge = self.send_and_wait("AUTH_CHALLENGE", r"^AUTH_CHALLENGE [0-9a-f]+$", timeout=timeout)
        m = re.match(r"^AUTH_CHALLENGE ([0-9a-f]{32})$", challenge)
        if not m:
            raise RuntimeError(f"Device authentication challenge failed: {challenge}")
        nonce = bytes.fromhex(m.group(1))
        host_proof = hmac.new(key, b"host" + nonce, hashlib.sha256).hexdigest().upper()
        reply = self.send_and_wait(
            f"AUTH {nonce.hex().upper()} {host_proof}",
            r"^AUTH_(?:OK|DENIED|ERROR|INVALID|CHALLENGE_REQUIRED)",
            timeout=timeout,
        )
        m_ok = re.match(r"^AUTH_OK ([0-9A-Fa-f]{64})$", reply)
        if not m_ok:
            raise RuntimeError(f"Device authentication failed: {reply}")
        expected = hmac.new(key, b"device" + nonce, hashlib.sha256).digest()
        got = bytes.fromhex(m_ok.group(1))
        if not hmac.compare_digest(got, expected):
            raise RuntimeError("Device authentication proof did not match.")
        return key

    # --- SD card serial protocol ---

    def sd_list(self, timeout: float = 15.0) -> list[SdEntry]:
        self.write_line("SD_LIST")
        entries: list[SdEntry] = []
        while True:
            line = self.wait_prefixes(("SD_LIST_ENTRY", "SD_LIST_DONE", "SD_LIST_ERROR"), timeout)
            if line.startswith("SD_LIST_ERROR"):
                raise RuntimeError(line)
            if line.startswith("SD_LIST_DONE"):
                return entries
            m = re.match(r"^SD_LIST_ENTRY bytes=(\d+) modified=(\d+) pathhex=([0-9a-f]+)$", line)
            if not m:
                raise RuntimeError(f"Invalid list response: {line}")
            entries.append(
                SdEntry(
                    path=bytes.fromhex(m.group(3)).decode("ascii"),
                    bytes=int(m.group(1)),
                    modified=int(m.group(2)),
                )
            )

    def sd_get(
        self,
        remote_path: str | None,
        destination: Path,
        *,
        latest_recording: bool = False,
        verify_sha256: bool = True,
        overwrite: bool = False,
        progress: bool = True,
    ) -> dict[str, object]:
        def pick_latest(listed: list[SdEntry]) -> str:
            recs = [
                e for e in listed if re.match(r"^/orcsdr/(recordings/)?rec_.*\.wav$", e.path)
            ]
            recs.sort(key=lambda e: (e.modified, e.path), reverse=True)
            if not recs:
                raise RuntimeError("No recording WAV exists under /orcsdr/.")
            return recs[0].path

        if latest_recording:
            remote_path = pick_latest(self.sd_list())
        if not remote_path:
            raise ValueError("Specify a remote path or --latest-recording.")
        if (
            not re.match(r"^/orcsdr/[^.].*$", remote_path)
            or ".." in remote_path
            or "\\" in remote_path
        ):
            raise ValueError("Path must be below /orcsdr/ without .. or backslashes.")

        dest = destination
        if dest.is_dir():
            dest = dest / os.path.basename(remote_path)
        dest = dest.resolve()
        if not overwrite and dest.exists():
            raise FileExistsError(f"Destination already exists: {dest}")
        # Create local parent directory before starting the device transfer so
        # local setup failures cannot leave an active transfer open on the board.
        dest.parent.mkdir(parents=True, exist_ok=True)

        ready = ""
        for attempt in range(1, 4):
            path_hex = remote_path.encode("ascii").hex()
            self.write_line(f"SD_GET_BEGIN {path_hex}")
            ready = self.wait_prefixes(("SD_GET_READY", "SD_GET_ERROR"), 15.0)
            if not (latest_recording and ready == "SD_GET_ERROR open_failed" and attempt < 3):
                break
            remote_path = pick_latest(self.sd_list())

        if ready.startswith("SD_GET_ERROR"):
            raise RuntimeError(ready)
        m_bytes = re.search(r"bytes=(\d+)", ready)
        if not m_bytes:
            raise RuntimeError(f"Invalid ready response: {ready}")
        expected = int(m_bytes.group(1))
        tmp_path: Path | None = None
        try:
            fd, tmp_name = tempfile.mkstemp(
                dir=str(dest.parent),
                prefix=f"{dest.name}.",
                suffix=".part",
            )
            tmp_path = Path(tmp_name)
            received = 0
            with os.fdopen(fd, "wb") as out:
                while received < expected:
                    self.write_line("SD_GET_CHUNK")
                    data_hdr = self.wait_prefixes(("SD_GET_DATA", "SD_GET_ERROR"), 15.0)
                    if data_hdr.startswith("SD_GET_ERROR"):
                        raise RuntimeError(data_hdr)
                    m_cnt = re.match(r"^SD_GET_DATA bytes=(\d+)$", data_hdr)
                    if not m_cnt:
                        raise RuntimeError(f"Invalid data response: {data_hdr}")
                    count = int(m_cnt.group(1))
                    chunk = self.read_exact(count, timeout=15.0)
                    out.write(chunk)
                    received += count
                    if progress and expected > 0:
                        pct = (received * 100.0) / expected
                        print(f"\rCopying from Tab5 microSD: {received}/{expected} bytes ({pct:.1f}%)", end="", file=sys.stderr)
            if progress:
                print("", file=sys.stderr)
            done = self.wait_prefixes(("SD_GET_DONE", "SD_GET_ERROR"), 30.0)
            if done.startswith("SD_GET_ERROR"):
                raise RuntimeError(done)
            local_sha = sha256_file(tmp_path)
            if verify_sha256:
                m_sha = re.search(r"sha256=([0-9a-f]{64})", done)
                if not m_sha:
                    raise RuntimeError(f"Invalid completion response: {done}")
                if local_sha != m_sha.group(1):
                    raise RuntimeError(f"SHA-256 mismatch: device={m_sha.group(1)} local={local_sha}")
            if overwrite:
                tmp_path.replace(dest)
                tmp_path = None
            else:
                # Enforce overwrite=False atomically at commit time using os.link,
                # never replacing a destination created while the transfer ran.
                try:
                    os.link(tmp_path, dest)
                except FileExistsError:
                    raise FileExistsError(f"Destination already exists: {dest}") from None
                except OSError as exc:
                    if exc.errno in (errno.EPERM, errno.EXDEV, errno.ENOTSUP, errno.EOPNOTSUPP, errno.ENOSYS):
                        raise RuntimeError(
                            f"Filesystem for {dest} does not support atomic no-overwrite link commit; "
                            "re-run with --overwrite if replacing an existing file is acceptable."
                        ) from exc
                    raise
                tmp_path.unlink(missing_ok=True)
                tmp_path = None
            return {
                "path": str(dest),
                "bytes": expected,
                "sha256": local_sha,
                "source": remote_path,
                "done": done,
            }
        except BaseException:
            try:
                self.write_line("SD_GET_ABORT")
            except Exception:
                pass
            if tmp_path is not None:
                tmp_path.unlink(missing_ok=True)
            raise

    def sd_put(
        self,
        local_path: Path,
        remote_dest: str | None = None,
        *,
        max_bytes: int = 64 * 1024 * 1024,
        retry_radio_busy_s: float = 0.0,
        progress: bool = True,
    ) -> str:
        src = local_path.resolve()
        if not src.is_file():
            raise FileNotFoundError(f"Source file not found: {src}")
        size = src.stat().st_size
        if size <= 0 or size > max_bytes:
            raise ValueError(f"File must be between 1 byte and {max_bytes // (1024 * 1024)} MiB.")
        if not remote_dest:
            remote_dest = "/orcsdr/" + src.name
        if (
            not re.fullmatch(r"/orcsdr/[\x20-\x7e]+", remote_dest)
            or ".." in remote_dest
            or "\\" in remote_dest
        ):
            raise ValueError("Destination must be an ASCII path below /orcsdr/ without .. or backslashes.")
        digest = sha256_file(src)
        path_hex = remote_dest.encode("ascii").hex()

        try:
            ready = ""
            deadline = time.monotonic() + max(0.0, retry_radio_busy_s)
            while True:
                self.write_line(f"SD_PUT_BEGIN {size} {digest} {path_hex}")
                reply = self.wait_prefixes(("SD_PUT_READY", "SD_PUT_ERROR"), 15.0)
                if reply.startswith("SD_PUT_READY"):
                    ready = reply
                    break
                if reply == "SD_PUT_ERROR radio_busy" and time.monotonic() < deadline:
                    time.sleep(0.5)
                    continue
                raise RuntimeError(reply)
            m_chunk = re.search(r"chunk=(\d+)", ready)
            if not m_chunk:
                raise RuntimeError(f"Invalid ready response: {ready}")
            chunk_bytes = int(m_chunk.group(1))
            sent = 0
            with src.open("rb") as fh:
                while True:
                    data = fh.read(chunk_bytes)
                    if not data:
                        break
                    self.write_line(f"SD_PUT_CHUNK {len(data)}")
                    data_ready = self.wait_prefixes(("SD_PUT_DATA", "SD_PUT_ERROR"), 15.0)
                    if data_ready.startswith("SD_PUT_ERROR"):
                        raise RuntimeError(data_ready)
                    self.write_bytes(data)
                    ack = self.wait_prefixes(("SD_PUT_ACK", "SD_PUT_ERROR"), 15.0)
                    if ack.startswith("SD_PUT_ERROR"):
                        raise RuntimeError(ack)
                    sent += len(data)
                    if progress:
                        pct = (sent * 100.0) / size
                        print(f"\rCopying to Tab5 microSD: {sent}/{size} bytes ({pct:.1f}%)", end="", file=sys.stderr)
            if progress:
                print("", file=sys.stderr)
            done = self.wait_prefixes(("SD_PUT_DONE", "SD_PUT_ERROR"), 30.0)
            if done.startswith("SD_PUT_ERROR"):
                raise RuntimeError(done)
            if f"sha256={digest}" not in done:
                raise RuntimeError(f"Tab5 returned the wrong digest: {done}")
            return done
        except BaseException:
            try:
                self.write_line("SD_PUT_ABORT")
            except Exception:
                pass
            raise


def check_hosted_pair(
    port: str | None,
    *,
    required_version: str = "3.0.6",
    wait_seconds: float = 25.0,
    baud: int = 115200,
    mock_line: str | None = None,
    dry_run: bool = False,
) -> bool:
    line = mock_line or ""
    if not line and not dry_run:
        resolved = resolve_port(port)
        deadline = time.monotonic() + wait_seconds
        while time.monotonic() < deadline and not line:
            try:
                with OrcSerial(resolved, baud, read_timeout=0.4) as conn:
                    while time.monotonic() < deadline:
                        cand = conn.read_line()
                        if cand and re.search(r"(?:^|\s)RTL_WIFI_HOSTED\s+", cand):
                            line = cand
                            break
            except OSError:
                # Native USB-Serial-JTAG can briefly drop during esp_restart().
                time.sleep(0.5)
    esc = re.escape(required_version)
    ok = bool(
        re.search(r"(?:^|\s)RTL_WIFI_HOSTED\s+", line)
        and re.search(rf"(?:^|\s)host={esc}(?:\s|$)", line)
        and re.search(rf"(?:^|\s)(?:slave|coprocessor)={esc}(?:\s|$)", line)
        and re.search(r"(?:^|\s)match=1(?:\s|$)", line)
    )
    print(f"HOSTED_PAIR_CHECK paired={int(ok)} line={line}")
    return ok


def _cmd_ports(_args: argparse.Namespace) -> int:
    ports = list_serial_ports()
    for p in ports:
        print(p)
    return 0


def _cmd_check_hosted(args: argparse.Namespace) -> int:
    ok = check_hosted_pair(
        args.port,
        required_version=args.required,
        wait_seconds=args.wait,
        baud=args.baud,
        mock_line=args.mock_line,
        dry_run=args.dry_run,
    )
    return 0 if ok else 2


def _cmd_send(args: argparse.Namespace) -> int:
    port = resolve_port(args.port)
    with OrcSerial(port, args.baud, on_line=lambda ln: print(protect_log_line(ln))) as conn:
        time.sleep(0.25)
        conn.discard_input()
        if args.wait_ready:
            conn.wait_device_ready(60.0)
        if args.auth:
            conn.authenticate(Path(args.pairing_key), create_key=args.create_key)
            conn.drain()
        for cmd in args.commands:
            print(f"> {cmd}")
            conn.write_line(cmd)
            now = time.monotonic()
            deadline = now + args.max_seconds
            quiet_until = now + args.quiet_seconds
            next_ping = now + 1.0
            while time.monotonic() < deadline and time.monotonic() < quiet_until:
                if args.auth and time.monotonic() >= next_ping:
                    conn.write_line("PING")
                    next_ping = time.monotonic() + 1.0
                line = conn.read_line()
                if not line or line.startswith("PONG"):
                    continue
                if is_fatal_line(line):
                    raise RuntimeError(f"Device crash/reset detected: {line}")
                quiet_until = time.monotonic() + args.quiet_seconds
    return 0


def _cmd_sd_list(args: argparse.Namespace) -> int:
    port = resolve_port(args.port)
    with OrcSerial(port, args.baud, read_timeout=2.0) as conn:
        conn.discard_input()
        entries = conn.sd_list()
        entries.sort(key=lambda e: (e.modified, e.path), reverse=True)
        print(f"{'Bytes':>12}  {'Modified':>12}  Path")
        for e in entries:
            print(f"{e.bytes:>12}  {e.modified:>12}  {e.path}")
    return 0


def _cmd_sd_get(args: argparse.Namespace) -> int:
    port = resolve_port(args.port)
    with OrcSerial(port, args.baud, read_timeout=2.0) as conn:
        conn.discard_input()
        if args.list or (not args.path and not args.latest_recording):
            entries = conn.sd_list()
            entries.sort(key=lambda e: (e.modified, e.path), reverse=True)
            print(f"{'Bytes':>12}  {'Modified':>12}  Path")
            for e in entries:
                print(f"{e.bytes:>12}  {e.modified:>12}  {e.path}")
            return 0
        result = conn.sd_get(
            args.path,
            Path(args.destination),
            latest_recording=args.latest_recording,
            verify_sha256=not args.no_verify_sha256,
            overwrite=args.overwrite,
        )
        print(json.dumps(result, indent=2))
    return 0


def _cmd_sd_put(args: argparse.Namespace) -> int:
    port = resolve_port(args.port)
    with OrcSerial(port, args.baud, read_timeout=0.5) as conn:
        conn.discard_input()
        done = conn.sd_put(Path(args.path), args.destination)
        print(done)
    return 0


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="OrcSDR serial & SD utility (macOS/POSIX)")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_ports = sub.add_parser("ports", help="List detected USB serial ports")
    p_ports.set_defaults(func=_cmd_ports)

    p_chk = sub.add_parser("check-hosted", help="Check ESP-Hosted host/slave pairing line")
    p_chk.add_argument("--port", default=None)
    p_chk.add_argument("--baud", type=int, default=115200)
    p_chk.add_argument("--required", default="3.0.6")
    p_chk.add_argument("--wait", type=float, default=25.0)
    p_chk.add_argument("--mock-line", default=None)
    p_chk.add_argument("--dry-run", action="store_true")
    p_chk.set_defaults(func=_cmd_check_hosted)

    p_send = sub.add_parser("send", help="Send one or more serial commands and print responses")
    p_send.add_argument("--port", default=None)
    p_send.add_argument("--baud", type=int, default=115200)
    p_send.add_argument("--auth", action="store_true")
    p_send.add_argument("--create-key", action="store_true")
    p_send.add_argument("--wait-ready", action="store_true")
    p_send.add_argument("--pairing-key", default=str(DEFAULT_PAIRING_KEY))
    p_send.add_argument("--quiet-seconds", type=float, default=1.0)
    p_send.add_argument("--max-seconds", type=float, default=5.0)
    p_send.add_argument("commands", nargs="+")
    p_send.set_defaults(func=_cmd_send)

    p_ls = sub.add_parser("sd-list", help="List files under /orcsdr/ on the board microSD")
    p_ls.add_argument("--port", default=None)
    p_ls.add_argument("--baud", type=int, default=115200)
    p_ls.set_defaults(func=_cmd_sd_list)

    p_get = sub.add_parser("sd-get", help="Copy a file from the board microSD")
    p_get.add_argument("path", nargs="?", default=None)
    p_get.add_argument("destination", nargs="?", default=".")
    p_get.add_argument("--port", default=None)
    p_get.add_argument("--baud", type=int, default=115200)
    p_get.add_argument("--latest-recording", action="store_true")
    p_get.add_argument("--list", action="store_true")
    p_get.add_argument("--no-verify-sha256", action="store_true")
    p_get.add_argument("--overwrite", action="store_true")
    p_get.set_defaults(func=_cmd_sd_get)

    p_put = sub.add_parser("sd-put", help="Copy a local file to the board microSD")
    p_put.add_argument("path")
    p_put.add_argument("destination", nargs="?", default=None)
    p_put.add_argument("--port", default=None)
    p_put.add_argument("--baud", type=int, default=115200)
    p_put.set_defaults(func=_cmd_sd_put)

    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())

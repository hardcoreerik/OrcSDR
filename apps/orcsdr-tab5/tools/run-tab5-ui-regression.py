#!/usr/bin/env python3
"""macOS/POSIX equivalent of apps/orcsdr-tab5/tools/run-tab5-ui-regression.ps1."""

from __future__ import annotations

import argparse
import datetime as dt
import json
import random
import re
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO_ROOT / "tools"))
from orcsdr_serial import (  # noqa: E402
    DEFAULT_PAIRING_KEY,
    OrcSerial,
    is_fatal_line,
    protect_log_line,
    resolve_port,
)


def is_sd_bench_failure(line: str) -> bool:
    return bool(re.match(r"^RTL_SD_BENCH_(?:ERROR|INVALID)\b", line))


def parse_ui_state(line: str) -> dict:
    m = re.search(
        r"screen=(\S+) band=(\S+) frequency_hz=(\d+) settings=([01]) fm=([01]) am=([01]) "
        r"p25=([01]) adsb=([01]) lora=([01]) rf24=([01]) home_font=([01]) graphics=([01])",
        line,
    )
    if not m:
        raise RuntimeError(f"Malformed UI status: {line}")
    return {
        "screen": m.group(1).upper(),
        "band": m.group(2).upper(),
        "frequency": int(m.group(3)),
        "active": [int(m.group(i)) for i in range(4, 11)],
        "home_font": int(m.group(11)),
        "graphics": int(m.group(12)),
    }


def is_exclusive_screen(state: dict, screen: str) -> bool:
    active = state["active"]
    if screen == "WIFI_ANALYSIS":
        return active[0] == 0 and active[6] == 1
    expected = {
        "FM": [0, 1, 0, 0, 0, 0, 0],
        "AM": [0, 0, 1, 0, 0, 0, 0],
        "P25": [0, 0, 0, 1, 0, 0, 0],
        "DIGITAL_VOICE": [0, 0, 0, 0, 0, 0, 0],
        "ADSB": [0, 0, 0, 0, 1, 0, 0],
        "LORA": [0, 0, 0, 0, 0, 1, 0],
        "SETTINGS": [1, 0, 0, 0, 0, 0, 0],
        "HOME": [0, 0, 0, 0, 0, 0, 0],
    }
    if screen not in expected:
        return True
    return active == expected[screen]


def parse_health_status(line: str) -> dict:
    m = re.match(
        r"^RTL_HEALTH_STATUS uptime_ms=(\d+) free_heap=(\d+) min_free_heap=(\d+) "
        r"dma_free=(\d+) dma_min=(\d+) dma_largest=(\d+) tasks=(\d+) "
        r"main_stack_hwm=(\d+) reset_reason=(\d+)(?: [a-z_]+=\d+)*$",
        line,
    )
    if not m:
        raise RuntimeError(f"Malformed health status: {line}")
    return {
        "line": line,
        "uptime_ms": int(m.group(1)),
        "free_heap": int(m.group(2)),
        "min_free_heap": int(m.group(3)),
        "dma_free": int(m.group(4)),
        "dma_min": int(m.group(5)),
        "dma_largest": int(m.group(6)),
        "tasks": int(m.group(7)),
        "main_stack_hwm": int(m.group(8)),
        "reset_reason": int(m.group(9)),
    }


def uptime_advanced(prev: int, curr: int) -> bool:
    elapsed = (curr + 0x100000000 - prev) % 0x100000000
    return 0 < elapsed < 0x80000000


def assert_health_status(health: dict) -> None:
    if (
        health["free_heap"] == 0
        or health["dma_free"] == 0
        or health["dma_largest"] == 0
        or health["tasks"] == 0
        or health["main_stack_hwm"] == 0
    ):
        raise RuntimeError(f"Device reported exhausted memory or stack: {health['line']}")


def parse_radio_frequency(line: str) -> dict:
    m = re.match(r"^RTL_FREQ_STATUS band=(\S+) frequency_hz=(\d+) mode=(.+)$", line)
    if not m:
        raise RuntimeError(f"Malformed frequency status: {line}")
    return {"band": m.group(1).upper(), "frequency": int(m.group(2)), "mode": m.group(3)}


def parse_signal_status(line: str) -> dict:
    m = re.match(
        r"^RTL_SIGNAL_STATUS band=(\S+) frequency_hz=(\d+) signal_dbfs_tenths=(-?\d+) "
        r"stereo_locked=([01]) left_dbfs_tenths=(-?\d+) right_dbfs_tenths=(-?\d+) "
        r"rds_carrier=([01]) rds_signal_tenths=(-?\d+) pilot_env_thou=(\d+)"
        r"(?: filter_hz=(\d+))?",
        line,
    )
    if not m:
        raise RuntimeError(f"Malformed signal status: {line}")
    return {
        "band": m.group(1).upper(),
        "frequency": int(m.group(2)),
        "signal_tenths": int(m.group(3)),
        "stereo_locked": int(m.group(4)),
        "filter_hz": int(m.group(10)) if m.group(10) is not None else 0,
    }


def parse_driver_status(line: str) -> dict:
    pat = (
        r'version=(\S+) state=(\S+) profile=(\d+) profile_name="([^"]+)" provisional=([01]) '
        r"device_caps=(0x[0-9a-fA-F]+) library_caps=(0x[0-9a-fA-F]+).*gain_auto_cap=([01]) "
        r"rtl_agc_cap=([01]) gain_cap=([01]) bias_cap=([01]) mode=(AUTO|MANUAL) "
        r"gain_tenth_db=(-?\d+) rtl_agc=([01]) bias=([01]) bytes=(\d+) blocks=(\d+) "
        r"effective_sps=(\d+) overruns=(\d+) drops=(\d+) shadow_ok=([01]) metrics_ok=([01]) "
        r"frequency_hz=(\d+) frequency_ok=([01]) route=(\S+)"
    )
    m = re.search(pat, line)
    if not m:
        raise RuntimeError(f"Malformed driver status: {line}")
    st = {
        "version": m.group(1),
        "state": m.group(2),
        "profile": int(m.group(3)),
        "profile_name": m.group(4),
        "provisional": int(m.group(5)),
        "device_caps": int(m.group(6), 16),
        "library_caps": int(m.group(7), 16),
        "gain_auto_cap": int(m.group(8)),
        "rtl_agc_cap": int(m.group(9)),
        "gain_cap": int(m.group(10)),
        "bias_cap": int(m.group(11)),
        "mode": m.group(12),
        "gain": int(m.group(13)),
        "rtl_agc": int(m.group(14)),
        "bias": int(m.group(15)),
        "bytes": int(m.group(16)),
        "blocks": int(m.group(17)),
        "effective_sps": int(m.group(18)),
        "overruns": int(m.group(19)),
        "drops": int(m.group(20)),
        "shadow_ok": int(m.group(21)),
        "metrics_ok": int(m.group(22)),
        "frequency": int(m.group(23)),
        "frequency_ok": int(m.group(24)),
        "route": m.group(25),
    }
    m_bw = re.search(r" bw_requested_hz=(\d+) bw_applied_hz=(\d+)$", line)
    if m_bw:
        st["bw_requested"] = int(m_bw.group(1))
        st["bw_applied"] = int(m_bw.group(2))
    return st


def parse_offset_status(line: str) -> dict:
    m = re.match(
        r"^RTL_OFFSET_STATUS cap=1 requested=([01]) applied_offset_hz=(\d+) "
        r"tuner_lo_hz=(\d+) iq_center_hz=(\d+) correction=hardware "
        r"additional_offset_mixer=0 result=ESP_OK$",
        line,
    )
    if not m:
        raise RuntimeError(f"Malformed or unapplied offset metadata: {line}")
    return {
        "requested": bool(int(m.group(1))),
        "applied_offset": int(m.group(2)),
        "tuner_lo": int(m.group(3)),
        "iq_center": int(m.group(4)),
    }


def get_driver_regression_frequencies(profile: int) -> list[tuple[int, bool]]:
    if profile == 5:  # ESP_RTL_SDR_PROFILE_E4000 (64-1700 MHz)
        minimum, maximum = 64000000, 1700000000
        freqs = [
            24000, 100000, 28800000, 63999999, 64000000, 96100000,
            162400000, 433000000, 1090000000, 1700000000, 1700000001, 1750000000,
        ]
    else:
        minimum = 100000 if profile == 3 else 24000
        maximum = 1750000000 if profile == 3 else 1766000000
        freqs = [
            24000, 100000, 1000000, 10000000, 23999999, 24000000,
            24000001, 28799999, 28800000, 28800001, 96100000,
            162400000, 433000000, 1090000000, 1750000000, 1766000000,
        ]
    return [(f, minimum <= f <= maximum) for f in freqs]


def assert_driver_regression_status(self_check: str, status: dict) -> None:
    m = re.match(
        r"^RTL_DRIVER_SELF_CHECK pass=1 version=\S+ profile=(\d+) "
        r"device_caps=(0x[0-9a-fA-F]+) required=(0x[0-9a-fA-F]+)$",
        self_check,
    )
    if not m:
        raise RuntimeError(f"Driver self-check failed: {self_check}")
    profile = int(m.group(1))
    caps = int(m.group(2), 16)
    required = int(m.group(3), 16)
    if (
        profile != status["profile"]
        or caps != status["device_caps"]
        or (caps & required) != required
        or (caps & 0x10B) != 0x10B
        or status["state"] != "STREAMING"
        or status["bytes"] == 0
        or status["effective_sps"] == 0
        or status["shadow_ok"] != 1
        or status["metrics_ok"] != 1
        or status["frequency_ok"] != 1
    ):
        raise RuntimeError("Driver capabilities, streaming, or status getters failed validation.")
    for field, bit in (
        ("gain_cap", 0x8000),
        ("gain_auto_cap", 0x40000),
        ("rtl_agc_cap", 0x80000),
        ("bias_cap", 0x20),
    ):
        if status[field] != int((caps & bit) != 0):
            raise RuntimeError(f"Driver capability getter mismatch: {field}")


def run_self_check() -> None:
    assert protect_log_line("AUTH_OK 0123456789abcdef") == "AUTH_OK [redacted]"
    assert is_fatal_line("Guru Meditation Error: Core 1 panic")
    assert is_fatal_line("ESP-ROM:esp32p4-eco2-20240710")
    assert not is_fatal_line("RTL_UI_STATUS screen=home band=FM frequency_hz=96144000")
    audio = json.loads(
        '{"type":"rtl_audio_test","speaker_enabled":1,"speaker_running":1,'
        '"headphone_connected":1,"internal_speaker_muted":1,"audio_chunks":42}'
    )
    assert audio["speaker_running"] == 1 and audio["audio_chunks"] == 42
    assert is_sd_bench_failure("RTL_SD_BENCH_ERROR open_failed")
    assert is_sd_bench_failure("RTL_SD_BENCH_INVALID size")
    assert not is_sd_bench_failure("RTL_SD_BENCH_DONE pass=1")
    assert is_exclusive_screen({"active": [0, 0, 0, 0, 1, 0, 0]}, "ADSB")
    assert not is_exclusive_screen({"active": [0, 1, 0, 0, 1, 0, 0]}, "ADSB")
    assert is_exclusive_screen({"active": [0, 1, 0, 0, 0, 0, 1]}, "WIFI_ANALYSIS")
    h = parse_health_status(
        "RTL_HEALTH_STATUS uptime_ms=123 free_heap=456 min_free_heap=400 dma_free=300 "
        "dma_min=250 dma_largest=200 tasks=12 main_stack_hwm=2048 reset_reason=1 internal_free=350"
    )
    assert_health_status(h)
    assert uptime_advanced(4294967290, 5)
    assert not uptime_advanced(5000, 100)
    assert not uptime_advanced(100, 100)
    fq = parse_radio_frequency("RTL_FREQ_STATUS band=P25 frequency_hz=453925000 mode=P25 C4FM")
    assert fq["band"] == "P25" and fq["frequency"] == 453925000 and fq["mode"] == "P25 C4FM"
    sig = parse_signal_status(
        "RTL_SIGNAL_STATUS band=AM frequency_hz=590000 signal_dbfs_tenths=-321 stereo_locked=0 "
        "left_dbfs_tenths=-400 right_dbfs_tenths=-400 rds_carrier=0 rds_signal_tenths=-900 "
        "pilot_env_thou=0 filter_hz=6000 lo_nudge=0"
    )
    assert sig["signal_tenths"] == -321 and sig["filter_hz"] == 6000
    drv = parse_driver_status(
        'RTL_DRIVER_STATUS installed=1 version=0.9.0 state=STREAMING profile=2 '
        'profile_name="blog_v3_r820t2" provisional=0 device_caps=0x0001fbd9 '
        "library_caps=0x000fffff delivery=callback gain_auto_cap=1 rtl_agc_cap=1 "
        "gain_cap=1 bias_cap=0 mode=MANUAL gain_tenth_db=-10 rtl_agc=0 bias=0 "
        "bytes=200000 blocks=50 effective_sps=2400000 overruns=0 drops=0 shadow_ok=1 "
        "metrics_ok=1 frequency_hz=96113000 frequency_ok=1 route=TUNER "
        "bw_requested_hz=200000 bw_applied_hz=200000"
    )
    assert drv["gain"] == -10 and drv["bw_requested"] == 200000 and drv["bw_applied"] == 200000
    off = parse_offset_status(
        "RTL_OFFSET_STATUS cap=1 requested=1 applied_offset_hz=2040000 "
        "tuner_lo_hz=97960000 iq_center_hz=100000000 correction=hardware "
        "additional_offset_mixer=0 result=ESP_OK"
    )
    assert off["requested"] and off["applied_offset"] == 2040000
    e4k = dict(get_driver_regression_frequencies(5))
    assert not e4k[63999999] and e4k[64000000] and e4k[1700000000] and not e4k[1700000001]
    assert not e4k[24000] and not e4k[1750000000]
    print("RTL_UI_SOAK_SELF_CHECK pass=1")


class Runner:
    def __init__(self, args: argparse.Namespace) -> None:
        self.args = args
        self.log_path: Path | None = Path(args.log_path).resolve() if args.log_path else None
        if self.log_path:
            self.log_path.parent.mkdir(parents=True, exist_ok=True)
        self.splash_gate_restore = False
        self.conn: OrcSerial | None = None

    def log(self, line: str) -> None:
        safe = protect_log_line(line)
        print(safe)
        if self.log_path:
            with self.log_path.open("a", encoding="utf-8") as fh:
                fh.write(safe + "\n")

    def send_and_wait(self, cmd: str, pattern: str, timeout: float | None = None) -> str:
        assert self.conn is not None
        return self.conn.send_and_wait(cmd, pattern, timeout or self.args.timeout_seconds)

    def authenticate(self) -> None:
        assert self.conn is not None
        self.conn.authenticate(Path(self.args.pairing_key), send_pair=True, timeout=self.args.timeout_seconds)
        self.log("RTL_UI_SOAK_AUTH verified=1")
        self.conn.drain()

    def disable_splash_gate(self) -> None:
        try:
            st = self.send_and_wait("RTL_SPLASH_GATE STATUS", r"^RTL_SPLASH_GATE enabled=[01]$", 5.0)
        except Exception:
            self.log("RTL_UI_SOAK_SPLASH_GATE unsupported=1")
            return
        if st.endswith("1"):
            self.send_and_wait("RTL_SPLASH_GATE OFF", r"^RTL_SPLASH_GATE enabled=0$", 5.0)
            self.splash_gate_restore = True
        self.log("RTL_UI_SOAK_SPLASH_GATE enabled=0")

    def restore_splash_gate(self) -> None:
        if not self.splash_gate_restore or self.conn is None:
            return
        try:
            self.conn.wait_device_ready(60.0)
            self.authenticate()
            self.send_and_wait("RTL_SPLASH_GATE ON", r"^RTL_SPLASH_GATE enabled=1$", 5.0)
            self.splash_gate_restore = False
            self.log("RTL_UI_SOAK_SPLASH_GATE enabled=1 restored=1")
        except Exception as exc:
            self.log(f"RTL_UI_SOAK_SPLASH_GATE restore_failed=1 hint=send_RTL_SPLASH_GATE_ON error={exc}")

    def reset_device_baseline(self) -> None:
        assert self.conn is not None
        self.conn.wait_device_ready(60.0)
        self.authenticate()
        if not self.args.driver_regression:
            self.disable_splash_gate()
        self.send_and_wait("RTL_RESET", r"^RTL_RESETTING$")
        self.log("RTL_UI_SOAK_RESET serial=1")
        time.sleep(1.0)
        self.conn.discard_input()
        self.conn.wait_device_ready(60.0, 11000)
        self.log("RTL_UI_SOAK_RESET_RESULT pass=1")

    def get_ui_state(self) -> dict:
        return parse_ui_state(self.send_and_wait("RTL_UI STATUS", r"^RTL_UI_STATUS "))

    def wait_ui_state(self, screen: str, band: str) -> dict:
        assert self.conn is not None
        deadline = time.monotonic() + self.args.timeout_seconds
        last = {}
        while time.monotonic() < deadline:
            self.conn.write_line("PING")
            last = self.get_ui_state()
            if (
                last["screen"] == screen
                and last["band"] == band
                and (screen == "ADSB" or last["home_font"] == 1)
                and is_exclusive_screen(last, screen)
            ):
                return last
            time.sleep(0.25)
        raise RuntimeError(
            f"UI state did not reach exclusive screen={screen} band={band}; "
            f"last={last.get('screen')}/{last.get('band')} active={last.get('active')}"
        )

    def open_ui(self, target: str, expected_band: str) -> dict:
        self.send_and_wait(f"RTL_UI OPEN {target}", rf"^RTL_UI_OPEN_OK target={re.escape(target)}$")
        return self.wait_ui_state(target, expected_band)

    def watch_responsive(self, seconds: int, screen: str, band: str) -> None:
        assert self.conn is not None
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            self.conn.write_line("PING")
            self.wait_ui_state(screen, band)
            time.sleep(0.4)

    def get_audio_status(self) -> dict:
        return json.loads(self.send_and_wait("RTL_AUDIO_TEST STATUS", r'^\{"type":"rtl_audio_test"'))

    def assert_fm_audio_progress(self) -> None:
        deadline = time.monotonic() + 10.0
        first = self.get_audio_status()
        next_st = first
        while time.monotonic() < deadline:
            time.sleep(0.5)
            next_st = self.get_audio_status()
            if (
                next_st.get("speaker_enabled") == 1
                and next_st.get("speaker_running") == 1
                and next_st.get("audio_chunks", 0) > first.get("audio_chunks", 0)
            ):
                return
        raise RuntimeError(
            f"FM audio did not recover: enabled={next_st.get('speaker_enabled')} "
            f"running={next_st.get('speaker_running')} chunks_before={first.get('audio_chunks')} "
            f"chunks_after={next_st.get('audio_chunks')}"
        )

    def get_driver_status(self) -> dict:
        line = ""
        for _ in range(3):
            line = self.send_and_wait("RTL_DRIVER STATUS", r"^RTL_DRIVER_STATUS ")
            try:
                return parse_driver_status(line)
            except Exception:
                pass
        raise RuntimeError(f"Malformed driver status: {line}")

    def wait_rtl_connected(self) -> None:
        deadline = time.monotonic() + 30.0
        status = ""
        while time.monotonic() < deadline:
            status = self.send_and_wait("RTL_STATUS", r"^RTL_SDR_STATUS ", 20.0)
            if "connected=true " in status:
                return
            time.sleep(0.5)
        raise RuntimeError(f"RTL-SDR did not enumerate: {status}")

    def run_sd_benchmark(self) -> None:
        assert self.conn is not None
        self.conn.write_line(f"RTL_SD_BENCH {self.args.sd_benchmark_mib}")
        deadline = time.monotonic() + 300.0
        while time.monotonic() < deadline:
            line = self.conn.read_line()
            if not line:
                continue
            if is_fatal_line(line):
                raise RuntimeError(f"Device crash/reset detected: {line}")
            if is_sd_bench_failure(line):
                raise RuntimeError(f"SD benchmark rejected: {line}")
            m = re.match(r"^RTL_SD_BENCH_DONE pass=([01])$", line)
            if m:
                if m.group(1) != "1":
                    raise RuntimeError("SD benchmark failed.")
                return
        raise TimeoutError("Timed out waiting for SD benchmark.")

    def run_driver_regression(self) -> None:
        assert self.conn is not None
        self.conn.wait_device_ready(60.0)
        self.authenticate()
        deadline = time.monotonic() + 30.0
        initial = {}
        while time.monotonic() < deadline:
            initial = self.get_driver_status()
            if initial["state"] == "STREAMING" and initial["bytes"] > 0 and initial["effective_sps"] > 0:
                break
            time.sleep(0.5)
        if initial.get("state") != "STREAMING" or initial.get("bytes", 0) == 0:
            raise RuntimeError(f"Driver test requires active IQ streaming; state={initial.get('state')} bytes={initial.get('bytes')}")
        self_check = self.send_and_wait("RTL_DRIVER SELF_CHECK", r"^RTL_DRIVER_SELF_CHECK ")
        assert_driver_regression_status(self_check, initial)
        has_direct = (initial["device_caps"] & 0x40) != 0
        has_hf_up = (initial["device_caps"] & 0x20000) != 0
        last = initial

        def assert_continuity(st: dict, prev: dict, action: str) -> None:
            if (
                st["state"] != "STREAMING"
                or st["effective_sps"] <= 0
                or st["bytes"] <= prev["bytes"]
                or st["shadow_ok"] != 1
                or st["metrics_ok"] != 1
                or st["frequency_ok"] != 1
            ):
                raise RuntimeError(f"Unhealthy IQ stream after {action}: {json.dumps(st)}")

        def test_transition(cmd: str, mode: str = "", gain: int = -1, rtl_agc: int = -1, bias: int = -1) -> None:
            nonlocal last
            reply = self.send_and_wait(cmd, r"^RTL_DRIVER_RESULT ")
            if "accepted=1 result=ESP_OK" not in reply:
                raise RuntimeError(f"Driver request rejected: {reply}")
            time.sleep(2.0)
            nxt = self.get_driver_status()
            if (
                (mode and nxt["mode"] != mode)
                or (gain >= 0 and nxt["gain"] != gain)
                or (rtl_agc >= 0 and nxt["rtl_agc"] != rtl_agc)
                or (bias >= 0 and nxt["bias"] != bias)
            ):
                raise RuntimeError(f"Shadow mismatch after {cmd}")
            assert_continuity(nxt, last, cmd)
            if nxt["overruns"] > initial["overruns"] + 16 or nxt["drops"] > initial["drops"] + 16:
                raise RuntimeError(f"Drop counters grew excessively after {cmd}")
            self.log(
                f"RTL_DRIVER_REGRESSION_STEP command={cmd.replace(' ', '_')} pass=1 "
                f"bytes={nxt['bytes']} effective_sps={nxt['effective_sps']} "
                f"overruns={nxt['overruns']} drops={nxt['drops']}"
            )
            last = nxt

        def test_frequency(freq: int, route: str, accepted: bool = True) -> None:
            nonlocal last
            reply = self.send_and_wait(f"RTL_DRIVER TUNE {freq}", r"^RTL_DRIVER_RESULT ")
            if not accepted:
                if not reply.endswith("accepted=0 result=ESP_RTL_SDR_ERR_BAD_FREQ"):
                    raise RuntimeError(f"Invalid frequency was not rejected: {reply}")
                time.sleep(0.25)
                nxt = self.get_driver_status()
                if (
                    nxt["state"] != "STREAMING"
                    or nxt["frequency"] != last["frequency"]
                    or nxt["route"] != last["route"]
                    or nxt["bytes"] <= last["bytes"]
                    or nxt["shadow_ok"] != 1
                    or nxt["metrics_ok"] != 1
                    or nxt["frequency_ok"] != 1
                ):
                    raise RuntimeError(f"Rejected frequency disrupted tuning or IQ: {freq}")
                self.log(f"RTL_DRIVER_REGRESSION_REJECT pass=1 requested_hz={freq} reported_hz={nxt['frequency']} bytes={nxt['bytes']}")
                last = nxt
                return
            if "accepted=1 result=ESP_OK" not in reply:
                raise RuntimeError(f"Driver tune rejected: {reply}")
            td = time.monotonic() + 10.0
            nxt = last
            while time.monotonic() < td:
                time.sleep(0.25)
                nxt = self.get_driver_status()
                if (
                    nxt["state"] == "STREAMING"
                    and nxt["effective_sps"] > 0
                    and nxt["frequency"] == freq
                    and nxt["frequency_ok"] == 1
                    and nxt["route"] == route
                    and nxt["bytes"] > last["bytes"]
                ):
                    break
            if nxt["frequency"] != freq or nxt["frequency_ok"] != 1 or nxt["route"] != route:
                raise RuntimeError(f"Exact-frequency mismatch after {freq} Hz: {json.dumps(nxt)}")
            assert_continuity(nxt, last, f"TUNE {freq}")
            if nxt["overruns"] > last["overruns"] + 16 or nxt["drops"] > last["drops"] + 16:
                raise RuntimeError(f"Drop counters grew excessively after {freq} Hz")
            self.log(
                f"RTL_DRIVER_REGRESSION_FREQ pass=1 requested_hz={freq} reported_hz={nxt['frequency']} "
                f"route={nxt['route']} bytes={nxt['bytes']} effective_sps={nxt['effective_sps']} "
                f"overruns={nxt['overruns']} drops={nxt['drops']}"
            )
            last = nxt

        try:
            for freq, accepted in get_driver_regression_frequencies(initial["profile"]):
                if has_direct and freq < 24000000:
                    route = "DIRECT_Q"
                elif has_hf_up and freq < 28800000:
                    route = "HF_UPCONVERTER"
                else:
                    route = "TUNER"
                test_frequency(freq, route, accepted)
            test_frequency(96100000, "TUNER", True)
            if initial["gain_cap"]:
                test_transition("RTL_DRIVER GAINMODE MANUAL", mode="MANUAL")
                test_transition("RTL_DRIVER GAIN 297", mode="MANUAL", gain=297)
            if initial["gain_auto_cap"]:
                test_transition("RTL_DRIVER GAINMODE AUTO", mode="AUTO")
            if initial["rtl_agc_cap"]:
                test_transition("RTL_DRIVER RTLAGC ON", rtl_agc=1)
                test_transition("RTL_DRIVER RTLAGC OFF", rtl_agc=0)
            if self.args.test_bias_tee and initial["bias_cap"]:
                target = 1 - initial["bias"]
                test_transition(f"RTL_DRIVER BIAS {'ON' if target else 'OFF'}", bias=target)
        finally:
            def restore(cmd: str) -> None:
                r = self.send_and_wait(cmd, r"^RTL_DRIVER_RESULT ")
                if not r.endswith("accepted=1 result=ESP_OK"):
                    raise RuntimeError(f"Driver restoration rejected: {r}")

            if initial["gain_cap"]:
                restore(f"RTL_DRIVER GAIN {initial['gain']}")
            if initial["gain_auto_cap"]:
                restore(f"RTL_DRIVER GAINMODE {initial['mode']}")
            if initial["rtl_agc_cap"]:
                restore(f"RTL_DRIVER RTLAGC {'ON' if initial['rtl_agc'] else 'OFF'}")
            if self.args.test_bias_tee and initial["bias_cap"]:
                restore(f"RTL_DRIVER BIAS {'ON' if initial['bias'] else 'OFF'}")
            restore(f"RTL_DRIVER TUNE {initial['frequency']}")
            rd = time.monotonic() + 10.0
            restored = last
            while time.monotonic() < rd:
                time.sleep(0.25)
                restored = self.get_driver_status()
                if (
                    restored["state"] == "STREAMING"
                    and restored["effective_sps"] > 0
                    and restored["frequency"] == initial["frequency"]
                    and restored["frequency_ok"] == 1
                    and restored["bytes"] > last["bytes"]
                    and (not initial["gain_auto_cap"] or restored["mode"] == initial["mode"])
                ):
                    break
            assert_continuity(restored, last, "restoration")
            if (
                restored["frequency"] != initial["frequency"]
                or (initial["gain_cap"] and restored["gain"] != initial["gain"])
                or (initial["gain_auto_cap"] and restored["mode"] != initial["mode"])
                or (initial["rtl_agc_cap"] and restored["rtl_agc"] != initial["rtl_agc"])
                or (self.args.test_bias_tee and initial["bias_cap"] and restored["bias"] != initial["bias"])
            ):
                raise RuntimeError(
                    f"Driver restoration did not recover initial settings: "
                    f"expected={json.dumps(initial)} actual={json.dumps(restored)}"
                )
            self.log("RTL_DRIVER_REGRESSION_RESTORE pass=1")

        bias_tested = int(bool(initial["bias_cap"] and self.args.test_bias_tee))
        self.log(
            f"RTL_DRIVER_REGRESSION_RESULT pass=1 version={initial['version']} "
            f"profile={initial['profile_name']} bias_tested={bias_tested} "
            "evidence=capabilities+exact_frequency+route+iq_continuity"
        )

    def run_radio_scan(self) -> None:
        assert self.conn is not None
        self.conn.wait_device_ready(60.0, 11000)
        self.authenticate()
        self.wait_rtl_connected()
        initial = self.get_ui_state()
        baseline = None
        prev_uptime = 0
        cycles = self.args.cycles or 10
        try:
            for cycle in range(0, cycles + 1):
                self.open_ui("FM", "FM")
                self.send_and_wait("RTL_PRESET_SCAN", r"^RTL_PRESET_SCAN_QUEUED$")
                self.conn.wait_matching(r"^RTL_PRESET_SCAN start$", 20.0)
                self.open_ui("P25", "P25")
                p25 = parse_radio_frequency(self.send_and_wait("RTL_FREQ", r"^RTL_FREQ_STATUS "))
                if p25["band"] != "P25":
                    raise RuntimeError(f"FM scan restored stale state after takeover: band={p25['band']}")
                self.conn.write_line("RTL_P25_SCAN")
                self.conn.wait_matching(r"^RTL_P25_SURVEY start candidates=\d+ dwell_ms=1500$", 30.0)
                self.open_ui("LORA", "LORA")
                time.sleep(self.args.dwell_seconds)
                lora = parse_radio_frequency(self.send_and_wait("RTL_FREQ", r"^RTL_FREQ_STATUS "))
                if lora["band"] != "LORA":
                    raise RuntimeError(f"P25 survey restored stale state after takeover: band={lora['band']}")
                health = parse_health_status(self.send_and_wait("RTL_HEALTH", r"^RTL_HEALTH_STATUS "))
                assert_health_status(health)
                if prev_uptime and not uptime_advanced(prev_uptime, health["uptime_ms"]):
                    raise RuntimeError(f"Device uptime did not advance; reset suspected: {health['line']}")
                prev_uptime = health["uptime_ms"]
                if cycle == 0:
                    baseline = health
                    self.log(
                        f"RTL_RADIO_SCAN_WARMUP pass=1 free_heap={health['free_heap']} "
                        f"dma_free={health['dma_free']} dma_largest={health['dma_largest']} "
                        f"stack_hwm={health['main_stack_hwm']}"
                    )
                else:
                    assert baseline is not None
                    heap_delta = health["free_heap"] - baseline["free_heap"]
                    dma_delta = health["dma_free"] - baseline["dma_free"]
                    if heap_delta < -4096 or dma_delta < -2048 or health["dma_largest"] < 20480:
                        raise RuntimeError(
                            f"Radio scan memory regression: heap_delta={heap_delta} "
                            f"dma_delta={dma_delta} dma_largest={health['dma_largest']}"
                        )
                    self.log(
                        f"RTL_RADIO_SCAN_CYCLE cycle={cycle} pass=1 heap_delta={heap_delta} "
                        f"dma_delta={dma_delta} free_heap={health['free_heap']} "
                        f"dma_largest={health['dma_largest']} stack_hwm={health['main_stack_hwm']}"
                    )
            self.log(f"RTL_RADIO_SCAN_RESULT pass=1 cycles={cycles} lines={self.conn.lines_seen}")
        finally:
            try:
                if initial["band"] in ("FM", "AM", "WX", "CB", "LORA", "BROWSE", "ADSB", "P25"):
                    self.send_and_wait(f"RTL_TUNE {initial['band']} {initial['frequency']}", r"^RTL_TUNE_(?:OK|UNAVAILABLE|INVALID)")
                self.send_and_wait(f"RTL_UI OPEN {initial['screen']}", r"^RTL_UI_OPEN_(?:OK|INVALID)")
            except Exception as exc:
                print(f"WARNING: Could not restore initial device state: {exc}", file=sys.stderr)

    def run_soak(self, port: str) -> None:
        assert self.conn is not None
        cycles = self.args.cycles
        if self.args.profile:
            commit = subprocess.check_output(["git", "-C", str(REPO_ROOT), "rev-parse", "--short", "HEAD"], text=True).strip()
            self.log(f"RTL_UI_SOAK_BEGIN profile={self.args.profile} cycles={cycles} seed={self.args.seed} port={port} commit={commit}")
            if self.log_path:
                self.log(f"RTL_UI_SOAK_LOG path={self.log_path}")

        self.conn.wait_device_ready(60.0)
        self.authenticate()
        self.wait_rtl_connected()
        initial = self.get_ui_state()
        init_verb = None
        sound_was_on = None
        rng = random.Random(self.args.seed)
        try:
            verb = self.send_and_wait("RTL_SERIAL VERBOSITY", r"^RTL_SERIAL_VERBOSITY mode=(?:QUIET|NORMAL|DEBUG|TRACE)$")
            init_verb = verb.split("=")[-1]
            self.send_and_wait("RTL_SERIAL VERBOSITY QUIET", r"^RTL_SERIAL_VERBOSITY_OK mode=QUIET$")
            snd = self.send_and_wait("RTL_SOUND", r"^RTL_SOUND_STATUS enabled=[01]$")
            sound_was_on = snd.endswith("1")
            if not sound_was_on:
                self.send_and_wait("RTL_SOUND ON", r"^RTL_SOUND_OK enabled=1$")

            self.open_ui("FM", "FM")
            self.assert_fm_audio_progress()
            for cycle in range(1, cycles + 1):
                targets = [("ADSB", "ADSB"), ("LORA", "LORA"), ("DIGITAL_VOICE", "")]
                if self.args.profile in ("Stress", "Overnight"):
                    rng.shuffle(targets)
                last_band = "FM"
                for screen, band in targets:
                    if screen == "DIGITAL_VOICE":
                        self.conn.write_line("PING")
                        band = self.get_ui_state()["band"]
                    last_band = band
                    self.open_ui(screen, band)
                    self.watch_responsive(self.args.dwell_seconds, screen, band)
                    self.open_ui("HOME", band)
                    self.watch_responsive(self.args.dwell_seconds, "HOME", band)
                gfx_before = self.get_ui_state()["graphics"]
                self.open_ui("SETTINGS", last_band)
                self.watch_responsive(self.args.dwell_seconds, "SETTINGS", last_band)
                home_after = self.open_ui("HOME", last_band)
                if home_after["graphics"] != gfx_before:
                    raise RuntimeError(f"Settings navigation did not restore graphics: before={gfx_before} after={home_after['graphics']}")
                self.open_ui("RF_LAB", last_band)
                self.send_and_wait("RTL_LAB SELF_CHECK", r"^RTL_LAB_SELF_CHECK pass=1$")
                self.send_and_wait("RTL_LAB PAGE CONTROLS", r"^RTL_LAB_OK page=CONTROLS$")
                self.watch_responsive(self.args.dwell_seconds, "RF_LAB", last_band)
                self.send_and_wait("RTL_LAB CLOSE", r"^RTL_LAB_OK close=queued$")
                self.wait_ui_state("HOME", last_band)
                self.open_ui("FM", "FM")
                self.assert_fm_audio_progress()
                if cycle == 1 or cycle % 5 == 0:
                    self.send_and_wait("RTL_SOUND OFF", r"^RTL_SOUND_OK enabled=0$")
                    self.send_and_wait("RTL_SOUND", r"^RTL_SOUND_STATUS enabled=0$")
                    self.send_and_wait("RTL_SOUND ON", r"^RTL_SOUND_OK enabled=1$")
                    self.send_and_wait("RTL_SOUND", r"^RTL_SOUND_STATUS enabled=1$")
                    self.assert_fm_audio_progress()
                    self.log("RTL_UI_SOAK_SOUND pass=1")
                if (
                    self.args.profile in ("Stress", "Overnight")
                    and self.args.wifi_every > 0
                    and cycle % self.args.wifi_every == 0
                ):
                    self.assert_wifi_cycle()
                    self.open_ui("FM", "FM")
                    self.assert_fm_audio_progress()
                assert_health_status(parse_health_status(self.send_and_wait("RTL_HEALTH", r"^RTL_HEALTH_STATUS ")))
                self.log(f"RTL_UI_SOAK_CYCLE cycle={cycle} pass=1")
            self.log(f"RTL_UI_SOAK_RESULT pass=1 cycles={cycles} lines={self.conn.lines_seen}")
        finally:
            try:
                if initial["band"] in ("FM", "AM", "WX", "CB", "LORA", "BROWSE", "ADSB", "P25"):
                    self.send_and_wait(f"RTL_TUNE {initial['band']} {initial['frequency']}", r"^RTL_TUNE_(?:OK|UNAVAILABLE|INVALID)")
                self.send_and_wait(f"RTL_UI OPEN {initial['screen']}", r"^RTL_UI_OPEN_(?:OK|INVALID)")
                if sound_was_on is False:
                    self.send_and_wait("RTL_SOUND OFF", r"^RTL_SOUND_OK enabled=0$")
                if init_verb:
                    self.send_and_wait(f"RTL_SERIAL VERBOSITY {init_verb}", rf"^RTL_SERIAL_VERBOSITY_OK mode={init_verb}$")
            except Exception as exc:
                print(f"WARNING: Could not restore initial device state: {exc}", file=sys.stderr)

    def assert_wifi_cycle(self) -> None:
        self.send_and_wait("RTL_UI ACTION SETTINGS WIFI_POWER 0", r"^RTL_UI_ACTION_OK$", 20.0)
        self.send_and_wait("RTL_WIFI_STATUS", r"^RTL_WIFI_STATUS station=0 .*connected=0 ", 20.0)
        self.send_and_wait("RTL_UI ACTION SETTINGS WIFI_POWER 1", r"^RTL_UI_ACTION_OK$", 20.0)
        self.send_and_wait("RTL_WIFI_SCAN", r"^RTL_WIFI_SCAN_QUEUED$")
        deadline = time.monotonic() + 45.0
        status = ""
        while time.monotonic() < deadline:
            time.sleep(1.0)
            status = self.send_and_wait("RTL_WIFI_STATUS", r"^RTL_WIFI_STATUS ", 10.0)
            if re.search(r"station=1 .*scanning=0 ", status):
                break
        if not re.search(r"station=1 .*scanning=0 ", status):
            raise RuntimeError(f"Wi-Fi scan did not finish: {status}")
        if "saved_profiles=0" in status:
            raise RuntimeError("Wi-Fi cycle requires at least one saved profile.")
        self.send_and_wait("RTL_WIFI_CONNECT_SAVED", r"^RTL_WIFI_CONNECT_(?:QUEUED|ERROR)", 10.0)
        deadline = time.monotonic() + 45.0
        status = ""
        while time.monotonic() < deadline:
            time.sleep(1.0)
            status = self.send_and_wait("RTL_WIFI_STATUS", r"^RTL_WIFI_STATUS ", 10.0)
            if "connected=1 " in status:
                break
        if "connected=1 " not in status:
            raise RuntimeError(f"Wi-Fi did not reconnect: {status}")
        assert_health_status(parse_health_status(self.send_and_wait("RTL_HEALTH", r"^RTL_HEALTH_STATUS ")))
        self.log("RTL_UI_SOAK_WIFI pass=1")

    def wait_c6_update_reboot(self, port: str, before_uptime_ms: int, timeout: float = 120.0) -> None:
        assert self.conn is not None
        deadline = time.monotonic() + timeout
        next_poll = time.monotonic() + 1.0
        reboot_seen = False
        boot_re = re.compile(r"ESP-ROM:|rst:0x|BOOT_STAGE |RTL_RESET_REASON ")
        crash_re = re.compile(r"Guru Meditation|panic(?:ked|'ed)?|assert failed|abort\(|task watchdog|interrupt wdt|brownout detector", re.IGNORECASE)
        while time.monotonic() < deadline:
            try:
                now = time.monotonic()
                if now >= next_poll:
                    self.conn.write_line("RTL_HEALTH")
                    next_poll = now + 2.0
                line = self.conn.read_line()
            except OSError:
                # Native USB-Serial-JTAG drops briefly during esp_restart().
                reboot_seen = True
                self.conn.close()
                time.sleep(1.0)
                while time.monotonic() < deadline:
                    try:
                        self.conn = OrcSerial(port, self.args.baud, read_timeout=0.25, write_timeout=2.0, on_line=self.log)
                        break
                    except OSError:
                        time.sleep(0.5)
                continue
            if not line:
                continue
            if crash_re.search(line):
                raise RuntimeError(f"Device crash detected during C6 update: {line}")
            if boot_re.search(line):
                reboot_seen = True
                continue
            if line.startswith("RTL_HEALTH_STATUS "):
                try:
                    cur = parse_health_status(line)
                except Exception:
                    continue
                if cur["uptime_ms"] < before_uptime_ms:
                    reboot_seen = True
                if reboot_seen and cur["uptime_ms"] >= 11000:
                    return
        raise TimeoutError(f"Timed out waiting for C6 update reboot (reboot_seen={reboot_seen}).")

    def execute(self) -> int:
        port = resolve_port(self.args.port)
        with OrcSerial(port, self.args.baud, read_timeout=0.25, write_timeout=2.0, on_line=self.log) as conn:
            self.conn = conn
            time.sleep(0.25)
            conn.discard_input()
            try:
                if self.args.reset_device:
                    self.reset_device_baseline()

                if self.args.send_command:
                    conn.wait_device_ready(60.0)
                    self.authenticate()
                    incomplete = False
                    for cmd in self.args.send_command:
                        self.log(f"RTL_UI_SOAK_SEND {cmd}")
                        conn.write_line(cmd)
                        now = time.monotonic()
                        deadline = now + self.args.send_max_seconds
                        quiet_until = now + self.args.send_quiet_seconds
                        next_ping = now + 1.0
                        while time.monotonic() < deadline and time.monotonic() < quiet_until:
                            if time.monotonic() >= next_ping:
                                conn.write_line("PING")
                                next_ping = time.monotonic() + 1.0
                            line = conn.read_line()
                            if not line or line.startswith("PONG"):
                                continue
                            if is_fatal_line(line):
                                raise RuntimeError(f"Device crash/reset detected: {line}")
                            quiet_until = time.monotonic() + self.args.send_quiet_seconds
                        if time.monotonic() >= deadline and time.monotonic() < quiet_until:
                            self.log(f'RTL_UI_SOAK_SEND_INCOMPLETE command="{cmd}" max_seconds={self.args.send_max_seconds}')
                            incomplete = True
                            break
                    return 1 if incomplete else 0

                if self.args.set_splash_gate:
                    conn.wait_device_ready(60.0)
                    self.authenticate()
                    state = 1 if self.args.set_splash_gate == "On" else 0
                    self.send_and_wait(
                        f"RTL_SPLASH_GATE {self.args.set_splash_gate.upper()}",
                        rf"^RTL_SPLASH_GATE enabled={state}$",
                        5.0,
                    )
                    self.log(f"RTL_UI_SOAK_SPLASH_GATE enabled={state}")
                    return 0

                if self.args.sd_self_check:
                    conn.wait_device_ready(60.0, 11000)
                    self.authenticate()
                    res = self.send_and_wait("RTL_SD_SELF_CHECK", r"^RTL_SD_SELF_CHECK_RESULT ", 30.0)
                    if not res.endswith(" pass=1"):
                        raise RuntimeError(f"SD self-check failed: {res}")
                    return 0

                if self.args.sd_benchmark:
                    conn.wait_device_ready(60.0, 11000)
                    self.authenticate()
                    self.run_sd_benchmark()
                    return 0

                if self.args.driver_regression:
                    self.run_driver_regression()
                    return 0

                if self.args.radio_scan:
                    self.run_radio_scan()
                    return 0

                if self.args.c6_update:
                    conn.wait_device_ready(60.0, 11000)
                    self.authenticate()
                    self.disable_splash_gate()
                    before_uptime = parse_health_status(self.send_and_wait("RTL_HEALTH", r"^RTL_HEALTH_STATUS "))["uptime_ms"]
                    st_line = self.send_and_wait("RTL_WIFI_C6_STATUS", r"^RTL_WIFI_C6_STATUS ")
                    if "transport=1" not in st_line or "embedded=1" not in st_line or "state=ready" not in st_line:
                        raise RuntimeError(f"C6 update requires reachable mismatched C6 and embedded image: {st_line}")
                    self.send_and_wait("RTL_UI ACTION SETTINGS C6_UPDATE_CONFIRM", r"^RTL_UI_ACTION_OK$", 10.0)
                    writing = self.send_and_wait("RTL_WIFI_C6_STATUS", r"^RTL_WIFI_C6_STATUS ")
                    m_pct = re.search(r"percent=(\d+)", writing)
                    if ("state=updating" not in writing and "state=rebooting" not in writing) or (
                        m_pct and int(m_pct.group(1)) > 100
                    ):
                        raise RuntimeError(f"C6 update did not enter a bounded update state: {writing}")
                    self.wait_c6_update_reboot(port, before_uptime, timeout=120.0)
                    self.authenticate()
                    after = self.send_and_wait("RTL_WIFI_C6_STATUS", r"^RTL_WIFI_C6_STATUS ")
                    if "match=1" not in after or "coprocessor=3.0.6" not in after or "state=current" not in after:
                        raise RuntimeError(f"C6 update verification failed: {after}")
                    self.log("RTL_WIFI_C6_UPDATE_TEST pass=1 path=ui_action+status+post_reboot")
                    return 0

                if self.args.soak:
                    self.run_soak(port)
                    return 0

                if self.args.run:
                    conn.wait_device_ready(60.0, 11000)
                    self.authenticate()
                cmd = "RTL_UI_REGRESSION RUN" if self.args.run else "RTL_UI_REGRESSION CHECK"
                res = self.send_and_wait(cmd, r"^RTL_UI_REGRESSION_RESULT ")
                if " pass=1 " not in res:
                    raise RuntimeError(f"UI regression failed: {res}")
                return 0
            except Exception as exc:
                self.log(f"RTL_UI_SOAK_RESULT pass=0 error={exc}")
                raise
            finally:
                try:
                    self.restore_splash_gate()
                finally:
                    if self.conn is not None and self.conn is not conn:
                        self.conn.close()


def main() -> int:
    parser = argparse.ArgumentParser(description="OrcSDR Tab5 UI regression & authenticated serial command runner.")
    parser.add_argument("--port", "-p", default=None)
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--timeout-seconds", type=int, default=8)
    parser.add_argument("--cycles", type=int, default=0)
    parser.add_argument("--dwell-seconds", type=int, default=2)
    parser.add_argument("--wifi-every", type=int, default=10)
    parser.add_argument("--pairing-key", default=str(DEFAULT_PAIRING_KEY))
    parser.add_argument("--run", action="store_true")
    parser.add_argument("--soak", action="store_true")
    parser.add_argument("--profile", choices=("Smoke", "Stress", "Overnight"), default=None)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--log-path", default=None)
    parser.add_argument("--self-check", action="store_true")
    parser.add_argument("--driver-regression", action="store_true")
    parser.add_argument("--reset-device", action="store_true")
    parser.add_argument("--c6-update", action="store_true")
    parser.add_argument("--radio-scan", action="store_true")
    parser.add_argument("--sd-self-check", action="store_true")
    parser.add_argument("--sd-benchmark", action="store_true")
    parser.add_argument("--sd-benchmark-mib", type=int, default=32)
    parser.add_argument("--set-splash-gate", choices=("On", "Off"), default=None)
    parser.add_argument("--send-command", action="append", default=[])
    parser.add_argument("--send-quiet-seconds", type=float, default=1.0)
    parser.add_argument("--send-max-seconds", type=float, default=5.0)
    parser.add_argument("--test-bias-tee", action="store_true")
    args = parser.parse_args()

    if args.self_check:
        run_self_check()
        return 0

    if args.profile:
        args.soak = True
        if args.cycles == 0:
            args.cycles = {"Smoke": 5, "Stress": 50, "Overnight": 500}[args.profile]
        if args.seed == 0:
            args.seed = int(time.time()) & 0x7FFFFFFF
        if not args.log_path:
            stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S")
            args.log_path = str(REPO_ROOT / "artifacts" / "ui-soak" / f"{stamp}-{args.profile.lower()}-seed{args.seed}.log")
    if args.soak and args.cycles == 0:
        args.cycles = 10
    if args.radio_scan:
        if args.cycles == 0:
            args.cycles = 10
        if not args.log_path:
            stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S")
            args.log_path = str(REPO_ROOT / "artifacts" / "radio-scan-soak" / f"{stamp}-cycles{args.cycles}.log")

    return Runner(args).execute()


if __name__ == "__main__":
    raise SystemExit(main())

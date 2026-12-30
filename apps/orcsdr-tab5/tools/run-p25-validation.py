#!/usr/bin/env python3
"""macOS/POSIX equivalent of apps/orcsdr-tab5/tools/run-p25-validation.ps1."""

from __future__ import annotations

import argparse
import re
import sys
import time
from dataclasses import dataclass
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO_ROOT / "tools"))
from orcsdr_serial import DEFAULT_PAIRING_KEY, OrcSerial, resolve_port  # noqa: E402


def get_field(line: str, name: str) -> str:
    m = re.search(rf"(?:^| ){re.escape(name)}=([^ ]+)", line)
    if not m:
        raise RuntimeError(f"Missing {name} in status: {line}")
    return m.group(1).strip('"')


@dataclass
class P25Status:
    raw: str
    frequency_hz: int
    survey: int
    frame_sync: int
    identity: int
    tsbk_good: int
    grants: int
    grant_events: int
    control_hz: int
    follow: str
    imbe_frames: int
    pcm_frames: int
    voice_queue_drops: int
    encrypted_muted_frames: int
    encrypted_returns: int
    heap_free: int
    heap_min: int
    voice_stack: int
    usb_overruns: int
    usb_drops: int
    iq_drops: int
    audio_drops: int
    modulation_configured: str
    modulation_selected: str
    phase2_grants: int
    phase2_sync_words: int


def get_status(conn: OrcSerial) -> P25Status:
    line = conn.send_and_wait("RTL_P25_STATUS", r"^RTL_P25_STATUS ", timeout=5.0, keepalive_s=2.0)
    print(line)
    return P25Status(
        raw=line,
        frequency_hz=int(get_field(line, "frequency_hz")),
        survey=int(get_field(line, "survey")),
        frame_sync=int(get_field(line, "frame_sync")),
        identity=int(get_field(line, "identity")),
        tsbk_good=int(get_field(line, "tsbk_good")),
        grants=int(get_field(line, "grants")),
        grant_events=int(get_field(line, "grant_events")),
        control_hz=int(get_field(line, "control_hz")),
        follow=get_field(line, "follow"),
        imbe_frames=int(get_field(line, "imbe_frames")),
        pcm_frames=int(get_field(line, "pcm_frames")),
        voice_queue_drops=int(get_field(line, "voice_queue_drops")),
        encrypted_muted_frames=int(get_field(line, "encrypted_muted_frames")),
        encrypted_returns=int(get_field(line, "encrypted_returns")),
        heap_free=int(get_field(line, "heap_free")),
        heap_min=int(get_field(line, "heap_min")),
        voice_stack=int(get_field(line, "voice_stack_hwm")),
        usb_overruns=int(get_field(line, "usb_overruns")),
        usb_drops=int(get_field(line, "usb_drops")),
        iq_drops=int(get_field(line, "iq_drops")),
        audio_drops=int(get_field(line, "audio_drops")),
        modulation_configured=get_field(line, "modulation_configured"),
        modulation_selected=get_field(line, "modulation_selected"),
        phase2_grants=int(get_field(line, "p2_grants")),
        phase2_sync_words=int(get_field(line, "p2_sync_words")),
    )


def freq_near(actual: int, expected: int) -> bool:
    return abs(actual - expected) <= 1000


def main() -> int:
    parser = argparse.ArgumentParser(description="Run P25 validation against an OrcSDR board.")
    parser.add_argument("--port", "-p", default=None)
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--control-frequency-hz", type=int, default=453812500)
    parser.add_argument("--control-lock-seconds", type=int, default=45)
    parser.add_argument("--call-window-seconds", type=int, default=300)
    parser.add_argument("--minimum-grant-count", type=int, default=2)
    parser.add_argument("--minimum-heap-bytes", type=int, default=262144)
    parser.add_argument("--minimum-voice-stack-headroom", type=int, default=1024)
    parser.add_argument("--pairing-key", default=str(DEFAULT_PAIRING_KEY))
    parser.add_argument("--backup-path", default=None)
    parser.add_argument("--idf-path", default=None)
    parser.add_argument("--capture-fixture", action="store_true")
    parser.add_argument("--require-encrypted-voice", action="store_true")
    parser.add_argument("--modulation", choices=("AUTO", "C4FM", "CQPSK"), default="AUTO")
    parser.add_argument("--watch-talkgroup", type=int, action="append", default=[])
    parser.add_argument("--use-existing-session", action="store_true")
    parser.add_argument("--replay-path", default=None)
    parser.add_argument("--replay-only", action="store_true")
    args = parser.parse_args()

    if args.replay_only and not args.replay_path:
        raise ValueError("--replay-only requires --replay-path.")
    if args.replay_only and args.use_existing_session:
        raise ValueError("--use-existing-session cannot be combined with --replay-only.")

    port = resolve_port(args.port)
    initial_sound: int | None = None
    initial_mod: str | None = None
    initial_p2_trace: int | None = None

    with OrcSerial(port, args.baud, read_timeout=0.2) as conn:
        time.sleep(0.5)
        conn.discard_input()
        conn.authenticate(
            Path(args.pairing_key) if args.pairing_key else None,
            send_pair=False,
            backup_path=Path(args.backup_path) if args.backup_path else None,
            idf_path=Path(args.idf_path) if args.idf_path else None,
        )
        print("P25_VALIDATION_AUTH verified=true")

        try:
            phase2_required = len(args.watch_talkgroup) > 0
            if phase2_required:
                tg_csv = ",".join(str(t) for t in args.watch_talkgroup)
                print(f"P25_VALIDATION_PHASE2 watchlist={tg_csv} acceptance=any_live_phase2_tgid")
                trace = conn.send_and_wait("RTL_P25_PHASE2_TRACE", r"^RTL_P25_PHASE2_TRACE enabled=[01]$", 5.0, keepalive_s=2.0)
                initial_p2_trace = int(trace.split("=")[-1])
                if initial_p2_trace == 0:
                    enabled = conn.send_and_wait("RTL_P25_PHASE2_TRACE ON", r"^RTL_P25_PHASE2_TRACE_(?:OK|ERROR) ", 5.0, keepalive_s=2.0)
                    if enabled != "RTL_P25_PHASE2_TRACE_OK enabled=1":
                        raise RuntimeError(f"Could not enable Phase II trace: {enabled}")

            mode_status = conn.send_and_wait("RTL_P25_MODULATION", r"^RTL_P25_MODULATION ", 5.0, keepalive_s=2.0)
            m_mod = re.search(r" configured=(auto|c4fm|cqpsk) ", mode_status)
            if not m_mod:
                raise RuntimeError(f"Could not read the initial P25 modulation: {mode_status}")
            initial_mod = m_mod.group(1).upper()
            mode_set = conn.send_and_wait(f"RTL_P25_MODULATION {args.modulation}", r"^RTL_P25_MODULATION_(?:OK|ERROR) ", 8.0, keepalive_s=2.0)
            if mode_set != f"RTL_P25_MODULATION_OK configured={args.modulation.lower()}":
                raise RuntimeError(f"Could not select P25 modulation: {mode_set}")

            sound = conn.send_and_wait("RTL_SOUND", r"^RTL_SOUND_STATUS enabled=[01]$", 5.0, keepalive_s=2.0)
            initial_sound = int(sound.split("=")[-1])
            if initial_sound == 0:
                conn.send_and_wait("RTL_SOUND ON", r"^RTL_SOUND_OK enabled=1$", 5.0, keepalive_s=2.0)

            if not args.use_existing_session:
                stopped = conn.send_and_wait("RTL_STOP", r"^RTL_STOP_RESULT ", 8.0, keepalive_s=2.0)
                if stopped != "RTL_STOP_RESULT ESP_OK":
                    raise RuntimeError(f"Could not stop the existing radio session: {stopped}")

            if args.replay_only:
                replay = conn.send_and_wait(f"RTL_P25_REPLAY {args.replay_path}", r"^RTL_P25_REPLAY_(?:DONE|ERROR) ", 30.0, keepalive_s=2.0)
                if not re.match(r"^RTL_P25_REPLAY_DONE .* nid_good=([1-9][0-9]*) .* tsbk_good=([1-9][0-9]*) ", replay):
                    raise RuntimeError(f"P25 fixture replay failed: {replay}")
                expected = args.modulation.lower()
                if args.modulation != "AUTO" and not re.search(rf" modulation_selected={expected}(?: |$)", replay):
                    raise RuntimeError(f"P25 fixture replay selected the wrong demodulator: {replay}")
                print(replay)
                print(f'P25_VALIDATION_REPLAY result=PASS modulation={expected} path="{args.replay_path}"')
                return 0

            if not args.use_existing_session:
                tune = conn.send_and_wait(f"RTL_TUNE P25 {args.control_frequency_hz}", r"^RTL_TUNE_", 8.0, keepalive_s=2.0)
                if not tune.startswith("RTL_TUNE_OK"):
                    raise RuntimeError(f"P25 tune failed: {tune}")
                print(tune)
                time.sleep(2.0)
            else:
                print(f"P25_VALIDATION_SESSION reuse=true requested_hz={args.control_frequency_hz}")

            baseline: P25Status | None = None
            lock_deadline = time.monotonic() + args.control_lock_seconds
            while time.monotonic() < lock_deadline and baseline is None:
                st = get_status(conn)
                if (
                    st.survey == 0
                    and st.follow == "control"
                    and st.frame_sync == 1
                    and st.identity == 1
                    and st.tsbk_good > 0
                    and freq_near(st.frequency_hz, args.control_frequency_hz)
                    and freq_near(st.control_hz, args.control_frequency_hz)
                ):
                    baseline = st
                else:
                    time.sleep(2.0)
            if baseline is None:
                raise RuntimeError("P25 control lock and identity were not established.")
            expected_mod = args.modulation.lower()
            if args.modulation != "AUTO" and baseline.modulation_selected != expected_mod:
                raise RuntimeError(f"P25 selected {baseline.modulation_selected}, expected {expected_mod}.")
            active_control_hz = baseline.control_hz
            print(f"P25_VALIDATION_CONTROL locked=true requested_hz={args.control_frequency_hz} active_hz={active_control_hz}")

            fixture_path = args.replay_path
            if args.capture_fixture:
                started = None
                cap_deadline = time.monotonic() + args.control_lock_seconds
                while time.monotonic() < cap_deadline and started is None:
                    resp = conn.send_and_wait("RTL_P25_IQ_START", r"^(?:RTL_IQ_START source=p25 |RTL_P25_IQ_ERROR )", 5.0, keepalive_s=2.0)
                    if resp.startswith("RTL_IQ_START source=p25 "):
                        started = resp
                    elif resp == "RTL_P25_IQ_ERROR control_channel_required":
                        time.sleep(1.0)
                    else:
                        raise RuntimeError(f"P25 IQ capture could not start: {resp}")
                if started is None:
                    raise RuntimeError("P25 IQ capture did not start.")
                conn.wait_matching(r"^RTL_IQ_DONE storage=psram source=p25 ", 5.0, keepalive_s=2.0)
                saved = conn.send_and_wait("RTL_P25_IQ_STOP", r"^RTL_IQ_DONE path=", 10.0, keepalive_s=2.0)
                m_saved = re.search(r'path="([^"]+)" source=p25 bytes=([0-9]+)', saved)
                if not m_saved:
                    raise RuntimeError(f"P25 IQ capture was not saved: {saved}")
                fixture_path = m_saved.group(1)
                cap_bytes = int(m_saved.group(2))
                if cap_bytes + 36 > 1048576:
                    raise RuntimeError("P25 fixture exceeded the 1 MiB file limit.")
                print(f'P25_VALIDATION_CAPTURE path="{fixture_path}" bytes={cap_bytes}')

            max_grants = baseline.grant_events
            max_imbe = baseline.imbe_frames
            max_pcm = baseline.pcm_frames
            max_enc_muted = baseline.encrypted_muted_frames
            max_enc_returns = baseline.encrypted_returns
            min_heap = min(baseline.heap_free, baseline.heap_min)
            min_stack = baseline.voice_stack if baseline.voice_stack > 0 else 0xFFFFFFFF
            voice_seen = False
            return_seen = False
            relock_seen = False
            encrypted_seen = False
            p2_grant_seen = False
            p2_acquire_seen = False
            p2_sync_seen = False
            p2_tgid = 0

            deadline = time.monotonic() + args.call_window_seconds
            print(f"P25_VALIDATION_SOAK started=true seconds={args.call_window_seconds}")
            event_re = re.compile(r"^(?:RTL_P25_FOLLOW_(?:VOICE|RETURN) |RTL_P25_ENCRYPTED |P25P2_CALL )")
            while time.monotonic() < deadline:
                slice_end = time.monotonic() + 3.0
                while time.monotonic() < slice_end:
                    try:
                        ev = conn.wait_matching(event_re, timeout=1.0, keepalive_s=2.0)
                    except TimeoutError:
                        continue
                    print(ev)
                    if ev.startswith("RTL_P25_FOLLOW_VOICE "):
                        voice_seen = True
                    if ev.startswith("RTL_P25_FOLLOW_RETURN "):
                        return_seen = True
                    if ev.startswith("RTL_P25_ENCRYPTED "):
                        encrypted_seen = True
                    if phase2_required and ev.startswith("P25P2_CALL "):
                        m_tg = re.search(r"(?:^| )tg=([0-9]+)(?: |$)", ev)
                        if m_tg:
                            ev_tg = int(m_tg.group(1))
                            if " event=grant " in ev and p2_tgid == 0:
                                p2_tgid = ev_tg
                                p2_grant_seen = True
                                matched = int(p2_tgid in args.watch_talkgroup)
                                print(f"P25_VALIDATION_PHASE2_SELECTED tg={p2_tgid} watchlist_match={matched}")
                            if ev_tg == p2_tgid and " event=acquisition " in ev:
                                p2_acquire_seen = True
                                voice_seen = True
                            if ev_tg == p2_tgid and re.search(r" event=completion .* duid_valid=1 .* result=burst_complete", ev):
                                p2_sync_seen = True
                                return_seen = True

                st = get_status(conn)
                if not freq_near(st.control_hz, args.control_frequency_hz):
                    raise RuntimeError(f"P25 control channel changed: requested={args.control_frequency_hz} active={st.control_hz}.")
                max_grants = max(max_grants, st.grant_events)
                max_imbe = max(max_imbe, st.imbe_frames)
                max_pcm = max(max_pcm, st.pcm_frames)
                max_enc_muted = max(max_enc_muted, st.encrypted_muted_frames)
                max_enc_returns = max(max_enc_returns, st.encrypted_returns)
                min_heap = min(min_heap, min(st.heap_free, st.heap_min))
                if st.voice_stack > 0:
                    min_stack = min(min_stack, st.voice_stack)
                if (
                    st.usb_overruns > baseline.usb_overruns
                    or st.usb_drops > baseline.usb_drops
                    or st.iq_drops > baseline.iq_drops
                    or st.audio_drops > baseline.audio_drops
                    or st.voice_queue_drops > baseline.voice_queue_drops
                ):
                    raise RuntimeError(f"P25 drop counters grew during validation: {st.raw}")
                relock_seen = relock_seen or (
                    return_seen and st.follow == "control" and st.frame_sync == 1 and st.tsbk_good > baseline.tsbk_good
                )

            if phase2_required:
                if not p2_grant_seen:
                    raise RuntimeError("No live Phase II grant was observed.")
                if not p2_acquire_seen:
                    raise RuntimeError(f"No Phase II traffic probe started for observed TGID {p2_tgid}.")
                if not p2_sync_seen:
                    raise RuntimeError(f"No complete Phase II burst was captured for observed TGID {p2_tgid}.")
            elif max_grants - baseline.grant_events < args.minimum_grant_count:
                raise RuntimeError(f"Only {max_grants - baseline.grant_events} voice grant events were observed.")
            if not voice_seen:
                raise RuntimeError("No P25 voice retune was observed.")
            if not phase2_required and max_imbe <= baseline.imbe_frames:
                raise RuntimeError("IMBE frame count did not grow.")
            if not phase2_required and max_pcm <= baseline.pcm_frames:
                raise RuntimeError("PCM sample count did not grow.")
            if not return_seen or not relock_seen:
                raise RuntimeError("Control-channel return and relock were not observed.")
            if min_heap < args.minimum_heap_bytes:
                raise RuntimeError(f"Heap floor failed: {min_heap} bytes.")
            if not phase2_required and (min_stack == 0xFFFFFFFF or min_stack < args.minimum_voice_stack_headroom):
                raise RuntimeError(f"P25 voice task stack headroom failed: {min_stack}.")
            if args.require_encrypted_voice and (
                not encrypted_seen
                or max_enc_muted <= baseline.encrypted_muted_frames
                or max_enc_returns <= baseline.encrypted_returns
            ):
                raise RuntimeError("No encrypted LDU2 mute and control-channel return were observed.")

            if fixture_path:
                stopped = conn.send_and_wait("RTL_STOP", r"^RTL_STOP_RESULT ", 8.0, keepalive_s=2.0)
                if stopped != "RTL_STOP_RESULT ESP_OK":
                    raise RuntimeError(f"Could not stop radio for replay: {stopped}")
                replay = conn.send_and_wait(f"RTL_P25_REPLAY {fixture_path}", r"^RTL_P25_REPLAY_(?:DONE|ERROR) ", 30.0, keepalive_s=2.0)
                if not re.match(r"^RTL_P25_REPLAY_DONE .* nid_good=([1-9][0-9]*) .* tsbk_good=([1-9][0-9]*) ", replay):
                    raise RuntimeError(f"P25 fixture replay failed: {replay}")
                print(replay)

            reported_stack = 0 if min_stack == 0xFFFFFFFF else min_stack
            print(
                f"P25_VALIDATION_RESULT result=PASS control_hz={active_control_hz} "
                f"grant_events={max_grants - baseline.grant_events} "
                f"imbe_frames={max_imbe} pcm_frames={max_pcm} min_heap={min_heap} "
                f"voice_stack_hwm={reported_stack} voice_return={int(return_seen)} relock={int(relock_seen)} "
                f"encrypted_seen={int(encrypted_seen)} encrypted_muted_frames={max_enc_muted} "
                f"encrypted_returns={max_enc_returns} phase2_tgid={p2_tgid} "
                f"phase2_grant={int(p2_grant_seen)} phase2_sync={int(p2_sync_seen)}"
            )
            return 0
        finally:
            if initial_p2_trace == 0:
                try:
                    conn.send_and_wait("RTL_P25_PHASE2_TRACE OFF", r"^RTL_P25_PHASE2_TRACE_OK enabled=0$", 5.0, keepalive_s=2.0)
                except Exception as exc:
                    print(f"WARNING: Could not restore Phase II trace state: {exc}", file=sys.stderr)
            if initial_mod and initial_mod != args.modulation:
                try:
                    conn.send_and_wait(f"RTL_P25_MODULATION {initial_mod}", r"^RTL_P25_MODULATION_OK ", 8.0, keepalive_s=2.0)
                except Exception as exc:
                    print(f"WARNING: Could not restore initial P25 modulation: {exc}", file=sys.stderr)
            if initial_sound == 0:
                try:
                    conn.send_and_wait("RTL_SOUND OFF", r"^RTL_SOUND_OK enabled=0$", 5.0, keepalive_s=2.0)
                except Exception as exc:
                    print(f"WARNING: Could not restore initial sound state: {exc}", file=sys.stderr)


if __name__ == "__main__":
    raise SystemExit(main())

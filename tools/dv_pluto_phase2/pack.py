#!/usr/bin/env python3
"""Prepare private WAV-derived AMBE49 words and package verified Phase II IQ.

Offline only: this tool does not control an SDR. WAV-to-AMBE encoding remains
the responsibility of the existing external bench encoder.
"""

import argparse
import hashlib
import json
import re
import wave
from pathlib import Path

WORD = re.compile(r"[01]{49}", re.ASCII)
RATE = 48000
SAMPLES_PER_DIBIT = 8
MAX_FRAMES = 216  # 4.32 s of speech; leave room for acquisition and call end.
MAX_IQ_BYTES = RATE * 4 * 7  # A bad fixture cannot allocate an unbounded array.


def sha(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def read_words(path):
    with path.open(encoding="ascii") as stream:
        rows = stream.read(4 * 1024 * 1024 + 1)
    if len(rows) > 4 * 1024 * 1024:
        raise ValueError("AMBE49 input exceeds the bench limit")
    words = rows.splitlines()
    if not words or any(not WORD.fullmatch(row) for row in words):
        raise ValueError("AMBE49 input must have exactly 49 ASCII bits per line")
    return words


def prepare(wavs, params, out, frames):
    if not 18 <= frames <= MAX_FRAMES or frames % 18:
        raise ValueError("frames must be a multiple of 18 from 18 to 216 per slot")
    if len(wavs) != 2 or len(params) != 2:
        raise ValueError("two independently identifiable WAV-derived inputs are required")
    records = []
    choices = []
    for i, (wav, param) in enumerate(zip(wavs, params)):
        if wav.stem != param.stem:
            raise ValueError(f"slot {i}: WAV and parameter file stems differ")
        with wave.open(str(wav), "rb") as src:
            if src.getnchannels() != 1 or src.getsampwidth() != 2 or src.getframerate() != 8000:
                raise ValueError(f"slot {i}: expected existing 8 kHz mono signed-16 WAV")
            samples = src.getnframes()
        words = read_words(param)
        if abs(samples - 160 * len(words)) >= 160:
            raise ValueError(f"slot {i}: WAV duration does not match 20 ms parameter frames")
        if len(words) < frames:
            raise ValueError(f"slot {i}: requires {frames} words; only {len(words)} available")
        chosen = words[:frames]
        choices.append(chosen)
        records.append(dict(slot=i, wav_sha256=sha(wav), parameter_sha256=sha(param),
                            wav_samples=samples, available=len(words), selected=frames))
    if choices[0] == choices[1]:
        raise ValueError("the two selected clips must be distinct for a wrong-slot check")
    out.mkdir(parents=True, exist_ok=True)
    targets = [out / "slot0.49", out / "slot1.49", out / "input-provenance.json"]
    if any(path.exists() for path in targets):
        raise ValueError("refusing to overwrite existing private fixture inputs")
    for path, selected in zip(targets, choices):
        path.write_text("\n".join(selected) + "\n", encoding="ascii", newline="\n")
    for path, record in zip(targets, records):
        record["selected_sha256"] = sha(path)
    targets[-1].write_text(json.dumps(dict(samples_per_word=160, sample_rate=8000, sources=records),
                                      indent=2) + "\n", encoding="utf-8")
    return records


def pack(fixture, prepared, output):
    import numpy as np

    iq_file, dibit_file = fixture / "lab.cs16", fixture / "lab.dibits"
    if not 0 < iq_file.stat().st_size <= MAX_IQ_BYTES:
        raise ValueError("empty or oversized Phase II IQ")
    with (fixture / "expected.json").open(encoding="utf-8") as f:
        expected = json.load(f)
    with (prepared / "input-provenance.json").open(encoding="utf-8") as f:
        provenance = json.load(f)
    if expected["SamplesPerSymbol"] != SAMPLES_PER_DIBIT or expected["SymbolsPerSecond"] != 6000:
        raise ValueError("expected outbound Phase II 6000 symbols/s at 48 kS/s")
    if iq_file.stat().st_size != dibit_file.stat().st_size * SAMPLES_PER_DIBIT * 4:
        raise ValueError("dibit and IQ lengths disagree")
    dibits = dibit_file.read_bytes()
    if any(d > 3 for d in dibits):
        raise ValueError("dibit values or IQ length disagree")
    if len(set(expected["Sources"])) != 2 or len(set(expected["Groups"])) != 2:
        raise ValueError("distinct synthetic source and group IDs are required")
    observed = [[], []]
    for row in expected["Words"]:
        if row["Logical"] not in (0, 1):
            raise ValueError("unexpected logical channel")
        packed = bytes.fromhex(row["AMBE49"])
        if len(packed) != 7 or packed[-1] & 0x7f:
            raise ValueError("malformed padded AMBE49 manifest word")
        observed[row["Logical"]].append("".join(f"{value:08b}" for value in packed)[:49])
    for slot, record in enumerate(provenance["sources"]):
        path = prepared / f"slot{slot}.49"
        wanted = read_words(path)
        if sha(path) != record["selected_sha256"] or len(wanted) != record["selected"]:
            raise ValueError(f"slot {slot}: selected words changed")
        if observed[slot] != wanted:
            raise ValueError(f"slot {slot}: generated manifest does not match the input words")
    raw = np.fromfile(iq_file, dtype="<i2").reshape(-1, 2).astype(np.float32) / 32768.0
    baseband = (raw[:, 0] + 1j * raw[:, 1]).astype(np.complex64)
    if not np.any(baseband):
        raise ValueError("refusing to package an empty waveform")
    label = dict(mode="p25_phase2_lab", seconds=len(baseband) / RATE,
                 src=expected["Sources"], dst=expected["Groups"], cc=expected["NAC"],
                 slot=[0, 1], frames_sent=[row["Logical"] for row in expected["Words"]],
                 speech_frames_per_slot=[len(w) for w in observed],
                 iq_sha256=sha(iq_file), dibit_sha256=sha(dibit_file),
                 source_wav_sha256=[item["wav_sha256"] for item in provenance["sources"]])
    if output.suffix.lower() != ".npz":
        raise ValueError("output must end with .npz")
    with output.open("xb") as f:
        np.savez(f, baseband=baseband, label=json.dumps(label, sort_keys=True))
    return {k: v for k, v in label.items() if k != "frames_sent"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    select = sub.add_parser("prepare")
    select.add_argument("--wav", type=Path, nargs=2, required=True)
    select.add_argument("--params", type=Path, nargs=2, required=True)
    select.add_argument("--frames", type=int, default=216)
    select.add_argument("--out", type=Path, required=True)
    package = sub.add_parser("pack")
    package.add_argument("--fixture", type=Path, required=True)
    package.add_argument("--prepared", type=Path, required=True)
    package.add_argument("--out", type=Path, required=True)
    arg = parser.parse_args()
    try:
        result = (prepare(arg.wav, arg.params, arg.out, arg.frames) if arg.action == "prepare"
                  else pack(arg.fixture, arg.prepared, arg.out))
    except (OSError, ValueError, KeyError, TypeError, wave.Error) as exc:
        parser.exit(1, f"Phase II kit: {exc}\n")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()

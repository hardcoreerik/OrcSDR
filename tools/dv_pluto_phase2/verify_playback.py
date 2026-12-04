"""Check the gated host receiver against one independent two-slot fixture."""
import argparse
import json
import pathlib
import subprocess
import tempfile


def verify(executable: pathlib.Path, fixture: pathlib.Path) -> None:
    manifest = json.loads((fixture / "expected.json").read_text(encoding="utf-8"))
    expected = [
        [word["AMBE49"] for word in manifest["Words"] if word["Logical"] == slot]
        for slot in range(2)
    ]
    if any(not words or len(words) % 18 for words in expected):
        raise ValueError("fixture must provide complete cycles for both slots")

    def compare(kind, source, slot, words, directory):
        file = directory / "scratch.pcm"
        replay = subprocess.run(
            [str(executable), kind, str(source), str(slot), str(file)],
            check=True, capture_output=True, text=True,
        )
        got = replay.stdout.splitlines()
        if got != words:
            raise ValueError(f"{kind} slot {slot}: expected {len(words)} exact words; got {len(got)}")
        pcm = file.read_bytes()
        if len(pcm) != len(words) * 320 or (words and not any(pcm)):
            raise ValueError(f"{kind} slot {slot}: incorrect PCM output")
        print(replay.stderr.strip(), flush=True)

    with tempfile.TemporaryDirectory(prefix="p25p2-proof-") as name:
        directory = pathlib.Path(name)
        for slot in range(2):
            compare("dibits", fixture / "lab.dibits", slot, expected[slot], directory)
            compare("cs16", fixture / "lab.cs16", slot, expected[slot], directory)
            ptt = next(
                event for event in manifest["Events"]
                if event["Logical"] == slot and int(event["MAC"][:2], 16) >> 5 == 1
            )
            negative = bytearray((fixture / "lab.dibits").read_bytes())
            negative[ptt["At"] + 21] ^= 1
            denied = directory / "denied.dibits"
            denied.write_bytes(negative)
            compare("dibits", denied, slot, [], directory)
            compare("dibits", denied, 1 - slot, expected[1 - slot], directory)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=pathlib.Path)
    parser.add_argument("fixture", type=pathlib.Path)
    args = parser.parse_args()
    verify(args.executable.resolve(), args.fixture.resolve())

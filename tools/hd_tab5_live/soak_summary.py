"""Summarize the allowlisted timing and health lines in a Tab5 soak log."""
from collections import Counter
from pathlib import Path
import re
import sys


def summarize(path):
    counts = Counter()
    values = {}
    live = {}
    starts = []
    for line in path.read_text().splitlines():
        stamp, tag, *rest = line.split()
        counts[tag] += 1
        if tag == "RTL_FM_HD" and not counts["HD_START"]:
            continue
        data = dict(re.findall(r"\b(\w+)=(\d+)(?= |$)", line.partition(" name=")[0] if tag=="RTL_FM_HD" else line))
        if tag == "HD_START":
            starts.append([])
        if tag == "HD_AUDIO" and starts and len(starts[-1])<3 and "codec_us" in data:
            starts[-1].append((int(data["ms"]), int(data["codec_us"])))
        if tag == "HD_DECODE" and data.get("frame") == "1":
            print("Decoder open", stamp, "HD"+data["service"], "handle", data["handle"],
                  "pcm", data["pcm"], "codec_us", data["codec_us"], "sampled_us", data["sampled_us"])
        if tag == "RTL_FM_HD" and data.get("live") == "1":
            live.setdefault(data["hd"], []).append(float(stamp))
        keys = {
            "HD_DECODE": ("wall_us", "codec_us", "sampled_us", "units", "handle", "pcm",
                          "internal_before", "internal_after", "external_before", "external_after"),
            "HD_CPU": ("ticks0", "ticks1", "idle0", "idle1", "input", "primary", "fec", "audio"),
            "TEST_ACQUIRED": ("elapsed_ms",),
            "TEST_NAV": ("ack_ms",),
            "TEST_BUTTON": ("ack_ms",),
            "HD_TOUCH": ("paint_us",),
            "HD_AUDIO": ("ms", "queue", "codec_us", "pcm_us", "peak_us", "stack"),
            "HD_FEC": ("ms", "forward_us", "trace_us", "stack"),
            "HD_PRIMARY": ("sync_us", "fft_us", "channel_us", "work_us", "stack"),
            "HD_INPUT": ("filter_us", "monitor_us", "peak_age_us", "queue_max", "lost", "bad", "stack"),
            "RTL_FM_HD": ("frames", "gaps", "erased", "rejected"),
            "RTL_HEALTH_STATUS": ("free_heap", "dma_free", "dma_largest",
                                  "psram_free", "internal_free", "tasks", "main_stack_hwm")
        }
        for key in keys.get(tag, ()):
            if key in data:
                values.setdefault((tag, key), []).append(int(data[key]))
    for i, frames in enumerate(starts,1):
        if frames:
            wall = sum(ms for ms,_ in frames) / len(frames)
            codec = sum(us for _,us in frames) / (1000*len(frames))
            print(f"Start {i} first {len(frames)} mean wall_ms={wall:.1f} codec_ms={codec:.1f}")
    for hd, stamps in live.items():
        print(f"HD{hd} live samples={len(stamps)} first={stamps[0]} last={stamps[-1]}")
    for (tag, key), samples in values.items():
        ordered = sorted(samples)
        print(tag, key, "min/p95/max", min(samples), ordered[(95*len(samples)-1)//100], max(samples))
    print({key: counts[key] for key in ("HD_START","HD_STOP","HD_INVALID","HD_FAIL","HD_ALIGNED","HD_PADDING","HD_TRANSPORT","TEST_TIMEOUT","TEST_MALFORMED")})


if __name__ == "__main__":
    summarize(Path(sys.argv[1]))

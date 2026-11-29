#!/usr/bin/env python3
"""Play a raw RGB565 frame sequence on the CardPuter Zero framebuffer.

The Zero's /dev/fb0 is 320x170 RGB565 with a 640-byte stride, so a frame is exactly
320*170*2 bytes with no padding. ffmpeg produces the frames with
  -vf scale=320:170 -pix_fmt rgb565le -f rawvideo
and this writes them straight to the framebuffer.

Run: fb_play.py frames.raw [fps] [loops]
"""
import sys
import time

FRAME_BYTES = 320 * 170 * 2

path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/frames.raw"
fps = float(sys.argv[2]) if len(sys.argv) > 2 else 24.0
loops = int(sys.argv[3]) if len(sys.argv) > 3 else 1

with open(path, "rb") as handle:
    data = handle.read()

frames = len(data) // FRAME_BYTES
print("frames %d  bytes %d" % (frames, len(data)), flush=True)
if not frames:
    sys.exit(1)

fb = open("/dev/fb0", "wb", buffering=0)
period = 1.0 / fps
for _ in range(loops):
    for n in range(frames):
        fb.seek(0)
        fb.write(data[n * FRAME_BYTES:(n + 1) * FRAME_BYTES])
        time.sleep(period)
fb.close()
print("done", flush=True)

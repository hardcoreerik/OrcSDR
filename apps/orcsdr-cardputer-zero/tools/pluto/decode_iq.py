#!/usr/bin/env python3
"""Decode ATSC IQ at an arbitrary sample rate.

sps is derived from the rate rather than assumed, so a capture at 2 or 3 samples per
symbol can be fed straight in. This matters because at 10.762 MS/s the pilot lands at
exactly half Nyquist, where the AD9361's decimation filters droop; capturing faster
moves the channel to a flat part of those filters.

Run: decode_iq.py [iq_path] [rate_sps] [out_ts]
"""
import os
import sys

from gnuradio import blocks, dtv, gr

SYMBOL_RATE = 4500000.0 / 286.0 * 684.0     # 10.762238 MHz
IQ = sys.argv[1] if len(sys.argv) > 1 else "/tmp/cap.iq"
RATE = float(sys.argv[2]) if len(sys.argv) > 2 else SYMBOL_RATE
TS = sys.argv[3] if len(sys.argv) > 3 else "/tmp/decoded.ts"


def main():
    if os.path.exists(TS):
        os.remove(TS)
    sps = float(sys.argv[4]) if len(sys.argv) > 4 else RATE / SYMBOL_RATE
    tb = gr.top_block("decode_iq")
    src = blocks.file_source(gr.sizeof_short, IQ, False)
    to_complex = blocks.interleaved_short_to_complex(False, False)
    rx = dtv.atsc_rx(RATE, sps)
    sink = blocks.file_sink(1, TS, False)
    tb.connect(src, to_complex, rx, sink)

    print("decoding %s at %.0f S/s, sps %.3f" % (IQ, RATE, sps), flush=True)
    tb.run()
    size = os.path.getsize(TS) if os.path.exists(TS) else 0
    print("done, %d bytes of transport stream" % size, flush=True)


if __name__ == "__main__":
    main()

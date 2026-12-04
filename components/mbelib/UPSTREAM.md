# mbelib IMBE subset

This component contains only the files needed for P25 Phase I IMBE 7200x4400
voice decoding from [szechyjs/mbelib](https://github.com/szechyjs/mbelib), pinned
from commit `9a04ed5c78176a9965f3d43f7aa1b1f5330e771f`.

The upstream ISC license is preserved in `COPYRIGHT` and every source file.
To update, replace the listed source/header files from a reviewed mbelib commit,
record its hash here, and run the OrcSDR P25 self-check plus the native Tab5 build.

`ambe3600x2450.c` / `ambe3600x2450_const.h` (AMBE+2: DMR, NXDN, System Fusion) and
`ambe3600x2400.c` / `ambe3600x2400_const.h` (AMBE: D-STAR) are files from the same
commit.

One local change, to keep when updating: in `ambe3600x2400.c` and `imbe7200x4400.c`
the upper interpolation index of the previous frame's amplitudes is limited to 56, the
last element of `log2Ml[57]` (upstream reads one past it when the previous frame has 56
harmonics; `ambe3600x2450.c` already limits it).

 The codec patent and commercial distribution review is separate.

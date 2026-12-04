# Third-party notices

The DMR interleave schedule in orcsdr_vocoder.c follows szechyjs/dsd include/dmr_const.h.
Copyright (C) 2010 DSD Author.

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND ISC DISCLAIMS ALL WARRANTIES WITH
REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY
AND FITNESS. IN NO EVENT SHALL ISC BE LIABLE FOR ANY SPECIAL, DIRECT,
INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM
LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE
OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
PERFORMANCE OF THIS SOFTWARE.

The two added AMBE+2 files are unmodified from mbelib 9a04ed5c78176a9965f3d43f7aa1b1f5330e771f, matching the pin of the existing IMBE subset. Source license is ISC; separate codec patent and commercial distribution review remains necessary.

The D-STAR AMBE interleave tables in orcsdr_vocoder.c follow szechyjs/dsd
include/dstar_const.h at 59423fa46be8b41ef0bd2f3d2b45590600be29f0, same copyright and ISC
notice as above. No other dsd file is used; its GPL-licensed D-STAR header code is not.

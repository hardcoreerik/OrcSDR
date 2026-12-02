"""Frequency profiles for the Pluto POCSAG bench: the channels a POCSAG receiver is expected to meet, per area.

Only numbers with a primary source are marked verified. Nothing here says a channel is active anywhere: the bench is
conducted (cable and attenuator into the receiver), so it tests whether the receiver tunes, decodes and reports at each
frequency, not whether the frequency carries paging. Paging that is FLEX or ERMES rather than POCSAG (the Netherlands
P2000 at 169.65 MHz, the ex-ERMES 169.6125-169.8125 MHz band in the UK) is left out on purpose.

Each profile: name -> dict(freqs_hz=[...], source=str, verified=bool, pluto_ok=bool). `pluto_ok` is False below the
AD9361's lowest tunable frequency (about 70 MHz): the receiver can be configured there but the bench cannot transmit.
"""
from __future__ import annotations


def _range(first_hz, last_hz, step_hz):
    return [first_hz + i * step_hz for i in range(int(round((last_hz - first_hz) / step_hz)) + 1)]


PROFILES = {
    "ism": dict(
        freqs_hz=[433_920_000],
        source="433.920 MHz ISM, the frequency of the earlier OrcPager bench (conducted only)",
        verified=True, pluto_ok=True),
    "fw-seed": dict(
        freqs_hz=[152_007_500, 152_240_000, 152_480_000, 152_840_000, 157_450_000, 157_740_000,
                  158_100_000, 158_460_000, 158_700_000],
        source="the Tab5 firmware's built-in FIND PAGERS seed (main.cpp kPocsagDiscoveryDefaultChannelsHz)",
        verified=True, pluto_ok=True),
    "us-vhf": dict(
        freqs_hz=[152_007_500, 152_240_000, 152_840_000, 158_100_000, 158_700_000],
        source="47 CFR 22.531 (152.24, 152.84, 158.10, 158.70; read at law.cornell.edu 2026-12-01) and the "
               "47 CFR 2.106 note on 152.0075 MHz one-way paging",
        verified=True, pluto_ok=True),
    "us-931": dict(
        freqs_hz=_range(931_012_500, 931_987_500, 25_000),
        source="47 CFR 22.531: 40 channels, 931.0125 to 931.9875 MHz in 25 kHz steps (law.cornell.edu 2026-12-01)",
        verified=True, pluto_ok=True),
    "us-lowvhf": dict(
        freqs_hz=_range(35_200_000, 35_660_000, 20_000) + _range(43_200_000, 43_660_000, 20_000),
        source="47 CFR 22.531: 35.20-35.66 and 43.20-43.66 MHz in 20 kHz steps",
        verified=True, pluto_ok=False),
    "au-148": dict(
        freqs_hz=_range(148_012_500, 149_237_500, 25_000),
        source="ACMA RALI LM 2 (Nov 2025): 50 exterior paging channels at 147.9875 MHz + n x 25 kHz in 148.00-149.25 MHz",
        verified=True, pluto_ok=True),
    "de-466": dict(
        freqs_hz=[465_970_000, 466_075_000],
        source="Wikipedia (POCSAG): Skyper former 465.970 MHz and 466.075 MHz; the two pages disagree on current use",
        verified=False, pluto_ok=True),
}

# Areas with no profile because no primary source was read.
NO_PROFILE = {
    "uk": "no Ofcom document read confirmed a POCSAG allocation",
    "jp": "ITU-R M.584-2 describes FLEX-TD for Japan (Annex 2), a different protocol; no POCSAG source read",
}

DEFAULT_REGIONS = ["ism", "fw-seed", "us-vhf", "us-931", "au-148"]

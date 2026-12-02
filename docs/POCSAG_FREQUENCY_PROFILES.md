# POCSAG frequency profiles

`FIND PAGERS` scans the frequency candidates in `/orcsdr/pocsag_scan.cfg`.
This file is OrcSDR's frequency-profile database: it is local, editable on
the SD card, and deliberately separate from firmware so a device is never
limited to one city or county.

Each non-comment line is a frequency in Hz (`152007500`), a frequency in MHz (any
number with a decimal point, `152.0075`), a range `first-last/step` such as
`931.0125-931.9875/25k` (step in Hz, or kHz with a `k`), or `dwell_ms=N`. Up to 256
frequencies are kept. The scanner dwells four seconds (`dwell_ms`, 1000 to 30000)
per candidate and selects a channel only after seeing real BCH-valid POCSAG
evidence. A candidate with only corrected words is reported as weak rather
than treated as a confirmed pager channel.

## Built-in seed

When no usable SD profile exists, OrcSDR uses the small generic US paging seed
shown below. It is a starting point for discovery, not a worldwide database
and not a claim that every channel carries POCSAG.

```text
152007500
152240000
152480000
152840000
157450000
157740000
158100000
158460000
158700000
```

## Build a local or regional profile

Copy this template to `/orcsdr/pocsag_scan.cfg`, then add only candidates
whose source, jurisdiction, and date you recorded. Keep profiles by region on
your computer and copy the intended one to the SD card before scanning.

```text
# Profile: region or service area
# Source: public licensing record, monitoring notes, or operator authorization
# Reviewed: YYYY-MM-DD
433920000
```

Do not ship a local profile as a universal default. A CAPCODE directory is a
separate local database: it is built from pages the receiver has actually
decoded and does not identify a transmitter by frequency alone.

## Band templates with their sources

These are starting points for a profile you keep on your own computer. Each line states where the numbers come from and when they were checked; none of them says the band is active where you are, and none is a default.

```text
# United States, 931 MHz one-way paging: 40 channels, 931.0125 to 931.9875 MHz in 25 kHz steps
# Source: 47 CFR 22.531 (read at law.cornell.edu 2026-12-01; the page's amendment history ends 2005)
931.0125-931.9875/25k

# United States, high-VHF paging channels listed in 22.531
152.24
152.84
158.10
158.70

# Australia, 148 MHz paging band: 50 channels at 147.9875 MHz + n x 25 kHz
# Source: ACMA RALI LM 2 (Paging Services), Nov 2025 edition; check the current edition before use
148.0125-149.2375/25k
```

Not covered because no primary source was read: the 929 MHz band, 35 and 43 MHz low-VHF paging, and any Ofcom or German allocation. A band that carries FLEX or ERMES rather than POCSAG will lock nothing here. Scanning many channels takes time: 40 channels at 4 s is under three minutes, 256 channels about 17 minutes, so keep a profile to the channels you have a reason to expect.


# Satellite Dashboard: What Users Actually Want (research, Dec 2026)

Scope: OrcSDR on M5Stack Tab5 (ESP32-P4, 1280x720 touch, no PC) + RTL-SDR (24 MHz-1.7 GHz, ~2.4 MS/s, 8-bit).
Research date: 2026-12-07. Method: web search + page fetches (AMSAT, ARISS, CelesTrak, SatNOGS/Libre Space, TinyGS, RTL-SDR.com, Hackaday, GitHub issues), plus a Grok CLI pass for Reddit/X threads (Reddit could not be fetched directly here; Reddit/X URLs marked **[G]** came from that pass and were not opened by me, though three of its non-Reddit citations were spot-checked and matched).

---

## 1. Executive summary

1. **The 137 MHz weather hobby has changed.** NOAA-15/18/19 are all decommissioned (Jun-Aug 2025). APT is gone, and no future mission carries it. The entry-level weather target is now **Meteor-M N2-3 and N2-4 LRPT on 137.9 MHz (72k OQPSK)**. LRPT is digital, less forgiving than APT, and the users' biggest weather pain point is decoding it.
2. **The ISS has moved to UHF for hobby reception.** As of ARISS status 24 Nov 2026: FM repeater downlink **437.800**, APRS (RS0ISS) on **437.825**, and 2026 SSTV events on **437.550** (Robot 36). Many apps and guides still default to 145.800/145.825, so a hard-coded frequency list will be wrong.
3. **TLE format is broken for new satellites.** CelesTrak ran out of 5-digit catalog numbers on 2026-07-11. New objects (e.g. SO-131 = 101101) **have no TLE**, only OMM/GP data (CSV/JSON/XML/KVN). AMSAT now distributes GP JSON/XML/KVN and asks operators to check that trackers handle six-digit numbers. **OrcSDR must parse OMM (JSON or CSV), not just TLE.**
4. **The top user needs, in order:** a correct "what's up, when, and is it alive" answer offline. Then automatic Doppler-corrected tuning (an SDR can do this digitally, unlike HTs). Then "where do I point" (big az/el, compass, sky plot). Then one-device field operation with no laptop. Then signal confirmation and decoding (waterfall, SNR, live image). Then logging and recording.
5. **On-device decode on the ESP32-P4 is realistic for low-rate modes:** NFM voice, APRS/AX.25 1k2 AFSK, 9k6 G3RUH/GMSK, 1k2 BPSK (FUNcube), CW beacons, ISS SSTV (Robot 36), and probably Inmarsat STD-C/AERO. **LRPT is a stretch target.** Demodulate live with a constellation and lock indicator, save soft symbols, and decode after the pass. GOES HRIT (927 ksps) and HRPT are record-IQ (or dish-aiming meter) only.
6. **Closest existing comparables are tiny ESP32 devices**: CardSat (M5Stack Cardputer ADV) and PaperSat (M5Paper), both on AMSAT's software list. On desktop, **SkyRoof** (Windows) is the reference for "SDR + tracker in one", with a waterfall whose transmitter labels follow Doppler. No existing product combines a standalone SDR, tracker and decoder in one handheld. That is OrcSDR's gap.

---

## 2. Ranked user needs (with evidence)

Rank reflects frequency across sources and how often it blocks a successful pass.

| # | Need | Evidence (short quotes, <15 words) |
|---|------|------------------------------------|
| 1 | **Accurate, current pass prediction offline, with fresh elements** | A month-old Gpredict TLE put the ISS over the wrong continent: "over a month ago" ([G] reddit.com/r/tifu/comments/1jdlhqj). "TLEs go out of date after about 2 weeks" (same thread). New cubesats ship with pre-launch TLEs, about 5.5 min early ([community.libre.space/t/…/15489](https://community.libre.space/t/tle-update-request-98197-bee-1012-uelysys-sd-1sat/15489)). After an ISS reboost the observations "had a doppler shift" ([community.libre.space/t/…/15237](https://community.libre.space/t/observation-14895793-iss-25544-tles-off/15237)). SDRstore's 2026 guide lists "forgetting to update TLEs" as a top beginner mistake ([sdrstore.eu](https://www.sdrstore.eu/rtl-sdr-weather-satellite-reception-2026-what-still-works/)). |
| 2 | **Know which satellites are actually alive and transmitting** | "Do all meteor M2-x sats still transmit?" ([G] reddit r/RTLSDR 1qn0nbz, Jan 2026). "is there really no APT anymore?" ([G] r/RTLSDR 1lb1wft). Following old NOAA guides is a top beginner trap ([sdrstore.eu](https://www.sdrstore.eu/rtl-sdr-weather-satellite-reception-2026-what-still-works/)). A ham web tracker was built around which birds were "heard in the last 24 h" ([G] r/amateursatellites 1x1na5l). AMSAT exposes heard/not-heard reports via an API ([amsat.org/status/api](https://www.amsat.org/status/api)). |
| 3 | **Doppler handled automatically** | On 70 cm "the Doppler shift is 20+ kHz across a pass" ([hamradio-dashboard guide](https://hamradio-dashboard.pages.dev/guides/satellite-beginner)). "Doppler part was the bit that kept biting me" ([G] r/RTLSDR 1sjchc3). A user asked for a "better way than to do that manually in SDR++" for ISS SSTV ([G] r/RTLSDR 1kgsllk). Look4Sat issue: "Increase Doppler correction update rate" ([#257](https://github.com/rt-bishop/Look4Sat/issues/257)). **Caveat:** for LRPT/APT the SDR++ author says "Do NOT use doppler correction", because the demod PLL tracks it ([G] r/RTLSDR 1i6ppb8). Doppler handling must be per mode. |
| 4 | **"Where do I point?"**: big az/el, direction, sky plot, compass | HamSat advertises a full-screen in-pass view with Doppler dial frequencies ([AMSAT software list](https://www.amsat.org/software/)). Beginner guides say to aim at the predicted azimuth, using a compass app ([hamradio-dashboard](https://hamradio-dashboard.pages.dev/guides/satellite-beginner)). Common questions on V-dipole orientation and QFH polarization ([G] r/RTLSDR 1kp6uc7, 1d6eun5). PaperSat draws a 45-second look-ahead arrow on its polar plot ([github.com/prstoetzer/PaperSat](https://github.com/prstoetzer/PaperSat)). |
| 5 | **One device in the field, no laptop or phone juggling** | "so i dont need to carry a laptop" ([G] r/amateurradio 1oa5ov6). One user runs "Look4Sat on one phone and use another with an SDR" ([G] r/amateurradio 1pm3g8u). Field gear is "pretty chaotic" ([G] r/amateurradio 1ogtjln). Look4Sat's maintainer declined native RTL-SDR support ([#219](https://github.com/rt-bishop/Look4Sat/issues/219)). The workaround is phone to rigctl to SDR++ to capture ISS SSTV "with just my phone". CardSat and PaperSat exist because people want self-contained trackers ([AMSAT software](https://www.amsat.org/software/)). |
| 6 | **Pass quality filter: is it worth going outside?** | Beginners waste time on low passes. The advice is to start on high ones ([sdrstore.eu](https://www.sdrstore.eu/rtl-sdr-weather-satellite-reception-2026-what-still-works/)). FM guides say to filter for passes above 30° elevation ([hamradio-dashboard](https://hamradio-dashboard.pages.dev/guides/satellite-beginner)). Look4Sat requests: configurable elevation colour thresholds ([#224](https://github.com/rt-bishop/Look4Sat/issues/224)), filter by band ([#214](https://github.com/rt-bishop/Look4Sat/issues/214)), and filter by visible/eclipsed ([G] #178). |
| 7 | **Confirmation that the signal is there, and decoding that "just works"** | LRPT is "something of a challenge" ([G] r/RTLSDR 1p5g8et). "SatDump refuses to decode it" ([G] r/amateursatellites 1ocz812). Users fed NFM audio into an LRPT decoder instead of baseband ([G] r/RTLSDR 1rt0awe). A Hackaday commenter said APT was "so forgiving" compared with LRPT ([hackaday 2025-06-12](https://hackaday.com/2025/06/12/end-of-an-era-noaas-polar-sats-wind-down-operations)). Users want live SNR, constellation, sync and the image building during the pass ([G] 1p5g8et). |
| 8 | **Correct frequency/mode/tone database tied to each satellite** | Satellite names show as "OBJECT XX" instead of ham names ([Look4Sat #239](https://github.com/rt-bishop/Look4Sat/issues/239)). Users want mode, CTCSS and recent-heard shown with the pass ([G] 1x1na5l). SatNOGS DB is the de facto open transmitter DB with an API ([wiki.satnogs.org/DB](https://wiki.satnogs.org/DB)). CardSat pulls its transponders from it and caches them offline ([CardSat](https://github.com/prstoetzer/CardSat)). |
| 9 | **Pass alerts / AOS alarm** | CardSat has an AOS alarm and deep-sleeps until the next pass ([CardSat](https://github.com/prstoetzer/CardSat)). HamSat uses a lock-screen Live Activity ([G] App Store). Predict's spoken alerts are still remembered fondly on Hackaday ([hackaday 2025-06-10](https://hackaday.com/2025/06/10/skyroof-a-new-satellite-tracker-for-hams)). The web tracker in [G] 1x1na5l adds an AOS notification. |
| 10 | **Unattended recording and logging of captures** | The standard SatDump workflow is to pick a high pass, start recording before the rise, and let it process ([sdrstore.eu](https://www.sdrstore.eu/rtl-sdr-weather-satellite-reception-2026-what-still-works/)). ARISS gives award certificates for uploaded SSTV images ([ARISS/AMSAT ANS](https://www.amsat.org/ans-130-amsat-news-service-weekly-bulletins/)). SatNOGS's culture is logging every observation. Users want a one-tap AMSAT status report ([G] 1x1na5l). |
| 11 | **Location and time without fuss** | CardSat accepts a grid, lat/lon, or GPS over Grove/LoRa GNSS, with manual clock set when there's no network ([CardSat](https://github.com/prstoetzer/CardSat)). PaperSat offers 4/6-character Maidenhead, lat/lon, or "auto via WiFi" IP geolocation ([PaperSat](https://github.com/prstoetzer/PaperSat)). One user wanted a GPS so az/el doesn't drift on a pocket tracker ([G] r/amateurradio 1pm3g8u). |
| 12 | **Avoid loading huge catalogs (Starlink) and keep satellite lists short** | "Option to not load Starlink data" ([Look4Sat #217](https://github.com/rt-bishop/Look4Sat/issues/217)), "only show selected satellites" ([#223](https://github.com/rt-bishop/Look4Sat/issues/223)). CelesTrak now enforces one download per 2-hour update cycle ([CelesTrak GP formats](https://celestrak.org/NORAD/documentation/gp-data-formats.php)). |

Secondary or niche wishes: an AR/camera overlay of the satellite ([Look4Sat #198](https://github.com/rt-bishop/Look4Sat/issues/198)), rotator control and a park button ([#269](https://github.com/rt-bishop/Look4Sat/issues/269), [#182](https://github.com/rt-bishop/Look4Sat/issues/182)), CAT/Doppler to an external rig without a PC ([#262](https://github.com/rt-bishop/Look4Sat/issues/262)), and Bluetooth CAT "without proprietary apps" (AMSAT-SM via ANS).

---

## 3. Pain points (consolidated)

| Pain point | Who hits it | What OrcSDR can do |
|---|---|---|
| Stale or missing elements; Starlink bloat; 6-digit catalog numbers silently break old parsers (Gpredict decoded Alpha-5 IDs as 0) | Everyone | OMM-first parser (CSV or JSON), 9-digit catalog IDs, per-satellite element-age badge, small curated groups (amateur, weather, stations, cubesat). Download over WiFi at most every 2 h, and cache to SD. |
| Following dead-satellite guides (NOAA APT) | Beginners | Ship a curated "alive" list with status and "last verified" date. Show heard-in-last-24 h from the AMSAT API when online. Gray out decommissioned birds. |
| Hand-tuning Doppler on HTs (two radios, "a third arm") | FM sat chasers | Digital Doppler NCO inside the SDR. The RTL tunes to a fixed centre and the DDC follows the satellite. Per-mode policy: correct for NFM, SSB, CW, AFSK, GMSK and SSTV; let the PLL track for LRPT. |
| Pointing a handheld antenna and orientation confusion | Everyone | Huge az/el readout, arrow "turn left 30°", a sky plot with a look-ahead arrow, and polarization tips per band. Use the IMU for tilt if present (Tab5 has a BMI270 IMU). Compass heading needs a magnetometer, which isn't confirmed onboard. |
| LRPT decoding failures (gain overload, wrong input, low passes) | Weather beginners | Live constellation, SNR, lock and frame counters, gain-overload warning, minimum-elevation gating, and a pass-quality score. |
| Too many devices in the field | Portable ops | Single device: tracker, SDR, decoder, recorder and log, offline. |
| L-band frustration ("yielded one good photo" in three weeks) | Advanced | Treat L-band as aim-and-record with a signal-quality meter. Don't promise decoding. |
| Ham satellites go silent in eclipse or on schedules (AO-7, FO-29, AO-91, PO-101) | Ham sats | Show sunlit/eclipse along the pass, plus schedule and notes fields from the DB. |

---

## 4. Current satellite landscape for RTL-SDR range (verified Dec 2026)

Confidence: **H** = official source dated within ~6 weeks. **M** = official but older, or community reports. **L** = conflicting or no recent evidence.

### 4.1 Weather (137 MHz and L-band)

| Satellite | Freq / mode | Status Dec 2026 | Conf. | Sources |
|---|---|---|---|---|
| NOAA-15 | 137.620 APT | **Decommissioned 19 Aug 2025** (last APT transmitter) | H | [NESDIS](https://www.nesdis.noaa.gov/news/legacy-orbit-noaa-decommissions-the-poes-satellite-constellation), [CIMSS](https://cimss.ssec.wisc.edu/satellite-blog/archives/66522) |
| NOAA-18 | 137.9125 APT | **Decommissioned 6 Jun 2025** (S-band failure) | H | [CIMSS](https://cimss.ssec.wisc.edu/satellite-blog/archives/65190), [OSPO](https://ospo.noaa.gov/operations/poes/status.html) |
| NOAA-19 | 137.100 APT | **Decommissioned Aug 2025** (battery cell failure; passivated about 13 Aug) | H | [OSPO msg](https://ospo.noaa.gov/data/messages/2025/08/MSG_20250819_1547.html) |
| Meteor-M N2-3 | **137.900 MHz LRPT, 72k OQPSK** (137.1 listed as alternate); HRPT 1700 MHz | **Active.** X-band dead. Image on 5 Dec 2026 with a channel swap for maintenance. | H/M | [USRadioGuy](https://usradioguy.com/?p=5849), [WMO OSCAR](https://space-test.oscar.wmo.int/satellites/view/meteor_m_n2_3), [G] x.com/SV2HWM (5 Dec 2026) |
| Meteor-M N2-4 | **137.900 MHz LRPT, 72k** (both satellites sometimes on 137.9, so they can't be told apart by frequency) | **Active.** SatNOGS shows observations 4-5 Dec 2026. Occasional TX glitches. METEOSAR can't run alongside other sensors. | H/M | [SatNOGS DB 59051](https://db.satnogs.org/satellite/59051), [libre.space glitch](https://community.libre.space/t/observation-14082475-meteor-m2-4-59051-lrpt-tx-glitch/14784), [G] CGMS Jun 2026 |
| Meteor-M N2 / N2-2 | — | Dead (N2-2 HRPT stopped Jul 2024) | H | [USRadioGuy](https://usradioguy.com/?p=5849) |
| GOES-19 (E, 75.5°W) / GOES-18 (W) | HRIT/EMWIN **1694.1 MHz**, 927 ksps BPSK | Operational. Needs a dish (about 60-100 cm grid), SAWbird LNA and bias-tee. At the top edge of RTL-SDR range. 1695-1710 MHz cellular auction may interfere in the US. Americas only. | H | [NOAA HRIT](https://www.ospo.noaa.gov/operations/goes/hrit/), [noaasis reception](https://noaasis.noaa.gov/GOES/HRIT/reception.html) |
| Elektro-L (3/4/5) | LRIT/HRIT L-band | Elektro-L No.5 launched 12 Feb 2026. EMEA/Asia coverage. Dish needed. | M | [rtl-sdr.com Electro-L tag](https://www.rtl-sdr.com/tag/electro-l/) |
| Meteor HRPT / MetOp AHRPT / FY-3 | 1.7 GHz, about 0.6-3.5 Mbps | Needs a tracking dish and more bandwidth. Not a handheld target. | H | [sdrstore.eu](https://www.sdrstore.eu/rtl-sdr-weather-satellite-reception-2026-what-still-works/) |

### 4.2 ISS (ARISS status 24 Nov 2026; ANS-340, 6 Dec 2026)

| Service | Frequency | Status | Conf. |
|---|---|---|---|
| FM voice repeater (NA1SS, Columbus D710GA) | Up 145.990 (PL 67), **down 437.800** | Active | H |
| APRS digipeater (RS0ISS, Zvezda D710GA) | **437.825 MHz** 1k2 AFSK | Active, "still being troubleshot". Not on 145.825 at present. | H |
| SSTV events | **437.550 MHz FM, Robot 36** in 2026 (Series 31 Apr, 32 May, 34 Oct 2026) | Event-based, none scheduled as of 7 Dec | H |
| School contacts (crew voice) | Historically 145.800. 2026 radios are UHF-centric, so confirm per event. | Scheduled | M |
| HamTV | 2395 MHz | Out of RTL-SDR range | H |

Sources: [ARISS status](https://www.ariss.org/current-status-of-iss-stations.HTML), [ANS-340](https://www.amsat.org/ans-340-amsat-news-service-weekly-bulletins/), [libre.space 437.825](https://community.libre.space/t/iss-packet-radio-still-on-437-825/14624), [SSTV series 31](https://issfanclub.eu/2026/04/10/ariss-sstv-series-31-10-april-2026-starting-1200-utc-ending-14-april-2026-1355-utc/), [AMSAT-UK Oct 2026](https://amsat-uk.org/tag/ariss/). **Design implication:** the ISS entry needs multiple transmitters with an "active now" flag. Never hard-code 145.800/145.825.

### 4.3 FM amateur satellites (AMSAT FM page, updated 15 Nov 2026)

OrcSDR is receive-only, so the useful part is the downlink. Listening to FM sat QSOs is a popular SWL activity.

| Sat | Downlink (MHz) | Uplink / tone (for display) | Status | Conf. |
|---|---|---|---|---|
| SO-50 | 436.795 | 145.850 / 67 Hz (arm: 74.4 Hz) | Active | H |
| AO-91 (Fox-1B) | 145.960 | 435.250 / 67 | Active in sunlight only (battery). Conflicting "end of mission" in 2025. | M |
| AO-123 (ASRTU-1) | 435.400 | 145.850 / 67 | Active | H |
| IO-86 (LAPAN-A2) | 435.880 | 145.880 / 88.5 | Scheduled. Equatorial orbit (±30°), so not visible at higher latitudes. | M |
| PO-101 (Diwata-2) | 145.900 | 437.500 / 141.3 | "Reported to be failing", scheduled | L |
| CAS-3H (LilacSat-2) | 437.200 | 144.350 | No set schedule | L/M |
| SO-131 (UNNE-1B) | 436.888 | 145.925 | **New. On since 13 Nov 2026. Catalog 101101, no TLE, OMM only.** | H |
| SO-132 (HADES-L) | 436.665 | 29.472 | Heard, not yet opened for use | M |
| RS95S (QMR-KWT-2) | 436.950 | 145.920 / 67 | On during testing, also SSTV | L |
| TEVEL2-1..9 | 436.400 | 145.970 | Unreliable (random restarts). 9k6 BPSK beacon. | L |
| AO-27 | 436.795 | — | **Non-operational** (AMSAT Feb 2026) | M |

Sources: [AMSAT FM summary](https://www.amsat.org/fm-satellite-frequency-summary/), [ANS-340](https://www.amsat.org/ans-340-amsat-news-service-weekly-bulletins/), [AO-27 status](https://www.amsat.org/?p=60643). Reentered Nov-Dec 2026: CatSat, MO-122 (MESAT1), RS51S. Remove these.

### 4.4 Linear transponders (AMSAT linear page, updated 31 Oct 2026)

On an RTL-SDR these are listen-only SSB/CW passbands. They need about 1 Hz-resolution Doppler and an SSB demodulator.

| Sat | Downlink passband (MHz) | Beacon | Status |
|---|---|---|---|
| RS-44 | 435.610-435.670 USB | 435.605 CW | Active (H) |
| AO-7 | Mode B 145.925-145.975, Mode A 29.400-29.500 | 29.502 | Sunlight only (H) |
| FO-29 | 435.800-435.900 | 435.795 CW | **Silent in eclipse season since 17-18 Nov. Back mid-Dec.** (H) |
| AO-73 (FUNcube-1) | 145.950-145.970 | 145.935 BPSK 1k2 telemetry | Transponder in eclipse (H) |
| JO-97 | 145.855-145.875 | — | Telemetry inoperative (M) |
| TO-108 (CAS-6) | 145.915-145.935 | 145.910 CW, 145.890 4k8 GMSK | Intermittent (M) |
| QO-100 | 10489.5 MHz (GEO) | — | **Not reachable** without a 10 GHz LNB down-converter (outside RTL range) |

Source: [AMSAT linear summary](https://www.amsat.org/linear-satellite-frequency-summary/).

### 4.5 Digipeater and APRS satellites (AMSAT, updated 19 Nov 2026)

- **145.825 MHz 1k2 AFSK APRS**: NO-44 (PCSAT), SONATE-2 (DP0SNX), IO-86, KNACKSAT-2 (9k6). The ISS is currently on 437.825 instead.
- **9k6 G3RUH/GMSK UHF**: AO-129 (435.900, enabled 30 Nov 2026), CroCube 436.775, KOSTKA 436.870, LASARsat 436.925, Marina 436.680, GRBBeta 436.785, Foresail-1p 437.125 (Skylink), ARICA-2 436.830 (4k8).

Source: [AMSAT digipeaters](https://www.amsat.org/live-digipeater-satellites/). A per-satellite decode count is available from SatNOGS DB.

### 4.6 CubeSat telemetry beacons (435-438 MHz)

- There are dozens, constantly changing (launch, decay, failure). Modes: CW, 1k2 AFSK AX.25, 1k2/9k6 BPSK, 4k8/9k6 GMSK/G3RUH, AX100 ASM+Golay, and some LoRa. gr-satellites and SatNOGS DB are the reference for framing. Examples include MAVERIC at 437.575 (AX100) ([ISI](https://www.isi.edu/centers-serc/research/nanosatellites/maveric/global-telemetry-access/)).
- **Do not ship a static list.** Pull transmitters from the SatNOGS DB API (`/api/transmitters/`, with fields for mode, baud, and alive/dead status). Cache it, and show 30-day decode activity when online.
- New 2026 sats often have 6-digit catalog IDs and pre-launch elements. Users then need to pick the right object and nudge the time offset (see the SatNOGS TLE-request threads).

### 4.7 LoRa satellites (TinyGS)

- TinyGS is still large: about 2,250 stations and more than 100 satellites tracked ([G] tinygs.com). It's receive-only in practice, with "no satellites are currently receiving LoRa" uplink ([newsletter 22 Nov 2026](https://tinygs.com/newsletters/2026-11-22-weekly-newsletter)).
- Activity: new LoRa object 101399 near 436.905 MHz (62.5 kHz BW, SF8, sync 0x12). CATSAT decayed late Nov. Tianqi interference skewed counts in Sep 2026 ([G] newsletter 2026-09-27).
- **Feasibility:** LoRa demod from RTL-SDR IQ is possible in software (dechirp plus FFT; SF8-SF12 at 62.5-125 kHz is cheap). The simpler route is an SX1262/SX1278 module over M5Bus or Grove. Value is medium-low. It suits a "fun extra" tile, not a core page.

### 4.8 Other L-band and 137 MHz

| Target | Freq | RTL-SDR feasibility | On-device decode? |
|---|---|---|---|
| Inmarsat STD-C EGC (NCS) | about 1537-1545 MHz, 1200 sym/s BPSK | Patch antenna (GEO, fixed pointing) plus LNA. Well documented ([rtl-sdr.com tutorial](https://www.rtl-sdr.com/rtl-sdr-tutorial-decoding-inmarsat-std-c-egc-messages/)). | **Likely yes.** Low rate: demod, deinterleave, Viterbi, then text messages. Good "no-pass-needed" content. |
| Inmarsat AERO (600/1200/10500 bps) | about 1545 MHz | Same antenna | 600/1200 likely. 10.5k harder. |
| Iridium | 1616-1626.5 MHz, 10 MHz wide | RTL sees a 2.4 MHz slice. gr-iridium is CPU-heavy. | Record IQ or burst-detect only. Rate it stretch or no. |
| Orbcomm | 137.2-137.8 MHz, 4800 bps SDPSK | A V-dipole works ([rtl-sdr.com](https://www.rtl-sdr.com/tag/orbcomm/)) | Telemetry decode feasible. Current fleet activity **unverified (L)**. Low user demand. |

### 4.9 On-device feasibility summary (ESP32-P4, 400 MHz dual RISC-V, 32 MB PSRAM)

Reference point: dbdexter's `meteor_demod` runs LRPT demod live on a Pi Zero (single core, 1 GHz ARM11) at about 35% CPU. Demod plus decode reaches about 75% ([github.com/dbdexter-dev/meteor_demod](https://github.com/dbdexter-dev/meteor_demod)). I found no ESP32-class weather-sat decoder anywhere, so OrcSDR would be first.

| Mode | Live on device | Notes |
|---|---|---|
| NFM voice (FM sats, ISS repeater) with Doppler NCO | **Yes** | Core |
| CW / SSB passband listen (linear sats) | **Yes** | Doppler at 1 Hz steps, about 10 Hz update |
| APRS / AX.25 1k2 AFSK | **Yes** | Decoded packet list plus map pins |
| 9k6 G3RUH/GMSK, 1k2 BPSK (FUNcube), 4k8 GMSK | **Yes** | Frame hex plus a few known parsers |
| ISS SSTV Robot 36 / PD120 | **Yes** | Live image painting, a big crowd-pleaser |
| Meteor LRPT (72k OQPSK) | **Demod live: probably. Full decode: stretch.** | Recommended: live constellation, lock and SNR; save soft symbols (about 144 KB/s, roughly 130 MB per 15-min pass) to SD; decode Viterbi/RS/JPEG after the pass on device. Fallback is to also save IQ (about 288 kS/s × 2 B = 576 KB/s, roughly 0.5 GB per pass) for SatDump on a PC. |
| GOES HRIT 1694.1 (927 ksps) | **No** (record only) | Make it a **dish-aiming signal meter** (carrier SNR and BPSK lock) plus IQ record. Note: 2.4 MS/s IQ is about 4.8 MB/s to SD. |
| Inmarsat STD-C / AERO low-rate | **Likely yes** | Stretch feature |
| Iridium, HRPT/AHRPT | **No** | Out of scope |
| LoRa (TinyGS sats) | Possible | Low priority |

---

## 5. What to show during a pass (consensus)

From HamSat, Look4Sat, Gpredict, SkyRoof, CardSat, PaperSat, and the user wishes above:

- **Must show:** satellite name and active transmitter. AOS/LOS countdown (to the second). Current **azimuth and elevation in very large digits**. Direction of travel and next-position arrow. **Max elevation** with its time and azimuth. **Range** (km). **Range-rate** (km/s). **Doppler** (Hz/kHz) for the selected transmitter, plus the corrected frequency. Sunlit or eclipse. Element age.
- **Sky / polar plot:** horizon rings at 0/30/60°, the whole pass track coloured by elevation, a live dot, AOS (green) and LOS (red) markers. The SatNOGS community explicitly asked for entry and exit markers ([libre.space](https://community.libre.space/t/feature-request-network-polar-plot-entry-exit-marker/1877)). Add an optional North-up / heading-up toggle.
- **Map:** ground track (current and next orbit), footprint circle, day/night terminator, and the observer. CardSat added an OSCARLOCATOR-style board and footprint map ([CardSat](https://github.com/prstoetzer/CardSat)).
- **Signal side (SDR-specific, OrcSDR's advantage):** a waterfall with transmitter markers that **follow Doppler** (SkyRoof's signature feature: [rtl-sdr.com](https://www.rtl-sdr.com/skyroof-new-ham-satellite-tracking-and-sdr-receiver-software/)), signal level and SNR, and per-mode decoder output (constellation, lock, frame count, image).
- **Pass header details:** mode, CTCSS (for reference), schedule notes, heard-in-last-24 h.

---

## 6. Data handling requirements

**Orbital elements (TLE/OMM)**
- Parse **OMM CSV or JSON** (CelesTrak default is CSV since May 2026 and it's 3× smaller than JSON). Support **9-digit catalog numbers**. Keep a legacy 3LE parser for old satellites and user imports. Alpha-5 is optional.
- Sources, in preferred order:
  - AMSAT GP data. It's curated for hams, and AMSAT keeps legacy TLE bulletins for older sats ([ANS](https://www.amsat.org/ans-200-amsat-news-service-weekly-bulletins/)).
  - CelesTrak `gp.php?GROUP=amateur|weather|stations|cubesat|noaa&FORMAT=CSV`. Use `.org`, never `.com`.
  - SatNOGS DB (it includes freshly launched objects).
  - Manual import from SD.
- **CelesTrak etiquette is enforced:** data updates every 2 h; a repeat download within the same cycle returns 403; 50+ errors per 2 h gets the IP firewalled. Never fetch "active" or Starlink ([CelesTrak](https://celestrak.org/NORAD/documentation/gp-data-formats.php)). Download only on demand or once every 12-24 h, cache to SD, and stop after any non-200 response.
- **Age warnings:** green under 3 days, amber 3-7 days, red over 14 days, and "very stale" for the ISS after a reboost. Show the age on every pass screen.
- **Time:** use NTP when on WiFi, else the RTC, with a drift warning. A 1 s error is about 7.5 km along-track, which is fine for pointing and Doppler.

**Transmitters / frequency DB**
- Import from SatNOGS DB `/api/transmitters/` (mode, baud, downlink, alive flag). Overlay with a small curated "OrcSDR verified" table (Section 4) with a `last_verified` date. Cache offline. Allow user edits.

**Status**
- When online, use the AMSAT Status API (`/status/api/v1/…`, reports heard / not heard / telemetry only) for an "alive" badge.

**Observer**
- Maidenhead grid (4/6/8 characters), lat/lon/altitude, or GPS (Grove or M5Bus module). WiFi IP-geolocation is an optional rough fallback. Show the grid on the status bar.

**Alerts**
- AOS-N-minutes alarm (sound, plus screen wake from sleep) for favourites with max elevation above a threshold. Optional "auto-record this pass" with a pre-roll.

**Logging**
- One record per pass: sat, transmitter, start/stop, max elevation, peak SNR, frames decoded, files (IQ, WAV, soft symbols, PNG). An image gallery for SSTV and LRPT. CSV export.

---

## 7. Recommendation: 6-page portable Satellite dashboard

Design principles from the research: **offline-first**, **big glanceable numbers** (users are holding an antenna), **one tap from "next pass" to "receiving"**, honest "alive/stale" signalling, and per-mode Doppler policy.

### Page 1 — **Up Next** (home)
- Hero card: next worthwhile pass (above the user's elevation threshold) with a countdown, max elevation, direction ("rises SW, peaks 62° SE"), mode and frequency, and an "alive" badge.
- A timeline strip of the next 6-12 h for favourites, coloured by max elevation.
- Status bar: grid/GPS fix, time source, element age, WiFi, SD free space, and RTL connected.
- Quick actions: **Arm alert**, **Auto-record**, **Go to Track**.

### Page 2 — **Passes** (planner)
- 24-48 h sortable list: sat, AOS/LOS, duration, max elevation (with a colour threshold), AOS/LOS azimuth, sunlit or eclipse, mode chip (FM/APRS/SSTV/LRPT/SSB/BPSK), and alive/heard badge.
- Filters: category (Weather / ISS / FM / Linear / Digi / CubeSat), band, min elevation, favourites only, "currently alive only".
- Tap a pass to preview a mini polar plot and arm an alert or auto-record.

### Page 3 — **Track** (live pass, antenna-holding view)
- Huge az/el digits plus a direction arrow ("↻ +25° / ↑ 10°"). Polar plot with the pass track, live dot, look-ahead arrow, and AOS/LOS markers.
- Tiles: AOS/LOS countdown, range, range-rate, **Doppler (kHz) and the tuned frequency**, sunlit flag, element age.
- Antenna/polarization hint per band (for example V-dipole N-S horizontal for 137 MHz). Use the IMU tilt if available.

### Page 4 — **Receive** (SDR + decoder)
- Waterfall/spectrum with **Doppler-following transmitter markers**. Tap a marker to select the transmitter. Auto Doppler on or off, with a per-mode default (off for LRPT).
- Decoder panel per mode:
  - NFM audio with S-meter
  - APRS packet list
  - SSTV image painting live
  - Telemetry frame hex/count
  - LRPT constellation, SNR, lock, frames, and a progressive preview
  - GOES dish-aim meter
- Record controls: IQ / audio / soft symbols, plus gain with an overload warning.

### Page 5 — **Map**
- World map with ground tracks, footprints, terminator, observer, and the ISS highlighted. APRS pins from decoded packets. Toggle between all favourites and the selected satellite.
- A second tab could hold an OSCARLOCATOR-style "who's above the horizon right now" sky view of all satellites.

### Page 6 — **Captures & Data**
- **Captures tab:** pass log, image gallery (SSTV/LRPT), and recordings with size. Post-pass decode queue for LRPT soft symbols. Export.
- **Data tab:** element sources and per-group age, "Update now" (respecting CelesTrak limits), transmitter DB version, AMSAT-status fetch, observer location/grid/GPS, time sync, alert defaults, and the min-elevation threshold.

**Curated default favourites (Dec 2026):**
- Meteor-M N2-3 and N2-4 (137.9 LRPT)
- ISS (437.800 FM / 437.825 APRS / 437.550 SSTV)
- SO-50, AO-123, AO-91, SO-131 (FM)
- RS-44, AO-7, FO-29 (SSB listen)
- AO-73 (BPSK telemetry)
- NO-44, SONATE-2 (APRS 145.825)

Mark NOAA-15/18/19 and AO-27 as decommissioned or inactive rather than silently dropping them, because users search for them.

**Priority for implementation:**
1. OMM parsing with an SGP4 pass engine plus pages 1-3.
2. Page 4 with NFM, Doppler NCO, APRS and SSTV.
3. Captures and Data page.
4. LRPT live demod plus post-pass decode.
5. Map.
6. Stretch: STD-C, GOES aim meter, LoRa.

---

## 8. Open questions / caveats

- ISS frequencies are in flux (Zvezda radio "being troubleshot"). Re-verify against ARISS before each release.
- AO-91 and PO-101 status conflicts across AMSAT pages. Orbcomm fleet activity is unverified.
- Meteor channel and APID assignments change every few weeks (for example the 5 Dec 2026 channel swap). Decoders must not assume fixed channels.
- The Reddit/X evidence ([G]) came through a secondary search agent. The URLs are as reported and weren't opened here because reddit.com blocks this fetcher.
- Tab5 sensor suite (magnetometer for a compass arrow) is not confirmed. Check hardware before promising heading-up mode.

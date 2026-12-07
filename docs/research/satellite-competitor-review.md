# Satellite Tracking / Satellite-SDR Competitor Review

For: OrcSDR "Satellite" dashboard (6 pages) on M5Stack Tab5 (ESP32-P4, 5" 1280x720 touch, standalone) + RTL-SDR.
Compiled: 2026-12-07. Method: web search + page fetches, GitHub issue/README checks, plus a secondary AI-assisted sweep of Reddit / app-store / X comments (Grok CLI). GitHub issue titles and repo READMEs cited below were checked directly. Reddit thread links came from the secondary sweep and could not all be opened (Reddit blocks scripted access), so treat those quotes as indicative rather than verified.

---

## 1. Context that changes the feature list

- **NOAA APT is gone.** NOAA-18 was decommissioned 6 Jun 2025, NOAA-19 on 13 Aug 2025, and NOAA-15 on 19 Aug 2025. No live 137 MHz APT remains from NOAA. Every "NOAA APT" feature in competing tools is now legacy. ([NOAA OSPO](https://ospo.noaa.gov/operations/poes/status.html), [NESDIS](https://www.nesdis.noaa.gov/news/legacy-orbit-noaa-decommissions-the-poes-satellite-constellation), [Hackaday](https://hackaday.com/2025/06/12/end-of-an-era-noaas-polar-sats-wind-down-operations))
- **Meteor-M LRPT is the main 137 MHz imagery target left.** Meteor-M2-3 is listed as operational. M2-4 is operational, but its LRPT has changed frequency (137.9 / 137.1 MHz) and gone quiet with little notice. Meteor-M N2-5 is planned for 2027 or later. ([WMO OSCAR M2-3](https://space.oscar.wmo.int/satellites/view/meteor_m_n2_3), [SatNOGS DB M2-4](https://db.satnogs.org/satellite/59051), [USRadioGuy](https://usradioguy.com/?p=5849), [WMO OSCAR N2-5](https://space.oscar.wmo.int/satellites/view/meteor_m_n2_5))
- **ISS amateur payloads are intermittent.** APRS on 145.825 MHz was enabled "for testing" through 2 Mar 2026. The last ISS SSTV series found ran 10–14 Apr 2026. A tracker must show whether a transmitter is live, not only where the satellite is. ([AMSAT live digipeaters](https://www.amsat.org/live-digipeater-satellites/), [ARISS status](https://www.ariss.org/current-status-of-iss-stations.HTML), [Libre Space SSTV event](https://community.libre.space/t/iss-sstv-event-from-2026-04-10-to-2026-04-14/14542))
- **What an RTL-SDR can still hear well:** Meteor LRPT (137 MHz), amateur FM/linear transponders and APRS digipeaters (145/435 MHz), cubesat AFSK/GMSK/FSK telemetry beacons (435–438 MHz), ISS voice, SSTV and APRS when active, and radiosondes. L-band HRPT needs a dish and LNA, and is a "record now, decode later" stretch goal.

---

## 2. Feature comparison matrix

Legend: **Y** = yes, **P** = partial / needs an add-on or second program, **–** = no, **?** = not confirmed.
"Doppler" means automatic retuning, either of the tool's own SDR or of a radio over CAT.

| Product | Platform | Pass pred | Polar / sky | Ground map | Doppler auto-tune | Decode (APT / LRPT / APRS / SSTV / telemetry) | TLE auto-update | Offline | Rotator | Pass alerts | Logging | Recording | Standalone HW |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Gpredict | Linux/Win/Mac | Y | Y | Y | Y (Hamlib CAT, or rigctl to SDR) | – | Y | Y | Y (rotctld) | – | – | – | – |
| Orbitron | Win (2005) | Y | Y | Y | P (DDE drivers) | – | P (stale bundles) | Y | P (WiSPDDE) | P | – | – | – |
| SatPC32 | Win | Y | Y | Y | Y (best-in-class CAT) | – | P (manual per Kepler) | Y | Y | P (voice) | – | – | – |
| MacDoppler | macOS | Y | Y | Y | Y (CAT) | – | Y | Y | Y | P | P | – | – |
| Nova | Win | Y | Y | Y | Y (CAT) | – | Y | Y | Y | ? | – | – | – |
| SkyRoof (VE3NEA) | Win | Y | Y | Y | Y (own SDR + CAT) | P (FT4) | Y | Y | Y | ? | Y (QSO) | Y (audio) | – |
| SatDump | Win/Linux/Mac/Android | Y (scheduler) | Y | P (image projection) | Y (own SDR) | APT Y / LRPT Y / – / – / P (+HRPT, AHRPT, GOES etc.) | Y | Y | Y | – | P | Y (baseband) | – |
| SDR++ | Win/Linux/Mac/Android | – | – | – | P (via Gpredict rigctl) | – / P (Meteor demod to soft symbols) / – / – / – | – | Y | – | – | – | Y | – |
| SDRangel | Win/Linux/Mac/Android | Y | Y (pass chart) | Y (2D/3D Map) | Y (per channel) | APT Y / ? / APRS Y / – / P | Y | Y | Y | P (AOS actions) | P | Y | – |
| WXtoImg (legacy) | Win/Linux/Mac | Y | – | Y (overlays) | – | APT only | broken updater | Y | – | P | – | Y | – |
| noaa-apt | Win/Linux/Mac/RPi | – | – | P | – | APT from WAV only | – | Y | – | – | – | – | – |
| MeteorDemod / LRPTofflineDecoder | Win/Linux | – | – | Y (overlays) | – | LRPT from IQ / soft symbols, offline | – | Y | – | – | – | – | – |
| GQRX + Gpredict | Linux/Mac | via Gpredict | via Gpredict | via Gpredict | Y (rigctl) | – | via Gpredict | Y | via Gpredict | – | – | Y | – |
| Look4Sat | Android (FOSS) | Y (10 days) | Y (radar) | Y | – (shows frequencies) | – | Y | Y | P (TCP/BT to external controller) | – | – | – | – |
| ISS Detector | Android/iOS | Y | Y (radar) | Y | – | – | Y | P | – | Y | – | – | – |
| Heavens-Above | Android (+web) | Y | Y | ? | – | – | Y | P | – | Y (reported broken) | – | – | – |
| GoSatWatch | iOS | Y | Y | Y | – | – | P (stale) | P | – | Y | – | – | – |
| Satellite Tracker by Star Walk | iOS/Android | Y | Y (AR) | Y | – | – | Y | P | – | Y | – | – | – |
| HamSat | iOS + Watch | Y (7 days) | Y | Y | display only | – | Y | Y | – | P (Calendar) | – | – | – |
| N2YO | Web/API | Y | – | Y | – | – | Y | – | – | Y (ISS email/SMS) | – | – | – |
| SatNOGS | Network (RPi stations) | Y | – | P | Y | – / P / P / – / Y (many cubesats) | Y | – | Y | – | Y | Y (audio, waterfall) | P (station) |
| TinyGS | Network (ESP32 LoRa) | Y | – | Y (2D/3D) | Y (predicted Doppler) | LoRa/FSK telemetry only | Y | – | – | – | Y (packet feed) | – | Y |
| CardSat | M5Stack Cardputer ADV | Y | Y | Y (coastline) | Y (CAT, "One True Rule") | – | Y | Y | P (host-tested) | Y (AOS alarm) | ? | – | Y |
| HB9IIU tracker (CYD) | ESP32 + 480x320 TFT | Y | Y | ? | – | – | Y | Y | P | ? | – | – | Y |
| ok5tvr / weswiley tracker | ESP32 + 320x240 TFT | Y (24 h) | Y (radar) | – | display only | – | Y (cached) | Y | – | – | – | – | Y |
| PortaPack Mayhem | HackRF + PortaPack | – | – | – | – | APT audio / LRPT (ext app) / APRS / SSTV / radiosonde | – | Y | – | – | P | Y | Y |
| Malahit DSP2 | Handheld SDR | – | – | – | – | – (CW/RTTY/FT8 only) | – | Y | – | – | – | P | Y |
| Icom IC-9700 | Base transceiver | – | – | – | P (99 sat memories, needs PC for auto) | – | – | – | – | – | – | – | Y |
| Icom IC-705 / Kenwood TH-D75 | Portable radios | – | – | – | – (not full-duplex sat) | APRS (D75) | – | – | – | – | – | – | Y |

**The gap:** no product in this table puts pass prediction, sky plot, live SDR with automatic Doppler, on-device decoding, alerts and a pass log on one standalone touchscreen. SatDump and SDRangel come closest but need a PC (or a phone with crash reports). The ESP32 trackers predict passes but have no receiver. PortaPack has a receiver but no tracking.

---

## 3. Desktop trackers

### Gpredict (free, GPL)
- **Features:** Satellites are grouped into "modules", each laid out as an NxM grid of list, map, polar and single-satellite views. A module can run full-screen. Rig and rotator control go through Hamlib. ([user manual](https://answers.launchpad.net/gpredict/bzr/2.0/+download/gpredict-user-manual-2.0.pdf), [oz9aec layout post](https://www.oz9aec.net/?p=324))
- **UI strengths:** Map, polar and list views of a whole group on one screen. It is the template Look4Sat copies.
- **Weaknesses:**
  - Views inside a module are not linked. The developer says linking them would require a "significant rewrite". ([oz9aec](https://oz9aec.net/?p=372))
  - Doppler and VFO bugs on Icom radios: the IC-910H doppler issue is open, and Main/Sub VFOs swap on the IC-9700. ([issues mirror](https://issues.ecosyste.ms/hosts/GitHub/repositories/csete%2Fgpredict/issues), [Libre Space](https://community.libre.space/t/best-way-to-help-trouble-shoot-gpredict/4889))
  - With tracking on, it overrides manual tuning. ([Hamlib #404](https://github.com/Hamlib/Hamlib/issues/404))
  - "Hamlib support sends them back to Gpredict", so users get bounced between projects.
  - Radio control on RS-44 inverts the wrong way. ([thread](https://community.libre.space/t/gpredict-rs-44-and-radio-control/6111))
  - Wrong NOAA-15 frequency in the bundled data, and "it does not stop the recording when LOS" when paired with an SDR (Reddit r/RTLSDR, via secondary sweep).
- **OrcSDR can do better:** linked views, receiver built in (no Hamlib chain), and recording that stops itself at LOS.

### Orbitron (free "cardware", Windows)
- Last release v3.71, dated 2005-09-08. The developer site now lists only "post development donations". ([stoff.pl](https://stoff.pl/), [DXZone](https://www.dxzone.com/dx9394/orbitron.html))
- **Strengths:** a dense radar plus map view that many people like. "I kinda liked Orbitron" (r/amateurradio).
- **Weaknesses:**
  - The bundled TLEs are badly out of date.
  - Its legacy TLE format is threatened by the move to 6-digit catalog numbers (r/amateursatellites).
  - Rotor control needs the WiSPDDE companion running in the right order. ([AMSAT-BB](https://mail.amsat.org/archives/pipermail/amsat-bb/2008-October/014276.html))
- **Lesson:** maintenance and data freshness are features in their own right.

### SatPC32 (US$45 AMSAT members / $50 others; proceeds go to AMSAT)
- **Features:** an all-in-one Windows tool for CAT Doppler and rotor control, the reference setup for the IC-9700. It applies Doppler correction once per second by default. ([AMSAT store](https://www.amsat.org/product/satpc32-by-electronic-download/), [W4ATC setup guide](https://w4atc.ncsu.edu/wp-content/uploads/2025/01/SatPC32_Setup_W4ATC_V3.pdf))
- **Strengths:** many hams' preferred tool for Doppler. One AMSAT-BB user tried "them all" and settled on SatPC32.
- **Complaints (r/amateurradio, via secondary sweep):** "Each Kepler needs to be update manually", "Interface is glitchy", "Documentation is poor". It looks like Windows 98.

### MacDoppler (US$80–100, Dog Park Software)
- **Features:** everything from assisted Doppler and antenna pointing up to a fully automated satellite gateway. ([AMSAT store](https://www.amsat.org/software/), [Dog Park](https://dogparksoftware.com/MacDoppler.html))
- **Strengths:** "Without doubt the best Mac Sat programme" ([eHam reviews](https://www.eham.net/reviews/view-product/3030)).
- **Weaknesses:** it stops after 15 minutes until registered. Early IC-9700 users had to tell it the radio was "a 9100".

### Nova for Windows (~US$59.95, Northern Lights Software; price may be outdated)
- **Features:** a classic paid tracker with CAT and rotor control. ([demo licence text](https://ftp.unpad.ac.id/orari/orari-diklat/teknik/dx/software/nova/data/demo.txt))
- **Weaknesses:** old-fashioned UI and little recent community activity.

### SkyRoof (free, open source, Windows; VE3NEA)
The newest serious competitor and the closest in spirit to OrcSDR on a PC. ([site](https://ve3nea.github.io/SkyRoof), [RTL-SDR.com](https://www.rtl-sdr.com/skyroof-new-ham-satellite-tracking-and-sdr-receiver-software/), [Hackaday](https://hackaday.com/2025/06/10/skyroof-a-new-satellite-tracker-for-hams))
- **Features:**
  - The waterfall is the central display. It spans more than 3 MHz, enough to show the whole 435–438 MHz segment.
  - **Satellite traces are labelled by name, and transponder boundaries move with the Doppler shift.**
  - Click-to-tune, a built-in SSB/CW/FM receiver with Doppler tracking, CAT control, Hamlib rotators, sky and earth views, FT4, QSO logging and audio recording.
  - Supports RTL-SDR, Airspy and SDRplay.
- **Weaknesses:** Windows only. Some users report its CAT link to the SDR++ rigctl server will not connect. ([group](https://groups.google.com/g/skyroof/c/PqFNzepB9eY))
- **Lesson:** the labelled Doppler-aware waterfall is the strongest UI idea in this category. Copy it.

### GS-232 / Hamlib / rotator integrations
The de facto rotator protocols are Yaesu GS-232, EasyComm II and Hamlib `rotctld` (TCP 4533), with `rigctld` (TCP 4532) for radios.
- ESP32 rotator projects already speak them:
  - Orbitrakr: ESP32, rotctld-compatible, SGP4 on board. ([repo](https://github.com/mdkendall/Orbitrakr))
  - adammelancon/satelliterotator: an ESP32-S3 GS-232 emulator for Gpredict. ([repo](https://github.com/adammelancon/satelliterotator))
  - F4HTB/esp32Rotor: an ESP32 rotor driven by Look4Sat over Bluetooth. ([repo](https://github.com/F4HTB/esp32Rotor))
  - KrakenRF Discovery Drive: a commercial rotator. ([compatible software](https://www.crowdsupply.com/krakenrf/discovery-drive/updates/compatible-software))
- **Pain points:** the SatNOGS rotator stops past 180° azimuth, and serial ports go missing in Docker installs. ([Libre Space](https://community.libre.space/t/observation-stopped-after-exceeding-180-azimuth/9565), [Libre Space](https://community.libre.space/t/rotor-no-communication-after-fresh-install/13094))
- **OrcSDR:** offer rotctld / GS-232 / EasyComm output as an option. Never require it.

---

## 4. SDR suites with satellite features

### SatDump (free, GPL; desktop and Android via F-Droid)
- **Features:**
  - Pipelines for NOAA APT/HRPT, Meteor LRPT/HRPT, MetOp, FengYun, GOES, Elektro and more.
  - Live recorder with demodulator and decoder statistics.
  - Tracking, a scheduler and rotator control for unattended stations.
  - A viewer for RGB composites and OpenStreetMap projection.
  - After the "ReWork" release, the UI was cleaned up, the FFT improved, and the Android app made "less buggy". ([GitHub](https://github.com/SatDump/SatDump), [RTL-SDR.com rework](https://rtl-sdr.com/tag/eletro-l), [F-Droid](https://f-droid.org/packages/org.satdump.SatDump))
- **Strengths:** the de facto decoder. "set and forget, love it" (X). It can live-decode MetOp AHRPT, even on a phone.
- **Weaknesses:**
  - The maintainers concede the UI "can be quite confusing to many people". ([basic usage](https://www.satdump.org/posts/basic-usage/))
  - Android crashes: #1204 "SatDump Crashes on Android Nightly Build", #871 "Satdump 1.2.1 Android app crash" (both closed). ([#1204](https://github.com/SatDump/SatDump/issues/1204), [#871](https://github.com/SatDump/SatDump/issues/871))
  - OpenCL is not guaranteed on phones.
  - Release 1.1.3 forgot RTL-SDR Blog V4 support.
  - Users report it "loses communication with the SDR but doesn't seem to notice" (r/amateursatellites).
- **UI to copy:** the live pipeline panel (constellation diagram, SNR meter, Viterbi BER, deframer lock, progressive image).
- **Avoid:** exposing every pipeline parameter up front.

### SDR++ (free, GPL; Android pre-release exists)
- **Features:** a fast, low-CPU general SDR. Its Meteor demodulator module writes soft symbols that SatDump then decodes. It has no tracker of its own. Doppler correction comes from Gpredict through the rigctl server module. ([RTL-SDR.com Android](https://www.rtl-sdr.com/?p=55131))
- **Complaints:**
  - "you need to use multiple programs with it".
  - Stepped Doppler corrections "introduce artifacts into the image" (r/RTLSDR).
  - Even the old SDR# + DDE Doppler setups caused lost lines on Meteor. ([RTL-SDR.com](https://www.rtl-sdr.com/rtl-sdr-tutorial-decoding-meteor-m2-weather-satellite-images-in-real-time-with-an-rtl-sdr/))
- **Lesson:** use smooth, sub-step Doppler correction (an NCO in DSP), not coarse retuning of the tuner. For PSK signals, let the Costas/PLL loop absorb the residual offset.

### SDRangel (free, GPL; desktop and Android)
- **Satellite Tracker feature:**
  - Rotator control and per-channel Doppler on the input frequency offset.
  - AOS/LOS actions: load presets, start or stop acquisition, set the centre frequency.
  - Az/El pass charts, and positions and ground tracks on the 2D/3D Map feature.
- **APT demodulator:** resets on AOS, rotates the image to match pass direction, runs several instances at once, and projects images onto the 3D map. ([Feature plugins wiki](https://github.com/f4exb/sdrangel/wiki/Feature-plugins), [APT readme](https://github.com/f4exb/sdrangel/blob/master/plugins/channelrx/demodapt/readme.md))
- **Weaknesses:**
  - Its own readme says it "is intended for the power user". ([GitHub](https://github.com/f4exb/sdrangel/wiki))
  - Open issue #1682: "10kHz doppler errors when simultaneous pass". ([#1682](https://github.com/f4exb/sdrangel/issues/1682))
  - Freeze and segfault reports on Mac and Linux.
- **UI to copy:** AOS-triggered automation, so the receiver arms itself at AOS.

### WXtoImg (legacy freeware)
- The classic APT decoder, with map overlays and scheduling.
- **Complaints:** "WXtoIMG is abandonware" and its "built-in updater... stopped working" (r/RTLSDR).
- Its targets (NOAA 15/18/19) are now decommissioned. ([RTL-SDR.com APT tag](https://www.rtl-sdr.com/tag/apt/))
- **Lesson:** its auto-scheduling and map-overlay workflow is what people miss, more than the decoder itself.

### noaa-apt (free, GPL)
- A clean offline APT decoder that runs from WAV files, including on RPi and Android/Termux.
- Issue #62, "Realtime processing like wxtoimg", is still open. ([#62](https://github.com/martinber/noaa-apt/issues/62))
- Users report map alignment "wasn't great".

### MeteorDemod / meteor_demod / LRPTofflineDecoder / medet
- **MeteorDemod** takes IQ WAV plus a TLE and produces map-overlaid images. ([MeteorDemod fork](https://github.com/MihajloPi/MeteorDemod))
- **meteor_demod** outputs soft QPSK symbols for **LRPTofflineDecoder** or **medet**. ([meteor_demod](https://github.com/dbdexter-dev/meteor_demod))
- These are batch, multi-step, offline tools with no live view.
- **Lesson:** the demodulate, decode and project chain is well understood. The value is in hiding it behind one button.

### GQRX + Gpredict Doppler scripts
- Gpredict drives GQRX over the rigctl TCP port. Scripts such as dopplerscript feed Gpredict Doppler into GNU Radio. ([dopplerscript](https://github.com/ziki/dopplerscript), [RTL-SDR.com](https://www.rtl-sdr.com/?p=16692))
- It works but is fragile: two programs, port configuration, and no record start/stop tied to the pass.

---

## 5. Mobile apps

### Look4Sat (Android, free, GPL-3.0, ad-free)
- **Features:**
  - Offline SGP4 predictions up to 10 days ahead for over 9,000 satellites from Celestrak and SatNOGS.
  - Active-pass progress, a **polar "radar" view** with sensor-based pointing, map with footprint and ground track, transceiver info, and custom TLE import. ([GitHub](https://github.com/rt-bishop/Look4Sat), [F-Droid](https://f-droid.org/en/packages/com.rtbishop.look4sat/))
  - Rotator output over network or Bluetooth to external controllers. ([AntRunner](https://github.com/wuxx/Look4Sat-AntRunner-Controller), [esp32Rotor](https://github.com/F4HTB/esp32Rotor))
- **Ports:** an independent touchscreen Raspberry Pi port exists. ([Look4Sat-rPi](https://github.com/kampji/Look4Sat-rPi))
- **Strengths:** "free and open source with no ads". It is the UX benchmark for a clean polar view.
- **Weaknesses:**
  - "none of these apps send push notifications" (r/amateursatellites).
  - "way too complicated" for casual satellite spotters.
  - Issue #39: "Custom TLE Import deletes TLEs downloaded online" (closed). ([#39](https://github.com/rt-bishop/Look4Sat/issues/39))
  - Missing satellites in older versions.
  - Hamlib is not supported on Android.

### ISS Detector (Android/iOS, free with ads; Pro and add-on packs)
- **Features:** visible-pass alerts and a radar view. Ham satellites are a paid add-on.
- **Complaints:**
  - Ads. ([Justuseapp](https://justuseapp.com/en/app/1198597805/iss-detector/reviews))
  - You "pay if you want to track anything other than the ISS".
  - No refresh button and no "last updated" indicator for satellite data.
  - Wrong location; alerts not firing.

### Heavens-Above (Android app, free with ads; Pro paid)
- **Features:** on-device predictions and a live sky chart.
- **Strengths:** reviewers praise the red-light mode and accuracy. ([Sky at Night](https://www.skyatnightmagazine.com/top-astronomy-kit/best-astronomy-stargazing-apps))
- **Complaints:** notifications broken, "can't connect to server" (r/heavensabove), and ads.

### GoSatWatch (iOS, ~US$9.99–14.99)
- **Features:** real-time tracking, pass alerts, and Starlink/Dragon support.
- **Complaints:** last updated 2021 (v5.3), crashes, "if I can't search them?", and data not updating. ([App Store](https://apps.apple.com/app/id300546718), [AppAdvice](https://appadvice.com/appnn/2009/10/review-gosatwatch))
- **Lesson:** stale data quietly kills trust.

### Satellite Tracker by Star Walk (iOS/Android, freemium subscription)
- **Features:** an AR sky view and alerts.
- **Pricing:** about US$0.99–1.99 per month, or a lifetime option around $9.99. Rated 4.6 from about 67k ratings. ([AppFollow](https://apps.appfollow.io/ios/satellite-tracker-by-star-walk/1248172706?country=us))
- **Complaints:**
  - A review titled "Only 15 Sats & Unsubscribing Near Impossible".
  - AR compass needs recalibration every few minutes.
  - Aggressive monetisation.

### Ham-specific phone apps
- **HamSat** (iOS + Apple Watch; free, Pro is a one-time IAP; no data collected):
  - Fully offline on-device SGP4, 7-day passes and a sky dome.
  - Doppler RX/TX frequencies updated every second.
  - A **Watch aiming mode with haptic feedback**, a mutual-visibility sked planner, and rover photo stamps. ([App Store](https://apps.apple.com/jp/app/hamsat/id6762450814))
- **PhosphorBeam** (iOS, paid; SGP4 with live Doppler).
- **Ham Satting** (multi-platform; listed by AMSAT with QSO logging and SSTV decoding). ([AMSAT](https://www.amsat.org/?p=63467))
- **What all of these lack:** none of them has a receiver. They display Doppler-corrected frequencies but do not tune anything.

### N2YO (web, free; API free with request limits)
- **Features:** Google-Maps ground tracks and footprints, up to 5 satellites per map, ISS email/SMS alerts, and a REST API with a dedicated "radio passes" endpoint. ([API](https://www.n2yo.com/api), [Wikipedia list](https://en.wikipedia.org/wiki/List_of_satellite_pass_predictors))
- **Weakness:** online only.

---

## 6. Networks

### SatNOGS (Libre Space; free, open source)
- **Web UI:**
  - Every observation gets a waterfall, audio, and decoded frames shown as hex.
  - Vetting statuses for each observation.
  - DB of transmitters with alive/dead status.
  - Grafana telemetry dashboards; local monitoring through satnogs-monitor. ([Operation wiki](https://wiki.satnogs.org/Operation), [SatNOGS Monitor](https://wiki.satnogs.org/SatNOGS_Monitor), [DB](https://db.satnogs.org))
- **Strengths:** the best transmitter database anywhere. The waterfall-per-pass is a superb diagnostic.
- **Weaknesses:**
  - Observations fail until the Pi is rebooted.
  - Rotator breaks past 180°.
  - Docker serial issues and IP bans. ([Libre Space](https://community.libre.space/t/satnogs-client-lots-of-failed-observations/10892))
  - It is a scheduling network, not a hand-held experience.
- **OrcSDR:** use the SatNOGS DB as the transmitter source. Copy the "waterfall thumbnail per pass" for the log page.

### TinyGS (ESP32 LoRa ground stations; free plus a ~US$20–30 board)
Most relevant precedent: ESP32 hardware feeding a polished dashboard.
- **Features:**
  - A live feed of "every packet received, from every station".
  - Station pages with every frame, including CRC errors and noise.
  - A world map with animated satellite positions and a 3D map widget.
  - **Satellite elevation and predicted Doppler attached to every packet.**
  - A local station web UI with console and logs, and "compete with friends" style rankings.
  - ([tinygs.com](https://www.tinygs.com/), [releases](https://github.com/G4lile0/tinyGS/releases), [Elektor](https://www.elektormagazine.com/articles/satellite-tracking-using-lora-tinygs-network))
- **Weaknesses:**
  - Configuration lives in a web UI on a phone, not on the device.
  - Users had to "log in almost every day" for a wall display. ([newsletter](https://tinygs.com/newsletters/2025-03-09-weekly-newsletter))
  - Map stuck in the corner, stations online but showing no packets.
  - Issue #113 asks for M5Stack LoRa support (still open). ([#113](https://github.com/tinygs/tinyGS/issues/113))
  - Stale Doppler offset kept when switching satellites (GitHub, via secondary sweep).
- **UI to copy:** the packet feed card (satellite, time, RSSI/SNR, elevation, Doppler, decoded fields), and the gamified counters.

---

## 7. Embedded, handheld and portable gear

### ESP32 / M5Stack trackers on GitHub (no receiver; predict and point only)

| Project | HW | Notable features |
|---|---|---|
| [CardSat](https://github.com/prstoetzer/CardSat) | M5Stack Cardputer ADV (ESP32-S3) | **The closest embedded rival.** Offline-first SGP4, AMSAT/CelesTrak GP data, polar and pass-detail plots, CAT Doppler for Icom/Yaesu/Kenwood ("One True Rule"), dual-rig support, AOS alarm, mutual-window search, GPS, new-launch discovery against SatNOGS. Rotator backends are only host-tested. Keyboard UI, tiny screen. |
| [cardputer-iss-tracker](https://github.com/adammelancon/cardputer-iss-tracker) | Cardputer ADV | Home / Live / Radar / Pass screens, NORAD-ID entry, GPS module ([Hackaday.io](https://hackaday.io/project/204628-isssatellite-tracker-for-the-cardputer-adv)) |
| [HB9IIU ESP32-ISS-Tracker](https://github.com/HB9IIU/ESP32-ISS-Tracker) | "Cheap Yellow Display", 480x320 touch | On-device SGP4, AOS/TCA/LOS, polar plot, **browser web-flasher**. Superseded by an ESP32-S3 Waveshare version. |
| [ok5tvr/satelite_tracker](https://github.com/ok5tvr/satelite_tracker) and [weswiley CYD port](https://github.com/weswiley/ESP32-2432S028-Satellite-Tracker) | ESP32 + 320x240 | Radar display, RX/TX with Doppler shift, TLE cache in SPIFFS (24 h max age), GPS-only offline mode, web config, AP fallback |
| [OrbitScout](https://github.com/mathasilv/OrbitScout) | ESP32 + TFT + GPS + IMU | Upcoming passes, buzzer AOS alert, IMU antenna aiming. The author calls it "experimental". ([forum](https://community.libre.space/t/orbitscout-esp32-based-standalone-satellite-tracking/12920)) |
| [HA2ZB portable linear controller](https://github.com/HA2ZB/Portable_controller_for_linear_sats) | LilyGO T-Beam | One-knob uplink/downlink tuning **drawn on a transponder-scale graphic**, built for beginners on inverting linear transponders |
| [Orbitrakr](https://mdkendall.github.io/Orbitrakr) | ESP32 stepper rotator | SGP4, rotctld, web UI, MQTT |
| [ISS-Tracker (ccxx72)](https://github.com/ccxx72/ISS-Tracker), [Sattrack](https://github.com/Hopperpop/Sattrack), PaperSat (M5Paper S3), [HeavenlyPointer](https://github.com/r3dfish/HeavenlyPointer) | M5Stack / ESP32 | ISS-only or pointer gadgets. Several use online APIs instead of on-device SGP4. |
| SATLIVETRACK | ESP32-S3 + 7" RGB touch | SGP4 (SparkFun library), rise/max/set ([Hackster](https://www.hackster.io/aerodynamics/satlivetrack-c28d14)) |

Common SGP4 library: [Hopperpop/Sgp4-Library](https://github.com/Hopperpop/Sgp4-Library). Gaps shared by all of them: no receiver, no decode, small screens, and settings that need the web UI.

### Flipper Zero
No maintained satellite tracker or satellite receive app was found in searches of GitHub or the app catalogue. The CC1101 radio cannot tune 137/145 MHz or demodulate LoRa. Not a competitor.

### HackRF PortaPack (Mayhem firmware)
- **Satellite-adjacent receive apps:** "NOAA" (APT audio), "Meteor LRPT" (external app), APRS RX, SSTV RX, Radiosonde, Horus, EPIRB, ADS-B. ([Receivers wiki](https://github-wiki-see.page/m/portapack-mayhem/mayhem-firmware/wiki/Receivers), [NOAA wiki](https://github.com/portapack-mayhem/mayhem-firmware/wiki/NOAA))
- **No satellite tracker and no Doppler.**
- **Complaints:**
  - Resistive touchscreen problems and unreliable battery gauges on H4M clones (r/hackrf).
  - External apps only work if their version matches the firmware. ([update wiki](https://github.com/eried/portapack-mayhem/wiki/Update-firmware))
- **Lesson:** it proves people want a pocket "app launcher" SDR. Its satellite apps are stand-alone decoders with no idea when the satellite is overhead.

### Malahit / Malachite DSP2
- **Features:** a self-contained HF/VHF/UHF handheld SDR (10 kHz–380 MHz, 404 MHz–2 GHz) with on-device CW/RTTY/FT8 decoding. ([ZL3DW](https://www.qsl.net/z/zl3dw/DSP2.html), [VE3LNY](https://www.qsl.net/ve3lny/malahit_dsp2.html))
- **No satellite tracking or image decoding on the device.**
- **Complaints:** clone quality and firmware bricking (r/MalahitSDR).

### Icom IC-9700 / IC-705, Kenwood TH-D75 (premium radios)
- **IC-9700:**
  - 99 satellite memories holding uplink/downlink pairs, with normal or reverse tracking. ([manual p.55](https://www.manualslib.com/manual/1555693/Icom-Ic-9700.html?page=55), [Icom](https://icomamerica.com/lineup/products/IC-9700/))
  - No automatic Doppler without a PC. Operators run SatPC32 or a CSN SAT box. "nobody... uses the built in satellite feature" (r/amateurradio).
- **IC-705:** has no satellite mode because it is not full-duplex. ([AMSAT-BB](https://mailman.amsat.org/hyperkitty/list/amsat-bb@amsat.org/thread/Y6K6AOCR5CGM6QV6IOMKPEJU3SKCS5G4/))
- **TH-D75:**
  - Dual receive and excellent APRS, but "not full duplex for satellites". Cross-band split memories are awkward. ([Kenwood](https://www.kenwood.com/usa/com/amateur/th-d75a/))
  - Users praise "best APRS experience" and complain of poor battery life (r/amateurradio).
- **Lesson:** even US$750–2,000 radios leave Doppler to an external computer. A US$100-class standalone device that does Doppler on its own receiver, and drives CAT for these radios, fills a real gap. CardSat is attacking that gap from the keyboard side.

---

## 8. UI patterns worth copying

1. **Look4Sat radar.** Concentric elevation rings (0/30/60/90°), the pass arc with AOS/LOS ticks, a live dot, and an optional sensor/compass overlay ("point the phone at the sky"). It is clean and readable at arm's length.
2. **Gpredict multi-view module.** List, polar and map on one screen. On a 1280x720 display a 3-pane layout works: pass list on the left, polar in the centre, ground-track strip on the right. **Fix Gpredict's flaw by linking the views:** selecting a satellite anywhere updates every pane.
3. **SkyRoof labelled Doppler waterfall.** Satellite names drawn on their traces. Transponder passbands drawn as boxes that slide with Doppler. Tap a trace to tune.
4. **SatDump live pipeline panel.** Constellation scatter, SNR bar, Viterbi/RS lock indicators, frame counter, and an image that fills in line by line. Show 3–4 traffic-light indicators, with details one tap away.
5. **TinyGS packet feed.** Reverse-chronological cards: satellite, UTC, RSSI/SNR, elevation and Doppler at reception, CRC status, decoded fields. Add a per-pass tally ("23 frames, 2 CRC errors").
6. **SDRangel AOS automation.** AOS sets frequency/mode/bandwidth, resets the decoder and starts recording. LOS stops and files everything. The image is rotated to match pass direction.
7. **SatNOGS waterfall-per-pass.** A thumbnail in the log is the fastest way to see whether a pass was any good.
8. **HamSat aiming plus haptics, and OrbitScout's IMU and buzzer.** Guided pointing for a hand-held Yagi: arrow to target az/el, and a beep or vibration when on target.
9. **HA2ZB transponder-scale graphic.** Draw the linear transponder passband and show where your uplink and downlink sit inside it, so inverting transponders make sense.
10. **Heavens-Above red-light mode, and the countdown-to-AOS card** used by most mobile apps.
11. **ok5tvr TLE cache with age limit and GPS-only offline mode.** Explicit, honest data freshness.
12. **HB9IIU / TinyGS browser web-flasher.** Zero-install firmware updates.

## 9. Anti-patterns to avoid

- **Multi-program chains.** Gpredict plus SDR++ plus SatDump, with rigctl ports between them. Users hate "you need to use multiple programs" and recordings that do not stop at LOS.
- **Stale data with no warning.** Orbitron's bundled TLEs, GoSatWatch's 2021 data, ISS Detector's missing "last updated", WXtoImg's dead updater. Always show TLE age, and warn after N days.
- **Dead satellites shown as live.** Apps still list NOAA 15/18/19 for APT. Use SatNOGS DB transmitter status and grey out dead satellites.
- **Coarse Doppler steps** that cause image artifacts. Correct smoothly in DSP.
- **Exposing everything at once.** SatDump's "quite confusing" UI and SDRangel being "for the power user". Use progressive disclosure: a simple default, with an advanced panel.
- **Silent failure.** SatDump losing the SDR without noticing, SatNOGS observations failing until reboot, TinyGS stations online with no packets. Show a watchdog and a visible error banner, and recover automatically.
- **Notifications that don't fire** (Look4Sat has none; Heavens-Above and ISS Detector reported broken). An on-device alarm is far more reliable than phone push.
- **Monetisation friction.** Ads, per-pack paywalls for ham satellites, hard-to-cancel subscriptions, and MacDoppler's 15-minute time limit.
- **Unlinked views** (Gpredict).
- **Configuration only through a web portal or a PC** (TinyGS, most ESP32 trackers). Fine as a secondary option, never the only route.
- **Tiny, imprecise touch targets** (PortaPack's resistive screen). Use 48 px or larger targets and gesture-light navigation.
- **Firmware/app version coupling** (Mayhem external apps).

---

## 10. Suggested mapping to the 6-page Satellite dashboard

1. **Overview / Next passes.** Countdown card for the next workable pass, a filtered list ("hearable with RTL-SDR now"), TLE age badge, and alarm toggle.
2. **Sky.** Look4Sat-style polar radar for the selected or active pass, the AOS/TCA/LOS ring, and IMU pointing aid.
3. **Map.** Ground track, footprint, day/night terminator, and the next 2–3 orbits.
4. **Live RX.** Labelled Doppler-aware waterfall, tap-to-tune, Doppler on/off/offset, record button, and transponder box.
5. **Decode.** Mode-aware: progressive Meteor LRPT image with lock indicators, or a TinyGS-style APRS/telemetry packet feed, or SSTV image.
6. **Log / Library.** Per-pass entry with waterfall thumbnail, SNR curve, frames or image, recording file, and export to SD.

---

## 11. How OrcSDR wins

1. **Prediction-to-pixels in one box.** Pass prediction, a live receiver with automatic Doppler, and on-device decoding on a 5" touchscreen, with no PC, phone or second program. No product reviewed does all three standalone. SatDump and SDRangel need a computer, PortaPack has no tracker, and every ESP32 tracker has no receiver.
2. **One-tap "Arm this pass".** At AOS the device tunes, sets mode and bandwidth, starts Doppler, resets the decoder and starts recording. At LOS it stops, files and thumbnails everything. This answers the most common Gpredict + SDR complaint: recordings that don't stop at LOS.
3. **A labelled Doppler waterfall that works with a finger.** SkyRoof-style satellite labels and sliding transponder boxes, with tap and drag to tune. Doppler is corrected smoothly by an NCO in DSP rather than by stepping the tuner, so there are no image artifacts.
4. **Honest, live satellite data.** The SatNOGS DB transmitter list with alive/dead status. NOAA APT is hidden or marked dead. The Meteor-M2-4 frequency is updated from the DB. ISS APRS/SSTV is flagged "active?" from community status. Default filter: "what my RTL-SDR can actually hear".
5. **Offline-first with visible freshness.** On-device SGP4 and cached TLEs on SD. A TLE age badge on every screen, a warning after 7 days, and one-tap Wi-Fi refresh. Optional GPS for time and location, so it works fully in the field with no network.
6. **Alarms that actually fire.** An on-device AOS countdown, screen wake, a sound or vibration cue, and "auto-arm while I'm away". This beats the push-notification failures in Look4Sat, Heavens-Above and ISS Detector.
7. **A SatDump-grade live decode view, simplified.** A Meteor LRPT image that paints line by line, with traffic-light SNR, lock and frame indicators. The constellation plot and BER sit one tap deeper. Benchmark LRPT Viterbi and RS on the ESP32-P4 early. Fall back to "record IQ now, decode after LOS" if live decoding cannot keep up.
8. **A TinyGS-style packet feed for APRS, cubesat telemetry and ISS digipeater frames.** Each card carries elevation and Doppler at reception, CRC status and decoded fields. A per-pass tally and lifetime counters add a light gamified layer.
9. **A pass log you can learn from.** Every pass stores a SatNOGS-style waterfall thumbnail, an SNR-versus-elevation curve, the products and the recording, which shows whether the antenna or the location is the problem. Export to SD in standard formats (WAV/IQ, PNG, JSON). Optionally upload to SatNOGS.
10. **Linked, touch-native views across all 6 pages.** Selecting a satellite anywhere updates the sky, map, RX and decode pages, which fixes Gpredict's unlinked views. Use 48 px or larger touch targets, swipe between pages, and a red-light / night mode for field use.
11. **Guided hand-held pointing.** Use the Tab5 IMU (if fitted and calibrated) with the polar view for an arrow-to-target and an on-target tone, as HamSat's Watch and OrbitScout do. Add a transponder-scale graphic (HA2ZB style) for linear birds.
12. **Optional station hub, never mandatory.** Output rotctld / GS-232 / EasyComm over USB, BT or Wi-Fi, plus CAT Doppler for an external transceiver (IC-9700, IC-705, TH-D75). Ship presets for these and avoid raw Hamlib configuration. This also covers the gap that remains in $750–2,000 radios. Build in an SDR watchdog with automatic reconnect, an on-screen fault banner, and a browser web-flasher for zero-install updates.

---

## Sources (selection, also cited inline)

- NOAA POES decommissioning: https://ospo.noaa.gov/operations/poes/status.html, https://www.nesdis.noaa.gov/news/legacy-orbit-noaa-decommissions-the-poes-satellite-constellation
- Meteor status: https://space.oscar.wmo.int/satellites/view/meteor_m_n2_3, https://db.satnogs.org/satellite/59051, https://usradioguy.com/?p=5849
- ISS radio status: https://www.amsat.org/live-digipeater-satellites/, https://www.ariss.org/current-status-of-iss-stations.HTML
- Gpredict: https://github.com/csete/gpredict, https://oz9aec.net/?p=372, https://github.com/Hamlib/Hamlib/issues/404, https://community.libre.space/c/gpredict/17
- Orbitron: https://stoff.pl/
- SatPC32 / MacDoppler / Nova: https://www.amsat.org/product/satpc32-by-electronic-download/, https://www.amsat.org/software/, https://dogparksoftware.com/MacDoppler.html, https://www.eham.net/reviews/view-product/3030
- SkyRoof: https://ve3nea.github.io/SkyRoof, https://www.rtl-sdr.com/skyroof-new-ham-satellite-tracking-and-sdr-receiver-software/
- SatDump: https://github.com/SatDump/SatDump, https://docs.satdump.org/faq_troubleshooting.html, https://github.com/SatDump/SatDump/issues/1204, https://github.com/SatDump/SatDump/issues/871
- SDRangel: https://github.com/f4exb/sdrangel/wiki/Feature-plugins, https://github.com/f4exb/sdrangel/issues/1682
- noaa-apt: https://github.com/martinber/noaa-apt/issues/62
- Meteor decoders: https://github.com/dbdexter-dev/meteor_demod, https://github.com/MihajloPi/MeteorDemod
- Look4Sat: https://github.com/rt-bishop/Look4Sat, https://github.com/rt-bishop/Look4Sat/issues/39, https://github.com/kampji/Look4Sat-rPi
- Mobile apps: https://apps.apple.com/jp/app/hamsat/id6762450814, https://apps.apple.com/app/id300546718, https://apps.appfollow.io/ios/satellite-tracker-by-star-walk/1248172706?country=us, https://justuseapp.com/en/app/1198597805/iss-detector/reviews, https://www.skyatnightmagazine.com/top-astronomy-kit/best-astronomy-stargazing-apps, https://www.n2yo.com/api
- SatNOGS: https://wiki.satnogs.org/Operation, https://db.satnogs.org
- TinyGS: https://www.tinygs.com/, https://github.com/G4lile0/tinyGS/releases, https://github.com/tinygs/tinyGS/issues/113
- ESP32 trackers: https://github.com/prstoetzer/CardSat, https://github.com/HB9IIU/ESP32-ISS-Tracker, https://github.com/ok5tvr/satelite_tracker, https://github.com/mathasilv/OrbitScout, https://github.com/HA2ZB/Portable_controller_for_linear_sats, https://github.com/mdkendall/Orbitrakr, https://github.com/Hopperpop/Sgp4-Library
- PortaPack Mayhem: https://github.com/portapack-mayhem/mayhem-firmware/wiki/NOAA
- Malahit: https://www.qsl.net/z/zl3dw/DSP2.html
- Radios: https://www.manualslib.com/manual/1555693/Icom-Ic-9700.html?page=55, https://mailman.amsat.org/hyperkitty/list/amsat-bb@amsat.org/thread/Y6K6AOCR5CGM6QV6IOMKPEJU3SKCS5G4/, https://www.kenwood.com/usa/com/amateur/th-d75a/
- Reddit / X user quotes labelled "via secondary sweep" were gathered with an AI-assisted search. The thread URLs are in the working notes but could not be opened from a script, so verify them before quoting externally.

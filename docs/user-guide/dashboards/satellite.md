# Satellite (pass prediction and Doppler-tracked listening)

The Satellite dashboard predicts when amateur, ISS and weather satellites pass over you, shows where they are, and listens to their FM downlinks with the receiver retuned for Doppler shift through the pass. OrcSDR is **receive-only** here; it never transmits.

## Evidence level: read this first

- **Checked on the host:** the orbit engine (an independent near-Earth SGP4 implementation) matches the published SGP4 verification vectors to within a few metres, and pass times agree with a brute-force elevation search to within a second. The dashboard model, the filters, the arm/listen automation, the Doppler retune rules and the touch map are covered by `tests/satellite_dashboard_tests.cpp`.
- **Built, not yet run:** the Tab5 firmware builds with ESP-IDF 5.5.4 (2026-12-07). Nothing has been checked on a Tab5 yet: on-device behaviour, touch, the element download and reception of a real satellite are all still unproven.
- **About the pictures below:** they are **host renders**, not Tab5 screenshots. The same M5GFX drawing code that runs on the Tab5 painted them into a 1280×720 sprite on a computer (`apps/orcsdr-tab5/tools/render-satellite-screens.sh`). The shared header (Orc badge, status bar, Home / speaker / Settings) is drawn by the firmware and is only outlined. The orbital elements are a fixed demo set, so the passes, the spectrum and the log are plausible but are not real observations.

## Before you open it

1. Set your receiver location in Settings. Predictions need it, and the context strip shows your grid square.
2. The clock must be valid (Wi-Fi time or the RTC). Without it the pages say so instead of guessing.
3. Get orbital elements:
   - **Over Wi-Fi:** DATA > **UPDATE VIA WI-FI** downloads the amateur, weather and space-station groups from CelesTrak and saves them to `/orcsdr/satellite/` on the microSD card. To respect CelesTrak's limits the dashboard downloads at most once every 12 hours and stops after any refusal.
   - **From the card:** copy CelesTrak OMM CSV files (`amateur.csv`, `weather.csv`, `stations.csv`, or your own `custom.csv`) or a three-line TLE file (`custom.tle` / `custom.txt`) into `/orcsdr/satellite/`, then tap **LOAD FROM SD**.
   Elements older than about a week make predictions drift; the age is shown in the context strip and on DATA.
4. For listening, use an antenna for 2 m / 70 cm (145 MHz and 435 MHz). A vertical whip hears high passes; a small handheld Yagi or a turnstile does much better.

## The six pages

The row of buttons along the bottom switches pages. The context strip under the header always shows the selected satellite and downlink, the element age, the receiver state, your grid square and the clock.

### Next

![Next pass hero with countdown, pass facts, the next four passes and a 12-hour timeline (host render)](../images/satellite/satellite-1-next.png)

The next pass worth your time: name, a live countdown to AOS (or to LOS while it is up), peak elevation, duration and the rise / peak / set directions. **ARM: LISTEN AT AOS** starts listening 30 seconds before the satellite rises and stops 5 seconds after it sets. The list on the right shows the passes after it; the timeline shows the next 12 hours with each pass as a bar whose height is its peak elevation.

### Passes

![Filtered pass list with a sky-track preview of the selected pass (host render)](../images/satellite/satellite-2-passes.png)

Every predicted pass in the window, soonest first, filtered by category (weather, ISS, FM, linear, digital), by minimum peak (0°, 10°, 30°), by favourites and by window length (12 h / 24 h / 48 h). Tap a row to preview its path across the sky; **TRACK** follows it and **ARM** arms it.

### Track

![Sky view with the pass path, live azimuth and elevation, range, range rate, Doppler and altitude (host render)](../images/satellite/satellite-3-track.png)

Where to point the antenna: a north-up sky view with the pass drawn from AOS to LOS, the satellite's live position, and large azimuth / elevation readouts. The tiles show the countdown, range, range rate, the Doppler shift on the selected downlink, the frequency to tune right now and the altitude.

### Receive

![Spectrum and waterfall around the downlink with Doppler-following markers and the receiver panel (host render)](../images/satellite/satellite-4-receive.png)

The receiver around the selected downlink. Markers for each of the satellite's downlinks follow the Doppler shift across the spectrum and waterfall. **LISTEN** tunes the receiver (NFM on the speaker) and keeps it on the downlink: it retunes when the error grows past 500 Hz for wide FM channels or 50 Hz for narrow ones, at most once a second. **DOPPLER AUTO** turns the correction off if you prefer to tune by ear. Tap a downlink chip to switch to it.

Modes without a decoder in this build (LRPT images, APRS packets, BPSK telemetry, SSB on linear transponders) can be tuned and watched, but are not decoded.

### Map

![World map with the ground track, the footprint and other satellites' positions (host render)](../images/satellite/satellite-5-map.png)

A world map with day and night, the selected satellite's ground track for the next 100 minutes, its footprint (everywhere that can hear it), the other satellites with elements, and you. The map is the same offline world the FT8 MAP page uses (built into the firmware, no Wi-Fi or SD needed); the polar caps beyond the map's Mercator source show only the grid. In the host render above, a filled Natural Earth outline stands in for it. The panel gives the sub-satellite point, altitude, speed, footprint radius and whether it is in view.

### Data

![Satellite catalog with status and favourites, element sources and the session pass log (host render)](../images/satellite/satellite-6-data.png)

The curated catalog: each satellite's status as of the catalog date (active, at times, inactive or decommissioned), element age and main mode. Tap the star to make it a favourite. The right side shows where the elements came from, the update buttons, and a log of passes during this session with the strongest signal heard.

## Which satellites

The catalog lists satellites that a Tab5 with an RTL-SDR can usefully hear, checked on 2026-12-07: the ISS (437.800 MHz FM voice, 437.825 MHz APRS, 437.550 MHz SSTV events), the FM birds SO-50, AO-91, PO-101, AO-123 and SO-131, linear transponders such as RS-44, AO-7 and FO-29, digital telemetry satellites, and the Meteor-M2-3 / M2-4 weather satellites on 137.9 MHz. NOAA 15, 18 and 19 are listed as decommissioned: their APT transmitters were switched off in 2025.

Satellite status changes often. Check AMSAT's status page before planning around a particular satellite.

## Limits

- Near-Earth orbits only (periods under 225 minutes); geostationary and other deep-space objects are rejected.
- No pass recording yet, and no LRPT, APRS or telemetry decoding.
- Predictions are only as good as the elements and your location and clock.

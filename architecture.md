# OrcSDR current architecture

This describes the current `main` architecture reviewed 2026-11-04. The latest
published versioned firmware at review time is `v0.5.0-beta.1`; exact firmware
packages and dated RF evidence have their own acceptance boundaries. Historical
plans and validation reports explain how the design arrived here but are not
current architecture contracts.

The accepted Stage-1 production DSP path (developed on `claude/dsp-multirate`,
formerly draft PR #114) is part of `main` as of v0.3.0-beta.1; the Stage-2 multirate
lab is not production architecture. Historical evidence is in the dated
[DSP closeout](docs/validation/dsp-stage1-stage2-closeout-2026-09-27.md).

## Platform and dependency boundary

OrcSDR's production Tab5 firmware is a native ESP-IDF 5.5.4 application for
ESP32-P4. The onboard ESP32-C6 runs matching ESP-Hosted 3.0.6 firmware and uses
4-bit SDIO at the qualified 10 MHz clock. PlatformIO configurations are
historical and unsupported.

The portable receiver boundary is the external `esp-rtl-sdr` component,
release `v0.99` (component 0.99.0), pinned immutably at
`f24844cf579fab1b74137edc80901f1c502cc478` by
`apps/orcsdr-tab5/main/idf_component.yml` and
`apps/orcsdr-tab5/dependencies.lock`. OrcSDR uses callback delivery and owns
DSP, UI, storage, and product behavior above that driver. The old local USB
implementation is forced off, although disabled source blocks remain.

## Application ownership

`apps/orcsdr-tab5/ui/main.cpp` remains the top-level application and still owns
substantial cross-cutting behavior: startup and tasks; receiver lifecycle and
hotplug; tuning and stream ownership; generic band routing; FM, AM, WX, CB and
Browse DSP/audio policy; RDS; P25, ADS-B, LoRa and POCSAG runtime integration;
Wi-Fi pause/resume orchestration; catalog operations; serial and authenticated
device commands; SD/IQ/audio transfers; LAN console command dispatch;
documentation capture; screen transitions; and top-level touch routing.

main.cpp measurement (Git-normalized): 1,156,635 bytes (~1129.5 KiB), 23,635 lines.

The measurement uses LF-normalized repository bytes so it is stable across
Windows and Linux checkouts. The intended modular endpoint—roughly 500 lines of
application wiring, setup, loop, and task creation—has not been reached. This
documentation task does not refactor it.

## Display and dashboard ownership

`screen_controller` is the single framebuffer owner. A transition grants one
screen permission to draw while radio/decoder work continues independently.
`navigation_service` owns Home/Settings handoff mechanics; feature dashboards
render snapshots rather than owning receiver state.

ScreenController IDs: `none`, `home`, `fm`, `p25`, `adsb`, `lora`, `shortwave`, `radio`, `visualizer`, `rf_lab`, `wifi_analysis`, `pocsag`, `settings`, `am`, `documentation`, `cb`, `airband`, `ft8`, `sstv`, `acars`, `dead_air`, `maps`, `ais`, `digital_voice`, `satellite`.

Dashboard IDs: `home`, `fm`, `p25`, `adsb`, `shortwave`, `weather`, `cb`, `lora`, `airband`, `marine`, `satellite`, `utilities`, `settings`, `rf_lab`, `wifi_analysis`, `pocsag`, `am`, `ft8`, `sstv`, `acars`, `dead_air`, `ais`, `digital_voice`, `visualizer`.

Dead Air is integrated into the normal Tab5 dashboard dispatcher, with six native M5GFX panels, real RF/audio observations, bounded events, environmental sensor readings and separate logging. The M5Stack Unit ENV III has working Tab5 temperature, humidity and pressure reads per maintainer acceptance. The opt-in VEIL-26 engine maps measured frequency/level to deterministic symbolic interpretations, distinguished from measurement; it does not identify paranormal causes. See docs/dead-air/CHANGELOG.md, docs/dead-air/VEIL26.md and docs/MAINTAINER_FIELD_ACCEPTANCE_2026-11-04.md. The initial DEVELOPMENT_HANDOFF.md is historical.

The ACARS dashboard (`acars_*` modules) keeps presentation separate from the receiver and decoder: `acars_app` owns the lifecycle, `acars_dashboard_model` holds bounded data, and VHF analog ACARS and VDL2 D8PSK/AVLC receivers feed decoded aircraft traffic. VDL2 has live CRC-valid AVLC/ACARS acceptance; airline-specific application interpretation is partial (see `docs/acars/CHANGELOG.md`).

The Satellite dashboard (`satellite_*` modules) follows the same split: `satellite_orbit` is an independent near-Earth SGP4 propagator with pass search and Doppler, `satellite_catalog` is the curated list of receivable satellites and their downlinks, `satellite_model` holds predictions, live geometry, Doppler retuning and the pass log, `satellite_ui` maps touches to actions, `satellite_dashboard` paints the six pages with M5GFX, and `satellite_app` owns the canvases, the element download and the receiver hand-off. Everything except the last two is plain C++ and is tested on the host (`tests/satellite_orbit_tests.cpp`, `tests/satellite_dashboard_tests.cpp`).

The current screen modules include Home, FM, AM, P25, ADS-B, LoRa, POCSAG, RF
Lab, RF Visualizer, Wi-Fi analysis, Settings, documentation capture, and the
shared Radio/Scope/Capture surface. Airband has its own dashboard (`airband_*`
modules: scanner, catalog, runtime, dashboard; see `docs/airband/README.md`) on
`radio::Band::airband`, using the shared AM demodulator and receiver controls.
Shortwave Explorer has a dedicated dashboard and AM/USB/LSB audio controls,
but uses the common receiver/session and DSP infrastructure (rather than a
separate radio driver). Marine and Satellite catalog entries still use shared
receiver routing and do not imply dedicated digital decoders.

## Receiver and DSP ownership

- `radio_session` serializes receiver ownership and generation changes.
- `scan_engine` supplies bounded scan behavior shared by supported modes.
- `fm_dashboard`, `am_dashboard`, `adsb_dashboard`,
  `lora_dashboard`, and `pocsag_dashboard` own presentation for their modes.
- `sstv_app` owns the SSTV dashboard lifecycle, settings and hand-off to the background SD archive
  (`sstv_archive`); `sstv_receiver` is the host-testable decoder. `main.cpp` supplies only tuning, SD,
  clock and preference adapters (see `docs/sstv/README.md`).
- Protocol/DSP cores hold host-testable decode logic where already separated.
- `main.cpp` still adapts IQ callbacks, mode policy, audio, tune changes, and
  snapshots into those modules.
- `rtl_dsp_task` alone owns stateful demodulator/RDS state.
  Other tasks request demod, RDS, SSB-BFO or full resets; the DSP task applies
  them in deterministic order at IQ-block boundaries. Block-local hot state,
  fused clipping/level work, batched RDS, measured FM/SSB `noinline` and the
  overload yield remain in the normal path.
- `rtl_default_sample_rate()` selects 2.40 MS/s device acquisition for FM,
  NFM/Weather, AM, CB, Shortwave and Browse; other mode defaults differ.
  The current WFM demodulator reduces that to 240 kS/s MPX and 48 kHz audio.
  Device rate, spectrum/analysis rate and audio-demod rate are distinct.
  Custom-rate RF Lab acquisition does not imply audio at that rate.
- D/D2/D3 and their live exclusive-routing commands are compiled only with
  `ORCSDR_DSP_LAB=1`; the normal builder explicitly passes `0`, as it does
  for the independent Stage-1 A/B harness. No experimental frontend replaces
  the existing production demodulator.

Receiver profiles are selected inside the single driver API. Blog V4,
Blog V3c, Blog V4 Lite (V4L) and Nooelec NESDR SMArt V5 are fully supported
OrcSDR receiver models. **Nooelec XTR / E4000 also runs in OrcSDR within
its declared tuner frequency range** via the independently implemented driver.
When a selected dashboard targets an unsupported range (for example AM broadcast),
the dashboard may open but the receiver **does not issue an invalid tune**.
This is intentional frequency-capability enforcement, not failed hardware integration.
Better cross-dashboard disabled-state messaging and wider E4000 RF characterization
remain open. Older V3 revisions and arbitrary RTL2832 receivers are not accepted
by family or USB identity alone. Full receiver support is separate from
universal RF calibration and dashboard-specific decoding.

## Wi-Fi, catalog, and LAN console

ESP-Hosted starts on demand from Settings or deferred saved-profile connection.
The production path intentionally pauses an active radio session around Wi-Fi
scan/connect/power changes and signed catalog I/O, then attempts to restore it.
Documentation must not describe these operations as concurrent uninterrupted
reception.

The optional LAN console starts an ESP-IDF HTTP server on port 80 and advertises
`orcsdr.local`. It serves telemetry, spectrum and audio plus POST
`/api/action` commands for tune, volume/mute, span/step, and dashboard opening.
The server has no TLS or application authentication; it is a trusted-LAN
feature, not a public-network control plane.

The catalog client downloads signed manifests and hash-verifies staged files
before atomic activation. Catalog ownership is bounded: user P25 configuration
remains user-owned, and publication of one catalog does not imply every planned
pack exists.

## Build and verification boundary

GitHub Actions currently runs P25 core, radio-scan core, user-guide, and
Documentation Truth workflows. Native Tab5 firmware is not currently compiled
in CI. Host tests and documentation checks do not prove a physical Tab5,
receiver, antenna, RF signal, display, touch path, or release package.

The Documentation Truth workflow is deterministic and does not invoke an AI
model or consume AI/API credits. It checks dependency/document coherence,
architecture measurement drift, workflow claims, local links, selected file
references, source/document screen IDs, resolved stale claims, and history or
prompt hygiene. It does **not** prove hardware functionality, RF reception,
decoder correctness, antenna suitability, physical display/touch behavior,
feature completeness, software authorship, or whether code was AI-generated.

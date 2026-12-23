# CoreP4X 480x480 dashboards: conversion checklist

Goal: every Tab5 dashboard has its own 480x480 screen on the M5Stack CoreP4X with the same tabs, readings and controls.
A dashboard is "converted" only when nothing from its Tab5 screen is missing, or the missing item is named here.
"List page" means it still uses the shared text page (`compact_dash.cpp`) or a reduced page.

| Dashboard | Tab5 screen has | CoreP4X today |
| --- | --- | --- |
| Shared header | Home, volume popup, Settings, battery, BIAS badge, RTL-TCP tag, map/tuner notice | Converted for the dashboards marked below. Missing: map-download and tuner-range notice |
| FM | Listen, Spectrum, Station/RDS, RF Health, Settings | Converted |
| AM | Listen with presets, Finder, Spectrum, Settings | Receiver page |
| Shortwave | Listen, Spectrum, bands, presets, Settings | Receiver page |
| Airband | Listen, Scan, Airports, Activity, Setup, Scope | Receiver page |
| CB | Listen, Spectrum, Activity, Channels, Setup | Receiver page |
| Weather, Marine, Satellite, Utilities | None of their own: the Tab5 opens Home tuned to the band | Same behaviour |
| ADS-B | Radar, aircraft detail, gain, ATC listen, data settings | List page |
| Pagers (POCSAG) | Live, Pages, Channels, Capcodes, Signal, message inspector | List page |
| LoRa | Overview, Nodes, Traffic, Map, RF Health | List page |
| AIS | Vessel map, targets, messages, filters, logging | List page |
| ACARS | Message list, detail, channels, logging | List page |
| FT8 | Live, Decodes, Map, Hunter, Heard, Setup | List page |
| SSTV | Receive, Gallery, Tune | List page |
| Dead Air | Scan, sweep, recorder, clips, control run | List page |
| Digital Voice / P25 | Calls, systems, survey, signal | List page |
| Wi-Fi Analysis | Overview, Channels, Devices, CSI, Settings | List page |
| RF Lab | Plots, tests, driver controls | Reduced page |
| Settings | All sections | Reduced pages |
| Visualizer | Full-screen views | Own 480x480 screen, without Doppler and the channelizer |

How a conversion is built:

- `ui/compact_ui.*` holds the shared widgets, header, gain row and spectrum/waterfall. `*_compact_layout.hpp` holds each
  dashboard's geometry, which `tests/compact_ui_layout_tests.cpp` checks for overlap, panel bounds and 44 px targets.
- The dashboard keeps the Tab5 API, so the receiver, decoder and storage code is the same on both boards.
- `audio_header::on_screen()` lists the converted dashboards, and `open_dashboard()` in `main.cpp` sends them down the
  Tab5 path.

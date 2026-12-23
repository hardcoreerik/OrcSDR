# CoreP4X 480x480 dashboards: conversion checklist

Goal: every Tab5 dashboard has its own 480x480 screen on the M5Stack CoreP4X with the same tabs, readings and controls.
The table records where a CoreP4X screen differs from the Tab5.

| Dashboard | CoreP4X 480x480 screen | Differs from the Tab5 |
| --- | --- | --- |
| Shared header | Home, volume popup, Settings, battery, BIAS badge, RTL-TCP tag, download notice | Tuner-range notice reads only "OUT OF RANGE" |
| FM, AM | All tabs | |
| Shortwave | Live, On Air, Hunt, Memory, Logbook, tuner drawer | Memory and Logbook show 5 rows a page |
| Airband | All six tabs | Lists page through every entry |
| CB | Listen, Spectrum, Activity, Channels, Setup | Channel -/+ under the waterfall |
| ADS-B | Radar, List, Target, Stats, Settings | |
| Pagers | Live, Pages, Channels, Capcodes, Signal, reader | Some table headings dropped |
| LoRa | Overview, Nodes, Traffic, Map, RF Health | Opens a packet in full; pages through all nodes |
| AIS | All seven tabs and full map | Target and message filters added |
| ACARS / VDL2 | All seven tabs, message detail | |
| FT8 / JS8 | Live, Decodes, Map, Hunter, Heard, Setup | Heard splits into Stations and Conditions |
| SSTV | Receive, Images, Signal, Tune, Setup | |
| Dead Air | All six tabs and overlays | Some labels shortened |
| Digital Voice / P25 | All seven tabs | Side panels open as detail pages |
| Wi-Fi Analysis | All five tabs | |
| RF Lab | Live, Controls, Receiver, Measure, Records | Receiver is its own tab |
| Visualizer | All twelve views | |
| Settings | All ten sections | Sections list replaces the side menu |
| Maps | Maps, downloads, location picker, setup wizard | |
| Weather, Marine, Satellite, Utilities | Home tuned to the band | Same as the Tab5 |

How a conversion is built:

- `ui/compact_ui.*` holds the shared widgets, header, gain row and spectrum/waterfall. `*_compact_layout.hpp` holds each
  dashboard's geometry, which `tests/compact_ui_layout_tests.cpp` checks for overlap, panel bounds and 44 px targets.
- The dashboard keeps the Tab5 API, so the receiver, decoder and storage code is the same on both boards.
- `compact_has_own_screen()` in `main.cpp` and `audio_header::on_screen()` list the converted dashboards.

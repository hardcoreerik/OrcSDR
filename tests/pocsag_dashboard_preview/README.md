# POCSAG dashboard host renderer tests

This is a **command-recording host test**, not a screenshot renderer. The M5GFX stand-in records drawing primitives and touch actions so the dashboard's update behavior can be checked without an ESP32-P4 or display.

It covers:

- SIGNAL view selection.
- Symbol Lattice and spectrum line updates.
- Waterfall row advancement.
- Partial redraw behavior (no full-screen clear for ordinary updates).
- Decoder-value refresh.
- Frequency keypad entry and APPLY.
- HOME VFO recall.
- Dashboard exit and re-entry.

The fixture data is synthetic. It verifies rendering/control logic only; it does not prove live RF decoding or pixel-level appearance.

## Build and run under WSL

From the repository root on a Windows host with WSL and g++ installed:

```bash
g++ -std=c++17 -Wall -Wextra -Werror \
  -Itests/pocsag_dashboard_preview/mock \
  -Iapps/orcsdr-tab5/ui \
  tests/pocsag_dashboard_preview/pocsag_dashboard_render_tests.cpp \
  apps/orcsdr-tab5/ui/pocsag_dashboard.cpp \
  apps/orcsdr-tab5/ui/pocsag_decoder_core.cpp \
  -o /tmp/pocsag_dashboard_render_tests

/tmp/pocsag_dashboard_render_tests
```

Expected final line:

```text
PASS: POCSAG dashboard partial redraw, Symbol Lattice, spectrum/waterfall, frequency editor and VFO recall
```

Historical pre-flash notes. Final results and captures are in [the verified dashboard report](POCSAG_DASHBOARD_VERIFIED.md).

# POCSAG Dashboard UI Review — 2026-12-01

## Baseline device captures

Captured directly from the Tab5 at 1280×720 over the existing authenticated display-snapshot protocol, before applying the header and waterfall redraw changes.

| Screen | Capture |
|---|---|
| Live | [pocsag-live.png](../artifacts/pocsag-ui-review/pocsag-live.png) |
| IDs | [pocsag-ids.png](../artifacts/pocsag-ui-review/pocsag-ids.png) |
| Signal | [pocsag-signal.png](../artifacts/pocsag-ui-review/pocsag-signal.png) |
| Activity | [pocsag-activity.png](../artifacts/pocsag-ui-review/pocsag-activity.png) |
| Session | [pocsag-session.png](../artifacts/pocsag-ui-review/pocsag-session.png) |

These are baseline captures of the firmware before the current UI fixes. They are retained to make before/after review possible. The frequency editor was not included in this five-screen baseline set.

## Findings

1. The brand block consumed too much header space. The 72 px badge, wordmark and title left the frequency value visually crowded and too high relative to the other header fields.
2. The frequency and message readouts were cleared and repainted in larger regions than necessary when their displayed values changed.
3. The Signal view repainted the entire waterfall history for each new history row. The waterfall is 420×64 pixels; repainting all 64 rows on every update was unnecessary and could produce visible shimmer/flicker.
4. The spectrum trace itself already uses a buffered plot path; the waterfall history was the more obvious repeated large-area redraw.

## Changes made

- Reduced the POCSAG badge from 72 px to 56 px.
- Reduced the OrcSDR wordmark to text size 1 and moved it to x=96, y=42.
- Kept the POCSAG subtitle at text size 1 and moved it to x=96, y=72.
- Moved the header divider left to x=370 to give the brand block a defined compact width.
- Moved the frequency and message labels to y=34 and their numeric values to y=70.
- Reduced the header live-value invalidation areas and kept each value in its own bounded region.
- Changed waterfall updates to scroll the existing plot by the number of newly arrived rows and draw only those new rows. Full waterfall redraw is retained for initial paint, axis/range changes, or recovery after a missed ring-buffer update.
- Added a first-row guard so the initial “no history” placeholder is removed by a full paint before incremental scrolling begins.

## Validation

- ESP-IDF 5.5.4 firmware build: PASS.
- POCSAG core host tests (optimized and ASan/LSan/UBSan): PASS.
- POCSAG storage host tests (optimized and ASan/LSan/UBSan): PASS.
- POCSAG dashboard renderer host test: PASS.
- The firmware has **not** yet been flashed with these UI changes, so post-fix visual verification and on-device flicker acceptance remain pending.

## Hardware verification blocker

The COM39 cooperative resource lock is currently reported as `expired_unreleased`. Its private release token is not available in this session. Do not assume the port is free or force a new reservation. The next hardware step is to recover/release the prior lock through its owner, then flash the application partition only and repeat the five captures plus a live Signal-view observation.

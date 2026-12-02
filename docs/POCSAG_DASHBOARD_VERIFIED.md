# POCSAG dashboard verification

The corrected receiver row starts at y=108, below the status-bar divider at y=99. The frequency text is centered vertically at y=129 and the body cards start at y=158. The same frequency field opens the existing editor on all five tabs.

## COM39 installation and checks

| Check | Result |
|---|---|
| Build | ESP-IDF 5.5.4, ESP32-P4, 6,017,072 bytes. The app partition has 274,384 bytes free. |
| App SHA-256 | `697e14597d15c8418e8b8756374c329cded3c39a061537e11c546b338deca289` |
| Install | esptool 4.14.0 verified the MAC of the COM39 ESP32-P4 revision 1.3, wrote the app at `0x10000`, verified its hash, and rebooted the Tab5. |
| Recovery | The finished app contains the exact 1,133,168-byte C6 payload from the saved original. After boot, `RTL_WIFI_C6_STATUS` returned `embedded=1 state=current percent=100 stage=current match=1`. |
| Idle and navigation | The settled Live repeat, the tap on the old header position, and the return from Signal each had zero changed pixels relative to settled Live. |
| Signal updates | Two frames captured two seconds apart differed by 44,492 pixels, all within the decoder-value, spectrum and waterfall regions. |
| Tuner | Tapping the receiver row at (196, 129) on Session opened the frequency editor at 173.700 MHz. Cancelling preserved the frequency. |
| End state | Live at 173.700 MHz, searching, zero decoded messages during this run. |

## Captures

All seven PNGs are 1280 × 720 framebuffer captures taken from the flashed Tab5 over authenticated serial. Each capture passed the size and SHA-256 checks in the repository capture tool.

[Live](../artifacts/pocsag-ui-review/verified/live.png) · [IDs](../artifacts/pocsag-ui-review/verified/ids.png) · [Signal](../artifacts/pocsag-ui-review/verified/signal.png) · [Activity](../artifacts/pocsag-ui-review/verified/activity.png) · [Session](../artifacts/pocsag-ui-review/verified/session.png) · [Frequency editor](../artifacts/pocsag-ui-review/verified/frequency-editor.png) · [Volume tray](../artifacts/pocsag-ui-review/verified/volume-tray.png)

## Remaining observations

Some long Decoder Health labels on Signal still clip at the value column, including Carrier Offset and Uncorrectable. The shared battery percentage also rendered at two different text sizes during the capture sequence. The tuner and brand geometry were consistent across all five tabs. Frame comparisons cover steady display content and bounded changes. Optical confirmation of transient flicker during LCD scanout and tab transitions remains open.

## Host test

The following focused recording-display test passed in WSL from the DMR-based POCSAG worktree. It covers idle revisions, tab transitions, modal ownership, spectrum-only ticks, re-entry and frequency hit targets.

```sh
g++ -std=c++17 -Wall -Wextra -Werror -Itests/pocsag_dashboard_preview/mock -Iapps/orcsdr-tab5/ui tests/pocsag_dashboard_preview/pocsag_dashboard_render_tests.cpp apps/orcsdr-tab5/ui/pocsag_dashboard.cpp apps/orcsdr-tab5/ui/pocsag_decoder_core.cpp -o /tmp/pocsag_dashboard_render_tests && /tmp/pocsag_dashboard_render_tests
```

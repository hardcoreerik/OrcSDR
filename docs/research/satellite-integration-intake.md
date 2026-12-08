# Satellite dashboard integration intake — 2026-12-07

## Provenance and baseline

Garthnesss supplied `OrcSDR-Satellite-Dashboard.zip` (1,681,656 bytes; MD5 `daf6a06ec650f66d6f1596d614e241b7`, matched Drive metadata). Source PR: https://github.com/Garthnesss/OrcSDR/pull/3. All five format-patches applied with `git am` to upstream `11fcddab` without conflicts, preserving authorship. The local feature branch is `feature/satellite-dashboard`; the original checkout was not switched or reset. Imported tip: `0f38dae3`.

## Independent local validation

On NewcorePC, Ubuntu-Gemini WSL, GCC 13.3.0. Working directory `/mnt/f/Ai/OrcSDR-Temp/satellite-dashboard`. Both commands below completed successfully on the imported source:

```sh
g++ -std=c++17 -O1 -g -Wall -Wextra -Wpedantic -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -Iapps/orcsdr-tab5/ui tests/satellite_orbit_tests.cpp apps/orcsdr-tab5/ui/satellite_orbit.cpp -o /tmp/orcsdr-satellite-orbit-tests
/tmp/orcsdr-satellite-orbit-tests
g++ -std=c++17 -O1 -g -Wall -Wextra -Wpedantic -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -Iapps/orcsdr-tab5/ui tests/satellite_dashboard_tests.cpp apps/orcsdr-tab5/ui/satellite_model.cpp apps/orcsdr-tab5/ui/satellite_ui.cpp apps/orcsdr-tab5/ui/satellite_catalog.cpp apps/orcsdr-tab5/ui/satellite_orbit.cpp -o /tmp/orcsdr-satellite-dashboard-tests
/tmp/orcsdr-satellite-dashboard-tests
```

Results: orbit 143 checks, zero failures; dashboard 145 checks, zero failures. `git diff --check origin/main HEAD` clean at intake. CI branch filter extended to recognize `feature/satellite-*` alongside the contributor's `feat/satellite-*`.

## Integration gates (not yet passed)

- Independently build the canonical Tab5 ESP-IDF configuration; investigate the contributor-reported CRLF component hash issue in `dependencies.lock` without blindly regenerating the lock. Measure app partition headroom with bundled C6 image. Contributor's build and headroom are not independently verified here.
- Rendering compliance: `satellite_app.cpp::paint` can repaint the complete content region on ordinary model updates when canvas allocation fails or dirty area exceeds the threshold. Two near-full-screen sprites also require PSRAM accounting. Establish bounded dirty-region behavior and recording-display regressions covering countdown, spectrum, map, progress and screen re-entry; verify physical flicker and IQ continuity later.
- SD reliability: `finish_fetch` invokes the synchronous `write_file` hook from `tick`; the file cap is 512 KiB per group. Move large writes to the shared `sd_writer` with completion polling and retained buffer ownership. Audit load/parsing latency and immediate button feedback.
- RF lifecycle: the satellite tune adapter uses browse hot retune and `release` is currently a no-op. Verify actual NFM mode, tune acknowledgement, competing receiver ownership, cancellation and screen exit before calling automatic reception production-ready.
- Verify element refresh, TLS/time, stale/invalid elements, SD failure, touch, settings navigation, memory, IQ counters, and real receive-only pass behavior on explicitly assigned Tab5 hardware. Do not flash a device owned by another session.
- Audit license/provenance and all dashboard/screen switches, build configurations and documentation. Keep host renders explicitly labeled as demo data, not physical reception evidence.

Scope: this is a local intake and host-validation checkpoint, not a release-ready or on-device-verified dashboard. No firmware flashed and no remote push performed.

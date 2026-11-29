# Google AI Studio Web Console — Device Integration Test

**Status:** Experimental device-test branch; not merged to `main`.

## Source and target

- Source repository: `hardcoreerik/OrcSDR-Web-AI-Studio`
- Source checkpoint: `20e09064d00d63fb6c16fc42ecfb4ae3f80176f4`
- Target repository: `hardcoreerik/OrcSDR`
- Target branch: `feature/web-ai-studio-device-test`
- Import commit: `245f45037cfdea4e64d96bb777ba628bf8320de0`

The React/TypeScript frontend lives under `web/`. The Express/Vite server and preview simulators are development tooling only; **they do not run on the ESP32-P4**.

## Embedded device architecture

The firmware serves the compiled React application from its existing ESP-IDF HTTP server:

- `GET /` serves the new Mission Control SPA.
- `GET /legacy` preserves the original embedded HTML console.
- `GET /assets/orcsdr-app.js`, `/assets/index.css`, and `/assets/orcsdr-worker.js` serve gzip-compressed embedded assets.
- `GET /web_audio.js` and the existing status, spectrum, action, SSTV, and ORCA WebSocket endpoints remain in place.

Run `npm run build:device` after changing the frontend. It builds the Vite app and regenerates the compressed files in `apps/orcsdr-tab5/ui/webapp/`. The ESP-IDF component embeds those generated files from flash; no Node.js runtime is required on the device.

The frontend defaults to the real `home` dashboard when no URL hash is present. On hardware it probes `/api/preview/state` once; the firmware does not implement that preview route, so a 404 selects hardware mode and stops repeated preview polling.

## Honest hardware boundaries

- Existing firmware HTTP and audio endpoints are used for real device state and controls.
- SSTV uses the firmware's read-only `/api/sstv` and `/api/sstv/preview` export endpoints.
- ACARS is preview-only in this integration. Firmware does not support `open=acars` or a live ACARS HTTP receiver endpoint; the hardware page must not imply that simulated messages are received from RF.
- The FT8/LoRa/AM/shortwave/ADS-B/SSTV/ACARS preview endpoints belong to the Node preview backend and are not added to ESP32 firmware by this import.
- DSP Lab's browser-generated IQ is synthetic, not a live IQ stream from the receiver.

## Build and local preview

From the repository root:

```powershell
npm install --no-package-lock
npm run build:device
```

For the ESP32-P4 firmware, use the repository's existing build workflow from `apps/orcsdr-tab5`:

```powershell
.\tools\build-tab5-idf.ps1
```

For a build that deliberately omits the optional embedded C6 update image:

```powershell
.\tools\build-tab5-idf.ps1 -WithoutC6
```

For the Node preview server, run `npm run dev`. It serves the simulated preview backend on port 3000. It is not the on-device server.

The contract suites require that preview server to be running in another terminal:

```powershell
npm run test:firmware-contract
npm run test:acars-adsb
```

## Verified in this branch

- Vite production build and TypeScript check: passed.
- `npm run build:device`: passed; compressed frontend payload is **229,892 bytes**.
- Firmware contract suite: **15/15 passed**.
- ACARS and ADS-B suite: **20/20 passed**.
- ESP-IDF 5.5.4 firmware build with `-WithoutC6`: passed.
- Resulting app image without the optional C6 update image: **4,779,312 bytes**; the 6 MiB application partition reported **24% free**.
- No-C6 verification image SHA-256: `3a7f24d5800a3e8dc3e29fd9510e679f74ab147579a50f3e7de1c53d0aca9daa`.
- Standard build with the pinned ESP-Hosted **3.0.6 C6 image**: **5,913,712 bytes**; the same partition reported **6% free**. Prefer `-WithoutC6` for routine device testing when the installed C6 firmware is already correct; include the C6 image only when the test specifically needs to update it.

The successful build is compile-time verification only. **No physical device has been flashed or validated yet.** Flash only after confirming the target board, serial port, and desired C6 update-image policy.

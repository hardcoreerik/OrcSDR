# Satellite native build checkpoint — 2026-12-07

Built feature/satellite-dashboard at `7902e742` on NewcorePC, using ESP-IDF 5.5.4 and GCC 14.2.0. The prior intake's 288 host checks passed. Two initial build attempts were blocked by PowerShell execution policy and the service account's inaccessible Python 3.14 base executable / missing default ESP-IDF constraints. The build helper now respects an explicit IDF_PYTHON_ENV_PATH, retaining its previous default. The successful command, from apps/orcsdr-tab5:

```powershell
$env:IDF_TOOLS_PATH='C:\Espressif'
$env:IDF_PYTHON_ENV_PATH='C:\Espressif\python_env\idf5.5_py3.11_env'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\build-tab5-idf.ps1
```

Build exited 0; 1,833 steps completed; all six satellite C++ translation units compiled, the application linked, FT8/FT4/JS8 PSRAM scratch and OrcMaps miniz symbol checks passed, and ESP-IDF generated the P4 binary. The pinned C6 3.0.6 update image was embedded. `ORCSDR_WORLD_MAP` was left at the default empty setting; no separate world-map artifact was supplied. Cross-platform dependency hash portability was not independently verified.

- Artifact: `apps/orcsdr-tab5/build-native-hosted3/orcsdr_tab5.bin`
- SHA-256: `440b60b27da4bd3e73ae283c20c51b15cc30ec9772e58f538e52fbb43695fd9b`
- App size: 6,422,880 bytes (0x620160).
- Smallest app partition: 6,553,600 bytes (0x640000).
- Free: 130,720 bytes (0x1fea0), 352 bytes below the contributor's stated 128 KiB release headroom target. ESP-IDF warns 2% free; build fits but is not a release-size pass against that target.
- Bootloader free: 0x220 bytes.
- Build elapsed: 533.408 seconds.

## COM17 hardware gate

Owner authorized P4 flashing on COM17. Espressif USB serial was detected. The cooperative MCP reservation was `expired_unreleased`; acquisition was explicitly rejected (resource held or expired without release). No port opened, no flash attempted, no C6 update, and no device validation claimed. The prior reservation owner must release it, or the operator must resolve it using the supported MCP administrative recovery procedure after checking for active tests.

The next hardware step is an experimental baseline flash only after the resource is safely acquired, followed by boot and authenticated `RTL_UI OPEN SATELLITE` / `RTL_UI STATUS` checks. SD writer, receiver ownership, rendering and physical RF acceptance remain open from the intake. Do not merge or release from build evidence alone.

## 2026-12-08 baseline recheck

At feature commit `4deca74e`, the existing 6,422,880-byte application matched the SHA-256 above. The two documented host executables were rebuilt under Ubuntu with AddressSanitizer and UndefinedBehaviorSanitizer. The orbit suite passed 143 checks and the dashboard suite passed 145. The compiler commands and output are in the local evidence directory, `F:\Ai\OrcSDR-artifacts\satellite-dashboard-integration\host-20261208-195319.txt`.

Windows enumerated COM17 as Espressif USB VID 303A/PID 1001. The MCP reservation remained expired and unreleased. A process snapshot detected two Python processes invoking idf.py with COM17, and a subsequent snapshot no longer showed them. Exclusive development-session ownership could not be confirmed. This run left the reservation in place and did not open the port or flash the device. The installed firmware, boot, dashboard pages and RF behavior still require device verification.

## 2026-12-08 orbital-element import regressions

The updated importer passed 159 orbit and 150 dashboard checks under ASan and UBSan. The 21 new checks cover catalog identifiers, numeric and calendar bounds, quoted CSV, UTF-8 BOMs, CR-only records, oversized records, embedded NULs, and recovery on the following record. Exact compiler commands and test output are in the local integration artifact `decoder-20261208-213807.txt`. Both changed firmware translation units passed ESP-IDF 5.5.4 target syntax checks. This checkpoint has host and compiler evidence only.

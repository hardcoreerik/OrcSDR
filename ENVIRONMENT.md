# Development environment

Reproducible setup notes for building and flashing OrcSDR firmware. This
documents what a machine needs beyond what's tracked in the repo (Python
`requirements*.txt` files only cover standalone tool scripts, not the
firmware toolchain itself).

## Tab5 firmware (apps/orcsdr-tab5)

**Public step-by-step instructions:** [Build from source](docs/user-guide/build-from-source.md).
This file records contributor environment details, not first-time installation.
Native ESP-IDF build; PlatformIO is not a supported build or flash path.

| Requirement | Version / path | Notes |
|---|---|---|
| ESP-IDF | 6.1.0 | Installed via Espressif's standard installer to `C:\Espressif\v6.1\esp-idf` (Windows path shown; adjust for other OSes). Do not substitute a different ESP-IDF version — component pins in `apps/orcsdr-tab5/dependencies.lock` target 6.1. |
| IDF Python env | `C:\Espressif\python_env\idf6.1_py3.14_env` | Created by the ESP-IDF installer alongside the framework; not a project-level virtualenv. |
| Target toolchain | ESP32-P4 (riscv32-esp-elf), installed by the ESP-IDF installer | Do not override the platform toolchain. |
| M5Unified / M5GFX | 0.3.1 / 0.3.1 | Pulled as ESP-IDF managed components (`managed_components/`), pinned by `apps/orcsdr-tab5/main/idf_component.yml` and `dependencies.lock`. |

### Build

Windows (PowerShell):

```powershell
cd apps/orcsdr-tab5
.\tools\build-tab5-idf.ps1
```

macOS / POSIX (bash/zsh):

```bash
cd apps/orcsdr-tab5
./tools/build-tab5-idf.sh
# Or without the optional embedded Tab5 C6 image (no ESP-IDF 5.5.4 needed):
./tools/build-tab5-idf.sh --without-c6
```

The `.sh` helpers source `tools/orcsdr-env.sh` to auto-detect ESP-IDF 6.1 from
Espressif's EIM registry (`~/.espressif/tools/eim_idf.json`) or `IDF_PATH`,
prefer the ESP-IDF Python venv for `pyserial`/`esptool`, and resolve USB serial
ports (`/dev/cu.*` on macOS, `/dev/ttyACM*`/`/dev/ttyUSB*` on Linux).

This script activates ESP-IDF 6.1, regenerates the per-build sdkconfig from
`sdkconfig.defaults`, and runs `idf.py reconfigure` so managed components are
present. It then applies the local M5GFX Tab5 page-flip patch, validates the
required sdkconfig values, and runs `idf.py build`. This order supports a fresh
checkout or worktree and prevents component resolution from overwriting the
patch before compilation.

### Radio session and scan tests

Run the portable state-machine tests from the repository root. The runner uses
WSL `g++` and executes both an optimized build and an ASan/LSan/UBSan build.

```powershell
.\tools\test-radio-scan.ps1
```

The same test runs in GitHub Actions. Hardware scan-takeover testing remains a
separate, explicitly invoked Tab5 gate:

```powershell
cd apps\orcsdr-tab5
.\tools\run-tab5-ui-regression.ps1 -RadioScan -Cycles 10 -Port COM17
```

### Flash

On an existing compatible OrcSDR installation, use the application-only
command, which preserves NVS, bootloader, partition table and installed C6:

```powershell
idf.py -B build-native-hosted3 -p COM7 app-flash
```

Replace `COM7` with the actual Tab5 serial port. For initial installation or
an unknown partition layout, use the [web flasher](https://theorc.dev/sdr/flash/)
instead. The regular build **embeds** the optional pinned C6 3.0.6 update image
but does not install it.

Only after explicit hardware authorization. `<PORT>` is whatever serial
port the Tab5's native USB Serial/JTAG connection enumerates as on your
machine (e.g. `COM17` on Windows, `/dev/cu.usbmodem*` or `/dev/cu.wchusbserial*`
on macOS, `/dev/ttyACM0` on Linux) — it's
machine-specific, not a fixed value, and can change if other USB serial
devices are plugged in. Always pass it explicitly; do not rely on port
auto-detection, which can select a different attached device if more than
one is present.

If you keep a fixed bench assignment, record it in a local, gitignored
file (e.g. `.local/dev-environment.local.md`, under the existing
`.local/` gitignore rule) rather than here — this file is read by
contributors and coding agents on every machine, so it must stay
machine-agnostic. See
[`apps/orcsdr-tab5/README.md`](apps/orcsdr-tab5/README.md) for file-transfer
and splash-asset details.

## Standalone Python tools

Install into any Python 3.10+ environment as needed per script:

| File | Used by |
|---|---|
| `requirements.txt` (repo root) | `install-orcsdr.ps1` people-installer (talks to the Tab5 over serial after flash) |
| `tools/requirements-docs.txt` | Documentation build tooling |
| `tools/requirements-help-media.txt` | Help-media generation scripts |
| `tools/requirements-lora.txt` | LoRa capture/decode tooling under `.local/lora-*` |

## PR workflow

- Open PRs from a branch created off `origin/main`, in its own git worktree.
- CodeRabbit automatically reviews ready PRs and pushed updates; drafts are
  excluded. Comment `@coderabbitai review` only when a manual re-review is
  needed. If CodeRabbit is rate limited, use the read-only `grok-review` skill
  as the fallback and report an unavailable or failed Grok run as inconclusive.

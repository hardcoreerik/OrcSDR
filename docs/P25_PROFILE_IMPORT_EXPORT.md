# P25 profile import/export compatibility contract

This document is the preservation checklist for the P25 Systems dashboard. Decoder extraction or future P25 UI work must not remove, silently simplify or change these functions without an explicitly approved migration.

## User-facing Systems page

| Function | Existing behavior that must remain |
|---|---|
| List profiles | Show installed systems, active profile and control-channel count; paginate at 8 profiles per page; store supports up to 16 profiles. |
| Select | Select a profile, persist the active profile pointer and reload receiver configuration. |
| Import | Read `/orcsdr/p25-import.cfg`, validate it, reject duplicate installed system identities and activate the new profile. |
| Export | Write the selected profile to `/orcsdr/exports/p25-profile.cfg` for backup/editing on a computer. |
| Rename | Edit the selected profile's system name and persist it. |
| Delete | Require a second confirmation action; remove profile, backup and temporary files; clear active pointer if deleting the active profile. |
| Reload | Reload the active profile and retune through the existing receiver path. |
| Receiver preferences | Preserve Auto Follow and Skip Encrypted toggles. |
| Empty state | Explain the exact import path and the local-pack alternative; do not ship a location-specific default system. |

The Systems view is one of five P25 dashboard views. Its import/export and profile controls must remain available; extracting the decoder core must not move their ownership into the DSP worker or remove them from the dashboard.

## SD-card paths

- Import source: `/orcsdr/p25-import.cfg`
- Export destination: `/orcsdr/exports/p25-profile.cfg`
- Installed profile: `/orcsdr/p25/<profile-id>/profile.cfg`
- Active profile pointer: `/orcsdr/p25/active.txt`
- Legacy source: `/orcsdr/P25.cfg` (import once; preserve the original)

The dashboard uses fixed paths so a user can prepare or retrieve a profile using a computer and microSD card. The serial API also accepts explicit source/destination paths subject to the profile-store path checks and authentication gate.

## Profile format and preserved data

Current schema is version 2. Version 1 remains accepted and is migrated on load/save. The text format remains one `key=value` per line, without INI sections. Blank lines and `#` / `;` comments remain accepted.

Preserve these fields:

- System name, NAC, WACN and System ID.
- RFSS and site.
- Up to 8 distinct control-channel frequencies in whole-number Hz.
- Last selected control-channel frequency.
- Auto Follow and Skip Encrypted settings.
- Modulation mode (`auto`, `c4fm`, `cqpsk`) and CQPSK timing/carrier gains.
- Held talkgroup.
- Up to 8 talkgroup ID/alias entries.

Limits and validation are intentional: 16 installed profiles; 8 control channels; 8 talkgroup aliases; unique channel frequencies and talkgroup IDs; safe profile IDs; bounded system name and alias fields; numeric/range validation; unknown keys rejected. Catalog-owned IDs beginning `p25_` remain reserved. Imports with an already-installed nonzero WACN/System ID and matching RFSS/site remain rejected rather than silently creating duplicate systems.

## Export safety and durability

A profile save/export must:

1. Validate the in-memory configuration.
2. Write to a sibling `.part` file.
3. Check every write length.
4. Synchronize and close the file successfully.
5. Parse the temporary file and compare every persisted field to the source configuration.
6. Only then replace the destination using the existing `.bak` rollback pattern.

A failed replacement must leave the previous destination intact and remove the incomplete `.part` file. Do not truncate an existing export before a replacement has passed validation. Export destinations remain limited to a single filename directly under `/orcsdr/exports/`; traversal and nested paths are rejected.

Legacy `P25.cfg` migration must continue to preserve the original source file. A malformed or interrupted active profile may recover from its verified backup. Do not remove these recovery paths as part of decoder extraction.

## Authenticated serial profile API

Keep the existing `RTL_P25_PROFILE_*` command family and reply contracts:

- `RTL_P25_PROFILE_LIST`
- `RTL_P25_PROFILE_SELECT <id>`
- `RTL_P25_PROFILE_IMPORT <path> <id>`
- `RTL_P25_PROFILE_EXPORT <id> <path>`
- `RTL_P25_PROFILE_RENAME <id> <name>`
- `RTL_P25_PROFILE_DELETE <id> CONFIRM`

These commands remain behind the existing authenticated serial gate. Import reloads the receiver configuration after success; export does not change the active receiver profile. Existing error and usage replies must remain stable unless a deliberate CLI compatibility change is separately approved.

## Regression gates

| Test | Required coverage |
|---|---|
| `tests/p25_config_tests.cpp` | Defaults, validation, version-1 migration, profile store, identity conflict, import/export, full-field export/load equivalence, rename/select/delete, backup recovery, profile limit, path traversal, short write, sync failure, close failure, previous-export preservation. |
| `tests/p25_actions_tests.cpp` | Dashboard import/export actions, success and failure feedback, SD readiness, profile selection and lifecycle actions. |
| `tests/serial_p25_tests.cpp` | Authenticated import/export commands, argument validation, reply formats and failure handling. |
| User guide | Keep `docs/user-guide/dashboards/p25.md` import instructions and `docs/user-guide/examples/p25-import.cfg` aligned with schema and fixed paths. |
| Device acceptance | On each Tab5, import a prepared profile, confirm it activates, export it, copy the export to a computer, re-import it after a safe profile-ID change, and verify all settings and aliases. Also verify legacy migration and existing DMR/NXDN-independent P25 receive behavior. |

## Change policy

The P25 core component is hardware-independent. The dashboard, profile store, SD paths, serial API and UI actions remain application-owned. Decoder refactors must not create a second storage owner or make the profile store depend on decoder task lifetime.

Any future change to paths, schema, field limits, command names, activation behavior or migration policy requires an explicit versioned compatibility plan and updated fixtures. The default is backward compatibility and feature preservation.

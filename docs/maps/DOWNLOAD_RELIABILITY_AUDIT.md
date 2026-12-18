# Local maps download: reliability audit

Trigger: a field report that local maps could not be downloaded and that no message appeared.

## Findings

| # | Finding | Status |
| --- | --- | --- |
| 1 | The production catalog (`maps-catalog-v1`, revision 20261025005000, no expiry) publishes **one** pack: world regional detail, zoom 0 to 8, 543 MB. There is no France or other regional pack. | Open: needs packs built, signed and published |
| 2 | The Download button was not drawn until Check Catalog had succeeded and an SD card was detected. Check Catalog was not drawn while offline. The only explanation was one line of small hint text. | Fixed |
| 3 | Check Catalog was a separate, unstated step before anything could be downloaded. | Fixed: opening the download page fetches the list |
| 4 | Catalog and install failures shared one generic sentence each. | Fixed: network, server refusal, SD and verification failures are named |

Not established: which of these the reporter met. Their screen photo, SD card and Wi-Fi state are unknown.

## How to reproduce (before the fix)

1. Settings > Data & Maps > LOCAL MAPS > DOWNLOAD MAPS with Wi-Fi off: no Check Catalog and no Download button.
2. The same with Wi-Fi on: nothing to download until Check Catalog is pressed.

## Verification

- Host: map test suite (16/16) with a new assertion that a blocked Download tap shows its reason;
  `catalog_security/download_actions_test.cpp` covers each blocked reason.
- Tab5 (COM39): catalog check succeeds over Wi-Fi and the download page lists the one world pack, the
  world-only note and both buttons.
- Found on that Tab5: the card already held the pack with no local record, so Download failed. Now adopted.
- Not tested: a full 543 MB download, interrupted-download resume, and reboot persistence on hardware.

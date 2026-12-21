# POCSAG not decoding: field report and findings

## Report

On v0.7.0 a user in a French-speaking region received POCSAG text on a handheld receiver and saw no corresponding
message in OrcSDR: SINGLE mode, baud and polarity AUTO, same antenna, 173.550 MHz. The dongle model, gain, signal
level and location are not known. Nothing below has been confirmed against that user's signal.

## Defects found

| Defect | Affects the reported setup (AUTO)? |
| --- | --- |
| Text sent on function 0 was always rendered as digits. Some networks send text there. | Possibly |
| The pager inherited a manual tuner gain left by another screen. | Possibly, if another screen had set one |
| POLARITY NORMAL and INVERT were swapped against ITU-R M.584, so forced NORMAL heard nothing. | No |

## Limits found, not changed

- A neighbour 12.5 kHz away and 20 dB stronger blocks reception completely (the channel filter passes about
  +/-10 kHz). At 25 kHz spacing a neighbour 40 dB stronger is rejected.
- National characters are off by default: set CHARSET on the SIGNAL tab (FR, DE, SE, DK). On US, French NF Z 62-010
  text shows é, è, à, ç, ù as `{ } @ \ |`.
- WATCH holds at most 8 frequencies. FIND PAGERS reads a longer list from `/orcsdr/pocsag_scan.cfg`; it visits one
  channel at a time, so a page sent on another channel is missed.

## Channel list supplied

16 frequencies in 173.5 to 173.9, 169.2 to 169.4 and 85.9 to 86.5 MHz. Not every one is known to carry POCSAG.

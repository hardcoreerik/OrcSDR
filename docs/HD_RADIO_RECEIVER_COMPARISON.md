# FM HD Radio lock with an RTL-SDR

Research snapshot, 2026-12-13. Use **nrsc5** as the desktop reference. I found no controlled comparison showing faster acquisition or fewer dropouts with stock SDRangel or SDR++. No receivers were tested here.

## What actually decodes HD

- [SDRangel Broadcast FM](https://github.com/f4exb/sdrangel/blob/7b1fc33f03cf059ac8d21c9d8a952fc2a6a3beba/plugins/channelrx/demodbfm/readme.md) and [SDR++ WFM](https://github.com/AlexandreRouma/SDRPlusPlus/blob/349e0591df8f5c080553390b57020314ff0926fc/decoder_modules/radio/src/demodulators/wfm.h) support analog FM and RDS. Neither upstream tree showed a named NRSC-5 or HD Radio module. Stereo pilot or RDS lock says nothing conclusive about HD synchronization. This check excludes private builds, forks and external decoders.
- [theori-io/nrsc5](https://github.com/theori-io/nrsc5) accepts live RTL-SDR and recorded I/Q. Its [event interface](https://github.com/theori-io/nrsc5/blob/1455dfc4514d84af89c35b64f7d4c4b27c8d4775/include/nrsc5.h) separates sync, lost sync, modulation error ratio (MER), bit error ratio and audio. An [RTL-SDR listener](https://www.reddit.com/r/RTLSDR/comments/mrtn3v) reports receiving HD with nrsc5. This establishes feasibility only.
- [NRSC5 Studio](https://github.com/LTCAshraven/nrsc5-studio) wraps nrsc5 and reports adjusting hardware gain using sideband MER. Test this separately on live RF. Gain cannot repair clipping in recorded samples, and MER may be unavailable before acquisition. Disable analog fallback when judging digital continuity.
- [nrsc5-dui](https://github.com/markjfine/nrsc5-dui) drives the nrsc5 program. The third-party [SDR# plugin](https://github.com/tuxcator/SDRSharp-NRSC5-Plugin) feeds complex samples to libnrsc5. SDR# is a separate host from SDR++. Record the bundled decoder revision before comparing wrappers.

## Receiver design findings

Upstream [FM synchronization](https://github.com/theori-io/nrsc5/blob/master/src/sync.c) tracks reference phase per carrier, checks block numbers and service mode by majority, estimates timing error and weights soft decisions independently for each sideband. Its [acquisition stage](https://github.com/theori-io/nrsc5/blob/master/src/acquire.c) uses tracking feedback after fine sync. This makes a stronger reference peak only one part of reception. On COM17 cycle 14, 34 of 36 windows agreed on bin and phase despite asymmetric reference quality. Cycle 15 often reached sync but did not sustain complete audio frames. Test per-side confidence and short fades separately, measuring frame acceptance and timing cost.

## Standard versus local policy

[NRSC-5-E FM Layer 1, 1011s rev H, Table 11-1](https://www.nrscstandards.org/standards-and-guidelines/documents/standards/nrsc-5-e/NRSC-5-E_reference_documents.pdf#page=129)
and [its continuation](https://www.nrscstandards.org/standards-and-guidelines/documents/standards/nrsc-5-e/NRSC-5-E_reference_documents.pdf#page=130)
distinguish fixed sync bits, reference identity, service mode, block number
and parity. The block number advances modulo 16 every 32 symbols. The parity
check includes Reserved1. Our current primary-profile check assumes that
bit is zero and the pilot sign generator assumes a particular mode. Verify
these assumptions before extending compatibility. Test a per-reference
identity and service-mode check against synthetic corrupted sequences.
The 0.40 score, two-window agreement and two-window holdover are local
receiver policies. A predicted window is never evidence of a valid decode.
This is a targeted table review, not a conformance assessment.

## A fair test for Tab5

Live acceptance requires the Tab5 alone with no recordings, PC decoder, or fallback counted as digital audio. For separate host regression only, an existing authorized fixture or generated waveform can drive both decoders with documented sample conversion. Compare sample time to first sync, first valid digital payload, percentage synchronized and losses per minute. Count failed acquisitions too. Track lower and upper MER separately. A desktop success on the same samples warrants checking Tab5 conversion, timing and dropped blocks. If both fail, first verify station HD service, FM antenna, sideband interference and overload. For live gain comparisons hold antenna, tuner and station fixed and alternate manual and automatic settings.

## Provenance

Independent research only. No code, binaries, tables or captures imported. [SDRangel](https://github.com/f4exb/sdrangel), [SDR++](https://github.com/AlexandreRouma/SDRPlusPlus) and [nrsc5-dui](https://github.com/markjfine/nrsc5-dui) list GPLv3. [nrsc5](https://github.com/theori-io/nrsc5/blob/master/LICENSE) and the [SDR# plugin](https://github.com/tuxcator/SDRSharp-NRSC5-Plugin/blob/main/LICENSE) specify GPLv3 or later. [Studio](https://github.com/LTCAshraven/nrsc5-studio) lists MIT and GPLv3. Check each component and codec separately before redistribution.
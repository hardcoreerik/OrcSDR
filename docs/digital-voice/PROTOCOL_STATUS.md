# Digital Voice protocol status — 2026-11-29

| Protocol | Research | Decoder | Sandbox verified | Real-RF verified | Scanner integrated | Open issues |
|---|---|---|---|---|---|---|
| DMR | Existing | Yes | Existing foundation host suites pass | Existing Tab5 evidence in changelog | Yes | Repeat device acceptance after future changes |
| NXDN48/96 | Existing | Yes | Existing foundation host suites pass | Existing system evidence; not repeated in this session | Yes | Controlled 8.2 kHz filter margin sweep |
| P25 Phase 1 | Core extracted; Tab5 adapter remains app-owned | Yes | Release + ASan/UBSan core, IQ fixture, config, action and serial tests pass | Existing Tab5 acceptance is documented in P25_PHASE2_WORKPHASE; not repeated this session | Standalone P25 dashboard; not Digital Voice scanner | Tab5 CPU/PSRAM/flash profiling and live RF reacceptance; Phase II payload/MAC/audio remain incomplete |
| YSF | Existing metadata/FICH hard-bit core | Metadata only; IQ frontend absent | Component CTest 1/1 pass | No | No | Independent vectors and C4FM IQ frontend |
| D-STAR | Existing metadata/header hard-bit core | Metadata only; IQ frontend absent | Component CTest 1/1 pass | No | No | Genuine bitstream validation and GMSK IQ frontend |
| TETRA | Partial | No | No | No | No | Wider channelizer profile and standards vectors |
| dPMR | Partial | No | No | No | No | Pin ETSI editions/clauses and build vectors |
| EDACS | Not complete | No | No | No | No | Prove local relevance and authoritative sources |
| ProVoice | Not complete | No | No | No | No | Codec licensing and authoritative source |

Hard-bit component tests are not IQ/RF verification. Do not advertise Tab5 protocol support until genuine IQ and on-device acceptance pass.

# Digital Voice protocol status — 2026-11-29

| Protocol | Research | Decoder | Sandbox verified | Real-RF verified | Scanner integrated | Open issues |
|---|---|---|---|---|---|---|
| DMR | Existing | Yes | Existing foundation host suites pass | Existing Tab5 evidence in changelog | Yes | Repeat device acceptance after future changes |
| NXDN48/96 | Existing | Yes | Existing foundation host suites pass | Existing system evidence; not repeated in this session | Yes | Controlled 8.2 kHz filter margin sweep |
| P25 Phase 1 | Partial | Native app receiver exists | Not tested in this session | Not established in this session | No | Extract component, parity tests, adapt event/mask/discovery |
| YSF | Existing metadata/FICH hard-bit core | Metadata only; IQ frontend absent | Component CTest 1/1 pass | No | No | Independent vectors and C4FM IQ frontend |
| D-STAR | Existing metadata/header hard-bit core | Metadata only; IQ frontend absent | Component CTest 1/1 pass | No | No | Genuine bitstream validation and GMSK IQ frontend |
| TETRA | Partial | No | No | No | No | Wider channelizer profile and standards vectors |
| dPMR | Partial | No | No | No | No | Pin ETSI editions/clauses and build vectors |
| EDACS | Not complete | No | No | No | No | Prove local relevance and authoritative sources |
| ProVoice | Not complete | No | No | No | No | Codec licensing and authoritative source |

Hard-bit component tests are not IQ/RF verification. Do not advertise Tab5 protocol support until genuine IQ and on-device acceptance pass.

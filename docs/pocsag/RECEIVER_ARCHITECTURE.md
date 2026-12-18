# Pager receiver architecture

| Stage | Where | Notes |
| --- | --- | --- |
| Tuner | esp-rtl-sdr | 960 kS/s CU8. Opening the pager sets the tuner's automatic gain. |
| DC removal, decimation | `pocsag_decoder_core.cpp` | 5:1 boxcar to 192 kS/s. |
| Two discriminator paths | same | A wide path, and a narrow path behind an 85-tap channel filter (about +/-10 kHz). |
| Candidates | same | 512, 1200 and 2400 baud, each polarity, on both paths: 12 in all. Data-transition timing. |
| Sync and codewords | same | Frame sync, BCH(31,21) and parity; a single missed batch sync is tolerated. |
| Message assembly | same | Function 1 and 2: format judged from the payload. Function 0: text if it reads as text, else digits. |
| Application layer | `core/pager_app_layer.cpp` | Classifies armoured, hex, encrypted and weather payloads. |
| Character set | `core/pager_charset.cpp` | Optional national variant, applied when a page is stored. |
| Screen, serial, SD log | `pocsag_dashboard.cpp`, `serial_pocsag.cpp`, `pocsag_store.cpp` | Latin-1 fonts are used only for text that needs them. |

Polarity follows ITU-R M.584: a 1 is the lower frequency, and that is called NORMAL.

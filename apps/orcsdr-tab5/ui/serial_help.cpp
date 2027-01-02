#include "serial_help.hpp"

#include <cstddef>
#include <cstring>

namespace orcsdr::serial_help {

namespace {

// One entry per output line, in order. The text is part of the serial API: scripts and the documentation quote it.
constexpr const char* kBeforeOrcDial[] = {
    "RTL_HELP_BEGIN",
    "RTL_SUPPORT REPORT            - read-only, copy/paste support report (no auth)",
    "RTL_STATUS                    - device connection info",
    "RTL_HOTPLUG_STATUS            - receiver replacement and resume state",
    "RTL_ADSB STATUS               - ADS-B stream, queue and decoder counters",
    "RTL_DRIVER STATUS|SELF_CHECK  - driver capabilities, shadows and stream metrics",
    "RTL_DRIVER OFFSET ON|OFF     - hardware center correction, radio stopped; default ON when supported",
    "RTL_DRIVER GAINMODE AUTO|MANUAL | GAIN <-10..496> | RTLAGC ON|OFF | BIAS ON|OFF (auth)",
    "RTL_HEALTH                    - heap, task and reset diagnostics",
    "RTL_SD_SELF_CHECK             - authenticated file semantics check",
    "RTL_SD_BENCH [4..64]          - authenticated temporary-file SD write benchmark",
    "RTL_SPLASH_GATE [ON|OFF]      - boot splash waits for the OrcSDR button (set: auth)",
    "RTL_RESET                     - authenticated software reset",
    "RTL_USB_SAFE_MODE_STATUS      - USB crash-guard state",
    "RTL_USB_SAFE_MODE_RESET CONFIRM - unplug receiver, then clear guard and restart (auth)",
    "RTL_SERIAL VERBOSITY [QUIET|NORMAL|DEBUG|TRACE] - query/set persistent logging (set auth)",
    "RTL_SCREEN_STATUS             - active screen ownership diagnostics",
    "RTL_UI_REGRESSION CHECK|RUN   - passive checks or Home->screen restore test",
    "RTL_UI STATUS                  - current screen/dashboard state",
    "RTL_UI OPEN <HOME|FM|AM|P25|ADSB|LORA|RF_LAB|WIFI_ANALYSIS|SETTINGS> - open dashboard (auth)",
    "RTL_LORA_DETECTOR STATUS|RELEARN|MODE <PREAMBLE|ENERGY> - LoRa burst detector (preamble dechirp default, energy legacy); floor, trigger, re-learns (RELEARN, MODE: auth)",
    "RTL_LORA_DECODER STATUS|SEARCH_PAD <1|4>|TIMING_BIAS <-4..4> - preamble search width (1 fast default, 4 legacy) and diagnostic timing shift (auth)",
    "RTL_IQ_RETRIEVE_END - release a retained manual capture so live detection resumes",
    "RTL_LORA_STATS [RESET] - LoRa events, decodes, failures, drops (RESET: auth)",
    "RTL_LORA_PLAN SET <region code|index> [slot] - choose Meshtastic region and slot (auth)",
    "RTL_LAB OPEN|CLOSE|STATUS|PAGE|GET|SET|ACTION|SELF_CHECK - RF Lab UI/control",
    "RTL_LAB REFERENCE|SNAPSHOT|RUN|RECIPE|RECORDS - RF Lab evidence workflow (mutations auth)",
    "RTL_UI ACTION <domain> <action> [value] - mirror FM/AM/CB/P25/LoRa/Settings touch action (auth)",
};

// Printed only by builds that include the OrcDial bridge.
constexpr const char* kOrcDial[] = {
    "RTL_ORCDIAL_STATUS | RTL_ORCDIAL_PAIR START/CANCEL/CONFIRM <code> | RTL_ORCDIAL_CONNECT | RTL_ORCDIAL_DISCONNECT | RTL_ORCDIAL_FORGET",
    "RTL_ORCDIAL_PROBE - alias for read-only OrcDial status",
    "RTL_ORCDIAL_C6_UPDATE CONFIRM - install paired accessory C6 image (auth)",
};

constexpr const char* kAfterOrcDial[] = {
    "RTL_UI ACTION LORA DETAILS|FILTER|EXPORT|CLEAR - Traffic toolbar actions (auth)",
    "RTL_WIFI_STATUS|C6_STATUS|COEX_STATUS|SCAN|RESULTS|PROFILES - Wi-Fi and radio coexistence state",
    "RTL_WIFI_CHANNEL - actual C6 primary channel and associated network",
    "RTL_WIFI_C6_UPDATE CONFIRM - authenticated explicit in-app C6 update",
    "RTL_WIFI_CONNECT_SAVED [PAUSE]|DISCONNECT - connect profile 0 with a temporary SDR pause",
    "SET_WIFI <ssid_hex> <pass_hex> <hmac> - signed slot-0 provisioning (auth)",
    "RTL_TUNE <BAND> <HZ>           - tune band+freq (auth) BAND=FM|AM|WX|CB|LORA|BROWSE|ADSB|P25",
    "RTL_FREQ                       - query current band/frequency/mode",
    "RTL_FREQ <HZ>                  - hot-retune within current band (auth)",
    "RTL_VOLUME                     - query current volume",
    "RTL_VOLUME <0-32>              - set volume (auth)",
    "RTL_SOUND                      - query audio-enabled state",
    "RTL_SOUND ON|OFF                - enable/disable audio+demod pipeline (no auth)",
    "RTL_AUDIO_TEST STATUS|TONE|FM|STOP - audio output validation (no auth)",
    "RTL_SIGNAL                     - signal dBFS, stereo lock, L/R levels",
    "RTL_PRESET_SCAN                - start FM band scan for presets (auth, FM only)",
    "RTL_PRESET_LIST                - list current FM presets",
    "RTL_PRESET_TUNE <n>            - tune to preset n, 1-based (auth, FM only)",
    "RTL_RDS_STATUS                 - on-demand RDS Stage1/2 diagnostic dump",
    "RTL_RDS_CAPTURE_START/STOP/STATUS - capture FM MPX to SD for replay",
    "RTL_RDS_REPLAY <path.s16>       - replay captured MPX while radio is stopped",
    "RTL_P25_STATUS                 - profile, decoder, voice and memory diagnostics",
    "RTL_P25_PHASE2_STATUS          - TDMA grant mapping and burst-sync diagnostics",
    "RTL_P25_PHASE2_TRACE ON|OFF    - authenticated one-call transport probe",
    "RTL_P25_PROFILE_LIST           - list installed P25 system profiles",
    "RTL_P25_PROFILE_SELECT <id>    - select a P25 system profile (auth)",
    "RTL_P25_PROFILE_IMPORT <path> <id> - import and select a profile (auth)",
    "RTL_P25_PROFILE_EXPORT <id> <path> - export a profile (auth)",
    "RTL_P25_PROFILE_RENAME <id> <name> - rename a profile (auth)",
    "RTL_P25_PROFILE_DELETE <id> CONFIRM - delete a profile (auth)",
    "RTL_P25_MODULATION [AUTO|C4FM|CQPSK] - query/set Phase I demodulator (set auth)",
    "RTL_P25_ENCRYPTION_STATUS      - last LDU2 encryption and mute/return counters",
    "RTL_P25_SCAN                   - survey configured control-channel candidates (auth)",
    "RTL_P25_IQ_START|STOP|STATUS   - bounded control-channel IQ capture (mutations auth)",
    "RTL_IQ_DIAG_START <transition>|STATUS - one-second pre-DSP CU8 capture (start auth)",
    "RTL_P25_REPLAY <path.orciq>    - replay a stopped-radio P25 capture (auth)",
    "RTL_LORA_REPLAY_*              - replay host IQ from PSRAM (auth, stopped)",
    "RTL_REC_START/STOP/STATUS/SAVE - audio capture-to-WAV control",
    "HUNT_STATUS|PAGE <page> [0-5]|STEP <+|-> - Signal Hunt state, page and frequency step",
    "HUNT_REC|STOP|SHOT             - Signal Hunt raw IQ to SD; screen dump",
    "RTL_TOOL [RADIO|SCOPE|CAPTURE] - query/switch active tool tab",
    "RTL_CAPTURE|RTL_LISTEN [FM|AM|WX|LORA] - one-shot/continuous band capture (auth)",
    "RTL_STOP                       - stop active capture (auth)",
    "RTL_WEB                        - query LAN web console",
    "RTL_WEB ON|OFF                 - enable LAN read-only console (auth)",
    "RTL_WEB_STATUS                 - enabled/listening/url",
    "RTL_WEB_AUDIO_STATUS           - sample-count diagnostics for WebUI audio",
    "RTL_CATALOG_STATUS|LIST        - signed catalog and pack state",
    "RTL_CATALOG_FETCH              - fetch+verify signed catalog (Wi-Fi required)",
    "RTL_CATALOG_INSTALL <id>       - fetch+verify+activate data/map pack",
    "RTL_CATALOG_REMOVE <id> CONFIRM - remove installed pack (SD only)",
    "RTL_CATALOG packs: faa_aircraft|faa_aviation|noaa_weather|fcc_broadcast",
    "RTL_LOCATION STATUS|IP|LOOKUP <zip/address>|CONFIRM - resolve and save receiver location",
    "RTL_MAP HELP - named setup, picker, labels, pack and download controls (mutations require auth)",
    "RTL_ADSB_RANGE [10|25|50|100] - query/set map radius in nautical miles (set requires auth)",
    "RTL_LORA_MAP HELP - map pan/zoom, receiver/node centering and follow (mutations require auth)",
    "ORC_RTC_STATUS                 - trusted hardware UTC clock status",
    "ORC_RTC_SET <unix_utc>         - establish hardware UTC clock (auth)",
    "ORC_TZ_SET <minutes>           - UTC offset in minutes east of UTC, -720..840 (auth)",
    "SD_LIST/SD_GET_*/SD_PUT_*      - SD card file transfer (see copy_to_tab5_sd.ps1)",
    "RTL_HELP_END",
};

template <size_t N>
void write_all(const Hooks& hooks, const char* const (&lines)[N]) {
  for (const char* line : lines) hooks.write_line(line);
}

}  // namespace

bool handle_command(const char* command, bool authenticated, const Hooks& hooks) {
  (void)authenticated;   // the listing is public, as it was in the dispatcher
  if (strcmp(command, "RTL_HELP") == 0) {
    if (hooks.write_line == nullptr) return true;
    write_all(hooks, kBeforeOrcDial);
    if (hooks.orcdial) write_all(hooks, kOrcDial);
    write_all(hooks, kAfterOrcDial);
    return true;
  }
  return false;
}

}  // namespace orcsdr::serial_help

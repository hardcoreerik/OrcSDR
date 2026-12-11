#pragma once
// Where OrcSDR keeps the files it creates one at a time (recordings, captures, logs, screenshots). Settings and single
// fixed-name files stay in /orcsdr. Files an older version wrote straight into /orcsdr are left where they are.

namespace orcsdr::sd_layout {

inline constexpr char kRoot[] = "/orcsdr";
inline constexpr char kRecordings[] = "/orcsdr/recordings";    // rec_*.wav, dmr_*.wav
inline constexpr char kCaptures[] = "/orcsdr/captures";        // cap_*, iq_*.orciq, dviq_*.cu8
inline constexpr char kLogs[] = "/orcsdr/logs";                // dv_log_*, dv_cand_*, lora_NNN.csv
inline constexpr char kScreenshots[] = "/orcsdr/screenshots";  // *.bmp

}  // namespace orcsdr::sd_layout

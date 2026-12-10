#pragma once
// Where OrcSDR keeps the files it creates one at a time (recordings, captures, logs, screenshots), and how the ones an
// older version left loose in /orcsdr are moved there. Settings and single fixed-name files stay in /orcsdr.
// Pure logic: host-tested in tests/sd_layout_tests.cpp. The background task is sd_layout_task.cpp.
#include <cstddef>

namespace orcsdr::sd_layout {

inline constexpr char kRoot[] = "/orcsdr";
inline constexpr char kRecordings[] = "/orcsdr/recordings";    // rec_*.wav, dmr_*.wav
inline constexpr char kCaptures[] = "/orcsdr/captures";        // cap_*, iq_*.orciq, dviq_*.cu8
inline constexpr char kLogs[] = "/orcsdr/logs";                // dv_log_*, dv_cand_*, lora_NNN.csv
inline constexpr char kScreenshots[] = "/orcsdr/screenshots";  // *.bmp
inline constexpr const char* kFolders[] = {kRecordings, kCaptures, kLogs, kScreenshots};

// The folder a file named `name` (no directory part) belongs in, or nullptr when it stays where it is. Only names
// OrcSDR itself gives are matched, so a file someone else put on the card is left alone.
const char* folder_for(const char* name);

// 0 on success, otherwise an errno value.
struct Ops {
  int (*make_dir)(const char* path, void* context) = nullptr;                  // an existing directory is success
  int (*rename)(const char* from, const char* to, void* context) = nullptr;    // must not replace: EEXIST if `to` is there
  void* context = nullptr;
};

enum class Move : unsigned char { moved, stays, failed };

// Moves /orcsdr/<name> into its folder. A file already there under that name is never replaced: the moved one is
// numbered ("name-2.wav"). Nothing is copied or deleted, so a power cut leaves the file in one place or the other.
Move move_to_folder(const Ops& ops, const char* name);

// Firmware only (sd_layout_task.cpp): moves the loose files on a low-priority background task, one at a time, and
// waits while `busy` says a recording, capture, transfer or decoder is using the card. Safe to call more than once.
void start(bool (*busy)());

}  // namespace orcsdr::sd_layout

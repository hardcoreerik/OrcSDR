#pragma once
// Where OrcSDR keeps the files it creates one at a time (recordings, captures, logs, screenshots), and how the ones an
// older version left loose in /orcsdr are moved there. Settings and single fixed-name files stay in /orcsdr.
// Pure logic: host-tested in tests/sd_layout_tests.cpp. The background task is sd_layout_task.cpp.
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace orcsdr::sd_layout {

inline constexpr char kRoot[] = "/orcsdr";
inline constexpr char kRecordings[] = "/orcsdr/recordings";    // rec_*.wav, dmr_*.wav
inline constexpr char kCaptures[] = "/orcsdr/captures";        // cap_*, iq_*.orciq, dviq_*.cu8
inline constexpr char kLogs[] = "/orcsdr/logs";                // dv_log_*, dv_cand_*, lora_NNN.csv
inline constexpr char kScreenshots[] = "/orcsdr/screenshots";  // *.bmp (written there already; none are moved)

// Held for each move, and by SD_LIST for its whole walk so a file cannot be listed in two places.
inline std::mutex g_move_mutex;

// Nothing moves while this is set (and not before the main loop has published once).
inline std::atomic<bool> g_card_busy{true};
inline void publish_busy(bool busy) { g_card_busy.store(busy); }  // main loop, each pass

// Main loop, before opening a file that may be a loose one: FatFs must not rename a file that is open
// (CONFIG_FATFS_FS_LOCK is 0). Waits for a move in progress, then holds the task off until the next publish_busy(),
// whose own checks cover a file that stays open.
inline void claim_card() {
  const std::lock_guard<std::mutex> hold(g_move_mutex);
  g_card_busy.store(true);
}

// The task's side: runs `move` unless the card is wanted. False means nothing was done; try again later.
template <class Move>
bool move_unless_busy(Move move) {
  const std::lock_guard<std::mutex> hold(g_move_mutex);
  if (g_card_busy.load()) return false;
  move();
  return true;
}

// Whether a new file may not be called `path` (a file in one of the folders): taken there, or by a loose file of the
// same name that has yet to move. /orcsdr is looked at first: a move between the two looks is then seen by the second,
// and nothing makes new loose files.
template <class Exists>
bool name_taken(const char* path, Exists exists) {
  const char* slash = strrchr(path, '/');
  char loose[160];
  if (slash && snprintf(loose, sizeof(loose), "%s/%s", kRoot, slash + 1) < static_cast<int>(sizeof(loose)) &&
      exists(loose))
    return true;
  return exists(path);
}

// The folder a file named `name` (no directory part) belongs in, or nullptr when it stays where it is. Only names
// OrcSDR itself gives, in full, are matched, so a file someone else put on the card is left alone. A .bmp is never
// matched: a screenshot's name is whatever the caller asked for.
const char* folder_for(const char* name);

// 0 on success, otherwise an errno value.
struct Ops {
  int (*make_dir)(const char* path, void* context) = nullptr;                  // an existing directory is success
  int (*rename)(const char* from, const char* to, void* context) = nullptr;    // must not replace: EEXIST if `to` is there
  void* context = nullptr;
};

enum class Move : unsigned char { moved, stays, failed };

// Moves /orcsdr/<name> into its folder. A file already there under that name is never replaced: the moved one is
// numbered ("name-2.wav"). Nothing is copied or deleted. FAT has no atomic rename: a power cut in the middle of a move
// can leave the file listed under both names.
Move move_to_folder(const Ops& ops, const char* name);

// Firmware only (sd_layout_task.cpp): moves the loose files on a low-priority background task, one at a time. Call
// start() once a card is mounted (safe to call again). The task waits while the card is busy (above).
void start();

}  // namespace orcsdr::sd_layout

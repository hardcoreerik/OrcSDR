// Host tests for the SD folder rules (sd_layout.cpp): which loose files move, where, and that a move never replaces.
// Build with g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Iapps/orcsdr-tab5/ui, from the
// repository root: tests/sd_layout_tests.cpp apps/orcsdr-tab5/ui/sd_layout.cpp
#include <cerrno>
#include <cstdio>
#include <set>
#include <string>

#include "sd_layout.hpp"

namespace {
int failures = 0;
#define CHECK(condition) \
  do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

struct Card {
  std::set<std::string> files, folders;
  int make_dir_error = 0;
  int rename_error = 0;
};

int make_dir(const char* path, void* context) {
  Card& card = *static_cast<Card*>(context);
  if (card.make_dir_error) return card.make_dir_error;
  card.folders.insert(path);
  return 0;
}

int rename_file(const char* from, const char* to, void* context) {
  Card& card = *static_cast<Card*>(context);
  if (card.rename_error) return card.rename_error;
  if (!card.files.count(from)) return ENOENT;
  if (card.files.count(to)) return EEXIST;
  card.files.erase(from);
  card.files.insert(to);
  return 0;
}

bool goes(const char* name, const char* folder) {
  const char* got = orcsdr::sd_layout::folder_for(name);
  if (folder == nullptr) return got == nullptr;
  return got != nullptr && std::string(got) == folder;
}
}  // namespace

int main() {
  using namespace orcsdr::sd_layout;

  // One name of every kind the firmware gives (typed from the writers).
  CHECK(goes("rec_001_FM_96100000.wav", kRecordings));
  CHECK(goes("dmr_1795541906_ts1_4106008.wav", kRecordings));
  CHECK(goes("dmr_n3_ts2_4106011.wav", kRecordings));
  CHECK(goes("cap_1795000000_463250kHz_1536kSps_0000.cu8", kCaptures));
  CHECK(goes("cap_1795000000_463250kHz_1536kSps.json", kCaptures));
  CHECK(goes("dviq_1795541906_152157.cu8", kCaptures));
  CHECK(goes("iq_001_906875000_sf11_bw250000.orciq", kCaptures));
  CHECK(goes("iq_002_p25_30000000.orciq", kCaptures));
  CHECK(goes("dv_log_1795500000_0000.jsonl", kLogs));
  CHECK(goes("dv_log_n62000_0000.jsonl", kLogs));
  CHECK(goes("dv_cand_1795500000.csv", kLogs));
  CHECK(goes("lora_001.csv", kLogs));

  // Settings, fixed-name files and anything someone else put there stay.
  for (const char* name : {"FM.cfg", "lora.cfg", "P25.cfg", "pocsag_channels.csv", "pocsag_capcodes.csv",
                           "pocsag_verified.csv", "lora_packets_v2.csv", "dv_picked.csv", "dv_last_heard.tsv",
                           "dv_discovery.txt", "p25-import.cfg", "adsb_aircraft.idx", "rec_notes.wav",
                           "my_song.wav", "capture.json",
                           "rec_1_notes.wav", "lora_1_budget.csv", "fm-listen.bmp", "photo.bmp", "cap_1_2.json", "iq_1_x.orciq",
                           "lora_1.csv", "lora_01.csv", "rec_1_FM_1.wav", "iq_1_p25_30000000.orciq", "iq_01_906875000_sf11_bw250000.orciq", "cap_1.txt", "dmr_1.wav", "rec_001.wav.part", ".wav", ""})
    CHECK(goes(name, nullptr));
  CHECK(goes(nullptr, nullptr));

  // A new file avoids the name of a loose one that has not moved yet, as well as one already in the folder.
  std::set<std::string> there = {"/orcsdr/lora_001.csv", "/orcsdr/logs/lora_002.csv"};
  const auto exists = [&](const char* p) { return there.count(p) > 0; };
  CHECK(name_taken("/orcsdr/logs/lora_001.csv", exists));
  CHECK(name_taken("/orcsdr/logs/lora_002.csv", exists));
  CHECK(!name_taken("/orcsdr/logs/lora_003.csv", exists));

  // Nothing moves before the first publish, while the card is wanted, or after a claim until the next publish.
  int ran = 0;
  const auto move = [&] { ++ran; };
  CHECK(!move_unless_busy(move));
  publish_busy(false);
  CHECK(move_unless_busy(move));
  claim_card();
  CHECK(!move_unless_busy(move));
  publish_busy(true);
  CHECK(!move_unless_busy(move));
  publish_busy(false);
  CHECK(move_unless_busy(move));
  CHECK(ran == 2);

  Card card;
  Ops ops{make_dir, rename_file, &card};
  card.files = {"/orcsdr/rec_001_FM_1.wav", "/orcsdr/FM.cfg"};
  CHECK(move_to_folder(ops, "rec_001_FM_1.wav") == Move::moved);
  CHECK(card.folders.count(kRecordings) == 1);
  CHECK(card.files.count("/orcsdr/recordings/rec_001_FM_1.wav") == 1);
  CHECK(card.files.count("/orcsdr/rec_001_FM_1.wav") == 0);
  CHECK(move_to_folder(ops, "FM.cfg") == Move::stays);
  CHECK(card.files.count("/orcsdr/FM.cfg") == 1);

  // A newer file already holds the name: both are kept.
  card.files.insert("/orcsdr/rec_001_FM_1.wav");
  CHECK(move_to_folder(ops, "rec_001_FM_1.wav") == Move::moved);
  CHECK(card.files.count("/orcsdr/recordings/rec_001_FM_1.wav") == 1);
  CHECK(card.files.count("/orcsdr/recordings/rec_001_FM_1-2.wav") == 1);

  // Every number taken: the file stays where it is.
  for (int n = 3; n <= 9; ++n) card.files.insert("/orcsdr/recordings/rec_001_FM_1-" + std::to_string(n) + ".wav");
  card.files.insert("/orcsdr/rec_001_FM_1.wav");
  CHECK(move_to_folder(ops, "rec_001_FM_1.wav") == Move::stays);
  CHECK(card.files.count("/orcsdr/rec_001_FM_1.wav") == 1);

  card.files.insert("/orcsdr/lora_001.csv");
  card.rename_error = EIO;
  CHECK(move_to_folder(ops, "lora_001.csv") == Move::failed);
  card.rename_error = 0;
  card.make_dir_error = EIO;
  CHECK(move_to_folder(ops, "lora_001.csv") == Move::failed);
  CHECK(card.files.count("/orcsdr/lora_001.csv") == 1);

  if (failures == 0) std::printf("sd_layout: all checks passed\n");
  return failures == 0 ? 0 : 1;
}

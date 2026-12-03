#pragma once

#include <cstdint>

#include "orcsdr_storage.hpp"

namespace orcsdr::catalog {

constexpr uint8_t kBuiltInPackCount = 5;
constexpr uint8_t kPackCount = 16;
// Keep historical signed-catalog slot numbering without offering ORCMAP1 maps.
constexpr uint8_t kRetiredLegacyMapIndex = 4;

enum class Operation : uint8_t { none, check, check_install, install, remove };

struct PackView {
  char id[20]{};
  char title[28]{};
  char version[16]{};
  char source_date[16]{};
  char status[24]{};
  uint32_t runtime_bytes = 0;
  uint32_t archive_bytes = 0;
  bool available = false;
  bool installed = false;
  bool update_available = false;
};

struct State {
  bool ready = false;
  bool busy = false;
  Operation operation = Operation::none;
  uint8_t pack_index = 0;
  uint8_t progress_percent = 0;
  char message[80]{};
  char catalog_date[16]{};
  PackView packs[kPackCount]{};
};

// The caller owns FS lifetime and must call only from normal application code,
// never USB/IQ/audio callbacks.
void begin(orcsdr::storage::FileSystem* filesystem, uint64_t free_bytes = 0);
void poll(bool wifi_connected);
// Deletes the catalog worker once it has finished. Call from normal application code; cheap when idle.
void reap();
bool request_check();
bool request_install(uint8_t pack_index);
// Fetch and verify the signed manifest, then install the selected pack in the
// same worker operation. Used by missing-data recovery so users do not need
// a separate "check catalog" step.
bool request_install_latest(uint8_t pack_index);
bool request_aviation_install();
bool request_remove(uint8_t pack_index);
State state();

}  // namespace orcsdr::catalog

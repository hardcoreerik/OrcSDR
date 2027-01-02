#pragma once
// Signal Hunter raw-IQ capture. The DSP task hands every CU8 block to offer(); offer() only copies (into a small
// snapshot for the spectrum, and into a PSRAM ring while recording). A low-priority task drains the ring to the SD
// card as a SigMF pair, /orcsdr/hunt/<name>.sigmf-data and .sigmf-meta.
//
// A clip no longer than the ring cannot lose samples however slow the card is. A longer one drops whole blocks when
// the card falls behind, and the drops are counted and reported. So are blocks the receiver lost before offer() saw them
// (Request::lost_blocks): a recording is unbroken only when dropped_blocks is 0.
#include <cstddef>
#include <cstdint>

namespace orcsdr::hunt_capture {

constexpr size_t kSnapshotBytes = 1024 * 2;  // 1024 IQ pairs

constexpr int kGainAuto = -32768;   // the tuner sets its own gain and its value is not known

enum class State : uint8_t { idle, recording, saving, done, failed };

struct Request {
  const char* slug = "";       // file name part, [a-z0-9-]
  uint32_t center_hz = 0;
  uint32_t sample_rate = 0;
  uint32_t seconds = 0;        // planned length
  uint32_t utc_epoch = 0;      // 0 when the clock is not set
  int gain_tenth_db = kGainAuto;
  uint32_t (*lost_blocks)() = nullptr;   // running count of blocks lost before offer(); called from the UI and writer tasks
};

struct Status {
  State state = State::idle;
  uint64_t captured_bytes = 0;  // accepted from the receiver
  uint64_t written_bytes = 0;   // on the card
  uint64_t target_bytes = 0;
  uint32_t dropped_blocks = 0;  // lost before or in offer(); final once the state is done or failed
  uint32_t sequence = 0;        // number of the current / last recording
  char path[96] = {};
  const char* error = "";
};

bool begin();                       // allocate the ring and the writer task; false without PSRAM
void end();                         // stops a recording and frees everything
size_t ring_bytes();
void offer(const uint8_t* cu8, size_t bytes);   // DSP task
bool snapshot(uint8_t* out);        // UI task: the latest kSnapshotBytes, false when nothing new
bool start(const Request& request, uint32_t sequence);
void stop();                        // end early; what is buffered is still written
Status status();
void acknowledge();                 // after done or failed
}  // namespace orcsdr::hunt_capture

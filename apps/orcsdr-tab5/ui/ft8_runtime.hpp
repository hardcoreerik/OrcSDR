#pragma once

#include "ft8_model.hpp"

#include <cstddef>
#include <cstdint>

namespace orcsdr::ft8_runtime {

// Firmware glue for the native receive-only decoder (docs/ft8/AUDIO_TAP_PROPOSAL.md, approved by the owner):
//   DSP task --offer_iq()--> audio tap (own state) --> PSRAM ring of 12 kS/s USB audio
//   low-priority task: at each UTC slot end copies the slot out of the ring, runs the native backend, delivers decodes.
// offer_iq() reads the raw CU8 block and never writes to it; it is called only while the FT8 screen owns the receiver, so
// with the feature off the existing demodulation and audio paths are untouched.

enum class State : uint8_t { stopped, waiting_clock, waiting_signal, listening, decoding, ready, error };

// Why the last start() call failed. `memory` means an allocation returned null (the PSRAM is full or too fragmented): the
// screen says so and offers FREE MEMORY instead of the old, misleading "decoder not bound".
enum class StartFailure : uint8_t { none, memory, backend };
struct StartReport {
  StartFailure failure = StartFailure::none;
  uint32_t requested_bytes = 0;    // the allocation that could not be satisfied (0 = unknown / not a memory failure)
  uint32_t psram_free = 0;         // PSRAM state at the moment of the failure
  uint32_t psram_largest = 0;
  uint32_t failures = 0;           // failed start() calls since boot
};
StartReport last_start_report();

struct Status {
  State state = State::stopped;
  bool tap_running = false;
  uint32_t input_rate_hz = 0;
  uint64_t tap_blocks = 0;
  uint64_t ring_samples = 0;       // total 12 kS/s samples written
  uint32_t slots_decoded = 0;
  uint32_t slots_skipped_incomplete = 0;
  uint32_t last_slot_decodes = 0;
  uint32_t last_decode_ms = 0;     // wall time of the last backend run
  uint32_t last_spectral_ms = 0;
  uint32_t last_refine_ms = 0;
  uint32_t last_gate_ms = 0;
  uint32_t max_block_us = 0;       // worst tap cost per IQ block
  uint32_t avg_block_us = 0;
  bool last_deadline_hit = false;
  uint16_t last_coarse = 0;
  uint16_t last_strong = 0;        // candidates with a clear sync score in the last slot
  orcsdr::ft8::DigitalMode mode = orcsdr::ft8::DigitalMode::ft8;
  bool headless = false;
  uint16_t cfg_k = 0;
  uint16_t cfg_gate = 0;
  uint8_t cfg_fine_rows = 4;
  uint32_t cfg_deadline_ms = 0;
  uint32_t slot_rms = 0;           // RMS of the last decoded slot's audio (int16 counts)
  uint32_t slot_peak = 0;
  uint32_t slot_clipped = 0;       // samples at full scale in that slot
  float dial_offset_hz = 0.0f;     // the offset the tap is applying
};

// JS8 receive diagnostics (receive only). Raw sync/tone evidence, never a message: the JS8 backend returns no decodes until the
// FEC, CRC and frame parser are accepted.
struct Js8Stats {
  bool attached = false;           // the JS8 backend has been allocated
  bool active = false;             // the runtime is in a JS8 mode
  uint32_t slots = 0;              // JS8 slots processed since start
  uint32_t total_ms = 0;
  uint32_t spectral_ms = 0;
  uint32_t search_ms = 0;
  uint32_t demod_ms = 0;
  uint16_t grid_rows = 0;
  uint16_t candidates = 0;
  uint16_t strong_candidates = 0;
  uint16_t raw_frames = 0;
  float best_sync_score = 0.0f;
  bool deadline_hit = false;
  uint32_t decodes = 0;            // verified messages (parity + CRC-12) in the last slot
  uint32_t decodes_total = 0;      // verified messages since start, over the same span as `slots`
};

struct Js8Raw {
  float audio_hz = 0.0f;
  int32_t dt_ms = 0;
  float sync_score = 0.0f;
  uint8_t sync_hits = 0;
  float mean_margin = 0.0f;
};

Js8Stats js8_stats();
// Copies up to `capacity` raw frames from the last JS8 slot (strongest sync first); returns how many.
size_t js8_raw(Js8Raw* out, size_t capacity);

using DecodeCallback = void (*)(const orcsdr::ft8::Decode& decode, void* context);

// Allocates the ring and backend (PSRAM) and starts the decoder task. `on_decode` runs on the decoder task.
using ClockValidFn = bool (*)();
// Where the dial frequency sits in the baseband, in Hz (dial minus the tuner's actual centre; positive = above it). The tuner
// steps coarsely, so this is rarely zero; the tap shifts its USB passband by it. Polled by the decoder task.
using DialOffsetFn = float (*)();
bool start(orcsdr::ft8::DigitalMode mode, DecodeCallback on_decode, void* context, ClockValidFn clock_valid, DialOffsetFn dial_offset);
void stop();
// Deletes the decoder and waterfall tasks once they have finished. Call from normal application code (never from those tasks);
// cheap when there is nothing to do.
void reap();
// Frees the stopped decoder's buffers, a second or more after it stopped; start() takes them again. Call from the task that calls start().
void return_idle_memory();
// The FT8 screen calls this on every refresh. When it has not been called for several seconds the screen is gone and the
// runtime stops itself, so leaving the screen never needs an explicit hook.
void touch();
bool active();
bool set_mode(orcsdr::ft8::DigitalMode mode);
// Called from the DSP task for every raw block while active. `retuned` forces a tap reset and marks a discontinuity.
void offer_iq(const uint8_t* iq, size_t bytes, uint32_t sample_rate_hz);
// Call on tune, band, gain or rate changes: the audio is no longer contiguous, so the slot in progress is skipped.
void note_discontinuity();
// Publish the requested RF context with a retune. The audio task latches it at the next discontinuity.
void set_radio_context(uint8_t band_index, uint32_t dial_hz);
uint32_t requested_dial_hz();
Status status();

// Wide time search (FT8 only): each slot is cut with 3 s of audio before and after it, so stations still decode while the clock is
// seconds off. It delays each decode by 3 s and costs more decode time, so it is meant for a clock that is not known to be right.
void set_wide_search(bool wide);
// Our clock error as the decoded stations see it (median DT over the last few slots): positive = our clock is fast.
struct DtReport {
  bool valid = false;
  int32_t error_ms = 0;
  uint16_t stations = 0;
  bool wide = false;       // the last slot was cut with the wide window
};
DtReport dt_report();
// WWV tick measurement (bench command FT8 WWV): the decoder task feeds the audio ring to the WWV detector (wwv_tick) instead of decoding slots.
// The receiver must already be tuned 1 kHz below the WWV carrier. `phase` 0 = idle, 1 = measuring, 2 = finished (the fields are valid).
struct WwvReport {
  uint8_t phase = 0;
  uint32_t seconds = 0;          // whole seconds of audio folded so far
  bool carrier_found = false;
  float carrier_hz = 0.0f;
  float carrier_snr_db = 0.0f;
  bool ticks = false;
  float tick_stream_ms = 0.0f;   // where the tick starts inside the audio stream's second
  float tick_wall_ms = 0.0f;     // where it falls inside the Tab5's wall-clock second (0..999.99): the clock reading at the tick
  float peak_z = 0.0f;
  bool halves_agree = false;
  float even_ms = 0.0f;
  float odd_ms = 0.0f;
  uint8_t note = 0;              // 0 ok, 1 stopped, 2 no carrier, 3 audio interrupted, 4 timed out
};
bool wwv_start(uint32_t seconds);   // false if the decoder is not running, a measurement is under way, or `seconds` is outside 20..240
void wwv_stop();
WwvReport wwv_report();
// The correction (ms to add to the clock) the decoded stations ask for; true once per request. The application decides whether to apply it.
bool take_clock_step(int32_t* delta_ms);
// Tell the runtime the wall clock was stepped by `delta_ms` so the slot schedule and the DT evidence restart.
void clock_stepped(int32_t delta_ms);
// The clock was set by hand (or disturbed on purpose): drop a queued correction, restart the evidence and void a WWV measurement.
void clock_changed();

// A live waterfall of the tap's audio, 200-3000 Hz at 6.25 Hz per bin (one 1920-point FFT every 150 ms, each row normalised to its own
// median so it adapts to any noise floor). Rows are 0-255 (8 counts per dB above the median plus 3 dB, so noise stays dark). Display only: it never feeds the decoder.
constexpr size_t kWaterfallRows = 112;
constexpr size_t kWaterfallBins = 449;
struct WaterfallView {
  const uint8_t* data = nullptr;   // kWaterfallRows x kWaterfallBins, circular
  uint32_t sequence = 0;           // rows produced so far; the newest row is (sequence - 1) % kWaterfallRows
};
WaterfallView waterfall();

// Test path: load a recording (12 kS/s mono) into a PSRAM buffer, then have the decoder task run it through the real decoder as one slot
// of the given mode. Results are printed (ORC_FT8_INJECT_*) and not added to the decode list. Needs the runtime running.
bool inject_begin(size_t samples);
bool inject_write(size_t offset, const int16_t* data, size_t count);
bool inject_run(orcsdr::ft8::DigitalMode mode);
// Samples written since inject_begin() and the CRC-32 of the loaded recording, so a host can confirm every line arrived.
size_t inject_written();
uint32_t inject_crc32();

// Runs with no FT8 screen (scripting): the runtime stays alive without touch() calls until set_headless(false).
void set_headless(bool headless);
// Decoder tunables, applied from the next slot. `k` = coarse candidates refined, `gate` = candidates sent through the FEC gates, `fine_rows` = fine-grid rows per symbol (4 or 8).
bool set_config(uint16_t k, uint16_t gate, uint8_t fine_rows, uint32_t deadline_ms);
// The audio of the slot most recently decoded (12 kS/s mono), for saving to storage. False if none yet.
bool last_slot_audio(const int16_t** samples, size_t* count, uint64_t* slot_epoch_ms);
// Call when finished with the pointer from last_slot_audio(); until then the copy is not refreshed.
void release_slot_audio();

}  // namespace orcsdr::ft8_runtime

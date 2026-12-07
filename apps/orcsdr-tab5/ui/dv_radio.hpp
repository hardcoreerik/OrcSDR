#pragma once
// Digital Voice receive attachment. A READ-ONLY client of the existing receiver owner: it never opens the radio driver or
// USB. It asks for one 240 kS/s stream through Hooks (the same tune/release rules ACARS and AIS use), receives CU8 blocks from
// the DSP task, channelizes to 48 kS/s and runs the native DMR and NXDN48/96 decoders. Validated events cross to the UI
// task through a bounded single-producer ring; the UI never sees decoder internals.
//
//   DSP task --offer_iq()--> Channelizer 240k->48k --> bounded sample ring        (the DSP task never decodes)
//   worker   (own core)   --> DMR / NXDN48 / NXDN96 decoders --> event ring + atomics
//   UI task  --service() / pop_event() / status()
// Without a worker (host tests) the decoders run inline in offer_iq; the logic is identical.
//
// Continuity: a retune, a lost-sample counter movement or a >250 ms gap resets the channelizer and every decoder and bumps
// the epoch; no decoder ever bridges samples across it. Blocks at another rate are counted and refused, never resampled.
// Memory: all decoder state lives in PSRAM (the Tab5 internal boot pool is nearly full). Receive only.
#include <cstddef>
#include "dv_acq_gate.hpp"
#include <cstdint>

#include "digital_voice_dashboard_model.hpp"
#include "dv_iq_rec.hpp"

namespace orcsdr::dv_radio {

constexpr uint32_t kStreamRate = 240000;
constexpr int32_t kChannelOffsetHz = 60000;
constexpr uint8_t kMaskDmr = 1, kMaskNxdn48 = 2, kMaskNxdn96 = 4, kMaskAuto = 7;
constexpr uint8_t kMaskP25 = 8;        // P25 (the shared p25core receiver, see dv_p25.hpp). Not part of kMaskAuto: a scan entry or the user asks for it
constexpr uint8_t kMaskYsf = 16;       // System Fusion (dv_ysf.hpp). Not part of kMaskAuto: a plan entry or the user asks for it
constexpr uint8_t kMaskDstar = 32;     // D-STAR DV (dv_dstar.hpp). Not part of kMaskAuto: a plan entry or the user asks for it
constexpr uint8_t kMaskAll = 63;       // every decoder
struct P25Stats { uint64_t us = 0, samples = 0; };
P25Stats ysf_stats_time();             // time and 48 kS/s samples the System Fusion decoder has consumed since the stream started
P25Stats dstar_stats_time();           // the same for the D-STAR decoder
P25Stats p25_stats();                  // time and 48 kS/s samples the P25 decoder has consumed since the stream started
#if defined(ESP_PLATFORM)
uint32_t worker_stack_free_min();      // dv_radio_task.cpp: smallest free stack (bytes) the decode worker has seen
#endif

struct Hooks {
  bool (*device_ready)() = nullptr;
  bool (*tune)(uint32_t center_hz, uint32_t sample_rate) = nullptr;   // true = accepted
  void (*release)() = nullptr;
  uint32_t (*now_ms)() = nullptr;
  uint32_t (*micros)() = nullptr;
  uint64_t (*lost_samples)() = nullptr;                                // monotonic count of IQ samples lost upstream
  uint32_t (*utc_epoch)() = nullptr;                                   // wall-clock seconds for IQ file names, 0 = unknown
  // Optional decode worker on another core/thread. spawn runs fn(arg) until it returns; join waits for that return.
  bool (*spawn_worker)(void (*fn)(void*), void* arg) = nullptr;
  void (*join_worker)() = nullptr;
  void (*sleep_ms)(uint32_t ms) = nullptr;
  // Optional read-only tap on the raw 240 kS/s CU8 block, called on the DSP task after the continuity checks and before channelizing. It must be
  // non-blocking and allocation-free (the spectrum analyser copies the block and returns). epoch and channel_hz say which stream the block belongs to.
  void (*raw_iq_tap)(const uint8_t* cu8, size_t bytes, uint32_t epoch, uint32_t channel_hz) = nullptr;
  // Optional acquisition metadata of the block now being offered (dv_acq_gate.hpp). Where it is given, it alone decides which
  // blocks follow a retune; without it the pause and fixed-wait rule of dv_settle.hpp applies.
  bool (*block_info)(dv_acq::BlockInfo* out) = nullptr;
  bool (*guard_configured)() = nullptr;
  uint32_t (*applied_center)(uint32_t requested_hz) = nullptr;         // the centre as the receiver reports it
};
// ESP-IDF only (dv_radio_task.cpp): fills the three worker hooks with a PSRAM-stack FreeRTOS task pinned to core 0.
void fill_platform_hooks(Hooks& hooks);

enum class Link : uint8_t { stopped, no_memory, no_receiver, tuning, receiving, wrong_stream, stalled };
const char* link_name(Link link);

// One decoder event that met its protocol's own integrity gates. Field validity flags are explicit: 0 is a valid value.
struct Event {
  uint32_t seq = 0, t_ms = 0, frequency_hz = 0, epoch = 0;
  digital_voice_ui::Protocol protocol = digital_voice_ui::Protocol::unknown;
  digital_voice_ui::Evidence evidence = digital_voice_ui::Evidence::none;
  uint32_t source_id = 0, destination_id = 0;
  bool has_source = false, has_destination = false, group_call = false;
  uint8_t colour_code = 0, slot = 0, ran = 0, nxdn_rf_channel = 0;
  bool colour_code_valid = false, slot_valid = false, ran_valid = false, nxdn_rf_valid = false;
  bool replay = false;               // from a recorded file fed through begin_replay(), NOT from the radio
  // DMR burst detail for the data log (valid only for protocol == dmr; every field is what the decoder reported).
  bool has_data_type = false, late_entry = false, info_valid = false;
  uint8_t data_type = 0, flco = 0, feature_id = 0, service_options = 0;
  uint8_t info[12] = {};             // the 96 BPTC-decoded information bits of a data burst, MSB first
  // P25 (protocol p25_phase1 / p25_phase2), from the shared p25core receiver. Valid flags are explicit as above.
  bool nac_valid = false, p25_identity = false, encrypted = false, emergency = false;
  uint16_t nac = 0, sysid = 0;
  uint32_t wacn = 0;
  uint8_t rfss = 0, site = 0;
  uint32_t grant_hz = 0;             // a grant's voice channel (the event's frequency_hz stays the channel that was tuned)
  // System Fusion: the frame information channel and the callsigns, each from a CRC-valid block. Empty = not received.
  bool ysf_fich_valid = false;
  uint32_t ysf_fich_raw = 0;
  char ysf_source[11] = {}, ysf_destination[11] = {};
  // D-STAR: the callsigns of a radio header that passed its CRC.
  bool dstar_header_valid = false;
  char dstar_my[9] = {}, dstar_ur[9] = {}, dstar_rpt1[9] = {}, dstar_rpt2[9] = {};
};

struct Status {
  Link link = Link::stopped;
  bool running = false;
  uint32_t channel_hz = 0, epoch = 0;
  uint32_t blocks = 0, wrong_rate_blocks = 0, settle_skipped = 0, discontinuities = 0, loss_events = 0;
  uint32_t tune_calls = 0, tune_refused = 0;
  uint32_t events = 0, events_dropped = 0;
  uint32_t dmr_acquisitions = 0, dmr_identities = 0, dmr_events = 0;
  uint32_t nxdn48_frames = 0, nxdn48_sacch_valid = 0, nxdn96_frames = 0, nxdn96_sacch_valid = 0;
  uint32_t max_block_us = 0, avg_block_us = 0;
  uint32_t level_milli = 0;          // relative channel level x1000; NOT calibrated. Newest processed block, so after a tune it is an earlier channel's until visit_level_micro is set
  uint32_t visit_level_micro = 0;    // the same level x1000000, only once a block received since the last tune has been processed; 0 until then
  uint32_t visit_listen_ms = 0;      // IQ time of the blocks processed since the last tune; the 600 ms discard window and gaps do not count
  uint64_t samples_in = 0;
  uint32_t state_bytes = 0, alloc_failed_bytes = 0;
  uint32_t ring_pending = 0;         // 48 kS/s samples waiting for the worker
  uint32_t ring_fill_max = 0;        // high-water mark of ring_pending since start
  uint32_t ring_drops = 0;           // slices dropped because the worker fell behind (each forces a decoder reset)
  uint32_t worker_busy_permille = 0; // share of wall time the worker spent decoding since start (1000 = one full core)
  bool worker = false;
  bool replay = false;
  uint32_t verified_ms = 0;          // monotonic time of the newest verified event since the last tune, 0 = none
  uint32_t identity_ms = 0;          // newest identity-validated event or qualified voice group since the last tune, 0 = none
  bool candidate = false;            // sync-level activity seen since the last tune
  uint8_t candidate_mask = 0;        // protocol mask bits (kMask*) that saw sync-level activity since the last tune
  uint32_t voice_ms = 0;             // newest unverified voice (D-STAR joined without its header) since the last tune, 0 = none
  uint8_t mask = 0;
  bool metadata = false;             // this stream's blocks carry acquisition metadata
  bool landed = false;               // a usable block of the latest retune has arrived (only with metadata)
};

struct AcqStatus {
  bool metadata = false, landed = false;
  uint32_t expected_hz = 0, land_ms_last = 0, land_ms_avg = 0;
  dv_acq::Counts counts;
};
AcqStatus acq_status();

// Real DMR demodulator / FEC diagnostics published by the decode side for the LIVE monitor.
// Fields remain invalid (false) until produced by a locked DMR stream or verified burst.
struct SignalDiag {
  uint32_t epoch = 0;
  uint32_t updated_ms = 0;
  uint32_t symbol_seq = 0;
  bool dmr_locked = false;
  bool dev_valid = false;
  int32_t dev_tenths_hz = 0;        // outer +-3 4FSK deviation (3 * deviation_per_level_hz), tenths of Hz
  int32_t cfo_tenths_hz = 0;        // carrier frequency offset, tenths of Hz (valid when dev_valid)
  bool snr_valid = false;
  int32_t snr_tenths_db = 0;        // 4FSK slicer/constellation SNR (MER), tenths of dB
  bool ber_valid = false;
  int32_t ber_tenths_pct = 0;       // rolling pre-FEC BER from integrity-valid DMR data bursts (Golay20+BPTC), tenths of %
  uint32_t ber_updated_ms = 0;      // monotonic ms of last integrity-valid DMR data burst
  uint32_t dmr_crc_failures = 0;    // DMR bursts passing BPTC FEC but failing RS(12,9) or CRC-16
  uint32_t dmr_fec_corrected = 0;   // Golay(20,8)+BPTC(196,96) corrected bits on integrity-valid DMR bursts
  bool symbols_valid = false;
  bool disc_valid = false;          // true when symbols[] holds live raw FM discriminator samples (unlocked/low-signal/NXDN)
  int32_t disc_rms_tenths_hz = 0;   // live FM discriminator RMS deviation, tenths of Hz
  int32_t symbol_extent_hz = 0;
  uint8_t symbol_count = 0;
  int16_t symbols[96] = {};
  int16_t reference[4] = {};
};
SignalDiag signal_diag();

// ---- Native voice path (receive only). The worker qualifies BS voice superframes (privacy/identity/continuity gates in
// dmr::d1::CallManager) and queues them here for the voice audio task. Only CLEAR, positively identified groups arrive as
// kind==group; everything else is a notice. Single consumer.
enum class VoiceKind : uint8_t { group, flush, call_ended, protected_voice, unqualified };
constexpr size_t kVoicePayloadBytes = 162;      // 6 bursts x 27 bytes of over-the-air voice bits
constexpr size_t kVoiceC0SoftBytes = 216;       // 18 AMBE frames x 12 bytes (4-bit LLR magnitude per C0 bit)
struct VoiceMsg {
#if ORCSDR_NXDN_BENCH_VOICE
  uint8_t nxdn_words = 0;    // a single gate release, in wire order
  uint32_t stream_epoch = 0, listen_epoch = 0;
#endif
  VoiceKind kind = VoiceKind::flush;
  uint8_t slot = 0, colour_code = 0;
  bool group_call = false, new_call = false;
  uint16_t lost_superframes = 0;
  uint32_t source_id = 0, destination_id = 0;
  uint32_t call_serial = 0;                      // increments per call; stable within one call
  uint32_t t_ms = 0, frequency_hz = 0;
  uint8_t payload[kVoicePayloadBytes] = {};
  bool has_c0_soft = false;
  uint8_t c0_soft[kVoiceC0SoftBytes] = {};
};
struct VoiceStatus {
  uint32_t anchors = 0, groups_seen = 0, qualified = 0, protected_groups = 0, unqualified = 0;
  uint32_t calls_started = 0, calls_ended = 0, lost_superframes = 0;
  uint32_t emb_abandoned = 0, sync_abandoned = 0, embedded_lc_ok = 0, embedded_lc_bad = 0;
  uint32_t unknown_slot = 0, conflicting_identity = 0;
  uint32_t queue_drops = 0, queue_pending = 0, flushes = 0;
  uint8_t privacy[3] = {0, 0, 0};                // index = slot; 0 unknown, 1 clear, 2 protected
  bool active[3] = {false, false, false};
};
#if ORCSDR_NXDN_BENCH_VOICE
bool nxdn_current(const VoiceMsg& msg);
void fence_nxdn_listening();
struct NxdnCounts { uint32_t qualified, queued, dropped; };
NxdnCounts nxdn_counts();
#endif
bool pop_voice(VoiceMsg* out);                   // voice task: oldest queued item
void set_voice_queue_enabled(bool enabled);      // false = qualify and count but do not queue (no audio consumer running)
VoiceStatus voice_status();

// DEVELOPMENT: live IQ capture around call-like events (SETUP toggle "SAVE DMR IQ (DEV)"). See dv_iq_rec.hpp. The UI task writes the file.
void iq_set_enabled(bool on);
bool iq_enabled();
bool iq_ready(const uint8_t** data, size_t* bytes, char* name, size_t name_size);
void iq_saving();
void iq_snap();                  // development: capture around now on the live channel (RTL_DV IQ SNAP)
void iq_release(bool saved);
dv_iq_rec::Stats iq_stats();

void install(const Hooks& hooks);
bool start();                          // UI task: allocate PSRAM state. False without hooks/memory (link() says which).
void stop();                           // UI task: give the sample rate back, free state
bool running();
void set_protocol_mask(uint8_t mask);  // which decoders run (CPU budget); measured on the Tab5: DMR 0.26, NXDN96 0.85, NXDN48 1.29 of one core
void request_decoder_reset();          // UI task: drop queued samples and restart every decoder (used when the mask changes)
// UI task: tune the receiver so `channel_hz` lands 60 kHz above the stream centre. True when the owner accepted.
// window_step_hz 0: the hardware is tuned 60 kHz below the channel. Non-zero (a rising sweep's raster): a channel already
// inside the captured window is selected without a retune, and a new window starts with the channel near its lower edge.
bool tune_channel(uint32_t channel_hz, uint32_t window_step_hz = 0);
bool last_tune_reused();                 // the last accepted tune_channel() moved only the channelizer
int32_t channel_offset_hz();             // the current channel's offset above the tuned centre
uint32_t window_moves();                 // channel changes made without a retune since start
bool channel_quiet(uint32_t channel_hz); // the window's spectrum shows this sweep channel quiet (dv_window_judge.hpp, off unless set)
// Replay: feed a recorded 240 kS/s CU8 file (channel 60 kHz above the capture centre) through the same chain WITHOUT touching
// the receiver. Events are marked replay. Live blocks from the DSP task are ignored while a replay runs.
bool begin_replay(uint32_t channel_hz);
void feed_replay(const uint8_t* cu8, size_t bytes);
void service();                        // UI task: link state, stall detection
bool pop_event(Event* out);            // UI task: oldest unread event
Status status();
// DSP task: one CU8 block. Never blocks, never allocates, never calls the UI.
void offer_iq(const uint8_t* cu8, size_t bytes, uint32_t sample_rate);
void format_status(char* out, size_t size);   // one "RTL_DV_STATUS ..." line

}  // namespace orcsdr::dv_radio

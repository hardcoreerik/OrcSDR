#pragma once

#include <cstddef>
#include <cstdint>

#include "ermes_decoder_core.hpp"
#include "flex_decoder_core.hpp"
#include "pager_app_layer.hpp"

// Hardware-independent POCSAG pager receiver: FSK demodulation, symbol
// timing/baud detection, BCH(31,21) forward error correction, and batch/
// codeword framing. No FreeRTOS, M5GFX, USB, SD, or network dependency --
// host-testable with synthetic IQ or a pre-demodulated discriminator stream,
// matching the p25_decoder_core / adsb_rx::Decoder precedent in this repo.
namespace orcsdr::pocsag {

// Input sample rate the built-in decimator/discriminator front end expects.
// Matches the existing hardware-verified RTL front end (960 kS/s CU8);
// 960000 / kInternalSampleRateHz == 25, an exact two-stage (5x5)
// decimation ratio with no fractional residue.
constexpr uint32_t kInputSampleRateHz = 960000;
// Wideband burst watch rate: exact RTL2832U ratio (28.8 MHz / 12.5) and exact 12:1 decimation to 192 kS/s.
constexpr uint32_t kWidebandSampleRateHz = 2304000;
// Maximum wideband burst watch rate: exact RTL2832U ratio (28.8 MHz / 9.375) and exact 16:1 decimation to 192 kS/s.
constexpr uint32_t kWidebandMaxSampleRateHz = 3072000;
// Post-decimation discriminator rate. Chosen so all three standard POCSAG
// baud rates land on an exact integer samples-per-symbol count:
// 38400/512=75, 38400/1200=32, 38400/2400=16.
constexpr uint32_t kInternalSampleRateHz = 38400;

// Frame sync and idle codewords are protocol constants, not tuning knobs.
constexpr uint32_t kSyncWord = 0x7CD215D8u;
constexpr uint32_t kIdleWord = 0x7A89C197u;
constexpr uint16_t kBatchCodewords = 16;  // 8 frames x 2 codewords/frame

// Protocol names for the message lists and logs.
inline const char* protocol_name(bool is_flex, bool is_ermes) { return is_ermes ? "ERMES" : is_flex ? "FLEX" : "POCSAG"; }
inline const char* protocol_prefix(bool is_flex, bool is_ermes) { return is_ermes ? "ERMES " : is_flex ? "FLEX " : ""; }

enum class Baud : uint8_t { auto_detect, b512, b1200, b2400 };
enum class Polarity : uint8_t { auto_detect, normal, inverted };
enum class MessageType : uint8_t { alpha, numeric, tone_only, unknown, raw };

// How the payload of a message introduced by a given function value is read.
// ITU-R M.584-2 assigns function 00 to the numeric format and 11 to the
// alphanumeric format and leaves 01 and 10 to the network, so those two
// default to auto_detect: the receiver reads the payload both ways and keeps
// the reading that is plausible (see Message::format_inferred), or shows the
// raw words when neither is.
enum class Format : uint8_t { auto_detect, numeric, alpha };

// Coarse acquisition state of the currently-winning (baud, polarity)
// candidate, if any. Reported for the SIGNAL dashboard.
enum class LockState : uint8_t {
  no_signal,
  searching,
  locked,
  lost,
};

// Bounded per spec: real POCSAG alphanumeric traffic is well under this in
// practice; a malformed/never-idle stream is truncated rather than allowed
// to grow this buffer further. Kept modest because this struct is embedded
// (by value) in bounded arrays elsewhere -- see Snapshot::messages.
constexpr size_t kMaxMessageChars = 512;
// Message codewords kept verbatim per message (40 x 20 bits is more than the
// 95 characters the text buffer can hold in either format).
constexpr size_t kMaxRawWords = 40;
constexpr uint32_t kRawLost = 0xFFFFFFFFu;

struct Message {
  uint32_t capcode = 0;
  uint8_t function = 0;
  MessageType type = MessageType::unknown;
  uint16_t baud = 0;
  bool inverted = false;
  bool is_flex = false;
  bool is_ermes = false;   // ETSI ERMES, see ermes_decoder_core.hpp
  bool flex_has_ssid = false;
  uint16_t flex_lid = 0;
  uint8_t flex_cov = 0;
  bool flex_has_date = false;
  uint16_t flex_year = 0;
  uint8_t flex_month = 0;
  uint8_t flex_day = 0;
  bool flex_has_time = false;
  uint8_t flex_hour = 0;
  uint8_t flex_min = 0;
  uint8_t flex_sec = 0;
  bool truncated = false;
  // The transmission ended (lost batch sync) before the message ended, so the
  // text is only the part that was received.
  bool incomplete = false;
  // The format was chosen by looking at the payload because the function
  // value does not define one.
  bool format_inferred = false;
  bool encrypted = false;
  bool decrypted = false;
  pager_app::VectorType vector_type = pager_app::VectorType::unknown;
  pager_app::AppResult app{};
  bool frag_gap = false;
  uint8_t duplicate_frags = 0;
  uint16_t corrected_bits = 0;
  uint16_t uncorrectable_words = 0;
  char text[kMaxMessageChars] = {};
  uint16_t text_length = 0;
  uint16_t payload_bit_len = 0;
  uint8_t binary_blocking = 0;
  flex::BinaryHeader flex_binary_header{};
  // The message codewords' 20-bit payloads after error correction (a word that
  // could not be corrected is kRawLost), so an interpretation can be redone.
  uint8_t raw_word_count = 0;
  uint32_t raw_words[kMaxRawWords] = {};
};

struct Stats {
  uint32_t codewords_total = 0;
  uint32_t codewords_valid = 0;
  uint32_t codewords_corrected = 0;
  uint32_t corrected_bit_count = 0;
  uint32_t codewords_uncorrectable = 0;
  uint32_t parity_failures = 0;
  uint32_t batches_synced = 0;
  uint32_t sync_losses = 0;
  uint32_t messages_decoded = 0;
  uint32_t messages_alpha = 0;
  uint32_t messages_numeric = 0;
  uint32_t messages_tone_only = 0;
  uint32_t messages_truncated = 0;
  uint32_t messages_incomplete = 0;
  // Batch sync words that did not match (a single miss is tolerated; lock is
  // dropped after two in a row, counted in sync_losses).
  uint32_t sync_misses = 0;
  // Address-position codewords that could not be trusted, so the page they
  // introduced (if any) was not reported.
  uint32_t addresses_dropped = 0;

  LockState lock = LockState::no_signal;
  // The locked candidate listens through the narrow channel filter (about
  // +/-10 kHz about the tuned frequency) rather than the wide front end.
  bool narrow_filter = false;
  // Share of the received power that falls inside the channel filter. Near
  // 0.15 for noise alone, high for a signal on the channel, and low when a
  // strong signal on a neighbouring channel dominates.
  float in_channel_ratio = 0.0f;
  uint16_t detected_baud = 0;
  bool inverted = false;
  bool is_flex = false;
  bool is_ermes = false;   // ETSI ERMES, see ermes_decoder_core.hpp
  bool flex_has_ssid = false;
  uint16_t flex_lid = 0;
  uint8_t flex_cov = 0;
  bool flex_has_date = false;
  uint16_t flex_year = 0;
  uint8_t flex_month = 0;
  uint8_t flex_day = 0;
  bool flex_has_time = false;
  uint8_t flex_hour = 0;
  uint8_t flex_min = 0;
  uint8_t flex_sec = 0;

  // Estimated from the FSK mark/space discriminator clusters once locked,
  // not a hardcoded constant.
  float fsk_deviation_hz = 0.0f;
  float frequency_offset_hz = 0.0f;

  // Bounded ring of recent normalized discriminator soft samples for the
  // SIGNAL dashboard's 2-FSK symbol-cluster plot. Fixed capacity.
  static constexpr size_t kSoftSymbolCapacity = 64;
  float soft_symbols[kSoftSymbolCapacity] = {};
  size_t soft_symbol_write = 0;
  size_t soft_symbol_count = 0;
  // Bit n set: soft_symbols[n] was taken with no lock (a sample of whatever the receiver hears, not a decided symbol).
  uint64_t soft_idle_mask = 0;
  uint32_t soft_samples_total = 0;   // ever recorded; tells new samples apart even after a whole turn of the ring

  // Bounded ring of recent codeword outcomes (0=valid, 1=corrected,
  // 2=uncorrectable) for the SIGNAL dashboard's FEC-quality strip.
  static constexpr size_t kFecHistoryCapacity = 64;
  uint8_t fec_history[kFecHistoryCapacity] = {};
  size_t fec_history_write = 0;
  size_t fec_history_count = 0;
};

using MessageCallback = void (*)(const Message&, void*);

class Decoder {
 public:
  Decoder();

  void reset();
  // Manual overrides. Baud::auto_detect / Polarity::auto_detect (the
  // defaults after reset()) run every enabled candidate in parallel and
  // report whichever locks; a specific value restricts the search to that
  // one candidate only.
  void configure(Baud baud, Polarity polarity);
  // Chooses how the payload of messages with this function value (0-3) is
  // read. Survives reset() and configure(); defaults: 3 alpha, 0, 1 and
  // 2 auto_detect (function 0 stays numeric unless its payload clearly reads as text).
  void set_function_format(uint8_t function, Format format);

  // Primary entry point: raw CU8 IQ at kInputSampleRateHz. Runs the full
  // DSP chain (DC reject, two-stage CIC decimation, FM/FSK discriminator)
  // before symbol timing and framing.
  void process_cu8(const uint8_t* iq, size_t bytes, MessageCallback callback,
                    void* context);
  // Zero-retune wideband DDC entry point: shifts `offset_hz` from `sample_rate_sps`
  // (e.g. 2.304 MS/s -> 12:1 integer CIC) down to 192 kS/s baseband and feeds the same demodulator.
  void process_cu8_ddc(const uint8_t* iq, size_t bytes, uint32_t sample_rate_sps,
                       int32_t offset_hz, MessageCallback callback, void* context);
  void reset_ddc();

  // Test/replay seam: one already-demodulated discriminator sample at
  // kInternalSampleRateHz, bypassing the IQ front end. Used by host tests
  // that exercise framing/BCH/charset logic directly, and available to a
  // future runtime path that taps an existing FM discriminator instead of
  // owning a second high-rate IQ stream (mirrors how RDS reuses the FM
  // demod tap rather than adding a parallel front end).
  void process_discriminator_sample(float sample, MessageCallback callback,
                                     void* context);
  // Same, with separate wide and channel-filtered discriminator samples
  // (what process_cu8 produces); the single-sample form feeds both alike.
  void process_dual_discriminator(float wide, float narrow, MessageCallback callback,
                                  void* context);

  const Stats& stats() const { return stats_; }
  bool has_active_fragments() const { return flex_.has_active_fragments(); }
  static bool self_check();

 private:
  // One (baud, polarity) candidate's bit-synchronizer. Cheap: fixed-point
  // symbol-phase accumulator plus a 32-bit shift register for preamble/sync
  // correlation. No message-assembly state -- only the channel that wins
  // sync graduates to full batch/codeword decode, owned once at the
  // Decoder level (see below), not duplicated per channel.
  struct Channel {
    uint16_t samples_per_symbol = 0;
    bool negate = false;   // slices -discriminator: true for NORMAL polarity
    uint8_t path = 0;  // 0 = wide front end, 1 = channel-filtered
    int16_t sample_counter = 0;   // can be set a few samples either side of zero by the timing loop
    float symbol_accum = 0.0f;
    uint16_t symbol_accum_count = 0;
    uint32_t bit_shift = 0;
    uint8_t transition_run = 0;
    bool last_bit = false;
    bool has_last_bit = false;
    // Symbol timing (data-transition tracking loop): integrals of the first and second half of the current symbol,
    // the second half of the previous one, the previous soft decision and the correction not yet applied.
    float head_sum = 0.0f;
    float tail_sum = 0.0f;
    float last_tail_sum = 0.0f;
    float last_soft = 0.0f;
    float timing_residue = 0.0f;
  };
  // 3 bauds x 2 polarities, each listening through the channel filter (the
  // first six, preferred on a tie) and through the wide front end.
  static constexpr size_t kChannelCount = 12;

  // Feeds one discriminator sample to every enabled search channel; returns
  // true and sets *winner if one achieves sync-word correlation this call.
  void process_dual_discriminator_impl(float wide, float narrow_pocsag, float narrow_flex,
                                       MessageCallback callback, void* context);
  void process_iq_192k(float s2_i, float s2_q, MessageCallback callback, void* context);
  bool search_channels(float wide, float narrow, size_t* winner);
  // Feeds one discriminator sample to the active (locked) channel's bit
  // slicer; returns true and sets *bit when a new symbol decision lands.
  bool slice_active_channel(float wide, float narrow, bool* bit);
  // Adds one discriminator sample to the channel's symbol integrator. True when a symbol ends, with its mean in *soft;
  // the symbol clock is corrected at the same time.
  bool clock_symbol(Channel& ch, float signed_sample, float* soft);
  // Data-transition tracking loop: the integral over the half symbol each side of a boundary between two different bits is
  // zero when the boundary is in the right place, and its sign says which way it is out. Averaging over a whole symbol
  // keeps noise from moving the clock, which a correction on raw zero crossings does not.
  void track_symbol_timing(Channel& ch, float soft);
  // Forgets everything the search channels have accumulated. Must run whenever a lock is given up: the channels are not
  // fed while another one is locked, so their registers still hold bits from before, and one of those can complete a
  // stale sync word on the very next bit and frame the whole batch wrongly.
  void flush_search();

  void on_codeword(uint32_t codeword32, MessageCallback callback, void* ctx);
  void finalize_message(MessageCallback callback, void* ctx);
  // The carrier is gone (or the stream is unreadable): end the message, give up the lock and look for the next preamble.
  void drop_lock(MessageCallback callback, void* ctx);
  void record_soft_sample(float sample, bool idle);
  // With no lock, keeps the Signal tab's plots fed: 64 samples a second, each the mean of the last 8 narrow-path values.
  static constexpr uint16_t kIdleSamplePeriod = 600;
  static constexpr uint16_t kIdleSampleSpan = 8;
  float idle_accum_ = 0.0f;
  uint16_t idle_count_ = 0;
  void sample_idle(float narrow);
  void record_fec_outcome(uint8_t outcome);
  // Text from the raw message words (see Message::raw_words).
  static uint16_t render_numeric(const uint32_t* words, size_t count, char* out, uint16_t capacity,
                                 bool* truncated);
  static uint16_t render_alpha(const uint32_t* words, size_t count, char* out, uint16_t capacity,
                               bool* truncated);
  void append_raw_word(uint32_t data20);

  Baud configured_baud_ = Baud::auto_detect;
  Polarity configured_polarity_ = Polarity::auto_detect;
  Stats stats_{};

  Channel channels_[kChannelCount]{};
  int active_channel_ = -1;

  // Batch/codeword framing state, valid only while active_channel_ >= 0.
  uint16_t codeword_index_in_batch_ = 0;
  uint32_t codeword_accum_ = 0;
  uint8_t codeword_bit_count_ = 0;

  // In-progress message assembly, valid only while message_active_.
  bool message_active_ = false;
  uint32_t message_capcode_ = 0;
  uint8_t message_function_ = 0;
  MessageType message_type_ = MessageType::unknown;
  uint16_t message_codeword_count_ = 0;
  uint16_t message_corrected_bits_ = 0;
  uint16_t message_uncorrectable_words_ = 0;
  bool message_truncated_ = false;
  bool message_incomplete_ = false;
  uint32_t message_raw_[kMaxRawWords]{};
  uint16_t message_raw_count_ = 0;
  Format function_format_[4] = {Format::auto_detect, Format::auto_detect, Format::auto_detect,
                                Format::alpha};

  // Codewords with a clean syndrome since the current lock began: a real
  // signal produces them constantly (idle words), noise almost never does.
  uint16_t lock_valid_words_ = 0;
  // Last 8 codewords of this lock, newest in bit 0: 1 = not clean (corrected or unreadable).
  uint8_t recent_unclean_ = 0;
  uint8_t recent_lost_ = 0;        // same window: 1 = unreadable
  uint8_t message_lost_run_ = 0;   // consecutive unreadable message words
  uint8_t sync_miss_run_ = 0;
  uint8_t valid_since_miss_ = 0;   // clean codewords since the last missed batch sync
  // After a lost lock the channel that held it may re-lock on a sync word
  // without a fresh preamble for a while (a transmission keeps going with no
  // preamble between its batches).
  // A sync match on the unfiltered path is held briefly: that path has no filter delay, so it sees every sync word first,
  // and must only win if no channel-filtered one matches the same word.
  int held_channel_ = -1;
  int held_samples_left_ = 0;
  bool take_held_ = false;
  int reacquire_channel_ = -1;
  uint32_t reacquire_samples_left_ = 0;

  // Bounded boxcar sums: I/Q before discrimination, then soft samples.
  // Decimate-by-5 each == decimate-by-25 total: 960000/25 == 38400.
  struct CicStage {
    float integrator_i = 0.0f;
    float integrator_q = 0.0f;
    uint32_t phase = 0;
  };
  CicStage cic_stage1_{};
  CicStage cic_stage2_{};
  float dc_prev_i_ = 0.0f;
  float dc_prev_q_ = 0.0f;
  float dc_prev_y_i_ = 0.0f;
  float dc_prev_y_q_ = 0.0f;
  float discriminator_prev_i_ = 1.0f;
  float discriminator_prev_q_ = 0.0f;
  bool discriminator_primed_ = false;
  float discriminator_center_ = 0.0f;

  // Channel filter: a 85-tap Kaiser low-pass (about 10 kHz passband, 18 kHz
  // stop band, 60 dB) run at 192 kS/s and evaluated at the 38.4 kS/s output
  // instants, so a paging channel 25 kHz away is rejected before the FM
  // discriminator instead of capturing it. The wide path stays for carrier
  // offsets the narrow passband cannot hold.
  static constexpr size_t kFirTaps = 85;
  float fir_taps_[kFirTaps]{};
  float fir_hist_i_[2 * kFirTaps]{};
  float fir_hist_q_[2 * kFirTaps]{};
  size_t fir_pos_ = 0;
  float narrow_prev_i_ = 1.0f;
  float narrow_prev_q_ = 0.0f;
  bool narrow_primed_ = false;
  float narrow_center_ = 0.0f;
  void design_channel_filter();
  // Smoothed power before and after the channel filter. The wide front end is
  // not allowed to lock while out-of-channel energy dominates: it would be
  // following the neighbour, not the tuned channel.
  float power_total_ = 0.0f;
  float power_in_channel_ = 0.0f;
  uint32_t power_samples_ = 0;
  bool wide_blocked_ = false;

  // Running mark/space cluster means for FSK deviation estimation, updated
  // once a channel is locked.
  float mark_mean_ = 0.5f;
  float space_mean_ = -0.5f;

  // Zero-retune digital downconverter (allocated inside PSRAM Decoder instance).
  int16_t ddc_sin_lut_[1024]{};
  int16_t ddc_u8_lut_[256]{};
  uint32_t ddc_phase_ = 0;
  int32_t ddc_last_offset_hz_ = 0;
  uint32_t ddc_last_rate_sps_ = 0;
  uint32_t ddc_cic_i1_ = 0;
  uint32_t ddc_cic_i2_ = 0;
  uint32_t ddc_cic_q1_ = 0;
  uint32_t ddc_cic_q2_ = 0;
  uint32_t ddc_cic_d1_i_ = 0;
  uint32_t ddc_cic_d2_i_ = 0;
  uint32_t ddc_cic_d1_q_ = 0;
  uint32_t ddc_cic_d2_q_ = 0;
  uint32_t ddc_cic_phase_ = 0;

  orcsdr::flex::FlexDecoder flex_{};
  orcsdr::ermes::Decoder ermes_{};
};

}  // namespace orcsdr::pocsag

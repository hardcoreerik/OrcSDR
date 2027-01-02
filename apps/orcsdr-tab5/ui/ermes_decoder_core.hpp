#pragma once

#include <cstddef>
#include <cstdint>

namespace orcsdr::pocsag {
struct Message;
struct Stats;
using MessageCallback = void (*)(const Message&, void*);
}  // namespace orcsdr::pocsag

// ERMES (European Radio MEssage System), ETSI ETS 300 133-4 (air interface) and ETS 300 133-2 (character sets).
// Written from the published specification only. 4-PAM/FM at 3125 symbols/s (6250 bit/s), 25 kHz channels in
// 169.4125-169.8125 MHz, BCH(30,18) codewords, batches of preamble + synchronisation word + system information +
// address partition + interleaved message codeblocks.
//
// Consumes the same 38.4 kS/s narrow FM discriminator stream as the POCSAG/FLEX decoders (1.0 = 19.2 kHz).
namespace orcsdr::ermes {

constexpr uint32_t kSampleRateHz = 38400;
constexpr uint32_t kSymbolRateHz = 3125;
constexpr uint32_t kBitRate = 6250;

// BCH(30,18), generator x^12+x^11+x^9+x^7+x^6+x^3+x^2+1 (octal 15315). Exposed for the host tests.
uint32_t encode_codeword(uint32_t info18);
// Returns the number of corrected bit errors (0..2), or -1 when the word is not within 2 errors of a codeword.
int correct_codeword(uint32_t word30, uint32_t* corrected30);

// The address partition terminator and message delimiter (ETS 300 133-4 5.4, 5.5.5) are fixed 30-bit words that are
// NOT BCH codewords: each is at least 6 bit errors from every codeword, so a received word within 3 bits of either
// is that word and can never be mistaken for a correctable codeword.
constexpr uint32_t kAddressPartitionTerminator = 0x24E188E4u;
constexpr uint32_t kMessageDelimiter = 0x3579FBBBu;

class Decoder {
 public:
  void reset();
  void process_sample(float sample, pocsag::Stats* stats, pocsag::MessageCallback callback, void* context);
  // True from an accepted batch (system information readable) until the signal has gone. Until then the samples
  // are still offered to the POCSAG and FLEX search, and nothing is added to the shared statistics.
  bool locked() const { return locked_; }

  // Last system information received (zeros until a batch has been read).
  struct SystemInfo {
    bool valid = false;
    uint8_t country = 0;   // 7 bits
    uint8_t operator_code = 0;  // 3 bits
    uint8_t paging_area = 0;    // 6 bits
    uint8_t cycle = 0;
    uint8_t subsequence = 0;
    uint8_t batch = 0;     // 0 = A ... 15 = P
  };
  const SystemInfo& system_info() const { return si_; }

 private:
  static constexpr size_t kRing = 512;
  static constexpr size_t kPatternSymbols = 30;
  static constexpr size_t kMaxMessageWords = 200;

  void on_symbol(float y, pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx);
  void on_bits(uint32_t two_bits, pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx);
  void on_codeword(uint32_t word30, pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx);
  void on_block(pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx);
  void on_message_word(int errors, uint32_t corrected30, uint32_t raw30, pocsag::Stats* stats,
                       pocsag::MessageCallback cb, void* ctx);
  void end_message(bool batch_ended, pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx);
  void end_batch(pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx);
  void begin_batch(float offset, float gain);
  void accept_batch(pocsag::Stats* stats);
  void drop_lock(pocsag::Stats* stats, pocsag::MessageCallback cb, void* ctx);
  void trim_faded_tail();
  bool carrier_gone(bool word_lost);
  void record_fec(pocsag::Stats* stats, uint8_t outcome);

  // Front end
  float x_[16] = {};
  uint8_t x_pos_ = 0;
  float y_[kRing] = {};
  uint64_t n_ = 0;

  // Synchronisation search
  bool pending_ = false;
  float best_corr_ = 0.0f;
  uint64_t best_n_ = 0;
  float best_offset_ = 0.0f;
  float best_gain_ = 0.0f;
  uint64_t holdoff_until_ = 0;

  // Batch state
  bool locked_ = false;
  bool in_batch_ = false;
  double next_symbol_ = 0.0;
  float offset_ = 0.0f;
  float gain_ = 0.0f;
  bool inverted_ = false;
  uint32_t cw_bits_ = 0;
  uint8_t cw_bit_count_ = 0;
  uint16_t q_ = 0;            // codewords read since the synchronisation word
  uint16_t message_start_ = 0;
  bool apt_seen_ = false;
  uint8_t si_ok_ = 0;
  int8_t si_errors_[3] = {};   // BCH result of the three system-information words (-1 = lost)
  uint32_t si_words_[3] = {};
  uint32_t block_[9] = {};
  uint16_t block_bits_ = 0;
  uint8_t lost_level_ = 0;     // see carrier_gone()
  uint16_t symbols_in_batch_ = 0;
  float prev_level_ = 0.0f;
  float prev_soft_ = 0.0f;
  uint64_t last_sync_n_ = 0;

  // Message assembly
  bool collecting_ = false;
  uint16_t word_count_ = 0;
  uint32_t words_[kMaxMessageWords] = {};
  uint8_t lost_words_[kMaxMessageWords] = {};
  uint8_t word_errors_[kMaxMessageWords] = {};
  uint16_t message_corrected_ = 0;
  uint16_t message_uncorrectable_ = 0;
  bool message_truncated_ = false;
  bool tail_cut_ = false;  // the signal faded and the page's last words were dropped

  SystemInfo si_{};
};

}  // namespace orcsdr::ermes

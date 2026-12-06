#pragma once

#include <cstddef>
#include <cstdint>

namespace orcsdr::pocsag {
struct Message;
struct Stats;
using MessageCallback = void (*)(const Message&, void*);
}  // namespace orcsdr::pocsag

namespace orcsdr::flex {

// Clean-room Motorola FLEX (1600/3200/6400 bps, 2-FSK & 4-FSK) decoder
// consuming the shared 38,400 Hz narrow FM discriminator stream.
class FlexDecoder {
 public:
  FlexDecoder();

  void reset();
  void process_sample(float sample, pocsag::Stats* stats,
                      pocsag::MessageCallback callback, void* context);
  bool locked() const { return state_ != State::search_sync1; }

  // BCH(31,21) + even-parity helpers (32-bit FLEX word transmitted LSB-first).
  static uint32_t encode_codeword(uint32_t data21);
  // Returns 0, 1, or 2 (corrected bit errors), or -1 if uncorrectable.
  static int correct_codeword(uint32_t word32, uint32_t* out_data21);
  // Chase-2 soft-decision BCH recovery using per-bit reliability [0..255] (recovers up to 3 bit errors).
  static int correct_codeword_soft(uint32_t word32, const uint8_t conf[32], uint32_t* out_data21);

 private:
  enum class State : uint8_t {
    search_sync1,
    skip_sync1_tail,
    read_fiw,
    sync2_idle,
    read_blocks,
  };

  static constexpr size_t kMaxFragSlots = 16;
  static constexpr size_t kFragTextCap = 512;
  static constexpr size_t kMaxBinBits = 2040;
  static constexpr uint8_t kFragTimeoutFrames = 24;
  static constexpr size_t kFlexGroupSlots = 16;
  static constexpr size_t kFlexGroupMaxMembers = 16;
  static constexpr uint32_t kFlexGroupCapcodeMin = 2029568u;  // 0x1F7800 - 0x8000
  static constexpr uint32_t kFlexGroupCapcodeMax = 2029583u;  // 0x1F780F - 0x8000

  struct FragSlot {
    bool active = false;
    bool is_hex = false;
    bool is_secure = false;
    bool has_sig = false;
    bool frag_gap = false;
    bool has_ooo = false;
    uint8_t hex_blocking = 0;
    uint8_t dup_count = 0;
    uint8_t last_frag = 0xFF;
    uint16_t frag3_len = 0;
    uint16_t last_frag_off = 0;
    uint16_t last_frag_len = 0;
    uint32_t capcode = 0;
    uint8_t msg_n = 0;
    uint8_t expected_f = 0;
    uint8_t age_frames = 0;
    uint8_t rx_sig = 0;
    uint32_t sig_sum = 0;
    uint16_t baud = 0;
    bool inverted = false;
    uint16_t corr_bits = 0;
    uint16_t bad_words = 0;
    bool truncated = false;
    uint16_t text_len = 0;
    uint16_t bin_bits = 0;
    uint16_t frag3_bits = 0;
    uint16_t last_frag_bit_off = 0;
    uint16_t last_frag_bits = 0;
    union {
      char text[kFragTextCap]{};
      struct {
        uint8_t data[kFragTextCap / 2];
        uint8_t lost[kFragTextCap / 2];
      } bin;
    };
    // Single-slot reorder buffer for adjacent out-of-order continuations.
    uint8_t ooo_frag = 0;
    uint8_t ooo_cont = 0;
    uint16_t ooo_len = 0;
    uint16_t ooo_bits = 0;
    uint32_t ooo_sig_sum = 0;
    uint16_t ooo_corr_bits = 0;
    uint16_t ooo_bad_words = 0;
    bool ooo_trunc = false;
    union {
      char ooo_text[kFragTextCap]{};
      struct {
        uint8_t data[kFragTextCap / 2];
        uint8_t lost[kFragTextCap / 2];
      } ooo_bin;
    };
  };

  struct GroupSlot {
    uint32_t members[kFlexGroupMaxMembers]{};
    uint8_t count = 0;
    uint8_t target_frame = 0;
    uint8_t age_frames = 0;
  };

  void enter_search();
  bool step_timing(float signed_sample, uint16_t sps, float* out_soft);
  void on_sync1_symbol(float soft);
  void on_payload_symbol(float soft, pocsag::Stats* stats,
                         pocsag::MessageCallback callback, void* context);
  void push_phase_bit(uint8_t phase, uint8_t bit, uint8_t conf);
  void finish_block(pocsag::Stats* stats);
  void decode_frame(pocsag::Stats* stats, pocsag::MessageCallback callback, void* context);
  void decode_phase(uint8_t phase, pocsag::Stats* stats,
                    pocsag::MessageCallback callback, void* context);
  void dispatch_message(const pocsag::Message& msg, bool clear_group, pocsag::Stats* stats,
                        pocsag::MessageCallback callback, void* context);
  void emit_frag_slot(FragSlot& slot, bool incomplete, pocsag::Stats* stats,
                      pocsag::MessageCallback callback, void* context);
  void record_soft(pocsag::Stats* stats, float norm_sample, bool idle);
  void record_fec(pocsag::Stats* stats, uint8_t outcome);

  State state_ = State::search_sync1;
  uint16_t baud_ = 0;
  uint8_t levels_ = 2;
  uint8_t num_phases_ = 1;
  uint16_t sps_ = 24;
  bool inverted_ = false;

  // Symbol timing (data-transition tracking loop, same principle as pocsag_decoder_core).
  int16_t sample_counter_ = 0;
  float symbol_accum_ = 0.0f;
  uint16_t symbol_accum_count_ = 0;
  float head_sum_ = 0.0f;
  float tail_sum_ = 0.0f;
  float last_tail_sum_ = 0.0f;
  float last_soft_ = 0.0f;
  float timing_residue_ = 0.0f;

  // Sync1 acquisition & envelope tracking.
  uint64_t sync_shift_ = 0;
  float soft_hist_[64]{};
  uint8_t soft_hist_pos_ = 0;
  float dc_center_ = 0.0f;
  float sync_dc_ = 0.0f;
  float outer_env_ = 0.1f;

  // Frame / block state.
  uint32_t word_accum_ = 0;
  uint16_t sym_count_ = 0;
  uint8_t block_idx_ = 0;
  uint16_t block_bit_ = 0;
  uint32_t block_words_[4][8]{};
  uint8_t block_conf_[4][8][32]{};
  uint32_t phases_[4][88]{};
  bool phase_word_valid_[4][88]{};
  uint8_t phase_word_errs_[4][88]{};
  uint8_t cycle_ = 0;
  uint8_t frame_ = 0;
  bool has_fiw_ = false;
  uint8_t sync2_dc_count_ = 0;
  float sync2_dc_sum_ = 0.0f;
  float sync2_env_sum_ = 0.0f;
  FragSlot frag_slots_[kMaxFragSlots]{};
  GroupSlot groups_[kFlexGroupSlots]{};
};

}  // namespace orcsdr::flex

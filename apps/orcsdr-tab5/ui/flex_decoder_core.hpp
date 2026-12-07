#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace orcsdr::pocsag {
struct Message;
struct Stats;
using MessageCallback = void (*)(const Message&, void*);
}  // namespace orcsdr::pocsag

namespace orcsdr::flex {

// Raw corrected 21-bit words: absent is distinct from an all-zero word.
enum class Integrity : uint8_t { not_checked, passed, failed };
struct BinaryHeader {
  static constexpr uint32_t absent = 0xFFFFFFFFu;
  uint32_t first = absent;
  uint32_t second = absent;
  uint32_t last = absent;
  // Nonzero only for a pending header candidate or its validated data partner.
  // Local decoder-lifetime token, not a network identifier.
  uint32_t association = 0;
  Integrity fragment_checksum = Integrity::not_checked;
  Integrity message_signature = Integrity::not_checked;
  bool has_first() const { return first != absent; }
  bool has_second() const { return second != absent; }
  uint8_t number() const { return (first >> 15) & 63u; }
  uint8_t first_fragment() const { return (first >> 13) & 3u; }
  uint8_t last_fragment() const { return (last >> 13) & 3u; }
  bool continued() const { return (last >> 12) & 1u; }
  uint16_t first_checksum() const { return first & 4095u; }
  bool retrieval() const { return second & 1u; }
  bool maildrop() const { return second & 2u; }
  bool right_to_left() const { return second & 4u; }
  bool header_message() const { return second & 8u; }
  uint8_t blocking() const { return ((second >> 4) & 15u) ? ((second >> 4) & 15u) : 16u; }
  // Bit 8 is spare in FLEX G1.9 (multimon-ng treats it as status); ARIB STD-43A
  // Fig. 3.10.1.2-1 places s3..s0 in bits 8..11 and I in bit 12. Expose both
  // conventions transparently without stripping payload bits on either bit.
  bool status_bit() const { return second & 256u; }
  uint8_t reserved() const { return (second >> 9) & 15u; }
  bool arib_status_bit() const { return has_second() && (second & 4096u) != 0; }
  uint8_t arib_reserved() const { return has_second() ? static_cast<uint8_t>((second >> 8) & 15u) : 0u; }
  uint8_t signature() const { return (second >> 13) & 255u; }
};
inline const char* integrity_name(Integrity status) {
  return status == Integrity::passed ? "pass" : status == Integrity::failed ? "fail" : "unchecked";
}
inline Integrity combine_integrity(Integrity a, Integrity b) {
  if (a == Integrity::failed || b == Integrity::failed) return Integrity::failed;
  if (a == Integrity::not_checked || b == Integrity::not_checked) return Integrity::not_checked;
  return Integrity::passed;
}

// Clean-room Motorola FLEX (1600/3200/6400 bps, 2-FSK & 4-FSK) decoder
// consuming the shared 38,400 Hz narrow FM discriminator stream.
class FlexDecoder {
 public:
  FlexDecoder();

  void reset();
  void process_sample(float sample, pocsag::Stats* stats,
                      pocsag::MessageCallback callback, void* context);
  bool locked() const { return state_ != State::search_sync1; }
  bool has_active_fragments() const { return has_active_frag_.load(std::memory_order_acquire); }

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
    BinaryHeader header{};
    Integrity first_frag_checksum = Integrity::not_checked;
    Integrity ooo_checksum = Integrity::not_checked;
    uint32_t ooo_header = BinaryHeader::absent;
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

  struct HeaderLink {
    uint32_t address = 0;
    uint32_t token = 0;
    uint8_t number = 0;
    uint8_t remaining = 0;
  };
  void associate_binary(pocsag::Message& msg);
  uint16_t age_header_links();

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
  void refresh_active_frag_flag();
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
  HeaderLink header_links_[kMaxFragSlots]{};
  uint32_t next_link_ = 0;
  uint16_t last_link_frame_ = 0xFFFFu;
  std::atomic<bool> has_active_frag_{false};
};

}  // namespace orcsdr::flex

#pragma once
// RDS physical layer and block sync: 240 kS/s FM multiplex in, CRC-checked RDS blocks out.
//
// Moved out of main.cpp (2026-12-13) together with the chip-timing fix. After FM demod the RDS data is Manchester
// (biphase) at 2375 chips/s on a 57 kHz carrier. process() mixes 57 kHz down, low-passes, integrates and dumps at the
// chip rate in four timing tracks a quarter chip apart, pairs consecutive chips differentially and feeds the bits to
// two block-sync hypotheses per track (the half-bit pairing ambiguity). Whichever hypothesis locks wins (select()).
//
// Chip timing is a closed loop. The chip clock used to run open loop at a fixed -10 ppm, so on any dongle whose
// clock differed from that by a few ppm the dump instants slid through the chips, and lock broke every 25-30 s on a
// strong station. A Gardner detector now compares track 0 with the track half a chip away (its mid-chip sample) and
// steers every track's phase and the shared chip rate, so the tracks hold their place on the station's chip clock and
// the measured offset (rate_ppm()) is reported instead of assumed. The detector works on the complex chips, so it
// needs neither carrier phase nor block lock.
//
// Threads: one owner (the DSP task, or RDS replay while the radio is stopped). No device headers: host-tested.
#include <cstddef>
#include <cstdint>

namespace orcsdr::rds_phy {

constexpr uint32_t kMpxRateHz = 240000;
constexpr int kSlicerDecim = 10;                  // 240 kS/s -> 24 kS/s
constexpr float kSlicerRateHz = 24000.0f;
constexpr float kChipRateHz = 2375.0f;            // biphase chips, two per 1187.5 Hz data bit
constexpr float kNominalChipInc = kChipRateHz / kSlicerRateHz;
constexpr size_t kTracks = 4;                     // a quarter chip apart; track 2 is track 0's mid-chip sample
constexpr float kTimingMaxPpm = 300.0f;           // clamp on the loop's rate estimate
constexpr int kBadBlocksBeforeUnlock = 32;

/** One candidate bit-alignment hypothesis for RDS block sync. Chip pairing has a 1-chip (half-bit) ambiguity that
 * can't be resolved analytically: two of these run per timing track, offset by one chip, and whichever achieves
 * sustained CRC lock is the correct alignment. */
struct Hypothesis {
  uint32_t shift_reg = 0;
  int bit_fill = 0;               // caps at 26: "do we have a full window yet"
  bool have_prev_pair = false;
  float prev_pair_i = 0;
  float prev_pair_q = 0;
  bool have_prev_match = false;
  int prev_match_type = 0;        // 0=A,1=B,2=C/C',3=D
  uint32_t prev_match_bitpos = 0;
  int streak = 0;
  bool locked = false;
  int next_expected_type = 0;
  uint32_t next_expected_bitpos = 0;
  int bad_block_streak = 0;
  uint32_t bit_pos = 0;
  uint16_t group_info[4] = {0, 0, 0, 0};
  bool group_info_valid[4] = {false, false, false, false};
  uint32_t good_blocks = 0;
  uint32_t total_blocks = 0;
};

// Called whenever a hypothesis has stored a checked block; the caller decides whether a whole group is ready.
using GroupHook = void (*)(Hypothesis& hypothesis);

struct Track {
  float chip_i_sum = 0;
  float chip_q_sum = 0;
  float prev_chip_i = 0;
  float prev_chip_q = 0;
  float chip_phase = 0;
  bool have_prev_chip = false;
  uint32_t chip_index = 0;
  Hypothesis hyp[2];
};

// A default-constructed State is a fully reset one (tracks spread a quarter chip apart, NCO on 57 kHz), so the
// caller's `rtl_audio = {}` on stream start cannot collapse the four tracks onto one phase. That collapse is what
// turned the open-loop drift into a lock loss every 25-30 s on the device.
struct State {
  State();
  float bp_y1 = 0, bp_y2 = 0;     // 57 kHz resonator, carrier-energy estimate only
  float env = 0;
  float nco_i = 1.0f, nco_q = 0.0f;
  float nco_omega;
  float nco_inc_cos, nco_inc_sin;
  int nco_recalc = 0;
  float i_lpf = 0, q_lpf = 0;
  float i_lpf2 = 0, q_lpf2 = 0;
  int slicer_decim = 0;
  Track tracks[kTracks];
  // Chip clock loop. closed_loop=false holds `rate` fixed: the old open-loop clock, kept so the replay test can show
  // the fault it fixes.
  bool closed_loop = true;
  float rate = 0;                // fractional chip-rate offset from nominal (the loop's integrator)
  float chip_inc = kNominalChipInc;
  float mid_i = 0, mid_q = 0;     // track 2's latest chip: track 0's mid-chip sample
  bool have_mid = false;
  float timing_error = 0;         // smoothed detector output, chips (diagnostic)
  uint32_t diag_chip_count = 0;
};

void reset(State& state);
void process(State& state, const float* mpx, size_t n, GroupHook on_block);

struct Selection {
  const Hypothesis* best = nullptr;
  bool locked = false;
  int parity_streak[2] = {0, 0};
  float chip_phase = 0;
};
Selection select(const State& state);

float rate_ppm(const State& state);          // the station's chip clock against ours, as the loop measured it
float chip_rate_hz(const State& state);      // chips per second the loop runs at, in MPX-sample time

uint16_t syndrome(uint32_t block26);
int offset_match(uint16_t syndrome);         // 0=A,1=B,2=C/C',3=D, or -1
void hypothesis_feed(Hypothesis& hypothesis, bool bit, GroupHook on_block);

}  // namespace orcsdr::rds_phy

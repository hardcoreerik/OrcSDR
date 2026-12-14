#include "rds_phy.hpp"

#include <cmath>

namespace orcsdr::rds_phy {
namespace {

/* 57 kHz RDS subcarrier resonator, ~2.4 kHz half-BW (matches the ~4.8 kHz occupied RDS signal; a too-wide bandpass
 * inflated the carrier-energy estimate): r=0.960923, theta=1.492257. Carrier-energy estimate only. */
constexpr float kBpTwoRCos = 0.151988f;
constexpr float kBpR2 = 0.938155f;
constexpr float kEnvK = 0.00014f;
constexpr float kNcoNominal = 1.492257f;          // 2*pi*57000/240000
constexpr int kNcoRecalcSamples = 64;
constexpr float kSymLpfK = 0.0993f;               // ~4 kHz, keeps Manchester +-1.2 kHz
constexpr float kNcoGain = 1.2e-6f;
constexpr float kNcoPull = 0.00035f;
/* Chip clock loop, updated once per chip (2375 Hz) from the Gardner detector. The detector is normalised by chip
 * power and reads about -2 x (timing error in chips) on a chip transition, about 0 without one; roughly three chips in
 * four carry a transition. kTimingKp sets a time constant near 80 chips (35 ms): fast enough to follow any crystal,
 * slow enough that noise jitters the dump instant by well under a tenth of a chip. kTimingKi integrates the residual
 * into the rate estimate (near-critically damped). Corrections are bounded per chip so a noise burst cannot throw the
 * tracks off. Values chosen on the synthetic and captured replays in tests/rds_phy_tests.cpp, not on one dongle. */
constexpr float kTimingKp = 0.006f;
constexpr float kTimingKi = 2.0e-6f;
constexpr float kTimingMaxStep = 0.05f;
constexpr float kTimingErrorSmoothK = 0.01f;
constexpr size_t kTimingOnTime = 0;
constexpr size_t kTimingMid = 2;

/* RDS/RBDS generator polynomial x^10+x^8+x^7+x^5+x^4+x^3+1 and the five offset words (IEC 62106). */
constexpr uint32_t kGenPoly = 0b10110111001;
constexpr uint16_t kOffsetA = 0x0FC;
constexpr uint16_t kOffsetB = 0x198;
constexpr uint16_t kOffsetC = 0x168;
constexpr uint16_t kOffsetCp = 0x350;             // C', used in version-B groups
constexpr uint16_t kOffsetD = 0x1B4;

void renorm_nco(float& i, float& q, float& inc_cos, float& inc_sin, float omega, int& recalc) {
  const float new_i = i * inc_cos - q * inc_sin;
  const float new_q = i * inc_sin + q * inc_cos;
  i = new_i;
  q = new_q;
  if (++recalc < kNcoRecalcSamples) return;
  recalc = 0;
  const float mag = sqrtf(i * i + q * q) + 1.0e-9f;
  i /= mag;
  q /= mag;
  inc_cos = cosf(omega);
  inc_sin = sinf(omega);
}

void store_block(Hypothesis& h, int type, GroupHook on_block) {
  if (type == 0) {
    h.group_info_valid[1] = false;
    h.group_info_valid[2] = false;
    h.group_info_valid[3] = false;
  }
  h.group_info[type] = static_cast<uint16_t>(h.shift_reg >> 10);
  h.group_info_valid[type] = true;
  if (on_block != nullptr) on_block(h);
}

/* Gardner timing error for integrate-and-dump chips: Re{mid* (prev - cur)} over the chip power. Negative when the
 * dumps are late. */
float timing_error(float prev_i, float prev_q, float cur_i, float cur_q, float mid_i, float mid_q) {
  const float power = prev_i * prev_i + prev_q * prev_q + cur_i * cur_i + cur_q * cur_q + 1.0e-12f;
  return (mid_i * (prev_i - cur_i) + mid_q * (prev_q - cur_q)) / power;
}

}  // namespace

uint16_t syndrome(uint32_t block26) {
  uint32_t reg = block26 & 0x3FFFFFFu;
  for (int deg = 25; deg >= 10; --deg) {
    if (reg & (1u << deg)) reg ^= kGenPoly << (deg - 10);
  }
  return static_cast<uint16_t>(reg & 0x3FFu);
}

int offset_match(uint16_t syn) {
  if (syn == kOffsetA) return 0;
  if (syn == kOffsetB) return 1;
  if (syn == kOffsetC || syn == kOffsetCp) return 2;
  if (syn == kOffsetD) return 3;
  return -1;
}

/*
 * Search mode (not yet locked): checks the syndrome at every bit position. Four consecutive matches in A->B->C(C')->D
 * order at exactly 26-bit spacing declares lock. Positional mode (locked): only checks the syndrome at the next
 * expected 26-bit boundary, which gives a clean BLER count. Drops back to search after a sustained 32-block failure
 * burst (~0.67 s), not a short noisy-air fade.
 */
void hypothesis_feed(Hypothesis& h, bool bit, GroupHook on_block) {
  h.shift_reg = ((h.shift_reg << 1) | (bit ? 1u : 0u)) & 0x3FFFFFFu;
  if (h.bit_fill < 26) ++h.bit_fill;
  ++h.bit_pos;
  if (h.bit_fill < 26) return;

  if (!h.locked) {
    const int match_type = offset_match(syndrome(h.shift_reg));
    if (match_type < 0) return;
    if (h.have_prev_match && (h.bit_pos - h.prev_match_bitpos == 26) &&
        match_type == (h.prev_match_type + 1) % 4) {
      ++h.streak;
    } else {
      h.streak = 1;
    }
    h.prev_match_type = match_type;
    h.prev_match_bitpos = h.bit_pos;
    h.have_prev_match = true;
    store_block(h, match_type, on_block);
    if (h.streak >= 4) {
      h.locked = true;
      h.next_expected_type = (match_type + 1) % 4;
      h.next_expected_bitpos = h.bit_pos + 26;
      h.bad_block_streak = 0;
      h.good_blocks = static_cast<uint32_t>(h.streak);
      h.total_blocks = static_cast<uint32_t>(h.streak);
    }
    return;
  }
  if (h.bit_pos != h.next_expected_bitpos) return;
  const uint16_t syn = syndrome(h.shift_reg);
  bool ok = false;
  switch (h.next_expected_type) {
    case 0: ok = (syn == kOffsetA); break;
    case 1: ok = (syn == kOffsetB); break;
    case 2: ok = (syn == kOffsetC || syn == kOffsetCp); break;
    default: ok = (syn == kOffsetD); break;
  }
  ++h.total_blocks;
  if (ok) {
    ++h.good_blocks;
    h.bad_block_streak = 0;
    store_block(h, h.next_expected_type, on_block);
  } else {
    ++h.bad_block_streak;
    for (bool& valid : h.group_info_valid) valid = false;
    if (h.bad_block_streak >= kBadBlocksBeforeUnlock) {
      h.locked = false;
      h.streak = 0;
      h.have_prev_match = false;
      /* Without this, good/total stayed frozen at whatever they were when lock was lost, making a stale episode look
       * like a live BLER forever instead of showing that search is ongoing. */
      h.good_blocks = 0;
      h.total_blocks = 0;
    }
  }
  h.next_expected_type = (h.next_expected_type + 1) % 4;
  h.next_expected_bitpos = h.bit_pos + 26;
}

State::State() : nco_omega(kNcoNominal), nco_inc_cos(cosf(kNcoNominal)), nco_inc_sin(sinf(kNcoNominal)) {
  for (size_t index = 0; index < kTracks; ++index) {
    tracks[index].chip_phase = static_cast<float>(index) / static_cast<float>(kTracks);
  }
}

void reset(State& state) { state = State(); }

/* State is kept in locals for the block, so this is identical to feeding sample by sample. No sinf in the loop
 * except the NCO's recalculation every 64 samples. */
void process(State& state, const float* mpx, size_t n, GroupHook on_block) {
  float bp_y1 = state.bp_y1, bp_y2 = state.bp_y2;
  float env = state.env;
  float nco_i = state.nco_i, nco_q = state.nco_q;
  float inc_cos = state.nco_inc_cos, inc_sin = state.nco_inc_sin;
  float omega = state.nco_omega;
  int recalc = state.nco_recalc;
  float i_lpf = state.i_lpf, q_lpf = state.q_lpf;
  float i_lpf2 = state.i_lpf2, q_lpf2 = state.q_lpf2;
  int slicer_decim = state.slicer_decim;
  for (size_t k = 0; k < n; ++k) {
    const float phase = mpx[k];
    const float bp0 = phase + kBpTwoRCos * bp_y1 - kBpR2 * bp_y2;
    bp_y2 = bp_y1;
    bp_y1 = bp0;
    env += kEnvK * (fabsf(bp0) - env);

    renorm_nco(nco_i, nco_q, inc_cos, inc_sin, omega, recalc);
    i_lpf += kSymLpfK * (phase * nco_i - i_lpf);
    q_lpf += kSymLpfK * (phase * nco_q - q_lpf);
    i_lpf2 += kSymLpfK * (i_lpf - i_lpf2);
    q_lpf2 += kSymLpfK * (q_lpf - q_lpf2);

    if (++slicer_decim < kSlicerDecim) continue;
    slicer_decim = 0;

    const float vi = i_lpf2;
    const float vq = q_lpf2;
    bool first_dump = true;
    for (size_t t = 0; t < kTracks; ++t) {
      Track& timing = state.tracks[t];
      timing.chip_i_sum += vi;
      timing.chip_q_sum += vq;
      timing.chip_phase += state.chip_inc;
      if (timing.chip_phase < 1.0f) continue;
      timing.chip_phase -= 1.0f;
      const float chip_i = timing.chip_i_sum;
      const float chip_q = timing.chip_q_sum;
      timing.chip_i_sum = 0.0f;
      timing.chip_q_sum = 0.0f;
      if (first_dump) {
        first_dump = false;
        const float pwr = chip_i * chip_i + chip_q * chip_q + 1.0e-9f;
        omega += kNcoGain * (chip_i * chip_q) / pwr;
        if (omega < kNcoNominal - kNcoPull) omega = kNcoNominal - kNcoPull;
        if (omega > kNcoNominal + kNcoPull) omega = kNcoNominal + kNcoPull;
      }
      if (t == kTimingMid) {
        state.mid_i = chip_i;
        state.mid_q = chip_q;
        state.have_mid = true;
      } else if (t == kTimingOnTime && timing.have_prev_chip && state.have_mid && state.closed_loop) {
        const float error =
            timing_error(timing.prev_chip_i, timing.prev_chip_q, chip_i, chip_q, state.mid_i, state.mid_q);
        state.have_mid = false;
        state.timing_error += kTimingErrorSmoothK * (error - state.timing_error);
        constexpr float kMaxRate = kTimingMaxPpm * 1.0e-6f;
        state.rate -= kTimingKi * error;
        if (state.rate > kMaxRate) state.rate = kMaxRate;
        if (state.rate < -kMaxRate) state.rate = -kMaxRate;
        state.chip_inc = kNominalChipInc * (1.0f + state.rate);
        float step = -kTimingKp * error;
        if (step > kTimingMaxStep) step = kTimingMaxStep;
        if (step < -kTimingMaxStep) step = -kTimingMaxStep;
        /* Every track moves together, so their spacing (and the lock any of them holds) is kept. */
        for (Track& other : state.tracks) other.chip_phase += step;
      }
      if (timing.have_prev_chip) {
        Hypothesis& h = timing.hyp[(timing.chip_index - 1u) & 1u];
        const float pair_i = chip_i - timing.prev_chip_i;
        const float pair_q = chip_q - timing.prev_chip_q;
        if (h.have_prev_pair) {
          const bool data_bit = pair_i * h.prev_pair_i + pair_q * h.prev_pair_q < 0.0f;
          hypothesis_feed(h, data_bit, on_block);
        }
        h.prev_pair_i = pair_i;
        h.prev_pair_q = pair_q;
        h.have_prev_pair = true;
      }
      timing.prev_chip_i = chip_i;
      timing.prev_chip_q = chip_q;
      timing.have_prev_chip = true;
      ++timing.chip_index;
      ++state.diag_chip_count;
    }
  }
  state.bp_y1 = bp_y1;
  state.bp_y2 = bp_y2;
  state.env = env;
  state.nco_i = nco_i;
  state.nco_q = nco_q;
  state.nco_inc_cos = inc_cos;
  state.nco_inc_sin = inc_sin;
  state.nco_omega = omega;
  state.nco_recalc = recalc;
  state.i_lpf = i_lpf;
  state.q_lpf = q_lpf;
  state.i_lpf2 = i_lpf2;
  state.q_lpf2 = q_lpf2;
  state.slicer_decim = slicer_decim;
}

Selection select(const State& state) {
  Selection result;
  for (const Track& timing : state.tracks) {
    for (size_t parity = 0; parity < 2; ++parity) {
      const Hypothesis& candidate = timing.hyp[parity];
      if (candidate.streak > result.parity_streak[parity]) result.parity_streak[parity] = candidate.streak;
      const bool better = result.best == nullptr || (candidate.locked && !result.best->locked) ||
                          (candidate.locked == result.best->locked &&
                           (candidate.good_blocks > result.best->good_blocks ||
                            (candidate.good_blocks == result.best->good_blocks &&
                             candidate.streak > result.best->streak)));
      if (better) {
        result.best = &candidate;
        result.chip_phase = timing.chip_phase;
      }
      result.locked = result.locked || candidate.locked;
    }
  }
  return result;
}

float rate_ppm(const State& state) { return state.rate * 1.0e6f; }

float chip_rate_hz(const State& state) {
  return state.chip_inc * kSlicerRateHz;
}

}  // namespace orcsdr::rds_phy

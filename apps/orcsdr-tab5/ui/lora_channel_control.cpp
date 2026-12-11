#include "lora_channel_control.hpp"

#include <algorithm>
#include <cstring>
#include <iterator>

#include "freertos/FreeRTOS.h"
#include "lora_channel_power.hpp"
#include "nvs_store.hpp"

namespace orcsdr::lora_channel {
namespace {

// Meshtastic geographic regions whose current default/allowed profile includes
// LongFast (SF11/BW250). Specialty narrow, amateur, and 2.4 GHz plans are omitted
// because OrcSDR's native decoder or RTL-SDR hardware cannot receive them.
constexpr Region kRegions[] = {
    {"US", 902000000, 928000000},       {"EU_433", 433000000, 434000000},
    {"EU_868", 869400000, 869650000},   {"CN", 470000000, 510000000},
    {"JP", 920500000, 923500000},       {"ANZ", 915000000, 928000000},
    {"ANZ_433", 433050000, 434790000},  {"RU", 868700000, 869200000},
    {"KR", 920000000, 923000000},       {"TW", 920000000, 925000000},
    {"IN", 865000000, 867000000},       {"NZ_865", 864000000, 868000000},
    {"TH", 920000000, 925000000},       {"UA_433", 433000000, 434700000},
    {"MY_433", 433000000, 435000000},   {"MY_919", 919000000, 924000000},
    {"SG_923", 917000000, 925000000},   {"PH_433", 433000000, 434700000},
    {"PH_868", 868000000, 869400000},   {"PH_915", 915000000, 918000000},
    {"KZ_433", 433075000, 434775000},   {"KZ_863", 863000000, 868000000},
    {"NP_865", 865000000, 868000000},   {"BR_902", 902000000, 907500000},
};

Selection current{};
bool scanning = false;
uint8_t survey_next_span = 0;
uint8_t survey_results_count = 0;
uint32_t survey_next_ms = 0;
uint32_t survey_restore_hz = 0;
uint32_t survey_frequency_hz = 0;
bool survey_waiting_for_sample = false;
SurveyResult survey_results[14]{};
uint32_t survey_sample_deadline_ms = 0;

// Band-limited power of the span being measured. The DSP task adds IQ blocks; the receiver task reads and re-arms. The lock covers
// the small state only; the block sums are computed outside it.
constexpr uint32_t kSettleMs = 300;        // after the retune returns: the PLL, the blocks still queued from the old centre (3 x 32 KB,
                                           // about 50 ms at 960 kS/s), and margin
constexpr uint32_t kMinSettledMs = 200;    // settled IQ needed before a span is sampled
constexpr uint32_t kSampleWaitMs = 2500;   // a span still without settled IQ this long after its hop is sampled as it is
portMUX_TYPE g_power_mux = portMUX_INITIALIZER_UNLOCKED;
bool power_armed = false;
uint32_t power_generation = 0;             // changes on each arm and disarm, so a block computed for an old span is dropped
uint32_t power_settle_at_ms = 0;           // 0: the span's retune has not returned yet
uint32_t power_rate_sps = 0;
power::Sums power_sums{};

void arm_power() {
  portENTER_CRITICAL(&g_power_mux);
  power_armed = true;
  power_settle_at_ms = 0;
  power_rate_sps = 0;
  power_sums = {};
  ++power_generation;
  portEXIT_CRITICAL(&g_power_mux);
}

void disarm_power() {
  portENTER_CRITICAL(&g_power_mux);
  power_armed = false;
  power_settle_at_ms = 0;
  power_rate_sps = 0;
  power_sums = {};
  ++power_generation;
  portEXIT_CRITICAL(&g_power_mux);
}

// Settled spans first, then by level: a span read from partial or unsettled IQ never outranks a properly measured one.
bool ranks_above(const SurveyResult& a, const SurveyResult& b) {
  if (a.settled != b.settled) return a.settled;
  return a.level_dbfs > b.level_dbfs;
}

void retain_survey_result(uint32_t frequency_hz, float level_dbfs, bool settled) {
  if (survey_results_count >= std::size(survey_results)) return;
  uint8_t index = survey_results_count++;
  survey_results[index] = {frequency_hz, level_dbfs, settled};
  while (index > 0 && ranks_above(survey_results[index], survey_results[index - 1])) {
    std::swap(survey_results[index], survey_results[index - 1]);
    --index;
  }
}

uint32_t longfast_hash() {
  uint32_t hash = 5381;
  for (const char c : {'L', 'o', 'n', 'g', 'F', 'a', 's', 't'}) hash = hash * 33u + c;
  return hash;
}

void set_selection(size_t region_index, uint16_t slot) {
  current.region_index = static_cast<uint8_t>(region_index);
  current.slot = slot == 0 ? default_slot(region_index) : slot;
  current.frequency_hz = frequency_hz(region_index, current.slot);
}

}  // namespace

size_t region_count() { return std::size(kRegions); }

const Region& region(size_t index) {
  return kRegions[std::min(index, std::size(kRegions) - 1)];
}

int find_region(const char* code) {
  if (code == nullptr) return -1;
  for (size_t i = 0; i < std::size(kRegions); ++i)
    if (std::strcmp(kRegions[i].code, code) == 0) return static_cast<int>(i);
  return -1;
}

uint16_t slot_count(size_t region_index) {
  const Region& plan = region(region_index);
  return static_cast<uint16_t>((plan.end_hz - plan.start_hz) / kLongFastBandwidthHz);
}

uint16_t default_slot(size_t region_index) {
  const uint16_t count = slot_count(region_index);
  return count == 0 ? 0 : static_cast<uint16_t>(longfast_hash() % count + 1u);
}

uint32_t frequency_hz(size_t region_index, uint16_t slot) {
  const Region& plan = region(region_index);
  slot = std::clamp<uint16_t>(slot, 1, slot_count(region_index));
  return plan.start_hz + kLongFastBandwidthHz / 2u +
         static_cast<uint32_t>(slot - 1u) * kLongFastBandwidthHz;
}

uint16_t slot_for_frequency(size_t region_index, uint32_t frequency) {
  const uint32_t first = frequency_hz(region_index, 1);
  if (frequency < first) return 0;
  const uint32_t offset = frequency - first;
  if (offset % kLongFastBandwidthHz != 0) return 0;
  const uint32_t slot = offset / kLongFastBandwidthHz + 1u;
  return slot <= slot_count(region_index) ? static_cast<uint16_t>(slot) : 0;
}

const Selection& selection() { return current; }

void load(NvsStore& store) {
  current.persisted = store.is_key("lora_region") && store.is_key("lora_slot");
  if (!current.persisted) return;
  const uint8_t region_index = store.get_u8("lora_region", 0);
  const uint16_t slot = store.get_u16("lora_slot", default_slot(0));
  if (region_index < region_count() && slot >= 1 && slot <= slot_count(region_index)) {
    set_selection(region_index, slot);
    return;
  }
  set_selection(0, default_slot(0));
  store.put_u8("lora_region", current.region_index);
  store.put_u16("lora_slot", current.slot);
}

bool adopt(const char* region_code, uint32_t configured_frequency_hz) {
  if (current.persisted) return false;
  int region_index = find_region(region_code);
  if (region_index < 0 && region_code != nullptr && std::strncmp(region_code, "US", 2) == 0)
    region_index = 0;
  if (region_index < 0) return false;
  const uint16_t slot = slot_for_frequency(static_cast<size_t>(region_index), configured_frequency_hz);
  if (slot == 0) return false;
  set_selection(static_cast<size_t>(region_index), slot);
  return true;
}

bool choose(size_t region_index, uint16_t slot, NvsStore& store) {
  if (region_index >= region_count()) return false;
  if (slot == 0) slot = default_slot(region_index);
  if (slot < 1 || slot > slot_count(region_index)) return false;
  set_selection(region_index, slot);
  current.persisted = store.put_u8("lora_region", current.region_index) &&
                      store.put_u16("lora_slot", current.slot);
  return true;
}

void start_survey(uint32_t restore_frequency_hz, uint32_t now_ms) {
  survey_restore_hz = restore_frequency_hz;
  survey_next_span = 0;
  survey_results_count = 0;
  survey_next_ms = now_ms;
  survey_frequency_hz = 0;
  survey_waiting_for_sample = false;
  scanning = true;
}

uint32_t cancel_survey() {
  scanning = false;
  survey_waiting_for_sample = false;
  disarm_power();
  return survey_restore_hz;
}

SurveyStep service_survey(uint32_t now_ms, bool receiver_is_lora, ChannelReading reading) {
  if (!scanning || !receiver_is_lora || now_ms < survey_next_ms) return {};
  const uint8_t spans = survey_span_count();
  SurveyStep step{};
  if (survey_waiting_for_sample) {
    // Sample only from settled IQ. Until it arrives, wait; past the give-up time, keep what there is (the span reads settled = false).
    if (!reading.ready && now_ms < survey_sample_deadline_ms) return {};
    retain_survey_result(survey_frequency_hz, reading.dbfs, reading.ready);
    step.sampled_frequency_hz = survey_frequency_hz;
    step.sampled_level_dbfs = reading.dbfs;
    step.span = survey_results_count;
    step.sampled = true;
    step.settled = reading.ready;
    survey_waiting_for_sample = false;
    disarm_power();
    if (survey_next_span >= spans) {
      scanning = false;
      step.frequency_hz = survey_restore_hz;
      step.restore = true;
      return step;
    }
  }
  const uint16_t slots = slot_count(current.region_index);
  const uint16_t slot = spans <= 1
                            ? 1
                            : static_cast<uint16_t>(
                                  1u + static_cast<uint32_t>(survey_next_span) * (slots - 1u) /
                                           (spans - 1u));
  ++survey_next_span;
  survey_frequency_hz = frequency_hz(current.region_index, slot);
  survey_waiting_for_sample = true;
  survey_next_ms = now_ms + 750;
  survey_sample_deadline_ms = now_ms + kSampleWaitMs;   // counted from the hop; the 750 ms earliest-sample guard above is separate
  arm_power();   // the next settled blocks belong to this span
  step.frequency_hz = survey_frequency_hz;
  return step;
}

void note_survey_tuned(uint32_t now_ms) {
  portENTER_CRITICAL(&g_power_mux);
  if (power_armed && power_settle_at_ms == 0) power_settle_at_ms = now_ms + kSettleMs;
  portEXIT_CRITICAL(&g_power_mux);
}

ChannelReading survey_channel_reading(uint32_t) {
  portENTER_CRITICAL(&g_power_mux);
  const bool armed = power_armed;
  const uint32_t settle_at = power_settle_at_ms;
  const uint32_t rate = power_rate_sps;
  const power::Sums sums = power_sums;
  portEXIT_CRITICAL(&g_power_mux);
  ChannelReading reading;
  if (!armed || sums.count == 0) return reading;
  reading.dbfs = power::dbfs(sums);
  // Ready once kMinSettledMs of outputs have come from after the settle point (outputs counted per span, at the stream rate).
  reading.ready = settle_at != 0 && rate != 0 &&
                  static_cast<uint64_t>(sums.count) * 1000u >= static_cast<uint64_t>(rate) * kMinSettledMs;
  return reading;
}

void offer_survey_iq(const uint8_t* iq, size_t bytes, uint32_t sample_rate_sps, uint32_t now_ms) {
  portENTER_CRITICAL(&g_power_mux);
  const bool open = power_armed && power_settle_at_ms != 0 && now_ms >= power_settle_at_ms;
  const uint32_t generation = power_generation;
  portEXIT_CRITICAL(&g_power_mux);
  if (!open) return;
  const power::Sums block = power::accumulate_cu8(iq, bytes, power::taps_for(sample_rate_sps, kLongFastBandwidthHz));
  portENTER_CRITICAL(&g_power_mux);
  if (power_armed && power_generation == generation && power::merge(power_sums, block)) power_rate_sps = sample_rate_sps;
  portEXIT_CRITICAL(&g_power_mux);
}

bool survey_active() { return scanning; }
uint8_t survey_progress() { return survey_results_count; }
uint8_t survey_span_count() {
  return static_cast<uint8_t>(std::min<uint16_t>(14, slot_count(current.region_index)));
}
uint8_t survey_result_count() { return survey_results_count; }
SurveyResult survey_result(uint8_t index) {
  return index < survey_results_count ? survey_results[index] : SurveyResult{};
}

bool self_check() {
  const int us = find_region("US");
  const int eu433 = find_region("EU_433");
  const int eu868 = find_region("EU_868");
  const int ph868 = find_region("PH_868");
  const bool channels_ok =
         region_count() == 24 && us == 0 && slot_count(us) == 104 && default_slot(us) == 20 &&
         frequency_hz(us, 20) == 906875000 && slot_for_frequency(us, 906875000) == 20 &&
         default_slot(eu433) == 4 && frequency_hz(eu433, 4) == 433875000 &&
         default_slot(eu868) == 1 && frequency_hz(eu868, 1) == 869525000 &&
         ph868 >= 0 && slot_count(ph868) == 5 && default_slot(ph868) == 1 &&
         frequency_hz(ph868, 1) == 868125000 &&
         slot_for_frequency(us, 906800000) == 0;
  if (!channels_ok) return false;

  const uint8_t spans = survey_span_count();
  const uint16_t slots = slot_count(current.region_index);
  const uint32_t first_hz = frequency_hz(current.region_index, 1);
  const uint16_t second_slot = spans <= 1
                                   ? 1
                                   : static_cast<uint16_t>(1u + (slots - 1u) / (spans - 1u));
  const uint32_t second_hz = frequency_hz(current.region_index, second_slot);
  start_survey(current.frequency_hz, 1000);
  const SurveyStep first = service_survey(1000, true, ChannelReading{false, -90.0f});
  const SurveyStep early = service_survey(1749, true, ChannelReading{true, -60.0f});
  const SurveyStep first_sample = service_survey(1750, true, ChannelReading{true, -60.0f});
  const SurveyStep second_sample = service_survey(2500, true, ChannelReading{true, -40.0f});
  const bool survey_ok = first.frequency_hz == first_hz && !first.sampled &&
                         early.frequency_hz == 0 && first_sample.sampled &&
                         first_sample.sampled_frequency_hz == first_hz &&
                         first_sample.frequency_hz == second_hz && second_sample.sampled &&
                         survey_progress() == 2 && survey_result_count() == 2 &&
                         survey_result(0).frequency_hz == second_hz &&
                         survey_result(0).level_dbfs == -40.0f &&
                         survey_result(1).frequency_hz == first_hz;
  // A span that never gets settled IQ is kept at its give-up time (2.5 s after its hop at 2500 ms) and ranks after the settled
  // spans, even when it reads louder.
  bool unsettled_ok = true;
  if (spans >= 3) {
    const uint16_t third_slot = static_cast<uint16_t>(1u + 2u * (slots - 1u) / (spans - 1u));
    const uint32_t third_hz = frequency_hz(current.region_index, third_slot);
    const SurveyStep waiting = service_survey(4999, true, ChannelReading{false, -20.0f});
    const SurveyStep gave_up = service_survey(5000, true, ChannelReading{false, -20.0f});
    unsettled_ok = !waiting.sampled && gave_up.sampled && !gave_up.settled &&
                   gave_up.sampled_frequency_hz == third_hz && survey_result_count() == 3 &&
                   survey_result(0).frequency_hz == second_hz && survey_result(2).frequency_hz == third_hz &&
                   !survey_result(2).settled;
  }
  start_survey(current.frequency_hz, 3000);
  (void)cancel_survey();
  return survey_ok && unsettled_ok && survey_result_count() == 0;
}

}  // namespace orcsdr::lora_channel

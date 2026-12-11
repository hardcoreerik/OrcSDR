#pragma once

#include <cstddef>
#include <cstdint>

namespace orcsdr {
class NvsStore;
}

namespace orcsdr::lora_channel {

struct Region {
  const char* code;
  uint32_t start_hz;
  uint32_t end_hz;
};

struct Selection {
  uint8_t region_index = 0;
  uint16_t slot = 20;
  uint32_t frequency_hz = 906875000;
  bool persisted = false;
};

struct SurveyStep {
  uint32_t frequency_hz = 0;
  uint32_t sampled_frequency_hz = 0;
  float sampled_level_dbfs = -120.0f;
  uint8_t span = 0;
  bool sampled = false;
  bool settled = false;   // the level is from IQ taken after the retune settled; false: no settled IQ arrived in time
  bool restore = false;
};

// The channel's band-limited level for the span being sampled (see lora_channel_power.hpp).
struct ChannelReading {
  bool ready = false;     // enough settled IQ has arrived for this span
  float dbfs = -120.0f;
};

struct SurveyResult {
  uint32_t frequency_hz = 0;
  float level_dbfs = -120.0f;
  bool settled = true;    // false: the span gave up waiting for settled IQ; it ranks after every settled span
};

constexpr uint32_t kLongFastBandwidthHz = 250000;

size_t region_count();
const Region& region(size_t index);
int find_region(const char* code);
uint16_t slot_count(size_t region_index);
uint16_t default_slot(size_t region_index);
uint32_t frequency_hz(size_t region_index, uint16_t slot);
uint16_t slot_for_frequency(size_t region_index, uint32_t frequency_hz);

const Selection& selection();
void load(NvsStore& store);
bool adopt(const char* region_code, uint32_t frequency_hz);
bool choose(size_t region_index, uint16_t slot, NvsStore& store);

void start_survey(uint32_t restore_frequency_hz, uint32_t now_ms);
uint32_t cancel_survey();
// Receiver task. `reading` is survey_channel_reading() for the current span; the span is retained only once it is ready.
SurveyStep service_survey(uint32_t now_ms, bool receiver_is_lora, ChannelReading reading);
// Receiver task, after esp_rtl_sdr_retune_hz() returned ESP_OK (the call waits out the driver's drain, so now_ms is after the
// retune). Starts the settle window of the span being measured. Ignored unless a span is armed and not yet settled.
void note_survey_tuned(uint32_t now_ms);
// Receiver task: the channel reading for the span being sampled. ready is false until enough IQ from the settled window has arrived.
ChannelReading survey_channel_reading(uint32_t now_ms);
// DSP task, once per IQ block: adds the block to the current span's channel sums while the span's window is open. Cheap when no
// survey is waiting for a sample.
void offer_survey_iq(const uint8_t* iq, size_t bytes, uint32_t sample_rate_sps, uint32_t now_ms);
bool survey_active();
uint8_t survey_progress();
uint8_t survey_span_count();
uint8_t survey_result_count();
SurveyResult survey_result(uint8_t index);

bool self_check();

}  // namespace orcsdr::lora_channel

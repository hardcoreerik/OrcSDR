#include "lora_native_decoder.hpp"

#include "rf_analysis.hpp"

#include <dsps_fft2r.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <psa/crypto.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <iterator>
#include <numeric>

namespace orcsdr::lora_native {
namespace {

bool candidate_is_conclusive(size_t found, const Stats& stats) {
  return found != 0 || stats.crc_ok != 0 ||
         (!stats.truncated && (stats.preambles != 0 || stats.header_failures != 0));
}

void merge_profile(Stats* destination, const Stats& source) {
  if (destination == nullptr) return;
#define ADD_PROFILE(field) destination->field += source.field
  ADD_PROFILE(preparation_millis);
  ADD_PROFILE(filter_millis);
  ADD_PROFILE(resample_millis);
  ADD_PROFILE(preamble_search_millis);
  ADD_PROFILE(sync_cfo_millis);
  ADD_PROFILE(timing_header_millis);
  ADD_PROFILE(payload_symbols_millis);
  ADD_PROFILE(payload_decode_millis);
  ADD_PROFILE(payload_fec_millis);
  ADD_PROFILE(crc_millis);
  ADD_PROFILE(mesh_millis);
  ADD_PROFILE(fft_calls);
  ADD_PROFILE(preamble_windows);
  ADD_PROFILE(timing_offsets);
  ADD_PROFILE(cfo_hypotheses);
  ADD_PROFILE(clock_hypotheses);
  ADD_PROFILE(header_candidates);
  ADD_PROFILE(payload_candidates);
  ADD_PROFILE(symbols_processed);
  ADD_PROFILE(candidate_passes);
  ADD_PROFILE(full_capture_passes);
  ADD_PROFILE(full_fallbacks);
  ADD_PROFILE(cfo_retry_passes);
  ADD_PROFILE(recovery_attempted);
  ADD_PROFILE(recovery_symbols_considered);
  ADD_PROFILE(recovery_candidates_tested);
  ADD_PROFILE(recovery_success);
#undef ADD_PROFILE
  destination->candidate_accepted |= source.candidate_accepted;
  destination->candidate_rejected |= source.candidate_rejected;
  destination->candidate_truncated |= source.candidate_truncated;
  destination->recovery_exhausted |= source.recovery_exhausted;
  destination->workspace_failed |= source.workspace_failed;
}

constexpr uint32_t kDecodeRate = 500000;
constexpr uint8_t kMinSf = 7;
constexpr uint8_t kMaxSf = 12;
constexpr size_t kFftPadding = 4;
// The preamble search only needs a peak bin that stays constant from window to
// window, so it runs a 1x FFT (1/4 the data of the padded one the sync, header and
// payload stages use for fractional-bin accuracy).
constexpr size_t kSearchPadding = 1;
constexpr size_t kMaxFft = (1u << (kMaxSf + 1u)) * kFftPadding;
constexpr int kTimingSearchSamples = 4;
constexpr int16_t kPayloadClockPpm[] = {0, -25, 25, -50, 50, -100, 100};
constexpr float kLoraLowpass[][5] = {
    {1.55166027e-05f, 3.10332055e-05f, 1.55166027e-05f, -0.794469113f, 0.162197278f},
    {1.0f, 2.0f, 1.0f, -0.828439251f, 0.211890842f},
    {1.0f, 2.0f, 1.0f, -0.901782183f, 0.319181301f},
    {1.0f, 2.0f, 1.0f, -1.02691495f, 0.502233045f},
    {1.0f, 2.0f, 1.0f, -1.22708148f, 0.795048706f},
};
constexpr size_t kMaxBytes = 257;
constexpr size_t kMaxNibbles = kMaxBytes * 2;
constexpr size_t kRecoveryAlternateCapacity = 300;
constexpr uint32_t kMaxWeakRecoveryCandidates = 1;
constexpr uint8_t kDefaultPsk[] = {
    0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
    0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01,
};

struct TaskWorkspace {
  Packet packets[kMaxPacketsPerCapture]{};
  Stats stats{};
};

struct Scratch {
  TaskWorkspace* task = nullptr;
  float* fft = nullptr;
  float* downchirp = nullptr;
  float* twiddle = nullptr;
  float* twiddle_coarse = nullptr;
  size_t coarse_fft_size = 0;
  uint8_t* resampled = nullptr;
  size_t resampled_capacity = 0;
  uint8_t sf = 0;
  size_t symbol_samples = 0;
  size_t fft_size = 0;
  SymbolAlternateMetric* recovery_alternates = nullptr;
  SymbolAlternateMetric* trace_alternate_metrics = nullptr;
};

Scratch g_scratch{};

using ScratchAllocator = void* (*)(size_t, uint32_t);
bool allocate_fixed_scratch(Scratch* scratch, ScratchAllocator allocator);

uint32_t g_failed_allocation_calls = 0;
uint32_t g_failed_allocation_caps = 0;

void* fail_scratch_allocation(size_t, uint32_t caps) {
  ++g_failed_allocation_calls;
  g_failed_allocation_caps = caps;
  return nullptr;
}

bool recovery_budget_available(uint32_t candidates_tested) {
  return candidates_tested < kMaxWeakRecoveryCandidates;
}

void free_fixed_scratch(Scratch* scratch) {
  if (scratch == nullptr) return;
  heap_caps_free(scratch->task);
  heap_caps_free(scratch->fft);
  heap_caps_free(scratch->downchirp);
  heap_caps_free(scratch->twiddle);
  heap_caps_free(scratch->twiddle_coarse);
  heap_caps_free(scratch->recovery_alternates);
  heap_caps_free(scratch->trace_alternate_metrics);
  scratch->task = nullptr;
  scratch->fft = nullptr;
  scratch->downchirp = nullptr;
  scratch->twiddle = nullptr;
  scratch->twiddle_coarse = nullptr;
  scratch->recovery_alternates = nullptr;
  scratch->trace_alternate_metrics = nullptr;
}

bool allocate_fixed_scratch(Scratch* scratch, ScratchAllocator allocator) {
  if (scratch == nullptr || allocator == nullptr) return false;
  free_fixed_scratch(scratch);
  constexpr uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
  scratch->task = static_cast<TaskWorkspace*>(allocator(sizeof(TaskWorkspace), caps));
  if (scratch->task == nullptr) return false;
  scratch->fft = static_cast<float*>(allocator(sizeof(float) * kMaxFft * 2, caps));
  if (scratch->fft == nullptr) {
    free_fixed_scratch(scratch);
    return false;
  }
  scratch->downchirp = static_cast<float*>(allocator(sizeof(float) * kMaxFft * 2, caps));
  if (scratch->downchirp == nullptr) {
    free_fixed_scratch(scratch);
    return false;
  }
  scratch->twiddle = static_cast<float*>(allocator(sizeof(float) * kMaxFft, caps));
  if (scratch->twiddle == nullptr) {
    free_fixed_scratch(scratch);
    return false;
  }
  scratch->twiddle_coarse = static_cast<float*>(
      allocator(sizeof(float) * (kMaxFft / kFftPadding) * kSearchPadding, caps));
  if (scratch->twiddle_coarse == nullptr) {
    free_fixed_scratch(scratch);
    return false;
  }
  scratch->recovery_alternates = static_cast<SymbolAlternateMetric*>(allocator(
      sizeof(SymbolAlternateMetric) * kRecoveryAlternateCapacity, caps));
  scratch->trace_alternate_metrics = static_cast<SymbolAlternateMetric*>(allocator(
      sizeof(SymbolAlternateMetric) * 128, caps));
  if (scratch->recovery_alternates == nullptr || scratch->trace_alternate_metrics == nullptr ||
      !esp_ptr_external_ram(scratch->task) ||
      !esp_ptr_external_ram(scratch->fft) ||
      !esp_ptr_external_ram(scratch->downchirp) || !esp_ptr_external_ram(scratch->twiddle) ||
      !esp_ptr_external_ram(scratch->recovery_alternates) ||
      !esp_ptr_external_ram(scratch->trace_alternate_metrics)) {
    free_fixed_scratch(scratch);
    return false;
  }
  return true;
}

size_t allocated_bytes(const void* allocation) {
  return allocation == nullptr ? 0 : heap_caps_get_allocated_size(const_cast<void*>(allocation));
}

uint32_t now_millis() {
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

void copy_literal(char* output, size_t output_size, const char* text) {
  if (output == nullptr || output_size == 0) return;
  std::strncpy(output, text, output_size - 1);
  output[output_size - 1] = '\0';
}

uint32_t read_le32(const uint8_t* value) {
  return static_cast<uint32_t>(value[0]) |
         (static_cast<uint32_t>(value[1]) << 8) |
         (static_cast<uint32_t>(value[2]) << 16) |
         (static_cast<uint32_t>(value[3]) << 24);
}

void write_le32(uint8_t* value, uint32_t input) {
  value[0] = static_cast<uint8_t>(input);
  value[1] = static_cast<uint8_t>(input >> 8);
  value[2] = static_cast<uint8_t>(input >> 16);
  value[3] = static_cast<uint8_t>(input >> 24);
}

uint8_t parity(uint16_t value) {
  value ^= value >> 8;
  value ^= value >> 4;
  value ^= value >> 2;
  value ^= value >> 1;
  return static_cast<uint8_t>(value & 1u);
}

bool read_varint(const uint8_t* data, size_t size, size_t* offset, uint64_t* value) {
  if (data == nullptr || offset == nullptr || value == nullptr) return false;
  uint64_t result = 0;
  for (uint8_t shift = 0; shift < 64 && *offset < size; shift += 7) {
    const uint8_t byte = data[(*offset)++];
    result |= static_cast<uint64_t>(byte & 0x7fu) << shift;
    if ((byte & 0x80u) == 0) {
      *value = result;
      return true;
    }
  }
  return false;
}

bool skip_field(const uint8_t* data, size_t size, size_t* offset, uint8_t wire) {
  uint64_t length = 0;
  switch (wire) {
    case 0: return read_varint(data, size, offset, &length);
    case 1:
      if (*offset + 8 > size) return false;
      *offset += 8;
      return true;
    case 2:
      if (!read_varint(data, size, offset, &length) || length > size - *offset) return false;
      *offset += static_cast<size_t>(length);
      return true;
    case 5:
      if (*offset + 4 > size) return false;
      *offset += 4;
      return true;
    default: return false;
  }
}

void copy_text(char* output, size_t output_size, const uint8_t* input, size_t input_size) {
  if (output == nullptr || output_size == 0) return;
  const size_t count = std::min(input_size, output_size - 1);
  for (size_t i = 0; i < count; ++i) {
    const uint8_t value = input[i];
    output[i] = value >= 0x20 && value != 0x7f ? static_cast<char>(value) : ' ';
  }
  output[count] = '\0';
}

bool parse_data(const uint8_t* data, size_t size, uint16_t* port, const uint8_t** payload,
                size_t* payload_size) {
  if (port == nullptr || payload == nullptr || payload_size == nullptr) return false;
  bool have_port = false;
  bool have_payload = false;
  size_t offset = 0;
  while (offset < size) {
    uint64_t tag = 0;
    if (!read_varint(data, size, &offset, &tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wire = static_cast<uint8_t>(tag & 7u);
    if (field == 1 && wire == 0) {
      uint64_t value = 0;
      if (!read_varint(data, size, &offset, &value) || value > 511) return false;
      *port = static_cast<uint16_t>(value);
      have_port = true;
    } else if (field == 2 && wire == 2) {
      uint64_t length = 0;
      if (!read_varint(data, size, &offset, &length) || length > size - offset) return false;
      *payload = data + offset;
      *payload_size = static_cast<size_t>(length);
      offset += *payload_size;
      have_payload = true;
    } else if (!skip_field(data, size, &offset, wire)) {
      return false;
    }
  }
  return have_port && have_payload;
}

bool decrypt_ctr(const uint8_t* encrypted, size_t encrypted_size, const uint8_t* key,
                 size_t key_size, uint32_t sender, uint32_t packet_id, uint8_t* output) {
  if (encrypted == nullptr || output == nullptr || key == nullptr ||
      (key_size != 16 && key_size != 32)) return false;
  uint8_t nonce[16]{};
  write_le32(nonce, packet_id);
  write_le32(nonce + 8, sender);
  if (psa_crypto_init() != PSA_SUCCESS) return false;
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attributes, PSA_KEY_TYPE_AES);
  psa_set_key_bits(&attributes, key_size * 8);
  psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_DECRYPT);
  psa_set_key_algorithm(&attributes, PSA_ALG_CTR);
  psa_key_id_t key_id = PSA_KEY_ID_NULL;
  const psa_status_t imported = psa_import_key(&attributes, key, key_size, &key_id);
  psa_reset_key_attributes(&attributes);
  if (imported != PSA_SUCCESS) return false;
  psa_cipher_operation_t operation = PSA_CIPHER_OPERATION_INIT;
  psa_status_t status = psa_cipher_decrypt_setup(&operation, key_id, PSA_ALG_CTR);
  if (status == PSA_SUCCESS) status = psa_cipher_set_iv(&operation, nonce, sizeof(nonce));
  size_t output_size = 0;
  if (status == PSA_SUCCESS)
    status = psa_cipher_update(&operation, encrypted, encrypted_size, output,
                               encrypted_size, &output_size);
  size_t tail_size = 0;
  if (status == PSA_SUCCESS)
    status = psa_cipher_finish(&operation, output + output_size,
                               encrypted_size - output_size, &tail_size);
  if (status != PSA_SUCCESS) psa_cipher_abort(&operation);
  psa_destroy_key(key_id);
  return status == PSA_SUCCESS && output_size + tail_size == encrypted_size;
}

bool parse_position(const uint8_t* data, size_t size, int32_t* latitude, int32_t* longitude) {
  if (latitude == nullptr || longitude == nullptr) return false;
  int32_t lat = 0;
  int32_t lon = 0;
  bool have_lat = false;
  bool have_lon = false;
  size_t offset = 0;
  while (offset < size) {
    uint64_t tag = 0;
    if (!read_varint(data, size, &offset, &tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wire = static_cast<uint8_t>(tag & 7u);
    if ((field == 1 || field == 2) && wire == 5) {
      if (offset + 4 > size) return false;
      const int32_t value = static_cast<int32_t>(read_le32(data + offset));
      offset += 4;
      if (field == 1) {
        lat = value;
        have_lat = true;
      } else {
        lon = value;
        have_lon = true;
      }
    } else if (!skip_field(data, size, &offset, wire)) {
      return false;
    }
  }
  if (!have_lat || !have_lon || (lat == 0 && lon == 0)) return false;
  *latitude = lat;
  *longitude = lon;
  return true;
}

void summarize_telemetry(const uint8_t* data, size_t size, char* output, size_t output_size) {
  int battery = -1;
  float voltage = -1.0f;
  size_t offset = 0;
  while (offset < size) {
    uint64_t tag = 0;
    if (!read_varint(data, size, &offset, &tag)) break;
    const uint8_t wire = static_cast<uint8_t>(tag & 7u);
    if (wire != 2) {
      if (!skip_field(data, size, &offset, wire)) break;
      continue;
    }
    uint64_t length = 0;
    if (!read_varint(data, size, &offset, &length) || length > size - offset) break;
    const uint8_t* nested = data + offset;
    const size_t nested_size = static_cast<size_t>(length);
    offset += nested_size;
    size_t nested_offset = 0;
    while (nested_offset < nested_size) {
      uint64_t nested_tag = 0;
      if (!read_varint(nested, nested_size, &nested_offset, &nested_tag)) break;
      const uint32_t field = static_cast<uint32_t>(nested_tag >> 3);
      const uint8_t nested_wire = static_cast<uint8_t>(nested_tag & 7u);
      if (field == 1 && nested_wire == 0) {
        uint64_t value = 0;
        if (!read_varint(nested, nested_size, &nested_offset, &value)) break;
        battery = value <= 100 ? static_cast<int>(value) : -1;
      } else if (field == 2 && nested_wire == 5 && nested_offset + 4 <= nested_size) {
        const uint32_t bits = read_le32(nested + nested_offset);
        std::memcpy(&voltage, &bits, sizeof(voltage));
        nested_offset += 4;
      } else if (!skip_field(nested, nested_size, &nested_offset, nested_wire)) {
        break;
      }
    }
  }
  if (battery >= 0 && voltage > 0.0f) {
    snprintf(output, output_size, "Battery %d%%  %.2fV", battery, static_cast<double>(voltage));
  } else if (battery >= 0) {
    snprintf(output, output_size, "Battery %d%%", battery);
  } else if (voltage > 0.0f) {
    snprintf(output, output_size, "Voltage %.2fV", static_cast<double>(voltage));
  } else {
    strlcpy(output, "TELEMETRY", output_size);
  }
}

void parse_node_info(const uint8_t* data, size_t size, Packet* packet) {
  size_t offset = 0;
  while (offset < size) {
    uint64_t tag = 0;
    if (!read_varint(data, size, &offset, &tag)) return;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wire = static_cast<uint8_t>(tag & 7u);
    if ((field == 2 || field == 3) && wire == 2) {
      uint64_t length = 0;
      if (!read_varint(data, size, &offset, &length) || length > size - offset) return;
      char* output = field == 2 ? packet->long_name : packet->short_name;
      const size_t output_size = field == 2 ? sizeof(packet->long_name)
                                             : sizeof(packet->short_name);
      copy_text(output, output_size, data + offset, static_cast<size_t>(length));
      offset += static_cast<size_t>(length);
    } else if (!skip_field(data, size, &offset, wire)) {
      return;
    }
  }
}

void summarize_packet(uint16_t port, const uint8_t* payload, size_t payload_size,
                      Packet* packet) {
  if (packet == nullptr) return;
  if (port == 1 || port == 7) {
    copy_text(packet->text, sizeof(packet->text), payload, payload_size);
  } else if (port == 3) {
    if (parse_position(payload, payload_size, &packet->latitude_e7, &packet->longitude_e7)) {
      snprintf(packet->text, sizeof(packet->text), "GPS %.5f, %.5f",
               packet->latitude_e7 / 10000000.0, packet->longitude_e7 / 10000000.0);
    } else {
      copy_literal(packet->text, sizeof(packet->text), "POSITION");
    }
  } else if (port == 67) {
    summarize_telemetry(payload, payload_size, packet->text, sizeof(packet->text));
  } else if (port == 4) {
    parse_node_info(payload, payload_size, packet);
    copy_literal(packet->text, sizeof(packet->text), "NODEINFO");
  } else if (port == 5) {
    copy_literal(packet->text, sizeof(packet->text), "ROUTING");
  } else {
    snprintf(packet->text, sizeof(packet->text), "PORT %u", static_cast<unsigned>(port));
  }
}

uint16_t rotate_left(uint16_t value, uint8_t amount, uint8_t width) {
  if (amount == 0) return value;
  const uint16_t mask = static_cast<uint16_t>((1u << width) - 1u);
  return static_cast<uint16_t>(((value << amount) & mask) | (value >> (width - amount)));
}

size_t deinterleave(const uint16_t* symbols, size_t symbol_count, uint8_t ppm,
                    uint16_t* codewords, size_t capacity) {
  if (symbols == nullptr || codewords == nullptr || ppm > capacity || ppm == 0) return 0;
  for (uint8_t column = 0; column < ppm; ++column) {
    uint16_t value = 0;
    for (size_t row = 0; row < symbol_count; ++row) {
      if (rotate_left(symbols[row], static_cast<uint8_t>(row % ppm), ppm) & (1u << column))
        value |= static_cast<uint16_t>(1u << row);
    }
    codewords[column] = value;
  }
  return ppm;
}

uint8_t hamming_decode(uint16_t codeword, uint8_t redundant_bits) {
  if (redundant_bits == 7 || redundant_bits == 8) {
    const uint8_t p2 = parity(codeword & 0b01001011);
    const uint8_t p3 = parity(codeword & 0b00010111);
    const uint8_t p5 = parity(codeword & 0b00101110);
    switch (static_cast<uint8_t>((p2 << 2) | (p3 << 1) | p5)) {
      case 3: codeword ^= 4; break;
      case 5: codeword ^= 8; break;
      case 6: codeword ^= 1; break;
      case 7: codeword ^= 2; break;
      default: break;
    }
  }
  return static_cast<uint8_t>(codeword & 0x0fu);
}

uint16_t gray_code(uint16_t symbol, size_t index, uint8_t sf) {
  const uint16_t mask = static_cast<uint16_t>((1u << sf) - 1u);
  uint16_t value = index < 8 ? static_cast<uint16_t>(symbol / 4u)
                              : static_cast<uint16_t>((symbol + mask) & mask);
  return static_cast<uint16_t>((value >> 1) ^ value);
}

bool parse_header(const uint16_t* symbols, uint8_t sf, uint8_t* payload_len, uint8_t* coding_rate,
                  bool* has_crc, uint8_t* initial_nibbles, size_t* initial_count) {
  uint16_t codewords[16]{};
  const size_t codeword_count = deinterleave(symbols, 8, static_cast<uint8_t>(sf - 2),
                                             codewords, std::size(codewords));
  if (codeword_count < 5) return false;
  uint8_t nibbles[16]{};
  for (size_t i = 0; i < codeword_count; ++i) nibbles[i] = hamming_decode(codewords[i], 8);
  *payload_len = static_cast<uint8_t>((nibbles[0] << 4) | nibbles[1]);
  *coding_rate = static_cast<uint8_t>(nibbles[2] >> 1);
  *has_crc = (nibbles[2] & 1u) != 0;
  if (*payload_len == 0 || *coding_rate < 1 || *coding_rate > 4) return false;
  static constexpr uint8_t kChecksum[5][12] = {
      {1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0},
      {1, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 1},
      {0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0},
      {0, 0, 1, 0, 0, 1, 0, 1, 0, 1, 1, 1},
      {0, 0, 0, 1, 0, 0, 1, 0, 1, 1, 1, 1},
  };
  uint8_t bits[12]{};
  for (size_t nibble = 0; nibble < 3; ++nibble)
    for (size_t bit = 0; bit < 4; ++bit)
      bits[nibble * 4 + bit] = static_cast<uint8_t>((nibbles[nibble] >> (3 - bit)) & 1u);
  const uint8_t received[5] = {
      static_cast<uint8_t>(nibbles[3] & 1u),
      static_cast<uint8_t>((nibbles[4] >> 3) & 1u),
      static_cast<uint8_t>((nibbles[4] >> 2) & 1u),
      static_cast<uint8_t>((nibbles[4] >> 1) & 1u),
      static_cast<uint8_t>(nibbles[4] & 1u),
  };
  for (size_t row = 0; row < 5; ++row) {
    uint8_t value = 0;
    for (size_t bit = 0; bit < 12; ++bit) value ^= static_cast<uint8_t>(kChecksum[row][bit] & bits[bit]);
    if (value != received[row]) return false;
  }
  *initial_count = codeword_count - 5;
  for (size_t i = 0; i < *initial_count; ++i) initial_nibbles[i] = nibbles[i + 5];
  return true;
}

bool parse_raw_header(const uint16_t* raw_symbols, uint8_t sf, uint8_t* payload_len,
                      uint8_t* coding_rate, bool* has_crc) {
  uint16_t gray[8]{};
  uint8_t initial[16]{};
  size_t initial_count = 0;
  for (size_t i = 0; i < std::size(gray); ++i) gray[i] = gray_code(raw_symbols[i], i, sf);
  return parse_header(gray, sf, payload_len, coding_rate, has_crc, initial, &initial_count);
}

void dewhiten(uint8_t* data, size_t size) {
  uint8_t reg = 0xff;
  for (size_t i = 0; i < size; ++i) {
    data[i] ^= reg;
    reg = static_cast<uint8_t>((reg << 1) ^ ((reg >> 7) & 1u) ^ ((reg >> 5) & 1u) ^
                               ((reg >> 4) & 1u) ^ ((reg >> 3) & 1u));
  }
}

uint16_t crc_xmodem(const uint8_t* data, size_t size) {
  uint16_t crc = 0;
  for (size_t i = 0; i < size; ++i) {
    crc ^= static_cast<uint16_t>(data[i]) << 8;
    for (uint8_t bit = 0; bit < 8; ++bit)
      crc = static_cast<uint16_t>((crc & 0x8000u) ? (crc << 1) ^ 0x1021u : crc << 1);
  }
  return crc;
}

bool phy_crc_matches(const uint8_t* data, size_t payload_len, const uint8_t* physical_crc) {
  if (payload_len < 2 || physical_crc == nullptr) return false;
  const uint16_t crc = crc_xmodem(data, payload_len - 2);
  const uint8_t low = static_cast<uint8_t>(crc) ^ data[payload_len - 1];
  const uint8_t high = static_cast<uint8_t>(crc >> 8) ^ data[payload_len - 2];
  return physical_crc[0] == low && physical_crc[1] == high;
}

bool configure_chirp(uint8_t sf, uint32_t bandwidth_hz) {
  if (sf < kMinSf || sf > kMaxSf || bandwidth_hz != 250000 ||
      g_scratch.downchirp == nullptr || g_scratch.twiddle == nullptr ||
      g_scratch.twiddle_coarse == nullptr)
    return false;
  const size_t symbol_samples = 1u << (sf + 1u);
  const size_t fft_size = symbol_samples * kFftPadding;
  if (g_scratch.sf == sf && g_scratch.fft_size == fft_size) return true;
  constexpr float kPi = 3.14159265358979323846f;
  const float bandwidth = static_cast<float>(bandwidth_hz);
  const float symbols = static_cast<float>(1u << sf);
  const float seconds_per_symbol = symbols / bandwidth;
  const float dfdt = -bandwidth / seconds_per_symbol;
  for (size_t i = 0; i < symbol_samples; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(kDecodeRate);
    const float phase = 2.0f * kPi * (bandwidth * 0.5f + 0.5f * dfdt * t) * t;
    g_scratch.downchirp[i * 2] = cosf(phase);
    g_scratch.downchirp[i * 2 + 1] = sinf(phase);
  }
  if (dsps_gen_w_r2_fc32(g_scratch.twiddle, static_cast<int>(fft_size)) != ESP_OK ||
      dsps_bit_rev_fc32_ansi(g_scratch.twiddle, static_cast<int>(fft_size / 2)) != ESP_OK)
    return false;
  const size_t coarse_size = symbol_samples * kSearchPadding;
  if (dsps_gen_w_r2_fc32(g_scratch.twiddle_coarse, static_cast<int>(coarse_size)) != ESP_OK ||
      dsps_bit_rev_fc32_ansi(g_scratch.twiddle_coarse, static_cast<int>(coarse_size / 2)) != ESP_OK)
    return false;
  g_scratch.coarse_fft_size = coarse_size;
  g_scratch.sf = sf;
  g_scratch.symbol_samples = symbol_samples;
  g_scratch.fft_size = fft_size;
  return true;
}

void interpolated_iq(const uint8_t* cu8, size_t samples, uint32_t sample_rate, size_t output_index,
                     float* real, float* imaginary) {
  // The capture is already resampled to kDecodeRate before any dechirp, so the
  // interpolation ratio is exactly 0 and the result is the sample itself. Skip
  // the 64-bit multiply, divide and modulo per sample (identical output).
  if (sample_rate == kDecodeRate) {
    *real = (static_cast<int>(cu8[output_index * 2]) - 127.5f) / 127.5f;
    *imaginary = (static_cast<int>(cu8[output_index * 2 + 1]) - 127.5f) / 127.5f;
    return;
  }
  // ponytail: linear resampling is the bounded baseline; use ESP-DSP polyphase FIR only if
  // archived-vector or weak-signal acceptance shows it is needed.
  const uint64_t scaled = static_cast<uint64_t>(output_index) * sample_rate;
  const size_t first = static_cast<size_t>(scaled / kDecodeRate);
  const uint32_t remainder = static_cast<uint32_t>(scaled % kDecodeRate);
  const size_t second = std::min(first + 1, samples - 1);
  const float ratio = static_cast<float>(remainder) / static_cast<float>(kDecodeRate);
  const float a_real = (static_cast<int>(cu8[first * 2]) - 127.5f) / 127.5f;
  const float a_imag = (static_cast<int>(cu8[first * 2 + 1]) - 127.5f) / 127.5f;
  const float b_real = (static_cast<int>(cu8[second * 2]) - 127.5f) / 127.5f;
  const float b_imag = (static_cast<int>(cu8[second * 2 + 1]) - 127.5f) / 127.5f;
  *real = a_real + (b_real - a_real) * ratio;
  *imaginary = a_imag + (b_imag - a_imag) * ratio;
}

bool filter_capture(const uint8_t* cu8, size_t samples, uint32_t sample_rate,
                    const uint8_t** output, size_t* output_samples) {
  if (cu8 == nullptr || output == nullptr || output_samples == nullptr || sample_rate != 960000)
    return false;
  if (g_scratch.resampled_capacity < samples) {
    if (g_scratch.resampled != nullptr) heap_caps_free(g_scratch.resampled);
    g_scratch.resampled = static_cast<uint8_t*>(
        heap_caps_malloc(samples * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    g_scratch.resampled_capacity = g_scratch.resampled == nullptr ? 0 : samples;
  }
  if (g_scratch.resampled == nullptr) return false;
  float i_state[std::size(kLoraLowpass)][2]{};
  float q_state[std::size(kLoraLowpass)][2]{};
  constexpr float kInvHalfScale = 1.0f / 127.5f;
  for (size_t index = 0; index < samples; ++index) {
    float real = (static_cast<int>(cu8[index * 2]) - 127.5f) * kInvHalfScale;
    float imaginary = (static_cast<int>(cu8[index * 2 + 1]) - 127.5f) * kInvHalfScale;
    // Fully unrolled so the five sections' state lives in registers instead of
    // being reloaded from the stack for every sample.
#pragma GCC unroll 5
    for (size_t section = 0; section < std::size(kLoraLowpass); ++section) {
      const float* coeffs = kLoraLowpass[section];
      const float filtered_real = coeffs[0] * real + i_state[section][0];
      i_state[section][0] = coeffs[1] * real - coeffs[3] * filtered_real + i_state[section][1];
      i_state[section][1] = coeffs[2] * real - coeffs[4] * filtered_real;
      const float filtered_imaginary = coeffs[0] * imaginary + q_state[section][0];
      q_state[section][0] = coeffs[1] * imaginary - coeffs[3] * filtered_imaginary + q_state[section][1];
      q_state[section][1] = coeffs[2] * imaginary - coeffs[4] * filtered_imaginary;
      real = filtered_real;
      imaginary = filtered_imaginary;
    }
    const float scaled_real = real * 127.5f + 127.5f;
    const float scaled_imaginary = imaginary * 127.5f + 127.5f;
    g_scratch.resampled[index * 2] = scaled_real <= 0.0f ? 0 : scaled_real >= 255.0f ? 255
                                         : static_cast<uint8_t>(scaled_real + 0.5f);
    g_scratch.resampled[index * 2 + 1] = scaled_imaginary <= 0.0f ? 0 : scaled_imaginary >= 255.0f ? 255
                                         : static_cast<uint8_t>(scaled_imaginary + 0.5f);
    if ((index & 0x3ffffu) == 0) vTaskDelay(1);
  }
  *output = g_scratch.resampled;
  *output_samples = samples;
  return true;
}

// Keep only the final 500 ksps samples; the two filtered neighbours suffice
// for the existing linear interpolation. Immutable callers retain their input;
// automatic jobs can reuse their exclusively owned, already-consumed samples.
bool compact_preprocess_capture(const uint8_t* cu8, size_t samples, uint32_t sample_rate,
                                const uint8_t** output, size_t* output_samples,
                                uint8_t* owned_capture = nullptr) {
  if (cu8 == nullptr || output == nullptr || output_samples == nullptr ||
      samples == 0 || sample_rate != 960000) return false;
  const size_t needed = static_cast<size_t>(static_cast<uint64_t>(samples) * kDecodeRate / sample_rate);
  if (needed == 0) return false;
  if (owned_capture == nullptr) {
    if (g_scratch.resampled_capacity < needed) {
      heap_caps_free(g_scratch.resampled);
      g_scratch.resampled = static_cast<uint8_t*>(
          heap_caps_malloc(needed * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      g_scratch.resampled_capacity = g_scratch.resampled == nullptr ? 0 : needed;
    }
    owned_capture = g_scratch.resampled;
  }
  if (owned_capture == nullptr) return false;
  float i_state[std::size(kLoraLowpass)][2]{};
  float q_state[std::size(kLoraLowpass)][2]{};
  constexpr float kInvHalfScale = 1.0f / 127.5f;
  const uint32_t gcd = std::gcd(sample_rate, kDecodeRate);
  const uint32_t step_num = sample_rate / gcd;
  const uint32_t step_den = kDecodeRate / gcd;
  size_t first = 0, written = 0;
  uint32_t reduced_remainder = 0;
  uint8_t previous[2]{};
  for (size_t index = 0; index < samples; ++index) {
    float real = (static_cast<int>(cu8[index * 2]) - 127.5f) * kInvHalfScale;
    float imaginary = (static_cast<int>(cu8[index * 2 + 1]) - 127.5f) * kInvHalfScale;
#pragma GCC unroll 5
    for (size_t section = 0; section < std::size(kLoraLowpass); ++section) {
      const float* coeffs = kLoraLowpass[section];
      const float filtered_real = coeffs[0] * real + i_state[section][0];
      i_state[section][0] = coeffs[1] * real - coeffs[3] * filtered_real + i_state[section][1];
      i_state[section][1] = coeffs[2] * real - coeffs[4] * filtered_real;
      const float filtered_imaginary = coeffs[0] * imaginary + q_state[section][0];
      q_state[section][0] = coeffs[1] * imaginary - coeffs[3] * filtered_imaginary + q_state[section][1];
      q_state[section][1] = coeffs[2] * imaginary - coeffs[4] * filtered_imaginary;
      real = filtered_real;
      imaginary = filtered_imaginary;
    }
    const float scaled_real = real * 127.5f + 127.5f;
    const float scaled_imaginary = imaginary * 127.5f + 127.5f;
    const uint8_t current[] = {
        scaled_real <= 0.0f ? uint8_t(0) : scaled_real >= 255.0f ? uint8_t(255)
                                                                  : static_cast<uint8_t>(scaled_real + 0.5f),
        scaled_imaginary <= 0.0f ? uint8_t(0) : scaled_imaginary >= 255.0f ? uint8_t(255)
                                                                            : static_cast<uint8_t>(scaled_imaginary + 0.5f)};
    if (written < needed && std::min(first + 1, samples - 1) == index) {
      const uint32_t remainder = reduced_remainder * gcd;
      for (size_t component = 0; component < 2; ++component) {
        const int a = first == index ? current[component] : previous[component];
        const int b = current[component];
        // Downsampling writes behind the input already consumed by the filter.
        owned_capture[written * 2 + component] = static_cast<uint8_t>(
            (a * static_cast<int>(kDecodeRate - remainder) + b * static_cast<int>(remainder) +
             static_cast<int>(kDecodeRate / 2)) / static_cast<int>(kDecodeRate));
      }
      ++written;
      reduced_remainder += step_num;
      first += reduced_remainder / step_den;
      reduced_remainder %= step_den;
    }
    std::memcpy(previous, current, sizeof(previous));
    if ((index & 0x3ffffu) == 0) vTaskDelay(1);
  }
  *output = owned_capture;
  *output_samples = written;
  return written == needed;
}

bool linear_resample_capture(const uint8_t* cu8, size_t samples, uint32_t sample_rate,
                             const uint8_t** output, size_t* output_samples) {
  if (cu8 == nullptr || output == nullptr || output_samples == nullptr || sample_rate < kDecodeRate)
    return false;
  const size_t needed = static_cast<size_t>(static_cast<uint64_t>(samples) * kDecodeRate / sample_rate);
  if (g_scratch.resampled_capacity < needed) {
    if (g_scratch.resampled != nullptr) heap_caps_free(g_scratch.resampled);
    g_scratch.resampled = static_cast<uint8_t*>(
        heap_caps_malloc(needed * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    g_scratch.resampled_capacity = g_scratch.resampled == nullptr ? 0 : needed;
  }
  if (g_scratch.resampled == nullptr) return false;
  // first/remainder advance incrementally by the reduced ratio instead of a
  // 64-bit multiply, divide and modulo per output sample (identical values).
  const uint32_t gcd = std::gcd(sample_rate, kDecodeRate);
  const uint32_t step_num = sample_rate / gcd;
  const uint32_t step_den = kDecodeRate / gcd;
  size_t first = 0;
  uint32_t reduced_remainder = 0;
  for (size_t index = 0; index < needed; ++index) {
    const size_t second = std::min(first + 1, samples - 1);
    const uint32_t remainder = reduced_remainder * gcd;
    for (size_t component = 0; component < 2; ++component) {
      const int a = cu8[first * 2 + component];
      const int b = cu8[second * 2 + component];
      g_scratch.resampled[index * 2 + component] = static_cast<uint8_t>(
          (a * static_cast<int>(kDecodeRate - remainder) + b * static_cast<int>(remainder) +
           static_cast<int>(kDecodeRate / 2)) / static_cast<int>(kDecodeRate));
    }
    reduced_remainder += step_num;
    if (reduced_remainder >= step_den) {
      first += reduced_remainder / step_den;
      reduced_remainder %= step_den;
    }
    if ((index & 0x3ffffu) == 0) vTaskDelay(1);
  }
  *output = g_scratch.resampled;
  *output_samples = needed;
  return true;
}

// Yield to lower-priority tasks (idle watchdog) on a time basis instead of every
// 1024 samples, which cost about 3 ms per window in scheduler round trips.
void yield_if_due() {
  static int64_t last_us = 0;
  const int64_t now = esp_timer_get_time();
  if (now - last_us < 30000) return;
  last_us = now;
  vTaskDelay(1);
}

// 1 = fast 1x preamble search (default), 4 = legacy 4x-padded search. A runtime
// switch so sensitivity can be compared on the same firmware (serial command).
std::atomic<size_t> g_search_padding{kSearchPadding};
// Diagnostic: shifts the centre of the header timing search by this many samples.
std::atomic<int> g_timing_bias{0};

bool dechirp_peak(const uint8_t* cu8, size_t samples, uint32_t sample_rate, size_t start,
                  bool input_is_up, uint16_t* peak, float* height, float cfo_hz = 0.0f,
                  bool coarse = false) {
  if (peak == nullptr || height == nullptr || g_scratch.fft == nullptr || g_scratch.fft_size == 0)
    return false;
  const size_t n = coarse ? g_scratch.coarse_fft_size : g_scratch.fft_size;
  float* const twiddle = coarse ? g_scratch.twiddle_coarse : g_scratch.twiddle;
  const size_t symbol_samples = g_scratch.symbol_samples;
  const uint64_t output_samples = static_cast<uint64_t>(samples) * kDecodeRate / sample_rate;
  if (start + symbol_samples > output_samples) return false;
  float phase_real = 1.0f;
  float phase_imaginary = 0.0f;
  float step_real = 1.0f;
  float step_imaginary = 0.0f;
  if (cfo_hz != 0.0f) {
    constexpr float kTwoPi = 6.28318530717958647692f;
    const float phase = -kTwoPi * cfo_hz * static_cast<float>(start) / kDecodeRate;
    const float step = -kTwoPi * cfo_hz / kDecodeRate;
    phase_real = cosf(phase);
    phase_imaginary = sinf(phase);
    step_real = cosf(step);
    step_imaginary = sinf(step);
  }
  std::memset(g_scratch.fft, 0, sizeof(float) * n * 2);
  for (size_t i = 0; i < symbol_samples; ++i) {
    if ((i & 0x3ffu) == 0) yield_if_due();
    float real = 0;
    float imaginary = 0;
    interpolated_iq(cu8, samples, sample_rate, start + i, &real, &imaginary);
    if (cfo_hz != 0.0f) {
      const float corrected_real = real * phase_real - imaginary * phase_imaginary;
      imaginary = real * phase_imaginary + imaginary * phase_real;
      real = corrected_real;
      const float next_real = phase_real * step_real - phase_imaginary * step_imaginary;
      phase_imaginary = phase_real * step_imaginary + phase_imaginary * step_real;
      phase_real = next_real;
    }
    const float chirp_real = g_scratch.downchirp[i * 2];
    const float chirp_imag = input_is_up ? g_scratch.downchirp[i * 2 + 1]
                                         : -g_scratch.downchirp[i * 2 + 1];
    g_scratch.fft[i * 2] = real * chirp_real - imaginary * chirp_imag;
    g_scratch.fft[i * 2 + 1] = real * chirp_imag + imaginary * chirp_real;
  }
  // arp4 is the ESP32-P4 build of the same radix-2 transform (same twiddle table
  // and data layout) with hardware loops and fused multiply-add.
  if (dsps_fft2r_fc32_arp4_(g_scratch.fft, static_cast<int>(n), twiddle) != ESP_OK ||
      dsps_bit_rev_fc32(g_scratch.fft, static_cast<int>(n)) != ESP_OK) return false;
  const size_t bin_count = n / 2;
  float best = -1.0f;
  size_t best_bin = 0;
  for (size_t bin = 0; bin < bin_count; ++bin) {
    const float a_real = g_scratch.fft[bin * 2];
    const float a_imag = g_scratch.fft[bin * 2 + 1];
    const float b_real = g_scratch.fft[(bin + bin_count) * 2];
    const float b_imag = g_scratch.fft[(bin + bin_count) * 2 + 1];
    const float magnitude = sqrtf(a_real * a_real + a_imag * a_imag) +
                            sqrtf(b_real * b_real + b_imag * b_imag);
    if (magnitude > best) {
      best = magnitude;
      best_bin = bin;
    }
  }
  *peak = static_cast<uint16_t>(best_bin);
  *height = best;
  return true;
}

uint16_t peak_to_symbol(uint16_t peak, uint16_t preamble_peak, size_t fft_bins, size_t bins) {
  const size_t delta = (static_cast<size_t>(peak) + fft_bins - preamble_peak) % fft_bins;
  return static_cast<uint16_t>(((delta + kFftPadding / 2) / kFftPadding) % bins);
}

float folded_fft_magnitude(size_t bin, size_t fft_bins) {
  const float a_real = g_scratch.fft[bin * 2];
  const float a_imaginary = g_scratch.fft[bin * 2 + 1];
  const float b_real = g_scratch.fft[(bin + fft_bins) * 2];
  const float b_imaginary = g_scratch.fft[(bin + fft_bins) * 2 + 1];
  return sqrtf(a_real * a_real + a_imaginary * a_imaginary) +
         sqrtf(b_real * b_real + b_imaginary * b_imaginary);
}

float refined_cfo_hz(uint16_t peak, size_t fft_bins, uint32_t bandwidth_hz) {
  if (g_scratch.fft == nullptr || fft_bins == 0) return 0.0f;
  const size_t center = peak;
  const float left = folded_fft_magnitude((center + fft_bins - 1) % fft_bins, fft_bins);
  const float middle = folded_fft_magnitude(center, fft_bins);
  const float right = folded_fft_magnitude((center + 1) % fft_bins, fft_bins);
  const float denominator = left - 2.0f * middle + right;
  const float fraction = fabsf(denominator) < 1.0e-6f
                             ? 0.0f
                             : std::clamp(0.5f * (left - right) / denominator, -0.5f, 0.5f);
  float signed_peak = static_cast<float>(peak) + fraction;
  if (signed_peak + 1.0f > static_cast<float>(fft_bins) * 0.5f) signed_peak -= fft_bins;
  return signed_peak * bandwidth_hz / fft_bins;
}

bool align_sync(size_t* sync, uint16_t peak, size_t fft_bins) {
  if (sync == nullptr) return false;
  const int32_t signed_peak = peak + 1 > fft_bins / 2
                                  ? static_cast<int32_t>(peak) - static_cast<int32_t>(fft_bins)
                                  : static_cast<int32_t>(peak);
  const int32_t shift = static_cast<int32_t>(lroundf(
      static_cast<float>(signed_peak) / static_cast<float>(kFftPadding)));
  if (shift < 0 && *sync < static_cast<size_t>(-shift)) return false;
  *sync = static_cast<size_t>(static_cast<int64_t>(*sync) + shift);
  return true;
}

size_t symbol_count(uint8_t payload_len, uint8_t coding_rate, bool has_crc, uint8_t sf) {
  int total = 2 * payload_len - sf + 7 + (has_crc ? 4 : 0);
  const int groups = total <= 0 ? 0 : (total + sf - 1) / sf;
  return 8u + static_cast<size_t>(groups) * (coding_rate + 4u);
}

bool decode_symbols(const uint16_t* raw_symbols, size_t raw_count, uint8_t sf, uint8_t* data,
                    size_t* data_size, bool* crc_ok, Stats* stats) {
  if (raw_symbols == nullptr || data == nullptr || data_size == nullptr || crc_ok == nullptr ||
      raw_count < 8) return false;
  uint16_t gray[300]{};
  if (raw_count > std::size(gray)) return false;
  for (size_t i = 0; i < raw_count; ++i) gray[i] = gray_code(raw_symbols[i], i, sf);
  uint8_t nibbles[kMaxNibbles]{};
  uint16_t codewords[16]{};
  uint8_t payload_len = 0;
  uint8_t coding_rate = 0;
  bool has_crc = false;
  size_t nibble_count = 0;
  if (!parse_header(gray, sf, &payload_len, &coding_rate, &has_crc, nibbles, &nibble_count))
    return false;
  const uint32_t fec_started = now_millis();
  const uint8_t redundant_bits = static_cast<uint8_t>(coding_rate + 4);
  for (size_t start = 8; start + redundant_bits <= raw_count; start += redundant_bits) {
    const size_t count = deinterleave(gray + start, redundant_bits, sf, codewords,
                                      std::size(codewords));
    if (count == 0 || nibble_count + count > std::size(nibbles)) return false;
    for (size_t i = 0; i < count; ++i) nibbles[nibble_count++] = hamming_decode(codewords[i], redundant_bits);
  }
  if (stats != nullptr) stats->payload_fec_millis += now_millis() - fec_started;
  if ((nibble_count & 1u) != 0) ++nibble_count;
  const size_t byte_count = nibble_count / 2;
  if (byte_count < static_cast<size_t>(payload_len) + (has_crc ? 2u : 0u) || byte_count > kMaxBytes)
    return false;
  for (size_t i = 0; i < byte_count; ++i)
    data[i] = static_cast<uint8_t>(nibbles[i * 2] | (nibbles[i * 2 + 1] << 4));
  dewhiten(data, has_crc ? payload_len : byte_count);
  *data_size = payload_len;
  const uint32_t crc_started = now_millis();
  *crc_ok = !has_crc || phy_crc_matches(data, payload_len, data + payload_len);
  if (stats != nullptr) stats->crc_millis += now_millis() - crc_started;
  return true;
}

void record_fft_trace(Stats* stats, uint16_t symbol_index, uint16_t best_bin,
                      size_t fft_bins) {
  if (stats == nullptr || stats->trace_fft_count >= std::size(stats->trace_fft)) return;
  auto& trace = stats->trace_fft[stats->trace_fft_count++];
  trace.symbol_index = symbol_index;
  trace.best_bin = best_bin;
  trace.best_magnitude = folded_fft_magnitude(best_bin, fft_bins);
  for (size_t bin = 0; bin < fft_bins; ++bin) {
    if (bin == best_bin) continue;
    const float magnitude = folded_fft_magnitude(bin, fft_bins);
    if (magnitude > trace.second_magnitude) {
      trace.second_magnitude = magnitude;
      trace.second_bin = static_cast<uint16_t>(bin);
    }
  }
  for (int offset = -2; offset <= 2; ++offset)
    trace.neighbors[offset + 2] = folded_fft_magnitude(
        (best_bin + fft_bins + offset) % fft_bins, fft_bins);
}

SymbolAlternateMetric find_symbol_alternate(uint16_t symbol_index, uint16_t best_bin,
                                            uint16_t preamble_peak, size_t fft_bins,
                                            size_t bins) {
  const uint16_t primary = peak_to_symbol(best_bin, preamble_peak, fft_bins, bins);
  float alternate_magnitude = -1.0f;
  uint16_t alternate_symbol = 0;
  for (size_t bin = 0; bin < fft_bins; ++bin) {
    const uint16_t symbol = peak_to_symbol(static_cast<uint16_t>(bin), preamble_peak,
                                           fft_bins, bins);
    if (symbol == primary) continue;
    const float magnitude = folded_fft_magnitude(bin, fft_bins);
    if (magnitude > alternate_magnitude) {
      alternate_magnitude = magnitude;
      alternate_symbol = symbol;
    }
  }
  const float primary_magnitude = folded_fft_magnitude(best_bin, fft_bins);
  SymbolAlternateMetric trace{};
  trace.symbol_index = symbol_index;
  trace.alternate_symbol = alternate_symbol;
  trace.ratio_milli = alternate_magnitude > 0.0f
      ? static_cast<uint16_t>(std::clamp(
            lroundf(primary_magnitude / alternate_magnitude * 1000.0f), 0l, 65535l))
      : 0;
  trace.primary_magnitude = primary_magnitude;
  trace.alternate_magnitude = alternate_magnitude;
  return trace;
}

size_t apply_lower_alternates(uint16_t* symbols, size_t symbol_count,
                              const SymbolAlternateMetric* alternates,
                              size_t alternate_count, size_t bins) {
  if (symbols == nullptr || alternates == nullptr || bins == 0) return 0;
  size_t changed = 0;
  for (size_t i = 0; i < alternate_count; ++i) {
    const auto& alternate = alternates[i];
    if (alternate.symbol_index >= symbol_count) continue;
    uint16_t& primary = symbols[alternate.symbol_index];
    if ((static_cast<size_t>(alternate.alternate_symbol) + 1u) % bins != primary) continue;
    primary = alternate.alternate_symbol;
    ++changed;
  }
  return changed;
}

bool measured_dechirp_peak(const uint8_t* cu8, size_t samples, uint32_t sample_rate, size_t start,
                           bool input_is_up, uint16_t* peak, float* height, float cfo_hz,
                           Stats* stats, bool coarse = false) {
  if (stats != nullptr) ++stats->fft_calls;
  return dechirp_peak(cu8, samples, sample_rate, start, input_is_up, peak, height, cfo_hz, coarse);
}

bool decode_mesh(const uint8_t* data, size_t size, const Config& config, Packet* packet) {
  if (data == nullptr || packet == nullptr || size <= 16) return false;
  packet->destination = read_le32(data);
  packet->sender = read_le32(data + 4);
  packet->packet_id = read_le32(data + 8);
  const uint8_t* encrypted = data + 16;
  const size_t encrypted_size = size - 16;
  uint8_t plain[kMaxBytes]{};
  const uint8_t* payload = nullptr;
  size_t payload_size = 0;
  uint16_t port = 0;
  if (parse_data(encrypted, encrypted_size, &port, &payload, &payload_size)) {
    packet->encrypted = false;
  } else {
    const uint8_t* keys[] = {config.authorized_psk, kDefaultPsk};
    const size_t key_sizes[] = {config.authorized_psk_bytes, sizeof(kDefaultPsk)};
    bool decoded = false;
    for (size_t key = 0; key < std::size(keys); ++key) {
      if (keys[key] == nullptr || (key_sizes[key] != 16 && key_sizes[key] != 32) ||
          !decrypt_ctr(encrypted, encrypted_size, keys[key], key_sizes[key], packet->sender,
                       packet->packet_id, plain) ||
          !parse_data(plain, encrypted_size, &port, &payload, &payload_size)) continue;
      decoded = true;
      packet->encrypted = true;
      break;
    }
    if (!decoded) {
      packet->encrypted = true;
      copy_literal(packet->text, sizeof(packet->text), "ENCRYPTED FRAME");
      return true;
    }
  }
  packet->port = port;
  summarize_packet(port, payload, payload_size, packet);
  return true;
}

}  // namespace

void release_capture_workspace() {
  heap_caps_free(g_scratch.resampled);
  g_scratch.resampled = nullptr;
  g_scratch.resampled_capacity = 0;
}

size_t capture_workspace_bytes() { return g_scratch.resampled_capacity * 2; }

bool initialize() {
  if (g_scratch.fft != nullptr && g_scratch.downchirp != nullptr && g_scratch.twiddle != nullptr &&
      g_scratch.recovery_alternates != nullptr) {
    return esp_ptr_external_ram(g_scratch.fft) && esp_ptr_external_ram(g_scratch.downchirp) &&
           esp_ptr_external_ram(g_scratch.twiddle) &&
           esp_ptr_external_ram(g_scratch.recovery_alternates) && rf_analysis::initialize_fft();
  }
  if (!allocate_fixed_scratch(&g_scratch, heap_caps_malloc) || !rf_analysis::initialize_fft()) {
    free_fixed_scratch(&g_scratch);
    return false;
  }
  return true;
}

void set_search_padding(size_t padding) {
  g_search_padding.store(padding == kFftPadding ? kFftPadding : kSearchPadding,
                         std::memory_order_relaxed);
}

size_t search_padding() { return g_search_padding.load(std::memory_order_relaxed); }

void set_timing_bias(int samples) {
  g_timing_bias.store(std::clamp(samples, -4, 4), std::memory_order_relaxed);
}

int timing_bias() { return g_timing_bias.load(std::memory_order_relaxed); }

size_t psram_bytes() {
  return allocated_bytes(g_scratch.task) + allocated_bytes(g_scratch.fft) +
         allocated_bytes(g_scratch.downchirp) +
         allocated_bytes(g_scratch.twiddle) + allocated_bytes(g_scratch.resampled) +
         allocated_bytes(g_scratch.recovery_alternates) +
         allocated_bytes(g_scratch.trace_alternate_metrics);
}

size_t fft_table_bytes() { return allocated_bytes(g_scratch.twiddle); }

size_t recovery_workspace_bytes() {
  return allocated_bytes(g_scratch.recovery_alternates) +
         allocated_bytes(g_scratch.trace_alternate_metrics);
}

size_t task_workspace_bytes() { return allocated_bytes(g_scratch.task); }

bool fft_table_in_psram() {
  return g_scratch.twiddle != nullptr && esp_ptr_external_ram(g_scratch.twiddle);
}

bool recovery_workspace_in_psram() {
  return g_scratch.recovery_alternates != nullptr &&
         g_scratch.trace_alternate_metrics != nullptr &&
         esp_ptr_external_ram(g_scratch.recovery_alternates) &&
         esp_ptr_external_ram(g_scratch.trace_alternate_metrics);
}

bool task_workspace_in_psram() {
  return g_scratch.task != nullptr && esp_ptr_external_ram(g_scratch.task);
}

Packet* task_packets() {
  return g_scratch.task == nullptr ? nullptr : g_scratch.task->packets;
}

Stats* task_stats() { return g_scratch.task == nullptr ? nullptr : &g_scratch.task->stats; }

static size_t decode_capture_pass(const uint8_t* cu8, size_t bytes, uint32_t sample_rate_sps,
                                  uint8_t spreading_factor, uint32_t bandwidth_hz,
                                  uint32_t frequency_hz, const Config& config, Packet* packets,
                                  size_t packet_capacity, Stats* stats, float phase_cfo_hz,
                                  bool preprocessed = false) {
  if (stats != nullptr) {
    ++stats->captures;
    stats->decode_millis = 0;
  }
  if (cu8 == nullptr || packets == nullptr || packet_capacity == 0 || (bytes & 1u) != 0 ||
      sample_rate_sps < kDecodeRate) return 0;
  const uint32_t started = now_millis();
  const uint32_t preparation_started = now_millis();
  if (!initialize() || !configure_chirp(spreading_factor, bandwidth_hz)) return 0;
  if (stats != nullptr) stats->preparation_millis += now_millis() - preparation_started;
  const uint8_t* decode_cu8 = cu8;
  size_t samples = bytes / 2;
  uint32_t decode_rate = sample_rate_sps;
  const uint8_t* filtered_cu8 = nullptr;
  size_t filtered_samples = 0;
  const uint8_t* resampled_cu8 = nullptr;
  size_t resampled_samples = 0;
  const uint32_t filter_started = now_millis();
  if (preprocessed) {
    if (sample_rate_sps != kDecodeRate || config.trace) return 0;
    resampled_cu8 = cu8;
    resampled_samples = samples;
  } else if (config.trace) {
    // Diagnostic replay retains the intermediate samples its trace reports.
    if (!filter_capture(cu8, samples, sample_rate_sps, &filtered_cu8, &filtered_samples)) {
      if (stats != nullptr) stats->workspace_failed = true;
      return 0;
    }
    if (stats != nullptr) stats->filter_millis += now_millis() - filter_started;
    const uint32_t resample_started = now_millis();
    if (!linear_resample_capture(filtered_cu8, filtered_samples, sample_rate_sps, &resampled_cu8,
                                &resampled_samples)) {
      if (stats != nullptr) stats->workspace_failed = true;
      return 0;
    }
    if (stats != nullptr) stats->resample_millis += now_millis() - resample_started;
  } else {
    if (!compact_preprocess_capture(cu8, samples, sample_rate_sps,
                                    &resampled_cu8, &resampled_samples)) {
      if (stats != nullptr) stats->workspace_failed = true;
      return 0;
    }
    // Filtering and interpolation share one loop in the live path.
    if (stats != nullptr) stats->filter_millis += now_millis() - filter_started;
  }
  decode_cu8 = resampled_cu8;
  samples = resampled_samples;
  decode_rate = kDecodeRate;
  if (stats != nullptr && config.trace) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < samples * 2; ++i) hash = (hash ^ decode_cu8[i]) * 16777619u;
    stats->trace_preprocess_fnv1a = hash;
  }
  // Dechirping linearly selects the 500 kS/s CSS grid from the original source.
  const size_t n = g_scratch.symbol_samples;
  const size_t fft_bins = g_scratch.fft_size / 2;
  const bool coarse_search = g_search_padding.load(std::memory_order_relaxed) != kFftPadding;
  const int timing_bias_snapshot = g_timing_bias.load(std::memory_order_relaxed);
  const size_t search_padding = coarse_search ? kSearchPadding : kFftPadding;
  const size_t search_bins = coarse_search ? g_scratch.coarse_fft_size / 2 : fft_bins;
  const size_t bins = 1u << spreading_factor;
  const uint64_t virtual_samples = static_cast<uint64_t>(samples) * kDecodeRate / decode_rate;
  const size_t preamble = 16;
  size_t start = 0;
  size_t found = 0;
  uint32_t work_units = 0;
  while (start + n * (preamble + 8) < virtual_samples && found < packet_capacity) {
    uint16_t previous_peak = 0;
    uint8_t matching = 0;
    bool preamble_found = false;
    size_t cursor = start;
    const uint64_t search_end = virtual_samples;
    const uint32_t preamble_started = now_millis();
    while (cursor + n * preamble < search_end) {
      uint16_t peak = 0;
      float height = 0;
      if (stats != nullptr) ++stats->preamble_windows;
      if (!measured_dechirp_peak(decode_cu8, samples, decode_rate, cursor, true, &peak, &height,
                                 phase_cfo_hz, stats, coarse_search)) break;
      const uint16_t delta = peak > previous_peak ? peak - previous_peak : previous_peak - peak;
      if (matching > 0 &&
          std::min<size_t>(delta, search_bins - delta) <= search_padding) {
        ++matching;
      } else {
        matching = 1;
      }
      previous_peak = peak;
      if (matching >= preamble - 1) {
        // Match the host detector: the completed 15-symbol run advances to
        // the following symbol before its coarse timing correction.
        cursor += n;
        const size_t coarse = static_cast<size_t>(lroundf(
            static_cast<float>(peak) * 2.0f / static_cast<float>(search_padding)));
        cursor -= std::min(cursor, coarse);
        preamble_found = true;
        break;
      }
      cursor += n;
      if ((++work_units & 0x0fu) == 0) vTaskDelay(1);
    }
    if (stats != nullptr) stats->preamble_search_millis += now_millis() - preamble_started;
    if (!preamble_found) break;
    if (stats != nullptr) ++stats->preambles;
    const uint32_t sync_started = now_millis();
    size_t sync = cursor;
    float up_height = 0;
    float down_height = 0;
    uint16_t unused_peak = 0;
    while (sync + n < virtual_samples) {
      if (!measured_dechirp_peak(decode_cu8, samples, decode_rate, sync, true, &unused_peak,
                                 &up_height, phase_cfo_hz, stats) ||
          !measured_dechirp_peak(decode_cu8, samples, decode_rate, sync, false, &unused_peak,
                                 &down_height, phase_cfo_hz, stats)) break;
      sync += n;
      if (down_height > up_height) break;
    }
    uint16_t down_peak = 0;
    if (sync + n >= virtual_samples ||
        !measured_dechirp_peak(decode_cu8, samples, decode_rate, sync, false, &down_peak,
                               &down_height, phase_cfo_hz, stats)) {
      start = cursor + n;
      continue;
    }
    if (!align_sync(&sync, down_peak, fft_bins) || sync < 4 * n || sync >= virtual_samples) {
      start = cursor + n;
      continue;
    }
    uint16_t preamble_peak = 0;
    float ignored = 0;
    if (!measured_dechirp_peak(decode_cu8, samples, decode_rate, sync - 4 * n, true,
                               &preamble_peak, &ignored, phase_cfo_hz, stats)) {
      start = cursor + n;
      continue;
    }
    float correction_cfo_hz = refined_cfo_hz(preamble_peak, fft_bins, bandwidth_hz);
    float last_up = 0;
    float last_down = 0;
    if (!measured_dechirp_peak(decode_cu8, samples, decode_rate, sync - n, true, &unused_peak,
                               &last_up, phase_cfo_hz, stats) ||
        !measured_dechirp_peak(decode_cu8, samples, decode_rate, sync - n, false, &unused_peak,
                               &last_down, phase_cfo_hz, stats)) {
      start = cursor + n;
      continue;
    }
    const size_t nominal_data_start =
        sync + static_cast<size_t>((last_up > last_down ? 2.25f : 1.25f) * n);
    if (stats != nullptr) stats->sync_cfo_millis += now_millis() - sync_started;
    uint16_t symbols[kRecoveryAlternateCapacity]{};
    uint8_t payload_len = 0;
    uint8_t coding_rate = 0;
    bool has_crc = false;
    size_t data_start = 0;
    bool header_found = false;
    const uint32_t timing_started = now_millis();
    for (int radius = 0; radius <= kTimingSearchSamples && !header_found; ++radius) {
      const int directions = radius == 0 ? 1 : 2;
      for (int direction = 0; direction < directions && !header_found; ++direction) {
      const int adjustment = (direction == 0 ? radius : -radius) + timing_bias_snapshot;
      if ((adjustment < 0 && nominal_data_start < static_cast<size_t>(-adjustment)) ||
          (adjustment > 0 && nominal_data_start + static_cast<size_t>(adjustment) >= virtual_samples))
        continue;
      const size_t candidate = static_cast<size_t>(static_cast<int64_t>(nominal_data_start) + adjustment);
      if (candidate + 8 * n >= virtual_samples) continue;
      if (stats != nullptr) {
        ++stats->timing_offsets;
        ++stats->header_candidates;
      }
      bool candidate_ok = true;
      for (size_t i = 0; i < 8; ++i) {
        uint16_t peak = 0;
        if (!measured_dechirp_peak(decode_cu8, samples, decode_rate, candidate + i * n, true,
                                   &peak, &ignored, phase_cfo_hz, stats)) {
          candidate_ok = false;
          break;
        }
        symbols[i] = peak_to_symbol(peak, preamble_peak, fft_bins, bins);
      }
      if (candidate_ok && stats != nullptr) stats->symbols_processed += 8;
      if (candidate_ok && parse_raw_header(symbols, spreading_factor, &payload_len, &coding_rate,
                                           &has_crc)) {
        data_start = candidate;
        header_found = true;
        if (stats != nullptr && stats->trace_data_start == 0) {
          stats->trace_data_start = static_cast<uint32_t>(data_start);
          stats->trace_timing_adjustment = static_cast<int8_t>(adjustment);
          stats->trace_preamble_peak = preamble_peak;
        }
      }
      vTaskDelay(1);
      }
    }
    if (stats != nullptr) stats->timing_header_millis += now_millis() - timing_started;
    if (!header_found) {
      if (stats != nullptr) ++stats->header_failures;
      start = cursor + n;
      continue;
    }
    const size_t count = symbol_count(payload_len, coding_rate, has_crc, spreading_factor);
    if (stats != nullptr) {
      stats->raw_cfo_tenths_hz =
          static_cast<int16_t>(lroundf((phase_cfo_hz + correction_cfo_hz) * 10.0f));
      stats->cfo_tenths_hz = static_cast<int16_t>(lroundf(correction_cfo_hz * 10.0f));
      if (config.trace && stats->trace_preprocess_count == 0) {
        const size_t trace_indices[] = {
            sync - 4 * n, sync, data_start, data_start + 13 * n,
            data_start + 14 * n, data_start + 15 * n, data_start + 50 * n,
            data_start + (count - 1) * n,
        };
        for (size_t output_index : trace_indices) {
          if (output_index >= samples || stats->trace_preprocess_count >=
                                              std::size(stats->trace_preprocess)) continue;
          const uint64_t scaled = static_cast<uint64_t>(output_index) * sample_rate_sps;
          const size_t source_index = static_cast<size_t>(scaled / kDecodeRate);
          if (source_index + 1 >= bytes / 2) continue;
          auto& point = stats->trace_preprocess[stats->trace_preprocess_count++];
          point.output_index = static_cast<uint32_t>(output_index);
          point.source_index = static_cast<uint32_t>(source_index);
          point.source_remainder = static_cast<uint32_t>(scaled % kDecodeRate);
          std::memcpy(point.raw, cu8 + source_index * 2, sizeof(point.raw));
          point.filtered_valid = source_index >= resampled_samples &&
                                 source_index + 1 < filtered_samples;
          if (point.filtered_valid)
            std::memcpy(point.filtered, filtered_cu8 + source_index * 2,
                        sizeof(point.filtered));
          std::memcpy(point.resampled, decode_cu8 + output_index * 2,
                      sizeof(point.resampled));
        }
      }
    }
    if (count > std::size(symbols) || data_start + count * n > virtual_samples) {
      if (stats != nullptr) stats->truncated = true;
      start = cursor + n;
      continue;
    }
    uint16_t header_symbols[8]{};
    std::memcpy(header_symbols, symbols, sizeof(header_symbols));
    auto* recovery_alternates = g_scratch.recovery_alternates;
    size_t recovery_alternate_count = 0;
    bool crc_ok = false;
    bool recovery_exhausted = false;
    uint32_t recovery_candidates_tested = 0;
    // The header uses only the top SF-2 bits per symbol, so it validates at a
    // sample alignment that can be half a chip off, which the payload cannot
    // tolerate (best and second-best bins nearly tie, about half the symbols
    // flip). If the payload CRC fails, retry the same header at neighbouring
    // sample alignments; the CRC decides. Only the baseline hypothesis runs for
    // the extra alignments so a hopeless packet costs a bounded amount.
    constexpr int kAlignShifts[5] = {0, 1, -1, 2, -2};
    for (int align = 0; align < 5 && !crc_ok; ++align) {
    const int64_t align_start = static_cast<int64_t>(data_start) + kAlignShifts[align];
    if (align_start < 0) continue;
    if (align != 0) recovery_exhausted = false;
    for (int phase_retry = 0; phase_retry < 2 && !crc_ok && !recovery_exhausted; ++phase_retry) {
      if (align != 0 && phase_retry != 0) break;
      if (stats != nullptr) ++stats->cfo_hypotheses;
      const float payload_phase_cfo_hz = phase_cfo_hz + (phase_retry ? correction_cfo_hz : 0.0f);
      uint16_t payload_preamble_peak = preamble_peak;
      float payload_drift_cfo_hz = correction_cfo_hz;
      if (phase_retry &&
          (!measured_dechirp_peak(decode_cu8, samples, decode_rate, sync - 4 * n, true,
                                  &payload_preamble_peak, &ignored, payload_phase_cfo_hz,
                                  stats))) {
        continue;
      }
      if (phase_retry) {
        payload_drift_cfo_hz = refined_cfo_hz(payload_preamble_peak, fft_bins, bandwidth_hz);
      }
      for (int16_t payload_clock_ppm : kPayloadClockPpm) {
      if (crc_ok || recovery_exhausted) break;
      if (align != 0 && payload_clock_ppm != 0) break;
      if (stats != nullptr) {
        ++stats->clock_hypotheses;
        ++stats->payload_candidates;
      }
      const float payload_clock_skew =
          static_cast<float>(n) * payload_clock_ppm / 1000000.0f;
      std::memcpy(symbols, header_symbols, sizeof(header_symbols));
      bool symbols_ok = true;
      const uint32_t symbols_started = now_millis();
      for (size_t i = 8; i < count; ++i) {
        const int64_t symbol_start = align_start + static_cast<int64_t>(i * n) +
            static_cast<int64_t>(lroundf((static_cast<float>(i) - 8.0f) * payload_clock_skew));
        uint16_t peak = 0;
        if (symbol_start < 0 ||
            !measured_dechirp_peak(decode_cu8, samples, decode_rate,
                                   static_cast<size_t>(symbol_start), true, &peak, &ignored,
                                   payload_phase_cfo_hz, stats)) {
          symbols_ok = false;
          break;
        }
        symbols[i] = peak_to_symbol(peak, payload_preamble_peak, fft_bins, bins);
        if (align == 0 && phase_retry == 0 && payload_clock_ppm == 0 &&
            recovery_alternate_count < kRecoveryAlternateCapacity)
          recovery_alternates[recovery_alternate_count++] = find_symbol_alternate(
              static_cast<uint16_t>(i), peak, payload_preamble_peak, fft_bins, bins);
        if (config.trace && phase_retry == 0 && payload_clock_ppm == 0 &&
            (i == 13 || i == 14 || i == 15 || i == 50 || i + 1 == count))
          record_fft_trace(stats, static_cast<uint16_t>(i), peak, fft_bins);
      }
      if (stats != nullptr) {
        stats->payload_symbols_millis += now_millis() - symbols_started;
        if (symbols_ok) stats->symbols_processed += static_cast<uint32_t>(count - 8);
      }
      if (symbols_ok && frequency_hz != 0) {
        const float drift_per_symbol =
            static_cast<float>(1u << spreading_factor) * payload_drift_cfo_hz / frequency_hz;
        for (size_t i = 0; i < count; ++i) {
          int32_t corrected = static_cast<int32_t>(symbols[i]) -
                              static_cast<int32_t>(lroundf((i + 2u) * drift_per_symbol));
          corrected %= static_cast<int32_t>(bins);
          symbols[i] = static_cast<uint16_t>(corrected < 0 ? corrected + bins : corrected);
        }
        if (align == 0 && phase_retry == 0 && payload_clock_ppm == 0) {
          for (size_t j = 0; j < recovery_alternate_count; ++j) {
            auto& trace = recovery_alternates[j];
            int32_t corrected = static_cast<int32_t>(trace.alternate_symbol) -
                static_cast<int32_t>(lroundf((trace.symbol_index + 2u) * drift_per_symbol));
            corrected %= static_cast<int32_t>(bins);
            trace.alternate_symbol = static_cast<uint16_t>(corrected < 0 ? corrected + bins
                                                                         : corrected);
          }
        }
      }
      if (stats != nullptr && config.trace && stats->trace_alternate_count == 0 && symbols_ok) {
        stats->trace_alternate_count = static_cast<uint8_t>(
            std::min(recovery_alternate_count, std::size(stats->trace_alternates)));
        for (size_t i = 0; i < stats->trace_alternate_count; ++i) {
          const auto& source = recovery_alternates[i];
          stats->trace_alternates[i] = {
              source.symbol_index, source.alternate_symbol, source.ratio_milli};
          g_scratch.trace_alternate_metrics[i] = source;
        }
        stats->trace_alternate_metrics = g_scratch.trace_alternate_metrics;
      }
      if (stats != nullptr && config.trace && stats->trace_symbol_count == 0 && symbols_ok) {
        stats->trace_symbol_count =
            static_cast<uint16_t>(std::min(count, std::size(stats->trace_symbols)));
        std::memcpy(stats->trace_symbols, symbols,
                    stats->trace_symbol_count * sizeof(stats->trace_symbols[0]));
      }
      uint8_t decoded[kMaxBytes]{};
      size_t decoded_size = 0;
      const uint32_t payload_decode_started = now_millis();
      const bool payload_decoded = symbols_ok &&
          decode_symbols(symbols, count, spreading_factor, decoded, &decoded_size, &crc_ok, stats);
      if (payload_decoded && !crc_ok && align == 0 && phase_retry == 0 && payload_clock_ppm == 0) {
        if (stats != nullptr) {
          ++stats->recovery_attempted;
          stats->recovery_symbols_considered +=
              static_cast<uint32_t>(recovery_alternate_count);
        }
        const size_t changed = apply_lower_alternates(
            symbols, count, recovery_alternates, recovery_alternate_count, bins);
        if (changed != 0 && recovery_budget_available(recovery_candidates_tested)) {
          ++recovery_candidates_tested;
          if (stats != nullptr) ++stats->recovery_candidates_tested;
          decode_symbols(symbols, count, spreading_factor, decoded, &decoded_size, &crc_ok, stats);
          if (crc_ok && stats != nullptr) ++stats->recovery_success;
        }
        if (!crc_ok) {
          recovery_exhausted = true;
          if (stats != nullptr) stats->recovery_exhausted = true;
        }
      }
      if (stats != nullptr)
        stats->payload_decode_millis += now_millis() - payload_decode_started;
      if (payload_decoded && crc_ok) {
        if (stats != nullptr) {
          ++stats->crc_ok;
          stats->clock_skew_ppm = payload_clock_ppm;
          stats->align_shift = static_cast<int8_t>(kAlignShifts[align]);
        }
        Packet packet{};
        const uint32_t mesh_started = now_millis();
        const bool mesh_decoded = decode_mesh(decoded, decoded_size, config, &packet);
        if (stats != nullptr) stats->mesh_millis += now_millis() - mesh_started;
        if (mesh_decoded) {
          packets[found++] = packet;
          if (stats != nullptr && packet.encrypted) ++stats->encrypted;
        }
      }
      }
    }
    }  // align
    if (!crc_ok && stats != nullptr) ++stats->crc_failures;
    start = data_start + count * n;
  }
  if (stats != nullptr) {
    stats->ready = true;
    stats->decode_millis = now_millis() - started;
  }
  return found;
}

static size_t decode_capture_impl(const uint8_t* cu8, size_t bytes, uint32_t sample_rate_sps,
                      uint8_t spreading_factor, uint32_t bandwidth_hz, uint32_t frequency_hz,
                      const Config& config, Packet* packets, size_t packet_capacity, Stats* stats,
                      bool preprocessed) {
  const uint32_t started = now_millis();
  uint32_t candidate_millis = 0;
  Stats prior_profile{};
  if (config.candidate_samples != 0 && config.candidate_samples < bytes / 2) {
    Stats candidate{};
    const size_t candidate_bytes = config.candidate_samples * 2;
    const size_t found = decode_capture_pass(cu8, candidate_bytes, sample_rate_sps,
                                             spreading_factor, bandwidth_hz, frequency_hz,
                                             config, packets, packet_capacity, &candidate, 0.0f, preprocessed);
    candidate.candidate_passes = 1;
    candidate.candidate_truncated = candidate.truncated;
    candidate_millis = now_millis() - started;
    if (candidate_is_conclusive(found, candidate)) {
      candidate.candidate_accepted = true;
      if (stats != nullptr) {
        *stats = candidate;
        stats->candidate_millis = candidate_millis;
        stats->decode_millis = now_millis() - started;
      }
      return found;
    }
    candidate.candidate_rejected = true;
    candidate.full_fallbacks = 1;
    merge_profile(&prior_profile, candidate);
  }
  Stats raw{};
  Stats* first = stats != nullptr ? stats : &raw;
  const size_t found = decode_capture_pass(cu8, bytes, sample_rate_sps, spreading_factor,
                                           bandwidth_hz, frequency_hz, config, packets,
                                           packet_capacity, first, 0.0f, preprocessed);
  ++first->full_capture_passes;
  merge_profile(first, prior_profile);
  first->candidate_millis = candidate_millis;
  if (found != 0 || first->crc_ok != 0 || first->recovery_exhausted ||
      fabsf(first->raw_cfo_tenths_hz) <= 5) {
    first->decode_millis = now_millis() - started;
    return found;
  }
  Stats corrected{};
  const size_t retried = decode_capture_pass(cu8, bytes, sample_rate_sps, spreading_factor,
                                             bandwidth_hz, frequency_hz, config, packets,
                                             packet_capacity, &corrected,
                                             first->raw_cfo_tenths_hz / 10.0f, preprocessed);
  corrected.full_capture_passes = 1;
  corrected.cfo_retry_passes = 1;
  merge_profile(&corrected, *first);
  corrected.decode_millis = now_millis() - started;
  corrected.candidate_millis = candidate_millis;
  if (stats != nullptr) *stats = corrected;
  return retried;
}

size_t decode_capture(const uint8_t* cu8, size_t bytes, uint32_t sample_rate_sps,
                      uint8_t spreading_factor, uint32_t bandwidth_hz, uint32_t frequency_hz,
                      const Config& config, Packet* packets, size_t packet_capacity, Stats* stats) {
  return decode_capture_impl(cu8, bytes, sample_rate_sps, spreading_factor, bandwidth_hz,
                             frequency_hz, config, packets, packet_capacity, stats, false);
}

size_t decode_capture_in_place(uint8_t* cu8, size_t bytes, uint32_t sample_rate_sps,
                               uint8_t spreading_factor, uint32_t bandwidth_hz, uint32_t frequency_hz,
                               const Config& config, Packet* packets, size_t packet_capacity, Stats* stats) {
  const uint32_t started = now_millis();
  if (cu8 == nullptr || (bytes & 1u) != 0 || packets == nullptr || packet_capacity == 0 ||
      config.trace || sample_rate_sps != 960000 || spreading_factor < kMinSf ||
      spreading_factor > kMaxSf || bandwidth_hz != 250000) return 0;
  const uint8_t* processed = nullptr;
  size_t samples = 0;
  if (!compact_preprocess_capture(cu8, bytes / 2, sample_rate_sps, &processed, &samples, cu8)) return 0;
  const uint32_t preprocess_millis = now_millis() - started;
  Config converted = config;
  converted.candidate_samples = static_cast<size_t>(
      static_cast<uint64_t>(config.candidate_samples) * kDecodeRate / sample_rate_sps);
  const size_t found = decode_capture_impl(processed, samples * 2, kDecodeRate,
      spreading_factor, bandwidth_hz, frequency_hz, converted, packets, packet_capacity, stats, true);
  if (stats != nullptr) {
    stats->filter_millis += preprocess_millis;
    stats->decode_millis = now_millis() - started;
  }
  return found;
}

bool self_check() {
  if (!recovery_budget_available(0) || recovery_budget_available(1)) return false;
  Scratch failed_scratch{};
  g_failed_allocation_calls = 0;
  g_failed_allocation_caps = 0;
  if (allocate_fixed_scratch(&failed_scratch, fail_scratch_allocation) ||
      g_failed_allocation_calls != 1 ||
      g_failed_allocation_caps != (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) ||
      failed_scratch.task != nullptr || failed_scratch.fft != nullptr ||
      failed_scratch.downchirp != nullptr ||
      failed_scratch.twiddle != nullptr || failed_scratch.recovery_alternates != nullptr ||
      failed_scratch.trace_alternate_metrics != nullptr)
    return false;
  Stats first_profile{};
  first_profile.fft_calls = 2;
  first_profile.full_capture_passes = 1;
  Stats second_profile{};
  second_profile.fft_calls = 3;
  second_profile.full_capture_passes = 1;
  second_profile.cfo_retry_passes = 1;
  merge_profile(&second_profile, first_profile);
  if (second_profile.fft_calls != 5 || second_profile.full_capture_passes != 2 ||
      second_profile.cfo_retry_passes != 1) return false;
  const uint8_t encrypted[] = {
      0x6a, 0x92, 0x18, 0x55, 0xb8, 0x20, 0x6a, 0x22, 0xd1, 0x09, 0x1b, 0xd4,
      0x70, 0x27, 0xbb, 0xef, 0xdd, 0x21, 0x0f, 0x46, 0x25, 0x82, 0xf3, 0x51,
      0xbd, 0xf0, 0xcc, 0x66, 0x48, 0x6d, 0x8c,
  };
  uint8_t plain[sizeof(encrypted)]{};
  if (!decrypt_ctr(encrypted, sizeof(encrypted), kDefaultPsk, sizeof(kDefaultPsk),
                   0xA1B2C3D4, 0x10203040, plain) ||
      std::memcmp(plain, "\x08\x01\x12\x1bOrcSDR Meshtastic self-test", sizeof(plain)) != 0)
    return false;
  const uint8_t telemetry[] = {0x12, 0x07, 0x08, 0x51, 0x15, 0x0a, 0xd7, 0x83, 0x40};
  char summary[48]{};
  summarize_telemetry(telemetry, sizeof(telemetry), summary, sizeof(summary));
  Packet node{};
  const uint8_t node_info[] = {0x12, 0x0e, 'h', 'a', 'r', 'd', 'c', 'o', 'r', 'e', '_',
                               'T', 'b', 'e', 'a', 'm', 0x1a, 0x04, 'H', 'c', 'M', 'e'};
  parse_node_info(node_info, sizeof(node_info), &node);
  const float sf11_skew_100ppm = static_cast<float>(1u << 12) * 100.0f / 1000000.0f;
  Stats truncated_candidate{};
  truncated_candidate.preambles = 1;
  truncated_candidate.truncated = true;
  Stats complete_candidate{};
  complete_candidate.preambles = 1;
  uint16_t alternate_symbols[] = {5, 7, 0};
  const SymbolAlternateMetric alternates[] = {
      {0, 4, 1005}, {1, 8, 1005}, {2, 2047, 1005},
  };
  if (apply_lower_alternates(alternate_symbols, std::size(alternate_symbols), alternates,
                             std::size(alternates), 2048) != 2 ||
      alternate_symbols[0] != 4 || alternate_symbols[1] != 7 ||
      alternate_symbols[2] != 2047) return false;
  return std::strstr(summary, "81%") != nullptr && std::strstr(summary, "4.12V") != nullptr &&
         std::strcmp(node.long_name, "hardcore_Tbeam") == 0 &&
         std::strcmp(node.short_name, "HcMe") == 0 &&
         std::fabs(sf11_skew_100ppm - 0.4096f) < 0.0001f &&
         !candidate_is_conclusive(0, truncated_candidate) &&
         candidate_is_conclusive(0, complete_candidate);
}

}  // namespace orcsdr::lora_native

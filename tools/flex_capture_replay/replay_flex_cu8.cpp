// Host-only reproducible capture replay harness for OrcSDR's FlexDecoder +
// pager_app_layer. Reads a raw 250 kS/s CU8 IQ capture, demodulates narrowband
// FM to 38,400 Hz, feeds FlexDecoder, and emits strictly privacy-safe
// aggregate JSON (zero message bodies, zero subscriber capcodes).
#include "flex_decoder_core.hpp"
#include "pager_app_layer.hpp"
#include "pocsag_decoder_core.hpp"
#include "pocsag_keys.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

std::vector<float> make_blackman_lpf(int taps, double fc_norm) {
  std::vector<float> h(static_cast<size_t>(taps));
  const int mid = (taps - 1) / 2;
  double sum = 0.0;
  for (int n = 0; n < taps; ++n) {
    const int k = n - mid;
    const double sinc = (k == 0) ? (2.0 * fc_norm) : (std::sin(2.0 * kPi * fc_norm * k) / (kPi * k));
    const double w = 0.42 - 0.5 * std::cos(2.0 * kPi * n / (taps - 1)) +
                     0.08 * std::cos(4.0 * kPi * n / (taps - 1));
    h[static_cast<size_t>(n)] = static_cast<float>(sinc * w);
    sum += h[static_cast<size_t>(n)];
  }
  for (float& v : h) v = static_cast<float>(v / sum);
  return h;
}

uint64_t fnv1a_64(const char* s, size_t len) {
  uint64_t h = 14695981039346656037ULL;
  for (size_t i = 0; i < len; ++i) {
    h ^= static_cast<uint8_t>(s[i]);
    h *= 1099511628211ULL;
  }
  return h;
}

struct ReplayStats {
  uint32_t total_messages = 0;
  uint32_t complete_messages = 0;
  uint32_t incomplete_messages = 0;
  uint32_t frag_gap_messages = 0;
  uint32_t duplicate_frags_dropped = 0;
  uint32_t bad_word_messages = 0;
  uint32_t old_would_mark_encrypted = 0;

  std::map<std::string, uint32_t> by_vector_type;
  std::map<std::string, uint32_t> by_transport;
  std::map<std::string, uint32_t> by_security;
  std::map<std::string, uint32_t> by_format;
  std::map<uint16_t, uint32_t> armor_byte_len_hist;

  uint32_t armor_total = 0;
  uint32_t armor_clean_bch_sig = 0;
  uint32_t armor_pad_valid = 0;
  uint32_t armor_aligned16 = 0;
  std::set<uint64_t> unique_armor_hashes;
  std::set<uint64_t> unique_valid_armor_hashes;

  // Anonymized capcode segregation (capcode -> [plain_cnt, opaque_cnt])
  std::map<uint32_t, std::pair<uint32_t, uint32_t>> cap_classes;
};

bool old_looks_encrypted_armored(const char* text, size_t len) {
  if (len < 16) return false;
  int upper = 0, lower = 0, digit = 0, punct = 0;
  for (size_t i = 0; i < len; ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c < 0x30u || c > 0x6Fu) return false;
    if (c >= 'A' && c <= 'Z') ++upper;
    else if (c >= 'a' && c <= 'o') ++lower;
    else if (c >= '0' && c <= '9') ++digit;
    else ++punct;
  }
  return (punct >= 3) && (upper >= 2) && (lower >= 1) && (digit >= 1);
}

void on_replay_msg(const orcsdr::pocsag::Message& msg, void* ctx) {
  auto* rs = static_cast<ReplayStats*>(ctx);
  ++rs->total_messages;
  if (msg.incomplete) ++rs->incomplete_messages;
  else ++rs->complete_messages;
  if (msg.frag_gap) ++rs->frag_gap_messages;
  rs->duplicate_frags_dropped += msg.duplicate_frags;
  if (msg.uncorrectable_words > 0) ++rs->bad_word_messages;
  if (old_looks_encrypted_armored(msg.text, msg.text_length)) ++rs->old_would_mark_encrypted;

  ++rs->by_vector_type[orcsdr::pager_app::vector_type_name(msg.vector_type)];
  ++rs->by_transport[orcsdr::pager_app::transport_name(msg.app.transport)];
  ++rs->by_security[orcsdr::pager_app::security_class_badge(msg.app.security, msg.app.transport)];
  ++rs->by_format[orcsdr::pager_app::payload_format_name(msg.app.format)];

  auto& cc = rs->cap_classes[msg.capcode];
  if (msg.app.transport == orcsdr::pager_app::TransportEncoding::armor64_0x30_lsb) {
    ++cc.second;
    ++rs->armor_total;
    if (msg.uncorrectable_words == 0 && !msg.incomplete && !msg.frag_gap) {
      ++rs->armor_clean_bch_sig;
    }
    if (msg.app.padding_valid) ++rs->armor_pad_valid;
    if (msg.app.aligned16) ++rs->armor_aligned16;
    if (msg.app.decoded_bytes > 0) ++rs->armor_byte_len_hist[msg.app.decoded_bytes];
    const uint64_t h = fnv1a_64(msg.text, msg.text_length);
    rs->unique_armor_hashes.insert(h);
    if (msg.uncorrectable_words == 0 && !msg.incomplete && !msg.frag_gap && msg.app.padding_valid) {
      rs->unique_valid_armor_hashes.insert(h);
    }
  } else {
    ++cc.first;
  }
}

void print_map(const char* name, const std::map<std::string, uint32_t>& m, bool comma) {
  std::printf("  \"%s\": {", name);
  size_t i = 0;
  for (const auto& kv : m) {
    std::printf("\"%s\": %u%s", kv.first.c_str(), kv.second, (++i < m.size()) ? ", " : "");
  }
  std::printf("}%s\n", comma ? "," : "");
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "Usage: %s <capture.cu8> [sample_rate_hz=250000]\n", argv[0]);
    return 2;
  }
  const char* path = argv[1];
  const double in_rate = (argc >= 3) ? std::atof(argv[2]) : 250000.0;
  const double out_rate = 38400.0;

  FILE* f = std::fopen(path, "rb");
  if (!f) {
    std::fprintf(stderr, "Failed to open capture: %s\n", path);
    return 1;
  }

  constexpr int kIqTaps = 31;
  constexpr int kDiscTaps = 31;
  const std::vector<float> iq_lpf = make_blackman_lpf(kIqTaps, 10000.0 / in_rate);
  const std::vector<float> disc_lpf = make_blackman_lpf(kDiscTaps, 4800.0 / in_rate);

  float iq_hist_i[kIqTaps]{};
  float iq_hist_q[kIqTaps]{};
  float disc_hist[kDiscTaps]{};
  int iq_pos = 0;
  int disc_pos = 0;
  float prev_i = 1.0f, prev_q = 0.0f;
  float prev_disc_filt = 0.0f;
  double resamp_phase = 0.0;
  const double step = in_rate / out_rate;
  const float disc_scale = static_cast<float>(in_rate / (out_rate * kPi));

  orcsdr::flex::FlexDecoder flex;
  orcsdr::pocsag::Stats stats{};
  ReplayStats rs{};

  std::vector<uint8_t> buf(65536);
  uint64_t total_iq_samples = 0;
  uint64_t total_38k_samples = 0;
  uint64_t decode_ns = 0;
  size_t nread = 0;
  while ((nread = std::fread(buf.data(), 1, buf.size(), f)) > 0) {
    const size_t pairs = nread / 2u;
    for (size_t s = 0; s < pairs; ++s) {
      const float raw_i = (static_cast<float>(buf[s * 2u]) - 127.5f) / 128.0f;
      const float raw_q = (static_cast<float>(buf[s * 2u + 1u]) - 127.5f) / 128.0f;
      iq_hist_i[iq_pos] = raw_i;
      iq_hist_q[iq_pos] = raw_q;

      float fi = 0.0f, fq = 0.0f;
      for (int t = 0; t < kIqTaps; ++t) {
        const int idx = (iq_pos - t + kIqTaps) % kIqTaps;
        fi += iq_lpf[static_cast<size_t>(t)] * iq_hist_i[idx];
        fq += iq_lpf[static_cast<size_t>(t)] * iq_hist_q[idx];
      }
      iq_pos = (iq_pos + 1) % kIqTaps;

      const float cross = fq * prev_i - fi * prev_q;
      const float dot = fi * prev_i + fq * prev_q;
      const float d = std::atan2(cross, dot) * disc_scale;
      prev_i = fi;
      prev_q = fq;

      disc_hist[disc_pos] = d;
      float df = 0.0f;
      for (int t = 0; t < kDiscTaps; ++t) {
        const int idx = (disc_pos - t + kDiscTaps) % kDiscTaps;
        df += disc_lpf[static_cast<size_t>(t)] * disc_hist[idx];
      }
      disc_pos = (disc_pos + 1) % kDiscTaps;

      while (resamp_phase < 1.0) {
        const float interp = prev_disc_filt + static_cast<float>(resamp_phase) * (df - prev_disc_filt);
        const auto t0 = std::chrono::steady_clock::now();
        flex.process_sample(interp, &stats, on_replay_msg, &rs);
        const auto t1 = std::chrono::steady_clock::now();
        decode_ns += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        ++total_38k_samples;
        resamp_phase += step;
      }
      resamp_phase -= 1.0;
      prev_disc_filt = df;
      ++total_iq_samples;
    }
  }
  std::fclose(f);

  uint32_t cap_plain_only = 0, cap_opaque_only = 0, cap_mixed = 0;
  for (const auto& kv : rs.cap_classes) {
    if (kv.second.first > 0 && kv.second.second > 0) ++cap_mixed;
    else if (kv.second.second > 0) ++cap_opaque_only;
    else ++cap_plain_only;
  }

  std::printf("{\n");
  std::printf("  \"input_rate_hz\": %.0f,\n", in_rate);
  std::printf("  \"iq_samples\": %llu,\n", static_cast<unsigned long long>(total_iq_samples));
  std::printf("  \"duration_s\": %.3f,\n", total_iq_samples / in_rate);
  std::printf("  \"samples_38400\": %llu,\n", static_cast<unsigned long long>(total_38k_samples));
  std::printf("  \"decode_total_ms\": %.3f,\n", static_cast<double>(decode_ns) / 1e6);
  std::printf("  \"per_38k_sample_ns\": %.1f,\n",
              total_38k_samples ? (static_cast<double>(decode_ns) / static_cast<double>(total_38k_samples)) : 0.0);
  std::printf("  \"sizeof_flex_decoder\": %zu,\n", sizeof(orcsdr::flex::FlexDecoder));
  std::printf("  \"sizeof_pocsag_message\": %zu,\n", sizeof(orcsdr::pocsag::Message));
  std::printf("  \"sizeof_app_result\": %zu,\n", sizeof(orcsdr::pager_app::AppResult));
  std::printf("  \"sizeof_key_ring\": %zu,\n", sizeof(orcsdr::pocsag_keys::KeyRing));
  std::printf("  \"batches_synced\": %u,\n", stats.batches_synced);
  std::printf("  \"detected_baud\": %u,\n", stats.detected_baud);
  std::printf("  \"inverted\": %s,\n", stats.inverted ? "true" : "false");
  std::printf("  \"codewords_total\": %u,\n", stats.codewords_total);
  std::printf("  \"codewords_valid\": %u,\n", stats.codewords_valid);
  std::printf("  \"codewords_corrected\": %u,\n", stats.codewords_corrected);
  std::printf("  \"corrected_bit_count\": %u,\n", stats.corrected_bit_count);
  std::printf("  \"codewords_uncorrectable\": %u,\n", stats.codewords_uncorrectable);
  std::printf("  \"logical_messages\": %u,\n", rs.total_messages);
  std::printf("  \"complete_messages\": %u,\n", rs.complete_messages);
  std::printf("  \"incomplete_messages\": %u,\n", rs.incomplete_messages);
  std::printf("  \"frag_gap_messages\": %u,\n", rs.frag_gap_messages);
  std::printf("  \"duplicate_frags_dropped\": %u,\n", rs.duplicate_frags_dropped);
  std::printf("  \"bad_word_messages\": %u,\n", rs.bad_word_messages);
  std::printf("  \"before_would_mark_encrypted\": %u,\n", rs.old_would_mark_encrypted);
  std::printf("  \"armor64_total\": %u,\n", rs.armor_total);
  std::printf("  \"armor64_clean_bch_sig\": %u,\n", rs.armor_clean_bch_sig);
  std::printf("  \"armor64_pad_valid\": %u,\n", rs.armor_pad_valid);
  std::printf("  \"armor64_aligned16\": %u,\n", rs.armor_aligned16);
  std::printf("  \"armor64_unique_total\": %zu,\n", rs.unique_armor_hashes.size());
  std::printf("  \"armor64_unique_valid\": %zu,\n", rs.unique_valid_armor_hashes.size());
  std::printf("  \"capcodes_plain_only\": %u,\n", cap_plain_only);
  std::printf("  \"capcodes_opaque_only\": %u,\n", cap_opaque_only);
  std::printf("  \"capcodes_mixed\": %u,\n", cap_mixed);
  print_map("by_vector_type", rs.by_vector_type, true);
  print_map("by_transport", rs.by_transport, true);
  print_map("by_security_after", rs.by_security, true);
  print_map("by_format", rs.by_format, true);
  std::printf("  \"armor_byte_len_hist\": {");
  size_t bi = 0;
  for (const auto& kv : rs.armor_byte_len_hist) {
    std::printf("\"%u\": %u%s", kv.first, kv.second, (++bi < rs.armor_byte_len_hist.size()) ? ", " : "");
  }
  std::printf("}\n");
  std::printf("}\n");
  return 0;
}

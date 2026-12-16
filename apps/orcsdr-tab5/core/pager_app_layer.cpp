#include "pager_app_layer.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace orcsdr::pager_app {
namespace {

int hex_nibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

bool is_rare_armor_punct(unsigned char c) {
  return c == '<' || c == '>' || c == '[' || c == '\\' ||
         c == ']' || c == '^' || c == '`';
}

struct ArmorStats {
  bool all_in_range = false;
  uint8_t unique_symbols = 0;
  uint16_t upper = 0;
  uint16_t lower = 0;
  uint16_t digit = 0;
  uint16_t punct = 0;
  uint16_t rare_punct = 0;
  uint16_t max_upper_run = 0;
  uint16_t max_digit_run = 0;
  uint16_t kv_delims = 0;
};

ArmorStats analyze_armor0x30(const char* s, size_t len) {
  ArmorStats st{};
  if (!s || len == 0) return st;
  uint64_t seen_mask = 0;
  uint16_t cur_upper = 0;
  uint16_t cur_digit = 0;
  st.all_in_range = true;
  for (size_t i = 0; i < len; ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x30u || c > 0x6Fu) {
      st.all_in_range = false;
      return st;
    }
    seen_mask |= (1ULL << (c - 0x30u));
    if (c >= 'A' && c <= 'Z') {
      ++st.upper;
      ++cur_upper;
      cur_digit = 0;
      st.max_upper_run = std::max(st.max_upper_run, cur_upper);
    } else if (c >= 'a' && c <= 'o') {
      ++st.lower;
      cur_upper = 0;
      cur_digit = 0;
    } else if (c >= '0' && c <= '9') {
      ++st.digit;
      ++cur_digit;
      cur_upper = 0;
      st.max_digit_run = std::max(st.max_digit_run, cur_digit);
    } else {
      ++st.punct;
      if (is_rare_armor_punct(c)) ++st.rare_punct;
      if (c == '=' || c == ';' || c == ':') ++st.kv_delims;
      cur_upper = 0;
      cur_digit = 0;
    }
  }
  uint8_t uniq = 0;
  uint64_t m = seen_mask;
  while (m) {
    m &= (m - 1ULL);
    ++uniq;
  }
  st.unique_symbols = uniq;
  return st;
}

bool is_printable_plain_text(const char* s, size_t len) {
  if (!s || len == 0) return false;
  for (size_t i = 0; i < len; ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x20u || c > 0x7Eu) {
      if (c != '\r' && c != '\n' && c != '\t') return false;
    }
  }
  return true;
}

bool is_armor0x30_candidate(const char* s, size_t len, const ArmorStats& st) {
  (void)s;
  if (len < 16u || !st.all_in_range) return false;
  // Reject uppercase/numeric words, serials, and structured KEY=VAL strings
  // that happen to stay inside 0x30..0x6F.
  if (st.upper == 0 || st.lower == 0 || st.digit == 0 || st.punct == 0) return false;
  if (st.rare_punct == 0) {
    if (len < 40u && (st.max_upper_run >= 8u || st.max_digit_run >= 10u)) return false;
    if (st.kv_delims == st.punct && len < 48u) return false;
    return len >= 21u && st.punct >= 3u && st.upper >= 2u && st.lower >= 2u && st.digit >= 2u;
  }
  return st.unique_symbols >= 12u;
}

bool is_base64_std_candidate(const char* s, size_t len) {
  if (!s || len < 24u || (len % 4u) != 0u) return false;
  uint16_t upper = 0, lower = 0, digit = 0, plus_slash = 0, eq_pad = 0;
  uint64_t sym_mask = 0;
  for (size_t i = 0; i < len; ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c == '=') {
      if (i + 2u < len) return false;
      if (i + 2u == len && s[i + 1u] != '=') return false;
      ++eq_pad;
      continue;
    }
    int idx = -1;
    if (c >= 'A' && c <= 'Z') {
      ++upper;
      idx = c - 'A';
    } else if (c >= 'a' && c <= 'z') {
      ++lower;
      idx = 26 + (c - 'a');
    } else if (c >= '0' && c <= '9') {
      ++digit;
      idx = 52 + (c - '0');
    } else if (c == '+') {
      ++plus_slash;
      idx = 62;
    } else if (c == '/') {
      ++plus_slash;
      idx = 63;
    } else {
      return false;
    }
    sym_mask |= (1ULL << idx);
  }
  uint8_t uniq = 0;
  uint64_t m = sym_mask;
  while (m) {
    m &= (m - 1ULL);
    ++uniq;
  }
  if (upper < 2u || lower < 2u || digit < 1u) return false;
  return plus_slash >= 1u || eq_pad >= 1u || (len >= 40u && uniq >= 20u);
}

struct DecodeContext {
  VectorType vec;
  const char* text;
  size_t len;
  bool incomplete;
  bool frag_gap;
  bool truncated;
  uint8_t* out_bytes;
  size_t out_cap;
  uint16_t payload_bit_len;
  ArmorStats armor_stats;
};

using ProbeFn = bool (*)(const DecodeContext&);
using DecodeFn = AppResult (*)(const DecodeContext&);

struct DecoderEntry {
  const char* name;
  ProbeFn probe;
  DecodeFn decode;
};

bool probe_empty_or_tone(const DecodeContext& ctx) {
  if (ctx.vec == VectorType::flex_tone || ctx.vec == VectorType::pocsag_tone ||
      ctx.vec == VectorType::flex_short_instr) {
    return true;
  }
  return ctx.len == 0 || ctx.text == nullptr;
}

AppResult decode_empty_or_tone(const DecodeContext& ctx) {
  AppResult r{};
  r.transport = TransportEncoding::none;
  r.protocol = AppProtocol::plain_text;
  r.format = PayloadFormat::empty;
  r.security = SecurityClass::plain_text;
  r.error = (ctx.vec == VectorType::flex_tone || ctx.vec == VectorType::pocsag_tone ||
             ctx.vec == VectorType::flex_short_instr)
                ? DecodeError::ok
                : DecodeError::empty_input;
  return r;
}

bool probe_numeric(const DecodeContext& ctx) {
  return ctx.vec == VectorType::flex_numeric ||
         ctx.vec == VectorType::flex_special_numeric ||
         ctx.vec == VectorType::flex_numbered_numeric ||
         ctx.vec == VectorType::pocsag_numeric;
}

AppResult decode_numeric(const DecodeContext& ctx) {
  AppResult r{};
  r.transport = TransportEncoding::text_ascii7;
  r.protocol = AppProtocol::plain_text;
  r.format = PayloadFormat::readable_text;
  r.security = SecurityClass::plain_text;
  r.error = ctx.incomplete ? DecodeError::incomplete_fragments
                           : (ctx.frag_gap ? DecodeError::fragment_gap
                                           : (ctx.truncated ? DecodeError::truncated_payload : DecodeError::ok));
  r.decoded_bytes = static_cast<uint16_t>(ctx.len);
  return r;
}

bool probe_flex_binary(const DecodeContext& ctx) {
  return ctx.vec == VectorType::flex_binary;
}

AppResult decode_flex_binary(const DecodeContext& ctx) {
  AppResult r{};
  r.transport = TransportEncoding::hex;
  r.protocol = AppProtocol::unknown_opaque;
  r.security = SecurityClass::encoded_app_data;
  if (ctx.incomplete) {
    r.format = PayloadFormat::malformed;
    r.error = DecodeError::incomplete_fragments;
    return r;
  }
  if (ctx.frag_gap) {
    r.format = PayloadFormat::malformed;
    r.error = DecodeError::fragment_gap;
    return r;
  }
  if (ctx.truncated) {
    r.format = PayloadFormat::malformed;
    r.error = DecodeError::truncated_payload;
    return r;
  }
  uint8_t scratch[512]{};
  uint8_t* dst = (ctx.out_bytes && ctx.out_cap > 0) ? ctx.out_bytes : scratch;
  const size_t cap = (ctx.out_bytes && ctx.out_cap > 0) ? ctx.out_cap : sizeof(scratch);
  size_t out_len = 0;
  size_t out_bits = 0;
  const DecodeError err = unpack_hex_bits(ctx.text, ctx.len, ctx.payload_bit_len,
                                          dst, cap, &out_len, &out_bits);
  r.error = err;
  if (err == DecodeError::ok && out_len > 0) {
    r.decoded_bytes = static_cast<uint16_t>(out_len);
    r.payload_bits = static_cast<uint16_t>(out_bits);
    r.aligned16 = ((out_bits % 8u) == 0) && ((out_len % 16u) == 0) && out_len >= 16u;
    r.format = r.aligned16 ? PayloadFormat::binary_block16 : PayloadFormat::binary_unaligned;
  } else {
    r.format = PayloadFormat::malformed;
  }
  return r;
}

AppResult decode_armor_common(const DecodeContext& ctx, bool force_secure_vec) {
  AppResult r{};
  r.transport = TransportEncoding::armor64_0x30_lsb;
  r.protocol = AppProtocol::unknown_opaque;
  r.unique_symbols = ctx.armor_stats.unique_symbols;

  if (ctx.incomplete || ctx.frag_gap || ctx.truncated) {
    r.format = PayloadFormat::malformed;
    r.security = force_secure_vec ? SecurityClass::secure_vector : SecurityClass::candidate_encoded_data;
    r.error = ctx.incomplete ? DecodeError::incomplete_fragments
                             : (ctx.frag_gap ? DecodeError::fragment_gap : DecodeError::truncated_payload);
    return r;
  }

  uint8_t scratch[512]{};
  uint8_t* dst = (ctx.out_bytes && ctx.out_cap > 0) ? ctx.out_bytes : scratch;
  const size_t cap = (ctx.out_bytes && ctx.out_cap > 0) ? ctx.out_cap : sizeof(scratch);
  size_t out_len = 0;
  uint8_t pad_bits = 0;
  const DecodeError err = unpack_armor64_0x30_lsb(ctx.text, ctx.len, dst, cap, &out_len, &pad_bits);
  r.error = err;
  r.padding_bits = pad_bits;
  if (err == DecodeError::ok && out_len > 0) {
    r.padding_valid = true;
    r.decoded_bytes = static_cast<uint16_t>(out_len);
    r.payload_bits = static_cast<uint16_t>(out_len * 8u);
    r.aligned16 = (out_len % 16u) == 0;
    const bool decoded_text = is_printable_plain_text(reinterpret_cast<const char*>(dst), out_len);
    if (decoded_text) {
      r.format = PayloadFormat::encoded_text;
      r.security = force_secure_vec ? SecurityClass::secure_vector : SecurityClass::encoded_app_data;
    } else if (r.aligned16 && out_len >= 16u) {
      r.format = PayloadFormat::binary_block16;
      r.security = force_secure_vec ? SecurityClass::secure_vector : SecurityClass::opaque_app_data;
    } else {
      r.format = PayloadFormat::binary_unaligned;
      r.security = force_secure_vec ? SecurityClass::secure_vector : SecurityClass::candidate_encoded_data;
    }
  } else {
    r.padding_valid = false;
    r.format = PayloadFormat::malformed;
    r.security = force_secure_vec ? SecurityClass::secure_vector : SecurityClass::candidate_encoded_data;
  }
  return r;
}

bool probe_flex_secure(const DecodeContext& ctx) {
  return ctx.vec == VectorType::flex_secure;
}

AppResult decode_flex_secure(const DecodeContext& ctx) {
  if (is_armor0x30_candidate(ctx.text, ctx.len, ctx.armor_stats)) {
    return decode_armor_common(ctx, true);
  }
  AppResult r{};
  r.transport = TransportEncoding::text_ascii7;
  r.protocol = AppProtocol::unknown_opaque;
  r.security = SecurityClass::secure_vector;
  r.unique_symbols = ctx.armor_stats.unique_symbols;
  if (ctx.incomplete) {
    r.format = PayloadFormat::malformed;
    r.error = DecodeError::incomplete_fragments;
  } else if (ctx.frag_gap) {
    r.format = PayloadFormat::malformed;
    r.error = DecodeError::fragment_gap;
  } else if (ctx.truncated) {
    r.format = PayloadFormat::malformed;
    r.error = DecodeError::truncated_payload;
  } else {
    r.format = is_printable_plain_text(ctx.text, ctx.len) ? PayloadFormat::readable_text
                                                           : PayloadFormat::binary_unaligned;
    r.decoded_bytes = static_cast<uint16_t>(ctx.len);
  }
  return r;
}

bool probe_armor64_0x30(const DecodeContext& ctx) {
  if (ctx.vec != VectorType::flex_alpha && ctx.vec != VectorType::pocsag_alpha &&
      ctx.vec != VectorType::unknown) {
    return false;
  }
  return is_armor0x30_candidate(ctx.text, ctx.len, ctx.armor_stats);
}

AppResult decode_armor64_0x30(const DecodeContext& ctx) {
  return decode_armor_common(ctx, false);
}

bool probe_base64_std(const DecodeContext& ctx) {
  if (ctx.vec != VectorType::flex_alpha && ctx.vec != VectorType::pocsag_alpha &&
      ctx.vec != VectorType::unknown) {
    return false;
  }
  return is_base64_std_candidate(ctx.text, ctx.len);
}

AppResult decode_base64_std(const DecodeContext& ctx) {
  AppResult r{};
  r.transport = TransportEncoding::base64_std;
  r.protocol = AppProtocol::unknown_opaque;

  if (ctx.incomplete || ctx.frag_gap || ctx.truncated) {
    r.format = PayloadFormat::malformed;
    r.security = SecurityClass::candidate_encoded_data;
    r.error = ctx.incomplete ? DecodeError::incomplete_fragments
                             : (ctx.frag_gap ? DecodeError::fragment_gap : DecodeError::truncated_payload);
    return r;
  }

  uint8_t scratch[512]{};
  uint8_t* dst = (ctx.out_bytes && ctx.out_cap > 0) ? ctx.out_bytes : scratch;
  const size_t cap = (ctx.out_bytes && ctx.out_cap > 0) ? ctx.out_cap : sizeof(scratch);
  size_t out_len = 0;
  const DecodeError err = unpack_base64_std(ctx.text, ctx.len, dst, cap, &out_len);
  r.error = err;
  if (err == DecodeError::ok && out_len > 0) {
    r.padding_valid = true;
    r.decoded_bytes = static_cast<uint16_t>(out_len);
    r.payload_bits = static_cast<uint16_t>(out_len * 8u);
    r.aligned16 = (out_len >= 16u && (out_len % 16u) == 0u);
    if (is_printable_plain_text(reinterpret_cast<const char*>(dst), out_len)) {
      r.format = PayloadFormat::encoded_text;
      r.security = SecurityClass::encoded_app_data;
    } else {
      r.format = r.aligned16 ? PayloadFormat::binary_block16 : PayloadFormat::binary_unaligned;
      r.security = SecurityClass::opaque_app_data;
    }
  } else {
    r.padding_valid = false;
    r.format = PayloadFormat::malformed;
    r.security = SecurityClass::candidate_encoded_data;
  }
  return r;
}

bool probe_plain_text(const DecodeContext& ctx) {
  return is_printable_plain_text(ctx.text, ctx.len);
}

AppResult decode_plain_text(const DecodeContext& ctx) {
  AppResult r{};
  r.transport = TransportEncoding::text_ascii7;
  r.protocol = AppProtocol::plain_text;
  r.format = PayloadFormat::readable_text;
  r.security = SecurityClass::plain_text;
  r.error = ctx.incomplete ? DecodeError::incomplete_fragments
                           : (ctx.frag_gap ? DecodeError::fragment_gap
                                           : (ctx.truncated ? DecodeError::truncated_payload : DecodeError::ok));
  r.decoded_bytes = static_cast<uint16_t>(ctx.len);
  r.payload_bits = static_cast<uint16_t>(ctx.len * 8u);
  r.unique_symbols = ctx.armor_stats.unique_symbols;
  return r;
}

constexpr DecoderEntry kDecoderRegistry[] = {
    {"empty_or_tone", probe_empty_or_tone, decode_empty_or_tone},
    {"numeric", probe_numeric, decode_numeric},
    {"flex_binary", probe_flex_binary, decode_flex_binary},
    {"flex_secure", probe_flex_secure, decode_flex_secure},
    {"armor64_0x30_lsb", probe_armor64_0x30, decode_armor64_0x30},
    {"base64_std", probe_base64_std, decode_base64_std},
    {"plain_text", probe_plain_text, decode_plain_text},
};

}  // namespace

size_t encode_armor64_0x30_lsb(const uint8_t* in, size_t in_len, char* out, size_t out_cap) {
  if (!in || in_len == 0 || !out || out_cap == 0) return 0;
  uint32_t acc = 0;
  int bits = 0;
  size_t out_len = 0;
  for (size_t i = 0; i < in_len; ++i) {
    acc |= static_cast<uint32_t>(in[i]) << bits;
    bits += 8;
    while (bits >= 6) {
      if (out_len + 1u >= out_cap) return 0;
      out[out_len++] = kArmor0x30Alphabet[acc & 0x3Fu];
      acc >>= 6;
      bits -= 6;
    }
  }
  if (bits > 0) {
    if (out_len + 1u >= out_cap) return 0;
    out[out_len++] = kArmor0x30Alphabet[acc & 0x3Fu];
  }
  out[out_len] = '\0';
  return out_len;
}

size_t encode_armor64_0x30_msb(const uint8_t* in, size_t in_len, char* out, size_t out_cap) {
  if (!in || in_len == 0 || !out || out_cap == 0) return 0;
  uint32_t acc = 0;
  int bits = 0;
  size_t out_len = 0;
  for (size_t i = 0; i < in_len; ++i) {
    acc = (acc << 8) | static_cast<uint32_t>(in[i]);
    bits += 8;
    while (bits >= 6) {
      bits -= 6;
      if (out_len + 1u >= out_cap) return 0;
      out[out_len++] = kArmor0x30Alphabet[(acc >> bits) & 0x3Fu];
      acc &= (1u << bits) - 1u;
    }
  }
  if (bits > 0) {
    if (out_len + 1u >= out_cap) return 0;
    out[out_len++] = kArmor0x30Alphabet[(acc << (6 - bits)) & 0x3Fu];
  }
  out[out_len] = '\0';
  return out_len;
}

DecodeError unpack_armor64_0x30_lsb(const char* in, size_t in_len,
                                    uint8_t* out, size_t out_cap,
                                    size_t* out_len, uint8_t* out_pad_bits) {
  if (out_len) *out_len = 0;
  if (out_pad_bits) *out_pad_bits = 0;
  if (!in || in_len == 0) return DecodeError::empty_input;
  if ((in_len % 4u) == 1u) {
    for (size_t i = 0; i < in_len; ++i) {
      if (!is_armor0x30_char(in[i])) return DecodeError::invalid_char;
    }
    return DecodeError::invalid_padding;
  }

  uint32_t acc = 0;
  int bits = 0;
  size_t n = 0;
  for (size_t i = 0; i < in_len; ++i) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    if (c < 0x30u || c > 0x6Fu) return DecodeError::invalid_char;
    acc |= static_cast<uint32_t>(c - 0x30u) << bits;
    bits += 6;
    if (bits >= 8) {
      if (out && n >= out_cap) return DecodeError::length_overflow;
      if (out) out[n] = static_cast<uint8_t>(acc & 0xFFu);
      ++n;
      acc >>= 8;
      bits -= 8;
    }
  }
  if (out_pad_bits) *out_pad_bits = static_cast<uint8_t>(bits);
  if (bits > 0 && acc != 0) return DecodeError::invalid_padding;
  if (n == 0) return DecodeError::malformed_payload;
  if (out_len) *out_len = n;
  return DecodeError::ok;
}

DecodeError unpack_armor64_0x30_msb(const char* in, size_t in_len,
                                    uint8_t* out, size_t out_cap,
                                    size_t* out_len, uint8_t* out_pad_bits) {
  if (out_len) *out_len = 0;
  if (out_pad_bits) *out_pad_bits = 0;
  if (!in || in_len == 0) return DecodeError::empty_input;
  if ((in_len % 4u) == 1u) {
    for (size_t i = 0; i < in_len; ++i) {
      if (!is_armor0x30_char(in[i])) return DecodeError::invalid_char;
    }
    return DecodeError::invalid_padding;
  }

  uint32_t acc = 0;
  int bits = 0;
  size_t n = 0;
  for (size_t i = 0; i < in_len; ++i) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    if (c < 0x30u || c > 0x6Fu) return DecodeError::invalid_char;
    acc = (acc << 6) | static_cast<uint32_t>(c - 0x30u);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (out && n >= out_cap) return DecodeError::length_overflow;
      if (out) out[n] = static_cast<uint8_t>((acc >> bits) & 0xFFu);
      ++n;
      acc &= (1u << bits) - 1u;
    }
  }
  if (out_pad_bits) *out_pad_bits = static_cast<uint8_t>(bits);
  if (bits > 0 && acc != 0) return DecodeError::invalid_padding;
  if (n == 0) return DecodeError::malformed_payload;
  if (out_len) *out_len = n;
  return DecodeError::ok;
}

DecodeError unpack_hex(const char* in, size_t in_len,
                       uint8_t* out, size_t out_cap,
                       size_t* out_len) {
  if (out_len) *out_len = 0;
  if (!in || in_len == 0) return DecodeError::empty_input;
  if ((in_len % 2u) != 0) return DecodeError::malformed_payload;
  const size_t bytes = in_len / 2u;
  if (out && bytes > out_cap) return DecodeError::length_overflow;
  for (size_t i = 0; i < bytes; ++i) {
    const int hi = hex_nibble(in[i * 2u]);
    const int lo = hex_nibble(in[i * 2u + 1u]);
    if (hi < 0 || lo < 0) return DecodeError::invalid_char;
    if (out) out[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  if (out_len) *out_len = bytes;
  return DecodeError::ok;
}

DecodeError unpack_hex_bits(const char* in, size_t in_len, size_t bit_len,
                            uint8_t* out, size_t out_cap,
                            size_t* out_bytes, size_t* out_bits) {
  if (out_bytes) *out_bytes = 0;
  if (out_bits) *out_bits = 0;
  if (!in || in_len == 0) return DecodeError::empty_input;
  const size_t eff_bits = (bit_len == 0) ? (in_len * 4u) : bit_len;
  if (eff_bits > in_len * 4u || ((eff_bits + 3u) / 4u) != in_len) {
    return DecodeError::malformed_payload;
  }
  const size_t full_bytes = in_len / 2u;
  const bool has_odd_nibble = (in_len % 2u) != 0;
  const size_t total_bytes = full_bytes + (has_odd_nibble ? 1u : 0u);
  if (out && total_bytes > out_cap) return DecodeError::length_overflow;
  for (size_t i = 0; i < full_bytes; ++i) {
    const int hi = hex_nibble(in[i * 2u]);
    const int lo = hex_nibble(in[i * 2u + 1u]);
    if (hi < 0 || lo < 0) return DecodeError::invalid_char;
    if (out) out[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  if (has_odd_nibble) {
    const int lo = hex_nibble(in[in_len - 1u]);
    if (lo < 0) return DecodeError::invalid_char;
    if (out) out[full_bytes] = static_cast<uint8_t>(lo);
  }
  if (out_bytes) *out_bytes = total_bytes;
  if (out_bits) *out_bits = eff_bits;
  return DecodeError::ok;
}

#include "pager_explicit_profiles.inc"

AppResult classify_and_decode(VectorType vec,
                                const char* raw_text, size_t raw_len,
                                bool incomplete, bool frag_gap,
                                bool truncated,
                                uint8_t* out_bytes, size_t out_cap,
                                uint16_t payload_bit_len) {
  DecodeContext ctx{};
  ctx.vec = vec;
  ctx.text = raw_text;
  ctx.len = raw_len;
  ctx.incomplete = incomplete;
  ctx.frag_gap = frag_gap;
  ctx.truncated = truncated;
  ctx.out_bytes = out_bytes;
  ctx.out_cap = out_cap;
  ctx.payload_bit_len = payload_bit_len;
  ctx.armor_stats = analyze_armor0x30(raw_text, raw_len);

  for (const auto& entry : kDecoderRegistry) {
    if (entry.probe(ctx)) {
      return entry.decode(ctx);
    }
  }

  AppResult fallback{};
  fallback.transport = TransportEncoding::none;
  fallback.protocol = AppProtocol::unknown_opaque;
  fallback.format = PayloadFormat::malformed;
  fallback.security = SecurityClass::opaque_app_data;
  fallback.error = DecodeError::malformed_payload;
  fallback.unique_symbols = ctx.armor_stats.unique_symbols;
  return fallback;
}

const char* inspect_profile_name(InspectProfile profile) {
  switch (profile) {
    case InspectProfile::auto_detect: return "AUTO";
    case InspectProfile::raw: return "RAW";
    case InspectProfile::ascii7: return "ASCII-7";
    case InspectProfile::latin1: return "LATIN-1";
    case InspectProfile::windows1252: return "WIN-1252";
    case InspectProfile::utf16le: return "UTF-16LE";
    case InspectProfile::utf16be: return "UTF-16BE";
    case InspectProfile::ucs2le: return "UCS-2LE";
    case InspectProfile::ucs2be: return "UCS-2BE";
    case InspectProfile::jis_x0201: return "JIS0201";
    case InspectProfile::jis_x0208: return "JIS0208";
    case InspectProfile::shift_jis_ascii: return "SHIFT-JIS";
    case InspectProfile::base64_std: return "BASE64";
    case InspectProfile::armor64_lsb: return "ARMOR64";
    default: return "AUTO";
  }
}

namespace {

bool eq_ci_norm(const char* a, const char* b) {
  if (!a || !b) return false;
  while (*a || *b) {
    while (*a == '-' || *a == '_') ++a;
    while (*b == '-' || *b == '_') ++b;
    const unsigned char ca = static_cast<unsigned char>(*a);
    const unsigned char cb = static_cast<unsigned char>(*b);
    if (std::tolower(ca) != std::tolower(cb)) return false;
    if (*a == '\0') break;
    ++a;
    ++b;
  }
  return true;
}

bool to_character_encoding(InspectProfile profile, CharacterEncoding* out) {
  switch (profile) {
    case InspectProfile::ascii7: *out = CharacterEncoding::ascii7; return true;
    case InspectProfile::latin1: *out = CharacterEncoding::latin1; return true;
    case InspectProfile::windows1252: *out = CharacterEncoding::windows1252; return true;
    case InspectProfile::utf16le: *out = CharacterEncoding::utf16le; return true;
    case InspectProfile::utf16be: *out = CharacterEncoding::utf16be; return true;
    case InspectProfile::ucs2le: *out = CharacterEncoding::ucs2le; return true;
    case InspectProfile::ucs2be: *out = CharacterEncoding::ucs2be; return true;
    case InspectProfile::jis_x0201: *out = CharacterEncoding::jis_x0201; return true;
    case InspectProfile::jis_x0208: *out = CharacterEncoding::jis_x0208; return true;
    case InspectProfile::shift_jis_ascii: *out = CharacterEncoding::shift_jis_ascii; return true;
    default: return false;
  }
}

size_t format_hex_upper(const uint8_t* bytes, size_t nbytes, char* out, size_t out_cap) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  if (!out || out_cap == 0) return 0;
  size_t w = 0;
  for (size_t i = 0; i < nbytes; ++i) {
    if (i > 0 && w + 1u < out_cap) out[w++] = ' ';
    if (w + 2u >= out_cap) break;
    out[w++] = kHex[(bytes[i] >> 4) & 0xFu];
    out[w++] = kHex[bytes[i] & 0xFu];
  }
  out[w] = '\0';
  return w;
}

}  // namespace

bool parse_inspect_profile(const char* name, InspectProfile* out) {
  if (!name || !name[0] || !out) return false;
  if (eq_ci_norm(name, "AUTO")) { *out = InspectProfile::auto_detect; return true; }
  if (eq_ci_norm(name, "RAW")) { *out = InspectProfile::raw; return true; }
  if (eq_ci_norm(name, "ASCII7")) { *out = InspectProfile::ascii7; return true; }
  if (eq_ci_norm(name, "LATIN1")) { *out = InspectProfile::latin1; return true; }
  if (eq_ci_norm(name, "WIN1252") || eq_ci_norm(name, "WINDOWS1252")) {
    *out = InspectProfile::windows1252;
    return true;
  }
  if (eq_ci_norm(name, "UTF16LE")) { *out = InspectProfile::utf16le; return true; }
  if (eq_ci_norm(name, "UTF16BE")) { *out = InspectProfile::utf16be; return true; }
  if (eq_ci_norm(name, "UCS2LE")) { *out = InspectProfile::ucs2le; return true; }
  if (eq_ci_norm(name, "UCS2BE")) { *out = InspectProfile::ucs2be; return true; }
  if (eq_ci_norm(name, "JIS0201") || eq_ci_norm(name, "JISX0201")) {
    *out = InspectProfile::jis_x0201;
    return true;
  }
  if (eq_ci_norm(name, "JIS0208") || eq_ci_norm(name, "JISX0208")) {
    *out = InspectProfile::jis_x0208;
    return true;
  }
  if (eq_ci_norm(name, "SHIFTJIS") || eq_ci_norm(name, "SJIS")) {
    *out = InspectProfile::shift_jis_ascii;
    return true;
  }
  if (eq_ci_norm(name, "BASE64") || eq_ci_norm(name, "B64")) {
    *out = InspectProfile::base64_std;
    return true;
  }
  if (eq_ci_norm(name, "ARMOR64") || eq_ci_norm(name, "A64")) {
    *out = InspectProfile::armor64_lsb;
    return true;
  }
  return false;
}

ProfileDecodeResult apply_inspect_profile(InspectProfile profile,
                                          VectorType vec,
                                          TransportEncoding detected_transport,
                                          const char* raw_text, size_t raw_len,
                                          uint16_t payload_bit_len,
                                          char* out_text, size_t out_text_cap,
                                          uint8_t* scratch_bytes, size_t scratch_cap) {
  ProfileDecodeResult res{};
  if (!out_text || out_text_cap == 0) {
    res.error = DecodeError::length_overflow;
    return res;
  }
  out_text[0] = '\0';
  if (!raw_text || raw_len == 0) {
    res.error = DecodeError::empty_input;
    return res;
  }

  if (profile == InspectProfile::auto_detect || profile == InspectProfile::raw) {
    const size_t n = std::min(raw_len, out_text_cap - 1u);
    std::memcpy(out_text, raw_text, n);
    out_text[n] = '\0';
    res.text_len = n;
    res.error = (n < raw_len) ? DecodeError::length_overflow : DecodeError::ok;
    return res;
  }

  if (profile == InspectProfile::base64_std) {
    if (!scratch_bytes || scratch_cap == 0) {
      res.error = DecodeError::length_overflow;
      return res;
    }
    size_t nbytes = 0;
    res.error = unpack_base64_std(raw_text, raw_len, scratch_bytes, scratch_cap, &nbytes);
    if (res.error != DecodeError::ok) return res;
    res.decoded_bytes = nbytes;
    res.binary_output = true;
    res.text_len = format_hex_upper(scratch_bytes, nbytes, out_text, out_text_cap);
    return res;
  }

  if (profile == InspectProfile::armor64_lsb) {
    if (!scratch_bytes || scratch_cap == 0) {
      res.error = DecodeError::length_overflow;
      return res;
    }
    size_t nbytes = 0;
    uint8_t pad = 0;
    res.error = unpack_armor64_0x30_lsb(raw_text, raw_len, scratch_bytes, scratch_cap, &nbytes, &pad);
    if (res.error != DecodeError::ok) return res;
    res.decoded_bytes = nbytes;
    res.binary_output = true;
    res.text_len = format_hex_upper(scratch_bytes, nbytes, out_text, out_text_cap);
    return res;
  }

  CharacterEncoding enc = CharacterEncoding::ascii7;
  if (!to_character_encoding(profile, &enc)) {
    res.error = DecodeError::malformed_payload;
    return res;
  }

  const uint8_t* src_bytes = reinterpret_cast<const uint8_t*>(raw_text);
  size_t src_len = raw_len;
  const bool is_hex_payload = (vec == VectorType::flex_binary || detected_transport == TransportEncoding::hex);
  if (is_hex_payload) {
    if (!scratch_bytes || scratch_cap == 0) {
      res.error = DecodeError::length_overflow;
      return res;
    }
    if (payload_bit_len != 0u && (payload_bit_len % 8u) != 0u) {
      res.non_byte_aligned = true;
      res.error = DecodeError::invalid_padding;
      return res;
    }
    size_t nbytes = 0;
    size_t nbits = 0;
    res.error = unpack_hex_bits(raw_text, raw_len, payload_bit_len, scratch_bytes, scratch_cap, &nbytes, &nbits);
    if (res.error != DecodeError::ok) return res;
    src_bytes = scratch_bytes;
    src_len = nbytes;
    res.decoded_bytes = nbytes;
  }

  size_t out_len = 0;
  res.error = decode_text_profile(enc, src_bytes, src_len, out_text, out_text_cap - 1u, &out_len);
  if (res.error != DecodeError::ok) {
    out_text[0] = '\0';
    res.text_len = 0;
    return res;
  }
  out_text[out_len] = '\0';
  res.text_len = out_len;
  if (!is_hex_payload) res.decoded_bytes = src_len;
  return res;
}

size_t format_lcd_utf8(const char* utf8, size_t utf8_len,
                       char* out, size_t out_cap,
                       bool* out_unrenderable) {
  if (out_unrenderable) *out_unrenderable = false;
  if (!out || out_cap == 0) return 0;
  if (!utf8 || utf8_len == 0) {
    out[0] = '\0';
    return 0;
  }
  size_t i = 0;
  size_t w = 0;
  while (i < utf8_len && w + 1u < out_cap) {
    const unsigned char b0 = static_cast<unsigned char>(utf8[i]);
    if (b0 >= 0x20u && b0 <= 0x7Eu) {
      out[w++] = static_cast<char>(b0);
      ++i;
    } else if (b0 == '\r' || b0 == '\n' || b0 == '\t') {
      out[w++] = ' ';
      ++i;
    } else if (b0 < 0x80u) {
      char tok[8];
      const int n = std::snprintf(tok, sizeof(tok), "<%02X>", static_cast<unsigned>(b0));
      if (n <= 0 || w + static_cast<size_t>(n) >= out_cap) break;
      std::memcpy(out + w, tok, static_cast<size_t>(n));
      w += static_cast<size_t>(n);
      ++i;
    } else {
      uint32_t cp = 0;
      size_t seq = 1;
      bool ok = false;
      if ((b0 & 0xE0u) == 0xC0u && i + 1u < utf8_len) {
        const unsigned char b1 = static_cast<unsigned char>(utf8[i + 1u]);
        if ((b1 & 0xC0u) == 0x80u) {
          cp = (static_cast<uint32_t>(b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
          ok = (cp >= 0x80u);
          seq = 2;
        }
      } else if ((b0 & 0xF0u) == 0xE0u && i + 2u < utf8_len) {
        const unsigned char b1 = static_cast<unsigned char>(utf8[i + 1u]);
        const unsigned char b2 = static_cast<unsigned char>(utf8[i + 2u]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
          cp = (static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
               (static_cast<uint32_t>(b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
          ok = (cp >= 0x800u && !(cp >= 0xD800u && cp <= 0xDFFFu));
          seq = 3;
        }
      } else if ((b0 & 0xF8u) == 0xF0u && i + 3u < utf8_len) {
        const unsigned char b1 = static_cast<unsigned char>(utf8[i + 1u]);
        const unsigned char b2 = static_cast<unsigned char>(utf8[i + 2u]);
        const unsigned char b3 = static_cast<unsigned char>(utf8[i + 3u]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
          cp = (static_cast<uint32_t>(b0 & 0x07u) << 18) |
               (static_cast<uint32_t>(b1 & 0x3Fu) << 12) |
               (static_cast<uint32_t>(b2 & 0x3Fu) << 6) | (b3 & 0x3Fu);
          ok = (cp >= 0x10000u && cp <= 0x10FFFFu);
          seq = 4;
        }
      }
      if (ok && cp >= 0xA0u && cp <= 0xFFu) {  // the pager's Latin-1 fonts draw these
        if (w + seq >= out_cap) break;
        std::memcpy(out + w, utf8 + i, seq);
        w += seq;
        i += seq;
      } else if (ok) {
        if (out_unrenderable) *out_unrenderable = true;
        char tok[16];
        const int n = std::snprintf(tok, sizeof(tok), "U+%04lX", static_cast<unsigned long>(cp));
        if (n <= 0 || w + static_cast<size_t>(n) >= out_cap) break;
        std::memcpy(out + w, tok, static_cast<size_t>(n));
        w += static_cast<size_t>(n);
        i += seq;
      } else {
        if (out_unrenderable) *out_unrenderable = true;
        char tok[8];
        const int n = std::snprintf(tok, sizeof(tok), "<%02X>", static_cast<unsigned>(b0));
        if (n <= 0 || w + static_cast<size_t>(n) >= out_cap) break;
        std::memcpy(out + w, tok, static_cast<size_t>(n));
        w += static_cast<size_t>(n);
        ++i;
      }
    }
  }
  out[w] = '\0';
  return w;
}

const char* vector_type_name(VectorType vec) {
  switch (vec) {
    case VectorType::pocsag_alpha: return "POCSAG ALPHA";
    case VectorType::pocsag_numeric: return "POCSAG NUM";
    case VectorType::pocsag_tone: return "POCSAG TONE";
    case VectorType::flex_secure: return "FLEX SECURE";
    case VectorType::flex_short_instr: return "FLEX SI";
    case VectorType::flex_tone: return "FLEX TONE";
    case VectorType::flex_numeric: return "FLEX NUM";
    case VectorType::flex_special_numeric: return "FLEX SP-NUM";
    case VectorType::flex_alpha: return "FLEX ALPHA";
    case VectorType::flex_binary: return "FLEX BINARY";
    case VectorType::flex_numbered_numeric: return "FLEX N-NUM";
    default: return "UNKNOWN";
  }
}

const char* transport_name(TransportEncoding enc) {
  switch (enc) {
    case TransportEncoding::text_ascii7: return "ASCII-7";
    case TransportEncoding::armor64_0x30_lsb: return "ARMOR64-LSB";
    case TransportEncoding::armor64_0x30_msb: return "ARMOR64-MSB";
    case TransportEncoding::base64_std: return "BASE64";
    case TransportEncoding::hex: return "HEX";
    default: return "NONE";
  }
}

const char* payload_format_name(PayloadFormat fmt) {
  switch (fmt) {
    case PayloadFormat::readable_text: return "TEXT";
    case PayloadFormat::encoded_text: return "ENC TEXT";
    case PayloadFormat::binary_block16: return "BIN16";
    case PayloadFormat::binary_unaligned: return "BIN";
    case PayloadFormat::malformed: return "MALFORMED";
    default: return "EMPTY";
  }
}

const char* security_class_badge(SecurityClass sec, TransportEncoding enc) {
  switch (sec) {
    case SecurityClass::plain_text: return "TEXT";
    case SecurityClass::candidate_encoded_data:
      if (enc == TransportEncoding::armor64_0x30_lsb) return "CAND A64";
      if (enc == TransportEncoding::base64_std) return "CAND B64";
      return "CAND DATA";
    case SecurityClass::encoded_app_data: return "APP DATA";
    case SecurityClass::opaque_app_data:
      if (enc == TransportEncoding::armor64_0x30_lsb) return "OPAQUE A64";
      if (enc == TransportEncoding::base64_std) return "OPAQUE B64";
      return "OPAQUE";
    case SecurityClass::secure_vector: return "SECURE VEC";
    case SecurityClass::encrypted_documented: return "ENCRYPTED";
    case SecurityClass::key_unavailable: return "NO KEY";
    case SecurityClass::decrypt_candidate: return "CAND DEC";
    case SecurityClass::decrypt_app_valid: return "APP VALID";
    case SecurityClass::decrypt_authenticated: return "AUTH DEC";
    case SecurityClass::decrypt_failed: return "DEC FAIL";
    default: return "UNKNOWN";
  }
}

const char* security_class_detail(SecurityClass sec) {
  switch (sec) {
    case SecurityClass::plain_text: return "Readable text";
    case SecurityClass::candidate_encoded_data: return "Candidate 6-bit armor (unverified)";
    case SecurityClass::encoded_app_data: return "Decoded 6-bit text / binary data";
    case SecurityClass::opaque_app_data: return "Opaque app data (protocol unknown)";
    case SecurityClass::secure_vector: return "FLEX SECURE vector (vtype=0)";
    case SecurityClass::encrypted_documented: return "Encrypted (documented format)";
    case SecurityClass::key_unavailable: return "Encrypted (key unavailable)";
    case SecurityClass::decrypt_candidate: return "Candidate plaintext (unauthenticated)";
    case SecurityClass::decrypt_app_valid: return "App-validated (unauthenticated)";
    case SecurityClass::decrypt_authenticated: return "Authenticated plaintext";
    case SecurityClass::decrypt_failed: return "Decryption failed (user key)";
    default: return "Unknown";
  }
}

const char* decode_error_name(DecodeError err) {
  switch (err) {
    case DecodeError::ok: return "OK";
    case DecodeError::empty_input: return "EMPTY";
    case DecodeError::invalid_char: return "BAD_CHAR";
    case DecodeError::invalid_padding: return "BAD_PAD";
    case DecodeError::length_overflow: return "OVERFLOW";
    case DecodeError::incomplete_fragments: return "INCOMPLETE";
    case DecodeError::fragment_gap: return "FRAG_GAP";
    case DecodeError::truncated_payload: return "TRUNCATED";
    case DecodeError::malformed_payload: return "MALFORMED";
    default: return "UNKNOWN";
  }
}

bool is_security_flagged(SecurityClass sec) {
  return sec != SecurityClass::plain_text &&
         sec != SecurityClass::decrypt_candidate &&
         sec != SecurityClass::decrypt_app_valid &&
         sec != SecurityClass::decrypt_authenticated;
}

}  // namespace orcsdr::pager_app

#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

#include "pager_app_layer.hpp"

namespace orcsdr::pocsag_keys {

enum class Cipher : uint8_t { aes128, aes192, aes256 };
enum class Mode : uint8_t { ecb, cbc, cbc_prefix };
enum class PaddingMode : uint8_t { pkcs7 = 0, none, null_pad };

enum class DecryptStatus : uint8_t {
  not_attempted = 0,
  no_applicable_key,
  unsupported_algorithm,
  unsupported_mode,
  invalid_transport,
  invalid_ciphertext_length,
  invalid_padding,
  candidate_plaintext,
  application_validated_plaintext,
  authenticated_plaintext,
  authentication_failed,
  malformed_app_payload,
  output_buffer_overflow,
  internal_error,
};

struct DecryptResult {
  DecryptStatus status = DecryptStatus::not_attempted;
  size_t raw_len = 0;
  size_t display_len = 0;
  bool is_binary = false;
  bool printable_ascii = false;
  bool authenticated = false;  // Always false for unauthenticated AES-ECB/CBC.
  bool matched_wildcard = false;
  uint32_t matched_capcode = 0;
  Cipher cipher_used = Cipher::aes128;
  Mode mode_used = Mode::ecb;
  PaddingMode padding_used = PaddingMode::pkcs7;
};

struct KeyEntry {
  uint32_t capcode = 0;
  bool wildcard = false;
  Cipher cipher = Cipher::aes128;
  Mode mode = Mode::cbc_prefix;
  PaddingMode padding = PaddingMode::pkcs7;
  uint8_t key[32]{};
  uint8_t iv[16]{};
  bool has_iv = false;
};

inline const char* decrypt_status_name(DecryptStatus st) {
  switch (st) {
    case DecryptStatus::not_attempted: return "NOT_ATTEMPTED";
    case DecryptStatus::no_applicable_key: return "NO_KEY";
    case DecryptStatus::unsupported_algorithm: return "UNSUP_ALG";
    case DecryptStatus::unsupported_mode: return "UNSUP_MODE";
    case DecryptStatus::invalid_transport: return "BAD_TRANSPORT";
    case DecryptStatus::invalid_ciphertext_length: return "BAD_CT_LEN";
    case DecryptStatus::invalid_padding: return "BAD_PAD";
    case DecryptStatus::candidate_plaintext: return "CANDIDATE_PT";
    case DecryptStatus::application_validated_plaintext: return "APP_VALID_PT";
    case DecryptStatus::authenticated_plaintext: return "AUTH_PT";
    case DecryptStatus::authentication_failed: return "AUTH_FAIL";
    case DecryptStatus::malformed_app_payload: return "MALFORMED_APP";
    case DecryptStatus::output_buffer_overflow: return "BUF_OVERFLOW";
    case DecryptStatus::internal_error: return "INTERNAL_ERR";
    default: return "UNKNOWN";
  }
}

namespace detail {

inline constexpr uint8_t kSbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16};

inline constexpr uint8_t kInvSbox[256] = {
    0x52, 0x09, 0x6a, 0xd5, 0x30, 0x36, 0xa5, 0x38, 0xbf, 0x40, 0xa3, 0x9e, 0x81, 0xf3, 0xd7, 0xfb,
    0x7c, 0xe3, 0x39, 0x82, 0x9b, 0x2f, 0xff, 0x87, 0x34, 0x8e, 0x43, 0x44, 0xc4, 0xde, 0xe9, 0xcb,
    0x54, 0x7b, 0x94, 0x32, 0xa6, 0xc2, 0x23, 0x3d, 0xee, 0x4c, 0x95, 0x0b, 0x42, 0xfa, 0xc3, 0x4e,
    0x08, 0x2e, 0xa1, 0x66, 0x28, 0xd9, 0x24, 0xb2, 0x76, 0x5b, 0xa2, 0x49, 0x6d, 0x8b, 0xd1, 0x25,
    0x72, 0xf8, 0xf6, 0x64, 0x86, 0x68, 0x98, 0x16, 0xd4, 0xa4, 0x5c, 0xcc, 0x5d, 0x65, 0xb6, 0x92,
    0x6c, 0x70, 0x48, 0x50, 0xfd, 0xed, 0xb9, 0xda, 0x5e, 0x15, 0x46, 0x57, 0xa7, 0x8d, 0x9d, 0x84,
    0x90, 0xd8, 0xab, 0x00, 0x8c, 0xbc, 0xd3, 0x0a, 0xf7, 0xe4, 0x58, 0x05, 0xb8, 0xb3, 0x45, 0x06,
    0xd0, 0x2c, 0x1e, 0x8f, 0xca, 0x3f, 0x0f, 0x02, 0xc1, 0xaf, 0xbd, 0x03, 0x01, 0x13, 0x8a, 0x6b,
    0x3a, 0x91, 0x11, 0x41, 0x4f, 0x67, 0xdc, 0xea, 0x97, 0xf2, 0xcf, 0xce, 0xf0, 0xb4, 0xe6, 0x73,
    0x96, 0xac, 0x74, 0x22, 0xe7, 0xad, 0x35, 0x85, 0xe2, 0xf9, 0x37, 0xe8, 0x1c, 0x75, 0xdf, 0x6e,
    0x47, 0xf1, 0x1a, 0x71, 0x1d, 0x29, 0xc5, 0x89, 0x6f, 0xb7, 0x62, 0x0e, 0xaa, 0x18, 0xbe, 0x1b,
    0xfc, 0x56, 0x3e, 0x4b, 0xc6, 0xd2, 0x79, 0x20, 0x9a, 0xdb, 0xc0, 0xfe, 0x78, 0xcd, 0x5a, 0xf4,
    0x1f, 0xdd, 0xa8, 0x33, 0x88, 0x07, 0xc7, 0x31, 0xb1, 0x12, 0x10, 0x59, 0x27, 0x80, 0xec, 0x5f,
    0x60, 0x51, 0x7f, 0xa9, 0x19, 0xb5, 0x4a, 0x0d, 0x2d, 0xe5, 0x7a, 0x9f, 0x93, 0xc9, 0x9c, 0xef,
    0xa0, 0xe0, 0x3b, 0x4d, 0xae, 0x2a, 0xf5, 0xb0, 0xc8, 0xeb, 0xbb, 0x3c, 0x83, 0x53, 0x99, 0x61,
    0x17, 0x2b, 0x04, 0x7e, 0xba, 0x77, 0xd6, 0x26, 0xe1, 0x69, 0x14, 0x63, 0x55, 0x21, 0x0c, 0x7d};

inline constexpr uint8_t kRcon[11] = {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36};

inline uint8_t xtime(uint8_t x) { return static_cast<uint8_t>((x << 1) ^ ((x >> 7) * 0x1b)); }

inline uint8_t gmul(uint8_t a, uint8_t b) {
  uint8_t p = 0;
  for (int i = 0; i < 8; ++i) {
    if (b & 1u) p ^= a;
    a = xtime(a);
    b >>= 1;
  }
  return p;
}

inline void key_expansion(const uint8_t* key, size_t key_bytes, uint8_t rk[240], int* out_nr) {
  const int nk = (key_bytes == 32) ? 8 : ((key_bytes == 24) ? 6 : 4);
  const int nr = nk + 6;
  *out_nr = nr;
  std::memcpy(rk, key, static_cast<size_t>(nk * 4));
  const int total_words = 4 * (nr + 1);
  for (int i = nk; i < total_words; ++i) {
    uint8_t t[4];
    std::memcpy(t, &rk[(i - 1) * 4], 4);
    if (i % nk == 0) {
      const uint8_t tmp = t[0];
      t[0] = kSbox[t[1]] ^ kRcon[i / nk];
      t[1] = kSbox[t[2]];
      t[2] = kSbox[t[3]];
      t[3] = kSbox[tmp];
    } else if (nk > 6 && (i % nk) == 4) {
      for (int j = 0; j < 4; ++j) t[j] = kSbox[t[j]];
    }
    for (int j = 0; j < 4; ++j) {
      rk[i * 4 + j] = rk[(i - nk) * 4 + j] ^ t[j];
    }
  }
}

inline void add_round_key(uint8_t state[16], const uint8_t* rk) {
  for (int i = 0; i < 16; ++i) state[i] ^= rk[i];
}

inline void sub_bytes(uint8_t state[16]) {
  for (int i = 0; i < 16; ++i) state[i] = kSbox[state[i]];
}

inline void inv_sub_bytes(uint8_t state[16]) {
  for (int i = 0; i < 16; ++i) state[i] = kInvSbox[state[i]];
}

inline void shift_rows(uint8_t s[16]) {
  uint8_t t = s[1];
  s[1] = s[5]; s[5] = s[9]; s[9] = s[13]; s[13] = t;
  std::swap(s[2], s[10]); std::swap(s[6], s[14]);
  t = s[15];
  s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t;
}

inline void inv_shift_rows(uint8_t s[16]) {
  uint8_t t = s[13];
  s[13] = s[9]; s[9] = s[5]; s[5] = s[1]; s[1] = t;
  std::swap(s[2], s[10]); std::swap(s[6], s[14]);
  t = s[3];
  s[3] = s[7]; s[7] = s[11]; s[11] = s[15]; s[15] = t;
}

inline void mix_columns(uint8_t s[16]) {
  for (int c = 0; c < 4; ++c) {
    uint8_t* col = &s[c * 4];
    const uint8_t a = col[0], b = col[1], d = col[2], e = col[3];
    const uint8_t x = a ^ b ^ d ^ e;
    col[0] ^= x ^ xtime(a ^ b);
    col[1] ^= x ^ xtime(b ^ d);
    col[2] ^= x ^ xtime(d ^ e);
    col[3] ^= x ^ xtime(e ^ a);
  }
}

inline void inv_mix_columns(uint8_t s[16]) {
  for (int c = 0; c < 4; ++c) {
    uint8_t* col = &s[c * 4];
    const uint8_t a = col[0], b = col[1], d = col[2], e = col[3];
    col[0] = gmul(a, 0x0e) ^ gmul(b, 0x0b) ^ gmul(d, 0x0d) ^ gmul(e, 0x09);
    col[1] = gmul(a, 0x09) ^ gmul(b, 0x0e) ^ gmul(d, 0x0b) ^ gmul(e, 0x0d);
    col[2] = gmul(a, 0x0d) ^ gmul(b, 0x09) ^ gmul(d, 0x0e) ^ gmul(e, 0x0b);
    col[3] = gmul(a, 0x0b) ^ gmul(b, 0x0d) ^ gmul(d, 0x09) ^ gmul(e, 0x0e);
  }
}

inline int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

inline bool parse_hex(const char* s, size_t len, uint8_t* out, size_t expected_bytes) {
  if (len != expected_bytes * 2) return false;
  for (size_t i = 0; i < expected_bytes; ++i) {
    const int hi = hex_val(s[i * 2]);
    const int lo = hex_val(s[i * 2 + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  return true;
}

inline bool iequals(const char* a, size_t alen, const char* b) {
  const size_t blen = std::strlen(b);
  if (alen != blen) return false;
  for (size_t i = 0; i < alen; ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

inline bool parse_padding(const char* s, size_t len, PaddingMode* out) {
  if (iequals(s, len, "pkcs7")) { *out = PaddingMode::pkcs7; return true; }
  if (iequals(s, len, "none")) { *out = PaddingMode::none; return true; }
  if (iequals(s, len, "null")) { *out = PaddingMode::null_pad; return true; }
  return false;
}

}  // namespace detail

// Exposed for NIST FIPS-197 known-answer self-tests and host unit tests.
inline void aes_encrypt_block(const uint8_t* key, size_t key_bytes, const uint8_t in[16], uint8_t out[16]) {
  uint8_t rk[240];
  int nr = 10;
  detail::key_expansion(key, key_bytes, rk, &nr);
  std::memcpy(out, in, 16);
  detail::add_round_key(out, rk);
  for (int r = 1; r < nr; ++r) {
    detail::sub_bytes(out);
    detail::shift_rows(out);
    detail::mix_columns(out);
    detail::add_round_key(out, &rk[r * 16]);
  }
  detail::sub_bytes(out);
  detail::shift_rows(out);
  detail::add_round_key(out, &rk[nr * 16]);
}

inline void aes_decrypt_block(const uint8_t* key, size_t key_bytes, const uint8_t in[16], uint8_t out[16]) {
  uint8_t rk[240];
  int nr = 10;
  detail::key_expansion(key, key_bytes, rk, &nr);
  std::memcpy(out, in, 16);
  detail::add_round_key(out, &rk[nr * 16]);
  for (int r = nr - 1; r >= 1; --r) {
    detail::inv_shift_rows(out);
    detail::inv_sub_bytes(out);
    detail::add_round_key(out, &rk[r * 16]);
    detail::inv_mix_columns(out);
  }
  detail::inv_shift_rows(out);
  detail::inv_sub_bytes(out);
  detail::add_round_key(out, rk);
}

// Stage 3: Strict padding validation per configured PaddingMode.
// Never silently falls back from invalid PKCS#7 to null-stripping.
inline DecryptStatus unpad_strict(PaddingMode mode, const uint8_t* pt, size_t pt_len, size_t* out_len) {
  if (!pt || pt_len == 0 || !out_len) return DecryptStatus::internal_error;
  *out_len = 0;
  if (mode == PaddingMode::none) {
    *out_len = pt_len;
    return DecryptStatus::candidate_plaintext;
  }
  if (mode == PaddingMode::null_pad) {
    size_t n = pt_len;
    while (n > 0 && pt[n - 1] == 0x00u) --n;
    if (n == 0) return DecryptStatus::invalid_padding;
    *out_len = n;
    return DecryptStatus::candidate_plaintext;
  }
  if (mode == PaddingMode::pkcs7) {
    const uint8_t pad = pt[pt_len - 1];
    if (pad < 1u || pad > 16u || pt_len < pad) return DecryptStatus::invalid_padding;
    for (size_t i = 0; i < pad; ++i) {
      if (pt[pt_len - 1u - i] != pad) return DecryptStatus::invalid_padding;
    }
    *out_len = pt_len - pad;
    return DecryptStatus::candidate_plaintext;
  }
  return DecryptStatus::unsupported_mode;
}

// Bounded (PSRAM-friendly) key ring for user-supplied AES-128/192/256 keys
// loaded from /orcsdr/pocsag_keys.cfg on SD card. Never logs or exposes keys.
class KeyRing {
 public:
  static constexpr size_t kMaxKeys = 32;

  void clear() {
    for (auto& e : entries_) e = KeyEntry{};
    count_ = 0;
  }

  size_t count() const { return count_; }

  bool add_entry(const KeyEntry& entry) {
    if (count_ >= kMaxKeys) return false;
    entries_[count_++] = entry;
    return true;
  }

  // Parses /orcsdr/pocsag_keys.cfg text:
  //   capcode,cipher,mode,hex_key[,hex_iv_or_padding[,padding]]
  // where capcode is decimal or '*', cipher is aes128|aes192|aes256,
  // mode is ecb|cbc|cbc_prefix, padding is pkcs7|none|null (default pkcs7).
  // Note: cbc_prefix is retained only for explicit user-configured test keys.
  // Observed 931.8625 MHz FLEX 0x30..0x6F payloads share identical initial blocks
  // across capcodes, which contradicts random-IV CBC prefix framing.
  size_t load_from_text(const char* text, size_t length) {
    clear();
    if (!text || length == 0) return 0;
    size_t pos = 0;
    while (pos < length && count_ < kMaxKeys) {
      size_t line_end = pos;
      while (line_end < length && text[line_end] != '\n' && text[line_end] != '\r') ++line_end;
      const char* line = text + pos;
      size_t line_len = line_end - pos;
      pos = line_end + 1;
      while (line_len > 0 && std::isspace(static_cast<unsigned char>(*line))) {
        ++line;
        --line_len;
      }
      while (line_len > 0 && std::isspace(static_cast<unsigned char>(line[line_len - 1]))) {
        --line_len;
      }
      if (line_len == 0 || line[0] == '#') continue;

      const char* f_ptr[6]{};
      size_t f_len[6]{};
      int nf = 0;
      size_t start = 0;
      for (size_t i = 0; i <= line_len && nf < 6; ++i) {
        if (i == line_len || line[i] == ',') {
          const char* fp = line + start;
          size_t fl = i - start;
          while (fl > 0 && std::isspace(static_cast<unsigned char>(*fp))) { ++fp; --fl; }
          while (fl > 0 && std::isspace(static_cast<unsigned char>(fp[fl - 1]))) { --fl; }
          f_ptr[nf] = fp;
          f_len[nf] = fl;
          ++nf;
          start = i + 1;
        }
      }
      if (nf < 4) continue;

      KeyEntry entry{};
      if (f_len[0] == 1 && f_ptr[0][0] == '*') {
        entry.wildcard = true;
      } else {
        if (f_len[0] == 0) continue;
        uint64_t cc = 0;
        bool digits_ok = true;
        for (size_t i = 0; i < f_len[0]; ++i) {
          if (f_ptr[0][i] < '0' || f_ptr[0][i] > '9') { digits_ok = false; break; }
          cc = cc * 10u + static_cast<uint64_t>(f_ptr[0][i] - '0');
          if (cc > 0xFFFFFFFFULL) { digits_ok = false; break; }
        }
        if (!digits_ok || cc == 0) continue;
        entry.capcode = static_cast<uint32_t>(cc);
      }

      if (detail::iequals(f_ptr[1], f_len[1], "aes128")) entry.cipher = Cipher::aes128;
      else if (detail::iequals(f_ptr[1], f_len[1], "aes192")) entry.cipher = Cipher::aes192;
      else if (detail::iequals(f_ptr[1], f_len[1], "aes256")) entry.cipher = Cipher::aes256;
      else continue;

      if (detail::iequals(f_ptr[2], f_len[2], "ecb")) entry.mode = Mode::ecb;
      else if (detail::iequals(f_ptr[2], f_len[2], "cbc")) entry.mode = Mode::cbc;
      else if (detail::iequals(f_ptr[2], f_len[2], "cbc_prefix")) entry.mode = Mode::cbc_prefix;
      else continue;

      const size_t key_bytes = (entry.cipher == Cipher::aes256)
                                   ? 32u
                                   : ((entry.cipher == Cipher::aes192) ? 24u : 16u);
      if (!detail::parse_hex(f_ptr[3], f_len[3], entry.key, key_bytes)) continue;

      if (nf >= 5 && f_len[4] > 0) {
        PaddingMode pm{};
        if (detail::parse_padding(f_ptr[4], f_len[4], &pm)) {
          entry.padding = pm;
        } else if (f_len[4] == 1 && f_ptr[4][0] == '-') {
          entry.has_iv = false;
        } else {
          if (!detail::parse_hex(f_ptr[4], f_len[4], entry.iv, 16u)) continue;
          entry.has_iv = true;
        }
      }
      if (nf >= 6 && f_len[5] > 0) {
        if (!detail::parse_padding(f_ptr[5], f_len[5], &entry.padding)) continue;
      }

      add_entry(entry);
    }
    return count_;
  }

  bool has_key_for(uint32_t capcode) const {
    for (size_t i = 0; i < count_; ++i) {
      if (entries_[i].wildcard || entries_[i].capcode == capcode) return true;
    }
    return false;
  }

  // Separated cryptographic transformation + padding + formatting pipeline.
  // Never claims authenticated_plaintext for legacy unauthenticated AES-ECB/CBC.
  // Preserves raw binary plaintext in out_raw without requiring printable ASCII.
  DecryptResult decrypt_transport(uint32_t capcode, pager_app::TransportEncoding transport,
                                  const char* in_text, size_t in_len,
                                  uint8_t* out_raw, size_t out_raw_cap,
                                  char* out_display = nullptr, size_t out_display_cap = 0) const {
    DecryptResult res{};
    if (!in_text || in_len == 0) {
      res.status = DecryptStatus::malformed_app_payload;
      return res;
    }

    // Stage 1: Transport decoding (strictly matching pre-classified transport).
    uint8_t ct[512]{};
    size_t ct_len = 0;
    if (transport == pager_app::TransportEncoding::armor64_0x30_lsb) {
      uint8_t pad = 0;
      const auto err = pager_app::unpack_armor64_0x30_lsb(in_text, in_len, ct, sizeof(ct), &ct_len, &pad);
      if (err == pager_app::DecodeError::length_overflow) {
        res.status = DecryptStatus::output_buffer_overflow;
        return res;
      }
      if (err != pager_app::DecodeError::ok) {
        res.status = DecryptStatus::malformed_app_payload;
        return res;
      }
    } else if (transport == pager_app::TransportEncoding::hex) {
      const auto err = pager_app::unpack_hex(in_text, in_len, ct, sizeof(ct), &ct_len);
      if (err == pager_app::DecodeError::length_overflow) {
        res.status = DecryptStatus::output_buffer_overflow;
        return res;
      }
      if (err != pager_app::DecodeError::ok) {
        res.status = DecryptStatus::malformed_app_payload;
        return res;
      }
    } else {
      res.status = DecryptStatus::invalid_transport;
      return res;
    }

    if (ct_len < 16u || (ct_len % 16u) != 0) {
      res.status = DecryptStatus::invalid_ciphertext_length;
      return res;
    }

    if (count_ == 0 || !has_key_for(capcode)) {
      res.status = DecryptStatus::no_applicable_key;
      return res;
    }

    DecryptResult best_failure{};
    best_failure.status = DecryptStatus::no_applicable_key;

    // Stage 2 & 3: Exact capcode keys first, then wildcard keys.
    for (size_t pass = 0; pass < 2; ++pass) {
      const bool want_wild = (pass == 1);
      for (size_t i = 0; i < count_; ++i) {
        const KeyEntry& e = entries_[i];
        if (e.wildcard != want_wild) continue;
        if (!e.wildcard && e.capcode != capcode) continue;

        DecryptResult attempt = try_entry_structured(
            e, ct, ct_len, out_raw, out_raw_cap, out_display, out_display_cap);
        if (attempt.status == DecryptStatus::candidate_plaintext ||
            attempt.status == DecryptStatus::application_validated_plaintext ||
            attempt.status == DecryptStatus::authenticated_plaintext) {
          return attempt;
        }
        // Surface overflow or invalid_ciphertext_length/invalid_padding deterministically.
        if (attempt.status == DecryptStatus::output_buffer_overflow) return attempt;
        if (best_failure.status == DecryptStatus::no_applicable_key ||
            attempt.status == DecryptStatus::invalid_padding) {
          best_failure = attempt;
        }
      }
    }
    return best_failure;
  }

  // Compatibility wrapper returning true only on valid unpadded candidate/validated
  // printable plaintext that fits out_text without truncation.
  bool try_decrypt_transport(uint32_t capcode, pager_app::TransportEncoding transport,
                             const char* in_text, uint16_t in_len,
                             char* out_text, uint16_t out_cap, uint16_t* out_len) const {
    if (!out_text || out_cap < 2u) return false;
    uint8_t raw[512]{};
    const DecryptResult r = decrypt_transport(
        capcode, transport, in_text, in_len, raw, sizeof(raw), out_text, out_cap);
    if ((r.status == DecryptStatus::candidate_plaintext ||
         r.status == DecryptStatus::application_validated_plaintext ||
         r.status == DecryptStatus::authenticated_plaintext) &&
        r.printable_ascii && !r.is_binary) {
      if (out_len) *out_len = static_cast<uint16_t>(r.display_len);
      return true;
    }
    return false;
  }

  // Convenience wrapper when transport is not pre-classified: checks LSB-first
  // 0x30..0x6F armor first, then strict hex. Never falls back to MSB-first.
  bool try_decrypt(uint32_t capcode, const char* in_text, uint16_t in_len,
                   char* out_text, uint16_t out_cap, uint16_t* out_len) const {
    if (try_decrypt_transport(capcode, pager_app::TransportEncoding::armor64_0x30_lsb,
                              in_text, in_len, out_text, out_cap, out_len)) {
      return true;
    }
    return try_decrypt_transport(capcode, pager_app::TransportEncoding::hex,
                                 in_text, in_len, out_text, out_cap, out_len);
  }

 private:
  DecryptResult try_entry_structured(const KeyEntry& entry, const uint8_t* ct, size_t ct_len,
                                     uint8_t* out_raw, size_t out_raw_cap,
                                     char* out_display, size_t out_display_cap) const {
    DecryptResult res{};
    res.matched_wildcard = entry.wildcard;
    res.matched_capcode = entry.capcode;
    res.cipher_used = entry.cipher;
    res.mode_used = entry.mode;
    res.padding_used = entry.padding;
    res.authenticated = false;

    if (!ct || ct_len < 16u || (ct_len % 16u) != 0) {
      res.status = DecryptStatus::invalid_ciphertext_length;
      return res;
    }
    if (entry.mode == Mode::cbc_prefix && ct_len < 32u) {
      res.status = DecryptStatus::invalid_ciphertext_length;
      return res;
    }

    uint8_t pt[512]{};
    if (ct_len > sizeof(pt)) {
      res.status = DecryptStatus::output_buffer_overflow;
      return res;
    }

    const size_t key_bytes = (entry.cipher == Cipher::aes256)
                                 ? 32u
                                 : ((entry.cipher == Cipher::aes192) ? 24u : 16u);
    size_t pt_len = 0;

    if (entry.mode == Mode::ecb) {
      for (size_t off = 0; off < ct_len; off += 16u) {
        aes_decrypt_block(entry.key, key_bytes, ct + off, pt + off);
      }
      pt_len = ct_len;
    } else if (entry.mode == Mode::cbc || entry.mode == Mode::cbc_prefix) {
      uint8_t prev[16]{};
      size_t start_off = 0;
      if (entry.mode == Mode::cbc_prefix) {
        std::memcpy(prev, ct, 16u);
        start_off = 16u;
      } else {
        std::memcpy(prev, entry.iv, 16u);
      }
      for (size_t off = start_off; off < ct_len; off += 16u) {
        uint8_t dec[16]{};
        aes_decrypt_block(entry.key, key_bytes, ct + off, dec);
        for (size_t j = 0; j < 16u; ++j) {
          pt[pt_len + j] = static_cast<uint8_t>(dec[j] ^ prev[j]);
        }
        std::memcpy(prev, ct + off, 16u);
        pt_len += 16u;
      }
    } else {
      res.status = DecryptStatus::unsupported_mode;
      return res;
    }

    size_t unpadded_len = 0;
    const DecryptStatus pad_st = unpad_strict(entry.padding, pt, pt_len, &unpadded_len);
    if (pad_st != DecryptStatus::candidate_plaintext) {
      res.status = pad_st;
      return res;
    }
    if (unpadded_len == 0) {
      res.status = DecryptStatus::invalid_padding;
      return res;
    }

    // Stage 4: Check raw buffer capacity without silent truncation.
    if (out_raw) {
      if (unpadded_len > out_raw_cap) {
        res.status = DecryptStatus::output_buffer_overflow;
        return res;
      }
      std::memcpy(out_raw, pt, unpadded_len);
    }
    res.raw_len = unpadded_len;

    // Stage 5: Inspect plaintext without rejecting binary payloads.
    bool all_printable = true;
    for (size_t i = 0; i < unpadded_len; ++i) {
      const uint8_t ch = pt[i];
      if (!((ch >= 0x20u && ch <= 0x7Eu) || ch == '\r' || ch == '\n' || ch == '\t')) {
        all_printable = false;
        break;
      }
    }
    res.printable_ascii = all_printable;
    res.is_binary = !all_printable;

    if (out_display && out_display_cap > 0) {
      if (all_printable) {
        if (unpadded_len + 1u > out_display_cap) {
          res.status = DecryptStatus::output_buffer_overflow;
          return res;
        }
        for (size_t i = 0; i < unpadded_len; ++i) {
          const uint8_t ch = pt[i];
          out_display[i] = (ch == '\r' || ch == '\n' || ch == '\t') ? ' ' : static_cast<char>(ch);
        }
        out_display[unpadded_len] = '\0';
        res.display_len = unpadded_len;
      } else {
        // Bounded hex preview for binary plaintext (overflow-checked).
        static constexpr char kHex[17] = "0123456789ABCDEF";
        const size_t need = 4u + unpadded_len * 2u + 1u;  // "BIN:" + hex + NUL
        if (need > out_display_cap) {
          res.status = DecryptStatus::output_buffer_overflow;
          return res;
        }
        std::memcpy(out_display, "BIN:", 4u);
        for (size_t i = 0; i < unpadded_len; ++i) {
          out_display[4u + i * 2u] = kHex[(pt[i] >> 4) & 0xFu];
          out_display[4u + i * 2u + 1u] = kHex[pt[i] & 0xFu];
        }
        out_display[4u + unpadded_len * 2u] = '\0';
        res.display_len = 4u + unpadded_len * 2u;
      }
    }

    // Legacy AES-ECB/CBC has no MAC/AEAD: never report authenticated_plaintext.
    res.status = DecryptStatus::candidate_plaintext;
    return res;
  }

  KeyEntry entries_[kMaxKeys]{};
  size_t count_ = 0;
};

}  // namespace orcsdr::pocsag_keys

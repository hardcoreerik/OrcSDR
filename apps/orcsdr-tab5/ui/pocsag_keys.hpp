#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace orcsdr::pocsag_keys {

enum class Cipher : uint8_t { aes128, aes256 };
enum class Mode : uint8_t { ecb, cbc, cbc_prefix };

struct KeyEntry {
  uint32_t capcode = 0;
  bool wildcard = false;
  Cipher cipher = Cipher::aes128;
  Mode mode = Mode::cbc_prefix;
  uint8_t key[32]{};
  uint8_t iv[16]{};
  bool has_iv = false;
};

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
  const int nk = (key_bytes == 32) ? 8 : 4;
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

inline size_t unpack_6bit_armor_lsb(const char* in, size_t in_len, uint8_t* out, size_t out_cap) {
  if (in_len == 0) return 0;
  uint32_t acc = 0;
  int bits = 0;
  size_t out_len = 0;
  for (size_t i = 0; i < in_len; ++i) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    if (c < 0x30u || c > 0x6Fu) return 0;
    acc |= static_cast<uint32_t>(c - 0x30u) << bits;
    bits += 6;
    if (bits >= 8) {
      if (out_len >= out_cap) return 0;
      out[out_len++] = static_cast<uint8_t>(acc & 0xFFu);
      acc >>= 8;
      bits -= 8;
    }
  }
  if (bits > 0 && acc != 0) return 0;
  if (out_len == 0 || (out_len % 16u) != 0) return 0;
  return out_len;
}

inline size_t unpack_6bit_armor_msb(const char* in, size_t in_len, uint8_t* out, size_t out_cap) {
  if (in_len == 0) return 0;
  uint32_t acc = 0;
  int bits = 0;
  size_t out_len = 0;
  for (size_t i = 0; i < in_len; ++i) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    if (c < 0x30u || c > 0x6Fu) return 0;
    acc = (acc << 6) | static_cast<uint32_t>(c - 0x30u);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (out_len >= out_cap) return 0;
      out[out_len++] = static_cast<uint8_t>((acc >> bits) & 0xFFu);
      acc &= (1u << bits) - 1u;
    }
  }
  if (bits > 0 && acc != 0) return 0;
  if (out_len == 0 || (out_len % 16u) != 0) return 0;
  return out_len;
}

inline size_t unpack_hex_ct(const char* in, size_t in_len, uint8_t* out, size_t out_cap) {
  if (in_len < 32 || (in_len % 32u) != 0) return 0;
  const size_t bytes = in_len / 2u;
  if (bytes > out_cap) return 0;
  return parse_hex(in, in_len, out, bytes) ? bytes : 0;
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

// Bounded (PSRAM-friendly) key ring for user-supplied AES-128/256 keys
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
  //   capcode,cipher,mode,hex_key[,hex_iv]
  // where capcode is decimal or '*', cipher is aes128|aes256,
  // mode is ecb|cbc|cbc_prefix. Returns number of valid keys loaded.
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

      const char* f_ptr[5]{};
      size_t f_len[5]{};
      int nf = 0;
      size_t start = 0;
      for (size_t i = 0; i <= line_len && nf < 5; ++i) {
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
      else if (detail::iequals(f_ptr[1], f_len[1], "aes256")) entry.cipher = Cipher::aes256;
      else continue;

      if (detail::iequals(f_ptr[2], f_len[2], "ecb")) entry.mode = Mode::ecb;
      else if (detail::iequals(f_ptr[2], f_len[2], "cbc")) entry.mode = Mode::cbc;
      else if (detail::iequals(f_ptr[2], f_len[2], "cbc_prefix")) entry.mode = Mode::cbc_prefix;
      else continue;

      const size_t key_bytes = (entry.cipher == Cipher::aes256) ? 32u : 16u;
      if (!detail::parse_hex(f_ptr[3], f_len[3], entry.key, key_bytes)) continue;

      if (nf >= 5 && f_len[4] > 0) {
        if (!detail::parse_hex(f_ptr[4], f_len[4], entry.iv, 16u)) continue;
        entry.has_iv = true;
      }

      add_entry(entry);
    }
    return count_;
  }

  // Attempts to decrypt a 6-bit '0'..'o' armored (LSB-first OTA or MSB-first) or
  // hex ciphertext for capcode. Returns true ONLY if decryption yields valid
  // printable ASCII plaintext (after PKCS#7 or zero-padding removal).
  bool try_decrypt(uint32_t capcode, const char* in_text, uint16_t in_len,
                   char* out_text, uint16_t out_cap, uint16_t* out_len) const {
    if (count_ == 0 || !in_text || in_len == 0) return false;
    uint8_t ct[512]{};
    using UnpackFn = size_t (*)(const char*, size_t, uint8_t*, size_t);
    static constexpr UnpackFn kUnpackers[3] = {
        detail::unpack_6bit_armor_lsb,
        detail::unpack_6bit_armor_msb,
        detail::unpack_hex_ct,
    };
    for (UnpackFn unpack : kUnpackers) {
      const size_t ct_len = unpack(in_text, in_len, ct, sizeof(ct));
      if (ct_len == 0) continue;
      for (size_t pass = 0; pass < 2; ++pass) {
        const bool want_wild = (pass == 1);
        for (size_t i = 0; i < count_; ++i) {
          const KeyEntry& e = entries_[i];
          if (e.wildcard != want_wild) continue;
          if (!e.wildcard && e.capcode != capcode) continue;
          if (try_entry(e, ct, ct_len, out_text, out_cap, out_len)) return true;
        }
      }
    }
    return false;
  }

 private:
  bool try_entry(const KeyEntry& entry, const uint8_t* ct, size_t ct_len,
                 char* out_text, uint16_t out_cap, uint16_t* out_len) const {
    if (!ct || ct_len < 16 || (ct_len % 16u) != 0 || !out_text || out_cap < 2) return false;
    uint8_t pt[512]{};
    if (ct_len > sizeof(pt)) return false;

    const size_t key_bytes = (entry.cipher == Cipher::aes256) ? 32u : 16u;
    size_t pt_len = 0;

    if (entry.mode == Mode::ecb) {
      for (size_t off = 0; off < ct_len; off += 16u) {
        aes_decrypt_block(entry.key, key_bytes, ct + off, pt + off);
      }
      pt_len = ct_len;
    } else {
      uint8_t prev[16]{};
      size_t start_off = 0;
      if (entry.mode == Mode::cbc_prefix) {
        if (ct_len < 32u) return false;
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
    }

    if (pt_len == 0) return false;

    const uint8_t pad = pt[pt_len - 1];
    if (pad >= 1u && pad <= 16u && pt_len >= pad) {
      bool pkcs7_ok = true;
      for (size_t i = 0; i < pad; ++i) {
        if (pt[pt_len - 1 - i] != pad) {
          pkcs7_ok = false;
          break;
        }
      }
      if (pkcs7_ok) pt_len -= pad;
    }
    while (pt_len > 0 && pt[pt_len - 1] == 0x00u) --pt_len;
    if (pt_len == 0) return false;

    uint16_t n = 0;
    for (size_t i = 0; i < pt_len; ++i) {
      const uint8_t ch = pt[i];
      if (ch >= 0x20u && ch <= 0x7Eu) {
        if (n + 1u < out_cap) out_text[n++] = static_cast<char>(ch);
      } else if (ch == '\r' || ch == '\n' || ch == '\t') {
        if (n == 0 || out_text[n - 1] != ' ') {
          if (n + 1u < out_cap) out_text[n++] = ' ';
        }
      } else {
        return false;
      }
    }
    while (n > 0 && out_text[n - 1] == ' ') --n;
    if (n == 0) return false;
    out_text[n] = '\0';
    if (out_len) *out_len = n;
    return true;
  }

  KeyEntry entries_[kMaxKeys]{};
  size_t count_ = 0;
};

}  // namespace orcsdr::pocsag_keys

#include "pager_app_layer.hpp"
#include "pocsag_keys.hpp"
#include "generated_crypto_vectors.inc"

#include <cstdio>
#include <cstring>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                           \
  do {                                                                                        \
    if (!(cond)) {                                                                            \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                    \
      ++g_failures;                                                                           \
    }                                                                                         \
  } while (false)

using namespace orcsdr::pocsag_keys;
using namespace orcsdr::pager_app;

void test_nist_fips197_kats() {
  uint8_t out[16]{}, dec[16]{};

  aes_encrypt_block(kKat128Key, 16, kKatPt, out);
  CHECK(std::memcmp(out, kKat128Ct, 16) == 0);
  aes_decrypt_block(kKat128Key, 16, out, dec);
  CHECK(std::memcmp(dec, kKatPt, 16) == 0);

  aes_encrypt_block(kKat192Key, 24, kKatPt, out);
  CHECK(std::memcmp(out, kKat192Ct, 16) == 0);
  aes_decrypt_block(kKat192Key, 24, out, dec);
  CHECK(std::memcmp(dec, kKatPt, 16) == 0);

  aes_encrypt_block(kKat256Key, 32, kKatPt, out);
  CHECK(std::memcmp(out, kKat256Ct, 16) == 0);
  aes_decrypt_block(kKat256Key, 32, out, dec);
  CHECK(std::memcmp(dec, kKatPt, 16) == 0);
}

void test_independent_modes_and_padding() {
  const char* cfg =
      "1001,aes128,ecb,2b7e151628aed2a6abf7158809cf4f3c,pkcs7\n"
      "1002,aes192,cbc,8e73b0f7da0e6452c810f32b809079e562f8ead2522c6b7b,000102030405060708090a0b0c0d0e0f,pkcs7\n"
      "1003,aes256,cbc_prefix,603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4,-,pkcs7\n"
      "1004,aes128,ecb,2b7e151628aed2a6abf7158809cf4f3c,none\n"
      "1005,aes128,ecb,2b7e151628aed2a6abf7158809cf4f3c,null\n"
      "*,aes128,ecb,2b7e151628aed2a6abf7158809cf4f3c,pkcs7\n";
  KeyRing ring;
  CHECK(ring.load_from_text(cfg, std::strlen(cfg)) == 6);

  uint8_t raw[512]{};
  char disp[512]{};

  // AES-128 ECB + PKCS7
  {
    const DecryptResult r = ring.decrypt_transport(
        1001, TransportEncoding::armor64_0x30_lsb,
        kArmorEcb128, std::strlen(kArmorEcb128),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::candidate_plaintext);
    CHECK(!r.authenticated);  // Legacy ECB is never authenticated!
    CHECK(!r.matched_wildcard);
    CHECK(r.printable_ascii && !r.is_binary);
    CHECK(std::strcmp(disp, kPlainEcb128) == 0);
  }

  // AES-192 CBC + explicit IV + PKCS7
  {
    const DecryptResult r = ring.decrypt_transport(
        1002, TransportEncoding::armor64_0x30_lsb,
        kArmorCbc192, std::strlen(kArmorCbc192),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::candidate_plaintext);
    CHECK(!r.authenticated);
    CHECK(r.cipher_used == Cipher::aes192);
    CHECK(r.mode_used == Mode::cbc);
    CHECK(std::strcmp(disp, kPlainCbc192) == 0);
  }

  // AES-256 CBC_PREFIX + PKCS7
  {
    const DecryptResult r = ring.decrypt_transport(
        1003, TransportEncoding::armor64_0x30_lsb,
        kArmorCbcPrefix256, std::strlen(kArmorCbcPrefix256),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::candidate_plaintext);
    CHECK(!r.authenticated);
    CHECK(r.cipher_used == Cipher::aes256);
    CHECK(r.mode_used == Mode::cbc_prefix);
    CHECK(std::strcmp(disp, kPlainCbcPrefix256) == 0);
  }

  // Binary plaintext with PaddingMode::none (BOTH armor64_0x30_lsb and hex)
  {
    const DecryptResult r = ring.decrypt_transport(
        1004, TransportEncoding::armor64_0x30_lsb,
        kArmorBinNoPad, std::strlen(kArmorBinNoPad),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::candidate_plaintext);
    CHECK(!r.authenticated);
    CHECK(r.is_binary && !r.printable_ascii);
    CHECK(r.raw_len == sizeof(kBinPt));
    CHECK(std::memcmp(raw, kBinPt, sizeof(kBinPt)) == 0);

    const DecryptResult rh = ring.decrypt_transport(
        1004, TransportEncoding::hex,
        kHexBinNoPad, std::strlen(kHexBinNoPad),
        raw, sizeof(raw), nullptr, 0);
    CHECK(rh.status == DecryptStatus::candidate_plaintext);
    CHECK(rh.raw_len == sizeof(kBinPt));
    CHECK(std::memcmp(raw, kBinPt, sizeof(kBinPt)) == 0);
  }

  // Null padding
  {
    const DecryptResult r = ring.decrypt_transport(
        1005, TransportEncoding::armor64_0x30_lsb,
        kArmorNullPad, std::strlen(kArmorNullPad),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::candidate_plaintext);
    CHECK(std::strcmp(disp, kPlainNullPad) == 0);
  }

  // Strict PKCS#7 must REJECT trailing 0x00 bytes rather than stripping them!
  {
    const DecryptResult r = ring.decrypt_transport(
        1001, TransportEncoding::armor64_0x30_lsb,
        kArmorBadPkcs7Null, std::strlen(kArmorBadPkcs7Null),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::invalid_padding);
  }

  // Wildcard key precedence & flag
  {
    const DecryptResult r = ring.decrypt_transport(
        777777, TransportEncoding::armor64_0x30_lsb,
        kArmorEcb128, std::strlen(kArmorEcb128),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::candidate_plaintext);
    CHECK(r.matched_wildcard);
    CHECK(std::strcmp(disp, kPlainEcb128) == 0);
  }
}

void test_negative_and_boundary_cases() {
  const char* cfg =
      "2001,aes128,ecb,11111111111111111111111111111111,pkcs7\n"
      "2002,aes128,ecb,000102030405060708090a0b0c0d0e0f,pkcs7\n";
  KeyRing ring;
  CHECK(ring.load_from_text(cfg, std::strlen(cfg)) == 2);

  uint8_t raw[512]{};
  char disp[512]{};

  // Wrong key (2001 has 1111..11, kArmorEcb128 encrypted with 2b7e..3c) -> invalid_padding
  {
    const DecryptResult r = ring.decrypt_transport(
        2001, TransportEncoding::armor64_0x30_lsb,
        kArmorEcb128, std::strlen(kArmorEcb128),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::invalid_padding);
  }

  // 1-in-256 wrong-key PKCS#7 coincidence (0001..0f on kArmorEcb128 yields trailing 0x01):
  // unauthenticated ECB+PKCS7 returns candidate_plaintext (binary), NEVER authenticated_plaintext.
  {
    const DecryptResult r = ring.decrypt_transport(
        2002, TransportEncoding::armor64_0x30_lsb,
        kArmorEcb128, std::strlen(kArmorEcb128),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::candidate_plaintext);
    CHECK(!r.authenticated);
    CHECK(r.is_binary);
    CHECK(!r.printable_ascii);
  }

  // No applicable key when no wildcard is configured
  {
    const DecryptResult r = ring.decrypt_transport(
        9999, TransportEncoding::armor64_0x30_lsb,
        kArmorEcb128, std::strlen(kArmorEcb128),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::no_applicable_key);
  }

  // Corrupted ciphertext in the final PKCS#7 block -> invalid_padding
  {
    char corrupted[128]{};
    std::snprintf(corrupted, sizeof(corrupted), "%s", kArmorEcb128);
    const size_t clen = std::strlen(corrupted);
    corrupted[clen - 2] = (corrupted[clen - 2] == '0') ? '1' : '0';
    KeyRing good_ring;
    CHECK(good_ring.load_from_text("2001,aes128,ecb,2b7e151628aed2a6abf7158809cf4f3c,pkcs7\n", 54) == 1);
    const DecryptResult r = good_ring.decrypt_transport(
        2001, TransportEncoding::armor64_0x30_lsb,
        corrupted, clen,
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::invalid_padding);
  }

  // Truncated ciphertext (< 16 bytes after unpack) -> invalid_ciphertext_length
  {
    const DecryptResult r = ring.decrypt_transport(
        2001, TransportEncoding::armor64_0x30_lsb,
        "0000000000000000", 16,  // 12 bytes
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::invalid_ciphertext_length);
  }

  // Output buffer overflow (raw_cap < unpadded_len) -> output_buffer_overflow (no silent truncation)
  {
    KeyRing good_ring;
    CHECK(good_ring.load_from_text("2001,aes128,ecb,2b7e151628aed2a6abf7158809cf4f3c,pkcs7\n", 54) == 1);
    uint8_t tiny[8]{};
    const DecryptResult r = good_ring.decrypt_transport(
        2001, TransportEncoding::armor64_0x30_lsb,
        kArmorEcb128, std::strlen(kArmorEcb128),
        tiny, sizeof(tiny), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::output_buffer_overflow);

    // Display buffer overflow
    char tiny_disp[8]{};
    const DecryptResult rd = good_ring.decrypt_transport(
        2001, TransportEncoding::armor64_0x30_lsb,
        kArmorEcb128, std::strlen(kArmorEcb128),
        raw, sizeof(raw), tiny_disp, sizeof(tiny_disp));
    CHECK(rd.status == DecryptStatus::output_buffer_overflow);
  }

  // Transport mismatch -> invalid_transport
  {
    const DecryptResult r = ring.decrypt_transport(
        2001, TransportEncoding::text_ascii7,
        kArmorEcb128, std::strlen(kArmorEcb128),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::invalid_transport);
  }
}

void test_published_standards_vectors() {
  // 1. German Federal TR-BOS "Geraete fuer die digitale Funkalarmierung"
  //    (Stand: Januar 2026), Anhang E (pp. 50-51):
  //    Derived AES-256 key decrypting the three published CTR keystream blocks
  //    back to the exact published 128-bit counter blocks.
  {
    KeyRing ring;
    const char* cfg =
        "123450,aes256,ecb,"
        "eedeaba836d9eb1584d6e4e11765c20f3b7777579cbbf0c8df6c9202894b5633,none\n";
    CHECK(ring.load_from_text(cfg, std::strlen(cfg)) == 1);

    const char* ks_hex[3] = {
        "307d22c8181de78b1182a75112f3aed8",
        "c790166c13618592e181fdcbf1a7d192",
        "9c85deb5db7caa84d44bdd0517dd1799",
    };
    const uint8_t exp_ctr[3][16] = {
        {0xd5, 0xfa, 0x1f, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
        {0xd5, 0xfa, 0x1f, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01},
        {0xd5, 0xfa, 0x1f, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02},
    };
    uint8_t raw[64]{};
    char disp[256]{};
    for (int i = 0; i < 3; ++i) {
      const DecryptResult r = ring.decrypt_transport(
          123450, TransportEncoding::hex, ks_hex[i], std::strlen(ks_hex[i]),
          raw, sizeof(raw), disp, sizeof(disp));
      CHECK(r.status == DecryptStatus::candidate_plaintext);
      CHECK(r.raw_len == 16);
      CHECK(std::memcmp(raw, exp_ctr[i], 16) == 0);
    }
  }

  // 2. NIST SP 800-38A (2001) F.1.1 (AES-128-ECB), F.1.5 (AES-256-ECB),
  //    and F.2.1 (AES-128-CBC with explicit IV).
  {
    KeyRing ring;
    const char* cfg =
        "3801,aes128,ecb,2b7e151628aed2a6abf7158809cf4f3c,none\n"
        "3802,aes256,ecb,603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4,none\n"
        "3803,aes128,cbc,2b7e151628aed2a6abf7158809cf4f3c,000102030405060708090a0b0c0d0e0f,none\n";
    CHECK(ring.load_from_text(cfg, std::strlen(cfg)) == 3);

    const uint8_t pt1[16] = {0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96,
                             0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a};
    const uint8_t pt2[16] = {0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03, 0xac, 0x9c,
                             0x9e, 0xb7, 0x6f, 0xac, 0x45, 0xaf, 0x8e, 0x51};
    uint8_t raw[64]{};
    char disp[256]{};

    const char* f11_ct = "3ad77bb40d7a3660a89ecaf32466ef97";
    DecryptResult r = ring.decrypt_transport(
        3801, TransportEncoding::hex, f11_ct, std::strlen(f11_ct),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::candidate_plaintext);
    CHECK(r.raw_len == 16 && std::memcmp(raw, pt1, 16) == 0);

    const char* f15_ct = "f3eed1bdb5d2a03c064b5a7e3db181f8";
    r = ring.decrypt_transport(
        3802, TransportEncoding::hex, f15_ct, std::strlen(f15_ct),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::candidate_plaintext);
    CHECK(r.raw_len == 16 && std::memcmp(raw, pt1, 16) == 0);

    const char* f21_ct = "7649abac8119b246cee98e9b12e9197d5086cb9b507219ee95db113a917678b2";
    r = ring.decrypt_transport(
        3803, TransportEncoding::hex, f21_ct, std::strlen(f21_ct),
        raw, sizeof(raw), disp, sizeof(disp));
    CHECK(r.status == DecryptStatus::candidate_plaintext);
    CHECK(r.raw_len == 32 && std::memcmp(raw, pt1, 16) == 0 && std::memcmp(raw + 16, pt2, 16) == 0);
  }
}

}  // namespace

int main() {
  test_nist_fips197_kats();
  test_independent_modes_and_padding();
  test_negative_and_boundary_cases();
  test_published_standards_vectors();
  if (g_failures != 0) {
    std::fprintf(stderr, "POCSAG_CRYPTO_TESTS FAILED (%d failures)\n", g_failures);
    return 1;
  }
  std::printf("POCSAG_CRYPTO_TESTS PASS\n");
  return 0;
}

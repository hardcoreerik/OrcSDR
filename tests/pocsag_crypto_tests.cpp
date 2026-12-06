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

}  // namespace

int main() {
  test_nist_fips197_kats();
  test_independent_modes_and_padding();
  test_negative_and_boundary_cases();
  if (g_failures != 0) {
    std::fprintf(stderr, "POCSAG_CRYPTO_TESTS FAILED (%d failures)\n", g_failures);
    return 1;
  }
  std::printf("POCSAG_CRYPTO_TESTS PASS\n");
  return 0;
}

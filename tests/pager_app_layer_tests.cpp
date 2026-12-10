#include "pager_app_layer.hpp"
#include "pager_forecast.hpp"
#include "pager_save_policy.hpp"
#include "pocsag_keys.hpp"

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

using namespace orcsdr::pager_app;

void test_readable_flex_alpha() {
  const char* msg = "CODE BLUE ROOM 412 STAT";
  const AppResult r = classify_and_decode(VectorType::flex_alpha, msg, std::strlen(msg), false, false);
  CHECK(r.transport == TransportEncoding::text_ascii7);
  CHECK(r.protocol == AppProtocol::plain_text);
  CHECK(r.format == PayloadFormat::readable_text);
  CHECK(r.security == SecurityClass::plain_text);
  CHECK(r.error == DecodeError::ok);
}

void test_all_64_alphabet_values_and_bounds() {
  CHECK(std::strlen(kArmor0x30Alphabet) == 64);
  for (int i = 0; i < 64; ++i) {
    CHECK(static_cast<unsigned char>(kArmor0x30Alphabet[i]) == static_cast<unsigned char>(0x30 + i));
    CHECK(is_armor0x30_char(kArmor0x30Alphabet[i]));
  }
  CHECK(!is_armor0x30_char(0x2F));  // '/'
  CHECK(!is_armor0x30_char(0x70));  // 'p'

  // Construct 48 bytes (64 six-bit symbols) whose 6-bit LSB slices hit every value 0..63.
  uint8_t raw[48]{};
  char encoded[65]{};
  // Use kArmor0x30Alphabet directly as 64 chars -> unpacks to 48 bytes -> re-encodes identically!
  uint8_t unpacked[48]{};
  size_t out_len = 0;
  uint8_t pad = 99;
  CHECK(unpack_armor64_0x30_lsb(kArmor0x30Alphabet, 64, unpacked, sizeof(unpacked), &out_len, &pad) ==
        DecodeError::ok);
  CHECK(out_len == 48);
  CHECK(pad == 0);
  CHECK(encode_armor64_0x30_lsb(unpacked, out_len, encoded, sizeof(encoded)) == 64);
  CHECK(std::memcmp(encoded, kArmor0x30Alphabet, 64) == 0);

  // Out-of-alphabet characters rejected
  char bad[17] = "0123456789ABCDEF";
  bad[4] = 'p';
  CHECK(unpack_armor64_0x30_lsb(bad, 16, raw, sizeof(raw), &out_len, &pad) == DecodeError::invalid_char);
  bad[4] = '/';
  CHECK(unpack_armor64_0x30_lsb(bad, 16, raw, sizeof(raw), &out_len, &pad) == DecodeError::invalid_char);
}

void test_lsb_vs_msb_discrimination() {
  uint8_t src[64]{};
  for (size_t i = 0; i < sizeof(src); ++i) src[i] = static_cast<uint8_t>((i * 53u + 11u) & 0xFFu);

  char arm_lsb[128]{};
  const size_t n = encode_armor64_0x30_lsb(src, sizeof(src), arm_lsb, sizeof(arm_lsb));
  CHECK(n == 86);  // 86 * 6 = 516 bits = 64 bytes + 4 zero pad bits

  uint8_t dec_lsb[64]{};
  uint8_t dec_msb[64]{};
  size_t len_lsb = 0, len_msb = 0;
  uint8_t pad_lsb = 99, pad_msb = 99;
  CHECK(unpack_armor64_0x30_lsb(arm_lsb, n, dec_lsb, sizeof(dec_lsb), &len_lsb, &pad_lsb) ==
        DecodeError::ok);
  CHECK(len_lsb == 64 && pad_lsb == 4);
  CHECK(std::memcmp(dec_lsb, src, 64) == 0);

  // Short / uppercase / numeric / structured IDs must NOT be misclassified as ARMOR64-LSB.
  const char* fp_cases[] = {
      "SYSTEMMONITORINGSTATUSOK",
      "ID1234567890ABCD",
      "SN:0012948_MODEL=A1B2",
      "1Z999AA10123456784",
      "PatientRoom412Confirmed",
      "https://example.org/p/12345",
      "CODE=1234;LOC=B12;ID=99A",
      "2026:12:06_ID=A9B8C7",
      "{\"id\":42,\"ok\":true}",
      "12345678901234567890",
      "Synthetic Random Printable Text 12345",
  };
  for (const char* s : fp_cases) {
    const AppResult fp = classify_and_decode(VectorType::flex_alpha, s, std::strlen(s), false, false, false);
    CHECK(fp.security == SecurityClass::plain_text);
    CHECK(fp.transport == TransportEncoding::text_ascii7);
  }

  // Valid ARMOR64-LSB containing printable text -> encoded_text / encoded_app_data
  {
    const char* txt = "VALID ARMOR TEXT PAYLOAD 1234567";
    char arm_txt[64]{};
    const size_t alen = encode_armor64_0x30_lsb(
        reinterpret_cast<const uint8_t*>(txt), std::strlen(txt), arm_txt, sizeof(arm_txt));
    const AppResult rt = classify_and_decode(VectorType::flex_alpha, arm_txt, alen, false, false, false);
    CHECK(rt.transport == TransportEncoding::armor64_0x30_lsb);
    CHECK(rt.format == PayloadFormat::encoded_text);
    CHECK(rt.security == SecurityClass::encoded_app_data);
  }

  // App-layer classifier must classify 16B-aligned binary as opaque_app_data, NEVER encrypted_documented.
  uint8_t app_out[64]{};
  const AppResult ar = classify_and_decode(VectorType::flex_alpha, arm_lsb, n, false, false, false,
                                           app_out, sizeof(app_out));
  CHECK(ar.transport == TransportEncoding::armor64_0x30_lsb);
  CHECK(ar.protocol == AppProtocol::unknown_opaque);
  CHECK(ar.format == PayloadFormat::binary_block16);
  CHECK(ar.security == SecurityClass::opaque_app_data);
  CHECK(ar.padding_valid);
  CHECK(ar.aligned16);
  CHECK(ar.decoded_bytes == 64);
  CHECK(std::memcmp(app_out, src, 64) == 0);

  // Construct an MSB-packed string with non-zero LSB trailing pad bits:
  // Take 16 bytes with low bits set in the last byte so LSB trailing 4 bits != 0,
  // while MSB trailing 4 bits == 0.
  uint8_t msb_src[16]{};
  for (size_t i = 0; i < 15; ++i) msb_src[i] = static_cast<uint8_t>(0xA0u + i);
  msb_src[15] = 0xFFu;  // MSB last 6-bit symbol = 0b11_0000 -> low 4 bits are 0; LSB has upper bits 0b1111 != 0
  char arm_msb[32]{};
  CHECK(encode_armor64_0x30_msb(msb_src, 16, arm_msb, sizeof(arm_msb)) == 22);
  CHECK(unpack_armor64_0x30_msb(arm_msb, 22, dec_msb, sizeof(dec_msb), &len_msb, &pad_msb) ==
        DecodeError::ok);
  CHECK(len_msb == 16 && std::memcmp(dec_msb, msb_src, 16) == 0);
  // LSB unpacker must reject non-zero trailing pad bits on arm_msb:
  CHECK(unpack_armor64_0x30_lsb(arm_msb, 22, dec_lsb, sizeof(dec_lsb), &len_lsb, &pad_lsb) ==
        DecodeError::invalid_padding);
}

void test_padding_and_alignment() {
  uint8_t buf[64]{};
  size_t out_len = 0;
  uint8_t pad = 0;

  // len % 4 == 1 (e.g., 17 chars) -> invalid_padding
  CHECK(unpack_armor64_0x30_lsb("0123456789ABCDEF0", 17, buf, sizeof(buf), &out_len, &pad) ==
        DecodeError::invalid_padding);

  // Unaligned byte lengths: 15 B (20 chars, 0 pad), 17 B (23 chars, 2 pad), 24 B (32 chars, 0 pad), 33 B (44 chars, 0 pad)
  const size_t unaligned_sizes[] = {15, 17, 24, 33};
  for (size_t sz : unaligned_sizes) {
    uint8_t raw[40]{};
    for (size_t i = 0; i < sz; ++i) raw[i] = static_cast<uint8_t>((i * 29u + 7u) & 0xFFu);
    char arm[80]{};
    const size_t alen = encode_armor64_0x30_lsb(raw, sz, arm, sizeof(arm));
    const AppResult r = classify_and_decode(VectorType::flex_alpha, arm, alen, false, false,
                                            false, buf, sizeof(buf));
    CHECK(r.transport == TransportEncoding::armor64_0x30_lsb);
    CHECK(r.format == PayloadFormat::binary_unaligned);
    CHECK(!r.aligned16);
    CHECK(r.padding_valid);
    CHECK(r.decoded_bytes == sz);
    CHECK(r.security == SecurityClass::candidate_encoded_data);
    CHECK(std::memcmp(buf, raw, sz) == 0);
  }
}

void test_malformed_and_unknown() {
  // Incomplete or frag_gap refuses armor decoding
  uint8_t raw[32]{};
  for (size_t i = 0; i < 32; ++i) raw[i] = static_cast<uint8_t>(i * 19u + 5u);
  char arm[64]{};
  const size_t alen = encode_armor64_0x30_lsb(raw, 32, arm, sizeof(arm));

  const AppResult r_inc = classify_and_decode(VectorType::flex_alpha, arm, alen, true, false);
  CHECK(r_inc.format == PayloadFormat::malformed);
  CHECK(r_inc.error == DecodeError::incomplete_fragments);

  const AppResult r_gap = classify_and_decode(VectorType::flex_alpha, arm, alen, false, true);
  CHECK(r_gap.format == PayloadFormat::malformed);
  CHECK(r_gap.error == DecodeError::fragment_gap);

  const AppResult r_trunc = classify_and_decode(VectorType::flex_alpha, arm, alen, false, false, true);
  CHECK(r_trunc.format == PayloadFormat::malformed);
  CHECK(r_trunc.error == DecodeError::truncated_payload);

  // Unknown non-printable payload -> opaque_app_data + malformed
  const char non_print[4] = {0x01, 0x02, 0x7F, 0x1B};
  const AppResult r_unk = classify_and_decode(VectorType::flex_alpha, non_print, 4, false, false);
  CHECK(r_unk.security == SecurityClass::opaque_app_data);
  CHECK(r_unk.format == PayloadFormat::malformed);

  // POCSAG alpha path shares app layer cleanly
  const AppResult r_poc = classify_and_decode(VectorType::pocsag_alpha, arm, alen, false, false);
  CHECK(r_poc.transport == TransportEncoding::armor64_0x30_lsb);
  CHECK(r_poc.security == SecurityClass::opaque_app_data);
  CHECK(r_poc.decoded_bytes == 32);
}

void test_keyring_ecb_and_nist_kat() {
  // NIST FIPS-197 Appendix B AES-128 KAT
  const uint8_t key[16] = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                           0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
  const uint8_t pt[16] = {0x32, 0x43, 0xf6, 0xa8, 0x88, 0x5a, 0x30, 0x8d,
                          0x31, 0x31, 0x98, 0xa2, 0xe0, 0x37, 0x07, 0x34};
  const uint8_t expected_ct[16] = {0x39, 0x25, 0x84, 0x1d, 0x02, 0xdc, 0x09, 0xfb,
                                   0xdc, 0x11, 0x85, 0x97, 0x19, 0x6a, 0x0b, 0x32};
  uint8_t ct[16]{}, dec[16]{};
  orcsdr::pocsag_keys::aes_encrypt_block(key, 16, pt, ct);
  CHECK(std::memcmp(ct, expected_ct, 16) == 0);
  orcsdr::pocsag_keys::aes_decrypt_block(key, 16, ct, dec);
  CHECK(std::memcmp(dec, pt, 16) == 0);

  // Synthetic armor64_0x30_lsb + AES-128-ECB fixture
  const char* cfg = "424242,aes128,ecb,2b7e151628aed2a6abf7158809cf4f3c\n";
  orcsdr::pocsag_keys::KeyRing ring;
  CHECK(ring.load_from_text(cfg, std::strlen(cfg)) == 1);

  const char* msg_plain = "SYNTHETIC ECB TEST PAYLOAD 01";  // 29 bytes + 3 PKCS7 pad = 32 bytes
  uint8_t padded[32]{};
  const size_t plen = std::strlen(msg_plain);
  std::memcpy(padded, msg_plain, plen);
  const uint8_t pval = static_cast<uint8_t>(32u - plen);
  for (size_t i = plen; i < 32; ++i) padded[i] = pval;
  uint8_t ecb_ct[32]{};
  orcsdr::pocsag_keys::aes_encrypt_block(key, 16, padded, ecb_ct);
  orcsdr::pocsag_keys::aes_encrypt_block(key, 16, padded + 16, ecb_ct + 16);

  char arm[64]{};
  const size_t arm_len = encode_armor64_0x30_lsb(ecb_ct, 32, arm, sizeof(arm));
  CHECK(arm_len == 43);

  char out_txt[128]{};
  uint16_t out_len = 0;
  CHECK(ring.try_decrypt_transport(424242u, TransportEncoding::armor64_0x30_lsb,
                                   arm, static_cast<uint16_t>(arm_len),
                                   out_txt, sizeof(out_txt), &out_len));
  CHECK(std::strcmp(out_txt, msg_plain) == 0);
  uint8_t raw_out[64]{};
  const orcsdr::pocsag_keys::DecryptResult dr = ring.decrypt_transport(
      424242u, TransportEncoding::armor64_0x30_lsb,
      arm, arm_len, raw_out, sizeof(raw_out), out_txt, sizeof(out_txt));
  CHECK(dr.status == orcsdr::pocsag_keys::DecryptStatus::candidate_plaintext);
  CHECK(!dr.authenticated);

  // Wrong capcode fails cleanly
  CHECK(!ring.try_decrypt_transport(999999u, TransportEncoding::armor64_0x30_lsb,
                                    arm, static_cast<uint16_t>(arm_len),
                                    out_txt, sizeof(out_txt), &out_len));
  // Wrong transport fails cleanly
  CHECK(!ring.try_decrypt_transport(424242u, TransportEncoding::text_ascii7,
                                    arm, static_cast<uint16_t>(arm_len),
                                    out_txt, sizeof(out_txt), &out_len));
}

void test_unpack_hex_bits_and_flex_binary() {
  uint8_t out[64]{};
  size_t ob = 0;
  size_t obits = 0;

  // Canonical high-nibble-first byte unpacking
  CHECK(unpack_hex_bits("DEADBEEF1234", 12, 48, out, sizeof(out), &ob, &obits) == DecodeError::ok);
  CHECK(ob == 6 && obits == 48);
  const uint8_t exp_even[6] = {0xDE, 0xAD, 0xBE, 0xEF, 0x12, 0x34};
  CHECK(std::memcmp(out, exp_even, 6) == 0);

  // Odd-nibble payload (e.g. B=4, 5 nibbles = 20 bits) -> valid, trailing low nibble preserved
  CHECK(unpack_hex_bits("1A2B5", 5, 20, out, sizeof(out), &ob, &obits) == DecodeError::ok);
  CHECK(ob == 3 && obits == 20);
  CHECK(out[0] == 0x1A && out[1] == 0x2B && out[2] == 0x05);

  // Non-nibble-aligned bit_len (e.g. B=1, 17 bits -> 5 hex chars)
  CHECK(unpack_hex_bits("ABCD1", 5, 17, out, sizeof(out), &ob, &obits) == DecodeError::ok);
  CHECK(ob == 3 && obits == 17);
  CHECK(out[0] == 0xAB && out[1] == 0xCD && out[2] == 0x01);

  // Mismatched bit_len for hex length -> malformed_payload
  CHECK(unpack_hex_bits("ABCD", 4, 8, out, sizeof(out), &ob, &obits) == DecodeError::malformed_payload);
  CHECK(unpack_hex_bits("ABCD", 4, 20, out, sizeof(out), &ob, &obits) == DecodeError::malformed_payload);

  // Invalid '?' char -> invalid_char; overflow -> length_overflow
  CHECK(unpack_hex_bits("AB?D", 4, 16, out, sizeof(out), &ob, &obits) == DecodeError::invalid_char);
  CHECK(unpack_hex_bits("DEADBEEF", 8, 32, out, 3, &ob, &obits) == DecodeError::length_overflow);

  // classify_and_decode(VectorType::flex_binary) with odd-nibble 84-bit payload
  const char* odd84 = "123456789ABCDEF12345F";
  const AppResult r_odd = classify_and_decode(
      VectorType::flex_binary, odd84, std::strlen(odd84), false, false, false, out, sizeof(out), 84);
  CHECK(r_odd.error == DecodeError::ok);
  CHECK(r_odd.transport == TransportEncoding::hex);
  CHECK(r_odd.format == PayloadFormat::binary_unaligned);
  CHECK(r_odd.decoded_bytes == 11 && r_odd.payload_bits == 84);
  CHECK(!r_odd.aligned16);
  CHECK(out[0] == 0x12 && out[9] == 0x45 && out[10] == 0x0F);

  // 16-byte aligned FLEX binary
  const char* hex16 = "00112233445566778899AABBCCDDEEFF";
  const AppResult r_16 = classify_and_decode(
      VectorType::flex_binary, hex16, std::strlen(hex16), false, false, false, out, sizeof(out), 128);
  CHECK(r_16.error == DecodeError::ok);
  CHECK(r_16.format == PayloadFormat::binary_block16);
  CHECK(r_16.aligned16 && r_16.decoded_bytes == 16 && r_16.payload_bits == 128);
}

void test_explicit_profiles() {
  using E = CharacterEncoding;
  char text[64]{};
  size_t len = 0;
  auto check = [&](E enc, const uint8_t* bytes, size_t n, const char* expected, size_t expected_len) {
    CHECK(decode_text_profile(enc, bytes, n, text, sizeof(text), &len) == DecodeError::ok);
    CHECK(len == expected_len && std::memcmp(text, expected, expected_len) == 0);
  };
  const uint8_t latin[] = {0x41, 0xE9, 0};
  check(E::latin1, latin, sizeof(latin), "A\xC3\xA9\0", 4);
  const uint8_t cp1252[] = {0x80, 0x93, 0x94};
  check(E::windows1252, cp1252, sizeof(cp1252), "\xE2\x82\xAC\xE2\x80\x9C\xE2\x80\x9D", 9);
  const uint8_t le[] = {0x42,0,0x3D,0xD8,0x00,0xDE};
  const uint8_t be[] = {0,0x42,0xD8,0x3D,0xDE,0};
  check(E::utf16le, le, sizeof(le), "B\xF0\x9F\x98\x80", 5);
  check(E::utf16be, be, sizeof(be), "B\xF0\x9F\x98\x80", 5);
  const uint8_t ucs[] = {0x30,0x42};
  check(E::ucs2be, ucs, sizeof(ucs), "\xE3\x81\x82", 3);
  const uint8_t jis1[] = {0x5C,0x7E,0xA1};
  check(E::jis_x0201, jis1, sizeof(jis1), "\xC2\xA5\xE2\x80\xBE\xEF\xBD\xA1", 8);
  const uint8_t sjis[] = {0x82,0xA0,0x93,0xFA,0x96,0x7B,0x5C};
  check(E::shift_jis_ascii, sjis, sizeof(sjis), "\xE3\x81\x82\xE6\x97\xA5\xE6\x9C\xAC\\", 10);
  const uint8_t jis2[] = {0x24,0x22,0x46,0x7C,0x4B,0x5C};
  check(E::jis_x0208, jis2, sizeof(jis2), "\xE3\x81\x82\xE6\x97\xA5\xE6\x9C\xAC", 9);

  const uint8_t bad_sjis[] = {0x41,0x82,0x7F};
  const uint8_t bad_jis[] = {0x7E,0x7E};
  const uint8_t bad_cp[] = {0x81};
  std::memset(text, 0x5A, sizeof(text));
  CHECK(decode_text_profile(E::shift_jis_ascii, bad_sjis, sizeof(bad_sjis), text, sizeof(text), &len) == DecodeError::invalid_char);
  CHECK(len == 0 && text[0] == 'Z');
  CHECK(decode_text_profile(E::jis_x0208, bad_jis, sizeof(bad_jis), text, sizeof(text), &len) == DecodeError::invalid_char);
  CHECK(decode_text_profile(E::windows1252, bad_cp, sizeof(bad_cp), text, sizeof(text), &len) == DecodeError::invalid_char);
  CHECK(decode_text_profile(E::ucs2le, le, sizeof(le), text, sizeof(text), &len) == DecodeError::invalid_char);
  CHECK(decode_text_profile(E::utf16be, be, 5, text, sizeof(text), &len) == DecodeError::invalid_char);
  CHECK(decode_text_profile(E::utf16be, be, sizeof(be), text, 4, &len) == DecodeError::length_overflow);
  CHECK(decode_text_profile(E::ascii7, latin, sizeof(latin), text, sizeof(text), &len) == DecodeError::invalid_char);
  CHECK(text[0] == 'Z');

  uint8_t raw[16]{};
  const char* encoded[] = {"Zg==","Zm8=","Zm9v","Zm9vYg==","Zm9vYmE=","Zm9vYmFy"};
  for (size_t i = 0; i < 6; ++i) {
    CHECK(unpack_base64_std(encoded[i], std::strlen(encoded[i]), raw, sizeof(raw), &len) == DecodeError::ok);
    CHECK(len == i + 1 && std::memcmp(raw, "foobar", len) == 0);
  }
  CHECK(unpack_base64_std("AKv/", 4, raw, sizeof(raw), &len) == DecodeError::ok);
  CHECK(len == 3 && raw[0] == 0 && raw[1] == 0xAB && raw[2] == 0xFF);
  raw[0] = 0x5A;
  CHECK(unpack_base64_std("Zh==", 4, raw, sizeof(raw), &len) == DecodeError::invalid_padding);
  CHECK(unpack_base64_std("Zm9=", 4, raw, sizeof(raw), &len) == DecodeError::invalid_padding);
  CHECK(unpack_base64_std("Zg=", 3, raw, sizeof(raw), &len) == DecodeError::invalid_padding);
  CHECK(unpack_base64_std("Z=g=", 4, raw, sizeof(raw), &len) == DecodeError::invalid_char);
  CHECK(unpack_base64_std("====", 4, raw, sizeof(raw), &len) == DecodeError::invalid_char);
  CHECK(unpack_base64_std("Zm9v", 4, raw, 2, &len) == DecodeError::length_overflow);
  CHECK(len == 0 && raw[0] == 0x5A);
}

void test_inspect_profiles_and_lcd_formatter() {
  InspectProfile p = InspectProfile::auto_detect;
  CHECK(parse_inspect_profile("shift-jis", &p) && p == InspectProfile::shift_jis_ascii);
  CHECK(parse_inspect_profile("SJIS", &p) && p == InspectProfile::shift_jis_ascii);
  CHECK(parse_inspect_profile("utf16be", &p) && p == InspectProfile::utf16be);
  CHECK(parse_inspect_profile("b64", &p) && p == InspectProfile::base64_std);
  CHECK(!parse_inspect_profile("NO_SUCH_PROFILE", &p));

  uint8_t scratch[256]{};
  char out[512]{};

  // Shift-JIS over FLEX binary hex
  const char* sjis_hex = "82A093FA967B5C";
  auto r1 = apply_inspect_profile(InspectProfile::shift_jis_ascii, VectorType::flex_binary,
                                  TransportEncoding::hex, sjis_hex, std::strlen(sjis_hex),
                                  56u, out, sizeof(out), scratch, sizeof(scratch));
  CHECK(r1.error == DecodeError::ok && r1.decoded_bytes == 7 && r1.text_len == 10);
  CHECK(std::memcmp(out, "\xE3\x81\x82\xE6\x97\xA5\xE6\x9C\xAC\\", 10) == 0);

  // Non-byte-aligned FLEX binary rejected for charset profiles
  auto r_unaligned = apply_inspect_profile(InspectProfile::latin1, VectorType::flex_binary,
                                           TransportEncoding::hex, "0A", 2,
                                           5u, out, sizeof(out), scratch, sizeof(scratch));
  CHECK(r_unaligned.error == DecodeError::invalid_padding && r_unaligned.non_byte_aligned);

  // Base64 explicit profile on alphanumeric text
  const char* b64 = "Zm9vYmFy";
  auto r_b64 = apply_inspect_profile(InspectProfile::base64_std, VectorType::flex_alpha,
                                     TransportEncoding::text_ascii7, b64, std::strlen(b64),
                                     0u, out, sizeof(out), scratch, sizeof(scratch));
  CHECK(r_b64.error == DecodeError::ok && r_b64.binary_output && r_b64.decoded_bytes == 6);
  CHECK(std::strcmp(out, "66 6F 6F 62 61 72") == 0);

  // Embedded NUL + Japanese UTF-8 honest LCD formatting
  const char utf8_mix[] = {'A', '\0', '\xE3', '\x81', '\x82', 'B'};
  bool unrenderable = false;
  const size_t lcd_n = format_lcd_utf8(utf8_mix, sizeof(utf8_mix), out, sizeof(out), &unrenderable);
  CHECK(unrenderable && lcd_n == std::strlen(out));
  CHECK(std::strcmp(out, "A<00>U+3042B") == 0);
}

void test_base64_auto_classification() {
  uint8_t buf[512]{};

  // High-entropy 68-char RFC 4648 Base64 (51 raw bytes) -> OPAQUE B64
  const char* b64_opaque = "0H9qu9jzfs0/dG7DVOtfa4oFMcsTtP3E6FCT9HFhfLIi/8vR9xQ2mK1pZ7wN4cT8bY+A";
  const auto r_op = classify_and_decode(VectorType::flex_alpha, b64_opaque, std::strlen(b64_opaque),
                                        false, false, false, buf, sizeof(buf));
  CHECK(r_op.transport == TransportEncoding::base64_std);
  CHECK(r_op.security == SecurityClass::opaque_app_data);
  CHECK(r_op.decoded_bytes == 51u && !r_op.aligned16);
  CHECK(std::strcmp(security_class_badge(r_op.security, r_op.transport), "OPAQUE B64") == 0);

  // 24-char Base64 (18 bytes) with '+' and '/' -> OPAQUE B64
  const char* b64_24 = "qJluSvZ6Rw0Pa2s7qQMC94+t";
  const auto r_24 = classify_and_decode(VectorType::flex_alpha, b64_24, std::strlen(b64_24),
                                        false, false, false, buf, sizeof(buf));
  CHECK(r_24.transport == TransportEncoding::base64_std);
  CHECK(r_24.security == SecurityClass::opaque_app_data);
  CHECK(r_24.decoded_bytes == 18u);

  // 24-char Base64 encoding printable ASCII ("HELLO BASE64 PAYLOAD!!") -> APP DATA
  const char* b64_txt = "SEVMTE8gQkFTRTY0IFBBWUxPQUQhIQ==";
  const auto r_txt = classify_and_decode(VectorType::flex_alpha, b64_txt, std::strlen(b64_txt),
                                         false, false, false, buf, sizeof(buf));
  CHECK(r_txt.transport == TransportEncoding::base64_std);
  CHECK(r_txt.security == SecurityClass::encoded_app_data);
  CHECK(r_txt.format == PayloadFormat::encoded_text);

  // False-positive guard: camelCase / alphanumeric identifiers without mixed U+L+D/symbols stay plain_text
  for (const char* plain : {
           "From: epicevs@providence.org Subject: Logistics Break Time Over",
           "TEST PAGE #231159",
           "ALARMSVR_NOTIFICATION_ID_01",
           "PatientMonitorAlertSystem",
           "AaBbCcDdEeFfGgHhIiJjKkLl",
       }) {
    const auto rp = classify_and_decode(VectorType::flex_alpha, plain, std::strlen(plain),
                                        false, false, false, buf, sizeof(buf));
    CHECK(rp.transport == TransportEncoding::text_ascii7);
    CHECK(rp.security == SecurityClass::plain_text);
  }
}

}  // namespace

void test_weather_forecast() {
  Forecast f;
  const auto parse = [&](const char* s) { return parse_forecast(s, std::strlen(s), &f); };

  // Framing with a two-character current temperature.
  CHECK(parse("~ab=\"PAbadabaebfb!\"#$?SAMPLE TOWN . [07]"));
  CHECK(f.has_now && f.now == 3 * 'P' - 196 + 1);
  CHECK(f.first_weekday == 1);
  CHECK(f.high[0] == 2 * 'b' - 129 && f.low[0] == 2 * 'a' - 132);
  CHECK(f.high[4] == 2 * 'f' - 129 && f.low[4] == 2 * 'b' - 132);
  CHECK(f.condition[4] == '?');
  CHECK(std::strcmp(f.location, "SAMPLE TOWN") == 0);

  // Framing with the weekday one place later: no current temperature.
  CHECK(parse("~abcd'abadabaebfb!!!!!SAMPLE TOWN [99]  "));
  CHECK(!f.has_now && f.first_weekday == 6);

  // Longer form: 8 characters of extra header, then the same record.
  CHECK(parse("~abcdefg~ab=!KAbadabaebfb!!!!!SAMPLE TOWN [00]"));
  CHECK(f.has_now && f.first_weekday == 0);

  // Longer form with no town name: the city code comes from the extra header, trailing data is ignored.
  CHECK(parse("~abcdXYZ~ab=!KAbadabaebfb!!!!!][[_]$$#'$ . [38]"));
  CHECK(std::strcmp(f.location, "XYZ") == 0 && f.has_now);
  CHECK(!parse("~abcd123~ab=!KAbadabaebfb!!!!!][[_]$$#'$ . [38]"));

  // A fine digit outside @..B leaves the current temperature unknown.
  CHECK(parse("~ab=\"KDbadabaebfb!!!!!SAMPLE TOWN [01]"));
  CHECK(!f.has_now);

  char out[512];
  CHECK(parse("~ab=%PAbadabaebfb!\"#$?SAMPLE TOWN [07]"));
  CHECK(format_forecast(f, out, sizeof(out)) == std::strlen(out));
  CHECK(std::strstr(out, "SAMPLE TOWN\nNOW 45 F\nFRI  HI 67  LO 62  CLEAR") != nullptr);
  CHECK(std::strstr(out, "TUE  HI 75  LO 64  CODE ?") != nullptr);
  char tiny[8];
  CHECK(format_forecast(f, tiny, sizeof(tiny)) == 7 && std::strlen(tiny) == 7);

  // Rejections leave the output alone.
  CHECK(parse("~ab=\"PAbadabaebfb!!!!!SAMPLE TOWN [07]"));
  CHECK(!parse("ab=\"PAbadabaebfb!!!!!SAMPLE TOWN [07]"));    // no '~'
  CHECK(!parse("~ab=\"PAbadabaebfb!!!!!SAMPLE TOWN"));        // no sequence number
  CHECK(!parse("~ab=\"PAbaadbaebfb!!!!!SAMPLE TOWN [07]"));   // a low above its high
  CHECK(parse("~ab=!KAabdabaebfb!!!!!SAMPLE TOWN [07]"));     // one degree apart: high 65 F, low 64 F
  CHECK(f.high[0] == 65 && f.low[0] == 64);
  // A '~' in byte 8 is the first low temperature of the short form, not a wrapped-record marker.
  CHECK(parse("~ab=!KA~~dabaebfb!!!!!SAMPLE TOWN [07]"));
  CHECK(f.high[0] == 123 && f.low[0] == 120);
  CHECK(!parse("~abcdefbadabaebfb!!!!!SAMPLE TOWN [07]"));    // no weekday character
  CHECK(!parse("~ab=\"PAbadabaebfb!!!!!12345 [07]"));         // no location name
  CHECK(!parse("~ab=\"PAbada [07]"));                         // too short
  CHECK(!parse("~ab=\"PAbadabaebfb!!!!!?[a]#!!# [07]"));      // one stray letter is not a town name
  CHECK(!parse("~ab=\"PAbadabaebfb!!!!!SAMPLE\x01TOWN [07]"));
  CHECK(!parse("~ please call the office about the order [07]"));
  CHECK(std::strcmp(f.location, "SAMPLE TOWN") == 0);
}

static void test_channel_autosave_throttle() {
  orcsdr::pager_app::AutosaveThrottle t;
  const uint32_t step = orcsdr::pager_app::kChannelAutosaveIntervalMs;
  CHECK(!t.due(false, 10));
  CHECK(t.due(true, 10));             // first change is written at once
  CHECK(!t.due(true, 11));            // pages keep arriving: no rewrite
  CHECK(!t.due(true, 10 + step - 1));
  CHECK(t.due(true, 10 + step));
  CHECK(!t.due(false, 10 + 3 * step));
  CHECK(t.due(true, 5));              // millis() wrapped
}

int main() {
  test_channel_autosave_throttle();
  test_weather_forecast();
  test_inspect_profiles_and_lcd_formatter();
  test_explicit_profiles();
  test_readable_flex_alpha();
  test_all_64_alphabet_values_and_bounds();
  test_lsb_vs_msb_discrimination();
  test_padding_and_alignment();
  test_malformed_and_unknown();
  test_keyring_ecb_and_nist_kat();
  test_unpack_hex_bits_and_flex_binary();
  test_base64_auto_classification();
  if (g_failures != 0) {
    std::fprintf(stderr, "PAGER_APP_LAYER_TESTS FAILED (%d failures)\n", g_failures);
    return 1;
  }
  std::printf("PAGER_APP_LAYER_TESTS PASS\n");
  return 0;
}

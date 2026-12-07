#pragma once

#include <cstddef>
#include <cstdint>

// Hardware-independent application-layer classification and decoding stage
// for FLEX and POCSAG messages. Plain C++17 (no FreeRTOS, M5GFX, or ESP-IDF
// dependencies, no dynamic allocation).
//
// Keeps transport framing, application encoding, protocol identification,
// payload structure, and security classification strictly separate so an
// unidentified 6-bit armored payload is never mislabeled as AES-encrypted.
namespace orcsdr::pager_app {

enum class VectorType : uint8_t {
  unknown = 0,
  pocsag_alpha,
  pocsag_numeric,
  pocsag_tone,
  flex_secure,
  flex_short_instr,
  flex_tone,
  flex_numeric,
  flex_special_numeric,
  flex_alpha,
  flex_binary,
  flex_numbered_numeric,
};

enum class TransportEncoding : uint8_t {
  none = 0,
  text_ascii7,
  armor64_0x30_lsb,
  armor64_0x30_msb,
  base64_std,
  hex,
};

enum class AppProtocol : uint8_t {
  none = 0,
  plain_text,
  unknown_opaque,
};

enum class PayloadFormat : uint8_t {
  empty = 0,
  readable_text,
  encoded_text,
  binary_block16,
  binary_unaligned,
  malformed,
};

enum class SecurityClass : uint8_t {
  plain_text = 0,
  candidate_encoded_data,
  encoded_app_data,
  opaque_app_data,
  secure_vector,
  encrypted_documented,
  key_unavailable,
  decrypt_candidate,
  decrypt_app_valid,
  decrypt_authenticated,
  decrypt_failed,
};

enum class DecodeError : uint8_t {
  ok = 0,
  empty_input,
  invalid_char,
  invalid_padding,
  length_overflow,
  incomplete_fragments,
  fragment_gap,
  truncated_payload,
  malformed_payload,
};

struct AppResult {
  TransportEncoding transport = TransportEncoding::none;
  AppProtocol protocol = AppProtocol::none;
  PayloadFormat format = PayloadFormat::empty;
  SecurityClass security = SecurityClass::plain_text;
  DecodeError error = DecodeError::ok;
  uint16_t decoded_bytes = 0;
  uint16_t payload_bits = 0;
  uint8_t padding_bits = 0;
  bool padding_valid = false;
  bool aligned16 = false;
  uint8_t unique_symbols = 0;
};

// Contiguous 64-symbol alphabet observed on 931.8625 MHz FLEX ALN payloads:
// ASCII 0x30 ('0') through 0x6F ('o').
inline constexpr char kArmor0x30Alphabet[65] =
    "0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmno";

inline bool is_armor0x30_char(char c) {
  const unsigned char uc = static_cast<unsigned char>(c);
  return uc >= 0x30u && uc <= 0x6Fu;
}

// Encodes raw bytes into 0x30..0x6F using LSB-first 6-bit packing (matching
// the over-the-air FLEX application armor) or MSB-first (for discrimination tests).
// Returns characters written (excluding NUL), or 0 on invalid/overflow.
size_t encode_armor64_0x30_lsb(const uint8_t* in, size_t in_len, char* out, size_t out_cap);
size_t encode_armor64_0x30_msb(const uint8_t* in, size_t in_len, char* out, size_t out_cap);

// Unpacks 0x30..0x6F characters into bytes using LSB-first 6-bit packing.
// Rejects non-alphabet characters, orphan 2-bit remainders (len % 4 == 1),
// and non-zero trailing pad bits. Reports aligned16 via (*out_len % 16 == 0)
// without requiring 16-byte alignment.
DecodeError unpack_armor64_0x30_lsb(const char* in, size_t in_len,
                                    uint8_t* out, size_t out_cap,
                                    size_t* out_len, uint8_t* out_pad_bits);

// Explicit MSB-first unpacker kept separate for bit-order discrimination tests;
// never silently substituted when LSB-first fails.
DecodeError unpack_armor64_0x30_msb(const char* in, size_t in_len,
                                    uint8_t* out, size_t out_cap,
                                    size_t* out_len, uint8_t* out_pad_bits);

// Strict even-length hex decoder for FLEX/POCSAG encrypted payloads.
DecodeError unpack_hex(const char* in, size_t in_len,
                       uint8_t* out, size_t out_cap,
                       size_t* out_len);

// Bit-length-aware canonical hex decoder for FLEX vtype=6 binary payloads.
// Supports both even and odd nibble lengths and non-byte-aligned bit_len.
DecodeError unpack_hex_bits(const char* in, size_t in_len, size_t bit_len,
                            uint8_t* out, size_t out_cap,
                            size_t* out_bytes, size_t* out_bits);

// Explicit application profiles; never inferred from blocking length or
// unmarked text. Charset conversion writes length-delimited UTF-8 (no NUL
// terminator); input/output must not overlap. Errors leave output untouched.
enum class CharacterEncoding : uint8_t {
  ascii7, latin1, windows1252, utf16le, utf16be, ucs2le, ucs2be,
  jis_x0201, jis_x0208, shift_jis_ascii
};
DecodeError decode_text_profile(CharacterEncoding encoding,
                                const uint8_t* input, size_t input_len,
                                char* output, size_t output_cap, size_t* output_len);
// RFC 4648 standard alphabet and canonical padding, no whitespace.
// Explicit profile only: never auto-classify ordinary pages as Base64.
DecodeError unpack_base64_std(const char* input, size_t input_len,
                              uint8_t* output, size_t output_cap, size_t* output_len);

// Runs the registered application-layer decoders on a reconstructed message.
// If out_bytes != nullptr and out_cap > 0, writes decoded binary bytes there
// for armor64/hex payloads. Never mutates raw_text.
AppResult classify_and_decode(VectorType vec,
                                const char* raw_text, size_t raw_len,
                                bool incomplete, bool frag_gap,
                                bool truncated = false,
                                uint8_t* out_bytes = nullptr, size_t out_cap = 0,
                                uint16_t payload_bit_len = 0);

const char* vector_type_name(VectorType vec);
const char* transport_name(TransportEncoding enc);
const char* payload_format_name(PayloadFormat fmt);
const char* security_class_badge(SecurityClass sec, TransportEncoding enc = TransportEncoding::none);
const char* security_class_detail(SecurityClass sec);
const char* decode_error_name(DecodeError err);

// True for classes that should appear under the UI's OPAQ/SEC filter
// (candidate/opaque app data, secure vectors, documented encryption, decrypt failures).
bool is_security_flagged(SecurityClass sec);

}  // namespace orcsdr::pager_app

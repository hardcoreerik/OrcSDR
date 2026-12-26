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
  // Meaning depends on the path that filled it (the shared decoders predate ERMES and are not changed here):
  //  - decode_plain_text (POCSAG/FLEX text): decoded bytes * 8.
  //  - FLEX/POCSAG binary: the exact bit length of the payload.
  //  - ERMES (set by the ERMES decoder): bits received, 4 per numeric digit, 7 per alphanumeric code (lost codes
  //    included, end-of-message code excluded), exact bit length for transparent data.
  //  - decode_numeric: left at 0.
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

enum class InspectProfile : uint8_t {
  auto_detect = 0,
  raw,
  ascii7,
  latin1,
  windows1252,
  utf16le,
  utf16be,
  ucs2le,
  ucs2be,
  jis_x0201,
  jis_x0208,
  shift_jis_ascii,
  base64_std,
  armor64_lsb,
  count
};

struct ProfileDecodeResult {
  DecodeError error = DecodeError::ok;
  size_t decoded_bytes = 0;
  size_t text_len = 0;
  bool binary_output = false;
  bool non_byte_aligned = false;
};

const char* inspect_profile_name(InspectProfile profile);
bool parse_inspect_profile(const char* name, InspectProfile* out);

// Applies an explicit user-selected decoding profile without mutating raw_text.
// Caller supplies bounded out_text and scratch_bytes buffers (no dynamic alloc).
ProfileDecodeResult apply_inspect_profile(InspectProfile profile,
                                          VectorType vec,
                                          TransportEncoding detected_transport,
                                          const char* raw_text, size_t raw_len,
                                          uint16_t payload_bit_len,
                                          char* out_text, size_t out_text_cap,
                                          uint8_t* scratch_bytes, size_t scratch_cap);

// Formats length-delimited UTF-8 for firmware fonts covering ASCII 0x20..0x7E and Latin-1 0xA0..0xFF:
// control bytes (including embedded NUL) become <XX>, and codepoints > 0x7E
// become U+XXXX (setting *out_unrenderable = true) rather than disappearing.
size_t format_lcd_utf8(const char* utf8, size_t utf8_len,
                       char* out, size_t out_cap,
                       bool* out_unrenderable = nullptr);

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

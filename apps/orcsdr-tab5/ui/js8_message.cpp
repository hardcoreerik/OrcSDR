#include "js8_message.hpp"

#include <cstdio>
#include <cstring>

namespace orcsdr::js8::message {
namespace {

constexpr char kChars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ /@";   // index 36 = blank, 37 = '/', 38 = '@'
constexpr size_t kCharCount = sizeof(kChars) - 1;

// 28-bit values at and above this are not callsigns but the names below, in order.
constexpr uint32_t kNamedBase = 37u * 36u * 10u * 27u * 27u * 27u;
constexpr const char* kNamed[] = {
    "<....>",     "@ALLCALL",   "@JS8NET",    "@DX/NA",     "@DX/SA",     "@DX/EU",     "@DX/AS",     "@DX/AF",     "@DX/OC",
    "@DX/AN",     "@REGION/1",  "@REGION/2",  "@REGION/3",  "@GROUP/0",   "@GROUP/1",   "@GROUP/2",   "@GROUP/3",   "@GROUP/4",
    "@GROUP/5",   "@GROUP/6",   "@GROUP/7",   "@GROUP/8",   "@GROUP/9",   "@COMMAND",   "@CONTROL",   "@NET",       "@NTS",
    "@RESERVE/0", "@RESERVE/1", "@RESERVE/2", "@RESERVE/3", "@RESERVE/4", "@APRSIS",    "@RAGCHEW",   "@JS8",       "@EMCOMM",
    "@ARES",      "@MARS",      "@AMRRON",    "@RACES",     "@RAYNET",    "@RADAR",     "@SKYWARN",   "@CQ",        "@HB",
    "@QSO",       "@QSOPARTY",  "@CONTEST",   "@FIELDDAY",  "@SOTA",      "@IOTA",      "@POTA",      "@QRP",       "@QRO"};
constexpr size_t kNamedCount = sizeof(kNamed) / sizeof(kNamed[0]);

constexpr const char* kCommands[32] = {
    "SNR?",    "DIT DIT", "NACK",  "HEARING?", "GRID?",  ">",      "STATUS?",    "STATUS",        "HEARING", "MSG",  "MSG TO:",
    "QUERY",   "QUERY MSGS",       "QUERY CALL",         "ACK",    "GRID",       "INFO?",         "INFO",    "FB",   "HW CPY?",
    "SK",      "RR",      "QSL?",  "QSL",      "CMD",    "SNR",    "NO",         "YES",           "73",      "HEARTBEAT SNR", "AGN?",
    ""};

constexpr const char* kCq[8] = {"CQ CQ CQ", "CQ DX", "CQ QRP", "CQ CONTEST", "CQ FIELD", "CQ FD", "CQ CQ", "CQ"};

// Static Huffman code of the uncompressed text frames.
struct Code {
  char symbol;
  const char* bits;
};
constexpr Code kHuffman[] = {
    {' ', "01"},       {'E', "100"},      {'T', "1101"},     {'A', "0011"},     {'O', "11111"},    {'I', "11100"},    {'N', "10111"},
    {'S', "10100"},    {'H', "00011"},    {'R', "00000"},    {'D', "111011"},   {'L', "110011"},   {'C', "110001"},   {'U', "101101"},
    {'M', "101011"},   {'W', "001011"},   {'F', "001001"},   {'G', "000101"},   {'Y', "000011"},   {'P', "1111011"},  {'B', "1111001"},
    {'.', "1110100"},  {'V', "1100101"},  {'K', "1100100"},  {'-', "1100001"},  {'+', "1100000"},  {'?', "1011001"},  {'!', "1011000"},
    {'"', "1010101"},  {'X', "1010100"},  {'0', "0010101"},  {'J', "0010100"},  {'1', "0010001"},  {'Q', "0010000"},  {'2', "0001001"},
    {'Z', "0001000"},  {'3', "0000101"},  {'5', "0000100"},  {'4', "11110101"}, {'9', "11110100"}, {'8', "11110001"}, {'6', "11110000"},
    {'7', "11101011"}, {'/', "11101010"}};

uint64_t bits_to_value(const uint8_t* bits, size_t count) {
  uint64_t v = 0;
  for (size_t i = 0; i < count; ++i) v = (v << 1) | (bits[i] & 1u);
  return v;
}

bool is_alnum(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z'); }
bool is_letter(char c) { return c >= 'A' && c <= 'Z'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool unpack_base_callsign(uint32_t value, char out[12]) {
  char suffix[3];
  for (int i = 0; i < 3; ++i) {
    suffix[i] = kChars[10 + value % 27];   // 10 + 0..26 = 'A'..'Z' and the blank at index 36
    value /= 27;
  }
  const char digit = kChars[value % 10];
  value /= 10;
  const char second = kChars[value % 36];
  value /= 36;
  if (value >= kCharCount) return false;
  const char first = kChars[value];
  // string = first, second, digit, then the suffix characters in reverse extraction order (the first extracted is the last character)
  char raw[7] = {first, second, digit, suffix[2], suffix[1], suffix[0], '\0'};
  if (!(first == ' ' || is_alnum(first)) || !is_alnum(second)) return false;
  bool seen_blank = false;
  for (size_t i = 3; i < 6; ++i) {
    if (raw[i] == ' ') seen_blank = true;
    else if (seen_blank || !is_letter(raw[i])) return false;
  }
  if (raw[3] == ' ') return false;   // at least one suffix letter
  size_t begin = 0, end = 6;
  while (begin < end && raw[begin] == ' ') ++begin;
  while (end > begin && raw[end - 1] == ' ') --end;
  if (end - begin < 3) return false;
  char call[8]{};
  std::memcpy(call, raw + begin, end - begin);
  // Two prefixes are longer than the packed form allows and are sent shortened.
  if (std::strncmp(call, "3D0", 3) == 0) std::snprintf(out, 12, "3DA0%s", call + 3);
  else if (call[0] == 'Q' && is_letter(call[1])) std::snprintf(out, 12, "3X%s", call + 1);
  else std::snprintf(out, 12, "%s", call);
  return true;
}

// 50-bit callsign of heartbeat and compound frames: eleven mixed-radix places, places 3 and 7 marking a slash.
bool unpack_callsign50(uint64_t value, char out[12]) {
  static constexpr uint8_t kRadix[11] = {39, 38, 38, 2, 38, 38, 38, 2, 38, 38, 38};
  char text[11];
  for (int i = 10; i >= 0; --i) {
    const unsigned place = static_cast<unsigned>(value % kRadix[i]);
    value /= kRadix[i];
    text[i] = kRadix[i] == 2 ? (place != 0 ? '/' : ' ') : kChars[place];
  }
  if (value != 0) return false;
  size_t n = 0;
  for (char c : text)
    if (c != ' ') out[n++] = c;
  out[n] = '\0';
  if (n < 3) return false;
  return true;
}

// A station callsign in the usual shape: one or two prefix characters (or three starting with a digit), a digit, then one to three letters.
bool call_shape(const char* s, size_t n) {
  if (n < 3 || n > 6) return false;
  size_t d = n;
  while (d > 0 && is_letter(s[d - 1])) --d;   // the suffix after the last digit
  const size_t suffix = n - d;
  if (suffix < 1 || suffix > 3 || d < 2 || !is_digit(s[d - 1])) return false;
  const size_t prefix = d - 1;
  if (prefix > 3 || (prefix == 3 && !is_digit(s[0]))) return false;
  bool letter = false;
  for (size_t i = 0; i < prefix; ++i) letter |= is_letter(s[i]);
  return letter;
}

// What may stand after a slash: a portable or mobile mark, or one call area digit.
bool call_mark(const char* s) {
  if (s[0] != '\0' && s[1] == '\0' && is_digit(s[0])) return true;
  for (const char* m : {"P", "M", "MM", "AM", "QRP", "A", "B"})
    if (std::strcmp(s, m) == 0) return true;
  return false;
}

// A callsign worth trusting from a guessed codeword (OSD or a retry): a normal call, alone, with a portable mark, or behind a country prefix.
// A CRC-12 match alone lets nonsense such as "Z4ZRBY/383" through.
bool plausible_call(const char* call) {
  const char* slash = std::strchr(call, '/');
  if (slash == nullptr) return call_shape(call, std::strlen(call));
  const size_t left = static_cast<size_t>(slash - call);
  const char* right = slash + 1;
  if (call_shape(call, left) && call_mark(right)) return true;
  bool letter = false;
  for (size_t i = 0; i < left; ++i) letter |= is_letter(call[i]);
  return letter && left >= 1 && left <= 4 && call_shape(right, std::strlen(right));
}

bool unpack_grid(uint32_t value, char out[5]) {
  if (value >= 180u * 180u) return false;
  const unsigned x = 179u - value / 180u, r = value % 180u;
  out[0] = static_cast<char>('A' + x / 10u);
  out[1] = static_cast<char>('A' + r / 10u);
  out[2] = static_cast<char>('0' + x % 10u);
  out[3] = static_cast<char>('0' + r % 10u);
  out[4] = '\0';
  return true;
}

void format_number(char* out, size_t size, uint8_t command, int number) {
  if (command == kCommandSnr || command == kCommandHeartbeatSnr) std::snprintf(out, size, " %+03d", number);
  else std::snprintf(out, size, " %d", number);
}

// Unpads and Huffman-decodes the bits of an uncompressed text frame.
bool unpack_text(const uint8_t* bits, size_t count, char* out, size_t size) {
  size_t end = count;
  while (end > 0 && bits[end - 1] != 0) --end;
  if (end == 0) return false;
  --end;   // the 0 that starts the padding
  size_t at = 0, n = 0;
  while (at < end && n + 1 < size) {
    bool found = false;
    for (const Code& code : kHuffman) {
      const size_t length = std::strlen(code.bits);
      if (at + length > end) continue;
      size_t i = 0;
      while (i < length && static_cast<char>('0' + (bits[at + i] & 1u)) == code.bits[i]) ++i;
      if (i != length) continue;
      out[n++] = code.symbol;
      at += length;
      found = true;
      break;
    }
    if (!found) break;
  }
  out[n] = '\0';
  return n > 0;
}

void render_directed(const codec::Fields& fields, Rendered* out) {
  Directed d;
  if (!unpack_directed(fields.payload, &d)) return;
  char number[8]{};
  if (d.snr_present) format_number(number, sizeof(number), d.command, d.snr_db);
  const char* command = kCommands[d.command & 31u];
  std::snprintf(out->text, sizeof(out->text), "%s%s: %s%s%s%s%s", d.source, (d.extra & 0x80u) != 0 ? "/P" : "", d.destination,
                (d.extra & 0x40u) != 0 ? "/P" : "", command[0] == '>' || command[0] == '\0' ? "" : " ", command, number);
  if (d.source[0] != '<') std::snprintf(out->source, sizeof(out->source), "%s", d.source);
  out->directed = d;
  // The two SNR reports are the structured, numbered commands: trusted when both ends are named and the number is there.
  out->strict = (d.command == kCommandHeartbeatSnr || d.command == kCommandSnr) && d.snr_present && d.source[0] != '@' && d.source[0] != '<';
  out->ok = true;
}

void render_compound(const codec::Fields& fields, Rendered* out) {
  char call[12];
  if (!unpack_callsign50(bits_to_value(fields.payload + 3, 50), call)) return;
  const uint32_t num = static_cast<uint32_t>(bits_to_value(fields.payload + 53, 16));
  const uint8_t bits3 = static_cast<uint8_t>(bits_to_value(fields.payload + 69, 3));
  std::snprintf(out->source, sizeof(out->source), "%s", call);
  if (fields.kind == kKindHeartbeat) {
    out->cq = (num & 0x8000u) != 0;
    const uint32_t grid = num & 0x7FFFu;
    const bool has_grid = unpack_grid(grid, out->grid);
    std::snprintf(out->text, sizeof(out->text), "%s: %s %s%s%s", call, out->cq ? "@ALLCALL" : "@HB", out->cq ? kCq[bits3] : "HEARTBEAT",
                  has_grid ? " " : "", out->grid);
    out->strict = plausible_call(call) && (has_grid || grid == 0x7FFFu);
  } else {
    // Compound and compound directed: the number is a grid, a command, or nothing.
    char detail[28]{};
    if (unpack_grid(num, out->grid)) {
      std::snprintf(detail, sizeof(detail), " %s", out->grid);
    } else if (num >= 32410u && num < 32767u) {
      const uint32_t v = num - 32410u;
      char number[8]{};
      uint8_t command = static_cast<uint8_t>(v & 0x7Fu);
      if ((v & 0x80u) != 0) {
        command = (v & 0x40u) != 0 ? kCommandHeartbeatSnr : kCommandSnr;
        format_number(number, sizeof(number), command, static_cast<int>(v & 0x3Fu) - 31);
      }
      if (command < 32) std::snprintf(detail, sizeof(detail), " %s%s", kCommands[command], number);
    }
    std::snprintf(out->text, sizeof(out->text), "%s:%s", call, detail);
    out->strict = plausible_call(call) && (out->grid[0] != '\0' || num == 0x7FFFu);
  }
  out->ok = true;
}

}  // namespace

bool unpack_callsign(uint32_t value, char out[12]) {
  if (value >= (1u << 28)) return false;
  if (value >= kNamedBase) {
    const uint32_t k = value - kNamedBase;
    if (k == 0 || k > kNamedCount) return false;
    std::snprintf(out, 12, "%s", kNamed[k - 1]);
    return true;
  }
  return unpack_base_callsign(value, out);
}

bool unpack_directed(const uint8_t payload[codec::kTextBits], Directed* out) {
  if (out == nullptr) return false;
  *out = Directed{};
  if (!unpack_callsign(static_cast<uint32_t>(bits_to_value(payload + 3, 28)), out->source)) return false;
  if (!unpack_callsign(static_cast<uint32_t>(bits_to_value(payload + 31, 28)), out->destination)) return false;
  out->command = static_cast<uint8_t>(bits_to_value(payload + 59, 5));
  out->extra = static_cast<uint8_t>(bits_to_value(payload + 64, 8));
  const int numeric = out->extra & 0x3F;   // 0 = absent; otherwise the number plus 31
  if (numeric != 0) {
    out->snr_present = true;
    out->snr_db = static_cast<int8_t>(numeric - 31);
  }
  return true;
}

bool render(const codec::Fields& fields, Rendered* out) {
  if (out == nullptr) return false;
  *out = Rendered{};
  if ((fields.flags & kFlagData) != 0 || fields.kind >= 6) {
    std::snprintf(out->text, sizeof(out->text), "[compressed text]");
    out->ok = true;
  } else if (fields.kind >= 4) {
    char text[40];
    if (unpack_text(fields.payload + 2, codec::kTextBits - 2, text, sizeof(text))) {
      std::snprintf(out->text, sizeof(out->text), "%s", text);
      out->ok = true;
    }
  } else if (fields.kind == kKindDirected) {
    render_directed(fields, out);
  } else {
    render_compound(fields, out);
  }
  return out->ok;
}

bool self_check() {
  char call[12];
  return kCharCount == 39 && kNamedCount == 54 && unpack_callsign(231616421u, call) && std::strcmp(call, "WO7I") == 0;
}

}  // namespace orcsdr::js8::message

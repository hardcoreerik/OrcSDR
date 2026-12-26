#pragma once

#include "js8_codec.hpp"

#include <cstddef>
#include <cstdint>

namespace orcsdr::js8::message {

// Rendering of CRC-valid JS8 frames into text. Frame layouts are protocol facts from the JS8Call source (varicode.cpp: packDirectedMessage,
// packCompoundFrame, packAlphaNumeric50, packGrid, packCmd, hufftable); no JS8Call code is used. Only the directed HEARTBEAT SNR frame has been checked
// against real signals so far (docs/js8/spec/js8_message_formats.json); the other layouts follow the documented bit positions.
//
// 72 text bits, MSB first. The three frame-flag bits are First = 1, Last = 2, Data = 4.
//   Data flag set:  all 72 bits are dictionary-compressed text.
//   otherwise the first three bits select: 0 heartbeat / CQ, 1 compound, 2 compound directed, 3 directed, 4-5 Huffman text, 6-7 compressed text.
// Dictionary-compressed text needs JS8Call's 262144-entry word list, which OrcSDR does not contain: such frames are reported as compressed.
constexpr uint8_t kKindHeartbeat = 0;
constexpr uint8_t kKindCompound = 1;
constexpr uint8_t kKindCompoundDirected = 2;
constexpr uint8_t kKindDirected = 3;
constexpr uint8_t kFlagFirst = 1;
constexpr uint8_t kFlagLast = 2;
constexpr uint8_t kFlagData = 4;
constexpr uint8_t kFlagsFirstAndLast = kFlagFirst | kFlagLast;
constexpr uint8_t kCommandSnr = 25;
constexpr uint8_t kCommandHeartbeatSnr = 29;

struct Directed {
  char source[12]{};
  char destination[12]{};
  uint8_t command = 0;
  uint8_t extra = 0;       // bit 7: source is /P, bit 6: destination is /P, bits 0..5: number
  bool snr_present = false;
  int8_t snr_db = 0;       // the number the sender put in the payload (not a measurement made by this receiver)
};

// Unpacks one 28-bit callsign, including the group names (@ALLCALL, @HB, ...). Returns false when the value is not a plausible callsign.
bool unpack_callsign(uint32_t value, char out[12]);

// Reads the directed-frame fields from the 72 payload bits.
bool unpack_directed(const uint8_t payload[codec::kTextBits], Directed* out);

struct Rendered {
  bool ok = false;
  // Fields that can be cross-checked (callsigns, command, grid) are all plausible: only such a frame may be accepted by the ordered-statistics
  // fallback, which searches many words and would otherwise find a CRC-12 match in noise.
  bool strict = false;
  bool cq = false;
  char text[48]{};         // "WO7I: ND7M HEARTBEAT SNR +11"
  char source[12]{};       // empty when the frame does not name its sender
  char grid[5]{};          // heartbeat, CQ and compound frames may carry a 4-character grid
  Directed directed{};
};

// Renders a frame. The caller has already required parity and CRC to pass.
bool render(const codec::Fields& fields, Rendered* out);

bool self_check();

}  // namespace orcsdr::js8::message

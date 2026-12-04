#pragma once
// Yaesu System Fusion inside the Digital Voice receiver. The independent YSF front end and payload decoder
// (components/orcsdr_digital_voice_rx) are fed from dv_radio's shared 48 kS/s channel stream, like the other decoders.
// This module is the glue and nothing else:
//
//   Iq48 chunk --> ysf::Frontend --> ysf::PayloadDecoder
//                    |-- CRC-valid FICH and callsigns --> dv_radio::Event (protocol ysf)
//                    `-- V/D mode 2 (DN) voice parameters --> a small SPSC ring, drained by the voice service
//
// Voice is queued only for a V/D mode 2 communication frame the payload decoder accepted. VW and V/D mode 1 voice are
// not decoded. Amateur System Fusion carries no encryption flag; this path is receive only.
// Host-portable (no ESP-IDF). The decode worker is the only producer. All state is allocated by init() (PSRAM on the device).
#include <cstddef>
#include <cstdint>

#include "dv_channelizer.hpp"
#include "dv_radio.hpp"

namespace orcsdr::dv_ysf {

constexpr size_t kVoiceRing = 10;          // 100 ms messages waiting for the voice service: one second
constexpr size_t kFramesPerMsg = 5;        // 20 ms voice frames in one 100 ms YSF frame
constexpr size_t kParamBits = 49;          // AMBE+2 2450 parameter bits, one per byte
constexpr size_t kCallsignChars = 10;
constexpr uint32_t kCallGapMs = 600;       // no accepted frame for this long: the transmission is over

struct VoiceMsg {
  bool end = false;                        // the transmission ended (terminator frame); carries no voice
  uint8_t count = 0;                       // voice frames in this message
  uint8_t disagreements[kFramesPerMsg] = {};   // repeated bits whose copies differ, per frame
  uint8_t bits[kFramesPerMsg][kParamBits] = {};
  uint32_t call = 0;                       // increments for each new transmission
  uint32_t stream = 0;                     // stream() when queued; a different value now means the message is stale
  uint32_t t_ms = 0;
};

using EventSink = void (*)(const dv_radio::Event& event);

struct Stats {
  uint32_t acquisitions = 0, frames = 0, fich_frames = 0, events = 0, calls = 0;
  uint32_t voice_frames = 0, voice_dropped = 0;
};

bool init();                           // allocate. False without memory.
void release();
void reset();                          // front end, payload decoder, callsigns and voice ring back to idle
void set_voice_enabled(bool enabled);  // false = decode and count but do not queue (no audio consumer running)
// Decode worker: one chunk of the 48 kS/s channel stream. Emits events through sink (may be null in tests).
void process(const dv::Iq48* in, size_t n, uint32_t now_ms, EventSink sink);
bool pop_voice(VoiceMsg* out);         // voice service: oldest queued message
uint32_t stream();                     // counts reset(): voice held across one must not be played
Stats stats();

}  // namespace orcsdr::dv_ysf

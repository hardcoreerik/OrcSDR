#pragma once
// D-STAR DV inside the Digital Voice receiver. The independent receiver (components/orcsdr_digital_voice_rx) is fed
// from dv_radio's shared 48 kS/s channel stream, like the other decoders. This module is the glue and nothing else:
//
//   Iq48 chunk --> dstar::Receiver
//                    |-- CRC-valid radio header (callsigns) --> dv_radio::Event (protocol dstar)
//                    `-- on-air voice bits, one 20 ms frame --> a small SPSC ring, drained by the voice service
//
// A transmission joined in the middle (late entry) plays voice but reports no event: the callsigns are only in the
// header's CRC-checked bits (the repeat in the slow data is not decoded). DD mode and slow data are not handled.
// D-STAR carries no encryption flag; this path is receive only.
// Host-portable (no ESP-IDF). The decode worker is the only producer. All state is allocated by init() (PSRAM on the device).
#include <cstddef>
#include <cstdint>

#include "dv_channelizer.hpp"
#include "dv_radio.hpp"

namespace orcsdr::dv_dstar {

constexpr size_t kVoiceRing = 50;          // 20 ms frames waiting for the voice service: one second
constexpr size_t kVoiceBits = 72;          // on-air voice bits of one frame, one per byte
constexpr uint32_t kCallGapMs = 600;       // no frame for this long: the transmission is over

struct VoiceMsg {
  bool end = false;                        // the transmission ended or was lost; carries no voice
  bool noisy = false;                      // too many bits far from either level: play silence
  uint8_t bits[kVoiceBits] = {};
  uint32_t call = 0;                       // increments for each new transmission
  uint32_t t_ms = 0;
};

using EventSink = void (*)(const dv_radio::Event& event);

struct Stats {
  uint32_t headers = 0, header_failures = 0, late_entries = 0, ends = 0, losses = 0, events = 0, calls = 0;
  uint32_t voice_frames = 0, noisy_frames = 0, voice_dropped = 0;
};

bool init();                           // allocate. False without memory.
void release();
void reset();                          // receiver and voice ring back to idle
void set_voice_enabled(bool enabled);  // false = decode and count but do not queue (no audio consumer running)
// Decode worker: one chunk of the 48 kS/s channel stream. Emits events through sink (may be null in tests). True when
// the chunk held usable voice of a transmission joined without its header: no event reports it, but the channel is busy.
bool process(const dv::Iq48* in, size_t n, uint32_t now_ms, EventSink sink);
bool pop_voice(VoiceMsg* out);         // voice service: oldest queued message
Stats stats();

}  // namespace orcsdr::dv_dstar

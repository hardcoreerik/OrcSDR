#pragma once
// P25 inside the Digital Voice receiver. The unchanged p25core Phase 1 receiver (C4FM and CQPSK, control channel TSBKs, IMBE voice frames) is
// fed from dv_radio's shared 48 kS/s channel stream, exactly like the DMR and NXDN decoders. This module is the glue and nothing else:
//
//   Iq48 chunk --> p25core (its own demodulators, NID/TSBK/LDU decoding)
//                    |-- identity and grant changes --> dv_radio::Event (protocol p25_phase1 / p25_phase2), the same event type DMR uses
//                    `-- IMBE voice frames ------------> a small SPSC ring, drained by the voice service (dv_voice_service pump)
//
// No decoder or demodulator code lives here. Host-portable (no ESP-IDF). The decode worker is the only producer.
#include <cstddef>
#include <cstdint>

#include "dv_channelizer.hpp"
#include "dv_radio.hpp"
#include "p25_decoder_core.hpp"

namespace orcsdr::dv_p25 {

constexpr size_t kVoiceRing = 24;      // IMBE frames (20 ms each) waiting for the voice service: about half a second

struct VoiceMsg {
  uint8_t bits[p25core::kVoiceFrameBits] = {};
  uint32_t seq = 0;                    // p25core voice frame sequence
  uint32_t t_ms = 0;                   // dv_radio clock when the frame was queued
  uint32_t call = 0;                   // increments when a new voice sequence starts (a gap in frames)
  p25core::EncryptionSync enc{};       // the receiver's newest decoded encryption sync (an LDU2 field); stale until the next LDU2
  uint32_t es_total = 0;               // encryption syncs decoded so far (good + failed): a change inside a call means this frame's enc is fresh
};

using EventSink = void (*)(const dv_radio::Event& event);

struct Stats {
  uint32_t identity_events = 0, grant_events = 0;
  uint32_t voice_frames = 0, voice_dropped = 0;
};

bool init();                           // allocate the voice ring (PSRAM on the device). False without memory.
void release();
void reset(uint32_t now_ms);           // receiver and voice ring back to idle (every retune, mask change, stream gap)
void configure(p25core::Modulation modulation, float timing_gain, float carrier_gain);
void set_voice_enabled(bool enabled);  // false = decode and count but do not queue (no audio consumer running)
// Decode worker: one chunk of the 48 kS/s channel stream. Emits events through sink (may be null in tests).
void process(const dv::Iq48* in, size_t n, uint32_t now_ms, EventSink sink);
bool pop_voice(VoiceMsg* out);         // voice service: oldest queued frame
Stats stats();
p25core::Snapshot snapshot();          // the shared receiver's state (RF health, identity)

}  // namespace orcsdr::dv_p25

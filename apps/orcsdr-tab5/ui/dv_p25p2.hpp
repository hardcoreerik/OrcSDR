#pragma once
// P25 Phase II voice inside the Digital Voice receiver. While a TDMA grant is followed the decode worker feeds the shared
// 48 kS/s channel stream here instead of to the Phase I receiver:
//
//   Iq48 chunk --> p25p2::Receiver (symbols, slots) --> p25p2::CallTracker (position, messages, clear-only gate)
//                    `-- released AMBE+2 frames --> a small SPSC ring, drained by the voice service
//
// Every queued frame carries the permission it was released under. When that permission is withdrawn (end of call,
// encryption, lost timing, retune, disarm) stamp() changes: frames of the old stamp are never handed out, and the consumer
// drops what it has already synthesized and not yet played. Host-portable (no ESP-IDF).
#include <cstddef>
#include <cstdint>

#include "dv_channelizer.hpp"
#include "p25p2_demod.hpp"

// Live Phase II audio is on. Built with -D ORCSDR_P25P2_LIVE_AUDIO=OFF, TDMA grants are not followed and none of this
// runs on the device (see docs/P25_PHASE2_CHECKPOINT.md for how the superframe position is established).
#ifndef ORCSDR_P25P2_LIVE_AUDIO
#define ORCSDR_P25P2_LIVE_AUDIO 1
#endif

namespace orcsdr::dv_p25p2 {

constexpr bool kLiveAudio = ORCSDR_P25P2_LIVE_AUDIO != 0;
constexpr size_t kVoiceRing = 24;  // AMBE+2 frames (20 ms each) waiting for the voice service

struct Assignment {
  uint32_t wacn = 0;
  uint16_t system_id = 0, nac = 0, talkgroup = 0;
  uint8_t channel = 0;  // TDMA logical channel, 0 or 1
  uint32_t source = 0;
};

struct VoiceMsg {
  uint8_t frame[9] = {};
  uint64_t stamp = 0;
  uint32_t call = 0;  // changes with the stamp: one value per stretch of permitted speech
  uint32_t talkgroup = 0, source = 0;
};

// What the grant follower watches. Counters only increase.
struct Activity {
  uint32_t voice_bursts = 0;  // voice bursts of the followed channel, played or withheld
  uint32_t checked = 0;       // control messages that passed their checksum
  uint32_t privacy = 0;       // privacy verdicts seen
  bool encrypted = false;     // the newest verdict
};

struct Stats {
  uint32_t slots = 0, released = 0, withheld = 0, dropped = 0;
  uint32_t no_memory = 0;  // times arming failed for lack of memory
  uint32_t follows = 0;    // TDMA grants the receiver was armed for
};

// Processor time spent on Phase II since init(). Wall time, so a higher-priority task that interrupts is counted too.
struct Load {
  uint32_t samples = 0, decode_us = 0;            // 48 kS/s samples decoded and the time they took
  uint32_t chunk_us_max = 0, chunk_samples = 0;   // slowest single chunk and its size
  uint32_t frames = 0, synth_us = 0, synth_us_max = 0;  // voice frames synthesized (20 ms each)
};

bool init();     // allocate (external RAM on the device). False without memory.
void release();  // only with the decode worker and the voice service stopped
// Any thread.
void arm(const Assignment& assignment);  // follow this logical channel from the next chunk on
void disarm();
bool armed();
uint64_t stamp();
Activity activity();
Stats stats();
// Decode worker.
void reset();                             // the stream broke (retune, input gap): position and permission are forgotten
void process(const dv::Iq48* in, size_t n);
void push_slot(const p25p2::Slot& slot);  // test seam: one framed slot, as process() would hand it on
void note_decode(uint32_t us, uint32_t samples);
// Voice service.
bool pop_voice(VoiceMsg* out);
void note_synth(uint32_t us);
// Goes up when the followed channel says its talkspurt is over; every frame released before that is already queued.
uint32_t talkspurts_ended();
Load load();  // from the thread that calls release(), or with it excluded

}  // namespace orcsdr::dv_p25p2

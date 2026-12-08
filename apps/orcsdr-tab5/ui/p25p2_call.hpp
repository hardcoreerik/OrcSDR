#pragma once

// P25 Phase II call tracking for one logical channel: finds each slot's place in the superframe, decodes its messages and
// releases voice frames only for a call confirmed unencrypted. Starts muted and returns to muted on any doubt.
//
// Position: sync words fix a slot only to one place in four. The remaining places are tried against the checksum of a
// scrambled control message; the one that passes is the position. No inter-slot signalling code is needed.

#include <cstddef>
#include <cstdint>

#include "p25p2_mac.hpp"

namespace orcsdr::p25p2 {

struct CallResult {
  bool positioned = false;
  uint8_t position = 0;      // 0..11 within the superframe
  uint8_t channel = 0;       // logical channel the slot belongs to
  bool has_message = false;  // a control message of the followed channel
  MacMessage message{};
  uint8_t voice_count = 0;   // voice frames released for playing (0, 2 or 4)
  uint8_t voice[4][9] = {};
  bool voice_withheld = false;  // a voice burst of the followed channel that may not be played
};

class CallTracker {
 public:
  // `talkgroup` 0 follows whatever the channel carries. False when the system identity cannot seed the scrambler.
  bool start(uint32_t wacn, uint16_t system_id, uint16_t nac, uint8_t channel, uint16_t talkgroup) {
    channel_ = channel & 1u;
    wanted_ = talkgroup;
    positioned_ = false;
    confirmations_ = 0;
    revoke();
    identity_ = 0;
    blocked_ = false;
    ess_.reset();
    return scrambler_.set(wacn, system_id, nac);
  }

  // The slot stream broke (retune, loss of sync): everything that depended on position is forgotten.
  void discontinuity() {
    positioned_ = false;
    confirmations_ = 0;
    revoke();
    identity_ = 0;
    ess_.reset();
  }

  bool confirmed() const { return positioned_ && confirmations_ >= 2; }
  bool audible() const { return confirmed() && authorized_ && !blocked_; }
  uint16_t talkgroup() const { return identity_; }

  CallResult push(const Slot& slot) {
    CallResult out;
    if (!scrambler_.ready()) return out;
    const AcchType type = slot.duid_valid ? acch_type(slot.duid) : AcchType{};
    MacPdu pdu;
    if (positioned_) {
      const uint32_t elapsed = (slot.start_symbol - last_start_ + kSlotDibits / 2) / kSlotDibits;
      if (elapsed == 0 || elapsed > kSuperframeSlots) discontinuity();
      else position_ = static_cast<uint8_t>((position_ + elapsed) % kSuperframeSlots);
    }
    last_start_ = slot.start_symbol;

    if (type.kind != AcchKind::none) {
      if (type.scrambled && positioned_) {
        pdu = decode_acch(slot, type.kind, true, scrambler_, position_, rs_);
        if (pdu.valid) {
          if (confirmations_ < 255) ++confirmations_;
          misses_ = 0;
        } else if (++misses_ >= kMissLimit) {
          discontinuity();
        }
      }
      if (type.scrambled && !positioned_) {
        for (uint8_t candidate = 0; candidate < kSuperframeSlots; ++candidate) {
          pdu = decode_acch(slot, type.kind, true, scrambler_, candidate, rs_);
          if (!pdu.valid) continue;
          positioned_ = true;
          position_ = candidate;
          confirmations_ = 1;
          misses_ = 0;
          break;
        }
      }
      if (!type.scrambled) pdu = decode_acch(slot, type.kind, false, scrambler_, 0, rs_);
    }

    out.positioned = positioned_;
    if (!positioned_) return out;
    out.position = position_;
    out.channel = static_cast<uint8_t>(position_ < 10 ? position_ % 2 : 11 - position_);
    if (out.channel != channel_) return out;

    if (pdu.valid) apply(parse_mac(pdu), &out);
    if (slot.duid_valid && (slot.duid == 0 || slot.duid == 6)) voice(slot, &out);
    return out;
  }

 private:
  static constexpr uint8_t kMissLimit = 4;  // scrambled messages in a row that fail at the believed position

  void revoke() {
    authorized_ = false;
    voice_bursts_ = 0;
    misses_ = 0;
  }

  void apply(const MacMessage& m, CallResult* out) {
    if (m.type == MacType::reserved) return;
    out->has_message = true;
    out->message = m;
    if (m.has_group && m.talkgroup != 0) {
      if (identity_ != 0 && identity_ != m.talkgroup) { revoke(); blocked_ = false; ess_.reset(); }
      identity_ = m.talkgroup;
    }
    const bool wanted = wanted_ == 0 || identity_ == wanted_;
    if (m.type == MacType::end_ptt || m.type == MacType::idle || m.type == MacType::hangtime) {
      revoke();
      identity_ = 0;
      blocked_ = false;
      ess_.reset();
    } else if (m.has_algorithm) {
      blocked_ = m.algorithm != kAlgClear;
      authorized_ = !blocked_ && wanted;
      voice_bursts_ = 0;
      ess_.reset();
    } else if (m.service_encrypted) {
      blocked_ = true;
      revoke();
    }
    if (!wanted) revoke();
  }

  void voice(const Slot& slot, CallResult* out) {
    // What may be played is decided before this burst's own encryption sync is looked at: it speaks for the next group.
    // A group is four 4V and one 2V, so a fifth burst without a new verdict means the 2V was missed.
    if (++voice_bursts_ > 5) authorized_ = false;
    const size_t count = slot.duid == 0 ? 4 : 2;
    if (audible()) {
      for (size_t i = 0; i < count; ++i) voice_frame(slot, scrambler_, position_, i, out->voice[i]);
      out->voice_count = static_cast<uint8_t>(count);
    } else {
      out->voice_withheld = true;
    }
    if (slot.duid == 0) {
      ess_.add_4v(slot, scrambler_, position_);
      return;
    }
    const EncryptionSync sync = ess_.add_2v(slot, scrambler_, position_, rs_);
    const bool wanted = wanted_ == 0 ? true : identity_ == wanted_;
    // Late entry needs the call's identity as well as a clear verdict.
    authorized_ = sync.valid && sync.algorithm == kAlgClear && identity_ != 0 && wanted;
    if (sync.valid) blocked_ = sync.algorithm != kAlgClear;
    voice_bursts_ = 0;
  }

  Scrambler scrambler_;
  ReedSolomon rs_;
  EssCollector ess_;
  uint8_t channel_ = 0;
  uint16_t wanted_ = 0, identity_ = 0;
  bool positioned_ = false, authorized_ = false, blocked_ = false;
  uint8_t position_ = 0, confirmations_ = 0, misses_ = 0, voice_bursts_ = 0;
  uint32_t last_start_ = 0;
};

}  // namespace orcsdr::p25p2

#pragma once

// P25 Phase II call tracking for one logical channel: finds each slot's place in the superframe, decodes its messages and
// releases voice frames only for a call confirmed unencrypted. Starts muted and returns to muted on any doubt.
//
// Position: sync words fix a slot only to one place in four. The remaining places are tried against the checksum of a
// scrambled control message; the one that passes is the position, and a second pass at the advanced position confirms it.
// No inter-slot position code is needed.
//
// Queued audio: every release is stamped with an epoch. The epoch moves when permission is withdrawn on doubt (encryption,
// another talkgroup, lost or stale timing, retune), so whatever holds released audio must drop anything stamped with an
// older epoch. A normal end of the talkspurt does not move it: the last fraction of a second still plays.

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
  uint32_t epoch = 0;           // permission under which `voice` was released
};

class CallTracker {
 public:
  // Without a checked message or encryption sync for this long, permission and identity are forgotten (720 ms).
  static constexpr uint32_t kContinuitySymbols = 24 * kSlotDibits;

  // `talkgroup` 0 follows whatever the channel carries. False when the system identity cannot seed the scrambler.
  bool start(uint32_t wacn, uint16_t system_id, uint16_t nac, uint8_t channel, uint16_t talkgroup) {
    channel_ = channel & 1u;
    wanted_ = talkgroup;
    ++epoch_;
    discontinuity();
    generation_ = 0;
    return scrambler_.set(wacn, system_id, nac);
  }

  // The slot stream broke (retune, loss of sync, dropped input): everything that depended on position is forgotten.
  void discontinuity() {
    close();
    positioned_ = false;
    confirmations_ = 0;
    misses_ = 0;
    missed_sync_ = 0;
    forget_call();
  }

  bool confirmed() const { return positioned_ && confirmations_ >= 2; }
  bool audible() const { return confirmed() && authorized_ && !encrypted_ && !service_veto_; }
  uint16_t talkgroup() const { return identity_; }
  uint32_t epoch() const { return epoch_; }

  CallResult push(const Slot& slot) {
    CallResult out;
    if (!scrambler_.ready()) return out;
    if (slot.generation != generation_) {
      discontinuity();
      generation_ = slot.generation;
    }
    if (positioned_) {
      const uint32_t gap = slot.start_symbol - last_start_;
      const uint32_t elapsed = (gap + kSlotDibits / 2) / kSlotDibits;
      const int32_t slip = static_cast<int32_t>(gap - elapsed * kSlotDibits);
      if (elapsed == 0 || elapsed > kSuperframeSlots || slip > kSlipLimit || slip < -kSlipLimit) discontinuity();
      else position_ = static_cast<uint8_t>((position_ + elapsed) % kSuperframeSlots);
    }
    last_start_ = slot.start_symbol;
    now_ = slot.start_symbol;
    if (positioned_ && now_ - proof_ > kContinuitySymbols) {
      close();
      forget_call();
      confirmations_ = 0;
    }
    if (authorized_ && static_cast<int32_t>(now_ - expires_) > 0) close();

    const AcchType type = slot.duid_valid ? acch_type(slot.duid) : AcchType{};
    MacPdu pdu;
    if (type.kind != AcchKind::none) {
      if (!type.scrambled) {
        pdu = decode_acch(slot, type.kind, false, scrambler_, 0, rs_);
        if (pdu.valid) proof_ = now_;
      } else if (positioned_) {
        pdu = decode_acch(slot, type.kind, true, scrambler_, position_, rs_);
        if (pdu.valid) {
          if (confirmations_ < 255) ++confirmations_;
          misses_ = 0;
          proof_ = now_;
        } else {
          // A pass anywhere else contradicts the position held; repeated failures alone also drop it.
          const uint8_t held = position_;
          MacPdu other;
          const int found = search(slot, type.kind, held, &other);
          if (found >= 0) {
            discontinuity();
            adopt(static_cast<uint8_t>(found));
            pdu = other;
          } else if (++misses_ >= kMissLimit) {
            discontinuity();
          }
        }
      } else {
        const int found = search(slot, type.kind, kSuperframeSlots, &pdu);
        if (found >= 0) adopt(static_cast<uint8_t>(found));
      }
    }

    if (positioned_) {
      // Positions 2 and 3 of every four carry the sync word.
      const bool expected = position_ % 4 >= 2;
      if (slot.has_sync && !expected) {
        discontinuity();
        return out;
      }
      if (expected) missed_sync_ = slot.has_sync ? 0 : static_cast<uint8_t>(missed_sync_ < 255 ? missed_sync_ + 1 : 255);
    }
    if (!slot.corroborated || slot.sync_age > kMaxSyncAge || missed_sync_ >= 2) close();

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
  static constexpr uint8_t kMissLimit = 4;   // scrambled messages in a row that fail at the held position
  static constexpr uint8_t kMaxSyncAge = 4;  // slots a grid may run past its last sync word and still be played from
  static constexpr int32_t kSlipLimit = 8;   // symbols a slot may sit off the 180-symbol cadence
  static constexpr uint32_t kGroupSlots = 13;  // one voice group (a superframe) and one slot of slack
  static constexpr uint32_t kPttSlots = 26;    // a call start may precede its first voice group by almost a superframe

  int search(const Slot& slot, AcchKind kind, uint8_t skip, MacPdu* out) const {
    for (uint8_t candidate = 0; candidate < kSuperframeSlots; ++candidate) {
      if (candidate == skip) continue;
      const MacPdu pdu = decode_acch(slot, kind, true, scrambler_, candidate, rs_, false);
      if (!pdu.valid) continue;
      *out = pdu;
      return candidate;
    }
    return -1;
  }

  void adopt(uint8_t position) {
    positioned_ = true;
    position_ = position;
    confirmations_ = 1;
    misses_ = 0;
    proof_ = now_;
  }

  void close() {
    if (authorized_) ++epoch_;
    authorized_ = false;
    voice_bursts_ = 0;
  }

  // The talkspurt ended normally: nothing more is released, and the clear speech already released may still play out.
  void finish() {
    authorized_ = false;
    voice_bursts_ = 0;
  }

  void forget_call() {
    identity_ = 0;
    encrypted_ = false;
    service_veto_ = false;
    ess_.reset();
  }

  void authorize(uint32_t slots) {
    authorized_ = true;
    voice_bursts_ = 0;
    expires_ = now_ + slots * kSlotDibits;
  }

  bool wanted() const { return wanted_ == 0 || identity_ == wanted_; }

  void apply(const MacMessage& m, CallResult* out) {
    if (m.type == MacType::reserved) return;
    out->has_message = true;
    out->message = m;
    if (m.type == MacType::end_ptt || m.type == MacType::idle || m.type == MacType::hangtime) {
      finish();
      forget_call();
      return;
    }
    if (m.has_group && m.talkgroup != 0) {
      if (identity_ != 0 && identity_ != m.talkgroup) {
        close();
        forget_call();
      }
      identity_ = m.talkgroup;
    }
    if (m.has_algorithm) {
      // A call start is a new talkspurt: it replaces what the previous one said about privacy.
      encrypted_ = m.algorithm != kAlgClear;
      ess_.reset();
      if (encrypted_) close();
      else if (wanted()) authorize(kPttSlots);
    } else if (m.has_group) {
      service_veto_ = m.service_encrypted;
      if (service_veto_) close();
    }
    if (!wanted()) close();
  }

  void voice(const Slot& slot, CallResult* out) {
    if (now_ - last_voice_ > 5 * kSlotDibits) ess_.reset();  // a hole in the voice group
    last_voice_ = now_;
    // What may be played is decided before this burst's own encryption sync is looked at: it speaks for the next group.
    // A group is four 4V and one 2V, so a fifth burst without a new verdict means the 2V was missed.
    if (++voice_bursts_ > 5) close();
    const size_t count = slot.duid == 0 ? 4 : 2;
    if (audible()) {
      for (size_t i = 0; i < count; ++i) voice_frame(slot, scrambler_, position_, i, out->voice[i]);
      out->voice_count = static_cast<uint8_t>(count);
      out->epoch = epoch_;
    } else {
      out->voice_withheld = true;
    }
    if (slot.duid == 0) {
      ess_.add_4v(slot, scrambler_, position_);
      return;
    }
    const EncryptionSync sync = ess_.add_2v(slot, scrambler_, position_, rs_);
    voice_bursts_ = 0;
    if (!sync.valid) {
      close();
      return;
    }
    proof_ = now_;
    if (sync.algorithm != kAlgClear) {
      encrypted_ = true;  // holds until the talkspurt ends or a new one starts
      close();
    } else if (!encrypted_ && identity_ != 0 && wanted()) {
      authorize(kGroupSlots);  // late entry needs the call's identity as well as a clear verdict
    } else {
      close();
    }
  }

  Scrambler scrambler_;
  ReedSolomon rs_;
  EssCollector ess_;
  uint8_t channel_ = 0;
  uint16_t wanted_ = 0, identity_ = 0;
  bool positioned_ = false, authorized_ = false, encrypted_ = false, service_veto_ = false;
  uint8_t position_ = 0, confirmations_ = 0, misses_ = 0, missed_sync_ = 0, voice_bursts_ = 0;
  uint32_t last_start_ = 0, now_ = 0, proof_ = 0, expires_ = 0, last_voice_ = 0, generation_ = 0, epoch_ = 0;
};

}  // namespace orcsdr::p25p2

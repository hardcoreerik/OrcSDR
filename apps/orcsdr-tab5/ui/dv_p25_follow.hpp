#pragma once
// P25 trunk following for the Digital Voice scanner: while the receiver sits on a P25 control channel, a clear voice grant sends it to the
// grant's voice channel, and it returns to the control channel when the call is over. A pure state machine (no radio, no clock of its own, no
// UI): the app feeds it grants and the receiver's activity counters and applies the actions it returns. Host-testable.
//
// The timings and rules are the ones the P25 dashboard proved on the Lane County system (main.cpp service_p25_follow):
//   voice never appears within 3 s of the tune      -> return (the grant was missed or is Phase 2)
//   no voice for 1.8 s after the last voice frame     -> return (call ended, hang time)
//   encrypted call                                    -> return at once and skip that talkgroup for 30 s
//   hold talkgroup                                    -> only that talkgroup is followed
// Phase 2 (TDMA) grants are followed only when follow_tdma is set. On a TDMA channel the call is also left when nothing
// checks out for 720 ms: the carrier is gone, whatever the hang time says.
#include <cstdint>

namespace orcsdr::dv_p25_follow {

struct Config {
  uint32_t acquire_ms = 3000;          // give up on a voice channel that stays silent this long after the tune
  uint32_t hang_ms = 1800;             // call over this long after the last voice frame
  uint32_t skip_ms = 30000;            // how long an encrypted talkgroup is left alone
  bool follow = true;                  // follow grants at all (AUTO FOLLOW)
  bool skip_encrypted = true;
  uint16_t hold_tg = 0;                // 0 = every talkgroup; otherwise only this one
  bool follow_tdma = false;            // follow Phase 2 grants (needs the Phase 2 receiver's live audio)
  uint32_t carrier_lost_ms = 720;      // TDMA only
};

struct Grant {
  uint32_t voice_hz = 0;
  uint16_t talkgroup = 0;
  uint32_t source = 0;
  bool encrypted = false;              // the grant's own service options say encrypted
  bool tdma = false;                   // Phase 2
  uint8_t slot = 0;                    // TDMA logical channel
};

enum class Phase : uint8_t { off, control, voice };
enum class Why : uint8_t { none, grant, no_voice, hang, encrypted, stopped, lost };

struct Action {
  enum class Kind : uint8_t { none, go_voice, go_control } kind = Kind::none;
  uint32_t hz = 0;                     // where to tune
  Why why = Why::none;
};

// What the receiver reports while on the voice channel. voice_frames only ever increases. es_total counts decoded encryption syncs; the
// encryption state is trusted only once it moved after the tune (before that it belongs to an earlier call).
struct Activity {
  uint32_t voice_frames = 0;
  uint32_t es_total = 0;
  bool es_valid = false, es_encrypted = false;
  uint32_t checked = 0;                // TDMA: control messages that passed their checksum
};

class Follower {
 public:
  void configure(const Config& c) noexcept { cfg_ = c; }
  const Config& config() const noexcept { return cfg_; }
  Phase phase() const noexcept { return phase_; }
  uint32_t control_hz() const noexcept { return control_hz_; }
  uint32_t voice_hz() const noexcept { return voice_hz_; }
  uint16_t talkgroup() const noexcept { return tg_; }
  uint32_t source() const noexcept { return src_; }
  bool tdma() const noexcept { return tdma_; }
  uint8_t slot() const noexcept { return slot_; }
  // HOLD: follow one talkgroup only. hold_tg(tg) binds it now; hold_next() binds the next grant that would be followed (HOLD with nothing playing);
  // release_hold() goes back to every talkgroup. A bound talkgroup is the config's hold_tg.
  void hold_tg(uint16_t tg) noexcept { cfg_.hold_tg = tg; hold_next_ = false; }
  void hold_next() noexcept { cfg_.hold_tg = 0; hold_next_ = true; }
  void release_hold() noexcept { cfg_.hold_tg = 0; hold_next_ = false; }
  bool hold_pending() const noexcept { return hold_next_; }
  uint16_t held_tg() const noexcept { return cfg_.hold_tg; }
  uint32_t calls() const noexcept { return calls_; }
  uint32_t returns_no_voice() const noexcept { return ret_no_voice_; }
  uint32_t returns_hang() const noexcept { return ret_hang_; }
  uint32_t returns_encrypted() const noexcept { return ret_enc_; }

  // The receiver is now sitting on a P25 control channel (verified P25 identity seen there).
  void start(uint32_t control_hz) noexcept {
    if (phase_ == Phase::voice && control_hz == control_hz_) return;
    phase_ = Phase::control; control_hz_ = control_hz; voice_hz_ = 0; tg_ = 0;
  }
  void stop() noexcept { phase_ = Phase::off; voice_hz_ = 0; tg_ = 0; }

  Action on_grant(const Grant& g, uint32_t now_ms, const Activity& a) noexcept {
    if (phase_ != Phase::control || !cfg_.follow) return {};
    if ((g.tdma && !cfg_.follow_tdma) || g.voice_hz == 0 || g.voice_hz == control_hz_ || g.talkgroup == 0) return {};
    if (g.encrypted && cfg_.skip_encrypted) return {};
    if (skip_tg_ != 0 && g.talkgroup == skip_tg_ && static_cast<int32_t>(skip_until_ - now_ms) > 0) return {};
    if (cfg_.hold_tg != 0 && g.talkgroup != cfg_.hold_tg) return {};
    if (hold_next_) { cfg_.hold_tg = g.talkgroup; hold_next_ = false; }   // HOLD NEXT binds the first talkgroup that is actually followed
    phase_ = Phase::voice; voice_hz_ = g.voice_hz; tg_ = g.talkgroup; src_ = g.source;
    started_ms_ = now_ms; last_voice_ms_ = 0;
    base_frames_ = last_frames_ = a.voice_frames; base_es_ = a.es_total;
    tdma_ = g.tdma; slot_ = g.slot; last_checked_ = a.checked; last_checked_ms_ = 0;
    ++calls_;
    return {Action::Kind::go_voice, g.voice_hz, Why::grant};
  }

  Action tick(uint32_t now_ms, const Activity& a) noexcept {
    if (phase_ != Phase::voice) return {};
    if (a.es_total != base_es_ && a.es_valid && a.es_encrypted && cfg_.skip_encrypted) {
      skip_tg_ = tg_; skip_until_ = now_ms + cfg_.skip_ms; ++ret_enc_;
      return back(Why::encrypted);
    }
    if (a.voice_frames != last_frames_) { last_frames_ = a.voice_frames; last_voice_ms_ = now_ms ? now_ms : 1u; }
    if (tdma_) {
      if (a.checked != last_checked_) { last_checked_ = a.checked; last_checked_ms_ = now_ms ? now_ms : 1u; }
      if (last_checked_ms_ != 0 && now_ms - last_checked_ms_ >= cfg_.carrier_lost_ms) { ++ret_hang_; return back(Why::lost); }
    }
    if (last_voice_ms_ == 0) {
      if (now_ms - started_ms_ >= cfg_.acquire_ms) { ++ret_no_voice_; return back(Why::no_voice); }
      return {};
    }
    if (now_ms - last_voice_ms_ >= cfg_.hang_ms) { ++ret_hang_; return back(Why::hang); }
    return {};
  }

 private:
  Action back(Why why) noexcept { phase_ = Phase::control; voice_hz_ = 0; tg_ = 0; return {Action::Kind::go_control, control_hz_, why}; }

  Config cfg_{};
  Phase phase_ = Phase::off;
  uint32_t control_hz_ = 0, voice_hz_ = 0, started_ms_ = 0, last_voice_ms_ = 0;
  uint32_t base_frames_ = 0, last_frames_ = 0, base_es_ = 0;
  uint16_t tg_ = 0, skip_tg_ = 0;
  uint32_t src_ = 0;
  bool hold_next_ = false;
  bool tdma_ = false;
  uint8_t slot_ = 0;
  uint32_t last_checked_ = 0, last_checked_ms_ = 0;
  uint32_t skip_until_ = 0;
  uint32_t calls_ = 0, ret_no_voice_ = 0, ret_hang_ = 0, ret_enc_ = 0;
};

}  // namespace orcsdr::dv_p25_follow

// Host tests for the P25 trunk follower state machine (dv_p25_follow.hpp).
#include <cstdio>

#include "dv_p25_follow.hpp"

using namespace orcsdr::dv_p25_follow;

static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++g_fail; } } while (0)

static Grant grant(uint16_t tg, uint32_t hz = 453237500) { Grant g; g.talkgroup = tg; g.voice_hz = hz; g.source = 7; return g; }

int main() {
  const uint32_t kControl = 453925000;
  {  // a clear grant sends the receiver to the voice channel, hang time brings it back
    Follower f; f.start(kControl);
    Activity a;
    Action r = f.on_grant(grant(20391), 1000, a);
    CHECK(r.kind == Action::Kind::go_voice && r.hz == 453237500 && f.phase() == Phase::voice && f.talkgroup() == 20391);
    CHECK(f.tick(1500, a).kind == Action::Kind::none);            // still waiting for the first voice frame
    a.voice_frames = 5;
    CHECK(f.tick(2000, a).kind == Action::Kind::none);            // voice started
    a.voice_frames = 40;
    CHECK(f.tick(3000, a).kind == Action::Kind::none);
    CHECK(f.tick(4700, a).kind == Action::Kind::none);            // 1.7 s of silence: still inside the hang time
    r = f.tick(4800, a);                                          // 1.8 s
    CHECK(r.kind == Action::Kind::go_control && r.hz == kControl && r.why == Why::hang && f.phase() == Phase::control);
    CHECK(f.returns_hang() == 1 && f.calls() == 1);
  }
  {  // a voice channel that never produces voice is abandoned after 3 s
    Follower f; f.start(kControl); Activity a;
    (void)f.on_grant(grant(20203), 0, a);
    CHECK(f.tick(2999, a).kind == Action::Kind::none);
    CHECK(f.tick(3000, a).kind == Action::Kind::go_control && f.returns_no_voice() == 1);
  }
  {  // an encrypted call: return at once, the talkgroup is skipped for 30 s, then followed again
    Follower f; f.start(kControl); Activity a; a.es_total = 4;
    (void)f.on_grant(grant(20051), 1000, a);
    a.voice_frames = 9;
    Activity stale = a; stale.es_valid = true; stale.es_encrypted = true;   // the encryption state of an EARLIER call: es_total has not moved
    CHECK(f.tick(1200, stale).kind == Action::Kind::none);
    a.es_total = 5; a.es_valid = true; a.es_encrypted = true;               // this call's own LDU2 says encrypted
    Action r = f.tick(1400, a);
    CHECK(r.kind == Action::Kind::go_control && r.why == Why::encrypted && f.returns_encrypted() == 1);
    CHECK(f.on_grant(grant(20051), 20000, a).kind == Action::Kind::none);   // skipped
    CHECK(f.on_grant(grant(20391), 20000, a).kind == Action::Kind::go_voice);   // other talkgroups are still followed
    f.start(kControl);
    Follower g; g.start(kControl);
    (void)g.on_grant(grant(20051), 1000, Activity{}); (void)g.tick(1100, Activity{9, 1, true, true});
    CHECK(g.on_grant(grant(20051), 31500, Activity{}).kind == Action::Kind::go_voice);   // 30 s later
  }
  {  // rules that refuse a grant
    Follower f; f.start(kControl); Activity a;
    Grant g = grant(20391); g.tdma = true;
    CHECK(f.on_grant(g, 0, a).kind == Action::Kind::none);                  // Phase 2 is not followed unless enabled
    g = grant(20391); g.encrypted = true;
    CHECK(f.on_grant(g, 0, a).kind == Action::Kind::none);                  // encrypted grant, skip on
    CHECK(f.on_grant(grant(20391, kControl), 0, a).kind == Action::Kind::none);   // the grant is on the channel we are already on
    CHECK(f.on_grant(grant(0), 0, a).kind == Action::Kind::none);
    Config c; c.follow = false; f.configure(c);
    CHECK(f.on_grant(grant(20391), 0, a).kind == Action::Kind::none);       // AUTO FOLLOW off
    c.follow = true; c.hold_tg = 20205; f.configure(c);
    CHECK(f.on_grant(grant(20391), 0, a).kind == Action::Kind::none);       // hold on another talkgroup
    CHECK(f.on_grant(grant(20205), 0, a).kind == Action::Kind::go_voice);
    Follower idle;                                                          // not on a control channel: nothing to follow from
    CHECK(idle.on_grant(grant(20391), 0, a).kind == Action::Kind::none);
  }
  {  // encrypted grants are followed when SKIP ENCRYPTED is off
    Follower f; Config c; c.skip_encrypted = false; f.configure(c); f.start(kControl);
    Grant g = grant(20051); g.encrypted = true;
    CHECK(f.on_grant(g, 0, Activity{}).kind == Action::Kind::go_voice);
  }
  {  // HOLD: bind the talkgroup being followed, or the next one that would be followed
    Follower f; f.start(kControl); Activity a;
    (void)f.on_grant(grant(20391), 0, a);
    f.hold_tg(f.talkgroup());                                                // HOLD during a call
    CHECK(f.held_tg() == 20391);
    (void)f.tick(10000, a);                                                  // call over
    CHECK(f.on_grant(grant(20205), 20000, a).kind == Action::Kind::none);    // other talkgroups are ignored while held
    CHECK(f.on_grant(grant(20391), 20000, a).kind == Action::Kind::go_voice);
    f.release_hold(); f.start(kControl);
    CHECK(f.held_tg() == 0);
    Follower g; g.start(kControl); g.hold_next();                            // HOLD with nothing playing
    CHECK(g.hold_pending() && g.held_tg() == 0);
    Grant enc = grant(20051); enc.encrypted = true;
    CHECK(g.on_grant(enc, 0, a).kind == Action::Kind::none && g.hold_pending());   // an encrypted grant is not followed, so it does not bind
    CHECK(g.on_grant(grant(20203), 0, a).kind == Action::Kind::go_voice && g.held_tg() == 20203 && !g.hold_pending());
  }
  {  // Phase 2 when enabled: the slot is kept, and a carrier with nothing checking out is left after 720 ms
    Follower f; Config c; c.follow_tdma = true; f.configure(c); f.start(kControl);
    Grant g = grant(20391); g.tdma = true; g.slot = 1;
    Activity a; a.checked = 9;                                               // counters carried over from an earlier call
    CHECK(f.on_grant(g, 1000, a).kind == Action::Kind::go_voice && f.tdma() && f.slot() == 1);
    CHECK(f.tick(2000, a).kind == Action::Kind::none);                       // nothing yet: the 3 s acquisition limit governs
    a.checked = 10; a.voice_frames = 1;
    CHECK(f.tick(2100, a).kind == Action::Kind::none);
    CHECK(f.tick(2800, a).kind == Action::Kind::none);                       // 700 ms
    Action r = f.tick(2820, a);
    CHECK(r.kind == Action::Kind::go_control && r.why == Why::lost);
    CHECK(f.on_grant(grant(20391), 3000, a).kind == Action::Kind::go_voice && !f.tdma());   // Phase 1 is unaffected by the rule
    a.voice_frames = 2;
    CHECK(f.tick(3100, a).kind == Action::Kind::none);
    CHECK(f.tick(4000, a).kind == Action::Kind::none);
  }
  std::printf(g_fail ? "dv_p25_follow_tests: %d FAILED\n" : "dv_p25_follow_tests: all passed\n", g_fail);
  return g_fail ? 1 : 0;
}

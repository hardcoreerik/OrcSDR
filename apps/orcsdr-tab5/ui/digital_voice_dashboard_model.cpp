#include "digital_voice_dashboard_model.hpp"
#include "dv_p25p2.hpp"
#include <algorithm>
namespace orcsdr::digital_voice_ui {
const char* protocol_name(Protocol p) {
  switch (p) {
    case Protocol::p25_phase1:return "P25 PHASE I";
    case Protocol::p25_phase2:return "P25 PHASE II";
    case Protocol::dmr:return "DMR";
    case Protocol::dstar:return "D-STAR";
    case Protocol::ysf:return "SYSTEM FUSION";
    case Protocol::nxdn48:return "NXDN48";
    case Protocol::nxdn96:return "NXDN96";
    default:return "UNKNOWN PROTOCOL";
  }
}
const char* receiver_name(Receiver r) {
  switch (r) {
    case Receiver::ready:return "TUNED / IDLE";
    case Receiver::receiving:return "RECEIVING";
    case Receiver::paused:return "RECEPTION PAUSED";
    case Receiver::unavailable:return "RECEIVER UNAVAILABLE";
    case Receiver::error:return "RECEIVER ERROR";
    default:return "RECEIVER DISCONNECTED";
  }
}
const char* evidence_name(Evidence e) {
  switch(e) {
    case Evidence::energy:return "ENERGY DETECTED";
    case Evidence::candidate:return "PROTOCOL CANDIDATE";
    case Evidence::sync:return "SYNC ONLY - NOT VERIFIED";
    case Evidence::integrity_valid:return "INTEGRITY VALIDATED";
    case Evidence::identity_valid:return "VERIFIED IDENTITY";
    default:return "NO VERIFIED SIGNAL";
  }
}
const char* origin_name(Origin o) {
  switch(o) {
    case Origin::real_iq_replay:return "RECORDED IQ REPLAY";
    case Origin::synthetic_bits:return "SYNTHETIC BITSTREAM";
    case Origin::demo:return "DEMO / NOT LIVE RF";
    default:return "LIVE RECEIVER";
  }
}
const char* scan_phase_name(ScanPhase p) {
  switch (p) {
    case ScanPhase::idle:return "SCAN READY / IDLE";
    case ScanPhase::settling:return "SCANNER SETTLING";
    case ScanPhase::scanning:return "SCAN RUNNING";
    case ScanPhase::holding:return "HOLD ON VERIFIED ACTIVITY";
    case ScanPhase::paused:return "SCAN PAUSED";
    case ScanPhase::failed:return "SCAN ERROR";
    default:return "SCAN NOT AVAILABLE";
  }
}
const char* nxdn_channel_name(NxdnChannel c) {
  switch(c) {
    case NxdnChannel::rdch:return "RDCH / TRAFFIC";
    case NxdnChannel::rcch:return "RCCH / CONTROL";
    case NxdnChannel::rtch:return "RTCH / TRAFFIC";
    case NxdnChannel::other:return "OTHER CHANNEL";
    default:return "UNKNOWN";
  }
}
const char* nxdn_topology_name(NxdnTopology t) {
  switch(t) {
    case NxdnTopology::conventional:return "CONVENTIONAL";
    case NxdnTopology::type_c:return "TYPE-C TRUNK";
    case NxdnTopology::type_d:return "TYPE-D TRUNK";
    default:return "UNKNOWN";
  }
}
bool apply_ui_action(UiState& ui,Action action,const Snapshot& s) {
  if(action.kind!=ActionKind::toggle_info) ui.info_open=false;     // any other action leaves the help card
  if(action.kind!=ActionKind::toggle_match&&action.kind!=ActionKind::use_match&&action.kind!=ActionKind::none) ui.match_open=false;   // ... and the match report
  if(action.kind==ActionKind::switch_view||action.kind==ActionKind::toggle_info||action.kind==ActionKind::toggle_density) ui.popup=0;   // a popup belongs to the LIVE screen it was opened on
  switch(action.kind) {
    case ActionKind::toggle_popup:
      if(action.value>4||ui.view!=View::live)return false;
      ui.popup=action.value;return true;
    case ActionKind::toggle_info: ui.info_open=!ui.info_open;return true;
    case ActionKind::toggle_match:
      ui.match_open=!ui.match_open;ui.popup=0;ui.match_used=0;
      return !ui.match_open;     // opening goes to the app, which runs the search
    case ActionKind::open_keypad: ui.keypad_open=true;ui.keypad_entry[0]=0;return true;
    case ActionKind::tune_frequency:
      ui.keypad_open=false;
      if(ui.view==View::explore||ui.view==View::discover)ui.view=View::live;   // the tuned channel is shown on LIVE; the receiver owner starts it from the returned action
      return false;
    case ActionKind::toggle_plan: ui.plan_view=plan_picker_shown(s,ui)?2:1;return true;
    case ActionKind::scan: ui.plan_view=0;return false;                    // START or STOP: the card goes back to its automatic layout (signals while scanning); the receiver owner still acts
    case ActionKind::switch_view:
      if(action.value>=static_cast<uint8_t>(View::count))return false;
      ui.view=static_cast<View>(action.value);return true;
    case ActionKind::toggle_density:
      ui.density=ui.density==Density::discovery_first?Density::analysis_first:Density::discovery_first;
      return true;
    case ActionKind::selected_history:
      if(!s.last_heard_available || action.value>=s.history_count || action.value>=kHistory)return false;
      ui.selected_history=action.value;return true;
    case ActionKind::page_history: {
      if(!s.last_heard_available || s.history_count<=6)return false;
      const int last=static_cast<int>(std::min<size_t>(s.history_count,kHistory))-6;
      if(action.value>1)return false;
      ui.history_offset=static_cast<uint8_t>(std::max(0,std::min(last,ui.history_offset+(action.value?6:-6))));
      return true;
    }
    // LISTEN on a Last Heard row: like FOLLOW, the view moves here and the receiver owner acts on the returned action.
    case ActionKind::follow_history:
      if(!s.last_heard_available||!s.can_follow||action.value>=s.history_count||action.value>=kHistory||!can_listen(s.history[action.value]))return false;
      ui.view=View::live;return false;
    case ActionKind::select_scan_hit:
      if(action.value>=s.scan_hit_count || action.value>=kScanHits)return false;
      ui.selected_scan_hit=action.value;return true;
    case ActionKind::select_system:
      if(!s.systems_available||action.value>=s.observed_system_count||action.value>=kObservedSystems)return false;
      ui.selected_system=action.value;return true;
    case ActionKind::open_discover: ui.view=View::discover;ui.discover_pick_mode=false;return true;
    case ActionKind::toggle_discover_picker:
      if(ui.view!=View::discover)return false;
      ui.discover_pick_mode=(action.value!=0);return true;
    case ActionKind::discover_start:
      ui.discover_pick_mode=false;return false;
    // FOLLOW changes the screen AND the receiver: the view moves here, the receiver owner acts on the returned action.
    case ActionKind::follow_system:
      if(!s.can_follow||action.value>=s.observed_system_count||action.value>=kObservedSystems||!s.observed_systems[action.value].has_frequency)return false;
      ui.view=View::live;return false;                 // FOLLOW is shown on the LIVE monitor; the receiver owner starts it from the returned action
    case ActionKind::follow_stop: ui.view=View::live;return false;
    case ActionKind::close_discover: ui.view=View::explore;ui.discover_pick_mode=false;return true;
    case ActionKind::cycle_system_filter:
      ui.system_filter=static_cast<uint8_t>((ui.system_filter+1)%kSystemFilterCount);
      ui.system_offset=0;ui.selected_system=0;return true;
    case ActionKind::cycle_system_sort:
      ui.system_sort=static_cast<uint8_t>((ui.system_sort+1)%kSystemSortCount);
      ui.system_offset=0;ui.selected_system=0;return true;
    case ActionKind::page_discover:
      if(action.value==0) {
        if(ui.disc_offset==0)return false;
        ui.disc_offset=static_cast<uint8_t>(ui.disc_offset>kObservedSystems?ui.disc_offset-kObservedSystems:0);
      } else {
        if(static_cast<size_t>(ui.disc_offset)+kObservedSystems>=s.db_systems)return false;
        ui.disc_offset=static_cast<uint8_t>(ui.disc_offset+kObservedSystems);
      }
      return true;
    case ActionKind::page_systems: {
      const size_t total=s.db_systems>s.systems_hidden?s.db_systems-s.systems_hidden:0u;
      if(!s.systems_available || total<=kObservedSystems)return false;
      if(action.value==0) {
        if(ui.system_offset==0)return false;
        ui.system_offset=static_cast<uint8_t>(ui.system_offset>kObservedSystems?ui.system_offset-kObservedSystems:0);
      } else if(action.value==1) {
        if(static_cast<size_t>(ui.system_offset)+kObservedSystems>=total)return false;
        ui.system_offset=static_cast<uint8_t>(ui.system_offset+kObservedSystems);
      } else return false;
      ui.selected_system=0;
      return true;
    }
    default:return false; // scan/hold/skip/save are receiver or storage actions, not local changes.
  }
}
const char* audio_name(Audio a) {
  switch(a) {
    case Audio::clear_available:return "CLEAR AUDIO AVAILABLE";
    case Audio::encrypted:return "ENCRYPTED / NO AUDIO";
    case Audio::unavailable:return "VOICE UNAVAILABLE";
    default:return "VOICE STATE UNKNOWN";
  }
}
const char* integration_name(Protocol p) {
  switch(p) {
    case Protocol::p25_phase1:return "NATIVE RECEIVE / VOICE";
    case Protocol::p25_phase2:return dv_p25p2::kLiveAudio?"NATIVE RECEIVE / VOICE":"PARTIAL / NO VOICE";
    case Protocol::dmr:return "IQ METADATA / RF UNVERIFIED";
    case Protocol::dstar:return "HEADER / CALLSIGN / VOICE";
    case Protocol::ysf:return "FICH / CALLSIGN / DN VOICE";
    case Protocol::nxdn48:case Protocol::nxdn96:return "IQ RAN ONLY / RF UNVERIFIED";
    default:return "NO VERIFIED PROTOCOL";
  }
}
const char* scan_stage_name(ScanStage s) {
  switch (s) {
    case ScanStage::ready:return "READY";
    case ScanStage::scanning:return "SCANNING";
    case ScanStage::candidate:return "PROTOCOL CANDIDATE";
    case ScanStage::sync:return "SYNC ACQUIRED";
    case ScanStage::integrity:return "INTEGRITY VALIDATED";
    case ScanStage::identity:return "IDENTITY VERIFIED";
    case ScanStage::hold:return "HOLD";
    case ScanStage::paused:return "PAUSED";
    case ScanStage::error:return "ERROR";
    default:return "SCANNER NOT CONNECTED";
  }
}
const char* scan_mode_name(ScanMode m) {
  switch (m) {
    case ScanMode::channel_list:return "CHANNEL LIST";
    case ScanMode::frequency_range:return "FREQUENCY RANGE";
    case ScanMode::window_sweep:return "WINDOW SWEEP";
    default:return "NO SCAN PLAN";
  }
}
const char* voice_phase_name(VoicePhase p) {
  switch (p) {
    case VoicePhase::listening:return "LISTENING";
    case VoicePhase::acquiring:return "ACQUIRING VOICE";
    case VoicePhase::buffering:return "BUFFERING";
    case VoicePhase::decoding:return "DECODING SPEECH";
    case VoicePhase::silence_frame:return "SILENCE FRAME";
    case VoicePhase::degraded:return "DEGRADED AUDIO";
    case VoicePhase::call_ended:return "CALL ENDED";
    case VoicePhase::protected_voice:return "PROTECTED VOICE";
    case VoicePhase::privacy_unknown:return "PRIVACY UNKNOWN";
    case VoicePhase::muted:return "AUDIO MUTED";
    default:return "AUDIO UNAVAILABLE";
  }
}
const char* listen_mode_name(ListenMode m) {
  switch (m) {
    case ListenMode::ts1:return "TS1";
    case ListenMode::ts2:return "TS2";
    case ListenMode::mute:return "MUTE";
    default:return "AUTO";
  }
}
const char* disabled_text(Disabled d) {
  switch (d) {
    case Disabled::no_receiver:return "NO RECEIVER";
    case Disabled::no_plan:return "NO SCAN PLAN";
    case Disabled::not_scanning:return "SCAN NOT RUNNING";
    case Disabled::no_signal_selected:return "SELECT A SIGNAL";
    case Disabled::not_verified:return "NOT VERIFIED YET";
    case Disabled::already_saved:return "ALREADY SAVED";
    case Disabled::list_full:return "SAVED LIST FULL";
    case Disabled::no_storage:return "STORAGE NOT CONNECTED";
    case Disabled::scan_running:return "STOP SCAN FIRST";
    case Disabled::single_plan:return "ONLY ONE PLAN";
    case Disabled::no_frequency:return "NO FREQUENCY";
    default:return "";
  }
}
ActionState action_state(ActionKind kind, const Snapshot& s, const UiState& u) {
  // A receiver in the error state is still present: START retries (the app reports the real failure again if it persists).
  const bool receiver_ok = s.receiver == Receiver::ready || s.receiver == Receiver::receiving || s.receiver == Receiver::paused || s.receiver == Receiver::error;
  const bool running = s.scan.phase == ScanPhase::settling || s.scan.phase == ScanPhase::scanning ||
                       s.scan.phase == ScanPhase::holding || s.scan.phase == ScanPhase::paused;
  switch (kind) {
    case ActionKind::scan:
      if (!s.can_scan && !running) return {false, receiver_ok ? Disabled::no_plan : Disabled::no_receiver};
      if (!receiver_ok && !running) return {false, Disabled::no_receiver};
      return {true, Disabled::none};
    case ActionKind::toggle_hold:
      if (!running || !s.can_hold) return {false, Disabled::not_scanning};
      return {true, Disabled::none};
    case ActionKind::skip_frequency:
      if (!running || !s.can_skip) return {false, Disabled::not_scanning};
      return {true, Disabled::none};
    case ActionKind::save_channel: {
      if (!s.can_save_channel) return {false, Disabled::no_storage};
      if (s.scan_hit_count == 0 || u.selected_scan_hit >= s.scan_hit_count) return {false, Disabled::no_signal_selected};
      const ScanHit& h = s.scan_hits[u.selected_scan_hit];
      if (h.evidence < Evidence::integrity_valid) return {false, Disabled::not_verified};
      if (!h.has_frequency) return {false, Disabled::no_frequency};
      if (h.saved) return {false, Disabled::already_saved};
      if (s.scan.saved_capacity && s.scan.saved_channels >= s.scan.saved_capacity) return {false, Disabled::list_full};
      return {true, Disabled::none};
    }
    case ActionKind::plan_prev:
    case ActionKind::plan_next:
      if (running) return {false, Disabled::scan_running};
      if (s.scan.plan_options < 2) return {false, Disabled::single_plan};
      return {true, Disabled::none};
    default:return {true, Disabled::none};
  }
}
bool plan_picker_shown(const Snapshot& s, const UiState& u) {
  if (u.plan_view == 1) return true;
  if (u.plan_view == 2) return false;
  const bool running = s.scan.phase == ScanPhase::settling || s.scan.phase == ScanPhase::scanning || s.scan.phase == ScanPhase::holding || s.scan.phase == ScanPhase::paused || s.discover_running;
  return !running && s.scan_hit_count == 0;
}
bool trusted_identity(const Snapshot& s) {
  return s.evidence == Evidence::identity_valid;
}
}

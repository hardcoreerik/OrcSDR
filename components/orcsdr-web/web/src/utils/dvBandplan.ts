// Faithful TypeScript port of OrcSDR Digital Voice (DMR / NXDN) branch sources:
// - GitHub hardcoreerik/OrcSDR branch `feature/dmr-digital-voice-foundation` (commit e4b634e8)
// - apps/orcsdr-tab5/ui/dv_bandplan.hpp (9 scan band presets & exact raster grids)
// - apps/orcsdr-tab5/ui/digital_voice_dashboard_model.hpp & .cpp (enums, truth matrix, identity guard)
//
// Receive-only. No transmission or encryption-breaking features.

export type DvProtocol =
  | 'unknown'
  | 'p25_phase1'
  | 'p25_phase2'
  | 'dmr'
  | 'dstar'
  | 'ysf'
  | 'nxdn48'
  | 'nxdn96';

export type DvReceiverState =
  | 'disconnected'
  | 'ready'
  | 'receiving'
  | 'paused'
  | 'unavailable'
  | 'error';

export type DvEvidence =
  | 'none'
  | 'energy'
  | 'candidate'
  | 'sync'
  | 'integrity_valid'
  | 'identity_valid';

export type DvOrigin = 'live' | 'real_iq_replay' | 'synthetic_bits' | 'demo';
export type DvAudioState = 'unknown' | 'clear_available' | 'encrypted' | 'unavailable';

export type DvVoicePhase =
  | 'unavailable'
  | 'listening'
  | 'acquiring'
  | 'buffering'
  | 'decoding'
  | 'silence_frame'
  | 'degraded'
  | 'call_ended'
  | 'protected_voice'
  | 'privacy_unknown'
  | 'muted';

export type DvListenMode = 'automatic' | 'ts1' | 'ts2' | 'mute';
export type DvDensity = 'discovery_first' | 'analysis_first';
export type DvScanPhase = 'unavailable' | 'idle' | 'settling' | 'scanning' | 'holding' | 'paused' | 'failed';
export type DvScanMode = 'unavailable' | 'channel_list' | 'frequency_range' | 'window_sweep';
export type DvScanStage =
  | 'unavailable'
  | 'ready'
  | 'scanning'
  | 'candidate'
  | 'sync'
  | 'integrity'
  | 'identity'
  | 'hold'
  | 'paused'
  | 'error';
export type DvNxdnChannel = 'unknown' | 'rdch' | 'rcch' | 'rtch' | 'other';
export type DvNxdnTopology = 'unknown' | 'conventional' | 'type_c' | 'type_d';

export interface DvBandPreset {
  name: string;
  label: string;
  startHz: number;
  endHz: number;
  stepHz: number;
}

// Verbatim 9 presets from apps/orcsdr-tab5/ui/dv_bandplan.hpp (feature/dmr-digital-voice-foundation)
export const DV_BAND_PRESETS: readonly DvBandPreset[] = [
  { name: '2M AMATEUR 144-148', label: '2M 144-148', startHz: 144_000_000, endHz: 147_987_500, stepHz: 12_500 },
  { name: 'VHF BUSINESS 150-158', label: 'VHF BUS 150-158', startHz: 150_007_500, endHz: 157_995_000, stepHz: 12_500 },
  { name: 'VHF PUBLIC 158-174', label: 'VHF PUB 158-174', startHz: 158_007_500, endHz: 173_995_000, stepHz: 12_500 },
  { name: '70CM AMATEUR 430-450', label: '70CM 430-450', startHz: 430_000_000, endHz: 449_987_500, stepHz: 12_500 },
  { name: 'UHF BUSINESS 450-470', label: 'UHF BUS 450-470', startHz: 450_000_000, endHz: 469_987_500, stepHz: 12_500 },
  { name: '800 MHZ 806-824', label: '800 806-824', startHz: 806_012_500, endHz: 823_987_500, stepHz: 12_500 },
  { name: 'VHF GOV 136-144', label: 'VHF GOV 136-144', startHz: 136_000_000, endHz: 143_987_500, stepHz: 12_500 },
  { name: '220 MHZ 222-225', label: '220 222-225', startHz: 222_000_000, endHz: 224_987_500, stepHz: 12_500 },
  { name: '900 MHZ 896-901', label: '900 896-901', startHz: 896_012_500, endHz: 900_987_500, stepHz: 12_500 },
] as const;

export const DV_HISTORY_CAPACITY = 8;
export const DV_SCAN_HITS_PAGE = 4;
export const DV_SYSTEMS_PAGE = 4;

export function dvChannelCount(preset: DvBandPreset): number {
  return Math.floor((preset.endHz - preset.startHz) / preset.stepHz) + 1;
}

export const DV_EVIDENCE_ORDER: readonly DvEvidence[] = [
  'none',
  'energy',
  'candidate',
  'sync',
  'integrity_valid',
  'identity_valid',
];

export function dvEvidenceRank(evidence: DvEvidence): number {
  const idx = DV_EVIDENCE_ORDER.indexOf(evidence);
  return idx < 0 ? 0 : idx;
}

// Mirrors digital_voice_dashboard_model.cpp: trusted_identity()
export function dvTrustedIdentity(evidence: DvEvidence): boolean {
  return evidence === 'identity_valid';
}

// Compile-time product truth matrix verbatim from digital_voice_dashboard_model.cpp:integration_name()
export function dvIntegrationName(protocol: DvProtocol): string {
  switch (protocol) {
    case 'p25_phase1':
      return 'NATIVE RECEIVE / VOICE';
    case 'p25_phase2':
      return 'PARTIAL / NO VOICE';
    case 'dmr':
      return 'IQ METADATA / RF UNVERIFIED';
    case 'dstar':
      return 'HOST HEADER / NO IQ FRONTEND';
    case 'ysf':
      return 'HOST FICH / NO IQ FRONTEND';
    case 'nxdn48':
    case 'nxdn96':
      return 'IQ RAN ONLY / RF UNVERIFIED';
    default:
      return 'NO VERIFIED PROTOCOL';
  }
}

export function dvProtocolLabel(protocol: DvProtocol): string {
  switch (protocol) {
    case 'dmr':
      return 'DMR';
    case 'nxdn48':
      return 'NXDN48';
    case 'nxdn96':
      return 'NXDN96';
    case 'p25_phase1':
      return 'P25 PH1';
    case 'p25_phase2':
      return 'P25 PH2';
    case 'dstar':
      return 'D-STAR';
    case 'ysf':
      return 'YSF';
    default:
      return 'UNKNOWN';
  }
}

export function dvModulationLabel(protocol: DvProtocol): string {
  switch (protocol) {
    case 'dmr':
    case 'nxdn48':
    case 'nxdn96':
      return '4FSK';
    case 'p25_phase1':
    case 'ysf':
      return 'C4FM';
    case 'p25_phase2':
      return 'HDQPSK';
    case 'dstar':
      return 'GMSK';
    default:
      return '--';
  }
}

export function dvEvidenceLabel(evidence: DvEvidence): string {
  switch (evidence) {
    case 'identity_valid':
      return 'IDENTITY VERIFIED';
    case 'integrity_valid':
      return 'INTEGRITY VALID';
    case 'sync':
      return 'SYNC ACQUIRED';
    case 'candidate':
      return 'CANDIDATE';
    case 'energy':
      return 'RF ENERGY';
    default:
      return 'NONE';
  }
}

export function dvVoicePhaseLabel(phase: DvVoicePhase): string {
  switch (phase) {
    case 'listening':
      return 'LISTENING';
    case 'acquiring':
      return 'ACQUIRING VOICE';
    case 'buffering':
      return 'BUFFERING';
    case 'decoding':
      return 'DECODING SPEECH';
    case 'silence_frame':
      return 'SILENCE FRAME';
    case 'degraded':
      return 'DEGRADED AUDIO';
    case 'call_ended':
      return 'CALL ENDED';
    case 'protected_voice':
      return 'PROTECTED VOICE';
    case 'privacy_unknown':
      return 'PRIVACY UNKNOWN';
    case 'muted':
      return 'AUDIO MUTED';
    default:
      return 'AUDIO UNAVAILABLE';
  }
}

export function dvScanStageLabel(stage: DvScanStage): string {
  switch (stage) {
    case 'ready':
      return 'READY';
    case 'scanning':
      return 'SCANNING';
    case 'candidate':
      return 'PROTOCOL CANDIDATE';
    case 'sync':
      return 'SYNC ACQUIRED';
    case 'integrity':
      return 'INTEGRITY VALIDATED';
    case 'identity':
      return 'IDENTITY VERIFIED';
    case 'hold':
      return 'HOLD';
    case 'paused':
      return 'PAUSED';
    case 'error':
      return 'ERROR';
    default:
      return 'SCANNER NOT CONNECTED';
  }
}

export function dvAreaCode(
  protocol: DvProtocol,
  colourCode: number,
  colourCodeValid: boolean,
  ran: number,
  ranValid: boolean,
): string {
  if (protocol === 'dmr' && colourCodeValid) return `CC${colourCode}`;
  if ((protocol === 'nxdn48' || protocol === 'nxdn96') && ranValid) return `RAN ${ran}`;
  return '--';
}

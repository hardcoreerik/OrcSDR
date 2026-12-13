import React, { useMemo, useState } from 'react';
import {
  Activity,
  AlertTriangle,
  CheckCircle2,
  Compass,
  Headphones,
  History,
  Home as HomeIcon,
  Layers,
  Lock,
  Radio,
  Search,
  Settings,
  ShieldAlert,
  SlidersHorizontal,
  Volume2,
  VolumeX,
} from 'lucide-react';
import type {
  ConnectionMode,
  DashboardId,
  DigitalVoicePreviewState,
  FirmwareStatus,
} from '../types/orcsdr';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';
import {
  DV_BAND_PRESETS,
  DV_EVIDENCE_ORDER,
  dvAreaCode,
  dvChannelCount,
  dvEvidenceLabel,
  dvEvidenceRank,
  dvIntegrationName,
  dvModulationLabel,
  dvProtocolLabel,
  dvScanStageLabel,
  dvTrustedIdentity,
  dvVoicePhaseLabel,
  type DvProtocol,
} from '../utils/dvBandplan';

interface DigitalVoiceDashboardPageProps {
  status: FirmwareStatus | null;
  dv: DigitalVoicePreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onPreviewAction: (action: string, payload?: Record<string, unknown>) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

// Exact 7-tab order from apps/orcsdr-tab5/ui/digital_voice_dashboard.cpp:17
type DvTab = 'discover' | 'scan' | 'live' | 'last_heard' | 'systems' | 'signal' | 'setup';
type LivePopup = 'none' | 'audio' | 'filter' | 'tune' | 'options';

const TABS: { id: DvTab; label: string; icon: React.ComponentType<{ className?: string }> }[] = [
  { id: 'discover', label: 'DISCOVER', icon: Compass },
  { id: 'scan', label: 'SCAN', icon: Search },
  { id: 'live', label: 'LIVE', icon: Radio },
  { id: 'last_heard', label: 'LAST HEARD', icon: History },
  { id: 'systems', label: 'SYSTEMS', icon: Layers },
  { id: 'signal', label: 'SIGNAL', icon: Activity },
  { id: 'setup', label: 'SETUP', icon: Settings },
];

const TRUTH_PROTOCOLS: DvProtocol[] = [
  'p25_phase1',
  'p25_phase2',
  'dmr',
  'nxdn48',
  'nxdn96',
  'dstar',
  'ysf',
];

function fmtMhz4(hz: number): string {
  if (!Number.isFinite(hz) || hz <= 0) return '---.----';
  return (hz / 1_000_000).toFixed(4);
}

function privacyLabel(code: 0 | 1 | 2): { text: string; cls: string } {
  if (code === 1) return { text: 'CLEAR', cls: 'text-emerald-300 border-emerald-500/40 bg-emerald-500/10' };
  if (code === 2) return { text: 'PROTECTED', cls: 'text-rose-300 border-rose-500/40 bg-rose-500/10' };
  return { text: 'UNKNOWN', cls: 'text-amber-300 border-amber-500/40 bg-amber-500/10' };
}

function roleFlagsText(flags: number): string {
  const parts: string[] = [];
  if (flags & 1) parts.push('CTRL');
  if (flags & 2) parts.push('VOICE');
  if (flags & 4) parts.push('DATA');
  return parts.length > 0 ? parts.join(' + ') : 'UNSPECIFIED';
}

export const DigitalVoiceDashboardPage: React.FC<DigitalVoiceDashboardPageProps> = ({
  status,
  dv,
  connectionMode,
  binsRef,
  onPreviewAction,
  onNavigate,
}) => {
  const [activeTab, setActiveTab] = useState<DvTab>('live');
  const [popup, setPopup] = useState<LivePopup>('none');
  const [selectedHitIdx, setSelectedHitIdx] = useState(0);
  const [selectedSysIdx, setSelectedSysIdx] = useState(0);

  const isHardware = connectionMode === 'hardware';
  const isDisconnected = connectionMode === 'disconnected';
  const demoActive = connectionMode === 'simulated' && Boolean(dv?.demo_mode);

  const freqHz = demoActive && dv?.has_frequency ? dv.frequency_hz : (status?.frequency_hz ?? 0);
  const protocol: DvProtocol = demoActive && dv ? dv.protocol : 'unknown';
  const evidence = demoActive && dv ? dv.evidence : 'none';
  const trusted = dvTrustedIdentity(evidence);
  const evidenceRank = dvEvidenceRank(evidence);
  const density = demoActive && dv ? dv.density : 'discovery_first';

  const selectedBandCount = useMemo(() => {
    if (!demoActive || !dv) return 0;
    let count = 0;
    for (let i = 0; i < DV_BAND_PRESETS.length; i++) {
      if ((dv.band_mask >> i) & 1) count += 1;
    }
    return count;
  }, [demoActive, dv]);

  const selectedHit = demoActive && dv ? (dv.scan_hits[selectedHitIdx] ?? dv.scan_hits[0] ?? null) : null;
  const selectedSys =
    demoActive && dv ? (dv.observed_systems[selectedSysIdx] ?? dv.observed_systems[0] ?? null) : null;

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      {/* Native Context Header (digital_voice_dashboard.cpp:context) */}
      <div className="rounded-lg border border-[#00bfff]/55 bg-black px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-md border border-teal-500/40 bg-teal-500/15 text-teal-300">
              <Radio className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-slate-100">
                  DIGITAL VOICE · DMR / NXDN
                </h1>
                <span className="rounded border border-cyan-500/40 bg-cyan-500/10 px-1.5 py-0.5 font-mono text-[10px] font-semibold text-cyan-200">
                  RECEIVE ONLY
                </span>
                <span className="rounded border border-teal-500/40 bg-teal-500/10 px-1.5 py-0.5 font-mono text-[10px] font-semibold text-teal-200">
                  BRANCH: feature/dmr-digital-voice-foundation
                </span>
                {demoActive && (
                  <span className="rounded border border-amber-500/50 bg-amber-500/15 px-1.5 py-0.5 font-mono text-[10px] font-semibold text-amber-200">
                    SIMULATED DEMO
                  </span>
                )}
              </div>
              <p className="text-xs text-slate-400">
                Scan, monitor, discover, and follow DMR Tier II/III &amp; NXDN signals · Distinct from P25 Radio
              </p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2 font-mono text-[11px]">
            {connectionMode === 'simulated' && dv && (
              <>
                <select
                  aria-label="Digital Voice preview scenario"
                  value={dv.demo_scenario}
                  onChange={(e) => void onPreviewAction('set_scenario', { value: e.target.value })}
                  className="rounded border border-[#00bfff]/55 bg-black px-2.5 py-1.5 text-[11px] text-slate-200"
                >
                  <option value="dmr_clear">Sim: DMR Clear Speech (TS1)</option>
                  <option value="dmr_protected">Sim: DMR Protected Voice (Muted)</option>
                  <option value="nxdn_ran">Sim: NXDN48 Type-C RAN Only</option>
                  <option value="scanning">Sim: Active Band Scan</option>
                  <option value="disconnected">Sim: Disconnected / Empty</option>
                </select>
                <button
                  type="button"
                  onClick={() => void onPreviewAction('toggle_density')}
                  className="rounded border border-emerald-500/40 bg-emerald-500/10 px-2.5 py-1.5 font-semibold text-emerald-200"
                >
                  {density === 'discovery_first' ? 'DISCOVERY FIRST' : 'ANALYSIS FIRST'}
                </button>
              </>
            )}
            <button
              type="button"
              onClick={() => onNavigate('home')}
              className="flex items-center gap-1.5 rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 text-slate-300 hover:border-slate-500"
            >
              <HomeIcon className="h-3.5 w-3.5" />
              HOME
            </button>
          </div>
        </div>

        {/* Truthful Hardware / Branch Status Banner */}
        {(isHardware || isDisconnected || !demoActive) && (
          <div className="mt-3 flex items-start gap-2.5 rounded border border-amber-500/35 bg-amber-500/10 px-3 py-2 text-xs text-amber-100">
            <AlertTriangle className="mt-0.5 h-4 w-4 shrink-0 text-amber-300" />
            <div>
              <span className="font-mono font-semibold uppercase">
                {isDisconnected
                  ? 'Receiver disconnected'
                  : isHardware
                  ? 'Live hardware · Digital Voice HTTP API not yet integrated'
                  : 'Preview simulator disabled'}
              </span>
              <span className="text-amber-100/90">
                {' '}
                — Native Digital Voice lives on GitHub branch{' '}
                <code className="font-mono">feature/dmr-digital-voice-foundation</code> and is not yet
                listed in <code className="font-mono">web_command.hpp</code> or exposed via{' '}
                <code className="font-mono">/api/dashboard/digital_voice</code>. No synthetic DMR/NXDN
                traffic is substituted here; live 64-bin <code className="font-mono">/api/spectrum</code>{' '}
                remains available on the LIVE tab.
              </span>
            </div>
          </div>
        )}
      </div>

      {/* TAB 1: DISCOVER */}
      {activeTab === 'discover' && (
        <div className="grid grid-cols-1 gap-4 lg:grid-cols-12">
          <div className="space-y-4 rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-7">
            <div className="flex items-center justify-between">
              <h2 className="font-mono text-xs font-bold tracking-wider text-teal-300 uppercase">
                WIDEBAND DIGITAL VOICE DISCOVERY
              </h2>
              <span className="font-mono text-[11px] text-slate-400">
                {demoActive && dv ? `${(dv.discover_wideband_sps / 1e6).toFixed(2)} MS/s SWEEP` : 'UNAVAILABLE'}
              </span>
            </div>
            <p className="text-xs text-slate-300">
              Sweeps selected bands from <code className="font-mono">dv_bandplan.hpp</code> to locate
              active DMR Tier II / Tier III control &amp; voice channels and NXDN carriers without claiming
              unverified occupancy.
            </p>

            <div className="rounded border border-[#00bfff]/55 bg-black p-3 font-mono text-xs">
              <div className="flex items-center justify-between text-slate-300">
                <span>DISCOVERY PROGRESS</span>
                <span>
                  {demoActive && dv
                    ? dv.discover_running
                      ? `SWEEPING · ${dv.discover_progress_pct}%`
                      : `READY · ${dv.discover_progress_pct}%`
                    : 'RECEIVER DISCONNECTED'}
                </span>
              </div>
              <div className="mt-2 h-2.5 w-full overflow-hidden rounded bg-black">
                <div
                  className="h-full bg-teal-400 transition-all"
                  style={{ width: `${demoActive && dv ? dv.discover_progress_pct : 0}%` }}
                />
              </div>
              <div className="mt-2 flex flex-wrap items-center justify-between gap-2 text-[11px] text-slate-400">
                <span>ACTIVE BANDS: {selectedBandCount} / {DV_BAND_PRESETS.length}</span>
                <span>VERIFIED SYSTEMS: {demoActive && dv ? dv.observed_systems.length : 0}</span>
              </div>
            </div>

            <div className="flex flex-wrap gap-2">
              <button
                type="button"
                disabled={!demoActive}
                onClick={() =>
                  void onPreviewAction(dv?.discover_running ? 'stop_discover' : 'start_discover')
                }
                className="rounded border border-teal-500/50 bg-teal-500/15 px-4 py-2 font-mono text-xs font-bold text-teal-100 hover:bg-teal-500/25 disabled:opacity-40"
              >
                {dv?.discover_running ? 'STOP DISCOVERY' : 'START WIDEBAND DISCOVERY'}
              </button>
              <button
                type="button"
                onClick={() => setActiveTab('setup')}
                className="rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs text-slate-200 hover:border-slate-500"
              >
                EDIT MY BANDS ({selectedBandCount})
              </button>
              <button
                type="button"
                onClick={() => setActiveTab('scan')}
                className="rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs text-slate-200 hover:border-slate-500"
              >
                OPEN SCANNER
              </button>
            </div>
          </div>

          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-5">
            <h2 className="font-mono text-xs font-bold tracking-wider text-slate-200 uppercase">
              DISCOVERY CANDIDATES ({demoActive && dv ? dv.scan_hits.length : 0})
            </h2>
            <div className="mt-3 space-y-2">
              {demoActive && dv && dv.scan_hits.length > 0 ? (
                dv.scan_hits.map((hit, idx) => (
                  <div
                    key={`${hit.frequency_hz}-${idx}`}
                    className="rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs"
                  >
                    <div className="flex items-center justify-between">
                      <span className="font-bold text-slate-100">{fmtMhz4(hit.frequency_hz)} MHz</span>
                      <span className="rounded border border-teal-500/40 bg-teal-500/10 px-1.5 py-0.5 text-[10px] text-teal-200">
                        {dvProtocolLabel(hit.protocol)} · {dvAreaCode(hit.protocol, hit.colour_code, hit.colour_code_valid, hit.ran, hit.ran_valid)}
                      </span>
                    </div>
                    <div className="mt-1 flex items-center justify-between text-[11px] text-slate-400">
                      <span>{dvEvidenceLabel(hit.evidence)}</span>
                      <span>SEEN {hit.seen_count}× {hit.is_new ? '· NEW' : ''}</span>
                    </div>
                  </div>
                ))
              ) : (
                <div className="rounded border border-[#00bfff]/55 bg-black p-4 text-center font-mono text-xs text-slate-500">
                  No discovery candidates available.
                </div>
              )}
            </div>
          </div>
        </div>
      )}

      {/* TAB 2: SCAN */}
      {activeTab === 'scan' && (
        <div className="grid grid-cols-1 gap-4 lg:grid-cols-12">
          <div className="space-y-4 rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-6">
            <div className="flex items-center justify-between">
              <div>
                <div className="font-mono text-[10px] text-slate-400 uppercase">SCAN STAGE</div>
                <div className="font-mono text-lg font-bold text-teal-300">
                  {demoActive && dv ? dvScanStageLabel(dv.scan.stage) : 'SCANNER NOT CONNECTED'}
                </div>
              </div>
              <div className="text-right font-mono">
                <div className="text-xl font-bold text-slate-100">
                  {demoActive && dv ? `${fmtMhz4(dv.scan.current_frequency_hz)} MHz` : '---.---- MHz'}
                </div>
                <div className="text-[11px] text-slate-400">
                  {demoActive && dv ? dv.scan.plan_name : 'NO SCAN PLAN'}
                </div>
              </div>
            </div>

            {/* Evidence Ladder (digital_voice_scan_view.cpp:draw_ladder) */}
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="mb-2 font-mono text-[10px] text-slate-400 uppercase">
                EVIDENCE LADDER (INTEGRITY-GATED)
              </div>
              <div className="grid grid-cols-3 gap-1.5 sm:grid-cols-6">
                {DV_EVIDENCE_ORDER.map((step, idx) => {
                  const reached = demoActive && idx <= evidenceRank && evidenceRank > 0;
                  return (
                    <div
                      key={step}
                      className={`rounded border px-1.5 py-1 text-center font-mono text-[10px] font-semibold ${
                        reached
                          ? 'border-emerald-500/60 bg-emerald-500/15 text-emerald-200'
                          : 'border-[#00bfff]/55 bg-black text-slate-500'
                      }`}
                    >
                      {step.replace('_valid', '').toUpperCase()}
                    </div>
                  );
                })}
              </div>
            </div>

            {/* Progress & Counters */}
            <div className="grid grid-cols-2 gap-2 font-mono text-xs sm:grid-cols-4">
              <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                <div className="text-[10px] text-slate-500">PROGRESS</div>
                <div className="font-bold text-slate-200">
                  {demoActive && dv ? `${dv.scan.visited} / ${dv.scan.planned}` : '—'}
                </div>
              </div>
              <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                <div className="text-[10px] text-slate-500">VALIDATED</div>
                <div className="font-bold text-emerald-300">
                  {demoActive && dv ? dv.scan.validated : 0}
                </div>
              </div>
              <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                <div className="text-[10px] text-slate-500">CANDIDATES</div>
                <div className="font-bold text-amber-300">
                  {demoActive && dv ? dv.scan.candidates : 0}
                </div>
              </div>
              <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                <div className="text-[10px] text-slate-500">SAVED CH</div>
                <div className="font-bold text-cyan-300">
                  {demoActive && dv ? `${dv.scan.saved_channels}/${dv.scan.saved_capacity}` : '0/32'}
                </div>
              </div>
            </div>

            {/* Native Scan Control Row */}
            <div className="flex flex-wrap gap-2 font-mono text-xs">
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('toggle_scan')}
                className="rounded border border-teal-500/50 bg-teal-500/15 px-3 py-1.5 font-bold text-teal-100 disabled:opacity-40"
              >
                {dv?.scan.phase === 'scanning' || dv?.scan.phase === 'holding' ? 'STOP SCAN' : 'START SCAN'}
              </button>
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('toggle_hold')}
                className={`rounded border px-3 py-1.5 font-semibold disabled:opacity-40 ${
                  dv?.scan.phase === 'holding'
                    ? 'border-amber-400 bg-amber-500/20 text-amber-100'
                    : 'border-[#00bfff]/55 bg-black text-slate-200'
                }`}
              >
                {dv?.scan.phase === 'holding' ? 'RELEASE' : 'HOLD'}
              </button>
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('skip')}
                className="rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 text-slate-200 disabled:opacity-40"
              >
                SKIP
              </button>
              <button
                type="button"
                disabled={!demoActive || !selectedHit || selectedHit.saved || dvEvidenceRank(selectedHit.evidence) < dvEvidenceRank('integrity_valid')}
                onClick={() => selectedHit && void onPreviewAction('save_channel', { value: selectedHit.frequency_hz })}
                className="rounded border border-cyan-500/40 bg-cyan-500/10 px-3 py-1.5 text-cyan-200 disabled:opacity-40"
              >
                {selectedHit?.saved ? 'SAVED' : 'SAVE CH'}
              </button>
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('plan_prev')}
                className="rounded border border-[#00bfff]/55 bg-black px-2.5 py-1.5 text-slate-300 disabled:opacity-40"
              >
                &lt; PLAN
              </button>
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('plan_next')}
                className="rounded border border-[#00bfff]/55 bg-black px-2.5 py-1.5 text-slate-300 disabled:opacity-40"
              >
                PLAN &gt;
              </button>
            </div>
          </div>

          <div className="space-y-4 rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-6">
            <h2 className="font-mono text-xs font-bold tracking-wider text-slate-200 uppercase">
              DISCOVERED SIGNALS ({demoActive && dv ? dv.scan_hits.length : 0} / 4 PAGE)
            </h2>
            <div className="space-y-1.5">
              {demoActive && dv && dv.scan_hits.length > 0 ? (
                dv.scan_hits.map((hit, idx) => (
                  <button
                    key={`${hit.frequency_hz}-${idx}`}
                    type="button"
                    onClick={() => setSelectedHitIdx(idx)}
                    className={`w-full rounded border px-3 py-2 text-left font-mono text-xs transition ${
                      selectedHitIdx === idx
                        ? 'border-teal-400 bg-teal-500/15 text-slate-50'
                        : 'border-[#00bfff]/55 bg-black text-slate-300 hover:border-[#00bfff]/55'
                    }`}
                  >
                    <div className="flex items-center justify-between">
                      <span className="font-bold">{fmtMhz4(hit.frequency_hz)} MHz</span>
                      <span className="text-[11px] text-teal-300">
                        {dvProtocolLabel(hit.protocol)} · {dvAreaCode(hit.protocol, hit.colour_code, hit.colour_code_valid, hit.ran, hit.ran_valid)}
                        {hit.timeslot_valid ? ` · TS${hit.timeslot}` : ''}
                      </span>
                    </div>
                    <div className="mt-1 flex items-center justify-between text-[10px] text-slate-400">
                      <span>{dvEvidenceLabel(hit.evidence)}</span>
                      <span>
                        {hit.last_time || 'TIME UNKNOWN'} · {hit.seen_count}× {hit.saved ? '· SAVED' : ''}
                      </span>
                    </div>
                  </button>
                ))
              ) : (
                <div className="rounded border border-[#00bfff]/55 bg-black p-4 text-center font-mono text-xs text-slate-500">
                  No signals discovered.
                </div>
              )}
            </div>

            {selectedHit && (
              <div className="rounded border border-[#00bfff]/55 bg-black p-3 font-mono text-xs">
                <div className="mb-1.5 text-[10px] font-bold text-slate-400 uppercase">SIGNAL DETAILS</div>
                <div className="grid grid-cols-2 gap-x-4 gap-y-1 text-[11px]">
                  <span className="text-slate-500">PROTOCOL</span>
                  <span className="text-slate-200">{dvProtocolLabel(selectedHit.protocol)}</span>
                  <span className="text-slate-500">EVIDENCE</span>
                  <span className="text-emerald-300">{dvEvidenceLabel(selectedHit.evidence)}</span>
                  <span className="text-slate-500">SOURCE ID</span>
                  <span className="text-slate-200">
                    {dvTrustedIdentity(selectedHit.evidence) && selectedHit.has_source
                      ? selectedHit.source_id
                      : 'UNKNOWN'}
                  </span>
                  <span className="text-slate-500">DEST / TG</span>
                  <span className="text-slate-200">
                    {dvTrustedIdentity(selectedHit.evidence) && selectedHit.has_destination
                      ? `${selectedHit.group_call ? 'TG ' : ''}${selectedHit.destination_id}`
                      : 'UNKNOWN'}
                  </span>
                  <span className="text-slate-500">FIRST / LAST</span>
                  <span className="text-slate-300">
                    {selectedHit.first_time || '—'} / {selectedHit.last_time || '—'}
                  </span>
                </div>
              </div>
            )}
          </div>
        </div>
      )}

      {/* TAB 3: LIVE MONITOR (digital_voice_live_monitor.hpp) */}
      {activeTab === 'live' && (
        <div className="grid grid-cols-1 gap-4 lg:grid-cols-12">
          {/* Left column: Listening / Call Identity + Voice Audio + Live Spectrum */}
          <div className="space-y-4 lg:col-span-7">
            <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
              <div className="flex flex-wrap items-start justify-between gap-3">
                <div>
                  <div className="flex items-center gap-2 font-mono text-[10px] text-slate-400 uppercase">
                    <span>{dv?.follow_active ? 'FOLLOWING SYSTEM' : 'LIVE MONITOR'}</span>
                    <span>·</span>
                    <span className="text-teal-300">{dvProtocolLabel(protocol)}</span>
                    <span>·</span>
                    <span>{dvEvidenceLabel(evidence)}</span>
                  </div>
                  <div className="mt-1 font-mono text-3xl font-bold tracking-tight text-slate-100">
                    {freqHz > 0 ? `${fmtMhz4(freqHz)} MHz` : '---.---- MHz'}
                  </div>
                </div>
                <div className="flex flex-wrap gap-1.5 font-mono text-xs">
                  {protocol === 'dmr' && (
                    <>
                      <span className="rounded border border-emerald-500/40 bg-emerald-500/10 px-2 py-1 text-emerald-200">
                        CC {dv?.colour_code_valid ? dv.colour_code : 'UNKNOWN'}
                      </span>
                      <span className="rounded border border-cyan-500/40 bg-cyan-500/10 px-2 py-1 text-cyan-200">
                        {dv?.timeslot_valid && (dv.timeslot === 1 || dv.timeslot === 2)
                          ? `TS${dv.timeslot}`
                          : 'TS UNKNOWN'}
                      </span>
                    </>
                  )}
                  {(protocol === 'nxdn48' || protocol === 'nxdn96') && (
                    <span className="rounded border border-cyan-500/40 bg-cyan-500/10 px-2 py-1 text-cyan-200">
                      RAN {dv?.ran_valid && evidenceRank >= dvEvidenceRank('integrity_valid') ? dv.ran : 'UNKNOWN'}
                    </span>
                  )}
                </div>
              </div>

              {/* Strict Trusted-Identity Call Block */}
              <div className="mt-3 grid grid-cols-3 gap-2 rounded border border-[#00bfff]/55 bg-black p-3 font-mono text-xs">
                <div>
                  <div className="text-[10px] text-slate-500">SOURCE</div>
                  <div className={`mt-0.5 text-sm font-bold ${trusted && dv?.has_source ? 'text-emerald-300' : 'text-amber-300'}`}>
                    {trusted && dv?.has_source ? dv.source_id : 'UNKNOWN'}
                  </div>
                </div>
                <div>
                  <div className="text-[10px] text-slate-500">
                    {trusted && dv?.has_destination ? (dv.group_call ? 'TALKGROUP' : 'DESTINATION') : 'DEST / TG'}
                  </div>
                  <div className={`mt-0.5 text-sm font-bold ${trusted && dv?.has_destination ? 'text-emerald-300' : 'text-amber-300'}`}>
                    {trusted && dv?.has_destination ? dv.destination_id : 'UNKNOWN'}
                  </div>
                </div>
                <div>
                  <div className="text-[10px] text-slate-500">CALL TYPE</div>
                  <div className="mt-0.5 text-sm font-bold text-slate-200">
                    {!trusted || !dv?.has_destination
                      ? 'UNKNOWN'
                      : dv.group_call
                      ? 'GROUP'
                      : 'PRIVATE'}
                  </div>
                </div>
              </div>

              {/* Voice Audio Panel (dv_voice_service.hpp) */}
              <div className="mt-3 rounded border border-[#00bfff]/55 bg-black p-3 font-mono text-xs">
                <div className="flex flex-wrap items-center justify-between gap-2">
                  <div className="flex items-center gap-2">
                    {demoActive && dv?.voice.phase === 'protected_voice' ? (
                      <Lock className="h-4 w-4 text-rose-400" />
                    ) : demoActive && dv?.voice.listen === 'mute' ? (
                      <VolumeX className="h-4 w-4 text-amber-300" />
                    ) : (
                      <Headphones className="h-4 w-4 text-emerald-300" />
                    )}
                    <span className="font-bold text-slate-200">
                      VOICE AUDIO · {demoActive && dv ? dvVoicePhaseLabel(dv.voice.phase) : 'AUDIO UNAVAILABLE'}
                    </span>
                  </div>
                  <div className="flex gap-1">
                    {(['automatic', 'ts1', 'ts2', 'mute'] as const).map((m) => (
                      <button
                        key={m}
                        type="button"
                        disabled={!demoActive || !dv?.voice.available}
                        onClick={() => void onPreviewAction('set_listen', { value: m })}
                        className={`rounded border px-2 py-0.5 text-[10px] font-bold uppercase disabled:opacity-40 ${
                          demoActive && dv?.voice.listen === m
                            ? 'border-teal-400 bg-teal-500/20 text-teal-100'
                            : 'border-[#00bfff]/55 bg-black text-slate-400'
                        }`}
                      >
                        {m === 'automatic' ? 'AUTO' : m}
                      </button>
                    ))}
                  </div>
                </div>

                {demoActive && dv?.voice.phase === 'protected_voice' && (
                  <div className="mt-2 flex items-center gap-2 rounded border border-rose-500/40 bg-rose-500/10 px-2.5 py-1.5 text-[11px] text-rose-200">
                    <ShieldAlert className="h-3.5 w-3.5 shrink-0" />
                    Protected / encrypted DMR voice detected — audio muted honestly (never deciphered).
                  </div>
                )}

                <div className="mt-2.5 flex flex-wrap items-center justify-between gap-3 text-[11px]">
                  <div className="flex items-center gap-1.5">
                    <span className="text-slate-500">LVL</span>
                    <div className="flex gap-0.5">
                      {Array.from({ length: 8 }, (_, idx) => (
                        <div
                          key={idx}
                          className={`h-3 w-2 rounded-xs ${
                            demoActive && dv && idx < dv.voice.level
                              ? idx >= 6
                                ? 'bg-amber-400'
                                : 'bg-emerald-400'
                              : 'bg-slate-800'
                          }`}
                        />
                      ))}
                    </div>
                  </div>
                  <div className="flex items-center gap-2">
                    <span className={`rounded border px-1.5 py-0.5 text-[10px] ${privacyLabel(demoActive && dv ? dv.voice.privacy_ts1 : 0).cls}`}>
                      TS1 {privacyLabel(demoActive && dv ? dv.voice.privacy_ts1 : 0).text}
                    </span>
                    <span className={`rounded border px-1.5 py-0.5 text-[10px] ${privacyLabel(demoActive && dv ? dv.voice.privacy_ts2 : 0).cls}`}>
                      TS2 {privacyLabel(demoActive && dv ? dv.voice.privacy_ts2 : 0).text}
                    </span>
                  </div>
                  <span className="text-slate-400">
                    SPEECH {demoActive && dv ? dv.voice.speech_frames : 0} · ERR{' '}
                    {demoActive && dv ? dv.voice.error_frames : 0} · BUF{' '}
                    {demoActive && dv ? `${dv.voice.buffered_ms}ms` : '—'}
                  </span>
                </div>
              </div>
            </div>

            {/* Live Spectrum / Waterfall */}
            <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
              <div className="mb-2 flex items-center justify-between font-mono text-xs text-slate-400">
                <span>SPECTRUM / WATERFALL (64-BIN /api/spectrum)</span>
                <span>12.5 kHz DIGITAL VOICE CHANNEL</span>
              </div>
              <SpectrumWaterfall
                binsRef={binsRef}
                frequencyHz={freqHz || 451_912_500}
                spanHz={status?.span_hz ?? 480_000}
                filterBandwidthHz={12_500}
                graphicsEnabled={Boolean((demoActive ? dv?.receiver === 'receiving' : status?.receiving) && !isDisconnected)}
              />
            </div>
          </div>

          {/* Right column: Signal Diagnostics + Decoder Status + Receiver Controls + Docked Popups */}
          <div className="space-y-4 lg:col-span-5">
            <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono text-xs">
              <div className="font-bold text-slate-200 uppercase">SIGNAL DIAGNOSTICS</div>
              <div className="mt-2.5 grid grid-cols-2 gap-2">
                <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                  <div className="text-[10px] text-slate-500">MODULATION</div>
                  <div className="font-bold text-emerald-300">
                    {demoActive && evidenceRank >= dvEvidenceRank('integrity_valid')
                      ? dvModulationLabel(protocol)
                      : '--'}
                  </div>
                </div>
                <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                  <div className="text-[10px] text-slate-500">RELATIVE LEVEL</div>
                  <div className="font-bold text-slate-200">
                    {demoActive && dv ? `${dv.signal_dbfs.toFixed(1)} dBFS` : '-- dBFS'}
                  </div>
                </div>
                <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                  <div className="text-[10px] text-slate-500">EST. SNR</div>
                  <div className="font-bold text-slate-200">
                    {demoActive && dv ? `${dv.snr_db.toFixed(1)} dB` : '-- dB'}
                  </div>
                </div>
                <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                  <div className="text-[10px] text-slate-500">FREQ OFFSET</div>
                  <div className="font-bold text-slate-200">
                    {demoActive && dv ? `${dv.freq_offset_hz >= 0 ? '+' : ''}${dv.freq_offset_hz} Hz` : '-- Hz'}
                  </div>
                </div>
              </div>
            </div>

            <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono text-xs">
              <div className="font-bold text-slate-200 uppercase">DECODER STATUS</div>
              <div className="mt-2 space-y-1.5 text-[11px]">
                <div className="flex justify-between">
                  <span className="text-slate-500">INTEGRATION STATUS</span>
                  <span className="text-teal-300">{dvIntegrationName(protocol)}</span>
                </div>
                <div className="flex justify-between">
                  <span className="text-slate-500">ORIGIN</span>
                  <span className="text-amber-300 uppercase">
                    {demoActive && dv ? dv.origin.replace('_', ' ') : 'UNAVAILABLE'}
                  </span>
                </div>
                <div className="flex justify-between">
                  <span className="text-slate-500">SYNC / INTEGRITY / CRC ERR</span>
                  <span className="text-slate-200">
                    {demoActive && dv
                      ? `${dv.sync_count} / ${dv.integrity_frames} / ${dv.crc_failures}`
                      : '—'}
                  </span>
                </div>
              </div>
            </div>

            {/* Native Receiver Controls + 4 Popups (digital_voice_live_monitor.hpp:234-276) */}
            <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono text-xs">
              <div className="font-bold text-slate-200 uppercase">RECEIVER CONTROLS</div>
              <div className="mt-2.5 grid grid-cols-3 gap-2">
                {dv?.follow_active ? (
                  <button
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('unfollow')}
                    className="rounded border border-amber-400 bg-amber-500/20 py-2 font-bold text-amber-100 disabled:opacity-40"
                  >
                    UNFOLLOW
                  </button>
                ) : (
                  <button
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('toggle_hold')}
                    className={`rounded border py-2 font-bold disabled:opacity-40 ${
                      dv?.scan.phase === 'holding'
                        ? 'border-amber-400 bg-amber-500/20 text-amber-100'
                        : 'border-[#00bfff]/55 bg-black text-slate-200'
                    }`}
                  >
                    {dv?.scan.phase === 'holding' ? 'RELEASE' : 'HOLD'}
                  </button>
                )}
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('skip')}
                  className="rounded border border-[#00bfff]/55 bg-black py-2 font-bold text-slate-200 disabled:opacity-40"
                >
                  SKIP
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('toggle_save_speech')}
                  className={`rounded border py-2 font-bold disabled:opacity-40 ${
                    dv?.save_speech
                      ? 'border-rose-400 bg-rose-500/20 text-rose-100'
                      : 'border-[#00bfff]/55 bg-black text-slate-300'
                  }`}
                >
                  {dv?.save_speech ? 'REC [ON]' : 'REC [OFF]'}
                </button>
              </div>

              <div className="mt-2 grid grid-cols-4 gap-1.5">
                {(['audio', 'filter', 'tune', 'options'] as const).map((p) => (
                  <button
                    key={p}
                    type="button"
                    onClick={() => setPopup((prev) => (prev === p ? 'none' : p))}
                    className={`rounded border py-1.5 text-[11px] font-semibold uppercase ${
                      popup === p
                        ? 'border-teal-400 bg-teal-500/20 text-teal-100'
                        : 'border-[#00bfff]/55 bg-black text-slate-300 hover:border-slate-500'
                    }`}
                  >
                    {p}
                  </button>
                ))}
              </div>

              {popup !== 'none' && (
                <div className="mt-3 rounded border border-teal-500/40 bg-black p-3">
                  <div className="mb-2 flex items-center justify-between">
                    <span className="font-bold text-teal-300 uppercase">{popup} POPUP</span>
                    <button
                      type="button"
                      onClick={() => setPopup('none')}
                      className="rounded border border-[#00bfff]/55 px-2 py-0.5 text-[10px] text-slate-300"
                    >
                      CLOSE
                    </button>
                  </div>
                  {popup === 'audio' && (
                    <div className="grid grid-cols-2 gap-2">
                      {(['automatic', 'ts1', 'ts2', 'mute'] as const).map((mode) => (
                        <button
                          key={mode}
                          type="button"
                          disabled={!demoActive || !dv?.voice.available}
                          onClick={() => void onPreviewAction('set_listen', { value: mode })}
                          className={`rounded border py-2 font-bold uppercase disabled:opacity-40 ${
                            dv?.voice.listen === mode
                              ? 'border-teal-400 bg-teal-500/20 text-teal-100'
                              : 'border-[#00bfff]/55 bg-black text-slate-300'
                          }`}
                        >
                          {mode === 'automatic' ? 'AUTO' : mode === 'ts1' ? 'SLOT 1' : mode === 'ts2' ? 'SLOT 2' : 'MUTE'}
                        </button>
                      ))}
                    </div>
                  )}
                  {popup === 'filter' && (
                    <button
                      type="button"
                      disabled={!demoActive}
                      onClick={() => void onPreviewAction('toggle_monitor_filter')}
                      className="w-full rounded border border-[#00bfff]/55 bg-black py-2 font-semibold text-slate-200 disabled:opacity-40"
                    >
                      MONITOR: {dv?.monitor_selected ? 'SELECTED BANDS ONLY' : 'ALL BANDS'}
                    </button>
                  )}
                  {popup === 'tune' && (
                    <div className="space-y-2">
                      <div className="grid grid-cols-2 gap-2">
                        <button
                          type="button"
                          disabled={!demoActive}
                          onClick={() => void onPreviewAction('plan_prev')}
                          className="rounded border border-[#00bfff]/55 bg-black py-1.5 text-slate-200 disabled:opacity-40"
                        >
                          &lt; PLAN
                        </button>
                        <button
                          type="button"
                          disabled={!demoActive}
                          onClick={() => void onPreviewAction('plan_next')}
                          className="rounded border border-[#00bfff]/55 bg-black py-1.5 text-slate-200 disabled:opacity-40"
                        >
                          PLAN &gt;
                        </button>
                      </div>
                      <button
                        type="button"
                        disabled={!demoActive}
                        onClick={() => void onPreviewAction('toggle_scan')}
                        className="w-full rounded border border-teal-500/40 bg-teal-500/15 py-1.5 font-bold text-teal-100 disabled:opacity-40"
                      >
                        {dv?.scan.phase === 'scanning' ? 'STOP SCAN' : 'START SCAN'}
                      </button>
                    </div>
                  )}
                  {popup === 'options' && (
                    <div className="space-y-2">
                      <button
                        type="button"
                        disabled={!demoActive}
                        onClick={() => void onPreviewAction('toggle_save_log')}
                        className="w-full rounded border border-[#00bfff]/55 bg-black py-1.5 text-slate-200 disabled:opacity-40"
                      >
                        LOG DATA: {dv?.save_log ? 'ON' : 'OFF'}
                      </button>
                      <button
                        type="button"
                        disabled={!demoActive}
                        onClick={() => void onPreviewAction('toggle_density')}
                        className="w-full rounded border border-[#00bfff]/55 bg-black py-1.5 text-slate-200 disabled:opacity-40"
                      >
                        DENSITY: {density === 'discovery_first' ? 'DISCOVERY FIRST' : 'ANALYSIS FIRST'}
                      </button>
                    </div>
                  )}
                </div>
              )}
            </div>
          </div>
        </div>
      )}

      {/* TAB 4: LAST HEARD */}
      {activeTab === 'last_heard' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono">
          <div className="flex items-center justify-between text-xs">
            <span className="font-bold text-slate-200 uppercase">
              LAST HEARD (BOUNDED 8-ROW SNAPSHOT · RECEIVER CLOCK ONLY)
            </span>
            <span className="text-slate-400">
              {demoActive && dv ? `${dv.history.length} ENTRIES` : '0 ENTRIES'}
            </span>
          </div>
          <div className="mt-3 overflow-x-auto">
            <table className="w-full text-left text-xs">
              <thead className="border-b border-[#00bfff]/55 text-[10px] text-slate-500 uppercase">
                <tr>
                  <th className="py-2 pr-3">UTC TIME</th>
                  <th className="py-2 pr-3">FREQ (MHz)</th>
                  <th className="py-2 pr-3">PROTO</th>
                  <th className="py-2 pr-3">AREA / TS</th>
                  <th className="py-2 pr-3">SOURCE</th>
                  <th className="py-2 pr-3">DEST / TG</th>
                  <th className="py-2 pr-3">EVIDENCE</th>
                  <th className="py-2">ORIGIN</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-[#00bfff]/30/70">
                {demoActive && dv && dv.history.length > 0 ? (
                  dv.history.map((h, idx) => {
                    const idOk = dvTrustedIdentity(h.evidence);
                    return (
                      <tr key={`${h.frequency_hz}-${idx}`} className="text-slate-200">
                        <td className="py-2 pr-3 text-slate-400">{h.has_time && h.time_utc ? h.time_utc : '—'}</td>
                        <td className="py-2 pr-3 font-semibold">{fmtMhz4(h.frequency_hz)}</td>
                        <td className="py-2 pr-3 text-teal-300">{dvProtocolLabel(h.protocol)}</td>
                        <td className="py-2 pr-3">
                          {dvAreaCode(h.protocol, h.colour_code, h.colour_code_valid, h.ran, h.ran_valid)}
                          {h.timeslot_valid ? ` · TS${h.timeslot}` : ''}
                        </td>
                        <td className="py-2 pr-3">{idOk && h.has_source ? h.source_id : 'UNKNOWN'}</td>
                        <td className="py-2 pr-3">
                          {idOk && h.has_destination
                            ? `${h.group_call ? 'TG ' : ''}${h.destination_id}`
                            : 'UNKNOWN'}
                        </td>
                        <td className="py-2 pr-3 text-[11px] text-emerald-300">{dvEvidenceLabel(h.evidence)}</td>
                        <td className="py-2 text-[10px] text-amber-300 uppercase">{h.origin}</td>
                      </tr>
                    );
                  })
                ) : (
                  <tr>
                    <td colSpan={8} className="py-6 text-center text-slate-500">
                      No received digital voice events.
                    </td>
                  </tr>
                )}
              </tbody>
            </table>
          </div>
        </div>
      )}

      {/* TAB 5: SYSTEMS */}
      {activeTab === 'systems' && (
        <div className="grid grid-cols-1 gap-4 lg:grid-cols-12">
          <div className="space-y-2 rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-6">
            <h2 className="font-mono text-xs font-bold tracking-wider text-slate-200 uppercase">
              OBSERVED SYSTEMS (DMR TIER II/III &amp; NXDN · MAX 4 PAGE)
            </h2>
            {demoActive && dv && dv.observed_systems.length > 0 ? (
              dv.observed_systems.map((sys, idx) => (
                <button
                  key={`${sys.frequency_hz}-${idx}`}
                  type="button"
                  onClick={() => setSelectedSysIdx(idx)}
                  className={`w-full rounded border px-3 py-2.5 text-left font-mono text-xs transition ${
                    selectedSysIdx === idx
                      ? 'border-teal-400 bg-teal-500/15 text-slate-50'
                      : 'border-[#00bfff]/55 bg-black text-slate-300 hover:border-[#00bfff]/55'
                  }`}
                >
                  <div className="flex items-center justify-between gap-2">
                    <span className="font-bold">
                      {fmtMhz4(sys.frequency_hz)} MHz · {dvProtocolLabel(sys.protocol)}
                    </span>
                    <div className="flex items-center gap-1.5">
                      {sys.suspected_ghost && (
                        <span className="rounded border border-amber-500/50 bg-amber-500/15 px-1.5 py-0.5 text-[10px] text-amber-200">
                          SUSPECTED GHOST
                        </span>
                      )}
                      <span className="text-teal-300">
                        {dvAreaCode(sys.protocol, sys.colour_code, sys.colour_code_valid, sys.ran, sys.ran_valid)}
                      </span>
                    </div>
                  </div>
                  <div className="mt-1 flex items-center justify-between text-[11px] text-slate-400">
                    <span>
                      {roleFlagsText(sys.role_flags)}
                      {sys.has_sys ? ` · NET ${sys.net_id} SITE ${sys.site_id}` : ''}
                    </span>
                    <span>HEARD {sys.heard_count}×</span>
                  </div>
                </button>
              ))
            ) : (
              <div className="rounded border border-[#00bfff]/55 bg-black p-4 text-center font-mono text-xs text-slate-500">
                No observed systems.
              </div>
            )}
          </div>

          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono text-xs lg:col-span-6">
            <div className="flex items-center justify-between">
              <h2 className="font-bold text-slate-200 uppercase">SYSTEM FACTS</h2>
              {selectedSys && demoActive && (
                <button
                  type="button"
                  onClick={async () => {
                    await onPreviewAction('follow_system', { value: selectedSysIdx });
                    setActiveTab('live');
                  }}
                  className="rounded border border-teal-400 bg-teal-500/20 px-3 py-1 font-bold text-teal-100 hover:bg-teal-500/30"
                >
                  FOLLOW ON LIVE
                </button>
              )}
            </div>
            {selectedSys ? (
              <div className="mt-3 space-y-2">
                <div className="grid grid-cols-2 gap-2 rounded border border-[#00bfff]/55 bg-black p-3 text-[11px]">
                  <span className="text-slate-500">PRIMARY FREQ</span>
                  <span className="text-slate-100">{fmtMhz4(selectedSys.frequency_hz)} MHz</span>
                  <span className="text-slate-500">EVIDENCE</span>
                  <span className="text-emerald-300">{dvEvidenceLabel(selectedSys.evidence)}</span>
                  <span className="text-slate-500">SLOTS SEEN</span>
                  <span className="text-slate-200">
                    {selectedSys.protocol === 'dmr'
                      ? [selectedSys.slots_seen & 1 ? 'TS1' : null, selectedSys.slots_seen & 2 ? 'TS2' : null]
                          .filter(Boolean)
                          .join(' + ') || 'NONE'
                      : 'N/A'}
                  </span>
                  <span className="text-slate-500">GROUPED SITES</span>
                  <span className="text-slate-200">
                    {selectedSys.group_site_hz.map((f) => fmtMhz4(f)).join(', ') || '—'}
                  </span>
                  <span className="text-slate-500">TOP TALKGROUPS</span>
                  <span className="text-cyan-300">
                    {selectedSys.top_talkgroups.length > 0 ? selectedSys.top_talkgroups.join(', ') : 'UNKNOWN'}
                  </span>
                  <span className="text-slate-500">TOP SUBSCRIBERS</span>
                  <span className="text-slate-200">
                    {selectedSys.top_subscribers.length > 0 ? selectedSys.top_subscribers.join(', ') : 'UNKNOWN'}
                  </span>
                </div>
              </div>
            ) : (
              <div className="mt-4 text-slate-500">Select an observed system to inspect.</div>
            )}
          </div>
        </div>
      )}

      {/* TAB 6: SIGNAL & COMPILE-TIME PRODUCT TRUTH MATRIX */}
      {activeTab === 'signal' && (
        <div className="grid grid-cols-1 gap-4 lg:grid-cols-12 font-mono text-xs">
          <div className="space-y-3 rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-5">
            <h2 className="font-bold text-slate-200 uppercase">DECODER INTEGRITY COUNTERS</h2>
            <div className="grid grid-cols-2 gap-2">
              {[
                ['SYNC EVENTS', demoActive && dv ? String(dv.sync_count) : '—'],
                ['INTEGRITY FRAMES', demoActive && dv ? String(dv.integrity_frames) : '—'],
                ['FEC CORRECTIONS', demoActive && dv ? String(dv.fec_corrected) : '—'],
                ['CRC FAILURES', demoActive && dv ? String(dv.crc_failures) : '—'],
                ['IQ DISCONTINUITY', demoActive && dv ? String(dv.iq_drops) : '—'],
                ['NXDN CAC CRC OK', demoActive && dv?.nxdn_cac_metrics_valid ? String(dv.nxdn_cac_crc_valid) : 'N/A'],
              ].map(([label, val]) => (
                <div key={label} className="rounded border border-[#00bfff]/55 bg-black p-2.5">
                  <div className="text-[10px] text-slate-500">{label}</div>
                  <div className="mt-0.5 text-sm font-bold text-slate-100">{val}</div>
                </div>
              ))}
            </div>
          </div>

          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-7">
            <div className="flex items-center justify-between">
              <h2 className="font-bold text-slate-200 uppercase">
                NATIVE PRODUCT TRUTH MATRIX (digital_voice_dashboard_model.cpp)
              </h2>
              <CheckCircle2 className="h-4 w-4 text-teal-400" />
            </div>
            <p className="mt-1 font-sans text-xs text-slate-400">
              Compile-time integration scope from <code className="font-mono">feature/dmr-digital-voice-foundation</code>{' '}
              — never inferred from demo fixtures.
            </p>
            <div className="mt-3 space-y-1.5">
              {TRUTH_PROTOCOLS.map((p) => (
                <div
                  key={p}
                  className="flex items-center justify-between rounded border border-[#00bfff]/55 bg-black px-3 py-2"
                >
                  <span className="font-bold text-slate-200">{dvProtocolLabel(p)}</span>
                  <span
                    className={`text-[11px] ${
                      p === 'p25_phase1'
                        ? 'text-emerald-300'
                        : p === 'dmr' || p === 'nxdn48' || p === 'nxdn96'
                        ? 'text-teal-300'
                        : 'text-amber-300'
                    }`}
                  >
                    {dvIntegrationName(p)}
                  </span>
                </div>
              ))}
            </div>
          </div>
        </div>
      )}

      {/* TAB 7: SETUP (digital_voice_dashboard.cpp:setup + dv_bandplan.hpp) */}
      {activeTab === 'setup' && (
        <div className="grid grid-cols-1 gap-4 lg:grid-cols-12 font-mono text-xs">
          <div className="space-y-3 rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-5">
            <div className="flex items-center gap-2 font-bold text-slate-200 uppercase">
              <SlidersHorizontal className="h-4 w-4 text-teal-300" />
              RECEIVE CONTROLS
            </div>
            <div className="space-y-2 text-[11px]">
              <div className="flex justify-between rounded border border-[#00bfff]/55 bg-black px-3 py-2">
                <span className="text-slate-500">FREQUENCY OWNER</span>
                <span className="text-slate-200">EXTERNAL RECEIVER OWNER</span>
              </div>
              <div className="flex justify-between rounded border border-[#00bfff]/55 bg-black px-3 py-2">
                <span className="text-slate-500">AUDIO ENGINE</span>
                <span className="text-teal-300">dv_voice_service (BLOCKS NFM STATIC)</span>
              </div>
            </div>
            <div className="grid grid-cols-2 gap-2">
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('toggle_density')}
                className="rounded border border-[#00bfff]/55 bg-black py-2 font-semibold text-slate-200 disabled:opacity-40"
              >
                {density === 'discovery_first' ? 'DENSITY: DISCOVERY' : 'DENSITY: ANALYSIS'}
              </button>
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('toggle_save_speech')}
                className={`rounded border py-2 font-semibold disabled:opacity-40 ${
                  dv?.save_speech
                    ? 'border-emerald-400 bg-emerald-500/15 text-emerald-200'
                    : 'border-[#00bfff]/55 bg-black text-slate-300'
                }`}
              >
                SAVE SPEECH: {dv?.save_speech ? 'ON' : 'OFF'}
              </button>
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('toggle_save_iq')}
                className={`rounded border py-2 font-semibold disabled:opacity-40 ${
                  dv?.save_iq
                    ? 'border-amber-400 bg-amber-500/15 text-amber-200'
                    : 'border-[#00bfff]/55 bg-black text-slate-300'
                }`}
              >
                SAVE IQ: {dv?.save_iq ? 'ON' : 'OFF'}
              </button>
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('toggle_save_log')}
                className={`rounded border py-2 font-semibold disabled:opacity-40 ${
                  dv?.save_log
                    ? 'border-cyan-400 bg-cyan-500/15 text-cyan-200'
                    : 'border-[#00bfff]/55 bg-black text-slate-300'
                }`}
              >
                SAVE LOG: {dv?.save_log ? 'ON' : 'OFF'}
              </button>
            </div>
          </div>

          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-7">
            <div className="flex items-center justify-between">
              <h2 className="font-bold text-slate-200 uppercase">
                SCAN BANDS (MY BANDS · dv_bandplan.hpp)
              </h2>
              <span className="text-slate-400">12.5 kHz RASTER · {selectedBandCount} SELECTED</span>
            </div>
            <div className="mt-3 grid grid-cols-1 gap-2 sm:grid-cols-3">
              {DV_BAND_PRESETS.map((preset, idx) => {
                const enabled = demoActive && dv ? Boolean((dv.band_mask >> idx) & 1) : false;
                return (
                  <button
                    key={preset.name}
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('toggle_band', { value: idx })}
                    className={`rounded border p-2.5 text-left transition disabled:opacity-40 ${
                      enabled
                        ? 'border-teal-400 bg-teal-500/15 text-teal-100'
                        : 'border-[#00bfff]/55 bg-black text-slate-400 hover:border-[#00bfff]/55'
                    }`}
                  >
                    <div className="font-bold">{preset.label}</div>
                    <div className="mt-0.5 text-[10px] opacity-80">
                      {dvChannelCount(preset)} ch · {(preset.startHz / 1e6).toFixed(4)}–{(preset.endHz / 1e6).toFixed(4)}
                    </div>
                  </button>
                );
              })}
            </div>
          </div>
        </div>
      )}

      {/* Native 7-Tab Bottom Bar (digital_voice_dashboard.cpp:17) */}
      <nav
        aria-label="Digital Voice tabs"
        className="grid grid-cols-4 gap-1.5 rounded-lg border border-[#00bfff]/55 bg-black p-2 sm:grid-cols-7"
      >
        {TABS.map((tab) => {
          const Icon = tab.icon;
          const active = activeTab === tab.id;
          return (
            <button
              key={tab.id}
              type="button"
              onClick={() => setActiveTab(tab.id)}
              className={`flex items-center justify-center gap-1.5 rounded border px-2 py-2.5 font-mono text-[11px] font-bold transition ${
                active
                  ? 'border-teal-400 bg-teal-500/20 text-teal-100'
                  : 'border-[#00bfff]/55 bg-black text-slate-400 hover:border-[#00bfff]/55 hover:text-slate-200'
              }`}
            >
              <Icon className="h-3.5 w-3.5 shrink-0" />
              <span className="truncate">{tab.label}</span>
            </button>
          );
        })}
      </nav>
    </div>
  );
};

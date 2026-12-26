import React, { useState } from 'react';
import {
  Activity,
  AlertCircle,
  ChevronLeft,
  ChevronRight,
  Compass,
  Home as HomeIcon,
  Lock,
  Pause,
  Plane,
  Play,
  ShieldAlert,
  SkipForward,
  Sliders,
} from 'lucide-react';
import type {
  AirbandPreviewState,
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
} from '../types/orcsdr';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';
import {
  AIRBAND_GUARD_HZ,
  AIRBAND_MAX_HZ,
  AIRBAND_MIN_HZ,
  AIRBAND_RADIUS_OPTIONS_NM,
  airbandFilterBandwidthHz,
  airbandScanStateLabel,
  airbandSpacingLabel,
  type AirbandSpacing,
} from '../utils/airbandPolicy';

interface AirbandDashboardPageProps {
  status: FirmwareStatus | null;
  airband: AirbandPreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewAction: (action: string, payload?: Record<string, unknown>) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

type AirbandTab = 'listen' | 'scan' | 'airports' | 'activity' | 'setup' | 'scope';

export const AirbandDashboardPage: React.FC<AirbandDashboardPageProps> = ({
  status,
  airband,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onPreviewAction,
  onNavigate,
}) => {
  const [activeTab, setActiveTab] = useState<AirbandTab>('listen');
  const isSimulated = connectionMode === 'simulated' && airband !== null;
  const isDisconnected = connectionMode === 'disconnected';
  const demoActive = isSimulated && airband.demo_mode;

  const freqHz = demoActive ? airband.frequency_hz : status?.frequency_hz ?? AIRBAND_GUARD_HZ;
  const spacing: AirbandSpacing = demoActive ? airband.spacing : '25khz';
  const filterHz = demoActive ? airband.filter_bandwidth_hz : airbandFilterBandwidthHz(spacing);
  const scanState = demoActive ? airband.scan_state : 'off';
  const receiving = demoActive ? airband.receiving : status?.receiving ?? false;
  const signalDbfs = demoActive ? airband.signal_dbfs : status?.signal_dbfs ?? -90;
  const matchedBank = demoActive
    ? airband.bank.find((b) => Math.abs(b.frequency_hz - freqHz) <= 1000) ?? null
    : null;

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      {/* Header matching apps/orcsdr-tab5/ui/airband_dashboard.hpp 6 tabs */}
      <div className="rounded-lg border border-[#00bfff]/55 bg-black px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-md border border-sky-500/40 bg-sky-500/15 text-sky-300">
              <Plane className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-slate-100">AIRBAND</h1>
                <span className="rounded border border-sky-500/40 bg-sky-500/10 px-2 py-0.5 font-mono text-[10px] font-bold text-sky-300">
                  118.000 – 136.975 MHz AM
                </span>
                <span className="rounded border border-[#00bfff]/55 bg-black px-2 py-0.5 font-mono text-[10px] text-slate-300">
                  {airbandSpacingLabel(spacing)} · GUARD 121.500
                </span>
                {isSimulated && (
                  <span className="rounded border border-amber-500/40 bg-amber-500/10 px-2 py-0.5 font-mono text-[10px] font-semibold text-amber-300">
                    {demoActive ? 'SIMULATED PREVIEW' : 'DEMO OFF (ISOLATED)'}
                  </span>
                )}
              </div>
              <p className="mt-0.5 text-xs text-slate-400">
                VHF civil aviation AM voice scanner with exact 25 / 8.33 kHz ICAO raster, 121.500 MHz priority guard, airport bank & activity log (airband_dashboard.hpp).
              </p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={() => void onFirmwareAction('open=airband')}
              disabled={isDisconnected}
              className="rounded border border-cyan-500/40 bg-cyan-500/10 px-3 py-1.5 font-mono text-[11px] font-semibold text-cyan-200 hover:bg-cyan-500/20 disabled:opacity-40"
            >
              OPEN AIRBAND ON DEVICE
            </button>
            <button
              type="button"
              onClick={() => onNavigate('home')}
              className="flex items-center gap-1.5 rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 font-mono text-[11px] text-slate-300 hover:border-slate-500"
            >
              <HomeIcon className="h-3.5 w-3.5" />
              HOME
            </button>
          </div>
        </div>

        {/* 6 Native Tabs: LISTEN | SCAN | AIRPORTS | ACTIVITY | SETUP | SCOPE */}
        <div className="mt-3 flex flex-wrap items-center justify-between gap-2 border-t border-[#00bfff]/55 pt-3">
          <div className="flex flex-wrap gap-1.5">
            {(
              [
                ['listen', 'LISTEN'],
                ['scan', 'SCAN'],
                ['airports', 'AIRPORTS'],
                ['activity', 'ACTIVITY'],
                ['setup', 'SETUP'],
                ['scope', 'SCOPE'],
              ] as Array<[AirbandTab, string]>
            ).map(([tab, label]) => (
              <button
                key={tab}
                type="button"
                onClick={() => setActiveTab(tab)}
                className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold transition ${
                  activeTab === tab
                    ? 'border-sky-400/70 bg-sky-500/15 text-sky-200'
                    : 'border-[#00bfff]/55 bg-black text-slate-400 hover:border-[#00bfff]/55 hover:text-slate-200'
                }`}
              >
                {label}
              </button>
            ))}
          </div>

          {isSimulated && (
            <div className="flex flex-wrap items-center gap-1.5">
              <span className="font-mono text-[10px] text-slate-500">PREVIEW:</span>
              {(['active', 'empty', 'no_location', 'disconnected'] as const).map((sc) => (
                <button
                  key={sc}
                  type="button"
                  onClick={() => void onPreviewAction('set_scenario', { value: sc })}
                  className={`rounded border px-2 py-1 font-mono text-[10px] uppercase ${
                    airband.demo_scenario === sc
                      ? 'border-sky-400/60 bg-sky-500/15 text-sky-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  {sc.replace('_', ' ')}
                </button>
              ))}
            </div>
          )}
        </div>
      </div>

      {connectionMode === 'hardware' && (
        <div className="flex items-start gap-2.5 rounded-lg border border-cyan-500/30 bg-cyan-500/10 px-4 py-2.5 text-xs text-cyan-100">
          <AlertCircle className="mt-0.5 h-4 w-4 shrink-0 text-cyan-300" />
          <div>
            <strong>Hardware Mode Contract:</strong> <code className="font-mono">open=airband</code>, audio controls, and 64-bin spectrum are verified on Tab5. Airband scanner controls (scan/hold/skip, 25/8.33 kHz spacing, squelch, airport catalog from <code className="font-mono">/orcsdr/data/aviation.idx</code>) await firmware HTTP endpoints and remain disabled on real hardware so generic <code className="font-mono">tune=</code> cannot leave <code className="font-mono">RtlBand::airband</code>.
          </div>
        </div>
      )}

      {/* LISTEN TAB */}
      {activeTab === 'listen' && (
        <div className="grid grid-cols-1 gap-4 lg:grid-cols-12">
          <div className="space-y-4 lg:col-span-8">
            <div className="rounded-lg border border-[#00bfff]/55 bg-black p-5">
              <div className="flex flex-wrap items-start justify-between gap-4">
                <div>
                  <div className="flex items-center gap-2 font-mono text-[11px] text-slate-400">
                    <span>VHF AVIATION AM</span>
                    <span className="rounded border border-sky-500/40 bg-sky-500/10 px-1.5 py-0.5 text-sky-300">
                      {airbandScanStateLabel(scanState)}
                    </span>
                    <span className="rounded border border-[#00bfff]/55 bg-black px-1.5 py-0.5 text-slate-300">
                      IF {(filterHz / 1000).toFixed(0)} kHz
                    </span>
                  </div>
                  <div className="mt-1 flex items-baseline gap-2">
                    <span className="orc-pixel text-3xl sm:text-4xl font-bold tracking-tight text-[#6bff00]">
                      {(freqHz / 1_000_000).toFixed(3)}
                    </span>
                    <span className="font-mono text-base text-slate-400">MHz</span>
                  </div>
                  <div className="mt-1 font-mono text-xs text-sky-300">
                    {matchedBank
                      ? `${matchedBank.label} · ${matchedBank.airport_name} (${matchedBank.service.toUpperCase()})`
                      : freqHz === AIRBAND_GUARD_HZ
                      ? '121.500 EMERGENCY / GUARD'
                      : 'Manual AM Aviation Channel'}
                  </div>
                </div>

                <div className="min-w-[200px] rounded border border-[#00bfff]/55 bg-black p-3 font-mono text-xs">
                  <div className="flex justify-between text-slate-400">
                    <span>RELATIVE LEVEL</span>
                    <span className="font-bold text-slate-100">
                      {receiving ? `${signalDbfs.toFixed(1)} dBFS` : '-- dBFS'}
                    </span>
                  </div>
                  <div className="mt-1.5 flex justify-between text-[11px]">
                    <span className="text-slate-400">SQUELCH</span>
                    <span className={demoActive && airband.squelch_open ? 'text-emerald-300' : 'text-slate-400'}>
                      {demoActive ? (airband.squelch_open ? `OPEN (${airband.squelch_db} dB)` : `CLOSED (${airband.squelch_db} dB)`) : 'N/A'}
                    </span>
                  </div>
                </div>
              </div>

              <div className="mt-5 flex flex-wrap items-center gap-2 border-t border-[#00bfff]/55 pt-4">
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('step', { value: -1 })}
                  className="flex items-center gap-1 rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs font-semibold text-slate-200 disabled:opacity-40"
                >
                  <ChevronLeft className="h-4 w-4" />
                  -{airbandSpacingLabel(spacing)}
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('step', { value: 1 })}
                  className="flex items-center gap-1 rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs font-semibold text-slate-200 disabled:opacity-40"
                >
                  +{airbandSpacingLabel(spacing)}
                  <ChevronRight className="h-4 w-4" />
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('tune_hz', { value: AIRBAND_GUARD_HZ })}
                  className="flex items-center gap-1.5 rounded border border-rose-500/40 bg-rose-500/10 px-3 py-2 font-mono text-xs font-bold text-rose-200 disabled:opacity-40"
                >
                  <ShieldAlert className="h-3.5 w-3.5" />
                  121.500 GUARD
                </button>
                <div className="ml-auto flex items-center gap-1.5">
                  <button
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('toggle_scan')}
                    className="flex items-center gap-1.5 rounded border border-emerald-500/40 bg-emerald-500/10 px-3 py-2 font-mono text-xs font-semibold text-emerald-200 disabled:opacity-40"
                  >
                    {scanState === 'off' ? <Play className="h-3.5 w-3.5" /> : <Pause className="h-3.5 w-3.5" />}
                    {scanState === 'off' ? 'SCAN' : 'STOP'}
                  </button>
                  <button
                    type="button"
                    disabled={!demoActive || scanState === 'off'}
                    onClick={() => void onPreviewAction('hold')}
                    className="rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs text-slate-200 disabled:opacity-40"
                  >
                    {scanState === 'held' ? 'RESUME' : 'HOLD'}
                  </button>
                  <button
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('skip')}
                    className="flex items-center gap-1 rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs text-slate-200 disabled:opacity-40"
                  >
                    <SkipForward className="h-3.5 w-3.5" />
                    SKIP
                  </button>
                </div>
              </div>
            </div>
          </div>

          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-4">
            <div className="flex items-center justify-between font-mono text-xs font-bold text-slate-200">
              <span>ACTIVE SCAN BANK</span>
              <span className="text-[10px] text-slate-400">
                {demoActive ? `${airband.bank.length} / 32` : 'N/A'}
              </span>
            </div>
            <div className="mt-3 space-y-1.5 max-h-[300px] overflow-y-auto pr-1">
              {demoActive && airband.bank.length > 0 ? (
                airband.bank.map((entry) => (
                  <button
                    key={entry.frequency_hz}
                    type="button"
                    onClick={() => void onPreviewAction('tune_hz', { value: entry.frequency_hz })}
                    className={`w-full rounded border px-2.5 py-2 text-left font-mono text-xs ${
                      entry.frequency_hz === freqHz
                        ? 'border-sky-400 bg-sky-500/15 text-slate-50'
                        : 'border-[#00bfff]/55 bg-black text-slate-300 hover:border-[#00bfff]/55'
                    }`}
                  >
                    <div className="flex justify-between">
                      <span className="font-bold">{entry.label}</span>
                      <span className="text-sky-300">{(entry.frequency_hz / 1_000_000).toFixed(3)}</span>
                    </div>
                  </button>
                ))
              ) : (
                <div className="rounded border border-[#00bfff]/55 bg-black p-4 text-center font-mono text-xs text-slate-400">
                  No airport bank loaded.
                </div>
              )}
            </div>
          </div>
        </div>
      )}

      {/* SCAN TAB */}
      {activeTab === 'scan' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-4">
          <div className="grid grid-cols-1 gap-4 md:grid-cols-3">
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="font-mono text-[10px] text-slate-400">SCAN SOURCE</div>
              <div className="mt-2 flex gap-2">
                {(['airport_bank', 'full_band'] as const).map((src) => (
                  <button
                    key={src}
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('set_scan_source', { value: src })}
                    className={`flex-1 rounded border px-2.5 py-2 font-mono text-xs font-semibold disabled:opacity-40 ${
                      demoActive && airband.scan_source === src
                        ? 'border-sky-400 bg-sky-500/15 text-sky-200'
                        : 'border-[#00bfff]/55 bg-black text-slate-400'
                    }`}
                  >
                    {src === 'airport_bank' ? 'AIRPORT BANK' : 'FULL BAND'}
                  </button>
                ))}
              </div>
            </div>
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="font-mono text-[10px] text-slate-400">CHANNEL RASTER</div>
              <div className="mt-2 flex gap-2">
                {(['25khz', '833khz'] as const).map((sp) => (
                  <button
                    key={sp}
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('set_spacing', { value: sp })}
                    className={`flex-1 rounded border px-2.5 py-2 font-mono text-xs font-semibold disabled:opacity-40 ${
                      spacing === sp
                        ? 'border-sky-400 bg-sky-500/15 text-sky-200'
                        : 'border-[#00bfff]/55 bg-black text-slate-400'
                    }`}
                  >
                    {airbandSpacingLabel(sp)}
                  </button>
                ))}
              </div>
            </div>
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="font-mono text-[10px] text-slate-400">PRIORITY GUARD & SQUELCH</div>
              <div className="mt-2 flex items-center gap-2">
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('toggle_guard')}
                  className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold disabled:opacity-40 ${
                    demoActive && airband.priority_guard
                      ? 'border-rose-400/60 bg-rose-500/15 text-rose-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  121.5 PRI {demoActive && airband.priority_guard ? 'ON' : 'OFF'}
                </button>
                <input
                  type="range"
                  min={0}
                  max={30}
                  value={demoActive ? airband.squelch_db : 8}
                  disabled={!demoActive}
                  onChange={(e) => void onPreviewAction('set_squelch', { value: Number(e.target.value) })}
                  className="h-1.5 flex-1 accent-sky-400 disabled:opacity-40"
                />
                <span className="font-mono text-xs text-slate-200">{demoActive ? `${airband.squelch_db} dB` : '--'}</span>
              </div>
            </div>
          </div>
        </div>
      )}

      {/* AIRPORTS TAB (honestly enforces airband_catalog.hpp:108 no_location guard) */}
      {activeTab === 'airports' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-3">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <div className="flex items-center gap-2 font-mono text-xs font-bold text-slate-200">
              <Compass className="h-4 w-4 text-sky-300" />
              OFFLINE AIRPORT CATALOG (/orcsdr/data/aviation.idx · MAX 32)
            </div>
            <div className="flex items-center gap-1.5">
              <span className="font-mono text-[10px] text-slate-400">RADIUS:</span>
              {AIRBAND_RADIUS_OPTIONS_NM.map((nm) => (
                <button
                  key={nm}
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('set_radius', { value: nm })}
                  className={`rounded border px-2 py-0.5 font-mono text-[10px] disabled:opacity-40 ${
                    demoActive && airband.radius_nm === nm
                      ? 'border-sky-400 bg-sky-500/15 text-sky-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  {nm === 0 ? 'ALL' : `${nm} NM`}
                </button>
              ))}
            </div>
          </div>

          {demoActive && !airband.location_configured ? (
            <div className="rounded border border-amber-500/40 bg-amber-500/10 p-4 text-xs text-amber-200">
              <strong>Receiver Location Not Configured (LoadResult::no_location):</strong> Per <code className="font-mono">airband_catalog.hpp:108</code>, airport-aware labels are disabled until a receiver location is configured so an arbitrary national/global record is never mislabeled as local RF identity.
            </div>
          ) : demoActive && airband.bank.length > 0 ? (
            <div className="overflow-x-auto">
              <table className="w-full text-left font-mono text-xs">
                <thead className="border-b border-[#00bfff]/55 text-[10px] text-slate-400">
                  <tr>
                    <th className="px-3 py-2">IDENT</th>
                    <th className="px-3 py-2">AIRPORT / LABEL</th>
                    <th className="px-3 py-2">SERVICE</th>
                    <th className="px-3 py-2">FREQ (MHz)</th>
                    <th className="px-3 py-2">DIST</th>
                    <th className="px-3 py-2 text-right">LOCKOUT</th>
                  </tr>
                </thead>
                <tbody className="divide-y divide-[#00bfff]/30/70">
                  {airband.bank.map((entry) => (
                    <tr key={entry.frequency_hz} className="hover:bg-black/50">
                      <td className="px-3 py-2 font-bold text-sky-300">{entry.airport_ident}</td>
                      <td className="px-3 py-2 text-slate-200">{entry.label}</td>
                      <td className="px-3 py-2 uppercase text-slate-400">{entry.service}</td>
                      <td className="px-3 py-2 text-cyan-300">{(entry.frequency_hz / 1_000_000).toFixed(3)}</td>
                      <td className="px-3 py-2 text-slate-400">{entry.distance_nm > 0 ? `${entry.distance_nm.toFixed(1)} NM` : '—'}</td>
                      <td className="px-3 py-2 text-right">
                        <button
                          type="button"
                          onClick={() => void onPreviewAction('toggle_lockout', { value: entry.frequency_hz })}
                          className={`rounded border p-1 ${
                            entry.locked_out
                              ? 'border-rose-500/50 bg-rose-500/15 text-rose-300'
                              : 'border-[#00bfff]/55 bg-black text-slate-400'
                          }`}
                        >
                          <Lock className="h-3.5 w-3.5" />
                        </button>
                      </td>
                    </tr>
                  ))}
                </tbody>
              </table>
            </div>
          ) : (
            <div className="rounded border border-[#00bfff]/55 bg-black p-6 text-center font-mono text-xs text-slate-400">
              No airport catalog entries available.
            </div>
          )}
        </div>
      )}

      {/* ACTIVITY TAB */}
      {activeTab === 'activity' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
          <div className="flex items-center justify-between">
            <div className="flex items-center gap-2 font-mono text-xs font-bold text-slate-200">
              <Activity className="h-4 w-4 text-sky-300" />
              AVIATION ACTIVITY LOG (MAX 32 · airband_scanner.hpp)
            </div>
            <button
              type="button"
              disabled={!demoActive || airband.activity.length === 0}
              onClick={() => void onPreviewAction('clear_activity')}
              className="rounded border border-[#00bfff]/55 bg-black px-2.5 py-1 font-mono text-[11px] text-slate-300 disabled:opacity-40"
            >
              CLEAR
            </button>
          </div>
          {demoActive && airband.activity.length > 0 ? (
            <div className="mt-3 space-y-1.5">
              {airband.activity.map((item, idx) => (
                <div
                  key={`${item.frequency_hz}-${idx}`}
                  className="flex flex-wrap items-center justify-between gap-2 rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs"
                >
                  <span className="font-bold text-sky-300">{(item.frequency_hz / 1_000_000).toFixed(3)} MHz</span>
                  <span className="text-slate-200">{item.label}</span>
                  <span className="text-slate-400">{(item.duration_ms / 1000).toFixed(1)} s</span>
                  <span className="text-emerald-300">+{item.peak_snr_db.toFixed(1)} dB</span>
                </div>
              ))}
            </div>
          ) : (
            <div className="mt-4 rounded border border-[#00bfff]/55 bg-black p-6 text-center font-mono text-xs text-slate-400">
              No aviation voice transmissions logged.
            </div>
          )}
        </div>
      )}

      {/* SETUP TAB */}
      {activeTab === 'setup' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-3 text-xs text-slate-300">
          <div className="flex items-center gap-2 font-mono text-xs font-bold text-slate-200">
            <Sliders className="h-4 w-4 text-sky-300" />
            AIRBAND TECHNICAL CONTRACT
          </div>
          <p className="text-slate-400">
            Band limits: {(AIRBAND_MIN_HZ / 1e6).toFixed(3)} – {(AIRBAND_MAX_HZ / 1e6).toFixed(3)} MHz AM. Exact ICAO 8.33 kHz raster computed as <code className="font-mono">25 kHz / 3</code> (matching <code className="font-mono">airband_scanner.cpp:60</code>).
          </p>
        </div>
      )}

      {/* SCOPE TAB */}
      {activeTab === 'scope' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
          <div className="mb-2 flex items-center justify-between font-mono text-xs text-slate-400">
            <span>AIRBAND SCOPE ({(freqHz / 1_000_000).toFixed(3)} MHz AM)</span>
            <span>FILTER {(filterHz / 1000).toFixed(0)} kHz · 64-BIN LIVE FFT</span>
          </div>
          <SpectrumWaterfall
            binsRef={binsRef}
            frequencyHz={freqHz}
            spanHz={status?.span_hz ?? 960_000}
            filterBandwidthHz={filterHz}
            minTuneHz={118_000_000}
            maxTuneHz={136_975_000}
            graphicsEnabled={receiving && !isDisconnected}
          />
        </div>
      )}
    </div>
  );
};

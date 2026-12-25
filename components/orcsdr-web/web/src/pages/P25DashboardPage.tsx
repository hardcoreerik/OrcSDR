import React, { useState } from 'react';
import {
  Activity,
  AlertCircle,
  Home as HomeIcon,
  Lock,
  Radio,
  Shield,
  Sliders,
  Users,
} from 'lucide-react';
import type {
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  P25PreviewState,
} from '../types/orcsdr';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';

interface P25DashboardPageProps {
  status: FirmwareStatus | null;
  p25: P25PreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewAction: (action: string, payload?: Record<string, unknown>) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

type P25Tab = 'monitor' | 'spectrum' | 'talkgroups' | 'program' | 'rf_health';

export const P25DashboardPage: React.FC<P25DashboardPageProps> = ({
  status,
  p25,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onPreviewAction,
  onNavigate,
}) => {
  const [activeTab, setActiveTab] = useState<P25Tab>('monitor');
  const isSimulated = connectionMode === 'simulated' && p25 !== null;
  const isDisconnected = connectionMode === 'disconnected';
  const demoActive = isSimulated && p25.demo_mode;
  const freqHz = demoActive ? p25.frequency_hz : status?.frequency_hz ?? 770_906_250;

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      {/* Header matching apps/orcsdr-tab5/ui/p25_dashboard.hpp 5 tabs */}
      <div className="rounded-lg border border-[#00bfff]/55 bg-black px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-md border border-indigo-500/40 bg-indigo-500/15 text-indigo-300">
              <Shield className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-slate-100">P25 RADIO</h1>
                <span className="rounded border border-indigo-500/40 bg-indigo-500/10 px-2 py-0.5 font-mono text-[10px] font-bold text-indigo-300">
                  PHASE I VOICE · PHASE II SYNC/GRANTS ONLY
                </span>
                <span className="rounded border border-[#00bfff]/55 bg-black px-2 py-0.5 font-mono text-[10px] text-slate-300">
                  RECEIVE-ONLY
                </span>
                {isSimulated && (
                  <span className="rounded border border-amber-500/40 bg-amber-500/10 px-2 py-0.5 font-mono text-[10px] font-semibold text-amber-300">
                    {demoActive ? 'SIMULATED PREVIEW' : 'DEMO OFF (ISOLATED)'}
                  </span>
                )}
              </div>
              <p className="mt-0.5 text-xs text-slate-400">
                APCO P25 Phase I C4FM/CQPSK control & clear IMBE voice follow (components/mbelib); Phase II TDMA sync/grant observation only — NO AMBE+2 voice, NO DMR, NO decryption.
              </p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={() => void onFirmwareAction('open=p25')}
              disabled={isDisconnected}
              className="rounded border border-cyan-500/40 bg-cyan-500/10 px-3 py-1.5 font-mono text-[11px] font-semibold text-cyan-200 hover:bg-cyan-500/20 disabled:opacity-40"
            >
              OPEN P25 ON DEVICE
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

        {/* 5 Native Tabs: MONITOR | SPECTRUM | TALKGROUPS | PROGRAM | RF HEALTH */}
        <div className="mt-3 flex flex-wrap items-center justify-between gap-2 border-t border-[#00bfff]/55 pt-3">
          <div className="flex flex-wrap gap-1.5">
            {(
              [
                ['monitor', 'MONITOR'],
                ['spectrum', 'SPECTRUM'],
                ['talkgroups', 'TALKGROUPS'],
                ['program', 'PROGRAM'],
                ['rf_health', 'RF HEALTH'],
              ] as Array<[P25Tab, string]>
            ).map(([tab, label]) => (
              <button
                key={tab}
                type="button"
                onClick={() => setActiveTab(tab)}
                className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold transition ${
                  activeTab === tab
                    ? 'border-indigo-400/70 bg-indigo-500/15 text-indigo-200'
                    : 'border-[#00bfff]/55 bg-black text-slate-400 hover:border-[#00bfff]/55'
                }`}
              >
                {label}
              </button>
            ))}
          </div>

          {isSimulated && (
            <div className="flex flex-wrap items-center gap-1.5">
              <span className="font-mono text-[10px] text-slate-500">PREVIEW:</span>
              {(['phase1_clear', 'encrypted_call', 'phase2_sync_only', 'no_sync', 'disconnected'] as const).map(
                (sc) => (
                  <button
                    key={sc}
                    type="button"
                    onClick={() => void onPreviewAction('set_scenario', { value: sc })}
                    className={`rounded border px-2 py-1 font-mono text-[10px] uppercase ${
                      p25.demo_scenario === sc
                        ? 'border-indigo-400/60 bg-indigo-500/15 text-indigo-200'
                        : 'border-[#00bfff]/55 bg-black text-slate-400'
                    }`}
                  >
                    {sc.replace(/_/g, ' ')}
                  </button>
                ),
              )}
            </div>
          )}
        </div>
      </div>

      {connectionMode === 'hardware' && (
        <div className="flex items-start gap-2.5 rounded-lg border border-cyan-500/30 bg-cyan-500/10 px-4 py-2.5 text-xs text-cyan-100">
          <AlertCircle className="mt-0.5 h-4 w-4 shrink-0 text-cyan-300" />
          <div>
            <strong>Hardware Mode Contract:</strong> <code className="font-mono">open=p25</code>, volume/mute, and live 64-bin spectrum are verified on Tab5. NAC/WACN/System ID, active grant/talkgroup stream, Phase I/II telemetry, and profile management are not yet exposed over HTTP (<code className="font-mono">web_console.cpp</code>). Note: DMR is NOT implemented on mainline OrcSDR and is never conflated with P25.
          </div>
        </div>
      )}

      {/* MONITOR TAB */}
      {activeTab === 'monitor' && (
        <div className="grid grid-cols-1 gap-4 lg:grid-cols-12">
          <div className="space-y-4 lg:col-span-8">
            {/* System Identity & Active Grant Card */}
            <div className="rounded-lg border border-[#00bfff]/55 bg-black p-5">
              <div className="flex flex-wrap items-start justify-between gap-4">
                <div>
                  <div className="flex flex-wrap items-center gap-2 font-mono text-[11px]">
                    <span className="font-bold text-indigo-300">
                      {demoActive ? p25.system_name : 'P25 SYSTEM (AWAITING TELEMETRY)'}
                    </span>
                    <span
                      className={`rounded border px-1.5 py-0.5 ${
                        demoActive && p25.frame_sync
                          ? 'border-emerald-500/40 bg-emerald-500/10 text-emerald-300'
                          : 'border-[#00bfff]/55 bg-black text-slate-400'
                      }`}
                    >
                      {demoActive && p25.frame_sync ? 'FRAME SYNC' : 'NO SYNC'}
                    </span>
                    {demoActive && (
                      <span className="rounded border border-[#00bfff]/55 bg-black px-1.5 py-0.5 text-slate-300">
                        {p25.modulation_selected.toUpperCase()}
                      </span>
                    )}
                  </div>
                  <div className="mt-1 font-mono text-3xl font-black text-slate-50">
                    {(freqHz / 1_000_000).toFixed(4)} MHz
                  </div>
                  <div className="mt-1 flex flex-wrap gap-3 font-mono text-xs text-slate-400">
                    <span>NAC: {demoActive && p25.identity_valid ? `0x${p25.nac.toString(16).toUpperCase().padStart(3, '0')}` : '—'}</span>
                    <span>WACN: {demoActive && p25.identity_valid ? `0x${p25.wacn.toString(16).toUpperCase()}` : '—'}</span>
                    <span>SYS: {demoActive && p25.identity_valid ? `0x${p25.system_id.toString(16).toUpperCase()}` : '—'}</span>
                    <span>RFSS/SITE: {demoActive && p25.identity_valid ? `${p25.rfss}/${p25.site}` : '—'}</span>
                  </div>
                </div>

                {/* Active Voice / Encryption / Phase II Status Box */}
                <div className="min-w-[260px] rounded border border-[#00bfff]/55 bg-black p-3 font-mono">
                  {demoActive && p25.current_grant ? (
                    <>
                      <div className="flex items-center justify-between text-[10px] text-slate-400">
                        <span>ACTIVE GRANT</span>
                        <span className={p25.current_grant.tdma ? 'text-amber-300' : 'text-emerald-300'}>
                          {p25.current_grant.tdma ? `PHASE II TDMA S${p25.current_grant.slot}` : 'PHASE I FDMA'}
                        </span>
                      </div>
                      <div className="mt-1 text-lg font-bold text-slate-100">
                        TG {p25.current_grant.talkgroup} · {p25.current_grant.talkgroup_alias}
                      </div>
                      <div className="mt-0.5 text-[11px] text-slate-400">
                        SRC {p25.current_grant.source_id} · {(p25.current_grant.frequency_hz / 1e6).toFixed(4)} MHz
                      </div>
                      {p25.current_grant.encrypted && (
                        <div className="mt-2 flex items-center gap-1.5 rounded border border-rose-500/40 bg-rose-500/15 px-2 py-1 text-[11px] font-bold text-rose-200">
                          <Lock className="h-3.5 w-3.5" />
                          ENCRYPTED (ALG 0x{p25.voice_algorithm_id.toString(16).toUpperCase()}) — MUTED, NOT DECIPHERED
                        </div>
                      )}
                      {p25.current_grant.tdma && (
                        <div className="mt-2 rounded border border-amber-500/40 bg-amber-500/15 px-2 py-1 text-[10px] text-amber-200">
                          Phase II sync/grant observed only — AMBE+2 voice decode is NOT implemented in firmware.
                        </div>
                      )}
                    </>
                  ) : (
                    <div className="py-3 text-center text-xs text-slate-500">
                      No active voice grant
                    </div>
                  )}
                </div>
              </div>

              {/* Action Controls */}
              <div className="mt-4 flex flex-wrap items-center gap-2 border-t border-[#00bfff]/55 pt-3">
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('toggle_auto_follow')}
                  className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold disabled:opacity-40 ${
                    demoActive && p25.auto_follow
                      ? 'border-emerald-400 bg-emerald-500/15 text-emerald-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  AUTO FOLLOW {demoActive && p25.auto_follow ? 'ON' : 'OFF'}
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('toggle_encryption_skip')}
                  className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold disabled:opacity-40 ${
                    demoActive && p25.encryption_skip
                      ? 'border-amber-400 bg-amber-500/15 text-amber-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  SKIP ENCRYPTED {demoActive && p25.encryption_skip ? 'ON' : 'OFF'}
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('toggle_hold')}
                  className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold disabled:opacity-40 ${
                    demoActive && p25.hold
                      ? 'border-cyan-400 bg-cyan-500/15 text-cyan-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  {demoActive && p25.hold ? `HOLD TG ${p25.hold_talkgroup}` : 'HOLD TG'}
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('next_candidate')}
                  className="rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 font-mono text-xs text-slate-200 disabled:opacity-40"
                >
                  NEXT CC ({demoActive ? `${p25.candidate_index + 1}/${p25.control_channels_hz.length}` : '—'})
                </button>
              </div>
            </div>

            {/* Recent Grants Table (bounded kRecentGrantCount = 8) */}
            <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
              <h2 className="font-mono text-xs font-bold text-slate-200">
                RECENT TRUNKING GRANTS (MAX 8 · p25_decoder_core.hpp)
              </h2>
              {demoActive && p25.recent_grants.length > 0 ? (
                <div className="mt-3 overflow-x-auto">
                  <table className="w-full text-left font-mono text-xs">
                    <thead className="border-b border-[#00bfff]/55 text-[10px] text-slate-400">
                      <tr>
                        <th className="px-2 py-1.5">TG</th>
                        <th className="px-2 py-1.5">ALIAS</th>
                        <th className="px-2 py-1.5">MODE</th>
                        <th className="px-2 py-1.5">VOICE FREQ</th>
                        <th className="px-2 py-1.5">SRC ID</th>
                        <th className="px-2 py-1.5">STATUS</th>
                      </tr>
                    </thead>
                    <tbody className="divide-y divide-[#00bfff]/30/70">
                      {p25.recent_grants.map((g, i) => (
                        <tr key={`${g.talkgroup}-${g.seen_ms}-${i}`}>
                          <td className="px-2 py-1.5 font-bold text-indigo-300">{g.talkgroup}</td>
                          <td className="px-2 py-1.5 text-slate-200">{g.talkgroup_alias}</td>
                          <td className="px-2 py-1.5 text-slate-400">{g.tdma ? `P2 S${g.slot}` : 'P1'}</td>
                          <td className="px-2 py-1.5 text-cyan-300">{(g.frequency_hz / 1e6).toFixed(4)}</td>
                          <td className="px-2 py-1.5 text-slate-400">{g.source_id}</td>
                          <td className="px-2 py-1.5">
                            {g.encrypted ? (
                              <span className="text-rose-300">ENC</span>
                            ) : g.tdma ? (
                              <span className="text-amber-300">SIGNALS ONLY</span>
                            ) : (
                              <span className="text-emerald-300">CLEAR</span>
                            )}
                          </td>
                        </tr>
                      ))}
                    </tbody>
                  </table>
                </div>
              ) : (
                <div className="mt-3 rounded border border-[#00bfff]/55 bg-black p-6 text-center font-mono text-xs text-slate-400">
                  No recent P25 grants available.
                </div>
              )}
            </div>
          </div>

          {/* Right Panel: Phase I vs Phase II Capability Matrix */}
          <div className="space-y-4 lg:col-span-4">
            <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono text-xs space-y-2.5">
              <div className="font-bold text-slate-200">PROTOCOL & AUDIO BOUNDARIES</div>
              <div className="rounded border border-emerald-500/30 bg-emerald-500/10 p-2.5 text-[11px] text-emerald-200">
                <strong>P25 Phase I (FDMA):</strong> C4FM / CQPSK control channel + clear IMBE voice follow (<code className="font-mono">components/mbelib</code>).
              </div>
              <div className="rounded border border-amber-500/30 bg-amber-500/10 p-2.5 text-[11px] text-amber-200">
                <strong>P25 Phase II (TDMA):</strong> Partial signaling only (sync words, grants, burst/DUID counts). AMBE+2 voice decoding is NOT implemented.
              </div>
              <div className="rounded border border-[#00bfff]/55 bg-black p-2.5 text-[11px] text-slate-400">
                <strong>DMR / NXDN / Fusion:</strong> Not implemented in mainline OrcSDR firmware; never conflated with P25.
              </div>
            </div>
          </div>
        </div>
      )}

      {/* SPECTRUM TAB */}
      {activeTab === 'spectrum' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
          <div className="mb-2 flex justify-between font-mono text-xs text-slate-400">
            <span>P25 CONTROL / VOICE SPECTRUM ({(freqHz / 1e6).toFixed(4)} MHz)</span>
            <span>960 kS/s · 64-BIN LIVE FFT</span>
          </div>
          <SpectrumWaterfall
            binsRef={binsRef}
            frequencyHz={freqHz}
            spanHz={status?.span_hz ?? 960_000}
            filterBandwidthHz={12_500}
            graphicsEnabled={Boolean((demoActive ? p25.running : status?.receiving) && !isDisconnected)}
          />
        </div>
      )}

      {/* TALKGROUPS TAB */}
      {activeTab === 'talkgroups' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
          <div className="flex items-center gap-2 font-mono text-xs font-bold text-slate-200">
            <Users className="h-4 w-4 text-indigo-300" />
            CONFIGURED TALKGROUPS (MAX 8 · p25_config.hpp)
          </div>
          {demoActive ? (
            <div className="mt-3 grid grid-cols-1 gap-2 sm:grid-cols-2 lg:grid-cols-3">
              {p25.talkgroups.map((tg) => (
                <div
                  key={tg.id}
                  className="flex items-center justify-between rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs"
                >
                  <div>
                    <div className="font-bold text-indigo-300">TG {tg.id}</div>
                    <div className="text-[11px] text-slate-300">{tg.alias}</div>
                  </div>
                  <button
                    type="button"
                    onClick={() => void onPreviewAction('hold_talkgroup', { value: p25.hold_talkgroup === tg.id ? 0 : tg.id })}
                    className={`rounded border px-2 py-1 text-[10px] ${
                      p25.hold && p25.hold_talkgroup === tg.id
                        ? 'border-cyan-400 bg-cyan-500/20 text-cyan-200'
                        : 'border-[#00bfff]/55 bg-black text-slate-400'
                    }`}
                  >
                    {p25.hold && p25.hold_talkgroup === tg.id ? 'HELD' : 'HOLD'}
                  </button>
                </div>
              ))}
            </div>
          ) : (
            <div className="mt-3 rounded border border-[#00bfff]/55 bg-black p-6 text-center font-mono text-xs text-slate-400">
              No talkgroup profile data available.
            </div>
          )}
        </div>
      )}

      {/* PROGRAM TAB */}
      {activeTab === 'program' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-4 font-mono text-xs">
          <div className="flex items-center gap-2 font-bold text-slate-200">
            <Sliders className="h-4 w-4 text-indigo-300" />
            SYSTEM PROFILES (/orcsdr/p25) & DEMODULATOR
          </div>
          <div className="grid grid-cols-1 gap-4 md:grid-cols-2">
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="text-[10px] text-slate-400">MODULATION (p25_decoder_core.hpp)</div>
              <div className="mt-2 flex gap-2">
                {(['auto', 'c4fm', 'cqpsk'] as const).map((m) => (
                  <button
                    key={m}
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('set_modulation', { value: m })}
                    className={`flex-1 rounded border px-2.5 py-1.5 uppercase disabled:opacity-40 ${
                      demoActive && p25.modulation_configured === m
                        ? 'border-indigo-400 bg-indigo-500/20 text-indigo-200'
                        : 'border-[#00bfff]/55 bg-black text-slate-400'
                    }`}
                  >
                    {m}
                  </button>
                ))}
              </div>
            </div>
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="text-[10px] text-slate-400">PROFILES (MAX 16)</div>
              <div className="mt-2 space-y-1.5">
                {demoActive ? (
                  p25.profiles.map((prof) => (
                    <button
                      key={prof.id}
                      type="button"
                      onClick={() => void onPreviewAction('select_profile', { value: prof.id })}
                      className={`w-full rounded border px-2.5 py-1.5 text-left ${
                        p25.active_profile_id === prof.id
                          ? 'border-indigo-400 bg-indigo-500/15 text-indigo-100'
                          : 'border-[#00bfff]/55 bg-black text-slate-400'
                      }`}
                    >
                      {prof.name}
                    </button>
                  ))
                ) : (
                  <div className="text-slate-500">Profile list requires firmware HTTP API.</div>
                )}
              </div>
            </div>
          </div>
        </div>
      )}

      {/* RF HEALTH TAB */}
      {activeTab === 'rf_health' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono">
          <div className="flex items-center gap-2 text-xs font-bold text-slate-200">
            <Activity className="h-4 w-4 text-indigo-300" />
            P25 RF & DECODER HEALTH (p25_dashboard.hpp)
          </div>
          <div className="mt-3 grid grid-cols-2 gap-3 md:grid-cols-4 text-xs">
            {[
              ['LOCK QUALITY', demoActive ? `${p25.lock_quality_percent.toFixed(1)}%` : '—'],
              ['EST BER', demoActive ? `${p25.estimated_ber_percent.toFixed(2)}%` : '—'],
              ['TSBK GOOD / FAIL', demoActive ? `${p25.tsbk_good} / ${p25.tsbk_failed}` : '—'],
              ['IMBE FRAMES / ERR', demoActive ? `${p25.imbe_frames} / ${p25.imbe_errors}` : '—'],
              ['P2 SYNC / GRANTS', demoActive ? `${p25.phase2_sync_words} / ${p25.phase2_grants}` : '—'],
              ['AFC OFFSET', demoActive ? `${p25.afc_offset_hz >= 0 ? '+' : ''}${p25.afc_offset_hz} Hz` : '—'],
              ['USB OVERRUNS / DROPS', demoActive ? `${p25.usb_overruns} / ${p25.consumer_drops}` : '—'],
              ['DSP LOAD', demoActive ? `${p25.dsp_percent}%` : '—'],
            ].map(([label, val]) => (
              <div key={label} className="rounded border border-[#00bfff]/55 bg-black p-3">
                <div className="text-[10px] text-slate-400">{label}</div>
                <div className="mt-1 text-base font-bold text-slate-100">{val}</div>
              </div>
            ))}
          </div>
        </div>
      )}
    </div>
  );
};

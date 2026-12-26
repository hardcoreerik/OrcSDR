import React, { useMemo, useState } from 'react';
import {
  Activity,
  AlertCircle,
  ChevronLeft,
  ChevronRight,
  Home as HomeIcon,
  Lock,
  Pause,
  Play,
  Radio,
  ShieldAlert,
  Sliders,
  Trash2,
} from 'lucide-react';
import type {
  CbPreviewState,
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
} from '../types/orcsdr';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';
import {
  CB_CHANNELS_HZ,
  CB_CLARIFIER_MAX_HZ,
  CB_CLARIFIER_MIN_HZ,
  CB_EMERGENCY_CHANNEL_INDEX,
  CB_FIRST_SSB_CHANNEL_INDEX,
  CB_HIGHWAY_CHANNEL_INDEX,
  cbChannelNote,
  cbNearestChannelIndex,
  cbRelativeSUnits,
  cbScannerStateLabel,
  formatCbSMeter,
  type CbDemodMode,
} from '../utils/cbChannels';

interface CbDashboardPageProps {
  status: FirmwareStatus | null;
  cb: CbPreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewAction: (action: string, payload?: Record<string, unknown>) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

type CbTab = 'listen' | 'spectrum' | 'activity' | 'channels' | 'setup';

export const CbDashboardPage: React.FC<CbDashboardPageProps> = ({
  status,
  cb,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onPreviewAction,
  onNavigate,
}) => {
  const [activeTab, setActiveTab] = useState<CbTab>('listen');
  const isSimulated = connectionMode === 'simulated' && cb !== null;
  const isDisconnected = connectionMode === 'disconnected';
  const demoActive = isSimulated && cb.demo_mode;

  const freqHz = demoActive ? cb.frequency_hz : status?.frequency_hz ?? CB_CHANNELS_HZ[CB_HIGHWAY_CHANNEL_INDEX];
  const channelIdx = demoActive ? cb.channel_index : cbNearestChannelIndex(freqHz);
  const channelNum = channelIdx + 1;
  const demod: CbDemodMode = demoActive ? cb.demod : 'AM';
  const clarifierHz = demoActive ? cb.clarifier_hz : 0;
  const squelchDb = demoActive ? cb.squelch_db : null;
  const signalDbfs = demoActive ? cb.signal_dbfs : status?.signal_dbfs ?? -90;
  const receiving = demoActive ? cb.receiving : status?.receiving ?? false;
  const scannerState = demoActive ? cb.scanner_state : 'off';

  const sUnits = useMemo(() => cbRelativeSUnits(signalDbfs), [signalDbfs]);
  const sMeterText = useMemo(
    () => (receiving ? formatCbSMeter(signalDbfs) : 'S0'),
    [receiving, signalDbfs],
  );

  const lockoutsSet = useMemo(() => new Set(demoActive ? cb.lockouts : []), [demoActive, cb]);

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      {/* Header matching apps/orcsdr-tab5/ui/cb_dashboard.hpp 5-tab bar */}
      <div className="rounded-lg border border-[#00bfff]/55 bg-black px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-md border border-amber-500/40 bg-amber-500/15 text-amber-300">
              <Radio className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-slate-100">CB RADIO</h1>
                <span className="rounded border border-amber-500/40 bg-amber-500/10 px-2 py-0.5 font-mono text-[10px] font-bold text-amber-300">
                  26.965 – 27.405 MHz · 40 CH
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
                FCC Part 95 Citizens Band 40-channel AM/USB/LSB monitor, priority Ch 9, lockouts & bounded 48-hit activity log (cb_dashboard.hpp).
              </p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={() => void onFirmwareAction('open=cb')}
              disabled={isDisconnected}
              className="rounded border border-cyan-500/40 bg-cyan-500/10 px-3 py-1.5 font-mono text-[11px] font-semibold text-cyan-200 hover:bg-cyan-500/20 disabled:opacity-40"
            >
              OPEN CB ON DEVICE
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

        {/* 5 Native Tabs: LISTEN | SPECTRUM | ACTIVITY | CHANNELS | SETUP */}
        <div className="mt-3 flex flex-wrap items-center justify-between gap-2 border-t border-[#00bfff]/55 pt-3">
          <div className="flex flex-wrap gap-1.5">
            {(
              [
                ['listen', 'LISTEN'],
                ['spectrum', 'SPECTRUM'],
                ['activity', 'ACTIVITY'],
                ['channels', 'CHANNELS (40)'],
                ['setup', 'SETUP'],
              ] as Array<[CbTab, string]>
            ).map(([tab, label]) => (
              <button
                key={tab}
                type="button"
                onClick={() => setActiveTab(tab)}
                className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold transition ${
                  activeTab === tab
                    ? 'border-amber-400/70 bg-amber-500/15 text-amber-200'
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
              {(['active', 'quiet', 'busy', 'disconnected'] as const).map((sc) => (
                <button
                  key={sc}
                  type="button"
                  onClick={() => void onPreviewAction('set_scenario', { value: sc })}
                  className={`rounded border px-2 py-1 font-mono text-[10px] uppercase ${
                    cb.demo_scenario === sc
                      ? 'border-amber-400/60 bg-amber-500/15 text-amber-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400 hover:text-slate-200'
                  }`}
                >
                  {sc}
                </button>
              ))}
            </div>
          )}
        </div>
      </div>

      {/* Hardware capability notice when connected to real firmware */}
      {connectionMode === 'hardware' && (
        <div className="flex items-start gap-2.5 rounded-lg border border-cyan-500/30 bg-cyan-500/10 px-4 py-2.5 text-xs text-cyan-100">
          <AlertCircle className="mt-0.5 h-4 w-4 shrink-0 text-cyan-300" />
          <div>
            <strong>Hardware Mode Contract:</strong> <code className="font-mono">open=cb</code>, audio volume/mute, and live 64-bin spectrum are active. Dedicated CB HTTP endpoints (channel select without leaving <code className="font-mono">RtlBand::cb</code>, AM/USB/LSB toggle, clarifier, squelch, lockouts, and 48-hit monitor log) are not yet exposed by <code className="font-mono">web_console.cpp</code>, so preview-only controls remain disabled on real hardware.
          </div>
        </div>
      )}

      {/* TAB 1: LISTEN */}
      {activeTab === 'listen' && (
        <div className="grid grid-cols-1 gap-4 lg:grid-cols-12">
          <div className="space-y-4 lg:col-span-8">
            <div className="rounded-lg border border-[#00bfff]/55 bg-black p-5">
              <div className="flex flex-wrap items-start justify-between gap-4">
                <div>
                  <div className="flex items-center gap-2 font-mono text-[11px] text-slate-400">
                    <span>CHANNEL</span>
                    <span className="rounded border border-amber-500/40 bg-amber-500/10 px-1.5 py-0.5 text-amber-300">
                      {cbChannelNote(channelIdx)}
                    </span>
                    <span className="rounded border border-[#00bfff]/55 bg-black px-1.5 py-0.5 text-slate-300">
                      {cbScannerStateLabel(scannerState)}
                    </span>
                  </div>
                  <div className="mt-1 flex items-baseline gap-4">
                    <span className="orc-pixel text-4xl sm:text-5xl font-bold tracking-tight text-[#6bff00]">
                      CH {String(channelNum).padStart(2, '0')}
                    </span>
                    <div>
                      <div className="orc-pixel text-xl sm:text-2xl font-bold text-white">
                        {(freqHz / 1_000_000).toFixed(3)} MHz
                      </div>
                      <div className="font-mono text-xs text-slate-400">
                        {demod} · {demod !== 'AM' ? `Clarifier ${clarifierHz >= 0 ? '+' : ''}${clarifierHz} Hz` : 'AM Envelope'}
                        {channelIdx === 22 && ' · FCC Ch 23 (27.255 MHz)'}
                      </div>
                    </div>
                  </div>
                </div>

                {/* Relative S-Meter (S9 = -36 dBFS) */}
                <div className="min-w-[230px] rounded border border-[#00bfff]/55 bg-black p-3">
                  <div className="flex items-center justify-between font-mono text-xs">
                    <span className="text-slate-400">REL S-METER</span>
                    <span className="font-bold text-emerald-300">{sMeterText}</span>
                  </div>
                  <div className="mt-2 grid grid-cols-15 gap-0.5">
                    {Array.from({ length: 15 }, (_, i) => {
                      const lit = receiving && i < Math.round(sUnits);
                      const bg = i >= 11 ? 'bg-rose-400' : i >= 9 ? 'bg-amber-400' : 'bg-emerald-400';
                      return <div key={i} className={`h-3 rounded-xs ${lit ? bg : 'bg-slate-800'}`} />;
                    })}
                  </div>
                  <div className="mt-1.5 flex justify-between font-mono text-[10px] text-slate-500">
                    <span>{receiving ? `${signalDbfs.toFixed(1)} dBFS` : '-- dBFS'}</span>
                    <span>S9 = -36 dBFS (rel)</span>
                  </div>
                </div>
              </div>

              {/* Channel & Quick Jump Bar */}
              <div className="mt-5 flex flex-wrap items-center gap-2 border-t border-[#00bfff]/55 pt-4">
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('select_channel', { value: (channelIdx + 39) % 40 })}
                  className="flex items-center gap-1 rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs font-semibold text-slate-200 hover:border-amber-400/60 disabled:opacity-40"
                >
                  <ChevronLeft className="h-4 w-4" />
                  CH -
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('select_channel', { value: (channelIdx + 1) % 40 })}
                  className="flex items-center gap-1 rounded border border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs font-semibold text-slate-200 hover:border-amber-400/60 disabled:opacity-40"
                >
                  CH +
                  <ChevronRight className="h-4 w-4" />
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('select_channel', { value: CB_EMERGENCY_CHANNEL_INDEX })}
                  className="flex items-center gap-1.5 rounded border border-rose-500/40 bg-rose-500/10 px-3 py-2 font-mono text-xs font-bold text-rose-200 hover:bg-rose-500/20 disabled:opacity-40"
                >
                  <ShieldAlert className="h-3.5 w-3.5" />
                  CH 9 EMERG
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('select_channel', { value: CB_HIGHWAY_CHANNEL_INDEX })}
                  className="rounded border border-amber-500/40 bg-amber-500/10 px-3 py-2 font-mono text-xs font-bold text-amber-200 hover:bg-amber-500/20 disabled:opacity-40"
                >
                  CH 19 HWY
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('select_channel', { value: 37 })}
                  className="rounded border border-cyan-500/40 bg-cyan-500/10 px-3 py-2 font-mono text-xs font-bold text-cyan-200 hover:bg-cyan-500/20 disabled:opacity-40"
                >
                  CH 38 LSB
                </button>

                <div className="ml-auto flex items-center gap-1.5">
                  {(['AM', 'USB', 'LSB'] as CbDemodMode[]).map((m) => (
                    <button
                      key={m}
                      type="button"
                      disabled={!demoActive}
                      onClick={() => void onPreviewAction('set_demod', { value: m })}
                      className={`rounded border px-3 py-2 font-mono text-xs font-bold disabled:opacity-40 ${
                        demod === m
                          ? 'border-cyan-400 bg-cyan-500/20 text-cyan-100'
                          : 'border-[#00bfff]/55 bg-black text-slate-400'
                      }`}
                    >
                      {m}
                    </button>
                  ))}
                </div>
              </div>

              {/* Scanner & Clarifier Controls */}
              <div className="mt-4 grid grid-cols-1 gap-3 md:grid-cols-2">
                <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                  <div className="flex items-center justify-between font-mono text-[11px] text-slate-400">
                    <span>BAND SCANNER</span>
                    <span className="text-amber-300">{cbScannerStateLabel(scannerState)}</span>
                  </div>
                  <div className="mt-2 flex flex-wrap gap-2">
                    <button
                      type="button"
                      disabled={!demoActive}
                      onClick={() => void onPreviewAction('toggle_scan')}
                      className="flex items-center gap-1.5 rounded border border-emerald-500/40 bg-emerald-500/10 px-3 py-1.5 font-mono text-xs font-semibold text-emerald-200 disabled:opacity-40"
                    >
                      {scannerState === 'off' ? <Play className="h-3.5 w-3.5" /> : <Pause className="h-3.5 w-3.5" />}
                      {scannerState === 'off' ? 'START SCAN' : 'STOP SCAN'}
                    </button>
                    <button
                      type="button"
                      disabled={!demoActive || scannerState === 'off'}
                      onClick={() => void onPreviewAction('hold_scan')}
                      className="rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 font-mono text-xs text-slate-200 disabled:opacity-40"
                    >
                      {scannerState === 'held' ? 'RESUME' : 'HOLD'}
                    </button>
                    <button
                      type="button"
                      disabled={!demoActive}
                      onClick={() => void onPreviewAction('toggle_priority')}
                      className={`rounded border px-3 py-1.5 font-mono text-xs disabled:opacity-40 ${
                        demoActive && cb.priority_enabled
                          ? 'border-rose-400/60 bg-rose-500/15 text-rose-200'
                          : 'border-[#00bfff]/55 bg-black text-slate-400'
                      }`}
                    >
                      PRI CH 9 {demoActive && cb.priority_enabled ? 'ON' : 'OFF'}
                    </button>
                  </div>
                </div>

                <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                  <div className="flex items-center justify-between font-mono text-[11px] text-slate-400">
                    <span>SSB CLARIFIER & SQUELCH</span>
                    <span className="text-cyan-300">
                      {demod === 'AM' ? `SQL ${squelchDb ?? '--'} dB` : `${clarifierHz >= 0 ? '+' : ''}${clarifierHz} Hz`}
                    </span>
                  </div>
                  <div className="mt-2 space-y-2">
                    <div className="flex items-center gap-2">
                      <span className="w-16 font-mono text-[10px] text-slate-400">SQL (dB)</span>
                      <input
                        type="range"
                        min={0}
                        max={30}
                        value={squelchDb ?? 8}
                        disabled={!demoActive}
                        onChange={(e) => void onPreviewAction('set_squelch', { value: Number(e.target.value) })}
                        className="h-1.5 flex-1 accent-amber-400 disabled:opacity-40"
                      />
                      <span className="w-10 text-right font-mono text-[11px] text-slate-200">
                        {squelchDb ?? '--'}
                      </span>
                    </div>
                    <div className="flex items-center gap-2">
                      <span className="w-16 font-mono text-[10px] text-slate-400">CLARIFIER</span>
                      <input
                        type="range"
                        min={CB_CLARIFIER_MIN_HZ}
                        max={CB_CLARIFIER_MAX_HZ}
                        step={25}
                        value={clarifierHz}
                        disabled={!demoActive || demod === 'AM'}
                        onChange={(e) => void onPreviewAction('set_clarifier', { value: Number(e.target.value) })}
                        className="h-1.5 flex-1 accent-cyan-400 disabled:opacity-40"
                      />
                      <span className="w-12 text-right font-mono text-[11px] text-slate-200">
                        {clarifierHz} Hz
                      </span>
                    </div>
                  </div>
                </div>
              </div>
            </div>
          </div>

          {/* Right Panel: Band Activity Mini-Bars */}
          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 lg:col-span-4">
            <div className="flex items-center justify-between">
              <h2 className="font-mono text-xs font-bold text-slate-200">40-CHANNEL MONITOR</h2>
              <span className="font-mono text-[10px] text-slate-400">
                {demoActive ? `${cb.channel_active.filter(Boolean).length} ACTIVE` : 'N/A'}
              </span>
            </div>
            <div className="mt-3 grid grid-cols-4 gap-1.5">
              {CB_CHANNELS_HZ.map((hz, i) => {
                const isCur = i === channelIdx;
                const isAct = demoActive && cb.channel_active[i];
                const isLocked = lockoutsSet.has(i);
                return (
                  <button
                    key={hz}
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('select_channel', { value: i })}
                    className={`rounded border px-1.5 py-1 text-center font-mono text-[11px] transition disabled:opacity-40 ${
                      isCur
                        ? 'border-amber-400 bg-amber-500/20 font-bold text-amber-200'
                        : isAct
                        ? 'border-emerald-500/50 bg-emerald-500/10 text-emerald-200'
                        : isLocked
                        ? 'border-[#00bfff]/55 bg-black text-slate-600 line-through'
                        : 'border-[#00bfff]/55 bg-black text-slate-300 hover:border-[#00bfff]/55'
                    }`}
                  >
                    {String(i + 1).padStart(2, '0')}
                  </button>
                );
              })}
            </div>
          </div>
        </div>
      )}

      {/* TAB 2: SPECTRUM */}
      {activeTab === 'spectrum' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
          <div className="mb-2 flex items-center justify-between font-mono text-xs text-slate-400">
            <span>CB BAND SPECTRUM & WATERFALL (CH {channelNum} · {(freqHz / 1_000_000).toFixed(3)} MHz)</span>
            <span>64-BIN LIVE FFT (/api/spectrum)</span>
          </div>
          <SpectrumWaterfall
            binsRef={binsRef}
            frequencyHz={freqHz}
            spanHz={status?.span_hz ?? 480_000}
            filterBandwidthHz={demod === 'AM' ? 6000 : 2700}
            minTuneHz={26_965_000}
            maxTuneHz={27_405_000}
            graphicsEnabled={receiving && !isDisconnected}
          />
        </div>
      )}

      {/* TAB 3: ACTIVITY */}
      {activeTab === 'activity' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
          <div className="flex items-center justify-between">
            <div className="flex items-center gap-2">
              <Activity className="h-4 w-4 text-amber-300" />
              <h2 className="font-mono text-xs font-bold text-slate-200">
                BOUNDED HIT LOG (MAX 48 · cb_scanner.hpp)
              </h2>
            </div>
            <button
              type="button"
              disabled={!demoActive || cb.hits.length === 0}
              onClick={() => void onPreviewAction('clear_log')}
              className="flex items-center gap-1 rounded border border-[#00bfff]/55 bg-black px-2.5 py-1 font-mono text-[11px] text-slate-300 hover:text-white disabled:opacity-40"
            >
              <Trash2 className="h-3 w-3" />
              CLEAR LOG
            </button>
          </div>
          {!demoActive ? (
            <div className="mt-4 rounded border border-[#00bfff]/55 bg-black p-6 text-center font-mono text-xs text-slate-400">
              No CB activity log available from hardware HTTP API yet (demo mode off or real hardware connected).
            </div>
          ) : cb.hits.length === 0 ? (
            <div className="mt-4 rounded border border-[#00bfff]/55 bg-black p-6 text-center font-mono text-xs text-slate-400">
              No squelch openings recorded in current session.
            </div>
          ) : (
            <div className="mt-3 overflow-x-auto">
              <table className="w-full text-left font-mono text-xs">
                <thead className="border-b border-[#00bfff]/55 text-[10px] text-slate-400">
                  <tr>
                    <th className="px-3 py-2">CH</th>
                    <th className="px-3 py-2">FREQ</th>
                    <th className="px-3 py-2">NOTE</th>
                    <th className="px-3 py-2">DURATION</th>
                    <th className="px-3 py-2">PEAK SNR</th>
                    <th className="px-3 py-2 text-right">ACTION</th>
                  </tr>
                </thead>
                <tbody className="divide-y divide-[#00bfff]/30/70">
                  {cb.hits.map((hit, idx) => (
                    <tr key={`${hit.channel_index}-${hit.start_ms}-${idx}`} className="hover:bg-black/50">
                      <td className="px-3 py-2 font-bold text-amber-300">CH {String(hit.channel_number).padStart(2, '0')}</td>
                      <td className="px-3 py-2 text-slate-200">{(hit.frequency_hz / 1_000_000).toFixed(3)} MHz</td>
                      <td className="px-3 py-2 text-slate-400">{cbChannelNote(hit.channel_index)}</td>
                      <td className="px-3 py-2 text-slate-300">{(hit.duration_ms / 1000).toFixed(1)} s</td>
                      <td className="px-3 py-2 text-emerald-300">+{hit.peak_snr_db.toFixed(1)} dB</td>
                      <td className="px-3 py-2 text-right">
                        <button
                          type="button"
                          onClick={() => {
                            void onPreviewAction('select_channel', { value: hit.channel_index });
                            setActiveTab('listen');
                          }}
                          className="rounded border border-cyan-500/40 bg-cyan-500/10 px-2 py-0.5 text-[10px] text-cyan-200"
                        >
                          TUNE
                        </button>
                      </td>
                    </tr>
                  ))}
                </tbody>
              </table>
            </div>
          )}
        </div>
      )}

      {/* TAB 4: CHANNELS (Full 40-channel FCC table including non-linear Ch 23) */}
      {activeTab === 'channels' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
          <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
            <h2 className="font-mono text-xs font-bold text-slate-200">
              FCC PART 95 40-CHANNEL TABLE (NOTE: CH 23 = 27.255 MHz ABOVE CH 24/25)
            </h2>
            <span className="font-mono text-[10px] text-slate-400">
              CH 36–40 MARKED SSB ACTIVITY
            </span>
          </div>
          <div className="grid grid-cols-1 gap-2 sm:grid-cols-2 lg:grid-cols-4">
            {CB_CHANNELS_HZ.map((hz, i) => {
              const isLocked = lockoutsSet.has(i);
              const isSsb = i >= CB_FIRST_SSB_CHANNEL_INDEX;
              return (
                <div
                  key={hz}
                  className={`flex items-center justify-between rounded border px-3 py-2 ${
                    i === channelIdx
                      ? 'border-amber-400 bg-amber-500/15'
                      : 'border-[#00bfff]/55 bg-black'
                  }`}
                >
                  <button
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('select_channel', { value: i })}
                    className="text-left disabled:opacity-50"
                  >
                    <div className="flex items-center gap-2 font-mono text-xs">
                      <span className="font-bold text-amber-300">CH {String(i + 1).padStart(2, '0')}</span>
                      <span className="text-slate-100">{(hz / 1_000_000).toFixed(3)}</span>
                      {isSsb && <span className="rounded bg-cyan-500/15 px-1 text-[9px] text-cyan-300">SSB</span>}
                    </div>
                    <div className="mt-0.5 font-mono text-[10px] text-slate-400">{cbChannelNote(i)}</div>
                  </button>
                  <button
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('toggle_lockout', { value: i })}
                    title={isLocked ? 'Unlock channel' : 'Lock out from scan'}
                    className={`rounded border p-1.5 disabled:opacity-30 ${
                      isLocked
                        ? 'border-rose-500/50 bg-rose-500/15 text-rose-300'
                        : 'border-[#00bfff]/55 bg-black text-slate-400 hover:text-slate-200'
                    }`}
                  >
                    <Lock className="h-3.5 w-3.5" />
                  </button>
                </div>
              );
            })}
          </div>
        </div>
      )}

      {/* TAB 5: SETUP */}
      {activeTab === 'setup' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-3">
          <div className="flex items-center gap-2 font-mono text-xs font-bold text-slate-200">
            <Sliders className="h-4 w-4 text-amber-300" />
            CB RECEIVER ARCHITECTURE & FIRMWARE CONTRACT
          </div>
          <div className="grid grid-cols-1 gap-3 md:grid-cols-2 text-xs text-slate-300">
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="font-mono text-[11px] font-bold text-cyan-300">VERIFIED NATIVE SOURCES</div>
              <ul className="mt-1.5 space-y-1 font-mono text-[11px] text-slate-400">
                <li>• apps/orcsdr-tab5/ui/cb_dashboard.hpp (5 tabs)</li>
                <li>• apps/orcsdr-tab5/ui/cb_scanner.hpp &amp; cb_scanner.cpp</li>
                <li>• apps/orcsdr-tab5/ui/web_command.hpp (open=cb supported)</li>
              </ul>
            </div>
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="font-mono text-[11px] font-bold text-amber-300">HARDWARE INTEGRATION GAPS</div>
              <p className="mt-1.5 text-[11px] text-slate-400">
                Generic <code className="font-mono">tune=&lt;hz&gt;</code> calls <code className="font-mono">home_tune_to()</code> which switches bands out of CB mode. Dedicated <code className="font-mono">/api/cb/status</code> and <code className="font-mono">/api/cb/action</code> firmware endpoints are specified in <code className="font-mono">FIRMWARE_INTEGRATION_HANDOFF.md</code>.
              </p>
            </div>
          </div>
        </div>
      )}
    </div>
  );
};

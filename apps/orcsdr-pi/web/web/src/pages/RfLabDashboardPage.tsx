import React, { useState } from 'react';
import {
  Activity,
  AlertCircle,
  Camera,
  Gauge,
  Home as HomeIcon,
  Radio,
  Sliders,
} from 'lucide-react';
import type {
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  RfLabPreviewState,
} from '../types/orcsdr';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';

interface RfLabDashboardPageProps {
  status: FirmwareStatus | null;
  rfLab: RfLabPreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewAction: (action: string, payload?: Record<string, unknown>) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

type RfLabTab = 'live' | 'controls' | 'measurements' | 'records';

const SAMPLE_RATES = [240_000, 480_000, 960_000, 1_440_000, 2_048_000, 2_400_000];

export const RfLabDashboardPage: React.FC<RfLabDashboardPageProps> = ({
  status,
  rfLab,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onPreviewAction,
  onNavigate,
}) => {
  const [activeTab, setActiveTab] = useState<RfLabTab>('live');
  const [recordNote, setRecordNote] = useState('');
  const isSimulated = connectionMode === 'simulated' && rfLab !== null;
  const isDisconnected = connectionMode === 'disconnected';
  const demoActive = isSimulated && rfLab.demo_mode;
  const freqHz = demoActive ? rfLab.frequency_hz : status?.frequency_hz ?? 146_520_000;

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      {/* Header matching apps/orcsdr-tab5/ui/rf_lab.hpp 4 pages */}
      <div className="rounded-lg border border-[#00bfff]/55 bg-black px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-md border border-cyan-500/40 bg-cyan-500/15 text-cyan-300">
              <Gauge className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-slate-100">RF LAB</h1>
                <span className="rounded border border-cyan-500/40 bg-cyan-500/10 px-2 py-0.5 font-mono text-[10px] font-bold text-cyan-300">
                  RELATIVE dBFS ONLY (NEVER dBm)
                </span>
                <span className="rounded border border-[#00bfff]/55 bg-black px-2 py-0.5 font-mono text-[10px] text-slate-300">
                  DRIVER BENCH & MEASUREMENTS
                </span>
                {isSimulated && (
                  <span className="rounded border border-amber-500/40 bg-amber-500/10 px-2 py-0.5 font-mono text-[10px] font-semibold text-amber-300">
                    {demoActive ? 'SIMULATED PREVIEW' : 'DEMO OFF (ISOLATED)'}
                  </span>
                )}
              </div>
              <p className="mt-0.5 text-xs text-slate-400">
                Portable RTL-SDR RF measurement bench: gain ladder, sample rate, PPM, RTL AGC, bias-T, tuner IF bandwidth & measurement records (rf_lab.hpp).
              </p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={() => void onFirmwareAction('open=rf_lab')}
              disabled={isDisconnected}
              className="rounded border border-cyan-500/40 bg-cyan-500/10 px-3 py-1.5 font-mono text-[11px] font-semibold text-cyan-200 hover:bg-cyan-500/20 disabled:opacity-40"
            >
              OPEN RF LAB ON DEVICE
            </button>
            <button
              type="button"
              onClick={() => onNavigate('home')}
              className="flex items-center gap-1.5 rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 font-mono text-[11px] text-slate-300"
            >
              <HomeIcon className="h-3.5 w-3.5" />
              HOME
            </button>
          </div>
        </div>

        {/* 4 Native Tabs: LIVE | CONTROLS | MEASUREMENTS | RECORDS */}
        <div className="mt-3 flex flex-wrap items-center justify-between gap-2 border-t border-[#00bfff]/55 pt-3">
          <div className="flex flex-wrap gap-1.5">
            {(
              [
                ['live', 'LIVE'],
                ['controls', 'CONTROLS'],
                ['measurements', 'MEASUREMENTS'],
                ['records', 'RECORDS'],
              ] as Array<[RfLabTab, string]>
            ).map(([tab, label]) => (
              <button
                key={tab}
                type="button"
                onClick={() => setActiveTab(tab)}
                className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold transition ${
                  activeTab === tab
                    ? 'border-cyan-400/70 bg-cyan-500/15 text-cyan-200'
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
              {(['nominal', 'overloaded', 'disconnected'] as const).map((sc) => (
                <button
                  key={sc}
                  type="button"
                  onClick={() => void onPreviewAction('set_scenario', { value: sc })}
                  className={`rounded border px-2 py-1 font-mono text-[10px] uppercase ${
                    rfLab.demo_scenario === sc
                      ? 'border-cyan-400/60 bg-cyan-500/15 text-cyan-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  {sc}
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
            <strong>Hardware Mode Contract:</strong> <code className="font-mono">open=rf_lab</code>, <code className="font-mono">span_down/up</code>, and live 64-bin <code className="font-mono">/api/spectrum</code> work on Tab5. Driver counters (USB overruns, consumer drops, gain ladder, PPM, RTL AGC, bias-T, tuner BW) are NOT in <code className="font-mono">/api/status</code> yet and are shown as unavailable rather than fabricated.
          </div>
        </div>
      )}

      {/* LIVE TAB */}
      {activeTab === 'live' && (
        <div className="space-y-4">
          <div className="grid grid-cols-2 gap-3 md:grid-cols-5 font-mono text-xs">
            {[
              ['CENTER FREQ', `${(freqHz / 1e6).toFixed(4)} MHz`],
              ['EFFECTIVE RATE', demoActive ? `${(rfLab.effective_sps / 1e3).toFixed(1)} kS/s` : status?.effective_sps ? `${(status.effective_sps / 1e3).toFixed(1)} kS/s` : '—'],
              ['PEAK (REL)', demoActive ? `${rfLab.peak_dbfs.toFixed(1)} dBFS` : '—'],
              ['NOISE FLOOR (REL)', demoActive ? `${rfLab.noise_floor_dbfs.toFixed(1)} dBFS` : '—'],
              ['USB OVERRUNS / DROPS', demoActive ? `${rfLab.usb_overruns} / ${rfLab.consumer_drops}` : 'N/A (API)'],
            ].map(([label, val]) => (
              <div key={label} className="rounded-lg border border-[#00bfff]/55 bg-black p-3">
                <div className="text-[10px] text-slate-400">{label}</div>
                <div className="mt-1 text-base font-bold text-slate-100">{val}</div>
              </div>
            ))}
          </div>

          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
            <div className="mb-2 flex items-center justify-between font-mono text-xs text-slate-400">
              <span>LIVE RELATIVE SPECTRUM & WATERFALL (UNCALIBRATED dBFS)</span>
              <span>{demoActive ? `${rfLab.device} · ${rfLab.health}` : '64-bin /api/spectrum'}</span>
            </div>
            <SpectrumWaterfall
              binsRef={binsRef}
              frequencyHz={freqHz}
              spanHz={status?.span_hz ?? 960_000}
              filterBandwidthHz={status?.filter_bandwidth_hz ?? 0}
              graphicsEnabled={Boolean((demoActive ? rfLab.source_available : status?.receiving) && !isDisconnected)}
            />
          </div>
        </div>
      )}

      {/* CONTROLS TAB */}
      {activeTab === 'controls' && (
        <div className="grid grid-cols-1 gap-4 md:grid-cols-2 font-mono text-xs">
          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-3">
            <div className="flex items-center gap-2 font-bold text-slate-200">
              <Sliders className="h-4 w-4 text-cyan-300" />
              RF GAIN & FRONT-END CONTROLS
            </div>
            <div className="flex gap-2">
              {(['automatic', 'manual'] as const).map((gm) => (
                <button
                  key={gm}
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('set_gain_mode', { value: gm })}
                  className={`flex-1 rounded border px-3 py-1.5 uppercase disabled:opacity-40 ${
                    demoActive && rfLab.gain_mode === gm
                      ? 'border-cyan-400 bg-cyan-500/20 text-cyan-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  GAIN {gm}
                </button>
              ))}
            </div>
            <div>
              <div className="mb-1 flex justify-between text-[11px] text-slate-400">
                <span>MANUAL GAIN LADDER</span>
                <span className="text-slate-100">{demoActive ? `${(rfLab.gain_tenth_db / 10).toFixed(1)} dB` : 'N/A'}</span>
              </div>
              <div className="flex flex-wrap gap-1">
                {(demoActive ? rfLab.gain_ladder_tenth_db : []).map((g) => (
                  <button
                    key={g}
                    type="button"
                    onClick={() => void onPreviewAction('set_gain_tenth_db', { value: g })}
                    className={`rounded border px-1.5 py-0.5 text-[10px] ${
                      rfLab?.gain_mode === 'manual' && rfLab.gain_tenth_db === g
                        ? 'border-cyan-400 bg-cyan-500/20 text-cyan-200'
                        : 'border-[#00bfff]/55 bg-black text-slate-400'
                    }`}
                  >
                    {(g / 10).toFixed(1)}
                  </button>
                ))}
              </div>
            </div>
            <div className="flex flex-wrap gap-2 pt-2 border-t border-[#00bfff]/55">
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('toggle_rtl_agc')}
                className={`rounded border px-3 py-1.5 disabled:opacity-40 ${
                  demoActive && rfLab.rtl_agc
                    ? 'border-emerald-400 bg-emerald-500/15 text-emerald-200'
                    : 'border-[#00bfff]/55 bg-black text-slate-400'
                }`}
              >
                RTL AGC: {demoActive ? (rfLab.rtl_agc ? 'ON' : 'OFF') : 'N/A'}
              </button>
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('toggle_bias_tee')}
                className={`rounded border px-3 py-1.5 disabled:opacity-40 ${
                  demoActive && rfLab.bias_tee
                    ? 'border-amber-400 bg-amber-500/15 text-amber-200'
                    : 'border-[#00bfff]/55 bg-black text-slate-400'
                }`}
              >
                BIAS-T (4.5V): {demoActive ? (rfLab.bias_tee ? 'ON' : 'OFF') : 'N/A'}
              </button>
            </div>
          </div>

          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-3">
            <div className="flex items-center gap-2 font-bold text-slate-200">
              <Radio className="h-4 w-4 text-cyan-300" />
              SAMPLE RATE, PPM & TUNER IF BANDWIDTH
            </div>
            <div>
              <div className="mb-1 text-[10px] text-slate-400">SAMPLE RATE (SPS)</div>
              <div className="grid grid-cols-3 gap-1.5">
                {SAMPLE_RATES.map((sr) => (
                  <button
                    key={sr}
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('set_sample_rate', { value: sr })}
                    className={`rounded border px-2 py-1.5 disabled:opacity-40 ${
                      demoActive && rfLab.sample_rate_sps === sr
                        ? 'border-cyan-400 bg-cyan-500/20 text-cyan-200'
                        : 'border-[#00bfff]/55 bg-black text-slate-400'
                    }`}
                  >
                    {(sr / 1e6).toFixed(2)} MS/s
                  </button>
                ))}
              </div>
            </div>
            <div className="flex items-center gap-2">
              <span className="text-[11px] text-slate-400">FREQ PPM:</span>
              <input
                type="range"
                min={-100}
                max={100}
                value={demoActive ? rfLab.ppm : 0}
                disabled={!demoActive}
                onChange={(e) => void onPreviewAction('set_ppm', { value: Number(e.target.value) })}
                className="flex-1 accent-cyan-400 disabled:opacity-40"
              />
              <span className="w-16 text-right text-slate-100">{demoActive ? `${rfLab.ppm} ppm` : 'N/A'}</span>
            </div>
            <div>
              <div className="mb-1 text-[10px] text-slate-400">TUNER IF BANDWIDTH (rf_lab.hpp:27)</div>
              <div className="flex flex-wrap gap-1.5">
                {(demoActive ? rfLab.tuner_bandwidths_hz : [0]).map((bw) => (
                  <button
                    key={bw}
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('set_tuner_bw', { value: bw })}
                    className={`rounded border px-2 py-1 text-[11px] disabled:opacity-40 ${
                      demoActive && rfLab.tuner_bandwidth_applied_hz === bw
                        ? 'border-cyan-400 bg-cyan-500/20 text-cyan-200'
                        : 'border-[#00bfff]/55 bg-black text-slate-400'
                    }`}
                  >
                    {bw === 0 ? 'AUTO' : `${(bw / 1000).toFixed(0)} kHz`}
                  </button>
                ))}
              </div>
            </div>
          </div>
        </div>
      )}

      {/* MEASUREMENTS TAB */}
      {activeTab === 'measurements' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono space-y-3">
          <div className="flex items-center gap-2 text-xs font-bold text-slate-200">
            <Activity className="h-4 w-4 text-cyan-300" />
            RF MEASUREMENTS (RELATIVE dBFS — UNCALIBRATED)
          </div>
          <div className="grid grid-cols-2 gap-3 md:grid-cols-4 text-xs">
            {[
              ['PEAK LEVEL', demoActive ? `${rfLab.peak_dbfs.toFixed(1)} dBFS` : '—'],
              ['NOISE FLOOR', demoActive ? `${rfLab.noise_floor_dbfs.toFixed(1)} dBFS` : '—'],
              ['CHANNEL POWER', demoActive ? `${rfLab.channel_power_dbfs.toFixed(1)} dBFS` : '—'],
              ['OCCUPIED BW (OBW)', demoActive ? `${(rfLab.obw_hz / 1000).toFixed(1)} kHz` : '—'],
              ['MARKER A', demoActive ? `${(rfLab.marker_a_hz / 1e6).toFixed(4)} MHz` : '—'],
              ['MARKER B', demoActive ? `${(rfLab.marker_b_hz / 1e6).toFixed(4)} MHz` : '—'],
              ['DELTA (B - A)', demoActive ? `${((rfLab.marker_b_hz - rfLab.marker_a_hz) / 1000).toFixed(1)} kHz` : '—'],
              ['DRIVER', demoActive ? rfLab.driver_version : 'Not in /api/status'],
            ].map(([label, val]) => (
              <div key={label} className="rounded border border-[#00bfff]/55 bg-black p-3">
                <div className="text-[10px] text-slate-400">{label}</div>
                <div className="mt-1 text-base font-bold text-slate-100">{val}</div>
              </div>
            ))}
          </div>
        </div>
      )}

      {/* RECORDS TAB */}
      {activeTab === 'records' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-3 font-mono text-xs">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <div className="flex items-center gap-2 font-bold text-slate-200">
              <Camera className="h-4 w-4 text-cyan-300" />
              MEASUREMENT SNAPSHOT RECORDS
            </div>
            <div className="flex items-center gap-2">
              <input
                type="text"
                value={recordNote}
                onChange={(e) => setRecordNote(e.target.value)}
                placeholder="Snapshot note..."
                disabled={!demoActive}
                className="rounded border border-[#00bfff]/55 bg-black px-2.5 py-1 text-xs text-slate-100 disabled:opacity-40"
              />
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => {
                  void onPreviewAction('save_record', { value: recordNote });
                  setRecordNote('');
                }}
                className="rounded border border-cyan-500/40 bg-cyan-500/15 px-3 py-1 font-semibold text-cyan-200 disabled:opacity-40"
              >
                SAVE SNAPSHOT
              </button>
            </div>
          </div>
          {demoActive && rfLab.records.length > 0 ? (
            <div className="space-y-1.5">
              {rfLab.records.map((rec) => (
                <div
                  key={rec.id}
                  className="flex flex-wrap items-center justify-between gap-2 rounded border border-[#00bfff]/55 bg-black px-3 py-2"
                >
                  <span className="font-bold text-cyan-300">{(rec.frequency_hz / 1e6).toFixed(4)} MHz</span>
                  <span className="text-slate-200">{rec.note}</span>
                  <span className="text-emerald-300">Peak {rec.peak_dbfs.toFixed(1)} dBFS</span>
                  <span className="text-slate-400">Floor {rec.noise_floor_dbfs.toFixed(1)} dBFS</span>
                  <span className="text-slate-400">OBW {(rec.obw_hz / 1000).toFixed(1)} kHz</span>
                </div>
              ))}
            </div>
          ) : (
            <div className="rounded border border-[#00bfff]/55 bg-black p-6 text-center text-slate-400">
              No measurement records available.
            </div>
          )}
        </div>
      )}
    </div>
  );
};

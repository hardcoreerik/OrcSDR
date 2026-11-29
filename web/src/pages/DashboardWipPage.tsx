import React, { useEffect, useState } from 'react';
import {
  Wrench,
  FileCode2,
  AlertTriangle,
  ChevronLeft,
  ChevronRight,
  Radio,
  Image as ImageIcon,
} from 'lucide-react';
import { CATEGORY_LABELS, type DashboardEntry } from '../data/dashboards';
import type { ConnectionMode, FirmwareStatus, SstvStatus } from '../types/orcsdr';
import { fetchSstvStatus } from '../services/api';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';

interface DashboardWipPageProps {
  entry: DashboardEntry;
  status: FirmwareStatus | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onOpenFm: () => void;
}

const NOAA_WX_CHANNELS = [
  { label: 'WX1', hz: 162550000 },
  { label: 'WX2', hz: 162400000 },
  { label: 'WX3', hz: 162475000 },
  { label: 'WX4', hz: 162425000 },
  { label: 'WX5', hz: 162450000 },
  { label: 'WX6', hz: 162500000 },
  { label: 'WX7', hz: 162525000 },
];

const MARINE_QUICK_CHANNELS = [
  { label: 'Ch 16 (Distress)', hz: 156800000 },
  { label: 'Ch 09 (Calling)', hz: 156450000 },
  { label: 'Ch 13 (Bridge)', hz: 156650000 },
  { label: 'Ch 22A (USCG)', hz: 157100000 },
];

export const DashboardWipPage: React.FC<DashboardWipPageProps> = ({
  entry,
  status,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onOpenFm,
}) => {
  const [selectedViewIdx, setSelectedViewIdx] = useState(0);
  const [sstv, setSstv] = useState<SstvStatus | null>(null);

  useEffect(() => {
    setSelectedViewIdx(0);
  }, [entry.id]);

  // SSTV already has real read-only GET /api/sstv & /api/sstv/preview routes in web_console.cpp
  useEffect(() => {
    if (entry.id !== 'sstv') return;
    let cancelled = false;
    const load = async () => {
      const res = await fetchSstvStatus();
      if (!cancelled) setSstv(res.ok ? res.data : null);
    };
    void load();
    const timer = window.setInterval(() => void load(), 3000);
    return () => {
      cancelled = true;
      window.clearInterval(timer);
    };
  }, [entry.id]);

  const currentViewName = entry.firmwareViews[selectedViewIdx] ?? entry.firmwareViews[0];
  const activeMatchesMode = status?.mode?.toLowerCase() === entry.id;

  return (
    <div className="space-y-5">
      {/* Header & Honest WIP Notice */}
      <div className="flex flex-col md:flex-row md:items-center justify-between gap-3 pb-3 border-b border-[#00bcff]/20">
        <div>
          <div className="flex items-center gap-2.5 flex-wrap">
            <h1 className="orc-display text-xl sm:text-2xl font-bold tracking-wide text-white">
              {entry.title}
            </h1>
            <span className="text-xs orc-tabular text-[#ff9a2e] inline-flex items-center gap-1">
              <Wrench className="w-3.5 h-3.5" />
              Work In Progress
            </span>
          </div>
          <p className="text-xs sm:text-sm text-[#8fa6b8] mt-0.5">
            {entry.subtitle} · {CATEGORY_LABELS[entry.category]} · {entry.defaultFreqLabel}
          </p>
        </div>

        <div className="flex flex-wrap items-center gap-2">
          {entry.firmwareOpenSupported ? (
            <button
              type="button"
              onClick={() => void onFirmwareAction(`open=${entry.id}`)}
              className={`min-h-[40px] px-3.5 rounded border text-xs font-semibold transition-colors ${
                activeMatchesMode
                  ? 'border-[#6bff00]/65 bg-[#0c2315] text-[#6bff00]'
                  : 'border-[#00bcff]/55 bg-[#091b2b] text-[#7ad7ff] hover:text-white'
              }`}
            >
              {activeMatchesMode
                ? `Active Receiver Mode (${entry.id})`
                : `Switch Receiver to ${entry.title} (open=${entry.id})`}
            </button>
          ) : (
            <span className="text-xs orc-tabular text-[#ff9a2e]">
              open={entry.id} not yet in Tab5 web_command.hpp
            </span>
          )}
          <button
            type="button"
            onClick={onOpenFm}
            className="min-h-[40px] px-3 rounded border border-[#00bcff]/30 bg-[#08131f] text-xs font-medium text-[#d4e1ec] hover:border-[#00bcff]"
          >
            Back to FM Radio
          </button>
        </div>
      </div>

      {/* Firmware View Blueprint Tabs (real enums from Tab5 headers) */}
      <div className="flex items-center gap-1.5 overflow-x-auto pb-1" role="tablist">
        {entry.firmwareViews.map((v, idx) => {
          const active = idx === selectedViewIdx;
          return (
            <button
              key={v}
              type="button"
              role="tab"
              aria-selected={active}
              onClick={() => setSelectedViewIdx(idx)}
              className={`min-h-[38px] px-3 rounded text-xs font-semibold whitespace-nowrap border transition-colors ${
                active
                  ? 'bg-[#0e2436] text-[#29c7ff] border-[#00bcff]/50'
                  : 'bg-[#071019] text-[#8fa6b8] border-[#00bcff]/15 hover:text-white'
              }`}
            >
              {v}
            </button>
          );
        })}
      </div>

      {/* Main Responsive Two-Column Stage */}
      <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-start">
        {/* Left / Primary: Shared Live Receiver Monitor + Mode-Specific Available Hooks */}
        <div className="lg:col-span-7 space-y-4">
          <section className="orc-panel rounded-lg p-4 sm:p-5 space-y-4">
            <div className="flex flex-wrap items-center justify-between gap-2 pb-3 border-b border-[#00bcff]/15">
              <div>
                <div className="orc-display text-xs tracking-wider text-[#29c7ff]">
                  SHARED RECEIVER MONITOR · VIEW: {currentViewName.toUpperCase()}
                </div>
                <div className="mt-1 text-2xl font-bold orc-tabular text-white">
                  {status
                    ? status.frequency_hz >= 1_000_000
                      ? `${(status.frequency_hz / 1_000_000).toFixed(3)} MHz`
                      : `${(status.frequency_hz / 1_000).toFixed(1)} kHz`
                    : '—'}
                </div>
              </div>
              <div className="flex items-center gap-2">
                <button
                  type="button"
                  onClick={() => void onFirmwareAction('step_down')}
                  className="min-h-[40px] px-2.5 inline-flex items-center gap-1 rounded border border-[#00bcff]/30 bg-[#091826] text-xs font-semibold hover:border-[#00bcff]"
                >
                  <ChevronLeft className="w-3.5 h-3.5" />
                  STEP −
                </button>
                <button
                  type="button"
                  onClick={() => void onFirmwareAction('step_up')}
                  className="min-h-[40px] px-2.5 inline-flex items-center gap-1 rounded border border-[#00bcff]/30 bg-[#091826] text-xs font-semibold hover:border-[#00bcff]"
                >
                  STEP +
                  <ChevronRight className="w-3.5 h-3.5" />
                </button>
              </div>
            </div>

            {/* Real tune= quick channels for Weather and Marine (since they use shared browse/wx tuner!) */}
            {entry.id === 'weather' && (
              <div className="space-y-2">
                <div className="text-xs orc-display tracking-wider text-[#6bff00]">
                  NOAA WEATHER CHANNELS (REAL tune= ACTION)
                </div>
                <div className="grid grid-cols-2 sm:grid-cols-4 gap-2">
                  {NOAA_WX_CHANNELS.map((ch) => {
                    const active = status?.frequency_hz === ch.hz;
                    return (
                      <button
                        key={ch.label}
                        type="button"
                        onClick={() => void onFirmwareAction(`tune=${ch.hz}`)}
                        className={`min-h-[42px] px-2.5 rounded border text-xs orc-tabular flex items-center justify-between ${
                          active
                            ? 'border-[#6bff00]/65 bg-[#0c2315] text-[#6bff00]'
                            : 'border-[#00bcff]/25 bg-[#08131f] text-[#d4e1ec] hover:border-[#00bcff]'
                        }`}
                      >
                        <span className="font-semibold">{ch.label}</span>
                        <span>{(ch.hz / 1_000_000).toFixed(3)}</span>
                      </button>
                    );
                  })}
                </div>
              </div>
            )}

            {entry.id === 'marine' && (
              <div className="space-y-2">
                <div className="text-xs orc-display tracking-wider text-[#6bff00]">
                  VHF MARINE CHANNELS (REAL tune= ACTION)
                </div>
                <div className="grid grid-cols-2 gap-2">
                  {MARINE_QUICK_CHANNELS.map((ch) => {
                    const active = status?.frequency_hz === ch.hz;
                    return (
                      <button
                        key={ch.label}
                        type="button"
                        onClick={() => void onFirmwareAction(`tune=${ch.hz}`)}
                        className={`min-h-[42px] px-3 rounded border text-xs orc-tabular flex items-center justify-between ${
                          active
                            ? 'border-[#6bff00]/65 bg-[#0c2315] text-[#6bff00]'
                            : 'border-[#00bcff]/25 bg-[#08131f] text-[#d4e1ec] hover:border-[#00bcff]'
                        }`}
                      >
                        <span className="font-semibold">{ch.label}</span>
                        <span>{(ch.hz / 1_000_000).toFixed(3)}</span>
                      </button>
                    );
                  })}
                </div>
              </div>
            )}

            {/* SSTV already has live read-only GET /api/sstv & /api/sstv/preview in firmware */}
            {entry.id === 'sstv' && (
              <div className="rounded border border-[#00bcff]/25 bg-[#060d15] p-4 space-y-2">
                <div className="flex items-center justify-between text-xs">
                  <span className="orc-display tracking-wider text-[#6bff00] inline-flex items-center gap-1.5">
                    <ImageIcon className="w-3.5 h-3.5" />
                    LATEST FINISHED SSTV SNAPSHOT (GET /api/sstv)
                  </span>
                  <span className="orc-tabular text-[#8fa6b8]">Read-only firmware endpoint</span>
                </div>
                {sstv && !sstv.none ? (
                  <div className="flex flex-col sm:flex-row items-start gap-4 pt-2">
                    <img
                      src={`/api/sstv/preview?s=${sstv.serial ?? 0}`}
                      alt="Latest SSTV preview"
                      className="w-32 h-24 object-contain border border-[#00bcff]/30 bg-black"
                      referrerPolicy="no-referrer"
                    />
                    <div className="text-xs orc-tabular space-y-1 text-[#d4e1ec]">
                      <div>Mode: {sstv.mode}</div>
                      <div>
                        Size: {sstv.width}×{sstv.height} (rows {sstv.rows})
                      </div>
                      <div>File: {sstv.filename || '—'}</div>
                    </div>
                  </div>
                ) : (
                  <p className="text-xs text-[#8fa6b8]">
                    API returned <code className="orc-tabular">{'{"none":true}'}</code> — no
                    finished SSTV image published yet.
                  </p>
                )}
              </div>
            )}

            <SpectrumWaterfall
              binsRef={binsRef}
              frequencyHz={status?.frequency_hz ?? 89700000}
              spanHz={status?.span_hz ?? 960000}
              filterBandwidthHz={status?.filter_bandwidth_hz ?? 180000}
              defaultPalette={entry.id === 'lora' ? 'TURBO' : 'CLASSIC'}
              compact
              onTuneHz={(hz) => void onFirmwareAction(`tune=${hz}`)}
            />
          </section>
        </div>

        {/* Right: Honest Stage Status, Source Evidence, and Firmware API Gaps */}
        <div className="lg:col-span-5 space-y-4">
          <section className="orc-panel rounded-lg p-4 sm:p-5 space-y-3">
            <div className="flex items-center gap-2 text-xs orc-display tracking-wider text-[#ff9a2e]">
              <Radio className="w-4 h-4 shrink-0" />
              STAGE STATUS & FIRMWARE NOTES
            </div>
            <p className="text-xs sm:text-sm text-[#c8d8e4] leading-relaxed">
              {entry.firmwareNotes}
            </p>
            <div className="text-xs orc-tabular text-[#8fa6b8] pt-2 border-t border-[#00bcff]/15 space-y-1">
              <div>
                Dedicated Tab5 UI screen:{' '}
                <span className="text-white">
                  {entry.dedicatedTab5Screen ? 'Yes' : 'No (uses shared radio_ui_service)'}
                </span>
              </div>
              <div>
                Current backend:{' '}
                <span className={connectionMode === 'simulated' ? 'text-[#ff9a2e]' : 'text-[#6bff00]'}>
                  {connectionMode === 'simulated' ? 'Simulated Preview' : connectionMode}
                </span>
              </div>
              <div>
                Web UI stage: <span className="text-[#ff9a2e]">Placeholder / WIP Scaffold</span>
              </div>
            </div>
          </section>

          <section className="orc-panel rounded-lg p-4 sm:p-5 space-y-2.5">
            <div className="flex items-center gap-2 text-xs orc-display tracking-wider text-[#29c7ff]">
              <FileCode2 className="w-4 h-4 shrink-0" />
              VERIFIED SOURCE EVIDENCE
            </div>
            <ul className="space-y-1 text-xs orc-tabular text-[#b7cad8]">
              {entry.sourceFiles.map((file) => (
                <li key={file} className="truncate" title={file}>
                  {file}
                </li>
              ))}
            </ul>
          </section>

          <section className="orc-panel rounded-lg p-4 sm:p-5 space-y-2.5">
            <div className="flex items-center gap-2 text-xs orc-display tracking-wider text-[#ff9a2e]">
              <AlertTriangle className="w-4 h-4 shrink-0" />
              FIRMWARE API GAPS FOR FULL PARITY
            </div>
            <ul className="space-y-1.5 text-xs text-[#c8d8e4] list-disc pl-4">
              {entry.apiGaps.map((gap) => (
                <li key={gap}>{gap}</li>
              ))}
            </ul>
          </section>
        </div>
      </div>
    </div>
  );
};

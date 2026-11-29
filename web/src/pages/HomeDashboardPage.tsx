import React, { useState } from 'react';
import { ChevronLeft, ChevronRight, Hash, FileCode2, AlertCircle } from 'lucide-react';
import {
  CATEGORY_LABELS,
  DASHBOARDS,
  SKIPPED_IMPORT_AUDIT,
} from '../data/dashboards';
import type {
  ConnectionMode,
  DashboardCategory,
  DashboardId,
  FirmwareStatus,
} from '../types/orcsdr';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';
import { FrequencyKeypadModal } from '../components/FrequencyKeypadModal';
import { normalizeFirmwareMode } from '../utils/firmwareContract';

interface HomeDashboardPageProps {
  status: FirmwareStatus | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

const FILTER_CATEGORIES: Array<'all' | Exclude<DashboardCategory, 'core'>> = [
  'all',
  'audio',
  'digital',
  'aviation',
  'utility',
  'system',
];

function formatVfoFreq(hz?: number): { value: string; unit: string } {
  if (!hz) return { value: '—', unit: 'MHz' };
  if (hz >= 1_000_000) return { value: (hz / 1_000_000).toFixed(3), unit: 'MHz' };
  return { value: (hz / 1_000).toFixed(1), unit: 'kHz' };
}

export const HomeDashboardPage: React.FC<HomeDashboardPageProps> = ({
  status,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onNavigate,
}) => {
  const [category, setCategory] = useState<'all' | Exclude<DashboardCategory, 'core'>>('all');
  const [keypadOpen, setKeypadOpen] = useState(false);
  const [auditOpen, setAuditOpen] = useState(false);

  const freq = formatVfoFreq(status?.frequency_hz);
  const modeInfo = normalizeFirmwareMode(status?.mode);
  const isDisconnected = connectionMode === 'disconnected';
  const registeredDashboards = DASHBOARDS.filter((d) => d.id !== 'home');
  const visibleDashboards =
    category === 'all'
      ? registeredDashboards
      : registeredDashboards.filter((d) => d.category === category);

  return (
    <div className="space-y-6">
      {/* Smart VFO Hero & Live Spectrum */}
      <section className="orc-panel rounded-lg p-4 sm:p-5 space-y-4">
        <div className="flex flex-col lg:flex-row lg:items-center justify-between gap-4 pb-4 border-b border-[#00bcff]/15">
          <div>
            <div className="text-xs orc-display tracking-wider text-[#29c7ff]">
              SMART VFO · HOME WORKSPACE
            </div>
            <div className="mt-1 flex items-baseline gap-2.5 flex-wrap">
              <button
                type="button"
                onClick={() => setKeypadOpen(true)}
                className="inline-flex items-baseline gap-2 hover:text-[#6bff00] transition-colors"
                title="Direct frequency entry"
              >
                <span className="text-4xl sm:text-5xl font-bold orc-tabular text-white">
                  {freq.value}
                </span>
                <span className="text-lg font-semibold orc-tabular text-[#6bff00]">
                  {freq.unit}
                </span>
              </button>
              <span className="text-xs orc-tabular text-[#8fa6b8]">
                {modeInfo.display} · Span{' '}
                {status ? `${(status.span_hz / 1_000_000).toFixed(2)} MHz` : '—'} · Signal{' '}
                {status ? `${status.signal_dbfs.toFixed(1)} dBFS` : '—'}
              </span>
            </div>
          </div>

          {/* Direct VFO Controls wired to real POST /api/action */}
          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              disabled={isDisconnected}
              onClick={() => void onFirmwareAction('step_down')}
              className="min-h-[42px] px-3 inline-flex items-center gap-1 rounded border border-[#00bcff]/35 bg-[#091826] text-xs font-semibold text-white hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
            >
              <ChevronLeft className="w-3.5 h-3.5" />
              STEP −
            </button>
            <button
              type="button"
              disabled={isDisconnected}
              onClick={() => setKeypadOpen(true)}
              className="min-h-[42px] px-3 inline-flex items-center gap-1.5 rounded border border-[#00bcff]/55 bg-[#0c2235] text-xs font-semibold text-[#7ad7ff] hover:text-white disabled:opacity-40 disabled:cursor-not-allowed"
            >
              <Hash className="w-3.5 h-3.5" />
              TUNE
            </button>
            <button
              type="button"
              disabled={isDisconnected}
              onClick={() => void onFirmwareAction('step_up')}
              className="min-h-[42px] px-3 inline-flex items-center gap-1 rounded border border-[#00bcff]/35 bg-[#091826] text-xs font-semibold text-white hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
            >
              STEP +
              <ChevronRight className="w-3.5 h-3.5" />
            </button>
            <button
              type="button"
              disabled={isDisconnected}
              onClick={() => void onFirmwareAction('span_down')}
              className="min-h-[42px] px-3 rounded border border-[#00bcff]/25 bg-[#08131f] text-xs font-semibold orc-tabular text-[#d4e1ec] hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
            >
              SPAN −
            </button>
            <button
              type="button"
              disabled={isDisconnected}
              onClick={() => void onFirmwareAction('span_up')}
              className="min-h-[42px] px-3 rounded border border-[#00bcff]/25 bg-[#08131f] text-xs font-semibold orc-tabular text-[#d4e1ec] hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
            >
              SPAN +
            </button>
          </div>
        </div>

        <SpectrumWaterfall
          binsRef={binsRef}
          frequencyHz={status?.frequency_hz ?? 89700000}
          spanHz={status?.span_hz ?? 960000}
          filterBandwidthHz={status?.filter_bandwidth_hz ?? 180000}
          defaultPalette="CLASSIC"
          compact
          onTuneHz={(hz) => void onFirmwareAction(`tune=${hz}`)}
        />
      </section>

      {/* Recent Dashboards (from /api/status recent[]) */}
      {status?.recent && status.recent.length > 0 && (
        <section className="space-y-2.5">
          <div className="flex items-center justify-between">
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
              LAST USED DASHBOARDS
            </h2>
            <span className="text-xs orc-tabular text-[#7c96aa]">
              From /api/status recent[] ({connectionMode === 'simulated' ? 'simulated' : 'device'})
            </span>
          </div>
          <div className="flex flex-wrap gap-2">
            {status.recent.map((item) => (
              <button
                key={item.id}
                type="button"
                onClick={() => onNavigate(item.id as DashboardId)}
                className="min-h-[40px] px-3.5 rounded border border-[#00bcff]/30 bg-[#08131f] text-xs font-semibold orc-display tracking-wide text-[#e8eef4] hover:border-[#6bff00]/65 hover:text-[#6bff00] transition-colors"
              >
                {item.title}
              </button>
            ))}
          </div>
        </section>
      )}

      {/* All 21 Registered Dashboards Launcher */}
      <section className="space-y-3">
        <div className="flex flex-col sm:flex-row sm:items-center justify-between gap-3">
          <div>
            <h2 className="orc-display text-base font-bold tracking-wide text-white">
              All OrcSDR Dashboards
            </h2>
            <p className="text-xs text-[#8fa6b8]">
              21 registered entries verified from apps/orcsdr-tab5/ui/dashboard_registry.cpp
            </p>
          </div>
          <div className="flex flex-wrap items-center gap-1 bg-[#071019] p-1 rounded border border-[#00bcff]/20">
            {FILTER_CATEGORIES.map((cat) => {
              const selected = category === cat;
              return (
                <button
                  key={cat}
                  type="button"
                  onClick={() => setCategory(cat)}
                  className={`min-h-[34px] px-2.5 rounded text-xs font-medium whitespace-nowrap transition-colors ${
                    selected
                      ? 'bg-[#0e2436] text-[#29c7ff] border border-[#00bcff]/45'
                      : 'text-[#8fa6b8] hover:text-white border border-transparent'
                  }`}
                >
                  {cat === 'all' ? 'All (21)' : CATEGORY_LABELS[cat]}
                </button>
              );
            })}
          </div>
        </div>

        <div className="grid grid-cols-1 sm:grid-cols-2 xl:grid-cols-3 gap-3">
          {visibleDashboards.map((entry) => (
            <button
              key={entry.id}
              type="button"
              onClick={() => onNavigate(entry.id)}
              className={`text-left rounded-lg p-4 transition-colors flex flex-col justify-between gap-3 ${
                entry.webStatus === 'implemented'
                  ? 'orc-panel-active hover:border-[#6bff00]'
                  : 'orc-panel hover:border-[#00bcff]/55'
              }`}
            >
              <div>
                <div className="flex items-baseline justify-between gap-2">
                  <h3 className="orc-display text-base font-bold tracking-wide text-white">
                    {entry.title}
                  </h3>
                  <span
                    className={`text-[11px] orc-tabular shrink-0 ${
                      entry.webStatus === 'implemented' ? 'text-[#6bff00]' : 'text-[#ff9a2e]'
                    }`}
                  >
                    {entry.webStatus === 'implemented' ? 'Stage 1 Ready' : 'WIP Scaffold'}
                  </span>
                </div>
                <p className="mt-1 text-xs text-[#9eb7c9]">{entry.subtitle}</p>
              </div>

              <div className="pt-2.5 border-t border-[#00bcff]/15 flex items-center justify-between gap-2 text-[11px] orc-tabular text-[#7c96aa]">
                <span className="truncate">{entry.defaultFreqLabel}</span>
                <span className="shrink-0">
                  {CATEGORY_LABELS[entry.category]} ·{' '}
                  {entry.firmwareOpenSupported ? 'open=' : 'No LAN open'}
                </span>
              </div>
            </button>
          ))}
        </div>
      </section>

      {/* Evidence-Backed Source & Skipped-Files Audit Drawer */}
      <section className="orc-panel rounded-lg p-4 sm:p-5">
        <button
          type="button"
          onClick={() => setAuditOpen((o) => !o)}
          className="w-full flex items-center justify-between gap-3 text-left"
          aria-expanded={auditOpen}
        >
          <div className="flex items-center gap-2.5">
            <FileCode2 className="w-4 h-4 text-[#29c7ff] shrink-0" />
            <div>
              <h2 className="orc-display text-sm font-semibold tracking-wider text-white">
                Imported Source Inventory & Skipped-Files Audit
              </h2>
              <p className="text-xs text-[#8fa6b8]">
                {SKIPPED_IMPORT_AUDIT.skippedCountNote}
              </p>
            </div>
          </div>
          <span className="text-xs orc-tabular text-[#29c7ff] shrink-0">
            {auditOpen ? 'Hide details' : 'Show details'}
          </span>
        </button>

        {auditOpen && (
          <div className="mt-4 pt-4 border-t border-[#00bcff]/15 grid grid-cols-1 lg:grid-cols-3 gap-4 text-xs">
            <div className="space-y-1.5">
              <h3 className="orc-display tracking-wider text-[#6bff00]">VERIFIED PRESENT</h3>
              <ul className="space-y-1 text-[#b7cad8] list-disc pl-4">
                {SKIPPED_IMPORT_AUDIT.verifiedPresent.map((item) => (
                  <li key={item}>{item}</li>
                ))}
              </ul>
            </div>
            <div className="space-y-1.5">
              <h3 className="orc-display tracking-wider text-[#ff9a2e] inline-flex items-center gap-1.5">
                <AlertCircle className="w-3.5 h-3.5" />
                MISSING FROM IMPORT (915 SKIPPED)
              </h3>
              <ul className="space-y-1 text-[#b7cad8] list-disc pl-4">
                {SKIPPED_IMPORT_AUDIT.missingFromImport.map((item) => (
                  <li key={item}>{item}</li>
                ))}
              </ul>
            </div>
            <div className="space-y-1.5">
              <h3 className="orc-display tracking-wider text-[#29c7ff]">
                AUXILIARY NON-REGISTRY SCREENS
              </h3>
              <ul className="space-y-1 text-[#b7cad8] list-disc pl-4">
                {SKIPPED_IMPORT_AUDIT.auxiliaryNonRegistryScreens.map((item) => (
                  <li key={item}>{item}</li>
                ))}
              </ul>
            </div>
          </div>
        )}
      </section>

      <FrequencyKeypadModal
        open={keypadOpen}
        title="ENTER VFO FREQUENCY"
        minMhz={0.024}
        maxMhz={1766.0}
        initialMhz={status ? status.frequency_hz / 1_000_000 : 146.52}
        onClose={() => setKeypadOpen(false)}
        onSubmitHz={(hz) => void onFirmwareAction(`tune=${hz}`)}
      />
    </div>
  );
};

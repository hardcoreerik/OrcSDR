import React, { useState } from 'react';
import {
  Menu,
  X,
  Volume2,
  VolumeX,
  Headphones,
  ExternalLink,
  ChevronDown,
  ChevronUp,
  Radio,
  AlertTriangle,
  Cpu,
} from 'lucide-react';
import {
  CATEGORY_LABELS,
  DASHBOARDS,
  findDashboard,
  type DashboardEntry,
} from '../data/dashboards';
import type {
  AudioStreamState,
  ConnectionMode,
  DashboardCategory,
  DashboardId,
  FirmwareStatus,
} from '../types/orcsdr';

import {
  formatBatteryPercent,
  normalizeFirmwareMode,
  volumeToPercent,
} from '../utils/firmwareContract';

interface AppShellProps {
  activeId: DashboardId | 'dsp_lab';
  onSelectDashboard: (id: DashboardId | 'dsp_lab') => void;
  status: FirmwareStatus | null;
  connectionMode: ConnectionMode;
  rttMs: number | null;
  stale: boolean;
  audioState: AudioStreamState;
  actionError?: string | null;
  onDismissActionError?: () => void;
  onToggleListen: () => void;
  onVolumeUp: () => void;
  onVolumeDown: () => void;
  onSoundToggle: () => void;
  children: React.ReactNode;
}

const CATEGORIES: Array<'all' | DashboardCategory> = [
  'all',
  'core',
  'audio',
  'digital',
  'aviation',
  'utility',
  'system',
];

function formatFreqCompact(hz?: number): string {
  if (!hz) return '—';
  if (hz >= 1_000_000) return `${(hz / 1_000_000).toFixed(3)} MHz`;
  return `${(hz / 1_000).toFixed(1)} kHz`;
}

export const AppShell: React.FC<AppShellProps> = ({
  activeId,
  onSelectDashboard,
  status,
  connectionMode,
  rttMs,
  stale,
  audioState,
  actionError,
  onDismissActionError,
  onToggleListen,
  onVolumeUp,
  onVolumeDown,
  onSoundToggle,
  children,
}) => {
  const [drawerOpen, setDrawerOpen] = useState(false);
  const [catFilter, setCatFilter] = useState<'all' | DashboardCategory>('all');
  const [volumeOpen, setVolumeOpen] = useState(false);

  const activeDashboard =
    activeId === 'dsp_lab'
      ? { title: 'DSP & SPECTRUM LAB (PROTOTYPE)', id: 'dsp_lab' }
      : findDashboard(activeId);
  const modeInfo = normalizeFirmwareMode(status?.mode);
  const volumePct = status ? volumeToPercent(status.volume) : null;
  const batteryText = formatBatteryPercent(status?.battery_percent);
  const isDisconnected = connectionMode === 'disconnected';

  const filteredDashboards =
    catFilter === 'all'
      ? DASHBOARDS
      : DASHBOARDS.filter((d) => d.category === catFilter);

  const handleNavClick = (entry: DashboardEntry) => {
    onSelectDashboard(entry.id);
    setDrawerOpen(false);
  };

  const listenLabel =
    audioState === 'off'
      ? modeInfo.audioSupported
        ? 'Listen Here'
        : 'Audio Idle'
      : audioState === 'live'
        ? modeInfo.audioSupported
          ? 'Audio Live'
          : 'Audio Silent'
        : audioState === 'error'
          ? 'Audio Error'
          : 'Connecting…';

  const statusTone =
    connectionMode === 'disconnected' || stale
      ? 'text-[#ff9a2e]'
      : connectionMode === 'simulated'
        ? 'text-[#ff9a2e]'
        : 'text-[#6bff00]';

  const statusText =
    connectionMode === 'disconnected'
      ? 'Disconnected'
      : stale
        ? 'Data Stale'
        : connectionMode === 'simulated'
          ? 'Simulated Preview'
          : connectionMode === 'hardware'
            ? 'Device (Capabilities Unverified)'
            : 'Connecting…';

  const renderSidebarContent = () => (
    <div className="flex h-full flex-col bg-[#060c14] border-r border-[#00bcff]/20">
      {/* Brand header inside drawer on mobile */}
      <div className="flex items-center justify-between px-4 py-3 border-b border-[#00bcff]/20 lg:hidden">
        <div className="flex items-center gap-2.5">
          <img
            src="/badge.png"
            alt="OrcSDR badge"
            className="h-8 w-8 rounded"
            referrerPolicy="no-referrer"
          />
          <span className="orc-display text-base font-bold tracking-wider text-[#6bff00]">
            ORCSDR
          </span>
        </div>
        <button
          type="button"
          onClick={() => setDrawerOpen(false)}
          className="min-h-[44px] min-w-[44px] inline-flex items-center justify-center rounded border border-[#00bcff]/25 text-[#8fa6b8] hover:text-white"
          aria-label="Close dashboard navigation"
        >
          <X className="w-5 h-5" />
        </button>
      </div>

      {/* Category filter bar */}
      <div className="p-3 border-b border-[#00bcff]/15">
        <div className="grid grid-cols-3 gap-1">
          {CATEGORIES.map((cat) => {
            const active = catFilter === cat;
            return (
              <button
                key={cat}
                type="button"
                onClick={() => setCatFilter(cat)}
                className={`min-h-[34px] rounded px-2 text-xs font-medium whitespace-nowrap transition-colors ${
                  active
                    ? 'bg-[#0e2234] text-[#29c7ff] border border-[#00bcff]/50'
                    : 'text-[#8fa6b8] hover:text-white hover:bg-[#0b1623] border border-transparent'
                }`}
              >
                {cat === 'all' ? 'All (22)' : CATEGORY_LABELS[cat]}
              </button>
            );
          })}
        </div>
      </div>

      {/* Dashboard list */}
      <nav className="flex-1 overflow-y-auto px-2.5 py-2 space-y-0.5" aria-label="OrcSDR Dashboards">
        {filteredDashboards.map((entry) => {
          const isCurrent = entry.id === activeId;
          return (
            <button
              key={entry.id}
              type="button"
              onClick={() => handleNavClick(entry)}
              className={`w-full min-h-[42px] flex items-center justify-between gap-2 rounded px-3 py-2 text-left transition-colors ${
                isCurrent
                  ? 'bg-[#0c2315] text-[#6bff00] border border-[#6bff00]/45'
                  : 'text-[#d4e1ec] hover:bg-[#0b1724] border border-transparent'
              }`}
            >
              <div className="min-w-0">
                <div className="orc-display text-sm font-semibold tracking-wide truncate">
                  {entry.title}
                </div>
                <div className="text-[11px] text-[#7c96aa] truncate">
                  {entry.defaultFreqLabel}
                </div>
              </div>
              <span
                className={`text-[10px] orc-tabular shrink-0 ${
                  entry.webStatus === 'implemented'
                    ? 'text-[#6bff00]'
                    : entry.webStatus === 'overview'
                      ? 'text-[#29c7ff]'
                      : 'text-[#7c96aa]'
                }`}
              >
                {entry.webStatus === 'implemented'
                  ? 'STAGE 1'
                  : entry.webStatus === 'overview'
                    ? 'VFO'
                    : 'WIP'}
              </span>
            </button>
          );
        })}
      </nav>

      {/* Isolated Prototype Lab & Legacy Mission Control links */}
      <div className="p-3 border-t border-[#00bcff]/20 space-y-2 text-xs">
        <button
          type="button"
          onClick={() => {
            onSelectDashboard('dsp_lab');
            setDrawerOpen(false);
          }}
          className={`w-full min-h-[40px] flex items-center justify-between rounded border px-3 transition-colors ${
            activeId === 'dsp_lab'
              ? 'border-[#6bff00]/60 bg-[#0c2315] text-[#6bff00]'
              : 'border-[#ff9a2e]/35 bg-[#151008] text-[#ffd29d] hover:border-[#ff9a2e]'
          }`}
        >
          <span className="inline-flex items-center gap-1.5 font-medium">
            <Cpu className="w-3.5 h-3.5 shrink-0" />
            DSP &amp; Spectrum Lab
          </span>
          <span className="text-[10px] orc-tabular opacity-85">PROTO</span>
        </button>
        <a
          href="/legacy"
          className="min-h-[40px] flex items-center justify-between rounded border border-[#00bcff]/25 bg-[#09131e] px-3 text-[#8fa6b8] hover:text-white hover:border-[#00bcff]/60 transition-colors"
        >
          <span>Legacy TV Console</span>
          <ExternalLink className="w-3.5 h-3.5 shrink-0" />
        </a>
        <div className="flex items-center justify-between text-[11px] orc-tabular text-[#6d8699] px-1">
          <span>{status?.wifi_ip || 'No LAN IP'}</span>
          <span>
            {batteryText !== '—' ? `BAT ${batteryText} · ` : ''}
            {rttMs ? `${rttMs} ms` : '—'}
          </span>
        </div>
      </div>
    </div>
  );

  return (
    <div className="min-h-screen flex flex-col bg-[#04070c] text-[#e8eef4]">
      {/* Top Instrument Header — concise 3-zone bar, mobile height <= 56px */}
      <header className="sticky top-0 z-30 h-14 flex items-center justify-between gap-4 px-3 sm:px-5 bg-[#050b12]/95 backdrop-blur border-b border-[#00bcff]/25">
        {/* Zone 1: Menu + Brand + Active Dashboard */}
        <div className="flex items-center gap-2.5 min-w-0 shrink-0">
          <button
            type="button"
            onClick={() => setDrawerOpen(true)}
            className="lg:hidden min-h-[44px] min-w-[44px] inline-flex items-center justify-center rounded border border-[#00bcff]/25 text-[#d4e1ec] hover:border-[#00bcff]"
            aria-label="Open dashboards menu"
          >
            <Menu className="w-5 h-5" />
          </button>
          <button
            type="button"
            onClick={() => onSelectDashboard('home')}
            className="flex items-center gap-2.5 text-left whitespace-nowrap shrink-0"
          >
            <img
              src="/badge.png"
              alt="OrcSDR"
              className="h-8 w-8 rounded shrink-0"
              referrerPolicy="no-referrer"
            />
            <span className="orc-display text-lg font-bold tracking-wider text-[#6bff00]">
              ORCSDR
            </span>
          </button>
          <span className="hidden sm:inline text-[#00bcff]/40" aria-hidden="true">
            /
          </span>
          <span className="hidden sm:inline orc-display text-sm font-semibold tracking-wider text-[#e8eef4] truncate max-w-[160px]">
            {activeDashboard.title}
          </span>
        </div>

        {/* Zone 2: Clean inline receiver telemetry (unboxed text metadata) */}
        <div className="hidden md:flex items-center gap-3 text-xs orc-tabular text-[#8fa6b8] truncate">
          <span className="text-[#e8eef4] font-semibold">
            {formatFreqCompact(status?.frequency_hz)}
          </span>
          <span aria-hidden="true">·</span>
          <span>{modeInfo.display}</span>
          <span aria-hidden="true">·</span>
          <span className={statusTone}>{statusText}</span>
          <span className="hidden xl:inline" aria-hidden="true">
            ·
          </span>
          <span className="hidden xl:inline text-[#29c7ff]">
            {status?.clock || '--:--:--'}
          </span>
        </div>

        {/* Zone 3: Device Volume Popover + Primary Listen Here Action */}
        <div className="flex items-center gap-2 shrink-0 relative">
          <button
            type="button"
            onClick={() => setVolumeOpen((v) => !v)}
            className="min-h-[40px] px-2.5 inline-flex items-center gap-1.5 rounded border border-[#00bcff]/25 bg-[#08121c] text-xs orc-tabular text-[#d4e1ec] hover:border-[#00bcff] whitespace-nowrap"
            aria-expanded={volumeOpen}
            aria-label="Receiver audio volume controls"
          >
            {status?.sound_enabled === false ? (
              <VolumeX className="w-4 h-4 text-[#ff3b3b]" />
            ) : (
              <Volume2 className="w-4 h-4 text-[#29c7ff]" />
            )}
            <span className="hidden sm:inline">
              {volumePct !== null ? `${volumePct}%` : '—'}
            </span>
            {volumeOpen ? (
              <ChevronUp className="w-3.5 h-3.5 text-[#8fa6b8]" />
            ) : (
              <ChevronDown className="w-3.5 h-3.5 text-[#8fa6b8]" />
            )}
          </button>

          <button
            type="button"
            onClick={onToggleListen}
            aria-pressed={audioState !== 'off'}
            title={
              modeInfo.audioSupported
                ? 'Stream live ORCA 48 kHz PCM audio over WS /api/audio/stream'
                : `${modeInfo.display} does not publish demodulated audio on real firmware (main.cpp:8410)`
            }
            className={`min-h-[40px] px-3 sm:px-4 inline-flex items-center gap-2 rounded border text-xs sm:text-sm font-semibold whitespace-nowrap transition-colors ${
              audioState === 'live'
                ? modeInfo.audioSupported
                  ? 'border-[#6bff00] bg-[#0a2612] text-[#6bff00]'
                  : 'border-[#ff9a2e]/70 bg-[#221407] text-[#ffbe6b]'
                : audioState === 'error'
                  ? 'border-[#ff3b3b]/70 bg-[#260c0c] text-[#ff8a8a]'
                  : 'border-[#00bcff]/60 bg-[#071826] text-[#7ad7ff] hover:border-[#00bcff] hover:text-white'
            }`}
          >
            <Headphones className="w-4 h-4 shrink-0" />
            <span>{listenLabel}</span>
          </button>

          {/* Compact Receiver Volume Tray (mirrors Tab5 audio_header volume tray; 0..255 step 16) */}
          {volumeOpen && (
            <div className="absolute right-0 top-12 z-40 w-64 orc-panel rounded-lg p-3 shadow-2xl">
              <div className="flex items-center justify-between text-xs pb-2 border-b border-[#00bcff]/15">
                <span className="orc-display tracking-wider text-[#29c7ff]">
                  RECEIVER AUDIO
                </span>
                <span className="orc-tabular text-[#8fa6b8]">
                  API: /api/action
                </span>
              </div>
              <div className="mt-3 flex items-center justify-between gap-2">
                <button
                  type="button"
                  disabled={isDisconnected}
                  onClick={onVolumeDown}
                  className="min-h-[40px] flex-1 rounded border border-[#00bcff]/30 bg-[#0b1826] text-xs font-semibold orc-tabular hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
                >
                  VOL -
                </button>
                <div className="w-16 text-center orc-tabular">
                  <div className="text-sm font-bold text-white">
                    {volumePct !== null ? `${volumePct}%` : '—'}
                  </div>
                  <div className="text-[10px] text-[#7c96aa]">
                    {status ? `${status.volume}/255` : '—'}
                  </div>
                </div>
                <button
                  type="button"
                  disabled={isDisconnected}
                  onClick={onVolumeUp}
                  className="min-h-[40px] flex-1 rounded border border-[#00bcff]/30 bg-[#0b1826] text-xs font-semibold orc-tabular hover:border-[#00bcff] disabled:opacity-40 disabled:cursor-not-allowed"
                >
                  VOL +
                </button>
              </div>
              <button
                type="button"
                disabled={isDisconnected}
                onClick={onSoundToggle}
                className={`mt-2 min-h-[40px] w-full rounded border text-xs font-semibold transition-colors disabled:opacity-40 disabled:cursor-not-allowed ${
                  status?.sound_enabled
                    ? 'border-[#6bff00]/50 bg-[#0c2314] text-[#6bff00]'
                    : 'border-[#ff3b3b]/50 bg-[#230c0c] text-[#ff8a8a]'
                }`}
              >
                {status?.sound_enabled ? 'Sound Enabled (Click to Mute)' : 'Muted (Click to Unmute)'}
              </button>
              {!modeInfo.audioSupported && (
                <p className="mt-2 text-[11px] leading-snug text-[#ffbe6b]">
                  {modeInfo.display} skips audio demodulation on firmware — stream stays silent.
                </p>
              )}
            </div>
          )}
        </div>
      </header>

      {/* Main Body: Desktop Left Rail + Workspace Stage */}
      <div className="flex-1 flex min-h-0">
        {/* Desktop Persistent Sidebar */}
        <aside className="hidden lg:block w-64 shrink-0 sticky top-14 h-[calc(100vh-3.5rem)]">
          {renderSidebarContent()}
        </aside>

        {/* Mobile / Tablet Slide-over Drawer */}
        {drawerOpen && (
          <div className="fixed inset-0 z-50 lg:hidden flex">
            <div
              className="fixed inset-0 bg-black/70"
              onClick={() => setDrawerOpen(false)}
              aria-hidden="true"
            />
            <div className="relative z-10 w-72 max-w-[85vw] h-full">
              {renderSidebarContent()}
            </div>
          </div>
        )}

        {/* Active Dashboard Stage */}
        <main className="flex-1 min-w-0 flex flex-col">
          {/* Honest Environment / Telemetry Mode Banner (not sticky on mobile) */}
          {(connectionMode === 'simulated' || connectionMode === 'disconnected' || stale) && (
            <div
              className={`px-4 py-2 border-b text-xs flex flex-wrap items-center justify-between gap-2 ${
                connectionMode === 'disconnected' || stale
                  ? 'bg-[#221108] border-[#ff9a2e]/40 text-[#ffc485]'
                  : 'bg-[#0a1420] border-[#00bcff]/20 text-[#9eb7c9]'
              }`}
            >
              <div className="flex items-center gap-2">
                {connectionMode === 'disconnected' || stale ? (
                  <AlertTriangle className="w-3.5 h-3.5 text-[#ff9a2e] shrink-0" />
                ) : (
                  <Radio className="w-3.5 h-3.5 text-[#ff9a2e] shrink-0" />
                )}
                <span>
                  {connectionMode === 'disconnected'
                    ? 'Receiver unreachable — unable to poll /api/status. Reconnecting automatically.'
                    : stale
                      ? 'Telemetry stale — waiting for fresh /api/status updates.'
                      : 'Simulated preview backend — no ESP32-P4 or RTL-SDR USB hardware attached. Controls marked Preview Sim are local preview only.'}
                </span>
              </div>
              <span className="orc-tabular text-[11px] text-[#7c96aa]">
                {status?.date ? `${status.date} ${status.clock}` : 'No clock'}
              </span>
            </div>
          )}

          {/* Firmware Action Error Notice (surfaces real 403/409/400/network failures) */}
          {actionError && (
            <div
              role="alert"
              className="px-4 py-2 border-b border-[#ff3b3b]/40 bg-[#260c0c] text-xs text-[#ffb0b0] flex items-center justify-between gap-3"
            >
              <div className="flex items-center gap-2 min-w-0">
                <AlertTriangle className="w-3.5 h-3.5 text-[#ff3b3b] shrink-0" />
                <span className="truncate">{actionError}</span>
              </div>
              {onDismissActionError && (
                <button
                  type="button"
                  onClick={onDismissActionError}
                  className="px-2 py-0.5 rounded border border-[#ff3b3b]/40 text-[11px] text-[#ffd4d4] hover:text-white shrink-0"
                >
                  Dismiss
                </button>
              )}
            </div>
          )}

          <div className="flex-1 p-4 sm:p-5 lg:p-6 max-w-[1600px] w-full mx-auto">
            {children}
          </div>
        </main>
      </div>
    </div>
  );
};

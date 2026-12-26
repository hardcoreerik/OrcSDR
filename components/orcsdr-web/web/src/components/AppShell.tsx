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
  Home as HomeIcon,
  CircleDot,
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
  normalizeFirmwareMode,
  volumeToPercent,
} from '../utils/firmwareContract';
import {
  computeBatterySegments,
  getFirmwareHeaderSubtitle,
} from '../utils/firmwareTheme';

interface AppShellProps {
  activeId: DashboardId | 'dsp_lab' | 'recorder';
  onSelectDashboard: (id: DashboardId | 'dsp_lab' | 'recorder') => void;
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
      ? { title: 'DSP LAB', id: 'dsp_lab' }
      : activeId === 'recorder'
        ? { title: 'IQ RECORDER', id: 'recorder' }
        : findDashboard(activeId);
  const headerSubtitle = getFirmwareHeaderSubtitle(activeId);
  const modeInfo = normalizeFirmwareMode(status?.mode);
  const volumePct = status ? volumeToPercent(status.volume) : null;
  const battery = computeBatterySegments(status?.battery_percent);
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
      ? 'text-[#ffbe2e]'
      : connectionMode === 'simulated'
        ? 'text-[#ffbe2e]'
        : 'text-[#6bff00]';

  const statusText =
    connectionMode === 'disconnected'
      ? 'Disconnected'
      : stale
        ? 'Data Stale'
        : connectionMode === 'simulated'
          ? 'Preview Sim'
          : connectionMode === 'hardware'
            ? 'Device LAN'
            : 'Connecting…';

  const batterySegClass =
    battery.tone === 'red'
      ? 'bg-[#ff3b3b]'
      : battery.tone === 'amber'
        ? 'bg-[#ffbe2e]'
        : 'bg-[#5eff1a]';

  const renderSidebarContent = () => (
    <div className="flex h-full flex-col bg-black border-r border-[#00bfff]/45">
      {/* Brand header inside drawer on mobile */}
      <div className="flex items-center justify-between px-3.5 py-2.5 border-b border-[#00bfff]/45 lg:hidden">
        <div className="flex items-center gap-2.5">
          <img
            src="/badge.png"
            alt="OrcSDR badge"
            className="h-8 w-8 rounded-[6px] border border-[#5eff1a]/45"
            referrerPolicy="no-referrer"
          />
          <div className="leading-none">
            <div className="orc-pixel text-sm font-bold text-white">OrcSDR</div>
            <div className="orc-display text-[10px] font-semibold text-[#00bfff] mt-0.5">
              DASHBOARDS
            </div>
          </div>
        </div>
        <button
          type="button"
          onClick={() => setDrawerOpen(false)}
          className="min-h-[40px] min-w-[40px] inline-flex items-center justify-center rounded-[7px] border border-[#00bfff]/55 bg-black text-[#8ea4b5] hover:text-white hover:border-[#00bfff]"
          aria-label="Close dashboard navigation"
        >
          <X className="w-4 h-4" />
        </button>
      </div>

      {/* Category filter bar — crisp Tab5 outlined hardware keys */}
      <div className="p-2.5 border-b border-[#00bfff]/35">
        <div className="grid grid-cols-3 gap-1">
          {CATEGORIES.map((cat) => {
            const active = catFilter === cat;
            return (
              <button
                key={cat}
                type="button"
                onClick={() => setCatFilter(cat)}
                className={`min-h-[32px] rounded-[6px] px-1.5 text-[11px] orc-display font-semibold whitespace-nowrap transition-colors ${
                  active
                    ? 'bg-[#0b4416] text-[#6bff00] border border-[#5eff1a]'
                    : 'bg-black text-[#8ea4b5] hover:text-white border border-[#00bfff]/30 hover:border-[#00bfff]/70'
                }`}
              >
                {cat === 'all' ? `All (${DASHBOARDS.length})` : CATEGORY_LABELS[cat]}
              </button>
            );
          })}
        </div>
      </div>

      {/* Dashboard list — mirrors Tab5 LAST USED cyan-bordered button stack */}
      <nav className="flex-1 overflow-y-auto px-2.5 py-2 space-y-1.5" aria-label="OrcSDR Dashboards">
        {filteredDashboards.map((entry) => {
          const isCurrent = entry.id === activeId;
          return (
            <button
              key={entry.id}
              type="button"
              onClick={() => handleNavClick(entry)}
              className={`w-full min-h-[42px] flex items-center justify-between gap-2 rounded-[8px] px-2.5 py-1.5 text-left transition-colors ${
                isCurrent
                  ? 'bg-[#0a3613] text-[#6bff00] border border-[#5eff1a]'
                  : 'bg-black text-white border border-[#00bfff]/45 hover:border-[#00bfff] hover:bg-[#031018]'
              }`}
            >
              <div className="min-w-0">
                <div className="orc-display text-xs font-bold tracking-wider truncate">
                  {entry.title}
                </div>
                <div
                  className={`text-[10px] orc-tabular truncate ${
                    isCurrent ? 'text-[#a8ff8a]' : 'text-[#7e98ad]'
                  }`}
                >
                  {entry.defaultFreqLabel}
                </div>
              </div>
              <span
                className={`text-[9px] orc-tabular shrink-0 uppercase ${
                  isCurrent
                    ? 'text-[#6bff00]'
                    : entry.webStatus === 'implemented'
                      ? 'text-[#00bfff]'
                      : 'text-[#7e98ad]'
                }`}
              >
                {entry.webStatus === 'implemented'
                  ? 'RX'
                  : entry.webStatus === 'overview'
                    ? 'VFO'
                    : 'WIP'}
              </span>
            </button>
          );
        })}
      </nav>

      {/* Isolated Prototype Lab & Legacy Mission Control links */}
      <div className="p-2.5 border-t border-[#00bfff]/40 space-y-1.5 text-xs bg-black">
        <button
          type="button"
          onClick={() => {
            onSelectDashboard('recorder');
            setDrawerOpen(false);
          }}
          className={`w-full min-h-[38px] flex items-center justify-between rounded-[8px] border px-2.5 orc-display text-[11px] font-semibold transition-colors ${
            activeId === 'recorder'
              ? 'border-[#5eff1a] bg-[#0a3613] text-[#6bff00]'
              : 'border-[#ff4d4d]/55 bg-black text-[#ff7a7a] hover:border-[#ff4d4d] hover:bg-[#140404]'
          }`}
        >
          <span className="inline-flex items-center gap-1.5">
            <CircleDot className="w-3.5 h-3.5 shrink-0" />
            IQ Recorder
          </span>
          <span className="text-[10px] orc-tabular opacity-85">REC</span>
        </button>
        <button
          type="button"
          onClick={() => {
            onSelectDashboard('dsp_lab');
            setDrawerOpen(false);
          }}
          className={`w-full min-h-[38px] flex items-center justify-between rounded-[8px] border px-2.5 orc-display text-[11px] font-semibold transition-colors ${
            activeId === 'dsp_lab'
              ? 'border-[#5eff1a] bg-[#0a3613] text-[#6bff00]'
              : 'border-[#ffbe2e]/55 bg-black text-[#ffbe2e] hover:border-[#ffbe2e] hover:bg-[#140d02]'
          }`}
        >
          <span className="inline-flex items-center gap-1.5">
            <Cpu className="w-3.5 h-3.5 shrink-0" />
            DSP &amp; Spectrum Lab
          </span>
          <span className="text-[10px] orc-tabular opacity-85">PROTO</span>
        </button>
        <a
          href="/legacy"
          className="min-h-[38px] flex items-center justify-between rounded-[8px] border border-[#00bfff]/45 bg-black px-2.5 orc-display text-[11px] text-[#a9c4d8] hover:text-white hover:border-[#00bfff] transition-colors"
        >
          <span>Legacy TV Console</span>
          <ExternalLink className="w-3.5 h-3.5 shrink-0 text-[#00bfff]" />
        </a>
        <div className="flex items-center justify-between text-[10px] orc-tabular text-[#7e98ad] px-1 pt-0.5">
          <span>{status?.wifi_ip || 'No LAN IP'}</span>
          <span>
            {battery.valid ? `BAT ${battery.percent}% · ` : ''}
            {rttMs ? `${rttMs} ms` : '—'}
          </span>
        </div>
      </div>
    </div>
  );

  return (
    <div className="min-h-screen flex flex-col bg-black text-[#f0f6fc]">
      {/* Traditional OrcSDR Tab5 Top Hardware Header — pure black + crisp 1px cyan bottom rule */}
      <header className="sticky top-0 z-30 h-14 flex items-center justify-between gap-3 px-3 sm:px-4 bg-black border-b border-[#00bfff]/75">
        {/* Zone 1: Menu + Tab5 OrcSDR Badge/Wordmark/Subtitle + Vertical Cyan Divider + Active Screen */}
        <div className="flex items-center gap-2 sm:gap-2.5 min-w-0">
          <button
            type="button"
            onClick={() => setDrawerOpen(true)}
            className="lg:hidden min-h-[38px] min-w-[38px] inline-flex items-center justify-center rounded-[7px] border border-[#00bfff]/60 bg-black text-[#00bfff] hover:border-[#00bfff] hover:text-white shrink-0"
            aria-label="Open dashboards menu"
          >
            <Menu className="w-5 h-5" />
          </button>
          <button
            type="button"
            onClick={() => onSelectDashboard('home')}
            className="flex items-center gap-2 sm:gap-2.5 text-left whitespace-nowrap min-w-0 group"
          >
            <img
              src="/badge.png"
              alt="OrcSDR"
              className="h-8 w-8 sm:h-9 sm:w-9 rounded-[7px] border border-[#5eff1a]/45 shrink-0"
              referrerPolicy="no-referrer"
            />
            <div className="leading-none min-w-0">
              <span className="block orc-pixel text-sm sm:text-lg font-bold text-white group-hover:text-[#6bff00] transition-colors">
                OrcSDR
              </span>
              <span className="block orc-display text-[10px] font-semibold tracking-wider text-[#00bfff] mt-0.5 truncate max-w-[110px] sm:max-w-none">
                {headerSubtitle}
              </span>
            </div>
          </button>
          <span
            className="hidden sm:inline-block h-7 w-px bg-[#00bfff]/55 mx-1"
            aria-hidden="true"
          />
          <span className="hidden sm:inline orc-pixel text-xs sm:text-sm font-bold tracking-wider text-white truncate max-w-[180px]">
            {activeDashboard.title}
          </span>
        </div>

        {/* Zone 2: Tab5-Style Central Telemetry Bezel (mirrors home.png cyan-framed status capsule) */}
        <div className="hidden md:flex items-center gap-2.5 px-3 py-1 rounded-[8px] border border-[#00bfff]/55 bg-black text-xs orc-tabular text-[#8ea4b5] truncate">
          <span className="text-[#6bff00] font-semibold">
            {formatFreqCompact(status?.frequency_hz)}
          </span>
          <span className="text-[#00bfff]/45" aria-hidden="true">|</span>
          <span className="text-white font-medium">{modeInfo.display}</span>
          <span className="text-[#00bfff]/45" aria-hidden="true">|</span>
          <span className={statusTone}>{statusText}</span>
          <span className="hidden xl:inline text-[#00bfff]/45" aria-hidden="true">
            |
          </span>
          <span className="hidden xl:inline text-[#00bfff]">
            {status?.clock || '--:--:--'}
          </span>
        </div>

        {/* Zone 3: Tab5 Battery Indicator + Hardware Square Action Keys (HOME, VOL, LISTEN HERE) */}
        <div className="flex items-center gap-1.5 sm:gap-2 shrink-0 relative">
          {/* Segmented 4-bar green battery gauge (matching Tab5 top bar when battery is reported) */}
          {battery.valid && (
            <div
              className="hidden xl:flex items-center gap-1.5 pr-1 text-[11px] orc-tabular text-white"
              title={`Device battery ${battery.percent}%`}
            >
              <span>{battery.percent}%</span>
              <div className="inline-flex items-center">
                <div className="flex items-center gap-[2px] p-[2px] rounded-[3px] border border-white/80 bg-black">
                  {Array.from({ length: battery.total }).map((_, idx) => (
                    <span
                      key={idx}
                      className={`inline-block w-1.5 h-3 rounded-[1px] ${
                        idx < battery.lit ? batterySegClass : 'bg-[#17222b]'
                      }`}
                    />
                  ))}
                </div>
                <span className="inline-block w-[2px] h-2 bg-white/80 rounded-r-[1px]" />
              </div>
            </div>
          )}

          {/* Tab5 Green House HOME Hardware Button */}
          <button
            type="button"
            onClick={() => onSelectDashboard('home')}
            title="Return to OrcSDR Home VFO"
            aria-label="Home dashboard"
            className={`hidden sm:inline-flex min-h-[38px] min-w-[38px] items-center justify-center rounded-[7px] border transition-colors ${
              activeId === 'home'
                ? 'border-[#5eff1a] bg-[#0a3613] text-[#6bff00]'
                : 'border-[#00bfff]/65 bg-black text-[#6bff00] hover:border-[#5eff1a] hover:bg-[#07200c]'
            }`}
          >
            <HomeIcon className="w-4 h-4" />
          </button>

          {/* Tab5 Speaker / Volume Control Button */}
          <button
            type="button"
            onClick={() => setVolumeOpen((v) => !v)}
            className={`min-h-[38px] px-2.5 inline-flex items-center gap-1.5 rounded-[7px] border bg-black text-xs orc-tabular transition-colors whitespace-nowrap ${
              status?.sound_enabled === false
                ? 'border-[#ff3b3b]/75 text-[#ff8a8a]'
                : 'border-[#5eff1a]/65 text-[#6bff00] hover:border-[#5eff1a] hover:bg-[#07200c]'
            }`}
            aria-expanded={volumeOpen}
            aria-label="Receiver audio volume controls"
          >
            {status?.sound_enabled === false ? (
              <VolumeX className="w-4 h-4 text-[#ff3b3b]" />
            ) : (
              <Volume2 className="w-4 h-4 text-[#6bff00]" />
            )}
            <span className="hidden sm:inline text-white">
              {volumePct !== null ? `${volumePct}%` : '—'}
            </span>
            {volumeOpen ? (
              <ChevronUp className="w-3.5 h-3.5 text-[#8ea4b5]" />
            ) : (
              <ChevronDown className="w-3.5 h-3.5 text-[#8ea4b5]" />
            )}
          </button>

          {/* Primary Listen Here Audio Stream Action */}
          <button
            type="button"
            onClick={onToggleListen}
            aria-pressed={audioState !== 'off'}
            title={
              modeInfo.audioSupported
                ? 'Stream live ORCA 48 kHz PCM audio over WS /api/audio/stream'
                : `${modeInfo.display} does not publish demodulated audio on real firmware (main.cpp:8410)`
            }
            className={`min-h-[38px] px-2.5 sm:px-3.5 inline-flex items-center gap-1.5 sm:gap-2 rounded-[7px] border text-xs orc-display font-bold whitespace-nowrap transition-colors ${
              audioState === 'live'
                ? modeInfo.audioSupported
                  ? 'border-[#5eff1a] bg-[#0b4416] text-[#6bff00]'
                  : 'border-[#ffbe2e] bg-[#221500] text-[#ffbe2e]'
                : audioState === 'error'
                  ? 'border-[#ff3b3b] bg-[#280707] text-[#ff8a8a]'
                  : 'border-[#00bfff] bg-black text-[#00bfff] hover:bg-[#041824] hover:text-white'
            }`}
          >
            <Headphones className="w-4 h-4 shrink-0" />
            <span className="hidden sm:inline">{listenLabel}</span>
            <span className="sm:hidden">{audioState === 'off' && modeInfo.audioSupported ? 'Listen' : listenLabel}</span>
          </button>

          {/* Compact Receiver Volume Tray (mirrors Tab5 audio_header volume tray; 0..255 step 16) */}
          {volumeOpen && (
            <div className="absolute right-0 top-12 z-40 w-64 orc-panel p-3 shadow-2xl">
              <div className="flex items-center justify-between text-xs pb-2 border-b border-[#00bfff]/35">
                <span className="orc-display font-bold tracking-wider text-[#00bfff]">
                  RECEIVER AUDIO
                </span>
                <span className="orc-tabular text-[#8ea4b5]">
                  /api/action
                </span>
              </div>
              <div className="mt-3 flex items-center justify-between gap-2">
                <button
                  type="button"
                  disabled={isDisconnected}
                  onClick={onVolumeDown}
                  className="min-h-[40px] flex-1 rounded-[7px] border border-[#00bfff]/60 bg-black text-xs font-bold orc-tabular text-white hover:border-[#00bfff] hover:bg-[#041520] disabled:opacity-40 disabled:cursor-not-allowed"
                >
                  VOL -
                </button>
                <div className="w-16 text-center orc-tabular">
                  <div className="text-sm font-bold text-[#6bff00]">
                    {volumePct !== null ? `${volumePct}%` : '—'}
                  </div>
                  <div className="text-[10px] text-[#8ea4b5]">
                    {status ? `${status.volume}/255` : '—'}
                  </div>
                </div>
                <button
                  type="button"
                  disabled={isDisconnected}
                  onClick={onVolumeUp}
                  className="min-h-[40px] flex-1 rounded-[7px] border border-[#00bfff]/60 bg-black text-xs font-bold orc-tabular text-white hover:border-[#00bfff] hover:bg-[#041520] disabled:opacity-40 disabled:cursor-not-allowed"
                >
                  VOL +
                </button>
              </div>
              <button
                type="button"
                disabled={isDisconnected}
                onClick={onSoundToggle}
                className={`mt-2 min-h-[40px] w-full rounded-[7px] border text-xs orc-display font-bold transition-colors disabled:opacity-40 disabled:cursor-not-allowed ${
                  status?.sound_enabled
                    ? 'border-[#5eff1a] bg-[#0b4416] text-[#6bff00]'
                    : 'border-[#ff3b3b] bg-[#280707] text-[#ff8a8a]'
                }`}
              >
                {status?.sound_enabled ? 'SOUND ON (TAP TO MUTE)' : 'MUTED (TAP TO UNMUTE)'}
              </button>
              {!modeInfo.audioSupported && (
                <p className="mt-2 text-[11px] leading-snug text-[#ffbe2e]">
                  {modeInfo.display} skips audio demodulation on firmware — stream stays silent.
                </p>
              )}
            </div>
          )}
        </div>
      </header>

      {/* Main Body: Desktop Left Rail + Workspace Stage */}
      <div className="flex-1 flex min-h-0 bg-black">
        {/* Desktop Persistent Sidebar */}
        <aside className="hidden lg:block w-60 shrink-0 sticky top-14 h-[calc(100vh-3.5rem)]">
          {renderSidebarContent()}
        </aside>

        {/* Mobile / Tablet Slide-over Drawer */}
        {drawerOpen && (
          <div className="fixed inset-0 z-50 lg:hidden flex">
            <div
              className="fixed inset-0 bg-black/80"
              onClick={() => setDrawerOpen(false)}
              aria-hidden="true"
            />
            <div className="relative z-10 w-68 max-w-[85vw] h-full">
              {renderSidebarContent()}
            </div>
          </div>
        )}

        {/* Active Dashboard Stage */}
        <main className="flex-1 min-w-0 flex flex-col bg-black">
          {/* Honest Environment / Telemetry Mode Banner (not sticky on mobile) */}
          {(connectionMode === 'simulated' || connectionMode === 'disconnected' || stale) && (
            <div
              className={`px-4 py-1.5 border-b text-xs flex flex-wrap items-center justify-between gap-2 ${
                connectionMode === 'disconnected' || stale
                  ? 'bg-[#1a0d00] border-[#ffbe2e]/50 text-[#ffd26a]'
                  : 'bg-black border-[#00bfff]/30 text-[#9eb7c9]'
              }`}
            >
              <div className="flex items-center gap-2">
                {connectionMode === 'disconnected' || stale ? (
                  <AlertTriangle className="w-3.5 h-3.5 text-[#ffbe2e] shrink-0" />
                ) : (
                  <Radio className="w-3.5 h-3.5 text-[#ffbe2e] shrink-0" />
                )}
                <span>
                  {connectionMode === 'disconnected'
                    ? 'Receiver unreachable — unable to poll /api/status. Reconnecting automatically.'
                    : stale
                      ? 'Telemetry stale — waiting for fresh /api/status updates.'
                      : 'Simulated preview backend — no ESP32-P4 or RTL-SDR USB hardware attached. Controls marked Preview Sim are local preview only.'}
                </span>
              </div>
              <span className="orc-tabular text-[11px] text-[#00bfff]">
                {status?.date ? `${status.date} ${status.clock}` : 'No clock'}
              </span>
            </div>
          )}

          {/* Firmware Action Error Notice (surfaces real 403/409/400/network failures) */}
          {actionError && (
            <div
              role="alert"
              className="px-4 py-2 border-b border-[#ff3b3b]/60 bg-[#240606] text-xs text-[#ffb0b0] flex items-center justify-between gap-3"
            >
              <div className="flex items-center gap-2 min-w-0">
                <AlertTriangle className="w-3.5 h-3.5 text-[#ff3b3b] shrink-0" />
                <span className="truncate">{actionError}</span>
              </div>
              {onDismissActionError && (
                <button
                  type="button"
                  onClick={onDismissActionError}
                  className="px-2 py-0.5 rounded border border-[#ff3b3b]/60 text-[11px] text-[#ffd4d4] hover:text-white shrink-0"
                >
                  Dismiss
                </button>
              )}
            </div>
          )}

          <div className="flex-1 p-3.5 sm:p-4 lg:p-5 max-w-[1600px] w-full mx-auto">
            {children}
          </div>
        </main>
      </div>
    </div>
  );
};

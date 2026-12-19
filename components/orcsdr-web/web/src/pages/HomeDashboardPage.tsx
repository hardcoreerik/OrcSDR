import React, { useMemo, useState } from 'react';
import {
  AlertCircle,
  ChevronLeft,
  ChevronRight,
  FileCode2,
  Grid3X3,
  Hash,
  Home as HomeIcon,
  Radio,
  Sliders,
  X,
} from 'lucide-react';
import {
  CATEGORY_LABELS,
  DASHBOARDS,
  SKIPPED_IMPORT_AUDIT,
  findDashboard,
} from '../data/dashboards';
import type {
  AudioStreamState,
  ConnectionMode,
  DashboardCategory,
  DashboardId,
  FirmwareStatus,
} from '../types/orcsdr';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';
import { FrequencyKeypadModal } from '../components/FrequencyKeypadModal';
import { normalizeFirmwareMode } from '../utils/firmwareContract';
import {
  FILTER_STANDARDS,
  HOME_MODE_HELP,
  formatKhzLabel,
  getDefaultStepHz,
  resolveBandProfile,
} from '../utils/bandProfile';
import {
  WATERFALL_PALETTES,
  WATERFALL_SPEEDS,
  type WaterfallPaletteId,
  type WaterfallSpeedId,
} from '../utils/waterfallPalettes';

interface HomeDashboardPageProps {
  status: FirmwareStatus | null;
  connectionMode: ConnectionMode;
  audioState?: AudioStreamState;
  localRecentIds?: DashboardId[];
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onNavigate: (id: DashboardId | 'dsp_lab') => void;
}

type DockPopup = 'none' | 'mode' | 'filter' | 'gain';

const BROWSER_PAGE_SIZE = 12; // 3x4 native grid (home_dashboard.cpp:56-58)
const FILTER_CATEGORIES: Array<'all' | Exclude<DashboardCategory, 'core'>> = [
  'all',
  'audio',
  'digital',
  'aviation',
  'utility',
  'system',
];

function formatVfoFreq(hz?: number): { value: string; unit: string } {
  if (!hz || !Number.isFinite(hz)) return { value: '---.---', unit: 'MHz' };
  if (hz >= 1_000_000) return { value: (hz / 1_000_000).toFixed(3), unit: 'MHz' };
  return { value: (hz / 1_000).toFixed(1), unit: 'kHz' };
}

function formatStepKhz(hz: number): string {
  if (!Number.isFinite(hz) || hz <= 0) return '--';
  if (hz >= 1_000_000) return `${(hz / 1_000_000).toFixed(1)} MHz`;
  return `${(hz / 1000).toFixed(1)} kHz`;
}

function formatSpanKhz(hz?: number): string {
  if (!hz || !Number.isFinite(hz)) return '—';
  return `${Math.round(hz / 1000)} kHz`;
}

export const HomeDashboardPage: React.FC<HomeDashboardPageProps> = ({
  status,
  connectionMode,
  audioState = 'off',
  localRecentIds = [],
  binsRef,
  onFirmwareAction,
  onNavigate,
}) => {
  const [browserOpen, setBrowserOpen] = useState(false);
  const [browserPage, setBrowserPage] = useState(0);
  const [category, setCategory] = useState<'all' | Exclude<DashboardCategory, 'core'>>('all');
  const [keypadOpen, setKeypadOpen] = useState(false);
  const [dockPopup, setDockPopup] = useState<DockPopup>('none');
  const [auditOpen, setAuditOpen] = useState(false);

  // Explicitly browser-local presentation controls (mirroring home_dashboard.cpp waterfall controls)
  const [contrast, setContrast] = useState<number>(5);
  const [paletteIndex, setPaletteIndex] = useState<number>(() =>
    Math.max(0, WATERFALL_PALETTES.indexOf('CLASSIC')),
  );
  const [speedIndex, setSpeedIndex] = useState<number>(() =>
    Math.max(0, WATERFALL_SPEEDS.indexOf('NORMAL')),
  );
  const [showFilterEdges, setShowFilterEdges] = useState<boolean>(true);
  const [requestedHz, setRequestedHz] = useState<number | null>(null);
  const [selectedModeHelp, setSelectedModeHelp] = useState<number>(0);

  const isDisconnected = connectionMode === 'disconnected';
  const appliedHz = status?.frequency_hz ?? 0;
  const isTuningPending =
    requestedHz !== null && appliedHz > 0 && Math.abs(requestedHz - appliedHz) > 500;

  const freq = formatVfoFreq(appliedHz || undefined);
  const modeInfo = normalizeFirmwareMode(status?.mode);
  const bandProfile = useMemo(
    () => (appliedHz > 0 ? resolveBandProfile(appliedHz) : null),
    [appliedHz],
  );
  const filterStd = bandProfile ? FILTER_STANDARDS[bandProfile.filter] : FILTER_STANDARDS.fixed;
  const stepHz = bandProfile ? getDefaultStepHz(bandProfile) : 12_500;
  const stepAdjustable = bandProfile ? bandProfile.control === 'free_tune' : false;

  const activePalette: WaterfallPaletteId = WATERFALL_PALETTES[paletteIndex] ?? 'CLASSIC';
  const activeSpeed: WaterfallSpeedId = WATERFALL_SPEEDS[speedIndex] ?? 'NORMAL';

  // Resolve LAST USED rail: prefer real device /api/status recent[] when present; track source truthfully
  const recentEntries = useMemo(() => {
    const deviceRecent = status?.recent ?? [];
    if (deviceRecent.length > 0) {
      return {
        source: connectionMode === 'simulated' ? 'PREVIEW RECENT[]' : 'DEVICE RECENT[]',
        items: deviceRecent
          .filter((item) => item.id !== 'home')
          .map((item) => {
            const entry = DASHBOARDS.find((d) => d.id === item.id);
            return {
              id: item.id as DashboardId,
              title: entry?.title ?? item.title,
            };
          }),
      };
    }
    const localItems = localRecentIds
      .filter((id) => id !== 'home')
      .map((id) => {
        const entry = findDashboard(id);
        return { id: entry.id, title: entry.title };
      });
    return {
      source: 'BROWSER HISTORY',
      items: localItems,
    };
  }, [status?.recent, connectionMode, localRecentIds]);

  const registeredDashboards = useMemo(
    () => DASHBOARDS.filter((d) => d.id !== 'home'),
    [],
  );
  const filteredDashboards = useMemo(
    () =>
      category === 'all'
        ? registeredDashboards
        : registeredDashboards.filter((d) => d.category === category),
    [registeredDashboards, category],
  );
  const totalPages = Math.max(1, Math.ceil(filteredDashboards.length / BROWSER_PAGE_SIZE));
  const clampedPage = Math.min(browserPage, totalPages - 1);
  const pagedDashboards = filteredDashboards.slice(
    clampedPage * BROWSER_PAGE_SIZE,
    (clampedPage + 1) * BROWSER_PAGE_SIZE,
  );

  // Exact 9-segment S-meter math from home_dashboard.cpp:790-793
  const dbfs = typeof status?.signal_dbfs === 'number' && Number.isFinite(status.signal_dbfs)
    ? status.signal_dbfs
    : null;
  const activeMeterSegments =
    dbfs !== null
      ? Math.max(0, Math.min(9, Math.floor(Math.max(0, Math.min(1, (dbfs + 80) / 60)) * 9)))
      : 0;

  const dispatchTuneHz = async (hz: number) => {
    setRequestedHz(hz);
    await onFirmwareAction(`tune=${Math.round(hz)}`);
  };

  // ALL DASHBOARDS native 3x4 paged browser screen (home_dashboard.cpp:864-903)
  if (browserOpen) {
    return (
      <div className="space-y-4">
        <div className="orc-panel p-4">
          <div className="flex flex-col sm:flex-row sm:items-center justify-between gap-3 pb-3 border-b border-[#00bfff]/40">
            <div>
              <div className="text-xs orc-pixel tracking-wider text-[#00bfff]">
                ALL DASHBOARDS · NATIVE REGISTRY ({registeredDashboards.length} + HOME)
              </div>
              <p className="text-xs text-[#8ea4b5] mt-0.5">
                Verified from apps/orcsdr-tab5/ui/dashboard_registry.cpp · Separate DSP Lab prototype below
              </p>
            </div>
            <div className="flex flex-wrap items-center gap-2">
              <button
                type="button"
                onClick={() => onNavigate('dsp_lab')}
                className="min-h-[38px] px-3 rounded-[8px] border border-[#ffbe2e]/70 bg-black text-xs orc-display font-bold text-[#ffbe2e] hover:bg-[#1a1000] hover:text-white whitespace-nowrap"
              >
                EXPERIMENTAL DSP LAB
              </button>
              <button
                type="button"
                onClick={() => setBrowserOpen(false)}
                className="min-h-[38px] px-3.5 rounded-[8px] border border-[#5eff1a] bg-[#0b4416] text-xs orc-display font-bold text-[#6bff00] hover:text-white inline-flex items-center gap-1.5 whitespace-nowrap"
              >
                <HomeIcon className="w-3.5 h-3.5" />
                BACK TO SMART VFO
              </button>
            </div>
          </div>

          {/* Category filter bar */}
          <div className="mt-3 flex flex-wrap items-center justify-between gap-2">
            <div className="flex flex-wrap items-center gap-1 bg-black p-1 rounded-[8px] border border-[#00bfff]/40">
              {FILTER_CATEGORIES.map((cat) => {
                const selected = category === cat;
                return (
                  <button
                    key={cat}
                    type="button"
                    onClick={() => {
                      setCategory(cat);
                      setBrowserPage(0);
                    }}
                    className={`min-h-[34px] px-2.5 rounded-[6px] text-xs orc-display font-semibold whitespace-nowrap transition-colors ${
                      selected
                        ? 'bg-[#0b4416] text-[#6bff00] border border-[#5eff1a]'
                        : 'bg-black text-[#8ea4b5] hover:text-white border border-transparent'
                    }`}
                  >
                    {cat === 'all' ? `All (${registeredDashboards.length})` : CATEGORY_LABELS[cat]}
                  </button>
                );
              })}
            </div>
            <span className="text-xs orc-tabular text-[#00bfff]">
              Page {clampedPage + 1} / {totalPages}
            </span>
          </div>

          {/* 3x4 Paginated Native Card Grid — mirrors dashboard-menu.png */}
          <div className="mt-4 grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-3 gap-3">
            {pagedDashboards.map((entry) => (
              <button
                key={entry.id}
                type="button"
                onClick={() => {
                  setBrowserOpen(false);
                  onNavigate(entry.id);
                }}
                className="text-left rounded-[10px] p-3.5 border border-[#00bfff]/65 bg-black hover:border-[#5eff1a] hover:bg-[#051508] transition-colors flex flex-col justify-between gap-2.5 min-h-[112px]"
              >
                <div>
                  <div className="flex items-baseline justify-between gap-2">
                    <span className="orc-pixel text-xs font-bold tracking-wide text-white">
                      {entry.title}
                    </span>
                    <span className="text-[11px] orc-tabular text-[#00bfff] shrink-0">
                      {entry.dedicatedTab5Screen ? 'Native' : 'Shared'}
                    </span>
                  </div>
                  <p className="mt-1.5 text-xs text-[#9cb4c7] line-clamp-2">{entry.subtitle}</p>
                </div>
                <div className="pt-2 border-t border-[#00bfff]/25 flex items-center justify-between gap-2 text-[11px] orc-tabular text-[#7e98ad]">
                  <span className="truncate">{entry.defaultFreqLabel}</span>
                  <span className="shrink-0">
                    {entry.firmwareOpenSupported ? 'LAN open=' : 'No LAN open='}
                  </span>
                </div>
              </button>
            ))}
          </div>

          {/* PREV / PAGE / NEXT footer matching home_dashboard.cpp:890-901 */}
          {totalPages > 1 && (
            <div className="mt-4 pt-3 border-t border-[#00bfff]/35 flex items-center justify-center gap-4">
              <button
                type="button"
                disabled={clampedPage === 0}
                onClick={() => setBrowserPage((p) => Math.max(0, p - 1))}
                className="min-h-[40px] px-4 rounded-[8px] border border-[#00bfff]/65 bg-black text-xs orc-display font-bold text-white hover:border-[#5eff1a] disabled:opacity-35 disabled:cursor-not-allowed"
              >
                PREV
              </button>
              <span className="text-xs orc-pixel tracking-wider text-[#00bfff]">
                PAGE {clampedPage + 1} / {totalPages}
              </span>
              <button
                type="button"
                disabled={clampedPage + 1 >= totalPages}
                onClick={() => setBrowserPage((p) => Math.min(totalPages - 1, p + 1))}
                className="min-h-[40px] px-4 rounded-[8px] border border-[#00bfff]/65 bg-black text-xs orc-display font-bold text-white hover:border-[#5eff1a] disabled:opacity-35 disabled:cursor-not-allowed"
              >
                NEXT
              </button>
            </div>
          )}
        </div>
      </div>
    );
  }

  // Primary Tab5 Smart VFO Home Workspace (1280x720 proportions from home_dashboard.cpp & home_tray_open.png)
  return (
    <div className="space-y-4">
      <div className="grid grid-cols-1 lg:grid-cols-[260px_minmax(0,1fr)] gap-4 items-stretch">
        {/* LEFT RAIL: LAST USED + ALL DASHBOARDS (home_dashboard.cpp:300-311) */}
        <aside className="orc-panel p-3 flex flex-col justify-between gap-3">
          <div className="space-y-2.5">
            <div className="flex items-center justify-between gap-2 pb-1.5 border-b border-[#00bfff]/45">
              <span className="orc-display text-xs font-bold tracking-wider text-[#00bfff]">
                LAST USED
              </span>
              <span className="text-[10px] orc-tabular text-[#7e98ad] truncate">
                {recentEntries.source}
              </span>
            </div>

            <div className="grid grid-cols-2 sm:grid-cols-3 lg:grid-cols-1 gap-1.5 max-h-[395px] overflow-y-auto pr-0.5">
              {/* Active HOME row highlighted in Tab5 deep forest green */}
              <div className="min-h-[44px] px-3 rounded-[8px] border border-[#5eff1a] bg-[#0b4416] flex items-center gap-2.5 text-xs font-bold orc-display tracking-wide text-[#6bff00]">
                <HomeIcon className="w-4 h-4 shrink-0" />
                <span className="truncate">HOME</span>
              </div>

              {recentEntries.items.length === 0 ? (
                <div className="col-span-full px-2.5 py-3 text-xs text-[#7e98ad]">
                  No recent dashboards reported yet. Open any destination from All Dashboards.
                </div>
              ) : (
                recentEntries.items.map((item) => (
                  <button
                    key={item.id}
                    type="button"
                    onClick={() => onNavigate(item.id)}
                    className="min-h-[44px] px-3 rounded-[8px] border border-[#00bfff]/60 bg-black hover:border-[#5eff1a] hover:bg-[#051709] flex items-center gap-2.5 text-left text-xs font-bold orc-display tracking-wide text-white transition-colors"
                  >
                    <Radio className="w-3.5 h-3.5 text-[#00bfff] shrink-0" />
                    <span className="truncate">{item.title}</span>
                  </button>
                ))
              )}
            </div>
          </div>

          <div className="space-y-1.5 pt-2 border-t border-[#00bfff]/35">
            <button
              type="button"
              onClick={() => {
                setCategory('all');
                setBrowserPage(0);
                setBrowserOpen(true);
              }}
              className="w-full min-h-[44px] px-3 rounded-[8px] border border-[#00bfff] bg-black hover:border-[#5eff1a] hover:bg-[#07240d] text-xs font-bold orc-display tracking-wider text-[#00bfff] hover:text-[#6bff00] flex items-center justify-center gap-2 transition-colors"
            >
              <Grid3X3 className="w-4 h-4 shrink-0" />
              ALL DASHBOARDS
            </button>
          </div>
        </aside>

        {/* MAIN SMART VFO PANEL (home_dashboard.cpp:838-862) */}
        <section className="orc-panel p-3.5 sm:p-4 flex flex-col gap-3">
          {/* Spectrum Header Row: SPECTRUM | Centered Band Name | Optional Owner Offer */}
          <div className="flex flex-wrap items-center justify-between gap-2">
            <span className="orc-display text-xs font-bold tracking-wider text-[#00bfff]">
              SPECTRUM
            </span>
            <div className="flex items-center gap-2">
              <span className="orc-display text-sm font-bold tracking-wider text-[#6bff00]">
                {bandProfile ? bandProfile.name : 'NO SIGNAL / UNLOCKED'}
              </span>
              {bandProfile && bandProfile.owner !== 'home' && (
                <button
                  type="button"
                  onClick={() => onNavigate(bandProfile.owner)}
                  className="min-h-[28px] px-2.5 rounded-[6px] border border-[#00bfff]/65 bg-black text-[11px] orc-display font-bold text-[#00bfff] hover:border-[#5eff1a] hover:text-[#6bff00] whitespace-nowrap"
                >
                  OPEN {findDashboard(bandProfile.owner).title}
                </button>
              )}
            </div>
            <span className="text-[11px] orc-tabular text-[#ffbe2e]">
              {connectionMode === 'simulated'
                ? 'READY · PREVIEW SIM'
                : connectionMode === 'hardware'
                  ? 'READY · DEVICE LAN'
                  : 'DISCONNECTED'}
            </span>
          </div>

          {/* Live Spectrum & Waterfall (reused shared canvas, browser-local display controls) */}
          <SpectrumWaterfall
            binsRef={binsRef}
            frequencyHz={appliedHz || 89_700_000}
            spanHz={status?.span_hz ?? 960_000}
            filterBandwidthHz={status?.filter_bandwidth_hz ?? 0}
            paletteOverride={activePalette}
            speedOverride={activeSpeed}
            contrastLevel={contrast}
            showFilterEdges={showFilterEdges}
            showControls={false}
            compact
            onTuneHz={(hz) => void dispatchTuneHz(hz)}
          />

          {/* Docked Popup Area (renders over lower readout/controls like home_dashboard.cpp:64-66 so spectrum stays live) */}
          {dockPopup !== 'none' ? (
            <div className="rounded-[10px] border border-[#00bfff] bg-black p-4 space-y-3">
              {dockPopup === 'mode' && (
                <>
                  <div className="flex items-center justify-between gap-2">
                    <span className="orc-display text-xs font-bold tracking-wider text-[#29c7ff]">
                      RECEIVER MODE
                    </span>
                    <div className="flex items-center gap-3">
                      <span className="text-xs orc-display text-[#6bff00]">
                        {bandProfile?.name ?? '—'}
                      </span>
                      <button
                        type="button"
                        onClick={() => setDockPopup('none')}
                        className="min-h-[34px] px-3 rounded border border-[#00bcff]/50 bg-[#081826] text-xs font-semibold text-white inline-flex items-center gap-1"
                      >
                        <X className="w-3.5 h-3.5" />
                        CLOSE
                      </button>
                    </div>
                  </div>
                  <div className="grid grid-cols-3 sm:grid-cols-6 gap-2">
                    {HOME_MODE_HELP.map((m) => {
                      const active = selectedModeHelp === m.id;
                      const isUsual =
                        bandProfile &&
                        bandProfile.mode !== 'none' &&
                        m.label.toLowerCase() === bandProfile.mode;
                      return (
                        <button
                          key={m.id}
                          type="button"
                          onClick={() => setSelectedModeHelp(m.id)}
                          className={`min-h-[44px] px-2 rounded border text-xs font-bold orc-display relative ${
                            active
                              ? 'border-[#6bff00] bg-[#0a2610] text-white'
                              : 'border-[#00bfff]/60 bg-[#071320] text-[#b7cad8] hover:border-[#00bcff]'
                          }`}
                        >
                          {m.label}
                          {isUsual && (
                            <span className="block text-[9px] text-[#6bff00] font-normal">
                              USUAL
                            </span>
                          )}
                        </button>
                      );
                    })}
                  </div>
                  <div className="text-xs text-[#ff9a2e]">
                    Device-only control: current firmware web_command.hpp does not expose Home mode_set yet. Selecting a mode here previews its native plain-language guide; active device mode remains{' '}
                    <span className="font-semibold text-white">{modeInfo.display}</span>.
                  </div>
                  <div className="space-y-1 text-xs text-[#c7d8e6] pt-1 border-t border-[#00bfff]/45">
                    <div className="font-semibold text-white">
                      {HOME_MODE_HELP[selectedModeHelp]?.title}
                    </div>
                    {HOME_MODE_HELP[selectedModeHelp]?.lines.map((line) => (
                      <p key={line}>{line}</p>
                    ))}
                  </div>
                </>
              )}

              {dockPopup === 'filter' && (
                <>
                  <div className="flex items-center justify-between gap-2">
                    <span className="orc-display text-xs font-bold tracking-wider text-[#29c7ff]">
                      RECEIVER FILTER
                    </span>
                    <div className="flex items-center gap-3">
                      <span className="text-xs orc-display text-[#6bff00]">{modeInfo.display}</span>
                      <button
                        type="button"
                        onClick={() => setDockPopup('none')}
                        className="min-h-[34px] px-3 rounded border border-[#00bcff]/50 bg-[#081826] text-xs font-semibold text-white inline-flex items-center gap-1"
                      >
                        <X className="w-3.5 h-3.5" />
                        CLOSE
                      </button>
                    </div>
                  </div>
                  {filterStd.presetsHz.length === 0 ? (
                    <p className="text-xs text-[#9eb7c9]">
                      This band sets its own filter width (fixed by demodulator).
                    </p>
                  ) : (
                    <div className="flex flex-wrap gap-2">
                      {filterStd.presetsHz.map((hz) => {
                        const isActive = status?.filter_bandwidth_hz === hz;
                        const isStd = hz === filterStd.standardHz;
                        return (
                          <button
                            key={hz}
                            type="button"
                            disabled
                            title="Filter bandwidth write is not yet exposed by firmware web_command.hpp"
                            className={`min-h-[42px] px-3 rounded border text-xs orc-tabular cursor-not-allowed ${
                              isActive
                                ? 'border-[#6bff00] bg-[#0a2610] text-white'
                                : 'border-[#00bfff]/45 bg-[#071320] text-[#7c96aa]'
                            }`}
                          >
                            {formatKhzLabel(hz)}
                            {isStd && (
                              <span className="ml-1.5 text-[10px] text-[#6bff00]">STD</span>
                            )}
                          </button>
                        );
                      })}
                    </div>
                  )}
                  <div className="flex flex-wrap items-center gap-2 pt-1">
                    <button
                      type="button"
                      onClick={() => setShowFilterEdges((e) => !e)}
                      className={`min-h-[40px] px-3.5 rounded border text-xs font-semibold orc-display ${
                        showFilterEdges
                          ? 'border-[#6bff00] bg-[#0a2610] text-white'
                          : 'border-[#00bfff]/60 bg-[#071320] text-[#b7cad8]'
                      }`}
                    >
                      {showFilterEdges ? 'EDGES ON (BROWSER)' : 'EDGES OFF (BROWSER)'}
                    </button>
                    <span className="text-xs text-[#9eb7c9]">
                      Band: {filterStd.name} · Current width:{' '}
                      {status?.filter_bandwidth_hz
                        ? formatKhzLabel(status.filter_bandwidth_hz)
                        : 'UNAVAILABLE'}
                    </span>
                  </div>
                  <p className="text-xs text-[#ff9a2e]">
                    Filter width selection requires a firmware web API extension (see FIRMWARE_INTEGRATION_HANDOFF.md). EDGES toggles the browser spectrum passband lines locally.
                  </p>
                </>
              )}

              {dockPopup === 'gain' && (
                <>
                  <div className="flex items-center justify-between gap-2">
                    <span className="orc-display text-xs font-bold tracking-wider text-[#29c7ff]">
                      RECEIVER GAIN
                    </span>
                    <button
                      type="button"
                      onClick={() => setDockPopup('none')}
                      className="min-h-[34px] px-3 rounded border border-[#00bcff]/50 bg-[#081826] text-xs font-semibold text-white inline-flex items-center gap-1"
                    >
                      <X className="w-3.5 h-3.5" />
                      CLOSE
                    </button>
                  </div>
                  <div className="text-xs text-[#ff9a2e]">
                    RF Gain, SMART/Tuner AGC, RTL AGC, and Bias-T state are not serialized in current firmware GET /api/status or POST /api/action. Values are shown as UNAVAILABLE rather than fabricated.
                  </div>
                  <div className="space-y-1 text-xs text-[#9eb7c9] pt-1 border-t border-[#00bfff]/45">
                    <p>SMART: OrcSDR picks the lowest gain that sounds clean (Tab5 touchscreen / serial).</p>
                    <p>MANUAL: Choose the tuner RF gain step directly on the device.</p>
                    <p>RTL AGC: Extra digital gain after the ADC. Normally OFF.</p>
                  </div>
                </>
              )}
            </div>
          ) : (
            <>
              {/* READOUT STRIP: Frequency + Browser Display Controls (Contrast, Palette, Speed) + Mode Chip */}
              <div className="grid grid-cols-1 xl:grid-cols-[minmax(0,1fr)_auto] gap-2.5 items-center">
                <div className="flex items-baseline gap-2.5 flex-wrap">
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => setKeypadOpen(true)}
                    className="inline-flex items-baseline gap-2 px-2 py-1 rounded-[7px] border border-transparent hover:border-[#00bfff]/60 transition-colors disabled:opacity-50 text-left"
                    title="Tap for direct frequency keypad (0.024–1766.0 MHz)"
                  >
                    <span className="text-3xl sm:text-4xl font-bold orc-pixel text-[#6bff00] tracking-tight">
                      {freq.value}
                    </span>
                    <span className="text-base font-bold orc-display text-[#6bff00]">
                      {freq.unit}
                    </span>
                  </button>
                  {isTuningPending && (
                    <span className="text-xs font-bold orc-display text-[#ffe421]">
                      TUNING ({(requestedHz! / 1_000_000).toFixed(3)} MHz)
                    </span>
                  )}
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => setKeypadOpen(true)}
                    className="min-h-[36px] px-2.5 rounded-[7px] border border-[#00bfff]/65 bg-black text-xs orc-display font-bold text-[#00bfff] hover:border-[#5eff1a] hover:text-[#6bff00] inline-flex items-center gap-1 disabled:opacity-40"
                  >
                    <Hash className="w-3.5 h-3.5" />
                    KEYPAD
                  </button>
                </div>

                {/* Browser-local waterfall presentation + Mode chip */}
                <div className="flex flex-wrap items-center gap-2">
                  {/* CONTRAST 1..7 (browser-local) */}
                  <div
                    className="inline-flex items-center gap-1 rounded-[8px] border border-[#00bfff]/60 bg-black p-1"
                    title="Browser-local waterfall contrast (does not change device state)"
                  >
                    <button
                      type="button"
                      onClick={() => setContrast((c) => Math.max(1, c - 1))}
                      className="min-h-[34px] min-w-[32px] rounded-[6px] border border-[#00bfff]/55 bg-black text-[#6bff00] font-bold hover:border-[#5eff1a]"
                      aria-label="Decrease waterfall contrast"
                    >
                      &lt;
                    </button>
                    <span className="px-2 text-[11px] orc-display orc-tabular text-[#00bfff] whitespace-nowrap">
                      WF CONTRAST {contrast}
                    </span>
                    <button
                      type="button"
                      onClick={() => setContrast((c) => Math.min(7, c + 1))}
                      className="min-h-[34px] min-w-[32px] rounded-[6px] border border-[#00bfff]/55 bg-black text-[#6bff00] font-bold hover:border-[#5eff1a]"
                      aria-label="Increase waterfall contrast"
                    >
                      &gt;
                    </button>
                  </div>

                  {/* PALETTE (browser-local) */}
                  <button
                    type="button"
                    onClick={() => setPaletteIndex((i) => (i + 1) % WATERFALL_PALETTES.length)}
                    title="Browser-local waterfall color palette"
                    className="min-h-[44px] px-3 rounded-[8px] border border-[#00bfff]/60 bg-black hover:border-[#5eff1a] text-center"
                  >
                    <div className="text-[10px] orc-display text-[#00bfff] leading-tight">PALETTE</div>
                    <div className="text-xs font-bold orc-tabular text-[#6bff00] leading-tight mt-0.5">
                      {activePalette}
                    </div>
                  </button>

                  {/* SPEED (browser-local) */}
                  <button
                    type="button"
                    onClick={() => setSpeedIndex((i) => (i + 1) % WATERFALL_SPEEDS.length)}
                    title="Browser-local waterfall scroll speed"
                    className="min-h-[44px] px-3 rounded-[8px] border border-[#00bfff]/60 bg-black hover:border-[#5eff1a] text-center"
                  >
                    <div className="text-[10px] orc-display text-[#00bfff] leading-tight">SPEED</div>
                    <div className="text-xs font-bold orc-tabular text-[#6bff00] leading-tight mt-0.5">
                      {activeSpeed}
                    </div>
                  </button>

                  {/* MODE CHIP */}
                  <button
                    type="button"
                    onClick={() => setDockPopup('mode')}
                    className="min-h-[44px] min-w-[78px] px-3 rounded-[8px] border border-[#00bfff]/70 bg-black hover:border-[#5eff1a] text-center"
                  >
                    <div className="text-[10px] orc-display text-[#00bfff] leading-tight">MODE</div>
                    <div className="text-xs font-bold orc-tabular text-[#6bff00] leading-tight mt-0.5">
                      {modeInfo.display}
                    </div>
                  </button>
                </div>
              </div>

              {/* CONTROL ROW: < SPAN > | < TUNE > | < STEP SIZE > | FILTER | GAIN */}
              <div className="grid grid-cols-1 sm:grid-cols-2 xl:grid-cols-[1fr_1fr_1fr_auto_auto] gap-2">
                {/* SPAN stepper -> real span_down / span_up */}
                <div className="rounded-[8px] border border-[#00bfff]/65 bg-black p-1 flex items-center justify-between gap-1">
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void onFirmwareAction('span_down')}
                    className="min-h-[44px] min-w-[36px] rounded-[6px] border border-[#00bfff]/55 bg-black text-[#6bff00] hover:border-[#5eff1a] flex items-center justify-center disabled:opacity-35"
                    aria-label="Decrease span"
                  >
                    <ChevronLeft className="w-4 h-4" />
                  </button>
                  <div className="text-center px-1">
                    <div className="text-[10px] orc-display text-[#00bfff]">SPAN</div>
                    <div className="text-xs font-bold orc-tabular text-[#6bff00]">
                      {formatSpanKhz(status?.span_hz)}
                    </div>
                  </div>
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void onFirmwareAction('span_up')}
                    className="min-h-[44px] min-w-[36px] rounded-[6px] border border-[#00bfff]/55 bg-black text-[#6bff00] hover:border-[#5eff1a] flex items-center justify-center disabled:opacity-35"
                    aria-label="Increase span"
                  >
                    <ChevronRight className="w-4 h-4" />
                  </button>
                </div>

                {/* TUNE stepper -> real step_down / step_up */}
                <div className="rounded-[8px] border border-[#00bfff]/65 bg-black p-1 flex items-center justify-between gap-1">
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void onFirmwareAction('step_down')}
                    className="min-h-[44px] min-w-[36px] rounded-[6px] border border-[#00bfff]/55 bg-black text-[#6bff00] hover:border-[#5eff1a] flex items-center justify-center disabled:opacity-35"
                    aria-label="Step frequency down"
                  >
                    <ChevronLeft className="w-4 h-4" />
                  </button>
                  <div className="text-center px-1">
                    <div className="text-[10px] orc-display text-[#00bfff]">TUNE</div>
                    <div className="text-xs font-bold orc-tabular text-[#6bff00]">
                      {formatStepKhz(stepHz)}
                    </div>
                  </div>
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void onFirmwareAction('step_up')}
                    className="min-h-[44px] min-w-[36px] rounded-[6px] border border-[#00bfff]/55 bg-black text-[#6bff00] hover:border-[#5eff1a] flex items-center justify-center disabled:opacity-35"
                    aria-label="Step frequency up"
                  >
                    <ChevronRight className="w-4 h-4" />
                  </button>
                </div>

                {/* STEP SIZE (read-only / FIXED indicator — step_size_up/down not yet in web_command.hpp) */}
                <div
                  className="rounded-[8px] border border-[#00bfff]/40 bg-black p-1 flex items-center justify-between gap-1"
                  title="Per-band step size selection is controlled on Tab5 (not yet in web_command.hpp)"
                >
                  <button
                    type="button"
                    disabled
                    className="min-h-[44px] min-w-[36px] rounded-[6px] border border-[#2a3846] bg-black text-[#4f6273] flex items-center justify-center cursor-not-allowed"
                    aria-label="Step size down unavailable over LAN"
                  >
                    <ChevronLeft className="w-4 h-4" />
                  </button>
                  <div className="text-center px-1">
                    <div className="text-[10px] orc-display text-[#00bfff]">STEP SIZE</div>
                    <div className="text-xs font-bold orc-tabular text-[#8ea4b5]">
                      {stepAdjustable ? formatStepKhz(stepHz) : 'FIXED'}
                    </div>
                  </div>
                  <button
                    type="button"
                    disabled
                    className="min-h-[44px] min-w-[36px] rounded-[6px] border border-[#2a3846] bg-black text-[#4f6273] flex items-center justify-center cursor-not-allowed"
                    aria-label="Step size up unavailable over LAN"
                  >
                    <ChevronRight className="w-4 h-4" />
                  </button>
                </div>

                {/* FILTER button */}
                <button
                  type="button"
                  onClick={() => setDockPopup('filter')}
                  className="min-h-[54px] min-w-[104px] px-3 rounded-[8px] border border-[#00bfff]/65 bg-black hover:border-[#5eff1a] text-center"
                >
                  <div className="text-[10px] orc-display text-[#00bfff]">FILTER</div>
                  <div className="text-xs font-bold orc-tabular text-[#6bff00] mt-0.5">
                    {status?.filter_bandwidth_hz
                      ? formatKhzLabel(status.filter_bandwidth_hz)
                      : 'N/A'}
                  </div>
                </button>

                {/* GAIN button (truthfully UNAVAILABLE until exposed in /api/status) */}
                <button
                  type="button"
                  onClick={() => setDockPopup('gain')}
                  className="min-h-[54px] min-w-[104px] px-3 rounded-[8px] border border-[#00bfff]/65 bg-black hover:border-[#ffbe2e] text-center"
                >
                  <div className="text-[10px] orc-display text-[#00bfff] inline-flex items-center gap-1">
                    <Sliders className="w-3 h-3" />
                    GAIN
                  </div>
                  <div className="text-xs font-bold orc-tabular text-[#8ea4b5] mt-0.5">N/A</div>
                </button>
              </div>
            </>
          )}
        </section>
      </div>

      {/* NATIVE-STYLE RECEIVER TELEMETRY FOOTER BAR (home_dashboard.cpp:764-806) */}
      <section className="orc-panel px-3.5 py-2.5 flex flex-wrap items-center justify-between gap-x-4 gap-y-2 text-xs orc-tabular">
        <span className="font-bold text-[#6bff00]">
          {isDisconnected
            ? 'DISCONNECTED'
            : connectionMode === 'simulated'
              ? 'PREVIEW SIM'
              : 'ORCSDR'}
        </span>
        <span className="text-[#7c96aa]">
          RATE{' '}
          <strong className="text-[#c7d8e6] font-semibold">
            {status?.effective_sps
              ? `${(status.effective_sps / 1_000_000).toFixed(3)} MSPS`
              : 'N/A'}
          </strong>
        </span>
        <span className="text-[#7c96aa]">
          BW{' '}
          <strong className="text-[#6bff00] font-semibold">
            {status?.filter_bandwidth_hz ? formatKhzLabel(status.filter_bandwidth_hz) : 'N/A'}
          </strong>
        </span>
        <span className="text-[#7c96aa]" title="Not yet serialized by firmware /api/status">
          GAIN <strong className="text-[#8fa6b8] font-semibold">N/A</strong>
        </span>
        <span className="text-[#7c96aa]" title="Not yet serialized by firmware /api/status">
          BIAS <strong className="text-[#8fa6b8] font-semibold">N/A</strong>
        </span>
        <span className="text-[#7c96aa]">
          AUDIO <strong className="text-[#c7d8e6] font-semibold uppercase">{audioState}</strong>
        </span>
        {typeof status?.battery_percent === 'number' && status.battery_percent >= 0 && (
          <span className="text-[#7c96aa]">
            BAT <strong className="text-[#6bff00] font-semibold">{status.battery_percent}%</strong>
          </span>
        )}
        <div className="flex items-center gap-2 ml-auto">
          <span className="font-semibold text-[#6bff00]">
            {dbfs !== null ? `${dbfs.toFixed(0)} dBFS` : '— dBFS'}
          </span>
          {/* 9-segment S-meter matching home_dashboard.cpp:791-793 */}
          <div className="flex items-center gap-1" aria-label="Relative signal meter">
            {Array.from({ length: 9 }).map((_, i) => (
              <span
                key={i}
                className={`inline-block w-2.5 h-3.5 rounded-[1px] ${
                  i < activeMeterSegments ? 'bg-[#6bff00]' : 'bg-[#1c2b38]'
                }`}
              />
            ))}
          </div>
        </div>
      </section>

      {/* Collapsible Imported Source Inventory & Skipped-Files Audit Drawer */}
      <section className="orc-panel rounded-lg p-3.5 sm:p-4">
        <button
          type="button"
          onClick={() => setAuditOpen((o) => !o)}
          className="w-full flex items-center justify-between gap-3 text-left"
          aria-expanded={auditOpen}
        >
          <div className="flex items-center gap-2.5">
            <FileCode2 className="w-4 h-4 text-[#29c7ff] shrink-0" />
            <div>
              <h2 className="orc-display text-xs font-semibold tracking-wider text-white">
                Imported Source Inventory &amp; Hardware Boundary Notes
              </h2>
              <p className="text-xs text-[#8fa6b8]">{SKIPPED_IMPORT_AUDIT.skippedCountNote}</p>
            </div>
          </div>
          <span className="text-xs orc-tabular text-[#29c7ff] shrink-0">
            {auditOpen ? 'Hide' : 'Show'}
          </span>
        </button>

        {auditOpen && (
          <div className="mt-3 pt-3 border-t border-[#00bfff]/45 grid grid-cols-1 lg:grid-cols-3 gap-4 text-xs">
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
        title="ENTER FREQUENCY"
        minMhz={0.024}
        maxMhz={1766.0}
        initialMhz={appliedHz ? appliedHz / 1_000_000 : 121.45}
        onClose={() => setKeypadOpen(false)}
        onSubmitHz={(hz) => void dispatchTuneHz(hz)}
      />
    </div>
  );
};

import React, { useEffect, useMemo, useState } from 'react';
import {
  Activity,
  AlertTriangle,
  Archive,
  ArrowLeft,
  ChevronDown,
  ChevronLeft,
  ChevronRight,
  ChevronUp,
  Filter,
  Plane,
  Radio,
  Search,
  Settings2,
  Sliders,
  Sparkles,
  WifiOff,
  X,
} from 'lucide-react';
import type {
  AcarsAircraftSummary,
  AcarsMessageRecord,
  AcarsPreviewState,
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  PreviewState,
} from '../types/orcsdr';
import {
  ACARS_ARCHIVE_ROWS_PER_PAGE,
  ACARS_AIRCRAFT_ROWS_PER_PAGE,
  ACARS_DEMO_SCENARIOS,
  ACARS_HISTORY_CAPACITY,
  ACARS_LIVE_ROWS_PER_PAGE,
  ACARS_MAX_HZ,
  ACARS_MIN_HZ,
  ACARS_REGIONS,
  airlineName,
  clampAcarsFrequencyHz,
  escapeText,
  filterAcarsMessages,
  fmtAcarsTime,
  fmtMhz,
  fmtReceiverState,
  fmtTuneState,
  getAcarsRegion,
  isVdl2Channel,
  labelName,
} from '../utils/acarsFormat';

type AcarsTab = 'live' | 'aircraft' | 'channels' | 'activity' | 'archive' | 'setup';

interface AcarsDashboardPageProps {
  status: FirmwareStatus | null;
  preview: PreviewState | null;
  connectionMode: ConnectionMode;
  stale: boolean;
  onPreviewAcarsAction: (action: string, value?: number | string | boolean) => Promise<void>;
  onNavigate: (id: DashboardId | 'dsp_lab') => void;
}

const TABS: Array<{ id: AcarsTab; label: string; icon: React.ComponentType<{ className?: string }> }> = [
  { id: 'live', label: 'LIVE', icon: Radio },
  { id: 'aircraft', label: 'AIRCRAFT', icon: Plane },
  { id: 'channels', label: 'CHANNELS', icon: Sliders },
  { id: 'activity', label: 'ACTIVITY', icon: Activity },
  { id: 'archive', label: 'ARCHIVE', icon: Archive },
  { id: 'setup', label: 'SETUP', icon: Settings2 },
];

const EMPTY_HARDWARE_STATE: AcarsPreviewState = {
  simulated: true,
  receive_only: true,
  demo_mode: false,
  demo_scenario: 'disconnected',
  receiver_state: 'disconnected',
  tune_state: 'not_tuned',
  capabilities: {
    live_reception: false,
    multi_channel: false,
    archive_http: false,
    signal_diagnostics: false,
    vdl2_acars: true,
    cpdlc_decoded: false,
    hfdl_supported: false,
    adsb_correlation: false,
  },
  region: 'north_america',
  preset_index: 0,
  custom_frequency_active: false,
  custom_frequency_hz: 131_550_000,
  requested_hz: 131_550_000,
  tuned_hz: 0,
  vdl2_active: false,
  preferences: {
    region: 'north_america',
    text_format: 'escaped',
    show_raw_text: true,
    highlight_corrected: true,
    filter: 'all',
    aircraft_sort: 'recent',
  },
  history_capacity: ACARS_HISTORY_CAPACITY,
  aircraft_capacity: 16,
  messages_total: 0,
  evictions: 0,
  stats: {
    sync_candidates: 0,
    crc_ok: 0,
    corrected: 0,
    crc_rejected: 0,
    framing_rejected: 0,
    overflows: 0,
    bits: 0,
    queue_drops: 0,
  },
  channel_counts: {},
  messages: [],
  aircraft: [],
  available_tails: [],
  available_labels: [],
};

function formatAckField(ack: number): string {
  if (ack === 0x15) return 'NAK (0x15)';
  if (ack >= 0x20 && ack <= 0x7e) return `${String.fromCharCode(ack)} (0x${ack.toString(16).toUpperCase().padStart(2, '0')})`;
  return `0x${(ack & 0xff).toString(16).toUpperCase().padStart(2, '0')}`;
}

function wrapMonoLines(text: string, cols = 57): string[] {
  if (!text) return ['(no text in this block)'];
  const lines: string[] = [];
  for (let i = 0; i < text.length; i += cols) {
    lines.push(text.slice(i, i + cols));
  }
  return lines;
}

export const AcarsDashboardPage: React.FC<AcarsDashboardPageProps> = ({
  status,
  preview,
  connectionMode,
  stale,
  onPreviewAcarsAction,
  onNavigate,
}) => {
  const isSimulated = connectionMode === 'simulated' && Boolean(preview?.acars);
  const acars: AcarsPreviewState = isSimulated && preview?.acars ? preview.acars : EMPTY_HARDWARE_STATE;

  const [activeTab, setActiveTab] = useState<AcarsTab>('live');
  const [liveOffset, setLiveOffset] = useState(0);
  const [aircraftOffset, setAircraftOffset] = useState(0);
  const [archiveOffset, setArchiveOffset] = useState(0);
  const [selectedTail, setSelectedTail] = useState<string | null>(null);

  // Selected message detail snapshot (preserves copy if evicted from 48-slot ring)
  const [detailCopy, setDetailCopy] = useState<AcarsMessageRecord | null>(null);
  const [detailScrollLine, setDetailScrollLine] = useState(0);

  // Web browse/filter controls (LIVE quick search + ARCHIVE filters)
  const [liveSearch, setLiveSearch] = useState('');
  const [archiveTail, setArchiveTail] = useState('');
  const [archiveLabel, setArchiveLabel] = useState('');
  const [archiveFlight, setArchiveFlight] = useState('');
  const [archiveFreq, setArchiveFreq] = useState('');
  const [archiveSearch, setArchiveSearch] = useState('');

  // Custom frequency editor input (MHz)
  const [customMhzInput, setCustomMhzInput] = useState(fmtMhz(acars.requested_hz));
  const [customFreqError, setCustomFreqError] = useState<string | null>(null);

  useEffect(() => {
    setCustomMhzInput(fmtMhz(acars.requested_hz));
  }, [acars.requested_hz]);

  const messagesBySeq = useMemo(() => {
    const map = new Map<number, AcarsMessageRecord>();
    for (const m of acars.messages) map.set(m.sequence, m);
    return map;
  }, [acars.messages]);

  // Filtered LIVE list (respects native preferences.filter + optional web quick search)
  const liveFiltered = useMemo(() => {
    const mapped = acars.messages.map((m) => ({
      ...m,
      summary: m.interpretation.summary,
    }));
    return filterAcarsMessages(mapped, {
      repairedOnly: acars.preferences.filter === 'repaired_only',
      search: liveSearch,
    });
  }, [acars.messages, acars.preferences.filter, liveSearch]);

  // Filtered ARCHIVE list (supports tail, label, flight, frequency, text search)
  const archiveFiltered = useMemo(() => {
    const mapped = acars.messages.map((m) => ({
      ...m,
      summary: m.interpretation.summary,
    }));
    return filterAcarsMessages(mapped, {
      tail: archiveTail,
      label: archiveLabel,
      flight: archiveFlight,
      frequency: archiveFreq,
      search: archiveSearch,
    });
  }, [acars.messages, archiveTail, archiveLabel, archiveFlight, archiveFreq, archiveSearch]);

  // Clamp pagination offsets when lists shrink
  useEffect(() => {
    if (liveOffset >= liveFiltered.length && liveOffset > 0) {
      setLiveOffset(0);
    }
  }, [liveFiltered.length, liveOffset]);

  useEffect(() => {
    if (aircraftOffset >= acars.aircraft.length && aircraftOffset > 0) {
      setAircraftOffset(0);
    }
  }, [acars.aircraft.length, aircraftOffset]);

  useEffect(() => {
    if (archiveOffset >= archiveFiltered.length && archiveOffset > 0) {
      setArchiveOffset(0);
    }
  }, [archiveFiltered.length, archiveOffset]);

  // Keep selected aircraft valid
  const activeAircraft: AcarsAircraftSummary | null = useMemo(() => {
    if (acars.aircraft.length === 0) return null;
    if (selectedTail) {
      const found = acars.aircraft.find((a) => a.tail === selectedTail);
      if (found) return found;
    }
    return acars.aircraft[0];
  }, [acars.aircraft, selectedTail]);

  // Active detail record & eviction status
  const detailRecord = detailCopy ? (messagesBySeq.get(detailCopy.sequence) ?? detailCopy) : null;
  const detailEvicted = Boolean(detailCopy && !messagesBySeq.has(detailCopy.sequence));

  const detailNavList = activeTab === 'archive' ? archiveFiltered : liveFiltered;
  const detailIndex = detailRecord
    ? detailNavList.findIndex((m) => m.sequence === detailRecord.sequence)
    : -1;
  const newerRecord = detailIndex > 0 ? detailNavList[detailIndex - 1] : null;
  const olderRecord =
    detailIndex >= 0 && detailIndex + 1 < detailNavList.length
      ? detailNavList[detailIndex + 1]
      : null;

  const openDetail = (rec: AcarsMessageRecord) => {
    setDetailCopy(rec);
    setDetailScrollLine(0);
  };

  // Keyboard navigation inside MESSAGE DETAIL
  useEffect(() => {
    if (!detailRecord) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.key === 'Escape') {
        setDetailCopy(null);
      } else if (e.key === 'ArrowLeft' && olderRecord) {
        openDetail(olderRecord);
      } else if (e.key === 'ArrowRight' && newerRecord) {
        openDetail(newerRecord);
      }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [detailRecord, olderRecord, newerRecord]);

  const currentRegion = getAcarsRegion(acars.region);
  const currentScenarioObj =
    ACARS_DEMO_SCENARIOS.find((s) => s.id === acars.demo_scenario) ?? ACARS_DEMO_SCENARIOS[0];

  const handleApplyCustomFreq = (e: React.FormEvent) => {
    e.preventDefault();
    if (!isSimulated) return;
    const parsed = Number(customMhzInput.trim());
    if (!Number.isFinite(parsed)) {
      setCustomFreqError('Enter frequency in MHz (118.000 - 137.000)');
      return;
    }
    const hz = Math.round(parsed * 1_000_000);
    if (hz < ACARS_MIN_HZ || hz > ACARS_MAX_HZ) {
      setCustomFreqError('Out of VHF airband range (118.000 - 137.000 MHz)');
      return;
    }
    setCustomFreqError(null);
    const snapped = clampAcarsFrequencyHz(hz);
    void onPreviewAcarsAction('set_custom_frequency', snapped);
  };

  const cycleArchiveTail = () => {
    const list = ['', ...acars.available_tails];
    const idx = list.indexOf(archiveTail);
    setArchiveTail(list[(idx + 1) % list.length]);
    setArchiveOffset(0);
  };

  const cycleArchiveLabel = () => {
    const list = ['', ...acars.available_labels];
    const idx = list.indexOf(archiveLabel);
    setArchiveLabel(list[(idx + 1) % list.length]);
    setArchiveOffset(0);
  };

  const clearArchiveFilters = () => {
    setArchiveTail('');
    setArchiveLabel('');
    setArchiveFlight('');
    setArchiveFreq('');
    setArchiveSearch('');
    setArchiveOffset(0);
  };

  // Initial connecting state
  if (connectionMode === 'connecting' && !status && !preview) {
    return (
      <div className="mx-auto max-w-[1360px] p-4">
        <div className="rounded border border-[#206984]/60 bg-[#080e14] p-8 text-center">
          <p className="font-mono text-sm tracking-widest text-[#29c7ff]">
            CONNECTING TO ORCSDR ACARS RECEIVER...
          </p>
          <p className="mt-2 text-xs text-[#9c9e9c]">
            Probing verified firmware status and preview capabilities.
          </p>
        </div>
      </div>
    );
  }

  const receiverStateText = isSimulated
    ? fmtReceiverState(acars.receiver_state)
    : connectionMode === 'disconnected'
      ? 'RECEIVER UNREACHABLE'
      : 'ACARS HTTP FEED NOT EXPOSED BY FIRMWARE';

  const tuneStateText = isSimulated
    ? fmtTuneState(acars.tune_state, acars.capabilities.live_reception)
    : 'NOT TUNED - NO ACARS HTTP API';

  const demoBadgeActive = isSimulated && acars.demo_mode;
  const liveSlice = liveFiltered.slice(liveOffset, liveOffset + ACARS_LIVE_ROWS_PER_PAGE);
  const aircraftSlice = acars.aircraft.slice(
    aircraftOffset,
    aircraftOffset + ACARS_AIRCRAFT_ROWS_PER_PAGE,
  );
  const archiveSlice = archiveFiltered.slice(
    archiveOffset,
    archiveOffset + ACARS_ARCHIVE_ROWS_PER_PAGE,
  );

  // Activity computed percentages
  const verifiedPerSyncPct =
    acars.stats.sync_candidates > 0
      ? `${((acars.stats.crc_ok / acars.stats.sync_candidates) * 100).toFixed(1)}%`
      : '--';
  const repairedSharePct =
    acars.stats.crc_ok > 0
      ? `${((acars.stats.corrected / acars.stats.crc_ok) * 100).toFixed(1)}%`
      : '--';

  return (
    <div className="mx-auto max-w-[1360px] space-y-2.5 px-2.5 py-2.5 sm:px-4 sm:py-3">
      {/* ---- Disconnected Banner ---- */}
      {connectionMode === 'disconnected' && (
        <div className="flex flex-wrap items-center justify-between gap-2 rounded border border-[#ff3b3b]/60 bg-[#ff3b3b]/10 px-3 py-2 text-xs text-[#ffd2d2]">
          <div className="flex items-center gap-2 font-mono">
            <WifiOff className="h-4 w-4 shrink-0 text-[#ff3b3b]" />
            <span>
              CONNECTION LOST — Receiver status unavailable. No synthetic ACARS messages are generated while disconnected.
            </span>
          </div>
          <button
            type="button"
            onClick={() => onNavigate('home')}
            className="rounded border border-[#ff3b3b]/60 bg-black/50 px-2.5 py-1 font-mono text-[11px] text-white hover:bg-[#ff3b3b]/20"
          >
            HOME
          </button>
        </div>
      )}

      {/* ---- Stale Telemetry Banner ---- */}
      {stale && connectionMode !== 'disconnected' && (
        <div className="flex flex-wrap items-center justify-between gap-2 rounded border border-[#ffa400]/60 bg-[#ffa400]/10 px-3 py-2 font-mono text-xs text-[#ffe0a6]">
          <div className="flex items-center gap-2">
            <AlertTriangle className="h-4 w-4 shrink-0 text-[#ffa400]" />
            <span>
              TELEMETRY STALE — Last fresh /api/status exceeded 3.5s. Holding last observed state without fabricating
              new messages.
            </span>
          </div>
        </div>
      )}

      {/* ---- Unverified Device Mode Notice (No /api/capabilities or /api/acars in Firmware Yet) ---- */}
      {connectionMode === 'hardware' && (
        <div className="rounded border border-[#ffa400]/60 bg-[#ffa400]/10 px-3 py-2 text-xs text-[#ffe0a6]">
          <div className="flex flex-wrap items-start justify-between gap-2">
            <div className="space-y-1">
              <div className="flex items-center gap-2 font-mono font-semibold text-[#ffa400]">
                <AlertTriangle className="h-4 w-4 shrink-0" />
                <span>NON-PREVIEW ENDPOINT — CAPABILITIES UNVERIFIED (NO /api/capabilities OR /api/acars)</span>
              </div>
              <p className="text-[#d9d0bd]">
                Verified <span className="font-mono text-white">/api/status</span> reports:{' '}
                <span className="font-mono text-[#29c7ff]">
                  mode={status?.mode ?? '--'}, freq={status ? `${fmtMhz(status.frequency_hz)} MHz` : '--'}, rtl_ready=
                  {status ? String(status.rtl_ready) : '--'}
                </span>
                . Inspected firmware (<span className="font-mono">web_console.cpp:352-399</span>,{' '}
                <span className="font-mono">web_command.hpp</span>) does not expose a versioned capability handshake,{' '}
                <span className="font-mono">open=acars</span>, or <span className="font-mono">/api/acars</span>.
                Generic <span className="font-mono">freq=</span> tuning is disabled here because{' '}
                <span className="font-mono">main.cpp:13628</span> routes it through{' '}
                <span className="font-mono">home_tune_to(..., true)</span> (which switches bands/demodulation), and HTTP
                202 (<span className="font-mono">web_console.cpp:288</span>) only confirms queuing, not applied RF
                tuning. No synthetic aircraft or messages are substituted.
              </p>
            </div>
            <button
              type="button"
              onClick={() => onNavigate('fm')}
              className="rounded border border-[#206984] bg-black/60 px-2.5 py-1.5 font-mono text-[11px] text-[#29c7ff] hover:bg-[#206984]/20"
            >
              OPEN FM
            </button>
          </div>
        </div>
      )}

      {/* ---- Native Context Strip (acars_dashboard.cpp:323-364) ---- */}
      <section
        aria-label="ACARS receiver context"
        className="flex flex-col gap-2 rounded border border-[#206984]/70 bg-[#080e14] px-3 py-2 lg:flex-row lg:items-center lg:justify-between"
      >
        <div className="flex flex-wrap items-center gap-2 font-mono text-xs">
          {demoBadgeActive ? (
            <>
              <span className="rounded border border-[#ffa400] bg-[#ffa400]/15 px-2 py-0.5 font-bold tracking-wider text-[#ffa400]">
                DEMO DATA
              </span>
              <span className="font-semibold text-[#ffa400]">SYNTHETIC - NOT RF</span>
              <span className="text-[#4a6978]">|</span>
              <span className="text-[#d6e4ec]">{receiverStateText}</span>
              <span className="hidden text-[#9c9e9c] sm:inline">
                ({currentScenarioObj.name})
              </span>
            </>
          ) : (
            <>
              <span
                className={`rounded border px-2 py-0.5 font-bold tracking-wider ${
                  acars.receiver_state === 'running'
                    ? 'border-[#6bff42] bg-[#6bff42]/15 text-[#6bff42]'
                    : 'border-[#ffa400]/80 bg-[#ffa400]/10 text-[#ffa400]'
                }`}
              >
                LIVE
              </span>
              <span className="font-semibold text-[#e6eef3]">{receiverStateText}</span>
            </>
          )}
          <span className="rounded border border-[#206984]/80 bg-black/60 px-1.5 py-0.5 text-[10px] tracking-wider text-[#9c9e9c]">
            RX ONLY
          </span>
        </div>

        <div className="flex flex-wrap items-center gap-2 font-mono text-xs">
          <span className="text-[#9c9e9c]">REQUESTED</span>
          <span className="text-sm font-bold tabular-nums text-[#29c7ff]">
            {fmtMhz(acars.requested_hz)} MHz
          </span>
          {acars.custom_frequency_active && (
            <span className="rounded border border-[#29c7ff]/60 bg-[#29c7ff]/10 px-1.5 py-0.5 text-[10px] text-[#29c7ff]">
              CUSTOM
            </span>
          )}
          {acars.vdl2_active && (
            <span className="rounded border border-[#6bff42]/60 bg-[#6bff42]/10 px-1.5 py-0.5 text-[10px] text-[#6bff42]">
              VDL2 AVLC
            </span>
          )}
          <span className="text-[#4a6978]">-</span>
          <span
            className={
              acars.tune_state === 'tuned'
                ? 'font-semibold text-[#6bff42]'
                : acars.tune_state === 'failed'
                  ? 'font-semibold text-[#ff3b3b]'
                  : 'text-[#ffa400]'
            }
          >
            {tuneStateText}
          </span>
        </div>
      </section>

      {/* ---- Native 6-Tab Navigation Bar (acars_dashboard_layout.hpp) ---- */}
      <nav
        aria-label="ACARS dashboard tabs"
        className="grid grid-cols-3 gap-1.5 sm:grid-cols-6"
      >
        {TABS.map((tab) => {
          const Icon = tab.icon;
          const active = activeTab === tab.id && !detailRecord;
          return (
            <button
              key={tab.id}
              type="button"
              onClick={() => {
                setDetailCopy(null);
                setActiveTab(tab.id);
              }}
              className={`flex min-h-[44px] items-center justify-center gap-1.5 rounded border px-2 py-2 font-mono text-xs font-bold tracking-wider transition-colors ${
                active
                  ? 'border-[#29c7ff] bg-[#0a2334] text-[#29c7ff]'
                  : 'border-[#206984]/50 bg-[#080e14] text-[#9c9e9c] hover:border-[#29c7ff]/60 hover:text-white'
              }`}
            >
              <Icon className="h-3.5 w-3.5 shrink-0" />
              <span>{tab.label}</span>
            </button>
          );
        })}
      </nav>

      {/* ==================================================================== */}
      {/* MESSAGE DETAIL SUBVIEW (acars_dashboard.cpp:496-590)                 */}
      {/* ==================================================================== */}
      {detailRecord ? (
        <section aria-label="ACARS message detail" className="space-y-2.5">
          {/* Detail Top Bar */}
          <div className="flex flex-wrap items-center justify-between gap-2 rounded border border-[#206984]/70 bg-[#080e14] px-3 py-2">
            <div className="flex flex-wrap items-center gap-2">
              <button
                type="button"
                onClick={() => setDetailCopy(null)}
                className="flex min-h-[40px] items-center gap-1.5 rounded border border-[#29c7ff]/70 bg-[#0a2334] px-3 py-1.5 font-mono text-xs font-bold text-[#29c7ff] hover:bg-[#12364d]"
              >
                <ArrowLeft className="h-3.5 w-3.5" />
                BACK
              </button>
              <div className="font-mono text-sm font-bold tracking-wide text-white">
                MESSAGE DETAIL
                {detailRecord.source === 'demo' && (
                  <span className="ml-2 text-xs text-[#ffa400]">- DEMO (SYNTHETIC)</span>
                )}
              </div>
              {detailEvicted && (
                <span className="rounded border border-[#ffa400]/70 bg-[#ffa400]/15 px-2 py-0.5 font-mono text-[11px] text-[#ffa400]">
                  NO LONGER IN HISTORY (COPY SHOWN)
                </span>
              )}
            </div>

            <div className="flex items-center gap-1.5">
              <button
                type="button"
                disabled={!newerRecord}
                onClick={() => newerRecord && openDetail(newerRecord)}
                className="flex min-h-[40px] items-center gap-1 rounded border border-[#206984]/70 bg-black/60 px-3 py-1.5 font-mono text-xs font-semibold text-[#d6e4ec] hover:border-[#29c7ff] disabled:cursor-not-allowed disabled:opacity-40"
              >
                <ChevronLeft className="h-3.5 w-3.5" />
                NEWER
              </button>
              <button
                type="button"
                disabled={!olderRecord}
                onClick={() => olderRecord && openDetail(olderRecord)}
                className="flex min-h-[40px] items-center gap-1 rounded border border-[#206984]/70 bg-black/60 px-3 py-1.5 font-mono text-xs font-semibold text-[#d6e4ec] hover:border-[#29c7ff] disabled:cursor-not-allowed disabled:opacity-40"
              >
                OLDER
                <ChevronRight className="h-3.5 w-3.5" />
              </button>
            </div>
          </div>

          {/* Detail Body: Left Parsed Fields + Right Raw Text & Interpretation */}
          <div className="grid grid-cols-1 gap-2.5 lg:grid-cols-12">
            {/* Left Card: PARSED ACARS FIELDS */}
            <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3 lg:col-span-5">
              <h2 className="border-b border-[#206984]/50 pb-1.5 font-mono text-xs font-bold tracking-wider text-[#29c7ff]">
                PARSED ACARS FIELDS
              </h2>
              <dl className="mt-2.5 divide-y divide-[#206984]/25 font-mono text-xs">
                {[
                  {
                    k: 'AIRCRAFT',
                    v: detailRecord.tail || 'UNKNOWN',
                    cls: detailRecord.tail ? 'text-white font-bold' : 'text-[#9c9e9c]',
                  },
                  {
                    k: 'FLIGHT',
                    v: detailRecord.flight
                      ? `${detailRecord.flight}${airlineName(detailRecord.flight) ? ` (${airlineName(detailRecord.flight)})` : ''}`
                      : 'NOT IN BLOCK',
                    cls: detailRecord.flight ? 'text-[#29c7ff]' : 'text-[#9c9e9c]',
                  },
                  {
                    k: 'MODE',
                    v: detailRecord.mode || 'UNKNOWN',
                    cls: 'text-[#e6eef3]',
                  },
                  {
                    k: 'LABEL',
                    v: `${detailRecord.label || '--'}${labelName(detailRecord.label) ? ` — ${labelName(detailRecord.label)}` : ''}`,
                    cls: 'text-[#e6eef3]',
                  },
                  {
                    k: 'BLOCK ID',
                    v: detailRecord.block_id || '--',
                    cls: 'text-[#e6eef3]',
                  },
                  {
                    k: 'ACK',
                    v: formatAckField(detailRecord.ack),
                    cls: detailRecord.ack === 0x15 ? 'text-[#ffa400]' : 'text-[#6bff42]',
                  },
                  {
                    k: 'FREQUENCY',
                    v: `${fmtMhz(detailRecord.frequency_hz)} MHz${detailRecord.vdl2 ? ' (VDL2)' : ' (ACARS)'}`,
                    cls: 'text-[#29c7ff] tabular-nums',
                  },
                  {
                    k: 'RECEIVED',
                    v: fmtAcarsTime(detailRecord.received_utc, detailRecord.received_ms, true),
                    cls: 'text-[#e6eef3] tabular-nums',
                  },
                  {
                    k: 'BLOCK END',
                    v: `${detailRecord.end_marker_name} (0x${detailRecord.end_marker.toString(16).toUpperCase().padStart(2, '0')})`,
                    cls: 'text-[#e6eef3]',
                  },
                  {
                    k: 'INTEGRITY',
                    v:
                      detailRecord.corrections > 0
                        ? `CRC OK AFTER ${detailRecord.corrections}-BIT REPAIR`
                        : 'CRC VERIFIED',
                    cls:
                      detailRecord.corrections > 0
                        ? 'font-bold text-[#ffa400]'
                        : 'font-bold text-[#6bff42]',
                  },
                  {
                    k: 'SOURCE / SIZE',
                    v: `${detailRecord.source === 'demo' ? 'DEMO (SYNTHETIC)' : 'LIVE RF'}   ${detailRecord.raw_bytes} B   SEQ #${detailRecord.sequence}`,
                    cls: detailRecord.source === 'demo' ? 'text-[#ffa400]' : 'text-[#6bff42]',
                  },
                ].map((row) => (
                  <div key={row.k} className="grid grid-cols-12 gap-2 py-1.5">
                    <dt className="col-span-4 text-[#9c9e9c]">{row.k}</dt>
                    <dd className={`col-span-8 break-words ${row.cls}`}>{row.v}</dd>
                  </div>
                ))}
              </dl>
            </div>

            {/* Right Column: RAW TEXT + APPLICATION INTERPRETATION */}
            <div className="flex flex-col gap-2.5 lg:col-span-7">
              {/* Top-Right Card: RAW TEXT */}
              {(() => {
                const formatted = detailRecord.has_text
                  ? escapeText(detailRecord.text, acars.preferences.text_format)
                  : '';
                const wrapped = wrapMonoLines(formatted, 57);
                const visibleRows = 7;
                const maxScroll = Math.max(0, wrapped.length - visibleRows);
                const safeScroll = Math.min(detailScrollLine, maxScroll);
                const shownLines = wrapped.slice(safeScroll, safeScroll + visibleRows);

                return (
                  <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3">
                    <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#206984]/50 pb-1.5">
                      <h2 className="font-mono text-xs font-bold tracking-wider text-[#29c7ff]">
                        RAW TEXT ({acars.preferences.text_format.toUpperCase()},{' '}
                        {detailRecord.has_text ? detailRecord.text.length : 0} BYTES)
                      </h2>
                      <div className="flex items-center gap-1.5">
                        {isSimulated && (
                          <button
                            type="button"
                            onClick={() => void onPreviewAcarsAction('toggle_text_format')}
                            className="rounded border border-[#206984]/70 bg-black/60 px-2 py-1 font-mono text-[11px] text-[#29c7ff] hover:border-[#29c7ff]"
                          >
                            {acars.preferences.text_format === 'escaped' ? 'PLAIN' : 'ESCAPED'}
                          </button>
                        )}
                        <button
                          type="button"
                          disabled={safeScroll <= 0}
                          onClick={() => setDetailScrollLine(Math.max(0, safeScroll - 3))}
                          className="flex h-7 w-7 items-center justify-center rounded border border-[#206984]/70 bg-black/60 text-[#d6e4ec] hover:border-[#29c7ff] disabled:opacity-40"
                          aria-label="Scroll raw text up"
                        >
                          <ChevronUp className="h-3.5 w-3.5" />
                        </button>
                        <button
                          type="button"
                          disabled={safeScroll >= maxScroll}
                          onClick={() => setDetailScrollLine(Math.min(maxScroll, safeScroll + 3))}
                          className="flex h-7 w-7 items-center justify-center rounded border border-[#206984]/70 bg-black/60 text-[#d6e4ec] hover:border-[#29c7ff] disabled:opacity-40"
                          aria-label="Scroll raw text down"
                        >
                          <ChevronDown className="h-3.5 w-3.5" />
                        </button>
                      </div>
                    </div>

                    {!acars.preferences.show_raw_text ? (
                      <div className="mt-3 rounded border border-[#206984]/40 bg-black/70 p-4 font-mono text-xs text-[#9c9e9c]">
                        RAW TEXT HIDDEN (SETUP &gt; RAW TEXT IN DETAIL)
                      </div>
                    ) : (
                      <pre className="mt-2.5 min-h-[140px] overflow-x-auto rounded border border-[#206984]/40 bg-black p-3 font-mono text-xs leading-relaxed text-[#e6eef3]">
                        {shownLines.join('\n')}
                      </pre>
                    )}
                    {acars.preferences.show_raw_text && wrapped.length > visibleRows && (
                      <p className="mt-1 text-right font-mono text-[11px] text-[#9c9e9c]">
                        LINES {safeScroll + 1}–{Math.min(wrapped.length, safeScroll + visibleRows)} OF{' '}
                        {wrapped.length}
                      </p>
                    )}
                  </div>
                );
              })()}

              {/* Bottom-Right Card: APPLICATION INTERPRETATION */}
              <div className="flex-1 rounded border border-[#206984]/70 bg-[#080e14] p-3">
                <div className="flex items-center justify-between border-b border-[#206984]/50 pb-1.5">
                  <h2 className="font-mono text-xs font-bold tracking-wider text-[#29c7ff]">
                    APPLICATION INTERPRETATION
                  </h2>
                  <span
                    className={`font-mono text-[11px] font-semibold ${
                      detailRecord.interpretation.decoded
                        ? 'text-[#6bff42]'
                        : detailRecord.interpretation.recognised
                          ? 'text-[#ffa400]'
                          : 'text-[#9c9e9c]'
                    }`}
                  >
                    {detailRecord.interpretation.decoded
                      ? 'DECODED'
                      : detailRecord.interpretation.recognised
                        ? 'LABEL ONLY'
                        : 'UNDECODED'}
                  </span>
                </div>

                <div className="mt-2.5 space-y-2">
                  <div
                    className={`font-mono text-sm font-bold ${
                      detailRecord.interpretation.decoded
                        ? 'text-[#6bff42]'
                        : detailRecord.interpretation.recognised
                          ? 'text-[#ffa400]'
                          : 'text-[#9c9e9c]'
                    }`}
                  >
                    {detailRecord.interpretation.headline}
                  </div>
                  <div className="space-y-1 font-mono text-xs text-[#d6e4ec]">
                    {detailRecord.interpretation.lines.map((line, i) => (
                      <p key={i} className="leading-relaxed">
                        {line}
                      </p>
                    ))}
                  </div>
                  <p className="border-t border-[#206984]/30 pt-2 font-mono text-[11px] text-[#9c9e9c]">
                    Note: Position text (when present in a message) is displayed verbatim only — OrcSDR does not plot
                    ACARS text onto a map or infer ADS-B correlation.
                  </p>
                </div>
              </div>
            </div>
          </div>
        </section>
      ) : null}

      {/* ==================================================================== */}
      {/* TAB 1: LIVE (acars_dashboard.cpp:393-487)                            */}
      {/* ==================================================================== */}
      {!detailRecord && activeTab === 'live' && (
        <section aria-label="ACARS live feed" className="grid grid-cols-1 gap-2.5 lg:grid-cols-12">
          {/* Left 8 columns (~66%, mirrors 800/1280px Tab5 split) */}
          <div className="space-y-2 lg:col-span-8">
            {/* Compact Filter / Burst Bar */}
            <div className="flex flex-wrap items-center gap-2 rounded border border-[#206984]/60 bg-[#080e14] px-2.5 py-2">
              <div className="relative min-w-[180px] flex-1">
                <Search className="pointer-events-none absolute left-2.5 top-1/2 h-3.5 w-3.5 -translate-y-1/2 text-[#9c9e9c]" />
                <input
                  type="text"
                  value={liveSearch}
                  onChange={(e) => {
                    setLiveSearch(e.target.value);
                    setLiveOffset(0);
                  }}
                  placeholder="Filter tail, flight, label, or text..."
                  aria-label="Filter live ACARS messages"
                  className="w-full rounded border border-[#206984]/60 bg-black py-1.5 pl-8 pr-7 font-mono text-xs text-white placeholder-[#6b7b84] focus:border-[#29c7ff] focus:outline-none"
                />
                {liveSearch && (
                  <button
                    type="button"
                    onClick={() => setLiveSearch('')}
                    aria-label="Clear live filter"
                    className="absolute right-2 top-1/2 -translate-y-1/2 text-[#9c9e9c] hover:text-white"
                  >
                    <X className="h-3.5 w-3.5" />
                  </button>
                )}
              </div>

              <button
                type="button"
                disabled={!isSimulated}
                onClick={() => void onPreviewAcarsAction('toggle_filter')}
                className={`min-h-[34px] rounded border px-2.5 font-mono text-[11px] font-bold transition-colors disabled:cursor-not-allowed disabled:opacity-40 ${
                  acars.preferences.filter === 'repaired_only'
                    ? 'border-[#ffa400] bg-[#ffa400]/15 text-[#ffa400]'
                    : 'border-[#206984]/60 bg-black/60 text-[#d6e4ec] hover:border-[#29c7ff]'
                }`}
              >
                {acars.preferences.filter === 'repaired_only' ? 'REPAIRED ONLY' : 'ALL VERIFIED'}
              </button>

              {isSimulated && acars.demo_mode && (
                <button
                  type="button"
                  disabled={
                    acars.receiver_state === 'disconnected' || acars.receiver_state === 'paused'
                  }
                  onClick={() => void onPreviewAcarsAction('inject_demo_burst')}
                  className="flex min-h-[34px] items-center gap-1.5 rounded border border-[#ffa400]/70 bg-[#ffa400]/10 px-2.5 font-mono text-[11px] font-bold text-[#ffa400] hover:bg-[#ffa400]/20 disabled:cursor-not-allowed disabled:opacity-40"
                >
                  <Sparkles className="h-3.5 w-3.5" />
                  SIMULATE BURST
                </button>
              )}
            </div>

            {/* Live Message Table */}
            <div className="overflow-hidden rounded border border-[#206984]/70 bg-[#080e14]">
              <div className="overflow-x-auto">
                <table className="w-full min-w-[640px] border-collapse font-mono text-xs">
                  <thead>
                    <tr className="border-b border-[#206984]/60 bg-[#04090e] text-left text-[11px] tracking-wider text-[#9c9e9c]">
                      <th className="px-2.5 py-2">TIME</th>
                      <th className="px-2 py-2">TAIL</th>
                      <th className="px-2 py-2">FLIGHT</th>
                      <th className="px-2 py-2">LBL</th>
                      <th className="px-2 py-2">MHz</th>
                      <th className="px-2 py-2">TEXT</th>
                      <th className="px-2.5 py-2 text-right">INTEGRITY</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-[#206984]/25">
                    {liveSlice.length === 0 ? (
                      <tr>
                        <td colSpan={7} className="px-4 py-10 text-center text-xs text-[#9c9e9c]">
                          {!isSimulated
                            ? 'NO RECEIVER FEED — Real firmware does not expose an ACARS HTTP stream yet.'
                            : acars.messages.length === 0
                              ? acars.receiver_state === 'disconnected'
                                ? 'RECEIVER FEED NOT CONNECTED — No messages held.'
                                : 'NO DECODED MESSAGES YET — Listening on requested channel.'
                              : 'NO MESSAGES MATCH THE CURRENT FILTER.'}
                        </td>
                      </tr>
                    ) : (
                      liveSlice.map((msg) => {
                        const repaired = msg.corrections > 0;
                        const highlight = repaired && acars.preferences.highlight_corrected;
                        const displayText = msg.interpretation.summary
                          ? msg.interpretation.summary
                          : msg.has_text
                            ? msg.preview
                            : '(no text)';
                        const textTone = msg.interpretation.summary
                          ? 'text-[#29c7ff]'
                          : msg.has_text
                            ? 'text-[#e6eef3]'
                            : 'text-[#6b7b84] italic';

                        return (
                          <tr
                            key={msg.sequence}
                            onClick={() => openDetail(msg)}
                            className={`cursor-pointer transition-colors hover:bg-[#0c2030] ${
                              highlight ? 'bg-[#ffa400]/[0.06]' : ''
                            }`}
                          >
                            <td
                              className={`whitespace-nowrap px-2.5 py-2 tabular-nums text-[#9c9e9c] ${
                                highlight ? 'border-l-2 border-l-[#ffa400]' : ''
                              }`}
                            >
                              {fmtAcarsTime(msg.received_utc, msg.received_ms, false)}
                            </td>
                            <td className="whitespace-nowrap px-2 py-2 font-bold text-white">
                              {msg.tail || <span className="font-normal text-[#6b7b84]">--</span>}
                            </td>
                            <td className="whitespace-nowrap px-2 py-2 text-[#d6e4ec]">
                              {msg.flight || <span className="text-[#6b7b84]">--</span>}
                            </td>
                            <td className="whitespace-nowrap px-2 py-2 font-bold text-[#29c7ff]">
                              {msg.label}
                            </td>
                            <td className="whitespace-nowrap px-2 py-2 tabular-nums text-[#9c9e9c]">
                              {fmtMhz(msg.frequency_hz)}
                            </td>
                            <td className={`max-w-[260px] truncate px-2 py-2 ${textTone}`}>
                              {displayText}
                            </td>
                            <td className="whitespace-nowrap px-2.5 py-2 text-right font-bold">
                              {repaired ? (
                                <span className="text-[#ffa400]">FIX {msg.corrections}</span>
                              ) : (
                                <span className="text-[#6bff42]">CRC OK</span>
                              )}
                            </td>
                          </tr>
                        );
                      })
                    )}
                  </tbody>
                </table>
              </div>
            </div>
          </div>

          {/* Right Rail 4 columns (~34%, mirrors 424/1280px Tab5 split) */}
          <div className="space-y-2.5 lg:col-span-4">
            {/* STATUS Card */}
            <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3">
              <h2 className="border-b border-[#206984]/50 pb-1.5 font-mono text-xs font-bold tracking-wider text-[#29c7ff]">
                STATUS
              </h2>
              <dl className="mt-2 space-y-1.5 font-mono text-xs">
                <div className="flex items-center justify-between gap-2">
                  <dt className="text-[#9c9e9c]">RECEIVER</dt>
                  <dd className="text-right font-semibold text-white">
                    {isSimulated ? acars.receiver_state.toUpperCase() : 'NO HTTP FEED'}
                  </dd>
                </div>
                <div className="flex items-center justify-between gap-2">
                  <dt className="text-[#9c9e9c]">FREQUENCY (REQ)</dt>
                  <dd className="font-bold tabular-nums text-[#29c7ff]">
                    {fmtMhz(acars.requested_hz)} MHz
                  </dd>
                </div>
                <div className="flex items-center justify-between gap-2">
                  <dt className="text-[#9c9e9c]">RECENT HELD</dt>
                  <dd className="tabular-nums text-white">
                    {acars.messages.length} / {acars.history_capacity}
                  </dd>
                </div>
                <div className="flex items-center justify-between gap-2">
                  <dt className="text-[#9c9e9c]">CRC VERIFIED</dt>
                  <dd className="font-bold tabular-nums text-[#6bff42]">{acars.stats.crc_ok}</dd>
                </div>
                <div className="flex items-center justify-between gap-2">
                  <dt className="text-[#9c9e9c]">VERIFIED REPAIRS</dt>
                  <dd className="font-bold tabular-nums text-[#ffa400]">{acars.stats.corrected}</dd>
                </div>
                {acars.evictions > 0 && (
                  <div className="flex items-center justify-between gap-2">
                    <dt className="text-[#9c9e9c]">RING EVICTED</dt>
                    <dd className="tabular-nums text-[#9c9e9c]">{acars.evictions}</dd>
                  </div>
                )}
              </dl>
            </div>

            {/* MESSAGES Navigation Card (steps by 6 per acars_dashboard.cpp) */}
            <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3">
              <div className="flex items-center justify-between border-b border-[#206984]/50 pb-1.5 font-mono text-xs">
                <h2 className="font-bold tracking-wider text-[#29c7ff]">MESSAGES</h2>
                <span className="tabular-nums text-[#d6e4ec]">
                  {liveFiltered.length === 0
                    ? '0 of 0'
                    : `${liveOffset + 1}-${Math.min(liveFiltered.length, liveOffset + ACARS_LIVE_ROWS_PER_PAGE)} of ${liveFiltered.length}`}
                </span>
              </div>
              {acars.preferences.filter === 'repaired_only' && (
                <p className="mt-1.5 font-mono text-[11px] text-[#ffa400]">
                  FILTER: REPAIRED ONLY
                </p>
              )}
              <div className="mt-2.5 grid grid-cols-2 gap-2">
                <button
                  type="button"
                  disabled={liveOffset <= 0}
                  onClick={() => setLiveOffset(Math.max(0, liveOffset - 6))}
                  className="min-h-[42px] rounded border border-[#206984]/70 bg-black/70 font-mono text-xs font-bold text-[#d6e4ec] hover:border-[#29c7ff] hover:text-white disabled:cursor-not-allowed disabled:opacity-35"
                >
                  NEWER
                </button>
                <button
                  type="button"
                  disabled={liveOffset + ACARS_LIVE_ROWS_PER_PAGE >= liveFiltered.length}
                  onClick={() =>
                    setLiveOffset(
                      Math.min(
                        Math.max(0, liveFiltered.length - ACARS_LIVE_ROWS_PER_PAGE),
                        liveOffset + 6,
                      ),
                    )
                  }
                  className="min-h-[42px] rounded border border-[#206984]/70 bg-black/70 font-mono text-xs font-bold text-[#d6e4ec] hover:border-[#29c7ff] hover:text-white disabled:cursor-not-allowed disabled:opacity-35"
                >
                  OLDER
                </button>
              </div>
              <p className="mt-2 font-mono text-[11px] text-[#9c9e9c]">
                Tap any message row to open full parsed fields, raw text, and ARINC 620 interpretation.
              </p>
            </div>

            {/* Native Notice Card (DEMO DATA / LISTENING / NO RECEIVER FEED) */}
            <div
              className={`rounded border p-3 font-mono text-xs ${
                demoBadgeActive
                  ? 'border-[#ffa400]/70 bg-[#ffa400]/10 text-[#ffe0a6]'
                  : acars.receiver_state === 'running'
                    ? 'border-[#6bff42]/60 bg-[#6bff42]/10 text-[#d8ffd0]'
                    : 'border-[#ffa400]/60 bg-[#ffa400]/10 text-[#ffe0a6]'
              }`}
            >
              <div className="font-bold tracking-wider">
                {demoBadgeActive
                  ? 'DEMO DATA'
                  : acars.receiver_state === 'running'
                    ? 'LISTENING'
                    : 'NO RECEIVER FEED'}
              </div>
              <p className="mt-1 leading-relaxed text-[11px] opacity-90">
                {demoBadgeActive
                  ? 'Synthetic ACARS blocks generated for UI review. Not live RF reception. Switch scenarios or turn Demo Mode OFF in SETUP.'
                  : acars.receiver_state === 'running'
                    ? 'Receiving verified blocks on the single tuned channel.'
                    : 'No live ACARS decoder stream is connected to this web session. No aircraft or messages are invented.'}
              </p>
            </div>
          </div>
        </section>
      )}

      {/* ==================================================================== */}
      {/* TAB 2: AIRCRAFT (acars_dashboard.cpp:593-672)                        */}
      {/* ==================================================================== */}
      {!detailRecord && activeTab === 'aircraft' && (
        <section aria-label="ACARS aircraft index" className="grid grid-cols-1 gap-2.5 lg:grid-cols-12">
          {/* Left 7 columns: Bounded 16-aircraft LRU table */}
          <div className="space-y-2 lg:col-span-7">
            <div className="flex flex-wrap items-center justify-between gap-2 rounded border border-[#206984]/60 bg-[#080e14] px-3 py-2 font-mono text-xs">
              <div className="flex items-center gap-2">
                <span className="font-bold text-[#29c7ff]">
                  {acars.aircraft.length} / {acars.aircraft_capacity} AIRCRAFT
                </span>
                <span className="text-[11px] text-[#9c9e9c]">(BOUNDED LRU TABLE)</span>
              </div>
              <div className="flex items-center gap-1.5">
                <button
                  type="button"
                  disabled={!isSimulated}
                  onClick={() => void onPreviewAcarsAction('toggle_aircraft_sort')}
                  className="min-h-[34px] rounded border border-[#206984]/70 bg-black/70 px-2.5 text-[11px] font-bold text-[#29c7ff] hover:border-[#29c7ff] disabled:opacity-40"
                >
                  SORT: {acars.preferences.aircraft_sort === 'recent' ? 'RECENT' : 'MOST MSGS'}
                </button>
                <button
                  type="button"
                  disabled={aircraftOffset <= 0}
                  onClick={() => setAircraftOffset(Math.max(0, aircraftOffset - 4))}
                  className="flex h-[34px] w-[34px] items-center justify-center rounded border border-[#206984]/70 bg-black/70 text-[#d6e4ec] hover:border-[#29c7ff] disabled:opacity-35"
                  aria-label="Aircraft list up"
                >
                  <ChevronUp className="h-4 w-4" />
                </button>
                <button
                  type="button"
                  disabled={aircraftOffset + ACARS_AIRCRAFT_ROWS_PER_PAGE >= acars.aircraft.length}
                  onClick={() =>
                    setAircraftOffset(
                      Math.min(
                        Math.max(0, acars.aircraft.length - ACARS_AIRCRAFT_ROWS_PER_PAGE),
                        aircraftOffset + 4,
                      ),
                    )
                  }
                  className="flex h-[34px] w-[34px] items-center justify-center rounded border border-[#206984]/70 bg-black/70 text-[#d6e4ec] hover:border-[#29c7ff] disabled:opacity-35"
                  aria-label="Aircraft list down"
                >
                  <ChevronDown className="h-4 w-4" />
                </button>
              </div>
            </div>

            <div className="overflow-hidden rounded border border-[#206984]/70 bg-[#080e14]">
              <div className="overflow-x-auto">
                <table className="w-full min-w-[500px] border-collapse font-mono text-xs">
                  <thead>
                    <tr className="border-b border-[#206984]/60 bg-[#04090e] text-left text-[11px] tracking-wider text-[#9c9e9c]">
                      <th className="px-2.5 py-2">TAIL</th>
                      <th className="px-2 py-2">FLIGHT</th>
                      <th className="px-2 py-2 text-right">MSGS</th>
                      <th className="px-2 py-2">LAST</th>
                      <th className="px-2 py-2">SEEN</th>
                      <th className="px-2.5 py-2 text-right">REPAIRED</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-[#206984]/25">
                    {aircraftSlice.length === 0 ? (
                      <tr>
                        <td colSpan={6} className="px-4 py-10 text-center text-[#9c9e9c]">
                          NO AIRCRAFT SEEN YET.
                        </td>
                      </tr>
                    ) : (
                      aircraftSlice.map((ac) => {
                        const selected = activeAircraft?.tail === ac.tail;
                        return (
                          <tr
                            key={ac.tail}
                            onClick={() => setSelectedTail(ac.tail)}
                            className={`cursor-pointer transition-colors ${
                              selected
                                ? 'bg-[#0a2334] text-white'
                                : 'hover:bg-[#0c2030]'
                            }`}
                          >
                            <td className="px-2.5 py-2.5 font-bold text-white">{ac.tail}</td>
                            <td className="px-2 py-2.5 text-[#29c7ff]">
                              {ac.last_flight || <span className="text-[#6b7b84]">--</span>}
                            </td>
                            <td className="px-2 py-2.5 text-right font-bold tabular-nums text-[#6bff42]">
                              {ac.message_count}
                            </td>
                            <td className="px-2 py-2.5 text-[#d6e4ec]">{ac.last_label}</td>
                            <td className="px-2 py-2.5 tabular-nums text-[#9c9e9c]">
                              {fmtAcarsTime(ac.last_seen_utc, ac.last_seen_ms, false)}
                            </td>
                            <td className="px-2.5 py-2.5 text-right tabular-nums">
                              {ac.corrected_count > 0 ? (
                                <span className="font-bold text-[#ffa400]">{ac.corrected_count}</span>
                              ) : (
                                <span className="text-[#6b7b84]">0</span>
                              )}
                            </td>
                          </tr>
                        );
                      })
                    )}
                  </tbody>
                </table>
              </div>
            </div>
          </div>

          {/* Right 5 columns: RECENT: <TAIL> + explicit NO POSITION CORRELATION notice */}
          <div className="flex flex-col gap-2.5 lg:col-span-5">
            <div className="flex-1 rounded border border-[#206984]/70 bg-[#080e14] p-3">
              <div className="flex items-center justify-between border-b border-[#206984]/50 pb-1.5 font-mono text-xs">
                <h2 className="font-bold tracking-wider text-[#29c7ff]">
                  RECENT: {activeAircraft ? activeAircraft.tail : '--'}
                </h2>
                {activeAircraft?.last_flight && (
                  <span className="text-[#d6e4ec]">
                    {activeAircraft.last_flight}
                    {airlineName(activeAircraft.last_flight)
                      ? ` · ${airlineName(activeAircraft.last_flight)}`
                      : ''}
                  </span>
                )}
              </div>

              {!activeAircraft ? (
                <p className="mt-4 font-mono text-xs text-[#9c9e9c]">
                  Select an aircraft to inspect up to 6 recent held messages.
                </p>
              ) : (
                <div className="mt-2.5 space-y-1.5">
                  {activeAircraft.recent_sequences.map((seq) => {
                    const msg = messagesBySeq.get(seq);
                    if (!msg) {
                      return (
                        <div
                          key={seq}
                          className="rounded border border-[#206984]/30 bg-black/50 px-2.5 py-2 font-mono text-[11px] text-[#6b7b84]"
                        >
                          SEQ #{seq} — Evicted from 48-message ring
                        </div>
                      );
                    }
                    return (
                      <button
                        key={seq}
                        type="button"
                        onClick={() => openDetail(msg)}
                        className="w-full rounded border border-[#206984]/50 bg-black/70 px-2.5 py-2 text-left font-mono text-xs transition-colors hover:border-[#29c7ff] hover:bg-[#0c2030]"
                      >
                        <div className="flex items-center justify-between gap-2 text-[11px]">
                          <span className="tabular-nums text-[#9c9e9c]">
                            {fmtAcarsTime(msg.received_utc, msg.received_ms, false)} · {fmtMhz(msg.frequency_hz)} MHz
                          </span>
                          <span className="font-bold text-[#29c7ff]">{msg.label}</span>
                        </div>
                        <div className="mt-1 truncate text-[#e6eef3]">
                          {msg.interpretation.summary || msg.preview || '(no text)'}
                        </div>
                      </button>
                    );
                  })}
                </div>
              )}
            </div>

            {/* Explicit native notice (acars_dashboard.cpp:670) */}
            <div className="rounded border border-[#206984]/60 bg-[#04090e] p-3 font-mono text-xs">
              <div className="font-bold text-[#9c9e9c]">
                POSITION / ALTITUDE / ADS-B CORRELATION: NOT AVAILABLE
              </div>
              <p className="mt-1 text-[11px] leading-relaxed text-[#7c8e98]">
                ACARS messages are displayed strictly as received datalink blocks. Aircraft positions are never inferred
                or mapped from free-text payloads.
              </p>
            </div>
          </div>
        </section>
      )}

      {/* ==================================================================== */}
      {/* TAB 3: CHANNELS (acars_dashboard.cpp:675-733)                        */}
      {/* ==================================================================== */}
      {!detailRecord && activeTab === 'channels' && (
        <section aria-label="ACARS channels" className="grid grid-cols-1 gap-2.5 lg:grid-cols-12">
          {/* Left 7 columns: Region selector, presets, custom 25 kHz entry */}
          <div className="space-y-2.5 lg:col-span-7">
            {/* Region Switcher */}
            <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#206984]/50 pb-2">
                <h2 className="font-mono text-xs font-bold tracking-wider text-[#29c7ff]">
                  REGIONAL CHANNEL PRESETS
                </h2>
                <div className="flex flex-wrap gap-1.5">
                  {ACARS_REGIONS.map((reg) => {
                    const active = acars.region === reg.id;
                    return (
                      <button
                        key={reg.id}
                        type="button"
                        disabled={!isSimulated}
                        onClick={() => void onPreviewAcarsAction('set_region', reg.id)}
                        className={`min-h-[34px] rounded border px-2.5 font-mono text-[11px] font-bold transition-colors disabled:opacity-40 ${
                          active
                            ? 'border-[#29c7ff] bg-[#0a2334] text-[#29c7ff]'
                            : 'border-[#206984]/60 bg-black/60 text-[#9c9e9c] hover:text-white'
                        }`}
                      >
                        {reg.name}
                      </button>
                    );
                  })}
                </div>
              </div>

              <div className="mt-2.5 grid grid-cols-1 gap-2 sm:grid-cols-2">
                {currentRegion.presets.map((preset, idx) => {
                  const selected =
                    !acars.custom_frequency_active && acars.requested_hz === preset.frequency_hz;
                  const count = acars.channel_counts[String(preset.frequency_hz)] ?? 0;
                  return (
                    <button
                      key={`${preset.region}-${preset.frequency_hz}`}
                      type="button"
                      disabled={!isSimulated}
                      onClick={() => void onPreviewAcarsAction('set_preset', idx)}
                      className={`flex min-h-[60px] flex-col justify-between rounded border px-3 py-2 text-left font-mono transition-colors disabled:cursor-not-allowed disabled:opacity-50 ${
                        selected
                          ? 'border-[#29c7ff] bg-[#0a2334]'
                          : 'border-[#206984]/50 bg-black/70 hover:border-[#29c7ff]/70'
                      }`}
                    >
                      <div className="flex items-center justify-between gap-2">
                        <span className="text-sm font-bold tabular-nums text-white">
                          {fmtMhz(preset.frequency_hz)} MHz
                        </span>
                        <span
                          className={`rounded border px-1.5 py-0.5 text-[10px] font-bold ${
                            preset.vdl2
                              ? 'border-[#6bff42]/60 bg-[#6bff42]/10 text-[#6bff42]'
                              : 'border-[#206984]/70 bg-[#080e14] text-[#29c7ff]'
                          }`}
                        >
                          {preset.label}
                        </span>
                      </div>
                      <div className="mt-1 flex items-center justify-between gap-2 text-[11px] text-[#9c9e9c]">
                        <span className="truncate">{preset.source}</span>
                        <span className="shrink-0 tabular-nums text-[#d6e4ec]">{count} msgs</span>
                      </div>
                    </button>
                  );
                })}
              </div>
            </div>

            {/* Custom VHF Airband Frequency (118-137 MHz, 25 kHz grid) */}
            <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#206984]/50 pb-1.5 font-mono text-xs">
                <h2 className="font-bold tracking-wider text-[#29c7ff]">
                  CUSTOM FREQUENCY (118.000–137.000 MHz, 25 kHz STEP)
                </h2>
                <span className="text-[11px] text-[#9c9e9c]">
                  {acars.custom_frequency_active
                    ? `${fmtMhz(acars.custom_frequency_hz)} MHz CUSTOM`
                    : '(PRESET)'}
                </span>
              </div>

              <form onSubmit={handleApplyCustomFreq} className="mt-2.5 flex flex-wrap items-center gap-2">
                <input
                  type="text"
                  inputMode="decimal"
                  disabled={!isSimulated}
                  value={customMhzInput}
                  onChange={(e) => setCustomMhzInput(e.target.value)}
                  aria-label="Custom frequency in MHz"
                  className="w-32 rounded border border-[#206984]/70 bg-black px-2.5 py-2 font-mono text-xs font-bold tabular-nums text-white focus:border-[#29c7ff] focus:outline-none disabled:opacity-40"
                />
                <button
                  type="submit"
                  disabled={!isSimulated}
                  className="min-h-[38px] rounded border border-[#29c7ff]/70 bg-[#0a2334] px-3 font-mono text-xs font-bold text-[#29c7ff] hover:bg-[#12364d] disabled:opacity-40"
                >
                  CUSTOM
                </button>
                <button
                  type="button"
                  disabled={!isSimulated}
                  onClick={() => void onPreviewAcarsAction('step_custom_frequency', -1)}
                  className="min-h-[38px] rounded border border-[#206984]/70 bg-black/70 px-3 font-mono text-xs font-bold text-[#d6e4ec] hover:border-[#29c7ff] disabled:opacity-40"
                >
                  - 25k
                </button>
                <button
                  type="button"
                  disabled={!isSimulated}
                  onClick={() => void onPreviewAcarsAction('step_custom_frequency', 1)}
                  className="min-h-[38px] rounded border border-[#206984]/70 bg-black/70 px-3 font-mono text-xs font-bold text-[#d6e4ec] hover:border-[#29c7ff] disabled:opacity-40"
                >
                  + 25k
                </button>
                <button
                  type="button"
                  disabled={!isSimulated || !acars.custom_frequency_active}
                  onClick={() => void onPreviewAcarsAction('clear_custom_frequency')}
                  className="min-h-[38px] rounded border border-[#206984]/70 bg-black/70 px-3 font-mono text-xs font-bold text-[#9c9e9c] hover:border-[#ffa400] hover:text-[#ffa400] disabled:opacity-35"
                >
                  CLEAR
                </button>
              </form>
              {customFreqError && (
                <p className="mt-1.5 font-mono text-[11px] text-[#ff3b3b]">{customFreqError}</p>
              )}
            </div>
          </div>

          {/* Right 5 columns: REQUESTED CHANNEL + SINGLE-CHANNEL DECODER */}
          <div className="space-y-2.5 lg:col-span-5">
            <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3">
              <h2 className="border-b border-[#206984]/50 pb-1.5 font-mono text-xs font-bold tracking-wider text-[#29c7ff]">
                REQUESTED CHANNEL
              </h2>
              <div className="mt-3 font-mono text-3xl font-bold tabular-nums tracking-tight text-white">
                {fmtMhz(acars.requested_hz)} <span className="text-base text-[#29c7ff]">MHz</span>
              </div>
              <dl className="mt-3 space-y-1.5 border-t border-[#206984]/35 pt-2.5 font-mono text-xs">
                <div className="flex justify-between gap-2">
                  <dt className="text-[#9c9e9c]">TUNE STATUS</dt>
                  <dd className="text-right font-semibold text-[#6bff42]">{tuneStateText}</dd>
                </div>
                <div className="flex justify-between gap-2">
                  <dt className="text-[#9c9e9c]">DEMODULATOR</dt>
                  <dd className="text-right text-[#d6e4ec]">
                    {isVdl2Channel(acars.requested_hz)
                      ? 'VDL2 8DPSK / AVLC (ACARS)'
                      : 'VHF ACARS 2400 bps AM/MSK'}
                  </dd>
                </div>
                <div className="flex justify-between gap-2">
                  <dt className="text-[#9c9e9c]">CARRIER / ACTIVITY</dt>
                  <dd className="text-right text-[#9c9e9c]">NOT MEASURED</dd>
                </div>
                <div className="flex justify-between gap-2">
                  <dt className="text-[#9c9e9c]">RECEIVER SESSION</dt>
                  <dd className="text-right text-[#d6e4ec]">
                    {acars.demo_mode ? 'DEMO (SYNTHETIC)' : 'NO LIVE RUNTIME'}
                  </dd>
                </div>
              </dl>
            </div>

            <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3 font-mono text-xs">
              <h2 className="border-b border-[#206984]/50 pb-1.5 font-bold tracking-wider text-[#29c7ff]">
                SINGLE-CHANNEL DECODER & PROTOCOL SCOPE
              </h2>
              <ul className="mt-2.5 space-y-1.5 text-[11px] leading-relaxed text-[#c3d3dc]">
                <li>
                  <span className="font-bold text-white">Multi-channel reception:</span> NOT AVAILABLE
                  (single-channel tuner at 240 kS/s analog ACARS or VDL2 sub-band).
                </li>
                <li>
                  <span className="font-bold text-white">Regional frequencies:</span> 131.550 MHz is the North
                  America & Asia-Pacific primary (not universal; Europe primary is 131.725 MHz SITA).
                </li>
                <li>
                  <span className="font-bold text-white">VDL Mode 2 (136.725–136.975 MHz):</span> Native{' '}
                  <span className="text-[#29c7ff]">acars_receiver.cpp</span> extracts ACARS payloads from verified
                  AVLC frames; non-ACARS ATN, CPDLC, and ADS-C data frames are kept only as raw hex under label{' '}
                  <span className="text-[#29c7ff]">AV</span> and are NOT decoded.
                </li>
                <li>
                  <span className="font-bold text-white">HFDL:</span> NOT SUPPORTED.
                </li>
              </ul>
            </div>
          </div>
        </section>
      )}

      {/* ==================================================================== */}
      {/* TAB 4: ACTIVITY (acars_dashboard.cpp:745-796)                        */}
      {/* ==================================================================== */}
      {!detailRecord && activeTab === 'activity' && (
        <section aria-label="ACARS decoder activity" className="space-y-2.5">
          {/* 8 Metric Tiles (4x2 grid mirroring acars_dashboard_layout.hpp) */}
          <div className="grid grid-cols-2 gap-2 sm:grid-cols-4">
            {[
              { label: 'SYNC CANDIDATES', value: acars.stats.sync_candidates.toLocaleString('en-US'), cls: 'text-white' },
              { label: 'CRC VERIFIED', value: acars.stats.crc_ok.toLocaleString('en-US'), cls: 'text-[#6bff42]' },
              { label: 'REPAIRED', value: acars.stats.corrected.toLocaleString('en-US'), cls: 'text-[#ffa400]' },
              { label: 'CRC REJECTED', value: acars.stats.crc_rejected.toLocaleString('en-US'), cls: 'text-[#d6e4ec]' },
              { label: 'FRAMING REJECTED', value: acars.stats.framing_rejected.toLocaleString('en-US'), cls: 'text-[#d6e4ec]' },
              {
                label: 'BUFFER OVERFLOWS',
                value: acars.stats.overflows.toLocaleString('en-US'),
                cls: acars.stats.overflows > 0 ? 'text-[#ff3b3b]' : 'text-[#9c9e9c]',
              },
              { label: 'BITS DEMODULATED', value: acars.stats.bits.toLocaleString('en-US'), cls: 'text-[#29c7ff]' },
              {
                label: 'UI QUEUE DROPS',
                value: acars.stats.queue_drops.toLocaleString('en-US'),
                cls: acars.stats.queue_drops > 0 ? 'text-[#ff3b3b]' : 'text-[#9c9e9c]',
              },
            ].map((tile) => (
              <div
                key={tile.label}
                className="rounded border border-[#206984]/70 bg-[#080e14] px-3 py-2.5 font-mono"
              >
                <div className="text-[10px] tracking-wider text-[#9c9e9c]">{tile.label}</div>
                <div className={`mt-1.5 text-xl font-bold tabular-nums ${tile.cls}`}>{tile.value}</div>
              </div>
            ))}
          </div>

          {/* Bottom Split: DECODE SUMMARY + SIGNAL DIAGNOSTICS */}
          <div className="grid grid-cols-1 gap-2.5 lg:grid-cols-2">
            <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3">
              <h2 className="border-b border-[#206984]/50 pb-1.5 font-mono text-xs font-bold tracking-wider text-[#29c7ff]">
                DECODE SUMMARY
              </h2>
              <dl className="mt-2.5 space-y-2 font-mono text-xs">
                <div className="flex justify-between gap-2">
                  <dt className="text-[#9c9e9c]">VERIFIED PER SYNC CANDIDATE</dt>
                  <dd className="font-bold tabular-nums text-white">{verifiedPerSyncPct}</dd>
                </div>
                <div className="flex justify-between gap-2">
                  <dt className="text-[#9c9e9c]">REPAIRED SHARE OF VERIFIED</dt>
                  <dd className="font-bold tabular-nums text-[#ffa400]">{repairedSharePct}</dd>
                </div>
                <div className="flex justify-between gap-2">
                  <dt className="text-[#9c9e9c]">MESSAGES HELD</dt>
                  <dd className="tabular-nums text-white">
                    {acars.messages.length} / {acars.history_capacity} (total {acars.messages_total}, evicted{' '}
                    {acars.evictions})
                  </dd>
                </div>
                <div className="flex justify-between gap-2">
                  <dt className="text-[#9c9e9c]">DECODER REPORT</dt>
                  <dd className="text-[#d6e4ec]">
                    {acars.vdl2_active ? 'VDL2 AVLC + ACARS' : 'VHF ACARS 2400 MSK'}
                  </dd>
                </div>
                <div className="flex justify-between gap-2">
                  <dt className="text-[#9c9e9c]">SOURCE</dt>
                  <dd className={demoBadgeActive ? 'font-bold text-[#ffa400]' : 'text-[#9c9e9c]'}>
                    {demoBadgeActive ? 'DEMO DATA (SYNTHETIC - NOT RF)' : 'NO LIVE RECEIVER FEED'}
                  </dd>
                </div>
              </dl>
            </div>

            {/* Faithful native SIGNAL DIAGNOSTICS: NOT AVAILABLE (acars_dashboard.cpp:791-795) */}
            <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3 font-mono">
              <h2 className="border-b border-[#206984]/50 pb-1.5 text-xs font-bold tracking-wider text-[#29c7ff]">
                SIGNAL DIAGNOSTICS
              </h2>
              <div className="mt-3 text-base font-bold text-[#9c9e9c]">NOT AVAILABLE</div>
              <p className="mt-2 text-xs leading-relaxed text-[#9c9e9c]">
                SNR, RSSI, carrier lock and symbol timing are not measured by the decoder yet, so nothing is estimated
                or drawn here.
              </p>
            </div>
          </div>
        </section>
      )}

      {/* ==================================================================== */}
      {/* TAB 5: ARCHIVE (acars_dashboard.cpp:799-873)                         */}
      {/* ==================================================================== */}
      {!detailRecord && activeTab === 'archive' && (
        <section aria-label="ACARS message archive" className="grid grid-cols-1 gap-2.5 lg:grid-cols-12">
          {/* Left 4 columns: FILTERS panel */}
          <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3 lg:col-span-4">
            <div className="flex items-center justify-between border-b border-[#206984]/50 pb-1.5 font-mono text-xs">
              <h2 className="flex items-center gap-1.5 font-bold tracking-wider text-[#29c7ff]">
                <Filter className="h-3.5 w-3.5" />
                FILTERS
              </h2>
              <button
                type="button"
                onClick={clearArchiveFilters}
                className="text-[11px] text-[#9c9e9c] hover:text-[#ffa400]"
              >
                CLEAR
              </button>
            </div>

            <div className="mt-2.5 space-y-2.5 font-mono text-xs">
              {/* Native Filter 1: TAIL */}
              <div>
                <div className="mb-1 flex items-center justify-between text-[11px] text-[#9c9e9c]">
                  <span>TAIL</span>
                  <button
                    type="button"
                    onClick={cycleArchiveTail}
                    className="text-[#29c7ff] hover:underline"
                  >
                    CYCLE
                  </button>
                </div>
                <select
                  value={archiveTail}
                  onChange={(e) => {
                    setArchiveTail(e.target.value);
                    setArchiveOffset(0);
                  }}
                  aria-label="Filter archive by aircraft tail"
                  className="w-full rounded border border-[#206984]/70 bg-black px-2.5 py-2 text-xs text-white focus:border-[#29c7ff] focus:outline-none"
                >
                  <option value="">ALL TAILS ({acars.available_tails.length})</option>
                  {acars.available_tails.map((t) => (
                    <option key={t} value={t}>
                      {t}
                    </option>
                  ))}
                </select>
              </div>

              {/* Native Filter 2: LABEL */}
              <div>
                <div className="mb-1 flex items-center justify-between text-[11px] text-[#9c9e9c]">
                  <span>LABEL</span>
                  <button
                    type="button"
                    onClick={cycleArchiveLabel}
                    className="text-[#29c7ff] hover:underline"
                  >
                    CYCLE
                  </button>
                </div>
                <select
                  value={archiveLabel}
                  onChange={(e) => {
                    setArchiveLabel(e.target.value);
                    setArchiveOffset(0);
                  }}
                  aria-label="Filter archive by ACARS label"
                  className="w-full rounded border border-[#206984]/70 bg-black px-2.5 py-2 text-xs text-white focus:border-[#29c7ff] focus:outline-none"
                >
                  <option value="">ALL LABELS ({acars.available_labels.length})</option>
                  {acars.available_labels.map((l) => (
                    <option key={l} value={l}>
                      {l}{labelName(l) ? ` — ${labelName(l)}` : ''}
                    </option>
                  ))}
                </select>
              </div>

              {/* Web-side filters (marked PLANNED on Tab5 touchscreen UI) */}
              <div className="border-t border-[#206984]/35 pt-2.5">
                <p className="mb-2 text-[10px] text-[#9c9e9c]">
                  WEB SESSION FILTERS (marked PLANNED on Tab5 screen)
                </p>
                <div className="space-y-2">
                  <div>
                    <label className="mb-1 block text-[11px] text-[#9c9e9c]" htmlFor="acars-arch-flight">
                      FLIGHT
                    </label>
                    <input
                      id="acars-arch-flight"
                      type="text"
                      value={archiveFlight}
                      onChange={(e) => {
                        setArchiveFlight(e.target.value);
                        setArchiveOffset(0);
                      }}
                      placeholder="e.g. AS1204"
                      className="w-full rounded border border-[#206984]/60 bg-black px-2.5 py-1.5 text-xs text-white placeholder-[#5c6d77] focus:border-[#29c7ff] focus:outline-none"
                    />
                  </div>
                  <div>
                    <label className="mb-1 block text-[11px] text-[#9c9e9c]" htmlFor="acars-arch-freq">
                      FREQUENCY (MHz)
                    </label>
                    <input
                      id="acars-arch-freq"
                      type="text"
                      value={archiveFreq}
                      onChange={(e) => {
                        setArchiveFreq(e.target.value);
                        setArchiveOffset(0);
                      }}
                      placeholder="e.g. 131.550"
                      className="w-full rounded border border-[#206984]/60 bg-black px-2.5 py-1.5 text-xs text-white placeholder-[#5c6d77] focus:border-[#29c7ff] focus:outline-none"
                    />
                  </div>
                  <div>
                    <label className="mb-1 block text-[11px] text-[#9c9e9c]" htmlFor="acars-arch-text">
                      TEXT SEARCH
                    </label>
                    <input
                      id="acars-arch-text"
                      type="text"
                      value={archiveSearch}
                      onChange={(e) => {
                        setArchiveSearch(e.target.value);
                        setArchiveOffset(0);
                      }}
                      placeholder="Search text or decoded summary"
                      className="w-full rounded border border-[#206984]/60 bg-black px-2.5 py-1.5 text-xs text-white placeholder-[#5c6d77] focus:border-[#29c7ff] focus:outline-none"
                    />
                  </div>
                </div>
              </div>
            </div>
          </div>

          {/* Right 8 columns: Archive list */}
          <div className="space-y-2 lg:col-span-8">
            <div className="flex flex-wrap items-center justify-between gap-2 rounded border border-[#206984]/70 bg-[#080e14] px-3 py-2 font-mono text-xs">
              <div>
                <span className={demoBadgeActive ? 'font-bold text-[#ffa400]' : 'font-bold text-[#9c9e9c]'}>
                  {demoBadgeActive
                    ? 'SYNTHETIC DEMO ARCHIVE - NOT STORED'
                    : 'ARCHIVE NOT AVAILABLE'}
                </span>
                <span className="ml-2 text-[#9c9e9c]">
                  ({archiveFiltered.length} matching)
                </span>
              </div>
              <div className="flex items-center gap-1.5">
                <button
                  type="button"
                  disabled={archiveOffset <= 0}
                  onClick={() => setArchiveOffset(Math.max(0, archiveOffset - 4))}
                  className="flex h-[34px] w-[34px] items-center justify-center rounded border border-[#206984]/70 bg-black/70 text-[#d6e4ec] hover:border-[#29c7ff] disabled:opacity-35"
                  aria-label="Archive list up"
                >
                  <ChevronUp className="h-4 w-4" />
                </button>
                <button
                  type="button"
                  disabled={archiveOffset + ACARS_ARCHIVE_ROWS_PER_PAGE >= archiveFiltered.length}
                  onClick={() =>
                    setArchiveOffset(
                      Math.min(
                        Math.max(0, archiveFiltered.length - ACARS_ARCHIVE_ROWS_PER_PAGE),
                        archiveOffset + 4,
                      ),
                    )
                  }
                  className="flex h-[34px] w-[34px] items-center justify-center rounded border border-[#206984]/70 bg-black/70 text-[#d6e4ec] hover:border-[#29c7ff] disabled:opacity-35"
                  aria-label="Archive list down"
                >
                  <ChevronDown className="h-4 w-4" />
                </button>
              </div>
            </div>

            <div className="overflow-hidden rounded border border-[#206984]/70 bg-[#080e14]">
              <div className="overflow-x-auto">
                <table className="w-full min-w-[580px] border-collapse font-mono text-xs">
                  <thead>
                    <tr className="border-b border-[#206984]/60 bg-[#04090e] text-left text-[11px] tracking-wider text-[#9c9e9c]">
                      <th className="px-2.5 py-2">TIME</th>
                      <th className="px-2 py-2">TAIL</th>
                      <th className="px-2 py-2">FLIGHT</th>
                      <th className="px-2 py-2">LBL</th>
                      <th className="px-2 py-2">MHz</th>
                      <th className="px-2.5 py-2">SUMMARY / PREVIEW</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-[#206984]/25">
                    {archiveSlice.length === 0 ? (
                      <tr>
                        <td colSpan={6} className="px-4 py-10 text-center text-[#9c9e9c]">
                          {!isSimulated
                            ? 'SD card archive (acars_archive_sd.cpp) is local to Tab5 and not yet exported over HTTP.'
                            : 'NO ARCHIVE BLOCKS MATCH THESE FILTERS.'}
                        </td>
                      </tr>
                    ) : (
                      archiveSlice.map((msg) => (
                        <tr
                          key={msg.sequence}
                          onClick={() => openDetail(msg)}
                          className="cursor-pointer transition-colors hover:bg-[#0c2030]"
                        >
                          <td className="whitespace-nowrap px-2.5 py-2 tabular-nums text-[#9c9e9c]">
                            {fmtAcarsTime(msg.received_utc, msg.received_ms, false)}
                          </td>
                          <td className="whitespace-nowrap px-2 py-2 font-bold text-white">
                            {msg.tail || '--'}
                          </td>
                          <td className="whitespace-nowrap px-2 py-2 text-[#d6e4ec]">
                            {msg.flight || '--'}
                          </td>
                          <td className="whitespace-nowrap px-2 py-2 font-bold text-[#29c7ff]">
                            {msg.label}
                          </td>
                          <td className="whitespace-nowrap px-2 py-2 tabular-nums text-[#9c9e9c]">
                            {fmtMhz(msg.frequency_hz)}
                          </td>
                          <td className="max-w-[260px] truncate px-2.5 py-2 text-[#e6eef3]">
                            {msg.interpretation.summary || msg.preview || '(no text)'}
                          </td>
                        </tr>
                      ))
                    )}
                  </tbody>
                </table>
              </div>
            </div>
          </div>
        </section>
      )}

      {/* ==================================================================== */}
      {/* TAB 6: SETUP (acars_dashboard.cpp:887-900 — exact 2x5 grid)          */}
      {/* ==================================================================== */}
      {!detailRecord && activeTab === 'setup' && (
        <section aria-label="ACARS setup" className="space-y-2.5">
          <div className="grid grid-cols-1 gap-2 sm:grid-cols-2">
            {[
              {
                label: 'PRESET REGION',
                value: currentRegion.name,
                tone: 'text-[#29c7ff]',
                disabled: !isSimulated,
                onClick: () => void onPreviewAcarsAction('cycle_region'),
              },
              {
                label: 'TEXT FORMAT',
                value: acars.preferences.text_format === 'escaped' ? 'ESCAPED (<CR> <LF>)' : 'PLAIN (.)',
                tone: 'text-[#29c7ff]',
                disabled: !isSimulated,
                onClick: () => void onPreviewAcarsAction('toggle_text_format'),
              },
              {
                label: 'RAW TEXT IN DETAIL',
                value: acars.preferences.show_raw_text ? 'SHOWN' : 'HIDDEN',
                tone: acars.preferences.show_raw_text ? 'text-[#6bff42]' : 'text-[#ffa400]',
                disabled: !isSimulated,
                onClick: () => void onPreviewAcarsAction('toggle_show_raw_text'),
              },
              {
                label: 'CORRECTED-FRAME MARKS',
                value: acars.preferences.highlight_corrected ? 'ON' : 'OFF',
                tone: acars.preferences.highlight_corrected ? 'text-[#ffa400]' : 'text-[#9c9e9c]',
                disabled: !isSimulated,
                onClick: () => void onPreviewAcarsAction('toggle_highlight_corrected'),
              },
              {
                label: 'MESSAGE FILTER',
                value: acars.preferences.filter === 'all' ? 'ALL VERIFIED' : 'REPAIRED ONLY',
                tone: acars.preferences.filter === 'repaired_only' ? 'text-[#ffa400]' : 'text-[#6bff42]',
                disabled: !isSimulated,
                onClick: () => void onPreviewAcarsAction('toggle_filter'),
              },
              {
                label: 'AIRCRAFT SORT',
                value: acars.preferences.aircraft_sort === 'recent' ? 'MOST RECENT' : 'MOST MESSAGES',
                tone: 'text-[#29c7ff]',
                disabled: !isSimulated,
                onClick: () => void onPreviewAcarsAction('toggle_aircraft_sort'),
              },
              {
                label: 'DEMO MODE',
                value: acars.demo_mode ? 'ON - SYNTHETIC DATA' : 'OFF',
                tone: acars.demo_mode ? 'text-[#ffa400]' : 'text-[#9c9e9c]',
                disabled: !isSimulated,
                onClick: () => void onPreviewAcarsAction('toggle_demo_mode'),
              },
              {
                label: 'DEMO SCENARIO',
                value: currentScenarioObj.name,
                tone: 'text-[#ffa400]',
                disabled: !isSimulated,
                onClick: () => void onPreviewAcarsAction('cycle_demo_scenario'),
              },
              {
                label: 'ARCHIVE (SD)',
                value: 'PLANNED (NO HTTP API)',
                tone: 'text-[#9c9e9c]',
                disabled: true,
                onClick: () => undefined,
              },
              {
                label: 'MULTI-CHANNEL',
                value: 'PLANNED — single channel today',
                tone: 'text-[#9c9e9c]',
                disabled: true,
                onClick: () => undefined,
              },
            ].map((item) => (
              <button
                key={item.label}
                type="button"
                disabled={item.disabled}
                onClick={item.onClick}
                className={`flex min-h-[60px] items-center justify-between gap-3 rounded border px-3.5 py-2.5 text-left font-mono transition-colors ${
                  item.disabled
                    ? 'cursor-not-allowed border-[#206984]/35 bg-[#060b10] opacity-65'
                    : 'border-[#206984]/70 bg-[#080e14] hover:border-[#29c7ff] hover:bg-[#0a2334]'
                }`}
              >
                <span className="text-xs font-semibold tracking-wider text-[#d6e4ec]">{item.label}</span>
                <span className={`text-right text-xs font-bold ${item.tone}`}>{item.value}</span>
              </button>
            ))}
          </div>

          {/* Quick Scenario Picker (all 6 native acars_demo_data.cpp scenarios) */}
          {isSimulated && (
            <div className="rounded border border-[#206984]/70 bg-[#080e14] p-3 font-mono">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#206984]/50 pb-1.5 text-xs">
                <span className="font-bold tracking-wider text-[#ffa400]">
                  DEMO SCENARIOS (SYNTHETIC PREVIEW)
                </span>
                <span className="text-[11px] text-[#9c9e9c]">{currentScenarioObj.description}</span>
              </div>
              <div className="mt-2.5 grid grid-cols-2 gap-1.5 sm:grid-cols-3 lg:grid-cols-6">
                {ACARS_DEMO_SCENARIOS.map((sc) => {
                  const selected = acars.demo_mode && acars.demo_scenario === sc.id;
                  return (
                    <button
                      key={sc.id}
                      type="button"
                      onClick={() => void onPreviewAcarsAction('set_demo_scenario', sc.id)}
                      className={`min-h-[40px] rounded border px-2 py-1.5 text-xs font-bold transition-colors ${
                        selected
                          ? 'border-[#ffa400] bg-[#ffa400]/15 text-[#ffa400]'
                          : 'border-[#206984]/60 bg-black/70 text-[#d6e4ec] hover:border-[#ffa400]/70'
                      }`}
                    >
                      {sc.name}
                    </button>
                  );
                })}
              </div>
            </div>
          )}
        </section>
      )}
    </div>
  );
};

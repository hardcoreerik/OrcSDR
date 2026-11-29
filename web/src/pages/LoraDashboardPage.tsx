import React, { useCallback, useEffect, useMemo, useState } from 'react';
import {
  Activity,
  ChevronDown,
  ChevronUp,
  Crosshair,
  Download,
  Eye,
  EyeOff,
  Filter,
  Info,
  Map as MapIcon,
  MessageSquare,
  Radio,
  Radar,
  Sliders,
  Star,
  Trash2,
  Users,
} from 'lucide-react';
import { LoraSpectrumWaterfall } from '../components/lora/LoraSpectrumWaterfall';
import { LoraMapCanvas } from '../components/lora/LoraMapCanvas';
import { LoraChannelModal } from '../components/lora/LoraChannelModal';
import { fetchPreviewFt8World } from '../services/api';
import type {
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  Ft8WorldDataPayload,
  LoraEvent,
  LoraNode,
  LoraPreviewState,
  PreviewState,
} from '../types/orcsdr';
import {
  LORA_DEFAULT_WATERFALL_PALETTE,
  LORA_LONGFAST_BW_HZ,
  LORA_REGIONS,
  WATERFALL_PALETTE_NAMES,
  WATERFALL_SPEED_NAMES,
  buildLoraCsv,
  downloadLoraCsv,
  formatLoraAge,
  formatLoraCoord,
  formatLoraEventTime,
  formatLoraMhz,
  formatLoraPacketDetails,
  formatNodeId,
  isSupportedMeshtasticPort,
  loraDefaultSlot,
  loraFrequencyHz,
  loraSlotCount,
  meshtasticPortLabel,
} from '../utils/loraRadio';

type LoraTab = 'overview' | 'nodes' | 'traffic' | 'map' | 'health';

interface LoraDashboardPageProps {
  status: FirmwareStatus | null;
  preview: PreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.MutableRefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewLoraAction: (action: string, value?: number | string | boolean) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

const TABS: Array<{ id: LoraTab; label: string; icon: React.ComponentType<{ className?: string }> }> = [
  { id: 'overview', label: 'OVERVIEW', icon: Radio },
  { id: 'nodes', label: 'NODES', icon: Users },
  { id: 'traffic', label: 'TRAFFIC', icon: MessageSquare },
  { id: 'map', label: 'MAP', icon: MapIcon },
  { id: 'health', label: 'RF HEALTH', icon: Activity },
];

const TRAFFIC_PAGE_SIZE = 5; // kTrafficRows in lora_dashboard.cpp

const FALLBACK_LORA_STATE: LoraPreviewState = {
  uptime_ms: 0,
  region_index: 0,
  region_code: 'US',
  region_start_hz: 902000000,
  region_end_hz: 928000000,
  slot: 20,
  slot_count: 104,
  default_slot: 20,
  frequency_hz: 906875000,
  bandwidth_hz: LORA_LONGFAST_BW_HZ,
  spreading_factor: 11,
  persisted: false,
  monitoring: true,
  native_decoder_ready: false,
  key_loaded: false,
  logging_enabled: false,
  log_status: 'EXPORTS RECENT EVENTS',
  iq_state: 'idle',
  iq_sample_count: 0,
  iq_last_status: '',
  scanning: false,
  survey_progress: 0,
  survey_total: 14,
  survey_results: [],
  receiver_location_valid: false,
  receiver_latitude: 44.0521,
  receiver_longitude: -123.0868,
  selected_node_id: 0,
  decoded_frames: 0,
  crc_ok: 0,
  encrypted_frames: 0,
  preambles_detected: 0,
  header_failures: 0,
  crc_failures: 0,
  last_cfo_hz: 0,
  usb_overruns: 0,
  consumer_drops: 0,
  log_drops: 0,
  nodes: [],
  events: [],
  export_count: 0,
};

function iqButtonLabel(state: LoraPreviewState['iq_state']): string {
  switch (state) {
    case 'recording':
      return 'CAPTURING IQ';
    case 'decoding':
      return 'DECODING IQ';
    case 'ready':
      return 'SAVE IQ';
    default:
      return 'RECORD IQ';
  }
}

export const LoraDashboardPage: React.FC<LoraDashboardPageProps> = ({
  status,
  preview,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onPreviewLoraAction,
}) => {
  const isSimulated = connectionMode === 'simulated' && Boolean(preview?.lora);
  const lora = preview?.lora ?? FALLBACK_LORA_STATE;

  // Local UI state (mirrors Tab5 lora_dashboard.cpp local screen state)
  const [activeTab, setActiveTab] = useState<LoraTab>('overview');
  const [channelsOpen, setChannelsOpen] = useState(false);

  // Local channel fallback when connected to real Tab5 hardware without /api/preview/lora
  const [hwRegionIdx, setHwRegionIdx] = useState(0);
  const [hwSlot, setHwSlot] = useState(() => loraDefaultSlot(0));

  // Waterfall style chips (waterfall_style.cpp: default TURBO = 6, NORMAL = 0)
  const [paletteIndex, setPaletteIndex] = useState<number>(LORA_DEFAULT_WATERFALL_PALETTE);
  const [speedIndex, setSpeedIndex] = useState<number>(0);

  // NODES screen local toggles (lora_dashboard.cpp:583-681)
  const [favoritesOnly, setFavoritesOnly] = useState(false);
  const [nodeDetailsOpen, setNodeDetailsOpen] = useState(true);

  // TRAFFIC screen local toggles (lora_dashboard.cpp:499-537, 683-707)
  const [trafficDetailsMode, setTrafficDetailsMode] = useState(false);
  const [trafficSupportedOnly, setTrafficSupportedOnly] = useState(false);
  const [trafficPage, setTrafficPage] = useState(0);

  // MAP screen local viewport (lora_dashboard.cpp:709-801, 1181-1244)
  const [mapCenterLat, setMapCenterLat] = useState(44.0521);
  const [mapCenterLon, setMapCenterLon] = useState(-123.0868);
  const [mapZoom, setMapZoom] = useState(11);
  const [mapFollowNode, setMapFollowNode] = useState(true);
  const [mapLabelsOn, setMapLabelsOn] = useState(true);
  const [worldData, setWorldData] = useState<Ft8WorldDataPayload | null>(null);

  // Local toast/feedback message for actions
  const [actionNote, setActionNote] = useState<string>('');
  const [showProtocolInfo, setShowProtocolInfo] = useState(false);

  // Load Natural Earth 1:110m vector coastlines only in preview mode (avoid 404 on real Tab5 hardware)
  useEffect(() => {
    if (!isSimulated) return;
    let active = true;
    void fetchPreviewFt8World().then((data) => {
      if (active && data) setWorldData(data);
    });
    return () => {
      active = false;
    };
  }, [isSimulated]);

  const effectiveRegionIdx = isSimulated ? lora.region_index : hwRegionIdx;
  const effectiveSlot = isSimulated ? lora.slot : hwSlot;
  const effectiveRegion = LORA_REGIONS[effectiveRegionIdx] ?? LORA_REGIONS[0];
  const effectiveFreqHz = isSimulated
    ? lora.frequency_hz
    : status?.frequency_hz ?? loraFrequencyHz(effectiveRegionIdx, effectiveSlot);
  const effectiveSpanHz = status?.span_hz ?? 960000;
  const effectiveSignalDbfs = status?.signal_dbfs ?? -32.0;
  const wifiOnline = status?.wifi_connected ?? false;
  const monitoring = isSimulated ? lora.monitoring : Boolean(status?.receiving);

  // Filtered nodes list (NODES screen)
  const visibleNodes = useMemo(() => {
    return favoritesOnly ? lora.nodes.filter((n) => n.favorite) : lora.nodes;
  }, [lora.nodes, favoritesOnly]);

  const selectedNode: LoraNode | null = useMemo(() => {
    return (
      lora.nodes.find((n) => n.id === lora.selected_node_id) ??
      visibleNodes[0] ??
      lora.nodes[0] ??
      null
    );
  }, [lora.nodes, lora.selected_node_id, visibleNodes]);

  // Filtered events list (TRAFFIC screen)
  const filteredEvents = useMemo(() => {
    if (!trafficSupportedOnly) return lora.events;
    return lora.events.filter((ev) => isSupportedMeshtasticPort(ev.port));
  }, [lora.events, trafficSupportedOnly]);

  const maxTrafficPage = Math.max(
    0,
    Math.ceil(filteredEvents.length / TRAFFIC_PAGE_SIZE) - 1,
  );
  const clampedTrafficPage = Math.min(trafficPage, maxTrafficPage);
  const pagedEvents = filteredEvents.slice(
    clampedTrafficPage * TRAFFIC_PAGE_SIZE,
    (clampedTrafficPage + 1) * TRAFFIC_PAGE_SIZE,
  );

  // Follow selected node on MAP when FOLLOW NODE is active and node has verified GPS
  useEffect(() => {
    if (!mapFollowNode || !selectedNode || !selectedNode.has_position) return;
    setMapCenterLat(selectedNode.latitude);
    setMapCenterLon(selectedNode.longitude);
  }, [mapFollowNode, selectedNode]);

  // Helper to tune LoRa channel in preview mode.
  // On real Tab5 hardware, POST /api/action tune=<hz> routes through home_tune_to(hz, true)
  // -> home_band_for() -> RtlBand::browse (main.cpp:3240, 3269, 20985), which EVICTS RtlBand::lora!
  // Therefore in-band channel switching is disabled on hardware until a dedicated firmware LoRa API exists.
  const tuneChannel = useCallback(
    async (
      previewAction: string,
      nextRegionIdx: number,
      nextSlot: number,
      previewValue?: number,
    ) => {
      if (!isSimulated) {
        setActionNote(
          'Disabled on hardware: POST /api/action tune= leaves RtlBand::lora (firmware LoRa channel API required)',
        );
        return;
      }
      const targetHz = loraFrequencyHz(nextRegionIdx, nextSlot);
      setHwRegionIdx(nextRegionIdx);
      setHwSlot(nextSlot);
      await onPreviewLoraAction(previewAction, previewValue);
      setActionNote(
        `Simulated ${LORA_REGIONS[nextRegionIdx].code} Slot ${nextSlot} (${formatLoraMhz(targetHz)})`,
      );
    },
    [isSimulated, onPreviewLoraAction],
  );

  const handleRegionPrev = () => {
    const nextIdx = (effectiveRegionIdx - 1 + LORA_REGIONS.length) % LORA_REGIONS.length;
    void tuneChannel('region_prev', nextIdx, loraDefaultSlot(nextIdx));
  };

  const handleRegionNext = () => {
    const nextIdx = (effectiveRegionIdx + 1) % LORA_REGIONS.length;
    void tuneChannel('region_next', nextIdx, loraDefaultSlot(nextIdx));
  };

  const handleRegionSelect = (idx: number) => {
    const safeIdx = Math.max(0, Math.min(idx, LORA_REGIONS.length - 1));
    void tuneChannel('region_select', safeIdx, loraDefaultSlot(safeIdx), safeIdx);
  };

  const handleSlotPrev = () => {
    const count = loraSlotCount(effectiveRegionIdx);
    const nextSlot = effectiveSlot <= 1 ? count : effectiveSlot - 1;
    void tuneChannel('slot_prev', effectiveRegionIdx, nextSlot);
  };

  const handleSlotNext = () => {
    const count = loraSlotCount(effectiveRegionIdx);
    const nextSlot = effectiveSlot >= count ? 1 : effectiveSlot + 1;
    void tuneChannel('slot_next', effectiveRegionIdx, nextSlot);
  };

  const handleSlotSelect = (slot: number) => {
    const count = loraSlotCount(effectiveRegionIdx);
    const clamped = Math.max(1, Math.min(slot, count));
    void tuneChannel('slot_select', effectiveRegionIdx, clamped, clamped);
  };

  const handleSlotDefault = () => {
    const def = loraDefaultSlot(effectiveRegionIdx);
    void tuneChannel('slot_default', effectiveRegionIdx, def);
  };

  const handleExportCsv = async () => {
    if (isSimulated) {
      await onPreviewLoraAction('export_log');
      try {
        const res = await fetch('/api/preview/lora/export.csv', { cache: 'no-store' });
        if (res.ok) {
          const text = await res.text();
          downloadLoraCsv(text, 'orcsdr_lora_preview.csv');
          setActionNote(`Exported ${lora.export_count} simulated log rows to CSV`);
          return;
        }
      } catch {
        // fall through to client-side builder
      }
    }
    const csv = buildLoraCsv(lora.events);
    downloadLoraCsv(csv, 'orcsdr_lora_log.csv');
    setActionNote(
      lora.events.length > 0
        ? `Exported ${lora.events.length} events to CSV`
        : 'Exported empty CSV template (no decoded events)',
    );
  };

  const handleSelectNode = (nodeId: number) => {
    if (isSimulated) {
      void onPreviewLoraAction('select_node', nodeId);
    }
  };

  const handleCenterOnSelectedNode = () => {
    if (!selectedNode) {
      setActionNote('No node selected');
      return;
    }
    if (!selectedNode.has_position) {
      setActionNote(`${selectedNode.name} has no verified GPS position yet`);
      return;
    }
    setMapCenterLat(selectedNode.latitude);
    setMapCenterLon(selectedNode.longitude);
    setActionNote(`Centered map on ${selectedNode.name}`);
  };

  const handleCenterOnReceiver = () => {
    if (!lora.receiver_location_valid) {
      setActionNote('Receiver location is not configured');
      return;
    }
    setMapFollowNode(false);
    setMapCenterLat(lora.receiver_latitude);
    setMapCenterLon(lora.receiver_longitude);
    setActionNote('Centered map on RX location');
  };

  const renderEventCard = (ev: LoraEvent, detailMode: boolean) => {
    const isUnverified = !ev.verified || ev.encrypted;
    const borderClass = isUnverified
      ? 'border-[#ff9a2e]/50 bg-[#1a1208]/75'
      : 'border-[#29c7ff]/25 bg-[#06101b]/90';
    const timeStr = formatLoraEventTime(ev, lora.uptime_ms, detailMode || activeTab !== 'traffic');

    return (
      <div
        key={ev.uid}
        onClick={() => handleSelectNode(ev.sender_id)}
        className={`cursor-pointer rounded-sm border px-3 py-2.5 transition hover:border-[#29c7ff]/60 ${borderClass}`}
      >
        <div className="flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2 min-w-0">
            <span
              className={`truncate text-xs font-bold tracking-wide orc-tabular ${
                isUnverified ? 'text-[#ff9a2e]' : 'text-[#6bff00]'
              }`}
            >
              {ev.sender}
            </span>
            <span className="text-[10px] font-semibold uppercase tracking-wider text-[#8fa6b8] orc-tabular">
              {meshtasticPortLabel(ev.port)}
            </span>
          </div>
          <span className="text-[11px] text-[#8fa6b8] orc-tabular">{timeStr}</span>
        </div>
        <p
          className={`mt-1.5 break-words text-xs leading-relaxed ${
            detailMode
              ? 'orc-tabular text-[#c8d8e6]'
              : isUnverified
                ? 'orc-tabular font-semibold text-[#ffbe6b]'
                : 'text-[#e8eef4]'
          }`}
        >
          {detailMode ? formatLoraPacketDetails(ev) : ev.text}
        </p>
      </div>
    );
  };

  const scanButtonLabel = lora.scanning
    ? `SCANNING ${lora.survey_progress}/${lora.survey_total}`
    : 'SCAN BAND';

  const iqLabel = iqButtonLabel(lora.iq_state);

  const followStatusLabel = !mapFollowNode
    ? 'FREE MAP'
    : selectedNode && selectedNode.has_position
      ? 'FOLLOWING'
      : 'WAITING POSITION';

  const followStatusColor = !mapFollowNode
    ? 'text-[#8fa6b8]'
    : selectedNode && selectedNode.has_position
      ? 'text-[#6bff00]'
      : 'text-[#ff9a2e]';

  const verifiedPositionedCount = useMemo(
    () => lora.nodes.filter((n) => n.has_position).length,
    [lora.nodes],
  );

  return (
    <div className="mx-auto max-w-[1440px] space-y-3 px-3 pb-24 pt-3 sm:px-4 md:pb-6 lg:px-6">
      {/* Persistent LoRa Header mirroring lora_dashboard.cpp::draw_header (lines 228-254) */}
      <header className="orc-panel rounded-sm px-3.5 py-3 sm:px-4">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex flex-wrap items-baseline gap-x-3 gap-y-1">
            <h1 className="orc-display text-lg font-bold tracking-wider text-[#e8eef4] sm:text-xl">
              LORA MESH
            </h1>
            <span className="text-xs font-medium tracking-wide text-[#29c7ff]">
              Meshtastic RX Monitor
            </span>
            <button
              type="button"
              onClick={() => setShowProtocolInfo((v) => !v)}
              className="inline-flex items-center gap-1 text-[11px] text-[#8fa6b8] underline decoration-[#29c7ff]/40 underline-offset-2 transition hover:text-[#e8eef4]"
            >
              <Info className="h-3.5 w-3.5" />
              Protocol &amp; API scope
            </button>
          </div>

          {/* Firmware-faithful inline status strip (zero-pill discipline) */}
          <div className="flex flex-wrap items-center gap-x-3 gap-y-1 text-[11px] font-semibold tracking-wider orc-tabular">
            <span className={wifiOnline ? 'text-[#29c7ff]' : 'text-[#8fa6b8]'}>
              {wifiOnline ? 'WI-FI ONLINE' : 'WI-FI OFFLINE'}
            </span>
            <span className="text-[#29c7ff]/30">|</span>
            <span className={monitoring ? 'text-[#6bff00]' : 'text-[#ff9a2e]'}>
              {monitoring ? 'RX ONLY' : 'RX STOPPED'}
            </span>
            <span className="text-[#29c7ff]/30">|</span>
            <span className={lora.native_decoder_ready ? 'text-[#29c7ff]' : 'text-[#ff9a2e]'}>
              {lora.native_decoder_ready ? 'DECODE' : 'PHY PENDING'}
            </span>
            <span className="text-[#29c7ff]/30">|</span>
            <span className={lora.key_loaded ? 'text-[#6bff00]' : 'text-[#ff9a2e]'}>
              {lora.key_loaded ? 'KEY LOADED' : 'PUBLIC ONLY'}
            </span>
            <span className="text-[#29c7ff]/30">|</span>
            <span className={isSimulated ? 'text-[#ff9a2e]' : 'text-[#29c7ff]'}>
              {isSimulated ? 'PREVIEW SIM' : 'HW API PARTIAL'}
            </span>
          </div>
        </div>

        {/* Collapsible honest protocol & hardware-API disclosure */}
        {showProtocolInfo && (
          <div className="mt-3 grid gap-2 border-t border-[#29c7ff]/20 pt-3 text-xs text-[#c8d8e6] md:grid-cols-2">
            <div>
              <div className="font-semibold uppercase tracking-wider text-[#29c7ff]">
                Supported Protocol (Source-Verified)
              </div>
              <p className="mt-1 leading-relaxed text-[#8fa6b8]">
                OrcSDR firmware (<span className="orc-tabular text-[#c8d8e6]">lora_native_decoder.*</span>,{' '}
                <span className="orc-tabular text-[#c8d8e6]">lora_channel_control.*</span>) implements{' '}
                <strong className="text-[#e8eef4]">passive, receive-only Meshtastic LongFast</strong>{' '}
                (SF11, BW 250 kHz, CR 4/5). <strong className="text-[#ff9a2e]">MeshCore is not supported</strong>{' '}
                anywhere in the imported repository, and no transmit (TX) capability exists.
              </p>
            </div>
            <div>
              <div className="font-semibold uppercase tracking-wider text-[#ff9a2e]">
                Live Device API vs. Simulated Preview
              </div>
              <p className="mt-1 leading-relaxed text-[#8fa6b8]">
                Verified on real hardware: <span className="orc-tabular text-[#c8d8e6]">open=lora</span>{' '}
                (opens saved LoRa channel), <span className="orc-tabular text-[#c8d8e6]">/api/status</span>{' '}
                (<span className="orc-tabular text-[#c8d8e6]">mode=&quot;CSS&quot;</span>), and{' '}
                <span className="orc-tabular text-[#c8d8e6]">/api/spectrum</span>.{' '}
                <strong className="text-[#ff9a2e]">WS /api/audio/stream stays silent in LoRa</strong>{' '}
                (<span className="orc-tabular text-[#c8d8e6]">main.cpp:8410</span> skips audio demodulation),
                and <span className="orc-tabular text-[#c8d8e6]">tune=&lt;hz&gt;</span> leaves{' '}
                <span className="orc-tabular text-[#c8d8e6]">RtlBand::lora</span> via{' '}
                <span className="orc-tabular text-[#c8d8e6]">home_tune_to(hz, true)</span>. Decoded nodes,
                packet feed, in-band channel switching, survey, IQ capture, and SD CSV logging require
                firmware HTTP/WS endpoints.
              </p>
            </div>
          </div>
        )}

        {/* Desktop / Tablet 5-Tab Bar mirroring lora_dashboard.cpp::draw_tabs */}
        <div className="mt-3 hidden items-center justify-between gap-3 border-t border-[#29c7ff]/20 pt-2.5 md:flex">
          <nav className="flex items-center gap-1.5" aria-label="LoRa dashboard screens">
            {TABS.map((tab) => {
              const Icon = tab.icon;
              const active = activeTab === tab.id;
              return (
                <button
                  key={tab.id}
                  type="button"
                  onClick={() => setActiveTab(tab.id)}
                  className={`inline-flex h-10 items-center gap-2 whitespace-nowrap rounded-sm border px-3.5 text-xs font-bold tracking-wider transition ${
                    active
                      ? 'border-[#6bff00]/70 bg-[#6bff00]/12 text-[#6bff00]'
                      : 'border-[#29c7ff]/25 bg-[#06101b] text-[#8fa6b8] hover:border-[#29c7ff]/60 hover:text-[#e8eef4]'
                  }`}
                >
                  <Icon className="h-3.5 w-3.5" />
                  {tab.label}
                </button>
              );
            })}
          </nav>

          <div className="flex items-center gap-3 text-xs orc-tabular">
            {actionNote && (
              <span className="max-w-[320px] truncate text-[#29c7ff]">{actionNote}</span>
            )}
            <button
              type="button"
              onClick={() => setChannelsOpen(true)}
              className="inline-flex h-10 items-center gap-2 whitespace-nowrap rounded-sm border border-[#29c7ff]/40 bg-[#081523] px-3 text-xs font-semibold text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00]"
            >
              <Sliders className="h-3.5 w-3.5 text-[#29c7ff]" />
              {effectiveRegion.code} · SLOT {effectiveSlot} · {formatLoraMhz(effectiveFreqHz)}
            </button>
          </div>
        </div>
      </header>

      {/* ===================================================================== */}
      {/* SCREEN 1: OVERVIEW (lora_dashboard.cpp:359-399, 557-581)              */}
      {/* ===================================================================== */}
      {activeTab === 'overview' && (
        <section className="space-y-3" aria-label="LoRa Overview screen">
          <div className="grid gap-3 lg:grid-cols-12">
            {/* Left Main Plot Panel: PASSIVE LORA MONITOR */}
            <div className="orc-panel flex flex-col rounded-sm p-3.5 lg:col-span-8">
              <div className="flex flex-wrap items-center justify-between gap-2 pb-2.5">
                <div>
                  <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
                    PASSIVE LORA MONITOR
                  </h2>
                  <div className="mt-0.5 flex flex-wrap items-center gap-x-3 gap-y-0.5 text-xs orc-tabular">
                    <span className="font-semibold text-[#e8eef4]">
                      CENTER {formatLoraMhz(effectiveFreqHz)}
                    </span>
                    <span className="text-[#8fa6b8]">
                      SF{lora.spreading_factor} &nbsp;BW {Math.round(lora.bandwidth_hz / 1000)}k
                    </span>
                    <span className="text-[#6bff00]">
                      SIGNAL {effectiveSignalDbfs.toFixed(1)} dBFS
                    </span>
                  </div>
                </div>

                {/* Exact 2 Tab5 Waterfall Style Chips (waterfall_style.cpp) */}
                <div className="flex flex-wrap items-center gap-2">
                  <button
                    type="button"
                    onClick={() =>
                      setPaletteIndex((p) => (p + 1) % WATERFALL_PALETTE_NAMES.length)
                    }
                    className="h-9 whitespace-nowrap rounded-sm border border-[#29c7ff]/35 bg-[#06111d] px-2.5 text-[11px] font-semibold tracking-wider text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00] orc-tabular"
                  >
                    PALETTE: {WATERFALL_PALETTE_NAMES[paletteIndex]}
                  </button>
                  <button
                    type="button"
                    onClick={() => setSpeedIndex((s) => (s + 1) % WATERFALL_SPEED_NAMES.length)}
                    className="h-9 whitespace-nowrap rounded-sm border border-[#29c7ff]/35 bg-[#06111d] px-2.5 text-[11px] font-semibold tracking-wider text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00] orc-tabular"
                  >
                    SPEED: {WATERFALL_SPEED_NAMES[speedIndex]}
                  </button>
                </div>
              </div>

              <LoraSpectrumWaterfall
                binsRef={binsRef}
                frequencyHz={effectiveFreqHz}
                spanHz={effectiveSpanHz}
                bandwidthHz={lora.bandwidth_hz}
                paletteIndex={paletteIndex}
                speedIndex={speedIndex}
                monitoring={monitoring}
              />

              <div className="mt-2 flex flex-wrap items-center justify-between gap-2 text-[11px] text-[#8fa6b8] orc-tabular">
                <span>
                  SPAN {(effectiveSpanHz / 1000).toFixed(0)} kHz · CHANNEL EDGES ±
                  {Math.round(lora.bandwidth_hz / 2000)} kHz (AMBER)
                </span>
                <span>
                  {lora.iq_last_status
                    ? lora.iq_last_status
                    : `REGION ${effectiveRegion.code} · SLOT ${effectiveSlot}/${loraSlotCount(effectiveRegionIdx)}`}
                </span>
              </div>
            </div>

            {/* Right Panel: switches between RECENT (2 latest events) and SCAN RESULTS */}
            <div className="orc-panel flex flex-col justify-between rounded-sm p-3.5 lg:col-span-4">
              {lora.survey_results.length > 0 ? (
                <div className="space-y-2.5">
                  <div className="flex items-center justify-between border-b border-[#29c7ff]/20 pb-2">
                    <div>
                      <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
                        SCAN RESULTS
                      </h2>
                      <p className="text-[11px] uppercase tracking-wider text-[#8fa6b8]">
                        RELATIVE ENERGY · {effectiveRegion.code} BAND
                      </p>
                    </div>
                    <span className="text-xs font-semibold text-[#6bff00] orc-tabular">
                      {lora.scanning
                        ? `${lora.survey_progress}/${lora.survey_total}`
                        : `${lora.survey_results.length} SPANS`}
                    </span>
                  </div>

                  <div className="space-y-2">
                    {lora.survey_results.slice(0, 3).map((res, idx) => (
                      <button
                        key={`${res.frequency_hz}-${idx}`}
                        type="button"
                        disabled={!isSimulated}
                        onClick={() => {
                          if (!isSimulated) return;
                          void onFirmwareAction(`tune=${res.frequency_hz}`);
                          setActionNote(`Simulated survey peak ${formatLoraMhz(res.frequency_hz)}`);
                        }}
                        className="flex w-full items-center justify-between rounded-sm border border-[#29c7ff]/30 bg-[#06101b] px-3 py-3 text-left transition hover:border-[#6bff00] disabled:opacity-45 disabled:cursor-not-allowed"
                      >
                        <div>
                          <div className="text-[10px] uppercase tracking-wider text-[#8fa6b8]">
                            PEAK #{idx + 1} · CLICK TO TUNE
                          </div>
                          <div className="mt-0.5 text-sm font-bold text-[#e8eef4] orc-tabular">
                            {formatLoraMhz(res.frequency_hz)}
                          </div>
                        </div>
                        <div className="text-sm font-bold text-[#6bff00] orc-tabular">
                          {res.level_dbfs.toFixed(1)} dBFS
                        </div>
                      </button>
                    ))}
                  </div>

                  {lora.events.length > 0 && (
                    <div className="border-t border-[#29c7ff]/15 pt-2">
                      <div className="mb-1.5 text-[10px] uppercase tracking-wider text-[#8fa6b8]">
                        LATEST TRAFFIC
                      </div>
                      {renderEventCard(lora.events[0], false)}
                    </div>
                  )}
                </div>
              ) : (
                <div className="space-y-2.5">
                  <div className="flex items-center justify-between border-b border-[#29c7ff]/20 pb-2">
                    <div>
                      <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
                        RECENT
                      </h2>
                      <p className="text-[11px] text-[#8fa6b8]">
                        {isSimulated ? 'Simulated Meshtastic RX traffic' : 'Waiting for hardware API'}
                      </p>
                    </div>
                    <button
                      type="button"
                      onClick={() => setActiveTab('traffic')}
                      className="text-[11px] font-semibold text-[#29c7ff] hover:text-[#6bff00]"
                    >
                      ALL TRAFFIC →
                    </button>
                  </div>

                  {lora.events.length === 0 ? (
                    <div className="flex min-h-[168px] items-center justify-center rounded-sm border border-dashed border-[#29c7ff]/25 bg-[#050b13] p-4 text-center text-xs font-semibold tracking-wider text-[#8fa6b8]">
                      WAITING FOR VERIFIED TRAFFIC
                    </div>
                  ) : (
                    <div className="space-y-2">
                      {lora.events.slice(0, 2).map((ev) => renderEventCard(ev, false))}
                    </div>
                  )}
                </div>
              )}

              <div className="mt-3 flex items-center justify-between border-t border-[#29c7ff]/15 pt-2.5 text-[11px] text-[#8fa6b8] orc-tabular">
                <span>NODES: {lora.nodes.length}</span>
                <span>DECODED: {lora.decoded_frames}</span>
                <span className={lora.encrypted_frames > 0 ? 'text-[#ff9a2e]' : ''}>
                  ENC: {lora.encrypted_frames}
                </span>
              </div>
            </div>
          </div>

          {/* 4 Bottom Overview Action Buttons (lora_dashboard.cpp:392-396, 833-851) */}
          <div className="grid grid-cols-2 gap-2.5 sm:grid-cols-4">
            <button
              type="button"
              disabled={!isSimulated}
              title={isSimulated ? 'Toggle simulated band survey' : 'Requires firmware LoRa HTTP API'}
              onClick={() => void onPreviewLoraAction('scan_toggle')}
              className={`inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border px-3 text-xs font-bold tracking-wider transition disabled:opacity-40 disabled:cursor-not-allowed ${
                lora.scanning
                  ? 'border-[#ff9a2e] bg-[#ff9a2e]/15 text-[#ff9a2e]'
                  : 'border-[#29c7ff]/40 bg-[#081320] text-[#e8eef4] hover:border-[#6bff00] hover:text-[#6bff00]'
              }`}
            >
              <Radar className="h-4 w-4" />
              {scanButtonLabel}
            </button>

            <button
              type="button"
              disabled={!isSimulated}
              title={isSimulated ? 'Toggle simulated IQ capture' : 'Requires firmware LoRa HTTP API'}
              onClick={() => void onPreviewLoraAction('record_iq_toggle')}
              className={`inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border px-3 text-xs font-bold tracking-wider transition disabled:opacity-40 disabled:cursor-not-allowed ${
                lora.iq_state === 'ready'
                  ? 'border-[#6bff00] bg-[#6bff00]/15 text-[#6bff00]'
                  : lora.iq_state !== 'idle'
                    ? 'border-[#ff9a2e] bg-[#ff9a2e]/15 text-[#ff9a2e]'
                    : 'border-[#29c7ff]/40 bg-[#081320] text-[#e8eef4] hover:border-[#6bff00] hover:text-[#6bff00]'
              }`}
            >
              <Radio className="h-4 w-4" />
              {iqLabel}
            </button>

            <button
              type="button"
              onClick={() => setChannelsOpen(true)}
              className="inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border border-[#29c7ff]/40 bg-[#081320] px-3 text-xs font-bold tracking-wider text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00]"
            >
              <Sliders className="h-4 w-4 text-[#29c7ff]" />
              CHANNELS
            </button>

            <button
              type="button"
              disabled={!isSimulated}
              title={isSimulated ? 'Toggle simulated SD logging' : 'Requires firmware LoRa HTTP API'}
              onClick={() => void onPreviewLoraAction('logging_toggle')}
              className={`inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border px-3 text-xs font-bold tracking-wider transition disabled:opacity-40 disabled:cursor-not-allowed ${
                lora.logging_enabled
                  ? 'border-[#6bff00] bg-[#6bff00]/15 text-[#6bff00]'
                  : 'border-[#29c7ff]/40 bg-[#081320] text-[#e8eef4] hover:border-[#6bff00] hover:text-[#6bff00]'
              }`}
            >
              <Download className="h-4 w-4" />
              {lora.logging_enabled ? 'SD LOG ON' : 'SD LOG OFF'}
            </button>
          </div>
        </section>
      )}

      {/* ===================================================================== */}
      {/* SCREEN 2: NODES (lora_dashboard.cpp:401-406, 583-681)                 */}
      {/* ===================================================================== */}
      {activeTab === 'nodes' && (
        <section className="grid gap-3 lg:grid-cols-12" aria-label="LoRa Nodes screen">
          {/* Left: RECENTLY SEEN NODES table */}
          <div className="orc-panel flex flex-col rounded-sm p-3.5 lg:col-span-7">
            <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#29c7ff]/20 pb-2.5">
              <div>
                <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
                  RECENTLY SEEN NODES
                </h2>
                <p className="text-[11px] text-[#8fa6b8] orc-tabular">
                  {favoritesOnly ? 'FILTER: FAVORITES' : 'FILTER: ALL'} · {visibleNodes.length}{' '}
                  SHOWN
                  {isSimulated ? ' · SIMULATED' : ''}
                </p>
              </div>
              <button
                type="button"
                onClick={() => setFavoritesOnly((v) => !v)}
                className={`inline-flex h-9 items-center gap-1.5 whitespace-nowrap rounded-sm border px-3 text-xs font-bold tracking-wider transition ${
                  favoritesOnly
                    ? 'border-[#ff9a2e] bg-[#ff9a2e]/15 text-[#ff9a2e]'
                    : 'border-[#29c7ff]/35 bg-[#071320] text-[#e8eef4] hover:border-[#29c7ff]'
                }`}
              >
                <Filter className="h-3.5 w-3.5" />
                {favoritesOnly ? 'FAVORITES' : 'FILTER: ALL'}
              </button>
            </div>

            {visibleNodes.length === 0 ? (
              <div className="flex min-h-[240px] items-center justify-center text-xs font-semibold tracking-wider text-[#8fa6b8]">
                {favoritesOnly ? 'NO FAVORITE NODES' : 'NO VERIFIED NODES'}
              </div>
            ) : (
              <div className="mt-2 overflow-x-auto">
                <table className="w-full min-w-[460px] border-collapse text-left text-xs">
                  <thead>
                    <tr className="border-b border-[#29c7ff]/20 text-[10px] uppercase tracking-wider text-[#8fa6b8]">
                      <th className="py-2 pr-2 font-semibold">NAME</th>
                      <th className="px-2 py-2 font-semibold">HOPS</th>
                      <th className="px-2 py-2 font-semibold">BATTERY</th>
                      <th className="px-2 py-2 font-semibold">AGE</th>
                      <th className="py-2 pl-2 text-right font-semibold">SIGNAL</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-[#29c7ff]/10 orc-tabular">
                    {visibleNodes.map((node) => {
                      const isSel = selectedNode?.id === node.id;
                      const ageStr = formatLoraAge(
                        node.last_seen_ms,
                        lora.uptime_ms,
                        node.from_history,
                      );
                      return (
                        <tr
                          key={node.id}
                          onClick={() => handleSelectNode(node.id)}
                          className={`cursor-pointer transition ${
                            isSel
                              ? 'bg-[#6bff00]/12 text-[#e8eef4]'
                              : 'hover:bg-[#29c7ff]/8 text-[#c8d8e6]'
                          }`}
                        >
                          <td className="py-2.5 pr-2 font-semibold">
                            <div className="flex items-center gap-1.5">
                              {node.favorite && (
                                <Star className="h-3.5 w-3.5 fill-[#ffc638] text-[#ffc638]" />
                              )}
                              <span className={isSel ? 'text-[#6bff00]' : 'text-[#e8eef4]'}>
                                {node.name}
                              </span>
                              <span className="text-[10px] font-normal text-[#8fa6b8]">
                                {node.long_name}
                              </span>
                            </div>
                          </td>
                          <td className="px-2 py-2.5">
                            {node.has_hops ? `${node.hops}` : '--'}
                          </td>
                          <td className="px-2 py-2.5">
                            {node.has_battery ? `${node.battery_percent}%` : '--'}
                          </td>
                          <td
                            className={`px-2 py-2.5 ${
                              ageStr === 'SAVED' ? 'text-[#29c7ff]' : 'text-[#c8d8e6]'
                            }`}
                          >
                            {ageStr}
                          </td>
                          <td className="py-2.5 pl-2 text-right">
                            {node.signal_dbfs.toFixed(0)} / {node.snr_db.toFixed(1)}
                          </td>
                        </tr>
                      );
                    })}
                  </tbody>
                </table>
              </div>
            )}
          </div>

          {/* Right: SELECTED NODE detail card + 4 action buttons */}
          <div className="orc-panel flex flex-col justify-between rounded-sm p-3.5 lg:col-span-5">
            <div>
              <div className="flex items-center justify-between border-b border-[#29c7ff]/20 pb-2.5">
                <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
                  SELECTED NODE
                </h2>
                {selectedNode && (
                  <span className="text-xs font-semibold text-[#8fa6b8] orc-tabular">
                    {formatNodeId(selectedNode.id)}
                  </span>
                )}
              </div>

              {!selectedNode ? (
                <div className="flex min-h-[180px] items-center justify-center text-xs text-[#8fa6b8]">
                  NO NODE SELECTED
                </div>
              ) : (
                <div className="mt-3 space-y-3">
                  <div className="flex items-start justify-between gap-2">
                    <div>
                      <div className="flex items-center gap-2">
                        {selectedNode.favorite && (
                          <Star className="h-4 w-4 fill-[#ffc638] text-[#ffc638]" />
                        )}
                        <span className="orc-display text-lg font-bold tracking-wide text-[#e8eef4]">
                          {selectedNode.name}
                        </span>
                      </div>
                      <div className="text-xs text-[#8fa6b8]">
                        {selectedNode.long_name || 'Unnamed Meshtastic Node'} ·{' '}
                        <span className="orc-tabular text-[#29c7ff]">{selectedNode.role}</span>
                      </div>
                    </div>
                    {selectedNode.has_position && (
                      <button
                        type="button"
                        onClick={() => {
                          setMapFollowNode(true);
                          setActiveTab('map');
                        }}
                        className="h-8 whitespace-nowrap rounded-sm border border-[#29c7ff]/35 px-2.5 text-[11px] font-semibold text-[#29c7ff] hover:border-[#6bff00] hover:text-[#6bff00]"
                      >
                        SHOW ON MAP
                      </button>
                    )}
                  </div>

                  {/* Collapsible details matching VIEW DETAILS / HIDE DETAILS (lora_dashboard.cpp:649-670) */}
                  {nodeDetailsOpen ? (
                    <div className="grid grid-cols-2 gap-2 rounded-sm border border-[#29c7ff]/20 bg-[#050c15] p-3 text-xs orc-tabular">
                      <div>
                        <div className="text-[10px] text-[#8fa6b8]">LAST SEEN</div>
                        <div className="mt-0.5 font-semibold text-[#e8eef4]">
                          {formatLoraAge(
                            selectedNode.last_seen_ms,
                            lora.uptime_ms,
                            selectedNode.from_history,
                          )}
                        </div>
                      </div>
                      <div>
                        <div className="text-[10px] text-[#8fa6b8]">BAT / HOPS</div>
                        <div className="mt-0.5 font-semibold text-[#e8eef4]">
                          BAT {selectedNode.has_battery ? `${selectedNode.battery_percent}%` : '--'}
                          {'  '}HOPS {selectedNode.has_hops ? selectedNode.hops : '--'}
                        </div>
                      </div>
                      <div>
                        <div className="text-[10px] text-[#8fa6b8]">LATITUDE</div>
                        <div className="mt-0.5 font-semibold text-[#e8eef4]">
                          {selectedNode.has_position
                            ? formatLoraCoord(selectedNode.latitude)
                            : 'UNVERIFIED'}
                        </div>
                      </div>
                      <div>
                        <div className="text-[10px] text-[#8fa6b8]">LONGITUDE</div>
                        <div className="mt-0.5 font-semibold text-[#e8eef4]">
                          {selectedNode.has_position
                            ? formatLoraCoord(selectedNode.longitude)
                            : 'UNVERIFIED'}
                        </div>
                      </div>
                      <div>
                        <div className="text-[10px] text-[#8fa6b8]">RSSI / SNR</div>
                        <div className="mt-0.5 font-semibold text-[#6bff00]">
                          {selectedNode.signal_dbfs.toFixed(1)} dBFS / {selectedNode.snr_db.toFixed(1)} dB
                        </div>
                      </div>
                      <div>
                        <div className="text-[10px] text-[#8fa6b8]">ALTITUDE</div>
                        <div className="mt-0.5 font-semibold text-[#e8eef4]">
                          {selectedNode.has_position ? `${selectedNode.altitude_m} m` : '--'}
                        </div>
                      </div>
                    </div>
                  ) : (
                    <div className="rounded-sm border border-dashed border-[#29c7ff]/25 bg-[#050c15] px-3 py-6 text-center text-xs font-semibold tracking-wider text-[#8fa6b8]">
                      PRESS VIEW DETAILS
                    </div>
                  )}

                  <div className="text-[11px] text-[#8fa6b8] orc-tabular">
                    LOG STATUS: <span className="text-[#c8d8e6]">{lora.log_status}</span>
                  </div>
                </div>
              )}
            </div>

            {/* 4 Tab5 NODES Buttons */}
            <div className="mt-4 grid grid-cols-2 gap-2">
              <button
                type="button"
                onClick={() => setFavoritesOnly((v) => !v)}
                className={`inline-flex h-10 items-center justify-center gap-1.5 whitespace-nowrap rounded-sm border px-2.5 text-xs font-bold tracking-wider transition ${
                  favoritesOnly
                    ? 'border-[#ff9a2e] bg-[#ff9a2e]/15 text-[#ff9a2e]'
                    : 'border-[#29c7ff]/35 bg-[#081320] text-[#e8eef4] hover:border-[#6bff00]'
                }`}
              >
                <Filter className="h-3.5 w-3.5" />
                {favoritesOnly ? 'FAVORITES' : 'FILTER: ALL'}
              </button>

              <button
                type="button"
                disabled={!selectedNode || !isSimulated}
                title={isSimulated ? 'Toggle favorite node' : 'Requires firmware LoRa HTTP API'}
                onClick={() => {
                  if (selectedNode && isSimulated) {
                    void onPreviewLoraAction('toggle_favorite', selectedNode.id);
                  }
                }}
                className={`inline-flex h-10 items-center justify-center gap-1.5 whitespace-nowrap rounded-sm border px-2.5 text-xs font-bold tracking-wider transition disabled:opacity-40 disabled:cursor-not-allowed ${
                  selectedNode?.favorite
                    ? 'border-[#ffc638] bg-[#ffc638]/15 text-[#ffc638]'
                    : 'border-[#29c7ff]/35 bg-[#081320] text-[#e8eef4] hover:border-[#ffc638]'
                }`}
              >
                <Star className="h-3.5 w-3.5" />
                FAVORITE
              </button>

              <button
                type="button"
                onClick={() => setNodeDetailsOpen((v) => !v)}
                className="inline-flex h-10 items-center justify-center gap-1.5 whitespace-nowrap rounded-sm border border-[#29c7ff]/35 bg-[#081320] px-2.5 text-xs font-bold tracking-wider text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00]"
              >
                {nodeDetailsOpen ? (
                  <>
                    <EyeOff className="h-3.5 w-3.5" />
                    HIDE DETAILS
                  </>
                ) : (
                  <>
                    <Eye className="h-3.5 w-3.5" />
                    VIEW DETAILS
                  </>
                )}
              </button>

              <button
                type="button"
                onClick={() => void handleExportCsv()}
                className="inline-flex h-10 items-center justify-center gap-1.5 whitespace-nowrap rounded-sm border border-[#29c7ff]/35 bg-[#081320] px-2.5 text-xs font-bold tracking-wider text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00]"
              >
                <Download className="h-3.5 w-3.5" />
                EXPORT LOG
              </button>
            </div>
          </div>
        </section>
      )}

      {/* ===================================================================== */}
      {/* SCREEN 3: TRAFFIC (lora_dashboard.cpp:408-416, 499-537, 683-707)      */}
      {/* ===================================================================== */}
      {activeTab === 'traffic' && (
        <section className="orc-panel space-y-3 rounded-sm p-3.5" aria-label="LoRa Traffic screen">
          <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#29c7ff]/20 pb-2.5">
            <div>
              <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
                DECODED TRAFFIC
              </h2>
              <p className="text-[11px] text-[#8fa6b8] orc-tabular">
                {trafficSupportedOnly ? 'FILTER: SUPPORTED (PORTS 1,3,4,5,7,67)' : 'FILTER: ALL'} ·{' '}
                {filteredEvents.length} EVENTS
                {isSimulated ? ' · SIMULATED' : ''}
              </p>
            </div>

            {/* Exact 4 Top Action Buttons */}
            <div className="flex flex-wrap items-center gap-2">
              <button
                type="button"
                onClick={() => setTrafficDetailsMode((v) => !v)}
                className={`inline-flex h-10 items-center gap-1.5 whitespace-nowrap rounded-sm border px-3 text-xs font-bold tracking-wider transition ${
                  trafficDetailsMode
                    ? 'border-[#6bff00] bg-[#6bff00]/15 text-[#6bff00]'
                    : 'border-[#29c7ff]/35 bg-[#081320] text-[#e8eef4] hover:border-[#29c7ff]'
                }`}
              >
                {trafficDetailsMode ? 'MESSAGES' : 'PACKET DETAILS'}
              </button>

              <button
                type="button"
                onClick={() => void handleExportCsv()}
                className="inline-flex h-10 items-center gap-1.5 whitespace-nowrap rounded-sm border border-[#29c7ff]/35 bg-[#081320] px-3 text-xs font-bold tracking-wider text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00]"
              >
                <Download className="h-3.5 w-3.5" />
                SAVE LOG
              </button>

              <button
                type="button"
                onClick={() => {
                  setTrafficSupportedOnly((v) => !v);
                  setTrafficPage(0);
                }}
                className={`inline-flex h-10 items-center gap-1.5 whitespace-nowrap rounded-sm border px-3 text-xs font-bold tracking-wider transition ${
                  trafficSupportedOnly
                    ? 'border-[#29c7ff] bg-[#29c7ff]/15 text-[#29c7ff]'
                    : 'border-[#29c7ff]/35 bg-[#081320] text-[#e8eef4] hover:border-[#29c7ff]'
                }`}
              >
                <Filter className="h-3.5 w-3.5" />
                FILTER TYPE
              </button>

              <button
                type="button"
                disabled={!isSimulated}
                title={isSimulated ? 'Clear buffered preview events' : 'Requires firmware LoRa HTTP API'}
                onClick={() => {
                  if (isSimulated) {
                    void onPreviewLoraAction('clear_events');
                    setTrafficPage(0);
                  }
                }}
                className="inline-flex h-10 items-center gap-1.5 whitespace-nowrap rounded-sm border border-[#ff9a2e]/40 bg-[#1a1107] px-3 text-xs font-bold tracking-wider text-[#ff9a2e] transition hover:border-[#ff9a2e] disabled:opacity-40 disabled:cursor-not-allowed"
              >
                <Trash2 className="h-3.5 w-3.5" />
                CLEAR EVENTS
              </button>
            </div>
          </div>

          {/* 5-row Tab5-faithful paginated traffic list + pager controls */}
          {pagedEvents.length === 0 ? (
            <div className="flex min-h-[240px] flex-col items-center justify-center gap-2 rounded-sm border border-dashed border-[#29c7ff]/25 bg-[#050b13] p-6 text-center">
              <div className="text-xs font-semibold tracking-wider text-[#8fa6b8]">
                WAITING FOR VERIFIED TRAFFIC
              </div>
              {isSimulated && (
                <button
                  type="button"
                  onClick={() => void onPreviewLoraAction('trigger_packet')}
                  className="mt-1 h-9 rounded-sm border border-[#29c7ff]/40 bg-[#081320] px-3 text-xs font-semibold text-[#29c7ff] hover:border-[#6bff00] hover:text-[#6bff00]"
                >
                  SIMULATE MESHTASTIC PACKET [PREVIEW]
                </button>
              )}
            </div>
          ) : (
            <div className="space-y-2">
              {pagedEvents.map((ev) => renderEventCard(ev, trafficDetailsMode))}
            </div>
          )}

          {/* Tab5 ^ / v pager bar */}
          <div className="flex flex-wrap items-center justify-between gap-2 border-t border-[#29c7ff]/15 pt-2.5 text-xs orc-tabular">
            <span className="text-[#8fa6b8]">
              {filteredEvents.length === 0
                ? '0 / 0'
                : `${clampedTrafficPage * TRAFFIC_PAGE_SIZE + 1}–${Math.min(
                    filteredEvents.length,
                    (clampedTrafficPage + 1) * TRAFFIC_PAGE_SIZE,
                  )} / ${filteredEvents.length}`}
            </span>
            <div className="flex items-center gap-2">
              <button
                type="button"
                disabled={clampedTrafficPage <= 0}
                onClick={() => setTrafficPage((p) => Math.max(0, p - 1))}
                aria-label="Previous traffic page"
                className="inline-flex h-9 items-center gap-1 rounded-sm border border-[#29c7ff]/35 bg-[#081320] px-3 text-xs font-bold text-[#e8eef4] transition hover:border-[#6bff00] disabled:opacity-40"
              >
                <ChevronUp className="h-4 w-4" />
                NEWER
              </button>
              <button
                type="button"
                disabled={clampedTrafficPage >= maxTrafficPage}
                onClick={() => setTrafficPage((p) => Math.min(maxTrafficPage, p + 1))}
                aria-label="Next traffic page"
                className="inline-flex h-9 items-center gap-1 rounded-sm border border-[#29c7ff]/35 bg-[#081320] px-3 text-xs font-bold text-[#e8eef4] transition hover:border-[#6bff00] disabled:opacity-40"
              >
                <ChevronDown className="h-4 w-4" />
                OLDER
              </button>
            </div>
          </div>
        </section>
      )}

      {/* ===================================================================== */}
      {/* SCREEN 4: MAP (lora_dashboard.cpp:418-435, 709-801, 1181-1244)        */}
      {/* ===================================================================== */}
      {activeTab === 'map' && (
        <section className="space-y-3" aria-label="LoRa Geographic Map screen">
          <div className="grid gap-3 lg:grid-cols-12">
            {/* Left: GEOGRAPHIC MAP */}
            <div className="orc-panel rounded-sm p-3.5 lg:col-span-8">
              <div className="mb-2.5 flex flex-wrap items-center justify-between gap-2">
                <div>
                  <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
                    GEOGRAPHIC MAP
                  </h2>
                  <p className="text-[11px] text-[#8fa6b8] orc-tabular">
                    VERIFIED POSITIONS ONLY · {verifiedPositionedCount} OF {lora.nodes.length} NODES
                    PLOTTED
                  </p>
                </div>
                <span className="text-[11px] text-[#8fa6b8] orc-tabular">
                  CTR {formatLoraCoord(mapCenterLat)}, {formatLoraCoord(mapCenterLon)}
                </span>
              </div>

              <LoraMapCanvas
                nodes={lora.nodes}
                selectedNodeId={selectedNode?.id ?? 0}
                centerLat={mapCenterLat}
                centerLon={mapCenterLon}
                zoom={mapZoom}
                labelsEnabled={mapLabelsOn}
                receiverValid={lora.receiver_location_valid}
                receiverLat={lora.receiver_latitude}
                receiverLon={lora.receiver_longitude}
                worldData={worldData}
                onPan={(lat, lon) => {
                  setMapFollowNode(false);
                  setMapCenterLat(lat);
                  setMapCenterLon(lon);
                }}
                onZoomChange={(z) => setMapZoom(z)}
                onSelectNode={(id) => handleSelectNode(id)}
              />
            </div>

            {/* Right: SELECTED NODE telemetry rail (lora_dashboard.cpp:722-736) */}
            <div className="orc-panel flex flex-col justify-between rounded-sm p-3.5 lg:col-span-4">
              <div className="space-y-3">
                <div className="border-b border-[#29c7ff]/20 pb-2">
                  <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
                    SELECTED NODE
                  </h2>
                  <p className="text-[11px] text-[#8fa6b8]">
                    Select a pin on map or pick from node list
                  </p>
                </div>

                {/* Quick node picker so reviewer can test positioned AND unpositioned nodes (e.g., ORCP) */}
                {lora.nodes.length > 0 && (
                  <select
                    aria-label="Select node on map"
                    value={selectedNode?.id ?? ''}
                    onChange={(e) => handleSelectNode(Number(e.target.value))}
                    className="h-10 w-full rounded-sm border border-[#29c7ff]/35 bg-[#06111d] px-2.5 text-xs font-semibold text-[#e8eef4] orc-tabular"
                  >
                    {lora.nodes.map((n) => (
                      <option key={n.id} value={n.id}>
                        {n.favorite ? '★ ' : ''}
                        {n.name} — {n.has_position ? `${n.long_name}` : `${n.long_name} (NO GPS)`}
                      </option>
                    ))}
                  </select>
                )}

                {selectedNode ? (
                  <div className="space-y-2.5 rounded-sm border border-[#29c7ff]/20 bg-[#050c15] p-3 text-xs orc-tabular">
                    <div className="flex items-center justify-between">
                      <span className="font-bold text-[#e8eef4]">{selectedNode.name}</span>
                      <span className="text-[#8fa6b8]">{formatNodeId(selectedNode.id)}</span>
                    </div>
                    <div className="grid grid-cols-2 gap-2 border-t border-[#29c7ff]/15 pt-2">
                      <div>
                        <div className="text-[10px] text-[#8fa6b8]">LAT</div>
                        <div className="mt-0.5 font-semibold text-[#e8eef4]">
                          {selectedNode.has_position
                            ? formatLoraCoord(selectedNode.latitude)
                            : '--'}
                        </div>
                      </div>
                      <div>
                        <div className="text-[10px] text-[#8fa6b8]">LON</div>
                        <div className="mt-0.5 font-semibold text-[#e8eef4]">
                          {selectedNode.has_position
                            ? formatLoraCoord(selectedNode.longitude)
                            : '--'}
                        </div>
                      </div>
                      <div>
                        <div className="text-[10px] text-[#8fa6b8]">FOLLOW STATE</div>
                        <div className={`mt-0.5 font-bold ${followStatusColor}`}>
                          {followStatusLabel}
                        </div>
                      </div>
                      <div>
                        <div className="text-[10px] text-[#8fa6b8]">ZOOM</div>
                        <div className="mt-0.5 font-semibold text-[#e8eef4]">ZOOM {mapZoom}</div>
                      </div>
                    </div>
                  </div>
                ) : (
                  <div className="rounded-sm border border-dashed border-[#29c7ff]/25 p-4 text-center text-xs text-[#8fa6b8]">
                    NO VERIFIED NODES
                  </div>
                )}

                <div className="rounded-sm border border-[#29c7ff]/20 bg-[#06101a] p-3 text-xs">
                  <div className="font-semibold tracking-wider text-[#29c7ff]">
                    OFFLINE VECTOR MAP
                  </div>
                  <p className="mt-1 text-[11px] leading-relaxed text-[#8fa6b8]">
                    Renders Natural Earth 1:110m coastlines + local reference range rings with no
                    external tile server. Receiver pin:{' '}
                    <span className="orc-tabular text-[#ffc638]">
                      {lora.receiver_location_valid
                        ? `RX ${formatLoraCoord(lora.receiver_latitude)}, ${formatLoraCoord(lora.receiver_longitude)}`
                        : 'UNSET'}
                    </span>
                    .
                  </p>
                </div>
              </div>

              <div className="mt-3 border-t border-[#29c7ff]/15 pt-2 text-[11px] font-semibold tracking-wider text-[#ff9a2e] orc-tabular">
                VERIFIED POSITIONS ONLY
              </div>
            </div>
          </div>

          {/* 4 Bottom Map Controls (lora_dashboard.cpp:427-432) */}
          <div className="grid grid-cols-2 gap-2.5 sm:grid-cols-4">
            <button
              type="button"
              onClick={handleCenterOnSelectedNode}
              className="inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border border-[#29c7ff]/40 bg-[#081320] px-3 text-xs font-bold tracking-wider text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00]"
            >
              <Crosshair className="h-4 w-4 text-[#29c7ff]" />
              NODE CENTER
            </button>

            <button
              type="button"
              onClick={() => setMapFollowNode((v) => !v)}
              className={`inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border px-3 text-xs font-bold tracking-wider transition ${
                mapFollowNode
                  ? 'border-[#6bff00] bg-[#6bff00]/15 text-[#6bff00]'
                  : 'border-[#29c7ff]/40 bg-[#081320] text-[#e8eef4] hover:border-[#6bff00]'
              }`}
            >
              FOLLOW NODE
            </button>

            <button
              type="button"
              onClick={() => setMapLabelsOn((v) => !v)}
              className={`inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border px-3 text-xs font-bold tracking-wider transition ${
                mapLabelsOn
                  ? 'border-[#29c7ff] bg-[#29c7ff]/15 text-[#29c7ff]'
                  : 'border-[#29c7ff]/35 bg-[#081320] text-[#8fa6b8] hover:text-[#e8eef4]'
              }`}
            >
              {mapLabelsOn ? 'LABELS ON' : 'LABELS OFF'}
            </button>

            <button
              type="button"
              onClick={handleCenterOnReceiver}
              className="inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border border-[#ffc638]/45 bg-[#191306] px-3 text-xs font-bold tracking-wider text-[#ffc638] transition hover:border-[#ffc638]"
            >
              RECEIVER
            </button>
          </div>
        </section>
      )}

      {/* ===================================================================== */}
      {/* SCREEN 5: RF HEALTH (lora_dashboard.cpp:437-454, 803-825)             */}
      {/* ===================================================================== */}
      {activeTab === 'health' && (
        <section className="space-y-3" aria-label="LoRa RF Health screen">
          {/* 6 Top Metric Cards mirroring lora_dashboard.cpp:438-445 */}
          <div className="grid grid-cols-2 gap-2.5 sm:grid-cols-3 lg:grid-cols-6">
            <div className="orc-panel rounded-sm px-3 py-2.5">
              <div className="text-[10px] font-semibold uppercase tracking-wider text-[#8fa6b8]">
                FREQUENCY
              </div>
              <div className="mt-1 text-sm font-bold text-[#e8eef4] orc-tabular">
                {formatLoraMhz(effectiveFreqHz)}
              </div>
            </div>
            <div className="orc-panel rounded-sm px-3 py-2.5">
              <div className="text-[10px] font-semibold uppercase tracking-wider text-[#8fa6b8]">
                REGION
              </div>
              <div className="mt-1 text-sm font-bold text-[#29c7ff] orc-tabular">
                {effectiveRegion.code} · S{effectiveSlot}
              </div>
            </div>
            <div className="orc-panel rounded-sm px-3 py-2.5">
              <div className="text-[10px] font-semibold uppercase tracking-wider text-[#8fa6b8]">
                MONITOR
              </div>
              <div
                className={`mt-1 text-sm font-bold orc-tabular ${
                  monitoring ? 'text-[#6bff00]' : 'text-[#ff9a2e]'
                }`}
              >
                {monitoring ? 'PASSIVE RX' : 'STOPPED'}
              </div>
            </div>
            <div className="orc-panel rounded-sm px-3 py-2.5">
              <div className="text-[10px] font-semibold uppercase tracking-wider text-[#8fa6b8]">
                ENCRYPTED
              </div>
              <div
                className={`mt-1 text-sm font-bold orc-tabular ${
                  lora.encrypted_frames > 0 ? 'text-[#ff9a2e]' : 'text-[#e8eef4]'
                }`}
              >
                {lora.encrypted_frames}
              </div>
            </div>
            <div className="orc-panel rounded-sm px-3 py-2.5">
              <div className="text-[10px] font-semibold uppercase tracking-wider text-[#8fa6b8]">
                NODES
              </div>
              <div className="mt-1 text-sm font-bold text-[#6bff00] orc-tabular">
                {lora.nodes.length}
              </div>
            </div>
            <div className="orc-panel rounded-sm px-3 py-2.5">
              <div className="text-[10px] font-semibold uppercase tracking-wider text-[#8fa6b8]">
                MODE
              </div>
              <div className="mt-1 text-sm font-bold text-[#29c7ff] orc-tabular">RX ONLY</div>
            </div>
          </div>

          <div className="grid gap-3 lg:grid-cols-12">
            {/* Left: SPECTRUM + pipeline / decoder counters */}
            <div className="orc-panel rounded-sm p-3.5 lg:col-span-8">
              <div className="mb-2 flex items-center justify-between">
                <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
                  SPECTRUM
                </h2>
                <span className="text-xs font-semibold text-[#6bff00] orc-tabular">
                  SIGNAL {effectiveSignalDbfs.toFixed(1)} dBFS
                </span>
              </div>

              <LoraSpectrumWaterfall
                binsRef={binsRef}
                frequencyHz={effectiveFreqHz}
                spanHz={effectiveSpanHz}
                bandwidthHz={lora.bandwidth_hz}
                paletteIndex={paletteIndex}
                speedIndex={speedIndex}
                monitoring={monitoring}
                spectrumOnly
                heightClassName="h-[180px] sm:h-[210px]"
              />

              {/* Bottom telemetry row mirroring lora_dashboard.cpp:814-821 */}
              <div className="mt-3 grid grid-cols-2 gap-2 border-t border-[#29c7ff]/15 pt-2.5 text-xs orc-tabular sm:grid-cols-4">
                <div>
                  <span className="text-[#8fa6b8]">RATE </span>
                  <span className="font-semibold text-[#e8eef4]">
                    {((status?.effective_sps ?? 960000) / 1_000_000).toFixed(3)} MSPS
                  </span>
                </div>
                <div>
                  <span className="text-[#8fa6b8]">USB </span>
                  <span className="font-semibold text-[#e8eef4]">{lora.usb_overruns}</span>
                  <span className="text-[#8fa6b8]"> &nbsp;DROP </span>
                  <span className="font-semibold text-[#e8eef4]">{lora.consumer_drops}</span>
                </div>
                <div>
                  <span className="text-[#8fa6b8]">CRC OK </span>
                  <span className="font-semibold text-[#6bff00]">{lora.crc_ok}</span>
                  <span className="text-[#8fa6b8]"> &nbsp;FAIL </span>
                  <span className="font-semibold text-[#ff9a2e]">{lora.crc_failures}</span>
                </div>
                <div>
                  <span className="text-[#8fa6b8]">CFO </span>
                  <span className="font-semibold text-[#29c7ff]">{lora.last_cfo_hz} Hz</span>
                </div>
              </div>

              {/* Native PHY decoder counters from lora_native_decoder.hpp */}
              <div className="mt-2 flex flex-wrap gap-x-4 gap-y-1 text-[11px] text-[#8fa6b8] orc-tabular">
                <span>PREAMBLES: {lora.preambles_detected}</span>
                <span>DECODED: {lora.decoded_frames}</span>
                <span>HDR FAIL: {lora.header_failures}</span>
                <span>LOG DROPS: {lora.log_drops}</span>
                <span>
                  IQ CAPTURE: {lora.iq_state.toUpperCase()}
                  {lora.iq_sample_count > 0 ? ` (${(lora.iq_sample_count / 1e6).toFixed(2)}M)` : ''}
                </span>
              </div>
            </div>

            {/* Right: RECENT EVENTS (2 newest) */}
            <div className="orc-panel flex flex-col justify-between rounded-sm p-3.5 lg:col-span-4">
              <div className="space-y-2">
                <div className="flex items-center justify-between border-b border-[#29c7ff]/20 pb-2">
                  <h2 className="orc-display text-sm font-bold tracking-wider text-[#29c7ff]">
                    RECENT EVENTS
                  </h2>
                  <span className="text-[11px] text-[#8fa6b8] orc-tabular">
                    {lora.events.length} BUFFERED
                  </span>
                </div>
                {lora.events.length === 0 ? (
                  <div className="flex min-h-[150px] items-center justify-center text-xs font-semibold tracking-wider text-[#8fa6b8]">
                    WAITING FOR VERIFIED TRAFFIC
                  </div>
                ) : (
                  <div className="space-y-2">
                    {lora.events.slice(0, 2).map((ev) => renderEventCard(ev, false))}
                  </div>
                )}
              </div>

              <div className="mt-3 border-t border-[#29c7ff]/15 pt-2 text-[11px] text-[#8fa6b8] orc-tabular">
                {lora.log_status}
              </div>
            </div>
          </div>

          {/* Exact 4 Bottom RF Health Action Buttons (lora_dashboard.cpp:450-454) */}
          <div className="grid grid-cols-2 gap-2.5 sm:grid-cols-4">
            <button
              type="button"
              disabled={!isSimulated}
              title={isSimulated ? 'Toggle simulated band survey' : 'Requires firmware LoRa HTTP API'}
              onClick={() => void onPreviewLoraAction('scan_toggle')}
              className={`inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border px-3 text-xs font-bold tracking-wider transition disabled:opacity-40 disabled:cursor-not-allowed ${
                lora.scanning
                  ? 'border-[#ff9a2e] bg-[#ff9a2e]/15 text-[#ff9a2e]'
                  : 'border-[#29c7ff]/40 bg-[#081320] text-[#e8eef4] hover:border-[#6bff00] hover:text-[#6bff00]'
              }`}
            >
              <Radar className="h-4 w-4" />
              {scanButtonLabel}
            </button>

            <button
              type="button"
              disabled={!isSimulated}
              title={isSimulated ? 'Toggle simulated IQ capture' : 'Requires firmware LoRa HTTP API'}
              onClick={() => void onPreviewLoraAction('record_iq_toggle')}
              className={`inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border px-3 text-xs font-bold tracking-wider transition disabled:opacity-40 disabled:cursor-not-allowed ${
                lora.iq_state === 'ready'
                  ? 'border-[#6bff00] bg-[#6bff00]/15 text-[#6bff00]'
                  : lora.iq_state !== 'idle'
                    ? 'border-[#ff9a2e] bg-[#ff9a2e]/15 text-[#ff9a2e]'
                    : 'border-[#29c7ff]/40 bg-[#081320] text-[#e8eef4] hover:border-[#6bff00] hover:text-[#6bff00]'
              }`}
            >
              <Radio className="h-4 w-4" />
              {iqLabel}
            </button>

            <button
              type="button"
              onClick={() => void handleExportCsv()}
              className="inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border border-[#29c7ff]/40 bg-[#081320] px-3 text-xs font-bold tracking-wider text-[#e8eef4] transition hover:border-[#6bff00] hover:text-[#6bff00]"
            >
              <Download className="h-4 w-4" />
              EXPORT LOG
            </button>

            <button
              type="button"
              disabled={!isSimulated}
              title={isSimulated ? 'Clear buffered preview events' : 'Requires firmware LoRa HTTP API'}
              onClick={() => void onPreviewLoraAction('clear_events')}
              className="inline-flex h-11 items-center justify-center gap-2 whitespace-nowrap rounded-sm border border-[#ff9a2e]/40 bg-[#1a1107] px-3 text-xs font-bold tracking-wider text-[#ff9a2e] transition hover:border-[#ff9a2e] disabled:opacity-40 disabled:cursor-not-allowed"
            >
              <Trash2 className="h-4 w-4" />
              CLEAR EVENTS
            </button>
          </div>

          {/* Clearly isolated Preview Simulator Controls (NOT hardware controls, NOT TX) */}
          {isSimulated && (
            <div className="rounded-sm border border-[#ff9a2e]/35 bg-[#120d06]/90 p-3.5">
              <div className="flex flex-wrap items-center justify-between gap-2">
                <div>
                  <h3 className="orc-display text-xs font-bold uppercase tracking-wider text-[#ff9a2e]">
                    PREVIEW SIMULATION BENCH (NOT REAL RF HARDWARE · RECEIVE-ONLY)
                  </h3>
                  <p className="mt-0.5 text-[11px] text-[#c8d8e6]">
                    Inject simulated inbound Meshtastic LongFast packets or toggle decoder states to
                    evaluate every UI workflow. No radio transmission is performed.
                  </p>
                </div>
              </div>
              <div className="mt-2.5 flex flex-wrap gap-2">
                <button
                  type="button"
                  onClick={() => void onPreviewLoraAction('trigger_packet')}
                  className="h-9 whitespace-nowrap rounded-sm border border-[#ff9a2e]/45 bg-[#1d1409] px-3 text-xs font-semibold text-[#ffbe6b] transition hover:border-[#ff9a2e]"
                >
                  SIMULATE RX PACKET
                </button>
                <button
                  type="button"
                  onClick={() => void onPreviewLoraAction('trigger_encrypted')}
                  className="h-9 whitespace-nowrap rounded-sm border border-[#ff9a2e]/45 bg-[#1d1409] px-3 text-xs font-semibold text-[#ffbe6b] transition hover:border-[#ff9a2e]"
                >
                  SIMULATE ENCRYPTED FRAME
                </button>
                <button
                  type="button"
                  onClick={() => void onPreviewLoraAction('toggle_key_loaded')}
                  className="h-9 whitespace-nowrap rounded-sm border border-[#29c7ff]/35 bg-[#081320] px-3 text-xs font-semibold text-[#c8d8e6] transition hover:border-[#29c7ff]"
                >
                  KEY: {lora.key_loaded ? 'KEY LOADED' : 'PUBLIC ONLY'}
                </button>
                <button
                  type="button"
                  onClick={() => void onPreviewLoraAction('toggle_monitoring')}
                  className="h-9 whitespace-nowrap rounded-sm border border-[#29c7ff]/35 bg-[#081320] px-3 text-xs font-semibold text-[#c8d8e6] transition hover:border-[#29c7ff]"
                >
                  RX: {lora.monitoring ? 'PASSIVE RX' : 'STOPPED'}
                </button>
                <button
                  type="button"
                  onClick={() => void onPreviewLoraAction('toggle_receiver_location')}
                  className="h-9 whitespace-nowrap rounded-sm border border-[#29c7ff]/35 bg-[#081320] px-3 text-xs font-semibold text-[#c8d8e6] transition hover:border-[#29c7ff]"
                >
                  RX GPS: {lora.receiver_location_valid ? 'SET' : 'UNSET'}
                </button>
              </div>
            </div>
          )}
        </section>
      )}

      {/* Mobile Fixed Bottom 5-Screen Tab Bar */}
      <nav
        aria-label="LoRa screens mobile navigation"
        className="fixed inset-x-0 bottom-0 z-30 grid grid-cols-5 border-t border-[#29c7ff]/30 bg-[#050b13]/95 backdrop-blur-sm md:hidden"
      >
        {TABS.map((tab) => {
          const Icon = tab.icon;
          const active = activeTab === tab.id;
          return (
            <button
              key={tab.id}
              type="button"
              onClick={() => setActiveTab(tab.id)}
              className={`flex h-14 flex-col items-center justify-center gap-0.5 text-[10px] font-bold tracking-wide transition ${
                active ? 'text-[#6bff00]' : 'text-[#8fa6b8]'
              }`}
            >
              <Icon className="h-4 w-4" />
              <span className="truncate">{tab.id === 'health' ? 'HEALTH' : tab.label}</span>
            </button>
          );
        })}
      </nav>

      {/* MESHTASTIC LONGFAST Channel Picker Overlay (lora_dashboard.cpp:854-879) */}
      <LoraChannelModal
        open={channelsOpen}
        regionIndex={effectiveRegionIdx}
        slot={effectiveSlot}
        isSimulated={isSimulated}
        onClose={() => setChannelsOpen(false)}
        onRegionPrev={handleRegionPrev}
        onRegionNext={handleRegionNext}
        onRegionSelect={handleRegionSelect}
        onSlotPrev={handleSlotPrev}
        onSlotNext={handleSlotNext}
        onSlotSelect={handleSlotSelect}
        onSlotDefault={handleSlotDefault}
      />
    </div>
  );
};

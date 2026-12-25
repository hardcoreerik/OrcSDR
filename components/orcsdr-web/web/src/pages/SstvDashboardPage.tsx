import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {
  Activity,
  AlertTriangle,
  Camera,
  CheckCircle2,
  Download,
  HardDrive,
  Image as ImageIcon,
  Radio,
  RefreshCw,
  Save,
  Settings2,
  Sliders,
  Square,
  Trash2,
  WifiOff,
} from 'lucide-react';
import {
  fetchPreviewSstvAudioComb,
  fetchSstvPreviewBmp,
  fetchSstvStatus,
} from '../services/api';
import type {
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  PreviewState,
  SstvAudioCombPayload,
  SstvDetection,
  SstvGalleryEntry,
  SstvPreviewState,
  SstvStatus,
} from '../types/orcsdr';
import { SstvFreqKeypadModal } from '../components/sstv/SstvFreqKeypadModal';
import {
  SstvAudioCombCanvas,
  SstvRfSpectrumWaterfall,
} from '../components/sstv/SstvTuneCanvases';

type SstvTab = 'receive' | 'images' | 'signal' | 'tune' | 'setup';

interface SstvDashboardPageProps {
  status: FirmwareStatus | null;
  preview: PreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.MutableRefObject<Float32Array>;
  onPreviewSstvAction: (action: string, value?: number | string | boolean) => Promise<void>;
  onNavigate: (id: DashboardId | 'dsp_lab') => void;
}

const TABS: Array<{ id: SstvTab; label: string; icon: React.ComponentType<{ className?: string }> }> = [
  { id: 'receive', label: 'RECEIVE', icon: Radio },
  { id: 'images', label: 'IMAGES', icon: ImageIcon },
  { id: 'signal', label: 'SIGNAL', icon: Activity },
  { id: 'tune', label: 'TUNE', icon: Sliders },
  { id: 'setup', label: 'SETUP', icon: Settings2 },
];

// Exact 14-mode table fallback when connected to real hardware (no /api/preview/state)
const NATIVE_MODES = [
  { ordinal: 1, name: 'ROBOT 36', vis: 8, width: 320, height: 240, line_ms: 150.0, family: 'Robot' },
  { ordinal: 2, name: 'ROBOT 72', vis: 12, width: 320, height: 240, line_ms: 300.0, family: 'Robot' },
  { ordinal: 3, name: 'MARTIN M1', vis: 44, width: 320, height: 256, line_ms: 446.4, family: 'Martin' },
  { ordinal: 4, name: 'MARTIN M2', vis: 40, width: 320, height: 256, line_ms: 226.8, family: 'Martin' },
  { ordinal: 5, name: 'SCOTTIE S1', vis: 60, width: 320, height: 256, line_ms: 428.2, family: 'Scottie' },
  { ordinal: 6, name: 'SCOTTIE S2', vis: 56, width: 320, height: 256, line_ms: 277.7, family: 'Scottie' },
  { ordinal: 7, name: 'SCOTTIE DX', vis: 76, width: 320, height: 256, line_ms: 1050.3, family: 'Scottie' },
  { ordinal: 8, name: 'PD 50', vis: 93, width: 320, height: 256, line_ms: 388.2, family: 'PD' },
  { ordinal: 9, name: 'PD 90', vis: 99, width: 320, height: 256, line_ms: 703.0, family: 'PD' },
  { ordinal: 10, name: 'PD 120', vis: 95, width: 640, height: 496, line_ms: 508.5, family: 'PD' },
  { ordinal: 11, name: 'PD 160', vis: 98, width: 512, height: 400, line_ms: 804.4, family: 'PD' },
  { ordinal: 12, name: 'PD 180', vis: 96, width: 640, height: 496, line_ms: 754.2, family: 'PD' },
  { ordinal: 13, name: 'PD 240', vis: 97, width: 640, height: 496, line_ms: 1000.0, family: 'PD' },
  { ordinal: 14, name: 'PD 290', vis: 94, width: 800, height: 616, line_ms: 937.3, family: 'PD' },
] as const;

const NATIVE_PROFILES = [
  { index: 0, name: 'HF SSTV', hz: 14_230_000, usb: true, description: '14.230 MHz USB - general amateur SSTV' },
  { index: 1, name: 'ISS SSTV', hz: 145_800_000, usb: false, description: 'ISS event only - verify current ARISS plan' },
  { index: 2, name: 'OREGON NET', hz: 145_290_000, usb: false, description: 'Salem-area SSTV repeater - confirm active net' },
  { index: 3, name: 'ISS UHF', hz: 437_550_000, usb: false, description: 'ARISS UHF SSTV when scheduled - verify before reception' },
  { index: 4, name: 'LAB 145.500', hz: 145_500_000, usb: false, description: 'Bench test: cabled Robot36 source at 145.500 MHz' },
] as const;

const NATIVE_STEPS_HZ = [10, 100, 500, 1000, 5000, 12500, 25000] as const;

function formatStepLabel(hz: number): string {
  if (hz >= 1000) {
    const khz = hz / 1000;
    return Number.isInteger(khz) ? `${khz} kHz` : `${khz.toFixed(1)} kHz`;
  }
  return `${hz} Hz`;
}

function formatUtc(epochSec?: number): string {
  if (!epochSec || epochSec <= 0) return 'NO UTC';
  const d = new Date(epochSec * 1000);
  if (Number.isNaN(d.getTime())) return 'NO UTC';
  return d.toISOString().replace('T', ' ').slice(0, 19) + 'Z';
}

function formatMhz(hz?: number): string {
  if (!hz || hz <= 0) return '---.----- MHz';
  return `${(hz / 1_000_000).toFixed(5)} MHz`;
}

function snapshotKey(meta: SstvStatus | null): string {
  if (!meta || meta.none) return 'none';
  return `${meta.serial ?? 0}:${meta.session_id ?? 0}:${meta.filename ?? ''}:${meta.preview_width ?? 0}x${meta.preview_height ?? 0}:${meta.rows ?? 0}`;
}

export const SstvDashboardPage: React.FC<SstvDashboardPageProps> = ({
  status,
  preview,
  connectionMode,
  binsRef,
  onPreviewSstvAction,
  onNavigate,
}) => {
  const [activeTab, setActiveTab] = useState<SstvTab>('receive');
  const [selectedSlot, setSelectedSlot] = useState<number>(0);
  const [keypadOpen, setKeypadOpen] = useState<boolean>(false);
  const [crispPreview, setCrispPreview] = useState<boolean>(true);
  const [busyAction, setBusyAction] = useState<string | null>(null);

  // Verified read-only firmware export state (GET /api/sstv & GET /api/sstv/preview)
  const [exportMeta, setExportMeta] = useState<SstvStatus | null>(null);
  const [exportBmpUrl, setExportBmpUrl] = useState<string | null>(null);
  const [exportBmpBytes, setExportBmpBytes] = useState<number>(0);
  const [exportError, setExportError] = useState<string | null>(null);
  const [exportPreviewError, setExportPreviewError] = useState<string | null>(null);
  const [exportLoading, setExportLoading] = useState<boolean>(false);
  const [lastExportSyncMs, setLastExportSyncMs] = useState<number>(0);

  // Preview-only 700-2700 Hz audio comb state (only polled on TUNE tab in simulated preview)
  const [audioComb, setAudioComb] = useState<SstvAudioCombPayload | null>(null);

  const exportInFlightRef = useRef<boolean>(false);
  const loadedKeyRef = useRef<string>('');
  const exportBmpUrlRef = useRef<string | null>(null);

  const isSimulated = connectionMode === 'simulated' && Boolean(preview?.sstv);
  const isHardware = connectionMode === 'hardware';
  const isDisconnected = connectionMode === 'disconnected';
  const sim: SstvPreviewState | null = isSimulated ? preview!.sstv : null;

  const replaceExportBmpUrl = useCallback((nextUrl: string | null, bytes: number) => {
    if (exportBmpUrlRef.current) {
      URL.revokeObjectURL(exportBmpUrlRef.current);
    }
    exportBmpUrlRef.current = nextUrl;
    setExportBmpUrl(nextUrl);
    setExportBmpBytes(bytes);
  }, []);

  // Always revoke ObjectURL on unmount
  useEffect(() => {
    return () => {
      if (exportBmpUrlRef.current) {
        URL.revokeObjectURL(exportBmpUrlRef.current);
        exportBmpUrlRef.current = null;
      }
    };
  }, []);

  // Single-flight verified polling of GET /api/sstv (+ conditional GET /api/sstv/preview on image change)
  const pollVerifiedSstvExport = useCallback(
    async (forcePreviewRefresh = false, externalSignal?: AbortSignal) => {
      if (exportInFlightRef.current) return;
      exportInFlightRef.current = true;
      setExportLoading(true);
      try {
        const metaRes = await fetchSstvStatus(externalSignal);
        if (externalSignal?.aborted) return;

        if (!metaRes.ok || !metaRes.data) {
          setExportError(metaRes.error ?? `HTTP ${metaRes.status}`);
          return;
        }

        setExportError(null);
        setExportMeta(metaRes.data);
        setLastExportSyncMs(Date.now());

        if (metaRes.data.none) {
          loadedKeyRef.current = 'none';
          setExportPreviewError(null);
          replaceExportBmpUrl(null, 0);
          return;
        }

        const nextKey = snapshotKey(metaRes.data);
        if (!forcePreviewRefresh && nextKey === loadedKeyRef.current && exportBmpUrlRef.current) {
          return;
        }

        const bmpRes = await fetchSstvPreviewBmp(externalSignal);
        if (externalSignal?.aborted) return;

        if (bmpRes.ok && bmpRes.blob) {
          const url = URL.createObjectURL(bmpRes.blob);
          loadedKeyRef.current = nextKey;
          setExportPreviewError(null);
          replaceExportBmpUrl(url, bmpRes.bytes);
        } else if (bmpRes.notFound) {
          loadedKeyRef.current = 'none';
          setExportPreviewError(null);
          replaceExportBmpUrl(null, 0);
        } else {
          setExportPreviewError(bmpRes.error ?? `Preview HTTP ${bmpRes.status}`);
        }
      } finally {
        exportInFlightRef.current = false;
        setExportLoading(false);
      }
    },
    [replaceExportBmpUrl],
  );

  // Conservative cadence to protect ESP32-P4 httpd max_open_sockets=5
  useEffect(() => {
    const abortCtrl = new AbortController();
    void pollVerifiedSstvExport(true, abortCtrl.signal);
    const intervalMs = isSimulated ? 1500 : 2500;
    const timer = window.setInterval(() => {
      void pollVerifiedSstvExport(false, abortCtrl.signal);
    }, intervalMs);
    return () => {
      abortCtrl.abort();
      window.clearInterval(timer);
    };
  }, [isSimulated, pollVerifiedSstvExport]);

  // Poll preview-only audio comb strictly while on TUNE tab in simulated preview
  useEffect(() => {
    if (!isSimulated || activeTab !== 'tune') {
      return;
    }
    const abortCtrl = new AbortController();
    let busy = false;
    const pull = async () => {
      if (busy) return;
      busy = true;
      try {
        const next = await fetchPreviewSstvAudioComb(abortCtrl.signal);
        if (next && !abortCtrl.signal.aborted) {
          setAudioComb(next);
        }
      } finally {
        busy = false;
      }
    };
    void pull();
    const timer = window.setInterval(() => void pull(), 450);
    return () => {
      abortCtrl.abort();
      window.clearInterval(timer);
    };
  }, [isSimulated, activeTab]);

  // Keep selectedSlot within bounds when gallery changes
  const gallery: SstvGalleryEntry[] = useMemo(() => sim?.gallery ?? [], [sim]);
  useEffect(() => {
    if (selectedSlot >= gallery.length && gallery.length > 0) {
      setSelectedSlot(0);
    }
  }, [gallery.length, selectedSlot]);

  const runSimAction = useCallback(
    async (action: string, value?: number | string | boolean) => {
      if (!isSimulated) return;
      setBusyAction(action);
      try {
        await onPreviewSstvAction(action, value);
        // Immediately sync /api/sstv export after state-mutating preview actions
        void pollVerifiedSstvExport(action === 'clear_gallery' || action === 'restore_sample_gallery');
      } finally {
        setBusyAction(null);
      }
    },
    [isSimulated, onPreviewSstvAction, pollVerifiedSstvExport],
  );

  // Derived header values (exact native sstv_dashboard.cpp semantics)
  const displayFreqHz =
    sim?.frequency_hz ??
    (exportMeta && !exportMeta.none ? exportMeta.frequency_hz : undefined) ??
    status?.frequency_hz ??
    14_230_000;

  const rtlReady = sim ? sim.receiver_ready : Boolean(status?.rtl_ready);
  const sdReady = sim ? sim.sd_ready : Boolean(exportMeta && !exportMeta.none && exportMeta.filename);

  const headerSubline = sim?.notice
    ? sim.notice
    : sim
      ? `${formatMhz(displayFreqHz)}  ${sim.metrics.state_label}`
      : exportMeta && !exportMeta.none
        ? `${formatMhz(exportMeta.frequency_hz)}  EXPORTED SNAPSHOT #${exportMeta.serial ?? 0}`
        : `${formatMhz(displayFreqHz)}  WAITING FOR EXPORTED SSTV`;

  const headlineToneClass =
    sim?.metrics.headline_tone === 'good'
      ? 'border-[#6bff42]/50 bg-[#0e2018] text-[#6bff42]'
      : sim?.metrics.headline_tone === 'warn'
        ? 'border-[#ffa400]/50 bg-[#221706] text-[#ffa400]'
        : sim?.metrics.headline_tone === 'info'
          ? 'border-[#2ccfff]/50 bg-[#0a1d28] text-[#2ccfff]'
          : 'border-[#00bfff]/55 bg-[#0b1018] text-[#8c8e8c]';

  const activeSimImageUrl = useMemo(() => {
    if (!sim) return null;
    if (sim.live_image.active) {
      return `/api/preview/sstv/image/live?rev=${sim.live_image.revision}&rows=${sim.live_image.decoded_rows}`;
    }
    if (sim.gallery.length > 0) {
      return `/api/preview/sstv/image/0?serial=${sim.gallery[0].serial}&rev=${sim.revision}`;
    }
    return null;
  }, [sim]);

  const selectedGalleryItem = gallery[selectedSlot] ?? null;
  const selectedGalleryImageUrl =
    isSimulated && selectedGalleryItem
      ? `/api/preview/sstv/image/${selectedGalleryItem.slot}?serial=${selectedGalleryItem.serial}&rev=${sim?.revision ?? 0}`
      : exportBmpUrl;

  const modesList = sim?.modes ?? NATIVE_MODES;
  const profilesList = sim?.profiles ?? NATIVE_PROFILES;
  const stepsList = sim?.steps_hz ?? NATIVE_STEPS_HZ;

  return (
    <div className="min-h-full bg-black text-white pb-20 lg:pb-6">
      <div className="mx-auto max-w-[1440px] space-y-3 px-3 py-3 sm:px-4">
        {/* ---- Native SSTV Header Bar (sstv_dashboard.cpp:250-305) ---- */}
        <header className="border border-[#00bfff]/55 bg-black">
          <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#00bfff]/55 bg-black px-3 py-2.5">
            <div className="flex min-w-0 flex-wrap items-center gap-2.5">
              <h1 className="orc-pixel text-base font-bold tracking-wider text-white sm:text-lg">
                <span className="hidden sm:inline">SSTV RECEIVER</span>
                <span className="sm:hidden">SSTV RX</span>
              </h1>
              <span className="border border-[#6bff42]/50 bg-[#0b4416] px-2 py-0.5 font-mono text-[10px] font-bold tracking-widest text-[#6bff42]">
                RECEIVE ONLY
              </span>
              {isSimulated ? (
                <span className="border border-[#ffa400]/50 bg-[#221706] px-2 py-0.5 font-mono text-[10px] font-bold tracking-wider text-[#ffa400]">
                  SIMULATED PREVIEW
                </span>
              ) : isHardware ? (
                <span className="border border-[#2ccfff]/50 bg-[#0a1d28] px-2 py-0.5 font-mono text-[10px] font-bold tracking-wider text-[#2ccfff]">
                  HARDWARE READ-ONLY EXPORT
                </span>
              ) : (
                <span className="border border-red-500/50 bg-red-950/40 px-2 py-0.5 font-mono text-[10px] font-bold tracking-wider text-red-300">
                  DISCONNECTED
                </span>
              )}
            </div>

            <div className="flex items-center gap-2 font-mono text-[11px]">
              <span
                className={`border px-2 py-0.5 font-bold ${
                  rtlReady
                    ? 'border-[#6bff42]/50 bg-[#0b4416] text-[#6bff42]'
                    : 'border-red-500/50 bg-red-950/40 text-red-300'
                }`}
              >
                {rtlReady ? 'RTL OK' : 'NO RTL'}
              </span>
              <span
                className={`border px-2 py-0.5 font-bold ${
                  sdReady
                    ? 'border-[#2ccfff]/50 bg-[#0a1d28] text-[#2ccfff]'
                    : 'border-[#ffa400]/50 bg-[#221706] text-[#ffa400]'
                }`}
              >
                {sdReady ? 'SD OK' : isHardware ? 'SD --' : 'NO SD'}
              </span>
              <button
                type="button"
                onClick={() => void pollVerifiedSstvExport(true)}
                disabled={exportLoading}
                title="Refresh verified GET /api/sstv and /api/sstv/preview"
                className="flex h-8 items-center gap-1.5 border border-[#00bfff]/55 bg-[#0e151f] px-2.5 font-mono text-[11px] font-bold text-[#2ccfff] hover:border-[#2ccfff] disabled:opacity-50"
              >
                <RefreshCw className={`h-3.5 w-3.5 ${exportLoading ? 'animate-spin' : ''}`} />
                <span className="hidden sm:inline">SYNC</span>
              </button>
            </div>
          </div>

          {/* Subline + Desktop 5-Tab Bar */}
          <div className="flex flex-wrap items-center justify-between gap-2 px-3 py-2">
            <div
              className={`font-mono text-xs font-bold tabular-nums tracking-wide ${
                sim?.notice ? 'text-[#ffa400]' : 'text-[#2ccfff]'
              }`}
            >
              {headerSubline}
            </div>

            {/* Desktop 5 native tabs */}
            <nav
              aria-label="SSTV dashboard tabs"
              className="hidden items-center gap-1.5 lg:flex"
            >
              {TABS.map((t) => {
                const Icon = t.icon;
                const active = activeTab === t.id;
                return (
                  <button
                    key={t.id}
                    type="button"
                    onClick={() => setActiveTab(t.id)}
                    className={`flex h-9 items-center gap-1.5 whitespace-nowrap border px-3 font-mono text-xs font-bold tracking-wider transition-colors ${
                      active
                        ? 'border-[#6bff42] bg-[#0b4416] text-[#6bff42]'
                        : 'border-[#00bfff]/55 bg-black text-[#8c8e8c] hover:border-[#2ccfff] hover:text-white'
                    }`}
                  >
                    <Icon className="h-3.5 w-3.5 shrink-0" />
                    <span>{t.label}</span>
                    {t.id === 'images' && gallery.length > 0 && (
                      <span className="ml-0.5 text-[10px] opacity-80">({gallery.length})</span>
                    )}
                  </button>
                );
              })}
            </nav>
          </div>
        </header>

        {/* ---- Error / Disconnection / Hardware Capability Banners ---- */}
        {(exportError || exportPreviewError || isDisconnected) && (
          <div className="flex flex-wrap items-center justify-between gap-2 border border-[#ffa400]/60 bg-[#221706] px-3 py-2 font-mono text-xs text-[#ffa400]">
            <div className="flex items-center gap-2">
              {isDisconnected ? (
                <WifiOff className="h-4 w-4 shrink-0" />
              ) : (
                <AlertTriangle className="h-4 w-4 shrink-0" />
              )}
              <span>
                {isDisconnected
                  ? 'Receiver disconnected — SSTV polling will resume automatically once reachable.'
                  : exportError
                    ? `GET /api/sstv error: ${exportError}`
                    : `GET /api/sstv/preview error: ${exportPreviewError}`}
              </span>
            </div>
            <button
              type="button"
              onClick={() => void pollVerifiedSstvExport(true)}
              className="border border-[#ffa400]/60 bg-black px-2.5 py-1 font-mono text-[11px] font-bold text-[#ffa400] hover:bg-[#332209]"
            >
              RETRY
            </button>
          </div>
        )}

        {isHardware && (
          <div className="border border-[#2ccfff]/35 bg-[#08131b] px-3 py-2 font-mono text-[11px] text-[#b9e8ff]">
            <span className="font-bold text-[#2ccfff]">FIRMWARE CONTRACT:</span> Connected to
            verified read-only <code className="text-white">GET /api/sstv</code> &amp;{' '}
            <code className="text-white">GET /api/sstv/preview</code> (newest finished 64-px BMP
            only). Firmware does not yet expose <code className="text-white">open=sstv</code>,
            in-progress live scanlines, or SSTV tune/setup POST routes — preview-only controls are
            disabled to avoid leaving SSTV mode on the device.
          </div>
        )}

        {/* ==================== TAB 1: RECEIVE ==================== */}
        {activeTab === 'receive' && (
          <section className="grid grid-cols-1 gap-3 lg:grid-cols-12">
            {/* Main Picture Canvas (Left 8 cols on desktop) */}
            <div className="flex flex-col border border-[#00bfff]/55 bg-black lg:col-span-8">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#00bfff]/55 bg-black px-3 py-2">
                <div className="flex items-center gap-2 font-mono text-xs">
                  <span className="font-bold text-white">
                    {sim?.live_image.active
                      ? `LIVE DECODE · ${sim.live_image.mode_name}`
                      : isSimulated && gallery[0]
                        ? `LATEST PICTURE · ${gallery[0].mode_name} (SIM)`
                        : exportMeta && !exportMeta.none
                          ? `EXPORTED SNAPSHOT · ${exportMeta.mode ?? 'SSTV'}`
                          : 'LIVE PICTURE VIEWPORT'}
                  </span>
                  {sim?.live_image.active && (
                    <span className="border border-[#6bff42]/60 bg-[#0b4416] px-1.5 py-0.5 text-[10px] font-bold tabular-nums text-[#6bff42]">
                      ROW {sim.live_image.decoded_rows}/{sim.live_image.height}
                    </span>
                  )}
                </div>

                <div className="flex items-center gap-2 font-mono text-[11px]">
                  <button
                    type="button"
                    onClick={() => setCrispPreview((v) => !v)}
                    className="border border-[#00bfff]/55 bg-[#0e151f] px-2 py-0.5 text-[10px] text-[#8c8e8c] hover:border-[#2ccfff] hover:text-white"
                  >
                    SCALE: {crispPreview ? 'CRISP' : 'SMOOTH'}
                  </button>
                </div>
              </div>

              {/* #000000 matte container preserving exact aspect ratio */}
              <div className="relative flex min-h-[280px] flex-1 items-center justify-center bg-black p-3 sm:min-h-[380px] lg:min-h-[440px]">
                {isSimulated && activeSimImageUrl ? (
                  <div className="relative flex max-h-[460px] w-full flex-col items-center justify-center">
                    <img
                      src={activeSimImageUrl}
                      alt={
                        sim?.live_image.active
                          ? `Simulated live SSTV decode ${sim.live_image.mode_name}`
                          : `Simulated SSTV image ${gallery[0]?.mode_name ?? ''}`
                      }
                      style={{ imageRendering: crispPreview ? 'pixelated' : 'auto' }}
                      className="max-h-[420px] w-auto max-w-full border border-[#00bfff]/55 bg-black object-contain"
                    />
                    {sim?.live_image.start_unknown && (
                      <div className="mt-2 border border-[#ffa400]/60 bg-[#221706] px-2.5 py-1 font-mono text-[11px] font-bold text-[#ffa400]">
                        JOINED IN PROGRESS - START ROW UNKNOWN
                      </div>
                    )}
                    {sim?.live_image.active && (
                      <div className="mt-2 w-full max-w-md">
                        <div className="h-1.5 w-full bg-[#182430]">
                          <div
                            className="h-full bg-[#6bff42] transition-all duration-200"
                            style={{
                              width: `${Math.min(
                                100,
                                Math.round(
                                  (sim.live_image.decoded_rows / Math.max(1, sim.live_image.height)) *
                                    100,
                                ),
                              )}%`,
                            }}
                          />
                        </div>
                      </div>
                    )}
                  </div>
                ) : exportMeta && !exportMeta.none && exportBmpUrl ? (
                  <div className="flex w-full flex-col items-center justify-center gap-2">
                    <img
                      src={exportBmpUrl}
                      alt={`Exported SSTV preview ${exportMeta.mode ?? ''}`}
                      style={{ imageRendering: crispPreview ? 'pixelated' : 'auto' }}
                      className="h-auto max-h-[380px] w-[280px] sm:w-[360px] border border-[#00bfff]/55 bg-black object-contain"
                    />
                    <div className="font-mono text-[11px] text-[#8c8e8c]">
                      64×{exportMeta.preview_height ?? '?'} hardware BMP preview ({exportBmpBytes}{' '}
                      bytes) · native {exportMeta.width}×{exportMeta.height}
                    </div>
                  </div>
                ) : (
                  <div className="flex max-w-md flex-col items-center justify-center gap-2 text-center font-mono">
                    <Radio className="h-8 w-8 text-[#23303d]" />
                    <div className="text-sm font-bold text-white">
                      {isHardware
                        ? 'NO FINISHED SSTV SNAPSHOT YET'
                        : 'WAITING FOR SSTV TRANSMISSION'}
                    </div>
                    <p className="text-xs text-[#8c8e8c]">
                      {isHardware
                        ? 'GET /api/sstv returned {"none":true}. Firmware exports the newest completed or partial picture only after reception finishes (sstv_app.cpp:export_service).'
                        : 'Gallery is empty. Start a simulated SSTV transmission or restore the sample gallery to inspect live scanlines and BMP export.'}
                    </p>
                  </div>
                )}
              </div>

              {/* Native Receive Action Row */}
              <div className="flex flex-wrap items-center justify-between gap-2 border-t border-[#00bfff]/55 bg-black px-3 py-2.5">
                <div className="flex flex-wrap items-center gap-2">
                  {sim?.live_image.active ? (
                    <>
                      <button
                        type="button"
                        disabled={!isSimulated || busyAction !== null}
                        onClick={() => void runSimAction('save_image', -1)}
                        className="flex h-10 items-center gap-1.5 whitespace-nowrap border border-[#6bff42]/60 bg-[#0b4416] px-3 font-mono text-xs font-bold text-[#6bff42] hover:bg-[#16382c] disabled:opacity-40"
                      >
                        <Camera className="h-3.5 w-3.5" />
                        CAPTURE IMAGE
                      </button>
                      <button
                        type="button"
                        disabled={!isSimulated || busyAction !== null}
                        onClick={() => void runSimAction('abort_rx')}
                        className="flex h-10 items-center gap-1.5 whitespace-nowrap border border-[#ffa400]/60 bg-[#221706] px-3 font-mono text-xs font-bold text-[#ffa400] hover:bg-[#332209] disabled:opacity-40"
                      >
                        <Square className="h-3.5 w-3.5" />
                        ABORT
                      </button>
                    </>
                  ) : (
                    <button
                      type="button"
                      disabled={!isSimulated || gallery.length === 0 || busyAction !== null}
                      onClick={() => void runSimAction('save_image', 0)}
                      title={
                        isHardware
                          ? 'API Pending: firmware does not expose SD save over HTTP'
                          : 'Save newest gallery picture to simulated SD'
                      }
                      className="flex h-10 items-center gap-1.5 whitespace-nowrap border border-[#2ccfff]/50 bg-[#0a1d28] px-3 font-mono text-xs font-bold text-[#2ccfff] hover:bg-[#102c3d] disabled:cursor-not-allowed disabled:border-[#00bfff]/55 disabled:bg-black disabled:text-[#555c66]"
                    >
                      <Save className="h-3.5 w-3.5" />
                      SAVE IMAGE {isHardware && '(API PENDING)'}
                    </button>
                  )}

                  {exportBmpUrl && exportMeta && !exportMeta.none && (
                    <a
                      href={exportBmpUrl}
                      download={exportMeta.filename || `sstv_${exportMeta.serial ?? 0}_preview.bmp`}
                      className="flex h-10 items-center gap-1.5 whitespace-nowrap border border-[#00bfff]/55 bg-black px-3 font-mono text-xs font-bold text-white hover:border-[#2ccfff] hover:text-[#2ccfff]"
                    >
                      <Download className="h-3.5 w-3.5" />
                      EXPORT BMP
                    </a>
                  )}
                </div>

                {/* Preview-only simulation triggers */}
                {isSimulated && (
                  <div className="flex flex-wrap items-center gap-1.5 border border-dashed border-[#ffa400]/45 bg-[#161005] px-2 py-1">
                    <span className="font-mono text-[10px] font-bold text-[#ffa400]">SIM RX:</span>
                    <button
                      type="button"
                      disabled={busyAction !== null}
                      onClick={() => void runSimAction('start_sim_rx', 1)}
                      className="h-8 whitespace-nowrap border border-[#00bfff]/55 bg-black px-2 font-mono text-[11px] font-bold text-white hover:border-[#2ccfff] hover:text-[#2ccfff]"
                    >
                      ROBOT 36
                    </button>
                    <button
                      type="button"
                      disabled={busyAction !== null}
                      onClick={() => void runSimAction('start_sim_rx', 10)}
                      className="h-8 whitespace-nowrap border border-[#00bfff]/55 bg-black px-2 font-mono text-[11px] font-bold text-white hover:border-[#2ccfff] hover:text-[#2ccfff]"
                    >
                      PD 120
                    </button>
                    <button
                      type="button"
                      disabled={busyAction !== null}
                      onClick={() => void runSimAction('start_sim_sync_rx', 5)}
                      className="h-8 whitespace-nowrap border border-[#00bfff]/55 bg-black px-2 font-mono text-[11px] font-bold text-[#ffa400] hover:border-[#ffa400]"
                    >
                      SYNC-ONLY
                    </button>
                  </div>
                )}
              </div>
            </div>

            {/* Right Status & Verified Export Rail (4 cols on desktop) */}
            <div className="flex flex-col gap-3 lg:col-span-4">
              {/* Native Headline Status Box */}
              <div className="border border-[#00bfff]/55 bg-black p-3">
                <div className="mb-2 font-mono text-[10px] font-bold tracking-widest text-[#8c8e8c]">
                  DECODER STATUS
                </div>
                <div className={`border px-2.5 py-2 font-mono text-xs font-bold ${headlineToneClass}`}>
                  {sim
                    ? sim.metrics.headline
                    : exportMeta && !exportMeta.none
                      ? `${exportMeta.mode ?? 'SSTV'} - ${exportMeta.partial ? 'PARTIAL' : 'COMPLETE'}`
                      : 'WAITING FOR SSTV'}
                </div>

                <dl className="mt-3 grid grid-cols-2 gap-x-3 gap-y-2 font-mono text-xs tabular-nums">
                  <div>
                    <dt className="text-[10px] text-[#8c8e8c]">MODE</dt>
                    <dd className="font-bold text-white">
                      {sim?.live_image.active
                        ? sim.live_image.mode_name
                        : sim?.gallery[0]?.mode_name ??
                          (exportMeta && !exportMeta.none ? exportMeta.mode : '--')}
                    </dd>
                  </div>
                  <div>
                    <dt className="text-[10px] text-[#8c8e8c]">DIMENSIONS</dt>
                    <dd className="font-bold text-white">
                      {sim?.live_image.active
                        ? `${sim.live_image.width}×${sim.live_image.height}`
                        : exportMeta && !exportMeta.none
                          ? `${exportMeta.width}×${exportMeta.height}`
                          : '--'}
                    </dd>
                  </div>
                  <div>
                    <dt className="text-[10px] text-[#8c8e8c]">IDENTIFICATION</dt>
                    <dd className="font-bold text-[#2ccfff]">
                      {sim?.live_image.active
                        ? sim.metrics.identification.toUpperCase()
                        : exportMeta && !exportMeta.none
                          ? exportMeta.identification || '--'
                          : '--'}
                    </dd>
                  </div>
                  <div>
                    <dt className="text-[10px] text-[#8c8e8c]">VIS CODE</dt>
                    <dd className="font-bold text-white">
                      {sim?.live_image.active
                        ? sim.metrics.vis || 'NONE'
                        : exportMeta && !exportMeta.none
                          ? exportMeta.vis_code || 'NONE'
                          : '--'}
                    </dd>
                  </div>
                  <div>
                    <dt className="text-[10px] text-[#8c8e8c]">SYNC LOCK / MISS</dt>
                    <dd className="font-bold text-white">
                      {sim?.live_image.active
                        ? `${sim.metrics.session_sync_locked} / ${sim.metrics.session_sync_missed}`
                        : exportMeta && !exportMeta.none
                          ? `${exportMeta.sync_locked ?? 0} / ${exportMeta.sync_missed ?? 0}`
                          : '0 / 0'}
                    </dd>
                  </div>
                  <div>
                    <dt className="text-[10px] text-[#8c8e8c]">AUDIO / TONE</dt>
                    <dd className="font-bold text-[#6bff42]">
                      {sim ? `${sim.metrics.tone_hz} Hz (${sim.metrics.audio_peak.toFixed(2)})` : 'API PENDING'}
                    </dd>
                  </div>
                </dl>
              </div>

              {/* Verified GET /api/sstv & GET /api/sstv/preview Firmware Export Card */}
              <div className="border border-[#2ccfff]/40 bg-black p-3">
                <div className="flex items-center justify-between gap-2">
                  <span className="font-mono text-[10px] font-bold tracking-widest text-[#2ccfff]">
                    VERIFIED FIRMWARE EXPORT · /api/sstv
                  </span>
                  <span className="font-mono text-[10px] tabular-nums text-[#8c8e8c]">
                    {lastExportSyncMs > 0 ? new Date(lastExportSyncMs).toLocaleTimeString() : '--'}
                  </span>
                </div>

                {exportMeta && !exportMeta.none ? (
                  <div className="mt-2.5 flex items-start gap-3">
                    <div className="flex h-20 w-24 shrink-0 items-center justify-center border border-[#00bfff]/55 bg-black p-1">
                      {exportBmpUrl ? (
                        <img
                          src={exportBmpUrl}
                          alt="64-px /api/sstv/preview BMP"
                          style={{ imageRendering: 'pixelated' }}
                          className="max-h-full max-w-full object-contain"
                        />
                      ) : (
                        <span className="font-mono text-[10px] text-[#8c8e8c]">NO BMP</span>
                      )}
                    </div>
                    <div className="min-w-0 flex-1 space-y-1 font-mono text-[11px] tabular-nums">
                      <div className="truncate font-bold text-white">
                        #{exportMeta.serial} · {exportMeta.mode} ({exportMeta.rows}/{exportMeta.height})
                      </div>
                      <div className="text-[#2ccfff]">
                        {exportMeta.identification} · {exportMeta.end}
                      </div>
                      <div className="text-[#8c8e8c]">
                        BMP {exportMeta.preview_width}×{exportMeta.preview_height} ({exportBmpBytes} B)
                      </div>
                      <div className="truncate text-[#8c8e8c]">
                        {exportMeta.filename || 'Not yet written to SD'}
                      </div>
                    </div>
                  </div>
                ) : (
                  <div className="mt-2.5 border border-[#00bfff]/55 bg-black px-2.5 py-2 font-mono text-[11px] text-[#8c8e8c]">
                    <code>/api/sstv</code> = <code>&#123;&quot;none&quot;:true&#125;</code> ·{' '}
                    <code>/api/sstv/preview</code> = <code>404</code>.
                  </div>
                )}

                <p className="mt-2 font-mono text-[10px] leading-relaxed text-[#8c8e8c]">
                  Mirrors <code>sstv_app.cpp:export_service()</code>: only the newest{' '}
                  <strong className="text-white">finished</strong> gallery capture is published to{' '}
                  <code>/api/sstv</code> &amp; <code>/api/sstv/preview</code>. In-progress live
                  scanlines do not overwrite the exported snapshot until completed, captured, or
                  aborted.
                </p>
              </div>
            </div>
          </section>
        )}

        {/* ==================== TAB 2: IMAGES ==================== */}
        {activeTab === 'images' && (
          <section className="grid grid-cols-1 gap-3 lg:grid-cols-12">
            {/* Selected Image Stage */}
            <div className="flex flex-col border border-[#00bfff]/55 bg-black lg:col-span-7">
              <div className="flex flex-wrap items-center justify-between gap-2 border-b border-[#00bfff]/55 bg-black px-3 py-2 font-mono text-xs">
                <span className="font-bold text-white">
                  {selectedGalleryItem
                    ? `SLOT #${selectedGalleryItem.slot + 1} · ${selectedGalleryItem.mode_name} (SERIAL #${selectedGalleryItem.serial})`
                    : exportMeta && !exportMeta.none
                      ? `EXPORTED IMAGE #${exportMeta.serial} · ${exportMeta.mode}`
                      : 'GALLERY VIEWER (EMPTY)'}
                </span>
                <span className="text-[11px] text-[#8c8e8c]">
                  {isSimulated ? `${gallery.length}/4 RAM SLOTS (SIM)` : '1 EXPORT SLOT (HARDWARE)'}
                </span>
              </div>

              <div className="flex min-h-[260px] flex-1 items-center justify-center bg-black p-3 sm:min-h-[360px]">
                {selectedGalleryImageUrl && (selectedGalleryItem || (exportMeta && !exportMeta.none)) ? (
                  <img
                    src={selectedGalleryImageUrl}
                    alt="Selected SSTV gallery picture"
                    style={{ imageRendering: crispPreview ? 'pixelated' : 'auto' }}
                    className="max-h-[400px] w-auto max-w-full border border-[#00bfff]/55 bg-black object-contain"
                  />
                ) : (
                  <div className="text-center font-mono text-xs text-[#8c8e8c]">
                    NO SAVED PICTURES IN RAM GALLERY
                  </div>
                )}
              </div>

              {/* Gallery Action Bar */}
              <div className="flex flex-wrap items-center justify-between gap-2 border-t border-[#00bfff]/55 bg-black px-3 py-2.5">
                <div className="flex flex-wrap items-center gap-2">
                  <button
                    type="button"
                    disabled={!isSimulated || !selectedGalleryItem || busyAction !== null}
                    onClick={() =>
                      selectedGalleryItem && void runSimAction('save_image', selectedGalleryItem.slot)
                    }
                    className="flex h-10 items-center gap-1.5 whitespace-nowrap border border-[#6bff42]/50 bg-[#0b4416] px-3 font-mono text-xs font-bold text-[#6bff42] hover:bg-[#16382c] disabled:cursor-not-allowed disabled:border-[#00bfff]/55 disabled:bg-black disabled:text-[#555c66]"
                  >
                    <HardDrive className="h-3.5 w-3.5" />
                    SAVE TO SD {isHardware && '(API PENDING)'}
                  </button>
                  <button
                    type="button"
                    disabled={!isSimulated || gallery.length === 0 || busyAction !== null}
                    onClick={() => void runSimAction('clear_gallery')}
                    className="flex h-10 items-center gap-1.5 whitespace-nowrap border border-red-500/50 bg-red-950/30 px-3 font-mono text-xs font-bold text-red-300 hover:bg-red-950/50 disabled:cursor-not-allowed disabled:border-[#00bfff]/55 disabled:bg-black disabled:text-[#555c66]"
                  >
                    <Trash2 className="h-3.5 w-3.5" />
                    CLEAR LIST
                  </button>
                </div>

                {isSimulated && (
                  <button
                    type="button"
                    disabled={busyAction !== null}
                    onClick={() => void runSimAction('restore_sample_gallery')}
                    className="h-9 whitespace-nowrap border border-dashed border-[#ffa400]/50 bg-[#161005] px-2.5 font-mono text-[11px] font-bold text-[#ffa400] hover:bg-[#241a08]"
                  >
                    RESTORE SAMPLE GALLERY
                  </button>
                )}
              </div>
            </div>

            {/* 4-Slot List & Full Metadata Inspector */}
            <div className="flex flex-col gap-3 lg:col-span-5">
              {/* Slot selector (up to 4 RAM images per sstv_dashboard.cpp:318) */}
              <div className="border border-[#00bfff]/55 bg-black p-3">
                <div className="mb-2 font-mono text-[10px] font-bold tracking-widest text-[#8c8e8c]">
                  RECENT CAPTURES (NEWEST FIRST · MAX 4 IN RAM)
                </div>
                {isSimulated ? (
                  gallery.length > 0 ? (
                    <div className="space-y-2">
                      {gallery.map((item) => {
                        const isSel = item.slot === selectedSlot;
                        return (
                          <button
                            key={`${item.serial}-${item.slot}`}
                            type="button"
                            onClick={() => setSelectedSlot(item.slot)}
                            className={`flex w-full items-center gap-3 border p-2 text-left font-mono transition-colors ${
                              isSel
                                ? 'border-[#6bff42] bg-[#0b4416]'
                                : 'border-[#00bfff]/55 bg-black hover:border-[#2ccfff]'
                            }`}
                          >
                            <img
                              src={`/api/preview/sstv/image/${item.slot}?serial=${item.serial}&rev=${sim?.revision ?? 0}`}
                              alt={item.mode_name}
                              className="h-12 w-16 shrink-0 border border-[#00bfff]/55 bg-black object-contain"
                            />
                            <div className="min-w-0 flex-1">
                              <div className="flex items-center justify-between gap-2">
                                <span className="truncate text-xs font-bold text-white">
                                  #{item.serial} · {item.mode_name}
                                </span>
                                <span
                                  className={`shrink-0 text-[10px] font-bold ${
                                    item.partial ? 'text-[#ffa400]' : 'text-[#6bff42]'
                                  }`}
                                >
                                  {item.completeness_label}
                                </span>
                              </div>
                              <div className="mt-0.5 truncate text-[11px] text-[#2ccfff]">
                                {item.identification_label} · {formatMhz(item.frequency_hz)}
                              </div>
                              <div className="mt-0.5 flex items-center justify-between text-[10px] text-[#8c8e8c]">
                                <span className="truncate">{item.save_label}</span>
                                <span>{item.end_label}</span>
                              </div>
                            </div>
                          </button>
                        );
                      })}
                    </div>
                  ) : (
                    <div className="border border-[#00bfff]/55 bg-black p-3 font-mono text-xs text-[#8c8e8c]">
                      Gallery cleared. <code>GET /api/sstv</code> now reports{' '}
                      <code>&#123;&quot;none&quot;:true&#125;</code> and{' '}
                      <code>GET /api/sstv/preview</code> returns <code>404</code>.
                    </div>
                  )
                ) : exportMeta && !exportMeta.none ? (
                  <div className="border border-[#6bff42]/60 bg-[#0b4416] p-2.5 font-mono text-xs">
                    <div className="font-bold text-white">
                      #{exportMeta.serial} · {exportMeta.mode} (LATEST HARDWARE EXPORT)
                    </div>
                    <div className="mt-1 text-[11px] text-[#2ccfff]">
                      {exportMeta.identification} · {formatMhz(exportMeta.frequency_hz)}
                    </div>
                    <div className="mt-1 text-[10px] text-[#8c8e8c]">
                      Slots #2–#4 require a future firmware gallery-list endpoint.
                    </div>
                  </div>
                ) : (
                  <div className="border border-[#00bfff]/55 bg-black p-3 font-mono text-xs text-[#8c8e8c]">
                    No exported SSTV image on hardware yet.
                  </div>
                )}
              </div>

              {/* Metadata Details Table */}
              <div className="border border-[#00bfff]/55 bg-black p-3">
                <div className="mb-2 font-mono text-[10px] font-bold tracking-widest text-[#8c8e8c]">
                  IMAGE METADATA
                </div>
                {selectedGalleryItem ? (
                  <dl className="grid grid-cols-2 gap-x-3 gap-y-2 font-mono text-[11px] tabular-nums">
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">MODE / SIZE</dt>
                      <dd className="font-bold text-white">
                        {selectedGalleryItem.mode_name} ({selectedGalleryItem.width}×
                        {selectedGalleryItem.height})
                      </dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">COMPLETENESS</dt>
                      <dd
                        className={`font-bold ${
                          selectedGalleryItem.partial ? 'text-[#ffa400]' : 'text-[#6bff42]'
                        }`}
                      >
                        {selectedGalleryItem.completeness_label}
                      </dd>
                    </div>
                    <div className="col-span-2">
                      <dt className="text-[10px] text-[#8c8e8c]">FRAME ORIGIN</dt>
                      <dd
                        className={`font-bold ${
                          selectedGalleryItem.start_unknown ? 'text-[#ffa400]' : 'text-white'
                        }`}
                      >
                        {selectedGalleryItem.origin_label}
                      </dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">IDENTIFICATION</dt>
                      <dd className="font-bold text-[#2ccfff]">
                        {selectedGalleryItem.identification_label}
                      </dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">END REASON</dt>
                      <dd className="font-bold text-white">{selectedGalleryItem.end_label}</dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">FREQUENCY</dt>
                      <dd className="font-bold text-white">
                        {formatMhz(selectedGalleryItem.frequency_hz)}
                      </dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">SYNC LOCK / MISS</dt>
                      <dd className="font-bold text-white">
                        {selectedGalleryItem.sync_locked} / {selectedGalleryItem.sync_missed}
                      </dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">UTC CAPTURE</dt>
                      <dd className="text-white">{formatUtc(selectedGalleryItem.utc_epoch)}</dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">SD ARCHIVE</dt>
                      <dd className="font-bold text-[#6bff42]">{selectedGalleryItem.save_label}</dd>
                    </div>
                    <div className="col-span-2">
                      <dt className="text-[10px] text-[#8c8e8c]">FILENAME</dt>
                      <dd className="truncate text-white">
                        {selectedGalleryItem.filename || '--'}
                      </dd>
                    </div>
                  </dl>
                ) : exportMeta && !exportMeta.none ? (
                  <dl className="grid grid-cols-2 gap-x-3 gap-y-2 font-mono text-[11px] tabular-nums">
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">MODE / SIZE</dt>
                      <dd className="font-bold text-white">
                        {exportMeta.mode} ({exportMeta.width}×{exportMeta.height})
                      </dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">ROWS / PARTIAL</dt>
                      <dd className="font-bold text-white">
                        {exportMeta.rows}/{exportMeta.height}{' '}
                        {exportMeta.partial ? '(PARTIAL)' : '(COMPLETE)'}
                      </dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">IDENTIFICATION</dt>
                      <dd className="font-bold text-[#2ccfff]">{exportMeta.identification}</dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">END</dt>
                      <dd className="font-bold text-white">{exportMeta.end}</dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">FREQUENCY</dt>
                      <dd className="font-bold text-white">{formatMhz(exportMeta.frequency_hz)}</dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">SYNC LOCK / MISS</dt>
                      <dd className="font-bold text-white">
                        {exportMeta.sync_locked ?? 0} / {exportMeta.sync_missed ?? 0}
                      </dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">UTC</dt>
                      <dd className="text-white">{formatUtc(exportMeta.utc_epoch)}</dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">FILENAME</dt>
                      <dd className="truncate text-white">{exportMeta.filename || '--'}</dd>
                    </div>
                  </dl>
                ) : (
                  <div className="font-mono text-xs text-[#8c8e8c]">No metadata selected.</div>
                )}
              </div>
            </div>
          </section>
        )}

        {/* ==================== TAB 3: SIGNAL ==================== */}
        {activeTab === 'signal' && (
          <section className="grid grid-cols-1 gap-3 md:grid-cols-2">
            {/* Card 1: Audio & Tone */}
            <div className="border border-[#00bfff]/55 bg-black p-3">
              <div className="mb-2 flex items-center justify-between">
                <span className="font-mono text-xs font-bold tracking-wider text-[#2ccfff]">
                  AUDIO &amp; TONE TELEMETRY
                </span>
                <span className="font-mono text-[10px] text-[#8c8e8c]">
                  {isSimulated ? 'SIMULATED' : 'API PENDING'}
                </span>
              </div>
              {sim ? (
                <div className="space-y-3 font-mono text-xs tabular-nums">
                  <div className="grid grid-cols-2 gap-3">
                    <div className="border border-[#00bfff]/55 bg-black p-2.5">
                      <div className="text-[10px] text-[#8c8e8c]">INSTANT TONE</div>
                      <div className="mt-1 text-xl font-bold text-[#6bff42]">
                        {sim.metrics.tone_hz} Hz
                      </div>
                    </div>
                    <div className="border border-[#00bfff]/55 bg-black p-2.5">
                      <div className="text-[10px] text-[#8c8e8c]">RF LEVEL</div>
                      <div className="mt-1 text-xl font-bold text-[#2ccfff]">
                        {sim.rf_dbfs.toFixed(1)} dBFS
                      </div>
                    </div>
                  </div>
                  <div>
                    <div className="mb-1 flex justify-between text-[11px]">
                      <span className="text-[#8c8e8c]">AUDIO PEAK</span>
                      <span className="font-bold text-white">
                        {Math.round(sim.metrics.audio_peak * 100)}% ({sim.metrics.audio_peak.toFixed(2)})
                      </span>
                    </div>
                    <div className="h-2.5 w-full border border-[#00bfff]/55 bg-black">
                      <div
                        className={`h-full transition-all duration-200 ${
                          sim.metrics.audio_peak > 0.85
                            ? 'bg-[#ffa400]'
                            : sim.metrics.audio_peak > 0.2
                              ? 'bg-[#6bff42]'
                              : 'bg-[#2ccfff]'
                        }`}
                        style={{ width: `${Math.min(100, Math.round(sim.metrics.audio_peak * 100))}%` }}
                      />
                    </div>
                  </div>
                  <dl className="grid grid-cols-3 gap-2 border-t border-[#00bfff]/55 pt-2 text-[11px]">
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">AUDIO GAPS</dt>
                      <dd className="font-bold text-white">{sim.metrics.audio_gaps}</dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">OVERRUNS</dt>
                      <dd className="font-bold text-white">{sim.metrics.audio_overruns}</dd>
                    </div>
                    <div>
                      <dt className="text-[10px] text-[#8c8e8c]">STREAMING</dt>
                      <dd className="font-bold text-[#6bff42]">{sim.streaming ? 'YES' : 'NO'}</dd>
                    </div>
                  </dl>
                </div>
              ) : (
                <div className="border border-[#00bfff]/55 bg-black p-3 font-mono text-xs text-[#8c8e8c]">
                  Real-time audio tone, peak, and overrun counters are not yet published by{' '}
                  <code>GET /api/sstv</code>. General RF level from <code>/api/status</code>:{' '}
                  <span className="font-bold text-white">
                    {typeof status?.signal_dbfs === 'number' ? `${status.signal_dbfs.toFixed(1)} dBFS` : '--'}
                  </span>
                  .
                </div>
              )}
            </div>

            {/* Card 2: Sync & Line Timing */}
            <div className="border border-[#00bfff]/55 bg-black p-3">
              <div className="mb-2 flex items-center justify-between">
                <span className="font-mono text-xs font-bold tracking-wider text-[#ffa400]">
                  SYNC &amp; LINE TIMING
                </span>
                <span className="font-mono text-[10px] text-[#8c8e8c]">
                  {isSimulated ? 'SIMULATED' : 'PARTIAL VIA /api/sstv'}
                </span>
              </div>
              <dl className="grid grid-cols-2 gap-x-3 gap-y-2.5 font-mono text-xs tabular-nums sm:grid-cols-3">
                <div className="border border-[#00bfff]/55 bg-black p-2">
                  <dt className="text-[10px] text-[#8c8e8c]">SYNC TONE</dt>
                  <dd className="mt-0.5 font-bold text-white">
                    {sim ? `${sim.metrics.sync_tone_hz} Hz` : '--'}
                  </dd>
                </div>
                <div className="border border-[#00bfff]/55 bg-black p-2">
                  <dt className="text-[10px] text-[#8c8e8c]">SYNC PULSE</dt>
                  <dd className="mt-0.5 font-bold text-white">
                    {sim ? `${sim.metrics.sync_pulse_ms.toFixed(1)} ms` : '--'}
                  </dd>
                </div>
                <div className="border border-[#00bfff]/55 bg-black p-2">
                  <dt className="text-[10px] text-[#8c8e8c]">LINE INTERVAL</dt>
                  <dd className="mt-0.5 font-bold text-white">
                    {sim ? `${sim.metrics.sync_interval_ms.toFixed(1)} ms` : '--'}
                  </dd>
                </div>
                <div className="border border-[#00bfff]/55 bg-black p-2">
                  <dt className="text-[10px] text-[#8c8e8c]">LINE ERROR</dt>
                  <dd className="mt-0.5 font-bold text-[#2ccfff]">
                    {sim ? `${sim.metrics.line_error_ms >= 0 ? '+' : ''}${sim.metrics.line_error_ms.toFixed(1)} ms` : '--'}
                  </dd>
                </div>
                <div className="border border-[#00bfff]/55 bg-black p-2">
                  <dt className="text-[10px] text-[#8c8e8c]">LOCKED / MISSED</dt>
                  <dd className="mt-0.5 font-bold text-[#6bff42]">
                    {sim
                      ? `${sim.metrics.session_sync_locked} / ${sim.metrics.session_sync_missed}`
                      : exportMeta && !exportMeta.none
                        ? `${exportMeta.sync_locked ?? 0} / ${exportMeta.sync_missed ?? 0}`
                        : '--'}
                  </dd>
                </div>
                <div className="border border-[#00bfff]/55 bg-black p-2">
                  <dt className="text-[10px] text-[#8c8e8c]">GOOD / BAD VIS</dt>
                  <dd className="mt-0.5 font-bold text-white">
                    {sim
                      ? `${sim.metrics.good_vis} / ${sim.metrics.bad_vis}`
                      : exportMeta && !exportMeta.none
                        ? `VIS ${exportMeta.vis_code ?? 0}`
                        : '--'}
                  </dd>
                </div>
              </dl>
            </div>

            {/* Card 3: Mode Candidates */}
            <div className="border border-[#00bfff]/55 bg-black p-3">
              <div className="mb-2 flex items-center justify-between">
                <span className="font-mono text-xs font-bold tracking-wider text-[#6bff42]">
                  MODE CANDIDATES &amp; VIS
                </span>
                <span className="font-mono text-[10px] text-[#8c8e8c]">
                  {sim?.metrics.state_label ?? 'EXPORT ONLY'}
                </span>
              </div>
              {sim && sim.metrics.candidates.length > 0 ? (
                <div className="space-y-2.5 font-mono text-xs tabular-nums">
                  {sim.metrics.candidates.map((c, idx) => (
                    <div key={c.mode_name}>
                      <div className="mb-1 flex items-center justify-between">
                        <span className={idx === 0 ? 'font-bold text-[#6bff42]' : 'text-white'}>
                          {c.mode_name}
                        </span>
                        <span className="text-[#8c8e8c]">{c.score}%</span>
                      </div>
                      <div className="h-2 w-full bg-black border border-[#00bfff]/55">
                        <div
                          className={idx === 0 ? 'h-full bg-[#6bff42]' : 'h-full bg-[#2ccfff]/70'}
                          style={{ width: `${Math.min(100, c.score)}%` }}
                        />
                      </div>
                    </div>
                  ))}
                </div>
              ) : (
                <div className="border border-[#00bfff]/55 bg-black p-3 font-mono text-xs text-[#8c8e8c]">
                  {isSimulated
                    ? 'No active transmission — trigger SIM RX on RECEIVE tab to inspect live mode candidate scoring.'
                    : exportMeta && !exportMeta.none
                      ? `Last exported identification: ${exportMeta.identification} (VIS ${exportMeta.vis_code ?? 0}). Live candidate scoring needs a firmware signal endpoint.`
                      : 'Waiting for SSTV signal.'}
                </div>
              )}
            </div>

            {/* Card 4: Runtime & SD Archive */}
            <div className="border border-[#00bfff]/55 bg-black p-3">
              <div className="mb-2 flex items-center justify-between">
                <span className="font-mono text-xs font-bold tracking-wider text-white">
                  RUNTIME &amp; SD ARCHIVE
                </span>
                <span className="font-mono text-[10px] text-[#8c8e8c]">
                  {isSimulated ? 'SIMULATED' : 'API PENDING'}
                </span>
              </div>
              {sim ? (
                <dl className="grid grid-cols-2 gap-x-3 gap-y-2 font-mono text-[11px] tabular-nums sm:grid-cols-3">
                  <div className="border border-[#00bfff]/55 bg-black p-2">
                    <dt className="text-[10px] text-[#8c8e8c]">SERVICE AVG/MAX</dt>
                    <dd className="mt-0.5 font-bold text-white">
                      {sim.metrics.service_us_avg} / {sim.metrics.service_us_max} µs
                    </dd>
                  </div>
                  <div className="border border-[#00bfff]/55 bg-black p-2">
                    <dt className="text-[10px] text-[#8c8e8c]">DECODER CPU</dt>
                    <dd className="mt-0.5 font-bold text-[#2ccfff]">{sim.metrics.service_cpu_pct}%</dd>
                  </div>
                  <div className="border border-[#00bfff]/55 bg-black p-2">
                    <dt className="text-[10px] text-[#8c8e8c]">FRAMES / RAM</dt>
                    <dd className="mt-0.5 font-bold text-white">
                      {sim.metrics.frames_alive} ({sim.metrics.frame_bytes_kb} KB)
                    </dd>
                  </div>
                  <div className="border border-[#00bfff]/55 bg-black p-2">
                    <dt className="text-[10px] text-[#8c8e8c]">SD SAVED/FAIL</dt>
                    <dd className="mt-0.5 font-bold text-[#6bff42]">
                      {sim.archive.saved} / {sim.archive.failed}
                    </dd>
                  </div>
                  <div className="border border-[#00bfff]/55 bg-black p-2">
                    <dt className="text-[10px] text-[#8c8e8c]">WRITE AVG/MAX</dt>
                    <dd className="mt-0.5 font-bold text-white">
                      {sim.archive.last_write_ms} / {sim.archive.max_write_ms} ms
                    </dd>
                  </div>
                  <div className="border border-[#00bfff]/55 bg-black p-2">
                    <dt className="text-[10px] text-[#8c8e8c]">LAST ERROR</dt>
                    <dd className="mt-0.5 truncate font-bold text-[#ffa400]">
                      {sim.archive.last_error || 'NONE'}
                    </dd>
                  </div>
                </dl>
              ) : (
                <div className="border border-[#00bfff]/55 bg-black p-3 font-mono text-xs text-[#8c8e8c]">
                  ESP32-P4 SSTV task timing and SD archive write telemetry are not yet exposed over
                  HTTP.
                </div>
              )}
            </div>
          </section>
        )}

        {/* ==================== TAB 4: TUNE ==================== */}
        {activeTab === 'tune' && (
          <section className="space-y-3">
            {/* RF Spectrum/Waterfall + Audio Comb */}
            <div className="grid grid-cols-1 gap-3 xl:grid-cols-2">
              <SstvRfSpectrumWaterfall
                binsRef={binsRef}
                centerHz={displayFreqHz}
                spanHz={sim?.tune.rate_sps ?? status?.span_hz ?? 240_000}
                stepHz={sim?.tune.step_hz ?? 1000}
                demod={sim?.tune.demod ?? (displayFreqHz < 30_000_000 ? 'USB' : 'NFM')}
                disabled={!isSimulated}
                simulated={isSimulated}
                onTapTuneHz={(hz) => void runSimAction('tune_hz', hz)}
              />
              <SstvAudioCombCanvas
                comb={isSimulated ? audioComb : null}
                rails={sim?.tune.rails ?? true}
                sessionState={sim?.metrics.state ?? 'searching'}
                hardwareMode={isHardware}
              />
            </div>

            {/* Tuning Control Deck + 5 Presets */}
            <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
              {/* Frequency & Demod Controls (7 cols) */}
              <div className="space-y-3 border border-[#00bfff]/55 bg-black p-3 lg:col-span-7">
                <div className="flex flex-wrap items-center justify-between gap-2">
                  <div>
                    <div className="font-mono text-[10px] font-bold tracking-widest text-[#8c8e8c]">
                      TUNED FREQUENCY
                    </div>
                    <div className="font-mono text-2xl font-bold tabular-nums text-[#2ccfff] sm:text-3xl">
                      {formatMhz(displayFreqHz)}
                    </div>
                  </div>
                  <div className="flex flex-wrap items-center gap-2">
                    <button
                      type="button"
                      disabled={!isSimulated}
                      onClick={() => void runSimAction('nudge', -1)}
                      className="h-11 min-w-[74px] border border-[#00bfff]/55 bg-black px-3 font-mono text-xs font-bold text-white hover:border-[#2ccfff] hover:text-[#2ccfff] disabled:cursor-not-allowed disabled:opacity-40"
                    >
                      -STEP
                    </button>
                    <button
                      type="button"
                      disabled={!isSimulated}
                      onClick={() => setKeypadOpen(true)}
                      className="h-11 border border-[#2ccfff]/60 bg-[#0a1d28] px-3 font-mono text-xs font-bold text-[#2ccfff] hover:bg-[#102c3d] disabled:cursor-not-allowed disabled:opacity-40"
                    >
                      KEYPAD
                    </button>
                    <button
                      type="button"
                      disabled={!isSimulated}
                      onClick={() => void runSimAction('nudge', 1)}
                      className="h-11 min-w-[74px] border border-[#00bfff]/55 bg-black px-3 font-mono text-xs font-bold text-white hover:border-[#2ccfff] hover:text-[#2ccfff] disabled:cursor-not-allowed disabled:opacity-40"
                    >
                      +STEP
                    </button>
                  </div>
                </div>

                {/* Step Selector */}
                <div>
                  <div className="mb-1.5 font-mono text-[10px] font-bold tracking-widest text-[#8c8e8c]">
                    TUNING STEP
                  </div>
                  <div className="grid grid-cols-4 gap-1.5 sm:grid-cols-7">
                    {stepsList.map((hz, idx) => {
                      const active = sim ? sim.tune.step_index === idx : hz === 1000;
                      return (
                        <button
                          key={hz}
                          type="button"
                          disabled={!isSimulated}
                          onClick={() => void runSimAction('set_step', idx)}
                          className={`h-10 whitespace-nowrap border font-mono text-[11px] font-bold tabular-nums transition-colors disabled:cursor-not-allowed disabled:opacity-40 ${
                            active
                              ? 'border-[#6bff42] bg-[#0b4416] text-[#6bff42]'
                              : 'border-[#00bfff]/55 bg-black text-[#8c8e8c] hover:border-[#2ccfff] hover:text-white'
                          }`}
                        >
                          {formatStepLabel(hz)}
                        </button>
                      );
                    })}
                  </div>
                </div>

                {/* Demod, Gain, IF, Rails, Sync Correction */}
                <div className="grid grid-cols-2 gap-2 sm:grid-cols-3">
                  <button
                    type="button"
                    disabled={!isSimulated}
                    onClick={() => void runSimAction('cycle_demod')}
                    className="flex h-12 flex-col items-start justify-center border border-[#00bfff]/55 bg-black px-3 font-mono hover:border-[#2ccfff] disabled:cursor-not-allowed disabled:opacity-40"
                  >
                    <span className="text-[10px] text-[#8c8e8c]">DEMOD</span>
                    <span className="text-xs font-bold text-white">
                      {sim ? `${sim.tune.demod}${sim.tune.demod_auto ? ' (AUTO)' : ''}` : 'API PENDING'}
                    </span>
                  </button>

                  <button
                    type="button"
                    disabled={!isSimulated}
                    onClick={() => void runSimAction('cycle_if')}
                    className="flex h-12 flex-col items-start justify-center border border-[#00bfff]/55 bg-black px-3 font-mono hover:border-[#2ccfff] disabled:cursor-not-allowed disabled:opacity-40"
                  >
                    <span className="text-[10px] text-[#8c8e8c]">IF WIDTH</span>
                    <span className="text-xs font-bold text-white tabular-nums">
                      {sim
                        ? `${Math.round(sim.tune.if_hz / 1000)} kHz${sim.tune.if_auto ? ' (AUTO)' : ''}`
                        : 'API PENDING'}
                    </span>
                  </button>

                  <button
                    type="button"
                    disabled={!isSimulated}
                    onClick={() => void runSimAction('toggle_rails')}
                    className={`flex h-12 flex-col items-start justify-center border px-3 font-mono disabled:cursor-not-allowed disabled:opacity-40 ${
                      sim?.tune.rails
                        ? 'border-[#6bff42]/60 bg-[#0b4416] text-[#6bff42]'
                        : 'border-[#00bfff]/55 bg-black text-white'
                    }`}
                  >
                    <span className="text-[10px] text-[#8c8e8c]">COMB RAILS</span>
                    <span className="text-xs font-bold">
                      {sim ? (sim.tune.rails ? 'ON (1200-2300)' : 'OFF') : 'ON'}
                    </span>
                  </button>

                  {/* RTL Gain control group */}
                  <div className="col-span-2 flex items-center gap-1.5 border border-[#00bfff]/55 bg-black p-1.5 font-mono sm:col-span-2">
                    <button
                      type="button"
                      disabled={!isSimulated}
                      onClick={() => void runSimAction('gain_toggle')}
                      className={`h-9 flex-1 border px-2 text-xs font-bold disabled:cursor-not-allowed disabled:opacity-40 ${
                        sim?.tune.gain_auto
                          ? 'border-[#6bff42]/60 bg-[#0b4416] text-[#6bff42]'
                          : 'border-[#2ccfff]/50 bg-[#0a1d28] text-[#2ccfff]'
                      }`}
                    >
                      {sim
                        ? sim.tune.gain_auto
                          ? 'GAIN: AUTO'
                          : `GAIN: ${(sim.tune.gain_tenth_db / 10).toFixed(1)} dB`
                        : 'GAIN: API PENDING'}
                    </button>
                    <button
                      type="button"
                      disabled={!isSimulated}
                      onClick={() => void runSimAction('gain_step', -1)}
                      className="h-9 w-10 border border-[#00bfff]/55 bg-[#0e151f] text-sm font-bold text-white hover:border-[#2ccfff] disabled:opacity-40"
                    >
                      -
                    </button>
                    <button
                      type="button"
                      disabled={!isSimulated}
                      onClick={() => void runSimAction('gain_step', 1)}
                      className="h-9 w-10 border border-[#00bfff]/55 bg-[#0e151f] text-sm font-bold text-white hover:border-[#2ccfff] disabled:opacity-40"
                    >
                      +
                    </button>
                  </div>

                  {/* Sync frequency correction (USB/LSB only when sync error valid) */}
                  <button
                    type="button"
                    disabled={!isSimulated || !sim?.tune.sync_error_valid}
                    onClick={() => void runSimAction('apply_correction')}
                    className="flex h-12 flex-col items-start justify-center border border-[#ffa400]/60 bg-[#221706] px-3 font-mono text-[#ffa400] hover:bg-[#332209] disabled:cursor-not-allowed disabled:border-[#00bfff]/55 disabled:bg-black disabled:text-[#555c66]"
                  >
                    <span className="text-[10px] opacity-80">SYNC TRIM (SSB)</span>
                    <span className="text-xs font-bold tabular-nums">
                      {sim?.tune.sync_error_valid
                        ? `APPLY ${sim.tune.sync_correction_hz >= 0 ? '+' : ''}${sim.tune.sync_correction_hz} Hz`
                        : 'NO SSB DRIFT'}
                    </span>
                  </button>
                </div>

                {isHardware && (
                  <p className="font-mono text-[11px] text-[#8c8e8c]">
                    Tuning controls are disabled on real hardware: <code>POST /api/action tune=</code>{' '}
                    routes through <code>home_tune_to()</code> and exits the Tab5 SSTV app.
                  </p>
                )}
              </div>

              {/* 5 Native SSTV Presets (5 cols) */}
              <div className="border border-[#00bfff]/55 bg-black p-3 lg:col-span-5">
                <div className="mb-2 font-mono text-[10px] font-bold tracking-widest text-[#8c8e8c]">
                  SSTV CHANNEL PRESETS (sstv_receiver.hpp)
                </div>
                <div className="space-y-2">
                  {profilesList.map((p) => {
                    const active = Math.abs(displayFreqHz - p.hz) < 500;
                    return (
                      <button
                        key={p.index}
                        type="button"
                        disabled={!isSimulated}
                        onClick={() => void runSimAction('tune_profile', p.index)}
                        className={`flex w-full items-center justify-between gap-2 border px-3 py-2 text-left font-mono transition-colors disabled:cursor-not-allowed disabled:opacity-45 ${
                          active
                            ? 'border-[#6bff42] bg-[#0b4416]'
                            : 'border-[#00bfff]/55 bg-black hover:border-[#2ccfff]'
                        }`}
                      >
                        <div className="min-w-0">
                          <div className="flex items-center gap-2">
                            <span className="text-xs font-bold text-white">{p.name}</span>
                            <span className="border border-[#00bfff]/55 bg-[#0e151f] px-1.5 py-0.5 text-[10px] text-[#2ccfff]">
                              {p.usb ? 'USB' : 'NFM'}
                            </span>
                          </div>
                          <div className="mt-0.5 truncate text-[10px] text-[#8c8e8c]">
                            {p.description}
                          </div>
                        </div>
                        <span className="shrink-0 text-xs font-bold tabular-nums text-[#2ccfff]">
                          {(p.hz / 1_000_000).toFixed(3)} MHz
                        </span>
                      </button>
                    );
                  })}
                </div>
              </div>
            </div>
          </section>
        )}

        {/* ==================== TAB 5: SETUP ==================== */}
        {activeTab === 'setup' && (
          <section className="space-y-3">
            <div className="grid grid-cols-1 gap-3 lg:grid-cols-12">
              {/* Detection & Auto-save (5 cols) */}
              <div className="space-y-3 border border-[#00bfff]/55 bg-black p-3 lg:col-span-5">
                <div>
                  <div className="mb-2 font-mono text-[10px] font-bold tracking-widest text-[#8c8e8c]">
                    MODE DETECTION (sstv_settings.hpp)
                  </div>
                  <div className="grid grid-cols-3 gap-1.5">
                    {(
                      [
                        { id: 'automatic', label: 'AUTOMATIC' },
                        { id: 'vis_only', label: 'VIS ONLY' },
                        { id: 'manual', label: 'MANUAL' },
                      ] as Array<{ id: SstvDetection; label: string }>
                    ).map((opt) => {
                      const active = (sim?.settings.detection ?? 'automatic') === opt.id;
                      return (
                        <button
                          key={opt.id}
                          type="button"
                          disabled={!isSimulated}
                          onClick={() => void runSimAction('set_detection', opt.id)}
                          className={`h-11 whitespace-nowrap border font-mono text-xs font-bold transition-colors disabled:cursor-not-allowed disabled:opacity-45 ${
                            active
                              ? 'border-[#6bff42] bg-[#0b4416] text-[#6bff42]'
                              : 'border-[#00bfff]/55 bg-black text-[#8c8e8c] hover:border-[#2ccfff] hover:text-white'
                          }`}
                        >
                          {opt.label}
                        </button>
                      );
                    })}
                  </div>
                  <p className="mt-2 font-mono text-[11px] text-[#8c8e8c]">
                    {sim?.settings.detection === 'vis_only'
                      ? 'VIS ONLY: requires a valid VIS header (sync-only partial recovery disabled).'
                      : sim?.settings.detection === 'manual'
                        ? `MANUAL: locked to ${sim.settings.manual_mode_name} regardless of VIS header.`
                        : 'AUTOMATIC: decodes VIS header when present, or falls back to sync cadence analysis.'}
                  </p>
                </div>

                <div className="border-t border-[#00bfff]/55 pt-3">
                  <div className="mb-2 font-mono text-[10px] font-bold tracking-widest text-[#8c8e8c]">
                    SD CARD ARCHIVE
                  </div>
                  <button
                    type="button"
                    disabled={!isSimulated}
                    onClick={() => void runSimAction('toggle_autosave')}
                    className={`flex h-11 w-full items-center justify-between border px-3 font-mono text-xs font-bold disabled:cursor-not-allowed disabled:opacity-45 ${
                      sim?.settings.autosave
                        ? 'border-[#6bff42] bg-[#0b4416] text-[#6bff42]'
                        : 'border-[#00bfff]/55 bg-black text-[#8c8e8c]'
                    }`}
                  >
                    <span>AUTO-SAVE FINISHED IMAGES TO SD</span>
                    <span>{sim ? (sim.settings.autosave ? 'ON' : 'OFF') : 'API PENDING'}</span>
                  </button>
                </div>

                {isSimulated && (
                  <div className="border border-dashed border-[#ffa400]/45 bg-[#161005] p-2.5">
                    <div className="mb-2 font-mono text-[10px] font-bold tracking-widest text-[#ffa400]">
                      SIMULATED HARDWARE FAULT TOGGLES (PREVIEW ONLY)
                    </div>
                    <div className="grid grid-cols-2 gap-2">
                      <button
                        type="button"
                        onClick={() => void runSimAction('toggle_sd_ready')}
                        className="h-10 border border-[#00bfff]/55 bg-black px-2 font-mono text-[11px] font-bold text-white hover:border-[#ffa400]"
                      >
                        SD: {sim?.sd_ready ? 'MOUNTED' : 'REMOVED'}
                      </button>
                      <button
                        type="button"
                        onClick={() => void runSimAction('toggle_rtl_ready')}
                        className="h-10 border border-[#00bfff]/55 bg-black px-2 font-mono text-[11px] font-bold text-white hover:border-[#ffa400]"
                      >
                        RTL: {sim?.receiver_ready ? 'READY' : 'ABSENT'}
                      </button>
                    </div>
                  </div>
                )}
              </div>

              {/* 14 Native SSTV Modes Grid (7 cols) */}
              <div className="border border-[#00bfff]/55 bg-black p-3 lg:col-span-7">
                <div className="mb-2 flex items-center justify-between">
                  <span className="font-mono text-[10px] font-bold tracking-widest text-[#8c8e8c]">
                    SUPPORTED COLOUR SSTV MODES (14 · sstv_modes.cpp)
                  </span>
                  <span className="font-mono text-[10px] text-[#2ccfff]">
                    TAP TO SET MANUAL MODE
                  </span>
                </div>
                <div className="grid grid-cols-2 gap-1.5 sm:grid-cols-3 md:grid-cols-4">
                  {modesList.map((m) => {
                    const selected =
                      sim?.settings.detection === 'manual' &&
                      sim.settings.manual_mode_ordinal === m.ordinal;
                    return (
                      <button
                        key={m.ordinal}
                        type="button"
                        disabled={!isSimulated}
                        onClick={() => void runSimAction('select_mode', m.ordinal)}
                        className={`flex flex-col items-start border p-2 text-left font-mono transition-colors disabled:cursor-not-allowed disabled:opacity-50 ${
                          selected
                            ? 'border-[#6bff42] bg-[#0b4416]'
                            : 'border-[#00bfff]/55 bg-black hover:border-[#2ccfff]'
                        }`}
                      >
                        <div className="flex w-full items-center justify-between">
                          <span className="text-xs font-bold text-white">{m.name}</span>
                          <span className="text-[10px] text-[#2ccfff]">V{m.vis}</span>
                        </div>
                        <div className="mt-0.5 text-[10px] tabular-nums text-[#8c8e8c]">
                          {m.width}×{m.height} · {m.line_ms}ms
                        </div>
                      </button>
                    );
                  })}
                </div>
              </div>
            </div>

            {/* Verified API Contract & Audio Compatibility Summary */}
            <div className="border border-[#00bfff]/55 bg-black p-3 font-mono text-[11px]">
              <div className="mb-2 flex flex-wrap items-center justify-between gap-2">
                <span className="font-bold tracking-wider text-white">
                  FIRMWARE INTEGRATION STATUS (TAB5 &amp; HEADLESS ESP32-P4)
                </span>
                <button
                  type="button"
                  onClick={() => onNavigate('dsp_lab')}
                  className="border border-[#00bfff]/55 bg-black px-2.5 py-1 text-[10px] font-bold text-[#2ccfff] hover:border-[#2ccfff]"
                >
                  OPEN DSP LAB PROTOTYPE
                </button>
              </div>
              <div className="grid grid-cols-1 gap-2 md:grid-cols-3">
                <div className="border border-[#6bff42]/35 bg-black p-2.5">
                  <div className="flex items-center gap-1.5 font-bold text-[#6bff42]">
                    <CheckCircle2 className="h-3.5 w-3.5" />
                    VERIFIED LIVE ENDPOINTS
                  </div>
                  <ul className="mt-1.5 space-y-1 text-[#b8c4cf]">
                    <li>• <code>GET /api/sstv</code> (JSON metadata, no-store)</li>
                    <li>• <code>GET /api/sstv/preview</code> (64px 24-bit BMP or 404)</li>
                    <li>• <code>WS /api/audio/stream</code> (ORCA v1 supported during SSTV)</li>
                  </ul>
                </div>
                <div className="border border-[#ffa400]/35 bg-black p-2.5">
                  <div className="flex items-center gap-1.5 font-bold text-[#ffa400]">
                    <AlertTriangle className="h-3.5 w-3.5" />
                    MISSING FIRMWARE WRITE APIs
                  </div>
                  <ul className="mt-1.5 space-y-1 text-[#b8c4cf]">
                    <li>• <code>open=sstv</code> absent from <code>web_command.hpp</code></li>
                    <li>• No SSTV frequency/preset/demod/IF/gain HTTP route</li>
                    <li>• No SD save, clear gallery, or detection/mode POST route</li>
                  </ul>
                </div>
                <div className="border border-[#2ccfff]/35 bg-black p-2.5">
                  <div className="flex items-center gap-1.5 font-bold text-[#2ccfff]">
                    <Radio className="h-3.5 w-3.5" />
                    HEADLESS &amp; SOCKET DISCIPLINE
                  </div>
                  <ul className="mt-1.5 space-y-1 text-[#b8c4cf]">
                    <li>• Single-flight polling (2.5s HW) respects <code>max_open_sockets=5</code></li>
                    <li>• Preview BMP fetched only when serial/filename changes</li>
                    <li>• Receive-only: no SSTV transmit code or UI exists</li>
                  </ul>
                </div>
              </div>
            </div>
          </section>
        )}
      </div>

      {/* ---- Mobile & Tablet Sticky 5-Tab Bottom Bar (< lg) ---- */}
      <nav
        aria-label="SSTV mobile tabs"
        className="fixed inset-x-0 bottom-0 z-30 grid grid-cols-5 border-t border-[#00bfff]/55 bg-black backdrop-blur-sm lg:hidden"
      >
        {TABS.map((t) => {
          const Icon = t.icon;
          const active = activeTab === t.id;
          return (
            <button
              key={t.id}
              type="button"
              onClick={() => setActiveTab(t.id)}
              className={`flex min-h-[52px] flex-col items-center justify-center gap-0.5 whitespace-nowrap border-t-2 px-1 font-mono text-[10px] font-bold transition-colors ${
                active
                  ? 'border-[#6bff42] bg-[#0b4416] text-[#6bff42]'
                  : 'border-transparent text-[#8c8e8c] hover:text-white'
              }`}
            >
              <Icon className="h-4 w-4 shrink-0" />
              <span>{t.label}</span>
            </button>
          );
        })}
      </nav>

      {/* ---- ENTER SSTV FREQUENCY Keypad Modal ---- */}
      <SstvFreqKeypadModal
        open={keypadOpen}
        currentHz={displayFreqHz}
        disabled={!isSimulated}
        onClose={() => setKeypadOpen(false)}
        onConfirmHz={(hz) => void runSimAction('tune_hz', hz)}
      />
    </div>
  );
};

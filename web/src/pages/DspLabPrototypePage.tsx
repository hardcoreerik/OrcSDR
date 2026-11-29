import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {
  Activity,
  CheckCircle2,
  Cpu,
  Headphones,
  Play,
  Radio,
  ShieldAlert,
  Square,
  Volume2,
  Wifi,
  XCircle,
} from 'lucide-react';
import type { AudioStreamState, ConnectionMode, FirmwareStatus } from '../types/orcsdr';
import {
  decodeOrcsFrame,
  estimateIqBandwidthMbps,
  estimateSpectrumBandwidthKbps,
  ORCS_FLAG_DROPPED_PRIOR,
  ORCS_FLAG_PEAK_DECIMATED,
  type OrcsSpectrumFrame,
} from '../dsp/orcsSpectrumProtocol';
import { DEFAULT_SYNTH_CARRIERS, type DemodMode } from '../dsp/sdrEngine';
import type {
  WorkerConfigMessage,
  WorkerFrameMessage,
  WorkerIntegrityResultMessage,
} from '../dsp/sdrWorker';

type PrototypePipeline = 'worker_iq' | 'preview_orcs_ws' | 'device_fallback';

interface DspLabPrototypePageProps {
  status: FirmwareStatus | null;
  connectionMode: ConnectionMode;
  binsRef: React.MutableRefObject<Float32Array>;
  deviceAudioState: AudioStreamState;
  onToggleDeviceAudio: () => void;
  onStopDeviceAudio: () => void;
}

interface LiveMetrics {
  workerFftMs: number;
  workerDemodMs: number;
  workerTotalMs: number;
  throughputMsps: number;
  renderFps: number;
  wireKbps: number;
  framesReceived: number;
  droppedFrames: number;
  workerRoundTripMs: number;
  strongestOffsetHz: number;
  strongestDb: number;
  wsState: 'off' | 'connecting' | 'live' | 'unavailable' | 'error';
}

// Thermal/phosphor SDR waterfall color lookup table (256 x RGBA)
const WATERFALL_LUT = (() => {
  const lut = new Uint8ClampedArray(256 * 4);
  for (let i = 0; i < 256; i++) {
    const t = i / 255;
    let r = 0;
    let g = 0;
    let b = 0;
    if (t < 0.25) {
      const k = t / 0.25;
      r = Math.round(4 + k * 6);
      g = Math.round(10 + k * 34);
      b = Math.round(24 + k * 76);
    } else if (t < 0.55) {
      const k = (t - 0.25) / 0.3;
      r = Math.round(10 + k * 14);
      g = Math.round(44 + k * 155);
      b = Math.round(100 + k * 145);
    } else if (t < 0.82) {
      const k = (t - 0.55) / 0.27;
      r = Math.round(24 + k * 215);
      g = Math.round(199 + k * 42);
      b = Math.round(245 - k * 215);
    } else {
      const k = (t - 0.82) / 0.18;
      r = Math.round(239 + k * 16);
      g = Math.round(241 - k * 110);
      b = Math.round(30 + k * 190);
    }
    lut[i * 4] = r;
    lut[i * 4 + 1] = g;
    lut[i * 4 + 2] = b;
    lut[i * 4 + 3] = 255;
  }
  return lut;
})();

function formatKhz(hz: number): string {
  const sign = hz > 0 ? '+' : '';
  return `${sign}${(hz / 1000).toFixed(1)} kHz`;
}

function formatRate(sps: number): string {
  if (sps >= 1_000_000) return `${(sps / 1_000_000).toFixed(2)} MS/s`;
  return `${Math.round(sps / 1000)} kS/s`;
}

// Plain-HTTP-safe Web Audio PCM scheduler (same AudioBufferSourceNode pattern as apps/orcsdr-tab5/ui/web_audio.js;
// requires no AudioWorklet / HTTPS secure-context lock-in on LAN http://orcsdr.local).
class BrowserPcmPlayer {
  private ctx: AudioContext | null = null;
  private gain: GainNode | null = null;
  private nextTime = 0;

  start(): boolean {
    const AudioCtx = window.AudioContext || (window as unknown as { webkitAudioContext: typeof AudioContext }).webkitAudioContext;
    if (!AudioCtx) return false;
    if (!this.ctx) {
      this.ctx = new AudioCtx({ sampleRate: 48000 });
      this.gain = this.ctx.createGain();
      this.gain.gain.value = 0.65;
      this.gain.connect(this.ctx.destination);
    }
    if (this.ctx.state === 'suspended') {
      void this.ctx.resume();
    }
    this.nextTime = this.ctx.currentTime + 0.08;
    return true;
  }

  push(samples: Float32Array): void {
    if (!this.ctx || !this.gain || this.ctx.state !== 'running' || samples.length === 0) return;
    const now = this.ctx.currentTime;
    // Prevent unbounded latency drift
    if (this.nextTime < now + 0.015 || this.nextTime > now + 0.35) {
      this.nextTime = now + 0.06;
    }
    const buf = this.ctx.createBuffer(1, samples.length, 48000);
    buf.getChannelData(0).set(samples);
    const src = this.ctx.createBufferSource();
    src.buffer = buf;
    src.connect(this.gain);
    src.onended = () => src.disconnect();
    src.start(this.nextTime);
    this.nextTime += samples.length / 48000;
  }

  stop(): void {
    if (this.ctx) {
      void this.ctx.close();
      this.ctx = null;
      this.gain = null;
    }
  }
}

export const DspLabPrototypePage: React.FC<DspLabPrototypePageProps> = ({
  status,
  connectionMode,
  binsRef,
  deviceAudioState,
  onToggleDeviceAudio,
  onStopDeviceAudio,
}) => {
  const [pipeline, setPipeline] = useState<PrototypePipeline>('worker_iq');
  const [running, setRunning] = useState(true);

  // Explicitly separated SDR parameters
  const [sampleRateSps, setSampleRateSps] = useState<number>(960_000);
  const [spanHz, setSpanHz] = useState<number>(960_000);
  const [fftSize, setFftSize] = useState<number>(2048);
  const [displayBins, setDisplayBins] = useState<number>(512);
  const [welchWindows, setWelchWindows] = useState<number>(2);
  const [targetFps, setTargetFps] = useState<number>(20);
  const [demodMode, setDemodMode] = useState<DemodMode>('wbfm');
  const [tuneOffsetHz, setTuneOffsetHz] = useState<number>(0);
  const [showLegacyOverlay, setShowLegacyOverlay] = useState<boolean>(true);
  const [browserAudioOn, setBrowserAudioOn] = useState<boolean>(false);
  const [integrity, setIntegrity] = useState<WorkerIntegrityResultMessage | null>(null);

  const [metrics, setMetrics] = useState<LiveMetrics>({
    workerFftMs: 0,
    workerDemodMs: 0,
    workerTotalMs: 0,
    throughputMsps: 0,
    renderFps: 0,
    wireKbps: 0,
    framesReceived: 0,
    droppedFrames: 0,
    workerRoundTripMs: 0,
    strongestOffsetHz: 0,
    strongestDb: -100,
    wsState: 'off',
  });

  const specCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const wfCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const workerRef = useRef<Worker | null>(null);
  const pcmPlayerRef = useRef<BrowserPcmPlayer | null>(null);

  // Latest frame buffers kept in refs for 60fps canvas rendering without React re-render overhead
  const latestBinsRef = useRef<Uint8Array>(new Uint8Array(512));
  const latestPeakRef = useRef<Uint8Array>(new Uint8Array(512));
  const latestLegacyRef = useRef<Uint8Array>(new Uint8Array(64));
  const latestMetaRef = useRef({
    dbFloor: -105,
    dbSpan: 95,
    spanHz: 960_000,
    sampleRateSps: 960_000,
    fftSize: 2048,
    binCount: 512,
    centerHz: 89_700_000,
    peakDecimated: true,
  });
  const pendingWfRowsRef = useRef<Uint8Array[]>([]);
  const renderFramesRef = useRef<number>(0);

  // Clamp visible RF span <= IQ sample rate whenever IQ rate shrinks
  useEffect(() => {
    if (spanHz > sampleRateSps) {
      setSpanHz(sampleRateSps);
    }
  }, [sampleRateSps, spanHz]);

  // Helper to push a new waterfall row into the canvas queue
  const enqueueWaterfallRow = useCallback((bins: Uint8Array) => {
    const q = pendingWfRowsRef.current;
    if (q.length >= 6) q.shift(); // Drop oldest row under UI backpressure
    q.push(new Uint8Array(bins));
  }, []);

  // Ensure Browser DSP audio & Device ORCA audio are mutually exclusive
  const handleToggleBrowserAudio = useCallback(() => {
    if (browserAudioOn) {
      pcmPlayerRef.current?.stop();
      setBrowserAudioOn(false);
      return;
    }
    onStopDeviceAudio();
    if (!pcmPlayerRef.current) {
      pcmPlayerRef.current = new BrowserPcmPlayer();
    }
    if (pcmPlayerRef.current.start()) {
      setBrowserAudioOn(true);
    }
  }, [browserAudioOn, onStopDeviceAudio]);

  const handleToggleDeviceFallbackAudio = useCallback(() => {
    if (browserAudioOn) {
      pcmPlayerRef.current?.stop();
      setBrowserAudioOn(false);
    }
    onToggleDeviceAudio();
  }, [browserAudioOn, onToggleDeviceAudio]);

  // Stop browser audio when leaving Worker IQ mode or unmounting
  useEffect(() => {
    if (pipeline !== 'worker_iq' && browserAudioOn) {
      pcmPlayerRef.current?.stop();
      setBrowserAudioOn(false);
    }
  }, [pipeline, browserAudioOn]);

  useEffect(() => {
    return () => {
      pcmPlayerRef.current?.stop();
    };
  }, []);

  // ---- Pipeline 1: Dedicated Browser Web Worker IQ DSP ----
  useEffect(() => {
    const worker = new Worker(new URL('../dsp/sdrWorker.ts', import.meta.url), {
      type: 'module',
    });
    workerRef.current = worker;

    let frameCounter = 0;
    let lastMetricUiMs = performance.now();

    worker.onmessage = (ev: MessageEvent<WorkerFrameMessage | WorkerIntegrityResultMessage>) => {
      const msg = ev.data;
      if (msg.type === 'integrity') {
        setIntegrity(msg);
        return;
      }
      if (msg.type === 'frame') {
        const now = performance.now();
        const rtt = Math.max(0, now - msg.timestampMs);
        latestBinsRef.current = msg.bins;
        latestPeakRef.current = msg.peakBins;
        latestLegacyRef.current = msg.legacy64Bins;
        latestMetaRef.current = {
          dbFloor: msg.dbFloor,
          dbSpan: msg.dbSpan,
          spanHz: msg.spanHz,
          sampleRateSps: msg.sampleRateSps,
          fftSize: msg.fftSize,
          binCount: msg.displayBins,
          centerHz: status?.frequency_hz || 89_700_000,
          peakDecimated: true,
        };
        enqueueWaterfallRow(msg.bins);
        if (msg.audioPcm.length > 0) {
          pcmPlayerRef.current?.push(msg.audioPcm);
        }
        frameCounter += 1;
        if (now - lastMetricUiMs >= 250) {
          lastMetricUiMs = now;
          setMetrics((prev) => ({
            ...prev,
            workerFftMs: msg.metrics.fftMs,
            workerDemodMs: msg.metrics.demodMs,
            workerTotalMs: msg.metrics.totalMs,
            throughputMsps: msg.metrics.throughputMsps,
            framesReceived: frameCounter,
            droppedFrames: msg.metrics.droppedTicks,
            workerRoundTripMs: rtt,
            strongestOffsetHz: msg.metrics.strongestOffsetHz,
            strongestDb: msg.metrics.strongestDb,
            wireKbps: 0,
            wsState: 'off',
          }));
        }
      }
    };

    return () => {
      worker.postMessage({ type: 'stop' });
      worker.terminate();
      workerRef.current = null;
    };
  }, [enqueueWaterfallRow, status?.frequency_hz]);

  // Push config updates & start/stop to Worker
  useEffect(() => {
    const worker = workerRef.current;
    if (!worker) return;
    const cfgMsg: WorkerConfigMessage = {
      type: 'config',
      sampleRateSps,
      spanHz: Math.min(spanHz, sampleRateSps),
      fftSize,
      displayBins,
      welchWindows,
      targetFps,
      demodMode,
      tuneOffsetHz,
      noiseAmp: 0.08,
      audioEnabled: browserAudioOn && pipeline === 'worker_iq',
    };
    worker.postMessage(cfgMsg);
    if (pipeline === 'worker_iq' && running) {
      worker.postMessage({ type: 'start' });
    } else {
      worker.postMessage({ type: 'stop' });
    }
  }, [
    pipeline,
    running,
    sampleRateSps,
    spanHz,
    fftSize,
    displayBins,
    welchWindows,
    targetFps,
    demodMode,
    tuneOffsetHz,
    browserAudioOn,
  ]);

  // ---- Pipeline 2: Preview-Only Binary Spectrum WS (ORCS v1) ----
  useEffect(() => {
    if (pipeline !== 'preview_orcs_ws' || !running) return;
    if (connectionMode === 'hardware') {
      setMetrics((prev) => ({ ...prev, wsState: 'unavailable', wireKbps: 0 }));
      return;
    }

    const proto = window.location.protocol === 'https:' ? 'wss:' : 'ws:';
    const params = new URLSearchParams({
      bins: String(displayBins),
      fft: String(fftSize),
      fps: String(targetFps),
      rate: String(sampleRateSps),
      span: String(Math.min(spanHz, sampleRateSps)),
    });
    const url = `${proto}//${window.location.host}/api/preview/spectrum/stream?${params.toString()}`;
    setMetrics((prev) => ({ ...prev, wsState: 'connecting', framesReceived: 0, droppedFrames: 0 }));

    let ws: WebSocket | null = null;
    let closed = false;
    let lastSeq: number | null = null;
    let drops = 0;
    let frames = 0;
    let bytesWindow = 0;
    let windowStart = performance.now();

    try {
      ws = new WebSocket(url);
      ws.binaryType = 'arraybuffer';
    } catch {
      setMetrics((prev) => ({ ...prev, wsState: 'error' }));
      return;
    }

    ws.onopen = () => {
      if (!closed) setMetrics((prev) => ({ ...prev, wsState: 'live' }));
    };

    ws.onmessage = (ev: MessageEvent) => {
      if (closed || !(ev.data instanceof ArrayBuffer)) return;
      try {
        const frame: OrcsSpectrumFrame = decodeOrcsFrame(ev.data);
        if (lastSeq !== null && frame.sequence > lastSeq + 1) {
          drops += frame.sequence - lastSeq - 1;
        }
        if (frame.flags & ORCS_FLAG_DROPPED_PRIOR) {
          drops += 1;
        }
        lastSeq = frame.sequence;
        frames += 1;
        bytesWindow += ev.data.byteLength;

        const copy = new Uint8Array(frame.bins.length);
        copy.set(frame.bins);
        latestBinsRef.current = copy;

        // Maintain client-side slow peak hold on received binary frames
        if (latestPeakRef.current.length !== copy.length) {
          latestPeakRef.current = new Uint8Array(copy);
        } else {
          const pk = latestPeakRef.current;
          for (let i = 0; i < copy.length; i++) {
            pk[i] = copy[i] > pk[i] ? copy[i] : Math.max(copy[i], pk[i] - 1);
          }
        }
        latestMetaRef.current = {
          dbFloor: frame.dbFloor,
          dbSpan: frame.dbSpan,
          spanHz: frame.spanHz,
          sampleRateSps: frame.sampleRateSps,
          fftSize: frame.fftSize,
          binCount: frame.binCount,
          centerHz: frame.centerHz,
          peakDecimated: Boolean(frame.flags & ORCS_FLAG_PEAK_DECIMATED),
        };
        enqueueWaterfallRow(copy);

        const now = performance.now();
        const elapsed = now - windowStart;
        if (elapsed >= 400) {
          const kbps = ((bytesWindow * 8) / elapsed);
          bytesWindow = 0;
          windowStart = now;
          setMetrics((prev) => ({
            ...prev,
            wsState: 'live',
            wireKbps: kbps,
            framesReceived: frames,
            droppedFrames: drops,
            workerFftMs: 0,
            workerDemodMs: 0,
            workerTotalMs: 0,
            throughputMsps: 0,
          }));
        }
      } catch {
        setMetrics((prev) => ({ ...prev, wsState: 'error' }));
      }
    };

    ws.onerror = () => {
      if (!closed) setMetrics((prev) => ({ ...prev, wsState: 'error' }));
    };
    ws.onclose = () => {
      if (!closed) {
        setMetrics((prev) => ({
          ...prev,
          wsState: prev.wsState === 'live' ? 'off' : 'unavailable',
        }));
      }
    };

    return () => {
      closed = true;
      ws?.close();
    };
  }, [pipeline, running, connectionMode, displayBins, fftSize, targetFps, sampleRateSps, spanHz, enqueueWaterfallRow]);

  // ---- Pipeline 3: Existing Device FFT Fallback (GET /api/spectrum 64 bins) ----
  useEffect(() => {
    if (pipeline !== 'device_fallback' || !running) return;
    let frames = 0;
    const timer = window.setInterval(() => {
      const src = binsRef.current;
      const u8 = new Uint8Array(64);
      for (let i = 0; i < 64; i++) {
        u8[i] = Math.round(Math.max(0, Math.min(1, src[i] ?? 0)) * 255);
      }
      latestBinsRef.current = u8;
      if (latestPeakRef.current.length !== 64) {
        latestPeakRef.current = new Uint8Array(u8);
      } else {
        for (let i = 0; i < 64; i++) {
          latestPeakRef.current[i] = u8[i] > latestPeakRef.current[i]
            ? u8[i]
            : Math.max(u8[i], latestPeakRef.current[i] - 1);
        }
      }
      latestMetaRef.current = {
        dbFloor: -90,
        dbSpan: 24, // Matches web_console.cpp:481 hardcoded 24 dB relative window
        spanHz: status?.span_hz ?? 960_000,
        sampleRateSps: status?.effective_sps ?? 960_000,
        fftSize: 2048,
        binCount: 64,
        centerHz: status?.frequency_hz ?? 89_700_000,
        peakDecimated: false,
      };
      enqueueWaterfallRow(u8);
      frames += 1;
      setMetrics((prev) => ({
        ...prev,
        wsState: 'off',
        wireKbps: (64 * 4 * 8) / 1000, // 64 bytes @ 4 Hz HTTP poll (~2.05 kbps payload)
        framesReceived: frames,
        droppedFrames: 0,
        workerFftMs: 0,
        workerDemodMs: 0,
        workerTotalMs: 0,
        throughputMsps: 0,
      }));
    }, 250);
    return () => window.clearInterval(timer);
  }, [pipeline, running, binsRef, status, enqueueWaterfallRow]);

  // ---- Shared 60 fps Canvas Spectrum + Scrolling Waterfall Renderer ----
  useEffect(() => {
    let rafId = 0;
    let fpsWindowStart = performance.now();
    renderFramesRef.current = 0;

    const draw = () => {
      rafId = window.requestAnimationFrame(draw);
      renderFramesRef.current += 1;

      const now = performance.now();
      if (now - fpsWindowStart >= 1000) {
        const measuredFps = (renderFramesRef.current * 1000) / (now - fpsWindowStart);
        renderFramesRef.current = 0;
        fpsWindowStart = now;
        setMetrics((prev) => ({ ...prev, renderFps: measuredFps }));
      }

      const specCanvas = specCanvasRef.current;
      const wfCanvas = wfCanvasRef.current;
      if (!specCanvas || !wfCanvas) return;

      // Sync logical size cleanly
      const specW = specCanvas.clientWidth || 720;
      const specH = specCanvas.clientHeight || 200;
      if (specCanvas.width !== specW || specCanvas.height !== specH) {
        specCanvas.width = specW;
        specCanvas.height = specH;
      }
      const wfW = wfCanvas.clientWidth || 720;
      const wfH = wfCanvas.clientHeight || 168;
      if (wfCanvas.width !== wfW || wfCanvas.height !== wfH) {
        wfCanvas.width = wfW;
        wfCanvas.height = wfH;
        const wctxInit = wfCanvas.getContext('2d');
        if (wctxInit) {
          wctxInit.fillStyle = '#04080e';
          wctxInit.fillRect(0, 0, wfW, wfH);
        }
      }

      const ctx = specCanvas.getContext('2d');
      if (ctx) {
        const meta = latestMetaRef.current;
        const bins = latestBinsRef.current;
        const peak = latestPeakRef.current;

        ctx.fillStyle = '#050b12';
        ctx.fillRect(0, 0, specW, specH);

        // Calibrated horizontal dB grid
        ctx.strokeStyle = 'rgba(0, 188, 255, 0.14)';
        ctx.lineWidth = 1;
        ctx.font = '10px ui-monospace, SFMono-Regular, monospace';
        ctx.fillStyle = '#6d8699';
        const rows = 4;
        for (let r = 0; r <= rows; r++) {
          const y = Math.round((r / rows) * (specH - 18)) + 8;
          ctx.beginPath();
          ctx.moveTo(0, y + 0.5);
          ctx.lineTo(specW, y + 0.5);
          ctx.stroke();
          const dbVal = meta.dbFloor + meta.dbSpan * (1 - r / rows);
          ctx.fillText(
            meta.peakDecimated ? `${dbVal.toFixed(0)} dBFS` : `rel ${Math.round((1 - r / rows) * 24)} dB`,
            6,
            y - 2,
          );
        }

        // Vertical frequency offset divisions
        for (let c = 1; c < 8; c++) {
          const x = Math.round((c / 8) * specW);
          ctx.beginPath();
          ctx.moveTo(x + 0.5, 0);
          ctx.lineTo(x + 0.5, specH);
          ctx.stroke();
        }

        // Tuned VFO offset cursor + passband highlight (Worker IQ mode)
        if (pipeline === 'worker_iq' && meta.spanHz > 0) {
          const normX = 0.5 + tuneOffsetHz / meta.spanHz;
          if (normX >= 0 && normX <= 1) {
            const cx = normX * specW;
            const bwHz = demodMode === 'wbfm' ? 160_000 : demodMode === 'am' ? 18_000 : 8_000;
            const bwPx = Math.max(4, (bwHz / meta.spanHz) * specW);
            ctx.fillStyle = 'rgba(107, 255, 0, 0.12)';
            ctx.fillRect(cx - bwPx / 2, 0, bwPx, specH);
            ctx.strokeStyle = '#6bff00';
            ctx.lineWidth = 1.25;
            ctx.beginPath();
            ctx.moveTo(cx, 0);
            ctx.lineTo(cx, specH);
            ctx.stroke();
          }
        }

        // Peak-hold envelope (amber)
        if (peak.length > 1) {
          ctx.strokeStyle = 'rgba(255, 154, 46, 0.55)';
          ctx.lineWidth = 1;
          ctx.beginPath();
          for (let i = 0; i < peak.length; i++) {
            const x = (i / (peak.length - 1)) * specW;
            const y = specH - 10 - (peak[i] / 255) * (specH - 18);
            if (i === 0) ctx.moveTo(x, y);
            else ctx.lineTo(x, y);
          }
          ctx.stroke();
        }

        // Main high-res trace (cyan fill + stroke)
        if (bins.length > 1) {
          const grad = ctx.createLinearGradient(0, 8, 0, specH);
          grad.addColorStop(0, 'rgba(0, 188, 255, 0.36)');
          grad.addColorStop(1, 'rgba(0, 188, 255, 0.02)');

          ctx.beginPath();
          for (let i = 0; i < bins.length; i++) {
            const x = (i / (bins.length - 1)) * specW;
            const y = specH - 10 - (bins[i] / 255) * (specH - 18);
            if (i === 0) ctx.moveTo(x, y);
            else ctx.lineTo(x, y);
          }
          ctx.strokeStyle = '#29c7ff';
          ctx.lineWidth = 1.5;
          ctx.stroke();
          ctx.lineTo(specW, specH);
          ctx.lineTo(0, specH);
          ctx.closePath();
          ctx.fillStyle = grad;
          ctx.fill();
        }

        // Optional overlay: legacy 64-bin point-sampled trace (demonstrates narrow-carrier loss)
        if (pipeline === 'worker_iq' && showLegacyOverlay && latestLegacyRef.current.length === 64) {
          const leg = latestLegacyRef.current;
          ctx.save();
          ctx.setLineDash([4, 3]);
          ctx.strokeStyle = 'rgba(255, 92, 92, 0.85)';
          ctx.lineWidth = 1.25;
          ctx.beginPath();
          for (let i = 0; i < 64; i++) {
            const x = (i / 63) * specW;
            const y = specH - 10 - (leg[i] / 255) * (specH - 18);
            if (i === 0) ctx.moveTo(x, y);
            else ctx.lineTo(x, y);
          }
          ctx.stroke();
          ctx.restore();
        }
      }

      // Scroll waterfall by queued incoming rows
      const wctx = wfCanvas.getContext('2d');
      const queued = pendingWfRowsRef.current;
      if (wctx && queued.length > 0) {
        while (queued.length > 0) {
          const row = queued.shift()!;
          // Scroll existing waterfall down by 1 pixel
          wctx.drawImage(wfCanvas, 0, 0, wfW, wfH - 1, 0, 1, wfW, wfH - 1);
          const img = wctx.createImageData(wfW, 1);
          const data = img.data;
          const n = row.length;
          for (let x = 0; x < wfW; x++) {
            const binIdx = Math.min(n - 1, Math.floor((x * n) / wfW));
            const val = row[binIdx];
            const lutIdx = val * 4;
            const p = x * 4;
            data[p] = WATERFALL_LUT[lutIdx];
            data[p + 1] = WATERFALL_LUT[lutIdx + 1];
            data[p + 2] = WATERFALL_LUT[lutIdx + 2];
            data[p + 3] = 255;
          }
          wctx.putImageData(img, 0, 0);
        }
      }
    };

    rafId = window.requestAnimationFrame(draw);
    return () => window.cancelAnimationFrame(rafId);
  }, [pipeline, tuneOffsetHz, demodMode, showLegacyOverlay]);

  const handleCanvasTuneClick = (e: React.MouseEvent<HTMLCanvasElement>) => {
    if (pipeline !== 'worker_iq') return;
    const rect = e.currentTarget.getBoundingClientRect();
    const frac = Math.max(0, Math.min(1, (e.clientX - rect.left) / rect.width));
    const effectiveSpan = Math.min(spanHz, sampleRateSps);
    const offset = Math.round(((frac - 0.5) * effectiveSpan) / 5000) * 5000;
    setTuneOffsetHz(offset);
  };

  const handleRunIntegrity = () => {
    workerRef.current?.postMessage({ type: 'integrity' });
  };

  // Live bandwidth calculation comparing current configs
  const bwSummary = useMemo(() => {
    const specEst = estimateSpectrumBandwidthKbps(displayBins, targetFps);
    const iqCu8 = estimateIqBandwidthMbps(sampleRateSps, 2);
    const iqCs16 = estimateIqBandwidthMbps(sampleRateSps, 4);
    const orcaAudioKbps = (1952 * 50 * 8) / 1000; // 48 kHz mono s16le + 32B header @ 50 pkt/s
    return { specEst, iqCu8, iqCs16, orcaAudioKbps };
  }, [displayBins, targetFps, sampleRateSps]);

  const rbwHz = sampleRateSps / fftSize;

  return (
    <div className="space-y-4">
      {/* Prototype Isolation Banner */}
      <div className="rounded border border-[#ff9a2e]/45 bg-[#1b1206] px-4 py-3 flex flex-col sm:flex-row sm:items-center justify-between gap-3">
        <div className="flex items-start gap-2.5 text-xs text-[#ffd7a8]">
          <ShieldAlert className="w-4 h-4 text-[#ff9a2e] shrink-0 mt-0.5" />
          <div>
            <span className="font-semibold text-[#ff9a2e] uppercase tracking-wider">
              Simulated Browser-DSP Prototype — Isolated From Device Controls
            </span>
            <p className="text-[#c9b49a] mt-0.5 leading-relaxed">
              Evaluates (1) preview-only binary spectrum streaming (<code className="text-[#29c7ff]">WS /api/preview/spectrum/stream</code>),
              (2) Web Worker FFT + WBFM/AM demodulation from synthetic CU8 IQ, and (3) existing unmodified Tab5 fallback
              (<code className="text-[#6bff00]">GET /api/spectrum</code> + <code className="text-[#6bff00]">WS /api/audio/stream</code>).
              No firmware files or device RF controls are modified.
            </p>
          </div>
        </div>
        <div className="flex items-center gap-2 shrink-0">
          <button
            type="button"
            onClick={() => setRunning((r) => !r)}
            className={`min-h-[38px] inline-flex items-center gap-1.5 rounded px-3 text-xs font-semibold border transition-colors ${
              running
                ? 'border-[#6bff00]/50 bg-[#0d2415] text-[#6bff00]'
                : 'border-[#00bcff]/30 bg-[#0b1623] text-[#9eb6c7]'
            }`}
          >
            {running ? <Square className="w-3.5 h-3.5" /> : <Play className="w-3.5 h-3.5" />}
            {running ? 'Pause Stream' : 'Resume Stream'}
          </button>
          <button
            type="button"
            onClick={handleRunIntegrity}
            className="min-h-[38px] inline-flex items-center gap-1.5 rounded border border-[#00bcff]/45 bg-[#0b1f30] px-3 text-xs font-semibold text-[#29c7ff] hover:border-[#00bcff]"
          >
            <CheckCircle2 className="w-3.5 h-3.5" />
            Run Integrity Checks
          </button>
        </div>
      </div>

      {/* Pipeline Mode Selector */}
      <div className="grid grid-cols-1 md:grid-cols-3 gap-2.5">
        {[
          {
            id: 'worker_iq' as const,
            title: 'Browser Worker IQ DSP',
            badge: 'SIMULATED CU8',
            desc: 'Web Worker Radix-2 FFT + click-to-tune WBFM/AM demod + Web Audio',
            icon: Cpu,
          },
          {
            id: 'preview_orcs_ws' as const,
            title: 'Binary Spectrum WS (ORCS v1)',
            badge: 'PREVIEW WS',
            desc: '32B header + peak-decimated u8 bins over /api/preview/spectrum/stream',
            icon: Wifi,
          },
          {
            id: 'device_fallback' as const,
            title: 'Device FFT & Audio Fallback',
            badge: connectionMode === 'hardware' ? 'LIVE DEVICE' : 'CURRENT API',
            desc: 'Existing 64-byte GET /api/spectrum + ORCA WS /api/audio/stream',
            icon: Radio,
          },
        ].map((item) => {
          const Icon = item.icon;
          const active = pipeline === item.id;
          return (
            <button
              key={item.id}
              type="button"
              onClick={() => setPipeline(item.id)}
              className={`rounded border p-3 text-left transition-colors ${
                active
                  ? 'border-[#00bcff] bg-[#0b1d2c]'
                  : 'border-[#00bcff]/20 bg-[#070f18] hover:border-[#00bcff]/45'
              }`}
            >
              <div className="flex items-center justify-between gap-2">
                <span className="inline-flex items-center gap-1.5 orc-display text-sm font-semibold text-white">
                  <Icon className="w-4 h-4 text-[#29c7ff]" />
                  {item.title}
                </span>
                <span
                  className={`text-[10px] orc-tabular font-semibold ${
                    active ? 'text-[#6bff00]' : 'text-[#8fa6b8]'
                  }`}
                >
                  {item.badge}
                </span>
              </div>
              <p className="text-[11px] text-[#8fa6b8] mt-1">{item.desc}</p>
            </button>
          );
        })}
      </div>

      {/* Main Spectrum + Waterfall + Controls Grid */}
      <div className="grid grid-cols-1 xl:grid-cols-12 gap-4">
        {/* Left: High-Res Spectrum & Scrolling Waterfall */}
        <section className="xl:col-span-8 rounded border border-[#00bcff]/25 bg-[#070f18] p-3.5 space-y-3">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <div>
              <h2 className="orc-display text-sm font-semibold tracking-wide text-white flex items-center gap-2">
                <Activity className="w-4 h-4 text-[#29c7ff]" />
                {pipeline === 'worker_iq'
                  ? 'BROWSER WORKER SPECTRUM & WATERFALL (SYNTHETIC CU8 IQ)'
                  : pipeline === 'preview_orcs_ws'
                    ? 'BINARY SPECTRUM FRAME STREAM (PREVIEW ORCS v1)'
                    : 'CURRENT FIRMWARE SPECTRUM FALLBACK (64-BYTE HTTP)'}
              </h2>
              <p className="text-[11px] text-[#7c96aa] orc-tabular mt-0.5">
                IQ Rate: <span className="text-[#d4e1ec]">{formatRate(sampleRateSps)}</span> ·
                RF Span: <span className="text-[#d4e1ec]">{(Math.min(spanHz, sampleRateSps) / 1000).toFixed(0)} kHz</span> ·
                FFT: <span className="text-[#d4e1ec]">{fftSize}-pt</span> (RBW {rbwHz.toFixed(0)} Hz) ·
                Display: <span className="text-[#29c7ff]">{pipeline === 'device_fallback' ? 64 : displayBins} bins</span>
              </p>
            </div>

            {pipeline === 'worker_iq' && (
              <label className="inline-flex items-center gap-2 text-[11px] text-[#c7d6e3] cursor-pointer">
                <input
                  type="checkbox"
                  checked={showLegacyOverlay}
                  onChange={(e) => setShowLegacyOverlay(e.target.checked)}
                  className="accent-[#ff5c5c]"
                />
                Overlay legacy 64-bin point-sample (red dashed)
              </label>
            )}
          </div>

          {pipeline === 'preview_orcs_ws' && metrics.wsState === 'unavailable' && (
            <div className="rounded border border-[#ff9a2e]/40 bg-[#1a1106] px-3 py-2 text-xs text-[#ffd29d]">
              Preview WebSocket <code>/api/preview/spectrum/stream</code> is not present on real Tab5 hardware.
              Switch to <strong>Device FFT &amp; Audio Fallback</strong> for live hardware telemetry or <strong>Browser Worker IQ DSP</strong> for offline simulation.
            </div>
          )}

          {/* Spectrum Canvas */}
          <div className="space-y-1">
            <canvas
              ref={specCanvasRef}
              onClick={handleCanvasTuneClick}
              className={`w-full h-[210px] rounded border border-[#00bcff]/20 bg-[#050b12] block ${
                pipeline === 'worker_iq' ? 'cursor-crosshair' : ''
              }`}
            />
            <div className="flex items-center justify-between text-[10px] orc-tabular text-[#6d8699] px-1">
              <span>-{((Math.min(spanHz, sampleRateSps) / 2) / 1000).toFixed(0)} kHz</span>
              <span>
                {pipeline === 'worker_iq'
                  ? `Click spectrum to tune browser VFO · Offset ${formatKhz(tuneOffsetHz)}`
                  : 'Center 0 kHz'}
              </span>
              <span>+{((Math.min(spanHz, sampleRateSps) / 2) / 1000).toFixed(0)} kHz</span>
            </div>
            <canvas
              ref={wfCanvasRef}
              onClick={handleCanvasTuneClick}
              className={`w-full h-[175px] rounded border border-[#00bcff]/20 bg-[#04080e] block ${
                pipeline === 'worker_iq' ? 'cursor-crosshair' : ''
              }`}
            />
          </div>

          {/* Quick Synthetic Carrier Presets + Browser Listening vs Device Audio Fallback */}
          <div className="grid grid-cols-1 md:grid-cols-2 gap-3 pt-1">
            <div className="rounded border border-[#00bcff]/15 bg-[#050c14] p-3 space-y-2">
              <div className="text-[11px] font-semibold uppercase tracking-wider text-[#8fa6b8]">
                Synthetic RF Carriers (Click to Tune Browser VFO)
              </div>
              <div className="flex flex-wrap gap-1.5">
                {DEFAULT_SYNTH_CARRIERS.map((car) => {
                  const isTuned = Math.abs(tuneOffsetHz - car.offsetHz) < 8000;
                  return (
                    <button
                      key={car.id}
                      type="button"
                      disabled={pipeline !== 'worker_iq'}
                      onClick={() => {
                        setTuneOffsetHz(car.offsetHz);
                        if (car.kind === 'wbfm') setDemodMode('wbfm');
                        else if (car.kind === 'am') setDemodMode('am');
                      }}
                      className={`min-h-[34px] rounded border px-2.5 text-[11px] orc-tabular transition-colors disabled:opacity-40 ${
                        isTuned && pipeline === 'worker_iq'
                          ? 'border-[#6bff00]/70 bg-[#0f2617] text-[#6bff00]'
                          : 'border-[#00bcff]/25 bg-[#091522] text-[#c7d6e3] hover:border-[#00bcff]'
                      }`}
                    >
                      {car.label}
                    </button>
                  );
                })}
              </div>
            </div>

            <div className="rounded border border-[#00bcff]/15 bg-[#050c14] p-3 space-y-2">
              <div className="text-[11px] font-semibold uppercase tracking-wider text-[#8fa6b8]">
                Listening Output (Mutually Exclusive)
              </div>
              <div className="flex flex-wrap items-center gap-2">
                <button
                  type="button"
                  disabled={pipeline !== 'worker_iq'}
                  onClick={handleToggleBrowserAudio}
                  className={`min-h-[38px] inline-flex items-center gap-1.5 rounded border px-3 text-xs font-semibold transition-colors disabled:opacity-40 ${
                    browserAudioOn
                      ? 'border-[#6bff00] bg-[#102917] text-[#6bff00]'
                      : 'border-[#00bcff]/40 bg-[#0a1b2b] text-[#29c7ff]'
                  }`}
                >
                  <Volume2 className="w-3.5 h-3.5" />
                  {browserAudioOn ? `Stop Browser ${demodMode.toUpperCase()}` : `Listen Browser ${demodMode.toUpperCase()}`}
                </button>
                <button
                  type="button"
                  onClick={handleToggleDeviceFallbackAudio}
                  className={`min-h-[38px] inline-flex items-center gap-1.5 rounded border px-3 text-xs font-semibold transition-colors ${
                    deviceAudioState === 'live'
                      ? 'border-[#6bff00] bg-[#102917] text-[#6bff00]'
                      : 'border-[#00bcff]/30 bg-[#091420] text-[#c7d6e3] hover:border-[#00bcff]'
                  }`}
                >
                  <Headphones className="w-3.5 h-3.5" />
                  Device Audio Fallback ({deviceAudioState})
                </button>
              </div>
            </div>
          </div>
        </section>

        {/* Right: Parameter Controls + Live Measured Benchmarks */}
        <aside className="xl:col-span-4 space-y-4">
          {/* Separated SDR Pipeline Controls */}
          <div className="rounded border border-[#00bcff]/25 bg-[#070f18] p-3.5 space-y-3">
            <h3 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff] uppercase">
              Separated Pipeline Parameters
            </h3>

            <div className="grid grid-cols-2 gap-2.5 text-xs">
              <label className="space-y-1">
                <span className="text-[11px] text-[#8fa6b8]">Receiver IQ Rate</span>
                <select
                  value={sampleRateSps}
                  onChange={(e) => setSampleRateSps(Number(e.target.value))}
                  disabled={pipeline === 'device_fallback'}
                  className="w-full min-h-[36px] rounded border border-[#00bcff]/30 bg-[#050c14] px-2 text-white orc-tabular disabled:opacity-45"
                >
                  <option value={240_000}>240 kS/s (LoRa/FT8)</option>
                  <option value={480_000}>480 kS/s (Decimated)</option>
                  <option value={960_000}>960 kS/s (Tab5 Default)</option>
                  <option value={1_440_000}>1.44 MS/s (rtl_tcp Cap)</option>
                  <option value={2_048_000}>2.048 MS/s (ADS-B)</option>
                </select>
              </label>

              <label className="space-y-1">
                <span className="text-[11px] text-[#8fa6b8]">Visible RF Span</span>
                <select
                  value={Math.min(spanHz, sampleRateSps)}
                  onChange={(e) => setSpanHz(Number(e.target.value))}
                  disabled={pipeline === 'device_fallback'}
                  className="w-full min-h-[36px] rounded border border-[#00bcff]/30 bg-[#050c14] px-2 text-white orc-tabular disabled:opacity-45"
                >
                  {[240_000, 480_000, 960_000, 1_440_000, 2_048_000]
                    .filter((s) => s <= sampleRateSps)
                    .map((s) => (
                      <option key={s} value={s}>
                        {(s / 1000).toFixed(0)} kHz
                      </option>
                    ))}
                </select>
              </label>

              <label className="space-y-1">
                <span className="text-[11px] text-[#8fa6b8]">FFT Size</span>
                <select
                  value={fftSize}
                  onChange={(e) => setFftSize(Number(e.target.value))}
                  disabled={pipeline === 'device_fallback'}
                  className="w-full min-h-[36px] rounded border border-[#00bcff]/30 bg-[#050c14] px-2 text-white orc-tabular disabled:opacity-45"
                >
                  <option value={512}>512-pt</option>
                  <option value={1024}>1024-pt</option>
                  <option value={2048}>2048-pt (Tab5 native)</option>
                  {pipeline === 'worker_iq' && <option value={4096}>4096-pt</option>}
                </select>
              </label>

              <label className="space-y-1">
                <span className="text-[11px] text-[#8fa6b8]">Display Bins</span>
                <select
                  value={displayBins}
                  onChange={(e) => setDisplayBins(Number(e.target.value))}
                  disabled={pipeline === 'device_fallback'}
                  className="w-full min-h-[36px] rounded border border-[#00bcff]/30 bg-[#050c14] px-2 text-white orc-tabular disabled:opacity-45"
                >
                  <option value={64}>64 bins</option>
                  <option value={256}>256 bins</option>
                  <option value={512}>512 bins</option>
                  <option value={1024}>1024 bins</option>
                </select>
              </label>

              <label className="space-y-1">
                <span className="text-[11px] text-[#8fa6b8]">Target Refresh</span>
                <select
                  value={targetFps}
                  onChange={(e) => setTargetFps(Number(e.target.value))}
                  disabled={pipeline === 'device_fallback'}
                  className="w-full min-h-[36px] rounded border border-[#00bcff]/30 bg-[#050c14] px-2 text-white orc-tabular disabled:opacity-45"
                >
                  <option value={10}>10 fps</option>
                  <option value={20}>20 fps</option>
                  <option value={30}>30 fps</option>
                </select>
              </label>

              <label className="space-y-1">
                <span className="text-[11px] text-[#8fa6b8]">Browser Demod</span>
                <select
                  value={demodMode}
                  onChange={(e) => setDemodMode(e.target.value as DemodMode)}
                  disabled={pipeline !== 'worker_iq'}
                  className="w-full min-h-[36px] rounded border border-[#00bcff]/30 bg-[#050c14] px-2 text-white orc-tabular disabled:opacity-45"
                >
                  <option value="wbfm">WBFM (75 µs)</option>
                  <option value="am">AM Envelope + AGC</option>
                  <option value="none">Spectrum Only</option>
                </select>
              </label>
            </div>

            {pipeline === 'worker_iq' && (
              <div className="flex items-center justify-between text-xs pt-1 border-t border-[#00bcff]/15">
                <span className="text-[#8fa6b8]">Welch Windows</span>
                <div className="flex gap-1">
                  {[1, 2, 4].map((w) => (
                    <button
                      key={w}
                      type="button"
                      onClick={() => setWelchWindows(w)}
                      className={`min-h-[30px] px-2.5 rounded border orc-tabular ${
                        welchWindows === w
                          ? 'border-[#00bcff] bg-[#0e2638] text-[#29c7ff]'
                          : 'border-[#00bcff]/20 text-[#8fa6b8]'
                      }`}
                    >
                      {w}x
                    </button>
                  ))}
                </div>
              </div>
            )}
          </div>

          {/* Live Measured Performance Telemetry */}
          <div className="rounded border border-[#00bcff]/25 bg-[#070f18] p-3.5 space-y-2.5">
            <h3 className="orc-display text-xs font-semibold tracking-wider text-[#6bff00] uppercase">
              Live Browser Measurements (Simulated Source)
            </h3>
            <div className="grid grid-cols-2 gap-2 text-xs orc-tabular">
              <div className="rounded bg-[#050c14] border border-[#00bcff]/15 p-2">
                <div className="text-[10px] text-[#7c96aa]">Canvas Render</div>
                <div className="text-sm font-semibold text-white">
                  {metrics.renderFps.toFixed(1)} fps
                </div>
              </div>
              <div className="rounded bg-[#050c14] border border-[#00bcff]/15 p-2">
                <div className="text-[10px] text-[#7c96aa]">
                  {pipeline === 'worker_iq' ? 'Worker Throughput' : 'Measured Wire Rate'}
                </div>
                <div className="text-sm font-semibold text-[#29c7ff]">
                  {pipeline === 'worker_iq'
                    ? `${metrics.throughputMsps.toFixed(2)} MS/s`
                    : `${metrics.wireKbps.toFixed(1)} kbps`}
                </div>
              </div>
              <div className="rounded bg-[#050c14] border border-[#00bcff]/15 p-2">
                <div className="text-[10px] text-[#7c96aa]">Worker FFT / Demod</div>
                <div className="text-sm font-semibold text-white">
                  {pipeline === 'worker_iq'
                    ? `${metrics.workerFftMs.toFixed(2)} / ${metrics.workerDemodMs.toFixed(2)} ms`
                    : 'Offloaded'}
                </div>
              </div>
              <div className="rounded bg-[#050c14] border border-[#00bcff]/15 p-2">
                <div className="text-[10px] text-[#7c96aa]">Frames / Dropped</div>
                <div className="text-sm font-semibold text-white">
                  {metrics.framesReceived} /{' '}
                  <span className={metrics.droppedFrames > 0 ? 'text-[#ff9a2e]' : 'text-[#6bff00]'}>
                    {metrics.droppedFrames}
                  </span>
                </div>
              </div>
            </div>
            <div className="text-[11px] text-[#7c96aa] orc-tabular flex justify-between pt-1 border-t border-[#00bcff]/15">
              <span>Worker Msg Latency: {metrics.workerRoundTripMs.toFixed(2)} ms</span>
              <span>Peak: {formatKhz(metrics.strongestOffsetHz)}</span>
            </div>
          </div>

          {/* Live Link Budget Estimator */}
          <div className="rounded border border-[#00bcff]/25 bg-[#070f18] p-3.5 space-y-2">
            <h3 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff] uppercase">
              Estimated Link Budget (Current Settings)
            </h3>
            <div className="space-y-1.5 text-[11px] orc-tabular">
              <div className="flex justify-between">
                <span className="text-[#8fa6b8]">
                  ORCS v1 ({displayBins}B @ {targetFps} fps)
                </span>
                <span className="text-[#6bff00]">
                  {bwSummary.specEst.wireKbps.toFixed(1)} kbps
                </span>
              </div>
              <div className="flex justify-between">
                <span className="text-[#8fa6b8]">ORCA v1 Audio (48k mono s16)</span>
                <span className="text-[#6bff00]">{bwSummary.orcaAudioKbps.toFixed(1)} kbps</span>
              </div>
              <div className="flex justify-between">
                <span className="text-[#8fa6b8]">Raw CU8 IQ ({formatRate(sampleRateSps)})</span>
                <span
                  className={
                    bwSummary.iqCu8.wireMbps > 20 ? 'text-[#ff9a2e]' : 'text-[#29c7ff]'
                  }
                >
                  {bwSummary.iqCu8.rawMBps.toFixed(2)} MB/s ({bwSummary.iqCu8.wireMbps.toFixed(1)} Mbps)
                </span>
              </div>
              <div className="flex justify-between">
                <span className="text-[#8fa6b8]">Raw CS16 IQ ({formatRate(sampleRateSps)})</span>
                <span className="text-[#ff9a2e]">
                  {bwSummary.iqCs16.rawMBps.toFixed(2)} MB/s ({bwSummary.iqCs16.wireMbps.toFixed(1)} Mbps)
                </span>
              </div>
              <p className="text-[10px] text-[#6d8699] pt-1 leading-relaxed">
                Repo-measured Tab5 C6 SDIO Wi-Fi ceiling: ~3.5 MB/s (28 Mbps) raw TCP (CHANGELOG.md:516).
                2.4 MS/s CU8 (~4.8 MB/s raw) exceeds C6 Wi-Fi; decimated 240–960 kS/s IQ or binary ORCS
                spectrum frames fit with wide margin.
              </p>
            </div>
          </div>
        </aside>
      </div>

      {/* Integrity Self-Test Results */}
      {integrity && (
        <section className="rounded border border-[#00bcff]/25 bg-[#070f18] p-3.5 space-y-2">
          <div className="flex items-center justify-between">
            <h3 className="orc-display text-xs font-semibold tracking-wider uppercase text-white">
              In-Browser Worker DSP Integrity Suite
            </h3>
            <span
              className={`text-xs font-semibold orc-tabular ${
                integrity.passed ? 'text-[#6bff00]' : 'text-[#ff5c5c]'
              }`}
            >
              {integrity.passed ? 'ALL CHECKS PASSED' : 'FAILURES DETECTED'}
            </span>
          </div>
          <div className="grid grid-cols-1 md:grid-cols-2 gap-2">
            {integrity.checks.map((chk) => (
              <div
                key={chk.name}
                className="rounded border border-[#00bcff]/15 bg-[#050c14] p-2.5 flex items-start gap-2 text-xs"
              >
                {chk.pass ? (
                  <CheckCircle2 className="w-4 h-4 text-[#6bff00] shrink-0 mt-0.5" />
                ) : (
                  <XCircle className="w-4 h-4 text-[#ff5c5c] shrink-0 mt-0.5" />
                )}
                <div>
                  <div className="font-medium text-white">{chk.name}</div>
                  <div className="text-[11px] orc-tabular text-[#8fa6b8] mt-0.5">{chk.detail}</div>
                </div>
              </div>
            ))}
          </div>
        </section>
      )}
    </div>
  );
};

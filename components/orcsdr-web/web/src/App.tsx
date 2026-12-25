import React, { useCallback, useEffect, useRef, useState } from 'react';
import { AppShell } from './components/AppShell';
import { FmDashboardPage } from './pages/FmDashboardPage';
import { AmDashboardPage } from './pages/AmDashboardPage';
import { ShortwaveDashboardPage } from './pages/ShortwaveDashboardPage';
import { Ft8DashboardPage } from './pages/Ft8DashboardPage';
import { LoraDashboardPage } from './pages/LoraDashboardPage';
import { AdsbDashboardPage } from './pages/AdsbDashboardPage';
import { SstvDashboardPage } from './pages/SstvDashboardPage';
import { AcarsDashboardPage } from './pages/AcarsDashboardPage';
import { AisDashboardPage } from './pages/AisDashboardPage';
import { HomeDashboardPage } from './pages/HomeDashboardPage';
import { WeatherDashboardPage } from './pages/WeatherDashboardPage';
import { MarineDashboardPage } from './pages/MarineDashboardPage';
import { SatelliteDashboardPage } from './pages/SatelliteDashboardPage';
import { CbDashboardPage } from './pages/CbDashboardPage';
import { AirbandDashboardPage } from './pages/AirbandDashboardPage';
import { PocsagDashboardPage } from './pages/PocsagDashboardPage';
import { P25DashboardPage } from './pages/P25DashboardPage';
import { DigitalVoiceDashboardPage } from './pages/DigitalVoiceDashboardPage';
import { RfLabDashboardPage } from './pages/RfLabDashboardPage';
import { VisualizerDashboardPage } from './pages/VisualizerDashboardPage';
import { DeadAirDashboardPage } from './pages/DeadAirDashboardPage';
import { WifiAnalysisDashboardPage } from './pages/WifiAnalysisDashboardPage';
import { SettingsDashboardPage } from './pages/SettingsDashboardPage';
import { DashboardWipPage } from './pages/DashboardWipPage';
import { DspLabPrototypePage } from './pages/DspLabPrototypePage';
import { RecorderPage } from './pages/RecorderPage';
import { DASHBOARDS, findDashboard } from './data/dashboards';
import {
  fetchPreviewState,
  fetchSpectrum,
  fetchStatus,
  sendFirmwareAction,
  sendPreviewAcarsCommand,
  sendPreviewAdsbCommand,
  sendPreviewAisCommand,
  sendPreviewAmCommand,
  sendPreviewDashboardCommand,
  sendPreviewFmCommand,
  sendPreviewFt8Command,
  sendPreviewLoraCommand,
  sendPreviewShortwaveCommand,
  sendPreviewSstvCommand,
  type AdsbCommandPayload,
  type AisCommandPayload,
  type FirmwareActionResult,
  type ShortwaveCommandPayload,
} from './services/api';
import { OrcWebAudioController } from './services/orcaAudio';
import { SpectrumInterpolator } from './utils/spectrumFrameClock';
import type {
  AudioStreamState,
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  PreviewState,
} from './types/orcsdr';

const VALID_IDS = new Set<string>(DASHBOARDS.map((d) => d.id));
type ActiveViewId = DashboardId | 'dsp_lab' | 'recorder';

function readHashDashboard(): ActiveViewId {
  const raw = window.location.hash.replace(/^#\/?/, '').trim().toLowerCase();
  if (raw === 'dsp_lab') return 'dsp_lab';
  if (raw === 'recorder') return 'recorder';
  if (VALID_IDS.has(raw)) {
    return raw as DashboardId;
  }
  return 'home';
}

function formatActionError(res: FirmwareActionResult): string {
  if (res.status === 403) {
    return `Action "${res.command}" blocked (403 origin rejected — open web UI from device origin http://orcsdr.local or http://<device-ip>).`;
  }
  if (res.status === 409) {
    return `Receiver busy (409) while dispatching "${res.command}" after ${res.retries} retries — try again.`;
  }
  if (res.status === 400) {
    return `Command "${res.command}" rejected by firmware (400 ${res.message}).`;
  }
  if (res.status === 0) {
    return `Unable to reach receiver for "${res.command}" (${res.message}).`;
  }
  return `Action "${res.command}" failed (HTTP ${res.status}: ${res.message}).`;
}

export const App: React.FC = () => {
  const [activeId, setActiveId] = useState<ActiveViewId>(readHashDashboard);
  const [status, setStatus] = useState<FirmwareStatus | null>(null);
  const [preview, setPreview] = useState<PreviewState | null>(null);
  const [connectionMode, setConnectionMode] = useState<ConnectionMode>('connecting');
  const [rttMs, setRttMs] = useState<number | null>(null);
  const [stale, setStale] = useState(false);
  const [audioState, setAudioState] = useState<AudioStreamState>('off');
  const [actionError, setActionError] = useState<string | null>(null);
  const [localRecentIds, setLocalRecentIds] = useState<DashboardId[]>(['fm', 'ais', 'adsb', 'acars']);

  const binsRef = useRef<Float32Array>(new Float32Array(64));
  const interpolatorRef = useRef<SpectrumInterpolator>(new SpectrumInterpolator(64, 250));
  const lastSpectrumPushRef = useRef<number>(0);
  const previewBinsWsOpenRef = useRef<boolean>(false);
  const lastFreshRef = useRef<number>(0);
  const statusBusyRef = useRef<boolean>(false);
  const specBusyRef = useRef<boolean>(false);
  // Probe /api/preview/state once on connect; stop polling on 404 to preserve ESP32-P4 httpd sockets (max_open_sockets=5).
  const previewProbeRef = useRef<'unknown' | 'available' | 'absent'>('unknown');
  const audioRef = useRef<OrcWebAudioController | null>(null);

  // Sync browser hash navigation
  useEffect(() => {
    const onHashChange = () => {
      setActiveId(readHashDashboard());
    };
    window.addEventListener('hashchange', onHashChange);
    return () => window.removeEventListener('hashchange', onHashChange);
  }, []);

  // Initialize ORCA WebSocket audio controller wrapping untouched /web_audio.js
  useEffect(() => {
    const ctrl = new OrcWebAudioController((next) => setAudioState(next));
    audioRef.current = ctrl;
    const handlePageHide = () => ctrl.stop();
    window.addEventListener('pagehide', handlePageHide);
    return () => {
      window.removeEventListener('pagehide', handlePageHide);
      ctrl.stop();
    };
  }, []);

  const refreshStatus = useCallback(async () => {
    if (statusBusyRef.current) return;
    statusBusyRef.current = true;
    try {
      const shouldQueryPreview = previewProbeRef.current !== 'absent';
      const statusPromise = fetchStatus();
      const previewPromise = shouldQueryPreview ? fetchPreviewState() : Promise.resolve(null);
      const [{ status: nextStatus, rttMs: rtt }, previewProbe] = await Promise.all([
        statusPromise,
        previewPromise,
      ]);

      setStatus(nextStatus);
      setRttMs(rtt);
      lastFreshRef.current = Date.now();
      setStale(false);

      if (previewProbe !== null) {
        if (previewProbe.available && previewProbe.state?.simulated) {
          previewProbeRef.current = 'available';
          setPreview(previewProbe.state);
          setConnectionMode('simulated');
        } else if (previewProbe.status === 404) {
          // Confirmed real Tab5 / ESP32-P4 firmware without preview simulator routes
          previewProbeRef.current = 'absent';
          setPreview(null);
          setConnectionMode('hardware');
        } else {
          setPreview(null);
          setConnectionMode('hardware');
        }
      } else {
        setConnectionMode('hardware');
      }

      if (
        Array.isArray(nextStatus.spectrum) &&
        nextStatus.spectrum.length > 0 &&
        performance.now() - lastSpectrumPushRef.current > 500
      ) {
        const nowMs = performance.now();
        interpolatorRef.current.pushSnapshot(nextStatus.spectrum, nowMs, { isUint8: true });
        lastSpectrumPushRef.current = nowMs;
      }
    } catch {
      // On disconnect, re-probe preview capability once the device comes back
      previewProbeRef.current = 'unknown';
      if (lastFreshRef.current === 0) {
        setConnectionMode('disconnected');
      } else if (Date.now() - lastFreshRef.current > 3500) {
        setConnectionMode('disconnected');
        setStale(true);
      }
    } finally {
      statusBusyRef.current = false;
    }
  }, []);

  const refreshSpectrum = useCallback(async () => {
    if (specBusyRef.current) return;
    specBusyRef.current = true;
    try {
      const data = await fetchSpectrum();
      // Real firmware returns 0 bytes before first FFT publish (web_console.cpp:490); keep prior bins gracefully.
      if (data.length > 0) {
        const nowMs = performance.now();
        interpolatorRef.current.pushSnapshot(data, nowMs, { isUint8: true });
        lastSpectrumPushRef.current = nowMs;
      }
    } catch {
      // Handled by status staleness watchdog
    } finally {
      specBusyRef.current = false;
    }
  }, []);

  // VSync 60 FPS spectrum interpolation clock: samples smooth intermediate frames into binsRef.current
  // across the full inter-arrival window (eliminates burst-and-freeze artifacts on both 4Hz hardware and 30Hz preview).
  useEffect(() => {
    let rafId = 0;
    const tick = (nowMs: number) => {
      if (!document.hidden) {
        interpolatorRef.current.sample(nowMs, binsRef.current);
      }
      rafId = window.requestAnimationFrame(tick);
    };
    rafId = window.requestAnimationFrame(tick);
    return () => window.cancelAnimationFrame(rafId);
  }, []);

  // In simulated preview mode only, connect to lightweight 30 Hz binary WS (/api/preview/bins) for
  // ultra-responsive RF motion. Never opened on real Tab5 hardware (preserves ESP32-P4 5-socket budget).
  useEffect(() => {
    if (connectionMode !== 'simulated') {
      previewBinsWsOpenRef.current = false;
      return;
    }
    let closed = false;
    let ws: WebSocket | null = null;
    let retryTimer: number | null = null;

    const connect = () => {
      if (closed || document.hidden) return;
      try {
        const proto = window.location.protocol === 'https:' ? 'wss:' : 'ws:';
        ws = new WebSocket(`${proto}//${window.location.host}/api/preview/bins`);
        ws.binaryType = 'arraybuffer';
        ws.onopen = () => {
          previewBinsWsOpenRef.current = true;
        };
        ws.onmessage = (evt) => {
          if (evt.data instanceof ArrayBuffer && evt.data.byteLength > 0) {
            const view = new Uint8Array(evt.data);
            const nowMs = performance.now();
            interpolatorRef.current.pushSnapshot(view, nowMs, { isUint8: true });
            lastSpectrumPushRef.current = nowMs;
          }
        };
        ws.onclose = () => {
          previewBinsWsOpenRef.current = false;
          if (!closed) {
            retryTimer = window.setTimeout(connect, 1500);
          }
        };
        ws.onerror = () => {
          previewBinsWsOpenRef.current = false;
        };
      } catch {
        previewBinsWsOpenRef.current = false;
      }
    };

    const onVis = () => {
      if (document.hidden) {
        previewBinsWsOpenRef.current = false;
        ws?.close();
        ws = null;
      } else if (!ws || ws.readyState === WebSocket.CLOSED) {
        connect();
      }
    };

    connect();
    document.addEventListener('visibilitychange', onVis);
    return () => {
      closed = true;
      previewBinsWsOpenRef.current = false;
      document.removeEventListener('visibilitychange', onVis);
      if (retryTimer !== null) window.clearTimeout(retryTimer);
      ws?.close();
    };
  }, [connectionMode]);

  // Poll /api/status (1s active, 5s hidden) and /api/spectrum (250ms active, paused when hidden or preview WS open)
  // to protect ESP32-P4's small httpd socket budget (web_console.cpp:340 max_open_sockets = 5).
  useEffect(() => {
    void refreshStatus();
    void refreshSpectrum();
    let hiddenTickCount = 0;
    const statusTimer = window.setInterval(() => {
      if (document.hidden) {
        hiddenTickCount += 1;
        if (hiddenTickCount % 5 !== 0) return;
      } else {
        hiddenTickCount = 0;
      }
      void refreshStatus();
    }, 1000);
    const specTimer = window.setInterval(() => {
      if (document.hidden || previewBinsWsOpenRef.current) return;
      void refreshSpectrum();
    }, 250);
    const staleTimer = window.setInterval(() => {
      if (lastFreshRef.current > 0 && Date.now() - lastFreshRef.current > 3500) {
        setStale(true);
      }
    }, 1000);
    const onVis = () => {
      if (!document.hidden) {
        void refreshStatus();
        if (!previewBinsWsOpenRef.current) {
          void refreshSpectrum();
        }
      }
    };
    document.addEventListener('visibilitychange', onVis);

    return () => {
      window.clearInterval(statusTimer);
      window.clearInterval(specTimer);
      window.clearInterval(staleTimer);
      document.removeEventListener('visibilitychange', onVis);
    };
  }, [refreshStatus, refreshSpectrum]);

  const handleFirmwareAction = useCallback(
    async (cmd: string): Promise<void> => {
      const res = await sendFirmwareAction(cmd);
      if (!res.ok) {
        setActionError(formatActionError(res));
        return;
      }
      // HTTP 202 Accepted means queued in firmware CommandSlot (web_console.cpp:288),
      // not yet applied by main-loop drain (main.cpp:20966 every 400 ms).
      // Refresh authoritative /api/status to observe actual applied state.
      setActionError(null);
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handlePreviewFmAction = useCallback(
    async (action: string, value?: number | string | boolean) => {
      if (previewProbeRef.current === 'absent') return;
      const nextPreview = await sendPreviewFmCommand(action, value);
      if (nextPreview) {
        setPreview(nextPreview);
      }
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handlePreviewFt8Action = useCallback(
    async (action: string, value?: number | string | boolean) => {
      if (previewProbeRef.current === 'absent') return;
      const nextPreview = await sendPreviewFt8Command(action, value);
      if (nextPreview) {
        setPreview(nextPreview);
      }
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handlePreviewLoraAction = useCallback(
    async (action: string, value?: number | string | boolean) => {
      if (previewProbeRef.current === 'absent') return;
      const nextPreview = await sendPreviewLoraCommand(action, value);
      if (nextPreview) {
        setPreview(nextPreview);
      }
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handlePreviewAmAction = useCallback(
    async (action: string, value?: number | string | boolean) => {
      if (previewProbeRef.current === 'absent') return;
      const nextPreview = await sendPreviewAmCommand(action, value);
      if (nextPreview) {
        setPreview(nextPreview);
      }
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handlePreviewShortwaveAction = useCallback(
    async (action: string, payload?: ShortwaveCommandPayload) => {
      if (previewProbeRef.current === 'absent') return;
      const nextPreview = await sendPreviewShortwaveCommand(action, payload);
      if (nextPreview) {
        setPreview(nextPreview);
      }
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handlePreviewAdsbAction = useCallback(
    async (action: string, payload?: AdsbCommandPayload) => {
      if (previewProbeRef.current === 'absent') return;
      const nextPreview = await sendPreviewAdsbCommand(action, payload);
      if (nextPreview) {
        setPreview(nextPreview);
      }
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handlePreviewSstvAction = useCallback(
    async (action: string, value?: number | string | boolean) => {
      if (previewProbeRef.current === 'absent') return;
      const nextPreview = await sendPreviewSstvCommand(action, value);
      if (nextPreview) {
        setPreview(nextPreview);
      }
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handlePreviewAcarsAction = useCallback(
    async (action: string, value?: number | string | boolean) => {
      if (previewProbeRef.current === 'absent') return;
      const nextPreview = await sendPreviewAcarsCommand(action, value);
      if (nextPreview) {
        setPreview(nextPreview);
      }
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handlePreviewAisAction = useCallback(
    async (action: string, payload?: AisCommandPayload) => {
      if (previewProbeRef.current === 'absent') return;
      const nextPreview = await sendPreviewAisCommand(action, payload);
      if (nextPreview) {
        setPreview(nextPreview);
      }
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handlePreviewDashboardAction = useCallback(
    async (
      dashboard:
        | 'cb'
        | 'airband'
        | 'pocsag'
        | 'p25'
        | 'digital_voice'
        | 'rf_lab'
        | 'dead_air'
        | 'wifi_analysis'
        | 'settings',
      action: string,
      payload?: Record<string, unknown>,
    ) => {
      if (previewProbeRef.current === 'absent') return;
      const nextPreview = await sendPreviewDashboardCommand(dashboard, action, payload);
      if (nextPreview) {
        setPreview(nextPreview);
      }
      await refreshStatus();
    },
    [refreshStatus],
  );

  const handleSelectDashboard = useCallback(
    (id: ActiveViewId) => {
      setActiveId(id);
      if (window.location.hash !== `#/${id}`) {
        window.location.hash = `#/${id}`;
      }
      if (id === 'dsp_lab' || id === 'recorder') return; // Isolated views: never send firmware open=
      if (id !== 'home') {
        setLocalRecentIds((prev) => [id, ...prev.filter((x) => x !== id)].slice(0, 4));
      }
      const entry = findDashboard(id);
      if (entry.firmwareOpenSupported && connectionMode !== 'disconnected') {
        void handleFirmwareAction(`open=${id}`);
      }
    },
    [connectionMode, handleFirmwareAction],
  );

  const handleToggleListen = useCallback(() => {
    const ctrl = audioRef.current;
    if (!ctrl) return;
    if (ctrl.isActive()) {
      ctrl.stop();
    } else {
      ctrl.start();
    }
  }, []);

  const handleStopListen = useCallback(() => {
    audioRef.current?.stop();
  }, []);

  const activeEntry = findDashboard(activeId === 'dsp_lab' || activeId === 'recorder' ? 'fm' : activeId);

  return (
    <AppShell
      activeId={activeId}
      onSelectDashboard={handleSelectDashboard}
      status={status}
      connectionMode={connectionMode}
      rttMs={rttMs}
      stale={stale}
      audioState={audioState}
      actionError={actionError}
      onDismissActionError={() => setActionError(null)}
      onToggleListen={handleToggleListen}
      onVolumeUp={() => void handleFirmwareAction('volume_up')}
      onVolumeDown={() => void handleFirmwareAction('volume_down')}
      onSoundToggle={() => void handleFirmwareAction('sound_toggle')}
    >
      {activeId === 'fm' ? (
        <FmDashboardPage
          status={status}
          preview={preview}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onPreviewFmAction={handlePreviewFmAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'am' ? (
        <AmDashboardPage
          status={status}
          preview={preview}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onPreviewAmAction={handlePreviewAmAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'shortwave' ? (
        <ShortwaveDashboardPage
          status={status}
          preview={preview}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onPreviewShortwaveAction={handlePreviewShortwaveAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'ft8' ? (
        <Ft8DashboardPage
          status={status}
          preview={preview}
          connectionMode={connectionMode}
          onFirmwareAction={handleFirmwareAction}
          onPreviewFt8Action={handlePreviewFt8Action}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'lora' ? (
        <LoraDashboardPage
          status={status}
          preview={preview}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onPreviewLoraAction={handlePreviewLoraAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'adsb' ? (
        <AdsbDashboardPage
          status={status}
          preview={preview}
          connectionMode={connectionMode}
          onFirmwareAction={handleFirmwareAction}
          onPreviewAdsbAction={handlePreviewAdsbAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'sstv' ? (
        <SstvDashboardPage
          status={status}
          preview={preview}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onPreviewSstvAction={handlePreviewSstvAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'acars' ? (
        <AcarsDashboardPage
          status={status}
          preview={preview}
          connectionMode={connectionMode}
          stale={stale}
          onPreviewAcarsAction={handlePreviewAcarsAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'ais' ? (
        <AisDashboardPage
          status={status}
          ais={preview?.ais ?? null}
          connectionMode={connectionMode}
          stale={stale}
          onNavigate={handleSelectDashboard}
          onPreviewAisAction={handlePreviewAisAction}
        />
      ) : activeId === 'home' ? (
        <HomeDashboardPage
          status={status}
          connectionMode={connectionMode}
          audioState={audioState}
          localRecentIds={localRecentIds}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'weather' ? (
        <WeatherDashboardPage
          status={status}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'marine' ? (
        <MarineDashboardPage
          status={status}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'satellite' ? (
        <SatelliteDashboardPage
          status={status}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'cb' ? (
        <CbDashboardPage
          status={status}
          cb={preview?.cb ?? null}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onPreviewAction={(action, payload) => handlePreviewDashboardAction('cb', action, payload)}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'airband' ? (
        <AirbandDashboardPage
          status={status}
          airband={preview?.airband ?? null}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onPreviewAction={(action, payload) =>
            handlePreviewDashboardAction('airband', action, payload)
          }
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'pocsag' ? (
        <PocsagDashboardPage
          status={status}
          pocsag={preview?.pocsag ?? null}
          connectionMode={connectionMode}
          onPreviewAction={(action, payload) =>
            handlePreviewDashboardAction('pocsag', action, payload)
          }
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'p25' ? (
        <P25DashboardPage
          status={status}
          p25={preview?.p25 ?? null}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onPreviewAction={(action, payload) => handlePreviewDashboardAction('p25', action, payload)}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'digital_voice' ? (
        <DigitalVoiceDashboardPage
          status={status}
          dv={preview?.digital_voice ?? null}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onPreviewAction={(action, payload) =>
            handlePreviewDashboardAction('digital_voice', action, payload)
          }
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'rf_lab' ? (
        <RfLabDashboardPage
          status={status}
          rfLab={preview?.rf_lab ?? null}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onPreviewAction={(action, payload) =>
            handlePreviewDashboardAction('rf_lab', action, payload)
          }
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'visualizer' ? (
        <VisualizerDashboardPage
          status={status}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'dead_air' ? (
        <DeadAirDashboardPage
          status={status}
          deadAir={preview?.dead_air ?? null}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onPreviewAction={(action, payload) =>
            handlePreviewDashboardAction('dead_air', action, payload)
          }
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'wifi_analysis' ? (
        <WifiAnalysisDashboardPage
          wifi={preview?.wifi_analysis ?? null}
          connectionMode={connectionMode}
          onPreviewAction={(action, payload) =>
            handlePreviewDashboardAction('wifi_analysis', action, payload)
          }
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'settings' ? (
        <SettingsDashboardPage
          status={status}
          settings={preview?.settings ?? null}
          connectionMode={connectionMode}
          onFirmwareAction={handleFirmwareAction}
          onPreviewAction={(action, payload) =>
            handlePreviewDashboardAction('settings', action, payload)
          }
          onNavigate={handleSelectDashboard}
        />
      ) : activeId === 'recorder' ? (
        <RecorderPage connectionMode={connectionMode} />
      ) : activeId === 'dsp_lab' ? (
        <DspLabPrototypePage
          status={status}
          connectionMode={connectionMode}
          binsRef={binsRef}
          deviceAudioState={audioState}
          onToggleDeviceAudio={handleToggleListen}
          onStopDeviceAudio={handleStopListen}
        />
      ) : (
        <DashboardWipPage
          entry={activeEntry}
          status={status}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onOpenFm={() => handleSelectDashboard('fm')}
        />
      )}
    </AppShell>
  );
};

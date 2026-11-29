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
import { HomeDashboardPage } from './pages/HomeDashboardPage';
import { DashboardWipPage } from './pages/DashboardWipPage';
import { DspLabPrototypePage } from './pages/DspLabPrototypePage';
import { DASHBOARDS, findDashboard } from './data/dashboards';
import {
  fetchPreviewState,
  fetchSpectrum,
  fetchStatus,
  sendFirmwareAction,
  sendPreviewAcarsCommand,
  sendPreviewAdsbCommand,
  sendPreviewAmCommand,
  sendPreviewFmCommand,
  sendPreviewFt8Command,
  sendPreviewLoraCommand,
  sendPreviewShortwaveCommand,
  sendPreviewSstvCommand,
  type AdsbCommandPayload,
  type FirmwareActionResult,
  type ShortwaveCommandPayload,
} from './services/api';
import { OrcWebAudioController } from './services/orcaAudio';
import type {
  AudioStreamState,
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  PreviewState,
} from './types/orcsdr';

const VALID_IDS = new Set<string>(DASHBOARDS.map((d) => d.id));
type ActiveViewId = DashboardId | 'dsp_lab';

function readHashDashboard(): ActiveViewId {
  const raw = window.location.hash.replace(/^#\/?/, '').trim().toLowerCase();
  if (raw === 'dsp_lab') return 'dsp_lab';
  if (VALID_IDS.has(raw)) {
    return raw as DashboardId;
  }
  // Default to the real receiver home dashboard on hardware; ACARS remains preview-only.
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

  const binsRef = useRef<Float32Array>(new Float32Array(64));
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

      if (Array.isArray(nextStatus.spectrum) && nextStatus.spectrum.length > 0) {
        const arr = binsRef.current;
        for (let i = 0; i < Math.min(64, nextStatus.spectrum.length); i++) {
          arr[i] = (nextStatus.spectrum[i] ?? 0) / 255;
        }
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
        const arr = binsRef.current;
        for (let i = 0; i < Math.min(64, data.length); i++) {
          arr[i] = data[i] / 255;
        }
      }
    } catch {
      // Handled by status staleness watchdog
    } finally {
      specBusyRef.current = false;
    }
  }, []);

  // Poll /api/status (1s active, 5s hidden) and /api/spectrum (250ms active, paused when hidden)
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
      if (document.hidden) return;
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
        void refreshSpectrum();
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
    async (action: string, value?: number) => {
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

  const handleSelectDashboard = useCallback(
    (id: ActiveViewId) => {
      setActiveId(id);
      if (window.location.hash !== `#/${id}`) {
        window.location.hash = `#/${id}`;
      }
      if (id === 'dsp_lab') return; // Isolated prototype: never sends firmware open= command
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

  const activeEntry = findDashboard(activeId === 'dsp_lab' ? 'fm' : activeId);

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
      ) : activeId === 'home' ? (
        <HomeDashboardPage
          status={status}
          connectionMode={connectionMode}
          binsRef={binsRef}
          onFirmwareAction={handleFirmwareAction}
          onNavigate={handleSelectDashboard}
        />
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

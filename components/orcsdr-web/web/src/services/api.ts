import type {
  FirmwareStatus,
  Ft8WaterfallPayload,
  Ft8WorldDataPayload,
  PreviewState,
  SstvAudioCombPayload,
  SstvStatus,
} from '../types/orcsdr';
import {
  FIRMWARE_ACTION_DRAIN_MS,
  validateFirmwareCommand,
} from '../utils/firmwareContract';

const POLL_TIMEOUT_MS = 4000;
const ACTION_TIMEOUT_MS = 4000;
const ACTION_MAX_BUSY_RETRIES = 2;

export interface FirmwareActionResult {
  ok: boolean;
  status: number;
  message: string;
  command: string;
  retries: number;
}

export interface PreviewProbeResult {
  available: boolean;
  state: PreviewState | null;
  status: number;
}

function createTimeoutSignal(ms: number): { signal: AbortSignal; clear: () => void } {
  const controller = new AbortController();
  const timer = globalThis.setTimeout(() => controller.abort(), ms);
  return {
    signal: controller.signal,
    clear: () => globalThis.clearTimeout(timer),
  };
}

function sleep(ms: number): Promise<void> {
  return new Promise((resolve) => globalThis.setTimeout(resolve, ms));
}

export async function fetchStatus(): Promise<{ status: FirmwareStatus; rttMs: number }> {
  const t0 = performance.now();
  const timeout = createTimeoutSignal(POLL_TIMEOUT_MS);
  try {
    const res = await fetch('/api/status', {
      cache: 'no-store',
      signal: timeout.signal,
    });
    const rttMs = Math.max(1, Math.round(performance.now() - t0));
    if (!res.ok) {
      throw new Error(`HTTP ${res.status}`);
    }
    const status = (await res.json()) as FirmwareStatus;
    return { status, rttMs };
  } finally {
    timeout.clear();
  }
}

// Firmware web_console.cpp:208-215 returns 0..64 raw uint8 bytes (0 bytes before first FFT frame).
export async function fetchSpectrum(): Promise<Uint8Array> {
  const timeout = createTimeoutSignal(POLL_TIMEOUT_MS);
  try {
    const res = await fetch('/api/spectrum', {
      cache: 'no-store',
      signal: timeout.signal,
    });
    if (!res.ok) {
      throw new Error(`HTTP ${res.status}`);
    }
    const buf = await res.arrayBuffer();
    return new Uint8Array(buf);
  } finally {
    timeout.clear();
  }
}

// Serialized FIFO queue for POST /api/action.
// Real Tab5 firmware has a 1-slot CommandSlot drained every 400 ms (main.cpp:20966),
// returning 409 Conflict ("busy") when a second command arrives before drain.
let actionQueueTail: Promise<void> = Promise.resolve();

async function dispatchFirmwareActionOnce(command: string): Promise<FirmwareActionResult> {
  const validation = validateFirmwareCommand(command);
  if (!validation.valid) {
    return {
      ok: false,
      status: 400,
      message: validation.reason ?? 'invalid command',
      command,
      retries: 0,
    };
  }

  for (let attempt = 0; attempt <= ACTION_MAX_BUSY_RETRIES; attempt++) {
    const timeout = createTimeoutSignal(ACTION_TIMEOUT_MS);
    try {
      const res = await fetch('/api/action', {
        method: 'POST',
        headers: { 'Content-Type': 'text/plain' },
        body: command,
        cache: 'no-store',
        signal: timeout.signal,
      });
      const text = (await res.text()).trim();
      if (res.status === 202 || res.ok) {
        return {
          ok: true,
          status: res.status,
          message: text || 'ok',
          command,
          retries: attempt,
        };
      }
      if (res.status === 409 && attempt < ACTION_MAX_BUSY_RETRIES) {
        // Wait just over the 400 ms main-loop drain interval before retrying
        await sleep(FIRMWARE_ACTION_DRAIN_MS + 30);
        continue;
      }
      return {
        ok: false,
        status: res.status,
        message: text || `HTTP ${res.status}`,
        command,
        retries: attempt,
      };
    } catch (err) {
      return {
        ok: false,
        status: 0,
        message: err instanceof Error ? err.message : 'network error',
        command,
        retries: attempt,
      };
    } finally {
      timeout.clear();
    }
  }

  return {
    ok: false,
    status: 409,
    message: 'busy',
    command,
    retries: ACTION_MAX_BUSY_RETRIES,
  };
}

export function sendFirmwareAction(command: string): Promise<FirmwareActionResult> {
  const run = actionQueueTail.then(() => dispatchFirmwareActionOnce(command));
  actionQueueTail = run.then(
    () => undefined,
    () => undefined,
  );
  return run;
}

export interface SstvStatusFetchResult {
  ok: boolean;
  status: number;
  data: SstvStatus | null;
  error?: string;
}

export interface SstvPreviewBmpResult {
  ok: boolean;
  status: number;
  notFound: boolean;
  blob: Blob | null;
  bytes: number;
  error?: string;
}

// Verified read-only firmware route: GET /api/sstv (web_console.cpp:219-225, sstv_export.cpp:126-155).
// Returns {"none":true} when no finished capture is published, or full newest-capture metadata.
export async function fetchSstvStatus(externalSignal?: AbortSignal): Promise<SstvStatusFetchResult> {
  const timeout = createTimeoutSignal(POLL_TIMEOUT_MS);
  const onAbort = () => timeout.clear();
  externalSignal?.addEventListener('abort', onAbort, { once: true });
  try {
    const controller = new AbortController();
    const forward = () => controller.abort();
    timeout.signal.addEventListener('abort', forward, { once: true });
    externalSignal?.addEventListener('abort', forward, { once: true });

    const res = await fetch('/api/sstv', { cache: 'no-store', signal: controller.signal });
    if (!res.ok) {
      return { ok: false, status: res.status, data: null, error: `HTTP ${res.status}` };
    }
    const raw = (await res.json()) as unknown;
    if (!raw || typeof raw !== 'object' || typeof (raw as SstvStatus).none !== 'boolean') {
      return { ok: false, status: res.status, data: null, error: 'Malformed /api/sstv payload' };
    }
    return { ok: true, status: res.status, data: raw as SstvStatus };
  } catch (err) {
    const message = err instanceof Error ? err.message : 'Network error';
    return { ok: false, status: 0, data: null, error: message };
  } finally {
    externalSignal?.removeEventListener('abort', onAbort);
    timeout.clear();
  }
}

// Verified read-only firmware route: GET /api/sstv/preview (web_console.cpp:230-240).
// Returns 200 image/bmp (64px-wide 24-bit BMP, max 12,342 B) or 404 text/plain "none".
export async function fetchSstvPreviewBmp(
  externalSignal?: AbortSignal,
): Promise<SstvPreviewBmpResult> {
  const timeout = createTimeoutSignal(POLL_TIMEOUT_MS);
  try {
    const controller = new AbortController();
    const forward = () => controller.abort();
    timeout.signal.addEventListener('abort', forward, { once: true });
    externalSignal?.addEventListener('abort', forward, { once: true });

    const res = await fetch('/api/sstv/preview', {
      cache: 'no-store',
      signal: controller.signal,
    });
    if (res.status === 404) {
      return { ok: false, status: 404, notFound: true, blob: null, bytes: 0 };
    }
    if (!res.ok) {
      return {
        ok: false,
        status: res.status,
        notFound: false,
        blob: null,
        bytes: 0,
        error: `HTTP ${res.status}`,
      };
    }
    const buf = await res.arrayBuffer();
    const view = new Uint8Array(buf);
    // Validate 54-byte BMP header and 'BM' signature (sstv_export.cpp:87-88)
    if (view.byteLength < 54 || view[0] !== 0x42 || view[1] !== 0x4d) {
      return {
        ok: false,
        status: res.status,
        notFound: false,
        blob: null,
        bytes: view.byteLength,
        error: 'Invalid BMP signature from /api/sstv/preview',
      };
    }
    const blob = new Blob([buf], { type: 'image/bmp' });
    return { ok: true, status: res.status, notFound: false, blob, bytes: view.byteLength };
  } catch (err) {
    const message = err instanceof Error ? err.message : 'Network error';
    return { ok: false, status: 0, notFound: false, blob: null, bytes: 0, error: message };
  } finally {
    timeout.clear();
  }
}

// Preview-only simulation state: returns { available: false, status: 404 } on real Tab5/P4 boards.
// Callers must NOT keep polling this endpoint once 404 is confirmed on real hardware.
export async function fetchPreviewState(): Promise<PreviewProbeResult> {
  const timeout = createTimeoutSignal(POLL_TIMEOUT_MS);
  try {
    const res = await fetch('/api/preview/state', {
      cache: 'no-store',
      signal: timeout.signal,
    });
    if (res.status === 404) {
      return { available: false, state: null, status: 404 };
    }
    if (!res.ok) {
      return { available: false, state: null, status: res.status };
    }
    const state = (await res.json()) as PreviewState;
    return { available: true, state, status: res.status };
  } catch {
    return { available: false, state: null, status: 0 };
  } finally {
    timeout.clear();
  }
}

export async function sendPreviewFmCommand(
  action: string,
  value?: number | string | boolean,
): Promise<PreviewState | null> {
  try {
    const res = await fetch('/api/preview/fm', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(value === undefined ? { action } : { action, value }),
    });
    if (!res.ok) return null;
    const data = (await res.json()) as { ok: boolean; preview?: PreviewState };
    return data.preview ?? null;
  } catch {
    return null;
  }
}

export async function sendPreviewFt8Command(
  action: string,
  value?: number | string | boolean,
): Promise<PreviewState | null> {
  try {
    const res = await fetch('/api/preview/ft8', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(value === undefined ? { action } : { action, value }),
    });
    if (!res.ok) return null;
    const data = (await res.json()) as { ok: boolean; preview?: PreviewState };
    return data.preview ?? null;
  } catch {
    return null;
  }
}

export async function fetchPreviewFt8Waterfall(): Promise<Ft8WaterfallPayload | null> {
  try {
    const res = await fetch('/api/preview/ft8/waterfall', { cache: 'no-store' });
    if (!res.ok) return null;
    return (await res.json()) as Ft8WaterfallPayload;
  } catch {
    return null;
  }
}

export async function fetchPreviewFt8World(): Promise<Ft8WorldDataPayload | null> {
  try {
    const res = await fetch('/api/preview/ft8/world', { cache: 'force-cache' });
    if (!res.ok) return null;
    return (await res.json()) as Ft8WorldDataPayload;
  } catch {
    return null;
  }
}

export async function sendPreviewLoraCommand(
  action: string,
  value?: number | string | boolean,
): Promise<PreviewState | null> {
  try {
    const res = await fetch('/api/preview/lora', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(value === undefined ? { action } : { action, value }),
    });
    if (!res.ok) return null;
    const data = (await res.json()) as { ok: boolean; preview?: PreviewState };
    return data.preview ?? null;
  } catch {
    return null;
  }
}

export async function sendPreviewAmCommand(
  action: string,
  value?: number | string | boolean,
): Promise<PreviewState | null> {
  try {
    const res = await fetch('/api/preview/am', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(value === undefined ? { action } : { action, value }),
    });
    if (!res.ok) return null;
    const data = (await res.json()) as { ok: boolean; preview?: PreviewState };
    return data.preview ?? null;
  } catch {
    return null;
  }
}

export interface ShortwaveCommandPayload {
  value?: number | string | boolean;
  label?: string;
  notes?: string;
  antenna?: string;
}

export async function sendPreviewShortwaveCommand(
  action: string,
  payload?: ShortwaveCommandPayload,
): Promise<PreviewState | null> {
  try {
    const body = payload ? { action, ...payload } : { action };
    const res = await fetch('/api/preview/shortwave', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body),
    });
    if (!res.ok) return null;
    const data = (await res.json()) as { ok: boolean; preview?: PreviewState };
    return data.preview ?? null;
  } catch {
    return null;
  }
}

export interface AdsbCommandPayload {
  value?: number | string | boolean;
  latitude?: number;
  longitude?: number;
}

export async function sendPreviewAdsbCommand(
  action: string,
  payload?: AdsbCommandPayload,
): Promise<PreviewState | null> {
  try {
    const body = payload ? { action, ...payload } : { action };
    const res = await fetch('/api/preview/adsb', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body),
    });
    if (!res.ok) return null;
    const data = (await res.json()) as { ok: boolean; preview?: PreviewState };
    return data.preview ?? null;
  } catch {
    return null;
  }
}

export async function sendPreviewSstvCommand(
  action: string,
  value?: number | string | boolean,
): Promise<PreviewState | null> {
  try {
    const res = await fetch('/api/preview/sstv', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(value === undefined ? { action } : { action, value }),
    });
    if (!res.ok) return null;
    const data = (await res.json()) as { ok: boolean; preview?: PreviewState };
    return data.preview ?? null;
  } catch {
    return null;
  }
}

export async function fetchPreviewSstvAudioComb(
  signal?: AbortSignal,
): Promise<SstvAudioCombPayload | null> {
  try {
    const res = await fetch('/api/preview/sstv/audio-comb', { cache: 'no-store', signal });
    if (!res.ok) return null;
    return (await res.json()) as SstvAudioCombPayload;
  } catch {
    return null;
  }
}

export async function sendPreviewAcarsCommand(
  action: string,
  value?: number | string | boolean,
): Promise<PreviewState | null> {
  try {
    const res = await fetch('/api/preview/acars', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(value === undefined ? { action } : { action, value }),
    });
    if (!res.ok) return null;
    const data = (await res.json()) as { ok: boolean; preview?: PreviewState };
    return data.preview ?? null;
  } catch {
    return null;
  }
}

export interface AisCommandPayload {
  value?: number | string | boolean;
  latitude?: number;
  longitude?: number;
}

export async function sendPreviewAisCommand(
  action: string,
  payload?: AisCommandPayload,
): Promise<PreviewState | null> {
  try {
    const body = payload ? { action, ...payload } : { action };
    const res = await fetch('/api/preview/ais', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body),
    });
    if (!res.ok) return null;
    const data = (await res.json()) as { ok: boolean; preview?: PreviewState };
    return data.preview ?? null;
  } catch {
    return null;
  }
}

export async function sendPreviewDashboardCommand(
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
): Promise<PreviewState | null> {
  try {
    const body = payload ? { action, ...payload } : { action };
    const res = await fetch(`/api/preview/${dashboard}`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body),
    });
    if (!res.ok) return null;
    const data = (await res.json()) as { ok: boolean; preview?: PreviewState };
    return data.preview ?? null;
  } catch {
    return null;
  }
}



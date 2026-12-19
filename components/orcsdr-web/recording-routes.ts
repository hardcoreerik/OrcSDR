// HTTP routes for recording sessions and the rtl_tcp LAN setting.
//
//   POST /api/record/start       body: SessionSpec JSON        -> 202 recorder state
//   POST /api/record/stop                                      -> recorder state
//   GET  /api/record/status                                    -> recorder state
//   GET  /api/recordings                                       -> list with sidecars
//   GET  /api/recordings/:file   a .cu8 or .json; headers X-Content-SHA256, Digest,
//                                Repr-Digest; HEAD gives the headers only
//   GET  /api/settings/rtl-tcp                                 -> { enabled, bind, choices }
//   POST /api/settings/rtl-tcp   body: { enabled, bind }       -> restarts the bridge
//
// Every POST is same-origin only, as /api/action is.

import fs from 'node:fs';
import fsp from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import express, { type Express, type Request, type Response } from 'express';

import {
  Recorder,
  SpecError,
  isRecordingFileName,
  listRecordings,
  sha256File,
  type IqSource,
  type SourceStatus,
} from './recorder.ts';
import { ReceiverBridge } from './receiver.ts';
import type { ReceiverBackend } from './receiver-backend.ts';

export interface RtlTcpSetting {
  enabled: boolean;
  // 127.0.0.1 (this Pi only), 0.0.0.0 (every interface) or one LAN address.
  bind: string;
}

export const DEFAULT_RTL_TCP: RtlTcpSetting = { enabled: false, bind: '127.0.0.1' };

export function lanAddresses(): string[] {
  const out: string[] = [];
  for (const list of Object.values(os.networkInterfaces())) {
    for (const a of list ?? []) {
      if (a.family === 'IPv4' && !a.internal) out.push(a.address);
    }
  }
  return out;
}

export function validateRtlTcpSetting(input: unknown, lan: string[]): RtlTcpSetting {
  if (input === null || typeof input !== 'object') throw new SpecError('setting must be an object');
  const raw = input as Record<string, unknown>;
  if (typeof raw.enabled !== 'boolean') throw new SpecError('enabled must be true or false');
  const bind = raw.bind ?? '127.0.0.1';
  if (typeof bind !== 'string') throw new SpecError('bind must be a string');
  if (bind !== '127.0.0.1' && bind !== '0.0.0.0' && !lan.includes(bind)) {
    throw new SpecError(`bind must be 127.0.0.1, 0.0.0.0 or one of: ${lan.join(', ') || '(no LAN address)'}`);
  }
  return { enabled: raw.enabled, bind };
}

// Only the flags a setting changes, so the default runs on a bridge built before
// --rtl-tcp-bind existed.
export function bridgeArgsFor(setting: RtlTcpSetting): string[] {
  const args: string[] = [];
  if (setting.enabled) args.push('--rtl-tcp', 'on');
  if (setting.bind !== '127.0.0.1') args.push('--rtl-tcp-bind', setting.bind);
  return args;
}

export async function loadRtlTcpSetting(file: string): Promise<RtlTcpSetting> {
  try {
    const doc = JSON.parse(await fsp.readFile(file, 'utf8')) as { rtl_tcp?: RtlTcpSetting };
    // A saved LAN address that is gone (another network) falls back to loopback.
    return validateRtlTcpSetting(doc.rtl_tcp ?? DEFAULT_RTL_TCP, lanAddresses());
  } catch {
    return { ...DEFAULT_RTL_TCP };
  }
}

async function saveRtlTcpSetting(file: string, setting: RtlTcpSetting): Promise<void> {
  let doc: Record<string, unknown> = {};
  try {
    doc = JSON.parse(await fsp.readFile(file, 'utf8')) as Record<string, unknown>;
  } catch {
    doc = {};
  }
  doc.rtl_tcp = setting;
  await fsp.mkdir(path.dirname(file), { recursive: true });
  await fsp.writeFile(file, JSON.stringify(doc, null, 2) + '\n');
}

// Any receiver back end as the recorder's IQ source. A back end with no IQ (the
// Tab5 over serial) is never "available", so the recorder says why it cannot
// start instead of writing an empty file.
export function backendSource(receiver: ReceiverBackend): IqSource {
  return {
    available: () => receiver.hasIq && receiver.running(),
    refreshStatus: async (timeoutMs?: number) => (await receiver.refreshStatus(timeoutMs)) as SourceStatus | null,
    command: (text) => receiver.command(text),
    requestIq: (n) => receiver.requestIq(n),
    onIq: (listener) => receiver.onIq(listener),
    describe: () => (receiver.kind === 'bridge' ? 'orcsdr-pi-bridge' : receiver.describe()),
  };
}

// Kept for callers of the Pi-only name.
export const bridgeSource = backendSource;

function sameOrigin(req: Request, res: Response): boolean {
  const origin = req.headers.origin;
  const host = req.headers.host;
  if (!origin || !host) return true;
  try {
    if (new URL(origin).host === host) return true;
  } catch {
    // fall through
  }
  res.status(403).json({ error: 'origin rejected' });
  return false;
}

export interface RecordingRoutesOptions {
  receiver: ReceiverBackend;
  recorder: Recorder;
  settingsFile: string;
  onBridgeRestarted?: (status: unknown) => void;
}

export function registerRecordingRoutes(app: Express, opts: RecordingRoutesOptions): void {
  const { receiver, recorder } = opts;
  const dir = recorder.directory();

  app.post('/api/record/start', express.json({ limit: '32kb' }), async (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    if (!sameOrigin(req, res)) return;
    try {
      const state = await recorder.start(req.body);
      res.status(202).json(state);
    } catch (err) {
      const status = err instanceof SpecError ? 400 : 500;
      res.status(status).json({ error: err instanceof Error ? err.message : String(err) });
    }
  });

  app.post('/api/record/stop', async (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    if (!sameOrigin(req, res)) return;
    res.json(await recorder.stop());
  });

  app.get('/api/record/status', (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.json({ ...recorder.status(), directory: dir });
  });

  app.get('/api/recordings', async (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.json({ directory: dir, recordings: await listRecordings(dir) });
  });

  // Downloads. The digest comes from the sidecar when it matches the file size,
  // otherwise it is computed now, so a header is never a guess.
  const sendFile = async (req: Request, res: Response, headOnly: boolean) => {
    const name = String(req.params.file ?? '');
    if (!isRecordingFileName(name)) {
      res.status(400).json({ error: 'bad file name' });
      return;
    }
    const full = path.join(dir, name);
    const st = await fsp.stat(full).catch(() => null);
    if (!st || !st.isFile()) {
      res.status(404).json({ error: 'not found' });
      return;
    }
    let sha = '';
    if (name.endsWith('.cu8')) {
      try {
        const side = JSON.parse(await fsp.readFile(full.replace(/\.cu8$/, '.json'), 'utf8')) as {
          sha256?: string;
          bytes?: number;
        };
        if (side.bytes === st.size && typeof side.sha256 === 'string') sha = side.sha256;
      } catch {
        sha = '';
      }
    }
    if (!sha) sha = await sha256File(full);
    const b64 = Buffer.from(sha, 'hex').toString('base64');
    res.setHeader('Cache-Control', 'no-store');
    res.setHeader('Content-Type', name.endsWith('.json') ? 'application/json' : 'application/octet-stream');
    res.setHeader('Content-Length', String(st.size));
    res.setHeader('Content-Disposition', `attachment; filename="${name}"`);
    res.setHeader('X-Content-SHA256', sha);
    res.setHeader('Digest', `sha-256=${b64}`);
    res.setHeader('Repr-Digest', `sha-256=:${b64}:`);
    if (headOnly) {
      res.status(200).end();
      return;
    }
    fs.createReadStream(full).on('error', () => res.destroy()).pipe(res);
  };
  app.head('/api/recordings/:file', (req, res) => void sendFile(req, res, true));
  app.get('/api/recordings/:file', (req, res) => void sendFile(req, res, false));

  app.get('/api/settings/rtl-tcp', async (_req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    const setting = await loadRtlTcpSetting(opts.settingsFile);
    res.json({
      ...setting,
      choices: ['127.0.0.1', '0.0.0.0', ...lanAddresses()],
      live: receiver.kind === 'bridge' ? (receiver.status()?.rtl_tcp ?? null) : null,
      applies: receiver.kind === 'bridge',
    });
  });

  app.post('/api/settings/rtl-tcp', express.json({ limit: '1kb' }), async (req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    if (!sameOrigin(req, res)) return;
    if (!(receiver instanceof ReceiverBridge)) {
      res.status(409).json({ error: `the rtl_tcp server setting needs the Pi bridge; this console uses ${receiver.describe()}` });
      return;
    }
    const bridge = receiver;
    if (recorder.busy()) {
      res.status(409).json({ error: 'a recording session is running' });
      return;
    }
    let setting: RtlTcpSetting;
    try {
      setting = validateRtlTcpSetting(req.body, lanAddresses());
    } catch (err) {
      res.status(400).json({ error: err instanceof Error ? err.message : String(err) });
      return;
    }
    await saveRtlTcpSetting(opts.settingsFile, setting);
    try {
      const status = await bridge.restart(bridgeArgsFor(setting));
      opts.onBridgeRestarted?.(status);
      res.json({ ...setting, live: status?.rtl_tcp ?? null });
    } catch (err) {
      res.status(500).json({ error: `saved, but the bridge did not come back: ${err instanceof Error ? err.message : err}` });
    }
  });
}

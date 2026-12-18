import React, { useCallback, useEffect, useState } from 'react';
import { CircleDot, Download, Play, Plus, Square, Trash2 } from 'lucide-react';
import type { ConnectionMode } from '../types/orcsdr';

// IQ recording sessions on this device: set up a list of steps (or the shared
// slot timetable), run it, watch it, and download the CU8 files and sidecars.
// Talks to /api/record/* and /api/recordings on the same server. Receive-only:
// nothing here can switch the bias tee.

interface StepRow {
  label: string;
  frequency_mhz: string;
  rate_sps: string;
  gain_db: string; // "auto" or dB
  seconds: string;
  offset_s: string; // only with a period
}

interface RecorderState {
  state: string;
  session_id: string | null;
  name: string | null;
  planned: number;
  done: number;
  current: null | {
    index: number;
    label?: string;
    frequency_hz: number;
    sample_rate_sps: number;
    seconds: number;
    bytes: number;
    expected_bytes: number;
    file: string | null;
  };
  next_at: string | null;
  results: Array<{ file: string; bytes: number; sha256: string; status: string }>;
  last_error: string;
  directory?: string;
}

interface Listing {
  file: string;
  bytes: number;
  sidecar: null | {
    center_hz: number;
    sample_rate_sps: number;
    gain_mode: string;
    gain_tenths_db: number | null;
    utc_start: string;
    seconds: number;
    sha256: string;
    status: string;
    drops: { ring_overrun_bytes: number; short_samples: number };
  };
}

interface RtlTcpSetting {
  enabled: boolean;
  bind: string;
  choices: string[];
  live: null | { enabled: boolean; bind: string; port: number; state: string; client_active: boolean };
}

// The c4 crossed-receiver timetable: slot k (90 s, from 22:00 local) tunes
// TARGETS[k % 11] and records 60 s.
const C4_TARGETS: Array<[string, number]> = [
  ['pager_929', 930.0],
  ['wfm_bcast', 100.1],
  ['noaa_wx', 162.475],
  ['ham_2m', 146.8],
  ['gmrs_frs', 462.6],
  ['air_am', 121.0],
  ['ism433', 433.92],
  ['ism915_lora', 915.0],
  ['p25_770', 770.5],
  ['p25_773', 773.8],
  ['pager_vhf', 152.5],
];

function localTonightAt(hour: number): Date {
  const now = new Date();
  const d = new Date(now);
  d.setHours(hour, 0, 0, 0);
  if (now.getHours() < 12 && hour >= 12) d.setDate(d.getDate() - 1); // after midnight: last night's session
  return d;
}

function toLocalInput(d: Date): string {
  const pad = (n: number) => String(n).padStart(2, '0');
  return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}T${pad(d.getHours())}:${pad(d.getMinutes())}`;
}

const row = (label: string, mhz: number, rate = 240000, gain = '29.7', seconds = 10, offset = ''): StepRow => ({
  label,
  frequency_mhz: String(mhz),
  rate_sps: String(rate),
  gain_db: gain,
  seconds: String(seconds),
  offset_s: offset,
});

function fmtBytes(n: number): string {
  if (n >= 1 << 30) return `${(n / (1 << 30)).toFixed(2)} GiB`;
  if (n >= 1 << 20) return `${(n / (1 << 20)).toFixed(1)} MiB`;
  if (n >= 1 << 10) return `${(n / (1 << 10)).toFixed(0)} KiB`;
  return `${n} B`;
}

const inputCls =
  'bg-black border border-[#00bfff]/45 rounded-[6px] px-2 py-1 text-[12px] orc-tabular text-white focus:border-[#00bfff] outline-none';
const btnCls =
  'inline-flex items-center gap-1.5 rounded-[8px] border px-3 py-1.5 orc-display text-[11px] font-semibold transition-colors disabled:opacity-40';

export const RecorderPage: React.FC<{ connectionMode: ConnectionMode }> = ({ connectionMode }) => {
  const [name, setName] = useState('test');
  const [steps, setSteps] = useState<StepRow[]>([row('noaa_wx', 162.475)]);
  const [repeat, setRepeat] = useState('1');
  const [scheduled, setScheduled] = useState(false);
  const [period, setPeriod] = useState('990');
  const [startAt, setStartAt] = useState(toLocalInput(localTonightAt(22)));
  const [endAt, setEndAt] = useState(toLocalInput(new Date(localTonightAt(22).getTime() + 2 * 3600_000)));
  const [settleMs, setSettleMs] = useState('1000');
  const [rec, setRec] = useState<RecorderState | null>(null);
  const [list, setList] = useState<Listing[]>([]);
  const [error, setError] = useState('');
  const [rtl, setRtl] = useState<RtlTcpSetting | null>(null);
  const [rtlDraft, setRtlDraft] = useState<{ enabled: boolean; bind: string }>({ enabled: false, bind: '127.0.0.1' });
  const [rtlBusy, setRtlBusy] = useState(false);

  const refresh = useCallback(async () => {
    try {
      const r = await fetch('/api/record/status', { cache: 'no-store' });
      if (r.ok) setRec((await r.json()) as RecorderState);
      const l = await fetch('/api/recordings', { cache: 'no-store' });
      if (l.ok) setList(((await l.json()) as { recordings: Listing[] }).recordings);
    } catch {
      // keep the last view; the header shows the connection
    }
  }, []);

  useEffect(() => {
    void refresh();
    const t = setInterval(() => void refresh(), 1000);
    return () => clearInterval(t);
  }, [refresh]);

  useEffect(() => {
    void (async () => {
      try {
        const r = await fetch('/api/settings/rtl-tcp', { cache: 'no-store' });
        if (r.ok) {
          const s = (await r.json()) as RtlTcpSetting;
          setRtl(s);
          setRtlDraft({ enabled: s.enabled, bind: s.bind });
        }
      } catch {
        setRtl(null);
      }
    })();
  }, []);

  const loadC4 = () => {
    setName('c4');
    setScheduled(true);
    setPeriod(String(90 * C4_TARGETS.length));
    setSettleMs('1000');
    const start = localTonightAt(22);
    setStartAt(toLocalInput(start));
    setEndAt(toLocalInput(new Date(start.getTime() + 2 * 3600_000)));
    setSteps(C4_TARGETS.map(([id, mhz], k) => row(id, mhz, 1024000, '29.7', 60, String(k * 90))));
  };

  const loadTest = () => {
    setName('test');
    setScheduled(false);
    setRepeat('1');
    setSteps([row('noaa_wx', 162.475, 240000, '29.7', 10)]);
  };

  const buildSpec = (): Record<string, unknown> => {
    const spec: Record<string, unknown> = {
      name,
      settle_ms: Number(settleMs),
      steps: steps.map((s) => {
        const out: Record<string, unknown> = {
          label: s.label || undefined,
          frequency_hz: Math.round(Number(s.frequency_mhz) * 1e6),
          sample_rate_sps: Math.round(Number(s.rate_sps)),
          gain_tenths_db: s.gain_db.trim().toLowerCase() === 'auto' ? 'auto' : Math.round(Number(s.gain_db) * 10),
          seconds: Number(s.seconds),
        };
        if (scheduled && s.offset_s.trim() !== '') out.offset_s = Number(s.offset_s);
        return out;
      }),
    };
    if (scheduled) {
      spec.period_s = Number(period);
      spec.start_utc = new Date(startAt).toISOString();
      if (endAt) spec.end_utc = new Date(endAt).toISOString();
    } else {
      spec.repeat = Number(repeat);
    }
    return spec;
  };

  const start = async () => {
    setError('');
    const r = await fetch('/api/record/start', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(buildSpec()),
    });
    const body = (await r.json().catch(() => ({}))) as { error?: string };
    if (!r.ok) setError(body.error ?? `start failed (${r.status})`);
    void refresh();
  };

  const stop = async () => {
    await fetch('/api/record/stop', { method: 'POST' });
    void refresh();
  };

  const saveRtl = async () => {
    setRtlBusy(true);
    setError('');
    try {
      const r = await fetch('/api/settings/rtl-tcp', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(rtlDraft),
      });
      const body = (await r.json().catch(() => ({}))) as { error?: string; live?: RtlTcpSetting['live'] };
      if (!r.ok) setError(body.error ?? `rtl_tcp setting failed (${r.status})`);
      else setRtl((prev) => (prev ? { ...prev, ...rtlDraft, live: body.live ?? null } : prev));
    } finally {
      setRtlBusy(false);
    }
  };

  const busy = rec !== null && rec.state !== 'idle';
  const cur = rec?.current ?? null;
  const pct = cur && cur.expected_bytes > 0 ? Math.min(100, (cur.bytes / cur.expected_bytes) * 100) : 0;
  const setStep = (i: number, patch: Partial<StepRow>) =>
    setSteps((prev) => prev.map((s, k) => (k === i ? { ...s, ...patch } : s)));

  return (
    <div className="p-3 space-y-3 text-[#cfe3f2] max-w-[1100px]">
      {connectionMode !== 'hardware' && (
        <div className="rounded-[8px] border border-[#ffbe2e]/60 bg-[#140d02] px-3 py-2 text-[12px] text-[#ffbe2e]">
          No receiver attached: a session cannot start until the bridge is up.
        </div>
      )}
      {error && (
        <div className="rounded-[8px] border border-[#ff4d4d]/70 bg-[#140404] px-3 py-2 text-[12px] text-[#ff9a9a]">{error}</div>
      )}

      {/* Live state */}
      <section className="rounded-[10px] border border-[#00bfff]/40 bg-black p-3">
        <div className="flex items-center justify-between">
          <div className="orc-display text-[13px] font-semibold flex items-center gap-2">
            <CircleDot className={`w-4 h-4 ${rec?.state === 'recording' ? 'text-[#ff4d4d] animate-pulse' : 'text-[#7e98ad]'}`} />
            {rec?.state?.toUpperCase() ?? '...'}
            {rec?.session_id && (
              <span className="text-[11px] text-[#7e98ad] orc-tabular">
                {rec.name ?? ''} {rec.session_id} — {rec.done}/{rec.planned}
              </span>
            )}
          </div>
          <div className="flex gap-2">
            <button type="button" className={`${btnCls} border-[#5eff1a]/70 text-[#6bff00]`} disabled={busy} onClick={() => void start()}>
              <Play className="w-3.5 h-3.5" /> Start
            </button>
            <button type="button" className={`${btnCls} border-[#ff4d4d]/70 text-[#ff7a7a]`} disabled={!busy} onClick={() => void stop()}>
              <Square className="w-3.5 h-3.5" /> Stop
            </button>
          </div>
        </div>
        {cur && (
          <div className="mt-2 text-[12px] orc-tabular">
            #{cur.index} {cur.label ?? ''} {(cur.frequency_hz / 1e6).toFixed(4)} MHz @ {cur.sample_rate_sps} S/s — {fmtBytes(cur.bytes)} /{' '}
            {fmtBytes(cur.expected_bytes)}
            <div className="mt-1 h-2 rounded bg-[#0b1a26] overflow-hidden">
              <div className="h-full bg-[#ff4d4d]" style={{ width: `${pct}%` }} />
            </div>
          </div>
        )}
        {rec?.next_at && <div className="mt-1 text-[12px] text-[#7e98ad]">Next slot at {new Date(rec.next_at).toLocaleTimeString()}</div>}
        {rec?.last_error && <div className="mt-1 text-[12px] text-[#ff9a9a]">Last error: {rec.last_error}</div>}
        {rec?.directory && <div className="mt-1 text-[11px] text-[#7e98ad]">Folder on the device: {rec.directory}</div>}
      </section>

      {/* Setup */}
      <section className="rounded-[10px] border border-[#00bfff]/40 bg-black p-3 space-y-2">
        <div className="flex flex-wrap items-center gap-2">
          <span className="orc-display text-[12px] font-semibold">Session</span>
          <input className={`${inputCls} w-32`} value={name} onChange={(e) => setName(e.target.value)} disabled={busy} />
          <button type="button" className={`${btnCls} border-[#00bfff]/50`} onClick={loadTest} disabled={busy}>
            10 s test @ 162.475
          </button>
          <button type="button" className={`${btnCls} border-[#00bfff]/50`} onClick={loadC4} disabled={busy}>
            c4 cohort slots (22:00)
          </button>
        </div>
        <div className="flex flex-wrap items-center gap-3 text-[12px]">
          <label className="inline-flex items-center gap-1.5">
            <input type="checkbox" checked={scheduled} onChange={(e) => setScheduled(e.target.checked)} disabled={busy} />
            Repeating schedule
          </label>
          {scheduled ? (
            <>
              <span>Period s</span>
              <input className={`${inputCls} w-20`} value={period} onChange={(e) => setPeriod(e.target.value)} disabled={busy} />
              <span>From</span>
              <input type="datetime-local" className={inputCls} value={startAt} onChange={(e) => setStartAt(e.target.value)} disabled={busy} />
              <span>Until</span>
              <input type="datetime-local" className={inputCls} value={endAt} onChange={(e) => setEndAt(e.target.value)} disabled={busy} />
            </>
          ) : (
            <>
              <span>Repeat</span>
              <input className={`${inputCls} w-16`} value={repeat} onChange={(e) => setRepeat(e.target.value)} disabled={busy} />
            </>
          )}
          <span>Settle ms</span>
          <input className={`${inputCls} w-20`} value={settleMs} onChange={(e) => setSettleMs(e.target.value)} disabled={busy} />
        </div>
        <table className="w-full text-[12px]">
          <thead className="text-[#7e98ad]">
            <tr>
              <th className="text-left font-normal">Label</th>
              <th className="text-left font-normal">MHz</th>
              <th className="text-left font-normal">Rate S/s</th>
              <th className="text-left font-normal">Gain dB / auto</th>
              <th className="text-left font-normal">Seconds</th>
              {scheduled && <th className="text-left font-normal">Offset s</th>}
              <th />
            </tr>
          </thead>
          <tbody>
            {steps.map((s, i) => (
              <tr key={i}>
                <td><input className={`${inputCls} w-28`} value={s.label} onChange={(e) => setStep(i, { label: e.target.value })} disabled={busy} /></td>
                <td><input className={`${inputCls} w-24`} value={s.frequency_mhz} onChange={(e) => setStep(i, { frequency_mhz: e.target.value })} disabled={busy} /></td>
                <td><input className={`${inputCls} w-24`} value={s.rate_sps} onChange={(e) => setStep(i, { rate_sps: e.target.value })} disabled={busy} /></td>
                <td><input className={`${inputCls} w-16`} value={s.gain_db} onChange={(e) => setStep(i, { gain_db: e.target.value })} disabled={busy} /></td>
                <td><input className={`${inputCls} w-16`} value={s.seconds} onChange={(e) => setStep(i, { seconds: e.target.value })} disabled={busy} /></td>
                {scheduled && (
                  <td><input className={`${inputCls} w-16`} value={s.offset_s} onChange={(e) => setStep(i, { offset_s: e.target.value })} disabled={busy} /></td>
                )}
                <td>
                  <button type="button" className="text-[#ff7a7a] disabled:opacity-40" disabled={busy || steps.length === 1} onClick={() => setSteps((p) => p.filter((_, k) => k !== i))}>
                    <Trash2 className="w-3.5 h-3.5" />
                  </button>
                </td>
              </tr>
            ))}
          </tbody>
        </table>
        <button type="button" className={`${btnCls} border-[#00bfff]/50`} disabled={busy} onClick={() => setSteps((p) => [...p, { ...p[p.length - 1] }])}>
          <Plus className="w-3.5 h-3.5" /> Add step
        </button>
      </section>

      {/* Files */}
      <section className="rounded-[10px] border border-[#00bfff]/40 bg-black p-3">
        <div className="orc-display text-[12px] font-semibold mb-2">Recordings ({list.length})</div>
        <div className="max-h-[360px] overflow-auto">
          <table className="w-full text-[11px] orc-tabular">
            <thead className="text-[#7e98ad]">
              <tr>
                <th className="text-left font-normal">File</th>
                <th className="text-right font-normal">Size</th>
                <th className="text-left font-normal pl-2">UTC start</th>
                <th className="text-left font-normal">Status</th>
                <th className="text-right font-normal">Drops</th>
                <th className="text-left font-normal pl-2">sha256</th>
                <th />
              </tr>
            </thead>
            <tbody>
              {list.map((r) => (
                <tr key={r.file} className="border-t border-[#00bfff]/15">
                  <td className="py-0.5 break-all">{r.file}</td>
                  <td className="text-right">{fmtBytes(r.bytes)}</td>
                  <td className="pl-2">{r.sidecar?.utc_start?.replace('T', ' ').replace(/\.\d+Z$/, 'Z') ?? '—'}</td>
                  <td>{r.sidecar?.status ?? '—'}</td>
                  <td className="text-right">
                    {r.sidecar ? `${r.sidecar.drops.ring_overrun_bytes}B / ${r.sidecar.drops.short_samples}` : '—'}
                  </td>
                  <td className="pl-2" title={r.sidecar?.sha256}>{r.sidecar?.sha256?.slice(0, 12) ?? '—'}</td>
                  <td className="whitespace-nowrap">
                    <a className="inline-flex items-center gap-1 text-[#00bfff] hover:text-white" href={`/api/recordings/${encodeURIComponent(r.file)}`}>
                      <Download className="w-3 h-3" />cu8
                    </a>{' '}
                    <a className="text-[#00bfff] hover:text-white" href={`/api/recordings/${encodeURIComponent(r.file.replace(/\.cu8$/, '.json'))}`}>
                      json
                    </a>
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      </section>

      {/* rtl_tcp on the LAN */}
      <section className="rounded-[10px] border border-[#00bfff]/40 bg-black p-3 space-y-2 text-[12px]">
        <div className="orc-display text-[12px] font-semibold">rtl_tcp server</div>
        <p className="text-[#7e98ad]">
          Off by default and on this device only (127.0.0.1). rtl_tcp has no password: open it to the LAN only on a network you trust,
          and never forward port {rtl?.live?.port ?? 1234} on the router. Saving restarts the receiver for a few seconds.
        </p>
        <div className="flex flex-wrap items-center gap-3">
          <label className="inline-flex items-center gap-1.5">
            <input type="checkbox" checked={rtlDraft.enabled} onChange={(e) => setRtlDraft((d) => ({ ...d, enabled: e.target.checked }))} disabled={busy || rtlBusy} />
            Enabled
          </label>
          <span>Listen on</span>
          <select className={inputCls} value={rtlDraft.bind} onChange={(e) => setRtlDraft((d) => ({ ...d, bind: e.target.value }))} disabled={busy || rtlBusy}>
            {(rtl?.choices ?? ['127.0.0.1', '0.0.0.0']).map((c) => (
              <option key={c} value={c}>
                {c === '127.0.0.1' ? '127.0.0.1 (this device only)' : c === '0.0.0.0' ? '0.0.0.0 (every network)' : `${c} (LAN)`}
              </option>
            ))}
          </select>
          <button type="button" className={`${btnCls} border-[#00bfff]/50`} disabled={busy || rtlBusy} onClick={() => void saveRtl()}>
            {rtlBusy ? 'Restarting…' : 'Save'}
          </button>
          {rtl?.live && (
            <span className="text-[#7e98ad] orc-tabular">
              now: {rtl.live.enabled ? 'on' : 'off'} {rtl.live.bind}:{rtl.live.port} {rtl.live.state}
              {rtl.live.client_active ? ' (client connected)' : ''}
            </span>
          )}
        </div>
      </section>
    </div>
  );
};

import React, { useMemo, useState } from 'react';
import {
  Activity,
  AlertCircle,
  Archive,
  Home as HomeIcon,
  Radio,
  Search,
  Signal,
  Users,
} from 'lucide-react';
import type {
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  PocsagPreviewState,
} from '../types/orcsdr';

interface PocsagDashboardPageProps {
  status: FirmwareStatus | null;
  pocsag: PocsagPreviewState | null;
  connectionMode: ConnectionMode;
  onPreviewAction: (action: string, payload?: Record<string, unknown>) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

type PocsagTab = 'live' | 'ids' | 'signal' | 'activity' | 'archive';

// Safe plain-text rendering of POCSAG payloads (never HTML-injected; replaces control bytes visibly)
function sanitizePocsagText(text: string): string {
  return text.replace(/[\x00-\x1f\x7f]/g, ' ');
}

export const PocsagDashboardPage: React.FC<PocsagDashboardPageProps> = ({
  status,
  pocsag,
  connectionMode,
  onPreviewAction,
  onNavigate,
}) => {
  const [activeTab, setActiveTab] = useState<PocsagTab>('live');
  const [filterQuery, setFilterQuery] = useState('');
  const [typeFilter, setTypeFilter] = useState<'all' | 'alpha' | 'numeric' | 'tone_only'>('all');

  const isSimulated = connectionMode === 'simulated' && pocsag !== null;
  const demoActive = isSimulated && pocsag.demo_mode;
  const freqHz = demoActive ? pocsag.frequency_hz : status?.frequency_hz ?? 152_480_000;

  const filteredMessages = useMemo(() => {
    if (!demoActive) return [];
    const q = filterQuery.trim().toLowerCase();
    return pocsag.messages.filter((m) => {
      if (typeFilter !== 'all' && m.type !== typeFilter) return false;
      if (!q) return true;
      return (
        String(m.capcode).includes(q) ||
        m.text.toLowerCase().includes(q) ||
        String(m.baud).includes(q)
      );
    });
  }, [demoActive, pocsag, filterQuery, typeFilter]);

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      {/* Header matching apps/orcsdr-tab5/ui/pocsag_dashboard.hpp 5 tabs */}
      <div className="rounded-lg border border-[#00bfff]/55 bg-black px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-md border border-emerald-500/40 bg-emerald-500/15 text-emerald-300">
              <Radio className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-slate-100">POCSAG</h1>
                <span className="rounded border border-emerald-500/40 bg-emerald-500/10 px-2 py-0.5 font-mono text-[10px] font-bold text-emerald-300">
                  512 / 1200 / 2400 BPS · BCH(31,21)
                </span>
                <span className="rounded border border-[#00bfff]/55 bg-black px-2 py-0.5 font-mono text-[10px] text-slate-300">
                  RECEIVE-ONLY · 1200 BPS RF-VERIFIED
                </span>
                {isSimulated && (
                  <span className="rounded border border-amber-500/40 bg-amber-500/10 px-2 py-0.5 font-mono text-[10px] font-semibold text-amber-300">
                    {demoActive ? 'SIMULATED PREVIEW' : 'DEMO OFF (ISOLATED)'}
                  </span>
                )}
              </div>
              <p className="mt-0.5 text-xs text-slate-400">
                Native FSK pager decoder (960 kS/s -&gt; 38.4 kS/s), BCH FEC, CAPCODE identities, FIND PAGERS scan & bounded 12-row RAM snapshot (pocsag_dashboard.hpp).
              </p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={() => onNavigate('home')}
              className="flex items-center gap-1.5 rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 font-mono text-[11px] text-slate-300 hover:border-slate-500"
            >
              <HomeIcon className="h-3.5 w-3.5" />
              HOME
            </button>
          </div>
        </div>

        {/* 5 Native Views: LIVE | IDS | SIGNAL | ACTIVITY | ARCHIVE */}
        <div className="mt-3 flex flex-wrap items-center justify-between gap-2 border-t border-[#00bfff]/55 pt-3">
          <div className="flex flex-wrap gap-1.5">
            {(
              [
                ['live', 'LIVE'],
                ['ids', 'IDS (CAPCODES)'],
                ['signal', 'SIGNAL'],
                ['activity', 'ACTIVITY'],
                ['archive', 'ARCHIVE'],
              ] as Array<[PocsagTab, string]>
            ).map(([tab, label]) => (
              <button
                key={tab}
                type="button"
                onClick={() => setActiveTab(tab)}
                className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold transition ${
                  activeTab === tab
                    ? 'border-emerald-400/70 bg-emerald-500/15 text-emerald-200'
                    : 'border-[#00bfff]/55 bg-black text-slate-400 hover:border-[#00bfff]/55'
                }`}
              >
                {label}
              </button>
            ))}
          </div>

          {isSimulated && (
            <div className="flex flex-wrap items-center gap-1.5">
              <span className="font-mono text-[10px] text-slate-500">PREVIEW:</span>
              {(['active', 'empty', 'scanning', 'disconnected'] as const).map((sc) => (
                <button
                  key={sc}
                  type="button"
                  onClick={() => void onPreviewAction('set_scenario', { value: sc })}
                  className={`rounded border px-2 py-1 font-mono text-[10px] uppercase ${
                    pocsag.demo_scenario === sc
                      ? 'border-emerald-400/60 bg-emerald-500/15 text-emerald-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  {sc}
                </button>
              ))}
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('inject_message')}
                className="rounded border border-cyan-500/40 bg-cyan-500/10 px-2 py-1 font-mono text-[10px] text-cyan-200 disabled:opacity-40"
              >
                + SIM PAGE
              </button>
            </div>
          )}
        </div>
      </div>

      {/* Hardware contract notice */}
      {connectionMode === 'hardware' && (
        <div className="flex items-start gap-2.5 rounded-lg border border-amber-500/40 bg-amber-500/10 px-4 py-2.5 text-xs text-amber-100">
          <AlertCircle className="mt-0.5 h-4 w-4 shrink-0 text-amber-300" />
          <div>
            <strong>Hardware Integration Required:</strong> <code className="font-mono">open=pocsag</code> is not yet in <code className="font-mono">web_command.hpp</code>, and no HTTP/WS endpoint exposes <code className="font-mono">orcsdr::pocsag::Snapshot</code> yet. No synthetic pager traffic is displayed in hardware mode. Note from <code className="font-mono">docs/NATIVE_DECODER_INVENTORY.md:16</code>: 1200 baud is physically RF-verified; 512/2400 baud have narrower physical RF validation.
          </div>
        </div>
      )}

      {/* Control Strip */}
      <div className="grid grid-cols-1 gap-3 md:grid-cols-4">
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-3 font-mono">
          <div className="text-[10px] text-slate-400">TUNED FREQUENCY</div>
          <div className="mt-1 text-xl font-bold text-slate-100">
            {(freqHz / 1_000_000).toFixed(4)} MHz
          </div>
          <div className="mt-1 text-[10px] text-emerald-300">
            {demoActive
              ? pocsag.scanning
                ? `SCANNING ${pocsag.scan_index + 1}/${pocsag.scan_count} (${(pocsag.scan_frequency_hz / 1e6).toFixed(3)} MHz)`
                : `LOCK: ${pocsag.stats.lock.toUpperCase()} · ${pocsag.stats.detected_baud || '--'} BPS`
              : 'NO LIVE SNAPSHOT'}
          </div>
        </div>

        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-3 font-mono">
          <div className="text-[10px] text-slate-400">BAUD OVERRIDE</div>
          <div className="mt-1.5 flex flex-wrap gap-1">
            {([0, 512, 1200, 2400] as const).map((b) => (
              <button
                key={b}
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('set_baud', { value: b })}
                className={`rounded border px-2 py-1 text-[11px] font-semibold disabled:opacity-40 ${
                  demoActive && pocsag.baud_override === b
                    ? 'border-emerald-400 bg-emerald-500/20 text-emerald-200'
                    : 'border-[#00bfff]/55 bg-black text-slate-400'
                }`}
              >
                {b === 0 ? 'AUTO' : b}
              </button>
            ))}
          </div>
        </div>

        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-3 font-mono">
          <div className="text-[10px] text-slate-400">FSK POLARITY</div>
          <div className="mt-1.5 flex gap-1">
            {(
              [
                [0, 'AUTO'],
                [1, 'NORM'],
                [2, 'INV'],
              ] as const
            ).map(([val, label]) => (
              <button
                key={val}
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('set_polarity', { value: val })}
                className={`flex-1 rounded border px-2 py-1 text-[11px] font-semibold disabled:opacity-40 ${
                  demoActive && pocsag.polarity_override === val
                    ? 'border-emerald-400 bg-emerald-500/20 text-emerald-200'
                    : 'border-[#00bfff]/55 bg-black text-slate-400'
                }`}
              >
                {label}
              </button>
            ))}
          </div>
        </div>

        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-3 font-mono">
          <div className="text-[10px] text-slate-400">CHANNEL DISCOVERY</div>
          <div className="mt-1.5 flex items-center gap-2">
            <button
              type="button"
              disabled={!demoActive}
              onClick={() => void onPreviewAction('toggle_scan')}
              className={`flex-1 rounded border px-3 py-1.5 text-xs font-bold disabled:opacity-40 ${
                demoActive && pocsag.scanning
                  ? 'border-amber-400 bg-amber-500/20 text-amber-200'
                  : 'border-cyan-500/40 bg-cyan-500/10 text-cyan-200'
              }`}
            >
              {demoActive && pocsag.scanning ? 'CANCEL SCAN' : 'FIND PAGERS'}
            </button>
          </div>
          <div className="mt-1 text-[10px] text-slate-500">
            {demoActive ? `${pocsag.scan_count} configured candidates` : 'Requires firmware API'}
          </div>
        </div>
      </div>

      {/* LIVE TAB */}
      {activeTab === 'live' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-3">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <div className="relative flex-1 min-w-[200px] max-w-sm">
              <Search className="pointer-events-none absolute left-2.5 top-2.5 h-3.5 w-3.5 text-slate-500" />
              <input
                type="text"
                value={filterQuery}
                onChange={(e) => setFilterQuery(e.target.value)}
                placeholder="Filter CAPCODE, baud, or message text..."
                className="w-full rounded border border-[#00bfff]/55 bg-black py-1.5 pl-8 pr-3 font-mono text-xs text-slate-100 placeholder:text-slate-500"
              />
            </div>
            <div className="flex gap-1.5">
              {(['all', 'alpha', 'numeric', 'tone_only'] as const).map((t) => (
                <button
                  key={t}
                  type="button"
                  onClick={() => setTypeFilter(t)}
                  className={`rounded border px-2.5 py-1 font-mono text-[10px] uppercase ${
                    typeFilter === t
                      ? 'border-emerald-400 bg-emerald-500/15 text-emerald-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  {t.replace('_', ' ')}
                </button>
              ))}
            </div>
          </div>

          {filteredMessages.length === 0 ? (
            <div className="rounded border border-[#00bfff]/55 bg-black p-8 text-center font-mono text-xs text-slate-400">
              {demoActive
                ? 'No decoded POCSAG messages match current filter.'
                : 'Waiting for POCSAG firmware endpoint (/api/pocsag/snapshot). Zero synthetic messages shown.'}
            </div>
          ) : (
            <div className="space-y-2">
              {filteredMessages.map((msg) => (
                <div
                  key={msg.id}
                  className="rounded border border-[#00bfff]/55 bg-black p-3 font-mono text-xs"
                >
                  <div className="flex flex-wrap items-center justify-between gap-2 text-[11px]">
                    <div className="flex flex-wrap items-center gap-2">
                      <span className="font-bold text-emerald-300">
                        CAP {String(msg.capcode).padStart(7, '0')}
                      </span>
                      <span className="rounded bg-slate-800 px-1.5 py-0.5 text-[10px] text-slate-300">
                        F{msg.function} · {msg.type.toUpperCase()}
                      </span>
                      <span className="text-cyan-300">
                        {msg.baud} BPS{msg.inverted ? ' INV' : ''}
                      </span>
                      {msg.corrected_bits > 0 && (
                        <span className="rounded border border-amber-500/40 bg-amber-500/10 px-1.5 py-0.5 text-[10px] text-amber-300">
                          BCH +{msg.corrected_bits}b
                        </span>
                      )}
                      {msg.truncated && (
                        <span className="rounded border border-rose-500/40 bg-rose-500/10 px-1.5 py-0.5 text-[10px] text-rose-300">
                          TRUNCATED
                        </span>
                      )}
                    </div>
                    <span className="text-[10px] text-slate-500">
                      # {msg.id} · {(msg.timestamp_ms / 1000).toFixed(1)}s
                    </span>
                  </div>
                  <div className="mt-1.5 whitespace-pre-wrap break-words text-slate-100">
                    {msg.type === 'tone_only' ? '(TONE-ONLY ALERT — NO TEXT PAYLOAD)' : sanitizePocsagText(msg.text)}
                  </div>
                </div>
              ))}
            </div>
          )}
        </div>
      )}

      {/* IDS TAB (Read-only CAPCODE summaries matching pocsag_dashboard.hpp:41-44) */}
      {activeTab === 'ids' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
          <div className="mb-3 flex items-center justify-between">
            <div className="flex items-center gap-2 font-mono text-xs font-bold text-slate-200">
              <Users className="h-4 w-4 text-emerald-300" />
              CAPCODE IDENTITIES (MAX 12 · READ-ONLY PER pocsag_dashboard.hpp:41)
            </div>
          </div>
          {demoActive && pocsag.identities.length > 0 ? (
            <div className="overflow-x-auto">
              <table className="w-full text-left font-mono text-xs">
                <thead className="border-b border-[#00bfff]/55 text-[10px] text-slate-400">
                  <tr>
                    <th className="px-3 py-2">CAPCODE</th>
                    <th className="px-3 py-2">ALIAS</th>
                    <th className="px-3 py-2">GROUP</th>
                    <th className="px-3 py-2">FLAGS</th>
                    <th className="px-3 py-2 text-right">HITS</th>
                  </tr>
                </thead>
                <tbody className="divide-y divide-[#00bfff]/30/70">
                  {pocsag.identities.map((id) => (
                    <tr key={id.capcode}>
                      <td className="px-3 py-2 font-bold text-emerald-300">{String(id.capcode).padStart(7, '0')}</td>
                      <td className="px-3 py-2 text-slate-200">{id.alias || '—'}</td>
                      <td className="px-3 py-2 text-slate-400">{id.group || '—'}</td>
                      <td className="px-3 py-2">
                        {id.watched && <span className="mr-1 rounded bg-cyan-500/20 px-1.5 py-0.5 text-[10px] text-cyan-200">WATCH</span>}
                        {id.muted && <span className="rounded bg-rose-500/20 px-1.5 py-0.5 text-[10px] text-rose-200">MUTE</span>}
                      </td>
                      <td className="px-3 py-2 text-right text-slate-200">{id.hit_count}</td>
                    </tr>
                  ))}
                </tbody>
              </table>
            </div>
          ) : (
            <div className="rounded border border-[#00bfff]/55 bg-black p-6 text-center font-mono text-xs text-slate-400">
              No CAPCODE summaries available.
            </div>
          )}
        </div>
      )}

      {/* SIGNAL TAB (2-FSK discriminator soft-symbol clusters + FEC strip) */}
      {activeTab === 'signal' && (
        <div className="grid grid-cols-1 gap-4 lg:grid-cols-2">
          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono">
            <div className="flex items-center gap-2 text-xs font-bold text-slate-200">
              <Signal className="h-4 w-4 text-emerald-300" />
              2-FSK SOFT SYMBOL CLUSTERS (64 SAMPLES)
            </div>
            {demoActive ? (
              <>
                <div className="mt-3 flex h-32 items-center gap-0.5 rounded border border-[#00bfff]/55 bg-black p-2">
                  {pocsag.stats.soft_symbols.map((val, i) => {
                    const pct = Math.max(0, Math.min(100, ((val + 1.2) / 2.4) * 100));
                    return (
                      <div key={i} className="relative h-full flex-1">
                        <div
                          className={`absolute left-0 right-0 h-2 rounded-full ${
                            val >= 0 ? 'bg-emerald-400' : 'bg-cyan-400'
                          }`}
                          style={{ bottom: `${pct}%` }}
                        />
                      </div>
                    );
                  })}
                </div>
                <div className="mt-3 grid grid-cols-2 gap-2 text-xs">
                  <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                    <div className="text-[10px] text-slate-400">FSK DEVIATION</div>
                    <div className="font-bold text-slate-100">±{pocsag.stats.fsk_deviation_hz.toFixed(0)} Hz</div>
                  </div>
                  <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                    <div className="text-[10px] text-slate-400">FREQ OFFSET</div>
                    <div className="font-bold text-slate-100">{pocsag.stats.frequency_offset_hz.toFixed(0)} Hz</div>
                  </div>
                </div>
              </>
            ) : (
              <div className="mt-3 rounded border border-[#00bfff]/55 bg-black p-6 text-center text-xs text-slate-400">
                No FSK discriminator samples available.
              </div>
            )}
          </div>

          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono">
            <div className="text-xs font-bold text-slate-200">BCH(31,21) FEC OUTCOME STRIP (64 CODEWORDS)</div>
            {demoActive ? (
              <>
                <div className="mt-3 grid grid-cols-16 gap-1 rounded border border-[#00bfff]/55 bg-black p-2">
                  {pocsag.stats.fec_history.map((outcome, i) => (
                    <div
                      key={i}
                      className={`h-4 rounded-xs ${
                        outcome === 0
                          ? 'bg-emerald-500/80'
                          : outcome === 1
                          ? 'bg-amber-400/90'
                          : 'bg-rose-500/90'
                      }`}
                      title={outcome === 0 ? 'Valid' : outcome === 1 ? 'Corrected' : 'Uncorrectable'}
                    />
                  ))}
                </div>
                <div className="mt-3 grid grid-cols-3 gap-2 text-xs">
                  <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                    <div className="text-[10px] text-slate-400">VALID CW</div>
                    <div className="font-bold text-emerald-300">{pocsag.stats.codewords_valid}</div>
                  </div>
                  <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                    <div className="text-[10px] text-slate-400">CORRECTED</div>
                    <div className="font-bold text-amber-300">{pocsag.stats.codewords_corrected}</div>
                  </div>
                  <div className="rounded border border-[#00bfff]/55 bg-black p-2">
                    <div className="text-[10px] text-slate-400">UNCORR</div>
                    <div className="font-bold text-rose-300">{pocsag.stats.codewords_uncorrectable}</div>
                  </div>
                </div>
              </>
            ) : (
              <div className="mt-3 rounded border border-[#00bfff]/55 bg-black p-6 text-center text-xs text-slate-400">
                No BCH FEC telemetry available.
              </div>
            )}
          </div>
        </div>
      )}

      {/* ACTIVITY TAB */}
      {activeTab === 'activity' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono">
          <div className="flex items-center gap-2 text-xs font-bold text-slate-200">
            <Activity className="h-4 w-4 text-emerald-300" />
            DECODER COUNTERS & CANDIDATE FREQUENCIES
          </div>
          <div className="mt-3 grid grid-cols-2 gap-3 md:grid-cols-4 text-xs">
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="text-[10px] text-slate-400">BATCHES SYNCED</div>
              <div className="mt-1 text-lg font-bold text-slate-100">{demoActive ? pocsag.stats.batches_synced : '—'}</div>
            </div>
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="text-[10px] text-slate-400">SYNC LOSSES</div>
              <div className="mt-1 text-lg font-bold text-slate-100">{demoActive ? pocsag.stats.sync_losses : '—'}</div>
            </div>
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="text-[10px] text-slate-400">ALPHA / NUM / TONE</div>
              <div className="mt-1 text-lg font-bold text-emerald-300">
                {demoActive
                  ? `${pocsag.stats.messages_alpha} / ${pocsag.stats.messages_numeric} / ${pocsag.stats.messages_tone_only}`
                  : '—'}
              </div>
            </div>
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="text-[10px] text-slate-400">TOTAL DECODED</div>
              <div className="mt-1 text-lg font-bold text-cyan-300">{demoActive ? pocsag.stats.messages_decoded : '—'}</div>
            </div>
          </div>
        </div>
      )}

      {/* ARCHIVE TAB */}
      {activeTab === 'archive' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-2 text-xs text-slate-300">
          <div className="flex items-center gap-2 font-mono text-xs font-bold text-slate-200">
            <Archive className="h-4 w-4 text-emerald-300" />
            SD ARCHIVE & BOUNDED MEMORY CONTRACT
          </div>
          <p className="text-slate-400">
            Per <code className="font-mono">pocsag_dashboard.hpp:22-25</code>, the live RAM snapshot holds at most 12 recent messages and 12 CAPCODE summaries; deeper persistence belongs to the SD archive (<code className="font-mono">pocsag_store.hpp</code>) which is not yet exposed over HTTP.
          </p>
        </div>
      )}
    </div>
  );
};

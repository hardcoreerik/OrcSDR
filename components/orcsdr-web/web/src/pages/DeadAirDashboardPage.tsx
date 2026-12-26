import React, { useMemo, useState } from 'react';
import {
  Activity,
  AlertCircle,
  Bookmark,
  FileAudio,
  Home as HomeIcon,
  Radio,
  Sparkles,
  Thermometer,
  Volume2,
} from 'lucide-react';
import type {
  ConnectionMode,
  DashboardId,
  DeadAirPreviewState,
  DeadAirReading,
  FirmwareStatus,
} from '../types/orcsdr';
import { SpectrumWaterfall } from '../components/SpectrumWaterfall';
import {
  ELDER_FUTHARK_RUNES,
  VEIL26_ALGORITHM,
  VEIL26_DICTIONARY_ID,
  Veil26Engine,
  veil26DigitalRoot,
} from '../utils/deadAirVeil26';

interface DeadAirDashboardPageProps {
  status: FirmwareStatus | null;
  deadAir: DeadAirPreviewState | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onPreviewAction: (action: string, payload?: Record<string, unknown>) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

type DeadAirTab = 'overview' | 'spectrum' | 'audio' | 'environment' | 'events' | 'review';

function ProvenanceTag({ kind }: { kind: 'MEASURED' | 'DERIVED' | 'INTERPRETED' | 'SIMULATED' | 'STALE' | 'UNAVAILABLE' }) {
  const styles: Record<typeof kind, string> = {
    MEASURED: 'border-emerald-500/40 bg-emerald-500/10 text-emerald-300',
    DERIVED: 'border-cyan-500/40 bg-cyan-500/10 text-cyan-300',
    INTERPRETED: 'border-fuchsia-500/40 bg-fuchsia-500/10 text-fuchsia-300',
    SIMULATED: 'border-amber-500/40 bg-amber-500/10 text-amber-300',
    STALE: 'border-orange-500/40 bg-orange-500/10 text-orange-300',
    UNAVAILABLE: 'border-[#00bfff]/55 bg-black text-slate-400',
  };
  return (
    <span className={`rounded border px-1.5 py-0.5 font-mono text-[9px] font-bold ${styles[kind]}`}>
      {kind}
    </span>
  );
}

function formatReading(reading: DeadAirReading | undefined, unit: string, demoActive: boolean): { text: string; tag: 'SIMULATED' | 'STALE' | 'UNAVAILABLE' } {
  if (!demoActive || !reading || !reading.present || !reading.valid || reading.status !== 'current') {
    return { text: '--', tag: reading?.status === 'stale' ? 'STALE' : 'UNAVAILABLE' };
  }
  return { text: `${reading.value.toFixed(1)} ${unit}`, tag: 'SIMULATED' };
}

export const DeadAirDashboardPage: React.FC<DeadAirDashboardPageProps> = ({
  status,
  deadAir,
  connectionMode,
  binsRef,
  onPreviewAction,
  onNavigate,
}) => {
  const [activeTab, setActiveTab] = useState<DeadAirTab>('overview');
  const [veilOpen, setVeilOpen] = useState(false);

  const isSimulated = connectionMode === 'simulated' && deadAir !== null;
  const demoActive = isSimulated && deadAir.demo_mode;
  const freqHz = demoActive ? deadAir.frequency_hz : status?.frequency_hz ?? 146_520_000;

  // Deterministic VEIL-26 computation from real (or preview-simulated) observed frequency & level pairs
  const veilComputation = useMemo(() => {
    if (!demoActive || !deadAir.veil_enabled) return null;
    const eng = new Veil26Engine(deadAir.veil_intention);
    const frames = [];
    const usableEvents = [...deadAir.events].reverse().filter((ev) => ev.source === 'rf' || ev.source === 'audio');
    for (const ev of usableEvents) {
      frames.push(eng.feedRf(ev.frequency_hz, ev.value));
    }
    if (deadAir.rf_level_dbfs.valid && deadAir.rf_level_dbfs.status === 'current') {
      frames.push(eng.feedRf(deadAir.frequency_hz, deadAir.rf_level_dbfs.value));
    }
    const latest = frames.length > 0 ? frames[frames.length - 1] : null;
    const rune = latest ? ELDER_FUTHARK_RUNES[latest.state % ELDER_FUTHARK_RUNES.length] : null;
    return {
      seed: eng.seed,
      state: eng.state,
      frameCount: eng.frames,
      letters: eng.letters,
      seqA1Z26: eng.sequenceA1Z26(),
      seqPyth: eng.sequencePythagorean(),
      latest,
      rune,
    };
  }, [demoActive, deadAir]);

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      {/* Header matching apps/orcsdr-tab5/ui/dead_air_dashboard.hpp 6 tabs + VEIL overlay */}
      <div className="rounded-lg border border-[#00bfff]/55 bg-black px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-md border border-violet-500/40 bg-violet-500/15 text-violet-300">
              <Activity className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-slate-100">DEAD AIR</h1>
                <span className="rounded border border-violet-500/40 bg-violet-500/10 px-2 py-0.5 font-mono text-[10px] font-bold text-violet-300">
                  OBSERVATION & EVIDENCE LOGGER
                </span>
                <span className="rounded border border-[#00bfff]/55 bg-black px-2 py-0.5 font-mono text-[10px] text-slate-300">
                  RELATIVE dBFS · NO PARANORMAL CLAIMS
                </span>
                {isSimulated && (
                  <span className="rounded border border-amber-500/40 bg-amber-500/10 px-2 py-0.5 font-mono text-[10px] font-semibold text-amber-300">
                    {demoActive ? 'SIMULATED PREVIEW' : 'DEMO OFF (ISOLATED)'}
                  </span>
                )}
              </div>
              <p className="mt-0.5 text-xs text-slate-400">
                RF & audio baseline deviation monitor, Unit ENV III sensor telemetry (Temp/RH/Pressure), event journal, SHA-256 clip verification & optional VEIL-26 symbolic transform (dead_air_model.hpp).
              </p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={() => setVeilOpen((v) => !v)}
              className={`flex items-center gap-1.5 rounded border px-3 py-1.5 font-mono text-[11px] font-semibold ${
                veilOpen
                  ? 'border-fuchsia-400 bg-fuchsia-500/20 text-fuchsia-100'
                  : 'border-fuchsia-500/40 bg-fuchsia-500/10 text-fuchsia-200'
              }`}
            >
              <Sparkles className="h-3.5 w-3.5" />
              VEIL-26 {veilOpen ? 'CLOSE' : 'OVERLAY'}
            </button>
            <button
              type="button"
              onClick={() => onNavigate('home')}
              className="flex items-center gap-1.5 rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 font-mono text-[11px] text-slate-300"
            >
              <HomeIcon className="h-3.5 w-3.5" />
              HOME
            </button>
          </div>
        </div>

        {/* 6 Native Tabs: OVERVIEW | SPECTRUM | AUDIO | ENVIRONMENT | EVENTS | REVIEW */}
        <div className="mt-3 flex flex-wrap items-center justify-between gap-2 border-t border-[#00bfff]/55 pt-3">
          <div className="flex flex-wrap gap-1.5">
            {(
              [
                ['overview', 'OVERVIEW'],
                ['spectrum', 'SPECTRUM'],
                ['audio', 'AUDIO'],
                ['environment', 'ENVIRONMENT'],
                ['events', 'EVENTS'],
                ['review', 'REVIEW'],
              ] as Array<[DeadAirTab, string]>
            ).map(([tab, label]) => (
              <button
                key={tab}
                type="button"
                onClick={() => setActiveTab(tab)}
                className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold transition ${
                  activeTab === tab
                    ? 'border-violet-400/70 bg-violet-500/15 text-violet-200'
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
              {(['monitoring', 'env_absent', 'disconnected'] as const).map((sc) => (
                <button
                  key={sc}
                  type="button"
                  onClick={() => void onPreviewAction('set_scenario', { value: sc })}
                  className={`rounded border px-2 py-1 font-mono text-[10px] uppercase ${
                    deadAir.demo_scenario === sc
                      ? 'border-violet-400/60 bg-violet-500/15 text-violet-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  {sc.replace('_', ' ')}
                </button>
              ))}
            </div>
          )}
        </div>
      </div>

      {connectionMode === 'hardware' && (
        <div className="flex items-start gap-2.5 rounded-lg border border-amber-500/40 bg-amber-500/10 px-4 py-2.5 text-xs text-amber-100">
          <AlertCircle className="mt-0.5 h-4 w-4 shrink-0 text-amber-300" />
          <div>
            <strong>Hardware Integration Required:</strong> <code className="font-mono">open=dead_air</code> is not yet in <code className="font-mono">web_command.hpp</code> and no HTTP/WS endpoint exposes Dead Air sensor readings, event journal, or audio clips yet. All readings show <code className="font-mono">--</code> / <code className="font-mono">UNAVAILABLE</code> — never fabricated.
          </div>
        </div>
      )}

      {/* Optional VEIL-26 Overlay (strictly labeled INTERPRETED) */}
      {veilOpen && (
        <div className="rounded-lg border border-fuchsia-500/40 bg-[#120d1a] p-4 space-y-3 font-mono text-xs">
          <div className="flex flex-wrap items-center justify-between gap-2">
            <div className="flex flex-wrap items-center gap-2">
              <Sparkles className="h-4 w-4 text-fuchsia-300" />
              <span className="font-bold text-fuchsia-200">
                VEIL-26 DETERMINISTIC SYMBOL TRANSFORM ({VEIL26_ALGORITHM})
              </span>
              <ProvenanceTag kind="INTERPRETED" />
              <span className="rounded border border-[#00bfff]/55 bg-black px-1.5 py-0.5 text-[10px] text-slate-400">
                DICT: {VEIL26_DICTIONARY_ID}
              </span>
            </div>
            <div className="flex flex-wrap items-center gap-2">
              <button
                type="button"
                disabled={!demoActive}
                onClick={() => void onPreviewAction('toggle_veil')}
                className={`rounded border px-3 py-1 font-semibold disabled:opacity-40 ${
                  demoActive && deadAir.veil_enabled
                    ? 'border-fuchsia-400 bg-fuchsia-500/20 text-fuchsia-100'
                    : 'border-[#00bfff]/55 bg-black text-slate-400'
                }`}
              >
                ANALYSIS {demoActive && deadAir.veil_enabled ? 'ON' : 'OFF'}
              </button>
              <button
                type="button"
                disabled={!demoActive}
                onClick={() =>
                  void onPreviewAction('set_veil_alphabet', {
                    value: deadAir?.veil_alphabet === 'latin' ? 'elder' : 'latin',
                  })
                }
                className="rounded border border-[#00bfff]/55 bg-black px-2.5 py-1 text-slate-300 disabled:opacity-40"
              >
                ALPHABET: {(deadAir?.veil_alphabet ?? 'latin').toUpperCase()}
              </button>
            </div>
          </div>

          <p className="font-sans text-[11px] text-slate-300">
            <strong>Provenance notice (dead_air_veil26.hpp):</strong> VEIL-26 is an optional, reproducible arithmetic recipe transforming real measured (frequency_hz, level_dbfs) pairs into symbols. It is NOT a signal detector, NOT a classifier, and NOT a recovered RF message. Dictionary <code className="font-mono">{VEIL26_DICTIONARY_ID}</code> is the native placeholder table.
          </p>

          {demoActive && deadAir.veil_enabled && veilComputation ? (
            <div className="grid grid-cols-1 gap-3 md:grid-cols-3">
              <div className="rounded border border-fuchsia-500/30 bg-[#0b0812] p-3">
                <div className="text-[10px] text-slate-400">SEED / STATE / FRAMES</div>
                <div className="mt-1 text-slate-100">
                  SEED 0x{veilComputation.seed.toString(16).toUpperCase().padStart(8, '0')}
                </div>
                <div className="text-fuchsia-300">
                  STATE 0x{veilComputation.state.toString(16).toUpperCase().padStart(8, '0')} · {veilComputation.frameCount} frames
                </div>
              </div>
              <div className="rounded border border-fuchsia-500/30 bg-[#0b0812] p-3">
                <div className="text-[10px] text-slate-400">LATEST INTERPRETED SYMBOL</div>
                <div className="mt-1 flex items-baseline gap-2 text-lg font-bold text-fuchsia-200">
                  <span>
                    {deadAir.veil_alphabet === 'elder' && veilComputation.rune
                      ? `${veilComputation.rune.glyph} (${veilComputation.rune.name})`
                      : veilComputation.latest?.letter ?? '—'}
                  </span>
                  <span className="text-sm text-cyan-300">{veilComputation.latest?.word ?? '—'}</span>
                </div>
                <div className="text-[10px] text-slate-400">
                  Word A1Z26={veilComputation.latest?.wordA1Z26 ?? 0} · Pyth={veilComputation.latest?.wordPythagorean ?? 0}
                </div>
              </div>
              <div className="rounded border border-fuchsia-500/30 bg-[#0b0812] p-3">
                <div className="text-[10px] text-slate-400">SEQUENCE TAIL & GEMATRIA</div>
                <div className="mt-1 break-all text-slate-100">{veilComputation.letters || '—'}</div>
                <div className="mt-1 text-[10px] text-slate-400">
                  A1Z26={veilComputation.seqA1Z26} (root {veil26DigitalRoot(veilComputation.seqA1Z26)}) · Pyth={veilComputation.seqPyth}
                </div>
              </div>
            </div>
          ) : (
            <div className="rounded border border-[#00bfff]/55 bg-[#0b0812] p-3 text-slate-400">
              VEIL-26 analysis is currently OFF or no settled receiver observation is available.
            </div>
          )}
        </div>
      )}

      {/* OVERVIEW TAB */}
      {activeTab === 'overview' && (
        <div className="space-y-4">
          <div className="grid grid-cols-2 gap-3 md:grid-cols-3 lg:grid-cols-6 font-mono">
            {[
              { label: 'RF LEVEL', data: formatReading(deadAir?.rf_level_dbfs, 'dBFS', demoActive), note: 'Relative dBFS' },
              { label: 'AUDIO LEVEL', data: formatReading(deadAir?.audio_level_dbfs, 'dBFS', demoActive), note: 'Demod audio' },
              { label: 'TEMPERATURE', data: formatReading(deadAir?.temperature_c, '°C', demoActive), note: 'Unit ENV III' },
              { label: 'HUMIDITY', data: formatReading(deadAir?.humidity_rh, '%RH', demoActive), note: 'Unit ENV III' },
              { label: 'PRESSURE', data: formatReading(deadAir?.pressure_hpa, 'hPa', demoActive), note: 'Unit ENV III' },
              { label: 'DEVICE MOTION', data: formatReading(deadAir?.motion_g, 'g', demoActive), note: 'Device IMU only' },
            ].map((card) => (
              <div key={card.label} className="rounded-lg border border-[#00bfff]/55 bg-black p-3">
                <div className="flex items-center justify-between gap-1">
                  <span className="text-[10px] text-slate-400">{card.label}</span>
                  <ProvenanceTag kind={card.data.tag} />
                </div>
                <div className="mt-1.5 text-lg font-bold text-slate-100">{card.data.text}</div>
                <div className="mt-0.5 text-[10px] text-slate-500">{card.note}</div>
              </div>
            ))}
          </div>

          {/* Controls & RF History Strip */}
          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-3">
            <div className="flex flex-wrap items-center justify-between gap-2">
              <div className="flex flex-wrap items-center gap-2 font-mono text-xs">
                <span className="font-bold text-slate-200">{(freqHz / 1e6).toFixed(4)} MHz</span>
                {(['NFM', 'WFM', 'AM', 'USB', 'LSB'] as const).map((m) => (
                  <button
                    key={m}
                    type="button"
                    disabled={!demoActive}
                    onClick={() => void onPreviewAction('set_demod', { value: m })}
                    className={`rounded border px-2 py-1 text-[11px] disabled:opacity-40 ${
                      demoActive && deadAir.demod === m
                        ? 'border-violet-400 bg-violet-500/20 text-violet-100'
                        : 'border-[#00bfff]/55 bg-black text-slate-400'
                    }`}
                  >
                    {m}
                  </button>
                ))}
              </div>
              <div className="flex flex-wrap items-center gap-2 font-mono text-xs">
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('mark_manual')}
                  className="flex items-center gap-1 rounded border border-cyan-500/40 bg-cyan-500/10 px-3 py-1.5 text-cyan-200 disabled:opacity-40"
                >
                  <Bookmark className="h-3.5 w-3.5" />
                  MARK EVENT
                </button>
                <button
                  type="button"
                  disabled={!demoActive}
                  onClick={() => void onPreviewAction('toggle_sweep')}
                  className={`rounded border px-3 py-1.5 disabled:opacity-40 ${
                    demoActive && deadAir.sweeping
                      ? 'border-amber-400 bg-amber-500/20 text-amber-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-300'
                  }`}
                >
                  SWEEP {demoActive && deadAir.sweeping ? 'RUNNING' : 'IDLE'}
                </button>
              </div>
            </div>

            {/* RF Level History Strip (gaps rendered as explicit breaks, never interpolated) */}
            <div className="rounded border border-[#00bfff]/55 bg-black p-3">
              <div className="mb-1.5 flex items-center justify-between font-mono text-[10px] text-slate-400">
                <span>RF LEVEL HISTORY STRIP (GAPS LEFT BLANK — NEVER INTERPOLATED)</span>
                <span>SENSITIVITY: {(deadAir?.sensitivity ?? 'standard').toUpperCase()}</span>
              </div>
              <div className="flex h-20 items-end gap-0.5">
                {demoActive && deadAir.rf_history_dbfs.length > 0 ? (
                  deadAir.rf_history_dbfs.map((v, i) => {
                    if (v === null) {
                      return <div key={i} className="h-full flex-1 bg-rose-950/30" title="Gap (retune/unsettled)" />;
                    }
                    const pct = Math.max(4, Math.min(100, ((v + 80) / 60) * 100));
                    return (
                      <div
                        key={i}
                        className={`flex-1 rounded-t-xs ${v > -45 ? 'bg-amber-400' : 'bg-violet-400/80'}`}
                        style={{ height: `${pct}%` }}
                      />
                    );
                  })
                ) : (
                  <div className="m-auto font-mono text-xs text-slate-500">No settled RF history available</div>
                )}
              </div>
            </div>
          </div>
        </div>
      )}

      {/* SPECTRUM TAB */}
      {activeTab === 'spectrum' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4">
          <div className="mb-2 flex justify-between font-mono text-xs text-slate-400">
            <span>DEAD AIR SPECTRUM ({(freqHz / 1e6).toFixed(4)} MHz · RELATIVE dBFS)</span>
            <span>64-BIN LIVE FFT</span>
          </div>
          <SpectrumWaterfall
            binsRef={binsRef}
            frequencyHz={freqHz}
            spanHz={status?.span_hz ?? 960_000}
            filterBandwidthHz={status?.filter_bandwidth_hz ?? 12_500}
            graphicsEnabled={Boolean((demoActive ? deadAir.receiver_ready : status?.receiving) && connectionMode !== 'disconnected')}
          />
        </div>
      )}

      {/* AUDIO TAB */}
      {activeTab === 'audio' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono">
          <div className="flex items-center gap-2 text-xs font-bold text-slate-200">
            <Volume2 className="h-4 w-4 text-violet-300" />
            DEMODULATED AUDIO ENVELOPE (MEASURED ONLY — NEVER SYNTHESIZED)
          </div>
          {demoActive && deadAir.audio_available ? (
            <div className="mt-3 flex h-32 items-end gap-1 rounded border border-[#00bfff]/55 bg-black p-3">
              {deadAir.audio_envelope.map((v, i) => (
                <div
                  key={i}
                  className="flex-1 rounded-t bg-emerald-400/80"
                  style={{ height: `${Math.max(4, Math.min(100, v * 100))}%` }}
                />
              ))}
            </div>
          ) : (
            <div className="mt-3 rounded border border-[#00bfff]/55 bg-black p-6 text-center text-xs text-slate-400">
              Not demodulating — audio envelope unavailable.
            </div>
          )}
        </div>
      )}

      {/* ENVIRONMENT TAB */}
      {activeTab === 'environment' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-3 font-mono text-xs">
          <div className="flex items-center justify-between">
            <div className="flex items-center gap-2 font-bold text-slate-200">
              <Thermometer className="h-4 w-4 text-violet-300" />
              UNIT ENV III SENSOR TELEMETRY (dead_air_env.hpp)
            </div>
            <ProvenanceTag kind={demoActive && deadAir.environment_sensor_attached ? 'SIMULATED' : 'UNAVAILABLE'} />
          </div>
          {!demoActive || !deadAir.environment_sensor_attached ? (
            <div className="rounded border border-[#00bfff]/55 bg-black p-6 text-center text-slate-400">
              Unit ENV III I2C sensor not attached or unavailable over HTTP. Readings show <code className="font-mono">--</code> (no fabricated environmental values).
            </div>
          ) : (
            <div className="grid grid-cols-1 gap-3 md:grid-cols-3">
              <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                <div className="text-[10px] text-slate-400">TEMPERATURE</div>
                <div className="mt-1 text-xl font-bold text-slate-100">{deadAir.temperature_c.value.toFixed(1)} °C</div>
                <div className="text-[10px] text-slate-500">Baseline {deadAir.temperature_c.baseline.toFixed(1)} °C</div>
              </div>
              <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                <div className="text-[10px] text-slate-400">RELATIVE HUMIDITY</div>
                <div className="mt-1 text-xl font-bold text-slate-100">{deadAir.humidity_rh.value.toFixed(1)} %RH</div>
                <div className="text-[10px] text-slate-500">Baseline {deadAir.humidity_rh.baseline.toFixed(1)} %RH</div>
              </div>
              <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                <div className="text-[10px] text-slate-400">BAROMETRIC PRESSURE</div>
                <div className="mt-1 text-xl font-bold text-slate-100">{deadAir.pressure_hpa.value.toFixed(1)} hPa</div>
                <div className="text-[10px] text-slate-500">Baseline {deadAir.pressure_hpa.baseline.toFixed(1)} hPa</div>
              </div>
            </div>
          )}
        </div>
      )}

      {/* EVENTS TAB */}
      {activeTab === 'events' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono text-xs">
          <div className="mb-3 flex items-center justify-between font-bold text-slate-200">
            <span>EVENT JOURNAL (MAX 48 · dead_air_model.hpp)</span>
            <span className="text-[10px] text-slate-400">
              {demoActive ? `RECORDER: ${deadAir.recorder_state.toUpperCase()} (${deadAir.recorder_saved} SAVED)` : 'UNAVAILABLE'}
            </span>
          </div>
          {demoActive && deadAir.events.length > 0 ? (
            <div className="space-y-1.5">
              {deadAir.events.map((ev) => (
                <div
                  key={ev.sequence}
                  className="flex flex-wrap items-center justify-between gap-2 rounded border border-[#00bfff]/55 bg-black px-3 py-2"
                >
                  <span className="font-bold text-violet-300">#{ev.sequence}</span>
                  <span className="uppercase text-cyan-300">{ev.source} / {ev.kind.replace('_', ' ')}</span>
                  <span className="text-slate-200">{(ev.frequency_hz / 1e6).toFixed(4)} MHz</span>
                  <span className="text-slate-300">
                    Val {ev.value.toFixed(1)} (ref {ev.reference.toFixed(1)})
                  </span>
                </div>
              ))}
            </div>
          ) : (
            <div className="rounded border border-[#00bfff]/55 bg-black p-6 text-center text-slate-400">
              No logged Dead Air events.
            </div>
          )}
        </div>
      )}

      {/* REVIEW TAB */}
      {activeTab === 'review' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono text-xs">
          <div className="mb-3 flex items-center gap-2 font-bold text-slate-200">
            <FileAudio className="h-4 w-4 text-violet-300" />
            EVENT-LINKED AUDIO CLIPS & SHA-256 INTEGRITY (MAX 4 · dead_air_model.hpp)
          </div>
          {demoActive && deadAir.clips.length > 0 ? (
            <div className="space-y-2">
              {deadAir.clips.map((clip) => (
                <div
                  key={clip.name}
                  className="flex flex-wrap items-center justify-between gap-2 rounded border border-[#00bfff]/55 bg-black px-3 py-2"
                >
                  <div>
                    <div className="font-bold text-slate-100">{clip.name}</div>
                    <div className="text-[10px] text-slate-400">
                      SHA256-16: {clip.sha16} · {clip.demod} · {(clip.frequency_hz / 1e6).toFixed(4)} MHz
                    </div>
                  </div>
                  <div className="text-right text-[11px] text-slate-300">
                    {(clip.duration_ds / 10).toFixed(1)} s · {clip.mic ? 'MIC' : 'RX AUDIO'}
                  </div>
                </div>
              ))}
            </div>
          ) : (
            <div className="rounded border border-[#00bfff]/55 bg-black p-6 text-center text-slate-400">
              No saved clips available over HTTP.
            </div>
          )}
        </div>
      )}
    </div>
  );
};

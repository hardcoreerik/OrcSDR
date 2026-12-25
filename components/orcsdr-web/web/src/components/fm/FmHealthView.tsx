import React from 'react';
import type { FirmwareStatus, PreviewFmState } from '../../types/orcsdr';
import {
  evaluateFmPipelineHealth,
  formatFmMhz,
  type HealthSeverity,
} from '../../utils/fmBroadcast';
import {
  DAB_MAX_CAPACITY_UNITS,
  dabCapacityUtilizationPct,
  evaluateDabSnrSeverity,
  evaluateHdMerSeverity,
  formatBerScientific,
  formatDabMhz,
  type BroadcastStandard,
} from '../../utils/fmDigitalBroadcast';
import { FmSignalSparkline, type TelemetryPoint } from './FmSignalSparkline';

interface FmHealthViewProps {
  standard: BroadcastStandard;
  status: FirmwareStatus | null;
  fm: PreviewFmState | null;
  isPreview: boolean;
  telemetryHistory: TelemetryPoint[];
}

function severityTextClass(sev: HealthSeverity): string {
  switch (sev) {
    case 'nominal':
      return 'text-[#6bff00]';
    case 'caution':
      return 'text-[#ff9a2e]';
    case 'critical':
      return 'text-[#ff3b3b]';
    default:
      return 'text-[#8fa6b8]';
  }
}

function severityBarClass(sev: HealthSeverity): string {
  switch (sev) {
    case 'nominal':
      return 'bg-[#6bff00]';
    case 'caution':
      return 'bg-[#ff9a2e]';
    case 'critical':
      return 'bg-[#ff3b3b]';
    default:
      return 'bg-[#2a3c4d]';
  }
}

function severityLabel(sev: HealthSeverity): string {
  switch (sev) {
    case 'nominal':
      return 'GOOD';
    case 'caution':
      return 'WATCH';
    case 'critical':
      return 'ALERT';
    default:
      return 'N/A';
  }
}

export const FmHealthView: React.FC<FmHealthViewProps> = ({
  standard,
  status,
  fm,
  isPreview,
  telemetryHistory,
}) => {
  const freqHz = status?.frequency_hz ?? 89_700_000;
  const running = Boolean(status?.receiving && status?.rtl_ready);
  const rtlReady = Boolean(status?.rtl_ready);
  const ps = status?.program_service?.trim() || (standard === 'dab' ? 'No DAB+ Service' : 'No RDS PS');
  const effectiveSps = status?.effective_sps ?? 0;
  const targetSps = fm?.target_sps ?? 960_000;

  const health = evaluateFmPipelineHealth({
    running,
    rtlReady,
    effectiveSps,
    targetSps,
    usbOverruns: fm ? fm.usb_overruns : null,
    consumerDrops: fm ? fm.consumer_drops : null,
    audioUnderruns: fm ? fm.audio_underruns : null,
    dspPercent: fm ? fm.dsp_percent : null,
    ringPressurePercent: fm ? fm.audio_ring_pressure_percent : null,
    clippingPercent: fm ? fm.clipping_percent : null,
  });

  const ringUnavailable = !fm || fm.audio_ring_pressure_percent < 0;
  const hd = fm?.hd_radio ?? null;
  const dab = fm?.dab ?? null;
  const activeDabEns = dab?.ensembles.find((e) => e.block === dab.active_block) ?? null;
  const dabCuUsed = activeDabEns
    ? activeDabEns.services.reduce((sum, s) => sum + s.cu_used, 0)
    : 0;

  return (
    <div className="space-y-4">
      {/* Top Diagnostic Triad — zero clipping, crisp hierarchy */}
      <div className="grid grid-cols-1 md:grid-cols-3 gap-4">
        <section className="orc-panel rounded-lg p-4 flex flex-col justify-between">
          <div className="flex items-center justify-between gap-2 text-xs">
            <span className="orc-display tracking-wider text-[#29c7ff]">
              {standard === 'dab' ? 'BAND III BLOCK' : 'FREQUENCY'}
            </span>
            <span className="orc-tabular text-[11px] text-[#7c96aa]">/api/status</span>
          </div>
          <div className="mt-2 flex items-baseline justify-between gap-2">
            <span className="text-2xl sm:text-3xl font-bold orc-tabular text-[#6bff00]">
              {standard === 'dab'
                ? `${dab?.active_block ?? '11D'} · ${formatDabMhz(freqHz)}`
                : formatFmMhz(freqHz)}{' '}
              <span className="text-base font-semibold">MHz</span>
            </span>
            <span className="text-xs orc-tabular text-[#8fa6b8]">
              {(status?.signal_dbfs ?? -90).toFixed(1)} dBFS
            </span>
          </div>
        </section>

        <section className="orc-panel rounded-lg p-4 flex flex-col justify-between">
          <div className="flex items-center justify-between gap-2 text-xs">
            <span className="orc-display tracking-wider text-[#29c7ff]">PIPELINE STATUS</span>
            <span className={`orc-tabular text-[11px] font-semibold ${severityTextClass(health.overall)}`}>
              {health.overallLabel}
            </span>
          </div>
          <div className="mt-2 flex items-baseline justify-between gap-2">
            <span
              className={`text-2xl sm:text-3xl font-bold orc-display ${
                running ? 'text-[#6bff00]' : 'text-[#ff9a2e]'
              }`}
            >
              {running ? 'RUNNING' : 'STOPPED'}
            </span>
            <span className="text-xs orc-tabular text-[#8fa6b8]">
              Mode {status?.mode || 'WBFM'}
            </span>
          </div>
        </section>

        <section className="orc-panel rounded-lg p-4 flex flex-col justify-between">
          <div className="flex items-center justify-between gap-2 text-xs">
            <span className="orc-display tracking-wider text-[#29c7ff]">
              {standard === 'dab' ? 'DAB+ SERVICE' : 'STATION LOCK'}
            </span>
            <span className="orc-tabular text-[11px] text-[#7c96aa]">
              {standard === 'dab'
                ? dab?.sync_locked
                  ? 'OFDM LOCK'
                  : 'SEARCHING'
                : `${status?.stereo ? 'STEREO' : 'MONO'} · ${status?.rds_locked ? 'RDS' : 'NO RDS'}`}
            </span>
          </div>
          <div className="mt-2 text-2xl sm:text-3xl font-bold orc-display text-white truncate">
            {ps}
          </div>
        </section>
      </div>

      {/* Standard-Specific Digital Broadcast RF Health Panel (HD Radio or DAB+) */}
      {(standard === 'hd' || (standard === 'fm' && isPreview && hd?.available)) && (
        <section className="orc-panel rounded-lg p-5 space-y-3">
          <div className="flex flex-wrap items-center justify-between gap-2 pb-2.5 border-b border-[#00bfff]/45">
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#ff9a2e]">
              NRSC-5 HD RADIO (FM IBOC) OFDM TELEMETRY
            </h2>
            <span className="text-[11px] orc-tabular text-[#7c96aa]">
              {isPreview ? 'Preview Sim · ≥744.2 kS/s IQ budget' : 'Not implemented in Tab5 firmware'}
            </span>
          </div>
          <div className="grid grid-cols-2 sm:grid-cols-3 xl:grid-cols-6 gap-3">
            {[
              {
                label: 'IBOC SYNC',
                val: !isPreview ? 'API Gap' : hd?.sync_state === 'locked' ? 'LOCKED' : 'NO HD',
                sev: (!isPreview
                  ? 'unavailable'
                  : hd?.sync_state === 'locked'
                    ? 'nominal'
                    : 'caution') as HealthSeverity,
              },
              {
                label: 'MER',
                val: isPreview && hd?.mer_db !== null && hd?.mer_db !== undefined ? `${hd.mer_db.toFixed(1)} dB` : '—',
                sev: isPreview ? evaluateHdMerSeverity(hd?.mer_db ?? null) : ('unavailable' as HealthSeverity),
              },
              {
                label: 'CD/No',
                val:
                  isPreview && hd?.cd_no_dbhz !== null && hd?.cd_no_dbhz !== undefined
                    ? `${hd.cd_no_dbhz.toFixed(1)} dB-Hz`
                    : '—',
                sev: (isPreview && hd?.cd_no_dbhz ? 'nominal' : 'unavailable') as HealthSeverity,
              },
              {
                label: 'PRE-FEC BER',
                val: isPreview ? formatBerScientific(hd?.ber ?? null) : '—',
                sev: (isPreview && hd?.ber !== null && hd?.ber !== undefined
                  ? hd.ber < 1e-3
                    ? 'nominal'
                    : 'caution'
                  : 'unavailable') as HealthSeverity,
              },
              {
                label: 'SERVICE MODE',
                val: isPreview && hd?.available ? hd.service_mode : '—',
                sev: (isPreview && hd?.available ? 'nominal' : 'unavailable') as HealthSeverity,
              },
              {
                label: 'AUDIO BLEND',
                val: !isPreview
                  ? 'Analog'
                  : hd?.blended_digital
                    ? `HD${hd.active_subchannel} Digital`
                    : 'Analog FM',
                sev: (isPreview && hd?.blended_digital ? 'nominal' : 'caution') as HealthSeverity,
              },
            ].map((item) => (
              <div
                key={item.label}
                className="rounded bg-black border border-[#00bfff]/45 p-3 flex flex-col justify-between"
              >
                <span className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                  {item.label}
                </span>
                <span className={`mt-1.5 text-base font-bold orc-tabular ${severityTextClass(item.sev)}`}>
                  {item.val}
                </span>
              </div>
            ))}
          </div>
        </section>
      )}

      {standard === 'dab' && (
        <section className="orc-panel rounded-lg p-5 space-y-3">
          <div className="flex flex-wrap items-center justify-between gap-2 pb-2.5 border-b border-[#00bfff]/45">
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
              DAB / DAB+ (ETSI EN 300 401) OFDM &amp; FIC HEALTH
            </h2>
            <span className="text-[11px] orc-tabular text-[#7c96aa]">
              {isPreview ? 'Preview Sim · 2048 kS/s Band III IQ' : 'Not implemented in Tab5 firmware'}
            </span>
          </div>
          <div className="grid grid-cols-2 sm:grid-cols-3 xl:grid-cols-6 gap-3">
            {[
              {
                label: 'OFDM SYNC',
                val: !isPreview ? 'API Gap' : dab?.sync_locked ? 'MODE I LOCK' : 'SEARCHING',
                sev: (!isPreview
                  ? 'unavailable'
                  : dab?.sync_locked
                    ? 'nominal'
                    : 'caution') as HealthSeverity,
              },
              {
                label: 'ENSEMBLE SNR',
                val: isPreview && activeDabEns ? `${activeDabEns.snr_db.toFixed(1)} dB` : '—',
                sev: isPreview
                  ? evaluateDabSnrSeverity(activeDabEns?.snr_db ?? null)
                  : ('unavailable' as HealthSeverity),
              },
              {
                label: 'FIC CRC PASS',
                val: isPreview && activeDabEns ? `${activeDabEns.fic_crc_pct.toFixed(1)}%` : '—',
                sev: (isPreview && activeDabEns
                  ? activeDabEns.fic_crc_pct >= 97
                    ? 'nominal'
                    : 'caution'
                  : 'unavailable') as HealthSeverity,
              },
              {
                label: 'FREQ OFFSET',
                val: isPreview && activeDabEns ? `${activeDabEns.freq_offset_hz >= 0 ? '+' : ''}${activeDabEns.freq_offset_hz} Hz` : '—',
                sev: (isPreview && activeDabEns ? 'nominal' : 'unavailable') as HealthSeverity,
              },
              {
                label: 'AAC FRAME ERR',
                val: isPreview && activeDabEns ? String(activeDabEns.aac_frame_errors) : '—',
                sev: (isPreview && activeDabEns
                  ? activeDabEns.aac_frame_errors === 0
                    ? 'nominal'
                    : 'caution'
                  : 'unavailable') as HealthSeverity,
              },
              {
                label: 'MULTIPLEX CU',
                val: isPreview && activeDabEns
                  ? `${dabCuUsed}/${DAB_MAX_CAPACITY_UNITS} (${dabCapacityUtilizationPct(dabCuUsed)}%)`
                  : '—',
                sev: (isPreview && activeDabEns ? 'nominal' : 'unavailable') as HealthSeverity,
              },
            ].map((item) => (
              <div
                key={item.label}
                className="rounded bg-black border border-[#00bfff]/45 p-3 flex flex-col justify-between"
              >
                <span className="text-[10px] orc-display tracking-wider text-[#7c96aa]">
                  {item.label}
                </span>
                <span className={`mt-1.5 text-base font-bold orc-tabular ${severityTextClass(item.sev)}`}>
                  {item.val}
                </span>
              </div>
            ))}
          </div>
        </section>
      )}

      {/* Primary Throughput & Load Gauges — zero overflow */}
      <div className="grid grid-cols-1 lg:grid-cols-12 gap-4">
        <section className="lg:col-span-6 orc-panel rounded-lg p-5 flex flex-col justify-between gap-3">
          <div className="flex items-center justify-between gap-2 text-xs">
            <span className="orc-display font-semibold tracking-wider text-[#29c7ff]">
              EFFECTIVE SAMPLE RATE
            </span>
            <span className={`orc-tabular font-semibold ${severityTextClass(health.sampleRateSeverity)}`}>
              {health.sampleRatePct !== null ? `${health.sampleRatePct.toFixed(1)}%` : 'N/A'} ·{' '}
              {severityLabel(health.sampleRateSeverity)}
            </span>
          </div>

          <div className="flex flex-wrap items-baseline gap-x-2 gap-y-1 orc-tabular">
            <span className="text-2xl sm:text-3xl font-bold text-[#6bff00]">
              {effectiveSps > 0 ? (effectiveSps / 1000).toFixed(1) : '—'}
            </span>
            <span className="text-sm text-[#7c96aa]">
              / {(targetSps / 1000).toFixed(1)} kS/s target
            </span>
          </div>

          <div className="space-y-1">
            <div className="h-2 w-full rounded bg-[#0c1a27] overflow-hidden">
              <div
                className={`h-full transition-[width] duration-200 ${severityBarClass(
                  health.sampleRateSeverity,
                )}`}
                style={{ width: `${health.sampleRatePct ?? 0}%` }}
              />
            </div>
            <div className="flex items-center justify-between text-[11px] orc-tabular text-[#7c96aa]">
              <span>Source: /api/status (effective_sps)</span>
              <span>Nominal ≥ 97%</span>
            </div>
          </div>
        </section>

        <section className="lg:col-span-3 orc-panel rounded-lg p-5 flex flex-col justify-between gap-3">
          <div className="flex items-center justify-between gap-2 text-xs">
            <span className="orc-display font-semibold tracking-wider text-[#29c7ff]">
              DSP MAX TIME
            </span>
            <span className={`orc-tabular font-semibold ${severityTextClass(health.dspSeverity)}`}>
              {severityLabel(health.dspSeverity)}
            </span>
          </div>
          <div className={`text-3xl font-bold orc-tabular ${severityTextClass(health.dspSeverity)}`}>
            {fm ? `${fm.dsp_percent}%` : 'N/A'}
          </div>
          <div className="space-y-1">
            <div className="h-2 w-full rounded bg-[#0c1a27] overflow-hidden">
              <div
                className={`h-full transition-[width] duration-200 ${severityBarClass(
                  health.dspSeverity,
                )}`}
                style={{ width: `${fm ? Math.min(100, fm.dsp_percent) : 0}%` }}
              />
            </div>
            <div className="text-[11px] orc-tabular text-[#7c96aa]">
              {fm ? 'Preview Sim · warn ≥ 70%' : 'Not in /api/status'}
            </div>
          </div>
        </section>

        <section className="lg:col-span-3 orc-panel rounded-lg p-5 flex flex-col justify-between gap-3">
          <div className="flex items-center justify-between gap-2 text-xs">
            <span className="orc-display font-semibold tracking-wider text-[#29c7ff]">
              AUDIO RING PRESSURE
            </span>
            <span className={`orc-tabular font-semibold ${severityTextClass(health.ringSeverity)}`}>
              {severityLabel(health.ringSeverity)}
            </span>
          </div>
          <div className={`text-3xl font-bold orc-tabular ${severityTextClass(health.ringSeverity)}`}>
            {ringUnavailable ? 'N/A' : `${fm.audio_ring_pressure_percent}%`}
          </div>
          <div className="space-y-1">
            <div className="h-2 w-full rounded bg-[#0c1a27] overflow-hidden">
              <div
                className={`h-full transition-[width] duration-200 ${severityBarClass(
                  health.ringSeverity,
                )}`}
                style={{
                  width: `${ringUnavailable ? 0 : Math.min(100, fm.audio_ring_pressure_percent)}%`,
                }}
              />
            </div>
            <div className="text-[11px] orc-tabular text-[#7c96aa]">
              {fm ? 'Preview Sim · buffer fill' : 'Not in /api/status'}
            </div>
          </div>
        </section>
      </div>

      {/* 6 Secondary Integrity & Hardware Status Cards */}
      <div className="grid grid-cols-2 sm:grid-cols-3 xl:grid-cols-6 gap-3">
        {[
          {
            title: 'USB OVERRUNS',
            value: fm ? String(fm.usb_overruns) : 'API Gap',
            sev: (fm ? (fm.usb_overruns === 0 ? 'nominal' : 'critical') : 'unavailable') as HealthSeverity,
            source: fm ? 'Preview Sim' : 'Not in /api/status',
          },
          {
            title: 'CONSUMER DROPS',
            value: fm ? String(fm.consumer_drops) : 'API Gap',
            sev: (fm ? (fm.consumer_drops === 0 ? 'nominal' : 'caution') : 'unavailable') as HealthSeverity,
            source: fm ? 'Preview Sim' : 'Not in /api/status',
          },
          {
            title: 'AUDIO UNDERRUNS',
            value: fm ? String(fm.audio_underruns) : 'API Gap',
            sev: (fm ? (fm.audio_underruns === 0 ? 'nominal' : 'caution') : 'unavailable') as HealthSeverity,
            source: fm ? 'Preview Sim' : 'Not in /api/status',
          },
          {
            title: 'IQ CLIPPING',
            value: fm ? `${fm.clipping_percent.toFixed(2)}%` : 'API Gap',
            sev: (fm
              ? fm.clipping_percent <= 0.1
                ? 'nominal'
                : fm.clipping_percent <= 0.5
                  ? 'caution'
                  : 'critical'
              : 'unavailable') as HealthSeverity,
            source: fm ? 'Preview Sim' : 'Not in /api/status',
          },
          {
            title: 'WI-FI STATE',
            value: status?.wifi_connected ? 'Connected' : 'Offline',
            sev: (status?.wifi_connected ? 'nominal' : 'caution') as HealthSeverity,
            source: status?.wifi_ip || '/api/status',
          },
          {
            title: 'DRIVER STATE',
            value: rtlReady ? 'Ready' : 'Waiting',
            sev: (rtlReady ? 'nominal' : 'critical') as HealthSeverity,
            source: status?.usb_connected ? 'USB Attached' : '/api/status',
          },
        ].map((card) => (
          <section key={card.title} className="orc-panel rounded-lg p-3.5 flex flex-col justify-between">
            <div className="orc-display text-[11px] tracking-wider text-[#29c7ff] truncate">
              {card.title}
            </div>
            <div className={`mt-2 text-xl font-bold orc-tabular ${severityTextClass(card.sev)}`}>
              {card.value}
            </div>
            <div className="mt-1 text-[10px] orc-tabular text-[#7c96aa] truncate">
              {card.source}
            </div>
          </section>
        ))}
      </div>

      {/* Live Rolling Browser Telemetry Trend */}
      <section className="orc-panel rounded-lg p-5">
        <FmSignalSparkline points={telemetryHistory} />
      </section>

      {/* Last Error Footer Bar */}
      <section className="orc-panel rounded-lg p-4 flex flex-wrap items-center justify-between gap-3">
        <div className="flex flex-wrap items-center gap-3 text-xs sm:text-sm min-w-0">
          <span className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff] shrink-0">
            LAST ERROR
          </span>
          <span className="orc-tabular text-[#d4e1ec] break-words">
            {fm?.last_error ||
              (!rtlReady
                ? 'RTL-SDR driver waiting for USB receiver'
                : isPreview
                  ? 'No driver error (simulated preview counters)'
                  : 'Detailed driver error string not yet exposed in /api/status')}
          </span>
        </div>
        <span className={`orc-display text-base font-bold shrink-0 ${severityTextClass(health.overall)}`}>
          {health.overallLabel}
        </span>
      </section>
    </div>
  );
};

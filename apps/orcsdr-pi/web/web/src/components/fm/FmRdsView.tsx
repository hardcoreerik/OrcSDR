import React from 'react';
import { Trash2 } from 'lucide-react';
import type { FirmwareStatus, PreviewFmState } from '../../types/orcsdr';
import {
  decodeRbdsCallsignFromPi,
  formatFmMhz,
  type RdsLogEntry,
} from '../../utils/fmBroadcast';
import {
  DAB_MAX_CAPACITY_UNITS,
  dabCapacityUtilizationPct,
  formatBerScientific,
  formatDabMhz,
  type BroadcastStandard,
} from '../../utils/fmDigitalBroadcast';

interface FmRdsViewProps {
  standard: BroadcastStandard;
  status: FirmwareStatus | null;
  fm: PreviewFmState | null;
  isPreview: boolean;
  isDisconnected: boolean;
  rdsHistory: RdsLogEntry[];
  onClearHistory: () => void;
  onTuneHz: (hz: number) => void;
  onOpenKeypad: () => void;
  onPreviewFmAction: (action: string, value?: number | string | boolean) => Promise<void>;
}

export const FmRdsView: React.FC<FmRdsViewProps> = ({
  standard,
  status,
  fm,
  isPreview,
  isDisconnected,
  rdsHistory,
  onClearHistory,
  onTuneHz,
  onOpenKeypad,
  onPreviewFmAction,
}) => {
  const freqHz = status?.frequency_hz ?? 89_700_000;
  const running = Boolean(status?.receiving && status?.rtl_ready);
  const stereo = Boolean(status?.stereo);
  const rdsCarrier = Boolean(status?.rds_carrier);
  const rdsLocked = Boolean(status?.rds_locked);
  const soundEnabled = status?.sound_enabled !== false;
  const leftDb = status?.left_dbfs ?? -90;
  const rightDb = status?.right_dbfs ?? -90;

  const levelL = Math.max(0, Math.min(1, (leftDb + 10) / 30));
  const levelR = Math.max(0, Math.min(1, (rightDb + 10) / 30));

  // ================= DAB / DAB+ ENSEMBLE & FIC/MCI INSPECTOR =================
  if (standard === 'dab') {
    const dab = fm?.dab ?? null;
    const activeEns = dab?.ensembles.find((e) => e.block === dab.active_block) ?? null;
    const activeSvc =
      activeEns?.services.find((s) => s.sid === dab?.active_sid) ?? activeEns?.services[0] ?? null;
    const totalCu = activeEns ? activeEns.services.reduce((sum, s) => sum + s.cu_used, 0) : 0;
    const utilPct = dabCapacityUtilizationPct(totalCu);

    const dabChain = [
      {
        label: 'Band III RF',
        detail: `${dab?.active_block ?? '—'} · ${formatDabMhz(dab?.active_frequency_hz ?? freqHz)} MHz`,
        active: running && isPreview,
      },
      {
        label: 'Null / PRS Sync',
        detail: dab?.sync_locked ? 'Mode I Locked' : 'Searching',
        active: Boolean(dab?.sync_locked),
      },
      {
        label: 'OFDM 1536',
        detail: activeEns ? `SNR ${activeEns.snr_db.toFixed(1)} dB` : 'No Carrier',
        active: Boolean(activeEns && dab?.sync_locked),
      },
      {
        label: 'FIC / MCI',
        detail: activeEns ? `${activeEns.fic_crc_pct.toFixed(1)}% CRC` : 'Idle',
        active: Boolean(activeEns && activeEns.fic_crc_pct >= 90),
      },
      {
        label: 'MSC Audio',
        detail: activeSvc ? `${activeSvc.codec} ${activeSvc.bitrate_kbps}k` : 'Idle',
        active: Boolean(activeSvc),
      },
    ];

    return (
      <div className="space-y-4">
        <section className="orc-panel rounded-lg p-5">
          <div className="flex flex-col md:flex-row md:items-center justify-between gap-4">
            <div>
              <div className="text-[11px] orc-display tracking-wider text-[#29c7ff]">
                DAB / DAB+ BAND III ENSEMBLE INSPECTOR
              </div>
              <div className="mt-1 flex items-baseline gap-3 flex-wrap">
                <span className="orc-pixel text-3xl sm:text-4xl font-bold orc-tabular text-white">
                  {dab?.active_block ?? '11D'}
                </span>
                <span className="orc-pixel text-lg font-bold orc-tabular text-[#6bff00]">
                  {formatDabMhz(dab?.active_frequency_hz ?? freqHz)} MHz
                </span>
              </div>
            </div>

            <div className="md:text-right min-w-0">
              <div className="orc-display text-2xl sm:text-3xl font-bold tracking-wider text-white truncate">
                {activeSvc ? activeSvc.label : activeEns ? activeEns.label : 'No DAB+ Ensemble'}
              </div>
              <p className="mt-1 text-xs sm:text-sm text-[#a6bccd] break-words">
                {activeSvc
                  ? activeSvc.dls
                  : isPreview
                    ? 'Select an active Band III block (10B, 11D, 12B) to inspect FIC/MCI services.'
                    : 'DAB/DAB+ OFDM decoding is not yet implemented in Tab5 firmware.'}
              </p>
              <div className="mt-1.5 flex flex-wrap md:justify-end items-center gap-x-2 text-[11px] orc-tabular text-[#7c96aa]">
                <span>EId {activeEns?.eid ?? '—'}</span>
                <span aria-hidden="true">·</span>
                <span>{activeEns?.transmission_mode ?? 'Mode I'}</span>
                <span aria-hidden="true">·</span>
                <span>
                  {totalCu}/{DAB_MAX_CAPACITY_UNITS} CU ({utilPct}%)
                </span>
              </div>
            </div>
          </div>

          <div className="mt-5 pt-4 border-t border-[#00bfff]/45">
            <div className="text-[11px] orc-display tracking-wider text-[#29c7ff] mb-2.5">
              ETSI EN 300 401 DAB+ DEMODULATION CHAIN
            </div>
            <div className="grid grid-cols-2 sm:grid-cols-5 gap-2">
              {dabChain.map((stage, idx) => (
                <div
                  key={stage.label}
                  className="rounded bg-black border border-[#00bfff]/45 px-3 py-2.5 flex flex-col justify-between"
                >
                  <div className="flex items-center justify-between gap-1 text-[11px] orc-tabular text-[#7c96aa]">
                    <span>0{idx + 1}</span>
                    <span className={stage.active ? 'text-[#6bff00]' : 'text-[#6d8699]'}>
                      {stage.active ? 'LOCK' : 'IDLE'}
                    </span>
                  </div>
                  <div className="mt-1 text-xs font-semibold text-[#e8eef4]">{stage.label}</div>
                  <div
                    className={`text-[11px] orc-tabular mt-0.5 ${
                      stage.active ? 'text-[#6bff00]' : 'text-[#7c96aa]'
                    }`}
                  >
                    {stage.detail}
                  </div>
                </div>
              ))}
            </div>
          </div>
        </section>

        {/* Active Service DLS / DL+ Metadata + Capacity Unit Table */}
        <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-stretch">
          <section className="lg:col-span-5 orc-panel rounded-lg p-5 space-y-3">
            <div className="flex items-center justify-between gap-2 pb-2.5 border-b border-[#00bfff]/45">
              <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
                ACTIVE DAB+ SERVICE METADATA
              </h2>
              <span className="text-[11px] orc-tabular text-[#7c96aa]">
                {isPreview ? 'Preview Sim' : 'Firmware API Gap'}
              </span>
            </div>
            <dl className="divide-y divide-[#00bfff]/30 text-xs orc-tabular">
              {[
                ['Service Label', activeSvc?.label ?? '—'],
                ['Ensemble', activeEns ? `${activeEns.label} (${activeEns.eid})` : '—'],
                ['Service ID (SId)', activeSvc?.sid ?? '—'],
                ['Subchannel ID', activeSvc ? `SubCh ${activeSvc.subchannel_id}` : '—'],
                ['Audio Codec', activeSvc ? `${activeSvc.codec} · ${activeSvc.sample_rate_khz} kHz` : '—'],
                ['Bitrate & Mode', activeSvc ? `${activeSvc.bitrate_kbps} kbps · ${activeSvc.channels}` : '—'],
                ['Error Protection', activeSvc ? `${activeSvc.protection} (${activeSvc.cu_used} CU)` : '—'],
                ['DL+ Now Playing', activeSvc ? `${activeSvc.dl_plus_artist} — ${activeSvc.dl_plus_title}` : '—'],
              ].map(([k, v]) => (
                <div key={k} className="py-2 flex items-center justify-between gap-3">
                  <dt className="text-[#7c96aa] shrink-0">{k}</dt>
                  <dd className="text-white text-right truncate">{v}</dd>
                </div>
              ))}
            </dl>
          </section>

          <section className="lg:col-span-7 orc-panel rounded-lg p-5 space-y-3">
            <div className="flex flex-wrap items-center justify-between gap-2 pb-2.5 border-b border-[#00bfff]/45">
              <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
                MULTIPLEX CAPACITY TABLE (864 CU FRAME)
              </h2>
              <span className="text-[11px] orc-tabular text-[#6bff00]">
                {totalCu} / {DAB_MAX_CAPACITY_UNITS} CU used ({utilPct}%)
              </span>
            </div>

            {/* 864 CU Utilization Bar */}
            <div className="h-2 w-full rounded bg-[#0c1a27] overflow-hidden">
              <div
                className="h-full bg-[#29c7ff] transition-[width] duration-200"
                style={{ width: `${utilPct}%` }}
              />
            </div>

            {activeEns ? (
              <div className="overflow-x-auto">
                <table className="w-full text-left text-xs orc-tabular border-collapse">
                  <thead>
                    <tr className="text-[11px] text-[#7c96aa] border-b border-[#00bfff]/45">
                      <th className="py-2 pr-3 font-medium">SubCh</th>
                      <th className="py-2 pr-3 font-medium">Service</th>
                      <th className="py-2 pr-3 font-medium">PTY</th>
                      <th className="py-2 pr-3 font-medium">Codec</th>
                      <th className="py-2 pr-3 font-medium">Bitrate</th>
                      <th className="py-2 pr-3 font-medium">EEP</th>
                      <th className="py-2 font-medium text-right">CU</th>
                    </tr>
                  </thead>
                  <tbody className="divide-y divide-[#00bfff]/30">
                    {activeEns.services.map((svc) => {
                      const active = svc.sid === dab?.active_sid;
                      return (
                        <tr
                          key={svc.sid}
                          className={active ? 'bg-[#0b4416]' : 'hover:bg-black/90'}
                        >
                          <td className="py-2 pr-3 text-[#7c96aa]">{svc.subchannel_id}</td>
                          <td className="py-2 pr-3">
                            <button
                              type="button"
                              onClick={() => void onPreviewFmAction('dab_select_service', svc.sid)}
                              className={`font-semibold hover:underline ${
                                active ? 'text-[#6bff00]' : 'text-white'
                              }`}
                            >
                              {svc.label}
                            </button>
                          </td>
                          <td className="py-2 pr-3 text-[#a6bccd]">{svc.pty}</td>
                          <td className="py-2 pr-3 text-[#29c7ff]">{svc.codec}</td>
                          <td className="py-2 pr-3 text-white">{svc.bitrate_kbps}k</td>
                          <td className="py-2 pr-3 text-[#8fa6b8]">{svc.protection}</td>
                          <td className="py-2 text-right text-[#6bff00]">{svc.cu_used}</td>
                        </tr>
                      );
                    })}
                  </tbody>
                </table>
              </div>
            ) : (
              <p className="text-xs text-[#7c96aa] py-3">
                No ensemble decoded on this Band III channel.
              </p>
            )}
          </section>
        </div>
      </div>
    );
  }

  // ================= FM ANALOG & HD RADIO (NRSC-5) INSPECTOR =================
  const ps = status?.program_service?.trim() || '';
  const rt = status?.radio_text?.trim() || '';
  const pi = status?.pi_code?.trim() || '';
  const pty = fm?.program_type?.trim() || '';
  const derivedCallsign = decodeRbdsCallsignFromPi(pi);
  const hd = fm?.hd_radio ?? null;

  const chainStages = [
    {
      label: 'RF Carrier',
      detail: running ? `${(status?.signal_dbfs ?? -90).toFixed(1)} dBFS` : 'Stopped',
      active: running,
    },
    {
      label: '19 kHz Pilot',
      detail: stereo ? 'Locked' : running ? 'Mono / Absent' : 'Idle',
      active: running && stereo,
    },
    {
      label: '38 kHz L−R',
      detail: stereo ? 'Stereo Matrix' : 'Bypassed',
      active: running && stereo,
    },
    {
      label: '57 kHz RDS',
      detail: rdsCarrier ? 'Subcarrier Present' : 'Searching',
      active: running && rdsCarrier,
    },
    {
      label: 'NRSC-5 IBOC',
      detail: hd?.sync_state === 'locked' ? `HD${hd.active_subchannel} Locked` : 'Analog Only',
      active: Boolean(running && hd?.sync_state === 'locked'),
    },
  ];

  return (
    <div className="space-y-4">
      {/* Hero Broadcast Identity Header */}
      <section className="orc-panel rounded-lg p-5">
        <div className="flex flex-col md:flex-row md:items-center justify-between gap-4">
          <div className="flex items-baseline gap-3">
            <button
              type="button"
              disabled={isDisconnected}
              onClick={onOpenKeypad}
              className="text-left group focus-visible:outline-2 rounded-[6px] px-1 -mx-1 hover:bg-[#07240d] transition-colors disabled:opacity-50"
              title="Enter FM frequency directly"
            >
              <span className="orc-pixel text-3xl sm:text-4xl font-bold orc-tabular text-white group-hover:text-[#6bff00] transition-colors">
                {formatFmMhz(freqHz)}
              </span>
              <span className="ml-2 orc-pixel text-base sm:text-lg font-bold orc-tabular text-[#6bff00]">
                MHz
              </span>
            </button>
          </div>

          <div className="md:text-right min-w-0">
            <div className="orc-display text-2xl sm:text-3xl font-bold tracking-wider text-white truncate">
              {ps || 'NO PROGRAM SERVICE'}
            </div>
            <p className="mt-1 text-xs sm:text-sm text-[#a6bccd] break-words">
              {rt || 'RDS station data unavailable — waiting for 57 kHz RadioText blocks'}
            </p>
            <div className="mt-1.5 flex flex-wrap md:justify-end items-center gap-x-2 gap-y-0.5 text-[11px] orc-tabular text-[#7c96aa]">
              <span>PI {pi || '—'}</span>
              {derivedCallsign && (
                <>
                  <span aria-hidden="true">·</span>
                  <span className="text-[#29c7ff]">
                    NRSC-4-B Callsign {derivedCallsign} (derived)
                  </span>
                </>
              )}
              <span aria-hidden="true">·</span>
              <span>PTY {pty || (isPreview ? '—' : 'Not in /api/status')}</span>
            </div>
          </div>
        </div>

        {/* 5-Stage Stereo / RDS / NRSC-5 Multiplex Signal Chain */}
        <div className="mt-5 pt-4 border-t border-[#00bfff]/45">
          <div className="text-[11px] orc-display tracking-wider text-[#29c7ff] mb-2.5">
            FM MULTIPLEX, RDS &amp; NRSC-5 IBOC SIGNAL CHAIN
          </div>
          <div className="grid grid-cols-2 sm:grid-cols-5 gap-2">
            {chainStages.map((stage, idx) => (
              <div
                key={stage.label}
                className="rounded bg-black border border-[#00bfff]/45 px-3 py-2.5 flex flex-col justify-between"
              >
                <div className="flex items-center justify-between gap-1 text-[11px] orc-tabular text-[#7c96aa]">
                  <span>0{idx + 1}</span>
                  <span className={stage.active ? 'text-[#6bff00]' : 'text-[#6d8699]'}>
                    {stage.active ? 'ACTIVE' : 'IDLE'}
                  </span>
                </div>
                <div className="mt-1 text-xs font-semibold text-[#e8eef4]">{stage.label}</div>
                <div
                  className={`text-[11px] orc-tabular mt-0.5 ${
                    stage.active ? 'text-[#6bff00]' : 'text-[#7c96aa]'
                  }`}
                >
                  {stage.detail}
                </div>
              </div>
            ))}
          </div>
        </div>
      </section>

      {/* Middle 12-Col Instrument Row: Audio Dynamics + RDS Ledger + Lock Status Triad */}
      <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-stretch">
        <section className="lg:col-span-3 orc-panel rounded-lg p-4 flex flex-col justify-between gap-4">
          <div className="flex items-center justify-between text-xs">
            <h2 className="orc-display font-semibold tracking-wider text-[#29c7ff]">
              NOW PLAYING
            </h2>
            <span className="orc-tabular text-[11px] text-[#7c96aa]">
              {soundEnabled ? 'LIVE AUDIO' : 'MUTED'}
            </span>
          </div>

          <div
            className="h-40 flex items-end justify-between gap-1 px-2.5 py-3 bg-black border border-[#00bfff]/45 rounded"
            aria-label="Live FM audio programme dynamics bars"
          >
            {Array.from({ length: 16 }).map((_, i) => {
              const chLevel = i < 8 ? levelL : levelR;
              const shape =
                0.42 + 0.58 * Math.abs(Math.sin(i * 0.95 + (freqHz % 1_000_000) * 1e-5));
              const pct = !soundEnabled || !running ? 6 : Math.max(8, Math.round(shape * chLevel * 94));
              return (
                <div
                  key={i}
                  className={`flex-1 rounded-t-[2px] transition-[height] duration-150 ${
                    !soundEnabled || !running
                      ? 'bg-[#172636]'
                      : pct > 78
                        ? 'bg-[#ffd824]'
                        : i < 8
                          ? 'bg-[#6bff00]'
                          : 'bg-[#29c7ff]'
                  }`}
                  style={{ height: `${pct}%` }}
                />
              );
            })}
          </div>

          <div className="space-y-1">
            <div className="flex items-center justify-between text-[11px] orc-tabular text-[#7c96aa]">
              <span>L {soundEnabled && leftDb > -80 ? `${leftDb.toFixed(0)} dB` : '—'}</span>
              <span>R {soundEnabled && rightDb > -80 ? `${rightDb.toFixed(0)} dB` : '—'}</span>
            </div>
            <p className="text-xs text-[#a6bccd] truncate">{rt || 'Waiting for RadioText'}</p>
          </div>
        </section>

        <section className="lg:col-span-6 orc-panel rounded-lg p-5">
          <div className="flex flex-wrap items-center justify-between gap-2 pb-3 border-b border-[#00bfff]/45">
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
              RDS INFORMATION LEDGER
            </h2>
            <span className="text-[11px] orc-tabular text-[#7c96aa]">
              PS / RT / PI: /api/status · PTY: {isPreview ? 'Preview Sim' : 'Firmware API gap'}
            </span>
          </div>

          <dl className="divide-y divide-[#00bfff]/30">
            {[
              {
                code: 'PS',
                name: 'Program Service (8-char)',
                value: ps || 'Unavailable',
                muted: !ps,
                meta: rdsLocked ? 'Decoded' : 'Waiting',
              },
              {
                code: 'RT',
                name: 'RadioText (64-char)',
                value: rt || 'Waiting for Group 2A/2B blocks',
                muted: !rt,
                meta: rt ? `${rt.length} chars` : 'Empty',
              },
              {
                code: 'PI',
                name: 'Program Identification',
                value: pi
                  ? derivedCallsign
                    ? `0x${pi} · Derived NA Callsign: ${derivedCallsign}`
                    : `0x${pi}`
                  : 'Unavailable',
                muted: !pi,
                meta: derivedCallsign ? 'NRSC-4-B' : 'Hex ID',
              },
              {
                code: 'PTY',
                name: 'Program Type',
                value: pty || (isPreview ? 'Unavailable' : 'Not exposed in /api/status'),
                muted: !pty,
                meta: isPreview ? 'Preview Sim' : 'LAN Gap',
              },
            ].map((row) => (
              <div key={row.code} className="py-3.5 flex items-start gap-4">
                <dt className="w-12 h-11 shrink-0 rounded-[8px] bg-black border border-[#00bfff]/75 flex items-center justify-center orc-display text-sm font-bold text-[#00d4ff]">
                  {row.code}
                </dt>
                <dd className="min-w-0 flex-1">
                  <div className="flex items-center justify-between gap-2 text-[11px]">
                    <span className="text-[#7c96aa]">{row.name}</span>
                    <span className="orc-tabular text-[#6d8699] shrink-0">{row.meta}</span>
                  </div>
                  <div
                    className={`mt-0.5 text-sm sm:text-base font-medium orc-tabular break-words ${
                      row.muted ? 'text-[#7c96aa]' : 'text-white'
                    }`}
                  >
                    {row.value}
                  </div>
                </dd>
              </div>
            ))}
          </dl>
        </section>

        <div className="lg:col-span-3 flex flex-col gap-3">
          {[
            {
              title: 'STEREO MULTIPLEX',
              value: stereo ? 'Stereo' : 'Mono',
              sub: stereo ? 'L+R / L−R decoded' : 'Single channel audio',
              ok: stereo,
            },
            {
              title: '57 kHz SUBCARRIER',
              value: rdsCarrier ? 'Present' : 'Searching',
              sub: rdsCarrier ? 'RDS carrier detected' : 'No 57 kHz carrier lock',
              ok: rdsCarrier,
            },
            {
              title: 'RDS DECODER',
              value: rdsLocked ? 'Locked' : 'Searching',
              sub: rdsLocked ? 'Valid CRC blocks syncing' : 'Awaiting block sync',
              ok: rdsLocked,
            },
          ].map((item) => (
            <section
              key={item.title}
              className="orc-panel rounded-lg p-4 flex-1 flex flex-col justify-between"
            >
              <div className="orc-display text-xs tracking-wider text-[#29c7ff]">
                {item.title}
              </div>
              <div className="mt-2">
                <div
                  className={`orc-display text-2xl font-bold ${
                    item.ok ? 'text-[#6bff00]' : 'text-[#8fa6b8]'
                  }`}
                >
                  {item.value}
                </div>
                <div className="text-[11px] text-[#7c96aa] mt-0.5">{item.sub}</div>
              </div>
            </section>
          ))}
        </div>
      </div>

      {/* HD Radio (NRSC-5) Multicast & SIS/PSD Inspector */}
      <section className="orc-panel rounded-lg p-5 space-y-3">
        <div className="flex flex-wrap items-center justify-between gap-2 pb-3 border-b border-[#00bfff]/45">
          <div>
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#ff9a2e]">
              HD RADIO (NRSC-5 FM IBOC) SIS / PSD &amp; MULTICAST TABLE
            </h2>
            <p className="text-[11px] orc-tabular text-[#7c96aa]">
              {isPreview && hd?.available
                ? `SIS ${hd.station_short_name} · ${hd.station_slogan} · Facility ${hd.facility_id} · Mode ${hd.service_mode}`
                : isPreview
                  ? 'No IBOC primary sidebands on this carrier — tune to 89.7, 96.1, 97.9, or 104.7 MHz'
                  : 'NRSC-5 IBOC decoding not yet implemented in connected Tab5 firmware'}
            </p>
          </div>
          {isPreview && hd?.available && (
            <div className="flex items-center gap-3 text-xs orc-tabular">
              <span className="text-[#6bff00]">
                MER {hd.mer_db !== null ? `${hd.mer_db.toFixed(1)} dB` : '—'}
              </span>
              <span className="text-[#29c7ff]">
                CD/No {hd.cd_no_dbhz !== null ? `${hd.cd_no_dbhz.toFixed(1)} dB-Hz` : '—'}
              </span>
              <span className="text-[#a6bccd]">BER {formatBerScientific(hd.ber)}</span>
            </div>
          )}
        </div>

        {isPreview && hd?.available && hd.subchannels.length > 0 ? (
          <div className="overflow-x-auto">
            <table className="w-full text-left text-xs orc-tabular border-collapse">
              <thead>
                <tr className="text-[11px] text-[#7c96aa] border-b border-[#00bfff]/45">
                  <th className="py-2 pr-3 font-medium">Program</th>
                  <th className="py-2 pr-3 font-medium">Name</th>
                  <th className="py-2 pr-3 font-medium">Genre</th>
                  <th className="py-2 pr-3 font-medium">PSD Now Playing</th>
                  <th className="py-2 font-medium text-right">Codec</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-[#00bfff]/30">
                {hd.subchannels.map((sub) => {
                  const active = sub.index === hd.active_subchannel;
                  return (
                    <tr
                      key={sub.index}
                      className={active ? 'bg-[#1b1207]/80' : 'hover:bg-black/90'}
                    >
                      <td className="py-2 pr-3">
                        <button
                          type="button"
                          onClick={() => void onPreviewFmAction('hd_subchannel', sub.index)}
                          className={`font-bold hover:underline ${
                            active ? 'text-[#ffbe6b]' : 'text-white'
                          }`}
                        >
                          {sub.label}
                        </button>
                      </td>
                      <td className="py-2 pr-3 text-white font-medium">{sub.name}</td>
                      <td className="py-2 pr-3 text-[#8fa6b8]">{sub.genre}</td>
                      <td className="py-2 pr-3 text-[#d4e1ec]">
                        {sub.artist} — {sub.title}
                      </td>
                      <td className="py-2 text-right text-[#29c7ff]">
                        {sub.codec} · {sub.bitrate_kbps}k
                      </td>
                    </tr>
                  );
                })}
              </tbody>
            </table>
          </div>
        ) : (
          <p className="text-xs text-[#7c96aa]">
            {isPreview
              ? 'Primary digital OFDM sidebands (±129.4–198.4 kHz) are absent on this analog-only FM carrier.'
              : 'Hardware firmware currently exposes analog WBFM/Stereo/RDS only via /api/status.'}
          </p>
        )}
      </section>

      {/* Browser-Session RDS Station History Log */}
      <section className="orc-panel rounded-lg p-5">
        <div className="flex flex-wrap items-center justify-between gap-2 pb-3 border-b border-[#00bfff]/45">
          <div>
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
              SESSION RDS LOG
            </h2>
            <p className="text-[11px] text-[#7c96aa]">
              Browser-local history of decoded stations observed this session (max 24 · click frequency to retune)
            </p>
          </div>
          {rdsHistory.length > 0 && (
            <button
              type="button"
              onClick={onClearHistory}
              className="min-h-[36px] px-3 inline-flex items-center gap-1.5 rounded border border-[#00bfff]/45 bg-black text-xs text-[#8fa6b8] hover:text-white hover:border-[#00bcff]"
            >
              <Trash2 className="w-3.5 h-3.5" />
              <span>Clear Log</span>
            </button>
          )}
        </div>

        {rdsHistory.length > 0 ? (
          <div className="mt-3 overflow-x-auto">
            <table className="w-full text-left text-xs orc-tabular border-collapse">
              <thead>
                <tr className="text-[11px] text-[#7c96aa] border-b border-[#00bfff]/45">
                  <th className="py-2 pr-3 font-medium">Time</th>
                  <th className="py-2 pr-3 font-medium">Freq</th>
                  <th className="py-2 pr-3 font-medium">PS</th>
                  <th className="py-2 pr-3 font-medium">PI</th>
                  <th className="py-2 pr-3 font-medium">PTY</th>
                  <th className="py-2 font-medium">RadioText</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-[#00bfff]/30">
                {rdsHistory.map((row) => (
                  <tr key={row.id} className="hover:bg-black/90">
                    <td className="py-2 pr-3 text-[#7c96aa] whitespace-nowrap">{row.timestamp}</td>
                    <td className="py-2 pr-3 whitespace-nowrap">
                      <button
                        type="button"
                        disabled={isDisconnected}
                        onClick={() => onTuneHz(row.frequencyHz)}
                        className="text-[#6bff00] hover:underline font-semibold disabled:opacity-50"
                      >
                        {formatFmMhz(row.frequencyHz)} MHz
                      </button>
                    </td>
                    <td className="py-2 pr-3 text-white font-semibold whitespace-nowrap">
                      {row.ps || '—'}
                    </td>
                    <td className="py-2 pr-3 text-[#29c7ff] whitespace-nowrap">{row.pi || '—'}</td>
                    <td className="py-2 pr-3 text-[#a6bccd] whitespace-nowrap">{row.pty || '—'}</td>
                    <td className="py-2 text-[#a6bccd] max-w-md truncate">{row.rt || '—'}</td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
        ) : (
          <p className="mt-3 text-xs text-[#7c96aa]">
            No decoded RDS entries logged yet. Tune across FM stations with RDS carriers to record them here.
          </p>
        )}
      </section>
    </div>
  );
};

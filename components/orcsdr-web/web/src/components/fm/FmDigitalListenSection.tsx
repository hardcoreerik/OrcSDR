import React from 'react';
import { RefreshCw, Radio } from 'lucide-react';
import type { FirmwareStatus, PreviewFmState } from '../../types/orcsdr';
import {
  DAB_BAND_III_CHANNELS,
  DAB_MAX_CAPACITY_UNITS,
  dabCapacityUtilizationPct,
  formatDabMhz,
  type BroadcastStandard,
} from '../../utils/fmDigitalBroadcast';

interface FmDigitalListenSectionProps {
  standard: BroadcastStandard;
  status: FirmwareStatus | null;
  fm: PreviewFmState | null;
  isPreview: boolean;
  isDisconnected: boolean;
  onPreviewFmAction: (action: string, value?: number | string | boolean) => Promise<void>;
  onSwitchStandard: (std: BroadcastStandard) => void;
}

/**
 * Renders:
 *  - Compact HD Radio quick-switch strip in FM Analog mode when an HD IBOC carrier is detected
 *  - Expanded HD Radio Multicast & PSD/SIS deck in HD Radio mode
 *  - Full Band III DAB / DAB+ Ensemble Tuner & Service List when in DAB+ mode
 * Explicitly discloses firmware API status when connected to real Tab5 hardware.
 */
export const FmDigitalListenSection: React.FC<FmDigitalListenSectionProps> = ({
  standard,
  status,
  fm,
  isPreview,
  isDisconnected,
  onPreviewFmAction,
  onSwitchStandard,
}) => {
  const hd = fm?.hd_radio ?? null;
  const dab = fm?.dab ?? null;

  // 1. In FM Analog mode: only show a sleek inline HD Radio discovery strip when current carrier has HD sidebands
  if (standard === 'fm') {
    if (!isPreview || !hd?.available) return null;
    const activeSub =
      hd.subchannels.find((s) => s.index === hd.active_subchannel) ?? hd.subchannels[0];

    return (
      <section className="orc-panel rounded-lg px-4 py-3 flex flex-wrap items-center justify-between gap-3">
        <div className="flex flex-wrap items-center gap-x-3 gap-y-1 min-w-0">
          <span className="orc-display text-xs font-semibold tracking-wider text-[#ff9a2e] whitespace-nowrap">
            HD RADIO SIDEBANDS DETECTED
          </span>
          <span className="text-xs orc-tabular text-[#d4e1ec] truncate">
            {hd.station_short_name} · {hd.subchannels.length} multicast programs (
            {hd.subchannels.map((s) => s.label).join(' / ')})
          </span>
          {activeSub && (
            <span className="text-xs text-[#8fa6b8] truncate">
              {activeSub.label}: {activeSub.artist} — {activeSub.title}
            </span>
          )}
        </div>
        <button
          type="button"
          onClick={() => onSwitchStandard('hd')}
          className="min-h-[34px] px-3 rounded-[6px] border border-[#ff9a2e] bg-[#2a1704] text-xs orc-display font-semibold text-[#ffbe6b] hover:bg-[#3a2007] whitespace-nowrap shrink-0"
        >
          Open HD Multicast Deck
        </button>
      </section>
    );
  }

  // 2. HD Radio (NRSC-5 FM IBOC) Full Digital Multicast Deck
  if (standard === 'hd') {
    if (!isPreview) {
      return (
        <section className="orc-panel rounded-lg p-5 space-y-2">
          <div className="flex items-center justify-between gap-2">
            <h2 className="orc-display text-xs font-semibold tracking-wider text-[#ff9a2e]">
              HD RADIO (NRSC-5 FM IBOC) — FIRMWARE NOT YET IMPLEMENTED
            </h2>
            <span className="text-[11px] orc-tabular text-[#7c96aa]">Tab5 LAN Hardware</span>
          </div>
          <p className="text-xs text-[#a6bccd] leading-relaxed">
            Connected Tab5 firmware currently demodulates analog WBFM, Stereo, and 57 kHz RDS only.
            NRSC-5 IBOC primary OFDM sidebands (±129.4–198.4 kHz, ≥744.2 kS/s) require a native or
            host-offloaded NRSC-5 decoder backend. Switch to Preview Sim to test the full HD1–HD4
            multicast workflow.
          </p>
        </section>
      );
    }

    const activeSub =
      hd?.subchannels.find((s) => s.index === hd.active_subchannel) ?? hd?.subchannels[0] ?? null;

    return (
      <section className="orc-panel rounded-lg p-5 space-y-4">
        <div className="flex flex-wrap items-center justify-between gap-3 pb-3 border-b border-[#00bfff]/45">
          <div className="min-w-0">
            <div className="flex flex-wrap items-center gap-x-2.5 gap-y-0.5">
              <h2 className="orc-display text-xs font-semibold tracking-wider text-[#ff9a2e]">
                HD RADIO (NRSC-5 FM IBOC) MULTICAST
              </h2>
              <span
                className={`text-xs orc-tabular font-semibold ${
                  hd?.sync_state === 'locked'
                    ? 'text-[#6bff00]'
                    : hd?.sync_state === 'acquiring'
                      ? 'text-[#ffd824]'
                      : 'text-[#8fa6b8]'
                }`}
              >
                {hd?.sync_state === 'locked'
                  ? 'OFDM LOCKED'
                  : hd?.sync_state === 'acquiring'
                    ? 'ACQUIRING SIDEBANDS'
                    : 'ANALOG ONLY (NO IBOC)'}
              </span>
            </div>
            <p className="text-[11px] orc-tabular text-[#7c96aa] mt-0.5">
              {hd?.available
                ? `${hd.station_short_name} · ${hd.station_slogan} · Mode ${hd.service_mode} · Facility ${hd.facility_id}`
                : 'Tune to an HD-enabled carrier (89.7 KLCC, 96.1 KEQB, 97.9 KNRQ, or 104.7 KDUK) to decode HD1–HD3'}
            </p>
          </div>

          <div className="flex items-center gap-2 shrink-0">
            <button
              type="button"
              disabled={!hd?.available}
              onClick={() => void onPreviewFmAction('hd_blend_toggle')}
              className={`min-h-[36px] px-3 rounded-[6px] border text-xs orc-display font-semibold whitespace-nowrap transition-colors disabled:opacity-40 ${
                hd?.blend_mode === 'force_analog'
                  ? 'border-[#00bfff] bg-[#062738] text-[#00d4ff]'
                  : 'border-[#5eff1a] bg-[#0b4416] text-[#6bff00]'
              }`}
            >
              {hd?.blend_mode === 'force_analog' ? 'FORCE ANALOG' : 'AUTO DIGITAL BLEND'}
            </button>
          </div>
        </div>

        {hd?.available && hd.subchannels.length > 0 ? (
          <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-stretch">
            {/* Multicast Subchannel Buttons (HD1..HD4) */}
            <div className="lg:col-span-7 grid grid-cols-1 sm:grid-cols-3 gap-2">
              {hd.subchannels.map((sub) => {
                const selected = sub.index === hd.active_subchannel;
                return (
                  <button
                    key={sub.index}
                    type="button"
                    onClick={() => void onPreviewFmAction('hd_subchannel', sub.index)}
                    className={`min-h-[76px] p-3 rounded-[8px] border text-left flex flex-col justify-between transition-colors ${
                      selected
                        ? 'border-[#ff9a2e] bg-[#2a1704]'
                        : 'border-[#00bfff]/50 bg-black hover:border-[#ff9a2e]'
                    }`}
                  >
                    <div className="flex items-center justify-between gap-2">
                      <span
                        className={`orc-pixel text-sm font-bold ${
                          selected ? 'text-[#ffbe6b]' : 'text-white'
                        }`}
                      >
                        {sub.label}
                      </span>
                      <span className="text-[11px] orc-tabular text-[#8fa6b8]">
                        {sub.codec} · {sub.bitrate_kbps}k
                      </span>
                    </div>
                    <div className="mt-1">
                      <div className="text-xs font-semibold text-[#e8eef4] truncate">{sub.name}</div>
                      <div className="text-[11px] text-[#8fa6b8] truncate">{sub.genre}</div>
                    </div>
                  </button>
                );
              })}
            </div>

            {/* Active Program Service Data (PSD) + RF Signal Quality */}
            <div className="lg:col-span-5 rounded-[8px] border border-[#00bfff]/50 bg-black p-3.5 flex flex-col justify-between gap-2.5">
              <div className="flex items-center justify-between gap-2 text-[11px] orc-tabular">
                <span className="text-[#ff9a2e] font-semibold">
                  PSD · {activeSub?.label ?? 'HD1'} ({hd.blended_digital ? 'DIGITAL AUDIO' : 'ANALOG FALLBACK'})
                </span>
                <span className="text-[#6bff00]">
                  MER {hd.mer_db !== null ? `${hd.mer_db.toFixed(1)} dB` : '—'}
                </span>
              </div>
              <div className="space-y-0.5">
                <div className="text-sm font-semibold text-white truncate">
                  {activeSub?.title || '—'}
                </div>
                <div className="text-xs text-[#a6bccd] truncate">
                  {activeSub ? `${activeSub.artist} · ${activeSub.album}` : '—'}
                </div>
              </div>
              <div className="flex flex-wrap items-center justify-between gap-2 pt-2 border-t border-[#00bfff]/30 text-[11px] orc-tabular text-[#8fa6b8]">
                <span>CD/No {hd.cd_no_dbhz !== null ? `${hd.cd_no_dbhz.toFixed(1)} dB-Hz` : '—'}</span>
                <span>Sidebands ±129.4–198.4 kHz</span>
              </div>
            </div>
          </div>
        ) : (
          <div className="flex flex-wrap items-center justify-between gap-2 text-xs text-[#8fa6b8]">
            <span>Current FM frequency has no simulated NRSC-5 IBOC primary sidebands.</span>
            <span className="orc-tabular text-[#ffbe6b]">
              Try 89.7, 96.1, 97.9, or 104.7 MHz
            </span>
          </div>
        )}
      </section>
    );
  }

  // 3. DAB / DAB+ (ETSI EN 300 401 VHF Band III 174–240 MHz) Ensemble & Service Deck
  if (!isPreview || !dab) {
    return (
      <section className="orc-panel rounded-lg p-5 space-y-2">
        <div className="flex items-center justify-between gap-2">
          <h2 className="orc-display text-xs font-semibold tracking-wider text-[#29c7ff]">
            DAB / DAB+ (BAND III) — FIRMWARE NOT YET IMPLEMENTED
          </h2>
          <span className="text-[11px] orc-tabular text-[#7c96aa]">Tab5 LAN Hardware</span>
        </div>
        <p className="text-xs text-[#a6bccd] leading-relaxed">
          Connected Tab5 firmware does not yet include an ETSI EN 300 401 DAB/DAB+ OFDM + HE-AAC v2
          decoder (requires 2.048 MS/s Band III IQ across 174–240 MHz). Use Preview Sim to explore
          full Band III block tuning, ensemble discovery, and DAB+ multiplex service switching.
        </p>
      </section>
    );
  }

  const activeEns = dab.ensembles.find((e) => e.block === dab.active_block) ?? null;
  const activeSvc =
    activeEns?.services.find((s) => s.sid === dab.active_sid) ?? activeEns?.services[0] ?? null;
  const totalCu = activeEns ? activeEns.services.reduce((sum, s) => sum + s.cu_used, 0) : 0;
  const utilPct = dabCapacityUtilizationPct(totalCu);

  return (
    <div className="space-y-4">
      {/* Hero Active DAB+ Service + Ensemble Multiplex Strip */}
      <section className="orc-panel rounded-lg p-5 space-y-4">
        <div className="flex flex-wrap items-center justify-between gap-2 text-xs orc-tabular">
          <div className="flex flex-wrap items-center gap-2">
            <span className={dab.sync_locked ? 'text-[#6bff00] font-semibold' : 'text-[#ff9a2e] font-semibold'}>
              {dab.sync_locked ? 'DAB+ OFDM LOCK' : 'SEARCHING ENSEMBLE'}
            </span>
            <span className="text-[#4a6275]" aria-hidden="true">·</span>
            <span className="text-[#29c7ff] font-semibold">
              BLOCK {dab.active_block} ({formatDabMhz(dab.active_frequency_hz)} MHz)
            </span>
            <span className="text-[#4a6275]" aria-hidden="true">·</span>
            <span className="text-[#a6bccd]">
              {activeEns ? `${activeEns.label} (EId ${activeEns.eid})` : 'No Ensemble on Block'}
            </span>
          </div>
          <div className="text-[#7c96aa]">
            {activeEns ? `SNR ${activeEns.snr_db.toFixed(1)} dB · FIC ${activeEns.fic_crc_pct.toFixed(1)}%` : 'Band III 174–240 MHz'}
          </div>
        </div>

        {/* Active Service Identity */}
        <div className="grid grid-cols-1 lg:grid-cols-12 gap-4 items-center">
          <div className="lg:col-span-7 space-y-1.5">
            <div className="flex flex-wrap items-baseline gap-x-3 gap-y-1">
              <span className="orc-pixel text-2xl sm:text-3xl font-bold tracking-wide text-white">
                {activeSvc ? activeSvc.label : `Block ${dab.active_block} Empty`}
              </span>
              {activeSvc && (
                <span className="text-xs orc-tabular text-[#00d4ff]">
                  · {activeSvc.pty} · SId {activeSvc.sid}
                </span>
              )}
            </div>
            <p className="text-xs sm:text-sm text-[#a6bccd] leading-relaxed">
              {activeSvc
                ? activeSvc.dls
                : 'Select an active Band III ensemble (10B, 11D, or 12B) or run a Band III scan.'}
            </p>
            {activeSvc && (
              <div className="flex flex-wrap items-center gap-x-3 gap-y-1 text-xs orc-tabular text-[#6bff00]">
                <span>
                  DL+: {activeSvc.dl_plus_artist} — {activeSvc.dl_plus_title}
                </span>
                <span className="text-[#8fa6b8]">
                  {activeSvc.codec} · {activeSvc.bitrate_kbps} kbps · {activeSvc.channels} · {activeSvc.protection}
                </span>
              </div>
            )}
          </div>

          {/* Band III Block Selector & Ensemble Scan Controls */}
          <div className="lg:col-span-5 flex flex-col gap-2.5 bg-black border border-[#00bfff]/50 rounded-[8px] p-3.5">
            <div className="flex items-center justify-between gap-2 text-[11px]">
              <span className="orc-display font-semibold tracking-wider text-[#00d4ff]">
                BAND III ENSEMBLES
              </span>
              <span className="orc-tabular text-[#8fa6b8]">
                {dab.ensembles.length} multiplexes · Preview Sim
              </span>
            </div>

            <div className="grid grid-cols-3 gap-1.5">
              {dab.ensembles.map((ens) => {
                const selected = ens.block === dab.active_block;
                return (
                  <button
                    key={ens.block}
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void onPreviewFmAction('dab_select_channel', ens.block)}
                    className={`min-h-[44px] px-2 py-1 rounded-[6px] border text-left transition-colors ${
                      selected
                        ? 'border-[#5eff1a] bg-[#0b4416]'
                        : 'border-[#00bfff]/45 bg-black hover:border-[#00d4ff]'
                    }`}
                  >
                    <div className="flex items-center justify-between text-xs orc-tabular">
                      <span className={selected ? 'text-[#6bff00] font-bold' : 'text-white font-semibold'}>
                        {ens.block}
                      </span>
                      <span className="text-[10px] text-[#00d4ff]">{ens.services.length} ch</span>
                    </div>
                    <div className="text-[10px] text-[#8fa6b8] truncate">{ens.label}</div>
                  </button>
                );
              })}
            </div>

            <div className="flex items-center gap-2 pt-1">
              <select
                aria-label="Tune any VHF Band III DAB block"
                value={dab.active_block}
                onChange={(e) => void onPreviewFmAction('dab_select_channel', e.target.value)}
                className="flex-1 min-h-[36px] rounded-[6px] border border-[#00bfff]/60 bg-black px-2.5 text-xs text-white orc-tabular"
              >
                {DAB_BAND_III_CHANNELS.map((ch) => {
                  const found = dab.ensembles.find((e) => e.block === ch.block);
                  return (
                    <option key={ch.block} value={ch.block}>
                      {ch.block} · {formatDabMhz(ch.frequencyHz)} MHz
                      {found ? ` — ${found.label}` : ''}
                    </option>
                  );
                })}
              </select>

              <button
                type="button"
                disabled={dab.scanning}
                onClick={() => void onPreviewFmAction('dab_scan')}
                className="min-h-[36px] px-3 inline-flex items-center gap-1.5 rounded-[6px] border border-[#5eff1a] bg-[#0b4416] text-xs orc-display font-semibold text-[#6bff00] hover:bg-[#105c1e] whitespace-nowrap disabled:opacity-50"
              >
                <RefreshCw className={`w-3.5 h-3.5 ${dab.scanning ? 'animate-spin' : ''}`} />
                <span>{dab.scanning ? 'Scanning…' : 'Scan Band III'}</span>
              </button>
            </div>
          </div>
        </div>

        {/* Ensemble Service Multiplex Grid */}
        {activeEns && (
          <div className="pt-3 border-t border-[#00bfff]/35 space-y-2.5">
            <div className="flex flex-wrap items-center justify-between gap-2 text-xs">
              <span className="orc-display font-semibold tracking-wider text-[#00d4ff] inline-flex items-center gap-1.5">
                <Radio className="w-3.5 h-3.5" />
                MULTIPLEX SERVICES ({activeEns.services.length})
              </span>
              <span className="orc-tabular text-[11px] text-[#8fa6b8]">
                Capacity {totalCu} / {DAB_MAX_CAPACITY_UNITS} CU ({utilPct}%) ·{' '}
                {status?.stereo ? 'STEREO' : 'MONO'}
              </span>
            </div>

            <div className="grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-3 gap-2">
              {activeEns.services.map((svc) => {
                const selected = svc.sid === dab.active_sid;
                return (
                  <button
                    key={svc.sid}
                    type="button"
                    onClick={() => void onPreviewFmAction('dab_select_service', svc.sid)}
                    className={`min-h-[68px] p-3 rounded-[8px] border text-left flex flex-col justify-between transition-colors ${
                      selected
                        ? 'border-[#5eff1a] bg-[#0b4416]'
                        : 'border-[#00bfff]/45 bg-black hover:border-[#00d4ff]'
                    }`}
                  >
                    <div className="flex items-center justify-between gap-2">
                      <span
                        className={`text-xs font-bold truncate ${
                          selected ? 'text-[#6bff00]' : 'text-white'
                        }`}
                      >
                        {svc.label}
                      </span>
                      <span className="text-[10px] orc-tabular text-[#00d4ff] shrink-0">
                        {svc.bitrate_kbps}k · {svc.cu_used} CU
                      </span>
                    </div>
                    <div className="text-[11px] text-[#8fa6b8] truncate">
                      {svc.pty} · {svc.codec} · {svc.protection}
                    </div>
                  </button>
                );
              })}
            </div>
          </div>
        )}
      </section>
    </div>
  );
};

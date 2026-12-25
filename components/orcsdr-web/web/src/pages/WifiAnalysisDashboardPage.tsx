import React, { useMemo, useState } from 'react';
import {
  AlertCircle,
  Home as HomeIcon,
  Radio,
  RefreshCw,
  Shield,
  Sliders,
  Wifi,
} from 'lucide-react';
import type {
  ConnectionMode,
  DashboardId,
  WifiAnalysisPreviewState,
} from '../types/orcsdr';

interface WifiAnalysisDashboardPageProps {
  wifi: WifiAnalysisPreviewState | null;
  connectionMode: ConnectionMode;
  onPreviewAction: (action: string, payload?: Record<string, unknown>) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

type WifiTab = 'overview' | 'channels' | 'devices' | 'csi' | 'settings';

export const WifiAnalysisDashboardPage: React.FC<WifiAnalysisDashboardPageProps> = ({
  wifi,
  connectionMode,
  onPreviewAction,
  onNavigate,
}) => {
  const [activeTab, setActiveTab] = useState<WifiTab>('overview');
  const isSimulated = connectionMode === 'simulated' && wifi !== null;
  const demoActive = isSimulated && wifi.demo_mode;

  // Compute 2.4 GHz channel 1..14 AP counts and strongest RSSI
  const channelStats = useMemo(() => {
    const counts = Array.from({ length: 14 }, (_, i) => ({ channel: i + 1, count: 0, maxRssi: -100 }));
    if (!demoActive) return counts;
    for (const ap of wifi.access_points) {
      if (ap.channel >= 1 && ap.channel <= 14) {
        counts[ap.channel - 1].count += 1;
        counts[ap.channel - 1].maxRssi = Math.max(counts[ap.channel - 1].maxRssi, ap.rssi);
      }
    }
    return counts;
  }, [demoActive, wifi]);

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      {/* Header matching apps/orcsdr-tab5/ui/rf24_dashboard.hpp 5 pages */}
      <div className="rounded-lg border border-[#00bfff]/55 bg-black px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-md border border-teal-500/40 bg-teal-500/15 text-teal-300">
              <Wifi className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-slate-100">2.4 GHz WI-FI ANALYSIS</h1>
                <span className="rounded border border-teal-500/40 bg-teal-500/10 px-2 py-0.5 font-mono text-[10px] font-bold text-teal-300">
                  2.412 – 2.484 GHz · ESP32-C6 SURVEY
                </span>
                <span className="rounded border border-[#00bfff]/55 bg-black px-2 py-0.5 font-mono text-[10px] text-slate-300">
                  PASSIVE AP SURVEY ONLY · NOT RTL-SDR IQ
                </span>
                {isSimulated && (
                  <span className="rounded border border-amber-500/40 bg-amber-500/10 px-2 py-0.5 font-mono text-[10px] font-semibold text-amber-300">
                    {demoActive ? 'SIMULATED PREVIEW' : 'DEMO OFF (ISOLATED)'}
                  </span>
                )}
              </div>
              <p className="mt-0.5 text-xs text-slate-400">
                Onboard ESP32-C6 Wi-Fi Hosted 2.4 GHz access-point survey (max 16 displayed APs, channels 1–14, security/PHY). Strictly receive/survey only; no offensive tools and no automatic scan on page open.
              </p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              disabled={!demoActive}
              onClick={() => void onPreviewAction('rescan')}
              className="flex items-center gap-1.5 rounded border border-teal-500/40 bg-teal-500/10 px-3 py-1.5 font-mono text-[11px] font-semibold text-teal-200 disabled:opacity-40"
            >
              <RefreshCw className="h-3.5 w-3.5" />
              MANUAL RESCAN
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

        {/* 5 Native Pages: OVERVIEW | CHANNELS | DEVICES | CSI | SETTINGS */}
        <div className="mt-3 flex flex-wrap items-center justify-between gap-2 border-t border-[#00bfff]/55 pt-3">
          <div className="flex flex-wrap gap-1.5">
            {(
              [
                ['overview', 'OVERVIEW'],
                ['channels', 'CHANNELS (1–14)'],
                ['devices', 'DEVICES (APS)'],
                ['csi', 'CSI'],
                ['settings', 'SETTINGS'],
              ] as Array<[WifiTab, string]>
            ).map(([tab, label]) => (
              <button
                key={tab}
                type="button"
                onClick={() => setActiveTab(tab)}
                className={`rounded border px-3 py-1.5 font-mono text-xs font-semibold transition ${
                  activeTab === tab
                    ? 'border-teal-400/70 bg-teal-500/15 text-teal-200'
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
              {(['scanned', 'idle', 'congested', 'unavailable'] as const).map((sc) => (
                <button
                  key={sc}
                  type="button"
                  onClick={() => void onPreviewAction('set_scenario', { value: sc })}
                  className={`rounded border px-2 py-1 font-mono text-[10px] uppercase ${
                    wifi.demo_scenario === sc
                      ? 'border-teal-400/60 bg-teal-500/15 text-teal-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  {sc}
                </button>
              ))}
            </div>
          )}
        </div>
      </div>

      {/* Coexistence Warning Banner (Critical for ESP32-C6 shared radio) */}
      <div className="flex items-start gap-2.5 rounded-lg border border-amber-500/40 bg-amber-500/10 px-4 py-2.5 text-xs text-amber-100">
        <AlertCircle className="mt-0.5 h-4 w-4 shrink-0 text-amber-300" />
        <div>
          <strong>Shared ESP32-C6 Radio Coexistence Notice:</strong> Active 2.4 GHz channel scanning shares the same ESP32-C6 Wi-Fi radio that serves this web console. Opening this page never triggers an automatic scan; on real hardware a manual rescan may briefly pause HTTP/WebSocket traffic. (<code className="font-mono">open=wifi_analysis</code> and <code className="font-mono">/api/wifi_analysis</code> are not yet in firmware.)
        </div>
      </div>

      {/* OVERVIEW TAB */}
      {activeTab === 'overview' && (
        <div className="grid grid-cols-2 gap-3 md:grid-cols-4 font-mono text-xs">
          {[
            ['SURVEY STATUS', demoActive ? (wifi.scan_complete ? 'SCAN COMPLETE' : 'IDLE') : 'UNAVAILABLE'],
            ['ACCESS POINTS', demoActive ? `${wifi.access_points.length} / ${wifi.total_access_point_count}` : '—'],
            ['SCAN AGE', demoActive && wifi.scan_complete ? `${wifi.scan_age_seconds} s` : '—'],
            ['SCAN DURATION', demoActive && wifi.scan_complete ? `${wifi.scan_duration_ms} ms` : '—'],
          ].map(([label, val]) => (
            <div key={label} className="rounded-lg border border-[#00bfff]/55 bg-black p-3">
              <div className="text-[10px] text-slate-400">{label}</div>
              <div className="mt-1 text-lg font-bold text-slate-100">{val}</div>
            </div>
          ))}
        </div>
      )}

      {/* CHANNELS TAB */}
      {activeTab === 'channels' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono">
          <div className="mb-3 flex items-center justify-between text-xs">
            <span className="font-bold text-slate-200">2.4 GHz CHANNEL OCCUPANCY (CH 1 – CH 14)</span>
            <span className="text-[10px] text-slate-400">NON-OVERLAPPING: CH 1, CH 6, CH 11</span>
          </div>
          <div className="grid grid-cols-7 gap-2 md:grid-cols-14">
            {channelStats.map((c) => {
              const barPct = Math.min(100, c.count * 25);
              const isPrimary = c.channel === 1 || c.channel === 6 || c.channel === 11;
              return (
                <div key={c.channel} className="flex flex-col items-center rounded border border-[#00bfff]/55 bg-black p-2">
                  <div className="flex h-28 w-full items-end justify-center">
                    <div
                      className={`w-full rounded-t ${c.count >= 4 ? 'bg-rose-400' : c.count >= 2 ? 'bg-amber-400' : 'bg-teal-400'}`}
                      style={{ height: `${barPct}%` }}
                    />
                  </div>
                  <div className={`mt-1.5 text-[11px] font-bold ${isPrimary ? 'text-teal-300' : 'text-slate-400'}`}>
                    {c.channel}
                  </div>
                  <div className="text-[10px] text-slate-500">{c.count}</div>
                </div>
              );
            })}
          </div>
        </div>
      )}

      {/* DEVICES (APS) TAB */}
      {activeTab === 'devices' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 font-mono text-xs">
          <div className="mb-3 flex items-center justify-between font-bold text-slate-200">
            <span>DISCOVERED 2.4 GHz ACCESS POINTS (MAX 16 · rf24_dashboard.hpp)</span>
          </div>
          {demoActive && wifi.access_points.length > 0 ? (
            <div className="overflow-x-auto">
              <table className="w-full text-left">
                <thead className="border-b border-[#00bfff]/55 text-[10px] text-slate-400">
                  <tr>
                    <th className="px-3 py-2">SSID</th>
                    <th className="px-3 py-2">BSSID</th>
                    <th className="px-3 py-2">CH</th>
                    <th className="px-3 py-2">RSSI</th>
                    <th className="px-3 py-2">PHY</th>
                    <th className="px-3 py-2">SECURITY</th>
                  </tr>
                </thead>
                <tbody className="divide-y divide-[#00bfff]/30/70">
                  {wifi.access_points.map((ap) => (
                    <tr key={ap.bssid} className="hover:bg-black/50">
                      <td className="px-3 py-2 font-bold text-slate-100">{ap.ssid}</td>
                      <td className="px-3 py-2 text-slate-400">{ap.bssid}</td>
                      <td className="px-3 py-2 text-teal-300">CH {ap.channel}</td>
                      <td className="px-3 py-2 text-emerald-300">{ap.rssi} dBm</td>
                      <td className="px-3 py-2 text-slate-400">{ap.phy}</td>
                      <td className="px-3 py-2">
                        <span className={ap.secure ? 'text-slate-200' : 'text-amber-300'}>
                          {ap.security}
                        </span>
                      </td>
                    </tr>
                  ))}
                </tbody>
              </table>
            </div>
          ) : (
            <div className="rounded border border-[#00bfff]/55 bg-black p-6 text-center text-slate-400">
              No access points scanned. Click MANUAL RESCAN in preview mode or await firmware endpoint on hardware.
            </div>
          )}
        </div>
      )}

      {/* CSI TAB */}
      {activeTab === 'csi' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-2 text-xs text-slate-300">
          <div className="flex items-center gap-2 font-mono font-bold text-slate-200">
            <Radio className="h-4 w-4 text-teal-300" />
            CHANNEL STATE INFORMATION (CSI) — UNAVAILABLE
          </div>
          <p className="text-slate-400">
            ESP32-C6 Hosted Wi-Fi CSI capture is not exposed in the current firmware build (<code className="font-mono">rf24_dashboard.hpp</code>). No synthetic CSI waveforms or motion claims are generated.
          </p>
        </div>
      )}

      {/* SETTINGS TAB */}
      {activeTab === 'settings' && (
        <div className="rounded-lg border border-[#00bfff]/55 bg-black p-4 space-y-2 text-xs text-slate-300">
          <div className="flex items-center gap-2 font-mono font-bold text-slate-200">
            <Sliders className="h-4 w-4 text-teal-300" />
            SURVEY SCOPE & SAFETY POLICY
          </div>
          <p className="text-slate-400">
            2.4 GHz Wi-Fi Analysis is strictly a passive survey tool (AP beacon/probe inventory and channel congestion overview). Deauth, packet injection, monitor-mode capture, and 5 GHz / 6 GHz claims are explicitly out of scope.
          </p>
          <div className="flex items-center gap-1.5 font-mono text-[11px] text-teal-300">
            <Shield className="h-3.5 w-3.5" />
            Verified source: apps/orcsdr-tab5/ui/rf24_dashboard.hpp &amp; rf24_dashboard.cpp
          </div>
        </div>
      )}
    </div>
  );
};

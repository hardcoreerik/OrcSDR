import React, { useEffect, useState } from 'react';
import {
  AlertCircle,
  Cpu,
  HardDrive,
  Home as HomeIcon,
  MapPin,
  Monitor,
  Radio,
  Settings,
  Smartphone,
  Wifi,
} from 'lucide-react';
import type {
  ConnectionMode,
  DashboardId,
  FirmwareStatus,
  SettingsPreviewState,
} from '../types/orcsdr';

interface SettingsDashboardPageProps {
  status: FirmwareStatus | null;
  settings: SettingsPreviewState | null;
  connectionMode: ConnectionMode;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onPreviewAction: (action: string, payload?: Record<string, unknown>) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

// All 10 native sections from apps/orcsdr-tab5/ui/settings_app.hpp:11-23
type SettingsSection =
  | 'connectivity'
  | 'firmware_updates'
  | 'location_adsb'
  | 'data_maps'
  | 'display_audio'
  | 'radio_defaults'
  | 'rtl_tcp'
  | 'storage'
  | 'companion'
  | 'system';

interface BrowserLocalPrefs {
  compactNav: boolean;
  defaultWaterfallPalette: string;
  confirmBeforeTune: boolean;
}

const LOCAL_PREFS_KEY = 'orcsdr.browser.local_prefs.v1';

function loadBrowserPrefs(): BrowserLocalPrefs {
  try {
    const raw = window.localStorage.getItem(LOCAL_PREFS_KEY);
    if (raw) return { compactNav: false, defaultWaterfallPalette: 'thermal', confirmBeforeTune: false, ...JSON.parse(raw) };
  } catch {
    // ignore
  }
  return { compactNav: false, defaultWaterfallPalette: 'thermal', confirmBeforeTune: false };
}

const SECTIONS: Array<{ id: SettingsSection; label: string; icon: React.ReactNode }> = [
  { id: 'connectivity', label: 'Connectivity', icon: <Wifi className="h-3.5 w-3.5" /> },
  { id: 'firmware_updates', label: 'Firmware Updates', icon: <Cpu className="h-3.5 w-3.5" /> },
  { id: 'location_adsb', label: 'Location / ADS-B', icon: <MapPin className="h-3.5 w-3.5" /> },
  { id: 'data_maps', label: 'Data & Maps', icon: <HardDrive className="h-3.5 w-3.5" /> },
  { id: 'display_audio', label: 'Display & Audio', icon: <Monitor className="h-3.5 w-3.5" /> },
  { id: 'radio_defaults', label: 'Radio Defaults', icon: <Radio className="h-3.5 w-3.5" /> },
  { id: 'rtl_tcp', label: 'RTL-TCP Remote', icon: <Radio className="h-3.5 w-3.5" /> },
  { id: 'storage', label: 'Storage', icon: <HardDrive className="h-3.5 w-3.5" /> },
  { id: 'companion', label: 'Companion / Web', icon: <Smartphone className="h-3.5 w-3.5" /> },
  { id: 'system', label: 'System / Clock', icon: <Settings className="h-3.5 w-3.5" /> },
];

export const SettingsDashboardPage: React.FC<SettingsDashboardPageProps> = ({
  status,
  settings,
  connectionMode,
  onFirmwareAction,
  onPreviewAction,
  onNavigate,
}) => {
  const [section, setSection] = useState<SettingsSection>('connectivity');
  const [browserPrefs, setBrowserPrefs] = useState<BrowserLocalPrefs>(loadBrowserPrefs);
  const [remoteInput, setRemoteInput] = useState(settings?.remote_server ?? '192.168.1.50:1234');

  useEffect(() => {
    try {
      window.localStorage.setItem(LOCAL_PREFS_KEY, JSON.stringify(browserPrefs));
    } catch {
      // ignore storage quota errors
    }
  }, [browserPrefs]);

  const isSimulated = connectionMode === 'simulated' && settings !== null;
  const isDisconnected = connectionMode === 'disconnected';
  const isHeadless = isSimulated ? settings.device_profile === 'headless_p4' : status?.battery_percent === -1;

  return (
    <div className="mx-auto max-w-[1440px] space-y-4">
      {/* Header matching apps/orcsdr-tab5/ui/settings_app.hpp 10 sections */}
      <div className="rounded-lg border border-[#00bfff]/55 bg-black px-4 py-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div className="flex items-center gap-3">
            <div className="flex h-10 w-10 items-center justify-center rounded-md border border-[#00bfff]/55 bg-slate-800 text-slate-200">
              <Settings className="h-5 w-5" />
            </div>
            <div>
              <div className="flex flex-wrap items-center gap-2">
                <h1 className="orc-pixel text-base font-bold tracking-wider text-slate-100">GLOBAL SETTINGS</h1>
                <span className="rounded border border-cyan-500/40 bg-cyan-500/10 px-2 py-0.5 font-mono text-[10px] font-bold text-cyan-300">
                  {isHeadless ? 'HEADLESS ESP32-P4 PROFILE' : 'TAB5 DISPLAY PROFILE'}
                </span>
                {isSimulated && (
                  <span className="rounded border border-amber-500/40 bg-amber-500/10 px-2 py-0.5 font-mono text-[10px] font-semibold text-amber-300">
                    SIMULATED PREVIEW (DEVICE WRITES NOT PERSISTED TO REAL NVS)
                  </span>
                )}
              </div>
              <p className="mt-0.5 text-xs text-slate-400">
                10 native device sections (settings_app.hpp) cleanly separated from Browser Local Settings. Never fabricates &ldquo;saved to device&rdquo; on real hardware without an authenticated NVS API.
              </p>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            {isSimulated && (
              <div className="flex items-center gap-1">
                <button
                  type="button"
                  onClick={() => void onPreviewAction('set_device_profile', { value: 'tab5_display' })}
                  className={`rounded border px-2 py-1 font-mono text-[10px] ${
                    !isHeadless
                      ? 'border-cyan-400 bg-cyan-500/15 text-cyan-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  TAB5
                </button>
                <button
                  type="button"
                  onClick={() => void onPreviewAction('set_device_profile', { value: 'headless_p4' })}
                  className={`rounded border px-2 py-1 font-mono text-[10px] ${
                    isHeadless
                      ? 'border-cyan-400 bg-cyan-500/15 text-cyan-200'
                      : 'border-[#00bfff]/55 bg-black text-slate-400'
                  }`}
                >
                  HEADLESS P4
                </button>
              </div>
            )}
            <button
              type="button"
              onClick={() => void onFirmwareAction('open=settings')}
              disabled={isDisconnected}
              className="rounded border border-cyan-500/40 bg-cyan-500/10 px-3 py-1.5 font-mono text-[11px] font-semibold text-cyan-200 disabled:opacity-40"
            >
              OPEN SETTINGS ON DEVICE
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
      </div>

      {/* Strict Two-Scope Banner: Browser Local vs OrcSDR Device */}
      <div className="grid grid-cols-1 gap-4 lg:grid-cols-12">
        {/* Left Navigation: 10 Native Device Sections + Browser Local Card */}
        <div className="space-y-4 lg:col-span-3">
          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-3">
            <div className="mb-2 font-mono text-[10px] font-bold tracking-wider text-slate-400">
              ORCSDR DEVICE SETTINGS (10)
            </div>
            <div className="space-y-1">
              {SECTIONS.map((s) => (
                <button
                  key={s.id}
                  type="button"
                  onClick={() => setSection(s.id)}
                  className={`flex w-full items-center gap-2 rounded border px-2.5 py-2 text-left font-mono text-xs transition ${
                    section === s.id
                      ? 'border-cyan-400/70 bg-cyan-500/15 font-semibold text-cyan-100'
                      : 'border-transparent bg-black text-slate-300 hover:border-[#00bfff]/55'
                  }`}
                >
                  {s.icon}
                  <span>{s.label}</span>
                </button>
              ))}
            </div>
          </div>

          {/* Browser Local Preferences (Always saved locally in browser localStorage) */}
          <div className="rounded-lg border border-emerald-500/30 bg-[#0b1514] p-3 space-y-2.5 font-mono text-xs">
            <div className="font-bold text-emerald-300">BROWSER LOCAL SETTINGS</div>
            <p className="font-sans text-[11px] text-slate-400">
              Stored strictly in this browser&apos;s <code className="font-mono">localStorage</code>; never sent to OrcSDR NVS.
            </p>
            <label className="flex items-center justify-between gap-2">
              <span className="text-[11px] text-slate-200">Confirm direct tune</span>
              <input
                type="checkbox"
                checked={browserPrefs.confirmBeforeTune}
                onChange={(e) => setBrowserPrefs((p) => ({ ...p, confirmBeforeTune: e.target.checked }))}
                className="accent-emerald-400"
              />
            </label>
            <label className="flex items-center justify-between gap-2">
              <span className="text-[11px] text-slate-200">Default palette</span>
              <select
                value={browserPrefs.defaultWaterfallPalette}
                onChange={(e) => setBrowserPrefs((p) => ({ ...p, defaultWaterfallPalette: e.target.value }))}
                className="rounded border border-[#00bfff]/55 bg-black px-2 py-0.5 text-[11px] text-slate-200"
              >
                <option value="thermal">THERMAL</option>
                <option value="ocean">OCEAN</option>
                <option value="classic">CLASSIC</option>
                <option value="amber">AMBER</option>
                <option value="mono">MONO</option>
              </select>
            </label>
          </div>
        </div>

        {/* Right Detail Panel */}
        <div className="space-y-4 lg:col-span-9">
          {connectionMode === 'hardware' && (
            <div className="flex items-start gap-2.5 rounded-lg border border-amber-500/40 bg-amber-500/10 px-4 py-2.5 text-xs text-amber-100">
              <AlertCircle className="mt-0.5 h-4 w-4 shrink-0 text-amber-300" />
              <div>
                <strong>Hardware Read/Write Boundary:</strong> Real firmware currently exposes only read-only <code className="font-mono">/api/status</code> fields (Wi-Fi IP, connected state, volume, sound, clock, battery). Authenticated NVS configuration write endpoints (<code className="font-mono">/api/settings/*</code>) are proposed in <code className="font-mono">FIRMWARE_INTEGRATION_HANDOFF.md</code> — essential for headless ESP32-P4 boards. Device write controls remain disabled in hardware mode.
              </div>
            </div>
          )}

          <div className="rounded-lg border border-[#00bfff]/55 bg-black p-5 font-mono text-xs space-y-4">
            {section === 'connectivity' && (
              <>
                <div className="text-sm font-bold text-slate-100">CONNECTIVITY (ESP32-C6 HOSTED WI-FI)</div>
                <div className="grid grid-cols-1 gap-3 md:grid-cols-3">
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">WI-FI STATUS</div>
                    <div className="mt-1 font-bold text-emerald-300">
                      {status?.wifi_connected ? 'CONNECTED' : 'DISCONNECTED'}
                    </div>
                  </div>
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">DEVICE IP</div>
                    <div className="mt-1 font-bold text-slate-100">{status?.wifi_ip || '—'}</div>
                  </div>
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">SSID / RSSI</div>
                    <div className="mt-1 font-bold text-slate-100">
                      {isSimulated ? `${settings.wifi_ssid} (${settings.wifi_rssi} dBm)` : 'Not in /api/status'}
                    </div>
                  </div>
                </div>
                <div className="flex flex-wrap gap-2">
                  {(['wifi_power_enabled', 'wifi_start_at_boot', 'wifi_external_antenna'] as const).map((key) => (
                    <button
                      key={key}
                      type="button"
                      disabled={!isSimulated}
                      onClick={() => void onPreviewAction('toggle_bool', { value: key })}
                      className={`rounded border px-3 py-1.5 uppercase disabled:opacity-40 ${
                        isSimulated && settings[key]
                          ? 'border-cyan-400 bg-cyan-500/15 text-cyan-200'
                          : 'border-[#00bfff]/55 bg-black text-slate-400'
                      }`}
                    >
                      {key.replace(/_/g, ' ')}: {isSimulated ? (settings[key] ? 'ON' : 'OFF') : 'N/A'}
                    </button>
                  ))}
                </div>
              </>
            )}

            {section === 'firmware_updates' && (
              <>
                <div className="text-sm font-bold text-slate-100">FIRMWARE & ESP-HOSTED VERSIONS</div>
                <div className="grid grid-cols-1 gap-3 md:grid-cols-3">
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">BUILD IDENTITY</div>
                    <div className="mt-1 text-slate-100">{isSimulated ? settings.build_identity : 'Unavailable over HTTP'}</div>
                  </div>
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">HOSTED P4 VERSION</div>
                    <div className="mt-1 text-slate-100">{isSimulated ? settings.wifi_hosted_host_version : '—'}</div>
                  </div>
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">HOSTED C6 CO-PROC</div>
                    <div className="mt-1 text-slate-100">{isSimulated ? settings.wifi_hosted_c6_version : '—'}</div>
                  </div>
                </div>
                <p className="font-sans text-xs text-slate-400">
                  Browser-side firmware flashing / OTA upload is intentionally not implemented here; follow official USB-C / ESP-IDF release flashing procedures.
                </p>
              </>
            )}

            {section === 'location_adsb' && (
              <>
                <div className="text-sm font-bold text-slate-100">RECEIVER LOCATION & ADS-B / AIRBAND</div>
                <div className="grid grid-cols-1 gap-3 md:grid-cols-2">
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">DEVICE LOCATION</div>
                    <div className="mt-1 text-slate-100">
                      {isSimulated && settings.location_configured
                        ? `${settings.latitude.toFixed(4)}°, ${settings.longitude.toFixed(4)}° (${settings.location_label})`
                        : 'Not exposed by /api/status (use browser-local override in ADS-B / AIS)'}
                    </div>
                  </div>
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">RADAR RANGE</div>
                    <div className="mt-1 text-slate-100">{isSimulated ? `${settings.radar_range_nm} NM` : '—'}</div>
                  </div>
                </div>
              </>
            )}

            {section === 'data_maps' && (
              <>
                <div className="text-sm font-bold text-slate-100">OFFLINE DATA PACKS & ORCMAPS</div>
                <div className="space-y-1.5">
                  {isSimulated ? (
                    settings.catalog_packs.map((pack) => (
                      <div key={pack.id} className="flex items-center justify-between rounded border border-[#00bfff]/55 bg-black px-3 py-2">
                        <div>
                          <div className="font-bold text-slate-100">{pack.title}</div>
                          <div className="text-[10px] text-slate-400">v{pack.version} · {pack.status}</div>
                        </div>
                        <span className={pack.update_available ? 'text-amber-300' : 'text-emerald-300'}>
                          {pack.update_available ? 'UPDATE AVAIL' : 'INSTALLED'}
                        </span>
                      </div>
                    ))
                  ) : (
                    <div className="rounded border border-[#00bfff]/55 bg-black p-4 text-slate-400">
                      Catalog sync status requires firmware HTTP API.
                    </div>
                  )}
                </div>
              </>
            )}

            {section === 'display_audio' && (
              <>
                <div className="text-sm font-bold text-slate-100">DISPLAY & AUDIO</div>
                {isHeadless ? (
                  <div className="rounded border border-cyan-500/30 bg-cyan-500/10 p-3 font-sans text-xs text-cyan-200">
                    <strong>Headless ESP32-P4 Profile:</strong> Onboard LCD brightness, panel rotation, and screen timeout controls are hidden because no Tab5 display is attached. Audio volume/mute controls remain active via <code className="font-mono">/api/action</code>.
                  </div>
                ) : (
                  <div className="flex items-center gap-3 rounded border border-[#00bfff]/55 bg-black p-3">
                    <span className="text-slate-400">TAB5 BRIGHTNESS</span>
                    <input
                      type="range"
                      min={10}
                      max={255}
                      disabled={!isSimulated}
                      value={isSimulated ? settings.brightness : 180}
                      onChange={(e) => void onPreviewAction('set_brightness', { value: Number(e.target.value) })}
                      className="flex-1 accent-cyan-400 disabled:opacity-40"
                    />
                    <span className="text-slate-100">{isSimulated ? `${Math.round((settings.brightness / 255) * 100)}%` : 'N/A'}</span>
                  </div>
                )}
                <div className="flex flex-wrap items-center gap-2">
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void onFirmwareAction('volume_down')}
                    className="rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 text-slate-200 disabled:opacity-40"
                  >
                    VOL -
                  </button>
                  <span className="text-slate-200">
                    {status ? `${Math.round((status.volume / 255) * 100)}%` : '—'}
                  </span>
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void onFirmwareAction('volume_up')}
                    className="rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 text-slate-200 disabled:opacity-40"
                  >
                    VOL +
                  </button>
                  <button
                    type="button"
                    disabled={isDisconnected}
                    onClick={() => void onFirmwareAction('sound_toggle')}
                    className="rounded border border-cyan-500/40 bg-cyan-500/10 px-3 py-1.5 text-cyan-200 disabled:opacity-40"
                  >
                    TOGGLE SPEAKER ({status?.sound_enabled ? 'ON' : 'MUTED'})
                  </button>
                </div>
              </>
            )}

            {section === 'radio_defaults' && (
              <>
                <div className="text-sm font-bold text-slate-100">RADIO DEFAULTS & USB SAFE MODE</div>
                <div className="flex flex-wrap gap-2">
                  {(['auto_start_reception', 'graphics_default', 'rtl_usb_safe_mode'] as const).map((key) => (
                    <button
                      key={key}
                      type="button"
                      disabled={!isSimulated}
                      onClick={() => void onPreviewAction('toggle_bool', { value: key })}
                      className={`rounded border px-3 py-1.5 uppercase disabled:opacity-40 ${
                        isSimulated && settings[key]
                          ? 'border-cyan-400 bg-cyan-500/15 text-cyan-200'
                          : 'border-[#00bfff]/55 bg-black text-slate-400'
                      }`}
                    >
                      {key.replace(/_/g, ' ')}: {isSimulated ? (settings[key] ? 'ON' : 'OFF') : 'N/A'}
                    </button>
                  ))}
                </div>
              </>
            )}

            {section === 'rtl_tcp' && (
              <>
                <div className="text-sm font-bold text-slate-100">RTL-TCP REMOTE RECEIVER SOURCE (settings_app.hpp:105)</div>
                <div className="flex flex-wrap gap-2">
                  {(
                    [
                      [0, 'AUTO'],
                      [1, 'LOCAL USB'],
                      [2, 'REMOTE RTL-TCP'],
                    ] as const
                  ).map(([val, label]) => (
                    <button
                      key={val}
                      type="button"
                      disabled={!isSimulated}
                      onClick={() => void onPreviewAction('set_receiver_source', { value: val })}
                      className={`rounded border px-3 py-1.5 disabled:opacity-40 ${
                        isSimulated && settings.receiver_source === val
                          ? 'border-cyan-400 bg-cyan-500/15 text-cyan-200'
                          : 'border-[#00bfff]/55 bg-black text-slate-400'
                      }`}
                    >
                      {label}
                    </button>
                  ))}
                </div>
                <div className="flex flex-wrap items-center gap-2">
                  <input
                    type="text"
                    value={remoteInput}
                    disabled={!isSimulated}
                    onChange={(e) => setRemoteInput(e.target.value)}
                    placeholder="host:1234"
                    className="rounded border border-[#00bfff]/55 bg-black px-3 py-1.5 text-slate-100 disabled:opacity-40"
                  />
                  <button
                    type="button"
                    disabled={!isSimulated}
                    onClick={() => void onPreviewAction('set_remote_server', { value: remoteInput })}
                    className="rounded border border-cyan-500/40 bg-cyan-500/10 px-3 py-1.5 text-cyan-200 disabled:opacity-40"
                  >
                    APPLY (SIM PREVIEW)
                  </button>
                  <span className="text-slate-400">Status: {isSimulated ? settings.remote_status : 'Unavailable over HTTP'}</span>
                </div>
              </>
            )}

            {section === 'storage' && (
              <>
                <div className="text-sm font-bold text-slate-100">SD CARD STORAGE</div>
                <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                  {isSimulated ? (
                    <div>
                      SD Ready: <span className="text-emerald-300">{settings.sd_ready ? 'YES' : 'NO'}</span> · Free{' '}
                      {(settings.sd_free_bytes / 1e9).toFixed(1)} GB / {(settings.sd_total_bytes / 1e9).toFixed(1)} GB
                    </div>
                  ) : (
                    <div className="text-slate-400">SD capacity & mount state are not in /api/status yet.</div>
                  )}
                </div>
              </>
            )}

            {section === 'companion' && (
              <>
                <div className="text-sm font-bold text-slate-100">WEB CONSOLE & COMPANION APPS</div>
                <div className="rounded border border-[#00bfff]/55 bg-black p-3 space-y-1">
                  <div>Web Console Enabled: <span className="text-emerald-300">{status?.web?.enabled ? 'YES' : 'UNKNOWN'}</span></div>
                  <div>Device URL: <span className="text-cyan-300">{isSimulated ? settings.web_console_url : window.location.origin}</span></div>
                  <div className="text-slate-400">HTTP socket budget: ESP32-P4 httpd max_open_sockets = 5 (web_console.cpp:340)</div>
                </div>
              </>
            )}

            {section === 'system' && (
              <>
                <div className="text-sm font-bold text-slate-100">SYSTEM, BATTERY & HARDWARE RTC</div>
                <div className="grid grid-cols-1 gap-3 md:grid-cols-3">
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">BATTERY</div>
                    <div className="mt-1 font-bold text-slate-100">
                      {status && status.battery_percent >= 0
                        ? `${status.battery_percent}%`
                        : '— (Unknown / Headless)'}
                    </div>
                  </div>
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">DEVICE CLOCK</div>
                    <div className="mt-1 font-bold text-slate-100">
                      {status?.clock ? `${status.date} ${status.clock}` : '—'}
                    </div>
                  </div>
                  <div className="rounded border border-[#00bfff]/55 bg-black p-3">
                    <div className="text-[10px] text-slate-400">UPTIME</div>
                    <div className="mt-1 font-bold text-slate-100">
                      {isSimulated ? `${settings.uptime_seconds} s` : 'Not in /api/status'}
                    </div>
                  </div>
                </div>
              </>
            )}
          </div>
        </div>
      </div>
    </div>
  );
};

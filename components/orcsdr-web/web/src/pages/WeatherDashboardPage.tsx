import React from 'react';
import type { ConnectionMode, DashboardId, FirmwareStatus } from '../types/orcsdr';
import {
  SharedReceiverWorkspace,
  type SharedChannelPreset,
} from '../components/SharedReceiverWorkspace';

interface WeatherDashboardPageProps {
  status: FirmwareStatus | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

// Verified NOAA Weather Radio 7-channel VHF NFM plan (162.400 - 162.550 MHz, 25 kHz spacing)
// Matching apps/orcsdr-tab5/ui/main.cpp (kRtlWxHz = 162400000, RtlBand::wx) & band_profile.cpp
export const NOAA_WEATHER_CHANNELS: SharedChannelPreset[] = [
  {
    id: 'wx1',
    label: 'WX1',
    frequencyHz: 162_400_000,
    modeNote: 'NFM · 25 kHz',
    description: 'NOAA Weather Radio Channel 1 (Native default start)',
    highlight: true,
  },
  {
    id: 'wx2',
    label: 'WX2',
    frequencyHz: 162_425_000,
    modeNote: 'NFM · 25 kHz',
    description: 'NOAA Weather Radio Channel 2',
  },
  {
    id: 'wx3',
    label: 'WX3',
    frequencyHz: 162_450_000,
    modeNote: 'NFM · 25 kHz',
    description: 'NOAA Weather Radio Channel 3',
  },
  {
    id: 'wx4',
    label: 'WX4',
    frequencyHz: 162_475_000,
    modeNote: 'NFM · 25 kHz',
    description: 'NOAA Weather Radio Channel 4',
  },
  {
    id: 'wx5',
    label: 'WX5',
    frequencyHz: 162_500_000,
    modeNote: 'NFM · 25 kHz',
    description: 'NOAA Weather Radio Channel 5',
  },
  {
    id: 'wx6',
    label: 'WX6',
    frequencyHz: 162_525_000,
    modeNote: 'NFM · 25 kHz',
    description: 'NOAA Weather Radio Channel 6',
  },
  {
    id: 'wx7',
    label: 'WX7',
    frequencyHz: 162_550_000,
    modeNote: 'NFM · 25 kHz',
    description: 'NOAA Weather Radio Channel 7',
  },
];

export const WeatherDashboardPage: React.FC<WeatherDashboardPageProps> = ({
  status,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onNavigate,
}) => {
  return (
    <SharedReceiverWorkspace
      dashboardId="weather"
      title="WEATHER"
      badge="NOAA VHF NFM"
      accentColor="#38bdf8"
      bandSummary="162.400 – 162.550 MHz · 7 standard NOAA Weather Radio NFM channels (25 kHz spacing). Listen via device speaker or ORCA web audio."
      defaultHz={162_400_000}
      minHz={162_400_000}
      maxHz={162_550_000}
      expectedModeLabel="NFM"
      nativeCitation="apps/orcsdr-tab5/ui/main.cpp (RtlBand::wx, kRtlWxHz = 162400000), web_command.hpp (open=weather), radio_ui_service.hpp"
      limitations={[
        'No dedicated weather_dashboard.* screen exists in native firmware; Weather opens the shared receiver workspace in RtlBand::wx.',
        'NOAA SAME (Specific Area Message Encoding) / EAS 1050 Hz alert decoding is NOT implemented in OrcSDR firmware.',
        'No internet weather forecast or external alert feed is fetched; audio reception is strictly over-the-air VHF NFM.',
      ]}
      presets={NOAA_WEATHER_CHANNELS}
      presetSectionTitle="NOAA WEATHER CHANNELS (WX1–WX7)"
      presetsDisclaimer="Standard North American 7-channel VHF weather radio allocation. Clicking a channel dispatches tune=<hz>."
      status={status}
      connectionMode={connectionMode}
      binsRef={binsRef}
      onFirmwareAction={onFirmwareAction}
      onNavigate={onNavigate}
    />
  );
};

import React from 'react';
import type { ConnectionMode, DashboardId, FirmwareStatus } from '../types/orcsdr';
import {
  SharedReceiverWorkspace,
  type SharedChannelPreset,
} from '../components/SharedReceiverWorkspace';

interface SatelliteDashboardPageProps {
  status: FirmwareStatus | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

// Reference VHF satellite downlink frequencies — clearly labeled as manual reference tuning targets only.
// Native firmware opens RtlBand::browse at 137.500 MHz (main.cpp:13487, web_command.hpp open=satellite).
export const SATELLITE_REFERENCE_PRESETS: SharedChannelPreset[] = [
  {
    id: 'sat_default',
    label: '137.500 MHz · NATIVE DEFAULT',
    frequencyHz: 137_500_000,
    modeNote: 'VHF · main.cpp:13487',
    description: 'Default VHF weather-satellite band center opened by firmware open=satellite',
    highlight: true,
  },
  {
    id: 'noaa15',
    label: '137.620 MHz · NOAA-15 APT (REF)',
    frequencyHz: 137_620_000,
    modeNote: 'NFM/WFM · Audio Only',
    description: 'Reference VHF downlink (audio/spectrum monitor only — no APT image decoder)',
  },
  {
    id: 'noaa18',
    label: '137.9125 MHz · NOAA-18 APT (REF)',
    frequencyHz: 137_912_500,
    modeNote: 'NFM/WFM · Audio Only',
    description: 'Reference VHF downlink (audio/spectrum monitor only — no APT image decoder)',
  },
  {
    id: 'noaa19',
    label: '137.100 MHz · NOAA-19 APT (REF)',
    frequencyHz: 137_100_000,
    modeNote: 'NFM/WFM · Audio Only',
    description: 'Reference VHF downlink (audio/spectrum monitor only — no APT image decoder)',
  },
  {
    id: 'meteor',
    label: '137.900 MHz · METEOR-M2 LRPT (REF)',
    frequencyHz: 137_900_000,
    modeNote: 'RF SPEC · No LRPT',
    description: 'Reference LRPT carrier (spectrum observation only — no QPSK/LRPT decoder)',
  },
  {
    id: 'iss_voice',
    label: '145.800 MHz · ISS VOICE / SSTV (REF)',
    frequencyHz: 145_800_000,
    modeNote: 'NFM · Voice/SSTV',
    description: 'ISS amateur downlink (use SSTV dashboard when SSTV events are active)',
  },
];

export const SatelliteDashboardPage: React.FC<SatelliteDashboardPageProps> = ({
  status,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onNavigate,
}) => {
  return (
    <SharedReceiverWorkspace
      dashboardId="satellite"
      title="SATELLITE"
      badge="SHARED VHF RECEIVER"
      accentColor="#a78bfa"
      bandSummary="137.000 – 138.000 MHz VHF weather-satellite band (native start: 137.500 MHz). Shared receiver workspace only — manual tuning & spectrum observation."
      defaultHz={137_500_000}
      minHz={137_000_000}
      maxHz={440_000_000}
      expectedModeLabel="NFM"
      nativeCitation="apps/orcsdr-tab5/ui/main.cpp:13487 (open_dashboard satellite -> RtlBand::browse @ 137.500 MHz), docs/ORCDIAL_CONTROL_MATRIX.md:15, web_command.hpp (open=satellite)"
      limitations={[
        'No dedicated satellite_dashboard.* screen exists in native firmware; Satellite opens the shared receiver workspace near 137.500 MHz.',
        'NOAA APT image decoding, METEOR LRPT demodulation, TLE orbital pass prediction, sky-track plots, and automatic Doppler correction are NOT implemented.',
        'Reference frequencies on the right are informational tuning helpers only and do not verify active satellite passes or spacecraft operational status.',
      ]}
      presets={SATELLITE_REFERENCE_PRESETS}
      presetSectionTitle="REFERENCE SATELLITE FREQUENCIES"
      presetsDisclaimer="Manual tuning targets via POST /api/action tune=<hz>. No pass prediction or image decoder is implied."
      status={status}
      connectionMode={connectionMode}
      binsRef={binsRef}
      onFirmwareAction={onFirmwareAction}
      onNavigate={onNavigate}
    />
  );
};

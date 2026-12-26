import React from 'react';
import type { ConnectionMode, DashboardId, FirmwareStatus } from '../types/orcsdr';
import {
  SharedReceiverWorkspace,
  type SharedChannelPreset,
} from '../components/SharedReceiverWorkspace';

interface MarineDashboardPageProps {
  status: FirmwareStatus | null;
  connectionMode: ConnectionMode;
  binsRef: React.RefObject<Float32Array>;
  onFirmwareAction: (cmd: string) => Promise<void>;
  onNavigate: (id: DashboardId) => void;
}

// International / US VHF Marine voice presets (156.000 - 157.425 MHz NFM).
// Native firmware opens RtlBand::browse at 156.800 MHz (Ch 16) via main.cpp:13486 & web_command.hpp (open=marine).
// Clearly labeled as standard reference marine voice channels; does NOT claim DSC/AIS decoding here.
export const VHF_MARINE_CHANNELS: SharedChannelPreset[] = [
  {
    id: 'ch16',
    label: 'CH 16 · DISTRESS / CALLING',
    frequencyHz: 156_800_000,
    modeNote: 'NFM · Native Default',
    description: 'International Distress, Safety & Calling (main.cpp:13486)',
    highlight: true,
  },
  {
    id: 'ch09',
    label: 'CH 09 · BOATER CALLING',
    frequencyHz: 156_450_000,
    modeNote: 'NFM · Simplex',
    description: 'Commercial & non-commercial boater calling (US)',
  },
  {
    id: 'ch06',
    label: 'CH 06 · INTERSHIP SAFETY',
    frequencyHz: 156_300_000,
    modeNote: 'NFM · Simplex',
    description: 'Intership safety communications & SAR coordination',
  },
  {
    id: 'ch13',
    label: 'CH 13 · BRIDGE-TO-BRIDGE',
    frequencyHz: 156_650_000,
    modeNote: 'NFM · Simplex',
    description: 'Navigational safety / bridge-to-bridge (1 W)',
  },
  {
    id: 'ch14',
    label: 'CH 14 · PORT OPERATIONS',
    frequencyHz: 156_700_000,
    modeNote: 'NFM · VTS',
    description: 'Vessel Traffic Service (VTS) & port operations',
  },
  {
    id: 'ch22a',
    label: 'CH 22A · USCG LIAISON',
    frequencyHz: 157_100_000,
    modeNote: 'NFM · USCG',
    description: 'US Coast Guard maritime safety broadcasts (MSI)',
  },
  {
    id: 'ch68',
    label: 'CH 68 · NON-COMMERCIAL',
    frequencyHz: 156_425_000,
    modeNote: 'NFM · Simplex',
    description: 'Non-commercial recreational working channel',
  },
  {
    id: 'ch69',
    label: 'CH 69 · NON-COMMERCIAL',
    frequencyHz: 156_475_000,
    modeNote: 'NFM · Simplex',
    description: 'Non-commercial recreational working channel',
  },
  {
    id: 'ch72',
    label: 'CH 72 · INTERSHIP',
    frequencyHz: 156_625_000,
    modeNote: 'NFM · Simplex',
    description: 'Non-commercial intership working channel',
  },
  {
    id: 'ch70',
    label: 'CH 70 · DSC (DIGITAL)',
    frequencyHz: 156_525_000,
    modeNote: 'DATA · NO DECODER',
    description: 'Digital Selective Calling carrier (audio monitor only; no DSC decoder)',
  },
];

export const MarineDashboardPage: React.FC<MarineDashboardPageProps> = ({
  status,
  connectionMode,
  binsRef,
  onFirmwareAction,
  onNavigate,
}) => {
  return (
    <SharedReceiverWorkspace
      dashboardId="marine"
      title="MARINE"
      badge="VHF MARINE VOICE"
      accentColor="#2dd4bf"
      bandSummary="156.000 – 158.000 MHz · Shared VHF Marine NFM voice receiver starting at Channel 16 (156.800 MHz). For vessel tracking use the dedicated AIS dashboard."
      defaultHz={156_800_000}
      minHz={156_000_000}
      maxHz={162_550_000}
      expectedModeLabel="NFM"
      nativeCitation="apps/orcsdr-tab5/ui/main.cpp:13486 (open_dashboard marine -> RtlBand::browse @ 156.800 MHz), web_command.hpp (open=marine)"
      limitations={[
        'No dedicated marine_dashboard.* screen exists in native firmware; Marine opens the shared receiver workspace at 156.800 MHz (Ch 16).',
        'Digital Selective Calling (DSC Ch 70), NAVTEX, and marine weather parsing are NOT decoded in this workspace.',
        'For real AIS vessel & AtoN decoding (161.975 / 162.025 MHz), open the dedicated AIS dashboard.',
      ]}
      presets={VHF_MARINE_CHANNELS}
      presetSectionTitle="VHF MARINE VOICE CHANNELS (REFERENCE)"
      presetsDisclaimer="Standard ITU/US VHF marine channel presets tuned via verified POST /api/action tune=<hz>."
      status={status}
      connectionMode={connectionMode}
      binsRef={binsRef}
      onFirmwareAction={onFirmwareAction}
      onNavigate={onNavigate}
    />
  );
};

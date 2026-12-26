// Pure TypeScript port of native OrcSDR Smart VFO band profiles and filter standards.
// Source truth:
// - apps/orcsdr-tab5/ui/band_profile.hpp & band_profile.cpp (78 US profiles + 4 general ranges)
// - apps/orcsdr-tab5/ui/filter_standards.hpp & filter_standards.cpp
// - apps/orcsdr-tab5/ui/home_dashboard.cpp (kModeHelp[6], kSpanSteps)
// Pure data, zero runtime dependencies, suitable for browser-local ESP32-P4 hosting.

import type { DashboardId } from '../types/orcsdr';

export type BandMode = 'none' | 'wfm' | 'nfm' | 'am' | 'usb' | 'lsb';
export type BandControl = 'free_tune' | 'channelized' | 'fixed';
export type BandConfidence = 'low' | 'high';
export type FilterKind =
  | 'fixed'
  | 'wfm'
  | 'nfm'
  | 'am_broadcast'
  | 'am_shortwave'
  | 'cb_am'
  | 'cb_ssb'
  | 'airband_am';

export interface FilterStandardSpec {
  kind: FilterKind;
  name: string;
  standardHz: number;
  presetsHz: number[];
}

export const FILTER_STANDARDS: Record<FilterKind, FilterStandardSpec> = {
  fixed: { kind: 'fixed', name: 'FIXED BY MODE', standardHz: 0, presetsHz: [] },
  wfm: {
    kind: 'wfm',
    name: 'WIDE FM BROADCAST',
    standardHz: 260_000,
    presetsHz: [150_000, 200_000, 260_000, 300_000],
  },
  nfm: {
    kind: 'nfm',
    name: 'NARROW FM VOICE',
    standardHz: 25_000,
    presetsHz: [8_000, 12_000, 16_000, 25_000, 50_000],
  },
  am_broadcast: {
    kind: 'am_broadcast',
    name: 'AM BROADCAST',
    standardHz: 10_000,
    presetsHz: [3_000, 4_000, 6_000, 10_000, 15_000],
  },
  am_shortwave: {
    kind: 'am_shortwave',
    name: 'SHORTWAVE AM',
    standardHz: 6_000,
    presetsHz: [3_000, 4_000, 6_000, 9_000, 12_000],
  },
  cb_am: {
    kind: 'cb_am',
    name: 'CB AM',
    standardHz: 10_000,
    presetsHz: [6_000, 8_000, 10_000, 12_000],
  },
  cb_ssb: {
    kind: 'cb_ssb',
    name: 'CB SSB',
    standardHz: 3_000,
    presetsHz: [2_400, 3_000, 4_000, 6_000],
  },
  airband_am: {
    kind: 'airband_am',
    name: 'AIRBAND AM',
    standardHz: 10_000,
    presetsHz: [6_000, 8_000, 10_000, 12_000],
  },
};

export interface HomeModeHelpSpec {
  id: number;
  label: string;
  title: string;
  lines: [string, string, string];
}

// Verified verbatim from apps/orcsdr-tab5/ui/home_dashboard.cpp:618-638
export const HOME_MODE_HELP: HomeModeHelpSpec[] = [
  {
    id: 0,
    label: 'AUTO',
    title: 'AUTO',
    lines: [
      'Uses the usual mode for the band you are tuned to.',
      'It changes only when you cross into another band, never inside one.',
      'Pick a mode yourself and OrcSDR remembers it for this band.',
    ],
  },
  {
    id: 1,
    label: 'NFM',
    title: 'NFM: NARROW FM',
    lines: [
      'Most two-way voice: police, fire, ham repeaters, marine, weather.',
      'Clear when the signal is centered, hissy when you are off it.',
      'If voices are crackly or very quiet, try AM (aircraft use it).',
    ],
  },
  {
    id: 2,
    label: 'AM',
    title: 'AM',
    lines: [
      'Aircraft voice (118-137 MHz), AM radio, CB and some utility stations.',
      'The sound rises and falls with the strength of the signal.',
      'Aircraft channels sit 25 kHz apart, so use the 25 kHz step.',
    ],
  },
  {
    id: 3,
    label: 'WFM',
    title: 'WFM: WIDE FM',
    lines: [
      'FM broadcast stations (88-108 MHz): music, talk and news.',
      'It needs a wide filter, so it sounds distorted on voice radios.',
      'US stations sit on odd tenths: 88.1, 88.3 ... 107.9.',
    ],
  },
  {
    id: 4,
    label: 'USB',
    title: 'USB: UPPER SIDEBAND',
    lines: [
      'Ham voice on 10 m and 6 m, and some utility stations.',
      'Sounds like Donald Duck until you tune within about 100 Hz.',
      'Use a small step (100 Hz to 1 kHz) and tune slowly.',
    ],
  },
  {
    id: 5,
    label: 'LSB',
    title: 'LSB: LOWER SIDEBAND',
    lines: [
      'Ham voice by convention below 10 MHz; rare in this range.',
      'Like USB, it sounds garbled until tuned within about 100 Hz.',
      'If USB sounds wrong on a ham signal, try LSB.',
    ],
  },
];

export const HOME_SPAN_STEPS_HZ = [120_000, 240_000, 480_000, 960_000, 1_200_000, 2_400_000];

export interface BandProfile {
  id: string;
  name: string;
  lowHz: number;
  highHz: number;
  mode: BandMode;
  confidence: BandConfidence;
  control: BandControl;
  rasterOriginHz: number;
  defaultStepIndex: number;
  stepsHz: number[];
  filter: FilterKind;
  owner: DashboardId;
  general?: boolean;
}

// Exact 78-entry US table from apps/orcsdr-tab5/ui/band_profile.cpp:14-174
export const US_BAND_PROFILES: BandProfile[] = [
  { id: 'hf_general', name: 'HF', lowHz: 0, highHz: 30_000_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'am_shortwave', owner: 'shortwave', general: true },
  { id: 'cb', name: 'CB RADIO', lowHz: 26_965_000, highHz: 27_410_000, mode: 'am', confidence: 'high', control: 'channelized', rasterOriginHz: 26_965_000, defaultStepIndex: 0, stepsHz: [10_000], filter: 'cb_am', owner: 'cb' },
  { id: 'ham_10m', name: '10 M HAM', lowHz: 28_000_000, highHz: 29_700_000, mode: 'usb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'ham_6m', name: '6 M HAM', lowHz: 50_000_000, highHz: 54_000_000, mode: 'usb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 10_000, 25_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'fm_broadcast', name: 'FM RADIO', lowHz: 87_500_000, highHz: 108_000_000, mode: 'wfm', confidence: 'high', control: 'free_tune', rasterOriginHz: 88_100_000, defaultStepIndex: 2, stepsHz: [50_000, 100_000, 200_000, 500_000, 1_000_000], filter: 'wfm', owner: 'fm' },
  { id: 'air_nav', name: 'AIR NAV', lowHz: 108_000_000, highHz: 118_000_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [25_000, 50_000, 100_000], filter: 'airband_am', owner: 'home' },
  { id: 'airband', name: 'AIR BAND', lowHz: 118_000_000, highHz: 137_000_000, mode: 'am', confidence: 'high', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [25_000, 100_000, 1_000_000], filter: 'airband_am', owner: 'airband' },
  { id: 'noaa_satellite', name: 'WEATHER SAT', lowHz: 137_000_000, highHz: 138_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000], filter: 'nfm', owner: 'satellite' },
  { id: 'ham_2m', name: '2 M HAM', lowHz: 144_000_000, highHz: 148_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [5000, 10_000, 12_500, 25_000], filter: 'nfm', owner: 'home' },
  { id: 'marine', name: 'MARINE', lowHz: 156_000_000, highHz: 162_025_000, mode: 'nfm', confidence: 'high', control: 'channelized', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [25_000], filter: 'nfm', owner: 'marine' },
  { id: 'noaa_weather', name: 'WEATHER RADIO', lowHz: 162_400_000, highHz: 162_551_000, mode: 'nfm', confidence: 'high', control: 'channelized', rasterOriginHz: 162_400_000, defaultStepIndex: 0, stepsHz: [25_000], filter: 'nfm', owner: 'weather' },
  { id: 'ham_1_25m', name: '1.25 M HAM', lowHz: 222_000_000, highHz: 225_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [5000, 10_000, 12_500, 25_000], filter: 'nfm', owner: 'home' },
  { id: 'distress_beacon', name: 'DISTRESS BEACON', lowHz: 406_000_000, highHz: 406_100_000, mode: 'none', confidence: 'high', control: 'fixed', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [1000], filter: 'fixed', owner: 'home' },
  { id: 'ham_70cm', name: '70 CM HAM', lowHz: 420_000_000, highHz: 450_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000], filter: 'nfm', owner: 'home' },
  { id: 'frs_gmrs', name: 'FRS / GMRS', lowHz: 462_550_000, highHz: 467_726_000, mode: 'nfm', confidence: 'high', control: 'free_tune', rasterOriginHz: 462_550_000, defaultStepIndex: 0, stepsHz: [12_500, 25_000], filter: 'nfm', owner: 'home' },
  { id: 'pocsag', name: 'PAGERS', lowHz: 152_000_000, highHz: 152_030_000, mode: 'none', confidence: 'high', control: 'fixed', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [12_500], filter: 'fixed', owner: 'pocsag' },
  { id: 'uhf_general', name: 'UHF', lowHz: 300_000_000, highHz: 1_000_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000, 1_000_000], filter: 'nfm', owner: 'home', general: true },
  { id: 'vhf_general', name: 'VHF', lowHz: 30_000_000, highHz: 300_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000, 1_000_000], filter: 'nfm', owner: 'home', general: true },
  { id: 'lora_ism', name: 'LORA / ISM', lowHz: 902_000_000, highHz: 928_000_001, mode: 'none', confidence: 'high', control: 'channelized', rasterOriginHz: 902_000_000, defaultStepIndex: 0, stepsHz: [125_000], filter: 'fixed', owner: 'lora' },
  { id: 'uat', name: 'ADS-B UAT', lowHz: 977_900_000, highHz: 978_100_000, mode: 'none', confidence: 'high', control: 'fixed', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [1000], filter: 'fixed', owner: 'adsb' },
  { id: 'adsb', name: 'ADS-B', lowHz: 1_089_900_000, highHz: 1_090_100_000, mode: 'none', confidence: 'high', control: 'fixed', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [1000], filter: 'fixed', owner: 'adsb' },
  { id: 'satcom_downlink', name: 'SATCOM', lowHz: 1_525_000_000, highHz: 1_559_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'gnss', name: 'GPS', lowHz: 1_575_000_000, highHz: 1_576_000_000, mode: 'none', confidence: 'high', control: 'fixed', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [1000], filter: 'fixed', owner: 'home' },
  { id: 'satcom_mobile', name: 'SATCOM', lowHz: 1_610_600_000, highHz: 1_626_500_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'am_broadcast', name: 'AM RADIO', lowHz: 530_000, highHz: 1_710_001, mode: 'am', confidence: 'high', control: 'free_tune', rasterOriginHz: 540_000, defaultStepIndex: 3, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_broadcast', owner: 'am' },
  { id: 'ham_160m', name: '160 M HAM', lowHz: 1_800_000, highHz: 2_000_000, mode: 'lsb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'ham_80m', name: '80 M HAM', lowHz: 3_500_000, highHz: 4_000_000, mode: 'lsb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'ham_60m', name: '60 M HAM', lowHz: 5_330_500, highHz: 5_406_500, mode: 'usb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'ham_40m', name: '40 M HAM', lowHz: 7_000_000, highHz: 7_300_000, mode: 'lsb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'ham_30m', name: '30 M HAM', lowHz: 10_100_000, highHz: 10_150_000, mode: 'usb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'ham_20m', name: '20 M HAM', lowHz: 14_000_000, highHz: 14_350_000, mode: 'usb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'ham_17m', name: '17 M HAM', lowHz: 18_068_000, highHz: 18_168_000, mode: 'usb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'ham_15m', name: '15 M HAM', lowHz: 21_000_000, highHz: 21_450_000, mode: 'usb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'ham_12m', name: '12 M HAM', lowHz: 24_890_000, highHz: 24_990_000, mode: 'usb', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [100, 1000, 5000, 10_000], filter: 'cb_ssb', owner: 'home' },
  { id: 'sw_120m', name: 'SHORTWAVE 120 M', lowHz: 2_300_000, highHz: 2_495_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_90m', name: 'SHORTWAVE 90 M', lowHz: 3_200_000, highHz: 3_400_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_60m', name: 'SHORTWAVE 60 M', lowHz: 4_750_000, highHz: 5_060_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_49m', name: 'SHORTWAVE 49 M', lowHz: 5_900_000, highHz: 6_200_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_41m', name: 'SHORTWAVE 41 M', lowHz: 7_300_000, highHz: 7_450_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_31m', name: 'SHORTWAVE 31 M', lowHz: 9_400_000, highHz: 9_900_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_25m', name: 'SHORTWAVE 25 M', lowHz: 11_600_000, highHz: 12_100_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_22m', name: 'SHORTWAVE 22 M', lowHz: 13_570_000, highHz: 13_870_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_19m', name: 'SHORTWAVE 19 M', lowHz: 15_100_000, highHz: 15_800_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_16m', name: 'SHORTWAVE 16 M', lowHz: 17_480_000, highHz: 17_900_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_13m', name: 'SHORTWAVE 13 M', lowHz: 21_450_000, highHz: 21_850_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'sw_11m', name: 'SHORTWAVE 11 M', lowHz: 25_670_000, highHz: 26_100_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [1000, 5000, 9000, 10_000], filter: 'am_shortwave', owner: 'shortwave' },
  { id: 'low_band_vhf', name: 'LOW BAND VHF', lowHz: 30_000_000, highHz: 50_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'nfm', owner: 'home' },
  { id: 'vhf_tv_lo1', name: 'VHF TV', lowHz: 54_000_000, highHz: 72_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000, 6_000_000], filter: 'fixed', owner: 'home' },
  { id: 'vhf_tv_lo2', name: 'VHF TV', lowHz: 76_000_000, highHz: 87_500_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000, 6_000_000], filter: 'fixed', owner: 'home' },
  { id: 'vhf_tv_hi', name: 'VHF TV', lowHz: 174_000_000, highHz: 216_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000, 6_000_000], filter: 'fixed', owner: 'home' },
  { id: 'govt_vhf_a', name: 'GOVT VHF', lowHz: 138_000_000, highHz: 144_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'nfm', owner: 'home' },
  { id: 'govt_vhf_b', name: 'GOVT VHF', lowHz: 148_000_000, highHz: 150_800_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'nfm', owner: 'home' },
  { id: 'land_mobile_vhf_a', name: 'LAND MOBILE', lowHz: 150_800_000, highHz: 152_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'nfm', owner: 'home' },
  { id: 'land_mobile_vhf_b', name: 'LAND MOBILE', lowHz: 152_030_000, highHz: 156_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'nfm', owner: 'home' },
  { id: 'land_mobile_vhf_c', name: 'LAND MOBILE', lowHz: 162_551_000, highHz: 174_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'nfm', owner: 'home' },
  { id: 'mil_air', name: 'MIL AIR', lowHz: 225_000_000, highHz: 400_000_000, mode: 'am', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [25_000, 100_000, 1_000_000], filter: 'airband_am', owner: 'home' },
  { id: 'radiosonde', name: 'RADIOSONDE', lowHz: 400_150_000, highHz: 406_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'fixed', owner: 'home' },
  { id: 'govt_uhf', name: 'GOVT UHF', lowHz: 406_100_000, highHz: 420_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'nfm', owner: 'home' },
  { id: 'land_mobile_uhf_a', name: 'LAND MOBILE', lowHz: 450_000_000, highHz: 462_550_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'nfm', owner: 'home' },
  { id: 'land_mobile_uhf_b', name: 'LAND MOBILE', lowHz: 467_726_000, highHz: 470_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'nfm', owner: 'home' },
  { id: 'uhf_tv_a', name: 'UHF TV', lowHz: 470_000_000, highHz: 608_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000, 6_000_000], filter: 'fixed', owner: 'home' },
  { id: 'uhf_tv_b', name: 'UHF TV', lowHz: 614_000_000, highHz: 698_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000, 6_000_000], filter: 'fixed', owner: 'home' },
  { id: 'band_700', name: '700 MHZ', lowHz: 698_000_000, highHz: 806_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [12_500, 25_000, 100_000, 1_000_000], filter: 'fixed', owner: 'p25' },
  { id: 'band_800_a', name: '800 MHZ', lowHz: 806_000_000, highHz: 824_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [12_500, 25_000, 100_000, 1_000_000], filter: 'fixed', owner: 'p25' },
  { id: 'cell_850_up', name: 'CELLULAR', lowHz: 824_000_000, highHz: 849_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'band_800_b', name: '800 MHZ', lowHz: 851_000_000, highHz: 869_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [12_500, 25_000, 100_000, 1_000_000], filter: 'fixed', owner: 'p25' },
  { id: 'cell_850_dn', name: 'CELLULAR', lowHz: 869_000_000, highHz: 894_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'band_900_a', name: '900 MHZ', lowHz: 894_000_000, highHz: 902_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [12_500, 25_000, 100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'band_900_b', name: '900 MHZ', lowHz: 928_000_001, highHz: 960_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [12_500, 25_000, 100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'aero_nav_a', name: 'AERO NAV', lowHz: 960_000_000, highHz: 977_900_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'aero_nav_b', name: 'AERO NAV', lowHz: 978_100_000, highHz: 1_089_900_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'aero_nav_c', name: 'AERO NAV', lowHz: 1_090_100_000, highHz: 1_215_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'gps_l2', name: 'GPS', lowHz: 1_226_600_000, highHz: 1_228_600_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'ham_23cm', name: '23 CM HAM', lowHz: 1_240_000_000, highHz: 1_300_000_000, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [5000, 12_500, 25_000, 100_000], filter: 'nfm', owner: 'home' },
  { id: 'hydrogen_line', name: 'HYDROGEN LINE', lowHz: 1_420_000_000, highHz: 1_421_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [1000, 10_000, 100_000], filter: 'fixed', owner: 'home' },
  { id: 'glonass', name: 'GLONASS', lowHz: 1_597_000_000, highHz: 1_606_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'weather_sat_l', name: 'WEATHER SAT', lowHz: 1_670_000_000, highHz: 1_710_000_000, mode: 'none', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 0, stepsHz: [100_000, 1_000_000], filter: 'fixed', owner: 'home' },
  { id: 'microwave_general', name: 'L-BAND', lowHz: 1_000_000_000, highHz: 0xffffffff, mode: 'nfm', confidence: 'low', control: 'free_tune', rasterOriginHz: 0, defaultStepIndex: 1, stepsHz: [25_000, 100_000, 1_000_000], filter: 'nfm', owner: 'home', general: true },
];

export function resolveBandProfile(frequencyHz: number): BandProfile {
  const hz = Number.isFinite(frequencyHz) && frequencyHz >= 0 ? Math.floor(frequencyHz) : 0;
  for (const p of US_BAND_PROFILES) {
    if (!p.general && hz >= p.lowHz && hz < p.highHz) return p;
  }
  for (const p of US_BAND_PROFILES) {
    if (p.general && hz >= p.lowHz && hz < p.highHz) return p;
  }
  return US_BAND_PROFILES[US_BAND_PROFILES.length - 1];
}

export function getDefaultStepHz(profile: BandProfile): number {
  return profile.stepsHz[profile.defaultStepIndex] ?? profile.stepsHz[0] ?? 12_500;
}

export function formatKhzLabel(hz: number): string {
  if (!Number.isFinite(hz) || hz <= 0) return 'AUTO';
  if (hz >= 1_000_000 && hz % 1_000_000 === 0) return `${hz / 1_000_000} MHz`;
  if (hz % 1000 === 0) return `${hz / 1000} kHz`;
  return `${(hz / 1000).toFixed(1)} kHz`;
}

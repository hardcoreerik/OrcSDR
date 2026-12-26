// Preview-only AM Broadcast Radio simulator mirroring:
// - apps/orcsdr-tab5/ui/am_dashboard.hpp & am_dashboard.cpp
// - apps/orcsdr-tab5/ui/am_finder.hpp
// - apps/orcsdr-tab5/ui/am_frequency_parse.hpp
// - apps/orcsdr-tab5/ui/receiver_band_plan.hpp
// - apps/orcsdr-tab5/ui/main.cpp (am_dashboard_snapshot / handle_am_dashboard_action)
//
// NOTE: Strictly for AI Studio preview simulation. Never represented as live hardware.

export const AM_MIN_HZ = 520_000;
export const AM_MAX_HZ = 1_710_000;
export const AM_DEFAULT_HZ = 1_000_000;
export const AM_DEFAULT_SPAN_HZ = 480_000;
export const AM_MIN_FILTER_HZ = 3_000;
export const AM_MAX_FILTER_HZ = 30_000;
export const AM_DEFAULT_FILTER_HZ = 10_000;
export const AM_MAX_PRESETS = 160;
export const AM_PRESETS_PER_PAGE = 6;
export const AM_MAX_SCAN_RESULTS = 6;

export const AM_STEP_OPTIONS_HZ = [100, 500, 1_000, 5_000, 9_000, 10_000];
export const AM_RTL_GAIN_STEPS_TENTH_DB = [
  0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254, 280,
  297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496,
];

export interface SimulatedAmStation {
  frequency_hz: number;
  label: string;
  format: string;
  strength_dbfs: number;
  tone_hz: number;
  plan_hz: 10000 | 9000;
}

export const SIMULATED_AM_STATIONS_10KHZ: SimulatedAmStation[] = [
  { frequency_hz: 590_000, label: 'KUGN-SIM', format: 'News / Talk', strength_dbfs: -31.2, tone_hz: 240, plan_hz: 10000 },
  { frequency_hz: 620_000, label: 'KPOJ-SIM', format: 'Sports', strength_dbfs: -27.8, tone_hz: 262, plan_hz: 10000 },
  { frequency_hz: 710_000, label: 'KIRO-SIM', format: 'Regional Talk', strength_dbfs: -22.4, tone_hz: 294, plan_hz: 10000 },
  { frequency_hz: 750_000, label: 'KXTG-SIM', format: 'Regional Sports', strength_dbfs: -35.6, tone_hz: 311, plan_hz: 10000 },
  { frequency_hz: 850_000, label: 'KHHO-SIM', format: 'News', strength_dbfs: -29.4, tone_hz: 220, plan_hz: 10000 },
  { frequency_hz: 1_000_000, label: 'KOMO-SIM', format: 'All News AM', strength_dbfs: -23.8, tone_hz: 277, plan_hz: 10000 },
  { frequency_hz: 1_120_000, label: 'KPNW-SIM', format: 'Clear Channel Talk', strength_dbfs: -20.6, tone_hz: 247, plan_hz: 10000 },
  { frequency_hz: 1_190_000, label: 'KEX-SIM', format: 'Information', strength_dbfs: -33.4, tone_hz: 330, plan_hz: 10000 },
  { frequency_hz: 1_280_000, label: 'KRVM-AM-SIM', format: 'Classic Standards', strength_dbfs: -38.1, tone_hz: 196, plan_hz: 10000 },
  { frequency_hz: 1_360_000, label: 'KKMO-SIM', format: 'Regional Music', strength_dbfs: -26.2, tone_hz: 262, plan_hz: 10000 },
  { frequency_hz: 1_520_000, label: 'KKXA-SIM', format: 'Classic Country', strength_dbfs: -28.9, tone_hz: 233, plan_hz: 10000 },
  { frequency_hz: 1_640_000, label: 'KDZR-SIM', format: 'Expanded Band', strength_dbfs: -40.2, tone_hz: 349, plan_hz: 10000 },
];

export const SIMULATED_AM_STATIONS_9KHZ: SimulatedAmStation[] = [
  { frequency_hz: 540_000, label: 'ITU-540-SIM', format: 'Public Radio', strength_dbfs: -29.1, tone_hz: 220, plan_hz: 9000 },
  { frequency_hz: 639_000, label: 'ITU-639-SIM', format: 'National News', strength_dbfs: -24.5, tone_hz: 262, plan_hz: 9000 },
  { frequency_hz: 729_000, label: 'ITU-729-SIM', format: 'Regional Talk', strength_dbfs: -32.4, tone_hz: 294, plan_hz: 9000 },
  { frequency_hz: 855_000, label: 'ITU-855-SIM', format: 'Culture & Arts', strength_dbfs: -26.8, tone_hz: 247, plan_hz: 9000 },
  { frequency_hz: 999_000, label: 'ITU-999-SIM', format: 'All News MW', strength_dbfs: -22.2, tone_hz: 277, plan_hz: 9000 },
  { frequency_hz: 1_134_000, label: 'ITU-1134-SIM', format: 'International', strength_dbfs: -25.1, tone_hz: 311, plan_hz: 9000 },
  { frequency_hz: 1_296_000, label: 'ITU-1296-SIM', format: 'World Service', strength_dbfs: -30.7, tone_hz: 233, plan_hz: 9000 },
  { frequency_hz: 1_440_000, label: 'ITU-1440-SIM', format: 'Classic Hits', strength_dbfs: -28.0, tone_hz: 330, plan_hz: 9000 },
  { frequency_hz: 1_566_000, label: 'ITU-1566-SIM', format: 'Nighttime MW', strength_dbfs: -36.5, tone_hz: 196, plan_hz: 9000 },
];

export interface AmScanCandidate {
  frequency_hz: number;
  level_dbfs: number;
  selected: boolean;
}

export type AmHardwareProfile = 'hf_tuner_v4' | 'direct_q_v3';

export interface AmPreviewStatePayload {
  frequency_hz: number;
  step_hz: number;
  step_options_hz: number[];
  scan_spacing_hz: 10000 | 9000;
  filter_bandwidth_hz: number;
  span_hz: number;
  presets_hz: number[];
  preset_page: number;
  preset_pages: number;
  presets_per_page: number;
  graphics_enabled: boolean;
  hardware_profile: AmHardwareProfile;
  gain_available: boolean;
  gain_auto: boolean;
  gain_auto_selecting: boolean;
  gain_tenth_db: number;
  gain_steps_tenth_db: number[];
  rtl_agc_available: boolean;
  rtl_agc: boolean;
  clipping_percent: number;
  scan_active: boolean;
  scan_step: number;
  scan_total: number;
  scan_frequency_hz: number;
  scan_results: AmScanCandidate[];
  scan_prompt_active: boolean;
  matched_station: { frequency_hz: number; label: string; format: string } | null;
  simulated_stations: Array<{ frequency_hz: number; label: string; format: string }>;
}

function clamp(v: number, min: number, max: number): number {
  return v < min ? min : v > max ? max : v;
}

// Mirrors apps/orcsdr-tab5/ui/am_dashboard.cpp:166-193 select_scan_candidates()
function selectScanCandidates(
  channels: Array<{ frequency_hz: number; level_dbfs: number }>,
): AmScanCandidate[] {
  if (channels.length === 0) return [];
  const levels = channels.map((c) => c.level_dbfs).sort((a, b) => a - b);
  const median = levels[Math.floor(levels.length / 2)];
  const minLevel = median + 3.0;

  const peaks: AmScanCandidate[] = [];
  for (let i = 0; i < channels.length; i++) {
    const level = channels[i].level_dbfs;
    const prev = i > 0 ? channels[i - 1].level_dbfs : -120;
    const next = i + 1 < channels.length ? channels[i + 1].level_dbfs : -120;
    if (level < minLevel || level < prev + 1.0 || level < next + 1.0) continue;
    peaks.push({
      frequency_hz: channels[i].frequency_hz,
      level_dbfs: Number(level.toFixed(1)),
      selected: true,
    });
  }

  peaks.sort((a, b) => b.level_dbfs - a.level_dbfs);
  const top = peaks.slice(0, AM_MAX_SCAN_RESULTS);
  top.sort((a, b) => a.frequency_hz - b.frequency_hz);
  return top;
}

export class AmPreviewSimulator {
  private frequencyHz = AM_DEFAULT_HZ;
  private stepHz = 1_000; // am_dashboard.cpp:80 default
  private scanSpacingHz: 10000 | 9000 = 10_000;
  private filterBandwidthHz = AM_DEFAULT_FILTER_HZ;
  private spanHz = AM_DEFAULT_SPAN_HZ;
  private presetsHz: number[] = [590_000, 710_000, 1_000_000, 1_120_000, 1_360_000];
  private presetPage = 0;
  private graphicsEnabled = true;

  private hardwareProfile: AmHardwareProfile = 'hf_tuner_v4';
  private gainAuto = true;
  private gainAutoSelecting = false;
  private gainTenthDb = 254;
  private rtlAgc = true;

  private scanActive = false;
  private scanStep = 0;
  private scanTotal = 0;
  private scanFrequencyHz = 530_000;
  private scanChannels: Array<{ frequency_hz: number; level_dbfs: number }> = [];
  private scanResults: AmScanCandidate[] = [];
  private scanPromptActive = false;
  private scanTimer: ReturnType<typeof setInterval> | null = null;

  private readonly onStateSync: (patch: {
    frequency_hz: number;
    step_hz: number;
    filter_bandwidth_hz: number;
    span_hz: number;
  }) => void;

  constructor(
    onStateSync: (patch: {
      frequency_hz: number;
      step_hz: number;
      filter_bandwidth_hz: number;
      span_hz: number;
    }) => void,
  ) {
    this.onStateSync = onStateSync;
  }

  public getFrequencyHz(): number {
    return this.frequencyHz;
  }

  public getStepHz(): number {
    return this.stepHz;
  }

  public getFilterBandwidthHz(): number {
    return this.filterBandwidthHz;
  }

  public getSpanHz(): number {
    return this.spanHz;
  }

  public syncExternalSpan(spanHz: number): void {
    this.spanHz = clamp(spanHz, 60_000, 2_000_000);
  }

  public getActiveStations(): SimulatedAmStation[] {
    return this.scanSpacingHz === 9000
      ? SIMULATED_AM_STATIONS_9KHZ
      : SIMULATED_AM_STATIONS_10KHZ;
  }

  public findMatchedStation(freqHz = this.frequencyHz): SimulatedAmStation | null {
    const stations = this.getActiveStations();
    let best: SimulatedAmStation | null = null;
    let bestDiff = Infinity;
    for (const st of stations) {
      const diff = Math.abs(st.frequency_hz - freqHz);
      if (diff <= 3_500 && diff < bestDiff) {
        best = st;
        bestDiff = diff;
      }
    }
    return best;
  }

  public computeSignalDbfs(nowMs: number): number {
    const t = nowMs / 1000;
    const matched = this.findMatchedStation(this.frequencyHz);
    const manualGainDelta =
      this.hardwareProfile === 'hf_tuner_v4' && !this.gainAuto
        ? (this.gainTenthDb - 254) / 35
        : this.hardwareProfile === 'direct_q_v3' && !this.rtlAgc
          ? -8.5
          : 0;

    // Slight ionospheric fading characteristic of medium-wave AM
    const qsb = 1.4 * Math.sin(t * 0.65) + 0.6 * Math.cos(t * 2.1);

    if (!matched) {
      // Check adjacent-channel splatter
      let nearestDiff = Infinity;
      let nearestLevel = -78;
      for (const st of this.getActiveStations()) {
        const diff = Math.abs(st.frequency_hz - this.frequencyHz);
        if (diff < nearestDiff) {
          nearestDiff = diff;
          nearestLevel = st.strength_dbfs;
        }
      }
      const splatter =
        nearestDiff < 12_000 ? Math.max(0, (1 - nearestDiff / 12_000) * (nearestLevel + 76)) : 0;
      return Number(
        clamp(-76.5 + splatter * 0.45 + manualGainDelta + qsb * 0.7, -89, -15).toFixed(1),
      );
    }

    const detunePenalty = (Math.abs(matched.frequency_hz - this.frequencyHz) / 1000) * 3.8;
    return Number(
      clamp(matched.strength_dbfs - detunePenalty + manualGainDelta + qsb, -88, -12).toFixed(1),
    );
  }

  public computeClippingPercent(): number {
    if (this.hardwareProfile === 'direct_q_v3') return 0;
    if (this.gainAuto) return 0;
    if (this.gainTenthDb <= 420) return 0;
    return Number((((this.gainTenthDb - 420) / 76) * 2.1).toFixed(2));
  }

  public computeSpectrumBins(nowMs: number, binCount: number): Uint8Array {
    const t = nowMs / 1000;
    const center = (binCount - 1) / 2;
    const hzPerBin = this.spanHz / binCount;
    const out = new Uint8Array(binCount);
    const stations = this.getActiveStations();

    const gainOffset =
      this.hardwareProfile === 'hf_tuner_v4' && !this.gainAuto
        ? (this.gainTenthDb - 254) / 750
        : this.hardwareProfile === 'direct_q_v3' && !this.rtlAgc
          ? -0.06
          : 0;

    for (let i = 0; i < binCount; i++) {
      const binFreq = this.frequencyHz + (i - center) * hzPerBin;
      let level =
        0.13 +
        gainOffset * 0.22 +
        0.024 * Math.sin(i * 0.71 + t * 2.4) +
        0.018 * Math.cos(i * 1.5 - t * 4.9) +
        (Math.random() - 0.5) * 0.048;

      for (const st of stations) {
        const diffHz = binFreq - st.frequency_hz;
        if (Math.abs(diffHz) > Math.max(35_000, hzPerBin * 4)) continue;
        const relStrength = clamp((st.strength_dbfs + 66) / 48, 0.22, 0.9);
        const carrierSigma = Math.max(2_200, hzPerBin * 0.65);
        const sidebandSigma = Math.max(6_500, hzPerBin * 1.45);
        const mod = 0.86 + 0.1 * Math.sin(t * 2.2 + st.frequency_hz * 1e-4);
        const carrier = (relStrength * mod + gainOffset * 0.3) * Math.exp(-0.5 * (diffHz / carrierSigma) ** 2);
        const sideband =
          relStrength *
          0.32 *
          (0.55 + 0.45 * Math.sin(t * 7.8 + i * 0.9)) *
          Math.exp(-0.5 * (diffHz / sidebandSigma) ** 2);
        level += carrier + sideband;
      }

      out[i] = Math.round(clamp(level, 0, 1) * 255);
    }

    return out;
  }

  private emitSync(): void {
    this.onStateSync({
      frequency_hz: this.frequencyHz,
      step_hz: this.stepHz,
      filter_bandwidth_hz: this.filterBandwidthHz,
      span_hz: this.spanHz,
    });
  }

  private normalizePresets(): void {
    this.presetsHz.sort((a, b) => a - b);
    const pages = Math.max(1, Math.ceil(this.presetsHz.length / AM_PRESETS_PER_PAGE));
    if (this.presetPage >= pages) {
      this.presetPage = pages - 1;
    }
  }

  private savePresetHz(hz: number): boolean {
    const clamped = clamp(Math.round(hz), AM_MIN_HZ, AM_MAX_HZ);
    const exists = this.presetsHz.some((p) => Math.abs(p - clamped) < 1_000);
    if (exists) return true;
    if (this.presetsHz.length >= AM_MAX_PRESETS) return false;
    this.presetsHz.push(clamped);
    this.normalizePresets();
    return true;
  }

  private stopScan(): void {
    if (this.scanTimer) {
      clearInterval(this.scanTimer);
      this.scanTimer = null;
    }
    this.scanActive = false;
  }

  private buildScanGrid(): number[] {
    const spacing = this.scanSpacingHz;
    const startHz = spacing === 9000 ? 531_000 : 530_000;
    const grid: number[] = [];
    for (let hz = startHz; hz <= AM_MAX_HZ; hz += spacing) {
      grid.push(hz);
    }
    return grid;
  }

  private measureChannelForScan(hz: number): number {
    const stations = this.getActiveStations();
    let level = -76 + (Math.random() - 0.5) * 2.4;
    for (const st of stations) {
      const diff = Math.abs(st.frequency_hz - hz);
      if (diff === 0) {
        level = Math.max(level, st.strength_dbfs + (Math.random() - 0.5) * 1.4);
      } else if (diff <= this.scanSpacingHz) {
        // Adjacent-channel skirt ensures local-prominence logic behaves like real RF
        level = Math.max(level, st.strength_dbfs - 14.5 + (Math.random() - 0.5) * 1.2);
      }
    }
    return Number(clamp(level, -90, -15).toFixed(1));
  }

  private startScan(): void {
    this.stopScan();
    const grid = this.buildScanGrid();
    this.scanActive = true;
    this.scanStep = 0;
    this.scanTotal = grid.length;
    this.scanFrequencyHz = grid[0] ?? 530_000;
    this.scanChannels = [];
    this.scanResults = [];
    this.scanPromptActive = false;

    // Advance multiple channels per tick (~1.8 s total sweep for crisp preview testing)
    const channelsPerTick = 8;
    this.scanTimer = setInterval(() => {
      for (let k = 0; k < channelsPerTick && this.scanStep < grid.length; k++) {
        const hz = grid[this.scanStep];
        this.scanFrequencyHz = hz;
        this.scanChannels.push({
          frequency_hz: hz,
          level_dbfs: this.measureChannelForScan(hz),
        });
        this.scanStep += 1;
      }

      if (this.scanStep >= grid.length) {
        this.stopScan();
        this.scanResults = selectScanCandidates(this.scanChannels);
        this.scanPromptActive = true;
      }
    }, 110);
  }

  public applyCommand(action: string, value?: number | string | boolean): boolean {
    switch (action) {
      case 'tune_hz': {
        if (typeof value !== 'number' || !Number.isFinite(value)) return false;
        this.frequencyHz = clamp(Math.round(value), AM_MIN_HZ, AM_MAX_HZ);
        this.emitSync();
        return true;
      }
      case 'step_down': {
        this.frequencyHz = clamp(this.frequencyHz - this.stepHz, AM_MIN_HZ, AM_MAX_HZ);
        this.emitSync();
        return true;
      }
      case 'step_up': {
        this.frequencyHz = clamp(this.frequencyHz + this.stepHz, AM_MIN_HZ, AM_MAX_HZ);
        this.emitSync();
        return true;
      }
      case 'step_cycle': {
        const idx = AM_STEP_OPTIONS_HZ.indexOf(this.stepHz);
        this.stepHz = AM_STEP_OPTIONS_HZ[(idx + 1) % AM_STEP_OPTIONS_HZ.length];
        this.emitSync();
        return true;
      }
      case 'filter_bandwidth_hz': {
        if (typeof value !== 'number' || !Number.isFinite(value)) return false;
        const rounded = Math.round(value / 1_000) * 1_000;
        this.filterBandwidthHz = clamp(rounded, AM_MIN_FILTER_HZ, AM_MAX_FILTER_HZ);
        this.emitSync();
        return true;
      }
      case 'scan_spacing_toggle': {
        if (this.scanActive) this.stopScan();
        this.scanSpacingHz = this.scanSpacingHz === 10_000 ? 9_000 : 10_000;
        this.scanResults = [];
        this.scanPromptActive = false;
        return true;
      }
      case 'scan_toggle': {
        if (this.scanActive) {
          this.stopScan();
        } else {
          this.startScan();
        }
        return true;
      }
      case 'scan_toggle_candidate': {
        if (typeof value !== 'number' || value < 0 || value >= this.scanResults.length) {
          return false;
        }
        this.scanResults[value].selected = !this.scanResults[value].selected;
        return true;
      }
      case 'scan_save_selected': {
        let savedAny = false;
        for (const item of this.scanResults) {
          if (item.selected) {
            if (this.savePresetHz(item.frequency_hz)) savedAny = true;
          }
        }
        this.scanPromptActive = false;
        return savedAny || this.scanResults.length >= 0;
      }
      case 'scan_discard': {
        this.stopScan();
        this.scanResults = [];
        this.scanPromptActive = false;
        return true;
      }
      case 'scan_prompt_review': {
        this.scanPromptActive = false;
        return true;
      }
      case 'save_preset': {
        this.savePresetHz(this.frequencyHz);
        return true;
      }
      case 'replace_preset': {
        if (typeof value !== 'number' || value < 0 || value >= this.presetsHz.length) {
          return false;
        }
        const duplicateElsewhere = this.presetsHz.some(
          (hz, i) => i !== value && Math.abs(hz - this.frequencyHz) < 1_000,
        );
        if (!duplicateElsewhere) {
          this.presetsHz[value] = this.frequencyHz;
          this.normalizePresets();
        }
        return true;
      }
      case 'delete_preset': {
        if (typeof value !== 'number' || value < 0 || value >= this.presetsHz.length) {
          return false;
        }
        this.presetsHz.splice(value, 1);
        this.normalizePresets();
        return true;
      }
      case 'preset_page_prev': {
        if (this.presetPage > 0) this.presetPage -= 1;
        return true;
      }
      case 'preset_page_next': {
        const pages = Math.max(1, Math.ceil(this.presetsHz.length / AM_PRESETS_PER_PAGE));
        if (this.presetPage + 1 < pages) this.presetPage += 1;
        return true;
      }
      case 'graphics_toggle': {
        this.graphicsEnabled = !this.graphicsEnabled;
        return true;
      }
      case 'gain_auto': {
        this.gainAuto = true;
        this.gainAutoSelecting = true;
        setTimeout(() => {
          this.gainAutoSelecting = false;
          this.gainTenthDb = 254;
        }, 400);
        return true;
      }
      case 'gain_tenth_db': {
        if (typeof value !== 'number' || !Number.isFinite(value)) return false;
        let nearest = AM_RTL_GAIN_STEPS_TENTH_DB[0];
        let bestDiff = Infinity;
        for (const step of AM_RTL_GAIN_STEPS_TENTH_DB) {
          const diff = Math.abs(step - value);
          if (diff < bestDiff) {
            bestDiff = diff;
            nearest = step;
          }
        }
        this.gainAuto = false;
        this.gainAutoSelecting = false;
        this.gainTenthDb = nearest;
        return true;
      }
      case 'rtl_agc_toggle': {
        this.rtlAgc = !this.rtlAgc;
        return true;
      }
      case 'hardware_profile': {
        if (value !== 'hf_tuner_v4' && value !== 'direct_q_v3') return false;
        this.hardwareProfile = value;
        return true;
      }
      default:
        return false;
    }
  }

  public getStatePayload(): AmPreviewStatePayload {
    const pages = Math.max(1, Math.ceil(this.presetsHz.length / AM_PRESETS_PER_PAGE));
    if (this.presetPage >= pages) this.presetPage = pages - 1;
    const matched = this.findMatchedStation(this.frequencyHz);

    return {
      frequency_hz: this.frequencyHz,
      step_hz: this.stepHz,
      step_options_hz: AM_STEP_OPTIONS_HZ,
      scan_spacing_hz: this.scanSpacingHz,
      filter_bandwidth_hz: this.filterBandwidthHz,
      span_hz: this.spanHz,
      presets_hz: [...this.presetsHz],
      preset_page: this.presetPage,
      preset_pages: pages,
      presets_per_page: AM_PRESETS_PER_PAGE,
      graphics_enabled: this.graphicsEnabled,
      hardware_profile: this.hardwareProfile,
      gain_available: this.hardwareProfile === 'hf_tuner_v4',
      gain_auto: this.gainAuto,
      gain_auto_selecting: this.gainAutoSelecting,
      gain_tenth_db: this.gainTenthDb,
      gain_steps_tenth_db: AM_RTL_GAIN_STEPS_TENTH_DB,
      rtl_agc_available: true,
      rtl_agc: this.rtlAgc,
      clipping_percent: this.computeClippingPercent(),
      scan_active: this.scanActive,
      scan_step: this.scanStep,
      scan_total: this.scanTotal,
      scan_frequency_hz: this.scanFrequencyHz,
      scan_results: this.scanResults.map((r) => ({ ...r })),
      scan_prompt_active: this.scanPromptActive,
      matched_station: matched
        ? { frequency_hz: matched.frequency_hz, label: matched.label, format: matched.format }
        : null,
      simulated_stations: this.getActiveStations().map((s) => ({
        frequency_hz: s.frequency_hz,
        label: s.label,
        format: s.format,
      })),
    };
  }
}

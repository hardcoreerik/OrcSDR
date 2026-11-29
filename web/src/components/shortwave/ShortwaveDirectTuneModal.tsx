import React, { useEffect, useState } from 'react';
import { X, Delete, ShieldAlert } from 'lucide-react';
import type { ConnectionMode } from '../../types/orcsdr';

// Mirrors apps/orcsdr-tab5/ui/shortwave_dashboard.cpp:1049-1064,
// apps/orcsdr-tab5/ui/freq_keypad.cpp:63-123, and
// apps/orcsdr-tab5/ui/main.cpp:414,3269 (kRtlNoHfMinHz = 24,000,000 Hz mode boundary).

export const SW_MIN_HZ = 24_000;
export const SW_MAX_HZ = 30_000_000;
export const SW_HW_SAFE_MAX_HZ = 23_999_999; // main.cpp:3269: >= 24 MHz evicts RtlBand::shortwave -> browse

const KEYPAD_KEYS = ['1', '2', '3', '4', '5', '6', '7', '8', '9', '.', '0', '<'] as const;

export function parseShortwaveFrequencyMhz(raw: string): number | null {
  const trimmed = raw.trim();
  if (!trimmed || trimmed === '.') return null;
  if (!/^\d+(\.\d*)?$/.test(trimmed)) return null;
  const mhz = Number(trimmed);
  if (!Number.isFinite(mhz)) return null;
  const hz = Math.round(mhz * 1_000_000);
  if (hz < SW_MIN_HZ || hz > SW_MAX_HZ) return null;
  return hz;
}

export function formatShortwaveFreqMhz(hz: number): string {
  const safe = Math.max(0, Math.round(hz));
  const mhz = Math.floor(safe / 1_000_000);
  const khz = Math.floor((safe % 1_000_000) / 1_000);
  const remHz = safe % 1_000;
  return `${mhz}.${String(khz).padStart(3, '0')}.${String(remHz).padStart(3, '0')}`;
}

interface ShortwaveDirectTuneModalProps {
  open: boolean;
  currentHz: number;
  connectionMode: ConnectionMode;
  onClose: () => void;
  onSubmitHz: (hz: number) => void;
}

export const ShortwaveDirectTuneModal: React.FC<ShortwaveDirectTuneModalProps> = ({
  open,
  currentHz,
  connectionMode,
  onClose,
  onSubmitHz,
}) => {
  const [entry, setEntry] = useState('');
  const [error, setError] = useState('');

  useEffect(() => {
    if (open) {
      setEntry('');
      setError('');
    }
  }, [open]);

  const handleKeyPress = (key: string) => {
    setError('');
    if (key === '<') {
      setEntry((prev) => prev.slice(0, -1));
      return;
    }
    if (key === '.' && entry.includes('.')) return;
    if (entry.length >= 9) return;
    setEntry((prev) => prev + key);
  };

  const handleSubmit = () => {
    const hz = parseShortwaveFrequencyMhz(entry);
    if (hz === null) {
      setError('Enter a valid shortwave frequency between 0.024 and 30.000 MHz');
      return;
    }
    if (connectionMode === 'hardware' && hz > SW_HW_SAFE_MAX_HZ) {
      setError(
        'Blocked on real hardware: POST /api/action tune>=24.000 MHz evicts RtlBand::shortwave into Browse (main.cpp:3269). Enter 0.024 – 23.999 MHz.',
      );
      return;
    }
    onSubmitHz(hz);
    onClose();
  };

  useEffect(() => {
    if (!open) return;
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === 'Escape') {
        onClose();
      } else if (e.key === 'Enter') {
        e.preventDefault();
        handleSubmit();
      } else if (e.key === 'Backspace') {
        e.preventDefault();
        handleKeyPress('<');
      } else if (/^[0-9.]$/.test(e.key)) {
        e.preventDefault();
        handleKeyPress(e.key);
      }
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  });

  if (!open) return null;

  const isHardware = connectionMode === 'hardware';

  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-black/80 p-4"
      role="dialog"
      aria-modal="true"
      aria-label="Enter Shortwave Frequency"
    >
      <div className="w-full max-w-sm rounded-lg border border-[#29cfff] bg-[#070c12] p-5 shadow-2xl">
        {/* Title bar matching shortwave_dashboard.cpp:1051 & freq_keypad.cpp:68-74 */}
        <div className="flex items-center justify-between gap-3 pb-3 border-b border-[#29cfff]/25">
          <div>
            <h2 className="orc-display text-sm sm:text-base font-bold tracking-wider text-[#29cfff]">
              ENTER SHORTWAVE FREQUENCY
            </h2>
            <p className="text-xs text-[#8c8e8c] orc-tabular">
              Current: {formatShortwaveFreqMhz(currentHz)} MHz · Range:{' '}
              {isHardware ? '0.024 – 23.999 MHz (HW-safe)' : '0.024 – 30.000 MHz'}
            </p>
          </div>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[40px] min-w-[40px] inline-flex items-center justify-center rounded border border-[#29cfff]/35 text-[#8c8e8c] hover:text-white hover:border-[#29cfff]"
            aria-label="Close shortwave direct tune keypad"
          >
            <X className="w-4 h-4" />
          </button>
        </div>

        {isHardware && (
          <div className="mt-3 flex items-start gap-2 rounded border border-[#ff9a2e]/40 bg-[#ff9a2e]/10 px-2.5 py-2 text-[11px] text-[#ffd09b]">
            <ShieldAlert className="w-4 h-4 shrink-0 text-[#ff9a2e] mt-0.5" />
            <span>
              Mode-safe guard: Tab5 <code className="text-white">tune=&lt;hz&gt;</code> stays in
              Shortwave below 24.000 MHz (and resets demod to AUTO). Tuning ≥ 24.000 MHz is
              blocked to avoid leaving Shortwave.
            </span>
          </div>
        )}

        {/* Entry display box */}
        <div className="mt-4 mb-3 flex items-baseline justify-between rounded bg-[#03060a] border border-[#29cfff]/50 px-4 py-3">
          <span
            className={`text-2xl sm:text-3xl font-bold orc-tabular ${
              entry ? 'text-white' : 'text-[#8c8e8c]'
            }`}
          >
            {entry || '0.024 - 30.000'}
          </span>
          <span className="text-sm font-semibold orc-tabular text-[#6bff42]">MHz</span>
        </div>

        {error && (
          <p className="mb-3 text-xs text-[#ff9a2e] orc-tabular" role="alert">
            {error}
          </p>
        )}

        {/* 3x4 keypad grid matching freq_keypad.cpp */}
        <div className="grid grid-cols-3 gap-2">
          {KEYPAD_KEYS.map((k) => (
            <button
              key={k}
              type="button"
              onClick={() => handleKeyPress(k)}
              aria-label={k === '<' ? 'Backspace' : `Key ${k}`}
              className="min-h-[48px] inline-flex items-center justify-center rounded border border-[#29cfff]/30 bg-[#0d1622] text-base font-semibold orc-tabular text-white hover:border-[#29cfff] hover:bg-[#132234] active:scale-[0.98] transition"
            >
              {k === '<' ? <Delete className="w-4 h-4 text-[#29cfff]" /> : k}
            </button>
          ))}
        </div>

        {/* Bottom CANCEL (red) + TUNE (green filled, black text) */}
        <div className="mt-3 grid grid-cols-2 gap-2.5">
          <button
            type="button"
            onClick={onClose}
            className="min-h-[46px] rounded border border-[#ff3b3b]/80 bg-[#230b0b] text-sm font-bold tracking-wide text-[#ff5a5a] hover:bg-[#321010] transition"
          >
            CANCEL
          </button>
          <button
            type="button"
            onClick={handleSubmit}
            className="min-h-[46px] rounded border border-[#6bff42] bg-[#6bff42] text-sm font-bold tracking-wide text-[#04070c] hover:bg-[#82ff60] transition"
          >
            TUNE
          </button>
        </div>
      </div>
    </div>
  );
};

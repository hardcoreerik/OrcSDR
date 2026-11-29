import React, { useEffect, useState } from 'react';
import { X, Delete } from 'lucide-react';

// Mirrors apps/orcsdr-tab5/ui/freq_keypad.cpp (63-123) and
// apps/orcsdr-tab5/ui/am_frequency_parse.hpp (parse_frequency_khz: 520..1710 kHz).

const AM_MIN_KHZ = 520;
const AM_MAX_KHZ = 1710;

// Exact 3x4 keypad layout from freq_keypad.cpp:95-115
const KEYPAD_KEYS = ['1', '2', '3', '4', '5', '6', '7', '8', '9', '.', '0', '<'] as const;

export function parseAmFrequencyKhz(raw: string): number | null {
  const trimmed = raw.trim();
  if (!trimmed || trimmed === '.') return null;
  if (!/^\d+(\.\d*)?$/.test(trimmed)) return null;
  const khz = Number(trimmed);
  if (!Number.isFinite(khz) || khz < AM_MIN_KHZ || khz > AM_MAX_KHZ) return null;
  return Math.round(khz * 1_000);
}

interface AmDirectTuneModalProps {
  open: boolean;
  currentHz: number;
  onClose: () => void;
  onSubmitHz: (hz: number) => void;
}

export const AmDirectTuneModal: React.FC<AmDirectTuneModalProps> = ({
  open,
  currentHz,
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
    if (entry.length >= 7) return;
    setEntry((prev) => prev + key);
  };

  const handleSubmit = () => {
    const hz = parseAmFrequencyKhz(entry);
    if (hz === null) {
      setError('Enter a valid AM frequency between 520 and 1710 kHz');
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

  const currentKhzLabel =
    currentHz % 1000 === 0
      ? String(Math.round(currentHz / 1000))
      : (currentHz / 1000).toFixed(1);

  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-black/80 p-4"
      role="dialog"
      aria-modal="true"
      aria-label="Enter AM Frequency"
    >
      <div className="w-full max-w-sm rounded-lg border border-[#29cfff] bg-[#080d14] p-5 shadow-2xl">
        {/* Title bar matching freq_keypad.cpp:68-74 */}
        <div className="flex items-center justify-between gap-3 pb-3 border-b border-[#29cfff]/25">
          <div>
            <h2 className="orc-display text-base font-bold tracking-wider text-[#29cfff]">
              ENTER AM FREQUENCY
            </h2>
            <p className="text-xs text-[#8fa6b8] orc-tabular">
              Current: {currentKhzLabel} kHz · Band: 520 – 1710 kHz
            </p>
          </div>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[40px] min-w-[40px] inline-flex items-center justify-center rounded border border-[#29cfff]/35 text-[#8fa6b8] hover:text-white hover:border-[#29cfff]"
            aria-label="Close AM direct tune keypad"
          >
            <X className="w-4 h-4" />
          </button>
        </div>

        {/* Display box matching freq_keypad.cpp:76-92 */}
        <div className="mt-4 mb-3 flex items-baseline justify-between rounded bg-[#03060a] border border-[#29cfff]/50 px-4 py-3">
          <span
            className={`text-2xl sm:text-3xl font-bold orc-tabular ${
              entry ? 'text-white' : 'text-[#8c8e8c]'
            }`}
          >
            {entry || '520 - 1710'}
          </span>
          <span className="text-sm font-semibold orc-tabular text-[#6bff42]">kHz</span>
        </div>

        {error && (
          <p className="mb-3 text-xs text-[#ff9a2e] orc-tabular" role="alert">
            {error}
          </p>
        )}

        {/* 3x4 keypad grid */}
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

        {/* Bottom CANCEL (red) + TUNE (green filled, black text) matching freq_keypad.cpp:117-123 */}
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

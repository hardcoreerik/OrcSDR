import React, { useEffect, useState } from 'react';
import { X } from 'lucide-react';

export const SSTV_MIN_HZ = 100_000;
export const SSTV_MAX_HZ = 1_700_000_000;

/**
 * Exact mirror of apps/orcsdr-tab5/ui/sstv_tune.cpp::parse_entry:
 * - Decimal point OR fewer than 5 whole digits -> MHz
 * - 5 or more whole digits with no decimal point -> kHz
 * - Valid range: 0.100 MHz (100 kHz) to 1700.000 MHz
 */
export function parseSstvFrequencyEntry(raw: string): number | null {
  const s = raw.trim();
  if (!s) return null;
  if (!/^[0-9.]+$/.test(s)) return null;
  const dotIdx = s.indexOf('.');
  if (dotIdx !== -1 && s.indexOf('.', dotIdx + 1) !== -1) return null;
  const val = Number(s);
  if (!Number.isFinite(val) || val <= 0) return null;

  const hz =
    dotIdx !== -1 || s.length < 5
      ? Math.round(val * 1_000_000)
      : Math.round(val * 1_000);

  if (!Number.isSafeInteger(hz) || hz < SSTV_MIN_HZ || hz > SSTV_MAX_HZ) {
    return null;
  }
  return hz;
}

interface SstvFreqKeypadModalProps {
  open: boolean;
  currentHz: number;
  disabled?: boolean;
  onClose: () => void;
  onConfirmHz: (hz: number) => void;
}

const KEYS = ['1', '2', '3', '4', '5', '6', '7', '8', '9', '.', '0', '<'] as const;

export const SstvFreqKeypadModal: React.FC<SstvFreqKeypadModalProps> = ({
  open,
  currentHz,
  disabled = false,
  onClose,
  onConfirmHz,
}) => {
  const [entry, setEntry] = useState('');

  useEffect(() => {
    if (open) {
      setEntry('');
    }
  }, [open]);

  const parsedHz = parseSstvFrequencyEntry(entry);

  useEffect(() => {
    if (!open) return;
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === 'Escape') {
        e.preventDefault();
        onClose();
        return;
      }
      if (e.key === 'Enter') {
        e.preventDefault();
        const hz = parseSstvFrequencyEntry(entry);
        if (hz !== null && !disabled) {
          onConfirmHz(hz);
          onClose();
        }
        return;
      }
      if (e.key === 'Backspace') {
        e.preventDefault();
        setEntry((prev) => prev.slice(0, -1));
        return;
      }
      if (/^[0-9]$/.test(e.key)) {
        e.preventDefault();
        setEntry((prev) => (prev.length < 12 ? prev + e.key : prev));
        return;
      }
      if (e.key === '.') {
        e.preventDefault();
        setEntry((prev) => (prev.includes('.') || prev.length >= 12 ? prev : prev + '.'));
      }
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [open, entry, disabled, onClose, onConfirmHz]);

  if (!open) return null;

  const handleKey = (k: (typeof KEYS)[number]) => {
    if (k === '<') {
      setEntry((prev) => prev.slice(0, -1));
      return;
    }
    if (k === '.') {
      setEntry((prev) => (prev.includes('.') || prev.length >= 12 ? prev : prev + '.'));
      return;
    }
    setEntry((prev) => (prev.length < 12 ? prev + k : prev));
  };

  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-black/80 p-4 backdrop-blur-[2px]"
      role="dialog"
      aria-modal="true"
      aria-label="Enter SSTV Frequency"
    >
      <div className="w-full max-w-sm border border-[#2ccfff]/50 bg-black shadow-2xl">
        {/* Header mirroring sstv_dashboard.cpp:1008 */}
        <div className="flex items-center justify-between border-b border-[#00bfff]/55 bg-black px-4 py-3">
          <div>
            <h2 className="font-mono text-sm font-bold tracking-wider text-white">
              ENTER SSTV FREQUENCY
            </h2>
            <p className="font-mono text-[11px] text-[#8c8e8c]">
              0.100 - 1700 MHz · MHz or 5+ digit kHz
            </p>
          </div>
          <button
            type="button"
            onClick={onClose}
            aria-label="Close keypad"
            className="flex h-9 w-9 items-center justify-center border border-[#00bfff]/55 bg-[#0b1018] text-[#8c8e8c] hover:border-[#2ccfff] hover:text-white"
          >
            <X className="h-4 w-4" />
          </button>
        </div>

        <div className="space-y-3 p-4">
          {/* Numeric readout */}
          <div className="border border-[#00bfff]/55 bg-black px-3 py-2.5">
            <div className="flex items-baseline justify-between gap-2">
              <span className="font-mono text-2xl font-bold tabular-nums tracking-tight text-[#2ccfff]">
                {entry || (currentHz / 1_000_000).toFixed(5)}
              </span>
              <span className="font-mono text-xs text-[#8c8e8c]">
                {entry ? (entry.includes('.') || entry.length < 5 ? 'MHz' : 'kHz') : 'CURRENT'}
              </span>
            </div>
            <div className="mt-1 flex items-center justify-between font-mono text-[11px] tabular-nums">
              <span className={parsedHz !== null ? 'text-[#6bff42]' : entry ? 'text-[#ffa400]' : 'text-[#8c8e8c]'}>
                {parsedHz !== null
                  ? `= ${(parsedHz / 1_000_000).toFixed(5)} MHz`
                  : entry
                    ? 'OUT OF RANGE (0.100 - 1700 MHz)'
                    : 'e.g. 14.23, 14230, or 145.8'}
              </span>
              {entry && (
                <button
                  type="button"
                  onClick={() => setEntry('')}
                  className="text-[#8c8e8c] underline hover:text-white"
                >
                  CLEAR
                </button>
              )}
            </div>
          </div>

          {/* 3x4 Keypad */}
          <div className="grid grid-cols-3 gap-2">
            {KEYS.map((k) => (
              <button
                key={k}
                type="button"
                onClick={() => handleKey(k)}
                className="flex h-12 items-center justify-center border border-[#00bfff]/55 bg-[#0e151f] font-mono text-lg font-bold text-white transition-colors hover:border-[#2ccfff] hover:bg-[#142030] active:bg-[#1a2b40]"
              >
                {k === '<' ? '⌫' : k}
              </button>
            ))}
          </div>

          {/* Action row */}
          <div className="grid grid-cols-2 gap-2 pt-1">
            <button
              type="button"
              onClick={onClose}
              className="h-11 border border-[#00bfff]/55 bg-black font-mono text-xs font-bold tracking-wider text-[#8c8e8c] hover:border-white hover:text-white"
            >
              CANCEL
            </button>
            <button
              type="button"
              disabled={parsedHz === null || disabled}
              onClick={() => {
                if (parsedHz !== null && !disabled) {
                  onConfirmHz(parsedHz);
                  onClose();
                }
              }}
              className="h-11 border border-[#6bff42]/60 bg-[#0b4416] font-mono text-xs font-bold tracking-wider text-[#6bff42] hover:bg-[#16382c] disabled:cursor-not-allowed disabled:border-[#00bfff]/55 disabled:bg-[#0b1018] disabled:text-[#555c66]"
            >
              TUNE
            </button>
          </div>
        </div>
      </div>
    </div>
  );
};

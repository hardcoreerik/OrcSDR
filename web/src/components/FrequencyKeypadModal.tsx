import React, { useEffect, useState } from 'react';
import { X, Delete } from 'lucide-react';

interface FrequencyKeypadModalProps {
  open: boolean;
  title: string;
  minMhz: number;
  maxMhz: number;
  initialMhz?: number;
  onClose: () => void;
  onSubmitHz: (hz: number) => void;
}

const KEYS = ['7', '8', '9', '4', '5', '6', '1', '2', '3', '.', '0', 'CLR'];

export const FrequencyKeypadModal: React.FC<FrequencyKeypadModalProps> = ({
  open,
  title,
  minMhz,
  maxMhz,
  initialMhz,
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

  const appendChar = (ch: string) => {
    setError('');
    if (ch === 'CLR') {
      setEntry('');
      return;
    }
    if (ch === '.' && entry.includes('.')) return;
    if (entry.length >= 9) return;
    setEntry((prev) => prev + ch);
  };

  const backspace = () => {
    setError('');
    setEntry((prev) => prev.slice(0, -1));
  };

  const submit = () => {
    const val = Number(entry);
    if (!entry || !Number.isFinite(val)) {
      setError('Enter a valid frequency in MHz');
      return;
    }
    if (val < minMhz || val > maxMhz) {
      setError(`Range: ${minMhz.toFixed(1)} – ${maxMhz.toFixed(1)} MHz`);
      return;
    }
    onSubmitHz(Math.round(val * 1_000_000));
    onClose();
  };

  useEffect(() => {
    if (!open) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.key === 'Escape') {
        onClose();
      } else if (e.key === 'Enter') {
        e.preventDefault();
        submit();
      } else if (e.key === 'Backspace') {
        e.preventDefault();
        backspace();
      } else if (/^[0-9.]$/.test(e.key)) {
        e.preventDefault();
        appendChar(e.key);
      }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  });

  if (!open) return null;

  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-black/75 p-4"
      role="dialog"
      aria-modal="true"
      aria-label={title}
    >
      <div className="orc-panel w-full max-w-sm rounded-lg p-5 shadow-2xl">
        <div className="flex items-center justify-between gap-3 pb-3 border-b border-[#00bcff]/20">
          <div>
            <h2 className="orc-display text-base font-semibold tracking-wider text-[#e8eef4]">
              {title}
            </h2>
            <p className="text-xs text-[#8fa6b8] orc-tabular">
              {minMhz.toFixed(1)} – {maxMhz.toFixed(1)} MHz
            </p>
          </div>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[40px] min-w-[40px] inline-flex items-center justify-center rounded border border-[#00bcff]/30 text-[#8fa6b8] hover:text-white hover:border-[#00bcff]"
            aria-label="Close keypad"
          >
            <X className="w-4 h-4" />
          </button>
        </div>

        {/* Display readout */}
        <div className="mt-4 mb-3 flex items-baseline justify-between rounded bg-[#03070b] border border-[#00bcff]/35 px-4 py-3">
          <span className="text-2xl sm:text-3xl font-bold orc-tabular text-white">
            {entry || (initialMhz ? initialMhz.toFixed(1) : '—')}
          </span>
          <span className="text-sm font-semibold orc-tabular text-[#6bff00]">MHz</span>
        </div>

        {error && (
          <p className="mb-3 text-xs text-[#ff9a2e] orc-tabular" role="alert">
            {error}
          </p>
        )}

        <div className="grid grid-cols-3 gap-2">
          {KEYS.map((k) => (
            <button
              key={k}
              type="button"
              onClick={() => appendChar(k)}
              className="min-h-[48px] rounded border border-[#00bcff]/25 bg-[#0b1622] text-base font-semibold orc-tabular text-[#e8eef4] hover:border-[#00bcff] hover:bg-[#102235] active:scale-[0.98] transition"
            >
              {k}
            </button>
          ))}
        </div>

        <div className="mt-2 grid grid-cols-3 gap-2">
          <button
            type="button"
            onClick={backspace}
            className="min-h-[46px] inline-flex items-center justify-center gap-1.5 rounded border border-[#00bcff]/25 bg-[#0b1622] text-sm font-medium text-[#e8eef4] hover:border-[#00bcff]"
          >
            <Delete className="w-4 h-4" />
            <span>Del</span>
          </button>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[46px] rounded border border-[#00bcff]/25 bg-[#0b1622] text-sm font-medium text-[#8fa6b8] hover:text-white"
          >
            Cancel
          </button>
          <button
            type="button"
            onClick={submit}
            className="min-h-[46px] rounded border border-[#6bff00]/70 bg-[#0d2712] text-sm font-semibold text-[#6bff00] hover:bg-[#13381a]"
          >
            Tune
          </button>
        </div>
      </div>
    </div>
  );
};

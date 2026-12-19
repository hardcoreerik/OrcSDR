import React, { useEffect, useState } from 'react';

export type AdsbCoordAxis = 'lat' | 'lon';

/**
 * Parses and validates an ADS-B receiver coordinate string matching
 * apps/orcsdr-tab5/ui/adsb_dashboard.cpp:940-949.
 * Latitude must be within [-90, 90], Longitude within [-180, 180].
 */
export function parseAdsbCoordinate(raw: string, axis: AdsbCoordAxis): number | null {
  const trimmed = raw.trim();
  if (!trimmed || trimmed === '-' || trimmed === '.' || trimmed === '-.') {
    return null;
  }
  if (!/^-?\d+(\.\d*)?$/.test(trimmed) && !/^-?\.\d+$/.test(trimmed)) {
    return null;
  }
  const value = Number(trimmed);
  if (!Number.isFinite(value)) return null;
  const limit = axis === 'lat' ? 90 : 180;
  if (value < -limit || value > limit) return null;
  return Number(value.toFixed(7));
}

interface AdsbCoordinateKeypadModalProps {
  axis: AdsbCoordAxis;
  initialValue: number | null;
  onSave: (value: number) => void;
  onCancel: () => void;
}

const KEY_ROWS: string[][] = [
  ['1', '2', '3'],
  ['4', '5', '6'],
  ['7', '8', '9'],
  ['+/-', '0', '.'],
];

export const AdsbCoordinateKeypadModal: React.FC<AdsbCoordinateKeypadModalProps> = ({
  axis,
  initialValue,
  onSave,
  onCancel,
}) => {
  const [text, setText] = useState<string>(() =>
    initialValue !== null && Number.isFinite(initialValue) ? initialValue.toFixed(4) : '',
  );
  const [error, setError] = useState<string | null>(null);

  const title = axis === 'lat' ? 'EDIT LATITUDE' : 'EDIT LONGITUDE';
  const rangeHint = axis === 'lat' ? '-90.0000 to +90.0000 deg' : '-180.0000 to +180.0000 deg';

  const handleKey = (key: string) => {
    setError(null);
    if (key === '<') {
      setText((prev) => prev.slice(0, -1));
      return;
    }
    if (key === '+/-') {
      setText((prev) => {
        if (prev.startsWith('-')) return prev.slice(1);
        return `-${prev}`;
      });
      return;
    }
    if (key === '.') {
      setText((prev) => {
        if (prev.includes('.')) return prev;
        if (prev === '' || prev === '-') return `${prev}0.`;
        return `${prev}.`;
      });
      return;
    }
    if (/^\d$/.test(key)) {
      setText((prev) => {
        if (prev.length >= 12) return prev;
        return `${prev}${key}`;
      });
    }
  };

  const handleSave = () => {
    const parsed = parseAdsbCoordinate(text, axis);
    if (parsed === null) {
      setError(`Enter a valid ${axis === 'lat' ? 'latitude' : 'longitude'} (${rangeHint})`);
      return;
    }
    onSave(parsed);
  };

  useEffect(() => {
    const onKeyDown = (ev: KeyboardEvent) => {
      if (ev.key === 'Escape') {
        ev.preventDefault();
        onCancel();
      } else if (ev.key === 'Enter') {
        ev.preventDefault();
        const parsed = parseAdsbCoordinate(text, axis);
        if (parsed !== null) {
          onSave(parsed);
        } else {
          setError(`Enter a valid ${axis === 'lat' ? 'latitude' : 'longitude'} (${rangeHint})`);
        }
      } else if (ev.key === 'Backspace') {
        ev.preventDefault();
        setError(null);
        setText((prev) => prev.slice(0, -1));
      } else if (ev.key === '-') {
        ev.preventDefault();
        setError(null);
        setText((prev) => (prev.startsWith('-') ? prev.slice(1) : `-${prev}`));
      } else if (ev.key === '.') {
        ev.preventDefault();
        setError(null);
        setText((prev) =>
          prev.includes('.') ? prev : prev === '' || prev === '-' ? `${prev}0.` : `${prev}.`,
        );
      } else if (/^\d$/.test(ev.key)) {
        ev.preventDefault();
        setError(null);
        setText((prev) => (prev.length >= 12 ? prev : `${prev}${ev.key}`));
      }
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [axis, onCancel, onSave, rangeHint, text]);

  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-black/80 p-4"
      role="dialog"
      aria-modal="true"
      aria-label={title}
    >
      <div className="w-full max-w-sm border border-[#00bfff]/55 bg-black p-4 text-white shadow-2xl">
        <div className="flex items-baseline justify-between border-b border-[#00bfff]/55 pb-2">
          <h2 className="text-sm font-semibold tracking-wider text-[#009eff]">{title}</h2>
          <span className="font-mono text-[11px] text-[#9c9e9c]">{rangeHint}</span>
        </div>

        {/* Numeric readout box matching adsb_dashboard.cpp:795 */}
        <div className="mt-3 flex items-center justify-between border border-[#00bfff]/55 bg-black px-3 py-2.5">
          <span className="font-mono text-2xl font-semibold tracking-tight text-[#6bff42] orc-tabular">
            {text === '' ? '0.0000' : text}
          </span>
          <button
            type="button"
            onClick={() => handleKey('<')}
            aria-label="Backspace"
            className="min-h-[38px] min-w-[48px] border border-[#00bfff]/55 bg-black px-3 font-mono text-sm font-semibold text-white hover:border-[#009eff] hover:text-[#009eff]"
          >
            &lt;
          </button>
        </div>

        {error ? (
          <p className="mt-2 font-mono text-xs text-[#ff9a2e]">{error}</p>
        ) : (
          <p className="mt-2 font-mono text-[11px] text-[#9c9e9c]">
            Preview simulation input · Serial command on Tab5: RTL_ADSB_LOCATION &lt;lat&gt; &lt;lon&gt;
          </p>
        )}

        {/* 4x3 keypad matching adsb_dashboard.cpp:912-938 */}
        <div className="mt-3 grid grid-cols-3 gap-2">
          {KEY_ROWS.flat().map((key) => (
            <button
              key={key}
              type="button"
              onClick={() => handleKey(key)}
              className="min-h-[48px] border border-[#00bfff]/55 bg-black font-mono text-lg font-semibold text-white transition-colors hover:border-[#009eff] hover:bg-[#102030] active:bg-[#162b40]"
            >
              {key}
            </button>
          ))}
        </div>

        {/* Bottom CANCEL / SAVE row matching adsb_dashboard.cpp:940-949 */}
        <div className="mt-3 grid grid-cols-2 gap-2">
          <button
            type="button"
            onClick={onCancel}
            className="min-h-[46px] border border-[#00bfff]/55 bg-black font-mono text-sm font-semibold tracking-wider text-[#9c9e9c] hover:border-[#9c9e9c] hover:text-white"
          >
            CANCEL
          </button>
          <button
            type="button"
            onClick={handleSave}
            className="min-h-[46px] border border-[#009eff] bg-[#081d2e] font-mono text-sm font-semibold tracking-wider text-[#009eff] hover:bg-[#0e2e47]"
          >
            SAVE
          </button>
        </div>
      </div>
    </div>
  );
};

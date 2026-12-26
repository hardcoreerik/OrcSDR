import React, { useEffect, useState } from 'react';
import { X, ArrowLeft, ArrowRight, Check } from 'lucide-react';

// Mirrors the 2-step keyboard editor modals in apps/orcsdr-tab5/ui/shortwave_dashboard.cpp:736-775,
// shortwave_dashboard_state.hpp:9-16, and shortwave_library_actions.cpp:104-175:
//   - Memory Save / Edit: Step 1 "MEMORY LABEL" -> Step 2 "MEMORY NOTES"
//   - Logbook Save / Edit: Step 1 "ANTENNA USED" -> Step 2 "RECEPTION NOTES"

export type ShortwaveEditorKind = 'memory_save' | 'memory_edit' | 'log_save' | 'log_edit';

const ANTENNA_QUICK_PICKS = [
  'MLA-30+ Active Loop',
  '20m Random Wire + 9:1 Unun',
  'Telescopic Whip',
  '40m End-Fed Half-Wave',
  'Not recorded',
];

interface ShortwaveTextEditorModalProps {
  open: boolean;
  kind: ShortwaveEditorKind;
  subtitle: string;
  initialPrimary: string;
  initialNotes: string;
  onClose: () => void;
  onConfirm: (primary: string, notes: string) => void;
}

export const ShortwaveTextEditorModal: React.FC<ShortwaveTextEditorModalProps> = ({
  open,
  kind,
  subtitle,
  initialPrimary,
  initialNotes,
  onClose,
  onConfirm,
}) => {
  const [step, setStep] = useState<1 | 2>(1);
  const [primary, setPrimary] = useState(initialPrimary);
  const [notes, setNotes] = useState(initialNotes);

  useEffect(() => {
    if (open) {
      setStep(1);
      setPrimary(initialPrimary);
      setNotes(initialNotes);
    }
  }, [open, initialPrimary, initialNotes, kind]);

  useEffect(() => {
    if (!open) return;
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === 'Escape') {
        onClose();
      }
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [open, onClose]);

  if (!open) return null;

  const isMemory = kind === 'memory_save' || kind === 'memory_edit';
  const step1Title = isMemory ? 'MEMORY LABEL' : 'ANTENNA USED';
  const step2Title = isMemory ? 'MEMORY NOTES' : 'RECEPTION NOTES';
  const primaryMax = 63;
  const notesMax = isMemory ? 159 : 239;

  const handleSave = () => {
    onConfirm(primary.trim(), notes.trim());
    onClose();
  };

  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-black/80 p-4"
      role="dialog"
      aria-modal="true"
      aria-label={step === 1 ? step1Title : step2Title}
    >
      <div className="w-full max-w-md rounded-lg border border-[#29cfff] bg-black p-5 shadow-2xl">
        {/* Header */}
        <div className="flex items-start justify-between gap-3 pb-3 border-b border-[#00bfff]/55">
          <div>
            <div className="flex items-center gap-2 text-[11px] font-semibold tracking-wider text-[#6bff42] uppercase">
              <span>STEP {step} OF 2</span>
              <span className="text-[#8c8e8c]">·</span>
              <span className="text-[#8c8e8c]">
                {kind === 'memory_save'
                  ? 'SAVE MEMORY'
                  : kind === 'memory_edit'
                    ? 'EDIT MEMORY'
                    : kind === 'log_save'
                      ? 'LOG RECEPTION'
                      : 'EDIT LOG ENTRY'}
              </span>
            </div>
            <h2 className="mt-0.5 orc-display text-base font-bold tracking-wider text-[#29cfff]">
              {step === 1 ? step1Title : step2Title}
            </h2>
            <p className="text-xs text-[#8c8e8c] orc-tabular mt-0.5">{subtitle}</p>
          </div>
          <button
            type="button"
            onClick={onClose}
            className="min-h-[38px] min-w-[38px] inline-flex items-center justify-center rounded border border-[#29cfff]/35 text-[#8c8e8c] hover:text-white hover:border-[#29cfff]"
            aria-label="Close editor modal"
          >
            <X className="w-4 h-4" />
          </button>
        </div>

        {/* Step switcher matching 2-stage Tab5 flow */}
        <div className="mt-3 grid grid-cols-2 gap-2">
          <button
            type="button"
            onClick={() => setStep(1)}
            className={`min-h-[34px] rounded border text-xs font-bold tracking-wide transition ${
              step === 1
                ? 'border-[#29cfff] bg-[#062738] text-[#29cfff]'
                : 'border-[#00bfff]/55 bg-[#0b121b] text-[#8c8e8c] hover:text-white'
            }`}
          >
            1. {step1Title}
          </button>
          <button
            type="button"
            onClick={() => setStep(2)}
            className={`min-h-[34px] rounded border text-xs font-bold tracking-wide transition ${
              step === 2
                ? 'border-[#29cfff] bg-[#062738] text-[#29cfff]'
                : 'border-[#00bfff]/55 bg-[#0b121b] text-[#8c8e8c] hover:text-white'
            }`}
          >
            2. {step2Title}
          </button>
        </div>

        {/* Active step input */}
        {step === 1 ? (
          <div className="mt-4">
            <label className="block text-xs font-semibold text-[#cde7f5] mb-1.5">
              {isMemory
                ? 'Station name or signal label (leave blank for "Unlabeled signal")'
                : 'Antenna used for this reception (defaults to "Not recorded")'}
            </label>
            <input
              type="text"
              value={primary}
              maxLength={primaryMax}
              autoFocus
              onChange={(e) => setPrimary(e.target.value)}
              onKeyDown={(e) => {
                if (e.key === 'Enter') {
                  e.preventDefault();
                  setStep(2);
                }
              }}
              placeholder={
                isMemory ? 'e.g. WWV 10 MHz, 40m Evening Net' : 'e.g. MLA-30+ Active Loop'
              }
              className="w-full rounded border border-[#29cfff]/50 bg-[#03060a] px-3 py-2.5 text-sm text-white placeholder-[#5f6b75] focus:outline-none focus:border-[#6bff42]"
            />
            <div className="mt-1 flex justify-end text-[11px] text-[#8c8e8c] orc-tabular">
              {primary.length} / {primaryMax}
            </div>

            {!isMemory && (
              <div className="mt-2">
                <div className="text-[11px] text-[#8c8e8c] mb-1.5">Quick picks:</div>
                <div className="flex flex-wrap gap-1.5">
                  {ANTENNA_QUICK_PICKS.map((preset) => (
                    <button
                      key={preset}
                      type="button"
                      onClick={() => setPrimary(preset)}
                      className={`px-2 py-1 rounded border text-[11px] transition ${
                        primary === preset
                          ? 'border-[#6bff42] bg-[#0b4416] text-[#6bff42]'
                          : 'border-[#00bfff]/55 bg-[#0c141e] text-[#b4c8d8] hover:border-[#29cfff]/60'
                      }`}
                    >
                      {preset}
                    </button>
                  ))}
                </div>
              </div>
            )}
          </div>
        ) : (
          <div className="mt-4">
            <label className="block text-xs font-semibold text-[#cde7f5] mb-1.5">
              {isMemory
                ? 'Notes saved with this memory entry (optional)'
                : 'Reception quality, QSB fading, or program notes (optional)'}
            </label>
            <textarea
              rows={4}
              value={notes}
              maxLength={notesMax}
              autoFocus
              onChange={(e) => setNotes(e.target.value)}
              placeholder={
                isMemory
                  ? 'Schedule, preferred filter width, or interference notes...'
                  : 'SINPO, QSB fading, clear voice, UTC observation notes...'
              }
              className="w-full rounded border border-[#29cfff]/50 bg-[#03060a] px-3 py-2.5 text-sm text-white placeholder-[#5f6b75] focus:outline-none focus:border-[#6bff42] resize-none"
            />
            <div className="mt-1 flex justify-end text-[11px] text-[#8c8e8c] orc-tabular">
              {notes.length} / {notesMax}
            </div>
          </div>
        )}

        {/* Footer actions */}
        <div className="mt-4 flex items-center justify-between gap-2.5 pt-3 border-t border-[#00bfff]/55">
          {step === 1 ? (
            <>
              <button
                type="button"
                onClick={onClose}
                className="min-h-[42px] px-4 rounded border border-[#ff3b3b]/70 bg-[#230b0b] text-xs font-bold tracking-wide text-[#ff5a5a] hover:bg-[#321010]"
              >
                CANCEL
              </button>
              <div className="flex items-center gap-2">
                <button
                  type="button"
                  onClick={handleSave}
                  className="min-h-[42px] px-3.5 rounded border border-[#29cfff]/50 bg-[#0d1b29] text-xs font-bold tracking-wide text-[#29cfff] hover:border-[#29cfff]"
                >
                  SAVE NOW
                </button>
                <button
                  type="button"
                  onClick={() => setStep(2)}
                  className="min-h-[42px] px-4 rounded border border-[#6bff42] bg-[#6bff42] text-xs font-bold tracking-wide text-[#04070c] hover:bg-[#82ff60] inline-flex items-center gap-1.5"
                >
                  <span>NEXT: NOTES</span>
                  <ArrowRight className="w-3.5 h-3.5" />
                </button>
              </div>
            </>
          ) : (
            <>
              <button
                type="button"
                onClick={() => setStep(1)}
                className="min-h-[42px] px-3.5 rounded border border-[#00bfff]/60 bg-[#0b141f] text-xs font-bold tracking-wide text-[#cde7f5] hover:border-[#29cfff] inline-flex items-center gap-1.5"
              >
                <ArrowLeft className="w-3.5 h-3.5" />
                <span>BACK</span>
              </button>
              <button
                type="button"
                onClick={handleSave}
                className="min-h-[42px] px-5 rounded border border-[#6bff42] bg-[#6bff42] text-xs font-bold tracking-wide text-[#04070c] hover:bg-[#82ff60] inline-flex items-center gap-1.5"
              >
                <Check className="w-3.5 h-3.5" />
                <span>SAVE</span>
              </button>
            </>
          )}
        </div>
      </div>
    </div>
  );
};

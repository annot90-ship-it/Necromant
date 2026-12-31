import React from 'react';
import { Check, Coins, Sparkles, Wind, X } from 'lucide-react';
import { MOUNT_CATALOG } from '../scene/constants';
import { MountId, MountPhase } from '../types/game';

interface StableModalProps {
  open: boolean;
  onClose: () => void;
  playerGold: number;
  ownedMounts: MountId[];
  activeMountId: MountId | null;
  mountPhase: MountPhase;
  onBuyMount: (id: MountId) => void;
  onSelectMount: (id: MountId) => void;
  onToggleMountSummon: (id?: MountId) => void;
}

export const StableModal: React.FC<StableModalProps> = ({
  open,
  onClose,
  playerGold,
  ownedMounts,
  activeMountId,
  mountPhase,
  onBuyMount,
  onSelectMount,
  onToggleMountSummon,
}) => {
  if (!open) return null;

  const busy = mountPhase === 'summoning' || mountPhase === 'dismissing';

  return (
    <div className="pointer-events-auto fixed inset-0 z-40 flex items-center justify-center bg-black/60 p-4">
      <div className="w-full max-w-xl rounded-2xl border-2 border-amber-500/70 bg-[#101829] shadow-2xl overflow-hidden">
        {/* Header */}
        <div className="flex items-center justify-between border-b border-amber-500/30 bg-[#152038] px-4 py-3">
          <div>
            <h2 className="font-display text-lg font-bold text-amber-300">
              Конюшня Святилища — Ездовые животные
            </h2>
            <p className="text-[11px] text-stone-300">
              Образцы стоят рядом с Конюхом у северного выхода. Цены снижены для теста.
            </p>
          </div>
          <div className="flex items-center gap-3">
            <div className="flex items-center gap-1 rounded-lg border border-amber-400/40 bg-amber-500/15 px-2.5 py-1 text-xs font-bold text-amber-200 font-mono-tabular">
              <Coins className="h-3.5 w-3.5 text-amber-400" />
              {playerGold} зол.
            </div>
            <button
              type="button"
              onClick={onClose}
              className="rounded-lg p-1 text-stone-400 hover:bg-white/10 hover:text-white cursor-pointer"
            >
              <X className="h-4 w-4" />
            </button>
          </div>
        </div>

        {/* Mount cards */}
        <div className="flex flex-col gap-2.5 p-4">
          {MOUNT_CATALOG.map((m) => {
            const owned = ownedMounts.includes(m.id);
            const selected = activeMountId === m.id;
            const isMountedThis = selected && mountPhase === 'mounted';
            const canAfford = playerGold >= m.priceGold;

            return (
              <div
                key={m.id}
                className={`flex flex-col sm:flex-row sm:items-center justify-between gap-3 rounded-xl border px-3.5 py-3 transition ${
                  selected
                    ? 'border-amber-400/75 bg-[#1b2944]'
                    : 'border-white/10 bg-[#141e33]'
                }`}
              >
                <div className="min-w-0">
                  <div className="flex items-center gap-2">
                    <span
                      className="h-2.5 w-2.5 shrink-0 rounded-full"
                      style={{ backgroundColor: m.accentHex }}
                    />
                    <span className="text-sm font-semibold text-stone-100 truncate">
                      {m.name}
                    </span>
                    {m.canFly ? (
                      <span className="flex items-center gap-1 rounded bg-sky-500/20 px-1.5 py-0.5 text-[10px] font-semibold text-sky-300">
                        <Wind className="h-3 w-3" />
                        Летающий
                      </span>
                    ) : (
                      <span className="flex items-center gap-1 rounded bg-stone-500/25 px-1.5 py-0.5 text-[10px] text-stone-300">
                        <Sparkles className="h-3 w-3" />
                        Наземный
                      </span>
                    )}
                  </div>
                  <p className="mt-1 text-[11px] text-stone-300">{m.description}</p>
                  <div className="mt-1 text-[10px] text-stone-400 font-mono-tabular">
                    Скорость по земле: ×{m.speedMult.toFixed(2)}
                    {m.canFly ? ` · Полёт: ×${m.flySpeedMult.toFixed(2)}` : ''}
                  </div>
                </div>

                <div className="flex shrink-0 items-center gap-2">
                  {!owned ? (
                    <button
                      type="button"
                      disabled={!canAfford}
                      onClick={() => onBuyMount(m.id)}
                      className={`rounded-lg px-3 py-1.5 text-xs font-bold transition cursor-pointer ${
                        canAfford
                          ? 'bg-amber-400 text-slate-950 hover:bg-amber-300'
                          : 'bg-stone-700 text-stone-400 cursor-not-allowed'
                      }`}
                    >
                      Купить · {m.priceGold} зол.
                    </button>
                  ) : (
                    <>
                      {!selected && (
                        <button
                          type="button"
                          onClick={() => onSelectMount(m.id)}
                          className="rounded-lg border border-white/15 bg-white/5 px-2.5 py-1.5 text-xs text-stone-200 hover:bg-white/10 cursor-pointer"
                        >
                          Выбрать
                        </button>
                      )}
                      <button
                        type="button"
                        disabled={busy}
                        onClick={() => {
                          onSelectMount(m.id);
                          onToggleMountSummon(m.id);
                          onClose();
                        }}
                        className={`flex items-center gap-1 rounded-lg px-3 py-1.5 text-xs font-bold transition cursor-pointer ${
                          isMountedThis
                            ? 'bg-rose-500/80 text-white hover:bg-rose-500'
                            : 'bg-emerald-400 text-slate-950 hover:bg-emerald-300'
                        }`}
                      >
                        {isMountedThis ? 'Спешиться' : (
                          <>
                            <Check className="h-3.5 w-3.5" />
                            Призвать (V)
                          </>
                        )}
                      </button>
                    </>
                  )}
                </div>
              </div>
            );
          })}
        </div>

        {/* Footer tip */}
        <div className="border-t border-white/10 bg-[#0d1424] px-4 py-2 text-[11px] text-stone-300">
          Управление: <span className="text-amber-300 font-semibold">V</span> — призвать/убрать (портал справа) ·{' '}
          <span className="text-sky-300 font-semibold">Пробел</span> — взлёт/набор высоты на грифоне ·{' '}
          <span className="text-sky-300 font-semibold">X</span> — снижение ·{' '}
          <span className="text-sky-300 font-semibold">ПКМ + W</span> — полёт по направлению мыши.
        </div>
      </div>
    </div>
  );
};

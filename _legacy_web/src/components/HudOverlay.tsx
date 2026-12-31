import React, { useMemo, useState } from 'react';
import {
  Backpack,
  Coins,
  GitBranch,
  Map as MapIcon,
  Menu,
  Pause,
  Play,
  RotateCcw,
  Shield,
  Swords,
  Wind,
} from 'lucide-react';
import {
  MOB_LEVEL_SPECS,
  MOB_SPEC_MAP,
  MOB_TIER_SPECS,
  MODEL_ORDER,
  MODEL_SPECS,
} from '../scene/constants';
import { soundSynth } from '../scene/audio';
import {
  AbilityId,
  ActionSlotConfig,
  AppMode,
  ArenaHudState,
  EquipSlotId,
  GraphicsQuality,
  InspectorState,
  InspectorSubjectId,
  LoadingState,
  MinimapSnapshot,
  MobTypeId,
  ModelId,
  MountId,
  TalentId,
} from '../types/game';
import { ActionBar } from './ActionBar';
import { CharacterInventoryModal } from './CharacterInventoryModal';
import { Minimap } from './Minimap';
import { StableModal } from './StableModal';
import { TalentTreeModal } from './TalentTreeModal';
import { WowMenuModal } from './WowMenuModal';

const CLIP_LABELS_RU: Record<string, string> = {
  Death: 'Смерть',
  Idle: 'Покой',
  Idle_Weapon: 'Боевая стойка с посохом',
  PickUp: 'Подбор предмета',
  Punch: 'Удар рукой',
  RecieveHit: 'Получение удара',
  RecieveHit_Attacking: 'Ответный удар',
  Run: 'Бег',
  Spell1: 'Заклинание',
  Staff_Attack: 'Удар посохом',
  Walk: 'Ходьба',
  General_Death_A: 'Смерть А',
  General_Death_B: 'Смерть Б',
  General_Hit_A: 'Попадание А',
  General_Idle_A: 'Покой А',
  General_Spawn_Ground: 'Восстание из земли',
  MovementBasic_Running_A: 'Бег А',
  MovementBasic_Walking_A: 'Ходьба А',
  MovementBasic_Walking_B: 'Ходьба Б',
  Weapon_Ready: 'Боевая стойка',
  Weapon_Attack_Slash: 'Рубящий удар',
  Weapon_Attack_Thrust: 'Выстрел / выпад',
  Weapon_Attack_Ranged: 'Дальний выстрел',
  Weapon_Attack_Overhead: 'Удар сверху',
  Shield_Block: 'Блок щитом',
  Shield_Bash: 'Удар щитом',
};

function getClipLabelRu(clipName: string): string {
  return CLIP_LABELS_RU[clipName] || clipName;
}

const CLIP_FILTER_LABELS: Record<'all' | 'combat' | 'movement' | 'other', string> = {
  all: 'Все',
  combat: 'Бой',
  movement: 'Движение',
  other: 'Прочее',
};

interface HudOverlayProps {
  mode: AppMode;
  onModeChange: (mode: AppMode) => void;
  quality: GraphicsQuality;
  onQualityChange: (q: GraphicsQuality) => void;
  fogEnabled: boolean;
  onToggleFog: () => void;
  visibilityDistance: number;
  onVisibilityDistanceChange: (meters: number) => void;
  loading: LoadingState;
  contextLost: boolean;
  muted: boolean;
  musicVolume: number;
  sfxVolume: number;
  onMusicVolumeChange: (v: number) => void;
  onSfxVolumeChange: (v: number) => void;
  onToggleMute: () => void;
  arena: ArenaHudState;
  minimap: MinimapSnapshot;
  inspector: InspectorState;
  actionSlots: ActionSlotConfig[];
  onTriggerAbility: (id: AbilityId) => void;
  onUpdateActionSlot: (slotIndex: number, patch: Partial<ActionSlotConfig>) => void;
  onSwapActionSlots: (fromSlotIndex: number, toSlotIndex: number) => void;
  onResetActionSlots: () => void;
  talentsOpen: boolean;
  onToggleTalents: () => void;
  inventoryOpen: boolean;
  onToggleInventory: () => void;
  worldMapOpen: boolean;
  onToggleWorldMap: () => void;
  stableOpen: boolean;
  onToggleStable: () => void;
  wowMenuOpen: boolean;
  onToggleWowMenu: () => void;
  onBuyMount: (id: MountId) => void;
  onSelectMount: (id: MountId) => void;
  onToggleMount: (id?: MountId) => void;
  onTeleportLevel: (level: number) => void;
  onResetArena: () => void;
  onAllocateTalent: (id: TalentId) => void;
  onRespecTalents: () => void;
  onEquipOrUse: (index: number) => void;
  onDisassembleItem: (index: number) => void;
  onUnequipSlot: (slot: EquipSlotId) => void;
  onDiscardItem: (index: number) => void;
  renderPortrait: (yaw: number) => string | null;
  onClearTarget?: () => void;
  onSelectSubject: (id: InspectorSubjectId) => void;
  onSelectClip: (clip: string) => void;
  onTogglePlay: () => void;
  onSpeedChange: (speed: number) => void;
  onToggleBones: () => void;
}

export const HudOverlay: React.FC<HudOverlayProps> = ({
  mode,
  onModeChange,
  quality,
  onQualityChange,
  fogEnabled,
  onToggleFog,
  visibilityDistance,
  onVisibilityDistanceChange,
  loading,
  contextLost,
  muted,
  musicVolume,
  sfxVolume,
  onMusicVolumeChange,
  onSfxVolumeChange,
  onToggleMute,
  arena,
  minimap,
  inspector,
  actionSlots,
  onTriggerAbility,
  onUpdateActionSlot,
  onSwapActionSlots,
  onResetActionSlots,
  talentsOpen,
  onToggleTalents,
  inventoryOpen,
  onToggleInventory,
  worldMapOpen,
  onToggleWorldMap,
  stableOpen,
  onToggleStable,
  wowMenuOpen,
  onToggleWowMenu,
  onBuyMount,
  onSelectMount,
  onToggleMount,
  onTeleportLevel,
  onResetArena,
  onAllocateTalent,
  onRespecTalents,
  onEquipOrUse,
  onDisassembleItem,
  onUnequipSlot,
  onDiscardItem,
  renderPortrait,
  onClearTarget,
  onSelectSubject,
  onSelectClip,
  onTogglePlay,
  onSpeedChange,
  onToggleBones,
}) => {
  const [clipFilter, setClipFilter] = useState<
    'all' | 'combat' | 'movement' | 'other'
  >('all');

  const filteredClips = useMemo(() => {
    const clips = inspector.availableClips;
    if (clipFilter === 'all') return clips;
    if (clipFilter === 'combat') {
      return clips.filter(
        (c) =>
          c.includes('Weapon') ||
          c.includes('Shield') ||
          c.includes('Attack') ||
          c.includes('Spell') ||
          c.includes('Punch') ||
          c.includes('Idle')
      );
    }
    if (clipFilter === 'movement') {
      return clips.filter(
        (c) =>
          c.includes('Walk') ||
          c.includes('Run') ||
          c.includes('Jump') ||
          c.includes('Movement')
      );
    }
    return clips.filter(
      (c) =>
        c.includes('Death') ||
        c.includes('Hit') ||
        c.includes('Spawn') ||
        c.includes('PickUp') ||
        c.includes('Interact') ||
        c.includes('Throw') ||
        c.includes('T-Pose') ||
        c.includes('Use_Item')
    );
  }, [inspector.availableClips, clipFilter]);

  const subjectInfo = useMemo(() => {
    if (inspector.selectedSubject in MODEL_SPECS) {
      const spec = MODEL_SPECS[inspector.selectedSubject as ModelId];
      return {
        title: spec.name,
        subtitle: `${spec.loadout} · Клипов: ${inspector.availableClips.length} · Костей: ${inspector.boneCount}`,
      };
    }
    const mobSpec = MOB_SPEC_MAP[inspector.selectedSubject as MobTypeId];
    return {
      title: mobSpec.name,
      subtitle: mobSpec.description,
    };
  }, [
    inspector.selectedSubject,
    inspector.availableClips.length,
    inspector.boneCount,
  ]);

  const hpPct =
    arena.playerMaxHp > 0
      ? Math.max(0, Math.min(100, (arena.playerHp / arena.playerMaxHp) * 100))
      : 0;
  const manaPct =
    arena.playerMaxMana > 0
      ? Math.max(
          0,
          Math.min(100, (arena.playerMana / arena.playerMaxMana) * 100)
        )
      : 0;
  const xpPct =
    arena.playerXpNext > 0
      ? Math.max(0, Math.min(100, (arena.playerXp / arena.playerXpNext) * 100))
      : 0;

  // Сводка по живым союзникам в отряде
  const squadCounts = useMemo(() => {
    const counts = { warrior: 0, minion: 0, rogue: 0, mage: 0 };
    for (const c of arena.companions) {
      if (c.state !== 'dead' && c.modelId in counts) {
        counts[c.modelId as keyof typeof counts] += 1;
      }
    }
    return counts;
  }, [arena.companions]);

  const bagUnlockedTotal = arena.baseSlots + arena.unlockedExtraSlots;
  const bagUsedCount = useMemo(() => {
    let n = 0;
    for (let i = 0; i < bagUnlockedTotal; i++) {
      if (arena.inventory[i]) n++;
    }
    return n;
  }, [arena.inventory, bagUnlockedTotal]);

  return (
    <div className="pointer-events-none fixed inset-0 z-10 flex flex-col justify-between">
      {/* Верхняя панель: Слева Некромант + Цель рядом с ним, Центр уведомления, Справа миникарта */}
      <header className="flex items-start justify-between gap-4 px-3.5 pt-2.5">
        {/* Левый блок: компактный юнит-фрейм Некроманта и сразу справа от него — окно выбранного моба */}
        <div className="pointer-events-auto flex flex-col gap-1.5">
          <div className="flex items-baseline gap-2.5">
            <h1 className="font-display text-lg font-bold tracking-wider text-amber-300 drop-shadow whitespace-nowrap">
              GPU CITY
            </h1>
            <span className="text-[11px] font-medium text-stone-200 whitespace-nowrap">
              Некромант · Ур. {arena.playerLevel}
            </span>
          </div>

          {mode === 'arena' && loading.ready && (
            <div className="flex items-start gap-2.5">
              {/* Компактное окно здоровья, маны и портрета Некроманта */}
              <div className="flex w-[268px] items-stretch gap-2 rounded-xl border-2 border-amber-400/80 bg-[#1c263b]/95 p-2 shadow-xl backdrop-blur-sm">
                <div className="relative flex w-[56px] shrink-0 items-center justify-center overflow-hidden rounded-lg border border-amber-400/50 bg-gradient-to-b from-[#2e4369] via-[#1f2c47] to-[#161f33]">
                  <svg
                    viewBox="0 0 64 64"
                    className="h-12 w-12"
                    aria-hidden="true"
                  >
                    <defs>
                      <radialGradient id="necroGlow" cx="50%" cy="35%" r="60%">
                        <stop offset="0%" stopColor="#38bdf8" stopOpacity="0.45" />
                        <stop offset="100%" stopColor="#1e293b" stopOpacity="0" />
                      </radialGradient>
                    </defs>
                    <circle cx="32" cy="30" r="28" fill="url(#necroGlow)" />
                    <path d="M12 58c2-14 10-21 20-21s18 7 20 21z" fill="#334155" stroke="#94a3b8" strokeWidth="1.5" />
                    <path d="M19 30c0-11 6-20 13-22 7 2 13 11 13 22 0 5-2 9-4 12H23c-2-3-4-7-4-12z" fill="#1e293b" stroke="#cbd5e1" strokeWidth="1.5" />
                    <path d="M23 30c0-7 4-13 9-14 5 1 9 7 9 14 0 6-4 11-9 11s-9-5-9-11z" fill="#0f172a" />
                    <circle cx="28" cy="29" r="2.2" fill="#38bdf8" />
                    <circle cx="36" cy="29" r="2.2" fill="#38bdf8" />
                    <path d="M29 36h6" stroke="#7dd3fc" strokeWidth="1.5" strokeLinecap="round" />
                  </svg>
                  <span className="absolute bottom-0.5 right-0.5 rounded bg-slate-900/90 px-1 text-[9px] font-bold text-amber-300 font-mono-tabular">
                    {arena.playerLevel}
                  </span>
                </div>

                <div className="min-w-0 flex-1">
                  <div className="flex items-center justify-between text-[11px]">
                    <span className="font-semibold text-stone-100">ОЗ</span>
                    <span className="font-mono-tabular text-emerald-300">
                      {arena.playerHp} / {arena.playerMaxHp}
                    </span>
                  </div>
                  <div className="mt-0.5 h-2 w-full overflow-hidden rounded-sm border border-slate-600 bg-slate-900">
                    <div
                      className="h-full bg-emerald-500 transition-[width] duration-150"
                      style={{ width: `${hpPct}%` }}
                    />
                  </div>

                  <div className="mt-1 flex items-center justify-between text-[11px]">
                    <span className="font-semibold text-stone-100">Мана</span>
                    <span className="font-mono-tabular text-sky-300">
                      {arena.playerMana} / {arena.playerMaxMana}
                    </span>
                  </div>
                  <div className="mt-0.5 h-2 w-full overflow-hidden rounded-sm border border-slate-600 bg-slate-900">
                    <div
                      className="h-full bg-sky-500 transition-[width] duration-150"
                      style={{ width: `${manaPct}%` }}
                    />
                  </div>

                  <div className="mt-1 flex items-center justify-between text-[10px] text-slate-200">
                    <span>Опыт</span>
                    <span className="font-mono-tabular text-amber-300">
                      {arena.playerXp} / {arena.playerXpNext}
                    </span>
                  </div>
                  <div className="mt-0.5 h-1.5 w-full overflow-hidden rounded-sm bg-slate-900">
                    <div
                      className="h-full bg-amber-400 transition-[width] duration-150"
                      style={{ width: `${xpPct}%` }}
                    />
                  </div>

                  {arena.boneShieldTimer > 0 && (
                    <div className="mt-1 flex items-center justify-between rounded border border-slate-400/50 bg-slate-700/50 px-1.5 py-0.5 text-[10px] font-medium text-slate-100">
                      <span>
                        Щит (-{Math.round(arena.stats.boneShieldReduction * 100)}%)
                      </span>
                      <span className="font-mono-tabular text-amber-200">
                        {Math.ceil(arena.boneShieldTimer)} с
                      </span>
                    </div>
                  )}

                  <div className="mt-1 grid grid-cols-2 gap-x-2 gap-y-0.5 border-t border-slate-600/80 pt-1 text-[10px] text-slate-200 font-mono-tabular">
                    <span>Т: {squadCounts.warrior}/{arena.stats.tankCount}</span>
                    <span>Мин: {squadCounts.minion}/{arena.stats.minionCount}</span>
                    <span>Арб: {squadCounts.rogue}/{arena.stats.crossbowCount}</span>
                    <span>Маг: {squadCounts.mage}/{arena.stats.mageCount}</span>
                  </div>
                </div>
              </div>

              {/* Окно выбранной цели: враг (только живой), союзник, NPC или игрок */}
              {arena.target &&
                (arena.target.kind === 'npc' ||
                  (arena.target.hp > 0 && arena.target.maxHp > 0)) && (() => {
                const t = arena.target!;
                const isNpc = t.kind === 'npc';
                const isAlly = t.kind === 'ally';
                const isPlayer = t.kind === 'player';
                const borderCls = isNpc
                  ? 'border-amber-400/85'
                  : isAlly
                    ? 'border-teal-400/85'
                    : isPlayer
                      ? 'border-sky-400/85'
                      : 'border-red-500/85';
                const barCls = isNpc
                  ? 'bg-amber-400'
                  : isAlly
                    ? 'bg-emerald-400'
                    : isPlayer
                      ? 'bg-sky-400'
                      : 'bg-red-500';
                const avatarBg = isNpc
                  ? 'from-amber-700/70 to-slate-800'
                  : isAlly
                    ? 'from-teal-700/70 to-slate-800'
                    : isPlayer
                      ? 'from-sky-700/70 to-slate-800'
                      : 'from-rose-800/75 to-slate-900';
                const safePct = Math.max(
                  0,
                  Math.min(100, (t.hp / Math.max(1, t.maxHp)) * 100)
                );
                return (
                  <div
                    className={`flex w-[258px] items-stretch gap-2 rounded-xl border-2 ${borderCls} bg-[#1c263b]/95 p-2 shadow-xl backdrop-blur-sm`}
                  >
                    <div
                      className={`relative flex w-[48px] shrink-0 items-center justify-center overflow-hidden rounded-lg border border-slate-500/60 bg-gradient-to-b ${avatarBg}`}
                    >
                      <svg viewBox="0 0 48 48" className="h-9 w-9" aria-hidden="true">
                        {isNpc ? (
                          <>
                            <circle cx="24" cy="18" r="7" fill="#fde68a" />
                            <path d="M12 40c1-9 6-14 12-14s11 5 12 14z" fill="#d97706" />
                            <path d="M15 15l9-9 9 9z" fill="#92400e" />
                          </>
                        ) : isAlly || isPlayer ? (
                          <>
                            <circle cx="24" cy="18" r="8" fill="#e2e8f0" />
                            <circle cx="21" cy="17" r="1.8" fill={isPlayer ? '#38bdf8' : '#2dd4bf'} />
                            <circle cx="27" cy="17" r="1.8" fill={isPlayer ? '#38bdf8' : '#2dd4bf'} />
                            <path d="M13 40c2-8 6-12 11-12s9 4 11 12z" fill={isPlayer ? '#475569' : '#0f766e'} />
                          </>
                        ) : (
                          <>
                            <path d="M10 18l5-8 5 6h8l5-6 5 8-3 15c-2 5-6 8-11 8s-9-3-11-8z" fill="#fecaca" />
                            <circle cx="19" cy="21" r="2.6" fill="#991b1b" />
                            <circle cx="29" cy="21" r="2.6" fill="#991b1b" />
                            <path d="M19 30h10" stroke="#7f1d1d" strokeWidth="2.4" strokeLinecap="round" />
                          </>
                        )}
                      </svg>
                    </div>

                    <div className="min-w-0 flex-1">
                      <div className="flex items-center justify-between gap-1 text-[11px]">
                        <span className="truncate font-semibold text-stone-100">
                          {t.name}
                        </span>
                        <div className="flex shrink-0 items-center gap-1">
                          {t.kind === 'enemy' && t.tier ? (
                            <span
                              className="text-[10px] font-semibold"
                              style={{
                                color: MOB_TIER_SPECS[t.tier].badgeColor,
                              }}
                            >
                              {MOB_TIER_SPECS[t.tier].label}
                            </span>
                          ) : (
                            <span
                              className={`text-[10px] font-semibold ${
                                isNpc
                                  ? 'text-amber-300'
                                  : isAlly
                                    ? 'text-teal-300'
                                    : 'text-sky-300'
                              }`}
                            >
                              {isNpc ? 'NPC' : isAlly ? 'Союзник' : 'Вы'}
                            </span>
                          )}
                          {onClearTarget && (
                            <button
                              type="button"
                              onClick={onClearTarget}
                              aria-label="Снять цель"
                              className="flex h-4 w-4 items-center justify-center rounded bg-slate-700/80 text-[10px] leading-none text-slate-200 hover:bg-slate-600 cursor-pointer"
                            >
                              ×
                            </button>
                          )}
                        </div>
                      </div>

                      {t.subtitle && (
                        <div className="truncate text-[10px] text-slate-300">
                          {t.subtitle}
                        </div>
                      )}

                      {!isNpc ? (
                        <>
                          <div className="mt-1 h-2 w-full overflow-hidden rounded-sm border border-slate-600 bg-slate-900">
                            <div
                              className={`h-full ${barCls} transition-[width] duration-100`}
                              style={{ width: `${safePct}%` }}
                            />
                          </div>
                          <div className="mt-1 flex justify-between text-[10px] text-slate-200 font-mono-tabular">
                            <span>
                              {t.hp} / {t.maxHp} ОЗ
                            </span>
                            <span>{t.distance} м</span>
                          </div>
                        </>
                      ) : (
                        <div className="mt-1 space-y-1">
                          <div className="text-[10px] leading-tight text-amber-100/90">
                            {t.interactHint}
                          </div>
                          <div className="flex items-center justify-between text-[10px] text-slate-300 font-mono-tabular">
                            <span>Дист: {t.distance} м</span>
                            {t.npcId === 'stable_master' && (
                              <button
                                type="button"
                                onClick={onToggleStable}
                                className="rounded bg-amber-500 px-1.5 py-0.5 text-[10px] font-semibold text-slate-950 hover:bg-amber-400 cursor-pointer"
                              >
                                Открыть
                              </button>
                            )}
                          </div>
                        </div>
                      )}

                      {/* Шкала умения / атаки */}
                      {t.activeSkillName && !isNpc && (
                        <div className="mt-1 border-t border-slate-600/70 pt-1">
                          <div className="flex items-center justify-between text-[10px] font-semibold text-amber-300">
                            <span className="truncate">
                              {t.activeSkillName}
                            </span>
                          </div>
                          <div className="mt-0.5 h-1.5 w-full overflow-hidden rounded-sm bg-slate-900">
                            <div
                              className="h-full bg-amber-500 transition-[width] duration-75"
                              style={{
                                width: `${Math.round(t.castProgressPct * 100)}%`,
                              }}
                            />
                          </div>
                        </div>
                      )}
                    </div>
                  </div>
                );
              })()}
            </div>
          )}

          {mode === 'inspector' && loading.ready && (
            <div className="rounded-xl border-2 border-amber-500/70 bg-[#121622]/95 px-3.5 py-2 text-xs text-stone-300 shadow-lg">
              <div className="font-semibold text-amber-200">
                {subjectInfo.title}
              </div>
              <div className="mt-0.5 text-stone-300">{subjectInfo.subtitle}</div>
            </div>
          )}
        </div>

        {/* Центр сверху: Уведомления о повышении уровня, добыче и статусе полёта */}
        {mode === 'arena' && loading.ready && (
          <div className="flex flex-col items-center gap-1.5 pt-1">
            {arena.isFlying && (
              <div className="flex items-center gap-2 rounded-lg border border-sky-400/70 bg-[#0d1c2e]/90 px-3 py-1 text-xs font-semibold text-sky-200 shadow-lg font-mono-tabular">
                <Wind className="h-3.5 w-3.5 text-sky-300" />
                <span>
                  Полёт · {arena.flightAltitude.toFixed(1)} м
                  {arena.isGliding ? ' · Парение' : ''}
                </span>
                <span className="hidden sm:inline text-[10px] font-normal text-sky-300/80">
                  Пробел↑ · X↓ · ПКМ+W
                </span>
              </div>
            )}

            {arena.levelUpBanner && (
              <div className="rounded-lg border-2 border-amber-400 bg-[#1c160b]/95 px-4 py-1.5 text-xs font-semibold text-amber-200 shadow-xl">
                {arena.levelUpBanner}
              </div>
            )}

            {arena.lastLootText && (
              <div className="rounded-lg border border-amber-500/75 bg-[#181410]/95 px-3 py-1 text-xs font-medium text-amber-300 shadow-lg">
                {arena.lastLootText}
              </div>
            )}
          </div>
        )}

        {/* Правый верхний угол: Круглая миникарта + часы + кнопка возврата в инспекторе */}
        <div className="flex flex-col items-end gap-2">
          {mode === 'arena' && loading.ready ? (
            <Minimap
              snapshot={minimap}
              currentZoneName={arena.currentZoneName}
              gameTimeHours={arena.gameTimeHours}
              worldMapOpen={worldMapOpen}
              onOpenWorldMap={onToggleWorldMap}
              onCloseWorldMap={onToggleWorldMap}
              onTeleportLevel={onTeleportLevel}
            />
          ) : (
            loading.ready && (
              <div className="pointer-events-auto flex items-center gap-2">
                <button
                  type="button"
                  onClick={() => {
                    soundSynth.playUiClick();
                    onModeChange('arena');
                  }}
                  className="flex items-center gap-1.5 rounded-lg border-2 border-amber-500/70 bg-[#121622] px-3 py-1.5 text-xs font-semibold text-amber-200 hover:border-amber-300 cursor-pointer"
                >
                  <Swords className="h-3.5 w-3.5" />
                  Вернуться на Арену
                </button>
                <button
                  type="button"
                  onClick={() => {
                    soundSynth.playUiClick();
                    onToggleWowMenu();
                  }}
                  className="flex items-center gap-1.5 rounded-lg border-2 border-amber-500/70 bg-[#121622] px-3 py-1.5 text-xs font-semibold text-stone-200 hover:border-amber-300 cursor-pointer"
                >
                  <Menu className="h-3.5 w-3.5" />
                  Меню (Esc)
                </button>
              </div>
            )
          )}
        </div>
      </header>

      {/* Окно загрузки / контекста / поражения */}
      {(!loading.ready || contextLost || (mode === 'arena' && arena.gameOver)) && (
        <div className="pointer-events-auto mx-auto my-auto flex max-w-md flex-col items-center rounded-2xl border-2 border-amber-500/75 bg-[#121622]/95 px-7 py-6 text-center shadow-2xl">
          {contextLost ? (
            <>
              <h2 className="font-display text-xl font-semibold text-amber-400">
                Графика WebGL приостановлена
              </h2>
              <p className="mt-2 text-sm text-stone-300">
                Браузер временно приостановил графический контекст. Ожидается
                восстановление.
              </p>
            </>
          ) : loading.error ? (
            <>
              <h2 className="font-display text-xl font-semibold text-red-400">
                Ошибка загрузки моделей
              </h2>
              <p className="mt-2 text-sm text-stone-300">{loading.error}</p>
            </>
          ) : !loading.ready ? (
            <>
              <h2 className="font-display text-xl font-semibold text-amber-200">
                Загрузка 3D-острова и моделей
              </h2>
              <p className="mt-1.5 text-xs text-stone-300 font-mono-tabular">
                Загружено {loading.loadedCount} из {loading.totalCount} (
                {loading.progress}%)
              </p>
              <div className="mt-4 h-2.5 w-64 overflow-hidden rounded bg-stone-800">
                <div
                  className="h-full bg-amber-400 transition-[width] duration-150"
                  style={{ width: `${loading.progress}%` }}
                />
              </div>
            </>
          ) : (
            <>
              <h2 className="font-display text-2xl font-bold text-red-400">
                Некромант пал
              </h2>
              <p className="mt-2 text-sm text-stone-300 font-mono-tabular">
                Повержено мобов: {arena.defeatedCount} · Боссов:{' '}
                {arena.bossesDefeated}
              </p>
              <button
                type="button"
                onClick={onResetArena}
                className="mt-5 flex items-center gap-2 rounded-lg bg-amber-500 px-5 py-2.5 text-sm font-bold text-slate-950 transition-colors hover:bg-amber-400 cursor-pointer"
              >
                <RotateCcw className="h-4 w-4" />
                Возродиться в святилище
              </button>
            </>
          )}
        </div>
      )}

      {/* Нижняя зона HUD */}
      {loading.ready && (
        <div className="pointer-events-none relative flex items-end justify-center px-4 pb-3">
          {mode === 'arena' ? (
            <>
              {/* Нижняя панель из 10 кнопок в стиле WoW (1..4..0) */}
              <ActionBar
                slots={actionSlots}
                cooldowns={arena.abilityCooldowns}
                playerMana={arena.playerMana}
                boneShieldUnlocked={arena.stats.boneShieldUnlocked}
                disabled={arena.gameOver}
                onTriggerAbility={onTriggerAbility}
                onUpdateSlot={onUpdateActionSlot}
                onSwapSlots={onSwapActionSlots}
                onOpenWowMenu={onToggleWowMenu}
              />

              {/* Правая сторона: Сумочка инвентаря + Микро-меню WoW (Таланты, Карта, Модели, Меню) */}
              <div className="pointer-events-auto fixed bottom-3 right-4 flex flex-col items-end gap-2">
                {/* Сумочка справа — открывает окно Персонажа и Инвентаря */}
                <button
                  type="button"
                  onClick={() => {
                    soundSynth.playUiClick();
                    onToggleInventory();
                  }}
                  title="Персонаж и инвентарь (I / C)"
                  className={`group relative flex h-14 w-14 flex-col items-center justify-center rounded-2xl border-2 shadow-2xl transition-transform hover:scale-105 active:scale-95 cursor-pointer ${
                    inventoryOpen
                      ? 'border-amber-300 bg-amber-600/35 text-amber-200'
                      : 'border-amber-500/80 bg-[#151a2a] text-amber-300 hover:border-amber-300'
                  }`}
                >
                  <Backpack className="h-7 w-7 drop-shadow" />
                  <span className="mt-0.5 text-[10px] font-bold leading-none text-stone-100 font-mono-tabular">
                    {bagUsedCount}/{bagUnlockedTotal}
                  </span>
                  <span className="absolute -top-1.5 -left-1.5 rounded border border-amber-500/70 bg-[#0d111b] px-1 text-[9px] font-bold text-amber-200">
                    I
                  </span>
                </button>

                {/* Компактное микро-меню WoW */}
                <div className="flex items-center gap-1 rounded-xl border-2 border-amber-500/70 bg-[#121622] p-1 shadow-xl">
                  <button
                    type="button"
                    title="Ветка талантов (T)"
                    onClick={() => {
                      soundSynth.playUiClick();
                      onToggleTalents();
                    }}
                    className={`relative flex h-8 items-center gap-1 rounded-lg px-2 text-[11px] font-semibold transition-colors cursor-pointer ${
                      arena.talentPoints > 0
                        ? 'bg-amber-500 text-slate-950 hover:bg-amber-400'
                        : talentsOpen
                        ? 'bg-stone-700 text-amber-200'
                        : 'text-stone-200 hover:bg-stone-800'
                    }`}
                  >
                    <GitBranch className="h-3.5 w-3.5" />
                    <span className="hidden md:inline">Таланты</span>
                    {arena.talentPoints > 0 && (
                      <span className="rounded-full bg-slate-950/80 px-1 text-[10px] text-amber-300">
                        +{arena.talentPoints}
                      </span>
                    )}
                  </button>

                  <button
                    type="button"
                    title="Конюшня Святилища — покупка и выбор скакуна (G)"
                    onClick={() => {
                      soundSynth.playUiClick();
                      onToggleStable();
                    }}
                    className={`flex h-8 items-center gap-1 rounded-lg px-2 text-[11px] font-semibold transition-colors cursor-pointer ${
                      stableOpen
                        ? 'bg-amber-500 text-slate-950'
                        : arena.nearStable
                          ? 'border border-amber-400/60 bg-amber-500/20 text-amber-200 hover:bg-amber-500/30'
                          : 'text-stone-200 hover:bg-stone-800'
                    }`}
                  >
                    <Coins className="h-3.5 w-3.5 text-amber-400" />
                    <span className="hidden md:inline">Конюшня</span>
                    <span className="font-mono-tabular text-[10px] text-amber-300">
                      {arena.playerGold}
                    </span>
                  </button>

                  {arena.ownedMounts.length > 0 && (
                    <button
                      type="button"
                      disabled={
                        arena.mountPhase === 'summoning' ||
                        arena.mountPhase === 'dismissing'
                      }
                      title="Сесть / слезть с ездового животного (V)"
                      onClick={() => {
                        soundSynth.playUiClick();
                        onToggleMount();
                      }}
                      className={`flex h-8 items-center gap-1 rounded-lg px-2 text-[11px] font-semibold transition-colors cursor-pointer disabled:opacity-60 ${
                        arena.mountPhase === 'mounted'
                          ? 'bg-sky-500/25 border border-sky-400/60 text-sky-200 hover:bg-sky-500/35'
                          : 'bg-emerald-500/20 border border-emerald-400/50 text-emerald-200 hover:bg-emerald-500/30'
                      }`}
                    >
                      <Wind className="h-3.5 w-3.5" />
                      <span className="hidden md:inline">
                        {arena.mountPhase === 'mounted'
                          ? 'Слезть (V)'
                          : arena.mountPhase === 'summoning'
                            ? 'Призыв...'
                            : arena.mountPhase === 'dismissing'
                              ? 'Спуск...'
                              : 'Сесть (V)'}
                      </span>
                    </button>
                  )}

                  <button
                    type="button"
                    title="Карта острова (M)"
                    onClick={() => {
                      soundSynth.playUiClick();
                      onToggleWorldMap();
                    }}
                    className={`flex h-8 items-center gap-1 rounded-lg px-2 text-[11px] font-semibold transition-colors cursor-pointer ${
                      worldMapOpen
                        ? 'bg-stone-700 text-amber-200'
                        : 'text-stone-200 hover:bg-stone-800'
                    }`}
                  >
                    <MapIcon className="h-3.5 w-3.5" />
                    <span className="hidden md:inline">Карта</span>
                  </button>

                  <button
                    type="button"
                    title="Просмотр 3D моделей"
                    onClick={() => {
                      soundSynth.playUiClick();
                      onModeChange('inspector');
                    }}
                    className="flex h-8 items-center gap-1 rounded-lg px-2 text-[11px] font-semibold text-stone-200 hover:bg-stone-800 cursor-pointer"
                  >
                    <Shield className="h-3.5 w-3.5" />
                    <span className="hidden lg:inline">Модели</span>
                  </button>

                  <button
                    type="button"
                    title="Меню WoW: громкость музыки, эффектов и настройка кнопок (Esc)"
                    onClick={() => {
                      soundSynth.playUiClick();
                      onToggleWowMenu();
                    }}
                    className={`flex h-8 items-center gap-1 rounded-lg px-2 text-[11px] font-semibold transition-colors cursor-pointer ${
                      wowMenuOpen
                        ? 'bg-amber-500 text-slate-950'
                        : 'bg-[#1b2234] text-amber-300 hover:bg-stone-700'
                    }`}
                  >
                    <Menu className="h-3.5 w-3.5" />
                    <span>Меню</span>
                  </button>
                </div>
              </div>
            </>
          ) : (
            /* Нижняя панель просмотра моделей в режиме инспектора */
            <div className="pointer-events-auto w-[min(980px,95vw)] rounded-xl border-2 border-amber-500/70 bg-[#121622]/95 px-4 py-2.5 shadow-2xl">
              <div className="flex flex-col gap-3">
                <div className="flex flex-wrap items-center justify-between gap-2">
                  <div className="flex flex-wrap items-center gap-1 rounded-lg bg-stone-900/90 p-1">
                    {MODEL_ORDER.map((id) => {
                      const spec = MODEL_SPECS[id];
                      const active = inspector.selectedSubject === id;
                      return (
                        <button
                          key={id}
                          type="button"
                          onClick={() => onSelectSubject(id)}
                          className={`rounded-md px-2.5 py-1 text-xs font-medium transition-colors whitespace-nowrap shrink-0 cursor-pointer ${
                            active
                              ? 'bg-amber-500 text-slate-950 font-semibold'
                              : 'text-stone-300 hover:bg-stone-800 hover:text-white'
                          }`}
                        >
                          {spec.name}
                        </button>
                      );
                    })}
                  </div>

                  {inspector.isSkeletalAsset && (
                    <div className="flex items-center gap-2">
                      <button
                        type="button"
                        onClick={onTogglePlay}
                        className="flex items-center gap-1 rounded-md border border-stone-600 bg-stone-800 px-2.5 py-1.5 text-xs font-medium text-stone-100 hover:bg-stone-700 whitespace-nowrap shrink-0 cursor-pointer"
                      >
                        {inspector.isPlaying ? (
                          <>
                            <Pause className="h-3.5 w-3.5" />
                            Пауза
                          </>
                        ) : (
                          <>
                            <Play className="h-3.5 w-3.5" />
                            Играть
                          </>
                        )}
                      </button>

                      <label className="flex items-center gap-2 text-xs text-stone-300 whitespace-nowrap">
                        <span className="font-mono-tabular">
                          {inspector.playbackSpeed.toFixed(2)}x
                        </span>
                        <input
                          type="range"
                          min={0.25}
                          max={2.0}
                          step={0.05}
                          value={inspector.playbackSpeed}
                          onChange={(e) =>
                            onSpeedChange(parseFloat(e.target.value))
                          }
                          className="w-20 accent-amber-400 cursor-pointer"
                        />
                      </label>

                      <button
                        type="button"
                        onClick={onToggleBones}
                        className={`rounded-md border px-2.5 py-1.5 text-xs font-medium transition-colors whitespace-nowrap shrink-0 cursor-pointer ${
                          inspector.showBones
                            ? 'border-amber-500/70 bg-amber-500/20 text-amber-300'
                            : 'border-stone-700 bg-stone-800 text-stone-300 hover:text-white'
                        }`}
                      >
                        {inspector.showBones
                          ? 'Скрыть скелет'
                          : 'Показать скелет'}
                      </button>
                    </div>
                  )}
                </div>

                <div className="flex flex-wrap items-center gap-1 border-t border-stone-800 pt-2">
                  <span className="mr-1 text-[11px] text-stone-400">
                    Мобы (круги 1–6):
                  </span>
                  {MOB_LEVEL_SPECS.map((spec) => {
                    const active = inspector.selectedSubject === spec.typeId;
                    return (
                      <button
                        key={spec.typeId}
                        type="button"
                        onClick={() => onSelectSubject(spec.typeId)}
                        className={`rounded px-2 py-1 text-[11px] font-medium transition-colors whitespace-nowrap cursor-pointer ${
                          active
                            ? 'bg-amber-500 text-slate-950 font-semibold'
                            : 'bg-stone-800/90 text-stone-300 hover:bg-stone-700'
                        }`}
                      >
                        {spec.level}. {spec.biomeName}: {spec.name}
                      </button>
                    );
                  })}
                </div>

                {inspector.isSkeletalAsset && (
                  <div className="flex flex-col gap-2 border-t border-stone-800 pt-2">
                    <div className="flex flex-wrap items-center justify-between gap-2 text-xs">
                      <div className="flex items-center gap-1">
                        {(['all', 'combat', 'movement', 'other'] as const).map(
                          (cat) => (
                            <button
                              key={cat}
                              type="button"
                              onClick={() => setClipFilter(cat)}
                              className={`rounded px-2 py-0.5 text-[11px] font-medium transition-colors cursor-pointer ${
                                clipFilter === cat
                                  ? 'bg-stone-700 text-white'
                                  : 'text-stone-400 hover:text-stone-200'
                              }`}
                            >
                              {CLIP_FILTER_LABELS[cat]}
                            </button>
                          )
                        )}
                      </div>
                      <span className="text-[11px] text-stone-400">
                        Анимация:{' '}
                        <span className="text-stone-200 font-medium">
                          {getClipLabelRu(inspector.activeClip)}
                        </span>
                      </span>
                    </div>

                    <div className="thin-scroll flex max-h-20 flex-wrap gap-1.5 overflow-y-auto pr-1">
                      {filteredClips.map((clip) => {
                        const isActive = inspector.activeClip === clip;
                        return (
                          <button
                            key={clip}
                            type="button"
                            title={clip}
                            onClick={() => onSelectClip(clip)}
                            className={`rounded px-2 py-1 text-[11px] transition-colors whitespace-nowrap cursor-pointer ${
                              isActive
                                ? 'bg-amber-500 text-slate-950 font-semibold'
                                : 'bg-stone-800/90 text-stone-300 hover:bg-stone-700 hover:text-white'
                            }`}
                          >
                            {getClipLabelRu(clip)}
                          </button>
                        );
                      })}
                    </div>
                  </div>
                )}
              </div>
            </div>
          )}
        </div>
      )}

      {/* Модальные окна Талантов, Персонажа/Инвентаря и Главного меню WoW */}
      <TalentTreeModal
        open={talentsOpen}
        onClose={onToggleTalents}
        playerLevel={arena.playerLevel}
        talentPoints={arena.talentPoints}
        talents={arena.talents}
        stats={arena.stats}
        onAllocate={onAllocateTalent}
        onRespec={onRespecTalents}
      />

      <CharacterInventoryModal
        open={inventoryOpen}
        onClose={onToggleInventory}
        playerLevel={arena.playerLevel}
        stats={arena.stats}
        equipped={arena.equipped}
        inventory={arena.inventory}
        baseSlots={arena.baseSlots}
        unlockedExtraSlots={arena.unlockedExtraSlots}
        maxExtraSlots={arena.maxExtraSlots}
        onEquipOrUse={onEquipOrUse}
        onDisassembleItem={onDisassembleItem}
        onUnequipSlot={onUnequipSlot}
        onDiscardItem={onDiscardItem}
        renderPortrait={renderPortrait}
      />

      <StableModal
        open={stableOpen}
        onClose={onToggleStable}
        playerGold={arena.playerGold}
        ownedMounts={arena.ownedMounts}
        activeMountId={arena.activeMountId}
        mountPhase={arena.mountPhase}
        onBuyMount={onBuyMount}
        onSelectMount={onSelectMount}
        onToggleMountSummon={onToggleMount}
      />

      <WowMenuModal
        open={wowMenuOpen}
        onClose={onToggleWowMenu}
        musicVolume={musicVolume}
        sfxVolume={sfxVolume}
        muted={muted}
        onMusicVolumeChange={onMusicVolumeChange}
        onSfxVolumeChange={onSfxVolumeChange}
        onToggleMute={onToggleMute}
        quality={quality}
        onQualityChange={onQualityChange}
        fogEnabled={fogEnabled}
        onToggleFog={onToggleFog}
        visibilityDistance={visibilityDistance}
        onVisibilityDistanceChange={onVisibilityDistanceChange}
        mode={mode}
        onModeChange={onModeChange}
        onResetArena={onResetArena}
        actionSlots={actionSlots}
        onUpdateSlot={onUpdateActionSlot}
        onResetSlots={onResetActionSlots}
      />
    </div>
  );
};

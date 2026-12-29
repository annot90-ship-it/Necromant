import React, { useEffect, useRef, useState } from 'react';
import { Compass, Maximize2, Minus, Moon, Plus, Sun, X } from 'lucide-react';
import {
  BOSS_ZONE_MIN_RADIUS,
  ISLAND_SHORE_RADIUS,
  LAKES,
  MOB_LEVEL_SPECS,
  RIVERS,
  SAFE_ZONE_RADIUS,
  getCardinalRoadFactor,
  getRiverAngle,
  getRiverHalfWidth,
  getShoreRadius,
  getZoneBorderRadius,
} from '../scene/constants';
import { MinimapSnapshot } from '../types/game';

interface MinimapProps {
  snapshot: MinimapSnapshot;
  currentZoneName: string;
  gameTimeHours: number;
  worldMapOpen: boolean;
  onOpenWorldMap: () => void;
  onCloseWorldMap: () => void;
  onTeleportLevel: (level: number) => void;
}

const ORGANIC_BIOME_LAYERS = [
  { zoneIdx: 6, baseR: 5336, fill: '#354858', edge: 'rgba(134, 174, 198, 0.38)' }, // Берег / ледники
  { zoneIdx: 5, baseR: 4376, fill: '#575d6d', edge: 'rgba(182, 190, 210, 0.36)' }, // Горы
  { zoneIdx: 4, baseR: 3416, fill: '#8894a3', edge: 'rgba(220, 232, 245, 0.42)' }, // Снежное плато
  { zoneIdx: 3, baseR: 2456, fill: '#36563b', edge: 'rgba(116, 158, 102, 0.36)' }, // Предгорье / лес
  { zoneIdx: 2, baseR: 1496, fill: '#274330', edge: 'rgba(72, 126, 92, 0.38)' },   // Топи
  { zoneIdx: 1, baseR: 536,  fill: '#477333', edge: 'rgba(148, 196, 96, 0.44)' },  // Солнечное предгорье
];

function traceOrganicContour(
  ctx: CanvasRenderingContext2D,
  ox: number,
  oy: number,
  scale: number,
  zoneIdx: number,
  baseR: number,
  padR: number,
  segs: number
) {
  ctx.beginPath();
  for (let i = 0; i <= segs; i++) {
    const th = (i / segs) * Math.PI * 2;
    const rr =
      zoneIdx === 7
        ? getShoreRadius(th) + padR
        : getZoneBorderRadius(baseR, th, zoneIdx) + padR;
    const x = ox + Math.cos(th) * rr * scale;
    const y = oy + Math.sin(th) * rr * scale;
    if (i === 0) ctx.moveTo(x, y);
    else ctx.lineTo(x, y);
  }
  ctx.closePath();
}

function drawContinentMap(
  ctx: CanvasRenderingContext2D,
  ox: number,
  oy: number,
  scale: number,
  isWorldMap: boolean
) {
  const segs = isWorldMap ? 160 : 96;

  // Глубокий прибой и бирюзовый шельф вокруг органического континента
  if (isWorldMap) {
    traceOrganicContour(ctx, ox, oy, scale, 7, ISLAND_SHORE_RADIUS, 440, segs);
    ctx.fillStyle = 'rgba(20, 88, 118, 0.38)';
    ctx.fill();
  }
  traceOrganicContour(ctx, ox, oy, scale, 7, ISLAND_SHORE_RADIUS, 210, segs);
  ctx.fillStyle = 'rgba(34, 138, 166, 0.62)';
  ctx.fill();

  // Песчаный пляж (контур острова)
  traceOrganicContour(ctx, ox, oy, scale, 7, ISLAND_SHORE_RADIUS, 0, segs);
  ctx.fillStyle = '#b99c68';
  ctx.fill();
  ctx.strokeStyle = 'rgba(244, 224, 174, 0.65)';
  ctx.lineWidth = isWorldMap ? 1.5 : 1;
  ctx.stroke();

  // Органические биомы без ровных кругов-мишеней
  for (const l of ORGANIC_BIOME_LAYERS) {
    traceOrganicContour(ctx, ox, oy, scale, l.zoneIdx, l.baseR, 0, segs);
    ctx.fillStyle = l.fill;
    ctx.fill();
    ctx.strokeStyle = l.edge;
    ctx.lineWidth = isWorldMap ? 1.2 : 0.9;
    ctx.stroke();
  }

  // Четыре кардинальные мощёные дороги к мысам боссов
  ctx.save();
  ctx.strokeStyle = 'rgba(196, 171, 124, 0.68)';
  ctx.lineWidth = Math.max(1.2, 22 * scale);
  ctx.lineCap = 'round';
  for (let k = 0; k < 4; k++) {
    const ang = k * Math.PI * 0.5;
    ctx.beginPath();
    ctx.moveTo(
      ox + Math.cos(ang) * SAFE_ZONE_RADIUS * scale,
      oy + Math.sin(ang) * SAFE_ZONE_RADIUS * scale
    );
    ctx.lineTo(
      ox + Math.cos(ang) * 5568 * scale,
      oy + Math.sin(ang) * 5568 * scale
    );
    ctx.stroke();
  }
  ctx.restore();

  // Четыре извилистые реки с песчаными берегами и водным руслом
  for (const rv of RIVERS) {
    const rSteps = isWorldMap ? 96 : 64;
    // Песчаный берег
    ctx.beginPath();
    for (let s = 0; s <= rSteps; s++) {
      const r = rv.rStart + (rv.rEnd - rv.rStart) * (s / rSteps);
      const a = getRiverAngle(rv, r);
      const x = ox + Math.cos(a) * r * scale;
      const y = oy + Math.sin(a) * r * scale;
      if (s === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    }
    ctx.strokeStyle = rv.swamp
      ? 'rgba(98, 96, 68, 0.72)'
      : 'rgba(198, 176, 124, 0.78)';
    ctx.lineWidth = Math.max(
      isWorldMap ? 3 : 2.5,
      (getRiverHalfWidth(rv, 3000) * 2.1 + 18) * scale
    );
    ctx.lineCap = 'round';
    ctx.lineJoin = 'round';
    ctx.stroke();

    // Водное русло
    ctx.strokeStyle = rv.swamp ? '#1c7262' : '#28a6d1';
    ctx.lineWidth = Math.max(
      isWorldMap ? 1.8 : 1.6,
      getRiverHalfWidth(rv, 3000) * 1.45 * scale
    );
    ctx.stroke();
  }

  // Восемь органических ориентированных озёр с песчаной кромкой
  for (const lk of LAKES) {
    const lSegs = 28;
    const cs = Math.cos(lk.rot);
    const sn = Math.sin(lk.rot);
    const traceLake = (mult: number) => {
      ctx.beginPath();
      for (let i = 0; i <= lSegs; i++) {
        const th = (i / lSegs) * Math.PI * 2;
        const wob =
          1.0 +
          Math.sin(th * 3.0 + 0.4) * 0.09 +
          Math.cos(th * 5.0 - 0.6) * 0.05;
        const lx = Math.cos(th) * lk.rx * mult * wob;
        const lz = Math.sin(th) * lk.rz * mult * wob;
        const wx = lk.cx + lx * cs - lz * sn;
        const wz = lk.cz + lx * sn + lz * cs;
        const px = ox + wx * scale;
        const py = oy + wz * scale;
        if (i === 0) ctx.moveTo(px, py);
        else ctx.lineTo(px, py);
      }
      ctx.closePath();
    };
    traceLake(1.13);
    ctx.fillStyle = lk.swamp
      ? 'rgba(104, 102, 74, 0.72)'
      : 'rgba(198, 178, 128, 0.78)';
    ctx.fill();
    traceLake(1.0);
    ctx.fillStyle = lk.swamp ? '#1a6a5e' : '#239cc7';
    ctx.fill();
  }

  // На большой карте: стилизованные горные пики и редкие точки рощ
  if (isWorldMap) {
    // Разрежённые лесные рощи в Зонах 1, 3, 6
    const golden = 2.39996323;
    const treeBands = [
      { count: 16, r0: 140, r1: 480, col: 'rgba(54, 104, 38, 0.65)', sz: 2.2 },
      { count: 22, r0: 1650, r1: 2350, col: 'rgba(34, 72, 42, 0.62)', sz: 2.6 },
      { count: 18, r0: 4550, r1: 5200, col: 'rgba(42, 82, 68, 0.58)', sz: 2.4 },
    ];
    for (const tb of treeBands) {
      ctx.fillStyle = tb.col;
      for (let i = 0; i < tb.count; i++) {
        const th = i * golden + 0.3;
        if (getCardinalRoadFactor(th, 0.14) > 0.2) continue;
        const rr = tb.r0 + ((i * 197) % Math.max(10, tb.r1 - tb.r0));
        const tx = ox + Math.cos(th) * rr * scale;
        const ty = oy + Math.sin(th) * rr * scale;
        ctx.beginPath();
        ctx.arc(tx, ty, tb.sz, 0, Math.PI * 2);
        ctx.fill();
      }
    }

    // Стилизованные заснеженные горные вершины в поясе гор (Зона 5)
    for (let i = 0; i < 24; i++) {
      const th = (i / 24) * Math.PI * 2 + 0.12;
      if (getCardinalRoadFactor(th, 0.16) > 0.2) continue;
      const rr = 3880 + ((i % 3) * 145 - 110);
      const px = ox + Math.cos(th) * rr * scale;
      const py = oy + Math.sin(th) * rr * scale;
      ctx.beginPath();
      ctx.moveTo(px - 6, py + 4);
      ctx.lineTo(px, py - 6);
      ctx.lineTo(px + 6, py + 4);
      ctx.closePath();
      ctx.fillStyle = '#3b4252';
      ctx.fill();
      ctx.beginPath();
      ctx.moveTo(px - 2.6, py - 1);
      ctx.lineTo(px, py - 6);
      ctx.lineTo(px + 2.6, py - 1);
      ctx.closePath();
      ctx.fillStyle = '#eef4fb';
      ctx.fill();
    }
  }

  // Город Святилище (крепостные стены, ворота и центр)
  const cityR = Math.max(isWorldMap ? 4.5 : 3.5, SAFE_ZONE_RADIUS * scale);
  ctx.beginPath();
  ctx.arc(ox, oy, cityR, 0, Math.PI * 2);
  ctx.fillStyle = '#4f5868';
  ctx.fill();
  ctx.strokeStyle = '#f2ca52';
  ctx.lineWidth = isWorldMap ? 1.8 : 1.2;
  ctx.stroke();
  for (let k = 0; k < 4; k++) {
    const ga = k * Math.PI * 0.5;
    ctx.fillStyle = '#2dd4bf';
    ctx.beginPath();
    ctx.arc(
      ox + Math.cos(ga) * cityR,
      oy + Math.sin(ga) * cityR,
      isWorldMap ? 1.4 : 1.1,
      0,
      Math.PI * 2
    );
    ctx.fill();
  }
}

function formatGameClock(hours: number): { timeStr: string; period: string; isDay: boolean } {
  const norm = ((hours % 24) + 24) % 24;
  const hh = Math.floor(norm);
  const mm = Math.floor((norm - hh) * 60);
  const timeStr = `${String(hh).padStart(2, '0')}:${String(mm).padStart(2, '0')}`;
  const isDay = norm >= 6 && norm < 20;
  const period =
    norm >= 6 && norm < 11
      ? 'Утро'
      : norm >= 11 && norm < 17
      ? 'День'
      : norm >= 17 && norm < 21
      ? 'Вечер'
      : 'Ночь';
  return { timeStr, period, isDay };
}

export const Minimap: React.FC<MinimapProps> = ({
  snapshot,
  currentZoneName,
  gameTimeHours,
  worldMapOpen,
  onOpenWorldMap,
  onCloseWorldMap,
  onTeleportLevel,
}) => {
  const miniCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const worldCanvasRef = useRef<HTMLCanvasElement | null>(null);
  const [zoom, setZoom] = useState<number>(1.8);

  // Отрисовка круглой миникарты (органический континент вокруг игрока)
  useEffect(() => {
    const canvas = miniCanvasRef.current;
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    if (!ctx) return;

    const size = 156;
    const cx = size / 2;
    const cy = size / 2;
    const viewRadiusMeters = 360 / zoom;
    const scale = cx / viewRadiusMeters;

    ctx.clearRect(0, 0, size, size);
    ctx.save();
    ctx.beginPath();
    ctx.arc(cx, cy, cx - 1, 0, Math.PI * 2);
    ctx.clip();

    ctx.fillStyle = '#0c2b3d';
    ctx.fillRect(0, 0, size, size);

    const worldCenterX = cx - snapshot.playerX * scale;
    const worldCenterY = cy - snapshot.playerZ * scale;

    drawContinentMap(ctx, worldCenterX, worldCenterY, scale, false);

    // Сущности
    for (const ent of snapshot.entities) {
      const dx = (ent.x - snapshot.playerX) * scale;
      const dy = (ent.z - snapshot.playerZ) * scale;
      if (dx * dx + dy * dy > cx * cx) continue;
      const sx = cx + dx;
      const sy = cy + dy;

      if (ent.kind === 'ally') {
        ctx.fillStyle = '#2dd4bf';
        ctx.beginPath();
        ctx.arc(sx, sy, 2.3, 0, Math.PI * 2);
        ctx.fill();
      } else if (ent.kind === 'loot') {
        ctx.fillStyle = '#facc15';
        ctx.fillRect(sx - 2.2, sy - 2.2, 4.4, 4.4);
      } else if (ent.kind === 'boss') {
        ctx.fillStyle = '#fbbf24';
        ctx.beginPath();
        ctx.arc(sx, sy, 4.5, 0, Math.PI * 2);
        ctx.fill();
        ctx.strokeStyle = '#78350f';
        ctx.lineWidth = 1;
        ctx.stroke();
      } else if (ent.kind === 'miniboss') {
        ctx.fillStyle = '#fb923c';
        ctx.beginPath();
        ctx.arc(sx, sy, 3.6, 0, Math.PI * 2);
        ctx.fill();
      } else {
        ctx.fillStyle =
          ent.tier === 'elite'
            ? '#c084fc'
            : ent.tier === 'heavy'
            ? '#38bdf8'
            : '#ef4444';
        ctx.beginPath();
        ctx.arc(sx, sy, ent.tier === 'elite' ? 3.0 : 2.3, 0, Math.PI * 2);
        ctx.fill();
      }
    }

    // Стрелка игрока в центре
    ctx.save();
    ctx.translate(cx, cy);
    ctx.rotate(-snapshot.playerYaw + Math.PI);
    ctx.fillStyle = '#fef08a';
    ctx.beginPath();
    ctx.moveTo(0, -6);
    ctx.lineTo(4.5, 5);
    ctx.lineTo(0, 2.5);
    ctx.lineTo(-4.5, 5);
    ctx.closePath();
    ctx.fill();
    ctx.restore();

    ctx.restore();
  }, [snapshot, zoom]);

  // Отрисовка полной карты континента (органический стиль WoW)
  useEffect(() => {
    if (!worldMapOpen) return;
    const canvas = worldCanvasRef.current;
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    if (!ctx) return;

    const size = 500;
    const cx = size / 2;
    const cy = size / 2;
    const scale = (cx - 26) / (ISLAND_SHORE_RADIUS + 260);

    // Глубокий океан с мягким радиальным свечением
    const seaGrad = ctx.createRadialGradient(cx, cy, 40, cx, cy, cx * 1.1);
    seaGrad.addColorStop(0, '#0f3d56');
    seaGrad.addColorStop(1, '#071d2c');
    ctx.fillStyle = seaGrad;
    ctx.fillRect(0, 0, size, size);

    // Тонкая сетка широты/долготы морской карты
    ctx.strokeStyle = 'rgba(148, 210, 232, 0.08)';
    ctx.lineWidth = 1;
    for (let g = 50; g < size; g += 50) {
      ctx.beginPath();
      ctx.moveTo(g, 0);
      ctx.lineTo(g, size);
      ctx.stroke();
      ctx.beginPath();
      ctx.moveTo(0, g);
      ctx.lineTo(size, g);
      ctx.stroke();
    }

    drawContinentMap(ctx, cx, cy, scale, true);

    // Роза ветров
    ctx.font = '700 12px Plus Jakarta Sans, sans-serif';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillStyle = '#fbbf24';
    ctx.fillText('С', cx, 14);
    ctx.fillStyle = 'rgba(226, 218, 198, 0.8)';
    ctx.fillText('Ю', cx, size - 14);
    ctx.fillText('З', 14, cy);
    ctx.fillText('В', size - 14, cy);

    // Распределённые подписи регионов (не в одну линию!)
    const regionLabels = [
      { r: 1020, th: -0.78, txt: '2. Топи', col: '#a7f3d0' },
      { r: 1980, th: -2.35, txt: '3. Предгорья', col: '#d9f99d' },
      { r: 2950, th: 0.78, txt: '4. Снежное плато', col: '#e2e8f0' },
      { r: 3900, th: 2.35, txt: '5. Пики Бури', col: '#f5d0fe' },
      { r: 4860, th: -0.72, txt: '6. Ледники', col: '#bae6fd' },
      { r: (BOSS_ZONE_MIN_RADIUS + ISLAND_SHORE_RADIUS) * 0.5, th: -Math.PI / 2, txt: '7. Цитадель (Боссы)', col: '#fcd34d' },
    ];
    ctx.font = '600 11px Plus Jakarta Sans, sans-serif';
    for (const lb of regionLabels) {
      const lx = cx + Math.cos(lb.th) * lb.r * scale;
      const ly = cy + Math.sin(lb.th) * lb.r * scale;
      ctx.fillStyle = 'rgba(6, 12, 20, 0.72)';
      ctx.fillText(lb.txt, lx + 1, ly + 1);
      ctx.fillStyle = lb.col;
      ctx.fillText(lb.txt, lx, ly);
    }

    // Мобы, мини-боссы, боссы и лут
    for (const ent of snapshot.entities) {
      const sx = cx + ent.x * scale;
      const sy = cy + ent.z * scale;
      if (ent.kind === 'boss') {
        ctx.fillStyle = '#fbbf24';
        ctx.beginPath();
        ctx.arc(sx, sy, 4.5, 0, Math.PI * 2);
        ctx.fill();
        ctx.strokeStyle = '#78350f';
        ctx.lineWidth = 1;
        ctx.stroke();
      } else if (ent.kind === 'miniboss') {
        ctx.fillStyle = '#fb923c';
        ctx.beginPath();
        ctx.arc(sx, sy, 2.8, 0, Math.PI * 2);
        ctx.fill();
      } else if (ent.kind === 'loot') {
        ctx.fillStyle = '#fde047';
        ctx.fillRect(sx - 2, sy - 2, 4, 4);
      } else if (ent.kind === 'mob') {
        ctx.fillStyle = 'rgba(239, 68, 68, 0.72)';
        ctx.fillRect(sx - 1, sy - 1, 2, 2);
      }
    }

    // Позиция игрока на большой карте
    const px = cx + snapshot.playerX * scale;
    const py = cy + snapshot.playerZ * scale;
    ctx.fillStyle = '#2dd4bf';
    ctx.beginPath();
    ctx.arc(px, py, 5, 0, Math.PI * 2);
    ctx.fill();
    ctx.strokeStyle = '#ffffff';
    ctx.lineWidth = 1.5;
    ctx.stroke();
  }, [snapshot, worldMapOpen]);

  const clock = formatGameClock(gameTimeHours);

  return (
    <>
      {/* Круглая миникарта в правом верхнем углу */}
      <div className="pointer-events-auto flex flex-col items-center gap-1 pr-1">
        <div className="relative h-[164px] w-[164px] rounded-full border-2 border-stone-600/90 bg-[#0b1522] p-0.5 shadow-2xl">
          <button
            type="button"
            onClick={onOpenWorldMap}
            title="Нажмите, чтобы открыть полную карту острова (M)"
            className="block h-full w-full overflow-hidden rounded-full cursor-pointer"
          >
            <canvas
              ref={miniCanvasRef}
              width={156}
              height={156}
              className="h-full w-full rounded-full"
            />
          </button>

          {/* Кнопки приближения по правой дуге круглого обода миникарты (в стиле WoW) */}
          <button
            type="button"
            onClick={(e) => {
              e.stopPropagation();
              setZoom((z) => Math.min(4.5, Number((z + 0.5).toFixed(1))));
            }}
            title="Приблизить миникарту"
            className="absolute -right-2 top-8 flex h-6 w-6 items-center justify-center rounded-full border border-amber-500/70 bg-[#0f131c] text-stone-200 hover:bg-stone-700 cursor-pointer"
          >
            <Plus className="h-3.5 w-3.5" />
          </button>
          <button
            type="button"
            onClick={(e) => {
              e.stopPropagation();
              setZoom((z) => Math.max(1.0, Number((z - 0.5).toFixed(1))));
            }}
            title="Отдалить миникарту"
            className="absolute -right-2.5 top-[64px] flex h-6 w-6 items-center justify-center rounded-full border border-amber-500/70 bg-[#0f131c] text-stone-200 hover:bg-stone-700 cursor-pointer"
          >
            <Minus className="h-3.5 w-3.5" />
          </button>
          <button
            type="button"
            onClick={onOpenWorldMap}
            title="Максимальная карта (M)"
            className="absolute bottom-1 right-0.5 flex h-6 w-6 items-center justify-center rounded-full border border-stone-600 bg-[#0f131c] text-teal-300 hover:bg-stone-700 cursor-pointer"
          >
            <Maximize2 className="h-3 w-3" />
          </button>
        </div>

        <span className="max-w-[176px] truncate text-center text-[11px] font-medium text-stone-200">
          {currentZoneName} · {zoom.toFixed(1)}x
        </span>

        {/* Игровые часы под миникартой */}
        <div className="flex items-center gap-1.5 rounded-md border border-stone-700/80 bg-[#0f131c]/95 px-2.5 py-0.5 text-[11px] font-mono-tabular text-amber-200 shadow">
          {clock.isDay ? (
            <Sun className="h-3 w-3 text-amber-400" />
          ) : (
            <Moon className="h-3 w-3 text-sky-300" />
          )}
          <span>{clock.timeStr}</span>
          <span className="text-[10px] font-sans text-stone-400">
            ({clock.period})
          </span>
        </div>
      </div>

      {/* Максимальная (полная) карта острова */}
      {worldMapOpen && (
        <div className="pointer-events-auto fixed inset-0 z-40 flex items-center justify-center bg-black/75 p-4">
          <div className="flex w-full max-w-3xl flex-col gap-4 rounded-xl border border-stone-700 bg-[#0f141e] p-5 shadow-2xl">
            <div className="flex items-center justify-between border-b border-stone-800 pb-3">
              <div className="flex items-center gap-2">
                <Compass className="h-5 w-5 text-teal-400" />
                <h2 className="font-display text-xl font-bold text-stone-100">
                  Карта континента (реки, озёра и Святилище)
                </h2>
              </div>
              <button
                type="button"
                onClick={onCloseWorldMap}
                className="flex h-8 w-8 items-center justify-center rounded-lg border border-stone-700 bg-stone-800 text-stone-300 hover:text-white cursor-pointer"
              >
                <X className="h-4 w-4" />
              </button>
            </div>

            <div className="flex flex-col items-center gap-4 md:flex-row md:items-start">
              <canvas
                ref={worldCanvasRef}
                width={500}
                height={500}
                className="w-full max-w-[460px] rounded-lg border border-stone-700"
              />

              <div className="flex flex-1 flex-col gap-3 text-xs text-stone-300">
                <div className="font-semibold text-stone-100">
                  Обозначения на карте
                </div>
                <div className="flex flex-col gap-1.5">
                  <div className="flex items-center gap-2">
                    <span className="h-3 w-3 rounded-full bg-teal-400" />
                    <span>Некромант (вы)</span>
                  </div>
                  <div className="flex items-center gap-2">
                    <span className="h-2.5 w-2.5 rounded-full bg-red-500" />
                    <span>Мобы (лёгкие, средние, тяжёлые, элитные)</span>
                  </div>
                  <div className="flex items-center gap-2">
                    <span className="h-3 w-3 rounded-full bg-orange-400" />
                    <span>Мини-боссы по периметру (4–7 в зоне)</span>
                  </div>
                  <div className="flex items-center gap-2">
                    <span className="h-3.5 w-3.5 rounded-full bg-amber-400" />
                    <span>Боссы пляжа (зона 7)</span>
                  </div>
                  <div className="flex items-center gap-2">
                    <span className="h-2.5 w-2.5 bg-yellow-300" />
                    <span>Выпавшая добыча / сумки</span>
                  </div>
                </div>

                <div className="mt-2 border-t border-stone-800 pt-3 font-semibold text-stone-100">
                  Быстрый переход в зону
                </div>
                <div className="grid grid-cols-2 gap-1.5">
                  <button
                    type="button"
                    onClick={() => {
                      onTeleportLevel(0);
                      onCloseWorldMap();
                    }}
                    className="rounded border border-teal-700/70 bg-teal-900/40 px-2.5 py-1.5 text-left text-teal-200 hover:bg-teal-800/60 cursor-pointer"
                  >
                    0. Святилище
                  </button>
                  {MOB_LEVEL_SPECS.map((s) => (
                    <button
                      key={s.level}
                      type="button"
                      onClick={() => {
                        onTeleportLevel(s.level);
                        onCloseWorldMap();
                      }}
                      className="rounded border border-stone-700 bg-stone-800/80 px-2.5 py-1.5 text-left text-stone-200 hover:bg-stone-700 cursor-pointer"
                    >
                      {s.level}. {s.biomeName}
                    </button>
                  ))}
                  <button
                    type="button"
                    onClick={() => {
                      onTeleportLevel(7);
                      onCloseWorldMap();
                    }}
                    className="rounded border border-amber-600/70 bg-amber-900/40 px-2.5 py-1.5 text-left text-amber-200 hover:bg-amber-800/60 cursor-pointer"
                  >
                    7. Пляж (Боссы)
                  </button>
                </div>
              </div>
            </div>
          </div>
        </div>
      )}
    </>
  );
};

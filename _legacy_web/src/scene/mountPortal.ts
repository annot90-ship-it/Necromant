import * as THREE from 'three';

/**
 * Shared right-side mount summoning & dismount portal system.
 *
 * Coordinate convention (Black_Draft_Horse.glb / Skeleton_Horse.glb / Necromancer.gltf):
 * - Forward is +Z
 * - Up is +Y
 * - Left is +X, Right is -X (forward × up = -X)
 *
 * Therefore, when the Necromancer stands at x = 0 facing +Z, his RIGHT side is x = PORTAL_SIDE_OFFSET (-1.32).
 */
export const MOUNT_SCALE = 2.5 / 2.46; // Exact 2.50 m mount height matching repo spec v1.0.40
export const RIDER_WORLD_SCALE = 1.7 / 2.948; // Exact 1.70 m Necromancer standing height
export const MOUNT_SEAT_LIFT = (MOUNT_SCALE - 2.0 / 2.46) * 1.8408; // ~+0.374 m saddle lift
// Точное боковое смещение, запечённое в клипы Mount/Dismount модели Necromancer.gltf:
// Body.translation.x = 1.384 * RIDER_WORLD_SCALE = 0.798 м (в +Z-forward системе +X = слева, -X = справа).
export const NECRO_MOUNT_CLIP_SIDE_OFFSET = 1.384 * RIDER_WORLD_SCALE; // ~0.798 m
export const NECRO_MOUNTED_PELVIS_Y = (2.627 - 0.113) * RIDER_WORLD_SCALE; // ~1.450 m при riderOffsetY=0
export const PORTAL_SIDE_OFFSET = -NECRO_MOUNT_CLIP_SIDE_OFFSET; // -0.798 м (справа от некроманта)

export type PortalSequencePhase = 'none' | 'summon' | 'dismiss';

export interface PortalSequencePose {
  phase: PortalSequencePhase;
  /** Горизонтальное смещение портала в локальной системе (-0.798 справа при призыве, 0 под маунтом при отзыве) */
  portalOffsetX: number;
  /** Горизонтальное смещение маунта в локальной системе (-0.798 справа при призыве, 0 на месте при отзыве) */
  mountOffsetX: number;
  /** Вертикальное смещение маунта (отрицательное при выходе/уходе в портал) */
  mountOffsetY: number;
  /** Видимость и вертикальный масштаб маунта */
  mountVisible: boolean;
  mountScaleY: number;
  /** Горизонтальное смещение корня всадника (согласовано с Body.x внутри клипов Mount/Dismount) */
  riderOffsetX: number;
  /** Вертикальный подъём всадника [0..seatLift] */
  riderOffsetY: number;
  /** Клип всадника во время последовательности */
  riderClip: 'Idle_Weapon' | 'Mount' | 'Dismount' | 'Mounted_Idle';
  /** Нормализованное время [0..1] для клипов Mount/Dismount */
  riderClipNormalized: number;
  /** Множитель раскрытия крыльев при появлении (для совместимости) */
  mountSpreadWings: number;
  /** Фактор открытия портала [0..1] */
  portalOpen: number;
  /** Смещение игрока по локальной оси X при завершении, чтобы убрать рывок/телепорт */
  finishLocalShiftX: number;
  /** Завершена ли последовательность */
  done: boolean;
}

export const SUMMON_SEQUENCE_DURATION = 3.5; // 0-0.55 портал справа, 0.35-1.75 подъём, 1.90-3.30 посадка справа в седло
export const DISMISS_SEQUENCE_DURATION = 3.2; // 0-1.40 сход влево, 1.25-1.75 портал под маунтом, 1.65-2.85 уход вниз, 2.75-3.20 закрытие

function smoothstep01(t: number): number {
  const u = Math.max(0, Math.min(1, t));
  return u * u * (3 - 2 * u);
}

function remap01(v: number, a: number, b: number): number {
  return Math.max(0, Math.min(1, (v - a) / Math.max(0.0001, b - a)));
}

/**
 * Единая хореография призыва справа и схода влево (чтобы некромант никогда не оказывался под маунтом/порталом).
 * Используется для всех 3 скакунов: крылатого льва, вороного тяжеловоза и костяного коня.
 */
export function evaluatePortalSequence(
  phase: PortalSequencePhase,
  elapsed: number,
  seatLift = MOUNT_SEAT_LIFT,
  sideOffset = PORTAL_SIDE_OFFSET
): PortalSequencePose {
  if (phase === 'summon') {
    const t = Math.max(0, elapsed);
    // 1. Портал открывается СПРАВА от стоящего некроманта (0.0 -> 0.55s) и закрывается (1.85 -> 2.45s)
    const openIn = smoothstep01(remap01(t, 0.0, 0.55));
    const closeOut = 1 - smoothstep01(remap01(t, 1.85, 2.45));
    const portalOpen = openIn * closeOut;

    // 2. Маунт поднимается из портала СПРАВА (0.35 -> 1.75s)
    const rise = smoothstep01(remap01(t, 0.4, 1.75));
    const mountVisible = t >= 0.35;
    const mountOffsetY = -2.45 * (1 - rise);
    const mountScaleY = 0.08 + 0.92 * smoothstep01(remap01(t, 0.35, 1.45));
    const mountSpreadWings =
      smoothstep01(remap01(t, 0.75, 1.45)) * (1 - smoothstep01(remap01(t, 1.75, 2.4)));

    // 3. Некромант стоит на x=0 (Idle_Weapon), затем в 1.90..3.30s играет Mount (1.40s)
    // с корнем в x=sideOffset (-0.798): тело в начале клипа оказывается в (-0.798 + 0.798 = 0),
    // то есть ровно на месте стояния, и плавно перемахивает ВПРАВО в седло (x = -0.798).
    const mountStart = 1.9;
    const mountEnd = 3.3;
    let riderOffsetX = 0;
    let riderOffsetY = 0;
    let riderClip: PortalSequencePose['riderClip'] = 'Idle_Weapon';
    let riderClipNormalized = 0;

    if (t >= mountStart && t < mountEnd) {
      riderClip = 'Mount';
      riderClipNormalized = remap01(t, mountStart, mountEnd);
      const liftY = smoothstep01(remap01(riderClipNormalized, 0.08, 0.65));
      riderOffsetX = sideOffset;
      riderOffsetY = seatLift * liftY;
    } else if (t >= mountEnd) {
      riderClip = 'Mounted_Idle';
      riderClipNormalized = 1;
      riderOffsetX = sideOffset;
      riderOffsetY = seatLift;
    }

    return {
      phase,
      portalOffsetX: sideOffset,
      mountOffsetX: sideOffset,
      mountOffsetY,
      mountVisible,
      mountScaleY,
      riderOffsetX,
      riderOffsetY,
      riderClip,
      riderClipNormalized,
      mountSpreadWings,
      portalOpen,
      finishLocalShiftX: sideOffset,
      done: t >= SUMMON_SEQUENCE_DURATION,
    };
  }

  if (phase === 'dismiss') {
    const t = Math.max(0, elapsed);
    // 1. Маунт ОСТАЁТСЯ на месте (x = 0). Некромант играет Dismount (1.40s) с корнем в x = 0:
    // клип сам переносит его тело из седла (0) ВЛЕВО на (+0.798 м = -sideOffset).
    // После 1.40s некромант стоит на -sideOffset (+0.798 м слева от маунта) в Idle_Weapon.
    const dismountEnd = 1.4;
    let riderOffsetX = -sideOffset;
    let riderOffsetY = 0;
    let riderClip: PortalSequencePose['riderClip'] = 'Idle_Weapon';
    let riderClipNormalized = 1;

    if (t < dismountEnd) {
      riderClip = 'Dismount';
      riderClipNormalized = remap01(t, 0.0, dismountEnd);
      const dropY = smoothstep01(remap01(riderClipNormalized, 0.15, 0.72));
      riderOffsetX = 0;
      riderOffsetY = seatLift * (1 - dropY);
    }

    // 2. Портал открывается под МАУНТОМ (x = 0, в стороне от некроманта, стоящего слева на +0.798 м)
    const openIn = smoothstep01(remap01(t, 1.25, 1.75));
    const closeOut = 1 - smoothstep01(remap01(t, 2.75, 3.2));
    const portalOpen = openIn * closeOut;

    // 3. Маунт плавно уходит вниз в портал (1.65 -> 2.85s)
    const sink = smoothstep01(remap01(t, 1.65, 2.85));
    const mountVisible = t < 2.9;
    const mountOffsetY = -2.45 * sink;
    const mountScaleY = 1 - 0.92 * smoothstep01(remap01(t, 1.9, 2.85));

    return {
      phase,
      portalOffsetX: 0,
      mountOffsetX: 0,
      mountOffsetY,
      mountVisible,
      mountScaleY,
      riderOffsetX,
      riderOffsetY,
      riderClip,
      riderClipNormalized,
      mountSpreadWings: 0,
      portalOpen,
      finishLocalShiftX: -sideOffset,
      done: t >= DISMISS_SEQUENCE_DURATION,
    };
  }

  return {
    phase: 'none',
    portalOffsetX: 0,
    mountOffsetX: 0,
    mountOffsetY: 0,
    mountVisible: true,
    mountScaleY: 1,
    riderOffsetX: 0,
    riderOffsetY: seatLift,
    riderClip: 'Mounted_Idle',
    riderClipNormalized: 0,
    mountSpreadWings: 0,
    portalOpen: 0,
    finishLocalShiftX: 0,
    done: false,
  };
}

let cachedRuneTex: THREE.CanvasTexture | null = null;
let cachedVortexTex: THREE.CanvasTexture | null = null;

function createPortalRuneTexture(): THREE.CanvasTexture {
  if (cachedRuneTex) return cachedRuneTex;
  const size = 256;
  const canvas = document.createElement('canvas');
  canvas.width = size;
  canvas.height = size;
  const ctx = canvas.getContext('2d')!;
  const cx = size / 2;
  const cy = size / 2;

  ctx.clearRect(0, 0, size, size);

  // Dark void core
  const coreGrad = ctx.createRadialGradient(cx, cy, 4, cx, cy, size * 0.48);
  coreGrad.addColorStop(0, 'rgba(18, 8, 48, 0.96)');
  coreGrad.addColorStop(0.55, 'rgba(32, 22, 92, 0.85)');
  coreGrad.addColorStop(0.76, 'rgba(56, 189, 248, 0.85)');
  coreGrad.addColorStop(0.9, 'rgba(139, 92, 246, 0.45)');
  coreGrad.addColorStop(1, 'rgba(0, 0, 0, 0)');
  ctx.fillStyle = coreGrad;
  ctx.beginPath();
  ctx.arc(cx, cy, size * 0.49, 0, Math.PI * 2);
  ctx.fill();

  // Outer glowing rune rings
  ctx.strokeStyle = 'rgba(125, 211, 252, 0.95)';
  ctx.lineWidth = 4;
  ctx.beginPath();
  ctx.arc(cx, cy, size * 0.41, 0, Math.PI * 2);
  ctx.stroke();

  ctx.strokeStyle = 'rgba(196, 181, 253, 0.85)';
  ctx.lineWidth = 2.5;
  ctx.beginPath();
  ctx.arc(cx, cy, size * 0.34, 0, Math.PI * 2);
  ctx.stroke();

  // Radial arcane ticks
  ctx.strokeStyle = 'rgba(186, 230, 253, 0.9)';
  ctx.lineWidth = 3;
  for (let i = 0; i < 12; i++) {
    const a = (i / 12) * Math.PI * 2;
    const r0 = size * 0.345;
    const r1 = size * 0.405;
    ctx.beginPath();
    ctx.moveTo(cx + Math.cos(a) * r0, cy + Math.sin(a) * r0);
    ctx.lineTo(cx + Math.cos(a) * r1, cy + Math.sin(a) * r1);
    ctx.stroke();
  }

  // Six-point inner sigil
  ctx.strokeStyle = 'rgba(103, 232, 249, 0.65)';
  ctx.lineWidth = 2;
  for (let s = 0; s < 2; s++) {
    ctx.beginPath();
    for (let i = 0; i <= 3; i++) {
      const a = (i / 3) * Math.PI * 2 + s * Math.PI;
      const px = cx + Math.cos(a) * size * 0.28;
      const py = cy + Math.sin(a) * size * 0.28;
      if (i === 0) ctx.moveTo(px, py);
      else ctx.lineTo(px, py);
    }
    ctx.stroke();
  }

  const tex = new THREE.CanvasTexture(canvas);
  tex.colorSpace = THREE.SRGBColorSpace;
  cachedRuneTex = tex;
  return tex;
}

function createVortexBeamTexture(): THREE.CanvasTexture {
  if (cachedVortexTex) return cachedVortexTex;
  const w = 128;
  const h = 128;
  const canvas = document.createElement('canvas');
  canvas.width = w;
  canvas.height = h;
  const ctx = canvas.getContext('2d')!;
  const grad = ctx.createLinearGradient(0, h, 0, 0);
  grad.addColorStop(0, 'rgba(56, 189, 248, 0.72)');
  grad.addColorStop(0.35, 'rgba(139, 92, 246, 0.36)');
  grad.addColorStop(0.75, 'rgba(56, 189, 248, 0.14)');
  grad.addColorStop(1, 'rgba(56, 189, 248, 0.0)');
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, w, h);

  // Vertical energy streaks
  for (let i = 0; i < 10; i++) {
    const x = (i + 0.5) * (w / 10);
    ctx.fillStyle = i % 2 === 0 ? 'rgba(186, 230, 253, 0.34)' : 'rgba(216, 180, 254, 0.28)';
    ctx.fillRect(x - 2, 0, 4, h * (0.45 + (i % 3) * 0.2));
  }

  const tex = new THREE.CanvasTexture(canvas);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.wrapS = THREE.RepeatWrapping;
  cachedVortexTex = tex;
  return tex;
}

export interface MountPortalHandle {
  group: THREE.Group;
  setState: (openFactor: number, elapsed: number, tintHex?: number) => void;
  dispose: () => void;
}

/**
 * Lightweight, mobile-friendly animated summoning portal (ground rune disc, rising swirl collar, vertical pillar & orbiting motes).
 */
export function createMountPortal(primaryColor = 0x38bdf8, accentColor = 0xa855f7): MountPortalHandle {
  const group = new THREE.Group();
  group.name = 'MountSummonPortal';
  group.visible = false;

  const runeTex = createPortalRuneTexture();
  const vortexTex = createVortexBeamTexture();

  // 1. Ground rune disc (slightly elongated along mount body Z axis)
  const discGeo = new THREE.CircleGeometry(1.48, 28);
  discGeo.rotateX(-Math.PI / 2);
  const discMat = new THREE.MeshBasicMaterial({
    map: runeTex,
    color: 0xffffff,
    transparent: true,
    opacity: 0,
    depthWrite: false,
    side: THREE.DoubleSide,
  });
  const disc = new THREE.Mesh(discGeo, discMat);
  disc.position.y = 0.03;
  disc.scale.set(0.95, 1, 1.28);
  group.add(disc);

  // 2. Outer pulsing energy torus rim on the ground
  const rimGeo = new THREE.TorusGeometry(1.36, 0.075, 8, 32);
  rimGeo.rotateX(Math.PI / 2);
  const rimMat = new THREE.MeshBasicMaterial({
    color: primaryColor,
    transparent: true,
    opacity: 0,
    depthWrite: false,
    blending: THREE.AdditiveBlending,
  });
  const rim = new THREE.Mesh(rimGeo, rimMat);
  rim.position.y = 0.08;
  rim.scale.set(0.95, 1, 1.25);
  group.add(rim);

  // 3. Rising vertical energy cylinder (portal curtain)
  const columnGeo = new THREE.CylinderGeometry(1.18, 1.32, 2.8, 20, 1, true);
  const columnMat = new THREE.MeshBasicMaterial({
    map: vortexTex,
    color: accentColor,
    transparent: true,
    opacity: 0,
    depthWrite: false,
    side: THREE.DoubleSide,
    blending: THREE.AdditiveBlending,
  });
  const column = new THREE.Mesh(columnGeo, columnMat);
  column.position.y = 1.4;
  column.scale.set(0.92, 1, 1.22);
  group.add(column);

  // 4. Secondary rising energy halo
  const haloGeo = new THREE.TorusGeometry(1.25, 0.045, 6, 28);
  haloGeo.rotateX(Math.PI / 2);
  const haloMat = new THREE.MeshBasicMaterial({
    color: primaryColor,
    transparent: true,
    opacity: 0,
    depthWrite: false,
    blending: THREE.AdditiveBlending,
  });
  const halo = new THREE.Mesh(haloGeo, haloMat);
  halo.scale.set(0.92, 1, 1.22);
  group.add(halo);

  // 5. Minimal orbiting spark motes (6 shared-geo octahedrons)
  const moteGeo = new THREE.OctahedronGeometry(0.085, 0);
  const moteMat = new THREE.MeshBasicMaterial({
    color: 0xe0f2fe,
    transparent: true,
    opacity: 0,
    depthWrite: false,
    blending: THREE.AdditiveBlending,
  });
  const motes: THREE.Mesh[] = [];
  for (let i = 0; i < 6; i++) {
    const m = new THREE.Mesh(moteGeo, moteMat);
    group.add(m);
    motes.push(m);
  }

  return {
    group,
    setState: (openFactor: number, elapsed: number, tintHex?: number) => {
      const k = Math.max(0, Math.min(1, openFactor));
      if (k <= 0.01) {
        group.visible = false;
        return;
      }
      group.visible = true;
      if (tintHex !== undefined) {
        rimMat.color.setHex(tintHex);
        haloMat.color.setHex(tintHex);
      }

      const scaleXZ = 0.25 + 0.78 * k;
      disc.scale.set(0.95 * scaleXZ, 1, 1.28 * scaleXZ);
      disc.rotation.y = elapsed * 1.15;
      discMat.opacity = k * 0.94;

      rim.scale.set(0.95 * scaleXZ, 1 + 0.2 * Math.sin(elapsed * 6), 1.25 * scaleXZ);
      rimMat.opacity = k * (0.72 + 0.22 * Math.sin(elapsed * 8));

      column.scale.set(0.92 * scaleXZ, 0.2 + 0.85 * k, 1.22 * scaleXZ);
      column.position.y = 1.4 * (0.2 + 0.85 * k);
      column.rotation.y = -elapsed * 1.6;
      columnMat.opacity = k * 0.65;

      const haloPhase = (elapsed * 1.25) % 1;
      halo.position.y = 0.1 + haloPhase * 2.4 * k;
      halo.scale.set(0.92 * scaleXZ * (1.02 - 0.15 * haloPhase), 1, 1.22 * scaleXZ * (1.02 - 0.15 * haloPhase));
      haloMat.opacity = k * (1 - haloPhase) * 0.9;

      moteMat.opacity = k * 0.9;
      for (let i = 0; i < motes.length; i++) {
        const a = elapsed * 2.3 + (i / motes.length) * Math.PI * 2;
        const rise = ((elapsed * 0.8 + i / motes.length) % 1) * 2.5 * k;
        const rx = 1.05 * scaleXZ;
        const rz = 1.38 * scaleXZ;
        motes[i].position.set(Math.cos(a) * rx, 0.2 + rise, Math.sin(a) * rz);
        motes[i].rotation.y = elapsed * 3.5 + i;
      }
    },
    dispose: () => {
      discGeo.dispose();
      discMat.dispose();
      rimGeo.dispose();
      rimMat.dispose();
      columnGeo.dispose();
      columnMat.dispose();
      haloGeo.dispose();
      haloMat.dispose();
      moteGeo.dispose();
      moteMat.dispose();
    },
  };
}

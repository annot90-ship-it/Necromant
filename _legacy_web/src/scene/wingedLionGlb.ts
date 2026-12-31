import * as THREE from 'three';
import { GLTFLoader } from 'three/examples/jsm/loaders/GLTFLoader.js';
import * as SkeletonUtils from 'three/examples/jsm/utils/SkeletonUtils.js';
import { NECRO_MOUNTED_PELVIS_Y } from './mountPortal';
import {
  installWowGryphonWings,
  updateWowGryphonWings,
  type WingedLionWingController,
} from './wingedLionWings';

export const WINGED_LION_GLB_URL = '/models/Winged_Lion_animated.glb';
// Равномерный масштаб: при росте некроманта 1.70 м пик головы/ушей льва в стойке Idle = ровно 2.00 м
// (в покое Idle уши: 1.7346 - 0.012 = 1.7226 ед., верх гривы ~2.05 м при этом масштабе).
export const WINGED_LION_SCALE = 2.0 / 1.7226;

export type WingedLionGlbClipName =
  | 'Idle'
  | 'Idle_Folded'
  | 'Walk'
  | 'Run'
  | 'TakeOff'
  | 'Fly'
  | 'Glide'
  | 'Hover'
  | 'Land'
  | 'Summon'
  | 'Dismiss';

export interface WingedLionGlbTemplate {
  scene: THREE.Group;
  animations: THREE.AnimationClip[];
  portalSummonClip: THREE.AnimationClip | null;
  portalDismissClip: THREE.AnimationClip | null;
}

export interface WingedLionGlbInstance {
  root: THREE.Group;
  mixer: THREE.AnimationMixer;
  actions: Map<string, THREE.AnimationAction>;
  seatNode: THREE.Object3D | null;
  bodyPivot: THREE.Object3D | null;
  wings: WingedLionWingController | null;
  activeClip: string;
  baseSeatLiftY: number;
  elapsedTime: number;
  dispose: () => void;
}

let cachedTemplatePromise: Promise<WingedLionGlbTemplate> | null = null;

const _tmpSeatWorld = new THREE.Vector3();
const _tmpRootWorld = new THREE.Vector3();
const _tmpQuat = new THREE.Quaternion();
const _qA = new THREE.Quaternion();
const _qB = new THREE.Quaternion();
const _qOut = new THREE.Quaternion();
const _eulerTmp = new THREE.Euler(0, 0, 0, 'YXZ');

/**
 * Убирает треки старых толстых крыльев и перьев (`LionWing*`, `Feather_*`),
 * поскольку крылья теперь полностью пересобираются как тонкие анимированные крылья грифона WoW.
 * Это также сильно снижает нагрузку на CPU (убирается ~715 лишних треков за кадр!).
 */
function stripOldWingTracks(clip: THREE.AnimationClip): THREE.AnimationClip {
  const filtered = clip.tracks.filter((tr) => {
    const n = tr.name;
    return !n.startsWith('LionWing') && !n.startsWith('Feather_');
  });
  return new THREE.AnimationClip(clip.name, clip.duration, filtered);
}

/**
 * Убирает треки position/scale на корне WingedLionRoot для портальной последовательности,
 * чтобы не было двойного подъёма/масштабирования поверх нашего общего портала справа/под маунтом.
 */
function stripRootMotionForPortal(
  source: THREE.AnimationClip,
  newName: string
): THREE.AnimationClip {
  const tracks = source.tracks.filter((tr) => {
    const n = tr.name;
    const isRoot = n.startsWith('WingedLionRoot.');
    if (isRoot && (n.endsWith('.position') || n.endsWith('.scale'))) {
      return false;
    }
    if (n.startsWith('LionWing') || n.startsWith('Feather_')) {
      return false;
    }
    return true;
  });
  return new THREE.AnimationClip(newName, source.duration, tracks);
}

/**
 * Периодическое сэмплирование кватернионного трека по нормализованной фазе u ∈ [0, 1).
 */
function sampleQuatTrackPeriodic(
  track: THREE.KeyframeTrack,
  uRaw: number,
  out: THREE.Quaternion
): THREE.Quaternion {
  const times = track.times;
  const vals = track.values;
  const count = times.length;
  if (count === 0) return out.identity();
  if (count === 1) return out.set(vals[0], vals[1], vals[2], vals[3]);

  const dur = times[count - 1];
  const u = ((uRaw % 1) + 1) % 1;
  const t = u * dur;

  let i0 = 0;
  for (let i = 0; i < count - 1; i++) {
    if (t >= times[i] && t <= times[i + 1]) {
      i0 = i;
      break;
    }
  }
  const i1 = i0 + 1 < count ? i0 + 1 : 0;
  const t0 = times[i0];
  const t1 = times[i1];
  const span = t1 > t0 ? t1 - t0 : dur;
  const alpha = span > 1e-6 ? THREE.MathUtils.clamp((t - t0) / span, 0, 1) : 0;

  _qA.set(vals[i0 * 4], vals[i0 * 4 + 1], vals[i0 * 4 + 2], vals[i0 * 4 + 3]);
  _qB.set(vals[i1 * 4], vals[i1 * 4 + 1], vals[i1 * 4 + 2], vals[i1 * 4 + 3]);
  return out.copy(_qA).slerp(_qB, alpha).normalize();
}

/**
 * Перестраивает клип `Run` под правильную ДИАГОНАЛЬНУЮ синхронную рысь/бег льва:
 * - Пара A: Левая передняя (LegLF) + Правая задняя (LegRH) работают СИНХРОННО (фаза p):
 *   вместе выносятся вперёд, вместе касаются земли (p≈0.00), вместе отталкиваются (p≈0.20..0.40).
 * - Пара B: Правая передняя (LegRF) + Левая задняя (LegLH) работают ЗЕРКАЛЬНО (фаза p + 0.50):
 *   включаются, когда пара A оттолкнулась и идёт на мах.
 * - Корпус получает упругую 2-тактную пружину (по одному сжатию/толчку на каждую диагональ).
 */
function buildDiagonalRunClip(source: THREE.AnimationClip): THREE.AnimationClip {
  const duration = source.duration > 0.1 ? source.duration : 0.66;
  const frameCount = 25;
  const times = new Float32Array(frameCount);
  for (let i = 0; i < frameCount; i++) {
    times[i] = (i / (frameCount - 1)) * duration;
  }

  const findRotTrack = (nodeName: string) =>
    source.tracks.find((tr) => tr.name === `${nodeName}.quaternion`) ?? null;

  const frontSrc = [findRotTrack('LegLF_1'), findRotTrack('LegLF_2'), findRotTrack('LegLF_3')];
  const hindSrc = [
    findRotTrack('LegLH_1'),
    findRotTrack('LegLH_2'),
    findRotTrack('LegLH_3'),
    findRotTrack('LegLH_4'),
  ];

  // Если исходные треки ног не найдены — безопасный откат
  if (frontSrc.some((t) => !t) || hindSrc.some((t) => !t)) {
    return stripOldWingTracks(source);
  }

  const makePairedLegTrack = (
    targetNode: string,
    srcTrack: THREE.KeyframeTrack,
    phaseOffset: number
  ): THREE.QuaternionKeyframeTrack => {
    const outVals = new Float32Array(frameCount * 4);
    for (let i = 0; i < frameCount; i++) {
      const p = i / (frameCount - 1);
      sampleQuatTrackPeriodic(srcTrack, p + phaseOffset, _qOut);
      outVals[i * 4] = _qOut.x;
      outVals[i * 4 + 1] = _qOut.y;
      outVals[i * 4 + 2] = _qOut.z;
      outVals[i * 4 + 3] = _qOut.w;
    }
    return new THREE.QuaternionKeyframeTrack(`${targetNode}.quaternion`, times, outVals);
  };

  // Фазовое выравнивание (проверено по кинематике костей GLB):
  // В исходном LegLF касание земли ≈ 0.50, середина опоры ≈ 0.70, толчок ≈ 0.90.
  // В исходном LegLH касание земли ≈ 0.00, середина опоры ≈ 0.20, толчок ≈ 0.40.
  // => Пара A (FL + HR): FL со сдвигом +0.50, HR со сдвигом 0.00  -> касаются и толкаются ВМЕСТЕ!
  // => Пара B (FR + HL): FR со сдвигом  0.00, HL со сдвигом +0.50 -> зеркально через пол-цикла!
  const replacedNames = new Set<string>([
    'WingedLionBodyPivot.position',
    'WingedLionBodyPivot.quaternion',
  ]);
  const newTracks: THREE.KeyframeTrack[] = [];

  for (let seg = 1; seg <= 3; seg++) {
    const src = frontSrc[seg - 1]!;
    newTracks.push(makePairedLegTrack(`LegLF_${seg}`, src, 0.5));
    newTracks.push(makePairedLegTrack(`LegRF_${seg}`, src, 0.0));
    replacedNames.add(`LegLF_${seg}.quaternion`);
    replacedNames.add(`LegRF_${seg}.quaternion`);
  }
  for (let seg = 1; seg <= 4; seg++) {
    const src = hindSrc[seg - 1]!;
    newTracks.push(makePairedLegTrack(`LegRH_${seg}`, src, 0.0));
    newTracks.push(makePairedLegTrack(`LegLH_${seg}`, src, 0.5));
    replacedNames.add(`LegRH_${seg}.quaternion`);
    replacedNames.add(`LegLH_${seg}.quaternion`);
  }

  // Сохраняем базовые X/Z смещения корпуса из исходного клипа
  const origBpPos = source.tracks.find((tr) => tr.name === 'WingedLionBodyPivot.position');
  const baseX = origBpPos ? origBpPos.values[0] : 0;
  const baseZ = origBpPos ? origBpPos.values[2] : 0;

  const bpPosVals = new Float32Array(frameCount * 3);
  const bpQuatVals = new Float32Array(frameCount * 4);
  for (let i = 0; i < frameCount; i++) {
    const p = i / (frameCount - 1);
    const w = p * Math.PI * 2;
    // Двухтактный пружинящий ход: лёгкое приседание при опоре каждой диагональной пары (p≈0.18 и 0.68)
    // и упругий взлёт корпуса на фазе толчка (p≈0.43 и 0.93).
    const bpY = 0.842 - 0.038 * Math.cos(2 * w - 0.9);
    bpPosVals[i * 3] = baseX;
    bpPosVals[i * 3 + 1] = bpY;
    bpPosVals[i * 3 + 2] = baseZ;

    // Лёгкий атлетичный наклон корпуса вперёд + живой контр-крен и разворот плеч в ритме диагоналей
    const pitchX = 0.032 + 0.026 * Math.cos(2 * w - 0.55);
    const rollZ = 0.028 * Math.sin(w);
    const yawY = 0.032 * Math.cos(w);
    _eulerTmp.set(pitchX, yawY, rollZ, 'YXZ');
    _qOut.setFromEuler(_eulerTmp);
    bpQuatVals[i * 4] = _qOut.x;
    bpQuatVals[i * 4 + 1] = _qOut.y;
    bpQuatVals[i * 4 + 2] = _qOut.z;
    bpQuatVals[i * 4 + 3] = _qOut.w;
  }
  newTracks.push(new THREE.VectorKeyframeTrack('WingedLionBodyPivot.position', times, bpPosVals));
  newTracks.push(new THREE.QuaternionKeyframeTrack('WingedLionBodyPivot.quaternion', times, bpQuatVals));

  // Остальные треки (голова, шея, хвост) переносим без изменений, но без старых крыльев/перьев
  for (const tr of source.tracks) {
    if (replacedNames.has(tr.name)) continue;
    if (tr.name.startsWith('LionWing') || tr.name.startsWith('Feather_')) continue;
    newTracks.push(tr);
  }

  return new THREE.AnimationClip(source.name, duration, newTracks);
}

export function loadWingedLionTemplate(
  loader = new GLTFLoader()
): Promise<WingedLionGlbTemplate> {
  if (cachedTemplatePromise) return cachedTemplatePromise;
  cachedTemplatePromise = loader
    .loadAsync(WINGED_LION_GLB_URL)
    .then((gltf) => {
      const rawAnimations = gltf.animations || [];
      const animations = rawAnimations.map((clip) =>
        clip.name === 'Run' ? buildDiagonalRunClip(clip) : stripOldWingTracks(clip)
      );
      const rawSummon = THREE.AnimationClip.findByName(rawAnimations, 'Summon');
      const rawDismiss = THREE.AnimationClip.findByName(rawAnimations, 'Dismiss');
      return {
        scene: gltf.scene,
        animations,
        portalSummonClip: rawSummon
          ? stripRootMotionForPortal(rawSummon, 'Summon_Portal')
          : null,
        portalDismissClip: rawDismiss
          ? stripRootMotionForPortal(rawDismiss, 'Dismiss_Portal')
          : null,
      };
    })
    .catch((err) => {
      cachedTemplatePromise = null;
      throw err;
    });
  return cachedTemplatePromise;
}

export function instantiateWingedLion(
  template: WingedLionGlbTemplate,
  opts: { castShadow?: boolean; receiveShadow?: boolean } = {}
): WingedLionGlbInstance {
  const cloned = SkeletonUtils.clone(template.scene) as THREE.Group;
  cloned.name = 'WingedLionAnimatedRoot';

  let seatNode: THREE.Object3D | null = null;
  let bodyPivot: THREE.Object3D | null = null;

  cloned.traverse((obj) => {
    if (obj.name === 'RiderSeat') seatNode = obj;
    if (obj.name === 'WingedLionBodyPivot') bodyPivot = obj;
    if (obj.name && obj.name.toLowerCase().includes('summonrift')) {
      obj.visible = false;
    }
    if ((obj as THREE.Mesh).isMesh) {
      const mesh = obj as THREE.Mesh;
      mesh.castShadow = Boolean(opts.castShadow);
      mesh.receiveShadow = Boolean(opts.receiveShadow);
      mesh.frustumCulled = false;
      const mats = Array.isArray(mesh.material) ? mesh.material : [mesh.material];
      mats.forEach((m) => {
        if (m instanceof THREE.MeshStandardMaterial) {
          m.envMapIntensity = 0.85;
          if (m.alphaTest > 0) {
            m.depthWrite = true;
            m.side = THREE.DoubleSide;
          }
        }
      });
    }
  });

  // Заменяем старые толстые крылья на тонкие крылья в стиле грифона WoW (по середине седла, с выемкой сзади)
  const wings = installWowGryphonWings(cloned, { castShadow: Boolean(opts.castShadow) });

  const mixer = new THREE.AnimationMixer(cloned);
  const actions = new Map<string, THREE.AnimationAction>();

  template.animations.forEach((clip) => {
    const act = mixer.clipAction(clip);
    const isOneShot =
      clip.name === 'TakeOff' ||
      clip.name === 'Land' ||
      clip.name === 'Summon' ||
      clip.name === 'Dismiss';
    act.setLoop(
      isOneShot ? THREE.LoopOnce : THREE.LoopRepeat,
      isOneShot ? 1 : Infinity
    );
    act.clampWhenFinished = isOneShot;
    actions.set(clip.name, act);
  });

  if (template.portalSummonClip) {
    const act = mixer.clipAction(template.portalSummonClip);
    act.setLoop(THREE.LoopOnce, 1);
    act.clampWhenFinished = true;
    actions.set('Summon_Portal', act);
  }
  if (template.portalDismissClip) {
    const act = mixer.clipAction(template.portalDismissClip);
    act.setLoop(THREE.LoopOnce, 1);
    act.clampWhenFinished = true;
    actions.set('Dismiss_Portal', act);
  }

  // Базовая высота седла при масштабе WINGED_LION_SCALE (Idle: BodyPivot.y=0.848 + RiderSeat.y=0.610 = 1.458)
  const baseSeatLiftY = 1.458 * WINGED_LION_SCALE - NECRO_MOUNTED_PELVIS_Y;

  return {
    root: cloned,
    mixer,
    actions,
    seatNode,
    bodyPivot,
    wings,
    activeClip: '',
    baseSeatLiftY,
    elapsedTime: 0,
    dispose: () => {
      mixer.stopAllAction();
      wings?.dispose();
    },
  };
}

/**
 * Единое обновление анимации крылатого льва:
 * обновляет скелет (`mixer`) + ВСЕГДА обновляет живую анимацию крыльев и перьев!
 */
export function updateWingedLionInstance(
  inst: WingedLionGlbInstance,
  dt: number,
  elapsed?: number
) {
  inst.elapsedTime = elapsed !== undefined ? elapsed : inst.elapsedTime + dt;
  inst.mixer.update(dt);
  if (inst.wings) {
    updateWowGryphonWings(inst.wings, inst.activeClip, dt, inst.elapsedTime);
  }
}

export function playWingedLionClip(
  inst: WingedLionGlbInstance,
  name: string,
  opts: { speed?: number; fade?: number; forceRestart?: boolean } = {}
) {
  const act = inst.actions.get(name);
  if (!act) return;
  const speed = opts.speed ?? 1.0;
  if (inst.activeClip === name && !opts.forceRestart) {
    act.timeScale = speed;
    return;
  }
  const prev = inst.activeClip ? inst.actions.get(inst.activeClip) : undefined;
  const fade = opts.fade ?? 0.18;
  act.reset();
  act.timeScale = speed;
  act.setEffectiveWeight(1);
  if (prev && prev !== act && fade > 0) {
    prev.fadeOut(fade);
    act.fadeIn(fade).play();
  } else {
    inst.actions.forEach((a, k) => {
      if (k !== name) a.stop();
    });
    act.play();
  }
  inst.activeClip = name;
}

/**
 * Вычисляет точный вертикальный сдвиг некроманта так, чтобы его таз совпадал с живой точкой RiderSeat.
 */
export function computeWingedLionSeatOffsetY(
  inst: WingedLionGlbInstance,
  fallbackLift = inst.baseSeatLiftY
): number {
  if (!inst.seatNode) return fallbackLift;
  inst.root.updateMatrixWorld(true);
  inst.seatNode.getWorldPosition(_tmpSeatWorld);
  inst.root.getWorldPosition(_tmpRootWorld);
  const relY = _tmpSeatWorld.y - _tmpRootWorld.y;
  if (!Number.isFinite(relY) || relY < 0.2) return fallbackLift;
  return relY - NECRO_MOUNTED_PELVIS_Y;
}

/**
 * Возвращает небольшой наклон корпуса по X из поворота WingedLionBodyPivot (взлёт/посадка/зависание).
 */
export function computeWingedLionBodyPitchX(inst: WingedLionGlbInstance): number {
  if (!inst.bodyPivot) return 0;
  inst.bodyPivot.getWorldQuaternion(_tmpQuat);
  const euler = new THREE.Euler().setFromQuaternion(_tmpQuat, 'YXZ');
  return THREE.MathUtils.clamp(euler.x, -0.35, 0.35);
}

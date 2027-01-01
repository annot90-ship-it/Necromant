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
const _tmpSeatRootQuat = new THREE.Quaternion();
const _tmpSeatQuat = new THREE.Quaternion();
const _tmpPelvisOffset = new THREE.Vector3();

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

export function loadWingedLionTemplate(
  loader = new GLTFLoader()
): Promise<WingedLionGlbTemplate> {
  if (cachedTemplatePromise) return cachedTemplatePromise;
  cachedTemplatePromise = loader
    .loadAsync(WINGED_LION_GLB_URL)
    .then((gltf) => {
      const rawAnimations = gltf.animations || [];
      const animations = rawAnimations.map((clip) => stripOldWingTracks(clip));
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
 * Возвращает положение и ориентацию точки таза всадника относительно корня льва.
 * Учитывает полную анимацию RiderSeat (Torso -> WingedLionBodyPivot), а не только высоту седла.
 */
export function computeWingedLionSeatTransform(
  inst: WingedLionGlbInstance,
  position: THREE.Vector3,
  rotation: THREE.Euler
): boolean {
  if (!inst.seatNode) return false;
  inst.root.updateMatrixWorld(true);
  inst.seatNode.getWorldPosition(_tmpSeatWorld);
  inst.root.worldToLocal(_tmpSeatWorld);
  inst.root.getWorldQuaternion(_tmpSeatRootQuat).invert();
  inst.seatNode.getWorldQuaternion(_tmpSeatQuat);
  _tmpSeatQuat.premultiply(_tmpSeatRootQuat);

  position.copy(_tmpSeatWorld).multiplyScalar(WINGED_LION_SCALE);
  _tmpPelvisOffset.set(0, -NECRO_MOUNTED_PELVIS_Y, 0).applyQuaternion(_tmpSeatQuat);
  position.add(_tmpPelvisOffset);
  rotation.setFromQuaternion(_tmpSeatQuat, 'XYZ');
  return true;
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

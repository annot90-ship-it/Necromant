import * as THREE from 'three';
import { GLTFLoader } from 'three/examples/jsm/loaders/GLTFLoader.js';
import * as SkeletonUtils from 'three/examples/jsm/utils/SkeletonUtils.js';
import { MOUNT_CATALOG, STABLE_NPC_POS } from './constants';
import { groundHeightAt } from './arenaEnvironment';
import {
  createMountPortal,
  evaluatePortalSequence,
  MOUNT_SCALE,
  MOUNT_SEAT_LIFT,
  MountPortalHandle,
  PORTAL_SIDE_OFFSET,
} from './mountPortal';
import {
  computeWingedLionBodyPitchX,
  computeWingedLionSeatOffsetY,
  computeWingedLionSeatTransform,
  instantiateWingedLion,
  loadWingedLionTemplate,
  playWingedLionClip,
  updateWingedLionInstance,
  WINGED_LION_SCALE,
  WingedLionGlbInstance,
} from './wingedLionGlb';
import { MountId, MountPhase } from '../types/game';

const _riderSeatOffset = new THREE.Vector3();
const _riderSeatRotation = new THREE.Euler();
const _riderUpAxis = new THREE.Vector3(0, 1, 0);
const _riderPlayerYawQuat = new THREE.Quaternion();
const _riderRootRelativeQuat = new THREE.Quaternion();
const _riderSeatQuat = new THREE.Quaternion();

interface ActiveMountInstance {
  id: MountId;
  root: THREE.Group;
  mixer: THREE.AnimationMixer | null;
  actions: Map<string, THREE.AnimationAction>;
  activeClip: string;
  lion: WingedLionGlbInstance | null;
}

interface ShowcaseEntry {
  id: MountId;
  root: THREE.Group;
  mixer: THREE.AnimationMixer | null;
  lion: WingedLionGlbInstance | null;
  worldX: number;
  worldZ: number;
}

const MOUNT_GLB_URL: Partial<Record<MountId, string>> = {
  black_draft: '/models/Black_Draft_Horse.glb',
  skeleton_horse: '/models/Skeleton_Horse.glb',
};

export interface SanctuaryNpcInfo {
  id: string;
  npcId: 'stable_master' | 'quest_giver';
  name: string;
  subtitle: string;
  interactHint: string;
  x: number;
  z: number;
  y: number;
  radius: number;
}

export const QUEST_GIVER_POS = { x: 6.2, z: -12.5 };

const SHOWCASE_POSITIONS: { id: MountId; x: number; z: number }[] = [
  { id: 'black_draft', x: -1.0, z: -26.5 },
  { id: 'skeleton_horse', x: 2.3, z: -26.5 },
  { id: 'winged_lion', x: 6.2, z: -26.5 },
];

/**
 * Управляет отложенной загрузкой скакунов, Конюхом и витриной в Святилище,
 * единой хореографией портала (призыв справа, сход влево) и полётом Winged_Lion_animated.glb.
 */
export class MountManager {
  private parentGroup: THREE.Group;
  private loader = new GLTFLoader();
  private baseGltfCache = new Map<string, Promise<{ scene: THREE.Group; animations: THREE.AnimationClip[] }>>();
  private isLowPower: boolean;

  private portal: MountPortalHandle;
  private activeInstance: ActiveMountInstance | null = null;
  private loadingMount = false;
  private pendingSelectMountId: MountId | null = null;

  // Святилище: Конюх и выставочные маунты
  private stableGroup = new THREE.Group();
  private showcaseEntries: ShowcaseEntry[] = [];
  private showcaseBooted = false;
  private showcaseDisposables: { geos: THREE.BufferGeometry[]; mats: THREE.Material[] } = {
    geos: [],
    mats: [],
  };

  // Состояние маунта и полёта
  public phase: MountPhase = 'none';
  public activeMountId: MountId | null = null;
  public ownedMounts: MountId[] = [];
  public portalSeqTimer = 0;
  public isFlying = false;
  public flightAltitude = 0;
  public flightYaw = 0;
  public flightPitch = 0;
  public flightTurnRate = 0;
  public isGliding = false;
  public currentRiderClipOverride: string | null = null;
  public riderLocalOffsetX = 0;
  public riderLocalOffsetY = 0;
  public riderLocalOffsetZ = 0;
  public riderPitchX = 0;
  public riderYawY = 0;
  public riderRollZ = 0;
  public elapsed = 0;

  // Одноразовое смещение мировой позиции игрока при завершении summon/dismiss (без рывка/телепорта)
  public pendingWorldShiftX = 0;
  public pendingWorldShiftZ = 0;

  // Таймеры переходных клипов нового крылатого льва
  private lionTakeoffTimer = 0;
  private lionLandTimer = 0;
  private dismissLionPortalStarted = false;

  private onToast?: (msg: string) => void;

  constructor(
    parentGroup: THREE.Group,
    isLowPower: boolean,
    onToast?: (msg: string) => void
  ) {
    this.parentGroup = parentGroup;
    this.isLowPower = isLowPower;
    this.onToast = onToast;

    this.portal = createMountPortal(0x38bdf8, 0xa855f7);
    this.parentGroup.add(this.portal.group);

    this.stableGroup.name = 'SanctuaryStables';
    this.parentGroup.add(this.stableGroup);
    this.buildStableMasterMarker();
  }

  private buildStableMasterMarker() {
    const sy = groundHeightAt(STABLE_NPC_POS.x, STABLE_NPC_POS.z);

    // Кольцо под Конюхом
    const ringGeo = new THREE.RingGeometry(0.95, 1.25, 24);
    ringGeo.rotateX(-Math.PI / 2);
    const ringMat = new THREE.MeshBasicMaterial({
      color: 0xfbbf24,
      transparent: true,
      opacity: 0.72,
      side: THREE.DoubleSide,
      depthWrite: false,
    });
    const ring = new THREE.Mesh(ringGeo, ringMat);
    ring.position.set(STABLE_NPC_POS.x, sy + 0.08, STABLE_NPC_POS.z);
    this.stableGroup.add(ring);

    // Фигура Конюха
    const npc = new THREE.Group();
    npc.position.set(STABLE_NPC_POS.x, sy, STABLE_NPC_POS.z);
    npc.rotation.y = Math.atan2(0 - STABLE_NPC_POS.x, 0 - STABLE_NPC_POS.z);

    const cloakMat = new THREE.MeshLambertMaterial({ color: 0x3b2d1f });
    const leatherMat = new THREE.MeshLambertMaterial({ color: 0x6b4226 });
    const skinMat = new THREE.MeshLambertMaterial({ color: 0xd4a373 });
    const goldMat = new THREE.MeshBasicMaterial({ color: 0xfbbf24 });
    const lampMat = new THREE.MeshBasicMaterial({ color: 0xfde68a });

    const robeGeo = new THREE.CylinderGeometry(0.28, 0.42, 1.15, 8);
    const torsoGeo = new THREE.BoxGeometry(0.54, 0.56, 0.34);
    const headGeo = new THREE.SphereGeometry(0.21, 8, 7);
    const hatGeo = new THREE.ConeGeometry(0.28, 0.34, 8);
    const staffGeo = new THREE.CylinderGeometry(0.032, 0.038, 1.95, 6);
    const lampGeo = new THREE.OctahedronGeometry(0.14, 0);
    const postGeo = new THREE.BoxGeometry(0.18, 2.2, 0.18);
    const beamGeo = new THREE.BoxGeometry(9.6, 0.16, 0.18);

    this.showcaseDisposables.geos.push(
      ringGeo,
      robeGeo,
      torsoGeo,
      headGeo,
      hatGeo,
      staffGeo,
      lampGeo,
      postGeo,
      beamGeo
    );
    this.showcaseDisposables.mats.push(
      ringMat,
      cloakMat,
      leatherMat,
      skinMat,
      goldMat,
      lampMat
    );

    const robe = new THREE.Mesh(robeGeo, cloakMat);
    robe.position.y = 0.58;
    npc.add(robe);

    const torso = new THREE.Mesh(torsoGeo, leatherMat);
    torso.position.y = 1.25;
    npc.add(torso);

    const head = new THREE.Mesh(headGeo, skinMat);
    head.position.y = 1.72;
    npc.add(head);

    const hat = new THREE.Mesh(hatGeo, cloakMat);
    hat.position.y = 1.96;
    npc.add(hat);

    const staff = new THREE.Mesh(staffGeo, leatherMat);
    staff.position.set(0.38, 0.98, 0.22);
    npc.add(staff);

    const lamp = new THREE.Mesh(lampGeo, lampMat);
    lamp.position.set(0.38, 1.98, 0.22);
    npc.add(lamp);

    // Золотой маркер над Конюхом
    const marker = new THREE.Mesh(lampGeo, goldMat);
    marker.position.y = 2.65;
    marker.scale.set(1.2, 1.8, 1.2);
    marker.userData.isMarker = true;
    npc.add(marker);

    this.stableGroup.add(npc);

    // Коновязь позади 3 выставочных маунтов
    const railY = groundHeightAt(2.4, -28.4);
    for (const px of [-2.2, 2.4, 7.0]) {
      const post = new THREE.Mesh(postGeo, leatherMat);
      post.position.set(px, railY + 1.0, -28.4);
      this.stableGroup.add(post);
    }
    const beam = new THREE.Mesh(beamGeo, cloakMat);
    beam.position.set(2.4, railY + 1.35, -28.4);
    this.stableGroup.add(beam);

    // Хранитель Святилища (NPC с квестом) — лёгкая фигура с золотым знаком над головой
    const qy = groundHeightAt(QUEST_GIVER_POS.x, QUEST_GIVER_POS.z);
    const qRingMat = new THREE.MeshBasicMaterial({
      color: 0xf59e0b,
      transparent: true,
      opacity: 0.72,
      side: THREE.DoubleSide,
      depthWrite: false,
    });
    const qRobeMat = new THREE.MeshLambertMaterial({ color: 0x1e3a5f });
    const qTrimMat = new THREE.MeshLambertMaterial({ color: 0x94a3b8 });
    this.showcaseDisposables.mats.push(qRingMat, qRobeMat, qTrimMat);

    const qRing = new THREE.Mesh(ringGeo, qRingMat);
    qRing.position.set(QUEST_GIVER_POS.x, qy + 0.08, QUEST_GIVER_POS.z);
    this.stableGroup.add(qRing);

    const qNpc = new THREE.Group();
    qNpc.position.set(QUEST_GIVER_POS.x, qy, QUEST_GIVER_POS.z);
    qNpc.rotation.y = Math.atan2(0 - QUEST_GIVER_POS.x, 0 - QUEST_GIVER_POS.z);

    const qRobe = new THREE.Mesh(robeGeo, qRobeMat);
    qRobe.position.y = 0.58;
    qNpc.add(qRobe);

    const qTorso = new THREE.Mesh(torsoGeo, qTrimMat);
    qTorso.position.y = 1.25;
    qNpc.add(qTorso);

    const qHead = new THREE.Mesh(headGeo, skinMat);
    qHead.position.y = 1.72;
    qNpc.add(qHead);

    const qHood = new THREE.Mesh(hatGeo, qRobeMat);
    qHood.position.y = 1.98;
    qNpc.add(qHood);

    const qStaff = new THREE.Mesh(staffGeo, qTrimMat);
    qStaff.position.set(-0.38, 0.98, 0.2);
    qNpc.add(qStaff);

    const qMarker = new THREE.Mesh(lampGeo, goldMat);
    qMarker.position.y = 2.75;
    qMarker.scale.set(1.1, 2.2, 1.1);
    qMarker.userData.isMarker = true;
    qNpc.add(qMarker);

    this.stableGroup.add(qNpc);
  }

  public getNpcs(): SanctuaryNpcInfo[] {
    return [
      {
        id: 'npc_stable_master',
        npcId: 'stable_master',
        name: 'Конюх',
        subtitle: 'Мастер скакунов',
        interactHint: 'Нажмите ещё раз или G, чтобы открыть конюшню',
        x: STABLE_NPC_POS.x,
        z: STABLE_NPC_POS.z,
        y: groundHeightAt(STABLE_NPC_POS.x, STABLE_NPC_POS.z),
        radius: 2.0,
      },
      {
        id: 'npc_quest_giver',
        npcId: 'quest_giver',
        name: 'Хранитель Святилища',
        subtitle: 'Наставник · Задания',
        interactHint: 'Исследуйте биомы вокруг Святилища и победите боссов на берегу',
        x: QUEST_GIVER_POS.x,
        z: QUEST_GIVER_POS.z,
        y: groundHeightAt(QUEST_GIVER_POS.x, QUEST_GIVER_POS.z),
        radius: 2.0,
      },
    ];
  }

  private loadBaseGltf(url: string): Promise<{ scene: THREE.Group; animations: THREE.AnimationClip[] }> {
    const cached = this.baseGltfCache.get(url);
    if (cached) return cached;
    const p = this.loader.loadAsync(url).then((gltf) => ({
      scene: gltf.scene,
      animations: gltf.animations || [],
    }));
    this.baseGltfCache.set(url, p);
    return p;
  }

  /**
   * Отложенная последовательная загрузка витрины из 3 маунтов рядом с Конюхом в Святилище.
   * Не скачиваем 14.5 МБ GLB на телефонах и слабом/программном WebGL, чтобы избежать вылетов и фризов.
   */
  public ensureShowcaseLoaded() {
    if (this.showcaseBooted || this.isLowPower) return;
    this.showcaseBooted = true;

    void (async () => {
      for (const item of SHOWCASE_POSITIONS) {
        if (!this.stableGroup.parent) return;
        try {
          const inst = await this.createMountInstance(item.id);
          if (!this.stableGroup.parent) return;
          const gy = groundHeightAt(item.x, item.z);
          inst.root.position.set(item.x, gy, item.z);
          inst.root.scale.setScalar(inst.lion ? WINGED_LION_SCALE : MOUNT_SCALE);
          inst.root.rotation.y = Math.atan2(0 - item.x, 4 - item.z) * 0.35;
          if (inst.lion) {
            playWingedLionClip(inst.lion, 'Idle', { fade: 0 });
          } else {
            const idleAct = inst.actions.get('Idle');
            if (idleAct) {
              idleAct.setLoop(THREE.LoopRepeat, Infinity);
              idleAct.play();
            }
          }
          this.stableGroup.add(inst.root);
          this.showcaseEntries.push({
            id: item.id,
            root: inst.root,
            mixer: inst.mixer,
            lion: inst.lion,
            worldX: item.x,
            worldZ: item.z,
          });
        } catch {
          // Не фатально при медленном соединении
        }
        await new Promise((r) => setTimeout(r, 40));
      }
    })();
  }

  private async createMountInstance(id: MountId): Promise<ActiveMountInstance> {
    if (id === 'winged_lion') {
      const tpl = await loadWingedLionTemplate(this.loader);
      const lion = instantiateWingedLion(tpl, {
        castShadow: !this.isLowPower,
        receiveShadow: !this.isLowPower,
      });
      return {
        id,
        root: lion.root,
        mixer: lion.mixer,
        actions: lion.actions,
        activeClip: '',
        lion,
      };
    }

    const url = MOUNT_GLB_URL[id]!;
    const base = await this.loadBaseGltf(url);
    const cloned = SkeletonUtils.clone(base.scene) as THREE.Group;

    // Скрываем встроенный центральный SummonRift, чтобы общий портал справа/под маунтом управлял эффектом
    cloned.traverse((obj) => {
      if (obj.name && obj.name.toLowerCase().includes('summonrift')) {
        obj.visible = false;
      }
      if ((obj as THREE.Mesh).isMesh) {
        const mesh = obj as THREE.Mesh;
        mesh.castShadow = false;
        mesh.receiveShadow = false;
        const mats = Array.isArray(mesh.material) ? mesh.material : [mesh.material];
        mats.forEach((m) => {
          if (m instanceof THREE.MeshStandardMaterial) {
            if (m.name === 'soul_fire') {
              m.color = new THREE.Color(0x66e0ff);
              m.emissive = new THREE.Color(0x1ea8ff);
              m.emissiveIntensity = 1.6;
            } else if (m.name === 'coat') {
              m.roughness = 0.45;
            } else if (m.name === 'metal') {
              m.metalness = 0.85;
              m.roughness = 0.3;
            }
          }
        });
      }
    });

    const mixer = new THREE.AnimationMixer(cloned);
    const actions = new Map<string, THREE.AnimationAction>();
    base.animations.forEach((clip) => {
      const act = mixer.clipAction(clip);
      act.setLoop(THREE.LoopRepeat, Infinity);
      actions.set(clip.name, act);
    });

    return {
      id,
      root: cloned,
      mixer,
      actions,
      activeClip: '',
      lion: null,
    };
  }

  public isNearStable(px: number, pz: number): boolean {
    const dx = px - (STABLE_NPC_POS.x + 3.0);
    const dz = pz - STABLE_NPC_POS.z;
    return dx * dx + dz * dz <= 16 * 16;
  }

  public getActiveSpec() {
    if (!this.activeMountId) return null;
    return MOUNT_CATALOG.find((m) => m.id === this.activeMountId) ?? null;
  }

  public requestSelectMount(id: MountId) {
    if (!this.ownedMounts.includes(id)) return;
    if (this.phase === 'mounted' && this.activeMountId !== id) {
      this.pendingSelectMountId = id;
      this.startDismiss();
      return;
    }
    if (this.phase === 'summoning' || this.phase === 'dismissing') {
      this.pendingSelectMountId = id;
      return;
    }
    this.activeMountId = id;
  }

  public toggleSummonOrDismiss(requestedId?: MountId) {
    if (this.phase === 'summoning' || this.phase === 'dismissing' || this.loadingMount) {
      return;
    }
    const targetId = requestedId ?? this.activeMountId;
    if (!targetId || !this.ownedMounts.includes(targetId)) {
      this.onToast?.('Сначала купите скакуна у Конюха в Святилище!');
      return;
    }

    if (this.phase === 'mounted') {
      if (requestedId && requestedId !== this.activeMountId) {
        this.pendingSelectMountId = requestedId;
      }
      this.startDismiss();
    } else {
      this.activeMountId = targetId;
      this.startSummon(targetId);
    }
  }

  public beginFlight() {
    if (this.phase !== 'mounted' || this.activeMountId !== 'winged_lion') return;
    if (!this.isFlying) {
      this.isFlying = true;
      this.flightAltitude = Math.max(0.85, this.flightAltitude);
      this.lionTakeoffTimer = 1.05;
      this.lionLandTimer = 0;
    }
  }

  private async startSummon(id: MountId) {
    this.loadingMount = true;
    try {
      if (!this.activeInstance || this.activeInstance.id !== id) {
        this.disposeActiveInstance();
        this.activeInstance = await this.createMountInstance(id);
        this.parentGroup.add(this.activeInstance.root);
      }
      this.activeInstance.root.visible = false;
      if (this.activeInstance.lion) {
        playWingedLionClip(this.activeInstance.lion, 'Summon_Portal', {
          speed: 1.0,
          fade: 0,
          forceRestart: true,
        });
      } else {
        this.playInstanceClip(this.activeInstance, 'Idle');
      }
      this.phase = 'summoning';
      this.portalSeqTimer = 0;
      this.isFlying = false;
      this.flightAltitude = 0;
      this.flightPitch = 0;
      this.flightTurnRate = 0;
      this.lionTakeoffTimer = 0;
      this.lionLandTimer = 0;
      this.dismissLionPortalStarted = false;
      this.onToast?.(`Призыв: ${this.getActiveSpec()?.name ?? ''} (портал справа)`);
    } catch {
      this.onToast?.('Не удалось загрузить модель маунта.');
    } finally {
      this.loadingMount = false;
    }
  }

  public startDismiss() {
    if (this.phase !== 'mounted') return;
    this.isFlying = false;
    this.flightAltitude = 0;
    this.flightPitch = 0;
    this.flightTurnRate = 0;
    this.lionTakeoffTimer = 0;
    this.lionLandTimer = 0;
    this.dismissLionPortalStarted = false;
    this.phase = 'dismissing';
    this.portalSeqTimer = 0;
    if (this.activeInstance) {
      if (this.activeInstance.lion) {
        // Крылья сложены, пока некромант безопасно спешивается влево
        playWingedLionClip(this.activeInstance.lion, 'Idle_Folded', {
          speed: 1.0,
          fade: 0.15,
        });
      } else {
        this.playInstanceClip(this.activeInstance, 'Idle');
      }
    }
    this.onToast?.('Некромант спешивается влево, затем маунт уходит в портал');
  }

  public forceReset() {
    this.phase = 'none';
    this.isFlying = false;
    this.flightAltitude = 0;
    this.flightPitch = 0;
    this.flightTurnRate = 0;
    this.portalSeqTimer = 0;
    this.lionTakeoffTimer = 0;
    this.lionLandTimer = 0;
    this.dismissLionPortalStarted = false;
    this.pendingWorldShiftX = 0;
    this.pendingWorldShiftZ = 0;
    this.currentRiderClipOverride = null;
    this.riderLocalOffsetX = 0;
    this.riderLocalOffsetY = 0;
    this.riderPitchX = 0;
    this.riderRollZ = 0;
    this.portal.setState(0, 0);
    if (this.activeInstance) {
      this.activeInstance.root.visible = false;
    }
  }

  public consumeWorldShift(out: { x: number; z: number }): boolean {
    if (this.pendingWorldShiftX === 0 && this.pendingWorldShiftZ === 0) {
      return false;
    }
    out.x = this.pendingWorldShiftX;
    out.z = this.pendingWorldShiftZ;
    this.pendingWorldShiftX = 0;
    this.pendingWorldShiftZ = 0;
    return true;
  }

  private playInstanceClip(inst: ActiveMountInstance, name: string, speed = 1.0) {
    if (inst.lion) {
      playWingedLionClip(inst.lion, name, { speed });
      inst.activeClip = inst.lion.activeClip;
      return;
    }
    const act = inst.actions.get(name);
    if (!act) return;
    if (inst.activeClip !== name) {
      inst.actions.forEach((a, k) => {
        if (k !== name) a.stop();
      });
      act.reset();
      act.play();
      inst.activeClip = name;
    }
    act.timeScale = speed;
  }

  public update(
    dt: number,
    playerX: number,
    playerGroundY: number,
    playerZ: number,
    playerYaw: number,
    isMoving: boolean,
    isSprinting: boolean,
    isAirborneJump: boolean,
    climbInput: number, // +1 Space, -1 X/C
    mousePitch: number, // camera/flight pitch rad
    turnRate: number
  ) {
    this.elapsed += dt;

    // Витрина в Святилище обновляется только рядом с городом
    const showStable = Math.hypot(playerX, playerZ) < 62;
    this.stableGroup.visible = showStable;
    if (showStable) {
      for (const s of this.showcaseEntries) {
        if (s.lion) updateWingedLionInstance(s.lion, dt, this.elapsed);
        else if (s.mixer) s.mixer.update(dt);
      }
    }

    const inst = this.activeInstance;
    this.currentRiderClipOverride = null;
    this.riderLocalOffsetX = 0;
    this.riderLocalOffsetY = 0;
    this.riderPitchX = 0;
    this.riderRollZ = 0;
    this.isGliding = false;

    const pCos = Math.cos(playerYaw);
    const pSin = Math.sin(playerYaw);
    // В локальной +Z-forward системе Three.js: +X = СЛЕВА (pCos, 0, -pSin), -X = СПРАВА (-pCos, 0, pSin).
    const leftDirX = pCos;
    const leftDirZ = -pSin;
    const portalTint =
      this.activeMountId === 'winged_lion'
        ? 0xfbbf24
        : this.activeMountId === 'black_draft'
          ? 0xa855f7
          : 0x38bdf8;

    const seatLift = inst?.lion ? inst.lion.baseSeatLiftY : MOUNT_SEAT_LIFT;

    if (this.phase === 'summoning' && inst) {
      this.portalSeqTimer += dt;
      const pose = evaluatePortalSequence(
        'summon',
        this.portalSeqTimer,
        seatLift,
        PORTAL_SIDE_OFFSET
      );

      // Преобразуем локальные смещения X (вправо = -X) в мировые координаты
      const portalWX = playerX + leftDirX * pose.portalOffsetX;
      const portalWZ = playerZ + leftDirZ * pose.portalOffsetX;
      const mountWX = playerX + leftDirX * pose.mountOffsetX;
      const mountWZ = playerZ + leftDirZ * pose.mountOffsetX;

      this.portal.group.position.set(portalWX, playerGroundY, portalWZ);
      this.portal.setState(pose.portalOpen, this.elapsed, portalTint);

      const baseScale = inst.lion ? WINGED_LION_SCALE : MOUNT_SCALE;
      inst.root.visible = pose.mountVisible;
      inst.root.position.set(mountWX, playerGroundY + pose.mountOffsetY, mountWZ);
      inst.root.rotation.set(0, playerYaw, 0);
      inst.root.scale.set(baseScale, baseScale * pose.mountScaleY, baseScale);
      if (inst.lion) {
        if (this.portalSeqTimer < 1.85) {
          playWingedLionClip(inst.lion, 'Summon_Portal', { speed: 1.0, fade: 0.1 });
        } else {
          // После выхода из портала крылья аккуратно складываются, пока некромант садится в седло
          playWingedLionClip(inst.lion, 'Idle_Folded', { speed: 1.0, fade: 0.25 });
        }
      }
      if (inst.lion) updateWingedLionInstance(inst.lion, dt, this.elapsed);
      else if (inst.mixer) inst.mixer.update(dt);

      this.riderLocalOffsetX = pose.riderOffsetX;
      this.riderLocalOffsetY = pose.riderOffsetY;
      this.currentRiderClipOverride = pose.riderClip;

      if (pose.done) {
        // Сдвигаем корень игрока туда, где он уже сидит в седле справа — ZERO телепорт!
        this.pendingWorldShiftX += leftDirX * pose.finishLocalShiftX;
        this.pendingWorldShiftZ += leftDirZ * pose.finishLocalShiftX;
        this.phase = 'mounted';
        this.portal.setState(0, this.elapsed);
        this.riderLocalOffsetX = 0;
        this.riderLocalOffsetY = seatLift;
        this.currentRiderClipOverride = 'Mounted_Idle';
      }
      return;
    }

    if (this.phase === 'dismissing' && inst) {
      this.portalSeqTimer += dt;
      const pose = evaluatePortalSequence(
        'dismiss',
        this.portalSeqTimer,
        seatLift,
        PORTAL_SIDE_OFFSET
      );

      const portalWX = playerX + leftDirX * pose.portalOffsetX;
      const portalWZ = playerZ + leftDirZ * pose.portalOffsetX;
      const mountWX = playerX + leftDirX * pose.mountOffsetX;
      const mountWZ = playerZ + leftDirZ * pose.mountOffsetX;

      this.portal.group.position.set(portalWX, playerGroundY, portalWZ);
      this.portal.setState(pose.portalOpen, this.elapsed, portalTint);

      const baseScale = inst.lion ? WINGED_LION_SCALE : MOUNT_SCALE;
      inst.root.visible = pose.mountVisible;
      inst.root.position.set(mountWX, playerGroundY + pose.mountOffsetY, mountWZ);
      inst.root.rotation.set(0, playerYaw, 0);
      inst.root.scale.set(baseScale, baseScale * pose.mountScaleY, baseScale);
      if (inst.lion) {
        if (this.portalSeqTimer >= 1.35 && !this.dismissLionPortalStarted) {
          this.dismissLionPortalStarted = true;
          playWingedLionClip(inst.lion, 'Dismiss_Portal', {
            speed: 1.0,
            fade: 0.16,
            forceRestart: true,
          });
        }
      }
      if (inst.lion) updateWingedLionInstance(inst.lion, dt, this.elapsed);
      else if (inst.mixer) inst.mixer.update(dt);

      this.riderLocalOffsetX = pose.riderOffsetX;
      this.riderLocalOffsetY = pose.riderOffsetY;
      this.currentRiderClipOverride = pose.riderClip;

      if (pose.done) {
        // Сдвигаем корень игрока туда, где он уже стоит слева от портала — ZERO телепорт!
        this.pendingWorldShiftX += leftDirX * pose.finishLocalShiftX;
        this.pendingWorldShiftZ += leftDirZ * pose.finishLocalShiftX;
        this.phase = 'none';
        this.dismissLionPortalStarted = false;
        this.portal.setState(0, this.elapsed);
        inst.root.visible = false;
        this.riderLocalOffsetX = 0;
        this.riderLocalOffsetY = 0;
        this.currentRiderClipOverride = null;
        if (this.pendingSelectMountId) {
          this.activeMountId = this.pendingSelectMountId;
          this.pendingSelectMountId = null;
        }
      }
      return;
    }

    this.portal.setState(0, this.elapsed);

    if (this.phase === 'mounted' && inst) {
      const canFly = this.activeMountId === 'winged_lion';
      if (canFly && this.isFlying) {
        this.flightAltitude = Math.max(
          0,
          Math.min(68, this.flightAltitude + climbInput * 10.5 * dt)
        );
        if (this.flightAltitude <= 0.08 && climbInput <= 0) {
          this.flightAltitude = 0;
          this.isFlying = false;
          this.lionTakeoffTimer = 0;
          this.lionLandTimer = 1.0;
        }
      }

      if (this.lionTakeoffTimer > 0) this.lionTakeoffTimer = Math.max(0, this.lionTakeoffTimer - dt);
      if (this.lionLandTimer > 0) this.lionLandTimer = Math.max(0, this.lionLandTimer - dt);

      const mountWorldY = playerGroundY + this.flightAltitude;
      inst.root.visible = true;
      inst.root.position.set(playerX, mountWorldY, playerZ);
      inst.root.rotation.set(0, playerYaw, 0);
      inst.root.scale.setScalar(inst.lion ? WINGED_LION_SCALE : MOUNT_SCALE);

      let clipName = 'Idle';
      let riderClip = 'Mounted_Idle';
      let clipSpeed = isSprinting ? 1.18 : 1.0;

      if (inst.lion) {
        if (canFly && this.isFlying) {
          if (this.lionTakeoffTimer > 0) {
            clipName = 'TakeOff';
            riderClip = 'Mounted_Idle';
            clipSpeed = 1.15;
          } else if (isMoving) {
            const gliding = mousePitch < -0.18;
            this.isGliding = gliding;
            clipName = gliding ? 'Glide' : 'Fly';
            riderClip = gliding ? 'Mounted_Idle' : 'Mounted_Gallop';
            clipSpeed = gliding ? 1.0 : isSprinting ? 1.25 : 1.05;
          } else {
            clipName = 'Hover';
            riderClip = 'Mounted_Idle';
            clipSpeed = 1.0;
          }
        } else if (this.lionLandTimer > 0) {
          clipName = 'Land';
          riderClip = 'Mounted_Idle';
          clipSpeed = 1.25;
        } else if (isAirborneJump) {
          clipName = 'TakeOff';
          riderClip = 'Mounted_Idle';
          clipSpeed = 1.15;
        } else if (isMoving && isSprinting) {
          clipName = 'Run';
          riderClip = 'Mounted_Gallop';
          clipSpeed = 1.12;
        } else if (isMoving) {
          clipName = 'Walk';
          riderClip = 'Mounted_Walk';
          clipSpeed = 1.0;
        } else {
          clipName = 'Idle_Folded';
          riderClip = 'Mounted_Idle';
          clipSpeed = 1.0;
        }
      } else {
        if (isAirborneJump) {
          clipName = 'Jump';
          riderClip = 'Mounted_Jump';
        } else if (isMoving && isSprinting) {
          clipName = 'Gallop';
          riderClip = 'Mounted_Gallop';
        } else if (isMoving) {
          clipName = 'Walk';
          riderClip = 'Mounted_Walk';
        }
      }

      this.playInstanceClip(inst, clipName, clipSpeed);
      if (inst.lion) updateWingedLionInstance(inst.lion, dt, this.elapsed);
      else if (inst.mixer) inst.mixer.update(dt);

      let liveSeatLift = seatLift;
      let hasAnimatedSeatTransform = false;
      let flightRollZ = 0;
      this.riderPitchX = 0;
      this.riderYawY = 0;
      this.riderRollZ = 0;
      if (inst.lion) {
        this.flightTurnRate = THREE.MathUtils.lerp(
          this.flightTurnRate,
          turnRate,
          Math.min(1, dt * 8)
        );
        liveSeatLift = computeWingedLionSeatOffsetY(inst.lion, seatLift);
        const bodyPitch = computeWingedLionBodyPitchX(inst.lion);
        // mousePitch = flightPitch: > 0 вверх (нос льва вверх = -X в Three.js), < 0 вниз (пике = +X).
        const targetLionPitchX =
          this.isFlying && isMoving
            ? THREE.MathUtils.clamp(-mousePitch * 0.72, -0.58, 0.58)
            : this.isFlying
              ? THREE.MathUtils.clamp(-mousePitch * 0.25, -0.18, 0.18)
              : 0;
        flightRollZ = this.isFlying
          ? THREE.MathUtils.clamp(this.flightTurnRate * 0.24, -0.34, 0.34)
          : 0;

        // Сначала задаём фактический наклон корня льва, затем переносим его из локальной системы маунта
        // в локальную систему игрока (у игрока уже есть тот же yaw, но нет pitch/roll маунта).
        inst.root.rotation.set(targetLionPitchX, playerYaw, flightRollZ);
        hasAnimatedSeatTransform = computeWingedLionSeatTransform(
          inst.lion,
          _riderSeatOffset,
          _riderSeatRotation
        );
        if (hasAnimatedSeatTransform) {
          _riderPlayerYawQuat.setFromAxisAngle(_riderUpAxis, playerYaw).invert();
          _riderRootRelativeQuat.copy(inst.root.quaternion).premultiply(_riderPlayerYawQuat);
          _riderSeatOffset.applyQuaternion(_riderRootRelativeQuat);
          _riderSeatQuat.setFromEuler(_riderSeatRotation).premultiply(_riderRootRelativeQuat);
          _riderSeatRotation.setFromQuaternion(_riderSeatQuat, 'XYZ');
        }

        this.riderPitchX = (hasAnimatedSeatTransform ? _riderSeatRotation.x : bodyPitch * 0.45) +
          (hasAnimatedSeatTransform ? 0 : (clipName === 'TakeOff' ? 0.1 : 0)) +
          (hasAnimatedSeatTransform ? 0 : targetLionPitchX * 0.6);
        this.riderYawY = hasAnimatedSeatTransform ? _riderSeatRotation.y : 0;
        this.riderRollZ = hasAnimatedSeatTransform ? _riderSeatRotation.z : flightRollZ;
      }

      this.riderLocalOffsetX = hasAnimatedSeatTransform ? _riderSeatOffset.x : 0;
      // player.root уже поднимается на flightAltitude в GameEngine; здесь только локальная высота седла.
      this.riderLocalOffsetY = hasAnimatedSeatTransform ? _riderSeatOffset.y : liveSeatLift;
      this.riderLocalOffsetZ = hasAnimatedSeatTransform ? _riderSeatOffset.z : 0;
      this.currentRiderClipOverride = riderClip;
    }
  }

  private disposeActiveInstance() {
    if (!this.activeInstance) return;
    this.parentGroup.remove(this.activeInstance.root);
    if (this.activeInstance.lion) this.activeInstance.lion.dispose();
    else this.activeInstance.mixer?.stopAllAction();
    this.activeInstance = null;
  }

  public dispose() {
    this.disposeActiveInstance();
    this.portal.dispose();
    this.parentGroup.remove(this.portal.group);
    for (const s of this.showcaseEntries) {
      this.stableGroup.remove(s.root);
      if (s.lion) s.lion.dispose();
      else s.mixer?.stopAllAction();
    }
    this.showcaseEntries = [];
    this.showcaseDisposables.geos.forEach((g) => g.dispose());
    this.showcaseDisposables.mats.forEach((m) => m.dispose());
    this.parentGroup.remove(this.stableGroup);
  }
}

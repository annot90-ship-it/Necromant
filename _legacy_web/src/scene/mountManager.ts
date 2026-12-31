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
  buildWingedLionRig,
  disposeWingedLionRig,
  updateWingedLionAnimation,
  WingedLionAnimMode,
  WingedLionRig,
} from './wingedLionBuilder';
import { MountId, MountPhase } from '../types/game';

interface ActiveMountInstance {
  id: MountId;
  root: THREE.Group;
  mixer: THREE.AnimationMixer | null;
  actions: Map<string, THREE.AnimationAction>;
  activeClip: string;
  wingRig: WingedLionRig | null;
}

interface ShowcaseEntry {
  id: MountId;
  root: THREE.Group;
  mixer: THREE.AnimationMixer | null;
  wingRig: WingedLionRig | null;
  worldX: number;
  worldZ: number;
}

const MOUNT_GLB_URL: Partial<Record<MountId, string>> = {
  black_draft: '/models/Black_Draft_Horse.glb',
  skeleton_horse: '/models/Skeleton_Horse.glb',
};

const SHOWCASE_POSITIONS: { id: MountId; x: number; z: number }[] = [
  { id: 'black_draft', x: -1.0, z: -26.5 },
  { id: 'skeleton_horse', x: 2.3, z: -26.5 },
  { id: 'winged_lion', x: 6.2, z: -26.5 },
];

/**
 * Manages lazy-loaded mounts, the Sanctuary Stable Master & showcase samples,
 * unified right-side portal summon/dismiss choreography, and Winged Lion-Griffon flight state.
 */
export class MountManager {
  private parentGroup: THREE.Group;
  private loader = new GLTFLoader();
  private baseGltfCache = new Map<string, Promise<{ scene: THREE.Group; animations: THREE.AnimationClip[] }>>();
  private isLowPower: boolean;

  private portal: MountPortalHandle;
  private activeInstance: ActiveMountInstance | null = null;
  private loadingMount = false;

  // Sanctuary Stable Master NPC post & showcase sample mounts
  private stableGroup = new THREE.Group();
  private showcaseEntries: ShowcaseEntry[] = [];
  private showcaseBooted = false;
  private showcaseDisposables: { geos: THREE.BufferGeometry[]; mats: THREE.Material[] } = {
    geos: [],
    mats: [],
  };

  // Mount & flight state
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
  public riderPitchX = 0;
  public riderRollZ = 0;
  public elapsed = 0;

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

    // Pedestal ring beneath Stable Master (Конюх)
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

    // Stylized Stable Master figure (composite low-poly silhouette: cloak, torso, head, lantern staff)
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

    // Floating golden diamond marker above Конюх
    const marker = new THREE.Mesh(lampGeo, goldMat);
    marker.position.y = 2.65;
    marker.scale.set(1.2, 1.8, 1.2);
    marker.userData.isMarker = true;
    npc.add(marker);

    this.stableGroup.add(npc);

    // Wooden hitching rail behind the 3 showcase mounts
    const railY = groundHeightAt(2.4, -28.4);
    for (const px of [-2.2, 2.4, 7.0]) {
      const post = new THREE.Mesh(postGeo, leatherMat);
      post.position.set(px, railY + 1.0, -28.4);
      this.stableGroup.add(post);
    }
    const beam = new THREE.Mesh(beamGeo, cloakMat);
    beam.position.set(2.4, railY + 1.35, -28.4);
    this.stableGroup.add(beam);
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
   * Lazily spawns the 3 live showcase mounts beside the Stable Master in the Sanctuary
   * without blocking initial game boot on mobile!
   */
  public ensureShowcaseLoaded() {
    if (this.showcaseBooted) return;
    this.showcaseBooted = true;

    for (const item of SHOWCASE_POSITIONS) {
      this.createMountInstance(item.id)
        .then((inst) => {
          const gy = groundHeightAt(item.x, item.z);
          inst.root.position.set(item.x, gy, item.z);
          inst.root.scale.setScalar(MOUNT_SCALE);
          inst.root.rotation.y = Math.atan2(0 - item.x, 4 - item.z) * 0.35; // face gently toward plaza
          const idleAct = inst.actions.get('Idle');
          if (idleAct) {
            idleAct.setLoop(THREE.LoopRepeat, Infinity);
            idleAct.play();
          }
          this.stableGroup.add(inst.root);
          this.showcaseEntries.push({
            id: item.id,
            root: inst.root,
            mixer: inst.mixer,
            wingRig: inst.wingRig,
            worldX: item.x,
            worldZ: item.z,
          });
        })
        .catch(() => {
          // Non-fatal on slow mobile connections
        });
    }
  }

  private async createMountInstance(id: MountId): Promise<ActiveMountInstance> {
    if (id === 'winged_lion') {
      const wingRig = buildWingedLionRig(this.isLowPower);
      return {
        id,
        root: wingRig.root,
        mixer: null,
        actions: new Map(),
        activeClip: '',
        wingRig,
      };
    }

    const url = MOUNT_GLB_URL[id]!;
    const base = await this.loadBaseGltf(url);
    const cloned = SkeletonUtils.clone(base.scene) as THREE.Group;

    // Hide embedded center SummonRift so our shared right-side portal owns the visual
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
      wingRig: null,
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
      this.startDismiss();
    } else {
      this.activeMountId = targetId;
      this.startSummon(targetId);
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
      this.playInstanceClip(this.activeInstance, 'Idle');
      this.phase = 'summoning';
      this.portalSeqTimer = 0;
      this.isFlying = false;
      this.flightAltitude = 0;
      this.flightPitch = 0;
      this.flightTurnRate = 0;
      this.onToast?.(`Призыв: ${this.getActiveSpec()?.name ?? ''} (портал справа)`);
    } catch {
      this.onToast?.('Не удалось загрузить модель маунта.');
    } finally {
      this.loadingMount = false;
    }
  }

  public startDismiss() {
    if (this.phase !== 'mounted') return;
    // If airborne, bring gently down to ground first before stepping off
    this.isFlying = false;
    this.flightAltitude = 0;
    this.flightPitch = 0;
    this.flightTurnRate = 0;
    this.phase = 'dismissing';
    this.portalSeqTimer = 0;
    if (this.activeInstance) {
      this.playInstanceClip(this.activeInstance, 'Idle');
    }
  }

  public forceReset() {
    this.phase = 'none';
    this.isFlying = false;
    this.flightAltitude = 0;
    this.flightPitch = 0;
    this.flightTurnRate = 0;
    this.portalSeqTimer = 0;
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

  private playInstanceClip(inst: ActiveMountInstance, name: string, speed = 1.0) {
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

    // Showcase idle updates only when player is near Sanctuary (zero cost far out on island!)
    const showStable = Math.hypot(playerX, playerZ) < 62;
    this.stableGroup.visible = showStable;
    if (showStable) {
      for (const s of this.showcaseEntries) {
        if (s.mixer) s.mixer.update(dt);
        if (s.wingRig) {
          updateWingedLionAnimation(s.wingRig, 'Idle', dt);
        }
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
    // Rider's local +X is LEFT (pCos, 0, -pSin), so local -X is RIGHT (-pCos, 0, +pSin).
    const rightDirX = -pCos;
    const rightDirZ = pSin;
    const portalWorldX = playerX + rightDirX * Math.abs(PORTAL_SIDE_OFFSET);
    const portalWorldZ = playerZ + rightDirZ * Math.abs(PORTAL_SIDE_OFFSET);
    const portalTint =
      this.activeMountId === 'winged_lion'
        ? 0xfbbf24
        : this.activeMountId === 'black_draft'
          ? 0xa855f7
          : 0x38bdf8;

    const seatLift = inst?.wingRig ? inst.wingRig.seatLiftY : MOUNT_SEAT_LIFT;

    if (this.phase === 'summoning' && inst) {
      this.portalSeqTimer += dt;
      const pose = evaluatePortalSequence(
        'summon',
        this.portalSeqTimer,
        seatLift,
        PORTAL_SIDE_OFFSET
      );
      this.portal.group.position.set(portalWorldX, playerGroundY, portalWorldZ);
      this.portal.setState(pose.portalOpen, this.elapsed, portalTint);

      inst.root.visible = pose.mountVisible;
      inst.root.position.set(portalWorldX, playerGroundY + pose.mountOffsetY, portalWorldZ);
      inst.root.rotation.set(0, playerYaw, 0);
      inst.root.scale.set(MOUNT_SCALE, MOUNT_SCALE * pose.mountScaleY, MOUNT_SCALE);
      if (inst.mixer) inst.mixer.update(dt);
      if (inst.wingRig) {
        updateWingedLionAnimation(inst.wingRig, 'Summon', dt, {
          summonWingSpread: pose.mountSpreadWings,
        });
      }

      this.riderLocalOffsetX = pose.riderOffsetX;
      this.riderLocalOffsetY = pose.riderOffsetY;
      this.currentRiderClipOverride = pose.riderClip;

      if (pose.done) {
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
      this.portal.group.position.set(portalWorldX, playerGroundY, portalWorldZ);
      this.portal.setState(pose.portalOpen, this.elapsed, portalTint);

      inst.root.visible = pose.mountVisible;
      inst.root.position.set(portalWorldX, playerGroundY + pose.mountOffsetY, portalWorldZ);
      inst.root.rotation.set(0, playerYaw, 0);
      inst.root.scale.set(MOUNT_SCALE, MOUNT_SCALE * pose.mountScaleY, MOUNT_SCALE);
      if (inst.mixer) inst.mixer.update(dt);
      if (inst.wingRig) {
        updateWingedLionAnimation(inst.wingRig, 'Dismiss', dt);
      }

      this.riderLocalOffsetX = pose.riderOffsetX;
      this.riderLocalOffsetY = pose.riderOffsetY;
      this.currentRiderClipOverride = pose.riderClip;

      if (pose.done) {
        this.phase = 'none';
        this.portal.setState(0, this.elapsed);
        inst.root.visible = false;
        this.riderLocalOffsetX = 0;
        this.riderLocalOffsetY = 0;
        this.currentRiderClipOverride = null;
      }
      return;
    }

    this.portal.setState(0, this.elapsed);

    if (this.phase === 'mounted' && inst) {
      const canFly = this.activeMountId === 'winged_lion';
      if (canFly && this.isFlying) {
        // Apply 3D flying altitude
        this.flightAltitude = Math.max(
          0,
          Math.min(68, this.flightAltitude + climbInput * 10.5 * dt)
        );
        if (this.flightAltitude <= 0.08 && climbInput <= 0) {
          this.flightAltitude = 0;
          this.isFlying = false;
        }
      }

      const mountWorldY = playerGroundY + this.flightAltitude;
      inst.root.visible = true;
      inst.root.position.set(playerX, mountWorldY, playerZ);
      inst.root.rotation.set(0, playerYaw, 0);
      inst.root.scale.setScalar(MOUNT_SCALE);

      let horseClip = 'Idle';
      let riderClip = 'Mounted_Idle';
      let wingMode: WingedLionAnimMode = 'Idle';

      if (canFly && this.isFlying) {
        horseClip = 'Idle';
        if (isMoving) {
          wingMode = mousePitch > 0.2 ? 'Fly_Glide' : 'Fly_Forward';
          riderClip = 'Mounted_Gallop';
        } else {
          wingMode = 'Fly_Hover';
          riderClip = 'Mounted_Idle';
        }
      } else if (isAirborneJump) {
        horseClip = 'Jump';
        riderClip = 'Mounted_Jump';
        wingMode = 'Jump';
      } else if (isMoving && isSprinting) {
        horseClip = 'Gallop';
        riderClip = 'Mounted_Gallop';
        wingMode = 'Gallop';
      } else if (isMoving) {
        horseClip = 'Walk';
        riderClip = 'Mounted_Walk';
        wingMode = 'Walk';
      }

      this.playInstanceClip(inst, horseClip, isSprinting ? 1.18 : 1.0);
      if (inst.mixer) inst.mixer.update(dt);

      let bobY = 0;
      if (inst.wingRig) {
        this.flightTurnRate = THREE.MathUtils.lerp(
          this.flightTurnRate,
          turnRate,
          Math.min(1, dt * 7)
        );
        updateWingedLionAnimation(inst.wingRig, wingMode, dt, {
          turnRate: this.flightTurnRate,
          pitchInput: this.isFlying ? mousePitch : 0,
        });
        bobY = inst.wingRig.riderBobY;
        this.riderPitchX = inst.wingRig.riderPitchX * 0.72;
        this.riderRollZ = inst.wingRig.riderRollZ * 0.68;
        this.isGliding = inst.wingRig.isGliding;
      }

      this.riderLocalOffsetX = 0;
      this.riderLocalOffsetY = seatLift + this.flightAltitude + bobY;
      this.currentRiderClipOverride = riderClip;
    }
  }

  private disposeActiveInstance() {
    if (!this.activeInstance) return;
    this.parentGroup.remove(this.activeInstance.root);
    if (this.activeInstance.wingRig) {
      disposeWingedLionRig(this.activeInstance.wingRig);
    }
    this.activeInstance = null;
  }

  public dispose() {
    this.disposeActiveInstance();
    this.portal.dispose();
    this.parentGroup.remove(this.portal.group);
    for (const s of this.showcaseEntries) {
      this.stableGroup.remove(s.root);
      if (s.wingRig) disposeWingedLionRig(s.wingRig);
    }
    this.showcaseEntries = [];
    this.showcaseDisposables.geos.forEach((g) => g.dispose());
    this.showcaseDisposables.mats.forEach((m) => m.dispose());
    this.parentGroup.remove(this.stableGroup);
  }
}

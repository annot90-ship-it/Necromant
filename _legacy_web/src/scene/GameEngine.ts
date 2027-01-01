import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import {
  ALL_MOB_TYPES,
  ARENA_RADIUS,
  BASE_INVENTORY_SLOTS,
  BOSS_ZONE_MAX_RADIUS,
  BOSS_ZONE_MIN_RADIUS,
  getZoneInfoByRadius,
  MAX_EXTRA_BAG_SLOTS,
  MOB_LEVEL_SPECS,
  MOB_SPEC_MAP,
  MOB_TIER_SPECS,
  MODEL_SPECS,
  MOUNT_CATALOG,
  SAFE_ZONE_RADIUS,
  TALENT_DEFS,
} from './constants';
import { MountManager } from './mountManager';
import { detectMobileDevice, detectSoftwareGl } from './wingedLionBuilder';
import {
  createArenaEnvironment,
  groundHeightAt,
  ArenaEnvironmentHandle,
} from './arenaEnvironment';
import {
  canAllocateTalent,
  computeNecromancerStats,
  createDefaultEquipped,
  createDefaultTalents,
  generateDropsForKill,
  getItemDisassembleXp,
} from './lootAndTalents';
import { MobFactory, MobRigNodes } from './mobFactory';
import { CharacterAssetRegistry } from './modelLoader';
import {
  FbxMobRegistry,
  getFbxMobVariant,
  SpawnedFbxMob,
} from './fbxMobRegistry';
import {
  buildNaturePlacements,
  loadNatureAsync,
  NatureRuntimeHandle,
} from './natureLoader';
import { createProceduralTextures, ProceduralTextureSet } from './textures';
import { soundSynth } from './audio';
import {
  AbilityId,
  AppMode,
  ArenaHudState,
  CompanionSummary,
  ComputedStats,
  EquipSlotId,
  EquippedGear,
  GraphicsQuality,
  InspectorState,
  InspectorSubjectId,
  InventoryItem,
  LoadingState,
  MinimapEntity,
  MinimapSnapshot,
  MobTier,
  MobTypeId,
  ModelId,
  MountId,
  TalentId,
  TalentRanks,
  TargetKind,
  TargetSummary,
} from '../types/game';

const _v1 = new THREE.Vector3();
const _v2 = new THREE.Vector3();
const _v3 = new THREE.Vector3();
const _mouse = new THREE.Vector2();
const _groundPlane = new THREE.Plane(new THREE.Vector3(0, 1, 0), 0);

interface AllyActor {
  id: string;
  modelId: ModelId;
  team: 'player' | 'ally';
  root: THREE.Group;
  modelRoot: THREE.Object3D;
  mixer: THREE.AnimationMixer;
  actions: Map<string, THREE.AnimationAction>;
  currentClip: string;
  hp: number;
  maxHp: number;
  speed: number;
  runSpeed: number;
  attackRange: number;
  damage: number;
  attackCooldown: number;
  attackCooldownTimer: number;
  windupTimer: number;
  pendingTargetId: string | null;
  actionLockTimer: number;
  dead: boolean;
  yaw: number;
  formLocalX: number;
  formLocalZ: number;
  stateLabel: 'idle' | 'walking' | 'running' | 'attacking' | 'dead';
  ringMesh: THREE.Mesh;
  animationAccumulator: number;
  animationPhase: 0 | 1;
  aiThinkTimer: number;
  aiTarget: MobActor | null;
}

interface MobActor {
  id: string;
  typeId: MobTypeId;
  tier: MobTier;
  level: number;
  name: string;
  root: THREE.Group;
  rig: MobRigNodes;
  fbxMob: SpawnedFbxMob | null;
  ringMesh: THREE.Mesh;
  homeX: number;
  homeZ: number;
  hp: number;
  maxHp: number;
  damage: number;
  speed: number;
  attackRange: number;
  attackCooldown: number;
  attackCooldownTimer: number;
  windupTimer: number;
  attackAnimTimer: number;
  hitFlashTimer: number;
  slowTimer: number;
  isRanged: boolean;
  isChasing: boolean;
  activeSkillName: string | null;
  windupDuration: number;
  dead: boolean;
  respawnTimer: number;
  yaw: number;
  walkPhase: number;
  animationAccumulator: number;
  animationPhase: 0 | 1;
}

type ProjectileKind = 'skull' | 'arrow' | 'orb' | 'wand';

interface Projectile {
  active: boolean;
  kind: ProjectileKind;
  mesh: THREE.Object3D;
  pos: THREE.Vector3;
  vel: THREE.Vector3;
  team: 'ally' | 'enemy';
  damage: number;
  life: number;
  aoeSplash: boolean;
}

interface PulseRing {
  active: boolean;
  mesh: THREE.Mesh;
  mat: THREE.MeshBasicMaterial;
  age: number;
  maxAge: number;
  maxScale: number;
}

interface GroundLoot {
  id: string;
  mesh: THREE.Group;
  x: number;
  z: number;
  items: InventoryItem[];
  age: number;
}

function normalizeAngleDiff(target: number, current: number): number {
  let diff = target - current;
  while (diff > Math.PI) diff -= Math.PI * 2;
  while (diff < -Math.PI) diff += Math.PI * 2;
  return diff;
}

function isModelId(id: InspectorSubjectId): id is ModelId {
  return id in MODEL_SPECS;
}

function createBlueSkullMesh(gradientMap?: THREE.DataTexture): THREE.Group {
  const g = new THREE.Group();
  const boneMat = new THREE.MeshToonMaterial({
    color: 0xe0f2fe,
    emissive: 0x0284c7,
    emissiveIntensity: 0.72,
    gradientMap: gradientMap ?? null,
  });
  const socketMat = new THREE.MeshBasicMaterial({ color: 0x020617 });
  const eyeGlowMat = new THREE.MeshBasicMaterial({ color: 0x38bdf8 });
  const flameOuterMat = new THREE.MeshBasicMaterial({
    color: 0x0284c7,
    transparent: true,
    opacity: 0.72,
  });
  const flameInnerMat = new THREE.MeshBasicMaterial({
    color: 0x7dd3fc,
    transparent: true,
    opacity: 0.88,
  });

  // Выразительный череп (черепная коробка, скулы, челюсть, зубы и светящиеся глазницы)
  const skull = new THREE.Group();
  const cranium = new THREE.Mesh(new THREE.SphereGeometry(0.28, 10, 8), boneMat);
  cranium.scale.set(0.95, 1.05, 1.12);
  skull.add(cranium);

  const cheek = new THREE.Mesh(new THREE.BoxGeometry(0.36, 0.16, 0.24), boneMat);
  cheek.position.set(0, -0.06, 0.16);
  skull.add(cheek);

  const jaw = new THREE.Mesh(new THREE.BoxGeometry(0.28, 0.14, 0.28), boneMat);
  jaw.position.set(0, -0.22, 0.1);
  skull.add(jaw);

  // Зубы
  for (let i = -1; i <= 1; i++) {
    const tooth = new THREE.Mesh(
      new THREE.BoxGeometry(0.055, 0.07, 0.05),
      boneMat
    );
    tooth.position.set(i * 0.08, -0.14, 0.27);
    skull.add(tooth);
  }

  // Тёмные глазницы со светящимися синими глазами
  const socketL = new THREE.Mesh(new THREE.SphereGeometry(0.082, 6, 6), socketMat);
  socketL.position.set(-0.1, 0.03, 0.24);
  const socketR = new THREE.Mesh(new THREE.SphereGeometry(0.082, 6, 6), socketMat);
  socketR.position.set(0.1, 0.03, 0.24);
  const eyeL = new THREE.Mesh(new THREE.SphereGeometry(0.048, 6, 6), eyeGlowMat);
  eyeL.position.set(-0.1, 0.03, 0.28);
  const eyeR = new THREE.Mesh(new THREE.SphereGeometry(0.048, 6, 6), eyeGlowMat);
  eyeR.position.set(0.1, 0.03, 0.28);
  const nose = new THREE.Mesh(new THREE.ConeGeometry(0.045, 0.09, 4), socketMat);
  nose.position.set(0, -0.05, 0.29);
  skull.add(socketL, socketR, eyeL, eyeR, nose);
  g.add(skull);

  // Анимированный огненный хвост синего пламени сзади черепа
  const flames: THREE.Mesh[] = [];
  const flameMain = new THREE.Mesh(
    new THREE.ConeGeometry(0.28, 0.95, 7),
    flameOuterMat
  );
  flameMain.userData.isProjectileFlame = true;
  flameMain.rotation.x = -Math.PI / 2;
  flameMain.position.set(0, 0, -0.45);
  g.add(flameMain);
  flames.push(flameMain);

  const flameCore = new THREE.Mesh(
    new THREE.ConeGeometry(0.17, 0.72, 6),
    flameInnerMat
  );
  flameCore.userData.isProjectileFlame = true;
  flameCore.rotation.x = -Math.PI / 2;
  flameCore.position.set(0, 0.02, -0.38);
  g.add(flameCore);
  flames.push(flameCore);

  const flameWispTop = new THREE.Mesh(
    new THREE.ConeGeometry(0.14, 0.58, 5),
    flameOuterMat
  );
  flameWispTop.userData.isProjectileFlame = true;
  flameWispTop.rotation.x = -Math.PI / 2 + 0.18;
  flameWispTop.position.set(0, 0.15, -0.34);
  g.add(flameWispTop);
  flames.push(flameWispTop);

  g.userData.flames = flames;
  g.scale.setScalar(1.18);
  return g;
}

function cloneBlueSkullMesh(template: THREE.Group): THREE.Group {
  // Object3D.clone JSON-copies userData; remove its circular Mesh references during the clone.
  const templateFlames = template.userData.flames;
  delete template.userData.flames;
  let cloned: THREE.Group;
  try {
    cloned = template.clone(true) as THREE.Group;
  } finally {
    template.userData.flames = templateFlames;
  }

  const flames: THREE.Mesh[] = [];
  cloned.traverse((child) => {
    if (child.userData.isProjectileFlame && (child as THREE.Mesh).isMesh) {
      flames.push(child as THREE.Mesh);
    }
  });
  cloned.userData.flames = flames;
  return cloned;
}

function createArrowMesh(): THREE.Group {
  const g = new THREE.Group();
  const shaftMat = new THREE.MeshBasicMaterial({ color: 0xe2e8f0 });
  const tipMat = new THREE.MeshBasicMaterial({ color: 0x2dd4bf });
  const fletchMat = new THREE.MeshBasicMaterial({ color: 0xf59e0b });

  const shaft = new THREE.Mesh(
    new THREE.CylinderGeometry(0.024, 0.024, 0.95, 5),
    shaftMat
  );
  shaft.rotation.x = Math.PI / 2;
  g.add(shaft);

  const tip = new THREE.Mesh(new THREE.ConeGeometry(0.065, 0.22, 5), tipMat);
  tip.rotation.x = Math.PI / 2;
  tip.position.z = 0.54;
  g.add(tip);

  const fletch = new THREE.Mesh(new THREE.BoxGeometry(0.16, 0.02, 0.18), fletchMat);
  fletch.position.z = -0.38;
  g.add(fletch);

  return g;
}

function createBoneShieldMesh(gradientMap?: THREE.DataTexture): THREE.Group {
  const g = new THREE.Group();
  const boneMat = new THREE.MeshToonMaterial({
    color: 0xf1f5f9,
    emissive: 0x1e293b,
    emissiveIntensity: 0.25,
    gradientMap: gradientMap ?? null,
  });
  const runeMat = new THREE.MeshBasicMaterial({
    color: 0x38bdf8,
  });

  // Позвоночник: 6 костных сегментов вдоль спины
  const vertGeo = new THREE.CylinderGeometry(0.052, 0.064, 0.14, 6);
  for (let i = 0; i < 6; i++) {
    const v = new THREE.Mesh(vertGeo, boneMat);
    v.position.set(0, -0.36 + i * 0.155, -0.02 + Math.sin(i * 0.45) * 0.03);
    g.add(v);
  }

  // 5 пар изогнутых рёбер, охватывающих спину и бока некроманта
  for (let i = 0; i < 5; i++) {
    const t = i / 4;
    const ribRadius = 0.25 + Math.sin(t * Math.PI) * 0.12;
    const ribGeo = new THREE.TorusGeometry(ribRadius, 0.034, 5, 10, Math.PI * 0.78);
    const leftRib = new THREE.Mesh(ribGeo, boneMat);
    leftRib.position.set(-0.04, -0.24 + i * 0.145, 0.08);
    leftRib.rotation.x = Math.PI / 2 + 0.18;
    leftRib.rotation.z = Math.PI * 0.12;
    g.add(leftRib);

    const rightRib = new THREE.Mesh(ribGeo, boneMat);
    rightRib.position.set(0.04, -0.24 + i * 0.145, 0.08);
    rightRib.rotation.x = Math.PI / 2 + 0.18;
    rightRib.rotation.y = Math.PI;
    rightRib.rotation.z = Math.PI * 0.12;
    g.add(rightRib);
  }

  // Центральный рунический кристалл между лопаток
  const core = new THREE.Mesh(new THREE.OctahedronGeometry(0.09, 0), runeMat);
  core.position.set(0, 0.12, -0.09);
  g.add(core);

  return g;
}

const MOB_SKILL_NAMES: Record<MobTypeId, string> = {
  steppe_beast: 'Свирепый укус',
  wasteland_demon: 'Адский удар',
  bog_crawler: 'Ядовитый плевок',
  crag_golem: 'Рунный сокрушитель',
  mountain_dragon: 'Огненное дыхание',
  coastal_reaver: 'Штормовой разрез',
};

export class GameEngine {
  private container: HTMLElement;
  private renderer: THREE.WebGLRenderer;
  private scene: THREE.Scene;
  private camera: THREE.PerspectiveCamera;
  private orbitControls: OrbitControls;
  private keyLight: THREE.DirectionalLight;
  private isSoftwareGl: boolean;
  private isMobileDevice: boolean;
  private fogEnabled = true;
  private visibilityDistance = 68;
  private gameTimeHours = 9.5;
  private textures: ProceduralTextureSet;
  private arenaEnv: ArenaEnvironmentHandle;
  private registry = new CharacterAssetRegistry();
  private mobFactory = new MobFactory();
  private fbxMobRegistry = new FbxMobRegistry();
  private natureRuntime: NatureRuntimeHandle | null = null;
  private mountManager: MountManager;
  private sharedLootBagMat = new THREE.MeshBasicMaterial({ color: 0xa855f7 });
  private sharedLootGoldMat = new THREE.MeshBasicMaterial({ color: 0xf59e0b });
  private playerGold = 50; // Starting gold so players can buy & test horses/griffon right away!
  private prevCamOrbitYaw = 0;

  private arenaGroup = new THREE.Group();
  private inspectorGroup = new THREE.Group();

  private mode: AppMode = 'arena';
  private destroyed = false;
  private frameId = 0;
  private simulationFrame = 0;
  private nextAllyThinkSlot = 0;
  private nextAllyAnimationPhase: 0 | 1 = 0;
  private nextMobAnimationPhase: 0 | 1 = 0;
  private lastTime = performance.now();
  private elapsed = 0;
  private hudEmitAccum = 0;
  private minimapEmitAccum = 0;
  private lastHoverCheck = 0;

  // Прокачка, мана, экипировка, инвентарь (30 + до 8 сумок босса)
  private playerLevel = 1;
  private playerXp = 0;
  private playerXpNext = 55;
  private talentPoints = 0;
  private talents: TalentRanks = createDefaultTalents();
  private equipped: EquippedGear = createDefaultEquipped();
  private inventory: (InventoryItem | null)[] = Array(
    BASE_INVENTORY_SLOTS + MAX_EXTRA_BAG_SLOTS
  ).fill(null);
  private unlockedExtraSlots = 0;
  private playerMana = 160;
  private stats: ComputedStats = computeNecromancerStats(
    this.talents,
    this.equipped,
    this.playerLevel
  );
  private lastLootText: string | null = null;
  private lootToastTimer = 0;
  private levelUpBanner: string | null = null;
  private levelUpBannerTimer = 0;

  // Акторы арены и физика прыжка
  private player: AllyActor | null = null;
  private playerJumpOffset = 0;
  private playerJumpVel = 0;
  private playerGrounded = true;
  private companions: AllyActor[] = [];
  private mobs: MobActor[] = [];
  private groundLoots: GroundLoot[] = [];
  private defeatedCount = 0;
  private bossesDefeated = 0;
  private nextEntitySeq = 1;
  private spellCooldown = 0;
  private summonCooldown = 0;
  private abilityCooldowns: Record<string, number> = {};
  private boneShieldTimer = 0;
  private boneShieldMesh: THREE.Group | null = null;
  private playerStaffObjects: THREE.Object3D[] = [];
  private mountWorldShift = { x: 0, z: 0 };

  // Прицеливание и выбор цели (враги, союзники, NPC, игрок)
  private selectedTargetId: string | null = null;
  private selectedTargetKind: TargetKind | null = null;
  private hoveredMobId: string | null = null;
  private hoveredEntityId: string | null = null;
  private hoveredEntityKind: TargetKind | null = null;
  private cursorGroundPos = new THREE.Vector3(0, 0, 12);
  private aimReticleMesh: THREE.Mesh;
  private targetHighlightMesh: THREE.Mesh;

  // Ввод и камера (ПКМ вращает камеру, движение клавишами, Пробел — прыжок)
  private keys: Record<string, boolean> = {};
  private camOrbitYaw = 0;
  private camOrbitPitch = 0.28;
  private flightPitch = 0; // + = набор высоты, - = пике вниз (как в WoW)
  private camDistance = 13.5;
  private isRotatingCamera = false;
  private activePointerId: number | null = null;
  private dragStartX = 0;
  private dragStartY = 0;

  // Пулы снарядов и эффектов
  private projectiles: Projectile[] = [];
  private companionRingMaterials = new Map<number, THREE.MeshBasicMaterial>();
  private pulseRings: PulseRing[] = [];
  private sharedShadowGeo: THREE.PlaneGeometry;
  private sharedShadowMat: THREE.MeshBasicMaterial;
  private sharedRingGeo: THREE.RingGeometry;
  private sharedBossRingGeo: THREE.RingGeometry;
  private sharedLootGeo: THREE.OctahedronGeometry;
  private raycaster = new THREE.Raycaster();

  // Инспектор и превью персонажа в окне экипировки
  private inspectorSubject: InspectorSubjectId = 'necromancer';
  private inspectorSkeletal: {
    root: THREE.Object3D;
    mixer: THREE.AnimationMixer;
    actions: Map<string, THREE.AnimationAction>;
    clips: THREE.AnimationClip[];
  } | null = null;
  private inspectorMobRig: MobRigNodes | null = null;
  private inspectorHelper: THREE.SkeletonHelper | null = null;
  private inspectorActiveClip = '';
  private inspectorPlaying = true;
  private inspectorSpeed = 1.0;
  private inspectorShowBones = false;

  // Offscreen портрет некроманта (без второго WebGL-контекста)
  private portraitScene: THREE.Scene | null = null;
  private portraitCam: THREE.PerspectiveCamera | null = null;
  private portraitTarget: THREE.WebGLRenderTarget | null = null;
  private portraitModel: THREE.Object3D | null = null;
  private portraitCanvas: HTMLCanvasElement | null = null;
  private portraitPixels: Uint8Array | null = null;
  private portraitImageData: ImageData | null = null;

  private onLoading: (state: LoadingState) => void;
  private onArenaHud: (state: ArenaHudState) => void;
  private onInspectorHud: (state: InspectorState) => void;
  private onMinimap: (snapshot: MinimapSnapshot) => void;
  private onContextLostChange: (lost: boolean) => void;
  private onOpenStable?: () => void;

  constructor(
    container: HTMLElement,
    callbacks: {
      onLoading: (state: LoadingState) => void;
      onArenaHud: (state: ArenaHudState) => void;
      onInspectorHud: (state: InspectorState) => void;
      onMinimap: (snapshot: MinimapSnapshot) => void;
      onContextLostChange: (lost: boolean) => void;
      onOpenStable?: () => void;
    }
  ) {
    this.container = container;
    this.onLoading = callbacks.onLoading;
    this.onArenaHud = callbacks.onArenaHud;
    this.onInspectorHud = callbacks.onInspectorHud;
    this.onMinimap = callbacks.onMinimap;
    this.onContextLostChange = callbacks.onContextLostChange;
    this.onOpenStable = callbacks.onOpenStable;

    this.isMobileDevice = detectMobileDevice();

    this.renderer = new THREE.WebGLRenderer({
      antialias: false,
      powerPreference: this.isMobileDevice ? 'low-power' : 'high-performance',
    });
    // Detect software GL from the actual renderer context instead of probing with a throwaway context.
    this.isSoftwareGl = detectSoftwareGl(this.renderer.getContext());

    this.mountManager = new MountManager(
      this.arenaGroup,
      this.isSoftwareGl || this.isMobileDevice,
      (msg) => {
        this.lastLootText = msg;
        this.lootToastTimer = 3.5;
      }
    );

    this.renderer.outputColorSpace = THREE.SRGBColorSpace;
    this.renderer.toneMapping = THREE.ACESFilmicToneMapping;
    this.renderer.toneMappingExposure = 1.24;
    this.renderer.setPixelRatio(1);
    this.renderer.shadowMap.enabled = false;
    this.renderer.shadowMap.type = THREE.BasicShadowMap;
    this.renderer.setSize(
      container.clientWidth || window.innerWidth,
      container.clientHeight || window.innerHeight
    );
    this.renderer.domElement.style.display = 'block';
    this.renderer.domElement.style.width = '100%';
    this.renderer.domElement.style.height = '100%';
    this.renderer.domElement.style.cursor = 'crosshair';
    container.appendChild(this.renderer.domElement);

    this.scene = new THREE.Scene();
    // Flat, low-cost background; no sky dome or PMREM environment-map precomputation.
    this.scene.background = new THREE.Color(0x6fa8d4);

    const w = container.clientWidth || window.innerWidth;
    const h = container.clientHeight || window.innerHeight;
    this.camera = new THREE.PerspectiveCamera(54, w / h, 0.25, 420);
    this.camera.position.set(0, 6.2, 13.0);

    this.orbitControls = new OrbitControls(
      this.camera,
      this.renderer.domElement
    );
    this.orbitControls.enableDamping = false;
    this.orbitControls.maxPolarAngle = Math.PI * 0.47;
    this.orbitControls.minDistance = 2.2;
    this.orbitControls.maxDistance = 12;
    this.orbitControls.target.set(0, 1.05, 0);
    this.orbitControls.enabled = false;

    const hemiLight = new THREE.HemisphereLight(0xcce7d4, 0x465b3f, 1.2);
    this.scene.add(hemiLight);

    // The only gameplay directional light is static; shadow rendering is disabled globally.
    this.keyLight = new THREE.DirectionalLight(0xfff4db, 1.55);
    this.keyLight.position.set(18, 28, 14);
    this.keyLight.castShadow = false;
    this.scene.add(this.keyLight);

    const maxAniso = this.isMobileDevice ? 1 : Math.min(2, this.renderer.capabilities.getMaxAnisotropy());
    this.textures = createProceduralTextures(maxAniso);
    this.mobFactory.setGradientMap(this.textures.toonGradient);
    this.arenaEnv = createArenaEnvironment(
      this.textures,
      false,
      this.isSoftwareGl || this.isMobileDevice
    );
    this.scene.add(this.arenaEnv.group);

    this.scene.add(this.arenaGroup);
    this.scene.add(this.inspectorGroup);
    this.inspectorGroup.visible = false;

    this.sharedShadowGeo = new THREE.PlaneGeometry(1.45, 1.45);
    this.sharedShadowGeo.rotateX(-Math.PI / 2);
    this.sharedShadowMat = new THREE.MeshBasicMaterial({
      map: this.textures.contactShadow,
      transparent: true,
      depthWrite: false,
      opacity: 0.62,
    });
    this.sharedRingGeo = new THREE.RingGeometry(0.58, 0.68, 20);
    this.sharedRingGeo.rotateX(-Math.PI / 2);
    this.sharedBossRingGeo = new THREE.RingGeometry(1.05, 1.24, 24);
    this.sharedBossRingGeo.rotateX(-Math.PI / 2);
    this.sharedLootGeo = new THREE.OctahedronGeometry(0.38, 0);

    // Прицел на земле под курсором + кольцо выделенной цели
    const reticleGeo = new THREE.RingGeometry(0.45, 0.62, 24);
    reticleGeo.rotateX(-Math.PI / 2);
    this.aimReticleMesh = new THREE.Mesh(
      reticleGeo,
      new THREE.MeshBasicMaterial({
        color: 0x38bdf8,
        transparent: true,
        opacity: 0.85,
        side: THREE.DoubleSide,
        depthWrite: false,
      })
    );
    this.arenaGroup.add(this.aimReticleMesh);

    const targetGeo = new THREE.RingGeometry(0.85, 1.05, 24);
    targetGeo.rotateX(-Math.PI / 2);
    this.targetHighlightMesh = new THREE.Mesh(
      targetGeo,
      new THREE.MeshBasicMaterial({
        color: 0xef4444,
        transparent: true,
        opacity: 0.9,
        side: THREE.DoubleSide,
        depthWrite: false,
      })
    );
    this.targetHighlightMesh.visible = false;
    this.arenaGroup.add(this.targetHighlightMesh);

    this.initPools();
    this.bindEvents();
    this.bootAssets();
  }

  public clearTarget() {
    const hadTarget = Boolean(
      this.selectedTargetId ||
        this.selectedTargetKind ||
        this.hoveredMobId ||
        this.hoveredEntityId
    );
    this.selectedTargetId = null;
    this.selectedTargetKind = null;
    this.hoveredMobId = null;
    this.hoveredEntityId = null;
    this.hoveredEntityKind = null;
    this.targetHighlightMesh.visible = false;
    if (hadTarget) {
      this.emitArenaHud();
    }
  }

  public setFogEnabled(enabled: boolean) {
    this.fogEnabled = enabled;
    if (!enabled) {
      this.scene.fog = null;
    }
  }

  private updateWorldRenderDistance() {
    // Keep the far plane bounded even when the fog/visibility slider is turned up.
    this.camera.far = THREE.MathUtils.clamp(this.visibilityDistance + 70, 140, 220);
    this.camera.updateProjectionMatrix();
  }

  public setVisibilityDistance(meters: number) {
    this.visibilityDistance = THREE.MathUtils.clamp(meters, 35, 220);
    this.updateWorldRenderDistance();
  }

  public setQuality(_nextQuality: GraphicsQuality) {
    // Keep the UI quality selection, but always use the low-cost renderer settings.
    this.renderer.setPixelRatio(1);
    this.renderer.shadowMap.enabled = false;
    this.keyLight.castShadow = false;
    this.arenaEnv.setShadowsEnabled(false);
    this.updateWorldRenderDistance();
    this.renderer.setSize(
      this.container.clientWidth || window.innerWidth,
      this.container.clientHeight || window.innerHeight
    );
  }

  public buyMount(id: MountId) {
    if (this.mountManager.ownedMounts.includes(id)) return;
    const spec = MOUNT_CATALOG.find((m) => m.id === id);
    if (!spec) return;
    if (this.playerGold < spec.priceGold) {
      this.lastLootText = `Нужно ${spec.priceGold} зол. (есть ${this.playerGold})`;
      this.lootToastTimer = 3.0;
      return;
    }
    this.playerGold -= spec.priceGold;
    this.mountManager.ownedMounts.push(id);
    this.mountManager.activeMountId = id;
    this.lastLootText = `Куплен скакун: ${spec.name}! Нажмите V для призыва.`;
    this.lootToastTimer = 4.0;
    soundSynth.playLevelUp();
    this.emitArenaHud();
  }

  public selectMount(id: MountId) {
    if (!this.mountManager.ownedMounts.includes(id)) return;
    this.mountManager.requestSelectMount(id);
    this.emitArenaHud();
  }

  public toggleMount(id?: MountId) {
    if (!this.player || this.player.dead) return;
    this.mountManager.toggleSummonOrDismiss(id);
    this.emitArenaHud();
  }

  private initPools() {
    // Pre-warmed pools: firing only reuses an inactive object; no per-shot Mesh/PointLight allocation.
    const skullTemplate = createBlueSkullMesh(this.textures.toonGradient);
    for (let i = 0; i < 16; i++) {
      const mesh = i === 0 ? skullTemplate : cloneBlueSkullMesh(skullTemplate);
      mesh.visible = false;
      this.arenaGroup.add(mesh);
      this.projectiles.push({
        active: false,
        kind: 'skull',
        mesh,
        pos: new THREE.Vector3(),
        vel: new THREE.Vector3(),
        team: 'ally',
        damage: 45,
        life: 0,
        aoeSplash: false,
      });
    }

    const arrowTemplate = createArrowMesh();
    for (let i = 0; i < 28; i++) {
      // Mesh.clone keeps the template geometry/material references shared by all pooled arrows.
      const mesh = i === 0 ? arrowTemplate : arrowTemplate.clone(true);
      mesh.visible = false;
      this.arenaGroup.add(mesh);
      this.projectiles.push({
        active: false,
        kind: 'arrow',
        mesh,
        pos: new THREE.Vector3(),
        vel: new THREE.Vector3(),
        team: 'ally',
        damage: 22,
        life: 0,
        aoeSplash: false,
      });
    }

    const boltGeo = new THREE.SphereGeometry(0.18, 7, 7);
    for (let i = 0; i < 24; i++) {
      // Per-projectile materials preserve independent ally/enemy orb colors; created only once for the pool.
      const mat = new THREE.MeshBasicMaterial({ color: 0x38bdf8 });
      const mesh = new THREE.Mesh(boltGeo, mat);
      mesh.visible = false;
      this.arenaGroup.add(mesh);
      this.projectiles.push({
        active: false,
        kind: 'orb',
        mesh,
        pos: new THREE.Vector3(),
        vel: new THREE.Vector3(),
        team: 'ally',
        damage: 24,
        life: 0,
        aoeSplash: false,
      });
    }

    const wandGeo = new THREE.ConeGeometry(0.14, 0.56, 6);
    wandGeo.rotateX(Math.PI / 2);
    const wandMat = new THREE.MeshBasicMaterial({ color: 0x60a5fa });
    for (let i = 0; i < 16; i++) {
      const mat = wandMat;
      const mesh = new THREE.Mesh(wandGeo, mat);
      mesh.visible = false;
      this.arenaGroup.add(mesh);
      this.projectiles.push({
        active: false,
        kind: 'wand',
        mesh,
        pos: new THREE.Vector3(),
        vel: new THREE.Vector3(),
        team: 'ally',
        damage: 24,
        life: 0,
        aoeSplash: false,
      });
    }

    const pulseGeo = new THREE.RingGeometry(0.82, 1.0, 24);
    pulseGeo.rotateX(-Math.PI / 2);
    for (let i = 0; i < 12; i++) {
      const mat = new THREE.MeshBasicMaterial({
        color: 0x2dd4bf,
        transparent: true,
        opacity: 0.8,
        side: THREE.DoubleSide,
        depthWrite: false,
      });
      const mesh = new THREE.Mesh(pulseGeo, mat);
      mesh.visible = false;
      this.arenaGroup.add(mesh);
      this.pulseRings.push({
        active: false,
        mesh,
        mat,
        age: 0,
        maxAge: 0.55,
        maxScale: 3.5,
      });
    }
  }

  private async bootAssets() {
    const characterAssetCount = Object.keys(MODEL_SPECS).length;
    try {
      this.onLoading({
        ready: false,
        progress: 0,
        loadedCount: 0,
        totalCount: characterAssetCount,
        error: null,
      });
      await this.registry.loadAll(
        true,
        (loaded) => {
          if (this.destroyed) return;
          this.onLoading({
            ready: false,
            progress: Math.round((loaded / characterAssetCount) * 100),
            loadedCount: loaded,
            totalCount: characterAssetCount,
            error: null,
          });
        },
        this.textures.toonGradient
      );
      if (this.destroyed) return;

      // Mobile optimization: boot immediately with procedural mobs & KayKit models!
      // Stream heavy remote FBX monsters & nature assets asynchronously in background so phones never stall.
      this.setupArenaInitial();
      this.loadInspectorSubject(this.inspectorSubject);

      this.onLoading({
        ready: true,
        progress: 100,
        loadedCount: characterAssetCount,
        totalCount: characterAssetCount,
        error: null,
      });

      this.emitArenaHud();
      this.emitInspectorHud();
      this.emitMinimap();
      this.lastTime = performance.now();
      this.scheduleNextTick();

      // Skip heavy remote GitHub FBX downloads (20 nature + 15 monster FBX files) that freeze
      // low-end laptops and crash mobile browsers; procedural trees, rocks, and mobs are already active.
      void loadNatureAsync;
      void buildNaturePlacements;
    } catch (err) {
      if (this.destroyed) return;
      const msg =
        err instanceof Error
          ? err.message
          : 'Не удалось загрузить 3D-модели персонажей.';
      this.onLoading({
        ready: false,
        progress: 0,
        loadedCount: 0,
        totalCount: characterAssetCount,
        error: msg,
      });
    }
  }

  // ---- Портрет 3D Некроманта для окна экипировки (без второго WebGL-контекста) ----

  public renderNecromancerPortrait(yaw = 0.25): string | null {
    const asset = this.registry.getAsset('necromancer');
    if (!asset) return null;

    const w = 240;
    const h = 310;

    if (!this.portraitScene) {
      this.portraitScene = new THREE.Scene();
      this.portraitScene.background = new THREE.Color(0x1f293d);
      const hemi = new THREE.HemisphereLight(0xdbeafe, 0x334155, 1.85);
      const key = new THREE.DirectionalLight(0xfff1dc, 2.35);
      key.position.set(2.2, 4.2, 3.8);
      const fill = new THREE.DirectionalLight(0x93c5fd, 1.35);
      fill.position.set(-2.5, 2.4, 2.8);
      const rim = new THREE.DirectionalLight(0xfde68a, 1.25);
      rim.position.set(-1.5, 3.0, -3.2);
      this.portraitScene.add(hemi, key, fill, rim);

      const inst = this.registry.spawnInstance('necromancer');
      const idle =
        inst.actions.get('Idle_Weapon') || inst.actions.values().next().value;
      if (idle) {
        idle.play();
        inst.mixer.update(0.1);
      }
      this.portraitModel = inst.root;
      this.portraitScene.add(inst.root);

      this.portraitCam = new THREE.PerspectiveCamera(34, w / h, 0.1, 20);
      this.portraitCam.position.set(0, 1.28, 3.55);
      this.portraitCam.lookAt(0, 1.02, 0);

      this.portraitTarget = new THREE.WebGLRenderTarget(w, h, {
        depthBuffer: true,
        stencilBuffer: false,
      });
      this.portraitCanvas = document.createElement('canvas');
      this.portraitCanvas.width = w;
      this.portraitCanvas.height = h;
      this.portraitPixels = new Uint8Array(w * h * 4);
    }

    if (
      !this.portraitModel ||
      !this.portraitCam ||
      !this.portraitTarget ||
      !this.portraitCanvas ||
      !this.portraitPixels
    ) {
      return null;
    }

    this.portraitModel.rotation.y = yaw;
    const prevTarget = this.renderer.getRenderTarget();
    const prevToneMapping = this.renderer.toneMapping;
    const prevClearAlpha = this.renderer.getClearAlpha();
    try {
      this.renderer.toneMapping = THREE.NoToneMapping;
      this.renderer.setRenderTarget(this.portraitTarget);
      this.renderer.setClearAlpha(1);
      this.renderer.clear(true, true, false);
      this.renderer.render(this.portraitScene, this.portraitCam);
      this.renderer.readRenderTargetPixels(
        this.portraitTarget,
        0,
        0,
        w,
        h,
        this.portraitPixels
      );
    } catch {
      return null;
    } finally {
      this.renderer.setRenderTarget(prevTarget);
      this.renderer.toneMapping = prevToneMapping;
      this.renderer.setClearAlpha(prevClearAlpha);
    }

    // Reject black/broken offscreen captures on mobile/software WebGL so the SVG portrait fallback shows.
    let brightSamples = 0;
    let totalSamples = 0;
    for (let i = 0; i < this.portraitPixels.length; i += 4 * 97) {
      const lum =
        this.portraitPixels[i] +
        this.portraitPixels[i + 1] +
        this.portraitPixels[i + 2];
      if (lum > 45) brightSamples++;
      totalSamples++;
    }
    if (totalSamples === 0 || brightSamples / totalSamples < 0.08) {
      return null;
    }

    const ctx = this.portraitCanvas.getContext('2d');
    if (!ctx) return null;
    if (!this.portraitImageData) {
      this.portraitImageData = ctx.createImageData(w, h);
    }
    const imgData = this.portraitImageData.data;
    const pixels = this.portraitPixels;
    for (let y = 0; y < h; y++) {
      const srcRow = (h - 1 - y) * w * 4;
      const dstRow = y * w * 4;
      imgData.set(pixels.subarray(srcRow, srcRow + w * 4), dstRow);
    }
    ctx.putImageData(this.portraitImageData, 0, 0);
    return this.portraitCanvas.toDataURL('image/png');
  }

  // ---- Создание акторов и мобов ----

  private createAlly(
    modelId: ModelId,
    team: 'player' | 'ally',
    x: number,
    z: number,
    formLocalX: number,
    formLocalZ: number
  ): AllyActor {
    const spec = MODEL_SPECS[modelId];
    const spawned = this.registry.spawnInstance(modelId);
    const root = new THREE.Group();
    root.position.set(x, groundHeightAt(x, z), z);
    root.add(spawned.root);

    const shadow = new THREE.Mesh(this.sharedShadowGeo, this.sharedShadowMat);
    shadow.position.y = 0.015;
    root.add(shadow);

    const ringColor =
      team === 'player'
        ? 0xf59e0b
        : modelId === 'warrior'
        ? 0x38bdf8
        : modelId === 'rogue'
        ? 0x34d399
        : modelId === 'mage'
        ? 0xc084fc
        : 0x2dd4bf;
    let ringMat: THREE.MeshBasicMaterial;
    if (team === 'ally') {
      let cached = this.companionRingMaterials.get(ringColor);
      if (!cached) {
        cached = new THREE.MeshBasicMaterial({
          color: ringColor,
          transparent: true,
          opacity: 0.55,
          side: THREE.DoubleSide,
          depthWrite: false,
        });
        this.companionRingMaterials.set(ringColor, cached);
      }
      ringMat = cached;
    } else {
      ringMat = new THREE.MeshBasicMaterial({
        color: ringColor,
        transparent: true,
        opacity: 0.78,
        side: THREE.DoubleSide,
        depthWrite: false,
      });
    }
    const ringMesh = new THREE.Mesh(this.sharedRingGeo, ringMat);
    ringMesh.position.y = 0.022;
    root.add(ringMesh);

    this.arenaGroup.add(root);
    if (team === 'ally') {
      // Shadows are disabled for all summoned skeleton meshes, including attached weapons.
      root.traverse((child) => {
        if ((child as THREE.Mesh).isMesh) {
          child.castShadow = false;
          child.receiveShadow = false;
        }
      });
    }

    const entitySequence = this.nextEntitySeq++;
    const animationPhase =
      team === 'ally' ? this.nextAllyAnimationPhase : 0;
    if (team === 'ally') {
      this.nextAllyAnimationPhase = animationPhase === 0 ? 1 : 0;
    }
    const aiSlot =
      team === 'ally' ? this.nextAllyThinkSlot++ % 18 : 0;

    const isMage = modelId === 'mage';
    const isCrossbow = modelId === 'rogue';
    const isTank = modelId === 'warrior';
    const baseHp =
      team === 'player'
        ? this.stats.maxHp
        : Math.round(
            (isTank ? 230 : isMage ? 115 : isCrossbow ? 130 : 155) *
              this.stats.minionHpMult
          );
    const baseDmg =
      team === 'player'
        ? this.stats.spellPower
        : Math.round(
            (isTank ? 24 : isMage ? 28 : isCrossbow ? 26 : 22) *
              this.stats.minionDamageMult
          );

    const entity: AllyActor = {
      id: `${team}_${modelId}_${entitySequence}`,
      modelId,
      team,
      root,
      modelRoot: spawned.root,
      mixer: spawned.mixer,
      actions: spawned.actions,
      currentClip: '',
      animationAccumulator: 0,
      animationPhase,
      aiThinkTimer: team === 'ally' ? aiSlot * (0.15 / 18) : 0,
      aiTarget: null,
      hp: baseHp,
      maxHp: baseHp,
      speed: team === 'player' ? 7.8 : 9.2,
      runSpeed: team === 'player' ? 10.6 : 14.0,
      attackRange:
        team === 'player'
          ? 2.8
          : isMage
          ? 14.0
          : isCrossbow
          ? 13.0
          : isTank
          ? 2.2
          : 2.0,
      damage: baseDmg,
      attackCooldown: isMage ? 1.55 : isCrossbow ? 1.05 : isTank ? 1.35 : 1.25,
      attackCooldownTimer: Math.random() * 0.3,
      windupTimer: 0,
      pendingTargetId: null,
      actionLockTimer: 0,
      dead: false,
      yaw: 0,
      formLocalX,
      formLocalZ,
      stateLabel: 'idle',
      ringMesh,
    };

    if (spec.spawnClip && spawned.actions.has(spec.spawnClip)) {
      this.playAllyClip(entity, spec.spawnClip, true, 1.0);
      entity.actionLockTimer = 0.65;
    } else {
      this.playAllyClip(entity, spec.defaultIdleClip, false, 1.0);
    }

    return entity;
  }

  private getGroundedEntityY(x: number, z: number, _footRadius = 0.36): number {
    // Physics samples the exact same indexed triangles as the visible terrainMesh.
    return groundHeightAt(x, z) + 0.02;
  }

  private resolveWorldObstacleCollision(
    position: THREE.Vector3,
    entityRadius: number
  ): boolean {
    const environmentCollision = this.arenaEnv.resolveObstacleCollision(
      position,
      entityRadius
    );
    const natureCollision =
      this.natureRuntime?.resolveObstacleCollision(position, entityRadius) || false;
    return environmentCollision || natureCollision;
  }

  private createMobEntity(
    typeId: MobTypeId,
    tier: MobTier,
    level: number,
    x: number,
    z: number
  ): MobActor {
    const spec = MOB_SPEC_MAP[typeId];
    const tierSpec = MOB_TIER_SPECS[tier];
    const rig = this.mobFactory.createMob(typeId, tier);
    const variantId = getFbxMobVariant(typeId, tier, Math.random());
    const fbxMob = this.fbxMobRegistry.spawnInstance(variantId, tier);

    if (fbxMob) {
      // Оставляем прежний rig как совместимый контейнер для игровой логики,
      // но скрываем процедурную заглушку и показываем реальную FBX-модель.
      rig.root.scale.setScalar(1);
      rig.root.children.forEach((child) => {
        child.visible = false;
      });
      rig.root.add(fbxMob.root);
    }

    // Сдвигаем точку спавна, если рядом оказался камень, дерево или шпиль пустоши.
    _v1.set(x, 0, z);
    this.resolveWorldObstacleCollision(_v1, 0.75 * tierSpec.scaleMult);
    const spawnX = _v1.x;
    const spawnZ = _v1.z;

    const root = new THREE.Group();
    root.visible = false; // The first simulation tick enables only mobs inside the 45m active radius.
    root.position.set(spawnX, this.getGroundedEntityY(spawnX, spawnZ, 0.4), spawnZ);
    root.add(rig.root);

    const shadow = new THREE.Mesh(this.sharedShadowGeo, this.sharedShadowMat);
    shadow.position.y = 0.015;
    shadow.scale.setScalar(tierSpec.scaleMult);
    root.add(shadow);

    const isLarge = tier === 'miniboss' || tier === 'boss' || tier === 'elite';
    const ringMat = new THREE.MeshBasicMaterial({
      color: tierSpec.ringColor,
      transparent: true,
      opacity: tier === 'boss' ? 0.85 : tier === 'miniboss' ? 0.72 : 0.45,
      side: THREE.DoubleSide,
      depthWrite: false,
    });
    const ringMesh = new THREE.Mesh(
      isLarge ? this.sharedBossRingGeo : this.sharedRingGeo,
      ringMat
    );
    ringMesh.position.y = 0.022;
    root.add(ringMesh);

    this.arenaGroup.add(root);

    const maxHp = Math.round(spec.baseHp * tierSpec.hpMult);
    const damage = Math.round(spec.damage * tierSpec.dmgMult);
    const modelLabel = fbxMob ? this.fbxMobRegistry.getLabel(variantId) : undefined;
    const displayName = modelLabel
      ? tier === 'boss'
        ? modelLabel
        : tier === 'miniboss'
        ? `Мини-босс: ${modelLabel}`
        : `${tierSpec.label} ${modelLabel.toLowerCase()}`
      : tier === 'boss'
      ? spec.bossTitle
      : tier === 'miniboss'
      ? spec.miniBossTitle
      : `${tierSpec.label} ${spec.name.toLowerCase()}`;

    const animationPhase = this.nextMobAnimationPhase;
    this.nextMobAnimationPhase = animationPhase === 0 ? 1 : 0;

    return {
      id: `mob_${typeId}_${tier}_${this.nextEntitySeq++}`,
      typeId,
      tier,
      level,
      name: displayName,
      root,
      rig,
      fbxMob,
      ringMesh,
      homeX: spawnX,
      homeZ: spawnZ,
      hp: maxHp,
      maxHp,
      damage,
      speed: tier === 'boss' || tier === 'miniboss' ? spec.speed * 0.94 : spec.speed,
      attackRange:
        tier === 'boss' || tier === 'miniboss'
          ? spec.attackRange * 1.25
          : spec.attackRange,
      attackCooldown: spec.attackCooldown,
      attackCooldownTimer: Math.random() * 0.4,
      windupTimer: 0,
      attackAnimTimer: 0,
      hitFlashTimer: 0,
      slowTimer: 0,
      isRanged: spec.isRanged,
      isChasing: false,
      activeSkillName: null,
      windupDuration: 0.55,
      dead: false,
      respawnTimer: 0,
      yaw: Math.random() * Math.PI * 2,
      walkPhase: Math.random() * Math.PI * 2,
      animationAccumulator: 0,
      animationPhase,
    };
  }
  private playAllyClip(
    actor: AllyActor,
    clipName: string,
    once: boolean,
    timeScale = 1.0
  ) {
    if (actor.currentClip === clipName && !once) return;
    const next = actor.actions.get(clipName);
    if (!next) return;

    const prev = actor.currentClip
      ? actor.actions.get(actor.currentClip)
      : undefined;
    next.reset();
    next.timeScale = timeScale;
    next.setEffectiveWeight(1);
    if (once) {
      next.setLoop(THREE.LoopOnce, 1);
      next.clampWhenFinished = true;
    } else {
      next.setLoop(THREE.LoopRepeat, Infinity);
      next.clampWhenFinished = false;
    }

    if (prev && prev !== next) {
      prev.fadeOut(0.16);
      next.fadeIn(0.16).play();
    } else {
      next.play();
    }
    actor.currentClip = clipName;
  }

  private destroyAlly(actor: AllyActor) {
    actor.mixer.stopAllAction();
    this.arenaGroup.remove(actor.root);
    // Summoned allies share one cached ring material per class color.
    if (actor.team === 'player') {
      (actor.ringMesh.material as THREE.Material).dispose();
    }
  }

  private destroyMob(mob: MobActor) {
    mob.fbxMob?.mixer.stopAllAction();
    this.arenaGroup.remove(mob.root);
    (mob.ringMesh.material as THREE.Material).dispose();
  }

  private clearGroundLoot() {
    for (const l of this.groundLoots) {
      this.arenaGroup.remove(l.mesh);
      l.mesh.traverse((c) => {
        if ((c as THREE.Mesh).isMesh) {
          ((c as THREE.Mesh).material as THREE.Material).dispose();
        }
      });
    }
    this.groundLoots = [];
  }

  private clearArenaActors() {
    if (this.player) {
      this.destroyAlly(this.player);
      this.player = null;
    }
    this.companions.forEach((c) => this.destroyAlly(c));
    this.companions = [];
    this.mobs.forEach((m) => this.destroyMob(m));
    this.mobs = [];
    this.clearGroundLoot();
    this.projectiles.forEach((p) => {
      p.active = false;
      p.mesh.visible = false;
    });
    this.selectedTargetId = null;
    this.selectedTargetKind = null;
    this.hoveredMobId = null;
    this.hoveredEntityId = null;
    this.hoveredEntityKind = null;
    this.targetHighlightMesh.visible = false;
  }

  private setupArenaInitial() {
    this.clearArenaActors();
    this.playerLevel = 1;
    this.playerXp = 0;
    this.playerXpNext = 55;
    this.talentPoints = 0;
    this.talents = createDefaultTalents();
    this.equipped = createDefaultEquipped();
    this.inventory = Array(BASE_INVENTORY_SLOTS + MAX_EXTRA_BAG_SLOTS).fill(
      null
    );
    this.unlockedExtraSlots = 0;
    this.stats = computeNecromancerStats(
      this.talents,
      this.equipped,
      this.playerLevel
    );
    this.playerMana = this.stats.maxMana;
    this.defeatedCount = 0;
    this.bossesDefeated = 0;
    this.spellCooldown = 0;
    this.summonCooldown = 0;
    this.abilityCooldowns = {};
    this.boneShieldTimer = 0;
    this.lastLootText = null;
    this.levelUpBanner = null;
    this.levelUpBannerTimer = 0;
    this.playerJumpOffset = 0;
    this.playerJumpVel = 0;
    this.playerGrounded = true;
    this.playerGold = 50;
    this.mountManager.forceReset();

    this.player = this.createAlly('necromancer', 'player', 0, 0, 0, 0);
    this.playerStaffObjects = [];
    this.player.modelRoot.traverse((obj) => {
      if (obj.name && obj.name.toLowerCase().includes('staff')) {
        this.playerStaffObjects.push(obj);
      }
    });
    // Навешиваем модель Костяного щита (позвоночник и рёбра) за спину некроманта
    this.boneShieldMesh = createBoneShieldMesh(this.textures.toonGradient);
    this.boneShieldMesh.position.set(0, 1.15, -0.34);
    this.boneShieldMesh.visible = false;
    this.player.root.add(this.boneShieldMesh);

    // На старте 1-го уровня призывается 1 Скелет-миньон
    this.summonSquadInternal(false, false);
    this.populateSixZonesAndBeachBosses();
  }

  private populateSixZonesAndBeachBosses() {
    // Плотное равномерное расселение без проплешин для удвоенных гигантских зон (радиус 2916м)
    const goldenAngle = 2.399963229728653;

    const isLow = this.isMobileDevice || this.isSoftwareGl;
    for (const spec of MOB_LEVEL_SPECS) {
      const span = spec.maxRadius - spec.minRadius;
      const isLargeZone = spec.level >= 2;
      const tierBands: { tier: MobTier; count: number; r0: number; r1: number }[] = [
        {
          tier: 'light',
          count: isLow ? (isLargeZone ? 6 : 5) : (isLargeZone ? 12 : 9),
          r0: spec.minRadius + span * 0.04,
          r1: spec.minRadius + span * 0.28,
        },
        {
          tier: 'medium',
          count: isLow ? (isLargeZone ? 5 : 4) : (isLargeZone ? 10 : 8),
          r0: spec.minRadius + span * 0.29,
          r1: spec.minRadius + span * 0.54,
        },
        {
          tier: 'heavy',
          count: isLow ? (isLargeZone ? 4 : 3) : (isLargeZone ? 8 : 6),
          r0: spec.minRadius + span * 0.55,
          r1: spec.minRadius + span * 0.77,
        },
        {
          tier: 'elite',
          count: isLow ? (isLargeZone ? 3 : 2) : (isLargeZone ? 6 : 5),
          r0: spec.minRadius + span * 0.78,
          r1: spec.minRadius + span * 0.90,
        },
      ];

      let seq = 0;
      for (const band of tierBands) {
        for (let i = 0; i < band.count; i++) {
          const t = band.count <= 1 ? 0.5 : i / (band.count - 1);
          const baseAngle = Math.PI * 0.5 + (i / band.count) * Math.PI * 2;
          const angle = baseAngle + ((seq * goldenAngle) % 0.55) - 0.275;
          const r =
            i === 0
              ? band.r0 + 3.0
              : band.r0 + (band.r1 - band.r0) * ((t * 1.43 + (seq % 5) * 0.21) % 1);
          const mx = Math.cos(angle) * r;
          const mz = Math.sin(angle) * r;
          this.mobs.push(
            this.createMobEntity(spec.typeId, band.tier, spec.level, mx, mz)
          );
          seq++;
        }
      }

      // Мини-боссы по внешнему периметру зоны
      const mbCount = isLow ? Math.min(2, spec.miniBossCount) : Math.min(3, spec.miniBossCount);
      const mbRadius = spec.minRadius + span * 0.94;
      for (let i = 0; i < mbCount; i++) {
        const angle = Math.PI * 0.5 + (i / mbCount) * Math.PI * 2 + 0.14;
        const bx = Math.cos(angle) * mbRadius;
        const bz = Math.sin(angle) * mbRadius;
        this.mobs.push(
          this.createMobEntity(spec.typeId, 'miniboss', spec.level, bx, bz)
        );
      }
    }

    // 7-я зона (Пляж острова): Боссы всех видов + элитные стражи
    const bossPool: MobTypeId[] = [];
    const desiredBosses = isLow ? 6 : 8;
    for (let i = 0; i < desiredBosses; i++) {
      bossPool.push(ALL_MOB_TYPES[i % ALL_MOB_TYPES.length]);
    }
    const bossCount = bossPool.length;
    const bossMidR = (BOSS_ZONE_MIN_RADIUS + BOSS_ZONE_MAX_RADIUS) * 0.5;
    bossPool.forEach((typeId, idx) => {
      const angle = Math.PI * 0.5 + (idx / bossCount) * Math.PI * 2;
      const r =
        idx === 0
          ? BOSS_ZONE_MIN_RADIUS + 20.0
          : bossMidR + ((idx % 2 === 0 ? -1 : 1) * 28);
      const bx = Math.cos(angle) * r;
      const bz = Math.sin(angle) * r;
      this.mobs.push(this.createMobEntity(typeId, 'boss', 7, bx, bz));
    });

    const guardCount = isLow ? 6 : 12;
    for (let i = 0; i < guardCount; i++) {
      const typeId = ALL_MOB_TYPES[i % ALL_MOB_TYPES.length];
      const angle = Math.PI * 0.5 + ((i + 0.5) / guardCount) * Math.PI * 2;
      const r =
        BOSS_ZONE_MIN_RADIUS +
        18 +
        ((i * 37) % (BOSS_ZONE_MAX_RADIUS - BOSS_ZONE_MIN_RADIUS - 36));
      const gx = Math.cos(angle) * r;
      const gz = Math.sin(angle) * r;
      this.mobs.push(this.createMobEntity(typeId, 'elite', 7, gx, gz));
    }
  }

  /**
   * Построение тактического строя до 18 призванных существ:
   * - Танки (до 2) на передних флангах (не перекрывают бег игрока по центру)
   * - Миньоны распределены по бокам и сзади некроманта (игрок не бежит сквозь них)
   * - Арбалетчики (до 5) и Маги (до 5) сзади некроманта
   */
  private buildFormationSlots(stats: ComputedStats): {
    modelId: ModelId;
    lx: number;
    lz: number;
  }[] {
    const slots: { modelId: ModelId; lx: number; lz: number }[] = [];

    // 1. Танки на передних флангах (+Z по краям, проход по центру свободен)
    for (let i = 0; i < stats.tankCount; i++) {
      const lx = i === 0 ? -2.25 : 2.25;
      slots.push({ modelId: 'warrior', lx, lz: 1.85 });
    }

    // 2. Миньоны по бокам и сзади некроманта (чтобы не бежать сквозь них вперёд)
    for (let i = 0; i < stats.minionCount; i++) {
      const side = i % 2 === 0 ? -1 : 1;
      const pairIdx = Math.floor(i / 2);
      if (pairIdx === 0) {
        slots.push({ modelId: 'minion', lx: side * 2.15, lz: -0.35 });
      } else if (pairIdx === 1) {
        slots.push({ modelId: 'minion', lx: side * 3.15, lz: -1.45 });
      } else {
        const rearOffset = pairIdx - 2;
        slots.push({
          modelId: 'minion',
          lx: side * (1.25 + rearOffset * 1.1),
          lz: -2.35 - rearOffset * 0.45,
        });
      }
    }

    // 3. Арбалетчики сзади некроманта (-Z)
    for (let i = 0; i < stats.crossbowCount; i++) {
      const spread =
        stats.crossbowCount === 1 ? 0 : i - (stats.crossbowCount - 1) / 2;
      slots.push({
        modelId: 'rogue',
        lx: spread * 1.5,
        lz: -3.2 - Math.abs(spread) * 0.25,
      });
    }

    // 4. Маги в дальнем тылу (-Z)
    for (let i = 0; i < stats.mageCount; i++) {
      const spread = stats.mageCount === 1 ? 0 : i - (stats.mageCount - 1) / 2;
      slots.push({
        modelId: 'mage',
        lx: spread * 1.55,
        lz: -4.75 - Math.abs(spread) * 0.25,
      });
    }

    return slots;
  }

  private summonSquadInternal(withEffects: boolean, consumeMana: boolean) {
    if (!this.player || this.player.dead) return;
    if (consumeMana) {
      const inSafe =
        Math.hypot(this.player.root.position.x, this.player.root.position.z) <=
        SAFE_ZONE_RADIUS;
      if (!inSafe && this.playerMana < 24) return;
      if (!inSafe) this.playerMana = Math.max(0, this.playerMana - 24);
    }

    this.stats = computeNecromancerStats(
      this.talents,
      this.equipped,
      this.playerLevel
    );
    const desiredSlots = this.buildFormationSlots(this.stats);

    // Сохраняем живых союзников по типам, чтобы не пересоздавать без нужды
    const aliveBuckets: Record<ModelId, AllyActor[]> = {
      necromancer: [],
      warrior: [],
      minion: [],
      rogue: [],
      mage: [],
    };
    for (const c of this.companions) {
      if (!c.dead) {
        aliveBuckets[c.modelId].push(c);
      } else {
        this.destroyAlly(c);
      }
    }

    const updated: AllyActor[] = [];
    const cos = Math.cos(this.player.yaw);
    const sin = Math.sin(this.player.yaw);

    for (const s of desiredSlots) {
      const existing = aliveBuckets[s.modelId].shift();
      if (existing) {
        existing.formLocalX = s.lx;
        existing.formLocalZ = s.lz;
        const isTank = s.modelId === 'warrior';
        const isMage = s.modelId === 'mage';
        const isCrossbow = s.modelId === 'rogue';
        existing.maxHp = Math.round(
          (isTank ? 230 : isMage ? 115 : isCrossbow ? 130 : 155) *
            this.stats.minionHpMult
        );
        existing.hp = Math.min(existing.maxHp, existing.hp + 45);
        existing.damage = Math.round(
          (isTank ? 24 : isMage ? 28 : isCrossbow ? 26 : 22) *
            this.stats.minionDamageMult
        );
        updated.push(existing);
      } else {
        const sx = this.player.root.position.x + sin * s.lz + cos * s.lx;
        const sz = this.player.root.position.z + cos * s.lz - sin * s.lx;
        const ally = this.createAlly(s.modelId, 'ally', sx, sz, s.lx, s.lz);
        updated.push(ally);
        if (withEffects) {
          this.spawnPulseRing(sx, sz, 0x2dd4bf, 2.0);
        }
      }
    }

    // Удаляем лишних, если был сброс талантов
    Object.values(aliveBuckets).forEach((arr) => {
      arr.forEach((extra) => this.destroyAlly(extra));
    });

    this.companions = updated;
    if (withEffects) {
      this.spawnPulseRing(
        this.player.root.position.x,
        this.player.root.position.z,
        0x2dd4bf,
        4.2
      );
      soundSynth.playSummon();
    }
  }

  private spawnPulseRing(x: number, z: number, color: number, maxScale: number) {
    const ring = this.pulseRings.find((r) => !r.active);
    if (!ring) return;
    ring.active = true;
    ring.age = 0;
    ring.maxAge = 0.52;
    ring.maxScale = maxScale;
    ring.mat.color.setHex(color);
    ring.mat.opacity = 0.85;
    ring.mesh.position.set(x, groundHeightAt(x, z) + 0.08, z);
    ring.mesh.scale.setScalar(0.3);
    ring.mesh.visible = true;
  }

  private fireProjectile(
    kind: ProjectileKind,
    origin: THREE.Vector3,
    targetPos: THREE.Vector3,
    team: 'ally' | 'enemy',
    damage: number,
    color = 0x38bdf8,
    aoeSplash = false
  ) {
    const proj = this.projectiles.find((p) => !p.active && p.kind === kind);
    if (!proj) return;
    proj.active = true;
    proj.team = team;
    proj.damage = damage;
    proj.life = kind === 'skull' ? 1.55 : 1.45;
    proj.aoeSplash = aoeSplash;
    proj.pos.set(origin.x, groundHeightAt(origin.x, origin.z) + 1.25, origin.z);

    _v1.set(targetPos.x - origin.x, 0, targetPos.z - origin.z);
    if (_v1.lengthSq() < 0.001) _v1.set(0, 0, 1);
    const speed =
      kind === 'arrow'
        ? 26.0
        : kind === 'skull'
        ? 22.0
        : kind === 'wand'
        ? 28.0
        : 18.0;
    _v1.normalize().multiplyScalar(speed);
    proj.vel.copy(_v1);
    proj.mesh.position.copy(proj.pos);

    if (kind === 'orb') {
      ((proj.mesh as THREE.Mesh).material as THREE.MeshBasicMaterial).color.setHex(
        color
      );
    } else if (kind === 'wand') {
      ((proj.mesh as THREE.Mesh).material as THREE.MeshBasicMaterial).color.setHex(
        color
      );
      proj.mesh.lookAt(
        proj.pos.x + proj.vel.x,
        proj.pos.y,
        proj.pos.z + proj.vel.z
      );
    } else {
      proj.mesh.lookAt(
        proj.pos.x + proj.vel.x,
        proj.pos.y,
        proj.pos.z + proj.vel.z
      );
    }
    proj.mesh.visible = true;
  }

  // ---- Публичное API: Таланты, Инвентарь, Экипировка, Карта, Скиллы ----

  public allocateTalent(id: TalentId) {
    if (!canAllocateTalent(this.talents, id, this.playerLevel, this.talentPoints)) {
      return;
    }
    this.talents[id] += 1;
    this.talentPoints -= 1;
    this.applyStatsAndRefreshSquad();
    soundSynth.playSummon();
    this.emitArenaHud();
  }

  public respecTalents() {
    let spent = 0;
    (Object.keys(this.talents) as TalentId[]).forEach((k) => {
      spent += this.talents[k];
      this.talents[k] = 0;
    });
    if (spent === 0) return;
    this.talentPoints += spent;
    this.applyStatsAndRefreshSquad();
    this.emitArenaHud();
  }

  public useOrEquipInventoryItem(index: number) {
    const item = this.inventory[index];
    if (!item) return;

    if (item.kind === 'boss_bag') {
      if (this.unlockedExtraSlots >= MAX_EXTRA_BAG_SLOTS) return;
      this.unlockedExtraSlots += 1;
      this.inventory[index] = null;
      soundSynth.playLootPickup();
      this.emitArenaHud();
      return;
    }

    if (item.kind === 'equipment' && item.slot) {
      let targetSlot: EquipSlotId = item.slot;
      if (item.slot === 'ring1' || item.slot === 'ring2') {
        targetSlot = !this.equipped.ring1
          ? 'ring1'
          : !this.equipped.ring2
          ? 'ring2'
          : 'ring1';
      } else if (item.slot === 'trinket1' || item.slot === 'trinket2') {
        targetSlot = !this.equipped.trinket1
          ? 'trinket1'
          : !this.equipped.trinket2
          ? 'trinket2'
          : 'trinket1';
      }
      const prevEquipped = this.equipped[targetSlot];
      this.equipped[targetSlot] = item;
      this.inventory[index] = prevEquipped;
      this.applyStatsAndRefreshSquad();
      soundSynth.playLootPickup();
      this.emitArenaHud();
    }
  }

  public unequipSlot(slot: EquipSlotId) {
    const item = this.equipped[slot];
    if (!item) return;
    const freeIdx = this.findFreeInventoryIndex();
    if (freeIdx === -1) return;
    this.inventory[freeIdx] = item;
    this.equipped[slot] = null;
    this.applyStatsAndRefreshSquad();
    this.emitArenaHud();
  }

  public discardInventoryItem(index: number) {
    if (index < 0 || index >= this.inventory.length) return;
    this.inventory[index] = null;
    this.emitArenaHud();
  }

  public disassembleInventoryItem(index: number) {
    if (index < 0 || index >= this.inventory.length) return;
    const item = this.inventory[index];
    if (!item) return;
    const xpGain = getItemDisassembleXp(item);
    this.inventory[index] = null;
    this.awardPlayerXp(xpGain);
    this.lastLootText = `Разобрано «${item.name}»: +${xpGain} опыта`;
    this.lootToastTimer = 3.2;
    if (this.player) {
      this.spawnPulseRing(
        this.player.root.position.x,
        this.player.root.position.z,
        0xfbbf24,
        2.6
      );
    }
    soundSynth.playLootPickup();
    this.emitArenaHud();
  }

  private findFreeInventoryIndex(): number {
    const maxCap = BASE_INVENTORY_SLOTS + this.unlockedExtraSlots;
    for (let i = 0; i < maxCap; i++) {
      if (!this.inventory[i]) return i;
    }
    return -1;
  }

  private applyStatsAndRefreshSquad() {
    const prevMaxHp = this.stats.maxHp;
    const prevMaxMana = this.stats.maxMana;
    this.stats = computeNecromancerStats(
      this.talents,
      this.equipped,
      this.playerLevel
    );
    if (this.player) {
      this.player.maxHp = this.stats.maxHp;
      this.player.hp = Math.min(
        this.player.maxHp,
        this.player.hp + Math.max(0, this.stats.maxHp - prevMaxHp)
      );
      this.player.damage = this.stats.spellPower;
    }
    this.playerMana = Math.min(
      this.stats.maxMana,
      this.playerMana + Math.max(0, this.stats.maxMana - prevMaxMana)
    );
    // Призываем / обновляем отряд сразу после изменения талантов
    this.summonSquadInternal(true, false);
  }

  public setMode(nextMode: AppMode) {
    if (this.mode === nextMode) return;
    this.mode = nextMode;
    if (nextMode === 'inspector') {
      this.arenaGroup.visible = false;
      this.inspectorGroup.visible = true;
      this.orbitControls.enabled = true;
      this.orbitControls.target.set(0, 1.05, 0);
      this.camera.position.set(0, 2.0, 4.6);
      this.orbitControls.update();
      this.emitInspectorHud();
    } else {
      this.inspectorGroup.visible = false;
      this.arenaGroup.visible = true;
      this.orbitControls.enabled = false;
      this.emitArenaHud();
    }
  }

  public teleportToLevel(level: number) {
    if (this.mode !== 'arena' || !this.player || this.player.dead) return;
    let targetR = 0;
    if (level >= 1 && level <= 6) {
      const spec = MOB_LEVEL_SPECS[level - 1];
      targetR = spec.minRadius + 6.0;
    } else if (level === 7) {
      targetR = BOSS_ZONE_MIN_RADIUS + 6.0;
    }
    const ty = groundHeightAt(0, targetR);
    this.player.root.position.set(0, ty, targetR);

    const cos = Math.cos(this.player.yaw);
    const sin = Math.sin(this.player.yaw);
    for (const c of this.companions) {
      if (c.dead) continue;
      c.aiTarget = null;
      c.pendingTargetId = null;
      const sx =
        this.player.root.position.x + sin * c.formLocalZ + cos * c.formLocalX;
      const sz =
        this.player.root.position.z + cos * c.formLocalZ - sin * c.formLocalX;
      c.root.position.set(sx, groundHeightAt(sx, sz), sz);
    }
    this.clearTarget();
    this.spawnPulseRing(0, targetR, 0x2dd4bf, 3.6);
    this.emitArenaHud();
    this.emitMinimap();
  }

  public triggerSpellCast() {
    if (this.mode !== 'arena' || !this.player || this.player.dead) return;
    if (this.spellCooldown > 0) return;

    const manaCost = Math.max(6, 12 - this.talents.skull_mastery * 2);
    if (this.playerMana < manaCost) return;
    this.playerMana -= manaCost;

    this.spellCooldown = 0.65;
    this.abilityCooldowns['blue_skull'] = 0.65;
    this.player.actionLockTimer = 0.42;
    if (this.mountManager.phase === 'none') {
      this.playAllyClip(this.player, 'Spell1', true, 1.45);
    }
    soundSynth.playSkullCast();

    const keepFlightHeading =
      this.mountManager.phase === 'mounted' &&
      this.mountManager.isFlying &&
      (this.keys['KeyW'] || this.keys['ArrowUp'] || this.keys['KeyS'] || this.keys['ArrowDown'] || this.keys['KeyA'] || this.keys['ArrowLeft'] || this.keys['KeyD'] || this.keys['ArrowRight']);

    const selectedEnemy =
      this.selectedTargetKind === 'enemy' && this.selectedTargetId
        ? this.mobs.find(
            (m) =>
              m.id === this.selectedTargetId &&
              !m.dead &&
              m.hp > 0 &&
              m.root.visible
          )
        : null;
    const targetMob =
      selectedEnemy ||
      this.findNearestMob(this.cursorGroundPos, 4.5) ||
      this.findNearestMob(this.player.root.position, 24);

    if (targetMob) {
      if (this.selectedTargetKind === 'enemy' || !this.selectedTargetKind) {
        this.selectedTargetId = targetMob.id;
        this.selectedTargetKind = 'enemy';
      }
      if (!keepFlightHeading) {
        const dx = targetMob.root.position.x - this.player.root.position.x;
        const dz = targetMob.root.position.z - this.player.root.position.z;
        this.player.yaw = Math.atan2(dx, dz);
        this.player.root.rotation.y = this.player.yaw;
      }
      this.fireProjectile(
        'skull',
        this.player.root.position,
        targetMob.root.position,
        'ally',
        this.stats.spellPower,
        0x38bdf8,
        this.stats.skullSlowExplosion
      );
    } else {
      const dx = this.cursorGroundPos.x - this.player.root.position.x;
      const dz = this.cursorGroundPos.z - this.player.root.position.z;
      if (Math.hypot(dx, dz) > 0.3) {
        this.player.yaw = Math.atan2(dx, dz);
        this.player.root.rotation.y = this.player.yaw;
      }
      _v2.set(
        this.player.root.position.x + Math.sin(this.player.yaw) * 14,
        0,
        this.player.root.position.z + Math.cos(this.player.yaw) * 14
      );
      this.fireProjectile(
        'skull',
        this.player.root.position,
        _v2,
        'ally',
        this.stats.spellPower,
        0x38bdf8,
        this.stats.skullSlowExplosion
      );
    }
    this.emitArenaHud();
  }

  public triggerStaffAttack() {
    if (this.mode !== 'arena' || !this.player || this.player.dead) return;
    if (this.player.actionLockTimer > 0.15) return;

    this.abilityCooldowns['staff_strike'] = 0.9;
    this.player.actionLockTimer = 0.42;
    if (this.mountManager.phase === 'none') {
      this.playAllyClip(this.player, 'Staff_Attack', true, 1.25);
    }
    soundSynth.playStrike();

    const px = this.player.root.position.x;
    const pz = this.player.root.position.z;
    this.spawnPulseRing(px, pz, 0xf59e0b, 3.2);
    const dmg = Math.round(this.stats.spellPower * 1.05);
    for (const mob of this.mobs) {
      if (mob.dead || !mob.root.visible) continue;
      const dist = Math.hypot(mob.root.position.x - px, mob.root.position.z - pz);
      if (dist <= 3.6) {
        this.applyDamageToMob(mob, dmg, true);
      }
    }
    this.emitArenaHud();
  }

  public triggerSummonSquad() {
    if (this.mode !== 'arena' || !this.player || this.player.dead) return;
    if (this.summonCooldown > 0) return;
    this.summonCooldown = 3.0;
    this.abilityCooldowns['summon_squad'] = 3.0;
    this.player.actionLockTimer = 0.45;
    if (this.mountManager.phase === 'none') {
      this.playAllyClip(this.player, 'Spell1', true, 1.15);
    }
    this.summonSquadInternal(true, true);
    this.emitArenaHud();
  }

  private summonSpecificUnit(
    modelId: ModelId,
    abilityId: AbilityId,
    manaCost: number,
    cooldownSec: number
  ) {
    if (!this.player || this.player.dead) return;
    if ((this.abilityCooldowns[abilityId] || 0) > 0) return;

    this.stats = computeNecromancerStats(
      this.talents,
      this.equipped,
      this.playerLevel
    );
    const cap =
      modelId === 'minion'
        ? this.stats.minionCount
        : modelId === 'warrior'
        ? this.stats.tankCount
        : modelId === 'mage'
        ? this.stats.mageCount
        : modelId === 'rogue'
        ? this.stats.crossbowCount
        : 0;

    if (cap <= 0) {
      this.lastLootText = 'Откройте талант в окне Талантов (T) со 2-го ур.';
      this.lootToastTimer = 3.2;
      soundSynth.playUiClick();
      this.emitArenaHud();
      return;
    }

    const inSafe =
      Math.hypot(this.player.root.position.x, this.player.root.position.z) <=
      SAFE_ZONE_RADIUS;
    if (!inSafe && this.playerMana < manaCost) {
      this.lastLootText = 'Недостаточно маны!';
      this.lootToastTimer = 2.0;
      this.emitArenaHud();
      return;
    }

    // Удаляем мёртвых спутников и проверяем живых нужного типа
    for (let i = this.companions.length - 1; i >= 0; i--) {
      if (this.companions[i].dead) {
        this.destroyAlly(this.companions[i]);
        this.companions.splice(i, 1);
      }
    }

    const desiredSlots = this.buildFormationSlots(this.stats).filter(
      (s) => s.modelId === modelId
    );
    const aliveOfType = this.companions.filter((c) => c.modelId === modelId);
    const cos = Math.cos(this.player.yaw);
    const sin = Math.sin(this.player.yaw);

    // Если нужно призвать недостающих или подлечить/подтянуть уже призванных
    for (let i = 0; i < desiredSlots.length; i++) {
      const slot = desiredSlots[i];
      const existing = aliveOfType[i];
      const sx = this.player.root.position.x + sin * slot.lz + cos * slot.lx;
      const sz = this.player.root.position.z + cos * slot.lz - sin * slot.lx;
      if (existing) {
        existing.formLocalX = slot.lx;
        existing.formLocalZ = slot.lz;
        existing.hp = Math.min(existing.maxHp, existing.hp + Math.round(existing.maxHp * 0.35));
      } else {
        const ally = this.createAlly(modelId, 'ally', sx, sz, slot.lx, slot.lz);
        this.companions.push(ally);
        this.spawnPulseRing(sx, sz, 0x2dd4bf, 2.2);
      }
    }

    if (!inSafe) {
      this.playerMana = Math.max(0, this.playerMana - manaCost);
    }
    this.abilityCooldowns[abilityId] = cooldownSec;
    this.player.actionLockTimer = 0.38;
    if (this.mountManager.phase === 'none') {
      this.playAllyClip(this.player, 'Spell1', true, 1.25);
    }
    soundSynth.playSummon();
    this.emitArenaHud();
  }

  public triggerAbility(abilityId: AbilityId) {
    soundSynth.unlockAudio();
    if (abilityId === 'empty') {
      soundSynth.playUiClick();
      return;
    }
    if (this.mode !== 'arena' || !this.player || this.player.dead) return;
    const cd = this.abilityCooldowns[abilityId] || 0;
    if (cd > 0) return;

    switch (abilityId) {
      case 'blue_skull':
        this.triggerSpellCast();
        return;

      case 'wand_shot': {
        const cost = 4;
        if (this.playerMana < cost) {
          this.lastLootText = 'Недостаточно маны!';
          this.lootToastTimer = 1.8;
          this.emitArenaHud();
          return;
        }
        this.playerMana -= cost;
        this.abilityCooldowns['wand_shot'] = 0.4;
        this.player.actionLockTimer = 0.28;
        if (this.mountManager.phase === 'none') {
          this.playAllyClip(this.player, 'Spell1', true, 1.65);
        }
        soundSynth.playWandShot();

        const keepFlightHeading =
          this.mountManager.phase === 'mounted' &&
          this.mountManager.isFlying &&
          (this.keys['KeyW'] || this.keys['ArrowUp'] || this.keys['KeyS'] || this.keys['ArrowDown'] || this.keys['KeyA'] || this.keys['ArrowLeft'] || this.keys['KeyD'] || this.keys['ArrowRight']);

        const selectedEnemy =
          this.selectedTargetKind === 'enemy' && this.selectedTargetId
            ? this.mobs.find(
                (m) =>
                  m.id === this.selectedTargetId &&
                  !m.dead &&
                  m.hp > 0 &&
                  m.root.visible
              )
            : null;
        const targetMob =
          selectedEnemy ||
          this.findNearestMob(this.cursorGroundPos, 4.5) ||
          this.findNearestMob(this.player.root.position, 24);
        const dmg = Math.round(this.stats.spellPower * 0.72);

        if (targetMob) {
          if (this.selectedTargetKind === 'enemy' || !this.selectedTargetKind) {
            this.selectedTargetId = targetMob.id;
            this.selectedTargetKind = 'enemy';
          }
          if (!keepFlightHeading) {
            const dx = targetMob.root.position.x - this.player.root.position.x;
            const dz = targetMob.root.position.z - this.player.root.position.z;
            this.player.yaw = Math.atan2(dx, dz);
            this.player.root.rotation.y = this.player.yaw;
          }
          this.fireProjectile(
            'wand',
            this.player.root.position,
            targetMob.root.position,
            'ally',
            dmg,
            0x60a5fa
          );
        } else {
          _v2.set(
            this.player.root.position.x + Math.sin(this.player.yaw) * 14,
            0,
            this.player.root.position.z + Math.cos(this.player.yaw) * 14
          );
          this.fireProjectile(
            'wand',
            this.player.root.position,
            _v2,
            'ally',
            dmg,
            0x60a5fa
          );
        }
        this.emitArenaHud();
        return;
      }

      case 'summon_minion':
        this.summonSpecificUnit('minion', 'summon_minion', 12, 1.5);
        return;

      case 'summon_tank':
        this.summonSpecificUnit('warrior', 'summon_tank', 18, 2.0);
        return;

      case 'summon_mage':
        this.summonSpecificUnit('mage', 'summon_mage', 16, 2.0);
        return;

      case 'summon_crossbow':
        this.summonSpecificUnit('rogue', 'summon_crossbow', 16, 2.0);
        return;

      case 'staff_strike':
        this.triggerStaffAttack();
        return;

      case 'dark_heal': {
        const cost = 22;
        if (this.playerMana < cost) {
          this.lastLootText = 'Недостаточно маны для лечения!';
          this.lootToastTimer = 2.0;
          this.emitArenaHud();
          return;
        }
        this.playerMana -= cost;
        this.abilityCooldowns['dark_heal'] = 8.0;
        const healAmt = Math.round(
          this.player.maxHp * 0.35 + this.stats.spellPower * 0.8
        );
        this.player.hp = Math.min(this.player.maxHp, this.player.hp + healAmt);
        for (const c of this.companions) {
          if (!c.dead) {
            c.hp = Math.min(c.maxHp, c.hp + Math.round(c.maxHp * 0.45));
          }
        }
        this.spawnPulseRing(
          this.player.root.position.x,
          this.player.root.position.z,
          0x4ade80,
          4.2
        );
        soundSynth.playHeal();
        this.emitArenaHud();
        return;
      }

      case 'bone_shield': {
        if (!this.stats.boneShieldUnlocked) {
          this.lastLootText =
            'Сначала откройте «Костяной щит» в ветке талантов (T)!';
          this.lootToastTimer = 3.0;
          soundSynth.playUiClick();
          this.emitArenaHud();
          return;
        }
        const cost = 18;
        if (this.playerMana < cost) {
          this.lastLootText = 'Недостаточно маны для щита!';
          this.lootToastTimer = 2.0;
          this.emitArenaHud();
          return;
        }
        this.playerMana -= cost;
        this.abilityCooldowns['bone_shield'] = 12.0;
        this.boneShieldTimer = 6.5;
        this.spawnPulseRing(
          this.player.root.position.x,
          this.player.root.position.z,
          0xe2e8f0,
          3.8
        );
        soundSynth.playSummon();
        this.emitArenaHud();
        return;
      }

      case 'soul_nova': {
        const cost = 26;
        if (this.playerMana < cost) {
          this.lastLootText = 'Недостаточно маны для Кольца Бездны!';
          this.lootToastTimer = 2.0;
          this.emitArenaHud();
          return;
        }
        this.playerMana -= cost;
        this.abilityCooldowns['soul_nova'] = 10.0;
        this.player.actionLockTimer = 0.42;
        if (this.mountManager.phase === 'none') {
          this.playAllyClip(this.player, 'Spell1', true, 1.35);
        }
        soundSynth.playSkullCast();
        const px = this.player.root.position.x;
        const pz = this.player.root.position.z;
        this.spawnPulseRing(px, pz, 0x818cf8, 7.2);
        const novaDmg = Math.round(this.stats.spellPower * 1.45);
        for (const mob of this.mobs) {
          if (mob.dead || !mob.root.visible) continue;
          const d = Math.hypot(mob.root.position.x - px, mob.root.position.z - pz);
          if (d <= 7.5) {
            mob.slowTimer = 4.0;
            this.applyDamageToMob(mob, novaDmg, true);
          }
        }
        this.emitArenaHud();
        return;
      }

      case 'summon_squad':
        this.triggerSummonSquad();
        return;

      case 'recall_sanctuary':
        this.abilityCooldowns['recall_sanctuary'] = 5.0;
        this.teleportToLevel(0);
        soundSynth.playSummon();
        return;
    }
  }

  public resetArena() {
    this.setupArenaInitial();
    this.emitArenaHud();
    this.emitMinimap();
  }

  // ---- Инспектор моделей ----

  public selectInspectorSubject(subject: InspectorSubjectId) {
    if (this.inspectorSubject === subject) return;
    this.inspectorSubject = subject;
    this.loadInspectorSubject(subject);
  }

  public toggleInspectorBossPreview() {
    if (!isModelId(this.inspectorSubject)) {
      this.loadInspectorSubject(this.inspectorSubject);
    }
  }

  private clearInspectorObjects() {
    if (this.inspectorHelper) {
      this.inspectorGroup.remove(this.inspectorHelper);
      this.inspectorHelper.dispose();
      this.inspectorHelper = null;
    }
    if (this.inspectorSkeletal) {
      this.inspectorSkeletal.mixer.stopAllAction();
      this.inspectorGroup.remove(this.inspectorSkeletal.root);
      this.inspectorSkeletal = null;
    }
    if (this.inspectorMobRig) {
      this.inspectorGroup.remove(this.inspectorMobRig.root);
      this.inspectorMobRig = null;
    }
  }

  private loadInspectorSubject(subject: InspectorSubjectId) {
    this.clearInspectorObjects();

    if (isModelId(subject)) {
      const asset = this.registry.getAsset(subject);
      if (!asset) return;

      const inst = this.registry.spawnInstance(subject);
      inst.root.position.set(0, 0.1, 0);
      this.inspectorGroup.add(inst.root);
      this.inspectorSkeletal = inst;

      const spec = MODEL_SPECS[subject];
      const initialClip =
        inst.actions.get(spec.defaultIdleClip)?.getClip().name ||
        inst.clips[0]?.name ||
        '';
      this.inspectorActiveClip = initialClip;
      if (initialClip) {
        const action = inst.actions.get(initialClip);
        if (action) {
          action.reset().setEffectiveWeight(1).play();
          action.timeScale = this.inspectorSpeed;
          action.paused = !this.inspectorPlaying;
        }
      }

      if (this.inspectorShowBones) {
        this.inspectorHelper = new THREE.SkeletonHelper(inst.root);
        this.inspectorGroup.add(this.inspectorHelper);
      }
    } else {
      const rig = this.mobFactory.createMob(subject, 'elite');
      rig.root.position.set(0, 0.1, 0);
      this.inspectorGroup.add(rig.root);
      this.inspectorMobRig = rig;
      this.inspectorActiveClip = '';
    }

    this.emitInspectorHud();
  }

  public playInspectorClip(clipName: string) {
    if (!this.inspectorSkeletal) return;
    const prev = this.inspectorSkeletal.actions.get(this.inspectorActiveClip);
    const next = this.inspectorSkeletal.actions.get(clipName);
    if (!next) return;
    if (prev && prev !== next) prev.fadeOut(0.18);
    next.reset().setEffectiveWeight(1).fadeIn(0.18).play();
    next.setLoop(THREE.LoopRepeat, Infinity);
    next.timeScale = this.inspectorSpeed;
    this.inspectorPlaying = true;
    next.paused = false;
    this.inspectorActiveClip = clipName;
    this.emitInspectorHud();
  }

  public toggleInspectorPlay() {
    this.inspectorPlaying = !this.inspectorPlaying;
    if (this.inspectorSkeletal) {
      const action = this.inspectorSkeletal.actions.get(
        this.inspectorActiveClip
      );
      if (action) action.paused = !this.inspectorPlaying;
    }
    this.emitInspectorHud();
  }

  public setInspectorSpeed(speed: number) {
    this.inspectorSpeed = speed;
    if (this.inspectorSkeletal) {
      const action = this.inspectorSkeletal.actions.get(
        this.inspectorActiveClip
      );
      if (action) action.timeScale = speed;
    }
    this.emitInspectorHud();
  }

  public toggleInspectorBones() {
    this.inspectorShowBones = !this.inspectorShowBones;
    if (this.inspectorHelper) {
      this.inspectorGroup.remove(this.inspectorHelper);
      this.inspectorHelper.dispose();
      this.inspectorHelper = null;
    }
    if (this.inspectorShowBones && this.inspectorSkeletal) {
      this.inspectorHelper = new THREE.SkeletonHelper(
        this.inspectorSkeletal.root
      );
      this.inspectorGroup.add(this.inspectorHelper);
    }
    this.emitInspectorHud();
  }

  // ---- Боевая логика, опыт, лут, безопасная зона ----

  private findNearestMob(pos: THREE.Vector3, maxDist: number): MobActor | null {
    let best: MobActor | null = null;
    let bestDistSq = maxDist * maxDist;
    for (const m of this.mobs) {
      if (m.dead || !m.root.visible) continue;
      const dx = m.root.position.x - pos.x;
      const dz = m.root.position.z - pos.z;
      const dSq = dx * dx + dz * dz;
      if (dSq < bestDistSq) {
        bestDistSq = dSq;
        best = m;
      }
    }
    return best;
  }

  private findNearestAllyOutsideSafeZone(
    pos: THREE.Vector3,
    maxAggroDist: number
  ): AllyActor | null {
    let best: AllyActor | null = null;
    let bestDistSq = maxAggroDist * maxAggroDist;

    const candidates: AllyActor[] = [
      ...(this.player && !this.player.dead ? [this.player] : []),
      ...this.companions.filter((c) => !c.dead),
    ];

    for (const c of candidates) {
      const r = Math.hypot(c.root.position.x, c.root.position.z);
      if (r <= SAFE_ZONE_RADIUS) continue;
      const dSq =
        (c.root.position.x - pos.x) ** 2 + (c.root.position.z - pos.z) ** 2;
      if (dSq < bestDistSq) {
        bestDistSq = dSq;
        best = c;
      }
    }
    return best;
  }

  private applyDamageToAlly(target: AllyActor, dmg: number) {
    if (target.dead) return;
    if (
      Math.hypot(target.root.position.x, target.root.position.z) <=
      SAFE_ZONE_RADIUS
    ) {
      return;
    }
    let reduced =
      target.team === 'player'
        ? Math.max(2, Math.round(dmg * (1 - Math.min(0.55, this.stats.armor * 0.008))))
        : dmg;
    if (target.team === 'player' && this.boneShieldTimer > 0) {
      const factor = Math.max(0.25, 1 - this.stats.boneShieldReduction);
      reduced = Math.max(1, Math.round(reduced * factor));
    }
    target.hp = Math.max(0, target.hp - reduced);
    const spec = MODEL_SPECS[target.modelId];

    if (target.hp <= 0) {
      target.dead = true;
      target.stateLabel = 'dead';
      target.pendingTargetId = null;
      if (this.selectedTargetId === target.id) {
        this.selectedTargetId = null;
        this.selectedTargetKind = null;
      }
      if (this.hoveredEntityId === target.id) {
        this.hoveredEntityId = null;
        this.hoveredEntityKind = null;
      }
      this.playAllyClip(target, spec.deathClip, true, 1.0);
      this.emitArenaHud();
      return;
    }

    if (target.actionLockTimer <= 0 && target.windupTimer <= 0) {
      target.actionLockTimer = 0.28;
      this.playAllyClip(target, spec.hitClip, true, 1.25);
    }
  }

  private awardPlayerXp(xpGain: number) {
    this.playerXp += xpGain;
    let leveledUp = false;
    while (this.playerXp >= this.playerXpNext) {
      this.playerXp -= this.playerXpNext;
      this.playerLevel += 1;
      this.talentPoints += 1;
      this.playerXpNext = Math.round(this.playerXpNext * 1.32 + 35);
      leveledUp = true;
    }

    if (leveledUp) {
      this.stats = computeNecromancerStats(
        this.talents,
        this.equipped,
        this.playerLevel
      );
      if (this.player) {
        this.player.maxHp = this.stats.maxHp;
        this.player.hp = this.stats.maxHp;
        this.player.damage = this.stats.spellPower;
        this.spawnPulseRing(
          this.player.root.position.x,
          this.player.root.position.z,
          0xf59e0b,
          6.5
        );
      }
      this.playerMana = this.stats.maxMana;
      this.levelUpBanner = `Новый уровень ${this.playerLevel}! +1 очко таланта (T) · Восстановлены ОЗ и мана`;
      this.levelUpBannerTimer = 5.0;
      soundSynth.playLevelUp();
    }
  }

  private grantXpAndLoot(mob: MobActor) {
    const tierSpec = MOB_TIER_SPECS[mob.tier];
    const xpGain = Math.round(tierSpec.xpReward * (1 + (mob.level - 1) * 0.25));
    this.awardPlayerXp(xpGain);

    // Жатва душ
    if (this.stats.soulHarvestMana > 0 && this.player) {
      this.playerMana = Math.min(
        this.stats.maxMana,
        this.playerMana + this.stats.soulHarvestMana
      );
      this.player.hp = Math.min(
        this.player.maxHp,
        this.player.hp + this.talents.soul_harvest * 16
      );
    }

    // Золото за убийство
    const goldGain =
      mob.tier === 'boss' ? 18 : mob.tier === 'miniboss' ? 8 : mob.tier === 'elite' ? 4 : 2;
    this.playerGold += goldGain;

    // Выпадение сумок и шмота (общие кэшированные материалы без утечек на телефонах)
    const drops = generateDropsForKill(mob.level, mob.tier);
    if (drops.length > 0) {
      const hasBag = drops.some((d) => d.kind === 'boss_bag');
      const group = new THREE.Group();
      const mat = hasBag ? this.sharedLootBagMat : this.sharedLootGoldMat;
      const gem = new THREE.Mesh(this.sharedLootGeo, mat);
      gem.position.y = 0.45;
      group.add(gem);
      const lx = mob.root.position.x;
      const lz = mob.root.position.z;
      group.position.set(lx, groundHeightAt(lx, lz), lz);
      this.arenaGroup.add(group);
      this.groundLoots.push({
        id: `loot_${this.nextEntitySeq++}`,
        mesh: group,
        x: lx,
        z: lz,
        items: drops,
        age: 0,
      });
    }
  }

  private applyDamageToMob(mob: MobActor, dmg: number, fromNecromancer = false) {
    if (mob.dead) return;
    mob.hp = Math.max(0, mob.hp - dmg);
    mob.hitFlashTimer = 0.16;

    if (fromNecromancer && this.stats.lifeStealPct > 0 && this.player) {
      this.player.hp = Math.min(
        this.player.maxHp,
        this.player.hp + dmg * this.stats.lifeStealPct
      );
    }

    if (mob.hp <= 0) {
      mob.dead = true;
      mob.hp = 0;
      mob.activeSkillName = null;
      mob.windupTimer = 0;
      mob.respawnTimer =
        mob.tier === 'boss' ? 35 : mob.tier === 'miniboss' ? 25 : 18;
      mob.rig.root.rotation.x = -Math.PI * 0.45;
      mob.rig.root.position.y = 0.25;
      mob.ringMesh.visible = false;
      this.defeatedCount++;
      if (mob.tier === 'boss') {
        this.bossesDefeated++;
      }
      const clearedTarget =
        (this.selectedTargetKind === 'enemy' && this.selectedTargetId === mob.id) ||
        this.hoveredMobId === mob.id;
      if (this.selectedTargetKind === 'enemy' && this.selectedTargetId === mob.id) {
        this.selectedTargetId = null;
        this.selectedTargetKind = null;
      }
      if (this.hoveredMobId === mob.id) {
        this.hoveredMobId = null;
      }
      if (this.hoveredEntityKind === 'enemy' && this.hoveredEntityId === mob.id) {
        this.hoveredEntityId = null;
        this.hoveredEntityKind = null;
      }
      soundSynth.playMobDeath();
      this.grantXpAndLoot(mob);
      if (clearedTarget) {
        this.targetHighlightMesh.visible = false;
        this.emitArenaHud();
      }
    }
  }

  private steerAllyToward(
    actor: AllyActor,
    tx: number,
    tz: number,
    dt: number,
    useRun: boolean,
    speedMultiplier = 1.0
  ) {
    const dx = tx - actor.root.position.x;
    const dz = tz - actor.root.position.z;
    const dist = Math.hypot(dx, dz);
    if (dist < 0.05) return;

    const spec = MODEL_SPECS[actor.modelId];
    const moveSpeed = (useRun ? actor.runSpeed : actor.speed) * speedMultiplier;
    const step = Math.min(dist, moveSpeed * dt);
    actor.root.position.x += (dx / dist) * step;
    actor.root.position.z += (dz / dist) * step;

    const r = Math.hypot(actor.root.position.x, actor.root.position.z);
    if (r > ARENA_RADIUS - 1.5) {
      const s = (ARENA_RADIUS - 1.5) / r;
      actor.root.position.x *= s;
      actor.root.position.z *= s;
    }
    this.resolveWorldObstacleCollision(actor.root.position, 0.52);
    actor.root.position.y = this.getGroundedEntityY(
      actor.root.position.x,
      actor.root.position.z,
      0.32
    );

    const targetYaw = Math.atan2(dx, dz);
    actor.yaw += normalizeAngleDiff(targetYaw, actor.yaw) * Math.min(1, dt * 10);
    actor.root.rotation.y = actor.yaw;

    actor.stateLabel = useRun ? 'running' : 'walking';
    this.playAllyClip(
      actor,
      useRun ? spec.defaultRunClip : spec.defaultWalkClip,
      false,
      useRun ? Math.min(1.85, 1.15 * speedMultiplier) : 1.0
    );
  }

  private thinkAlly(
    actor: AllyActor,
    playerInSafeZone: boolean,
    forceFollowPlayer = false
  ) {
    if (forceFollowPlayer) {
      actor.aiTarget = null;
      actor.pendingTargetId = null;
      return;
    }
    const isRangedUnit = actor.modelId === 'rogue' || actor.modelId === 'mage';
    const target = playerInSafeZone
      ? null
      : this.findNearestMob(actor.root.position, isRangedUnit ? 14.5 : 11.5);
    actor.aiTarget = target;
    if (!target) return;

    const dx = target.root.position.x - actor.root.position.x;
    const dz = target.root.position.z - actor.root.position.z;
    if (dx * dx + dz * dz > actor.attackRange * actor.attackRange) return;
    if (actor.attackCooldownTimer > 0) return;

    const spec = MODEL_SPECS[actor.modelId];
    const targetYaw = Math.atan2(dx, dz);
    actor.yaw += normalizeAngleDiff(targetYaw, actor.yaw) * 0.35;
    actor.root.rotation.y = actor.yaw;

    const clip =
      spec.attackClips[Math.floor(Math.random() * spec.attackClips.length)];
    actor.stateLabel = 'attacking';
    actor.attackCooldownTimer = actor.attackCooldown;
    actor.actionLockTimer = 0.62;
    actor.windupTimer = 0.3;
    actor.pendingTargetId = target.id;
    this.playAllyClip(actor, clip, true, 1.2);
  }

  private updateAllyFormationMovement(
    actor: AllyActor,
    player: AllyActor,
    playerInSafeZone: boolean,
    pCos: number,
    pSin: number,
    dt: number,
    isMounted = false,
    isMountTransition = false
  ) {
    const distFromPlayer = Math.hypot(
      actor.root.position.x - player.root.position.x,
      actor.root.position.z - player.root.position.z
    );

    // Smoothly disengage skeletons from distant fights during mount/dismount or when mounted and pulling away.
    // Never teleport/snap them during the mount portal animation.
    const leashDist = isMounted ? 12.0 : 22.0;
    if (isMountTransition || distFromPlayer > leashDist) {
      actor.aiTarget = null;
      actor.pendingTargetId = null;
      actor.windupTimer = 0;
    }

    const selectedTarget =
      !playerInSafeZone &&
      !isMountTransition &&
      actor.aiTarget &&
      !actor.aiTarget.dead &&
      actor.aiTarget.hp > 0 &&
      actor.aiTarget.root.visible
        ? actor.aiTarget
        : null;
    const isRangedUnit = actor.modelId === 'rogue' || actor.modelId === 'mage';

    if (selectedTarget) {
      const dx = selectedTarget.root.position.x - actor.root.position.x;
      const dz = selectedTarget.root.position.z - actor.root.position.z;
      const dist = Math.hypot(dx, dz);

      if (dist <= actor.attackRange) {
        const targetYaw = Math.atan2(dx, dz);
        actor.yaw += normalizeAngleDiff(targetYaw, actor.yaw) * Math.min(1, dt * 12);
        actor.root.rotation.y = actor.yaw;
        actor.stateLabel = 'idle';
        this.playAllyClip(actor, MODEL_SPECS[actor.modelId].defaultIdleClip, false, 1.0);
        return;
      }

      if (!isRangedUnit) {
        this.steerAllyToward(
          actor,
          selectedTarget.root.position.x,
          selectedTarget.root.position.z,
          dt,
          dist > 4.0
        );
        return;
      }
    }

    const tx =
      player.root.position.x +
      pSin * actor.formLocalZ +
      pCos * actor.formLocalX;
    const tz =
      player.root.position.z +
      pCos * actor.formLocalZ -
      pSin * actor.formLocalX;
    const distToSlot = Math.hypot(
      tx - actor.root.position.x,
      tz - actor.root.position.z
    );
    const formationThreshold = selectedTarget && isRangedUnit ? 0.7 : 0.65;

    if (distToSlot > formationThreshold) {
      const mountBoost = isMounted
        ? distToSlot > 8
          ? 2.15
          : 1.7
        : distToSlot > 12
          ? 1.45
          : 1.0;
      this.steerAllyToward(
        actor,
        tx,
        tz,
        dt,
        distToSlot > 3.2 || isMounted,
        mountBoost
      );
    } else {
      actor.yaw +=
        normalizeAngleDiff(player.yaw, actor.yaw) * Math.min(1, dt * 6);
      actor.root.rotation.y = actor.yaw;
      actor.stateLabel = 'idle';
      this.playAllyClip(actor, MODEL_SPECS[actor.modelId].defaultIdleClip, false, 1.0);
    }
  }

  private updateAllyCommon(actor: AllyActor, dt: number) {
    actor.animationAccumulator += dt;
    if (
      actor.team === 'player' ||
      (this.simulationFrame & 1) === actor.animationPhase
    ) {
      actor.mixer.update(actor.animationAccumulator);
      actor.animationAccumulator = 0;
    }
    if (actor.attackCooldownTimer > 0) {
      actor.attackCooldownTimer = Math.max(0, actor.attackCooldownTimer - dt);
    }
    if (actor.actionLockTimer > 0) {
      actor.actionLockTimer = Math.max(0, actor.actionLockTimer - dt);
    }
  }

  private updateFbxMobMixer(mob: MobActor, dt: number) {
    if (!mob.fbxMob) return;
    mob.animationAccumulator += dt;
    if ((this.simulationFrame & 1) === mob.animationPhase) {
      mob.fbxMob.mixer.update(mob.animationAccumulator);
      mob.animationAccumulator = 0;
    }
  }

  private animateMobPose(mob: MobActor, isMoving: boolean, dt: number) {
    if (mob.fbxMob) {
      mob.attackAnimTimer = Math.max(0, mob.attackAnimTimer - dt);
      const nextState = mob.hitFlashTimer > 0
        ? 'hit'
        : mob.attackAnimTimer > 0
        ? 'attack'
        : isMoving
        ? 'move'
        : 'idle';
      this.fbxMobRegistry.playState(mob.fbxMob, nextState);
      this.updateFbxMobMixer(mob, dt);
      return;
    }

    const damp = Math.min(1, dt * 14);
    const baseBodyY = mob.typeId === 'mountain_dragon' ? 0.72 : 0.62;

    if (mob.attackAnimTimer > 0) {
      mob.attackAnimTimer = Math.max(0, mob.attackAnimTimer - dt);
      const swing = Math.sin((mob.attackAnimTimer / 0.45) * Math.PI);
      mob.rig.rightArm.rotation.x = THREE.MathUtils.lerp(
        mob.rig.rightArm.rotation.x,
        -swing * 1.45,
        damp
      );
      mob.rig.leftArm.rotation.x = THREE.MathUtils.lerp(
        mob.rig.leftArm.rotation.x,
        -swing * 0.65,
        damp
      );
      mob.rig.leftLeg.rotation.x = THREE.MathUtils.lerp(
        mob.rig.leftLeg.rotation.x,
        0,
        damp
      );
      mob.rig.rightLeg.rotation.x = THREE.MathUtils.lerp(
        mob.rig.rightLeg.rotation.x,
        0,
        damp
      );
      return;
    }

    if (isMoving) {
      mob.walkPhase +=
        dt * (mob.tier === 'boss' || mob.tier === 'miniboss' ? 6.2 : 7.8);
      const s = Math.sin(mob.walkPhase);
      mob.rig.leftLeg.rotation.x = THREE.MathUtils.lerp(
        mob.rig.leftLeg.rotation.x,
        s * 0.52,
        damp
      );
      mob.rig.rightLeg.rotation.x = THREE.MathUtils.lerp(
        mob.rig.rightLeg.rotation.x,
        -s * 0.52,
        damp
      );
      mob.rig.leftArm.rotation.x = THREE.MathUtils.lerp(
        mob.rig.leftArm.rotation.x,
        -s * 0.42,
        damp
      );
      mob.rig.rightArm.rotation.x = THREE.MathUtils.lerp(
        mob.rig.rightArm.rotation.x,
        s * 0.42,
        damp
      );
      mob.rig.body.position.y = THREE.MathUtils.lerp(
        mob.rig.body.position.y,
        baseBodyY + Math.abs(s) * 0.045,
        damp
      );
    } else {
      mob.walkPhase += dt * 2.2;
      const idleBob = Math.sin(mob.walkPhase) * 0.03;
      mob.rig.leftLeg.rotation.x = THREE.MathUtils.lerp(
        mob.rig.leftLeg.rotation.x,
        0,
        damp
      );
      mob.rig.rightLeg.rotation.x = THREE.MathUtils.lerp(
        mob.rig.rightLeg.rotation.x,
        0,
        damp
      );
      mob.rig.leftArm.rotation.x = THREE.MathUtils.lerp(
        mob.rig.leftArm.rotation.x,
        idleBob,
        damp
      );
      mob.rig.rightArm.rotation.x = THREE.MathUtils.lerp(
        mob.rig.rightArm.rotation.x,
        -idleBob,
        damp
      );
      mob.rig.body.position.y = THREE.MathUtils.lerp(
        mob.rig.body.position.y,
        baseBodyY + (mob.typeId === 'mountain_dragon' ? idleBob * 2.2 : idleBob),
        damp
      );
    }
  }

  private updateArenaSimulation(dt: number) {
    this.simulationFrame += 1;
    if (this.spellCooldown > 0) {
      this.spellCooldown = Math.max(0, this.spellCooldown - dt);
    }
    if (this.summonCooldown > 0) {
      this.summonCooldown = Math.max(0, this.summonCooldown - dt);
    }
    if (this.boneShieldTimer > 0) {
      this.boneShieldTimer = Math.max(0, this.boneShieldTimer - dt);
    }
    if (this.boneShieldMesh) {
      this.boneShieldMesh.visible = this.boneShieldTimer > 0;
      if (this.boneShieldMesh.visible) {
        this.boneShieldMesh.position.y =
          1.15 + Math.sin(this.elapsed * 5.2) * 0.04;
      }
    }
    for (const key of Object.keys(this.abilityCooldowns)) {
      if (this.abilityCooldowns[key] > 0) {
        this.abilityCooldowns[key] = Math.max(0, this.abilityCooldowns[key] - dt);
      }
    }
    if (this.lootToastTimer > 0) {
      this.lootToastTimer -= dt;
      if (this.lootToastTimer <= 0) this.lastLootText = null;
    }
    if (this.levelUpBannerTimer > 0) {
      this.levelUpBannerTimer -= dt;
      if (this.levelUpBannerTimer <= 0) this.levelUpBanner = null;
    }

    const player = this.player;
    const playerRadius = player
      ? Math.hypot(player.root.position.x, player.root.position.z)
      : 0;
    const playerInSafeZone = playerRadius <= SAFE_ZONE_RADIUS;
    const playerZone = getZoneInfoByRadius(playerRadius).level;
    this.natureRuntime?.updateVisibleZone(playerZone);

    // 1. Движение Некроманта клавишами (WASD / Стрелки + Shift, Пробел — прыжок)
    if (player) {
      this.updateAllyCommon(player, dt);
      if (!player.dead) {
        // Регенерация маны и лечение в святилище
        const manaBonus = playerInSafeZone ? 2.2 : 1.0;
        this.playerMana = Math.min(
          this.stats.maxMana,
          this.playerMana + this.stats.manaRegen * manaBonus * dt
        );
        if (playerInSafeZone && player.hp < player.maxHp) {
          player.hp = Math.min(player.maxHp, player.hp + 20 * dt);
        }

        const mountPhase = this.mountManager.phase;
        const mountSpec = this.mountManager.getActiveSpec();
        const isPortalLocked =
          mountPhase === 'summoning' || mountPhase === 'dismissing';
        const isMounted = mountPhase === 'mounted';
        const isFlying = isMounted && this.mountManager.isFlying;

        // Вертикальная физика прыжка (Пробел) — отключена во время полёта на грифоне
        if (!isFlying && !this.playerGrounded) {
          this.playerJumpOffset += this.playerJumpVel * dt;
          this.playerJumpVel -= 30.0 * dt;
          if (this.playerJumpOffset <= 0) {
            this.playerJumpOffset = 0;
            this.playerJumpVel = 0;
            this.playerGrounded = true;
          }
        }

        let ix = 0;
        let iz = 0;
        if (!isPortalLocked) {
          if (this.keys['KeyW'] || this.keys['ArrowUp']) iz -= 1;
          if (this.keys['KeyS'] || this.keys['ArrowDown']) iz += 1;
          if (this.keys['KeyA'] || this.keys['ArrowLeft']) ix -= 1;
          if (this.keys['KeyD'] || this.keys['ArrowRight']) ix += 1;
        }

        const sprint =
          this.keys['ShiftLeft'] || this.keys['ShiftRight'] ? 1.35 : 1.0;
        const isMoving = ix !== 0 || iz !== 0;

        // Свободный 3D-полёт как в WoW: ПКМ + мышь задают курс и тангаж, W/Shift летят точно по взгляду!
        const shieldBoost = this.boneShieldTimer > 0 ? 1.18 : 1.0;
        const mountSpeedMult = isMounted && mountSpec
          ? isFlying
            ? mountSpec.flySpeedMult
            : mountSpec.speedMult
          : 1.0;
        const moveSpeed = player.speed * sprint * shieldBoost * mountSpeedMult;

        if (!isFlying) {
          this.flightPitch = 0;
          if (this.camOrbitPitch < 0.06) {
            this.camOrbitPitch = THREE.MathUtils.lerp(this.camOrbitPitch, 0.22, Math.min(1, dt * 8));
          }
        } else if (this.isRotatingCamera) {
          // Удерживая ПКМ, плавно управляем тангажом вверх/вниз (0.28 = горизонт)
          const targetPitch = THREE.MathUtils.clamp(0.28 - this.camOrbitPitch, -0.78, 0.78);
          this.flightPitch = THREE.MathUtils.lerp(this.flightPitch, targetPitch, Math.min(1, dt * 14));
          // При повороте ПКМ на месте (зависание) лев тоже поворачивается лицом по курсу камеры!
          const camForwardYaw = Math.atan2(-Math.sin(this.camOrbitYaw), -Math.cos(this.camOrbitYaw));
          player.yaw += normalizeAngleDiff(camForwardYaw, player.yaw) * Math.min(1, dt * 10);
          player.root.rotation.y = player.yaw;
        }

        if (isMoving) {
          const cos = Math.cos(this.camOrbitYaw);
          const sin = Math.sin(this.camOrbitYaw);
          const wx = ix * cos + iz * sin;
          const wz = -ix * sin + iz * cos;
          const len = Math.hypot(wx, wz) || 1;
          const nx = wx / len;
          const nz = wz / len;
          const horizScale = isFlying ? Math.cos(this.flightPitch) : 1.0;

          player.root.position.x += nx * moveSpeed * horizScale * dt;
          player.root.position.z += nz * moveSpeed * horizScale * dt;
          const r = Math.hypot(player.root.position.x, player.root.position.z);
          if (r > ARENA_RADIUS - 1.5) {
            const s = (ARENA_RADIUS - 1.5) / r;
            player.root.position.x *= s;
            player.root.position.z *= s;
          }
          // На земле — коллизия камней и стен; в полёте — свободно над препятствиями!
          if (!isFlying || this.mountManager.flightAltitude < 2.2) {
            this.resolveWorldObstacleCollision(player.root.position, 0.58);
          }

          const targetYaw = Math.atan2(nx, nz);
          player.yaw +=
            normalizeAngleDiff(targetYaw, player.yaw) *
            Math.min(1, dt * (isFlying ? (this.isRotatingCamera ? 13 : 9.5) : 12));
          player.root.rotation.y = player.yaw;

          if (!isMounted && player.actionLockTimer <= 0) {
            player.stateLabel = 'running';
            this.playAllyClip(player, 'Run', false, sprint > 1 ? 1.15 : 0.92);
          }
        } else if (!isMounted && !isPortalLocked && player.actionLockTimer <= 0) {
          player.stateLabel = 'idle';
          this.playAllyClip(player, 'Idle_Weapon', false, 1.0);
        }

        // Вертикальная скорость в полёте:
        // - Пробел: чистый подъём вверх
        // - Ctrl или C: плавное снижение (X и Z освобождены под действия и НЕ роняют маунта!)
        // - W/Shift + наклон ПКМ: полноценный 3D-полёт по направлению взгляда со скоростью маунта!
        let climbInput = 0;
        if (isFlying) {
          const isBackward = iz > 0 && ix === 0;
          if (this.keys['Space']) climbInput += 1.0;
          if (this.keys['ControlLeft'] || this.keys['ControlRight'] || this.keys['KeyC']) {
            climbInput -= 1.0;
          }
          if (isMoving && Math.abs(this.flightPitch) > 0.025) {
            const pitchDir = isBackward ? -1 : 1;
            const verticalSpeed = moveSpeed * Math.sin(this.flightPitch) * pitchDir;
            // Нормализуем к базовой скорости MountManager (10.5 м/с)
            climbInput += verticalSpeed / 10.5;
          }
        }

        const turnDelta = normalizeAngleDiff(this.camOrbitYaw, this.prevCamOrbitYaw);
        this.prevCamOrbitYaw = this.camOrbitYaw;
        const turnRate = THREE.MathUtils.clamp((turnDelta / Math.max(0.008, dt)) * 0.30, -1, 1);

        const baseGroundY = this.getGroundedEntityY(
          player.root.position.x,
          player.root.position.z,
          0.35
        );

        // Ленивая подгрузка витрины маунтов только рядом с Конюхом (экономит ~14.5 МБ на старте).
        if (this.mountManager.isNearStable(player.root.position.x, player.root.position.z)) {
          this.mountManager.ensureShowcaseLoaded();
        }
        // Обновление маунтов, портала справа и полёта крылатого льва
        this.mountManager.update(
          dt,
          player.root.position.x,
          baseGroundY,
          player.root.position.z,
          player.yaw,
          isMoving,
          sprint > 1.05 || (isMounted && isMoving && !this.keys['KeyS']),
          !this.playerGrounded && !isFlying,
          climbInput,
          this.flightPitch,
          turnRate
        );

        // Применяем одноразовый сдвиг мировой позиции при завершении посадки справа / схода влево (без рывка)
        let syncedGroundY = baseGroundY;
        if (this.mountManager.consumeWorldShift(this.mountWorldShift)) {
          player.root.position.x += this.mountWorldShift.x;
          player.root.position.z += this.mountWorldShift.z;
          const sr = Math.hypot(player.root.position.x, player.root.position.z);
          if (sr > ARENA_RADIUS - 1.5) {
            const sc = (ARENA_RADIUS - 1.5) / sr;
            player.root.position.x *= sc;
            player.root.position.z *= sc;
          }
          if (!isFlying) {
            this.resolveWorldObstacleCollision(player.root.position, 0.58);
          }
          syncedGroundY = this.getGroundedEntityY(
            player.root.position.x,
            player.root.position.z,
            0.35
          );
        }

        // Применение смещения и клипа всадника во время портала справа / посадки / полёта
        const riderOverride = this.mountManager.currentRiderClipOverride;
        if (riderOverride && player.currentClip !== riderOverride) {
          const isOnce = riderOverride === 'Mount' || riderOverride === 'Dismount';
          this.playAllyClip(player, riderOverride, isOnce, 1.0);
        }

        // Прячем посох, пока некромант сидит в седле
        const hideStaff = Boolean(riderOverride && riderOverride.startsWith('Mounted_'));
        for (const obj of this.playerStaffObjects) {
          if (obj.visible === hideStaff) obj.visible = !hideStaff;
        }

        const offX = this.mountManager.riderLocalOffsetX;
        player.modelRoot.position.set(
          offX,
          this.mountManager.riderLocalOffsetY,
          this.mountManager.riderLocalOffsetZ
        );
        player.modelRoot.rotation.set(
          this.mountManager.riderPitchX,
          this.mountManager.riderYawY,
          this.mountManager.riderRollZ
        );
        if (this.mountManager.phase === 'none') {
          player.modelRoot.position.set(0, 0, 0);
          player.modelRoot.rotation.set(0, 0, 0);
        }

        player.root.position.y =
          syncedGroundY + (isFlying ? 0 : this.playerJumpOffset);
      }
    }

    // 2. Summoned squad: stagger target/formation decisions at 150ms per ally;
    // movement and terrain grounding remain frame-by-frame and use the math sampler.
    const pCos = player ? Math.cos(player.yaw) : 1;
    const pSin = player ? Math.sin(player.yaw) : 0;
    const playerMountPhase = this.mountManager.phase;
    const playerIsMounted = playerMountPhase === 'mounted';
    const playerInMountTransition =
      playerMountPhase === 'summoning' || playerMountPhase === 'dismissing';
    const playerMovingOnMount =
      playerIsMounted &&
      Boolean(
        this.keys['KeyW'] ||
          this.keys['KeyS'] ||
          this.keys['KeyA'] ||
          this.keys['KeyD'] ||
          this.keys['ArrowUp'] ||
          this.keys['ArrowDown'] ||
          this.keys['ArrowLeft'] ||
          this.keys['ArrowRight']
      );

    for (const ally of this.companions) {
      this.updateAllyCommon(ally, dt);
      if (ally.dead) continue;

      if (playerInSafeZone && ally.hp < ally.maxHp) {
        ally.hp = Math.min(ally.maxHp, ally.hp + 12 * dt);
      }

      if (playerInMountTransition) {
        // Cancel pending combat swings cleanly when mounting/dismounting so skeletons regroup smoothly.
        ally.aiTarget = null;
        ally.pendingTargetId = null;
        ally.windupTimer = 0;
      }

      if (ally.windupTimer > 0) {
        ally.windupTimer = Math.max(0, ally.windupTimer - dt);
        if (ally.windupTimer <= 0 && ally.pendingTargetId) {
          const target = this.mobs.find(
            (m) => m.id === ally.pendingTargetId && !m.dead && m.root.visible
          );
          ally.pendingTargetId = null;
          if (target) {
            if (ally.modelId === 'rogue') {
              this.fireProjectile(
                'arrow',
                ally.root.position,
                target.root.position,
                'ally',
                ally.damage
              );
              soundSynth.playCrossbowShot();
            } else if (ally.modelId === 'mage') {
              this.fireProjectile(
                'orb',
                ally.root.position,
                target.root.position,
                'ally',
                ally.damage,
                0xc084fc
              );
              soundSynth.playSpellCast();
            } else {
              const dist = Math.hypot(
                target.root.position.x - ally.root.position.x,
                target.root.position.z - ally.root.position.z
              );
              if (dist <= ally.attackRange + 0.9) {
                this.applyDamageToMob(target, ally.damage);
                soundSynth.playStrike();
              }
            }
          }
        }
        continue;
      }

      ally.aiThinkTimer -= dt;
      if (ally.aiThinkTimer <= 0) {
        // Reset even while action-locked so a long cast cannot create a catch-up burst.
        ally.aiThinkTimer += 0.15;
        if (ally.aiThinkTimer <= 0) ally.aiThinkTimer = 0.15;
        if (ally.actionLockTimer <= 0) {
          this.thinkAlly(
            ally,
            playerInSafeZone,
            playerInMountTransition || playerMovingOnMount
          );
        }
      }

      if (ally.actionLockTimer > 0 || !player || player.dead) continue;
      this.updateAllyFormationMovement(
        ally,
        player,
        playerInSafeZone,
        pCos,
        pSin,
        dt,
        playerIsMounted,
        playerInMountTransition
      );
    }

    // 3. Wild enemies are culled beyond 45m (34m on mobile phones for silky FPS).
    const activeRadius = this.isMobileDevice ? 34 : 45;
    const mobActiveRadiusSq = activeRadius * activeRadius;
    const px = player ? player.root.position.x : 0;
    const pz = player ? player.root.position.z : 0;

    for (const mob of this.mobs) {
      const dxToPlayer = mob.root.position.x - px;
      const dzToPlayer = mob.root.position.z - pz;
      const distToPlayerSq =
        dxToPlayer * dxToPlayer + dzToPlayer * dzToPlayer;
      const nearZone = Math.abs(mob.level - playerZone) <= 1;
      const isVisible = nearZone && distToPlayerSq <= mobActiveRadiusSq;
      mob.root.visible = isVisible;

      if (!isVisible) {
        // Do not retain a target reference to a mob which has left the active world radius.
        if (this.selectedTargetKind === 'enemy' && this.selectedTargetId === mob.id) {
          this.selectedTargetId = null;
          this.selectedTargetKind = null;
        }
        if (this.hoveredMobId === mob.id) this.hoveredMobId = null;
        if (this.hoveredEntityKind === 'enemy' && this.hoveredEntityId === mob.id) {
          this.hoveredEntityId = null;
          this.hoveredEntityKind = null;
        }
        // Respawn time is just a counter; expensive AI and animation stay fully paused.
        if (mob.dead && mob.respawnTimer > 0) {
          mob.respawnTimer = Math.max(0, mob.respawnTimer - dt);
        }
        continue;
      }

      mob.root.position.y = groundHeightAt(mob.root.position.x, mob.root.position.z) + 0.02;

      if (mob.dead) {
        if (mob.fbxMob) {
          this.fbxMobRegistry.playState(mob.fbxMob, 'death');
          this.updateFbxMobMixer(mob, dt);
          mob.root.position.y = groundHeightAt(mob.root.position.x, mob.root.position.z) + 0.02;
        }
        mob.respawnTimer -= dt;
        if (mob.respawnTimer <= 0) {
          mob.dead = false;
          mob.isChasing = false;
          mob.activeSkillName = null;
          mob.windupTimer = 0;
          mob.hp = mob.maxHp;
          mob.slowTimer = 0;
          mob.root.position.set(
            mob.homeX,
            groundHeightAt(mob.homeX, mob.homeZ) + 0.02,
            mob.homeZ
          );
          mob.rig.root.rotation.x = 0;
          mob.rig.root.position.y = 0;
          if (mob.fbxMob) {
            this.fbxMobRegistry.playState(mob.fbxMob, 'idle');
          }
          mob.ringMesh.visible = true;
          mob.root.visible = isVisible;
          // Ensure a respawned enemy never hijacks the target frame.
          if (this.selectedTargetKind === 'enemy' && this.selectedTargetId === mob.id) {
            this.selectedTargetId = null;
            this.selectedTargetKind = null;
          }
          if (this.hoveredMobId === mob.id) this.hoveredMobId = null;
        }
        continue;
      }

      // Visibility was already evaluated against the strict 45m active radius above.
      mob.root.visible = isVisible;
      const stepDt = dt;

      if (mob.slowTimer > 0) mob.slowTimer = Math.max(0, mob.slowTimer - stepDt);
      if (mob.attackCooldownTimer > 0) {
        mob.attackCooldownTimer = Math.max(0, mob.attackCooldownTimer - stepDt);
      }

      if (mob.hitFlashTimer > 0) {
        mob.hitFlashTimer -= stepDt;
        mob.rig.body.rotation.x = -0.25;
      } else {
        mob.rig.body.rotation.x = 0;
      }

      if (mob.windupTimer > 0) {
        mob.windupTimer -= stepDt;
        if (mob.windupTimer <= 0) {
          mob.activeSkillName = null;
          const target = this.findNearestAllyOutsideSafeZone(
            mob.root.position,
            mob.attackRange + 1.8
          );
          if (target) {
            if (mob.isRanged) {
              this.fireProjectile(
                'orb',
                mob.root.position,
                target.root.position,
                'enemy',
                mob.damage,
                0xf43f5e
              );
            } else {
              const dist = Math.hypot(
                target.root.position.x - mob.root.position.x,
                target.root.position.z - mob.root.position.z
              );
              if (dist <= mob.attackRange + 0.85) {
                this.applyDamageToAlly(target, mob.damage);
              }
            }
          }
        }
        this.animateMobPose(mob, false, stepDt);
        mob.root.position.y = groundHeightAt(mob.root.position.x, mob.root.position.z) + 0.02;
        continue;
      }

      const aggroRadius =
        mob.tier === 'boss' ? 18 : mob.tier === 'miniboss' ? 15 : 12.5;
      const target = this.findNearestAllyOutsideSafeZone(
        mob.root.position,
        aggroRadius
      );

      let isMoving = false;
      const effSpeed = mob.slowTimer > 0 ? mob.speed * 0.55 : mob.speed;

      if (target) {
        const dx = target.root.position.x - mob.root.position.x;
        const dz = target.root.position.z - mob.root.position.z;
        const dist = Math.hypot(dx, dz);

        // Гистерезис дистанции атаки убирает дёрганье и залипание ног на границе удара
        if (mob.isChasing && dist <= mob.attackRange * 0.92) {
          mob.isChasing = false;
        } else if (!mob.isChasing && dist > mob.attackRange * 1.18) {
          mob.isChasing = true;
        }

        if (!mob.isChasing || dist <= mob.attackRange) {
          const targetYaw = Math.atan2(dx, dz);
          mob.yaw +=
            normalizeAngleDiff(targetYaw, mob.yaw) * Math.min(1, stepDt * 10);
          mob.root.rotation.y = mob.yaw;

          if (mob.attackCooldownTimer <= 0) {
            mob.attackCooldownTimer = mob.attackCooldown;
            mob.windupDuration =
              mob.tier === 'boss' || mob.tier === 'miniboss' ? 0.65 : 0.52;
            mob.windupTimer = mob.windupDuration;
            mob.attackAnimTimer = 0.45;
            mob.activeSkillName =
              mob.tier === 'boss'
                ? `${MOB_SKILL_NAMES[mob.typeId]} (Босс)`
                : MOB_SKILL_NAMES[mob.typeId];
          }
        } else {
          const nextX = mob.root.position.x + (dx / dist) * effSpeed * stepDt;
          const nextZ = mob.root.position.z + (dz / dist) * effSpeed * stepDt;
          const nextR = Math.hypot(nextX, nextZ);
          if (nextR > SAFE_ZONE_RADIUS + 0.45) {
            mob.root.position.x = nextX;
            mob.root.position.z = nextZ;

            const mobBodyRad = 0.56 * MOB_TIER_SPECS[mob.tier].scaleMult;
            // Запрет прохода сквозь камни и шпили
            this.resolveWorldObstacleCollision(mob.root.position, mobBodyRad);

            // Мягкое отталкивание от цели, чтобы моб не заходил в текстуры игрока/скелетов
            const minBodySep = mobBodyRad + 0.52;
            const tdx = mob.root.position.x - target.root.position.x;
            const tdz = mob.root.position.z - target.root.position.z;
            const tDist = Math.hypot(tdx, tdz);
            if (tDist < minBodySep && tDist > 0.001) {
              const push = (minBodySep - tDist) / tDist;
              mob.root.position.x += tdx * push;
              mob.root.position.z += tdz * push;
            }

            mob.root.position.y = groundHeightAt(mob.root.position.x, mob.root.position.z) + 0.02;
            const targetYaw = Math.atan2(dx, dz);
            mob.yaw +=
              normalizeAngleDiff(targetYaw, mob.yaw) * Math.min(1, stepDt * 8);
            mob.root.rotation.y = mob.yaw;
            isMoving = true;
          }
        }
      } else {
        mob.isChasing = false;
        const dHome = Math.hypot(
          mob.homeX - mob.root.position.x,
          mob.homeZ - mob.root.position.z
        );
        if (dHome > 1.2) {
          const dx = mob.homeX - mob.root.position.x;
          const dz = mob.homeZ - mob.root.position.z;
          const step = Math.min(dHome, effSpeed * 0.85 * stepDt);
          mob.root.position.x += (dx / dHome) * step;
          mob.root.position.z += (dz / dHome) * step;

          const mobBodyRad = 0.56 * MOB_TIER_SPECS[mob.tier].scaleMult;
          this.resolveWorldObstacleCollision(mob.root.position, mobBodyRad);

          mob.root.position.y = groundHeightAt(mob.root.position.x, mob.root.position.z) + 0.02;
          const targetYaw = Math.atan2(dx, dz);
          mob.yaw +=
            normalizeAngleDiff(targetYaw, mob.yaw) * Math.min(1, stepDt * 6);
          mob.root.rotation.y = mob.yaw;
          isMoving = true;
        }
      }

      // Принудительная привязка к земле каждый кадр симуляции
      this.animateMobPose(mob, isMoving, stepDt);
      // Mixer/root transforms can change after animation; re-apply exact terrain Y last.
      mob.root.position.y = groundHeightAt(mob.root.position.x, mob.root.position.z) + 0.02;
    }

    // 4. Снаряды (Синий череп, стрелы арбалета, сферы)
    for (const p of this.projectiles) {
      if (!p.active) continue;
      p.life -= dt;
      p.pos.addScaledVector(p.vel, dt);
      p.pos.y = groundHeightAt(p.pos.x, p.pos.z) + 1.2;
      p.mesh.position.copy(p.pos);
      if (p.kind === 'skull') {
        // Анимация огонька за черепом и лёгкое покачивание самого черепа
        p.mesh.rotation.z = Math.sin(this.elapsed * 14) * 0.16;
        const flames = p.mesh.userData.flames as THREE.Mesh[] | undefined;
        if (flames) {
          for (let fi = 0; fi < flames.length; fi++) {
            const flicker =
              0.8 + 0.38 * Math.sin(this.elapsed * 28 + fi * 2.1);
            flames[fi].scale.set(
              0.92 + 0.12 * Math.cos(this.elapsed * 22 + fi),
              flicker,
              0.92 + 0.12 * Math.sin(this.elapsed * 22 + fi)
            );
          }
        }
      }

      let hit = p.life <= 0;
      if (!hit) {
        if (p.team === 'ally') {
          for (const m of this.mobs) {
            if (m.dead || !m.root.visible) continue;
            const hitRadSq =
              m.tier === 'boss' ? 1.8 : m.tier === 'miniboss' ? 1.45 : 0.95;
            const dSq =
              (m.root.position.x - p.pos.x) ** 2 +
              (m.root.position.z - p.pos.z) ** 2;
            if (dSq < hitRadSq) {
              const isSkull = p.kind === 'skull';
              const isWand = p.kind === 'wand';
              this.applyDamageToMob(m, p.damage, isSkull || isWand);
              if (isSkull) {
                soundSynth.playSkullImpact();
              }
              if (p.aoeSplash) {
                this.spawnPulseRing(p.pos.x, p.pos.z, 0x38bdf8, 4.5);
                for (const other of this.mobs) {
                  if (other.dead || !other.root.visible || other.id === m.id) continue;
                  const od = Math.hypot(
                    other.root.position.x - p.pos.x,
                    other.root.position.z - p.pos.z
                  );
                  if (od <= 4.5) {
                    other.slowTimer = 3.0;
                    this.applyDamageToMob(other, Math.round(p.damage * 0.55), true);
                  }
                }
              } else {
                this.spawnPulseRing(
                  p.pos.x,
                  p.pos.z,
                  isSkull ? 0x38bdf8 : isWand ? 0x60a5fa : 0x2dd4bf,
                  1.5
                );
              }
              hit = true;
              break;
            }
          }
        } else {
          const targets = [
            ...(player && !player.dead ? [player] : []),
            ...this.companions.filter((c) => !c.dead),
          ];
          for (const a of targets) {
            const dSq =
              (a.root.position.x - p.pos.x) ** 2 +
              (a.root.position.z - p.pos.z) ** 2;
            if (dSq < 0.8) {
              this.applyDamageToAlly(a, p.damage);
              this.spawnPulseRing(p.pos.x, p.pos.z, 0xf43f5e, 1.4);
              hit = true;
              break;
            }
          }
        }
      }
      if (hit) {
        p.active = false;
        p.mesh.visible = false;
      }
    }

    // 5. Подбор добычи с земли (мешки и шмот)
    for (let i = this.groundLoots.length - 1; i >= 0; i--) {
      const l = this.groundLoots[i];
      l.age += dt;
      l.mesh.rotation.y += dt * 2.2;
      const dist = Math.hypot(l.x - px, l.z - pz);
      if (dist <= 3.5) {
        const pickedNames: string[] = [];
        for (const item of l.items) {
          const freeIdx = this.findFreeInventoryIndex();
          if (freeIdx !== -1) {
            this.inventory[freeIdx] = item;
            pickedNames.push(item.name);
          }
        }
        if (pickedNames.length > 0) {
          this.lastLootText = `Получено: ${pickedNames.join(', ')}`;
          this.lootToastTimer = 4.0;
          soundSynth.playLootPickup();
        } else {
          this.lastLootText = 'Инвентарь полон!';
          this.lootToastTimer = 3.0;
        }
        this.arenaGroup.remove(l.mesh);
        this.groundLoots.splice(i, 1);
      }
    }

    // 6. Кольцо выделенной цели (красное — враг, бирюзовое — союзник, золотое — NPC)
    const hlMat = this.targetHighlightMesh.material as THREE.MeshBasicMaterial;
    let hlPlaced = false;
    const activeKind = this.selectedTargetKind;
    const activeId = this.selectedTargetId;

    if (activeKind === 'enemy' && activeId) {
      const m = this.mobs.find((x) => x.id === activeId && !x.dead && x.hp > 0 && x.root.visible);
      if (m) {
        this.targetHighlightMesh.position.set(m.root.position.x, m.root.position.y + 0.08, m.root.position.z);
        this.targetHighlightMesh.scale.setScalar(MOB_TIER_SPECS[m.tier].scaleMult * 1.1);
        hlMat.color.setHex(0xef4444);
        hlPlaced = true;
      } else {
        this.selectedTargetId = null;
        this.selectedTargetKind = null;
      }
    } else if (activeKind === 'ally' && activeId) {
      const a = this.companions.find((x) => x.id === activeId && !x.dead);
      if (a) {
        this.targetHighlightMesh.position.set(a.root.position.x, a.root.position.y + 0.08, a.root.position.z);
        this.targetHighlightMesh.scale.setScalar(0.95);
        hlMat.color.setHex(0x2dd4bf);
        hlPlaced = true;
      } else {
        this.selectedTargetId = null;
        this.selectedTargetKind = null;
      }
    } else if (activeKind === 'npc' && activeId) {
      const npc = this.mountManager.getNpcs().find((x) => x.id === activeId);
      if (npc) {
        this.targetHighlightMesh.position.set(npc.x, npc.y + 0.08, npc.z);
        this.targetHighlightMesh.scale.setScalar(1.25);
        hlMat.color.setHex(0xfbbf24);
        hlPlaced = true;
      }
    } else if (activeKind === 'player' && player && !player.dead) {
      this.targetHighlightMesh.position.set(player.root.position.x, player.root.position.y + 0.08, player.root.position.z);
      this.targetHighlightMesh.scale.setScalar(1.0);
      hlMat.color.setHex(0x38bdf8);
      hlPlaced = true;
    } else if (this.hoveredMobId) {
      const hm = this.mobs.find((x) => x.id === this.hoveredMobId && !x.dead && x.hp > 0 && x.root.visible);
      if (hm) {
        this.targetHighlightMesh.position.set(hm.root.position.x, hm.root.position.y + 0.08, hm.root.position.z);
        this.targetHighlightMesh.scale.setScalar(MOB_TIER_SPECS[hm.tier].scaleMult * 1.1);
        hlMat.color.setHex(0xf87171);
        hlPlaced = true;
      } else {
        this.hoveredMobId = null;
      }
    }
    this.targetHighlightMesh.visible = hlPlaced;

    // 7. Камера следования с плавным/мгновенным вращением ПКМ
    if (player) {
      const py = groundHeightAt(player.root.position.x, player.root.position.z);
      const airCamLift = this.mountManager.isFlying ? this.mountManager.flightAltitude : 0;
      const horizDist = this.camDistance * Math.cos(this.camOrbitPitch);
      const vertHeight = this.camDistance * Math.sin(this.camOrbitPitch);
      const desiredX = px + Math.sin(this.camOrbitYaw) * horizDist;
      const desiredZ = pz + Math.cos(this.camOrbitYaw) * horizDist;
      const camGroundY = groundHeightAt(desiredX, desiredZ);
      const desiredY = Math.max(camGroundY + 0.55, py + airCamLift + vertHeight + 1.4);

      const alpha = this.isRotatingCamera ? 1 : 1 - Math.exp(-12.0 * dt);
      _v3.set(desiredX, desiredY, desiredZ);
      this.camera.position.lerp(_v3, alpha);
      _v1.set(px, py + airCamLift + 1.45 + this.playerJumpOffset * 0.45, pz);
      this.camera.lookAt(_v1);
    }
  }

  private updateSharedEnvironment(dt: number) {
    this.elapsed += dt;
    // Суточный цикл: 1 игровой час = 10 реальных минут (600 секунд)
    this.gameTimeHours = (this.gameTimeHours + dt / 600) % 24;
    const playerRadius = this.player
      ? Math.hypot(this.player.root.position.x, this.player.root.position.z)
      : 0;
    this.arenaEnv.updateAtmosphere(
      dt,
      playerRadius,
      this.fogEnabled,
      this.visibilityDistance,
      this.scene
    );

    this.arenaEnv.daisRing.rotation.z = this.elapsed * 0.25;
    for (const r of this.pulseRings) {
      if (!r.active) continue;
      r.age += dt;
      const t = Math.min(1, r.age / r.maxAge);
      const scale = 0.3 + (r.maxScale - 0.3) * t;
      r.mesh.scale.setScalar(scale);
      r.mat.opacity = (1 - t) * 0.85;
      if (t >= 1) {
        r.active = false;
        r.mesh.visible = false;
      }
    }
  }

  private tick = () => {
    if (this.destroyed) return;
    const now = performance.now();
    const dt = Math.min(0.08, Math.max(0.001, (now - this.lastTime) / 1000));
    this.lastTime = now;

    this.updateSharedEnvironment(dt);

    if (this.mode === 'arena') {
      this.updateArenaSimulation(dt);
      this.hudEmitAccum += dt;
      if (this.hudEmitAccum >= 0.16) {
        this.hudEmitAccum = 0;
        this.emitArenaHud();
      }
      this.minimapEmitAccum += dt;
      if (this.minimapEmitAccum >= 0.18) {
        this.minimapEmitAccum = 0;
        this.emitMinimap();
      }
    } else {
      if (this.inspectorSkeletal) {
        this.inspectorSkeletal.mixer.update(dt);
      } else if (this.inspectorMobRig && this.inspectorPlaying) {
        this.inspectorMobRig.root.rotation.y += dt * 0.65 * this.inspectorSpeed;
      }
      this.orbitControls.update();
    }

    this.renderer.render(this.scene, this.camera);
    this.scheduleNextTick();
  };

  private scheduleNextTick() {
    if (this.destroyed) return;
    if (this.isSoftwareGl) {
      this.afterDraw(this.tick);
    } else {
      this.frameId = requestAnimationFrame(this.tick);
    }
  }

  private afterDraw(cb: () => void) {
    const gl = this.renderer.getContext() as WebGL2RenderingContext;
    if (gl && typeof gl.fenceSync === 'function') {
      const sync = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0);
      gl.flush();
      const poll = () => {
        if (this.destroyed) return;
        const state = sync && gl.getSyncParameter(sync, gl.SYNC_STATUS);
        if (state === gl.UNSIGNALED) {
          this.frameId = window.setTimeout(poll, 5);
        } else {
          if (sync) gl.deleteSync(sync);
          this.frameId = window.setTimeout(cb, 80);
        }
      };
      this.frameId = window.setTimeout(poll, 5);
    } else {
      this.frameId = window.setTimeout(cb, 80);
    }
  }

  // ---- Отправка состояния в React HUD и миникарту ----

  private emitMinimap() {
    const p = this.player;
    const px = p ? p.root.position.x : 0;
    const pz = p ? p.root.position.z : 0;

    const entities: MinimapEntity[] = [];
    for (const c of this.companions) {
      if (!c.dead) {
        entities.push({
          x: c.root.position.x,
          z: c.root.position.z,
          kind: 'ally',
        });
      }
    }
    const maxMinimapDistSq = 150 * 150;
    for (const m of this.mobs) {
      if (m.dead) continue;
      const isBossLike = m.tier === 'boss' || m.tier === 'miniboss';
      if (!isBossLike) {
        const dx = m.root.position.x - px;
        const dz = m.root.position.z - pz;
        if (dx * dx + dz * dz > maxMinimapDistSq) continue;
      }
      entities.push({
        x: m.root.position.x,
        z: m.root.position.z,
        kind:
          m.tier === 'boss'
            ? 'boss'
            : m.tier === 'miniboss'
            ? 'miniboss'
            : 'mob',
        tier: m.tier,
      });
    }
    for (const l of this.groundLoots) {
      entities.push({ x: l.x, z: l.z, kind: 'loot' });
    }

    this.onMinimap({
      playerX: px,
      playerZ: pz,
      playerYaw: p ? p.yaw : 0,
      entities,
    });
  }

  private emitArenaHud() {
    const p = this.player;
    const r = p ? Math.hypot(p.root.position.x, p.root.position.z) : 0;
    const zone = getZoneInfoByRadius(r);

    const companions: CompanionSummary[] = this.companions.map((c) => ({
      id: c.id,
      modelId: c.modelId,
      name: MODEL_SPECS[c.modelId].name,
      hp: Math.round(c.hp),
      maxHp: c.maxHp,
      state: c.stateLabel,
      activeClip: c.currentClip,
    }));

    let target: TargetSummary | null = null;
    if (p) {
      if (this.selectedTargetKind === 'npc' && this.selectedTargetId) {
        const npc = this.mountManager.getNpcs().find((x) => x.id === this.selectedTargetId);
        if (npc) {
          target = {
            id: npc.id,
            kind: 'npc',
            name: npc.name,
            subtitle: npc.subtitle,
            npcId: npc.npcId,
            interactHint: npc.interactHint,
            level: 1,
            hp: 100,
            maxHp: 100,
            distance: Math.round(Math.hypot(npc.x - p.root.position.x, npc.z - p.root.position.z)),
            activeSkillName: null,
            castProgressPct: 0,
          };
        } else {
          this.selectedTargetId = null;
          this.selectedTargetKind = null;
        }
      } else if (this.selectedTargetKind === 'ally' && this.selectedTargetId) {
        const ally = this.companions.find((c) => c.id === this.selectedTargetId && !c.dead && c.hp > 0);
        if (ally) {
          target = {
            id: ally.id,
            kind: 'ally',
            name: MODEL_SPECS[ally.modelId].name,
            subtitle: 'Союзник · Отряд нежити',
            modelId: ally.modelId,
            level: this.playerLevel,
            hp: Math.round(ally.hp),
            maxHp: Math.max(1, ally.maxHp),
            distance: Math.round(
              Math.hypot(
                ally.root.position.x - p.root.position.x,
                ally.root.position.z - p.root.position.z
              )
            ),
            activeSkillName: ally.stateLabel === 'attacking' ? 'Атака' : null,
            castProgressPct: ally.stateLabel === 'attacking' ? 0.5 : 0,
          };
        } else {
          this.selectedTargetId = null;
          this.selectedTargetKind = null;
        }
      } else if (this.selectedTargetKind === 'player' && !p.dead) {
        target = {
          id: p.id,
          kind: 'player',
          name: 'Некромант',
          subtitle: 'Повелитель нежити',
          modelId: 'necromancer',
          level: this.playerLevel,
          hp: Math.round(p.hp),
          maxHp: Math.max(1, p.maxHp),
          distance: 0,
          activeSkillName: null,
          castProgressPct: 0,
        };
      } else {
        const targetMob =
          (this.selectedTargetKind === 'enemy' &&
            this.selectedTargetId &&
            this.mobs.find(
              (m) =>
                m.id === this.selectedTargetId &&
                !m.dead &&
                m.hp > 0 &&
                m.maxHp > 0 &&
                m.root.visible
            )) ||
          (this.hoveredMobId &&
            this.mobs.find(
              (m) =>
                m.id === this.hoveredMobId &&
                !m.dead &&
                m.hp > 0 &&
                m.maxHp > 0 &&
                m.root.visible
            )) ||
          null;

        if (!targetMob && this.selectedTargetKind === 'enemy') {
          this.selectedTargetId = null;
          this.selectedTargetKind = null;
        }

        if (targetMob) {
          target = {
            id: targetMob.id,
            kind: 'enemy',
            name: targetMob.name,
            tier: targetMob.tier,
            level: targetMob.level,
            hp: Math.max(0, Math.round(targetMob.hp)),
            maxHp: Math.max(1, targetMob.maxHp),
            distance: Math.round(
              Math.hypot(
                targetMob.root.position.x - p.root.position.x,
                targetMob.root.position.z - p.root.position.z
              )
            ),
            activeSkillName:
              targetMob.windupTimer > 0 ? targetMob.activeSkillName : null,
            castProgressPct:
              targetMob.windupTimer > 0 && targetMob.windupDuration > 0
                ? Math.min(
                    1,
                    Math.max(
                      0,
                      1 - targetMob.windupTimer / targetMob.windupDuration
                    )
                  )
                : 0,
          };
        }
      }
    }

    let mobsAlive = 0;
    let miniBossesAlive = 0;
    let bossesAlive = 0;
    for (const m of this.mobs) {
      if (m.dead) continue;
      if (m.tier === 'boss') bossesAlive++;
      else if (m.tier === 'miniboss') miniBossesAlive++;
      else mobsAlive++;
    }

    this.onArenaHud({
      playerHp: p ? Math.round(p.hp) : 0,
      playerMaxHp: p ? p.maxHp : this.stats.maxHp,
      playerMana: Math.round(this.playerMana),
      playerMaxMana: this.stats.maxMana,
      playerLevel: this.playerLevel,
      playerXp: this.playerXp,
      playerXpNext: this.playerXpNext,
      playerGold: this.playerGold,
      ownedMounts: [...this.mountManager.ownedMounts],
      activeMountId: this.mountManager.activeMountId,
      mountPhase: this.mountManager.phase,
      isFlying: this.mountManager.isFlying,
      isGliding: this.mountManager.isGliding,
      flightAltitude: Math.round(this.mountManager.flightAltitude * 10) / 10,
      nearStable: p ? this.mountManager.isNearStable(p.root.position.x, p.root.position.z) : true,
      talentPoints: this.talentPoints,
      talents: { ...this.talents },
      stats: { ...this.stats },
      equipped: { ...this.equipped },
      inventory: [...this.inventory],
      baseSlots: BASE_INVENTORY_SLOTS,
      unlockedExtraSlots: this.unlockedExtraSlots,
      maxExtraSlots: MAX_EXTRA_BAG_SLOTS,
      playerState: p ? p.currentClip : 'Idle_Weapon',
      currentLevel: zone.level,
      currentZoneName: zone.name,
      inSafeZone: zone.inSafeZone,
      mobsAlive,
      miniBossesAlive,
      bossesAlive,
      defeatedCount: this.defeatedCount,
      bossesDefeated: this.bossesDefeated,
      companions,
      target,
      spellCooldownPct: Math.min(1, this.spellCooldown / 0.65),
      summonCooldownPct: Math.min(1, this.summonCooldown / 3.0),
      abilityCooldowns: { ...this.abilityCooldowns },
      boneShieldTimer: this.boneShieldTimer,
      // The minimap clock displays whole minutes, so avoid state churn between minute changes.
      gameTimeHours: Math.floor(this.gameTimeHours * 60) / 60,
      lastLootText: this.lastLootText,
      levelUpBanner: this.levelUpBanner,
      gameOver: Boolean(p && p.dead),
    });
  }

  private emitInspectorHud() {
    const isSkel = isModelId(this.inspectorSubject);
    const asset = isSkel
      ? this.registry.getAsset(this.inspectorSubject as ModelId)
      : undefined;
    this.onInspectorHud({
      selectedSubject: this.inspectorSubject,
      isSkeletalAsset: isSkel,
      availableClips: asset ? asset.clips.map((c) => c.name) : [],
      activeClip: this.inspectorActiveClip,
      isPlaying: this.inspectorPlaying,
      playbackSpeed: this.inspectorSpeed,
      showBones: this.inspectorShowBones,
      boneCount: asset ? asset.boneCount : 0,
    });
  }

  // ---- События ввода: Клавиши, Пробел (прыжок), ПКМ вращение камеры, ЛКМ выстрел ----

  private onKeyDown = (e: KeyboardEvent) => {
    const target = e.target as HTMLElement | null;
    if (
      target &&
      (target.tagName === 'INPUT' ||
        target.tagName === 'TEXTAREA' ||
        target.tagName === 'SELECT')
    ) {
      return;
    }
    soundSynth.unlockAudio();
    this.keys[e.code] = true;
    if (this.mode !== 'arena') return;
    if (e.code === 'Space') {
      e.preventDefault();
      if (
        this.mountManager.phase === 'mounted' &&
        this.mountManager.activeMountId === 'winged_lion'
      ) {
        // Space takes off into WoW-style flight on the Winged Lion-Griffon!
        if (!this.mountManager.isFlying) {
          this.mountManager.beginFlight();
          soundSynth.playJump();
        }
      } else if (this.playerGrounded && this.player && !this.player.dead) {
        this.playerGrounded = false;
        this.playerJumpVel = 11.2;
        soundSynth.playJump();
      }
    } else if (e.code === 'KeyV') {
      this.toggleMount();
    } else if (e.code === 'KeyF') {
      this.triggerStaffAttack();
    } else if (e.code === 'KeyE') {
      this.triggerSummonSquad();
    } else if (e.code === 'KeyB') {
      this.teleportToLevel(0);
    }
  };

  private onKeyUp = (e: KeyboardEvent) => {
    this.keys[e.code] = false;
  };

  private updateAimFromPointer(clientX: number, clientY: number) {
    const rect = this.renderer.domElement.getBoundingClientRect();
    _mouse.x = ((clientX - rect.left) / rect.width) * 2 - 1;
    _mouse.y = -((clientY - rect.top) / rect.height) * 2 + 1;

    this.raycaster.setFromCamera(_mouse, this.camera);
    // Fast mathematical ground intersection + height refinement instead of raycasting 14k+ triangles.
    const baseY = this.player ? groundHeightAt(this.player.root.position.x, this.player.root.position.z) : 0;
    _groundPlane.constant = -baseY;
    const ok = Boolean(this.raycaster.ray.intersectPlane(_groundPlane, _v2));

    if (ok) {
      for (let step = 0; step < 2; step++) {
        const gh = groundHeightAt(_v2.x, _v2.z);
        _groundPlane.constant = -gh;
        this.raycaster.ray.intersectPlane(_groundPlane, _v2);
      }
      this.cursorGroundPos.copy(_v2);

      // Check entities in priority order: NPCs -> Enemies -> Allies -> Player self
      const reticleMat = this.aimReticleMesh.material as THREE.MeshBasicMaterial;
      let hitNpc = null;
      let bestNpcDistSq = Infinity;
      for (const npc of this.mountManager.getNpcs()) {
        const dx = npc.x - _v2.x;
        const dz = npc.z - _v2.z;
        const dSq = dx * dx + dz * dz;
        if (dSq <= npc.radius * npc.radius && dSq < bestNpcDistSq) {
          bestNpcDistSq = dSq;
          hitNpc = npc;
        }
      }

      if (hitNpc) {
        this.hoveredMobId = null;
        this.hoveredEntityId = hitNpc.id;
        this.hoveredEntityKind = 'npc';
        this.aimReticleMesh.position.set(hitNpc.x, hitNpc.y + 0.08, hitNpc.z);
        reticleMat.color.setHex(0xfbbf24);
        return;
      }

      const mob = this.findNearestMob(_v2, 2.3);
      if (mob) {
        this.hoveredMobId = mob.id;
        this.hoveredEntityId = mob.id;
        this.hoveredEntityKind = 'enemy';
        this.aimReticleMesh.position.set(
          mob.root.position.x,
          mob.root.position.y + 0.08,
          mob.root.position.z
        );
        reticleMat.color.setHex(0xf43f5e);
        return;
      }

      let hitAlly: AllyActor | null = null;
      let bestAllyDistSq = 1.6 * 1.6;
      for (const c of this.companions) {
        if (c.dead) continue;
        const dx = c.root.position.x - _v2.x;
        const dz = c.root.position.z - _v2.z;
        const dSq = dx * dx + dz * dz;
        if (dSq < bestAllyDistSq) {
          bestAllyDistSq = dSq;
          hitAlly = c;
        }
      }

      if (hitAlly) {
        this.hoveredMobId = null;
        this.hoveredEntityId = hitAlly.id;
        this.hoveredEntityKind = 'ally';
        this.aimReticleMesh.position.set(
          hitAlly.root.position.x,
          hitAlly.root.position.y + 0.08,
          hitAlly.root.position.z
        );
        reticleMat.color.setHex(0x2dd4bf);
        return;
      }

      if (this.player && !this.player.dead) {
        const pdx = this.player.root.position.x - _v2.x;
        const pdz = this.player.root.position.z - _v2.z;
        if (pdx * pdx + pdz * pdz <= 1.2 * 1.2) {
          this.hoveredMobId = null;
          this.hoveredEntityId = this.player.id;
          this.hoveredEntityKind = 'player';
          this.aimReticleMesh.position.set(
            this.player.root.position.x,
            this.player.root.position.y + 0.08,
            this.player.root.position.z
          );
          reticleMat.color.setHex(0x38bdf8);
          return;
        }
      }

      this.hoveredMobId = null;
      this.hoveredEntityId = null;
      this.hoveredEntityKind = null;
      this.aimReticleMesh.position.set(
        _v2.x,
        groundHeightAt(_v2.x, _v2.z) + 0.08,
        _v2.z
      );
      reticleMat.color.setHex(0x38bdf8);
    }
  }

  private releaseCameraDrag() {
    if (this.activePointerId !== null) {
      try {
        if (this.renderer.domElement.hasPointerCapture(this.activePointerId)) {
          this.renderer.domElement.releasePointerCapture(this.activePointerId);
        }
      } catch {
        // ignore pointer capture release error
      }
      this.activePointerId = null;
    }
    this.isRotatingCamera = false;
  }

  private onPointerDown = (e: PointerEvent) => {
    soundSynth.unlockAudio();
    if (this.mode !== 'arena') return;
    if (e.button === 2) {
      e.preventDefault();
      // Правая кнопка мыши — надёжное вращение камеры с захватом указателя
      this.isRotatingCamera = true;
      this.activePointerId = e.pointerId;
      this.dragStartX = e.clientX;
      this.dragStartY = e.clientY;
      try {
        this.renderer.domElement.setPointerCapture(e.pointerId);
      } catch {
        // fallback if capture unavailable
      }
    } else if (e.button === 0) {
      this.updateAimFromPointer(e.clientX, e.clientY);

      if (this.hoveredEntityKind === 'npc' && this.hoveredEntityId) {
        const wasAlreadySelected =
          this.selectedTargetKind === 'npc' &&
          this.selectedTargetId === this.hoveredEntityId;
        this.selectedTargetId = this.hoveredEntityId;
        this.selectedTargetKind = 'npc';
        this.emitArenaHud();
        if (wasAlreadySelected && this.hoveredEntityId === 'npc_stable_master') {
          this.onOpenStable?.();
        }
        return;
      }

      if (this.hoveredEntityKind === 'ally' && this.hoveredEntityId) {
        this.selectedTargetId = this.hoveredEntityId;
        this.selectedTargetKind = 'ally';
        this.emitArenaHud();
        return;
      }

      if (this.hoveredEntityKind === 'player' && this.hoveredEntityId) {
        this.selectedTargetId = this.hoveredEntityId;
        this.selectedTargetKind = 'player';
        this.emitArenaHud();
        return;
      }

      if (this.hoveredMobId) {
        this.selectedTargetId = this.hoveredMobId;
        this.selectedTargetKind = 'enemy';
        this.triggerSpellCast();
        return;
      }

      // Clicking empty ground clears any selected target cleanly.
      this.clearTarget();
    }
  };

  private onPointerMove = (e: PointerEvent) => {
    if (this.mode !== 'arena') return;

    // Если ПКМ зажата, но состояние сбросилось, подхватываем; если отпущена — гарантированно отпускаем
    if (this.isRotatingCamera) {
      if (e.pointerType === 'mouse' && typeof e.buttons === 'number' && (e.buttons & 2) === 0) {
        this.releaseCameraDrag();
        return;
      }
      const dx = e.clientX - this.dragStartX;
      const dy = e.clientY - this.dragStartY;
      this.camOrbitYaw -= dx * 0.008;
      const minPitch = this.mountManager.isFlying ? -0.68 : 0.06;
      this.camOrbitPitch = THREE.MathUtils.clamp(
        this.camOrbitPitch + dy * 0.006,
        minPitch,
        1.08
      );
      this.dragStartX = e.clientX;
      this.dragStartY = e.clientY;
      return;
    }

    const now = performance.now();
    if (now - this.lastHoverCheck >= 50) {
      this.lastHoverCheck = now;
      this.updateAimFromPointer(e.clientX, e.clientY);
    }
  };

  private onPointerUp = (e: PointerEvent) => {
    if (e.button === 2 || this.isRotatingCamera) {
      this.releaseCameraDrag();
    }
  };

  private onPointerCancel = () => {
    this.releaseCameraDrag();
  };

  private onWindowBlur = () => {
    this.keys = {};
    this.releaseCameraDrag();
  };

  private onContextMenu = (e: MouseEvent) => {
    if (this.mode === 'arena') {
      e.preventDefault();
    }
  };

  private onWheel = (e: WheelEvent) => {
    if (this.mode !== 'arena') return;
    this.camDistance = THREE.MathUtils.clamp(
      this.camDistance + e.deltaY * 0.012,
      6.5,
      26
    );
  };

  private onResize = () => {
    if (this.destroyed) return;
    const w = this.container.clientWidth || window.innerWidth;
    const h = this.container.clientHeight || window.innerHeight;
    this.camera.aspect = w / h;
    this.camera.updateProjectionMatrix();
    this.renderer.setSize(w, h);
  };

  private onContextLost = (e: Event) => {
    e.preventDefault();
    this.onContextLostChange(true);
  };

  private onContextRestored = () => {
    this.onContextLostChange(false);
  };

  private bindEvents() {
    window.addEventListener('keydown', this.onKeyDown);
    window.addEventListener('keyup', this.onKeyUp);
    window.addEventListener('resize', this.onResize);
    window.addEventListener('blur', this.onWindowBlur);
    window.addEventListener('contextmenu', this.onContextMenu);
    const dom = this.renderer.domElement;
    dom.addEventListener('pointerdown', this.onPointerDown);
    dom.addEventListener('pointercancel', this.onPointerCancel);
    window.addEventListener('pointermove', this.onPointerMove);
    window.addEventListener('pointerup', this.onPointerUp);
    dom.addEventListener('wheel', this.onWheel, { passive: true });
    dom.addEventListener('webglcontextlost', this.onContextLost);
    dom.addEventListener('webglcontextrestored', this.onContextRestored);
  }

  public dispose() {
    this.destroyed = true;
    cancelAnimationFrame(this.frameId);
    clearTimeout(this.frameId);

    window.removeEventListener('keydown', this.onKeyDown);
    window.removeEventListener('keyup', this.onKeyUp);
    window.removeEventListener('resize', this.onResize);
    window.removeEventListener('blur', this.onWindowBlur);
    window.removeEventListener('contextmenu', this.onContextMenu);
    const dom = this.renderer.domElement;
    dom.removeEventListener('pointerdown', this.onPointerDown);
    dom.removeEventListener('pointercancel', this.onPointerCancel);
    window.removeEventListener('pointermove', this.onPointerMove);
    window.removeEventListener('pointerup', this.onPointerUp);
    dom.removeEventListener('wheel', this.onWheel);
    dom.removeEventListener('webglcontextlost', this.onContextLost);
    dom.removeEventListener('webglcontextrestored', this.onContextRestored);

    this.clearArenaActors();
    this.clearInspectorObjects();

    // Dispose each shared pool resource once (cloned projectile meshes share templates).
    const projectileGeometries = new Set<THREE.BufferGeometry>();
    const projectileMaterials = new Set<THREE.Material>();
    for (const projectile of this.projectiles) {
      projectile.mesh.traverse((child) => {
        if (!(child as THREE.Mesh).isMesh) return;
        const mesh = child as THREE.Mesh;
        projectileGeometries.add(mesh.geometry);
        const materials = Array.isArray(mesh.material)
          ? mesh.material
          : [mesh.material];
        materials.forEach((material) => projectileMaterials.add(material));
      });
      this.arenaGroup.remove(projectile.mesh);
    }
    projectileGeometries.forEach((geometry) => geometry.dispose());
    projectileMaterials.forEach((material) => material.dispose());
    this.companionRingMaterials.forEach((material) => material.dispose());
    this.companionRingMaterials.clear();

    this.orbitControls.dispose();
    this.natureRuntime?.dispose();
    this.fbxMobRegistry.dispose();
    this.arenaEnv.dispose();
    this.mobFactory.dispose();
    this.textures.dispose();
    this.portraitTarget?.dispose();
    this.sharedShadowGeo.dispose();
    this.sharedShadowMat.dispose();
    this.sharedRingGeo.dispose();
    this.sharedBossRingGeo.dispose();
    this.mountManager.dispose();
    this.sharedLootBagMat.dispose();
    this.sharedLootGoldMat.dispose();
    this.sharedLootGeo.dispose();
    this.aimReticleMesh.geometry.dispose();
    (this.aimReticleMesh.material as THREE.Material).dispose();
    this.targetHighlightMesh.geometry.dispose();
    (this.targetHighlightMesh.material as THREE.Material).dispose();
    this.renderer.dispose();
    if (dom.parentElement === this.container) {
      this.container.removeChild(dom);
    }
  }
}

export { TALENT_DEFS };

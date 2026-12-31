import React, { useEffect, useRef, useState } from 'react';
import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import { GLTFLoader } from 'three/examples/jsm/loaders/GLTFLoader.js';
import * as SkeletonUtils from 'three/examples/jsm/utils/SkeletonUtils.js';
import { RoomEnvironment } from 'three/examples/jsm/environments/RoomEnvironment.js';
import { ChevronDown, ChevronUp, Gamepad2, RotateCcw, Wind } from 'lucide-react';
import {
  createMountPortal,
  evaluatePortalSequence,
  MOUNT_SCALE,
  MOUNT_SEAT_LIFT,
  PORTAL_SIDE_OFFSET,
  RIDER_WORLD_SCALE,
} from './scene/mountPortal';
import { detectMobileDevice, detectSoftwareGl } from './scene/wingedLionBuilder';

type ViewMode = 'skel_after' | 'skel_before' | 'black_after' | 'black_before' | 'side_by_side';
type PresetId = 'full' | 'front' | 'stirrups' | 'reins' | 'head34' | 'hooves';

const HORSE_SCALE = MOUNT_SCALE;
const SEAT_LIFT = MOUNT_SEAT_LIFT;
const SIDE_OFFSET = 0.96;

const MODEL_URLS: Record<'black_after' | 'black_before' | 'skel_after' | 'skel_before', string> = {
  black_after: '/models/Black_Draft_Horse.glb',
  black_before: '/models/Black_Draft_Horse_orig.glb',
  skel_after: '/models/Skeleton_Horse.glb',
  skel_before: '/models/Skeleton_Horse_orig.glb',
};

interface CameraPreset {
  id: PresetId;
  label: string;
  pos: [number, number, number];
  target: [number, number, number];
}

const SINGLE_PRESETS: CameraPreset[] = [
  { id: 'full', label: 'Весь конь', pos: [4.75, 2.15, 3.65], target: [0.0, 1.56, 0.14] },
  { id: 'front', label: 'Спереди', pos: [0.0, 1.86, 5.45], target: [0.0, 1.56, 0.16] },
  { id: 'stirrups', label: 'Стремена', pos: [1.80, 1.40, 0.92], target: [0.46, 1.30, 0.10] },
  { id: 'reins', label: 'Поводья', pos: [2.00, 2.24, 1.56], target: [0.0, 2.04, 0.34] },
  { id: 'head34', label: 'Голова 3/4', pos: [1.50, 2.28, 2.86], target: [0.0, 2.08, 1.15] },
  { id: 'hooves', label: 'Копыта', pos: [1.28, 0.34, 1.52], target: [0.04, 0.22, 0.62] },
];

const SIDE_BY_SIDE_PRESETS: Record<PresetId, CameraPreset> = {
  full: { id: 'full', label: 'Весь конь', pos: [5.0, 2.4, 6.0], target: [0.0, 1.56, 0.14] },
  front: { id: 'front', label: 'Спереди', pos: [0.0, 1.86, 7.0], target: [0.0, 1.56, 0.16] },
  stirrups: { id: 'stirrups', label: 'Стремена', pos: [2.75, 1.40, 1.05], target: [SIDE_OFFSET, 1.30, 0.10] },
  reins: { id: 'reins', label: 'Поводья', pos: [2.95, 2.24, 1.65], target: [SIDE_OFFSET, 2.04, 0.34] },
  head34: { id: 'head34', label: 'Голова 3/4', pos: [2.65, 2.38, 4.22], target: [0.0, 2.08, 1.18] },
  hooves: { id: 'hooves', label: 'Копыта', pos: [2.35, 0.42, 2.80], target: [0.0, 0.22, 0.62] },
};

const ANIM_LABELS: Record<string, string> = {
  Idle: 'Покой',
  Walk: 'Шаг',
  Trot: 'Рысь',
  Gallop: 'Галоп',
  Jump: 'Прыжок',
  Rear: 'На дыбы',
  Mount: 'Посадка',
  Dismount: 'Сход',
  Summon: 'Призыв',
  Dismiss: 'Исчезновение',
};

const HORSE_TO_RIDER_ANIM: Record<string, string> = {
  Idle: 'Mounted_Idle',
  Walk: 'Mounted_Walk',
  Trot: 'Mounted_Trot',
  Gallop: 'Mounted_Gallop',
  Jump: 'Mounted_Jump',
  Rear: 'Mounted_Idle',
  Mount: 'Mount',
  Dismount: 'Dismount',
  Summon: 'Mounted_Idle',
  Dismiss: 'Mounted_Idle',
};

const VIEW_MODES: { id: ViewMode; label: string; activeCls: string }[] = [
  { id: 'side_by_side', label: 'Рядом: Чёрный + Скелет', activeCls: 'bg-violet-500 text-white font-semibold' },
  { id: 'skel_after', label: 'Скелет (после)', activeCls: 'bg-emerald-500 text-slate-950 font-semibold' },
  { id: 'skel_before', label: 'Скелет (до)', activeCls: 'bg-rose-500 text-white font-semibold' },
  { id: 'black_after', label: 'Чёрный (после)', activeCls: 'bg-amber-400 text-slate-950 font-semibold' },
  { id: 'black_before', label: 'Чёрный (до)', activeCls: 'bg-stone-300 text-slate-950 font-semibold' },
];

type ModelKey = 'black_after' | 'black_before' | 'skel_after' | 'skel_before';

const _targetPos = new THREE.Vector3();
const _targetLook = new THREE.Vector3();

function createRadialShadowTexture(): THREE.CanvasTexture {
  const size = 256;
  const canvas = document.createElement('canvas');
  canvas.width = size;
  canvas.height = size;
  const ctx = canvas.getContext('2d')!;
  const grad = ctx.createRadialGradient(size / 2, size / 2, size * 0.06, size / 2, size / 2, size * 0.5);
  grad.addColorStop(0, 'rgba(0, 0, 0, 0.52)');
  grad.addColorStop(0.55, 'rgba(0, 0, 0, 0.22)');
  grad.addColorStop(1, 'rgba(0, 0, 0, 0)');
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, size, size);
  const tex = new THREE.CanvasTexture(canvas);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

interface LoadedHorse {
  root: THREE.Group;
  mixer: THREE.AnimationMixer;
  actions: Map<string, THREE.AnimationAction>;
  clips: string[];
  riftObjects: THREE.Object3D[];
  staffObjects?: THREE.Object3D[];
}

interface HorsePreviewProps {
  onOpenGriffon?: () => void;
  onOpenGame?: () => void;
  onOpenCavalry?: () => void;
}

export const HorsePreview: React.FC<HorsePreviewProps> = ({
  onOpenGriffon,
  onOpenGame,
  onOpenCavalry,
}) => {
  const mountRef = useRef<HTMLDivElement | null>(null);
  const [mode, setMode] = useState<ViewMode>('skel_after');
  const [activePreset, setActivePreset] = useState<PresetId>('full');
  const [animations, setAnimations] = useState<string[]>([]);
  const [activeAnim, setActiveAnim] = useState<string>('Idle');
  const [showRider, setShowRider] = useState(true);
  const [loading, setLoading] = useState(true);
  const [errorMsg, setErrorMsg] = useState<string | null>(null);
  const [dockOpen, setDockOpen] = useState(true);

  const controlsApiRef = useRef<{
    setMode: (m: ViewMode) => void;
    setPreset: (id: PresetId, m?: ViewMode) => void;
    setAnim: (name: string) => void;
    setRider: (show: boolean) => void;
    resetView: () => void;
  } | null>(null);

  useEffect(() => {
    const container = mountRef.current;
    if (!container) return;

    const isMobile = detectMobileDevice();
    const width = container.clientWidth || window.innerWidth;
    const height = container.clientHeight || window.innerHeight;

    const renderer = new THREE.WebGLRenderer({
      antialias: !isMobile,
      powerPreference: isMobile ? 'low-power' : 'high-performance',
    });
    const isSoftwareGl = detectSoftwareGl(renderer.getContext());
    renderer.setSize(width, height);
    renderer.setPixelRatio(
      isSoftwareGl || isMobile ? 1 : Math.min(window.devicePixelRatio || 1, 1.25)
    );
    renderer.outputColorSpace = THREE.SRGBColorSpace;
    renderer.toneMapping = THREE.ACESFilmicToneMapping;
    renderer.toneMappingExposure = 1.45;
    renderer.shadowMap.enabled = !isSoftwareGl && !isMobile;
    renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    container.appendChild(renderer.domElement);

    const onContextLost = (e: Event) => {
      e.preventDefault();
      setErrorMsg('Контекст WebGL потерян. Обновите страницу или перейдите в лёгкий режим.');
    };
    renderer.domElement.addEventListener('webglcontextlost', onContextLost);

    const scene = new THREE.Scene();
    const bgHex = 0x242934;
    scene.background = new THREE.Color(bgHex);
    scene.fog = new THREE.Fog(bgHex, 12, 30);

    if (!isSoftwareGl && !isMobile) {
      const pmrem = new THREE.PMREMGenerator(renderer);
      const envTex = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
      scene.environment = envTex;
      pmrem.dispose();
    }

    const camera = new THREE.PerspectiveCamera(36, width / height, 0.05, 65);
    camera.position.set(...SINGLE_PRESETS[0].pos);

    const controls = new OrbitControls(camera, renderer.domElement);
    controls.target.set(...SINGLE_PRESETS[0].target);
    controls.enableDamping = !isSoftwareGl;
    controls.dampingFactor = 0.07;
    controls.minDistance = 0.7;
    controls.maxDistance = 15;
    controls.maxPolarAngle = Math.PI * 0.495;
    controls.update();

    // Balanced studio lighting for both obsidian black coat and bone-ivory skeleton horse
    const hemi = new THREE.HemisphereLight(0xd8e4ff, 0x3b3532, 1.3);
    scene.add(hemi);

    const key = new THREE.DirectionalLight(0xfff1dc, 2.65);
    key.position.set(4.5, 7.0, 5.2);
    if (!isSoftwareGl && !isMobile) {
      key.castShadow = true;
      key.shadow.mapSize.set(1024, 1024);
      key.shadow.camera.near = 1;
      key.shadow.camera.far = 20;
      key.shadow.camera.left = -4.5;
      key.shadow.camera.right = 4.5;
      key.shadow.camera.top = 3.8;
      key.shadow.camera.bottom = -1.8;
      key.shadow.bias = -0.0004;
      key.shadow.normalBias = 0.02;
    }
    scene.add(key);

    const fill = new THREE.DirectionalLight(0xb8d0ff, 1.45);
    fill.position.set(-5.5, 3.2, 2.5);
    scene.add(fill);

    const rim = new THREE.DirectionalLight(0xffe8c8, 1.85);
    rim.position.set(-2.5, 4.2, -5.8);
    scene.add(rim);

    // Stage floor & subtle metric grid
    const floorGeo = new THREE.CircleGeometry(16, 64);
    const floorMat = new THREE.MeshStandardMaterial({
      color: 0x2e3440,
      roughness: 0.9,
      metalness: 0.04,
    });
    const floor = new THREE.Mesh(floorGeo, floorMat);
    floor.rotation.x = -Math.PI / 2;
    floor.position.y = -0.003;
    floor.receiveShadow = !isSoftwareGl;
    scene.add(floor);

    const grid = new THREE.GridHelper(12, 24, 0x525b6e, 0x394050);
    grid.position.y = -0.001;
    const gridMats = Array.isArray(grid.material) ? grid.material : [grid.material];
    gridMats.forEach((m) => {
      m.transparent = true;
      m.opacity = 0.45;
      m.depthWrite = false;
    });
    scene.add(grid);

    const shadowTex = createRadialShadowTexture();
    const shadowGeo = new THREE.PlaneGeometry(2.5, 3.5);
    const shadowMat = new THREE.MeshBasicMaterial({
      map: shadowTex,
      transparent: true,
      depthWrite: false,
      opacity: 0.62,
    });
    const shadowCenter = new THREE.Mesh(shadowGeo, shadowMat);
    shadowCenter.rotation.x = -Math.PI / 2;
    shadowCenter.position.set(0, 0.001, 0.05);
    scene.add(shadowCenter);

    const shadowLeft = new THREE.Mesh(shadowGeo, shadowMat);
    shadowLeft.rotation.x = -Math.PI / 2;
    shadowLeft.position.set(-SIDE_OFFSET, 0.001, 0.05);
    shadowLeft.visible = false;
    scene.add(shadowLeft);

    const shadowRight = new THREE.Mesh(shadowGeo, shadowMat);
    shadowRight.rotation.x = -Math.PI / 2;
    shadowRight.position.set(SIDE_OFFSET, 0.001, 0.05);
    shadowRight.visible = false;
    scene.add(shadowRight);

    const portal = createMountPortal(0x38bdf8, 0xa855f7);
    scene.add(portal.group);

    const loader = new GLTFLoader();
    const loaded: Partial<Record<ModelKey, LoadedHorse>> = {};
    const loadingPromises = new Map<ModelKey, Promise<void>>();
    const riders: Partial<Record<'black_after' | 'skel_after', LoadedHorse>> = {};
    let riderTemplatePromise: Promise<void> | null = null;
    let currentMode: ViewMode = 'skel_after';
    let currentAnimName = 'Idle';
    let currentShowRider = true;
    let portalTimer = 0;
    let portalActiveRiderClip = '';
    let disposed = false;

    let cameraTransitionActive = false;
    _targetPos.copy(camera.position);
    _targetLook.copy(controls.target);

    controls.addEventListener('start', () => {
      cameraTransitionActive = false;
    });

    const syncVisibilityAndAnim = (m: ViewMode, animName: string, riderOn: boolean) => {
      currentMode = m;
      currentAnimName = animName;
      currentShowRider = riderOn;
      portalTimer = 0;
      portalActiveRiderClip = '';
      const isPortalAnim = animName === 'Summon' || animName === 'Dismiss';
      const horseAnimName =
        animName === 'Mount' || animName === 'Dismount' || isPortalAnim ? 'Idle' : animName;
      const riderAnimName = HORSE_TO_RIDER_ANIM[animName] ?? 'Mounted_Idle';

      if (!isPortalAnim) {
        portal.setState(0, 0);
      }

      (['black_after', 'black_before', 'skel_after', 'skel_before'] as ModelKey[]).forEach((k) => {
        const entry = loaded[k];
        if (!entry) return;
        let vis = false;
        let posX = 0;
        if (m === 'side_by_side') {
          if (k === 'black_after') {
            vis = true;
            posX = -SIDE_OFFSET;
          } else if (k === 'skel_after') {
            vis = true;
            posX = SIDE_OFFSET;
          }
        } else {
          vis = k === m;
          posX = 0;
        }
        entry.root.visible = vis;
        entry.root.position.set(isPortalAnim && m !== 'side_by_side' ? PORTAL_SIDE_OFFSET : posX, 0, 0);
        entry.root.scale.setScalar(HORSE_SCALE);
        if (vis) {
          // Hide embedded center SummonRift: our unified right-side portal replaces it
          entry.riftObjects.forEach((obj) => {
            obj.visible = false;
          });
          entry.actions.forEach((act, nm) => {
            if (nm === horseAnimName) {
              act.reset();
              act.time = 0;
              act.play();
            } else {
              act.stop();
            }
          });
        }

        if (k === 'black_after' || k === 'skel_after') {
          const rEntry = riders[k];
          if (rEntry) {
            rEntry.root.visible = vis && riderOn;
            rEntry.root.position.x = isPortalAnim && m !== 'side_by_side' ? 0 : posX;
            rEntry.root.position.y = animName === 'Mount' || animName === 'Summon' ? 0 : SEAT_LIFT;
            if (vis && riderOn) {
              const targetClip =
                animName === 'Summon'
                  ? 'Idle_Weapon'
                  : animName === 'Dismiss'
                    ? 'Dismount'
                    : riderAnimName;
              const hideStaffExplicit = targetClip.startsWith('Mounted_');
              rEntry.staffObjects?.forEach((obj) => {
                obj.visible = !hideStaffExplicit;
              });
              rEntry.actions.forEach((act, nm) => {
                if (nm === targetClip) {
                  act.reset();
                  act.time = 0;
                  act.setLoop(
                    targetClip === 'Mount' || targetClip === 'Dismount'
                      ? THREE.LoopOnce
                      : THREE.LoopRepeat,
                    targetClip === 'Mount' || targetClip === 'Dismount' ? 1 : Infinity
                  );
                  act.clampWhenFinished = targetClip === 'Mount' || targetClip === 'Dismount';
                  act.play();
                } else {
                  act.stop();
                }
              });
              portalActiveRiderClip = targetClip;
            }
          }
        }
      });

      const isSide = m === 'side_by_side';
      shadowCenter.visible = !isSide;
      shadowLeft.visible = isSide;
      shadowRight.visible = isSide;
    };

    const loadOne = (keyName: ModelKey, url: string) =>
      new Promise<void>((resolve, reject) => {
        loader.load(
          url,
          (gltf) => {
            if (disposed) {
              resolve();
              return;
            }
            const root = gltf.scene;
            const riftObjects: THREE.Object3D[] = [];
            root.traverse((obj) => {
              if (obj.name && obj.name.toLowerCase().includes('summonrift')) {
                obj.visible = false;
                riftObjects.push(obj);
              }
              if ((obj as THREE.Mesh).isMesh) {
                const mesh = obj as THREE.Mesh;
                mesh.castShadow = !isSoftwareGl;
                mesh.receiveShadow = !isSoftwareGl;
                const mats = Array.isArray(mesh.material) ? mesh.material : [mesh.material];
                mats.forEach((m) => {
                  if (m instanceof THREE.MeshStandardMaterial) {
                    if (m.name === 'coat') {
                      m.roughness = 0.42;
                      m.envMapIntensity = 1.6;
                    } else if (m.name === 'hair') {
                      m.roughness = 0.56;
                      m.envMapIntensity = 1.25;
                    } else if (m.name === 'hoof') {
                      m.roughness = 0.38;
                      m.envMapIntensity = 1.5;
                    } else if (m.name === 'leather') {
                      m.roughness = 0.48;
                      m.envMapIntensity = 1.1;
                    } else if (m.name === 'metal') {
                      m.metalness = 0.92;
                      m.roughness = 0.28;
                      m.envMapIntensity = 1.8;
                    } else if (m.name === 'soul_fire') {
                      m.color = new THREE.Color(0x66e0ff);
                      m.emissive = new THREE.Color(0x1ea8ff);
                      m.emissiveIntensity = 1.85;
                      m.transparent = true;
                      m.opacity = 0.94;
                    } else if (m.name === 'palette') {
                      m.roughness = 0.68;
                      m.envMapIntensity = 0.95;
                      if (m.map) {
                        m.map.magFilter = THREE.NearestFilter;
                        m.map.minFilter = THREE.NearestFilter;
                        m.map.generateMipmaps = false;
                        m.map.needsUpdate = true;
                      }
                    }
                    m.needsUpdate = true;
                  }
                });
              }
            });
            root.scale.setScalar(HORSE_SCALE);
            root.visible = false;
            scene.add(root);

            const mixer = new THREE.AnimationMixer(root);
            const actions = new Map<string, THREE.AnimationAction>();
            const clips: string[] = [];
            gltf.animations.forEach((clip) => {
              clips.push(clip.name);
              const act = mixer.clipAction(clip);
              act.setLoop(THREE.LoopRepeat, Infinity);
              actions.set(clip.name, act);
            });
            loaded[keyName] = { root, mixer, actions, clips, riftObjects };
            resolve();
          },
          undefined,
          (err) => reject(err)
        );
      });

    const buildRiderEntry = (sceneRoot: THREE.Object3D, gltfClips: THREE.AnimationClip[]): LoadedHorse => {
      const cloned = SkeletonUtils.clone(sceneRoot) as THREE.Group;
      cloned.scale.setScalar(RIDER_WORLD_SCALE);
      const staffObjects: THREE.Object3D[] = [];
      cloned.traverse((obj) => {
        if (obj.name && obj.name.toLowerCase().includes('staff')) {
          staffObjects.push(obj);
        }
        if ((obj as THREE.Mesh).isMesh) {
          const mesh = obj as THREE.Mesh;
          mesh.castShadow = !isSoftwareGl;
          mesh.receiveShadow = !isSoftwareGl;
        }
      });
      cloned.visible = false;
      scene.add(cloned);
      const mixer = new THREE.AnimationMixer(cloned);
      const actions = new Map<string, THREE.AnimationAction>();
      const clips: string[] = [];
      gltfClips.forEach((clip) => {
        clips.push(clip.name);
        const act = mixer.clipAction(clip);
        act.setLoop(THREE.LoopRepeat, Infinity);
        actions.set(clip.name, act);
      });
      return { root: cloned, mixer, actions, clips, riftObjects: [], staffObjects };
    };

    const loadRider = () =>
      new Promise<void>((resolve, reject) => {
        loader.load(
          '/models/Necromancer.gltf',
          (gltf) => {
            if (disposed) {
              resolve();
              return;
            }
            riders.skel_after = buildRiderEntry(gltf.scene, gltf.animations);
            riders.black_after = buildRiderEntry(gltf.scene, gltf.animations);
            resolve();
          },
          undefined,
          (err) => reject(err)
        );
      });

    const ensureHorseLoaded = (keyName: ModelKey) => {
      if (loaded[keyName]) return Promise.resolve();
      const existing = loadingPromises.get(keyName);
      if (existing) return existing;
      const p = loadOne(keyName, MODEL_URLS[keyName]);
      loadingPromises.set(keyName, p);
      return p;
    };

    const ensureRiderLoaded = () => {
      if (!riderTemplatePromise) riderTemplatePromise = loadRider();
      return riderTemplatePromise;
    };

    const ensureModeLoaded = (m: ViewMode) => {
      const needKeys: ModelKey[] =
        m === 'side_by_side' ? ['black_after', 'skel_after'] : [m];
      const allReady = needKeys.every((k) => Boolean(loaded[k])) && Boolean(riders.skel_after);
      if (!allReady) setLoading(true);
      return Promise.all([
        ...needKeys.map((k) => ensureHorseLoaded(k)),
        ensureRiderLoaded(),
      ]).then(() => {
        if (disposed) return;
        const baseClips =
          loaded.skel_after?.clips ??
          loaded[needKeys[0]]?.clips ??
          [];
        if (baseClips.length > 0) {
          const uiClips = [...baseClips];
          const jumpIdx = uiClips.indexOf('Jump');
          const insertAt = jumpIdx >= 0 ? jumpIdx + 1 : uiClips.length;
          uiClips.splice(insertAt, 0, 'Mount', 'Dismount');
          setAnimations(uiClips);
        }
        syncVisibilityAndAnim(m, currentAnimName, currentShowRider);
        if (!isSoftwareGl && !allReady) {
          renderer.compile(scene, camera);
        }
        setLoading(false);
      });
    };

    // Lazy-load ONLY the initially visible horse + Necromancer (cuts mobile memory ~70%!)
    ensureModeLoaded('skel_after').catch((err) => {
      if (disposed) return;
      setErrorMsg(`Не удалось загрузить модели: ${String(err?.message ?? err)}`);
      setLoading(false);
    });

    const getPresetObj = (id: PresetId, m: ViewMode): CameraPreset => {
      if (m === 'side_by_side') return SIDE_BY_SIDE_PRESETS[id];
      return SINGLE_PRESETS.find((p) => p.id === id) ?? SINGLE_PRESETS[0];
    };

    controlsApiRef.current = {
      setMode: (m) => {
        currentMode = m;
        ensureModeLoaded(m).catch((err) => {
          if (!disposed) setErrorMsg(`Не удалось загрузить модель: ${String(err?.message ?? err)}`);
        });
        const p = getPresetObj('full', m);
        _targetPos.set(...p.pos);
        _targetLook.set(...p.target);
        cameraTransitionActive = true;
      },
      setPreset: (id, m) => {
        const p = getPresetObj(id, m ?? currentMode);
        _targetPos.set(...p.pos);
        _targetLook.set(...p.target);
        cameraTransitionActive = true;
      },
      setAnim: (name) => {
        syncVisibilityAndAnim(currentMode, name, currentShowRider);
      },
      setRider: (show) => {
        syncVisibilityAndAnim(currentMode, currentAnimName, show);
      },
      resetView: () => {
        const p = getPresetObj('full', currentMode);
        _targetPos.set(...p.pos);
        _targetLook.set(...p.target);
        cameraTransitionActive = true;
      },
    };

    const clock = new THREE.Clock();
    let frameId = 0;

    function afterDraw(cb: () => void) {
      const gl = renderer.getContext() as WebGL2RenderingContext;
      const sync = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0);
      gl.flush();
      const poll = () => {
        if (disposed) return;
        const state = sync && gl.getSyncParameter(sync, gl.SYNC_STATUS);
        if (state === gl.UNSIGNALED) {
          frameId = window.setTimeout(poll, 5);
        } else {
          gl.deleteSync(sync);
          frameId = window.setTimeout(cb, 80);
        }
      };
      frameId = window.setTimeout(poll, 5);
    }

    let portalElapsed = 0;

    function tick() {
      if (disposed) return;
      const dt = Math.min(clock.getDelta(), 0.05);
      portalElapsed += dt;

      const usingPortal =
        (currentAnimName === 'Summon' || currentAnimName === 'Dismiss') &&
        currentMode !== 'side_by_side';

      let portalPose: ReturnType<typeof evaluatePortalSequence> | null = null;
      if (usingPortal) {
        portalTimer += dt;
        portalPose = evaluatePortalSequence(
          currentAnimName === 'Summon' ? 'summon' : 'dismiss',
          portalTimer,
          SEAT_LIFT,
          PORTAL_SIDE_OFFSET
        );
        portal.group.position.set(portalPose.portalOffsetX, 0, 0);
        portal.setState(
          portalPose.portalOpen,
          portalElapsed,
          currentMode === 'black_after' || currentMode === 'black_before' ? 0xa855f7 : 0x38bdf8
        );
        if (portalPose.done) {
          portalTimer = 0;
          portalActiveRiderClip = '';
        }
      } else {
        portal.setState(0, portalElapsed);
      }

      (['black_after', 'black_before', 'skel_after', 'skel_before'] as ModelKey[]).forEach((k) => {
        const entry = loaded[k];
        if (!entry) return;
        const shouldShowBase =
          currentMode === 'side_by_side'
            ? k === 'black_after' || k === 'skel_after'
            : k === currentMode;
        if (shouldShowBase) {
          if (portalPose && k === currentMode) {
            entry.root.visible = portalPose.mountVisible;
            entry.root.position.set(portalPose.mountOffsetX, portalPose.mountOffsetY, 0);
            entry.root.scale.set(HORSE_SCALE, HORSE_SCALE * portalPose.mountScaleY, HORSE_SCALE);
          } else {
            entry.root.visible = true;
            entry.root.scale.setScalar(HORSE_SCALE);
          }
          if (entry.root.visible) {
            entry.mixer.update(dt);
          }
        }
      });

      (['black_after', 'skel_after'] as const).forEach((k) => {
        const rEntry = riders[k];
        if (!rEntry) return;
        const shouldShow =
          currentShowRider &&
          (currentMode === 'side_by_side' ? true : k === currentMode);
        rEntry.root.visible = shouldShow;
        if (!shouldShow) return;

        rEntry.mixer.update(dt);
        if (portalPose && k === currentMode) {
          rEntry.root.position.set(portalPose.riderOffsetX, portalPose.riderOffsetY, 0);
          rEntry.root.rotation.set(0, 0, 0);
          if (portalPose.riderClip !== portalActiveRiderClip) {
            portalActiveRiderClip = portalPose.riderClip;
            const hideStaff = portalPose.riderClip.startsWith('Mounted_');
            rEntry.staffObjects?.forEach((o) => {
              o.visible = !hideStaff;
            });
            rEntry.actions.forEach((act, nm) => {
              if (nm === portalPose!.riderClip) {
                act.reset();
                const once =
                  portalPose!.riderClip === 'Mount' ||
                  portalPose!.riderClip === 'Dismount';
                act.setLoop(once ? THREE.LoopOnce : THREE.LoopRepeat, once ? 1 : Infinity);
                act.clampWhenFinished = once;
                act.play();
              } else {
                act.stop();
              }
            });
          }
        } else if (currentAnimName === 'Mount') {
          const act = rEntry.actions.get('Mount');
          const dur = act ? Math.max(0.01, act.getClip().duration) : 1.4;
          const frac = act ? Math.min(1, Math.max(0, act.time / dur)) : 1;
          const u = Math.min(1, Math.max(0, frac / 0.5));
          rEntry.root.position.y = SEAT_LIFT * u * u * (3 - 2 * u);
        } else if (currentAnimName === 'Dismount') {
          const act = rEntry.actions.get('Dismount');
          const dur = act ? Math.max(0.01, act.getClip().duration) : 1.4;
          const frac = act ? Math.min(1, Math.max(0, act.time / dur)) : 0;
          const u = Math.min(1, Math.max(0, (frac - 0.15) / 0.5));
          rEntry.root.position.y = SEAT_LIFT * (1 - u * u * (3 - 2 * u));
        } else if (currentAnimName === 'Rear') {
          const hEntry = loaded[k];
          const hAct = hEntry?.actions.get('Rear');
          const dur = hAct ? Math.max(0.01, hAct.getClip().duration) : 1.35;
          const u = hAct ? Math.min(1, Math.max(0, hAct.time / dur)) : 0;
          let renv = 0;
          if (u < 0.28) {
            const s = u / 0.28;
            renv = s * s * (3 - 2 * s);
          } else if (u < 0.74) {
            renv = 1 + 0.04 * Math.sin(((u - 0.28) / 0.46) * Math.PI * 2);
          } else {
            const s = (u - 0.74) / 0.26;
            renv = 1 - s * s * (3 - 2 * s);
          }
          rEntry.root.position.y = SEAT_LIFT + 0.225 * HORSE_SCALE * renv;
          rEntry.root.position.z = -0.322 * HORSE_SCALE * renv;
          rEntry.root.rotation.x = (-16 * Math.PI / 180) * renv;
        } else {
          rEntry.root.position.y = SEAT_LIFT;
          rEntry.root.position.z = 0;
          rEntry.root.rotation.x = 0;
        }
      });

      shadowCenter.position.x = usingPortal && portalPose ? portalPose.mountOffsetX : 0;

      if (cameraTransitionActive) {
        const k = isSoftwareGl ? 1.0 : 1 - Math.exp(-8 * dt);
        camera.position.lerp(_targetPos, k);
        controls.target.lerp(_targetLook, k);
        if (
          camera.position.distanceToSquared(_targetPos) < 1e-4 &&
          controls.target.distanceToSquared(_targetLook) < 1e-4
        ) {
          camera.position.copy(_targetPos);
          controls.target.copy(_targetLook);
          cameraTransitionActive = false;
        }
      }

      controls.update();
      renderer.render(scene, camera);

      if (isSoftwareGl) {
        afterDraw(tick);
      } else {
        frameId = requestAnimationFrame(tick);
      }
    }

    tick();

    const onResize = () => {
      const nw = container.clientWidth || window.innerWidth;
      const nh = container.clientHeight || window.innerHeight;
      camera.aspect = nw / nh;
      camera.updateProjectionMatrix();
      renderer.setSize(nw, nh);
    };
    window.addEventListener('resize', onResize);

    return () => {
      disposed = true;
      cancelAnimationFrame(frameId);
      clearTimeout(frameId);
      window.removeEventListener('resize', onResize);
      renderer.domElement.removeEventListener('webglcontextlost', onContextLost);
      controls.dispose();
      portal.dispose();
      if (scene.environment) scene.environment.dispose();
      floorGeo.dispose();
      floorMat.dispose();
      shadowTex.dispose();
      shadowGeo.dispose();
      shadowMat.dispose();
      renderer.dispose();
      if (renderer.domElement.parentNode === container) {
        container.removeChild(renderer.domElement);
      }
    };
  }, []);

  const handleMode = (m: ViewMode) => {
    setMode(m);
    setActivePreset('full');
    controlsApiRef.current?.setMode(m);
  };

  const handlePreset = (id: PresetId) => {
    setActivePreset(id);
    controlsApiRef.current?.setPreset(id, mode);
  };

  const handleAnim = (name: string) => {
    setActiveAnim(name);
    controlsApiRef.current?.setAnim(name);
  };

  const handleToggleRider = () => {
    const next = !showRider;
    setShowRider(next);
    controlsApiRef.current?.setRider(next);
  };

  const subtitle =
    mode === 'side_by_side'
      ? 'Синхронное сравнение: слева чёрный, справа скелет (конь 2.5 м, некромант 1.7 м)'
      : mode === 'skel_after'
        ? 'Скелет + Некромант: конь 2.5 м, некромант 1.7 м, скрытый посох, перпендикулярные стремена'
        : mode === 'skel_before'
          ? 'Скелет до правки (дутый каркас, закрученные рога, парение и залом коленей)'
          : mode === 'black_after'
            ? 'Чёрный тяжеловоз + Некромант: конь 2.5 м, некромант 1.7 м, скрытый посох, перпендикулярные стремена'
            : 'Чёрный тяжеловоз до правки';

  return (
    <div className="relative h-screen w-screen overflow-hidden bg-[#242934] text-stone-100 select-none">
      <div ref={mountRef} className="absolute inset-0 h-full w-full" />

      {/* Minimal top-left title */}
      <div className="pointer-events-none absolute top-4 left-4">
        <div className="rounded-xl border border-white/10 bg-[#141720]/88 px-4 py-2.5 shadow-xl">
          <div className="text-sm font-semibold tracking-wide text-stone-100">
            Сравнение моделей коней
          </div>
          <div className="text-[11px] text-stone-400">{subtitle}</div>
        </div>
      </div>

      {/* Subtle top-right actions */}
      {(onOpenGame || onOpenCavalry || onOpenGriffon) && (
        <div className="absolute top-4 right-4 flex flex-wrap items-center justify-end gap-2">
          <button
            type="button"
            onClick={() => {
              setActivePreset('full');
              controlsApiRef.current?.resetView();
            }}
            className="flex items-center gap-1.5 rounded-lg border border-white/10 bg-[#141720]/88 px-3 py-2 text-xs text-stone-200 hover:bg-[#1e2330] cursor-pointer"
          >
            <RotateCcw className="h-3.5 w-3.5" />
            Сброс
          </button>
          {onOpenGriffon && (
            <button
              type="button"
              onClick={onOpenGriffon}
              className="flex items-center gap-1.5 rounded-lg border border-amber-400/35 bg-[#141720]/88 px-3 py-2 text-xs text-amber-200 hover:bg-amber-500/20 cursor-pointer"
            >
              <Wind className="h-3.5 w-3.5" />
              Грифон
            </button>
          )}
          {onOpenCavalry && (
            <button
              type="button"
              onClick={onOpenCavalry}
              className="flex items-center gap-1.5 rounded-lg border border-rose-400/30 bg-[#141720]/88 px-3 py-2 text-xs text-rose-300 hover:bg-rose-500/20 cursor-pointer"
            >
              Всадник с рапирой
            </button>
          )}
          {onOpenGame && (
            <button
              type="button"
              onClick={onOpenGame}
              className="flex items-center gap-1.5 rounded-lg border border-amber-400/30 bg-[#141720]/88 px-3 py-2 text-xs text-amber-300 hover:bg-amber-500/20 cursor-pointer"
            >
              <Gamepad2 className="h-3.5 w-3.5" />
              К арене
            </button>
          )}
        </div>
      )}

      {loading && (
        <div className="pointer-events-none absolute inset-0 flex items-center justify-center bg-[#242934]/75">
          <div className="rounded-xl border border-white/10 bg-[#141720] px-5 py-3 text-sm text-stone-200 shadow-2xl">
            Загрузка моделей…
          </div>
        </div>
      )}
      {errorMsg && (
        <div className="absolute inset-0 flex items-center justify-center bg-[#242934]/85 p-6">
          <div className="max-w-md rounded-xl border border-red-500/50 bg-[#141720] px-5 py-4 text-sm text-red-300 shadow-2xl">
            {errorMsg}
          </div>
        </div>
      )}

      {/* Collapsible unified bottom dock */}
      <div className="pointer-events-none absolute bottom-4 left-1/2 -translate-x-1/2 flex flex-col items-center w-[min(960px,96vw)]">
        <button
          type="button"
          onClick={() => setDockOpen((v) => !v)}
          className="pointer-events-auto mb-1.5 flex items-center gap-1.5 rounded-t-lg rounded-b-sm border border-white/10 bg-[#141720]/90 px-3 py-1 text-[11px] text-stone-300 hover:text-white cursor-pointer"
        >
          {dockOpen ? <ChevronDown className="h-3.5 w-3.5" /> : <ChevronUp className="h-3.5 w-3.5" />}
          {dockOpen ? 'Скрыть панель' : 'Показать панель'}
        </button>

        {dockOpen && (
          <div className="pointer-events-auto w-full rounded-2xl border border-white/10 bg-[#141720]/94 px-3.5 py-2.5 shadow-2xl flex flex-col gap-2">
            {/* Row 1: Model mode switcher + Rider toggle */}
            <div className="flex flex-wrap items-center justify-between gap-2">
              <div className="flex flex-wrap items-center gap-1">
                {VIEW_MODES.map((vm) => (
                  <button
                    key={vm.id}
                    type="button"
                    onClick={() => handleMode(vm.id)}
                    className={`rounded-md px-2.5 py-1.5 text-xs transition cursor-pointer ${
                      mode === vm.id
                        ? vm.activeCls
                        : 'bg-white/5 text-stone-300 hover:bg-white/10 hover:text-white'
                    }`}
                  >
                    {vm.label}
                  </button>
                ))}
              </div>
              <button
                type="button"
                onClick={handleToggleRider}
                className={`rounded-md px-2.5 py-1.5 text-xs transition cursor-pointer ${
                  showRider
                    ? 'bg-purple-500 text-white font-semibold'
                    : 'bg-white/5 text-stone-300 hover:bg-white/10 hover:text-white'
                }`}
              >
                {showRider ? 'Всадник: Некромант (вкл)' : 'Всадник: выкл'}
              </button>
            </div>

            {/* Row 2: Camera presets + Animations */}
            <div className="flex flex-wrap items-center justify-between gap-2 border-t border-white/10 pt-2">
              <div className="flex flex-wrap items-center gap-1">
                {SINGLE_PRESETS.map((p) => (
                  <button
                    key={p.id}
                    type="button"
                    onClick={() => handlePreset(p.id)}
                    className={`rounded-md px-2 py-1 text-xs transition cursor-pointer ${
                      activePreset === p.id
                        ? 'bg-amber-400 text-slate-950 font-semibold'
                        : 'bg-white/5 text-stone-300 hover:bg-white/10 hover:text-white'
                    }`}
                  >
                    {p.label}
                  </button>
                ))}
              </div>

              {animations.length > 0 && (
                <div className="flex flex-wrap items-center gap-1">
                  {animations.map((name) => (
                    <button
                      key={name}
                      type="button"
                      onClick={() => handleAnim(name)}
                      className={`rounded-md px-2 py-1 text-xs transition cursor-pointer ${
                        activeAnim === name
                          ? 'bg-sky-400 text-slate-950 font-semibold'
                          : 'bg-white/5 text-stone-300 hover:bg-white/10 hover:text-white'
                      }`}
                    >
                      {ANIM_LABELS[name] ?? name}
                    </button>
                  ))}
                </div>
              )}
            </div>
          </div>
        )}
      </div>
    </div>
  );
};

import React, { useEffect, useRef, useState } from 'react';
import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import { GLTFLoader } from 'three/examples/jsm/loaders/GLTFLoader.js';
import * as SkeletonUtils from 'three/examples/jsm/utils/SkeletonUtils.js';
import { RoomEnvironment } from 'three/examples/jsm/environments/RoomEnvironment.js';
import {
  ChevronDown,
  ChevronUp,
  Download,
  Gamepad2,
  RotateCcw,
  Sparkles,
  Wind,
} from 'lucide-react';
import { detectMobileDevice, detectSoftwareGl } from './scene/wingedLionBuilder';
import {
  computeWingedLionBodyPitchX,
  computeWingedLionSeatOffsetY,
  instantiateWingedLion,
  loadWingedLionTemplate,
  playWingedLionClip,
  updateWingedLionInstance,
  WINGED_LION_GLB_URL,
  WINGED_LION_SCALE,
  WingedLionGlbClipName,
  WingedLionGlbInstance,
} from './scene/wingedLionGlb';
import {
  createMountPortal,
  evaluatePortalSequence,
  PORTAL_SIDE_OFFSET,
  RIDER_WORLD_SCALE,
  NECRO_MOUNTED_PELVIS_Y,
} from './scene/mountPortal';

type PresetId = 'hero' | 'front' | 'side' | 'head' | 'paws' | 'wings' | 'top';

interface CameraPreset {
  id: PresetId;
  label: string;
  pos: [number, number, number];
  target: [number, number, number];
}

const CAMERA_PRESETS: CameraPreset[] = [
  { id: 'hero', label: '3/4 Герой', pos: [6.4, 2.45, 7.2], target: [0.0, 1.16, 0.0] },
  { id: 'front', label: 'Спереди', pos: [0.0, 1.85, 11.2], target: [0.0, 1.16, 0.05] },
  { id: 'side', label: 'Сбоку', pos: [6.8, 1.26, 0.0], target: [0.0, 0.94, -0.05] },
  { id: 'wings', label: 'Сзади', pos: [0.0, 2.05, -11.0], target: [0.0, 1.18, -0.08] },
  { id: 'top', label: 'Сверху', pos: [0.0, 12.0, 1.5], target: [0.0, 1.08, -0.08] },
  { id: 'head', label: 'Голова и седло', pos: [1.75, 1.48, 2.05], target: [0.0, 1.26, 0.56] },
  { id: 'paws', label: 'Лапы', pos: [1.75, 0.48, 1.35], target: [0.0, 0.24, 0.05] },
];

type PreviewAnimId = WingedLionGlbClipName | 'Summon_Raw' | 'Dismiss_Raw';

const ANIM_OPTIONS: { id: PreviewAnimId; label: string; group: 'ground' | 'air' | 'portal' }[] = [
  { id: 'Idle', label: 'Покой (крылья раскрыты)', group: 'ground' },
  { id: 'Idle_Folded', label: 'Покой (сложены)', group: 'ground' },
  { id: 'Walk', label: 'Шаг', group: 'ground' },
  { id: 'Run', label: 'Бег', group: 'ground' },
  { id: 'TakeOff', label: 'Взлёт', group: 'air' },
  { id: 'Fly', label: 'Полёт', group: 'air' },
  { id: 'Glide', label: 'Парение', group: 'air' },
  { id: 'Hover', label: 'Зависание', group: 'air' },
  { id: 'Land', label: 'Посадка', group: 'air' },
  { id: 'Summon', label: 'Призыв (портал справа)', group: 'portal' },
  { id: 'Dismiss', label: 'Сход влево + отзыв', group: 'portal' },
  { id: 'Summon_Raw', label: 'GLB Summon', group: 'portal' },
  { id: 'Dismiss_Raw', label: 'GLB Dismiss', group: 'portal' },
];

const ANIM_TO_RIDER_CLIP: Record<PreviewAnimId, string> = {
  Idle: 'Mounted_Idle',
  Idle_Folded: 'Mounted_Idle',
  Walk: 'Mounted_Walk',
  Run: 'Mounted_Gallop',
  TakeOff: 'Mounted_Idle',
  Fly: 'Mounted_Gallop',
  Glide: 'Mounted_Idle',
  Hover: 'Mounted_Idle',
  Land: 'Mounted_Idle',
  Summon: 'Mount',
  Dismiss: 'Dismount',
  Summon_Raw: 'Mounted_Idle',
  Dismiss_Raw: 'Mounted_Idle',
};

const _targetPos = new THREE.Vector3();
const _targetLook = new THREE.Vector3();

function createRadialShadowTexture(): THREE.CanvasTexture {
  const size = 128;
  const canvas = document.createElement('canvas');
  canvas.width = size;
  canvas.height = size;
  const ctx = canvas.getContext('2d')!;
  const grad = ctx.createRadialGradient(size / 2, size / 2, 6, size / 2, size / 2, size * 0.5);
  grad.addColorStop(0, 'rgba(0, 0, 0, 0.52)');
  grad.addColorStop(0.6, 'rgba(0, 0, 0, 0.22)');
  grad.addColorStop(1, 'rgba(0, 0, 0, 0)');
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, size, size);
  const tex = new THREE.CanvasTexture(canvas);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

interface WingedLionPreviewProps {
  onOpenHorses?: () => void;
  onOpenCavalry?: () => void;
  onOpenGame?: () => void;
}

export const WingedLionPreview: React.FC<WingedLionPreviewProps> = ({
  onOpenHorses,
  onOpenCavalry,
  onOpenGame,
}) => {
  const mountRef = useRef<HTMLDivElement | null>(null);
  const [activeAnim, setActiveAnim] = useState<PreviewAnimId>('Idle');
  const [activePreset, setActivePreset] = useState<PresetId>('hero');
  const [showRider, setShowRider] = useState(false);
  const [freeFlightDemo, setFreeFlightDemo] = useState(false);
  const [dockOpen, setDockOpen] = useState(true);
  const [loadingLion, setLoadingLion] = useState(true);
  const [statusNote, setStatusNote] = useState<string>('Загрузка Winged_Lion_animated.glb...');

  const apiRef = useRef<{
    setAnim: (a: PreviewAnimId) => void;
    setPreset: (p: PresetId) => void;
    setRider: (show: boolean) => void;
    setFlightDemo: (on: boolean) => void;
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
    renderer.toneMappingExposure = 1.26;
    renderer.shadowMap.enabled = !isSoftwareGl && !isMobile;
    renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    container.appendChild(renderer.domElement);

    const onContextLost = (e: Event) => {
      e.preventDefault();
      setStatusNote('Контекст WebGL потерян. Попробуйте обновить вкладку или переключить режим.');
    };
    const onContextRestored = () => {
      setStatusNote('Контекст WebGL восстановлен.');
    };
    renderer.domElement.addEventListener('webglcontextlost', onContextLost);
    renderer.domElement.addEventListener('webglcontextrestored', onContextRestored);

    const scene = new THREE.Scene();
    const bgHex = 0x283242;
    scene.background = new THREE.Color(bgHex);
    scene.fog = new THREE.Fog(bgHex, 24, 58);

    const envTex: THREE.Texture | null = null;
    if (!isMobile && !isSoftwareGl) {
      // RoomEnvironment is only needed for subtle metallic sheen on desktop hardware GPUs.
      const pmrem = new THREE.PMREMGenerator(renderer);
      const tex = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
      scene.environment = tex;
      pmrem.dispose();
    }

    const camera = new THREE.PerspectiveCamera(38, width / height, 0.08, 95);
    camera.position.set(...CAMERA_PRESETS[0].pos);

    const controls = new OrbitControls(camera, renderer.domElement);
    controls.target.set(...CAMERA_PRESETS[0].target);
    controls.enableDamping = !isSoftwareGl;
    controls.dampingFactor = 0.07;
    controls.minDistance = 0.9;
    controls.maxDistance = 22;
    controls.maxPolarAngle = Math.PI * 0.495;
    controls.update();

    const hemi = new THREE.HemisphereLight(0xe4eeff, 0x453528, 1.4);
    scene.add(hemi);

    const key = new THREE.DirectionalLight(0xfff1d4, 2.45);
    key.position.set(5.5, 8.5, 6.2);
    if (!isSoftwareGl && !isMobile) {
      key.castShadow = true;
      key.shadow.mapSize.set(1024, 1024);
      key.shadow.camera.near = 1;
      key.shadow.camera.far = 26;
      key.shadow.camera.left = -6.5;
      key.shadow.camera.right = 6.5;
      key.shadow.camera.top = 5;
      key.shadow.camera.bottom = -2;
      key.shadow.bias = -0.0005;
      key.shadow.normalBias = 0.02;
    }
    scene.add(key);

    const fill = new THREE.DirectionalLight(0xeaf2ff, 0.92);
    fill.position.set(0.8, 2.4, 8.2);
    scene.add(fill);

    const rim = new THREE.DirectionalLight(0x9bd0ff, 1.45);
    rim.position.set(-5.0, 4.8, -5.5);
    scene.add(rim);

    // Пол сцены и метрическая сетка
    const floorGeo = new THREE.CircleGeometry(28, 48);
    const floorMat = new THREE.MeshStandardMaterial({
      color: 0x2f3a4d,
      roughness: 0.92,
      metalness: 0.03,
    });
    const floor = new THREE.Mesh(floorGeo, floorMat);
    floor.rotation.x = -Math.PI / 2;
    floor.position.y = -0.003;
    floor.receiveShadow = !isSoftwareGl && !isMobile;
    scene.add(floor);

    const grid = new THREE.GridHelper(22, 22, 0x566784, 0x3b4860);
    grid.position.y = -0.001;
    (Array.isArray(grid.material) ? grid.material : [grid.material]).forEach((m) => {
      m.transparent = true;
      m.opacity = 0.34;
      m.depthWrite = false;
    });
    scene.add(grid);

    const shadowTex = createRadialShadowTexture();
    const shadowGeo = new THREE.PlaneGeometry(3.8, 4.4);
    const shadowMat = new THREE.MeshBasicMaterial({
      map: shadowTex,
      transparent: true,
      depthWrite: false,
      opacity: 0.56,
    });
    const shadowMesh = new THREE.Mesh(shadowGeo, shadowMat);
    shadowMesh.rotation.x = -Math.PI / 2;
    shadowMesh.position.set(0, 0.002, 0.05);
    scene.add(shadowMesh);

    const portal = createMountPortal(0xfbbf24, 0x38bdf8);
    scene.add(portal.group);

    let lionInst: WingedLionGlbInstance | null = null;
    let riderRoot: THREE.Group | null = null;
    let riderMixer: THREE.AnimationMixer | null = null;
    const riderActions = new Map<string, THREE.AnimationAction>();
    const riderStaffObjs: THREE.Object3D[] = [];
    let activeRiderClip = '';
    let riderLoading = false;

    let currentAnim: PreviewAnimId = 'Idle';
    let currentShowRider = false;
    let flightDemo = false;
    let portalTimer = 0;
    let dismissLionPortalStarted = false;
    let airborneAlt = 0;
    let demoYaw = 0;
    let demoPitch = 0;
    let demoTurnRate = 0;
    let rmbHeld = false;
    let lastPtrX = 0;
    let lastPtrY = 0;
    let disposed = false;

    const attachRiderToSeat = () => {
      if (!riderRoot || !lionInst?.seatNode) return;
      if (riderRoot.parent !== lionInst.seatNode) {
        lionInst.seatNode.add(riderRoot);
      }
      riderRoot.position.set(0, -NECRO_MOUNTED_PELVIS_Y / WINGED_LION_SCALE, 0);
      riderRoot.rotation.set(0, 0, 0);
    };

    const detachRiderFromSeat = () => {
      if (riderRoot && riderRoot.parent !== scene) {
        scene.attach(riderRoot);
      }
    };

    let cameraTransitionActive = false;
    _targetPos.copy(camera.position);
    _targetLook.copy(controls.target);
    controls.addEventListener('start', () => {
      cameraTransitionActive = false;
    });

    const playRiderClip = (name: string, loopOnce = false) => {
      if (activeRiderClip === name && !loopOnce) return;
      activeRiderClip = name;
      const hideStaff = name.startsWith('Mounted_');
      riderStaffObjs.forEach((o) => {
        o.visible = !hideStaff;
      });
      riderActions.forEach((act, nm) => {
        if (nm === name) {
          act.reset();
          act.setLoop(loopOnce ? THREE.LoopOnce : THREE.LoopRepeat, loopOnce ? 1 : Infinity);
          act.clampWhenFinished = loopOnce;
          act.play();
        } else {
          act.stop();
        }
      });
    };

    const ensureRiderLoaded = () => {
      if (riderRoot || riderLoading) return;
      riderLoading = true;
      const loader = new GLTFLoader();
      loader
        .loadAsync('/models/Necromancer.gltf')
        .then((gltf) => {
          if (disposed) return;
          const cloned = SkeletonUtils.clone(gltf.scene) as THREE.Group;
          cloned.scale.setScalar(RIDER_WORLD_SCALE);
          cloned.traverse((obj) => {
            if (obj.name && obj.name.toLowerCase().includes('staff')) {
              riderStaffObjs.push(obj);
            }
            if ((obj as THREE.Mesh).isMesh) {
              obj.castShadow = !isSoftwareGl && !isMobile;
              obj.receiveShadow = !isSoftwareGl && !isMobile;
            }
          });
          riderRoot = cloned;
          riderRoot.visible = currentShowRider;
          if (
            lionInst?.seatNode &&
            currentAnim !== 'Summon' &&
            currentAnim !== 'Dismiss'
          ) {
            attachRiderToSeat();
          } else {
            scene.add(riderRoot);
          }

          riderMixer = new THREE.AnimationMixer(cloned);
          gltf.animations.forEach((clip) => {
            const act = riderMixer!.clipAction(clip);
            riderActions.set(clip.name, act);
          });
          activeRiderClip = '';
          playRiderClip(ANIM_TO_RIDER_CLIP[currentAnim], false);
        })
        .catch(() => {
          riderLoading = false;
        });
    };

    const applyLionClipForMode = (mode: PreviewAnimId, forceRestart = false) => {
      if (!lionInst) return;
      if (mode === 'Summon') {
        playWingedLionClip(lionInst, 'Summon_Portal', { fade: 0, forceRestart: true });
      } else if (mode === 'Dismiss') {
        playWingedLionClip(lionInst, 'Idle_Folded', { fade: 0.12, forceRestart });
      } else if (mode === 'Summon_Raw') {
        playWingedLionClip(lionInst, 'Summon', { fade: 0.1, forceRestart: true });
      } else if (mode === 'Dismiss_Raw') {
        playWingedLionClip(lionInst, 'Dismiss', { fade: 0.1, forceRestart: true });
      } else {
        playWingedLionClip(lionInst, mode, { fade: 0.18, forceRestart });
      }
    };

    const applyAnimMode = (mode: PreviewAnimId) => {
      currentAnim = mode;
      portalTimer = 0;
      dismissLionPortalStarted = false;

      if (mode === 'Summon' || mode === 'Dismiss') {
        ensureRiderLoaded();
        detachRiderFromSeat();
        if (mode === 'Summon') {
          setStatusNote('Портал открывается справа → крылатый лев поднимается → некромант садится в седло');
          activeRiderClip = '';
          playRiderClip('Idle_Weapon', false);
        } else {
          setStatusNote('Некромант спешивается влево → портал открывается под львом → лев уходит вниз');
          activeRiderClip = '';
          playRiderClip('Dismount', true);
        }
        applyLionClipForMode(mode, true);
      } else if (mode === 'Summon_Raw' || mode === 'Dismiss_Raw') {
        portal.setState(0, 0);
        setStatusNote(
          mode === 'Summon_Raw'
            ? 'Исходный клип Summon из Winged_Lion_animated.glb'
            : 'Исходный клип Dismiss из Winged_Lion_animated.glb'
        );
        if (lionInst) {
          lionInst.root.visible = true;
          lionInst.root.position.set(0, 0, 0);
          lionInst.root.rotation.set(0, 0, 0);
          lionInst.root.scale.setScalar(WINGED_LION_SCALE);
        }
        applyLionClipForMode(mode, true);
        activeRiderClip = '';
        playRiderClip(ANIM_TO_RIDER_CLIP[mode], false);
      } else {
        attachRiderToSeat();
        portal.setState(0, 0);
        const label = ANIM_OPTIONS.find((a) => a.id === mode)?.label ?? mode;
        setStatusNote(`Winged_Lion_animated.glb — анимация: ${label}`);
        if (lionInst) {
          lionInst.root.visible = true;
          lionInst.root.position.set(0, airborneAlt, 0);
          lionInst.root.rotation.set(0, flightDemo ? demoYaw : 0, 0);
          lionInst.root.scale.setScalar(WINGED_LION_SCALE);
        }
        applyLionClipForMode(mode, mode === 'TakeOff' || mode === 'Land');
        activeRiderClip = '';
        playRiderClip(ANIM_TO_RIDER_CLIP[mode], false);
      }
    };

    // Загрузка новой анимированной модели Winged_Lion_animated.glb
    loadWingedLionTemplate(new GLTFLoader())
      .then((tpl) => {
        if (disposed) return;
        const inst = instantiateWingedLion(tpl, {
          castShadow: !isSoftwareGl && !isMobile,
          receiveShadow: !isSoftwareGl && !isMobile,
        });
        inst.root.scale.setScalar(WINGED_LION_SCALE);
        scene.add(inst.root);
        lionInst = inst;
        if (riderRoot && currentAnim !== 'Summon' && currentAnim !== 'Dismiss') {
          attachRiderToSeat();
        }
        setLoadingLion(false);
        setStatusNote('Winged_Lion_animated.glb загружен (11 клипов, портал справа / сход влево)');
        applyLionClipForMode(currentAnim, true);
        if (!isSoftwareGl && !isMobile) {
          renderer.compile(scene, camera);
        }
      })
      .catch(() => {
        if (disposed) return;
        setLoadingLion(false);
        setStatusNote('Ошибка загрузки /models/Winged_Lion_animated.glb');
      });

    const onPtrDown = (e: PointerEvent) => {
      if (flightDemo && e.button === 2) {
        rmbHeld = true;
        lastPtrX = e.clientX;
        lastPtrY = e.clientY;
      }
    };
    const onPtrMove = (e: PointerEvent) => {
      if (flightDemo && rmbHeld) {
        const dx = e.clientX - lastPtrX;
        const dy = e.clientY - lastPtrY;
        lastPtrX = e.clientX;
        lastPtrY = e.clientY;
        demoYaw -= dx * 0.009;
        demoPitch = THREE.MathUtils.clamp(demoPitch + dy * 0.007, -0.72, 0.72);
        demoTurnRate = THREE.MathUtils.clamp(-dx * 0.06, -1, 1);
      }
    };
    const onPtrUp = (e: PointerEvent) => {
      if (e.button === 2) rmbHeld = false;
    };
    const onCtx = (e: MouseEvent) => {
      if (flightDemo) e.preventDefault();
    };
    renderer.domElement.addEventListener('pointerdown', onPtrDown);
    window.addEventListener('pointermove', onPtrMove);
    window.addEventListener('pointerup', onPtrUp);
    renderer.domElement.addEventListener('contextmenu', onCtx);

    apiRef.current = {
      setAnim: (a) => {
        flightDemo = false;
        controls.enabled = true;
        applyAnimMode(a);
      },
      setPreset: (id) => {
        const p = CAMERA_PRESETS.find((x) => x.id === id) ?? CAMERA_PRESETS[0];
        _targetPos.set(...p.pos);
        _targetLook.set(...p.target);
        cameraTransitionActive = true;
      },
      setRider: (show) => {
        currentShowRider = show;
        if (show) {
          ensureRiderLoaded();
          if (currentAnim !== 'Summon' && currentAnim !== 'Dismiss') {
            attachRiderToSeat();
          }
        }
        if (riderRoot) riderRoot.visible = show;
      },
      setFlightDemo: (on) => {
        flightDemo = on;
        controls.enabled = !on;
        if (on) {
          demoYaw = 0;
          demoPitch = 0;
          applyAnimMode('Fly');
          setStatusNote('Зажмите ПКМ и ведите мышь: вверх/вниз/влево/вправо!');
        } else {
          demoTurnRate = 0;
          demoPitch = 0;
          if (lionInst) lionInst.root.rotation.set(0, 0, 0);
          if (riderRoot) riderRoot.rotation.set(0, 0, 0);
        }
      },
      resetView: () => {
        const p = CAMERA_PRESETS[0];
        _targetPos.set(...p.pos);
        _targetLook.set(...p.target);
        cameraTransitionActive = true;
      },
    };

    const clock = new THREE.Clock();
    let elapsed = 0;
    let frameId = 0;

    function afterDraw(cb: () => void) {
      const gl = renderer.getContext() as WebGL2RenderingContext;
      const sync = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0);
      gl.flush();
      const poll = () => {
        if (disposed) return;
        const st = sync && gl.getSyncParameter(sync, gl.SYNC_STATUS);
        if (st === gl.UNSIGNALED) frameId = window.setTimeout(poll, 5);
        else {
          if (sync) gl.deleteSync(sync);
          frameId = window.setTimeout(cb, 80);
        }
      };
      frameId = window.setTimeout(poll, 5);
    }

    function tick() {
      if (disposed) return;
      const dt = Math.min(clock.getDelta(), 0.05);
      elapsed += dt;

      if (riderMixer) riderMixer.update(dt);

      const isAirMode =
        currentAnim === 'Hover' ||
        currentAnim === 'Fly' ||
        currentAnim === 'Glide' ||
        currentAnim === 'TakeOff';
      const targetAlt =
        currentAnim === 'TakeOff' ? 1.05 : isAirMode ? 1.35 : 0.0;
      airborneAlt = THREE.MathUtils.lerp(airborneAlt, targetAlt, Math.min(1, dt * 4.5));

      if (flightDemo) {
        demoTurnRate = THREE.MathUtils.lerp(demoTurnRate, 0, Math.min(1, dt * 5.0));
        if (lionInst) {
          lionInst.root.rotation.y = demoYaw;
          lionInst.root.rotation.z = THREE.MathUtils.clamp(demoTurnRate * 0.16, -0.22, 0.22);
          lionInst.root.rotation.x = THREE.MathUtils.clamp(demoPitch * 0.25, -0.18, 0.22);
        }
        const behindDist = 7.4;
        camera.position.lerp(
          _targetPos.set(
            -Math.sin(demoYaw) * behindDist,
            2.6 + airborneAlt + demoPitch * 3.0,
            -Math.cos(demoYaw) * behindDist
          ),
          Math.min(1, dt * 6)
        );
        controls.target.set(0, airborneAlt + 1.25, 0);
        camera.lookAt(controls.target);
      }

      if (currentAnim === 'Summon' || currentAnim === 'Dismiss') {
        portalTimer += dt;
        const seatLift = lionInst ? lionInst.baseSeatLiftY : 0;
        const pose = evaluatePortalSequence(
          currentAnim === 'Summon' ? 'summon' : 'dismiss',
          portalTimer,
          seatLift,
          PORTAL_SIDE_OFFSET
        );
        portal.group.position.set(pose.portalOffsetX, 0, 0);
        portal.setState(pose.portalOpen, elapsed, 0xfbbf24);

        if (lionInst) {
          lionInst.root.visible = pose.mountVisible;
          lionInst.root.position.set(pose.mountOffsetX, pose.mountOffsetY, 0);
          lionInst.root.rotation.set(0, 0, 0);
          lionInst.root.scale.set(
            WINGED_LION_SCALE,
            WINGED_LION_SCALE * pose.mountScaleY,
            WINGED_LION_SCALE
          );
          if (currentAnim === 'Summon') {
            if (portalTimer < 1.85) {
              playWingedLionClip(lionInst, 'Summon_Portal', { fade: 0.1 });
            } else {
              playWingedLionClip(lionInst, 'Idle_Folded', { fade: 0.25 });
            }
          } else if (portalTimer >= 1.35 && !dismissLionPortalStarted) {
            dismissLionPortalStarted = true;
            playWingedLionClip(lionInst, 'Dismiss_Portal', { fade: 0.16, forceRestart: true });
          }
          updateWingedLionInstance(lionInst, dt, elapsed);
        }

        if (riderRoot) {
          riderRoot.visible = true;
          riderRoot.position.set(pose.riderOffsetX, pose.riderOffsetY, 0);
          riderRoot.rotation.set(0, 0, 0);
          if (pose.riderClip !== activeRiderClip) {
            playRiderClip(
              pose.riderClip,
              pose.riderClip === 'Mount' || pose.riderClip === 'Dismount'
            );
          }
        }

        shadowMesh.position.set(pose.mountOffsetX, 0.002, 0.05);
        shadowMesh.scale.setScalar(1);
        shadowMat.opacity = pose.mountVisible ? 0.45 : 0.16;

        if (pose.done) {
          portalTimer = 0;
          dismissLionPortalStarted = false;
          activeRiderClip = '';
          if (currentAnim === 'Summon') {
            attachRiderToSeat();
          }
          if (lionInst) {
            applyLionClipForMode(currentAnim, true);
          }
        }
      } else {
        portal.setState(0, elapsed);
        if (lionInst) {
          const isRaw = currentAnim === 'Summon_Raw' || currentAnim === 'Dismiss_Raw';
          lionInst.root.visible = true;
          lionInst.root.position.set(0, isRaw ? 0 : airborneAlt, 0);
          if (!flightDemo) lionInst.root.rotation.set(0, 0, 0);
          lionInst.root.scale.setScalar(WINGED_LION_SCALE);
          updateWingedLionInstance(lionInst, dt, elapsed);
        }

        if (riderRoot) {
          const isRaw = currentAnim === 'Summon_Raw' || currentAnim === 'Dismiss_Raw';
          riderRoot.visible = currentShowRider && !isRaw;
          if (!lionInst?.seatNode || riderRoot.parent !== lionInst.seatNode) {
            const seatLift = lionInst
              ? computeWingedLionSeatOffsetY(lionInst, lionInst.baseSeatLiftY)
              : 0;
            const bodyPitch = lionInst ? computeWingedLionBodyPitchX(lionInst) : 0;
            riderRoot.position.set(0, airborneAlt + seatLift, 0);
            riderRoot.rotation.set(
              bodyPitch * 0.45 +
                (currentAnim === 'TakeOff' ? 0.1 : 0) +
                (flightDemo ? THREE.MathUtils.clamp(demoPitch * 0.25, -0.18, 0.22) : 0),
              flightDemo ? demoYaw : 0,
              flightDemo ? THREE.MathUtils.clamp(demoTurnRate * 0.16, -0.22, 0.22) : 0
            );
          }
        }

        shadowMesh.position.set(0, 0.002, 0.05);
        shadowMesh.scale.setScalar(1 + airborneAlt * 0.25);
        shadowMat.opacity = Math.max(0.18, 0.56 - airborneAlt * 0.16);
      }

      if (!flightDemo && cameraTransitionActive) {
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

      if (!flightDemo) controls.update();
      renderer.render(scene, camera);

      if (isSoftwareGl) afterDraw(tick);
      else frameId = requestAnimationFrame(tick);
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
      renderer.domElement.removeEventListener('pointerdown', onPtrDown);
      renderer.domElement.removeEventListener('webglcontextlost', onContextLost);
      renderer.domElement.removeEventListener('webglcontextrestored', onContextRestored);
      window.removeEventListener('pointermove', onPtrMove);
      window.removeEventListener('pointerup', onPtrUp);
      renderer.domElement.removeEventListener('contextmenu', onCtx);
      controls.dispose();
      portal.dispose();
      if (lionInst) {
        lionInst.dispose();
        scene.remove(lionInst.root);
      }
      if (riderMixer) riderMixer.stopAllAction();
      if (scene.environment) scene.environment.dispose();
      if (envTex) (envTex as THREE.Texture).dispose();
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

  const handleAnim = (a: PreviewAnimId) => {
    setFreeFlightDemo(false);
    setActiveAnim(a);
    if (a === 'Summon' || a === 'Dismiss') {
      setShowRider(true);
    }
    apiRef.current?.setAnim(a);
  };

  const handlePreset = (p: PresetId) => {
    setFreeFlightDemo(false);
    setActivePreset(p);
    apiRef.current?.setPreset(p);
  };

  const handleToggleRider = () => {
    const next = !showRider;
    setShowRider(next);
    apiRef.current?.setRider(next);
  };

  const handleToggleFlightDemo = () => {
    const next = !freeFlightDemo;
    setFreeFlightDemo(next);
    if (next) setActiveAnim('Fly');
    apiRef.current?.setFlightDemo(next);
  };

  const handleDownloadGlb = () => {
    const link = document.createElement('a');
    link.href = WINGED_LION_GLB_URL;
    link.download = 'Winged_Lion_animated.glb';
    document.body.appendChild(link);
    link.click();
    document.body.removeChild(link);
    setStatusNote('Скачивание файла Winged_Lion_animated.glb');
  };

  return (
    <div className="relative h-screen w-screen overflow-hidden bg-[#283242] text-stone-100 select-none">
      <div ref={mountRef} className="absolute inset-0 h-full w-full" />

      {loadingLion && (
        <div className="pointer-events-none absolute inset-0 flex items-center justify-center">
          <div className="rounded-xl border border-amber-400/30 bg-[#111722]/90 px-4 py-2.5 text-sm text-amber-200 shadow-2xl">
            Загрузка Winged_Lion_animated.glb...
          </div>
        </div>
      )}

      {/* Заголовок слева сверху */}
      <div className="pointer-events-none absolute top-3 left-3 max-w-[60vw]">
        <div className="rounded-xl border border-amber-400/25 bg-[#111722]/90 px-3.5 py-2 shadow-xl">
          <div className="text-sm font-semibold tracking-wide text-amber-300">
            Крылатый лев (Winged_Lion_animated.glb)
          </div>
          <div className="text-[11px] text-stone-300">{statusNote}</div>
        </div>
      </div>

      {/* Навигация справа сверху */}
      <div className="absolute top-3 right-3 flex flex-wrap items-center justify-end gap-1.5">
        <button
          type="button"
          onClick={handleDownloadGlb}
          className="flex items-center gap-1 rounded-lg border border-emerald-400/45 bg-emerald-500/20 px-2.5 py-1.5 text-xs font-semibold text-emerald-200 hover:bg-emerald-500/30 cursor-pointer"
        >
          <Download className="h-3.5 w-3.5" />
          Скачать .GLB
        </button>
        <button
          type="button"
          onClick={() => {
            setFreeFlightDemo(false);
            setActivePreset('hero');
            apiRef.current?.resetView();
          }}
          className="flex items-center gap-1 rounded-lg border border-white/10 bg-[#111722]/90 px-2.5 py-1.5 text-xs text-stone-200 hover:bg-[#1e2638] cursor-pointer"
        >
          <RotateCcw className="h-3.5 w-3.5" />
          <span className="hidden sm:inline">Сброс</span>
        </button>
        {onOpenHorses && (
          <button
            type="button"
            onClick={onOpenHorses}
            className="flex items-center gap-1 rounded-lg border border-sky-400/30 bg-[#111722]/90 px-2.5 py-1.5 text-xs text-sky-300 hover:bg-sky-500/20 cursor-pointer"
          >
            <Sparkles className="h-3.5 w-3.5" />
            Кони (портал)
          </button>
        )}
        {onOpenCavalry && (
          <button
            type="button"
            onClick={onOpenCavalry}
            className="rounded-lg border border-rose-400/30 bg-[#111722]/90 px-2.5 py-1.5 text-xs text-rose-300 hover:bg-rose-500/20 cursor-pointer"
          >
            Всадник
          </button>
        )}
        {onOpenGame && (
          <button
            type="button"
            onClick={onOpenGame}
            className="flex items-center gap-1 rounded-lg border border-amber-400/40 bg-amber-500/20 px-2.5 py-1.5 text-xs font-semibold text-amber-200 hover:bg-amber-500/30 cursor-pointer"
          >
            <Gamepad2 className="h-3.5 w-3.5" />
            В игру
          </button>
        )}
      </div>

      {/* Сворачиваемая нижняя панель */}
      <div className="pointer-events-none absolute bottom-3 left-1/2 -translate-x-1/2 flex flex-col items-center w-[min(1020px,96vw)]">
        <button
          type="button"
          onClick={() => setDockOpen((v) => !v)}
          className="pointer-events-auto mb-1 flex items-center gap-1 rounded-t-lg rounded-b-sm border border-white/10 bg-[#111722]/92 px-3 py-1 text-[11px] text-stone-300 hover:text-white cursor-pointer"
        >
          {dockOpen ? <ChevronDown className="h-3.5 w-3.5" /> : <ChevronUp className="h-3.5 w-3.5" />}
          {dockOpen ? 'Скрыть панель' : 'Показать панель'}
        </button>

        {dockOpen && (
          <div className="pointer-events-auto w-full rounded-2xl border border-amber-400/20 bg-[#111722]/94 px-3 py-2.5 shadow-2xl flex flex-col gap-2">
            {/* Ряд 1: Анимации земли / полёта / портала */}
            <div className="flex flex-wrap items-center gap-1">
              {ANIM_OPTIONS.map((a) => {
                const active = activeAnim === a.id && !freeFlightDemo;
                const cls =
                  a.group === 'portal'
                    ? active
                      ? 'bg-violet-500 text-white font-semibold'
                      : 'bg-violet-500/15 text-violet-200 hover:bg-violet-500/30'
                    : a.group === 'air'
                      ? active
                        ? 'bg-sky-400 text-slate-950 font-semibold'
                        : 'bg-sky-500/12 text-sky-200 hover:bg-sky-500/25'
                      : active
                        ? 'bg-amber-400 text-slate-950 font-semibold'
                        : 'bg-white/5 text-stone-300 hover:bg-white/10';
                return (
                  <button
                    key={a.id}
                    type="button"
                    onClick={() => handleAnim(a.id)}
                    className={`rounded-md px-2 py-1 text-xs transition cursor-pointer ${cls}`}
                  >
                    {a.label}
                  </button>
                );
              })}
            </div>

            {/* Ряд 2: Ракурсы камеры + Всадник + Тест полёта */}
            <div className="flex flex-wrap items-center justify-between gap-2 border-t border-white/10 pt-2">
              <div className="flex flex-wrap items-center gap-1">
                {CAMERA_PRESETS.map((p) => (
                  <button
                    key={p.id}
                    type="button"
                    onClick={() => handlePreset(p.id)}
                    className={`rounded-md px-2 py-1 text-xs transition cursor-pointer ${
                      activePreset === p.id && !freeFlightDemo
                        ? 'bg-stone-200 text-slate-950 font-semibold'
                        : 'bg-white/5 text-stone-300 hover:bg-white/10'
                    }`}
                  >
                    {p.label}
                  </button>
                ))}
              </div>
              <div className="flex items-center gap-1.5">
                <button
                  type="button"
                  onClick={handleToggleFlightDemo}
                  className={`flex items-center gap-1 rounded-md px-2.5 py-1 text-xs transition cursor-pointer ${
                    freeFlightDemo
                      ? 'bg-emerald-500 text-slate-950 font-semibold'
                      : 'bg-emerald-500/15 text-emerald-200 hover:bg-emerald-500/30'
                  }`}
                >
                  <Wind className="h-3.5 w-3.5" />
                  {freeFlightDemo ? 'ПКМ полёт: вкл' : 'Тест полёта ПКМ'}
                </button>
                <button
                  type="button"
                  onClick={handleToggleRider}
                  className={`rounded-md px-2.5 py-1 text-xs transition cursor-pointer ${
                    showRider
                      ? 'bg-purple-500 text-white font-semibold'
                      : 'bg-white/5 text-stone-300 hover:bg-white/10'
                  }`}
                >
                  {showRider ? 'Некромант: вкл' : 'Некромант: выкл'}
                </button>
              </div>
            </div>
          </div>
        )}
      </div>
    </div>
  );
};

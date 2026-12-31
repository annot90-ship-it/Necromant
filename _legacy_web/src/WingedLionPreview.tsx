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
import {
  buildWingedLionRig,
  detectMobileDevice,
  detectSoftwareGl,
  disposeWingedLionRig,
  updateWingedLionAnimation,
  WingedLionAnimMode,
  WingedLionRig,
} from './scene/wingedLionBuilder';
import {
  createMountPortal,
  evaluatePortalSequence,
  MOUNT_SCALE,
  PORTAL_SIDE_OFFSET,
  RIDER_WORLD_SCALE,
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

const ANIM_OPTIONS: { id: WingedLionAnimMode; label: string; group: 'ground' | 'air' | 'portal' }[] = [
  { id: 'Idle_Spread', label: 'Крылья раскрыты', group: 'ground' },
  { id: 'Idle', label: 'Покой (сложены)', group: 'ground' },
  { id: 'Walk', label: 'Шаг', group: 'ground' },
  { id: 'Trot', label: 'Рысь', group: 'ground' },
  { id: 'Gallop', label: 'Прыжки / бег', group: 'ground' },
  { id: 'Jump', label: 'Прыжок', group: 'ground' },
  { id: 'Takeoff', label: 'Взлёт', group: 'air' },
  { id: 'Fly_Hover', label: 'Зависание', group: 'air' },
  { id: 'Fly_Forward', label: 'Полёт (мах+парение)', group: 'air' },
  { id: 'Fly_Glide', label: 'Парение', group: 'air' },
  { id: 'Summon', label: 'Призыв (портал справа)', group: 'portal' },
  { id: 'Dismiss', label: 'Сход + отзыв', group: 'portal' },
];

const ANIM_TO_RIDER_CLIP: Record<WingedLionAnimMode, string> = {
  Idle_Spread: 'Mounted_Idle',
  Idle: 'Mounted_Idle',
  Walk: 'Mounted_Walk',
  Trot: 'Mounted_Trot',
  Gallop: 'Mounted_Gallop',
  Jump: 'Mounted_Jump',
  Takeoff: 'Mounted_Jump',
  Fly_Hover: 'Mounted_Idle',
  Fly_Forward: 'Mounted_Gallop',
  Fly_Glide: 'Mounted_Idle',
  Summon: 'Mount',
  Dismiss: 'Dismount',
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
  const [activeAnim, setActiveAnim] = useState<WingedLionAnimMode>('Idle_Spread');
  const [activePreset, setActivePreset] = useState<PresetId>('hero');
  // Start with the standalone Winged Lion visible alone so anatomy, paws, mane, and spread eagle wings are 100% clear
  const [showRider, setShowRider] = useState(false);
  const [freeFlightDemo, setFreeFlightDemo] = useState(false);
  const [dockOpen, setDockOpen] = useState(true);
  const [exportingGlb, setExportingGlb] = useState(false);
  const [statusNote, setStatusNote] = useState<string>(
    'Уздечка, поводья, медальон со львом, седло с заклёпками, 3-ярусные орлиные крылья'
  );

  const apiRef = useRef<{
    setAnim: (a: WingedLionAnimMode) => void;
    setPreset: (p: PresetId) => void;
    setRider: (show: boolean) => void;
    setFlightDemo: (on: boolean) => void;
    resetView: () => void;
  } | null>(null);

  useEffect(() => {
    const container = mountRef.current;
    if (!container) return;

    const isSoftwareGl = detectSoftwareGl();
    const isMobile = detectMobileDevice();
    const width = container.clientWidth || window.innerWidth;
    const height = container.clientHeight || window.innerHeight;

    const renderer = new THREE.WebGLRenderer({
      antialias: !isSoftwareGl && !isMobile,
      powerPreference: 'high-performance',
    });
    renderer.setSize(width, height);
    renderer.setPixelRatio(isSoftwareGl ? 1 : Math.min(window.devicePixelRatio || 1, isMobile ? 1.25 : 1.75));
    renderer.outputColorSpace = THREE.SRGBColorSpace;
    renderer.toneMapping = THREE.ACESFilmicToneMapping;
    renderer.toneMappingExposure = 1.26;
    renderer.shadowMap.enabled = !isSoftwareGl && !isMobile;
    renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    container.appendChild(renderer.domElement);

    const scene = new THREE.Scene();
    const bgHex = 0x283242;
    scene.background = new THREE.Color(bgHex);
    scene.fog = new THREE.Fog(bgHex, 24, 58);

    const pmrem = new THREE.PMREMGenerator(renderer);
    const envTex = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
    scene.environment = envTex;
    pmrem.dispose();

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

    // Stage floor & subtle metric grid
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

    // Build the 100% standalone Winged Lion immediately (ZERO wait for heavy horse GLB!)
    const lionRig: WingedLionRig = buildWingedLionRig(isSoftwareGl || isMobile);
    lionRig.root.scale.setScalar(MOUNT_SCALE);
    scene.add(lionRig.root);

    let riderRoot: THREE.Group | null = null;
    let riderMixer: THREE.AnimationMixer | null = null;
    const riderActions = new Map<string, THREE.AnimationAction>();
    const riderStaffObjs: THREE.Object3D[] = [];
    let activeRiderClip = '';
    let riderLoading = false;

    let currentAnim: WingedLionAnimMode = 'Idle_Spread';
    let currentShowRider = false;
    let flightDemo = false;
    let portalTimer = 0;
    let airborneAlt = 0;
    let demoYaw = 0;
    let demoPitch = 0;
    let demoTurnRate = 0;
    let rmbHeld = false;
    let lastPtrX = 0;
    let lastPtrY = 0;
    let disposed = false;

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
          scene.add(riderRoot);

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

    const applyAnimMode = (mode: WingedLionAnimMode) => {
      currentAnim = mode;
      portalTimer = 0;

      if (mode === 'Summon' || mode === 'Dismiss') {
        ensureRiderLoaded();
        if (mode === 'Summon') {
          setStatusNote('Портал открывается справа → крылатый лев поднимается → Некромант садится');
          playRiderClip('Idle_Weapon', false);
        } else {
          setStatusNote('Некромант спешивается влево → портал справа → лев исчезает');
          playRiderClip('Dismount', true);
        }
      } else {
        portal.setState(0, 0);
        if (mode === 'Idle_Spread') {
          setStatusNote('Уздечка, поводья, медальон со львом, седло с заклёпками, 3-ярусные орлиные крылья');
        } else if (mode === 'Idle') {
          setStatusNote('Покой: крылья естественно сложены вдоль спины и периодически раскрываются');
        } else if (mode === 'Fly_Hover') {
          setStatusNote('Зависание: глубокий мах орлиных крыльев, тело под углом, лапки подвисают');
        } else if (mode === 'Fly_Forward') {
          setStatusNote('Полёт вперёд: чередование взмахов и свободного парения');
        } else if (mode === 'Fly_Glide') {
          setStatusNote('Парение: широкие крылья орла с приподнятыми концами маховых перьев');
        } else if (mode === 'Gallop') {
          setStatusNote('Кошачий галоп: гибкая спина, прыжковые шаги, полураскрытые крылья');
        } else {
          setStatusNote(`Анимация: ${ANIM_OPTIONS.find((a) => a.id === mode)?.label ?? mode}`);
        }
        lionRig.root.visible = true;
        lionRig.root.position.set(0, airborneAlt, 0);
        lionRig.root.scale.setScalar(MOUNT_SCALE);
        activeRiderClip = '';
        playRiderClip(ANIM_TO_RIDER_CLIP[mode], false);
      }
    };

    // Pre-seed heroic wing spread frame immediately
    updateWingedLionAnimation(lionRig, 'Idle_Spread', 0.016);
    if (!isSoftwareGl) {
      renderer.compile(scene, camera);
    }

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
        if (show) ensureRiderLoaded();
        if (riderRoot) riderRoot.visible = show;
      },
      setFlightDemo: (on) => {
        flightDemo = on;
        controls.enabled = !on;
        if (on) {
          demoYaw = 0;
          demoPitch = 0;
          applyAnimMode('Fly_Forward');
          setStatusNote('Зажмите ПКМ и ведите мышь: вверх/вниз/влево/вправо!');
        } else {
          demoTurnRate = 0;
          demoPitch = 0;
          lionRig.root.rotation.y = 0;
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
        currentAnim === 'Fly_Hover' ||
        currentAnim === 'Fly_Forward' ||
        currentAnim === 'Fly_Glide' ||
        currentAnim === 'Takeoff';
      const targetAlt =
        currentAnim === 'Takeoff' ? 1.05 : isAirMode ? 1.35 : 0.0;
      airborneAlt = THREE.MathUtils.lerp(airborneAlt, targetAlt, Math.min(1, dt * 4.5));

      if (flightDemo) {
        demoTurnRate = THREE.MathUtils.lerp(demoTurnRate, 0, Math.min(1, dt * 5.0));
        lionRig.root.rotation.y = demoYaw;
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
        const pose = evaluatePortalSequence(
          currentAnim === 'Summon' ? 'summon' : 'dismiss',
          portalTimer,
          lionRig.seatLiftY,
          PORTAL_SIDE_OFFSET
        );
        portal.group.position.set(PORTAL_SIDE_OFFSET, 0, 0);
        portal.setState(pose.portalOpen, elapsed, 0xfbbf24);

        lionRig.root.visible = pose.mountVisible;
        lionRig.root.position.set(pose.mountOffsetX, pose.mountOffsetY, 0);
        lionRig.root.scale.set(MOUNT_SCALE, MOUNT_SCALE * pose.mountScaleY, MOUNT_SCALE);
        updateWingedLionAnimation(lionRig, currentAnim, dt, {
          summonWingSpread: pose.mountSpreadWings,
        });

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

        shadowMesh.position.set(PORTAL_SIDE_OFFSET, 0.002, 0.05);
        shadowMat.opacity = pose.mountVisible ? 0.45 : 0.16;

        if (pose.done) {
          portalTimer = 0;
          if (currentAnim === 'Summon') playRiderClip('Idle_Weapon', false);
          else playRiderClip('Dismount', true);
        }
      } else {
        portal.setState(0, elapsed);
        lionRig.root.visible = true;
        lionRig.root.position.set(0, airborneAlt, 0);
        lionRig.root.scale.setScalar(MOUNT_SCALE);

        updateWingedLionAnimation(lionRig, currentAnim, dt, {
          turnRate: flightDemo ? demoTurnRate : 0,
          pitchInput: flightDemo ? demoPitch : 0,
        });

        if (riderRoot) {
          riderRoot.visible = currentShowRider;
          const totalLift = airborneAlt + lionRig.seatLiftY + lionRig.riderBobY;
          riderRoot.position.set(0, totalLift, 0);
          riderRoot.rotation.set(
            lionRig.riderPitchX * 0.65,
            flightDemo ? demoYaw : 0,
            lionRig.riderRollZ * 0.65
          );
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
      window.removeEventListener('pointermove', onPtrMove);
      window.removeEventListener('pointerup', onPtrUp);
      renderer.domElement.removeEventListener('contextmenu', onCtx);
      controls.dispose();
      portal.dispose();
      disposeWingedLionRig(lionRig);
      envTex.dispose();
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

  const handleAnim = (a: WingedLionAnimMode) => {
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
    if (next) setActiveAnim('Fly_Forward');
    apiRef.current?.setFlightDemo(next);
  };

  const handleDownloadGlb = async () => {
    if (exportingGlb) return;
    setExportingGlb(true);
    setStatusNote('Подготовка файла Winged_Lion.glb...');
    try {
      const { exportWingedLionGlb } = await import('./scene/exportWingedLion');
      const bytes = await exportWingedLionGlb(activeAnim);
      const mb = (bytes / (1024 * 1024)).toFixed(2);
      setStatusNote(`Файл Winged_Lion.glb скачан (${mb} МБ)`);
    } catch {
      setStatusNote('Не удалось экспортировать .GLB — попробуйте ещё раз');
    } finally {
      setExportingGlb(false);
    }
  };

  return (
    <div className="relative h-screen w-screen overflow-hidden bg-[#283242] text-stone-100 select-none">
      <div ref={mountRef} className="absolute inset-0 h-full w-full" />

      {/* Minimal top-left title */}
      <div className="pointer-events-none absolute top-3 left-3 max-w-[60vw]">
        <div className="rounded-xl border border-amber-400/25 bg-[#111722]/90 px-3.5 py-2 shadow-xl">
          <div className="text-sm font-semibold tracking-wide text-amber-300">
            Крылатый лев (отдельная 3D-модель)
          </div>
          <div className="text-[11px] text-stone-300">{statusNote}</div>
        </div>
      </div>

      {/* Top-right navigation */}
      <div className="absolute top-3 right-3 flex flex-wrap items-center justify-end gap-1.5">
        <button
          type="button"
          onClick={handleDownloadGlb}
          disabled={exportingGlb}
          className="flex items-center gap-1 rounded-lg border border-emerald-400/45 bg-emerald-500/20 px-2.5 py-1.5 text-xs font-semibold text-emerald-200 hover:bg-emerald-500/30 disabled:opacity-60 cursor-pointer"
        >
          <Download className="h-3.5 w-3.5" />
          {exportingGlb ? 'Экспорт...' : 'Скачать .GLB'}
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

      {/* Collapsible bottom dock */}
      <div className="pointer-events-none absolute bottom-3 left-1/2 -translate-x-1/2 flex flex-col items-center w-[min(980px,96vw)]">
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
            {/* Row 1: Ground / Air / Portal animations */}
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

            {/* Row 2: Camera presets + Rider + Mouse Flight Demo */}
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

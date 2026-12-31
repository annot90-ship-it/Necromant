import React, { useEffect, useRef, useState } from 'react';
import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import { GLTFLoader } from 'three/examples/jsm/loaders/GLTFLoader.js';
import { RoomEnvironment } from 'three/examples/jsm/environments/RoomEnvironment.js';
import {
  ChevronDown,
  ChevronUp,
  Gamepad2,
  Pause,
  Play,
  RotateCcw,
  Sparkles,
  Wind,
} from 'lucide-react';
import { detectMobileDevice, detectSoftwareGl } from './scene/wingedLionBuilder';

type PresetId = 'full' | 'front' | 'rapier' | 'stirrups' | 'reins' | 'head34';

interface CameraPreset {
  id: PresetId;
  label: string;
  pos: [number, number, number];
  target: [number, number, number];
}

const CAMERA_PRESETS: CameraPreset[] = [
  { id: 'full', label: 'Весь всадник', pos: [5.4, 2.55, 4.6], target: [0.0, 1.55, 0.55] },
  { id: 'front', label: 'Спереди', pos: [0.25, 2.05, 6.2], target: [0.0, 1.62, 0.45] },
  { id: 'rapier', label: 'Рапира и хват', pos: [-2.65, 2.25, 2.95], target: [-0.35, 2.12, 1.35] },
  { id: 'stirrups', label: 'Стремена', pos: [1.95, 1.38, 0.95], target: [0.42, 1.32, 0.12] },
  { id: 'reins', label: 'Поводья', pos: [2.05, 2.28, 1.75], target: [0.0, 2.08, 0.35] },
  { id: 'head34', label: 'Голова 3/4', pos: [1.85, 2.65, 2.55], target: [0.0, 2.38, 0.25] },
];

const ANIM_ORDER = [
  'Idle',
  'Walk',
  'Trot',
  'Gallop',
  'Jump',
  'Attack_Thrust',
  'Attack_Charge',
  'Hit',
  'Death',
  'Summon',
  'Dismiss',
] as const;

const ANIM_LABELS: Record<string, string> = {
  Idle: 'Покой',
  Walk: 'Шаг',
  Trot: 'Рысь',
  Gallop: 'Галоп',
  Jump: 'Прыжок',
  Attack_Thrust: 'Выпад рапирой',
  Attack_Charge: 'Таран копьём',
  Hit: 'Урон',
  Death: 'Смерть (на бок)',
  Summon: 'Призыв',
  Dismiss: 'Отзыв',
};

const LOOP_ONCE_CLIPS = new Set(['Death', 'Summon', 'Dismiss']);
const COMBAT_CLIPS = new Set(['Attack_Thrust', 'Attack_Charge', 'Hit', 'Death']);
const SPEEDS = [0.5, 1, 1.5] as const;

const _targetPos = new THREE.Vector3();
const _targetLook = new THREE.Vector3();

function createRadialShadowTexture(): THREE.CanvasTexture {
  const size = 256;
  const canvas = document.createElement('canvas');
  canvas.width = size;
  canvas.height = size;
  const ctx = canvas.getContext('2d')!;
  const grad = ctx.createRadialGradient(
    size / 2,
    size / 2,
    size * 0.06,
    size / 2,
    size / 2,
    size * 0.5
  );
  grad.addColorStop(0, 'rgba(0, 0, 0, 0.58)');
  grad.addColorStop(0.55, 'rgba(0, 0, 0, 0.24)');
  grad.addColorStop(1, 'rgba(0, 0, 0, 0)');
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, size, size);
  const tex = new THREE.CanvasTexture(canvas);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

interface CavalryPreviewProps {
  onOpenGriffon?: () => void;
  onOpenHorses?: () => void;
  onOpenGame?: () => void;
}

export const CavalryPreview: React.FC<CavalryPreviewProps> = ({
  onOpenGriffon,
  onOpenHorses,
  onOpenGame,
}) => {
  const mountRef = useRef<HTMLDivElement | null>(null);
  const [activePreset, setActivePreset] = useState<PresetId>('full');
  const [animations, setAnimations] = useState<string[]>([]);
  const [activeAnim, setActiveAnim] = useState<string>('Idle');
  const [paused, setPaused] = useState(false);
  const [speed, setSpeed] = useState<number>(1);
  const [loading, setLoading] = useState(true);
  const [errorMsg, setErrorMsg] = useState<string | null>(null);
  const [dockOpen, setDockOpen] = useState(true);
  const [metaStats, setMetaStats] = useState<{ meshes: number; joints: number; anims: number }>({
    meshes: 0,
    joints: 0,
    anims: 0,
  });

  const apiRef = useRef<{
    playAnim: (name: string) => void;
    setPreset: (id: PresetId) => void;
    setPaused: (p: boolean) => void;
    setSpeed: (s: number) => void;
    replay: () => void;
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
    renderer.toneMappingExposure = 1.42;
    renderer.shadowMap.enabled = !isSoftwareGl && !isMobile;
    renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    container.appendChild(renderer.domElement);

    const onContextLost = (e: Event) => {
      e.preventDefault();
      setErrorMsg('Контекст WebGL потерян. Обновите страницу или перейдите в лёгкий режим.');
    };
    renderer.domElement.addEventListener('webglcontextlost', onContextLost);

    const scene = new THREE.Scene();
    const bgHex = 0x1c222e;
    scene.background = new THREE.Color(bgHex);
    scene.fog = new THREE.Fog(bgHex, 13, 34);

    if (!isSoftwareGl && !isMobile) {
      const pmrem = new THREE.PMREMGenerator(renderer);
      const envTex = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
      scene.environment = envTex;
      pmrem.dispose();
    }

    const camera = new THREE.PerspectiveCamera(36, width / height, 0.05, 70);
    camera.position.set(...CAMERA_PRESETS[0].pos);

    const controls = new OrbitControls(camera, renderer.domElement);
    controls.target.set(...CAMERA_PRESETS[0].target);
    controls.enableDamping = !isSoftwareGl;
    controls.dampingFactor = 0.07;
    controls.minDistance = 0.9;
    controls.maxDistance = 16;
    controls.maxPolarAngle = Math.PI * 0.495;
    controls.update();

    // Warm key + cool hemisphere + crisp steel rim light
    const hemi = new THREE.HemisphereLight(0xd2e4ff, 0x342f2d, 1.25);
    scene.add(hemi);

    const key = new THREE.DirectionalLight(0xfff0d8, 2.75);
    key.position.set(4.8, 7.6, 5.4);
    if (!isSoftwareGl && !isMobile) {
      key.castShadow = true;
      key.shadow.mapSize.set(1024, 1024);
      key.shadow.camera.near = 1;
      key.shadow.camera.far = 24;
      key.shadow.camera.left = -5;
      key.shadow.camera.right = 5;
      key.shadow.camera.top = 4.6;
      key.shadow.camera.bottom = -1.5;
      key.shadow.bias = -0.0004;
      key.shadow.normalBias = 0.02;
    }
    scene.add(key);

    const fill = new THREE.DirectionalLight(0x9ec6ff, 1.45);
    fill.position.set(-5.8, 3.4, 2.6);
    scene.add(fill);

    const rim = new THREE.DirectionalLight(0x88d8ff, 1.85);
    rim.position.set(-2.4, 4.4, -6.2);
    scene.add(rim);

    // Ground stage
    const floorGeo = new THREE.CircleGeometry(18, 64);
    const floorMat = new THREE.MeshStandardMaterial({
      color: 0x262c38,
      roughness: 0.9,
      metalness: 0.04,
    });
    const floor = new THREE.Mesh(floorGeo, floorMat);
    floor.rotation.x = -Math.PI / 2;
    floor.position.y = -0.004;
    floor.receiveShadow = !isSoftwareGl;
    scene.add(floor);

    const grid = new THREE.GridHelper(14, 28, 0x4c5870, 0x333b4b);
    grid.position.y = -0.001;
    const gridMats = Array.isArray(grid.material) ? grid.material : [grid.material];
    gridMats.forEach((m) => {
      m.transparent = true;
      m.opacity = 0.45;
      m.depthWrite = false;
    });
    scene.add(grid);

    const shadowTex = createRadialShadowTexture();
    const shadowGeo = new THREE.PlaneGeometry(3.2, 4.8);
    const shadowMat = new THREE.MeshBasicMaterial({
      map: shadowTex,
      transparent: true,
      depthWrite: false,
      opacity: 0.65,
    });
    const shadowMesh = new THREE.Mesh(shadowGeo, shadowMat);
    shadowMesh.rotation.x = -Math.PI / 2;
    shadowMesh.position.set(0, 0.001, 0.35);
    scene.add(shadowMesh);

    let disposed = false;
    let mixer: THREE.AnimationMixer | null = null;
    const actions = new Map<string, THREE.AnimationAction>();
    const riftObjects: THREE.Object3D[] = [];
    let currentAction: THREE.AnimationAction | null = null;
    let currentAnimName = 'Idle';
    let isPaused = false;
    let timeScale = 1;

    let cameraTransitionActive = false;
    _targetPos.copy(camera.position);
    _targetLook.copy(controls.target);

    controls.addEventListener('start', () => {
      cameraTransitionActive = false;
    });

    const playAnim = (name: string) => {
      const next = actions.get(name);
      if (!next) return;
      currentAnimName = name;
      const showRift = name === 'Summon' || name === 'Dismiss';
      riftObjects.forEach((obj) => {
        obj.visible = showRift;
      });
      actions.forEach((act, nm) => {
        if (nm !== name) act.stop();
      });
      next.reset();
      next.time = 0;
      next.timeScale = isPaused ? 0 : timeScale;
      next.play();
      currentAction = next;
    };

    const loader = new GLTFLoader();
    loader.load(
      '/models/Skeleton_Cavalry_Rapier.glb',
      (gltf) => {
        if (disposed) return;
        const root = gltf.scene;
        let meshCount = 0;
        let maxJoints = 0;

        root.traverse((obj) => {
          if (obj.name && obj.name.toLowerCase().includes('summonrift')) {
            obj.visible = false;
            riftObjects.push(obj);
          }
          if ((obj as THREE.Mesh).isMesh) {
            meshCount++;
            const mesh = obj as THREE.Mesh;
            mesh.castShadow = !isSoftwareGl;
            mesh.receiveShadow = !isSoftwareGl;
            if ((mesh as THREE.SkinnedMesh).isSkinnedMesh) {
              const sk = mesh as THREE.SkinnedMesh;
              if (sk.skeleton && sk.skeleton.bones.length > maxJoints) {
                maxJoints = sk.skeleton.bones.length;
              }
            }
            const mats = Array.isArray(mesh.material) ? mesh.material : [mesh.material];
            mats.forEach((m) => {
              if (m instanceof THREE.MeshStandardMaterial) {
                if (m.name === 'palette') {
                  m.roughness = 0.68;
                  m.envMapIntensity = 0.95;
                  if (m.map) {
                    m.map.magFilter = THREE.NearestFilter;
                    m.map.minFilter = THREE.NearestFilter;
                    m.map.generateMipmaps = false;
                    m.map.needsUpdate = true;
                  }
                } else if (m.name === 'metal') {
                  m.metalness = 0.9;
                  m.roughness = 0.28;
                  m.envMapIntensity = 1.65;
                } else if (m.name === 'soul_fire') {
                  m.color = new THREE.Color(0x66e0ff);
                  m.emissive = new THREE.Color(0x1ea8ff);
                  m.emissiveIntensity = 1.85;
                  m.transparent = true;
                  m.opacity = 0.94;
                } else if (m.name === 'rapier_soul_steel') {
                  m.metalness = 0.95;
                  m.roughness = 0.16;
                  m.envMapIntensity = 2.0;
                } else if (m.name === 'rapier_dark_gold') {
                  m.metalness = 0.92;
                  m.roughness = 0.24;
                  m.envMapIntensity = 1.85;
                } else if (m.name === 'rapier_leather_grip') {
                  m.metalness = 0.05;
                  m.roughness = 0.72;
                } else if (m.name === 'rapier_soul_glow') {
                  m.emissive = new THREE.Color(0x2ad8ff);
                  m.emissiveIntensity = 2.1;
                } else if (m.name === 'rapier_pennant_blue') {
                  m.side = THREE.DoubleSide;
                  m.roughness = 0.85;
                  m.metalness = 0.02;
                }
                m.needsUpdate = true;
              }
            });
          }
        });

        scene.add(root);
        mixer = new THREE.AnimationMixer(root);
        const clipNames: string[] = [];

        gltf.animations.forEach((clip) => {
          clipNames.push(clip.name);
          const act = mixer!.clipAction(clip);
          if (LOOP_ONCE_CLIPS.has(clip.name)) {
            act.setLoop(THREE.LoopOnce, 1);
            act.clampWhenFinished = true;
          } else {
            act.setLoop(THREE.LoopRepeat, Infinity);
          }
          actions.set(clip.name, act);
        });

        const sorted = [...ANIM_ORDER.filter((n) => clipNames.includes(n))];
        clipNames.forEach((n) => {
          if (!sorted.includes(n as (typeof ANIM_ORDER)[number])) {
            sorted.push(n as (typeof ANIM_ORDER)[number]);
          }
        });

        setMetaStats({ meshes: meshCount, joints: maxJoints, anims: clipNames.length });
        setAnimations(sorted);
        playAnim('Idle');
        if (!isSoftwareGl) {
          renderer.compile(scene, camera);
        }
        setLoading(false);
      },
      undefined,
      (err) => {
        if (disposed) return;
        const msg = err instanceof Error ? err.message : String(err);
        setErrorMsg(`Не удалось загрузить модель: ${msg}`);
        setLoading(false);
      }
    );

    apiRef.current = {
      playAnim: (name) => playAnim(name),
      setPreset: (id) => {
        const p = CAMERA_PRESETS.find((x) => x.id === id) ?? CAMERA_PRESETS[0];
        _targetPos.set(...p.pos);
        _targetLook.set(...p.target);
        cameraTransitionActive = true;
      },
      setPaused: (p) => {
        isPaused = p;
        if (currentAction) {
          currentAction.timeScale = p ? 0 : timeScale;
        }
      },
      setSpeed: (s) => {
        timeScale = s;
        if (currentAction && !isPaused) {
          currentAction.timeScale = s;
        }
      },
      replay: () => playAnim(currentAnimName),
      resetView: () => {
        const p = CAMERA_PRESETS[0];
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

    function tick() {
      if (disposed) return;
      const dt = Math.min(clock.getDelta(), 0.05);

      if (mixer) {
        mixer.update(dt);
      }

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

    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === 'h' || e.key === 'H' || e.key === 'р' || e.key === 'Р') {
        setDockOpen((v) => !v);
      }
    };
    window.addEventListener('keydown', onKeyDown);

    return () => {
      disposed = true;
      cancelAnimationFrame(frameId);
      clearTimeout(frameId);
      window.removeEventListener('resize', onResize);
      window.removeEventListener('keydown', onKeyDown);
      renderer.domElement.removeEventListener('webglcontextlost', onContextLost);
      controls.dispose();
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

  const handleAnim = (name: string) => {
    setActiveAnim(name);
    setPaused(false);
    apiRef.current?.setPaused(false);
    apiRef.current?.playAnim(name);
  };

  const handlePreset = (id: PresetId) => {
    setActivePreset(id);
    apiRef.current?.setPreset(id);
  };

  const handleTogglePause = () => {
    const next = !paused;
    setPaused(next);
    apiRef.current?.setPaused(next);
  };

  const handleSpeed = (s: number) => {
    setSpeed(s);
    apiRef.current?.setSpeed(s);
  };

  return (
    <div className="relative h-screen w-screen overflow-hidden bg-[#1c222e] text-stone-100 select-none">
      <div ref={mountRef} className="absolute inset-0 h-full w-full" />

      {/* Top-left compact title badge */}
      <div className="pointer-events-none absolute top-4 left-4">
        <div className="rounded-xl border border-white/10 bg-[#121620]/90 px-4 py-2.5 shadow-xl">
          <div className="text-sm font-semibold tracking-wide text-stone-100">
            Скелет-всадник с длинной рапирой
          </div>
          <div className="text-[11px] text-stone-400">
            Skeleton_Cavalry_Rapier.glb • единый скелет ({metaStats.joints || 81} костей,{' '}
            {metaStats.meshes || 11} мешей, {metaStats.anims || 11} анимаций)
          </div>
        </div>
      </div>

      {/* Top-right compact switcher */}
      <div className="absolute top-4 right-4 flex items-center gap-2">
        <button
          type="button"
          onClick={() => {
            setActivePreset('full');
            apiRef.current?.resetView();
          }}
          className="flex items-center gap-1.5 rounded-lg border border-white/10 bg-[#121620]/90 px-3 py-2 text-xs text-stone-200 hover:bg-[#1e2433] cursor-pointer"
        >
          <RotateCcw className="h-3.5 w-3.5" />
          Сброс
        </button>
        {onOpenGriffon && (
          <button
            type="button"
            onClick={onOpenGriffon}
            className="flex items-center gap-1.5 rounded-lg border border-amber-400/35 bg-[#121620]/90 px-3 py-2 text-xs text-amber-200 hover:bg-amber-500/20 cursor-pointer"
          >
            <Wind className="h-3.5 w-3.5" />
            Грифон
          </button>
        )}
        {onOpenHorses && (
          <button
            type="button"
            onClick={onOpenHorses}
            className="flex items-center gap-1.5 rounded-lg border border-sky-400/30 bg-[#121620]/90 px-3 py-2 text-xs text-sky-300 hover:bg-sky-500/20 cursor-pointer"
          >
            <Sparkles className="h-3.5 w-3.5" />
            Сравнение коней
          </button>
        )}
        {onOpenGame && (
          <button
            type="button"
            onClick={onOpenGame}
            className="flex items-center gap-1.5 rounded-lg border border-amber-400/30 bg-[#121620]/90 px-3 py-2 text-xs text-amber-300 hover:bg-amber-500/20 cursor-pointer"
          >
            <Gamepad2 className="h-3.5 w-3.5" />
            К арене
          </button>
        )}
      </div>

      {loading && (
        <div className="pointer-events-none absolute inset-0 flex items-center justify-center bg-[#1c222e]/80">
          <div className="rounded-xl border border-white/10 bg-[#121620] px-5 py-3 text-sm text-stone-200 shadow-2xl">
            Загрузка объединённой модели всадника…
          </div>
        </div>
      )}

      {errorMsg && (
        <div className="absolute inset-0 flex items-center justify-center bg-[#1c222e]/90 p-6">
          <div className="max-w-md rounded-xl border border-red-500/50 bg-[#121620] px-5 py-4 text-sm text-red-300 shadow-2xl">
            {errorMsg}
          </div>
        </div>
      )}

      {/* Collapsible unified bottom dock */}
      <div className="pointer-events-none absolute bottom-4 left-1/2 -translate-x-1/2 flex flex-col items-center w-[min(980px,96vw)]">
        <button
          type="button"
          onClick={() => setDockOpen((v) => !v)}
          className="pointer-events-auto mb-1.5 flex items-center gap-1.5 rounded-t-lg rounded-b-sm border border-white/10 bg-[#121620]/92 px-3 py-1 text-[11px] text-stone-300 hover:text-white cursor-pointer"
        >
          {dockOpen ? <ChevronDown className="h-3.5 w-3.5" /> : <ChevronUp className="h-3.5 w-3.5" />}
          {dockOpen ? 'Скрыть панель' : 'Показать панель'}
        </button>

        {dockOpen && (
          <div className="pointer-events-auto w-full rounded-2xl border border-white/10 bg-[#121620]/95 px-3.5 py-2.5 shadow-2xl flex flex-col gap-2">
            {/* Row 1: All 12 animations */}
            <div className="flex flex-wrap items-center gap-1">
              {animations.map((name) => {
                const isActive = activeAnim === name;
                const isCombat = COMBAT_CLIPS.has(name);
                return (
                  <button
                    key={name}
                    type="button"
                    onClick={() => handleAnim(name)}
                    className={`rounded-md px-2.5 py-1.5 text-xs transition cursor-pointer ${
                      isActive
                        ? isCombat
                          ? 'bg-rose-500 text-white font-semibold'
                          : 'bg-sky-400 text-slate-950 font-semibold'
                        : isCombat
                          ? 'bg-rose-500/12 text-rose-200 hover:bg-rose-500/25'
                          : 'bg-white/5 text-stone-300 hover:bg-white/10 hover:text-white'
                    }`}
                  >
                    {ANIM_LABELS[name] ?? name}
                  </button>
                );
              })}
            </div>

            {/* Row 2: Camera presets + Playback controls */}
            <div className="flex flex-wrap items-center justify-between gap-2 border-t border-white/10 pt-2">
              <div className="flex flex-wrap items-center gap-1">
                {CAMERA_PRESETS.map((p) => (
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

              <div className="flex items-center gap-1.5">
                <button
                  type="button"
                  onClick={handleTogglePause}
                  className="flex items-center gap-1 rounded-md bg-white/8 px-2.5 py-1 text-xs text-stone-200 hover:bg-white/15 cursor-pointer"
                >
                  {paused ? <Play className="h-3.5 w-3.5" /> : <Pause className="h-3.5 w-3.5" />}
                  {paused ? 'Пуск' : 'Пауза'}
                </button>
                <button
                  type="button"
                  onClick={() => {
                    setPaused(false);
                    apiRef.current?.setPaused(false);
                    apiRef.current?.replay();
                  }}
                  className="rounded-md bg-white/8 px-2 py-1 text-xs text-stone-200 hover:bg-white/15 cursor-pointer"
                >
                  Повтор
                </button>
                <div className="flex items-center gap-0.5 rounded-md bg-white/5 p-0.5">
                  {SPEEDS.map((s) => (
                    <button
                      key={s}
                      type="button"
                      onClick={() => handleSpeed(s)}
                      className={`rounded px-2 py-0.5 text-[11px] transition cursor-pointer ${
                        speed === s
                          ? 'bg-emerald-400 text-slate-950 font-semibold'
                          : 'text-stone-300 hover:text-white'
                      }`}
                    >
                      {s}×
                    </button>
                  ))}
                </div>
              </div>
            </div>
          </div>
        )}
      </div>
    </div>
  );
};

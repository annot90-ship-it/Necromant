import * as THREE from 'three';

/**
 * Положение крепления крыла в локальных координатах Torso:
 * точно по середине седла (RiderSeat.z = 0.02), прямо у боковой кожаной скобы (|x| ≈ 0.305).
 */
export const WING_MOUNT_OFFSET_X = 0.305;
export const WING_MOUNT_OFFSET_Y = 0.315;
export const WING_MOUNT_OFFSET_Z = 0.02;

export type WingSide = 1 | -1;

interface FeatherUnit {
  pivot: THREE.Object3D;
  /** Базовый разворот пера (развёрнутое крыло). */
  baseYaw: number;
  basePitch: number;
  baseRoll: number;
  /** Дополнительный сгиб пера вдоль маховой оси при складывании (чтобы перья не резали спину льва). */
  foldYaw: number;
  /** Позиция вдоль размаха [0..1] для фазовой волны и прогиба. */
  spanT: number;
  /** Группа пера для живой аэродинамики. */
  tier: 'primary' | 'secondary' | 'median' | 'lesser' | 'alula';
  side: WingSide;
}

interface WingSideRig {
  side: WingSide;
  shoulder: THREE.Object3D;
  elbow: THREE.Object3D;
  wrist: THREE.Object3D;
  rootGroup: THREE.Group;
  feathers: FeatherUnit[];
}

export interface WingedLionWingController {
  left: WingSideRig;
  right: WingSideRig;
  /** Сглаженное состояние складывания [0 = полностью раскрыто, 1 = сложено]. */
  foldBlend: number;
  /** Текущая фаза маха. */
  flapPhase: number;
  /** Текущая фаза бега/дыхания. */
  cyclePhase: number;
  /** Сглаженные углы плеча/локтя/кисти для плавных переходов. */
  shYaw: number;
  shFlap: number;
  shPitch: number;
  elYaw: number;
  elFlap: number;
  elPitch: number;
  wrYaw: number;
  wrFlap: number;
  wrPitch: number;
  dispose: () => void;
}

interface SharedWingAssets {
  lesserTex: THREE.CanvasTexture;
  medianTex: THREE.CanvasTexture;
  secondaryTex: THREE.CanvasTexture;
  primaryTex: THREE.CanvasTexture;
  armMat: THREE.MeshStandardMaterial;
  leatherMat: THREE.MeshStandardMaterial;
  goldMat: THREE.MeshStandardMaterial;
  lesserMat: THREE.MeshStandardMaterial;
  medianMat: THREE.MeshStandardMaterial;
  secondaryMat: THREE.MeshStandardMaterial;
  primaryMat: THREE.MeshStandardMaterial;
  primaryBladeGeo: THREE.BufferGeometry;
  secondaryBladeGeo: THREE.BufferGeometry;
  covertBladeGeo: THREE.BufferGeometry;
  lesserBladeGeo: THREE.BufferGeometry;
  alulaBladeGeo: THREE.BufferGeometry;
}

let cachedAssets: SharedWingAssets | null = null;

function seededRand(seed: number): () => number {
  let s = seed >>> 0;
  return () => {
    s = (s * 1664525 + 1013904223) >>> 0;
    return s / 4294967296;
  };
}

/**
 * Создаёт чёткую альфа-карту орлиного пера в стиле крыльев грифонов из WoW:
 * чистый силуэт, выразительный стержень (рахиз), золотисто-бронзовая кайма и богатая фактура.
 * Ось U: 0 (основание у кости) -> 1 (кончик).
 * Ось V: 0 (передняя кромка) -> 1 (задняя кромка).
 */
function createWowFeatherTexture(
  tier: 'lesser' | 'median' | 'secondary' | 'primary'
): THREE.CanvasTexture {
  const w = 256;
  const h = 112;
  const canvas = document.createElement('canvas');
  canvas.width = w;
  canvas.height = h;
  const ctx = canvas.getContext('2d')!;
  const rand = seededRand(
    tier === 'lesser' ? 1103 : tier === 'median' ? 2207 : tier === 'secondary' ? 3313 : 4421
  );

  ctx.clearRect(0, 0, w, h);
  const midY = h * 0.46;

  const drawPath = () => {
    ctx.beginPath();
    ctx.moveTo(2, midY);
    if (tier === 'primary') {
      // Длинное хищное маховое перо с заострённым силуэтом и лёгкой выемкой на кончике
      ctx.bezierCurveTo(w * 0.14, h * 0.12, w * 0.56, h * 0.08, w * 0.90, h * 0.28);
      ctx.quadraticCurveTo(w * 0.99, h * 0.41, w * 0.98, h * 0.48);
      ctx.quadraticCurveTo(w * 0.93, h * 0.66, w * 0.72, h * 0.84);
      ctx.bezierCurveTo(w * 0.42, h * 0.96, w * 0.14, h * 0.86, 2, midY);
    } else if (tier === 'secondary') {
      // Широкое, слегка закруглённое вторичное перо крыла
      ctx.bezierCurveTo(w * 0.12, h * 0.08, w * 0.60, h * 0.06, w * 0.90, h * 0.24);
      ctx.quadraticCurveTo(w * 0.99, h * 0.48, w * 0.88, h * 0.78);
      ctx.bezierCurveTo(w * 0.56, h * 0.95, w * 0.15, h * 0.90, 2, midY);
    } else if (tier === 'median') {
      // Средние кроющие перья с выраженным гребнем
      ctx.bezierCurveTo(w * 0.14, h * 0.07, w * 0.62, h * 0.06, w * 0.88, h * 0.26);
      ctx.quadraticCurveTo(w * 0.98, h * 0.49, w * 0.85, h * 0.80);
      ctx.bezierCurveTo(w * 0.54, h * 0.95, w * 0.14, h * 0.91, 2, midY);
    } else {
      // Малые верхние золотисто-бронзовые кроющие
      ctx.bezierCurveTo(w * 0.16, h * 0.08, w * 0.62, h * 0.08, w * 0.86, h * 0.30);
      ctx.quadraticCurveTo(w * 0.97, h * 0.49, w * 0.84, h * 0.79);
      ctx.bezierCurveTo(w * 0.56, h * 0.94, w * 0.16, h * 0.90, 2, midY);
    }
    ctx.closePath();
  };

  ctx.save();
  drawPath();
  ctx.clip();

  const grad = ctx.createLinearGradient(0, 0, w, 0);
  if (tier === 'lesser') {
    grad.addColorStop(0.0, '#e3a858');
    grad.addColorStop(0.55, '#bd7b33');
    grad.addColorStop(0.88, '#8a4c1c');
    grad.addColorStop(1.0, '#623110');
  } else if (tier === 'median') {
    grad.addColorStop(0.0, '#d08d3e');
    grad.addColorStop(0.45, '#9d5a24');
    grad.addColorStop(0.82, '#623314');
    grad.addColorStop(1.0, '#3e1d0a');
  } else if (tier === 'secondary') {
    grad.addColorStop(0.0, '#7c4c29');
    grad.addColorStop(0.32, '#58341c');
    grad.addColorStop(0.75, '#3b2112');
    grad.addColorStop(1.0, '#221208');
  } else {
    grad.addColorStop(0.0, '#6b4225');
    grad.addColorStop(0.28, '#4a2b17');
    grad.addColorStop(0.70, '#2d180d');
    grad.addColorStop(1.0, '#180c06');
  }
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, w, h);

  // Чёткий контрастный ободок по краям для читаемости в динамике (как в WoW)
  const rimGrad = ctx.createLinearGradient(0, 0, 0, h);
  rimGrad.addColorStop(
    0.0,
    tier === 'primary' || tier === 'secondary'
      ? 'rgba(196, 138, 82, 0.34)'
      : 'rgba(255, 224, 162, 0.36)'
  );
  rimGrad.addColorStop(0.42, 'rgba(0,0,0,0)');
  rimGrad.addColorStop(1.0, 'rgba(14, 7, 3, 0.48)');
  ctx.fillStyle = rimGrad;
  ctx.fillRect(0, 0, w, h);

  // Золотисто-кремовая тонкая кайма на кончиках средних и вторичных перьев
  if (tier === 'lesser' || tier === 'median') {
    const tipHighlight = ctx.createRadialGradient(w * 0.84, midY, 4, w * 0.82, midY, 46);
    tipHighlight.addColorStop(0, 'rgba(255, 214, 140, 0.22)');
    tipHighlight.addColorStop(1, 'rgba(255, 214, 140, 0)');
    ctx.fillStyle = tipHighlight;
    ctx.fillRect(0, 0, w, h);
  } else {
    // Лёгкий тёплый блик вдоль переднего опахала маховых перьев
    const vaneGlow = ctx.createLinearGradient(w * 0.1, h * 0.08, w * 0.9, h * 0.45);
    vaneGlow.addColorStop(0, 'rgba(168, 114, 68, 0.18)');
    vaneGlow.addColorStop(1, 'rgba(84, 52, 28, 0)');
    ctx.fillStyle = vaneGlow;
    ctx.fillRect(0, 0, w, h * 0.52);
  }

  // Диагональные бородки пера
  ctx.lineCap = 'round';
  for (let x = 6; x < w - 8; x += 2.8) {
    const light = rand() > 0.46;
    ctx.strokeStyle =
      tier === 'primary' || tier === 'secondary'
        ? light
          ? 'rgba(145, 98, 60, 0.22)'
          : 'rgba(16, 8, 4, 0.34)'
        : light
          ? 'rgba(255, 218, 152, 0.24)'
          : 'rgba(58, 28, 8, 0.26)';
    ctx.lineWidth = 1.0;
    ctx.beginPath();
    ctx.moveTo(x, midY);
    ctx.lineTo(x + 12, 4);
    ctx.moveTo(x, midY);
    ctx.lineTo(x + 12, h - 4);
    ctx.stroke();
  }

  // Небольшие природные просечки у самого кончика махового пера (характерно для грифонов)
  if (tier === 'primary' || tier === 'secondary') {
    ctx.strokeStyle = 'rgba(12, 6, 3, 0.42)';
    ctx.lineWidth = 1.4;
    for (let i = 0; i < 3; i++) {
      const sx = w * (0.42 + i * 0.18);
      ctx.beginPath();
      ctx.moveTo(sx, midY + 4);
      ctx.lineTo(sx + 16, h * 0.90);
      ctx.stroke();
    }
  }

  // Центральный стержень (рахиз)
  ctx.beginPath();
  ctx.moveTo(0, midY);
  ctx.quadraticCurveTo(w * 0.55, midY - 2, w - 8, midY + 1);
  ctx.strokeStyle =
    tier === 'primary' || tier === 'secondary'
      ? 'rgba(170, 126, 82, 0.72)'
      : 'rgba(248, 214, 154, 0.72)';
  ctx.lineWidth = tier === 'primary' ? 2.8 : 2.3;
  ctx.stroke();

  ctx.restore();

  const tex = new THREE.CanvasTexture(canvas);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = 4;
  tex.needsUpdate = true;
  return tex;
}

/**
 * Создаёт ТОНКУЮ изогнутую пластину пера длиной 1 вдоль -Z (от z=0 у основания до z=-1 у кончика)
 * и шириной `width` вдоль X. Небольшой естественный прогиб (camber) без лишней толщины!
 */
function createThinFeatherGeometry(width: number, camber: number, tipLift: number): THREE.BufferGeometry {
  const segZ = 5;
  const segX = 2;
  const positions: number[] = [];
  const uvs: number[] = [];
  const indices: number[] = [];

  for (let iz = 0; iz <= segZ; iz++) {
    const t = iz / segZ; // 0 = корень, 1 = кончик
    const z = -t;
    const archY = Math.sin(t * Math.PI) * camber + t * t * tipLift;
    // Лёгкое сужение сетки на самом кончике и основании
    const wScale = 0.88 + 0.16 * Math.sin(t * Math.PI);
    for (let ix = 0; ix <= segX; ix++) {
      const s = ix / segX; // 0..1 поперёк пера
      const x = (s - 0.5) * width * wScale;
      const cupY = -Math.pow((s - 0.5) * 2, 2) * 0.008;
      positions.push(x, archY + cupY, z);
      uvs.push(t, 1 - s);
    }
  }

  const row = segX + 1;
  for (let iz = 0; iz < segZ; iz++) {
    for (let ix = 0; ix < segX; ix++) {
      const a = iz * row + ix;
      const b = a + 1;
      const c = a + row;
      const d = c + 1;
      indices.push(a, c, b, b, c, d);
    }
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geo.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

/**
 * Создаёт тонкую скульптурную переднюю кость/мышцу крыла (профиль эллипса, гораздо тоньше старого крыла).
 */
function createSleekWingArmGeometry(
  p0: THREE.Vector3,
  p1: THREE.Vector3,
  rx0: number,
  ry0: number,
  rx1: number,
  ry1: number,
  zBack0: number,
  zBack1: number
): THREE.BufferGeometry {
  const segLen = 6;
  const segRing = 10;
  const positions: number[] = [];
  const uvs: number[] = [];
  const indices: number[] = [];

  const dir = new THREE.Vector3().subVectors(p1, p0);
  for (let i = 0; i <= segLen; i++) {
    const t = i / segLen;
    const cx = THREE.MathUtils.lerp(p0.x, p1.x, t);
    const cy = THREE.MathUtils.lerp(p0.y, p1.y, t) + Math.sin(t * Math.PI) * 0.015;
    const cz = THREE.MathUtils.lerp(p0.z, p1.z, t);
    const ry = THREE.MathUtils.lerp(ry0, ry1, t);
    const zFront = THREE.MathUtils.lerp(rx0, rx1, t);
    const zBack = THREE.MathUtils.lerp(zBack0, zBack1, t);

    for (let j = 0; j <= segRing; j++) {
      const a = (j / segRing) * Math.PI * 2;
      const ca = Math.cos(a);
      const sa = Math.sin(a);
      // Тонкий аэродинамический профиль: округлый спереди (+Z), заострённый сзади (-Z)
      const localZ = ca >= 0 ? ca * zFront : ca * zBack;
      const localY = sa * ry * (ca >= 0 ? 1.0 : 0.72);
      positions.push(cx + (dir.x === 0 ? 0 : 0), cy + localY, cz + localZ);
      uvs.push(t, j / segRing);
    }
  }

  const ring = segRing + 1;
  for (let i = 0; i < segLen; i++) {
    for (let j = 0; j < segRing; j++) {
      const a = i * ring + j;
      const b = a + 1;
      const c = a + ring;
      const d = c + 1;
      indices.push(a, b, c, b, d, c);
    }
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geo.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

function getSharedWingAssets(): SharedWingAssets {
  if (cachedAssets) return cachedAssets;

  const lesserTex = createWowFeatherTexture('lesser');
  const medianTex = createWowFeatherTexture('median');
  const secondaryTex = createWowFeatherTexture('secondary');
  const primaryTex = createWowFeatherTexture('primary');

  const armMat = new THREE.MeshStandardMaterial({
    color: 0xc28640,
    roughness: 0.78,
    metalness: 0.04,
  });
  const leatherMat = new THREE.MeshStandardMaterial({
    color: 0x3b271e,
    roughness: 0.72,
    metalness: 0.08,
  });
  const goldMat = new THREE.MeshStandardMaterial({
    color: 0xd9a848,
    roughness: 0.34,
    metalness: 0.82,
  });

  const makeFeatherMat = (map: THREE.CanvasTexture, rough: number) =>
    new THREE.MeshStandardMaterial({
      map,
      alphaTest: 0.36,
      side: THREE.DoubleSide,
      depthWrite: true,
      roughness: rough,
      metalness: 0.06,
      envMapIntensity: 0.8,
    });

  cachedAssets = {
    lesserTex,
    medianTex,
    secondaryTex,
    primaryTex,
    armMat,
    leatherMat,
    goldMat,
    lesserMat: makeFeatherMat(lesserTex, 0.72),
    medianMat: makeFeatherMat(medianTex, 0.68),
    secondaryMat: makeFeatherMat(secondaryTex, 0.62),
    primaryMat: makeFeatherMat(primaryTex, 0.56),
    primaryBladeGeo: createThinFeatherGeometry(0.24, 0.025, 0.03),
    secondaryBladeGeo: createThinFeatherGeometry(0.27, 0.020, -0.015),
    covertBladeGeo: createThinFeatherGeometry(0.26, 0.016, -0.008),
    lesserBladeGeo: createThinFeatherGeometry(0.23, 0.012, -0.004),
    alulaBladeGeo: createThinFeatherGeometry(0.14, 0.014, 0.022),
  };
  return cachedAssets;
}

/**
 * Компактная кожано-латунная обойма крепления крыла прямо к боковой стороне седла
 * (без торчащих внутрь кубов и без толщины).
 */
function buildSaddleWingBracket(side: WingSide, assets: SharedWingAssets): THREE.Group {
  const g = new THREE.Group();
  g.name = side === 1 ? 'WingSaddleBracket.L' : 'WingSaddleBracket.R';

  // Изогнутая кожаная пластина-упор на боку седла
  const padGeo = new THREE.CylinderGeometry(0.088, 0.105, 0.055, 14);
  padGeo.rotateZ(Math.PI / 2);
  padGeo.scale(1, 0.76, 1.48);
  const pad = new THREE.Mesh(padGeo, assets.leatherMat);
  pad.position.set(-side * 0.012, -0.005, 0);
  g.add(pad);

  // Латунное кольцо-шарнир в центре крепления (как у грифонов WoW)
  const ringGeo = new THREE.TorusGeometry(0.068, 0.012, 8, 18);
  ringGeo.rotateY(Math.PI / 2);
  ringGeo.scale(1, 0.80, 1.28);
  const ring = new THREE.Mesh(ringGeo, assets.goldMat);
  ring.position.set(side * 0.012, -0.002, 0);
  g.add(ring);

  // Два тонких кожаных ремня вверх-вниз к седлу
  const strapGeo = new THREE.BoxGeometry(0.018, 0.16, 0.042);
  const strapFront = new THREE.Mesh(strapGeo, assets.leatherMat);
  strapFront.position.set(-side * 0.028, -0.075, 0.072);
  strapFront.rotation.x = -0.18;
  strapFront.rotation.z = side * 0.22;
  g.add(strapFront);

  const strapBack = new THREE.Mesh(strapGeo, assets.leatherMat);
  strapBack.position.set(-side * 0.028, -0.075, -0.072);
  strapBack.rotation.x = 0.18;
  strapBack.rotation.z = side * 0.22;
  g.add(strapBack);

  return g;
}

function addFeather(
  parent: THREE.Object3D,
  geo: THREE.BufferGeometry,
  mat: THREE.Material,
  side: WingSide,
  tier: FeatherUnit['tier'],
  spanT: number,
  x: number,
  y: number,
  z: number,
  length: number,
  widthScale: number,
  baseYaw: number,
  basePitch: number,
  baseRoll: number,
  foldYaw: number,
  outList: FeatherUnit[],
  castShadow: boolean
) {
  const pivot = new THREE.Group();
  pivot.position.set(x, y, z);
  pivot.rotation.order = 'YXZ';
  pivot.rotation.set(basePitch, baseYaw, baseRoll);

  const mesh = new THREE.Mesh(geo, mat);
  mesh.scale.set(widthScale, 1, length);
  mesh.castShadow = castShadow;
  mesh.receiveShadow = false;
  mesh.frustumCulled = false;
  pivot.add(mesh);

  parent.add(pivot);
  outList.push({
    pivot,
    baseYaw,
    basePitch,
    baseRoll,
    foldYaw,
    spanT,
    tier,
    side,
  });
}

function buildWingSide(
  side: WingSide,
  shoulder: THREE.Object3D,
  elbow: THREE.Object3D,
  wrist: THREE.Object3D,
  assets: SharedWingAssets,
  castShadow: boolean
): WingSideRig {
  const rootGroup = new THREE.Group();
  rootGroup.name = side === 1 ? 'WowGryphonWing.L' : 'WowGryphonWing.R';
  const feathers: FeatherUnit[] = [];

  // Позиционируем сустав плеча строго по середине седла!
  shoulder.position.set(
    side * WING_MOUNT_OFFSET_X,
    WING_MOUNT_OFFSET_Y,
    WING_MOUNT_OFFSET_Z
  );
  shoulder.scale.set(1, 1, 1);

  // Сустав локтя и кисти — стройная геометрия с широким хищным размахом
  const elbowPos = new THREE.Vector3(side * 0.72, 0.24, -0.05);
  const wristPos = new THREE.Vector3(side * 0.88, -0.02, -0.03);
  const tipPos = new THREE.Vector3(side * 0.56, -0.06, 0.04);

  elbow.position.copy(elbowPos);
  elbow.scale.set(1, 1, 1);
  wrist.position.copy(wristPos);
  wrist.scale.set(1, 1, 1);

  // --- СЕГМЕНТ 1: ПЛЕЧО -> ЛОКОТЬ (тонкая мускулистая основа + выемка у седла!) ---
  const humerusGroup = new THREE.Group();
  humerusGroup.name = side === 1 ? 'WingHumerus.L' : 'WingHumerus.R';
  const humerusGeo = createSleekWingArmGeometry(
    new THREE.Vector3(0, 0, 0.02),
    elbowPos,
    0.055,
    0.040, // очень тонко! (старое было 0.17)
    0.044,
    0.028,
    0.095,
    0.075
  );
  const humerusMesh = new THREE.Mesh(humerusGeo, assets.armMat);
  humerusMesh.castShadow = castShadow;
  humerusMesh.frustumCulled = false;
  humerusGroup.add(humerusMesh);
  humerusGroup.add(buildSaddleWingBracket(side, assets));

  // Вторичные внутренние перья плеча С ВЫЕМКОЙ ("выемка" сзади у седла!):
  // Самые внутренние перья укорочены и отклонены НАРУЖУ, чтобы НИКОГДА не резать льва и не встречаться по центру.
  const humSecCount = 6;
  for (let i = 0; i < humSecCount; i++) {
    const f = i / (humSecCount - 1); // 0 = ближе к седлу, 1 = у локтя
    const s = 0.24 + f * 0.72; // начинаем с 0.24 от седла, чтобы был чистый зазор
    const px = elbowPos.x * s;
    const py = elbowPos.y * s;
    const pz = elbowPos.z * s - 0.03;

    // Выемка: 0.40 у внутреннего края -> плавно вырастает до 1.04 у локтя!
    const notchCurve = Math.pow(f, 0.78);
    const secLen = 0.40 + notchCurve * 0.64;
    // Внутренние перья сильно отклоняем НАРУЖУ (-side для Y-оси), создавая чистую полукруглую выемку за седлом
    const outYaw = -side * (0.46 * (1 - f) + 0.10);
    // При складывании внутренние перья прижимаются вдоль крыла наружу-назад (НИКОГДА не режут спину!)
    const foldYaw = -side * (0.96 - f * 0.14);

    addFeather(
      humerusGroup,
      assets.secondaryBladeGeo,
      assets.secondaryMat,
      side,
      'secondary',
      s * 0.34,
      px,
      py - 0.014,
      pz - 0.015,
      secLen,
      0.86 + f * 0.14,
      outYaw,
      -0.05,
      side * -0.04,
      foldYaw,
      feathers,
      castShadow
    );

    // Средний ряд кроющих (amber-chestnut) — тонкий единый слой поверх основания маховых
    const medLen = secLen * 0.56;
    addFeather(
      humerusGroup,
      assets.covertBladeGeo,
      assets.medianMat,
      side,
      'median',
      s * 0.34,
      px,
      py + 0.008,
      pz + 0.015,
      medLen,
      0.92,
      outYaw * 0.85,
      -0.03,
      side * -0.03,
      foldYaw * 0.9,
      feathers,
      false
    );

    // Малые золотистые кроющие вдоль передней кромки (с самого начала s = 0.14)
    const ls = 0.14 + f * 0.80;
    addFeather(
      humerusGroup,
      assets.lesserBladeGeo,
      assets.lesserMat,
      side,
      'lesser',
      ls * 0.34,
      elbowPos.x * ls,
      elbowPos.y * ls + 0.022,
      elbowPos.z * ls + 0.038,
      0.24 + f * 0.16,
      0.88,
      outYaw * 0.7,
      -0.02,
      side * -0.02,
      foldYaw * 0.75,
      feathers,
      false
    );
  }
  shoulder.add(humerusGroup);

  // --- СЕГМЕНТ 2: ЛОКОТЬ -> КИСТЬ (предплечье + густой элегантный веер вторичных) ---
  const forearmGroup = new THREE.Group();
  forearmGroup.name = side === 1 ? 'WingForearm.L' : 'WingForearm.R';
  const forearmGeo = createSleekWingArmGeometry(
    new THREE.Vector3(0, 0, 0.015),
    wristPos,
    0.044,
    0.028,
    0.032,
    0.019,
    0.075,
    0.052
  );
  const forearmMesh = new THREE.Mesh(forearmGeo, assets.armMat);
  forearmMesh.castShadow = castShadow;
  forearmMesh.frustumCulled = false;
  forearmGroup.add(forearmMesh);

  const foreSecCount = 7;
  for (let i = 0; i < foreSecCount; i++) {
    const f = i / (foreSecCount - 1);
    const s = 0.06 + f * 0.90;
    const px = wristPos.x * s;
    const py = wristPos.y * s;
    const pz = wristPos.z * s - 0.02;

    const secLen = 1.04 - f * 0.08 + Math.sin(f * Math.PI) * 0.08;
    const outYaw = -side * (0.08 + f * 0.12);
    const foldYaw = -side * (0.92 - f * 0.16);

    addFeather(
      forearmGroup,
      assets.secondaryBladeGeo,
      assets.secondaryMat,
      side,
      'secondary',
      0.34 + s * 0.34,
      px,
      py - 0.012,
      pz - 0.012,
      secLen,
      1.04,
      outYaw,
      -0.03,
      side * 0.02,
      foldYaw,
      feathers,
      castShadow
    );

    addFeather(
      forearmGroup,
      assets.covertBladeGeo,
      assets.medianMat,
      side,
      'median',
      0.34 + s * 0.34,
      px,
      py + 0.008,
      pz + 0.016,
      secLen * 0.50,
      0.98,
      outYaw * 0.9,
      -0.02,
      side * 0.01,
      foldYaw * 0.85,
      feathers,
      false
    );

    addFeather(
      forearmGroup,
      assets.lesserBladeGeo,
      assets.lesserMat,
      side,
      'lesser',
      0.34 + s * 0.34,
      px,
      py + 0.020,
      pz + 0.036,
      0.36 - f * 0.06,
      0.92,
      outYaw * 0.8,
      -0.01,
      side * 0.01,
      foldYaw * 0.7,
      feathers,
      false
    );
  }
  elbow.add(forearmGroup);

  // --- СЕГМЕНТ 3: КИСТЬ -> ВЕЕР ПЕРВИЧНЫХ ("ПАЛЬЦЫ" ГРИФОНА WOW) ---
  const handGroup = new THREE.Group();
  handGroup.name = side === 1 ? 'WingHand.L' : 'WingHand.R';
  const handGeo = createSleekWingArmGeometry(
    new THREE.Vector3(0, 0, 0.01),
    tipPos,
    0.032,
    0.019,
    0.012,
    0.007,
    0.052,
    0.020
  );
  const handMesh = new THREE.Mesh(handGeo, assets.armMat);
  handMesh.castShadow = castShadow;
  handMesh.frustumCulled = false;
  handGroup.add(handMesh);

  // Знаменитое крылышко (alula) на сгибе кисти — фирменная деталь хищных птиц и грифонов
  addFeather(
    handGroup,
    assets.alulaBladeGeo,
    assets.medianMat,
    side,
    'alula',
    0.72,
    side * 0.06,
    0.018,
    0.035,
    0.40,
    0.95,
    side * -0.58,
    0.08,
    side * 0.14,
    -side * 0.32,
    feathers,
    false
  );

  // 7 длинных расходящихся веером маховых первичных перьев
  const primarySpecs = [
    { t: 0.05, len: 1.00, yaw: -0.18, roll: 0.02, w: 0.96 },
    { t: 0.20, len: 1.12, yaw: -0.34, roll: 0.05, w: 0.98 },
    { t: 0.36, len: 1.24, yaw: -0.52, roll: 0.08, w: 0.96 },
    { t: 0.52, len: 1.32, yaw: -0.72, roll: 0.12, w: 0.92 },
    { t: 0.68, len: 1.28, yaw: -0.94, roll: 0.16, w: 0.86 },
    { t: 0.84, len: 1.14, yaw: -1.16, roll: 0.20, w: 0.78 },
    { t: 0.98, len: 0.94, yaw: -1.36, roll: 0.24, w: 0.70 },
  ];

  primarySpecs.forEach((spec, idx) => {
    const px = tipPos.x * spec.t * 0.86;
    const py = tipPos.y * spec.t * 0.75;
    const pz = tipPos.z * spec.t - 0.01;
    const spanT = 0.68 + (idx / (primarySpecs.length - 1)) * 0.32;
    addFeather(
      handGroup,
      assets.primaryBladeGeo,
      assets.primaryMat,
      side,
      'primary',
      spanT,
      px,
      py - 0.008 + idx * 0.002,
      pz,
      spec.len,
      spec.w,
      side * spec.yaw,
      0.01 + idx * 0.015,
      side * spec.roll,
      -side * (0.42 - idx * 0.05),
      feathers,
      castShadow
    );

    if (idx < 5) {
      addFeather(
        handGroup,
        assets.covertBladeGeo,
        assets.medianMat,
        side,
        'median',
        spanT,
        px,
        py + 0.008,
        pz + 0.014,
        spec.len * 0.38,
        0.84,
        side * spec.yaw * 0.9,
        -0.01,
        side * spec.roll * 0.6,
        -side * 0.34,
        feathers,
        false
      );
    }
  });
  wrist.add(handGroup);

  return { side, shoulder, elbow, wrist, rootGroup, feathers };
}

/**
 * Удаляет старые толстые перья из GLB и устанавливает тонкие крылья в стиле грифона WoW
 * с креплением строго по середине седла и выемкой сзади.
 */
export function installWowGryphonWings(
  root: THREE.Object3D,
  opts: { castShadow?: boolean } = {}
): WingedLionWingController | null {
  let shL: THREE.Object3D | null = null;
  let elL: THREE.Object3D | null = null;
  let wrL: THREE.Object3D | null = null;
  let shR: THREE.Object3D | null = null;
  let elR: THREE.Object3D | null = null;
  let wrR: THREE.Object3D | null = null;

  root.traverse((obj) => {
    if (obj.name === 'LionWingShoulder.L') shL = obj;
    else if (obj.name === 'LionWingElbow.L') elL = obj;
    else if (obj.name === 'LionWingWrist.L') wrL = obj;
    else if (obj.name === 'LionWingShoulder.R') shR = obj;
    else if (obj.name === 'LionWingElbow.R') elR = obj;
    else if (obj.name === 'LionWingWrist.R') wrR = obj;
  });

  if (!shL || !elL || !wrL || !shR || !elR || !wrR) {
    return null;
  }

  // Очищаем старые толстые перья и каркас, сохраняя иерархию суставов Shoulder -> Elbow -> Wrist
  const stripNonJointChildren = (node: THREE.Object3D, keepNames: Set<string>) => {
    const toRemove = node.children.filter((c) => !keepNames.has(c.name));
    toRemove.forEach((c) => node.remove(c));
  };

  stripNonJointChildren(shL, new Set(['LionWingElbow.L']));
  stripNonJointChildren(elL, new Set(['LionWingWrist.L']));
  stripNonJointChildren(wrL, new Set());
  stripNonJointChildren(shR, new Set(['LionWingElbow.R']));
  stripNonJointChildren(elR, new Set(['LionWingWrist.R']));
  stripNonJointChildren(wrR, new Set());

  const assets = getSharedWingAssets();
  const castShadow = Boolean(opts.castShadow);

  const left = buildWingSide(1, shL, elL, wrL, assets, castShadow);
  const right = buildWingSide(-1, shR, elR, wrR, assets, castShadow);

  const disposables: THREE.BufferGeometry[] = [];
  const collectCustomGeos = (sideRig: WingSideRig) => {
    [sideRig.shoulder, sideRig.elbow, sideRig.wrist].forEach((joint) => {
      joint.traverse((o) => {
        if ((o as THREE.Mesh).isMesh) {
          const g = (o as THREE.Mesh).geometry;
          if (
            g !== assets.primaryBladeGeo &&
            g !== assets.secondaryBladeGeo &&
            g !== assets.covertBladeGeo &&
            g !== assets.lesserBladeGeo &&
            g !== assets.alulaBladeGeo
          ) {
            disposables.push(g);
          }
        }
      });
    });
  };
  collectCustomGeos(left);
  collectCustomGeos(right);

  const ctrl: WingedLionWingController = {
    left,
    right,
    foldBlend: 1,
    flapPhase: 0,
    cyclePhase: 0,
    shYaw: 0.82,
    shFlap: 0.56,
    shPitch: 0.14,
    elYaw: 0.28,
    elFlap: -0.26,
    elPitch: 0.06,
    wrYaw: 0.18,
    wrFlap: -0.18,
    wrPitch: 0.04,
    dispose: () => {
      disposables.forEach((g) => g.dispose());
    },
  };

  // Применяем начальную аккуратно сложенную позу сразу, чтобы не было вспышки T-позы на 1-м кадре
  applyWingJointPose(ctrl.left, ctrl, 0, 0);
  applyWingJointPose(ctrl.right, ctrl, 0, 0);

  return ctrl;
}

const _qY = new THREE.Quaternion();
const _qZ = new THREE.Quaternion();
const _qX = new THREE.Quaternion();
const _axisX = new THREE.Vector3(1, 0, 0);
const _axisY = new THREE.Vector3(0, 1, 0);
const _axisZ = new THREE.Vector3(0, 0, 1);

function setSymWingQuat(
  node: THREE.Object3D,
  side: WingSide,
  yaw: number,
  flap: number,
  pitch: number
) {
  // Порядок: сначала разворот кромки (pitch X), потом взмах (flap Z), затем отвод назад (yaw Y)
  _qY.setFromAxisAngle(_axisY, side * yaw);
  _qZ.setFromAxisAngle(_axisZ, side * flap);
  _qX.setFromAxisAngle(_axisX, pitch);
  node.quaternion.copy(_qY).multiply(_qZ).multiply(_qX);
}

function applyWingJointPose(
  sideRig: WingSideRig,
  ctrl: WingedLionWingController,
  elapsed: number,
  flutterAmp: number
) {
  const s = sideRig.side;
  setSymWingQuat(sideRig.shoulder, s, ctrl.shYaw, ctrl.shFlap, ctrl.shPitch);
  setSymWingQuat(sideRig.elbow, s, ctrl.elYaw, ctrl.elFlap, ctrl.elPitch);
  setSymWingQuat(sideRig.wrist, s, ctrl.wrYaw, ctrl.wrFlap, ctrl.wrPitch);

  const fold = ctrl.foldBlend;
  const flapDeriv = Math.cos(ctrl.flapPhase); // скорость маха -> прогиб кончиков перьев!

  for (let i = 0; i < sideRig.feathers.length; i++) {
    const f = sideRig.feathers[i];
    // Живая бегущая волна по перьям (работает в КАЖДОМ состоянии, включая Run/Walk/Fly/Idle!)
    const wave = Math.sin(elapsed * (flutterAmp > 0.04 ? 9.5 : 3.2) - f.spanT * 5.2 + (s === 1 ? 0 : 0.35));
    const microFlutter = wave * flutterAmp * (0.45 + f.spanT * 0.9);

    let pitchDelta = microFlutter;
    let yawDelta = 0;
    let rollDelta = 0;

    if (f.tier === 'primary') {
      // В полёте кончики маховых перьев упруго загибаются вверх на ходе вниз и распускаются веером
      const aeroCurl = (1 - fold) * flapDeriv * 0.16 * f.spanT;
      pitchDelta += aeroCurl + wave * flutterAmp * 0.55;
      yawDelta = -(1 - fold) * Math.max(0, flapDeriv) * 0.08 * f.spanT;
      rollDelta = s * aeroCurl * 0.5;
    } else if (f.tier === 'secondary') {
      pitchDelta += (1 - fold) * flapDeriv * 0.09 * f.spanT + wave * flutterAmp * 0.35;
    } else if (f.tier === 'median' || f.tier === 'lesser') {
      pitchDelta += wave * flutterAmp * 0.22;
    } else if (f.tier === 'alula') {
      pitchDelta += (1 - fold) * Math.max(0, -flapDeriv) * 0.14;
    }

    // При складывании аккуратно доворачиваем перья вдоль крыла наружу, чтобы гарантировать 0 пересечений со спиной
    const yaw = f.baseYaw + f.foldYaw * fold + yawDelta;
    f.pivot.rotation.set(f.basePitch + pitchDelta, yaw, f.baseRoll + rollDelta);
  }
}

/**
 * Обновляет позицию крыльев и ЖИВУЮ анимацию всех перьев для ЛЮБОГО активного клипа
 * (работает одинаково в WingedLionPreview и в самой игре — перья больше никогда не "замирают"!).
 */
export function updateWowGryphonWings(
  ctrl: WingedLionWingController,
  activeClip: string,
  dt: number,
  elapsed: number
) {
  const safeDt = Math.min(Math.max(dt, 0), 0.08);
  const clip = activeClip || 'Idle_Folded';

  // Целевые параметры позы для каждого состояния
  let tFold = 1.0;
  let tShYaw = 0.88;
  let tShFlap = 0.62;
  let tShPitch = 0.16;
  let tElYaw = 0.38;
  let tElFlap = -0.32;
  let tElPitch = 0.08;
  let tWrYaw = 0.24;
  let tWrFlap = -0.22;
  let tWrPitch = 0.06;
  let flutterAmp = 0.022;
  let dampRate = 7.5;

  if (clip === 'Fly') {
    ctrl.flapPhase += safeDt * 5.2;
    const s = Math.sin(ctrl.flapPhase);
    const c = Math.cos(ctrl.flapPhase);
    const down = Math.max(0, -s);
    const up = Math.max(0, s);

    tFold = 0.0;
    tShYaw = 0.04 + s * 0.14 - down * 0.18;
    tShFlap = 0.10 + s * 0.68;
    tShPitch = -0.08 - c * 0.26;

    tElYaw = 0.04 + up * 0.18;
    tElFlap = -0.06 - c * 0.36;
    tElPitch = -0.05 - c * 0.14;

    tWrYaw = 0.02 + up * 0.22;
    tWrFlap = -0.02 - Math.sin(ctrl.flapPhase - 0.55) * 0.44;
    tWrPitch = -0.04 - Math.cos(ctrl.flapPhase - 0.5) * 0.18;
    flutterAmp = 0.062;
    dampRate = 12.0;
  } else if (clip === 'Hover') {
    ctrl.flapPhase += safeDt * 6.4;
    const s = Math.sin(ctrl.flapPhase);
    const c = Math.cos(ctrl.flapPhase);

    tFold = 0.0;
    tShYaw = -0.06 + c * 0.22;
    tShFlap = 0.34 + s * 0.58;
    tShPitch = 0.22 - c * 0.22;

    tElYaw = 0.05 + Math.max(0, s) * 0.14;
    tElFlap = -0.08 - c * 0.32;
    tElPitch = 0.06 - c * 0.12;

    tWrYaw = 0.02;
    tWrFlap = -0.04 - Math.sin(ctrl.flapPhase - 0.5) * 0.40;
    tWrPitch = 0.08;
    flutterAmp = 0.072;
    dampRate = 13.0;
  } else if (clip === 'Glide') {
    ctrl.cyclePhase += safeDt * 1.4;
    const thermal = Math.sin(ctrl.cyclePhase);

    tFold = 0.0;
    tShYaw = 0.12 + thermal * 0.03;
    tShFlap = 0.12 + thermal * 0.06;
    tShPitch = -0.05 + Math.sin(ctrl.cyclePhase * 0.7) * 0.03;
    tElYaw = 0.04;
    tElFlap = -0.06 + thermal * 0.04;
    tElPitch = -0.02;
    tWrYaw = 0.05;
    tWrFlap = 0.08 + Math.sin(ctrl.cyclePhase + 0.6) * 0.03;
    tWrPitch = 0.02;
    flutterAmp = 0.038;
    dampRate = 5.5;
  } else if (clip === 'TakeOff') {
    ctrl.flapPhase += safeDt * 6.8;
    const s = Math.sin(ctrl.flapPhase);
    const c = Math.cos(ctrl.flapPhase);

    tFold = 0.0;
    tShYaw = -0.10 + c * 0.18;
    tShFlap = 0.24 + s * 0.72;
    tShPitch = 0.16 - c * 0.26;
    tElYaw = 0.06;
    tElFlap = -0.08 - c * 0.38;
    tElPitch = 0.05;
    tWrYaw = 0.04;
    tWrFlap = -Math.sin(ctrl.flapPhase - 0.45) * 0.42;
    tWrPitch = 0.04;
    flutterAmp = 0.078;
    dampRate = 12.0;
  } else if (clip === 'Land') {
    ctrl.flapPhase += safeDt * 4.5;
    const flare = Math.sin(ctrl.flapPhase);

    tFold = 0.08;
    tShYaw = -0.22 + flare * 0.12;
    tShFlap = 0.56 + flare * 0.24;
    tShPitch = 0.52;
    tElYaw = 0.08;
    tElFlap = -0.12;
    tElPitch = 0.18;
    tWrYaw = 0.04;
    tWrFlap = -0.10 + flare * 0.22;
    tWrPitch = 0.12;
    flutterAmp = 0.068;
    dampRate = 9.0;
  } else if (clip === 'Summon' || clip === 'Summon_Portal') {
    ctrl.cyclePhase += safeDt * 3.0;
    const breath = Math.sin(ctrl.cyclePhase);

    tFold = 0.06;
    tShYaw = 0.14;
    tShFlap = 0.38 + breath * 0.18;
    tShPitch = 0.12;
    tElYaw = 0.10;
    tElFlap = -0.12 - breath * 0.12;
    tElPitch = 0.06;
    tWrYaw = 0.06;
    tWrFlap = -0.04;
    tWrPitch = 0.04;
    flutterAmp = 0.052;
    dampRate = 8.0;
  } else if (clip === 'Dismiss' || clip === 'Dismiss_Portal') {
    tFold = 0.78;
    tShYaw = 0.76;
    tShFlap = 0.68;
    tShPitch = 0.22;
    tElYaw = 0.36;
    tElFlap = -0.28;
    tElPitch = 0.10;
    tWrYaw = 0.24;
    tWrFlap = -0.20;
    tWrPitch = 0.06;
    flutterAmp = 0.036;
    dampRate = 7.0;
  } else if (clip === 'Run') {
    // Синхронная 2-тактная пружинка крыльев в ритме диагонального бега льва!
    // Длительность клипа Run = 0.66 c -> частота 2 ударов/цикл = 4π / 0.66 ≈ 19.04 рад/с
    ctrl.cyclePhase += safeDt * ((Math.PI * 4) / 0.66);
    const bounce = Math.sin(ctrl.cyclePhase);
    const lag = Math.sin(ctrl.cyclePhase - 0.8);

    tFold = 0.86;
    tShYaw = 0.76 + bounce * 0.05;
    tShFlap = 0.56 + bounce * 0.10;
    tShPitch = 0.10 + bounce * 0.04;
    tElYaw = 0.26 + lag * 0.05;
    tElFlap = -0.22 + lag * 0.06;
    tElPitch = 0.06;
    tWrYaw = 0.16 + lag * 0.04;
    tWrFlap = -0.14 + lag * 0.06;
    tWrPitch = 0.04;
    flutterAmp = 0.052; // живой поток воздуха по перьям на галопе!
    dampRate = 10.5;
  } else if (clip === 'Walk') {
    ctrl.cyclePhase += safeDt * 5.6;
    const sway = Math.sin(ctrl.cyclePhase);

    tFold = 0.94;
    tShYaw = 0.80 + sway * 0.03;
    tShFlap = 0.54 + Math.abs(sway) * 0.05;
    tShPitch = 0.13;
    tElYaw = 0.28;
    tElFlap = -0.24 + sway * 0.03;
    tElPitch = 0.06;
    tWrYaw = 0.18;
    tWrFlap = -0.16 + sway * 0.04;
    tWrPitch = 0.04;
    flutterAmp = 0.028;
    dampRate = 8.0;
  } else if (clip === 'Idle') {
    // Гордо полураскрытая стойка в предпросмотре Idle
    ctrl.cyclePhase += safeDt * 2.1;
    const breath = Math.sin(ctrl.cyclePhase);

    tFold = 0.12;
    tShYaw = 0.28 + breath * 0.03;
    tShFlap = 0.30 + breath * 0.05;
    tShPitch = 0.10;
    tElYaw = 0.14;
    tElFlap = -0.14 + breath * 0.04;
    tElPitch = 0.05;
    tWrYaw = 0.10;
    tWrFlap = -0.06 + breath * 0.04;
    tWrPitch = 0.04;
    flutterAmp = 0.026;
    dampRate = 6.0;
  } else {
    // Idle_Folded: аккуратно сложенные высоко над седлом и боками с лёгким дыханием
    ctrl.cyclePhase += safeDt * 1.9;
    const breath = Math.sin(ctrl.cyclePhase);

    tFold = 1.0;
    tShYaw = 0.82 + breath * 0.025;
    tShFlap = 0.56 + breath * 0.04;
    tShPitch = 0.14;
    tElYaw = 0.28;
    tElFlap = -0.26 + breath * 0.025;
    tElPitch = 0.06;
    tWrYaw = 0.18;
    tWrFlap = -0.18 + breath * 0.02;
    tWrPitch = 0.04;
    flutterAmp = 0.022;
    dampRate = 6.5;
  }

  const k = 1 - Math.exp(-dampRate * safeDt);
  ctrl.foldBlend = THREE.MathUtils.lerp(ctrl.foldBlend, tFold, k);
  ctrl.shYaw = THREE.MathUtils.lerp(ctrl.shYaw, tShYaw, k);
  ctrl.shFlap = THREE.MathUtils.lerp(ctrl.shFlap, tShFlap, k);
  ctrl.shPitch = THREE.MathUtils.lerp(ctrl.shPitch, tShPitch, k);
  ctrl.elYaw = THREE.MathUtils.lerp(ctrl.elYaw, tElYaw, k);
  ctrl.elFlap = THREE.MathUtils.lerp(ctrl.elFlap, tElFlap, k);
  ctrl.elPitch = THREE.MathUtils.lerp(ctrl.elPitch, tElPitch, k);
  ctrl.wrYaw = THREE.MathUtils.lerp(ctrl.wrYaw, tWrYaw, k);
  ctrl.wrFlap = THREE.MathUtils.lerp(ctrl.wrFlap, tWrFlap, k);
  ctrl.wrPitch = THREE.MathUtils.lerp(ctrl.wrPitch, tWrPitch, k);

  applyWingJointPose(ctrl.left, ctrl, elapsed, flutterAmp);
  applyWingJointPose(ctrl.right, ctrl, elapsed, flutterAmp);
}

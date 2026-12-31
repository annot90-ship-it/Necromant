import * as THREE from 'three';
import { createWingedLionTextures, WingedLionTextureSet } from './wingedLionTextures';

/**
 * Shared mobile / software-WebGL capability check used across previews and game engine
 * so phones never stall from oversized pixel ratios, shadow maps, or eager multi-model loads.
 */
export function detectSoftwareGl(): boolean {
  try {
    const probe = document.createElement('canvas');
    const gl = probe.getContext('webgl2') || probe.getContext('webgl');
    if (!gl) return true;
    const ext = gl.getExtension('WEBGL_debug_renderer_info');
    const param = ext ? ext.UNMASKED_RENDERER_WEBGL : gl.RENDERER;
    const gpu = String(gl.getParameter(param));
    gl.getExtension('WEBGL_lose_context')?.loseContext();
    return /SwiftShader|llvmpipe|softpipe|Software|Basic Render/i.test(gpu);
  } catch {
    return true;
  }
}

export function detectMobileDevice(): boolean {
  try {
    const coarse = window.matchMedia?.('(pointer: coarse)').matches ?? false;
    const narrow = Math.min(window.innerWidth, window.innerHeight) <= 820;
    const ua = /Android|iPhone|iPad|iPod|Mobile/i.test(navigator.userAgent || '');
    return coarse || ua || narrow;
  } catch {
    return false;
  }
}

export type WingedLionAnimMode =
  | 'Idle_Spread'
  | 'Idle'
  | 'Walk'
  | 'Trot'
  | 'Gallop'
  | 'Jump'
  | 'Takeoff'
  | 'Fly_Hover'
  | 'Fly_Forward'
  | 'Fly_Glide'
  | 'Summon'
  | 'Dismiss';

interface LegRig {
  hip: THREE.Group;
  upper: THREE.Group;
  lower: THREE.Group;
  ankle?: THREE.Group;
  paw: THREE.Group;
}

interface WingSegmentRig {
  side: 1 | -1; // +1 = Left (+X), -1 = Right (-X)
  shoulder: THREE.Group;
  elbow: THREE.Group;
  wrist: THREE.Group;
  outerTips: THREE.Group[];
}

export interface WingedLionRig {
  root: THREE.Group;
  bodyPivot: THREE.Group;
  chestGroup: THREE.Group;
  hipsGroup: THREE.Group;
  neck1: THREE.Group;
  neck2: THREE.Group;
  head: THREE.Group;
  jaw: THREE.Group;
  earL: THREE.Group;
  earR: THREE.Group;
  tailSegs: THREE.Group[];
  legFL: LegRig;
  legFR: LegRig;
  legHL: LegRig;
  legHR: LegRig;
  wingL: WingSegmentRig;
  wingR: WingSegmentRig;
  textures: WingedLionTextureSet;
  disposableGeos: THREE.BufferGeometry[];
  disposableMats: THREE.Material[];
  seatLiftY: number;
  gaitPhase: number;
  wingPhase: number;
  breathPhase: number;
  idleRustleTimer: number;
  glideCycleTimer: number;
  takeoffProgress: number;
  riderBobY: number;
  riderPitchX: number;
  riderRollZ: number;
  isGliding: boolean;
}

// ---------------------------------------------------------------------------
// Parametric Sculpted Geometry Helpers
// ---------------------------------------------------------------------------

interface LoftStation {
  z: number;
  yCenter: number;
  rx: number;
  ryTop: number;
  ryBot: number;
  squareness?: number;
}

function buildLoftZ(
  stations: LoftStation[],
  radialSegs: number,
  uTile = 1.6,
  vTile = 1.4
): THREE.BufferGeometry {
  const rings = stations.length;
  const cols = radialSegs + 1;
  const positions: number[] = [];
  const uvs: number[] = [];
  const indices: number[] = [];

  for (let i = 0; i < rings; i++) {
    const s = stations[i];
    const sq = s.squareness ?? 0;
    const vCoord = (i / (rings - 1)) * vTile;
    for (let j = 0; j < cols; j++) {
      const u = j / radialSegs;
      const a = u * Math.PI * 2;
      let cx = Math.cos(a);
      let cy = Math.sin(a);
      if (sq > 0) {
        cx = Math.sign(cx) * Math.pow(Math.abs(cx), 1 - sq * 0.25);
        cy = Math.sign(cy) * Math.pow(Math.abs(cy), 1 - sq * 0.25);
      }
      positions.push(
        cx * s.rx,
        s.yCenter + cy * (cy >= 0 ? s.ryTop : s.ryBot),
        s.z
      );
      uvs.push(u * uTile, vCoord);
    }
  }

  for (let i = 0; i < rings - 1; i++) {
    for (let j = 0; j < radialSegs; j++) {
      const a = i * cols + j;
      const b = a + cols;
      const c = b + 1;
      const d = a + 1;
      indices.push(a, d, b, d, c, b);
    }
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geo.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

interface LimbStation {
  y: number;
  zOff: number;
  rx: number;
  rzFront: number;
  rzBack: number;
}

function buildLimbLoft(stations: LimbStation[], radialSegs = 14): THREE.BufferGeometry {
  const rings = stations.length;
  const cols = radialSegs + 1;
  const positions: number[] = [];
  const uvs: number[] = [];
  const indices: number[] = [];

  for (let i = 0; i < rings; i++) {
    const s = stations[i];
    const vCoord = i / (rings - 1);
    for (let j = 0; j < cols; j++) {
      const u = j / radialSegs;
      const a = u * Math.PI * 2;
      const x = Math.cos(a) * s.rx;
      const sz = Math.sin(a);
      const z = s.zOff + sz * (sz >= 0 ? s.rzFront : s.rzBack);
      positions.push(x, s.y, z);
      uvs.push(u, vCoord);
    }
  }

  for (let i = 0; i < rings - 1; i++) {
    for (let j = 0; j < radialSegs; j++) {
      const a = i * cols + j;
      const b = a + cols;
      const c = b + 1;
      const d = a + 1;
      indices.push(a, d, b, d, c, b);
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
 * Thick curved airfoil loft wrapping the inner eagle wing arm (NO exposed sticks!)
 */
function buildWingAirfoilLoft(
  side: 1 | -1,
  stations: { x: number; y: number; zLead: number; zTrail: number; thick: number }[],
  segs = 12
): THREE.BufferGeometry {
  const rings = stations.length;
  const cols = segs + 1;
  const positions: number[] = [];
  const uvs: number[] = [];
  const indices: number[] = [];

  for (let i = 0; i < rings; i++) {
    const st = stations[i];
    const chord = st.zLead - st.zTrail;
    const zMid = (st.zLead + st.zTrail) * 0.5;
    const u = i / (rings - 1);
    for (let j = 0; j < cols; j++) {
      const v = j / segs;
      const a = v * Math.PI * 2;
      const ca = Math.cos(a);
      const sa = Math.sin(a);
      const zNorm = ca * 0.5;
      const camber = Math.sin((zNorm + 0.5) * Math.PI) * st.thick * 0.34;
      const tProf =
        sa >= 0
          ? sa * st.thick * (0.7 + (zNorm + 0.5) * 0.52)
          : sa * st.thick * 0.52 * (0.6 + (zNorm + 0.5) * 0.44);
      positions.push(side * st.x, st.y + camber + tProf, zMid + zNorm * chord);
      uvs.push(u * 1.5, v);
    }
  }

  for (let i = 0; i < rings - 1; i++) {
    for (let j = 0; j < segs; j++) {
      const a = i * cols + j;
      const b = a + cols;
      const c = b + 1;
      const d = a + 1;
      if (side === 1) {
        indices.push(a, b, d, d, b, c);
      } else {
        indices.push(a, d, b, d, c, b);
      }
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
 * Curved, broad, slightly cupped feather vane mesh extending along +X (length) with chord on Z.
 */
function buildFeatherBlade(
  length: number,
  width: number,
  archY: number,
  tipSweepZ: number,
  tipCurlY: number,
  segsL = 5
): THREE.BufferGeometry {
  const segsW = 2;
  const cols = segsW + 1;
  const positions: number[] = [];
  const uvs: number[] = [];
  const indices: number[] = [];

  for (let i = 0; i <= segsL; i++) {
    const t = i / segsL;
    const x = t * length;
    const yBase = Math.sin(t * Math.PI) * archY + Math.pow(t, 2.2) * tipCurlY;
    const zCenter = Math.pow(t, 1.5) * tipSweepZ;
    for (let j = 0; j <= segsW; j++) {
      const wNorm = j / segsW;
      const zOff = (0.5 - wNorm) * width;
      const cupY = -Math.pow(wNorm - 0.5, 2) * width * 0.22;
      positions.push(x, yBase + cupY, zCenter + zOff);
      uvs.push(t, 1 - wNorm);
    }
  }

  for (let i = 0; i < segsL; i++) {
    for (let j = 0; j < segsW; j++) {
      const a = i * cols + j;
      const b = a + cols;
      const c = b + 1;
      const d = a + 1;
      indices.push(a, b, d, d, b, c);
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
 * Soft curved tapered wavy hair lock conforming smoothly to the volumetric lion mane.
 */
function buildManeLock(length: number, width: number, curveZ: number): THREE.BufferGeometry {
  const segs = 4;
  const positions: number[] = [];
  const uvs: number[] = [];
  const indices: number[] = [];

  for (let i = 0; i <= segs; i++) {
    const t = i / segs;
    const w = width * Math.sin((1 - t * 0.85) * Math.PI * 0.54) * (1 - t * 0.35);
    const y = -t * length;
    const z = Math.sin(t * Math.PI) * 0.045 - Math.pow(t, 1.4) * curveZ;
    positions.push(-w * 0.5, y, z - 0.025);
    positions.push(0, y, z + 0.045 * (1 - t * 0.4));
    positions.push(w * 0.5, y, z - 0.025);
    uvs.push(0, t, 0.5, t, 1, t);
  }
  for (let i = 0; i < segs; i++) {
    const r0 = i * 3;
    const r1 = (i + 1) * 3;
    indices.push(r0, r1, r0 + 1, r0 + 1, r1, r1 + 1);
    indices.push(r0 + 1, r1 + 1, r0 + 2, r0 + 2, r1 + 1, r1 + 2);
  }
  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geo.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

// ---------------------------------------------------------------------------
// Plush Rounded 4-Toed Lion Paw (ZERO hooves!)
// ---------------------------------------------------------------------------

function buildPlushLionPaw(
  soleDepth: number,
  isFront: boolean,
  mats: {
    fur: THREE.Material;
    creamFur: THREE.Material;
    pad: THREE.Material;
    claw: THREE.Material;
  },
  geos: THREE.BufferGeometry[],
  castShadow: boolean
): THREE.Group {
  const paw = new THREE.Group();
  const sc = isFront ? 1.08 : 0.96;

  // Thick soft plush rounded lion paw cushion
  const cushionGeo = new THREE.SphereGeometry(0.118 * sc, 12, 9);
  cushionGeo.scale(1.06, 0.76, 1.24);
  geos.push(cushionGeo);
  const cushion = new THREE.Mesh(cushionGeo, mats.fur);
  cushion.position.set(0, -soleDepth + 0.072 * sc, 0.045);
  cushion.castShadow = castShadow;
  paw.add(cushion);

  // Dark rubbery sole pad flush on floor
  const soleGeo = new THREE.SphereGeometry(0.088 * sc, 10, 7);
  soleGeo.scale(1.12, 0.28, 1.08);
  geos.push(soleGeo);
  const sole = new THREE.Mesh(soleGeo, mats.pad);
  sole.position.set(0, -soleDepth + 0.022, 0.045);
  paw.add(sole);

  // 4 plump distinct rounded feline toes (prominent in turnaround Front & 3/4 views!)
  const toeGeo = new THREE.SphereGeometry(0.045 * sc, 10, 8);
  toeGeo.scale(0.84, 0.95, 1.38);
  const padGeo = new THREE.SphereGeometry(0.026 * sc, 6, 5);
  padGeo.scale(0.95, 0.42, 1.05);
  const clawGeo = new THREE.ConeGeometry(0.011 * sc, 0.042 * sc, 5);
  clawGeo.rotateX(Math.PI * 0.65);
  geos.push(toeGeo, padGeo, clawGeo);

  const toeSpecs = [
    { x: -0.074, z: 0.115, yaw: -0.20 },
    { x: -0.026, z: 0.145, yaw: -0.06 },
    { x: 0.026, z: 0.145, yaw: 0.06 },
    { x: 0.074, z: 0.115, yaw: 0.20 },
  ];
  for (const t of toeSpecs) {
    const tg = new THREE.Group();
    tg.position.set(t.x * sc, -soleDepth + 0.044 * sc, t.z * sc);
    tg.rotation.y = t.yaw;

    const toe = new THREE.Mesh(toeGeo, mats.creamFur);
    toe.castShadow = castShadow;
    tg.add(toe);

    const tp = new THREE.Mesh(padGeo, mats.pad);
    tp.position.set(0, -0.028 * sc, 0.008);
    tg.add(tp);

    // Subtle dark-tipped retracted feline claw tucked neatly at toe tip
    const claw = new THREE.Mesh(clawGeo, mats.claw);
    claw.position.set(0, -0.012 * sc, 0.056 * sc);
    tg.add(claw);

    paw.add(tg);
  }

  return paw;
}

// ---------------------------------------------------------------------------
// Dense 3-Tier Gull-Arched Eagle Wings matching Front / Back / Top / 3/4!
// ---------------------------------------------------------------------------

function buildGullEagleWing(
  side: 1 | -1,
  mats: {
    plumage: THREE.Material;
    lesser: THREE.Material;
    median: THREE.Material;
    flight: THREE.Material;
  },
  geos: THREE.BufferGeometry[],
  castShadow: boolean
): WingSegmentRig {
  const shoulder = new THREE.Group();
  shoulder.name = side === 1 ? 'LionWingShoulder.L' : 'LionWingShoulder.R';
  // Anchored into upper shoulder beside the saddle pommel, matching side & front panels!
  shoulder.position.set(side * 0.26, 0.26, 0.24);

  // --- Segment 1: Inner Wing (rises smoothly up & out to elbow peak) ---
  const humAirfoil = buildWingAirfoilLoft(side, [
    { x: -0.08, y: -0.02, zLead: 0.26, zTrail: -0.34, thick: 0.17 },
    { x: 0.28, y: 0.14, zLead: 0.24, zTrail: -0.32, thick: 0.155 },
    { x: 0.64, y: 0.30, zLead: 0.20, zTrail: -0.28, thick: 0.135 },
    { x: 0.98, y: 0.42, zLead: 0.16, zTrail: -0.22, thick: 0.115 },
  ]);
  geos.push(humAirfoil);
  const humMesh = new THREE.Mesh(humAirfoil, mats.plumage);
  humMesh.castShadow = castShadow;
  shoulder.add(humMesh);

  // Shared curved feather blade geometries for dense shingle coverage (ZERO gaps!)
  const fLesserGeo = buildFeatherBlade(0.56, 0.29, 0.045, -0.02, 0.0, 4);
  const fMedianGeo = buildFeatherBlade(0.84, 0.34, 0.06, -0.04, -0.02, 4);
  const fSecGeo = buildFeatherBlade(1.24, 0.37, 0.075, -0.06, -0.03, 5);
  geos.push(fLesserGeo, fMedianGeo, fSecGeo);

  const placeShingle = (
    parent: THREE.Group,
    geo: THREE.BufferGeometry,
    mat: THREE.Material,
    x: number,
    y: number,
    z: number,
    outwardYaw: number,
    pitchDown: number,
    sx: number,
    sz: number,
    doubleSideLayer = true
  ) => {
    const f = new THREE.Mesh(geo, mat);
    f.position.set(side * x, y, z);
    f.rotation.order = 'YXZ';
    f.rotation.y = Math.PI * 0.5 - side * outwardYaw;
    f.rotation.z = pitchDown;
    f.scale.set(sx, 1, sz);
    f.castShadow = castShadow;
    parent.add(f);

    if (doubleSideLayer) {
      // Slight under-layer gives realistic thickness when viewed from front/below in flight!
      const u = new THREE.Mesh(geo, mat);
      u.position.set(side * x, y - 0.045, z);
      u.rotation.order = 'YXZ';
      u.rotation.y = Math.PI * 0.5 - side * outwardYaw;
      u.rotation.z = pitchDown - 0.04;
      u.scale.set(sx * 0.96, 1, sz * 0.96);
      parent.add(u);
    }
  };

  // Tier 1/2/3 overlapping along humerus arch
  for (let i = 0; i < 8; i++) {
    const t = i / 7;
    const bx = 0.04 + t * 0.92;
    const by = 0.02 + Math.sin(t * Math.PI * 0.55) * 0.38;
    const yaw = -0.22 + t * 0.28;
    // Deep dark espresso inner flight feathers (long solid trailing edge!)
    placeShingle(shoulder, fSecGeo, mats.flight, bx, by - 0.05, -0.14, yaw, -0.06, 0.88 + t * 0.16, 1.08, false);
    // Warm amber-chestnut median coverts
    placeShingle(shoulder, fMedianGeo, mats.median, bx, by + 0.025, -0.02, yaw * 0.9, -0.02, 0.90 + Math.sin(t * Math.PI) * 0.18, 1.06, true);
    // Golden-tawny lesser coverts along leading edge
    placeShingle(shoulder, fLesserGeo, mats.lesser, bx, by + 0.08, 0.12, yaw * 0.75, 0.04, 0.92 + Math.sin(t * Math.PI) * 0.16, 1.06, true);
  }

  // --- Segment 2: Forearm (curves smoothly across high elbow arch -> wrist) ---
  const elbow = new THREE.Group();
  elbow.name = side === 1 ? 'LionWingElbow.L' : 'LionWingElbow.R';
  elbow.position.set(side * 0.96, 0.42, -0.06);
  shoulder.add(elbow);

  const foreAirfoil = buildWingAirfoilLoft(side, [
    { x: -0.06, y: 0.0, zLead: 0.20, zTrail: -0.22, thick: 0.115 },
    { x: 0.36, y: 0.04, zLead: 0.22, zTrail: -0.18, thick: 0.098 },
    { x: 0.78, y: 0.02, zLead: 0.20, zTrail: -0.14, thick: 0.080 },
    { x: 1.14, y: -0.02, zLead: 0.16, zTrail: -0.10, thick: 0.062 },
  ]);
  geos.push(foreAirfoil);
  const foreMesh = new THREE.Mesh(foreAirfoil, mats.plumage);
  foreMesh.castShadow = castShadow;
  elbow.add(foreMesh);

  for (let i = 0; i < 10; i++) {
    const t = i / 9;
    const bx = 0.03 + t * 1.08;
    const by = 0.03 * Math.sin(t * Math.PI) - t * 0.03;
    const yaw = 0.04 + t * 0.22;
    // Broad solid dark-espresso secondary flight feathers
    placeShingle(elbow, fSecGeo, mats.flight, bx, by - 0.03, -0.08, yaw, -0.04, 1.04 - t * 0.04, 1.05, false);
    // Warm amber-chestnut scalloped median coverts
    placeShingle(elbow, fMedianGeo, mats.median, bx, by + 0.028, 0.02, yaw * 0.9, -0.01, 0.96 - t * 0.12, 1.04, true);
    // Golden-tawny lesser coverts hugging leading edge
    placeShingle(elbow, fLesserGeo, mats.lesser, bx, by + 0.068, 0.11, yaw * 0.75, 0.03, 0.88 - t * 0.14, 1.0, true);
  }

  // --- Segment 3: Wrist & Broad Fanned Dark-Espresso Eagle Wingtips ---
  const wrist = new THREE.Group();
  wrist.name = side === 1 ? 'LionWingWrist.L' : 'LionWingWrist.R';
  wrist.position.set(side * 1.12, -0.02, -0.02);
  elbow.add(wrist);

  const handAirfoil = buildWingAirfoilLoft(side, [
    { x: -0.04, y: 0.0, zLead: 0.16, zTrail: -0.10, thick: 0.062 },
    { x: 0.26, y: -0.01, zLead: 0.12, zTrail: -0.08, thick: 0.046 },
    { x: 0.50, y: -0.01, zLead: 0.06, zTrail: -0.04, thick: 0.028 },
  ]);
  geos.push(handAirfoil);
  wrist.add(new THREE.Mesh(handAirfoil, mats.plumage));

  // Wrist golden-amber primary covert feathers covering dark flight bases seamlessly
  for (let i = 0; i < 4; i++) {
    const t = i / 3;
    placeShingle(wrist, fMedianGeo, mats.median, 0.02 + t * 0.24, 0.028, 0.03 + t * 0.04, 0.42 + t * 0.52, 0.01, 0.62 - t * 0.1, 0.9, true);
    placeShingle(wrist, fLesserGeo, mats.lesser, 0.0 + t * 0.20, 0.055, 0.10 + t * 0.02, 0.52 + t * 0.58, 0.03, 0.52 - t * 0.1, 0.85, true);
  }

  // 11 dark-espresso primary flight feathers — outer 7 radiate cleanly into eagle fingers!
  const innerPrimGeo = buildFeatherBlade(1.30, 0.30, 0.06, -0.05, 0.03, 5);
  const outerPrimGeo = buildFeatherBlade(1.50, 0.22, 0.06, -0.04, 0.18, 6);
  geos.push(innerPrimGeo, outerPrimGeo);

  const outerTips: THREE.Group[] = [];
  for (let i = 0; i < 11; i++) {
    const t = i / 10; // 0 = inner secondary bridge, 1 = outermost leading-edge finger
    const isOuter = i >= 4;
    const holder = new THREE.Group();

    // Smooth T-sweep straight outward matching the exact Top-Down & Front turnaround panels!
    const fanAngle = Math.PI * 0.5 - side * (0.28 + t * 1.24);
    const lenScale =
      i < 4
        ? 0.92 + t * 0.18
        : i <= 8
          ? 1.04 - Math.abs(t - 0.65) * 0.35
          : 0.86 - (t - 0.8) * 0.8;

    holder.position.set(
      side * (0.04 + Math.sin(t * Math.PI * 0.68) * 0.34),
      0.015 + (isOuter ? (i - 4) * 0.008 : -i * 0.005),
      -0.06 + t * 0.16
    );
    holder.rotation.order = 'YXZ';
    holder.rotation.y = fanAngle;
    holder.rotation.z = isOuter ? 0.02 + (t - 0.35) * 0.16 : 0.0;
    holder.scale.set(lenScale, 1.0, isOuter ? 0.82 : 1.02);

    const blade = new THREE.Mesh(
      isOuter ? outerPrimGeo : innerPrimGeo,
      mats.flight
    );
    blade.castShadow = castShadow;
    holder.add(blade);
    wrist.add(holder);

    if (isOuter) outerTips.push(holder);
  }

  return { side, shoulder, elbow, wrist, outerTips };
}

// ---------------------------------------------------------------------------
// Main Turnaround-Accurate Winged Lion Constructor
// ---------------------------------------------------------------------------

export function buildWingedLionRig(isLowPower: boolean): WingedLionRig {
  const disposableGeos: THREE.BufferGeometry[] = [];
  const disposableMats: THREE.Material[] = [];
  const castShadow = !isLowPower;

  const textures = createWingedLionTextures(isLowPower ? 1 : 4);

  // Materials calibrated directly to the turnaround sheet
  const furMat = new THREE.MeshStandardMaterial({
    map: textures.lionFurMap,
    bumpMap: textures.lionFurBump,
    bumpScale: 0.016,
    color: 0xffffff,
    roughness: 0.80,
    metalness: 0.02,
    envMapIntensity: 0.82,
  });
  const creamFurMat = new THREE.MeshStandardMaterial({
    map: textures.lionFurMap,
    color: 0xfbe7c2,
    roughness: 0.78,
    metalness: 0.02,
    envMapIntensity: 0.85,
  });
  const muzzleMat = new THREE.MeshStandardMaterial({
    map: textures.muzzleDotsMap,
    color: 0xffffff,
    roughness: 0.76,
    metalness: 0.01,
  });
  const maneMat = new THREE.MeshStandardMaterial({
    map: textures.maneMap,
    bumpMap: textures.maneBump,
    bumpScale: 0.032,
    color: 0xffffff,
    roughness: 0.86,
    metalness: 0.02,
    side: THREE.DoubleSide,
  });
  const maneWarmMat = new THREE.MeshStandardMaterial({
    map: textures.maneMap,
    bumpMap: textures.maneBump,
    bumpScale: 0.028,
    color: 0xffd59c,
    roughness: 0.82,
    metalness: 0.02,
    side: THREE.DoubleSide,
  });
  const maneDeepMat = new THREE.MeshStandardMaterial({
    map: textures.maneMap,
    bumpMap: textures.maneBump,
    bumpScale: 0.034,
    color: 0xb37444,
    roughness: 0.88,
    metalness: 0.02,
    side: THREE.DoubleSide,
  });
  const padMat = new THREE.MeshStandardMaterial({
    color: 0x2b1d17,
    roughness: 0.72,
    metalness: 0.04,
  });
  const noseMat = new THREE.MeshStandardMaterial({
    color: 0x261512,
    roughness: 0.34,
    metalness: 0.08,
  });
  const eyelinerMat = new THREE.MeshStandardMaterial({
    color: 0x1e110a,
    roughness: 0.45,
  });
  const eyeAmberMat = new THREE.MeshStandardMaterial({
    color: 0xf4ae2a,
    emissive: 0x9b5a06,
    emissiveIntensity: 0.25,
    roughness: 0.08,
    metalness: 0.04,
  });
  const clawMat = new THREE.MeshStandardMaterial({
    color: 0x3b2c22,
    roughness: 0.36,
    metalness: 0.06,
  });
  const saddleSeatMat = new THREE.MeshStandardMaterial({
    color: 0x6f3f21,
    roughness: 0.54,
    metalness: 0.06,
  });
  const darkLeatherMat = new THREE.MeshStandardMaterial({
    map: textures.saddleLeatherMap,
    color: 0xffffff,
    roughness: 0.58,
    metalness: 0.08,
  });
  const strapLeatherMat = new THREE.MeshStandardMaterial({
    color: 0x422618,
    roughness: 0.50,
    metalness: 0.08,
  });
  const brassMat = new THREE.MeshStandardMaterial({
    color: 0xd9a748,
    metalness: 0.90,
    roughness: 0.26,
    envMapIntensity: 1.55,
  });
  const medallionMat = new THREE.MeshStandardMaterial({
    map: textures.lionMedallionMap,
    metalness: 0.80,
    roughness: 0.28,
    envMapIntensity: 1.4,
  });
  const wingPlumageMat = new THREE.MeshStandardMaterial({
    map: textures.wingPlumageMap,
    color: 0xffffff,
    roughness: 0.82,
    metalness: 0.02,
  });
  const lesserWingMat = new THREE.MeshStandardMaterial({
    map: textures.lesserCovertMap,
    alphaTest: 0.40,
    side: THREE.DoubleSide,
    roughness: 0.78,
    metalness: 0.02,
  });
  const medianWingMat = new THREE.MeshStandardMaterial({
    map: textures.medianCovertMap,
    alphaTest: 0.40,
    side: THREE.DoubleSide,
    roughness: 0.80,
    metalness: 0.02,
  });
  const flightWingMat = new THREE.MeshStandardMaterial({
    map: textures.flightFeatherMap,
    alphaTest: 0.40,
    side: THREE.DoubleSide,
    roughness: 0.82,
    metalness: 0.03,
  });

  disposableMats.push(
    furMat, creamFurMat, muzzleMat, maneMat, maneWarmMat, maneDeepMat,
    padMat, noseMat, eyelinerMat, eyeAmberMat, clawMat,
    saddleSeatMat, darkLeatherMat, strapLeatherMat, brassMat, medallionMat,
    wingPlumageMat, lesserWingMat, medianWingMat, flightWingMat
  );

  const root = new THREE.Group();
  root.name = 'WingedLionRoot';

  // Anatomically grounded lion ribcage center (withers ~1.18m, deep barrel chest bottom ~0.44m, belly tuck ~0.72m)
  const bodyPivot = new THREE.Group();
  bodyPivot.name = 'WingedLionBodyPivot';
  bodyPivot.position.set(0, 0.86, 0);
  root.add(bodyPivot);

  // ---- 1. COMPACT, DEEP-CHESTED MUSCULAR LION TORSO (real skeleton proportions!) ----
  const chestGroup = new THREE.Group();
  chestGroup.position.set(0, 0, 0);
  bodyPivot.add(chestGroup);

  const torsoGeo = buildLoftZ(
    [
      { z: -0.90, yCenter: 0.09, rx: 0.08, ryTop: 0.08, ryBot: 0.08 },
      { z: -0.80, yCenter: 0.11, rx: 0.26, ryTop: 0.19, ryBot: 0.21 },
      { z: -0.58, yCenter: 0.12, rx: 0.34, ryTop: 0.22, ryBot: 0.26, squareness: 0.22 },
      // Sleek tucked feline waist behind ribcage
      { z: -0.26, yCenter: 0.12, rx: 0.31, ryTop: 0.20, ryBot: 0.25 },
      { z: 0.04, yCenter: 0.08, rx: 0.36, ryTop: 0.24, ryBot: 0.36, squareness: 0.22 },
      // Massive deep barrel chest dropping right down beside the front elbows!
      { z: 0.38, yCenter: 0.02, rx: 0.42, ryTop: 0.30, ryBot: 0.44, squareness: 0.32 },
      { z: 0.66, yCenter: 0.02, rx: 0.40, ryTop: 0.30, ryBot: 0.42, squareness: 0.34 },
      { z: 0.84, yCenter: 0.05, rx: 0.28, ryTop: 0.23, ryBot: 0.30, squareness: 0.22 },
      { z: 0.92, yCenter: 0.06, rx: 0.08, ryTop: 0.06, ryBot: 0.06 },
    ],
    20,
    1.8,
    1.6
  );
  const bellyGeo = buildLoftZ(
    [
      { z: -0.46, yCenter: -0.06, rx: 0.12, ryTop: 0.07, ryBot: 0.07 },
      { z: -0.10, yCenter: -0.10, rx: 0.21, ryTop: 0.08, ryBot: 0.09 },
      { z: 0.34, yCenter: -0.28, rx: 0.25, ryTop: 0.10, ryBot: 0.13 },
      { z: 0.66, yCenter: -0.28, rx: 0.23, ryTop: 0.10, ryBot: 0.12 },
      { z: 0.82, yCenter: -0.14, rx: 0.09, ryTop: 0.06, ryBot: 0.06 },
    ],
    10,
    1.0,
    1.0
  );
  // Broad muscular scapula / deltoid blending front shoulders seamlessly into chest
  const shoulderGeo = new THREE.SphereGeometry(0.30, 14, 10);
  shoulderGeo.scale(0.68, 1.12, 1.18);
  disposableGeos.push(torsoGeo, bellyGeo, shoulderGeo);

  const torsoMesh = new THREE.Mesh(torsoGeo, furMat);
  torsoMesh.castShadow = castShadow;
  torsoMesh.receiveShadow = castShadow;
  chestGroup.add(torsoMesh);
  chestGroup.add(new THREE.Mesh(bellyGeo, creamFurMat));

  for (const s of [-1, 1] as const) {
    const sh = new THREE.Mesh(shoulderGeo, furMat);
    sh.position.set(s * 0.28, 0.04, 0.50);
    sh.rotation.set(-0.24, 0, s * -0.10);
    sh.castShadow = castShadow;
    chestGroup.add(sh);
  }

  // ---- 2. HIPS / ROUNDED PLUSH HAUNCHES (blending thigh smoothly into rump!) ----
  const hipsGroup = new THREE.Group();
  hipsGroup.position.set(0, 0.04, -0.56);
  bodyPivot.add(hipsGroup);

  const haunchGeo = new THREE.SphereGeometry(0.33, 14, 10);
  haunchGeo.scale(0.66, 1.16, 1.24);
  disposableGeos.push(haunchGeo);
  for (const s of [-1, 1] as const) {
    const h = new THREE.Mesh(haunchGeo, furMat);
    h.position.set(s * 0.24, 0.04, -0.02);
    h.rotation.set(0.28, 0, s * 0.06);
    h.castShadow = castShadow;
    hipsGroup.add(h);
  }

  // ---- 3. ORNATE STUDDED LEATHER SADDLE, POUCHES, LION MEDALLIONS & CHEST HARNESS ----
  const saddleGroup = new THREE.Group();
  saddleGroup.position.set(0, 0.28, 0.02);
  chestGroup.add(saddleGroup);

  // Contoured warm brown leather saddle seat + high rounded pommel & cantle
  const seatGeo = buildLoftZ(
    [
      { z: -0.34, yCenter: 0.10, rx: 0.19, ryTop: 0.08, ryBot: 0.04, squareness: 0.2 },
      { z: -0.18, yCenter: 0.04, rx: 0.25, ryTop: 0.06, ryBot: 0.05 },
      { z: 0.0, yCenter: 0.03, rx: 0.26, ryTop: 0.055, ryBot: 0.055 },
      { z: 0.18, yCenter: 0.05, rx: 0.24, ryTop: 0.06, ryBot: 0.05 },
      { z: 0.30, yCenter: 0.11, rx: 0.18, ryTop: 0.075, ryBot: 0.04 },
    ],
    14
  );
  const pommelArchGeo = new THREE.TorusGeometry(0.19, 0.042, 8, 16, Math.PI);
  const skirtGeo = new THREE.CylinderGeometry(0.39, 0.42, 0.66, 18, 1, true, -Math.PI * 0.48, Math.PI * 0.96);
  skirtGeo.rotateZ(Math.PI / 2);
  skirtGeo.rotateY(Math.PI / 2);
  const pouchGeo = new THREE.BoxGeometry(0.10, 0.22, 0.24);
  const buckleGeo = new THREE.BoxGeometry(0.035, 0.085, 0.085);
  const rivetGeo = new THREE.SphereGeometry(0.015, 6, 5);
  const medallionGeo = new THREE.CylinderGeometry(0.115, 0.115, 0.034, 18);
  medallionGeo.rotateX(Math.PI / 2);
  const smallMedGeo = new THREE.CylinderGeometry(0.078, 0.078, 0.025, 16);
  smallMedGeo.rotateZ(Math.PI / 2);
  const brassRingGeo = new THREE.TorusGeometry(0.042, 0.01, 6, 12);
  disposableGeos.push(
    seatGeo, pommelArchGeo, skirtGeo, pouchGeo, buckleGeo, rivetGeo,
    medallionGeo, smallMedGeo, brassRingGeo
  );

  const skirt = new THREE.Mesh(skirtGeo, darkLeatherMat);
  skirt.position.set(0, -0.26, -0.02);
  skirt.scale.set(1.06, 1.0, 1.0);
  saddleGroup.add(skirt);

  const seat = new THREE.Mesh(seatGeo, saddleSeatMat);
  seat.position.set(0, 0.04, 0.0);
  seat.castShadow = castShadow;
  saddleGroup.add(seat);

  const pommel = new THREE.Mesh(pommelArchGeo, saddleSeatMat);
  pommel.position.set(0, 0.02, 0.27);
  pommel.rotation.x = -0.35;
  saddleGroup.add(pommel);

  const cantle = new THREE.Mesh(pommelArchGeo, saddleSeatMat);
  cantle.position.set(0, 0.03, -0.31);
  cantle.rotation.x = 0.28;
  cantle.scale.set(1.08, 1.24, 1.0);
  saddleGroup.add(cantle);

  // Brass rivets lining saddle skirts + side lion medallions + buckled pouches
  const rivetMatrices: THREE.Matrix4[] = [];
  const tmpObj = new THREE.Object3D();
  for (const s of [-1, 1] as const) {
    const sMed = new THREE.Mesh(smallMedGeo, medallionMat);
    sMed.position.set(s * 0.40, -0.10, -0.18);
    sMed.rotation.z = s * 0.25;
    saddleGroup.add(sMed);

    const pouch = new THREE.Mesh(pouchGeo, darkLeatherMat);
    pouch.position.set(s * 0.41, -0.27, -0.02);
    pouch.rotation.z = s * 0.14;
    saddleGroup.add(pouch);

    const pBuckle = new THREE.Mesh(buckleGeo, brassMat);
    pBuckle.position.set(s * 0.465, -0.27, -0.02);
    saddleGroup.add(pBuckle);

    // Brass ring linking breastplate & reins to saddle
    const ring = new THREE.Mesh(brassRingGeo, brassMat);
    ring.position.set(s * 0.35, -0.08, 0.26);
    ring.rotation.y = Math.PI * 0.5;
    saddleGroup.add(ring);

    for (let r = 0; r < 9; r++) {
      const rz = -0.31 + (r / 8) * 0.60;
      tmpObj.position.set(s * 0.395, -0.08, rz);
      tmpObj.updateMatrix();
      rivetMatrices.push(tmpObj.matrix.clone());
      tmpObj.position.set(s * 0.425, -0.37, rz);
      tmpObj.updateMatrix();
      rivetMatrices.push(tmpObj.matrix.clone());
    }
  }
  const rivetsInst = new THREE.InstancedMesh(rivetGeo, brassMat, rivetMatrices.length);
  rivetMatrices.forEach((m, idx) => rivetsInst.setMatrixAt(idx, m));
  rivetsInst.instanceMatrix.needsUpdate = true;
  rivetsInst.computeBoundingSphere();
  saddleGroup.add(rivetsInst);

  // Curved leather girth cinch wrapping snugly around the deep ribcage
  const girthCurveL = new THREE.CatmullRomCurve3([
    new THREE.Vector3(0.39, 0.12, 0.16),
    new THREE.Vector3(0.40, -0.18, 0.18),
    new THREE.Vector3(0.22, -0.34, 0.18),
    new THREE.Vector3(0.0, -0.36, 0.18),
    new THREE.Vector3(-0.22, -0.34, 0.18),
    new THREE.Vector3(-0.40, -0.18, 0.18),
    new THREE.Vector3(-0.39, 0.12, 0.16),
  ]);
  const girthGeo = new THREE.TubeGeometry(girthCurveL, 20, 0.036, 7, false);
  disposableGeos.push(girthGeo);
  chestGroup.add(new THREE.Mesh(girthGeo, strapLeatherMat));

  // Breastplate harness sweeping broadly over deep lion chest to round GOLD LION MEDALLION
  const chestStrapL = new THREE.CatmullRomCurve3([
    new THREE.Vector3(0.35, 0.20, 0.28),
    new THREE.Vector3(0.42, 0.06, 0.56),
    new THREE.Vector3(0.26, -0.06, 0.84),
    new THREE.Vector3(0.0, -0.10, 0.94),
  ]);
  const chestStrapR = new THREE.CatmullRomCurve3([
    new THREE.Vector3(-0.35, 0.20, 0.28),
    new THREE.Vector3(-0.42, 0.06, 0.56),
    new THREE.Vector3(-0.26, -0.06, 0.84),
    new THREE.Vector3(0.0, -0.10, 0.94),
  ]);
  const cStrapGeoL = new THREE.TubeGeometry(chestStrapL, 16, 0.036, 7, false);
  const cStrapGeoR = new THREE.TubeGeometry(chestStrapR, 16, 0.036, 7, false);
  const lowerStrap = new THREE.CatmullRomCurve3([
    new THREE.Vector3(0.0, -0.12, 0.92),
    new THREE.Vector3(0.0, -0.40, 0.66),
    new THREE.Vector3(0.0, -0.36, 0.18),
  ]);
  const lStrapGeo = new THREE.TubeGeometry(lowerStrap, 12, 0.032, 6, false);
  disposableGeos.push(cStrapGeoL, cStrapGeoR, lStrapGeo);
  chestGroup.add(new THREE.Mesh(cStrapGeoL, strapLeatherMat));
  chestGroup.add(new THREE.Mesh(cStrapGeoR, strapLeatherMat));
  chestGroup.add(new THREE.Mesh(lStrapGeo, strapLeatherMat));

  const chestMedallion = new THREE.Mesh(medallionGeo, medallionMat);
  chestMedallion.position.set(0, -0.10, 0.96);
  chestMedallion.rotation.x = 0.20;
  chestGroup.add(chestMedallion);

  // ---- 4. SHORT THICK FELINE NECK + BROAD BLUNT SQUARE LION HEAD (ZERO horse muzzle!) ----
  const neck1 = new THREE.Group();
  neck1.position.set(0, 0.22, 0.56);
  chestGroup.add(neck1);

  const neck2 = new THREE.Group();
  neck2.position.set(0, 0.18, 0.28);
  neck1.add(neck2);

  const head = new THREE.Group();
  head.position.set(0, 0.08, 0.14);
  neck2.add(head);

  // Real lion skull: broad boxy forehead & cheeks + SHORT, WIDE, BLUNT square muzzle!
  const skullGeo = buildLoftZ(
    [
      { z: -0.22, yCenter: 0.02, rx: 0.21, ryTop: 0.19, ryBot: 0.16, squareness: 0.25 },
      { z: -0.02, yCenter: 0.04, rx: 0.255, ryTop: 0.205, ryBot: 0.185, squareness: 0.30 },
      // Broad strong cheek bones & wide flat brow ridge
      { z: 0.11, yCenter: 0.02, rx: 0.22, ryTop: 0.165, ryBot: 0.16, squareness: 0.35 },
      // SHORT WIDE FLAT bridge of lion nose (stays broad right to nose tip — NOT pointy!)
      { z: 0.20, yCenter: 0.0, rx: 0.155, ryTop: 0.12, ryBot: 0.11, squareness: 0.45 },
      { z: 0.27, yCenter: -0.015, rx: 0.132, ryTop: 0.095, ryBot: 0.09, squareness: 0.45 },
      { z: 0.295, yCenter: -0.02, rx: 0.068, ryTop: 0.055, ryBot: 0.05, squareness: 0.35 },
    ],
    18
  );
  // Subtle rounded feline brow bosses right over eyes
  const browGeo = new THREE.SphereGeometry(0.068, 10, 8);
  browGeo.scale(1.25, 0.72, 1.05);
  // Wide plump cream whisker pads forming iconic square feline muzzle box ("W" shape!)
  const muzzlePadGeo = new THREE.SphereGeometry(0.088, 12, 9);
  muzzlePadGeo.scale(1.06, 0.90, 1.06);
  // Wide blunt flat lion nose right on front vertical muzzle face
  const noseGeo = new THREE.ConeGeometry(0.066, 0.056, 3);
  noseGeo.rotateX(Math.PI * 0.5);
  noseGeo.rotateZ(Math.PI);
  const eyeRimGeo = new THREE.SphereGeometry(0.048, 10, 8);
  eyeRimGeo.scale(1.22, 0.80, 0.65);
  const eyeGeo = new THREE.SphereGeometry(0.038, 10, 8);
  const pupilGeo = new THREE.SphereGeometry(0.017, 8, 6);
  pupilGeo.scale(0.55, 1.0, 0.5);
  // Short strong square feline lower jaw & rounded cream chin beard tucked right under muzzle pads
  const jawGeo = buildLoftZ(
    [
      { z: -0.06, yCenter: 0, rx: 0.145, ryTop: 0.055, ryBot: 0.072, squareness: 0.25 },
      { z: 0.10, yCenter: -0.02, rx: 0.118, ryTop: 0.048, ryBot: 0.068, squareness: 0.30 },
      { z: 0.22, yCenter: -0.024, rx: 0.088, ryTop: 0.040, ryBot: 0.062, squareness: 0.35 },
    ],
    14
  );
  const chinBeardGeo = new THREE.SphereGeometry(0.082, 10, 8);
  chinBeardGeo.scale(1.12, 0.68, 0.88);
  const earOutGeo = new THREE.SphereGeometry(0.095, 10, 8);
  earOutGeo.scale(0.96, 1.04, 0.44);
  const earInGeo = new THREE.SphereGeometry(0.066, 8, 6);
  earInGeo.scale(0.84, 0.88, 0.34);
  const bitRingGeo = new THREE.TorusGeometry(0.040, 0.009, 6, 12);
  disposableGeos.push(
    skullGeo, browGeo, muzzlePadGeo, noseGeo, eyeRimGeo, eyeGeo, pupilGeo,
    jawGeo, chinBeardGeo, earOutGeo, earInGeo, bitRingGeo
  );

  const skullMesh = new THREE.Mesh(skullGeo, furMat);
  skullMesh.castShadow = castShadow;
  head.add(skullMesh);

  for (const s of [-1, 1] as const) {
    // Broad golden brow ridge
    const brow = new THREE.Mesh(browGeo, furMat);
    brow.position.set(s * 0.122, 0.105, 0.115);
    brow.rotation.z = s * -0.18;
    head.add(brow);

    // Plump wide cream whisker pads with dark follicle stippling!
    const pad = new THREE.Mesh(muzzlePadGeo, muzzleMat);
    pad.position.set(s * 0.072, -0.056, 0.225);
    head.add(pad);

    // Bold forward-facing golden-amber lion eye with crisp dark eyeliner rim!
    const rim = new THREE.Mesh(eyeRimGeo, eyelinerMat);
    rim.position.set(s * 0.126, 0.062, 0.132);
    rim.rotation.y = s * 0.26;
    head.add(rim);

    const eye = new THREE.Mesh(eyeGeo, eyeAmberMat);
    eye.position.set(s * 0.130, 0.062, 0.148);
    head.add(eye);

    const pupil = new THREE.Mesh(pupilGeo, eyelinerMat);
    pupil.position.set(s * 0.133, 0.062, 0.178);
    head.add(pupil);

    // Brass bit O-ring right at corner of feline mouth
    const bitRing = new THREE.Mesh(bitRingGeo, brassMat);
    bitRing.position.set(s * 0.148, -0.055, 0.155);
    bitRing.rotation.y = Math.PI * 0.5;
    head.add(bitRing);
  }

  const nose = new THREE.Mesh(noseGeo, noseMat);
  nose.position.set(0, -0.012, 0.295);
  nose.scale.set(1.28, 0.78, 0.78);
  head.add(nose);

  const jaw = new THREE.Group();
  jaw.position.set(0, -0.095, 0.04);
  head.add(jaw);
  jaw.add(new THREE.Mesh(jawGeo, creamFurMat));

  const chinBeard = new THREE.Mesh(chinBeardGeo, creamFurMat);
  chinBeard.position.set(0, -0.036, 0.21);
  jaw.add(chinBeard);

  // Leather Bridle refitted neatly onto the short broad lion muzzle + exact saddle brass ring!
  const nosebandCurve = new THREE.CatmullRomCurve3([
    new THREE.Vector3(0.146, -0.05, 0.155),
    new THREE.Vector3(0.136, 0.04, 0.205),
    new THREE.Vector3(0.0, 0.072, 0.228),
    new THREE.Vector3(-0.136, 0.04, 0.205),
    new THREE.Vector3(-0.146, -0.05, 0.155),
    new THREE.Vector3(0.0, -0.14, 0.185),
  ], true);
  const nosebandGeo = new THREE.TubeGeometry(nosebandCurve, 22, 0.016, 6, true);
  disposableGeos.push(nosebandGeo);
  head.add(new THREE.Mesh(nosebandGeo, strapLeatherMat));

  for (const s of [-1, 1] as const) {
    const cheek = new THREE.CatmullRomCurve3([
      new THREE.Vector3(s * 0.146, -0.05, 0.155),
      new THREE.Vector3(s * 0.21, 0.04, 0.02),
      new THREE.Vector3(s * 0.20, 0.17, -0.10),
    ]);
    const cGeo = new THREE.TubeGeometry(cheek, 10, 0.015, 6, false);
    disposableGeos.push(cGeo);
    head.add(new THREE.Mesh(cGeo, strapLeatherMat));

    // Graceful U-draped twin leather rein meeting the saddle brass ring cleanly!
    const reinCurve = new THREE.CatmullRomCurve3([
      new THREE.Vector3(s * 0.150, -0.065, 0.155),
      new THREE.Vector3(s * 0.160, -0.468, 0.114),
      new THREE.Vector3(s * 0.400, -0.428, -0.326),
      new THREE.Vector3(s * 0.350, -0.328, -0.666),
    ]);
    const rGeo = new THREE.TubeGeometry(reinCurve, 18, 0.014, 5, false);
    disposableGeos.push(rGeo);
    head.add(new THREE.Mesh(rGeo, strapLeatherMat));
  }

  // Rounded golden ears peeking cleanly out through the lush chestnut mane
  const earL = new THREE.Group();
  earL.position.set(0.20, 0.21, -0.06);
  earL.rotation.set(-0.14, 0.30, -0.32);
  head.add(earL);
  earL.add(new THREE.Mesh(earOutGeo, furMat));
  const eInL = new THREE.Mesh(earInGeo, padMat);
  eInL.position.set(0, 0, 0.018);
  earL.add(eInL);

  const earR = new THREE.Group();
  earR.position.set(-0.20, 0.21, -0.06);
  earR.rotation.set(-0.14, -0.30, 0.32);
  head.add(earR);
  earR.add(new THREE.Mesh(earOutGeo, furMat));
  const eInR = new THREE.Mesh(earInGeo, padMat);
  eInR.position.set(0, 0, 0.018);
  earR.add(eInR);

  // ---- 5. LUSH, VOLUMETRIC CHESTNUT MANE & DEEP CHEST BIB ----
  const maneBodyGeo = buildLoftZ(
    [
      { z: -0.34, yCenter: 0.14, rx: 0.39, ryTop: 0.28, ryBot: 0.28 },
      { z: -0.04, yCenter: 0.16, rx: 0.46, ryTop: 0.38, ryBot: 0.46 },
      { z: 0.24, yCenter: 0.20, rx: 0.43, ryTop: 0.39, ryBot: 0.48 },
      { z: 0.42, yCenter: 0.22, rx: 0.33, ryTop: 0.29, ryBot: 0.34 },
    ],
    18,
    2.4,
    1.8
  );
  disposableGeos.push(maneBodyGeo);
  const maneBody = new THREE.Mesh(maneBodyGeo, maneMat);
  maneBody.castShadow = castShadow;
  neck1.add(maneBody);

  // Thick sweeping chestnut chest bib covering the broad front brisket down toward the medallion
  const bibGeo = new THREE.SphereGeometry(0.36, 14, 12);
  bibGeo.scale(0.96, 1.32, 0.88);
  disposableGeos.push(bibGeo);
  const bib = new THREE.Mesh(bibGeo, maneDeepMat);
  bib.position.set(0, -0.14, 0.22);
  bib.castShadow = castShadow;
  neck1.add(bib);

  // Conforming smooth overlapping wavy locks framing round-square lion face
  const lockCrownGeo = buildManeLock(0.34, 0.23, 0.14);
  const lockFlowGeo = buildManeLock(0.58, 0.28, 0.22);
  disposableGeos.push(lockCrownGeo, lockFlowGeo);

  const downVec = new THREE.Vector3(0, -1, 0);
  const lockDir = new THREE.Vector3();
  for (let i = 0; i < 16; i++) {
    const a = (i / 16) * Math.PI * 2;
    const isBottom = Math.cos(a) < -0.4;
    const lock = new THREE.Mesh(
      lockCrownGeo,
      i % 2 === 0 ? maneWarmMat : maneMat
    );
    lock.position.set(Math.sin(a) * 0.24, 0.05 + Math.cos(a) * 0.22, -0.05);
    lockDir.set(Math.sin(a) * 0.48, Math.cos(a) * 0.42 - (isBottom ? 0.45 : 0.0), -1.08).normalize();
    lock.quaternion.setFromUnitVectors(downVec, lockDir);
    lock.scale.set(1.10, 1.0, 1.0);
    head.add(lock);
  }
  for (let i = 0; i < 18; i++) {
    const a = (i / 18) * Math.PI * 2;
    const isBottom = Math.cos(a) < -0.35;
    const lock = new THREE.Mesh(
      lockFlowGeo,
      i % 3 === 0 ? maneDeepMat : i % 3 === 1 ? maneMat : maneWarmMat
    );
    lock.position.set(Math.sin(a) * 0.36, 0.14 + Math.cos(a) * 0.33, 0.16);
    lockDir
      .set(
        Math.sin(a) * (isBottom ? 0.28 : 0.44),
        Math.cos(a) * (isBottom ? 0.85 : 0.34) - (isBottom ? 0.55 : 0.05),
        isBottom ? -0.45 : -1.16
      )
      .normalize();
    lock.quaternion.setFromUnitVectors(downVec, lockDir);
    neck1.add(lock);
  }

  // ---- 6. TRUE LION SKELETON LEGS (ZERO horse knees, ZERO skinny joints!) ----
  const pawMats = { fur: furMat, creamFur: creamFurMat, pad: padMat, claw: clawMat };

  // Front humerus: massive thick shoulder-to-elbow muscle nestled into the deep barrel chest!
  const fUpperGeo = buildLimbLoft([
    { y: 0.08, zOff: 0.0, rx: 0.19, rzFront: 0.20, rzBack: 0.21 },
    { y: -0.14, zOff: 0.01, rx: 0.165, rzFront: 0.175, rzBack: 0.195 },
    { y: -0.32, zOff: -0.01, rx: 0.14, rzFront: 0.145, rzBack: 0.165 },
    { y: -0.40, zOff: 0.0, rx: 0.125, rzFront: 0.132, rzBack: 0.145 },
  ]);
  // Front radius/ulna: strong straight vertical muscular pillar descending directly into plush paw!
  const fLowerGeo = buildLimbLoft([
    { y: 0.06, zOff: 0.0, rx: 0.126, rzFront: 0.132, rzBack: 0.140 },
    { y: -0.16, zOff: 0.01, rx: 0.112, rzFront: 0.118, rzBack: 0.120 },
    { y: -0.34, zOff: 0.01, rx: 0.100, rzFront: 0.105, rzBack: 0.106 },
    { y: -0.47, zOff: 0.01, rx: 0.104, rzFront: 0.110, rzBack: 0.108 },
  ]);
  const fElbowCapGeo = new THREE.SphereGeometry(0.135, 10, 8);
  fElbowCapGeo.scale(0.95, 1.0, 1.08);

  // Hind femur (thigh): broad sweeping lion haunch muscle flowing down-forward into stifle/knee
  const hUpperGeo = buildLimbLoft([
    { y: 0.08, zOff: 0.0, rx: 0.185, rzFront: 0.25, rzBack: 0.22 },
    { y: -0.16, zOff: 0.02, rx: 0.16, rzFront: 0.21, rzBack: 0.185 },
    { y: -0.34, zOff: 0.01, rx: 0.128, rzFront: 0.155, rzBack: 0.14 },
    { y: -0.42, zOff: 0.0, rx: 0.115, rzFront: 0.132, rzBack: 0.125 },
  ]);
  // Hind tibia (shin/calf): stout diagonal muscle sweeping back to rounded hock heel
  const hLowerGeo = buildLimbLoft([
    { y: 0.06, zOff: 0.0, rx: 0.118, rzFront: 0.132, rzBack: 0.138 },
    { y: -0.18, zOff: 0.0, rx: 0.102, rzFront: 0.112, rzBack: 0.118 },
    { y: -0.39, zOff: 0.0, rx: 0.092, rzFront: 0.098, rzBack: 0.108 },
  ]);
  const hHockCapGeo = new THREE.SphereGeometry(0.102, 10, 8);
  hHockCapGeo.scale(0.92, 1.04, 1.15);
  // Short chunky fleshy metatarsal foot dropping straight down into broad plush paw (NO thin horse cannon!)
  const hMetaGeo = buildLimbLoft([
    { y: 0.04, zOff: 0.0, rx: 0.094, rzFront: 0.100, rzBack: 0.102 },
    { y: -0.12, zOff: 0.01, rx: 0.092, rzFront: 0.098, rzBack: 0.098 },
    { y: -0.22, zOff: 0.01, rx: 0.098, rzFront: 0.104, rzBack: 0.102 },
  ]);
  disposableGeos.push(
    fUpperGeo, fLowerGeo, fElbowCapGeo,
    hUpperGeo, hLowerGeo, hHockCapGeo, hMetaGeo
  );

  // Standing world check:
  // FRONT: shoulder (y=0.88, z=0.54) -> elbow (L=0.37, a=+0.42 -> y=0.542, z=0.39)
  //        -> paw-top (L=0.45, a=-0.10 -> y=0.094, z=0.43) -> soleDepth=0.094 => y=0.000!
  const makeFrontLeg = (side: 1 | -1): LegRig => {
    const hip = new THREE.Group();
    hip.position.set(side * 0.27, 0.02, 0.54);
    bodyPivot.add(hip);
    const upper = new THREE.Group();
    hip.add(upper);
    const um = new THREE.Mesh(fUpperGeo, furMat);
    um.castShadow = castShadow;
    upper.add(um);
    const lower = new THREE.Group();
    lower.position.set(0, -0.37, 0);
    upper.add(lower);
    const eCap = new THREE.Mesh(fElbowCapGeo, furMat);
    eCap.position.set(0, 0.01, -0.02);
    lower.add(eCap);
    const lm = new THREE.Mesh(fLowerGeo, furMat);
    lm.castShadow = castShadow;
    lower.add(lm);
    const paw = buildPlushLionPaw(0.094, true, pawMats, disposableGeos, castShadow);
    paw.position.set(0, -0.45, 0);
    lower.add(paw);
    return { hip, upper, lower, paw };
  };

  // Standing world check:
  // HIND: hip (y=0.90, z=-0.56) -> knee (L=0.39, a=-0.48 -> y=0.554, z=-0.38)
  //       -> hock (L=0.37, a=+0.72 -> y=0.276, z=-0.62)
  //       -> paw-top (L=0.20, a=-0.10 -> y=0.077, z=-0.60) -> soleDepth=0.077 => y=0.000!
  const makeHindLeg = (side: 1 | -1): LegRig => {
    const hip = new THREE.Group();
    hip.position.set(side * 0.25, 0.04, -0.56);
    bodyPivot.add(hip);
    const upper = new THREE.Group();
    hip.add(upper);
    const um = new THREE.Mesh(hUpperGeo, furMat);
    um.castShadow = castShadow;
    upper.add(um);
    const lower = new THREE.Group();
    lower.position.set(0, -0.39, 0);
    upper.add(lower);
    const lm = new THREE.Mesh(hLowerGeo, furMat);
    lm.castShadow = castShadow;
    lower.add(lm);
    const ankle = new THREE.Group();
    ankle.position.set(0, -0.37, 0);
    lower.add(ankle);
    const hCap = new THREE.Mesh(hHockCapGeo, furMat);
    hCap.position.set(0, 0.015, -0.025);
    ankle.add(hCap);
    const am = new THREE.Mesh(hMetaGeo, furMat);
    am.castShadow = castShadow;
    ankle.add(am);
    const paw = buildPlushLionPaw(0.077, false, pawMats, disposableGeos, castShadow);
    paw.position.set(0, -0.20, 0);
    ankle.add(paw);
    return { hip, upper, lower, ankle, paw };
  };

  const legFL = makeFrontLeg(1);
  const legFR = makeFrontLeg(-1);
  const legHL = makeHindLeg(1);
  const legHR = makeHindLeg(-1);

  // ---- 7. LONG GOLDEN LION TAIL WITH DARK ESPRESSO TEARDROP TUFT ----
  const tailSegs: THREE.Group[] = [];
  const tailSegGeo = buildLoftZ(
    [
      { z: 0.0, yCenter: 0, rx: 0.056, ryTop: 0.056, ryBot: 0.056 },
      { z: -0.18, yCenter: 0, rx: 0.044, ryTop: 0.044, ryBot: 0.044 },
      { z: -0.32, yCenter: 0, rx: 0.036, ryTop: 0.036, ryBot: 0.036 },
    ],
    10
  );
  const tuftGeo = new THREE.SphereGeometry(0.095, 12, 9);
  tuftGeo.scale(0.84, 0.90, 1.92);
  const tuftTipGeo = new THREE.ConeGeometry(0.072, 0.16, 8);
  tuftTipGeo.rotateX(-Math.PI / 2);
  disposableGeos.push(tailSegGeo, tuftGeo, tuftTipGeo);

  let tailParent: THREE.Object3D = hipsGroup;
  for (let i = 0; i < 4; i++) {
    const seg = new THREE.Group();
    seg.position.set(0, i === 0 ? 0.14 : 0, i === 0 ? -0.34 : -0.29);
    const mesh = new THREE.Mesh(tailSegGeo, furMat);
    mesh.scale.setScalar(1 - i * 0.10);
    mesh.castShadow = castShadow;
    seg.add(mesh);
    if (i === 3) {
      const tuft = new THREE.Mesh(tuftGeo, maneDeepMat);
      tuft.position.set(0, 0, -0.34);
      tuft.castShadow = castShadow;
      seg.add(tuft);
      const tip = new THREE.Mesh(tuftTipGeo, maneMat);
      tip.position.set(0, 0, -0.48);
      seg.add(tip);
    }
    tailParent.add(seg);
    tailSegs.push(seg);
    tailParent = seg;
  }

  // ---- 8. DENSE 3-TIER GULL-ARCHED EAGLE WINGS ----
  const wingMats = {
    plumage: wingPlumageMat,
    lesser: lesserWingMat,
    median: medianWingMat,
    flight: flightWingMat,
  };
  const wingL = buildGullEagleWing(1, wingMats, disposableGeos, castShadow);
  const wingR = buildGullEagleWing(-1, wingMats, disposableGeos, castShadow);
  chestGroup.add(wingL.shoulder);
  chestGroup.add(wingR.shoulder);

  return {
    root,
    bodyPivot,
    chestGroup,
    hipsGroup,
    neck1,
    neck2,
    head,
    jaw,
    earL,
    earR,
    tailSegs,
    legFL,
    legFR,
    legHL,
    legHR,
    wingL,
    wingR,
    textures,
    disposableGeos,
    disposableMats,
    seatLiftY: -0.20,
    gaitPhase: 0,
    wingPhase: 0,
    breathPhase: 0,
    idleRustleTimer: 2.2,
    glideCycleTimer: 0,
    takeoffProgress: 0,
    riderBobY: 0,
    riderPitchX: 0,
    riderRollZ: 0,
    isGliding: false,
  };
}

// ---------------------------------------------------------------------------
// Animation State Machine
// ---------------------------------------------------------------------------

function applyFrontLeg(leg: LegRig, upperRotX: number, lowerWorldRotX: number, pawWorldRotX = 0) {
  leg.upper.rotation.x = upperRotX;
  leg.lower.rotation.x = lowerWorldRotX - upperRotX;
  leg.paw.rotation.x = pawWorldRotX - lowerWorldRotX;
}

function applyHindLeg(
  leg: LegRig,
  upperRotX: number,
  lowerWorldRotX: number,
  ankleWorldRotX: number,
  pawWorldRotX = 0
) {
  leg.upper.rotation.x = upperRotX;
  leg.lower.rotation.x = lowerWorldRotX - upperRotX;
  if (leg.ankle) {
    leg.ankle.rotation.x = ankleWorldRotX - lowerWorldRotX;
    leg.paw.rotation.x = pawWorldRotX - ankleWorldRotX;
  } else {
    leg.paw.rotation.x = pawWorldRotX - lowerWorldRotX;
  }
}

function applyWingPose(
  wing: WingSegmentRig,
  flap: number,
  sweepBack: number,
  elbowBend: number,
  elbowSweep: number,
  wristDihedral: number,
  wristSweep: number,
  twistX: number,
  tipCurl: number
) {
  const s = wing.side;
  wing.shoulder.rotation.order = 'YXZ';
  wing.shoulder.rotation.set(-twistX, s * sweepBack, s * flap);

  wing.elbow.rotation.order = 'YXZ';
  wing.elbow.rotation.set(-twistX * 0.4, s * elbowSweep, s * elbowBend);

  wing.wrist.rotation.order = 'YXZ';
  wing.wrist.rotation.set(-wristDihedral * 0.14, s * wristSweep, s * wristDihedral);

  for (let i = 0; i < wing.outerTips.length; i++) {
    const f = wing.outerTips[i];
    const t = i / Math.max(1, wing.outerTips.length - 1);
    f.rotation.z = 0.02 + t * 0.14 + tipCurl * (0.2 + t * 0.8);
  }
}

export function updateWingedLionAnimation(
  rig: WingedLionRig,
  mode: WingedLionAnimMode,
  dt: number,
  options?: {
    turnRate?: number;
    pitchInput?: number;
    summonWingSpread?: number;
  }
) {
  const turnRate = options?.turnRate ?? 0;
  const pitchInput = options?.pitchInput ?? 0;
  const summonWingSpread = options?.summonWingSpread ?? 0;

  rig.breathPhase += dt * 1.8;
  const breath = Math.sin(rig.breathPhase);

  // Mathematically grounded standing lion skeleton pose (front & hind soles strictly flush on y = 0!)
  let flU = 0.42, flL = -0.10, flP = 0.0;
  let frU = 0.42, frL = -0.10, frP = 0.0;
  let hlU = -0.48, hlL = 0.72, hlA = -0.10, hlP = 0.0;
  let hrU = -0.48, hrL = 0.72, hrA = -0.10, hrP = 0.0;

  let bodyY = 0.86 + breath * 0.008;
  let bodyPitch = 0;
  let bodyRoll = 0;
  let hipPitch = 0;
  let neckPitch = -0.12 + breath * 0.02;
  let headPitch = 0.12;
  let headYaw = Math.sin(rig.breathPhase * 0.36) * 0.04;
  let jawOpen = 0.012;

  let tailBaseX = -0.44;
  let tailWave = Math.sin(rig.breathPhase * 0.8) * 0.08;
  let tailCurl = 0.22;

  // Gull-arch turnaround wing baseline
  let flap = 0.06;
  let sweepBack = 0.06;
  let elbowBend = -0.14;
  let elbowSweep = -0.04;
  let wristDihedral = 0.08;
  let wristSweep = -0.04;
  let twistX = 0.08;
  let tipCurl = 0.08;
  rig.isGliding = false;

  if (mode === 'Idle_Spread') {
    rig.wingPhase += dt * 1.5;
    const wb = Math.sin(rig.wingPhase);
    flap = 0.06 + wb * 0.032;
    sweepBack = 0.06 + wb * 0.015;
    elbowBend = -0.14 + wb * 0.02;
    elbowSweep = -0.04;
    wristDihedral = 0.08 + Math.sin(rig.wingPhase - 0.5) * 0.028;
    wristSweep = -0.04;
    twistX = 0.10;
    tipCurl = 0.08 + wb * 0.025;
  } else if (mode === 'Idle' || mode === 'Summon' || mode === 'Dismiss') {
    rig.wingPhase += dt * 1.4;
    rig.idleRustleTimer += dt;
    const cycle = rig.idleRustleTimer % 6.2;
    const rustle =
      cycle > 3.8 && cycle < 5.3 ? Math.sin(((cycle - 3.8) / 1.5) * Math.PI) : 0;
    const spread = Math.max(rustle * 0.88, summonWingSpread);
    const wb = Math.sin(rig.wingPhase);

    flap = 0.36 - spread * 0.30 + wb * 0.03;
    sweepBack = 0.72 - spread * 0.66;
    elbowBend = -0.58 + spread * 0.44;
    elbowSweep = -0.16 + spread * 0.12;
    wristDihedral = -0.02 + spread * 0.10;
    wristSweep = 0.16 - spread * 0.20;
    twistX = 0.08 + spread * 0.02;
    tipCurl = 0.04 + spread * 0.06;
  } else if (mode === 'Walk') {
    rig.gaitPhase += dt * 3.8;
    const p = rig.gaitPhase;
    const s1 = Math.sin(p);
    const s2 = Math.sin(p + Math.PI);
    const l1 = Math.max(0, Math.cos(p));
    const l2 = Math.max(0, Math.cos(p + Math.PI));

    flU = 0.42 - s1 * 0.26; flL = -0.10 + l1 * 0.36; flP = -l1 * 0.18;
    frU = 0.42 - s2 * 0.26; frL = -0.10 + l2 * 0.36; frP = -l2 * 0.18;
    const h1 = Math.sin(p + 2.2);
    const h2 = Math.sin(p + 2.2 + Math.PI);
    const hl1 = Math.max(0, Math.cos(p + 2.2));
    const hl2 = Math.max(0, Math.cos(p + 2.2 + Math.PI));
    hlU = -0.48 - h1 * 0.22; hlL = 0.72 - hl1 * 0.28; hlA = -0.10 + hl1 * 0.22;
    hrU = -0.48 - h2 * 0.22; hrL = 0.72 - hl2 * 0.28; hrA = -0.10 + hl2 * 0.22;

    bodyY = 0.85 + Math.abs(Math.sin(p)) * 0.028;
    bodyRoll = Math.sin(p) * 0.03;
    tailWave = Math.sin(p) * 0.16;

    flap = 0.34 + Math.sin(p * 2) * 0.03;
    sweepBack = 0.72;
    elbowBend = -0.56;
    elbowSweep = -0.16;
    wristDihedral = -0.02;
    wristSweep = 0.16;
    twistX = 0.08;
  } else if (mode === 'Trot') {
    rig.gaitPhase += dt * 6.2;
    const p = rig.gaitPhase;
    const s1 = Math.sin(p);
    const s2 = Math.sin(p + Math.PI);
    const l1 = Math.max(0, Math.cos(p));
    const l2 = Math.max(0, Math.cos(p + Math.PI));

    flU = 0.40 - s1 * 0.38; flL = -0.10 + l1 * 0.48; flP = -l1 * 0.22;
    frU = 0.40 - s2 * 0.38; frL = -0.10 + l2 * 0.48; frP = -l2 * 0.22;
    hlU = -0.46 - s2 * 0.34; hlL = 0.70 - l2 * 0.36; hlA = -0.10 + l2 * 0.26;
    hrU = -0.46 - s1 * 0.34; hrL = 0.70 - l1 * 0.36; hrA = -0.10 + l1 * 0.26;

    bodyY = 0.86 + Math.abs(Math.sin(p)) * 0.07;
    bodyPitch = Math.cos(p * 2) * 0.035;
    tailWave = Math.sin(p) * 0.22;

    flap = 0.28 + Math.sin(p * 2) * 0.08;
    sweepBack = 0.58;
    elbowBend = -0.42;
    elbowSweep = -0.14;
    wristDihedral = 0.0;
    wristSweep = 0.12;
    twistX = 0.08;
  } else if (mode === 'Gallop') {
    rig.gaitPhase += dt * 8.4;
    const p = rig.gaitPhase;
    const fReach = Math.sin(p);
    const hDrive = Math.sin(p + Math.PI * 0.92);

    flU = 0.38 - fReach * 0.62; flL = -0.06 + Math.max(0, Math.cos(p)) * 0.62; flP = -0.16;
    frU = 0.38 - Math.sin(p - 0.22) * 0.62; frL = -0.06 + Math.max(0, Math.cos(p - 0.22)) * 0.62; frP = -0.16;
    hlU = -0.38 - hDrive * 0.60; hlL = 0.62 + Math.max(0, -hDrive) * 0.48; hlA = -0.12 - hDrive * 0.20;
    hrU = -0.38 - Math.sin(p + Math.PI * 0.92 - 0.20) * 0.60; hrL = 0.62 + Math.max(0, -Math.sin(p + Math.PI * 0.92 - 0.20)) * 0.48; hrA = -0.12 - hDrive * 0.20;

    bodyY = 0.89 + Math.sin(p) * 0.12;
    bodyPitch = -Math.cos(p) * 0.10;
    hipPitch = Math.cos(p) * 0.09;
    neckPitch = 0.02;
    headPitch = 0.0;
    tailBaseX = 0.02;
    tailWave = Math.sin(p) * 0.18;
    tailCurl = 0.06;

    flap = 0.18 + Math.sin(p) * 0.18;
    sweepBack = 0.42 - Math.max(0, Math.sin(p)) * 0.16;
    elbowBend = -0.26 + Math.sin(p - 0.4) * 0.14;
    elbowSweep = -0.08;
    wristDihedral = 0.06 + Math.sin(p - 0.8) * 0.12;
    wristSweep = 0.04;
  } else if (mode === 'Jump') {
    rig.wingPhase += dt * 7.2;
    const b = Math.sin(rig.wingPhase);
    flap = 0.18 + b * 0.52;
    sweepBack = 0.10;
    elbowBend = -0.14 + Math.sin(rig.wingPhase - 0.5) * 0.22;
    wristDihedral = 0.08 + Math.sin(rig.wingPhase - 0.95) * 0.26;
    bodyY = 0.96 - b * 0.09;
    bodyPitch = -0.16;
    flU = -0.34; flL = 0.54; flP = 0.34;
    frU = -0.34; frL = 0.54; frP = 0.34;
    hlU = 0.46; hlL = 0.28; hlA = 0.48; hlP = 0.32;
    hrU = 0.46; hrL = 0.28; hrA = 0.48; hrP = 0.32;
  } else if (mode === 'Takeoff') {
    rig.takeoffProgress = (rig.takeoffProgress + dt * 0.95) % 1;
    const u = rig.takeoffProgress;
    const stroke = Math.sin(u * Math.PI * 2);
    flap = 0.16 + stroke * 0.72;
    sweepBack = 0.06 + Math.max(0, -stroke) * 0.08;
    elbowBend = -0.12 + Math.sin(u * Math.PI * 2 - 0.55) * 0.28;
    wristDihedral = 0.06 + Math.sin(u * Math.PI * 2 - 1.05) * 0.32;
    twistX = 0.16 + stroke * 0.16;
    bodyPitch = -0.30 * Math.sin(Math.min(1, u * 1.35) * Math.PI * 0.7);
    bodyY = 0.96 + Math.sin(u * Math.PI) * 0.40 - stroke * 0.12;
    jawOpen = 0.24 * Math.max(0, Math.sin(u * Math.PI));

    flU = -0.14 + stroke * 0.14; flL = 0.54; flP = 0.32;
    frU = -0.14 + stroke * 0.14; frL = 0.54; frP = 0.32;
    hlU = 0.38 - stroke * 0.12; hlL = 0.86; hlA = 0.38; hlP = 0.28;
    hrU = 0.38 - stroke * 0.12; hrL = 0.86; hrA = 0.38; hrP = 0.28;
  } else if (mode === 'Fly_Hover') {
    rig.wingPhase += dt * 4.4;
    const b = Math.sin(rig.wingPhase);
    const bLag1 = Math.sin(rig.wingPhase - 0.55);
    const bLag2 = Math.sin(rig.wingPhase - 1.05);

    flap = 0.08 + b * 0.62;
    sweepBack = 0.08 + b * 0.12;
    elbowBend = -0.12 + bLag1 * 0.28;
    elbowSweep = -0.06 + bLag1 * 0.06;
    wristDihedral = 0.06 + bLag2 * 0.32;
    wristSweep = -0.06;
    twistX = 0.18 + b * 0.18;
    tipCurl = 0.14 + Math.max(0, -b) * 0.20;

    bodyY = 1.02 - b * 0.13;
    bodyPitch = -0.20 - b * 0.05;
    bodyRoll = THREE.MathUtils.clamp(turnRate * 0.24, -0.32, 0.32);
    neckPitch = 0.04;
    headPitch = 0.16;
    tailBaseX = -0.52 + b * 0.10;
    tailCurl = 0.12;

    const row = b * 0.13;
    flU = -0.14 + row; flL = 0.58 - row * 0.7; flP = 0.40;
    frU = -0.14 + row * 0.8; frL = 0.62 - row * 0.6; frP = 0.40;
    hlU = 0.12 - row * 0.8; hlL = 0.78; hlA = 0.22; hlP = 0.34;
    hrU = 0.16 - row * 0.8; hrL = 0.82; hrA = 0.24; hrP = 0.34;
  } else if (mode === 'Fly_Forward' || mode === 'Fly_Glide') {
    rig.glideCycleTimer += dt;
    const diving = pitchInput > 0.16;
    const inGlide =
      mode === 'Fly_Glide' || diving || (rig.glideCycleTimer % 5.6) > 2.85;
    rig.isGliding = inGlide;

    if (inGlide) {
      rig.wingPhase += dt * 2.1;
      const m = Math.sin(rig.wingPhase);
      flap = 0.04 + m * 0.025;
      sweepBack = 0.06 + (diving ? 0.20 : 0);
      elbowBend = -0.12 + m * 0.018;
      wristDihedral = 0.08 + Math.sin(rig.wingPhase * 1.4) * 0.026;
      twistX = 0.04 + pitchInput * 0.12;
      tipCurl = 0.24 + m * 0.03;
      bodyY = 0.96 + Math.sin(rig.wingPhase * 0.8) * 0.07;
    } else {
      rig.wingPhase += dt * 5.2;
      const b = Math.sin(rig.wingPhase);
      const bLag1 = Math.sin(rig.wingPhase - 0.54);
      const bLag2 = Math.sin(rig.wingPhase - 1.06);
      flap = 0.02 + b * 0.66;
      sweepBack = 0.10 + b * 0.12;
      elbowBend = -0.12 + bLag1 * 0.28;
      wristDihedral = 0.06 + bLag2 * 0.32;
      twistX = 0.06 + b * 0.18;
      tipCurl = 0.16 + Math.max(0, -b) * 0.20;
      bodyY = 0.94 - b * 0.11;
    }

    bodyPitch = THREE.MathUtils.clamp(0.08 + pitchInput * 0.42, -0.45, 0.48);
    bodyRoll = THREE.MathUtils.clamp(turnRate * 0.42, -0.48, 0.48);
    neckPitch = 0.04;
    headPitch = -0.06;
    tailBaseX = 0.06;
    tailCurl = 0.04;

    const tuckBob = inGlide ? 0 : Math.sin(rig.wingPhase) * 0.06;
    flU = 0.88 + tuckBob; flL = 0.56; flP = 0.44;
    frU = 0.88 + tuckBob; frL = 0.56; frP = 0.44;
    hlU = 0.92 - tuckBob; hlL = 0.94; hlA = 0.58; hlP = 0.46;
    hrU = 0.92 - tuckBob; hrL = 0.94; hrA = 0.58; hrP = 0.46;
  }

  const k = Math.min(1, dt * 9.0);
  rig.bodyPivot.position.y = THREE.MathUtils.lerp(rig.bodyPivot.position.y, bodyY, k);
  rig.bodyPivot.rotation.x = THREE.MathUtils.lerp(rig.bodyPivot.rotation.x, bodyPitch, k);
  rig.bodyPivot.rotation.z = THREE.MathUtils.lerp(rig.bodyPivot.rotation.z, bodyRoll, k);
  rig.hipsGroup.rotation.x = THREE.MathUtils.lerp(rig.hipsGroup.rotation.x, hipPitch, k);
  rig.neck1.rotation.x = THREE.MathUtils.lerp(rig.neck1.rotation.x, neckPitch, k);
  rig.head.rotation.x = THREE.MathUtils.lerp(rig.head.rotation.x, headPitch, k);
  rig.head.rotation.y = THREE.MathUtils.lerp(rig.head.rotation.y, headYaw, k);
  rig.jaw.rotation.x = THREE.MathUtils.lerp(rig.jaw.rotation.x, jawOpen, k);

  const twitch = Math.pow(Math.max(0, Math.sin(rig.breathPhase * 1.9 + 1.2)), 14) * 0.18;
  rig.earL.rotation.z = -0.32 - twitch;
  rig.earR.rotation.z = 0.32;

  for (let i = 0; i < rig.tailSegs.length; i++) {
    const seg = rig.tailSegs[i];
    if (i === 0) seg.rotation.x = THREE.MathUtils.lerp(seg.rotation.x, tailBaseX, k);
    else if (i === 1) seg.rotation.x = THREE.MathUtils.lerp(seg.rotation.x, -0.04, k);
    else seg.rotation.x = THREE.MathUtils.lerp(seg.rotation.x, tailCurl, k);
    seg.rotation.y =
      Math.sin(rig.breathPhase * 1.1 - i * 0.65) * 0.03 + tailWave * (0.35 + i * 0.22);
  }

  applyFrontLeg(rig.legFL, flU, flL, flP);
  applyFrontLeg(rig.legFR, frU, frL, frP);
  applyHindLeg(rig.legHL, hlU, hlL, hlA, hlP);
  applyHindLeg(rig.legHR, hrU, hrL, hrA, hrP);

  const bankTilt = rig.bodyPivot.rotation.z * 0.22;
  applyWingPose(rig.wingL, flap - bankTilt, sweepBack, elbowBend, elbowSweep, wristDihedral, wristSweep, twistX, tipCurl);
  applyWingPose(rig.wingR, flap + bankTilt, sweepBack, elbowBend, elbowSweep, wristDihedral, wristSweep, twistX, tipCurl);

  rig.riderBobY = rig.bodyPivot.position.y - 0.86;
  rig.riderPitchX = rig.bodyPivot.rotation.x;
  rig.riderRollZ = rig.bodyPivot.rotation.z;
}

export function disposeWingedLionRig(rig: WingedLionRig) {
  rig.textures.dispose();
  rig.disposableGeos.forEach((g) => g.dispose());
  rig.disposableMats.forEach((m) => m.dispose());
}

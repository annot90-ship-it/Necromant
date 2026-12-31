import * as THREE from 'three';
import { buildLionSkin } from './lionBody';
import { createWingedLionTextures, WingedLionTextureSet } from './wingedLionTextures';

/**
 * Shared mobile / software-WebGL capability check used across previews and game engine
 * so phones never stall from oversized pixel ratios, shadow maps, or eager multi-model loads.
 */
export function detectSoftwareGl(
  existingGl?: WebGLRenderingContext | WebGL2RenderingContext | null
): boolean {
  try {
    let gl: WebGLRenderingContext | WebGL2RenderingContext | null = existingGl ?? null;
    let ownsContext = false;
    if (!gl) {
      const probe = document.createElement('canvas');
      gl = probe.getContext('webgl2') || probe.getContext('webgl');
      ownsContext = true;
    }
    if (!gl) return true;
    const ext = gl.getExtension('WEBGL_debug_renderer_info');
    const param = ext ? ext.UNMASKED_RENDERER_WEBGL : gl.RENDERER;
    const gpu = String(gl.getParameter(param));
    if (ownsContext) {
      gl.getExtension('WEBGL_lose_context')?.loseContext();
    }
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
  foldedWings: THREE.Group[];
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
  shoulder.position.set(side * 0.27, 0.3, 0.34);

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

// Углы звеньев хвоста в стойке: вниз от крупа и мягкий подъём к кисточке
const TAIL_REST = [-0.75, -0.25, -0.1, 0.05, 0.15, 0.22, 0.28, 0.25];

export function buildWingedLionRig(isLowPower: boolean): WingedLionRig {
  const disposableGeos: THREE.BufferGeometry[] = [];
  const disposableMats: THREE.Material[] = [];
  const castShadow = !isLowPower;

  const textures = createWingedLionTextures(isLowPower ? 1 : 4);

  // Materials calibrated directly to the turnaround sheet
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

  disposableMats.push(wingPlumageMat, lesserWingMat, medianWingMat, flightWingMat);

  const root = new THREE.Group();
  root.name = 'WingedLionRoot';

  // Anatomically grounded lion ribcage center (withers ~1.18m, deep barrel chest bottom ~0.44m, belly tuck ~0.72m)
  const bodyPivot = new THREE.Group();
  bodyPivot.name = 'WingedLionBodyPivot';
  bodyPivot.position.set(0, 0.86, 0);
  root.add(bodyPivot);

  // ---- 1-7. СКЕЛЕТ (суставы) и цельная шкура поверх него — см. lionBody.ts ----
  const group = (parent: THREE.Object3D, x = 0, y = 0, z = 0) => {
    const g = new THREE.Group();
    g.position.set(x, y, z);
    parent.add(g);
    return g;
  };
  const chestGroup = group(bodyPivot);
  const hipsGroup = group(bodyPivot, 0, 0.04, -0.66);
  const neck1 = group(chestGroup, 0, 0.22, 0.56);
  const neck2 = group(neck1, 0, 0.24, 0.18);
  const head = group(neck2, 0, 0.14, 0.13);
  const jaw = group(head, 0, -0.08, 0.02);
  const earL = group(head, 0.163, 0.186, -0.024);
  const earR = group(head, -0.163, 0.186, -0.024);

  const makeLeg = (side: 1 | -1, front: boolean): LegRig => {
    const hip = group(bodyPivot, side * 0.22, front ? 0.04 : 0.1, front ? 0.58 : -0.66);
    const upper = group(hip);
    const lower = group(upper, 0, front ? -0.37 : -0.39, 0);
    if (front) return { hip, upper, lower, paw: group(lower, 0, -0.45, 0) };
    const ankle = group(lower, 0, -0.37, 0);
    return { hip, upper, lower, ankle, paw: group(ankle, 0, -0.2, 0) };
  };
  const legFL = makeLeg(1, true);
  const legFR = makeLeg(-1, true);
  const legHL = makeLeg(1, false);
  const legHR = makeLeg(-1, false);

  const tailSegs: THREE.Group[] = [];
  let tailParent: THREE.Object3D = hipsGroup;
  for (let i = 0; i < TAIL_REST.length; i++) {
    const seg = group(tailParent, 0, i === 0 ? 0.05 : 0, i === 0 ? -0.24 : -0.14);
    tailSegs.push(seg);
    tailParent = seg;
  }

  // Поза привязки = стойка из updateWingedLionAnimation
  applyFrontLeg(legFL, 0.25, -0.04);
  applyFrontLeg(legFR, 0.25, -0.04);
  applyHindLeg(legHL, -0.36, 0.55, -0.06);
  applyHindLeg(legHR, -0.36, 0.55, -0.06);
  tailSegs.forEach((t, i) => (t.rotation.x = TAIL_REST[i]));

  const foldedWings = buildLionSkin(
    root,
    {
      chest: chestGroup, hips: hipsGroup, neck1, neck2, head, jaw, earL, earR, tail: tailSegs,
      legs: [legFL, legFR, legHL, legHR].map((l) =>
        l.ankle ? [l.upper, l.lower, l.ankle, l.paw] : [l.upper, l.lower, l.paw]),
    },
    isLowPower,
    disposableGeos,
    disposableMats,
  );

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
    foldedWings,
    textures,
    disposableGeos,
    disposableMats,
    seatLiftY: -0.2,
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

  let tailBaseX = -0.9;
  let tailWave = Math.sin(rig.breathPhase * 0.8) * 0.08;

  // Gull-arch turnaround wing baseline
  let flap = 0.06;
  let sweepBack = 0.06;
  let elbowBend = -0.14;
  let elbowSweep = -0.04;
  let wristDihedral = 0.08;
  let wristSweep = -0.04;
  let twistX = 0.08;
  let tipCurl = 0.08;
  let folded = 0; // 1 = крылья сложены
  rig.isGliding = false;

  if (mode === 'Idle_Spread') {
    rig.wingPhase += dt * 1.5;
    const wb = Math.sin(rig.wingPhase);
    flap = 0.40 + wb * 0.032;
    sweepBack = 0.30 + wb * 0.015;
    elbowBend = -0.06 + wb * 0.02;
    elbowSweep = -0.04;
    wristDihedral = 0.08 + Math.sin(rig.wingPhase - 0.5) * 0.028;
    wristSweep = -0.04;
    twistX = 0.36; // перо видно спереди, седло открыто
    tipCurl = 0.08 + wb * 0.025;
  } else if (mode === 'Idle' || mode === 'Summon' || mode === 'Dismiss') {
    rig.wingPhase += dt * 1.4;
    rig.idleRustleTimer += dt;
    const cycle = rig.idleRustleTimer % 6.2;
    const rustle =
      cycle > 3.8 && cycle < 5.3 ? Math.sin(((cycle - 3.8) / 1.5) * Math.PI) : 0;
    const spread = Math.max(rustle * 0.88, summonWingSpread);
    const wb = Math.sin(rig.wingPhase);

    flap = 0.16 - spread * 0.04 + wb * 0.03;
    sweepBack = 1.30 - spread * 1.20;
    elbowBend = -0.18 + spread * 0.04;
    elbowSweep = 0.08 - spread * 0.12;
    wristDihedral = -0.02 + spread * 0.10;
    wristSweep = 0.16 - spread * 0.20;
    twistX = 1.05 - spread * 0.69;
    folded = 1 - spread;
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
    // Львиный шаг: ЗЛ → ПЛ → ЗП → ПП, каждая лапа через четверть цикла
    const h1 = Math.sin(p + Math.PI * 0.5);
    const h2 = Math.sin(p + Math.PI * 1.5);
    const hl1 = Math.max(0, Math.cos(p + Math.PI * 0.5));
    const hl2 = Math.max(0, Math.cos(p + Math.PI * 1.5));
    hlU = -0.48 - h1 * 0.22; hlL = 0.72 - hl1 * 0.28; hlA = -0.10 + hl1 * 0.22;
    hrU = -0.48 - h2 * 0.22; hrL = 0.72 - hl2 * 0.28; hrA = -0.10 + hl2 * 0.22;

    bodyY = 0.85 + Math.abs(Math.sin(p)) * 0.028;
    bodyRoll = Math.sin(p) * 0.03;
    tailWave = Math.sin(p) * 0.16;

    flap = 0.16 + Math.sin(p * 2) * 0.03;
    sweepBack = 1.30;
    elbowBend = -0.18;
    elbowSweep = 0.08;
    folded = 1;
    wristDihedral = -0.02;
    wristSweep = 0.16;
    twistX = 1.05;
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
    // Диагональная синхронная рысь/бег льва:
    // Пара A: FL (левая передняя) + HR (правая задняя) в фазе p
    // Пара B: FR (правая передняя) + HL (левая задняя) зеркально в фазе p + Math.PI
    const pA = Math.sin(p);
    const pB = Math.sin(p + Math.PI);
    const liftA = Math.max(0, Math.cos(p));
    const liftB = Math.max(0, Math.cos(p + Math.PI));

    flU = 0.36 - pA * 0.56; flL = -0.06 + liftA * 0.58; flP = -0.14 - liftA * 0.16;
    hrU = -0.40 - pA * 0.54; hrL = 0.64 - liftA * 0.42; hrA = -0.12 + liftA * 0.24;

    frU = 0.36 - pB * 0.56; frL = -0.06 + liftB * 0.58; frP = -0.14 - liftB * 0.16;
    hlU = -0.40 - pB * 0.54; hlL = 0.64 - liftB * 0.42; hlA = -0.12 + liftB * 0.24;

    bodyY = 0.86 + Math.abs(Math.sin(p)) * 0.085;
    bodyPitch = 0.03 + Math.cos(p * 2) * 0.04;
    hipPitch = -Math.cos(p * 2) * 0.035;
    neckPitch = 0.02;
    headPitch = 0.0;
    tailBaseX = 0.04;
    tailWave = Math.sin(p) * 0.22;

    flap = 0.48 + Math.sin(p * 2) * 0.10;
    sweepBack = 0.72 + Math.sin(p * 2) * 0.05;
    elbowBend = -0.26 + Math.sin(p * 2 - 0.5) * 0.08;
    elbowSweep = -0.08;
    wristDihedral = -0.12 + Math.sin(p * 2 - 0.9) * 0.08;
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
  rig.earL.rotation.z = -twitch;
  rig.earR.rotation.z = 0;

  const stream = THREE.MathUtils.clamp(tailBaseX + 0.9, 0, 1); // в полёте хвост вытягивается
  for (let i = 0; i < rig.tailSegs.length; i++) {
    const seg = rig.tailSegs[i];
    const x = THREE.MathUtils.lerp(TAIL_REST[i], i === 0 ? -0.1 : 0.02, stream);
    seg.rotation.x = THREE.MathUtils.lerp(seg.rotation.x, x, k);
    seg.rotation.y = Math.sin(rig.breathPhase * 1.1 - i * 0.45) * 0.02 + tailWave * (0.14 + i * 0.05);
  }

  const onGround = mode !== 'Jump' && mode !== 'Takeoff' && !mode.startsWith('Fly') ? 1 : 0;
  const fu = -0.17 * onGround, fl = 0.06 * onGround, hu = 0.12 * onGround, hl = -0.17 * onGround, ha = 0.04 * onGround;
  applyFrontLeg(rig.legFL, flU + fu, flL + fl, flP);
  applyFrontLeg(rig.legFR, frU + fu, frL + fl, frP);
  applyHindLeg(rig.legHL, hlU + hu, hlL + hl, hlA + ha, hlP);
  applyHindLeg(rig.legHR, hrU + hu, hrL + hl, hrA + ha, hrP);

  // раскрытое крыло вырастает из плеча, сложенное лежит по боку
  for (const w of [rig.wingL, rig.wingR]) {
    const size = THREE.MathUtils.lerp(w.shoulder.scale.x, 0.76 * (1 - folded), k);
    w.shoulder.scale.setScalar(Math.max(0.001, size));
    w.shoulder.visible = size > 0.3;
  }
  for (const f of rig.foldedWings) f.visible = !rig.wingL.shoulder.visible;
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

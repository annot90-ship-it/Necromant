import * as THREE from 'three';
import {
  BOSS_ZONE_MIN_RADIUS,
  LAKES,
  MOB_LEVEL_SPECS,
  RIVERS,
  SAFE_ZONE_RADIUS,
  getCardinalRoadFactor,
  getRiverAngle,
  getRiverHalfWidth,
  getRiverWaterY,
  getShoreRadius,
  getZoneBorderRadius,
} from './constants';
import { ProceduralTextureSet } from './textures';

// Doubled organic continent radial mesh (0 .. 6600 m, dense near Sanctuary and shore)
const TERRAIN_RING_RADII = [
  0, 14, 28, 44, 62, 92, 130, 180, 240, 310, 385, 460, 536, 620, 720, 840,
  970, 1100, 1230, 1365, 1496, 1640, 1790, 1950, 2115, 2285, 2456, 2630, 2810,
  3000, 3200, 3416, 3600, 3790, 3985, 4180, 4376, 4565, 4755, 4950, 5145, 5336,
  5470, 5590, 5700, 5800, 5890, 5980, 6080, 6200, 6360, 6600,
] as const;
const TERRAIN_SEGMENTS = 144;
const TERRAIN_STRIDE = TERRAIN_SEGMENTS + 1;
const TERRAIN_TAU = Math.PI * 2;

const COLOR_SANCTUARY = new THREE.Color(0x64748b);
const COLOR_MEADOW_A = new THREE.Color(0x4f8a36);
const COLOR_MEADOW_B = new THREE.Color(0x3f712c);
const COLOR_COBBLE_ROAD = new THREE.Color(0x9b8662);
const COLOR_WETLAND = new THREE.Color(0x284d35);
const COLOR_FOOTHILL = new THREE.Color(0x3a613c);
const COLOR_PLATEAU = new THREE.Color(0x8897a6);
const COLOR_PLATEAU_SNOW = new THREE.Color(0xcbd5e1);
const COLOR_PEAK_ROCK = new THREE.Color(0x4c5466);
const COLOR_PEAK_SNOW = new THREE.Color(0xdbeafe);
const COLOR_COAST_GLACIER = new THREE.Color(0x385266);
const COLOR_COAST_MOSS = new THREE.Color(0x446348);
const COLOR_SAND_DRY = new THREE.Color(0xc9ad73);
const COLOR_SAND_WET = new THREE.Color(0x8a754b);
const COLOR_SHELF_TURQUOISE = new THREE.Color(0x1f7f9a);
const COLOR_DEEP_OCEAN = new THREE.Color(0x0d415c);
const COLOR_BANK_SAND = new THREE.Color(0xb69c6b);
const COLOR_BANK_MUD = new THREE.Color(0x4c533c);

let terrainVertexPositions: Float32Array | null = null;

export interface ObstacleCollider {
  x: number;
  z: number;
  radius: number;
}

export interface ArenaEnvironmentHandle {
  group: THREE.Group;
  terrainMesh: THREE.Mesh;
  emberMeshes: THREE.Mesh[];
  daisRing: THREE.Mesh;
  safeBoundaryRing: THREE.Mesh;
  resolveObstacleCollision: (pos: THREE.Vector3, entityRadius: number) => boolean;
  hasObstacleNear: (x: number, z: number, radius: number) => boolean;
  updateAtmosphere: (
    dt: number,
    playerRadius: number,
    fogEnabled: boolean,
    visibilityDistance: number,
    scene: THREE.Scene
  ) => void;
  setShadowsEnabled: (enabled: boolean) => void;
  dispose: () => void;
}

function smoothstep(edge0: number, edge1: number, x: number): number {
  const t = Math.max(0, Math.min(1, (x - edge0) / Math.max(0.0001, edge1 - edge0)));
  return t * t * (3 - 2 * t);
}

function shortestAngleDiff(a: number, b: number): number {
  let d = a - b;
  while (d > Math.PI) d -= TERRAIN_TAU;
  while (d < -Math.PI) d += TERRAIN_TAU;
  return d;
}

export function getMountainPassFactor(x: number, z: number): number {
  const theta = Math.atan2(z, x);
  return getCardinalRoadFactor(theta, 0.16);
}

interface LakeEval {
  insideFactor: number; // 0..1 carved basin
  bankFactor: number;   // 0..1 sandy/mud shore rim
  waterY: number;
  depth: number;
  swamp: boolean;
}

function evalLakesAt(x: number, z: number): LakeEval | null {
  let best: LakeEval | null = null;
  for (let i = 0; i < LAKES.length; i++) {
    const lk = LAKES[i];
    const dx = x - lk.cx;
    const dz = z - lk.cz;
    const maxR = Math.max(lk.rx, lk.rz) * 1.45;
    if (Math.abs(dx) > maxR || Math.abs(dz) > maxR) continue;

    const cs = Math.cos(lk.rot);
    const sn = Math.sin(lk.rot);
    const lx = dx * cs + dz * sn;
    const lz = -dx * sn + dz * cs;
    const th = Math.atan2(lz, lx);
    const wob =
      1.0 +
      Math.sin(th * 3.0 + 0.4) * 0.09 +
      Math.cos(th * 5.0 - 0.6) * 0.05;
    const normD = Math.hypot(lx / (lk.rx * wob), lz / (lk.rz * wob));
    if (normD > 1.32) continue;

    const inside = 1.0 - smoothstep(0.72, 1.03, normD);
    const bank = 1.0 - smoothstep(0.95, 1.32, normD);
    if (!best || inside > best.insideFactor || (inside === best.insideFactor && bank > best.bankFactor)) {
      best = {
        insideFactor: inside,
        bankFactor: bank,
        waterY: lk.waterY,
        depth: lk.depth,
        swamp: lk.swamp,
      };
    }
  }
  return best;
}

interface RiverEval {
  channelFactor: number; // 0..1 carved bed
  bankFactor: number;    // 0..1 shore strip
  waterY: number;
  depth: number;
  swamp: boolean;
}

function evalRiversAt(r: number, theta: number): RiverEval | null {
  if (r < 120 || r > 6020) return null;
  let best: RiverEval | null = null;
  for (let i = 0; i < RIVERS.length; i++) {
    const rv = RIVERS[i];
    if (r < rv.rStart - 40 || r > rv.rEnd + 40) continue;
    const a = getRiverAngle(rv, r);
    const dAng = Math.abs(shortestAngleDiff(theta, a));
    if (dAng > 0.34) continue;

    const hw = getRiverHalfWidth(rv, r);
    const dist = dAng * r;
    const bankW = hw * 1.55 + 22;
    if (dist > bankW) continue;

    const channel = 1.0 - smoothstep(hw * 0.58, hw * 1.08, dist);
    const bank = 1.0 - smoothstep(hw * 0.85, bankW, dist);
    if (!best || channel > best.channelFactor || (channel === best.channelFactor && bank > best.bankFactor)) {
      best = {
        channelFactor: channel,
        bankFactor: bank,
        waterY: getRiverWaterY(r),
        depth: rv.depth,
        swamp: rv.swamp,
      };
    }
  }
  return best;
}

/**
 * Checks whether (x, z) is near water (river or lake) to keep props/trees/rocks clear.
 */
function isNearWater(x: number, z: number, extraMargin: number): boolean {
  const r = Math.hypot(x, z);
  const theta = Math.atan2(z, x);
  if (r >= getShoreRadius(theta) - Math.max(24, extraMargin)) return true;

  for (let i = 0; i < LAKES.length; i++) {
    const lk = LAKES[i];
    const dx = x - lk.cx;
    const dz = z - lk.cz;
    const cs = Math.cos(lk.rot);
    const sn = Math.sin(lk.rot);
    const lx = dx * cs + dz * sn;
    const lz = -dx * sn + dz * cs;
    const normD = Math.hypot(lx / (lk.rx + extraMargin), lz / (lk.rz + extraMargin));
    if (normD < 1.12) return true;
  }

  for (let i = 0; i < RIVERS.length; i++) {
    const rv = RIVERS[i];
    if (r < rv.rStart - extraMargin || r > rv.rEnd + extraMargin) continue;
    const a = getRiverAngle(rv, r);
    const hw = getRiverHalfWidth(rv, r) + extraMargin;
    if (Math.abs(shortestAngleDiff(theta, a)) * r < hw) return true;
  }
  return false;
}

/**
 * Analytic organic continent heightfield synchronized with C++ WorldData.cpp (doubled scale).
 */
function analyticGroundHeightAt(x: number, z: number): number {
  const r = Math.hypot(x, z);
  if (r <= SAFE_ZONE_RADIUS + 1.5) return 0;

  const theta = Math.atan2(z, x);
  const shoreR = getShoreRadius(theta);
  const b1 = getZoneBorderRadius(536, theta, 1);
  const b2 = getZoneBorderRadius(1496, theta, 2);
  const b3 = getZoneBorderRadius(2456, theta, 3);
  const b4 = getZoneBorderRadius(3416, theta, 4);
  const b5 = getZoneBorderRadius(4376, theta, 5);
  const b6 = getZoneBorderRadius(5336, theta, 6);

  const roadZone1 = getCardinalRoadFactor(theta, 0.065);
  const mainRoad = getCardinalRoadFactor(theta, 0.04);
  const passZone5 = getCardinalRoadFactor(theta, 0.14);

  // 1. Солнечное зелёное предгорье (44..b1)
  const hillBase =
    1.1 +
    Math.sin(x * 0.018) * Math.cos(z * 0.018) * 1.9 +
    Math.sin(r * 0.024) * 0.65;
  const steppeH = hillBase * (1 - roadZone1 * 0.85) + 0.25 * roadZone1;

  // 2. Изумрудные топи / болота (b1..b2)
  const wetlandH =
    0.55 +
    Math.sin(x * 0.015) * Math.cos(z * 0.016) * 0.95 +
    Math.cos(theta * 7 + r * 0.008) * 0.4;

  // 3. Лесистые предгорья (b2..b3)
  const foothillT = smoothstep(b2, b3, r);
  const foothillH =
    0.95 +
    foothillT * 4.2 +
    Math.sin(x * 0.014) * Math.cos(z * 0.015) * 1.65;

  // 4. Снежное плато (b3..b4)
  const plateauT = smoothstep(b3, b4, r);
  const plateauH =
    5.1 +
    plateauT * 2.2 +
    Math.sin(x * 0.012 + z * 0.011) * 1.45;

  // 5. Пики Бури (b4..b5)
  const mtnSpan = Math.max(120, b5 - b4);
  const mtnU = Math.max(0, Math.min(1, (r - b4) / mtnSpan));
  const mtnEnv = Math.sin(mtnU * Math.PI);
  const ridgeCrags =
    0.6 +
    0.4 * Math.abs(Math.sin(x * 0.014 + z * 0.012)) +
    0.2 * Math.cos(x * 0.028 - z * 0.024);
  const rawPeak = 6.8 + mtnEnv * 28.0 * ridgeCrags;
  const passPathHeight = 6.6 * (1 - mtnU) + 5.2 * mtnU + Math.sin(r * 0.02) * 0.35;
  const mountainH = rawPeak * (1 - passZone5 * 0.9) + passPathHeight * (passZone5 * 0.9);

  // 6. Ледниковые берега и бухты (b5..b6)
  const coastT = smoothstep(b5, b6, r);
  const coastStart = 5.4;
  const coastH =
    coastStart * (1 - coastT) +
    1.1 * coastT +
    Math.sin(x * 0.014 + z * 0.012) * 1.15 * (1 - coastT * 0.55);

  // 7. Золотой пляж (b6..shoreR)
  const beachT = smoothstep(b6, shoreR, r);
  const beachH =
    1.1 * (1 - beachT) -
    0.34 * beachT +
    Math.sin(theta * 14 + r * 0.01) * 0.16 * (1 - beachT);

  let h: number;
  if (r < b1) {
    const w = smoothstep(SAFE_ZONE_RADIUS + 1.5, 92, r);
    const wNext = smoothstep(b1 - 90, b1, r);
    h = steppeH * w * (1 - wNext) + wetlandH * wNext;
  } else if (r < b2) {
    const wNext = smoothstep(b2 - 140, b2, r);
    h = wetlandH * (1 - wNext) + foothillH * wNext;
  } else if (r < b3) {
    const wNext = smoothstep(b3 - 150, b3, r);
    h = foothillH * (1 - wNext) + plateauH * wNext;
  } else if (r < b4) {
    const wNext = smoothstep(b4 - 160, b4, r);
    h = plateauH * (1 - wNext) + mountainH * wNext;
  } else if (r < b5) {
    const wNext = smoothstep(b5 - 160, b5, r);
    h = mountainH * (1 - wNext) + coastH * wNext;
  } else if (r < b6) {
    const wNext = smoothstep(b6 - 140, b6, r);
    h = coastH * (1 - wNext) + beachH * wNext;
  } else if (r <= shoreR + 24) {
    h = beachH;
  } else {
    const seaDrop = smoothstep(shoreR + 24, shoreR + 300, r);
    h = -0.34 - seaDrop * 4.6;
  }

  // Slight leveling along cardinal cobbled roads outside mountains
  if (r > SAFE_ZONE_RADIUS + 8 && r < shoreR - 60) {
    const roadFlat = mainRoad * 0.45 * (1 - smoothstep(b4 - 80, b4 + 120, r));
    if (roadFlat > 0.01) {
      h = h * (1 - roadFlat) + Math.max(0.28, Math.min(6.4, h)) * roadFlat;
    }
  }

  // Carve winding riverbeds
  const rv = evalRiversAt(r, theta);
  if (rv && rv.channelFactor > 0.001) {
    const bedY = rv.waterY - rv.depth;
    h = h * (1 - rv.channelFactor) + Math.min(h, bedY) * rv.channelFactor;
  }

  // Carve oriented organic lake basins
  const lk = evalLakesAt(x, z);
  if (lk && lk.insideFactor > 0.001) {
    const bedY = lk.waterY - lk.depth;
    h = h * (1 - lk.insideFactor) + Math.min(h, bedY) * lk.insideFactor;
  }

  return h;
}

function getTerrainVertexPositions(): Float32Array {
  if (terrainVertexPositions) return terrainVertexPositions;

  const positions = new Float32Array(
    TERRAIN_RING_RADII.length * TERRAIN_STRIDE * 3
  );
  for (let ring = 0; ring < TERRAIN_RING_RADII.length; ring++) {
    const radius = TERRAIN_RING_RADII[ring];
    for (let sector = 0; sector <= TERRAIN_SEGMENTS; sector++) {
      const angle = (sector / TERRAIN_SEGMENTS) * TERRAIN_TAU;
      const x = Math.cos(angle) * radius;
      const z = Math.sin(angle) * radius;
      const offset = (ring * TERRAIN_STRIDE + sector) * 3;
      positions[offset] = x;
      positions[offset + 1] = analyticGroundHeightAt(x, z);
      positions[offset + 2] = z;
    }
  }
  terrainVertexPositions = positions;
  return positions;
}

function triangleHeightAtXZ(
  x: number,
  z: number,
  ax: number, ay: number, az: number,
  bx: number, by: number, bz: number,
  cx: number, cy: number, cz: number
): number | null {
  const denominator = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
  if (Math.abs(denominator) < 1e-10) return null;

  const wa = ((bz - cz) * (x - cx) + (cx - bx) * (z - cz)) / denominator;
  const wb = ((cz - az) * (x - cx) + (ax - cx) * (z - cz)) / denominator;
  const wc = 1 - wa - wb;
  const epsilon = 1e-5;

  if (
    wa < -epsilon || wb < -epsilon || wc < -epsilon ||
    wa > 1 + epsilon || wb > 1 + epsilon || wc > 1 + epsilon
  ) {
    return null;
  }
  return wa * ay + wb * by + wc * cy;
}

export function groundHeightAt(x: number, z: number): number {
  if (!Number.isFinite(x) || !Number.isFinite(z)) return 0;
  const radius = Math.hypot(x, z);
  const lastRadius = TERRAIN_RING_RADII[TERRAIN_RING_RADII.length - 1];
  if (radius > lastRadius) return analyticGroundHeightAt(x, z);

  let low = 0;
  let high = TERRAIN_RING_RADII.length - 1;
  while (low + 1 < high) {
    const middle = (low + high) >>> 1;
    if (radius > TERRAIN_RING_RADII[middle]) low = middle;
    else high = middle;
  }
  const ring = low;

  let angle = Math.atan2(z, x);
  if (angle < 0) angle += TERRAIN_TAU;
  const sectorPosition = (angle / TERRAIN_TAU) * TERRAIN_SEGMENTS;
  const sector = Math.min(TERRAIN_SEGMENTS - 1, Math.floor(sectorPosition));
  const nextSector = sector + 1;

  const positions = getTerrainVertexPositions();
  const offsetA = (ring * TERRAIN_STRIDE + sector) * 3;
  const offsetD = (ring * TERRAIN_STRIDE + nextSector) * 3;
  const offsetB = ((ring + 1) * TERRAIN_STRIDE + sector) * 3;
  const offsetC = ((ring + 1) * TERRAIN_STRIDE + nextSector) * 3;

  const firstTriangle = triangleHeightAtXZ(
    x, z,
    positions[offsetA], positions[offsetA + 1], positions[offsetA + 2],
    positions[offsetD], positions[offsetD + 1], positions[offsetD + 2],
    positions[offsetB], positions[offsetB + 1], positions[offsetB + 2]
  );
  if (firstTriangle !== null) return firstTriangle;

  const secondTriangle = triangleHeightAtXZ(
    x, z,
    positions[offsetB], positions[offsetB + 1], positions[offsetB + 2],
    positions[offsetD], positions[offsetD + 1], positions[offsetD + 2],
    positions[offsetC], positions[offsetC + 1], positions[offsetC + 2]
  );
  return secondTriangle ?? analyticGroundHeightAt(x, z);
}

function getBiomeColor(
  r: number,
  x: number,
  z: number,
  y: number,
  out: THREE.Color
) {
  const theta = Math.atan2(z, x);
  const shoreR = getShoreRadius(theta);
  const b1 = getZoneBorderRadius(536, theta, 1);
  const b2 = getZoneBorderRadius(1496, theta, 2);
  const b3 = getZoneBorderRadius(2456, theta, 3);
  const b4 = getZoneBorderRadius(3416, theta, 4);
  const b5 = getZoneBorderRadius(4376, theta, 5);
  const b6 = getZoneBorderRadius(5336, theta, 6);

  const mainRoad = getCardinalRoadFactor(theta, 0.048);
  const passZone5 = getCardinalRoadFactor(theta, 0.14);
  const noise =
    Math.sin(x * 0.025 + z * 0.022) * 0.04 +
    Math.cos(x * 0.01 - z * 0.014) * 0.03;

  if (r <= SAFE_ZONE_RADIUS + 1.5) {
    out.copy(COLOR_SANCTUARY);
    return;
  }

  if (r <= b1) {
    const patch = 0.5 + 0.5 * Math.sin(x * 0.022 + z * 0.019);
    out.copy(COLOR_MEADOW_A).lerp(COLOR_MEADOW_B, patch * 0.55);
    out.offsetHSL(noise * 0.03, 0.04, noise * 0.35);
    out.lerp(COLOR_COBBLE_ROAD, mainRoad * 0.85);
  } else if (r <= b2) {
    out.copy(COLOR_WETLAND);
    out.offsetHSL(noise * 0.04, 0.02, noise * 0.45);
    out.lerp(COLOR_COBBLE_ROAD, mainRoad * 0.62);
  } else if (r <= b3) {
    out.copy(COLOR_FOOTHILL);
    out.offsetHSL(noise * 0.03, 0.02, noise * 0.4);
    out.lerp(COLOR_COBBLE_ROAD, mainRoad * 0.62);
  } else if (r <= b4) {
    const snow = smoothstep(5.4, 7.6, y) * 0.72;
    out.copy(COLOR_PLATEAU).lerp(COLOR_PLATEAU_SNOW, snow);
    out.offsetHSL(0, 0, noise * 0.32);
    out.lerp(COLOR_COBBLE_ROAD, mainRoad * 0.55);
  } else if (r <= b5) {
    const snow = smoothstep(14.5, 25.0, y) * (1 - passZone5 * 0.85);
    out.copy(COLOR_PEAK_ROCK).lerp(COLOR_PEAK_SNOW, snow);
    out.offsetHSL(0, 0, noise * 0.25);
    out.lerp(COLOR_COBBLE_ROAD, passZone5 * 0.52);
  } else if (r <= b6) {
    const t = smoothstep(b5, b6, r);
    out.copy(COLOR_COAST_MOSS).lerp(COLOR_COAST_GLACIER, 0.45 + 0.35 * (1 - t));
    if (t > 0.68) out.lerp(COLOR_SAND_DRY, (t - 0.68) / 0.32 * 0.75);
    out.offsetHSL(0, 0, noise * 0.28);
    out.lerp(COLOR_COBBLE_ROAD, mainRoad * 0.55);
  } else if (r <= shoreR + 18) {
    const wet = smoothstep(shoreR - 95, shoreR + 18, r);
    out.copy(COLOR_SAND_DRY).lerp(COLOR_SAND_WET, wet);
    out.offsetHSL(0, 0, noise * 0.22);
  } else {
    const deep = smoothstep(shoreR + 18, shoreR + 280, r);
    out.copy(COLOR_SHELF_TURQUOISE).lerp(COLOR_DEEP_OCEAN, deep);
  }

  // Paint sandy / mossy banks for rivers and lakes
  if (r < shoreR + 20) {
    const rv = evalRiversAt(r, theta);
    if (rv && rv.bankFactor > 0.01) {
      out.lerp(rv.swamp ? COLOR_BANK_MUD : COLOR_BANK_SAND, rv.bankFactor * 0.82);
    }
    const lk = evalLakesAt(x, z);
    if (lk && lk.bankFactor > 0.01) {
      out.lerp(lk.swamp ? COLOR_BANK_MUD : COLOR_BANK_SAND, lk.bankFactor * 0.85);
    }
  }
}

function buildPolarIslandGeometry(): THREE.BufferGeometry {
  const ringRadii = TERRAIN_RING_RADII;
  const segs = TERRAIN_SEGMENTS;
  const ringCount = ringRadii.length;
  const vertexPositions = getTerrainVertexPositions();

  const positions: number[] = [];
  const colors: number[] = [];
  const uvs: number[] = [];
  const indices: number[] = [];
  const col = new THREE.Color();

  for (let ri = 0; ri < ringCount; ri++) {
    const r = ringRadii[ri];
    for (let si = 0; si <= segs; si++) {
      const vertexOffset = (ri * TERRAIN_STRIDE + si) * 3;
      const x = vertexPositions[vertexOffset];
      const y = vertexPositions[vertexOffset + 1];
      const z = vertexPositions[vertexOffset + 2];
      positions.push(x, y, z);
      uvs.push(x * 0.02, z * 0.02);
      getBiomeColor(r, x, z, y, col);
      colors.push(col.r, col.g, col.b);
    }
  }

  const stride = segs + 1;
  for (let ri = 0; ri < ringCount - 1; ri++) {
    for (let si = 0; si < segs; si++) {
      const a = ri * stride + si;
      const b = (ri + 1) * stride + si;
      const c = (ri + 1) * stride + (si + 1);
      const d = ri * stride + (si + 1);
      indices.push(a, d, b);
      indices.push(b, d, c);
    }
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geo.setAttribute('color', new THREE.Float32BufferAttribute(colors, 3));
  geo.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

function buildRiverRibbonGeometry(riverIdx: number): THREE.BufferGeometry {
  const rv = RIVERS[riverIdx];
  const steps = 110;
  const positions: number[] = [];
  const uvs: number[] = [];
  const indices: number[] = [];

  for (let i = 0; i <= steps; i++) {
    const t = i / steps;
    const r = rv.rStart + (rv.rEnd - rv.rStart) * t;
    const ang = getRiverAngle(rv, r);
    const hw = getRiverHalfWidth(rv, r) * 1.12;
    const wy = getRiverWaterY(r) - 0.12;

    const cx = Math.cos(ang) * r;
    const cz = Math.sin(ang) * r;

    // Tangent approx via finite difference
    const rNext = Math.min(rv.rEnd, r + 14);
    const aNext = getRiverAngle(rv, rNext);
    let tx = Math.cos(aNext) * rNext - cx;
    let tz = Math.sin(aNext) * rNext - cz;
    const tLen = Math.hypot(tx, tz) || 1;
    tx /= tLen;
    tz /= tLen;
    const nx = -tz;
    const nz = tx;

    positions.push(cx - nx * hw, wy, cz - nz * hw);
    positions.push(cx + nx * hw, wy, cz + nz * hw);
    uvs.push(0, t * 28);
    uvs.push(1, t * 28);

    if (i < steps) {
      const base = i * 2;
      indices.push(base, base + 1, base + 2);
      indices.push(base + 1, base + 3, base + 2);
    }
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geo.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

function buildOrganicLakeGeometry(
  rx: number,
  rz: number,
  segs = 36
): THREE.BufferGeometry {
  const shape = new THREE.Shape();
  for (let i = 0; i <= segs; i++) {
    const th = (i / segs) * TERRAIN_TAU;
    const wob =
      1.0 +
      Math.sin(th * 3.0 + 0.4) * 0.09 +
      Math.cos(th * 5.0 - 0.6) * 0.05;
    const px = Math.cos(th) * rx * 1.04 * wob;
    const py = Math.sin(th) * rz * 1.04 * wob;
    if (i === 0) shape.moveTo(px, py);
    else shape.lineTo(px, py);
  }
  const geo = new THREE.ShapeGeometry(shape, 1);
  // Rotate so shape lies on XZ plane matching cos/sin coordinates
  geo.rotateX(Math.PI / 2);
  return geo;
}

interface ZoneFogPreset {
  color: THREE.Color;
  nearRatio: number;
  farRatio: number;
}

const ZONE_FOG_PRESETS: ZoneFogPreset[] = [
  { color: new THREE.Color(0x9ec4da), nearRatio: 0.46, farRatio: 1.15 }, // 0: Святилище
  { color: new THREE.Color(0x78a556), nearRatio: 0.72, farRatio: 1.48 }, // 1: Солнечное предгорье
  { color: new THREE.Color(0x4b7760), nearRatio: 0.38, farRatio: 0.96 }, // 2: Топи
  { color: new THREE.Color(0x638a62), nearRatio: 0.42, farRatio: 1.05 }, // 3: Предгорье
  { color: new THREE.Color(0xb4c7d9), nearRatio: 0.42, farRatio: 1.04 }, // 4: Снежное плато
  { color: new THREE.Color(0xdbe8f5), nearRatio: 0.36, farRatio: 0.96 }, // 5: Пики Бури
  { color: new THREE.Color(0x9cc0d6), nearRatio: 0.44, farRatio: 1.1 },  // 6: Ледники
  { color: new THREE.Color(0xcce8ef), nearRatio: 0.48, farRatio: 1.15 }, // 7: Цитадель / Пляж
];

function getZoneIndexForRadius(r: number): number {
  if (r <= SAFE_ZONE_RADIUS) return 0;
  for (let i = 0; i < MOB_LEVEL_SPECS.length; i++) {
    if (r <= MOB_LEVEL_SPECS[i].maxRadius + 3) return i + 1;
  }
  return 7;
}

export function createArenaEnvironment(
  textures: ProceduralTextureSet,
  shadowsEnabled: boolean,
  isLowPower = false
): ArenaEnvironmentHandle {
  const group = new THREE.Group();
  const geometries: THREE.BufferGeometry[] = [];
  const materials: THREE.Material[] = [];
  const emberMeshes: THREE.Mesh[] = [];
  const shadowReceivers: THREE.Mesh[] = [];
  const shadowCasters: THREE.Mesh[] = [];

  // Spatial collision grid (rocks, wasteland spires, walls, cottages, trees)
  const gridCellSize = 28;
  const obstacleGrid = new Map<string, ObstacleCollider[]>();
  const registerObstacle = (x: number, z: number, radius: number) => {
    const col: ObstacleCollider = { x, z, radius };
    const minCx = Math.floor((x - radius - 3) / gridCellSize);
    const maxCx = Math.floor((x + radius + 3) / gridCellSize);
    const minCz = Math.floor((z - radius - 3) / gridCellSize);
    const maxCz = Math.floor((z + radius + 3) / gridCellSize);
    for (let cx = minCx; cx <= maxCx; cx++) {
      for (let cz = minCz; cz <= maxCz; cz++) {
        const key = `${cx},${cz}`;
        let list = obstacleGrid.get(key);
        if (!list) {
          list = [];
          obstacleGrid.set(key, list);
        }
        list.push(col);
      }
    }
  };

  const resolveObstacleCollision = (
    pos: THREE.Vector3,
    entityRadius: number
  ): boolean => {
    let collided = false;
    const cx = Math.floor(pos.x / gridCellSize);
    const cz = Math.floor(pos.z / gridCellSize);
    for (let ox = -1; ox <= 1; ox++) {
      for (let oz = -1; oz <= 1; oz++) {
        const list = obstacleGrid.get(`${cx + ox},${cz + oz}`);
        if (!list) continue;
        for (let i = 0; i < list.length; i++) {
          const obs = list[i];
          const minDist = obs.radius + entityRadius;
          const dx = pos.x - obs.x;
          const dz = pos.z - obs.z;
          const distSq = dx * dx + dz * dz;
          if (distSq < minDist * minDist) {
            const dist = Math.sqrt(distSq);
            if (dist > 0.0001) {
              const push = (minDist - dist) / dist;
              pos.x += dx * push;
              pos.z += dz * push;
            } else {
              pos.x += minDist;
            }
            collided = true;
          }
        }
      }
    }
    return collided;
  };

  const hasObstacleNear = (x: number, z: number, radius: number): boolean => {
    const cx = Math.floor(x / gridCellSize);
    const cz = Math.floor(z / gridCellSize);
    for (let ox = -1; ox <= 1; ox++) {
      for (let oz = -1; oz <= 1; oz++) {
        const list = obstacleGrid.get(`${cx + ox},${cz + oz}`);
        if (!list) continue;
        for (let i = 0; i < list.length; i++) {
          const obs = list[i];
          const minDist = obs.radius + radius;
          const dx = x - obs.x;
          const dz = z - obs.z;
          if (dx * dx + dz * dz < minDist * minDist) {
            return true;
          }
        }
      }
    }
    return false;
  };

  const trackGeo = <T extends THREE.BufferGeometry>(g: T): T => {
    geometries.push(g);
    return g;
  };
  const trackMat = <T extends THREE.Material>(m: T): T => {
    materials.push(m);
    return m;
  };

  // 1. Organic continent terrain (1 draw call)
  const terrainGeo = trackGeo(buildPolarIslandGeometry());
  const terrainMat = trackMat(
    new THREE.MeshToonMaterial({
      vertexColors: true,
      gradientMap: textures.toonGradient,
    })
  );
  const terrainMesh = new THREE.Mesh(terrainGeo, terrainMat);
  terrainMesh.receiveShadow = shadowsEnabled;
  shadowReceivers.push(terrainMesh);
  group.add(terrainMesh);

  // 2. Wide ocean surface filling all organic bays & coves
  const oceanGeo = trackGeo(new THREE.CircleGeometry(9000, isLowPower ? 40 : 64));
  oceanGeo.rotateX(-Math.PI / 2);
  const oceanMat = trackMat(
    new THREE.MeshToonMaterial({
      color: 0x1680ad,
      transparent: true,
      opacity: 0.88,
      gradientMap: textures.toonGradient,
      depthWrite: false,
    })
  );
  const ocean = new THREE.Mesh(oceanGeo, oceanMat);
  ocean.position.y = -0.26;
  group.add(ocean);

  // 3. Four winding rivers with animated water flow tint
  const clearWaterMat = trackMat(
    new THREE.MeshToonMaterial({
      color: 0x26a4cf,
      transparent: true,
      opacity: 0.82,
      gradientMap: textures.toonGradient,
      side: THREE.DoubleSide,
      depthWrite: false,
    })
  );
  const swampWaterMat = trackMat(
    new THREE.MeshToonMaterial({
      color: 0x1c7564,
      transparent: true,
      opacity: 0.82,
      gradientMap: textures.toonGradient,
      side: THREE.DoubleSide,
      depthWrite: false,
    })
  );
  for (let i = 0; i < RIVERS.length; i++) {
    const rGeo = trackGeo(buildRiverRibbonGeometry(i));
    const rMesh = new THREE.Mesh(rGeo, RIVERS[i].swamp ? swampWaterMat : clearWaterMat);
    group.add(rMesh);
  }

  // 4. Eight oriented organic lakes
  for (let i = 0; i < LAKES.length; i++) {
    const lk = LAKES[i];
    const lGeo = trackGeo(buildOrganicLakeGeometry(lk.rx, lk.rz));
    const lMesh = new THREE.Mesh(lGeo, lk.swamp ? swampWaterMat : clearWaterMat);
    lMesh.position.set(lk.cx, lk.waterY - 0.14, lk.cz);
    lMesh.rotation.y = -lk.rot;
    group.add(lMesh);
  }

  // 5. Fortified WoW-style Sanctuary city (r = 44m) with 4 open gates, walls, towers & cottages
  const daisGroup = new THREE.Group();
  const plinthMat = trackMat(
    new THREE.MeshToonMaterial({
      map: textures.pillarStone,
      color: 0xe2e8f0,
      emissive: 0x273449,
      emissiveIntensity: 0.2,
      gradientMap: textures.toonGradient,
    })
  );
  const wallStoneMat = trackMat(
    new THREE.MeshToonMaterial({
      map: textures.pillarStone,
      color: 0xcbd5e1,
      gradientMap: textures.toonGradient,
    })
  );
  const roofSlateMat = trackMat(
    new THREE.MeshToonMaterial({
      color: 0x334b6b,
      gradientMap: textures.toonGradient,
    })
  );
  const timberMat = trackMat(
    new THREE.MeshToonMaterial({
      color: 0x5c3c24,
      gradientMap: textures.toonGradient,
    })
  );
  const windowGlowMat = trackMat(
    new THREE.MeshStandardMaterial({
      color: 0xfde68a,
      emissive: 0xf59e0b,
      emissiveIntensity: 1.6,
      roughness: 0.3,
    })
  );
  const rimBronzeMat = trackMat(
    new THREE.MeshToonMaterial({
      color: 0xd99b43,
      emissive: 0x451a03,
      emissiveIntensity: 0.18,
      gradientMap: textures.toonGradient,
    })
  );
  const emberMat = trackMat(
    new THREE.MeshStandardMaterial({
      color: 0xfbbf24,
      emissive: 0xf97316,
      emissiveIntensity: 2.3,
      roughness: 0.35,
    })
  );

  // Cobbled plaza floor
  const sanctuaryFloorGeo = trackGeo(new THREE.CircleGeometry(SAFE_ZONE_RADIUS, 64));
  sanctuaryFloorGeo.rotateX(-Math.PI / 2);
  const sanctuaryFloorMat = trackMat(
    new THREE.MeshToonMaterial({
      map: textures.flagstoneAlbedo,
      color: 0xcbd5e1,
      emissive: 0x1e293b,
      emissiveIntensity: 0.16,
      gradientMap: textures.toonGradient,
      polygonOffset: true,
      polygonOffsetFactor: -1,
      polygonOffsetUnits: -1,
    })
  );
  const sanctuaryFloor = new THREE.Mesh(sanctuaryFloorGeo, sanctuaryFloorMat);
  sanctuaryFloor.position.y = 0.03;
  sanctuaryFloor.receiveShadow = shadowsEnabled;
  shadowReceivers.push(sanctuaryFloor);
  daisGroup.add(sanctuaryFloor);

  // 4 cardinal stone avenues across Sanctuary out through the gates
  const aveGeo = trackGeo(new THREE.PlaneGeometry(8.5, SAFE_ZONE_RADIUS * 2.08));
  aveGeo.rotateX(-Math.PI / 2);
  const aveMat = trackMat(
    new THREE.MeshToonMaterial({
      color: 0xa69474,
      gradientMap: textures.toonGradient,
      polygonOffset: true,
      polygonOffsetFactor: -2,
      polygonOffsetUnits: -2,
    })
  );
  for (let k = 0; k < 2; k++) {
    const ave = new THREE.Mesh(aveGeo, aveMat);
    ave.position.y = 0.04;
    ave.rotation.y = k * (Math.PI / 2);
    ave.receiveShadow = shadowsEnabled;
    shadowReceivers.push(ave);
    daisGroup.add(ave);
  }

  // Central Necromancer rune dais
  const daisBaseGeo = trackGeo(new THREE.CylinderGeometry(5.2, 5.6, 0.14, 16));
  const daisBase = new THREE.Mesh(daisBaseGeo, plinthMat);
  daisBase.position.y = 0.07;
  daisBase.receiveShadow = shadowsEnabled;
  shadowReceivers.push(daisBase);
  daisGroup.add(daisBase);

  const daisTopGeo = trackGeo(new THREE.CylinderGeometry(4.6, 4.78, 0.08, 28));
  const daisTopMat = trackMat(
    new THREE.MeshToonMaterial({
      map: textures.daisRunes,
      color: 0xffffff,
      emissive: 0x0f172a,
      emissiveIntensity: 0.22,
      gradientMap: textures.toonGradient,
      polygonOffset: true,
      polygonOffsetFactor: -2,
      polygonOffsetUnits: -2,
    })
  );
  const daisTop = new THREE.Mesh(daisTopGeo, daisTopMat);
  daisTop.position.y = 0.14;
  daisTop.receiveShadow = shadowsEnabled;
  shadowReceivers.push(daisTop);
  daisGroup.add(daisTop);

  const daisRingGeo = trackGeo(new THREE.TorusGeometry(4.7, 0.08, 6, 36));
  daisRingGeo.rotateX(Math.PI / 2);
  const daisRingMat = trackMat(
    new THREE.MeshToonMaterial({
      color: 0x2dd4bf,
      emissive: 0x0f766e,
      emissiveIntensity: 0.85,
      gradientMap: textures.toonGradient,
    })
  );
  const daisRing = new THREE.Mesh(daisRingGeo, daisRingMat);
  daisRing.position.y = 0.18;
  daisGroup.add(daisRing);

  const safeRingGeo = trackGeo(
    new THREE.RingGeometry(SAFE_ZONE_RADIUS - 0.35, SAFE_ZONE_RADIUS, 72)
  );
  safeRingGeo.rotateX(-Math.PI / 2);
  const safeRingMat = trackMat(
    new THREE.MeshBasicMaterial({
      color: 0x2dd4bf,
      transparent: true,
      opacity: 0.65,
      side: THREE.DoubleSide,
      depthWrite: false,
    })
  );
  const safeBoundaryRing = new THREE.Mesh(safeRingGeo, safeRingMat);
  safeBoundaryRing.position.y = 0.06;
  daisGroup.add(safeBoundaryRing);
  group.add(daisGroup);

  // Curtain walls & 4 open gatehouses around SAFE_ZONE_RADIUS - 1.2
  const wallR = SAFE_ZONE_RADIUS - 1.2;
  const wallSegCount = 24;
  const wallBoxGeo = trackGeo(new THREE.BoxGeometry(9.6, 3.6, 1.55));
  const merlonGeo = trackGeo(new THREE.BoxGeometry(1.4, 0.75, 1.75));
  const gateLintelGeo = trackGeo(new THREE.BoxGeometry(11.6, 1.45, 2.2));
  const towerShaftGeo = trackGeo(new THREE.CylinderGeometry(1.9, 2.2, 7.6, 8));
  const towerCapGeo = trackGeo(new THREE.ConeGeometry(2.55, 2.4, 8));
  const bowlGeo = trackGeo(new THREE.CylinderGeometry(0.55, 0.3, 0.4, 8));
  const emberGeo = trackGeo(new THREE.DodecahedronGeometry(0.32, 0));

  for (let i = 0; i < wallSegCount; i++) {
    const a = ((i + 0.5) / wallSegCount) * TERRAIN_TAU;
    // Leave generous open gaps at all 4 cardinal gates (0, PI/2, PI, -PI/2)
    if (getCardinalRoadFactor(a, 0.24) > 0.25) continue;
    const wx = Math.cos(a) * wallR;
    const wz = Math.sin(a) * wallR;
    const wall = new THREE.Mesh(wallBoxGeo, wallStoneMat);
    wall.position.set(wx, 1.8, wz);
    wall.rotation.y = -a + Math.PI / 2;
    wall.castShadow = shadowsEnabled;
    wall.receiveShadow = shadowsEnabled;
    shadowCasters.push(wall);
    shadowReceivers.push(wall);
    group.add(wall);

    // Battlements along wall crest
    for (let m = -1; m <= 1; m++) {
      const merl = new THREE.Mesh(merlonGeo, plinthMat);
      merl.position.set(m * 3.1, 2.15, 0);
      wall.add(merl);
    }

    // Register collision points along each wall segment
    const tx = -Math.sin(a);
    const tz = Math.cos(a);
    registerObstacle(wx - tx * 3.0, wz - tz * 3.0, 1.45);
    registerObstacle(wx, wz, 1.45);
    registerObstacle(wx + tx * 3.0, wz + tz * 3.0, 1.45);
  }

  // 4 gatehouses with 8 flanking watchtowers (completely open doorway passage)
  for (let k = 0; k < 4; k++) {
    const ga = k * (Math.PI / 2);
    const gx = Math.cos(ga) * wallR;
    const gz = Math.sin(ga) * wallR;

    const lintel = new THREE.Mesh(gateLintelGeo, plinthMat);
    lintel.position.set(gx, 6.2, gz);
    lintel.rotation.y = -ga + Math.PI / 2;
    lintel.castShadow = shadowsEnabled;
    shadowCasters.push(lintel);
    group.add(lintel);

    for (const side of [-1, 1]) {
      const ta = ga + side * 0.145;
      const tx = Math.cos(ta) * wallR;
      const tz = Math.sin(ta) * wallR;
      registerObstacle(tx, tz, 2.25);

      const tower = new THREE.Group();
      tower.position.set(tx, 0, tz);

      const shaft = new THREE.Mesh(towerShaftGeo, wallStoneMat);
      shaft.position.y = 3.8;
      shaft.castShadow = shadowsEnabled;
      shaft.receiveShadow = shadowsEnabled;
      shadowCasters.push(shaft);
      shadowReceivers.push(shaft);
      tower.add(shaft);

      const cap = new THREE.Mesh(towerCapGeo, roofSlateMat);
      cap.position.y = 8.8;
      cap.castShadow = shadowsEnabled;
      shadowCasters.push(cap);
      tower.add(cap);

      const bowl = new THREE.Mesh(bowlGeo, rimBronzeMat);
      bowl.position.set(0, 7.65, 0);
      tower.add(bowl);

      const ember = new THREE.Mesh(emberGeo, emberMat);
      ember.position.y = 7.95;
      tower.add(ember);
      emberMeshes.push(ember);

      group.add(tower);
    }
  }

  // 4 timber-and-stone cottages tucked inside Sanctuary diagonal quadrants
  const houseBodyGeo = trackGeo(new THREE.BoxGeometry(6.8, 3.6, 5.2));
  const houseRoofGeo = trackGeo(new THREE.ConeGeometry(5.2, 2.8, 4));
  const winGeo = trackGeo(new THREE.PlaneGeometry(1.0, 1.15));
  for (let k = 0; k < 4; k++) {
    const ha = k * (Math.PI / 2) + Math.PI / 4;
    const hr = 24.5;
    const hx = Math.cos(ha) * hr;
    const hz = Math.sin(ha) * hr;
    registerObstacle(hx, hz, 3.6);

    const house = new THREE.Group();
    house.position.set(hx, 0, hz);
    house.rotation.y = -ha + Math.PI / 2;

    const body = new THREE.Mesh(houseBodyGeo, wallStoneMat);
    body.position.y = 1.8;
    body.castShadow = shadowsEnabled;
    body.receiveShadow = shadowsEnabled;
    shadowCasters.push(body);
    shadowReceivers.push(body);
    house.add(body);

    const trim = new THREE.Mesh(
      trackGeo(new THREE.BoxGeometry(7.0, 0.35, 5.4)),
      timberMat
    );
    trim.position.y = 3.55;
    house.add(trim);

    const roof = new THREE.Mesh(houseRoofGeo, roofSlateMat);
    roof.position.y = 4.95;
    roof.rotation.y = Math.PI / 4;
    roof.castShadow = shadowsEnabled;
    shadowCasters.push(roof);
    house.add(roof);

    for (const wx of [-1.8, 1.8]) {
      const win = new THREE.Mesh(winGeo, windowGlowMat);
      win.position.set(wx, 1.95, 2.63);
      house.add(win);
    }

    group.add(house);
  }

  // 8 streetlamps flanking the inner plaza avenues
  const lampPostGeo = trackGeo(new THREE.CylinderGeometry(0.11, 0.16, 3.8, 6));
  const lampOrbGeo = trackGeo(new THREE.DodecahedronGeometry(0.24, 0));
  for (let k = 0; k < 8; k++) {
    const la = (k / 8) * TERRAIN_TAU + Math.PI / 8;
    const lx = Math.cos(la) * 14.2;
    const lz = Math.sin(la) * 14.2;
    const post = new THREE.Mesh(lampPostGeo, timberMat);
    post.position.set(lx, 1.9, lz);
    group.add(post);

    const orb = new THREE.Mesh(lampOrbGeo, emberMat);
    orb.position.set(lx, 3.92, lz);
    group.add(orb);
    emberMeshes.push(orb);
  }

  // 6. Organic biome contour ribbons matching World Map / Minimap
  const addOrganicBoundaryLine = (
    zoneIdx: number,
    baseRadius: number,
    color: number,
    opacity: number
  ) => {
    const segs = 160;
    const pts: number[] = [];
    for (let i = 0; i < segs; i++) {
      const a = (i / segs) * TERRAIN_TAU;
      const rr =
        zoneIdx === 7
          ? getShoreRadius(a)
          : getZoneBorderRadius(baseRadius, a, zoneIdx);
      const x = Math.cos(a) * rr;
      const z = Math.sin(a) * rr;
      pts.push(x, groundHeightAt(x, z) + 0.35, z);
    }
    const lineGeo = trackGeo(new THREE.BufferGeometry());
    lineGeo.setAttribute('position', new THREE.Float32BufferAttribute(pts, 3));
    const lineMat = trackMat(
      new THREE.LineBasicMaterial({
        color,
        transparent: true,
        opacity,
      })
    );
    group.add(new THREE.LineLoop(lineGeo, lineMat));
  };

  MOB_LEVEL_SPECS.forEach((spec) => {
    addOrganicBoundaryLine(spec.level, spec.maxRadius, spec.accentColor, 0.36);
  });
  addOrganicBoundaryLine(6, BOSS_ZONE_MIN_RADIUS, 0xf59e0b, 0.52);

  // 7. Instanced organic nature props: airy WoW-style groves, pines, rocks & mountain spires
  const dummy = new THREE.Object3D();
  const tint = new THREE.Color();

  // 7a. Airy deciduous + pine groves placed in natural spaced clusters (skip water/roads/city)
  const treePositions: { x: number; z: number; y: number; sc: number; isPine: boolean; tintVal: number }[] = [];
  let seed = 1337;
  const rand = () => {
    seed = (seed * 16807) % 2147483647;
    return (seed - 1) / 2147483646;
  };

  const addGroveCluster = (
    countClusters: number,
    minR: number,
    maxR: number,
    isPineProb: number,
    skipPasses: boolean
  ) => {
    for (let c = 0; c < countClusters; c++) {
      const baseA = rand() * TERRAIN_TAU;
      const baseR = minR + rand() * (maxR - minR);
      if (getCardinalRoadFactor(baseA, 0.14) > 0.15) continue;
      if (skipPasses && getCardinalRoadFactor(baseA, 0.2) > 0.15) continue;
      const cx = Math.cos(baseA) * baseR;
      const cz = Math.sin(baseA) * baseR;
      if (isNearWater(cx, cz, 26)) continue;

      const treesInCluster = 2 + Math.floor(rand() * 3); // airy 2–4 tree groves
      for (let t = 0; t < treesInCluster; t++) {
        const oa = rand() * TERRAIN_TAU;
        const od = 9 + rand() * 18;
        const tx = cx + Math.cos(oa) * od;
        const tz = cz + Math.sin(oa) * od;
        const tr = Math.hypot(tx, tz);
        const ta = Math.atan2(tz, tx);
        if (tr < SAFE_ZONE_RADIUS + 14) continue;
        if (getCardinalRoadFactor(ta, 0.08) > 0.18) continue;
        if (isNearWater(tx, tz, 18)) continue;
        const ty = groundHeightAt(tx, tz);
        if (ty < 0.22 || ty > 16.5) continue;
        treePositions.push({
          x: tx,
          z: tz,
          y: ty,
          sc: 0.85 + rand() * 0.72,
          isPine: rand() < isPineProb,
          tintVal: rand(),
        });
      }
    }
  };

  const treeScale = isLowPower ? 0.36 : 0.65;
  addGroveCluster(Math.round(75 * treeScale), 68, 515, 0.28, false);     // Zone 1 sunlit meadows
  addGroveCluster(Math.round(110 * treeScale), 560, 1460, 0.52, false);  // Zone 2 emerald wetlands
  addGroveCluster(Math.round(135 * treeScale), 1540, 2410, 0.65, false); // Zone 3 wooded foothills
  addGroveCluster(Math.round(95 * treeScale), 2520, 3320, 0.88, false);  // Zone 4 snow plateau pines
  addGroveCluster(Math.round(95 * treeScale), 4440, 5260, 0.92, true);   // Zone 6 coastal pines

  if (treePositions.length > 0) {
    const trunkGeo = trackGeo(new THREE.CylinderGeometry(0.32, 0.54, 4.4, 6));
    const trunkMat = trackMat(
      new THREE.MeshToonMaterial({
        color: 0x6b472a,
        gradientMap: textures.toonGradient,
      })
    );
    const trunks = new THREE.InstancedMesh(trunkGeo, trunkMat, treePositions.length);

    const oakCount = treePositions.filter((t) => !t.isPine).length;
    const pineCount = treePositions.length - oakCount;

    const oakCrownGeo = trackGeo(new THREE.DodecahedronGeometry(2.85, 0));
    const oakCrownMat = trackMat(
      new THREE.MeshToonMaterial({
        color: 0xffffff,
        gradientMap: textures.toonGradient,
      })
    );
    const oakCrowns =
      oakCount > 0
        ? new THREE.InstancedMesh(oakCrownGeo, oakCrownMat, oakCount)
        : null;

    const pineGeo = trackGeo(new THREE.ConeGeometry(2.6, 6.8, 7));
    const pineMat = trackMat(
      new THREE.MeshToonMaterial({
        color: 0xffffff,
        gradientMap: textures.toonGradient,
      })
    );
    const pines =
      pineCount > 0
        ? new THREE.InstancedMesh(pineGeo, pineMat, pineCount)
        : null;

    let oi = 0;
    let pi = 0;
    for (let i = 0; i < treePositions.length; i++) {
      const tp = treePositions[i];
      dummy.position.set(tp.x, tp.y + 1.8 * tp.sc, tp.z);
      dummy.rotation.set(0, tp.tintVal * TERRAIN_TAU, 0);
      dummy.scale.set(tp.sc, tp.sc, tp.sc);
      dummy.updateMatrix();
      trunks.setMatrixAt(i, dummy.matrix);

      registerObstacle(tp.x, tp.z, 0.68 * tp.sc);

      if (!tp.isPine && oakCrowns) {
        dummy.position.set(tp.x, tp.y + 4.9 * tp.sc, tp.z);
        dummy.rotation.set(tp.tintVal * 0.3, tp.tintVal * TERRAIN_TAU, 0);
        dummy.scale.set(tp.sc * 1.15, tp.sc * 0.88, tp.sc * 1.08);
        dummy.updateMatrix();
        oakCrowns.setMatrixAt(oi, dummy.matrix);
        tint.setRGB(
          0.24 + tp.tintVal * 0.14,
          0.48 + tp.tintVal * 0.16,
          0.18 + tp.tintVal * 0.08
        );
        oakCrowns.setColorAt(oi, tint);
        oi++;
      } else if (tp.isPine && pines) {
        dummy.position.set(tp.x, tp.y + 5.7 * tp.sc, tp.z);
        dummy.rotation.set(0, tp.tintVal * TERRAIN_TAU, 0);
        dummy.scale.set(tp.sc, tp.sc * (1.05 + tp.tintVal * 0.25), tp.sc);
        dummy.updateMatrix();
        pines.setMatrixAt(pi, dummy.matrix);
        const snowy = tp.y > 4.8 ? 0.22 : 0;
        tint.setRGB(
          0.16 + snowy + tp.tintVal * 0.08,
          0.36 + snowy + tp.tintVal * 0.12,
          0.24 + snowy * 1.15 + tp.tintVal * 0.06
        );
        pines.setColorAt(pi, tint);
        pi++;
      }
    }

    trunks.computeBoundingSphere();
    group.add(trunks);
    if (oakCrowns) {
      oakCrowns.computeBoundingSphere();
      group.add(oakCrowns);
    }
    if (pines) {
      pines.computeBoundingSphere();
      group.add(pines);
    }
  }

  // 7b. Storm Peak rocky crags & scattered boulders (skip water/roads/city)
  const rockData: { x: number; z: number; y: number; sx: number; sy: number; sz: number; a: number; shade: number }[] = [];
  const rockTargetCount = isLowPower ? 180 : 360;
  for (let i = 0; i < rockTargetCount; i++) {
    const bucket = i % 6;
    let r: number;
    let baseShade: number;
    const a = rand() * TERRAIN_TAU;

    if (bucket === 0) {
      r = 68 + rand() * 440;
      if (getCardinalRoadFactor(a, 0.11) > 0.15) continue;
      baseShade = 0.56;
    } else if (bucket === 1) {
      r = 560 + rand() * 880;
      baseShade = 0.44;
    } else if (bucket === 2) {
      r = 1520 + rand() * 900;
      baseShade = 0.46;
    } else if (bucket === 3) {
      r = 2500 + rand() * 880;
      baseShade = 0.58;
    } else if (bucket === 4) {
      r = 3450 + rand() * 900;
      if (getCardinalRoadFactor(a, 0.18) > 0.2) continue;
      baseShade = 0.64;
    } else {
      r = 4420 + rand() * 860;
      baseShade = 0.54;
    }

    const rx = Math.cos(a) * r;
    const rz = Math.sin(a) * r;
    if (isNearWater(rx, rz, 14)) continue;
    const ry = groundHeightAt(rx, rz);
    if (ry < 0.08) continue;

    const sx = 1.4 + rand() * 2.2;
    const sy = 0.85 + rand() * 1.4;
    const sz = 1.35 + rand() * 2.1;
    rockData.push({
      x: rx,
      z: rz,
      y: ry,
      sx,
      sy,
      sz,
      a,
      shade: baseShade + rand() * 0.14,
    });
  }

  if (rockData.length > 0) {
    const rockGeo = trackGeo(new THREE.DodecahedronGeometry(1.0, 0));
    const rockMat = trackMat(
      new THREE.MeshToonMaterial({
        color: 0xffffff,
        gradientMap: textures.toonGradient,
      })
    );
    const rocks = new THREE.InstancedMesh(rockGeo, rockMat, rockData.length);
    for (let i = 0; i < rockData.length; i++) {
      const rk = rockData[i];
      dummy.position.set(rk.x, rk.y + rk.sy * 0.36, rk.z);
      dummy.rotation.set(rand() * 0.35, rk.a, rand() * 0.35);
      dummy.scale.set(rk.sx, rk.sy, rk.sz);
      dummy.updateMatrix();
      rocks.setMatrixAt(i, dummy.matrix);
      registerObstacle(rk.x, rk.z, Math.max(rk.sx, rk.sz) * 0.82);

      tint.setRGB(rk.shade, rk.shade * 1.03, rk.shade * 1.08);
      rocks.setColorAt(i, tint);
    }
    rocks.computeBoundingSphere();
    group.add(rocks);
  }

  let activeFog: THREE.Fog | null = null;
  let currentFogNear = 42;
  let currentFogFar = 96;
  const currentFogTint = new THREE.Color(0x78a556);
  const tmpFogColor = new THREE.Color();
  let waterAnimTime = 0;

  const updateAtmosphere: ArenaEnvironmentHandle['updateAtmosphere'] = (
    dt,
    playerRadius,
    fogEnabled,
    visibilityDistance,
    scene
  ) => {
    waterAnimTime += dt;
    const pulse = 0.78 + Math.sin(waterAnimTime * 1.8) * 0.05;
    clearWaterMat.opacity = pulse;
    swampWaterMat.opacity = pulse;

    if (!fogEnabled) {
      if (scene.fog !== null) scene.fog = null;
      return;
    }

    const preset = ZONE_FOG_PRESETS[getZoneIndexForRadius(playerRadius)];
    const fogRangeBase = Math.max(54, Math.min(185, visibilityDistance));
    const targetNear = fogRangeBase * preset.nearRatio;
    const targetFar = Math.max(targetNear + 28, fogRangeBase * preset.farRatio);
    const lerpFactor = Math.min(1, dt * 1.8);

    currentFogTint.lerp(preset.color, lerpFactor);
    currentFogNear += (targetNear - currentFogNear) * lerpFactor;
    currentFogFar += (targetFar - currentFogFar) * lerpFactor;
    tmpFogColor.copy(currentFogTint);

    if (!activeFog) {
      activeFog = new THREE.Fog(tmpFogColor, currentFogNear, currentFogFar);
    } else {
      activeFog.color.copy(tmpFogColor);
      activeFog.near = currentFogNear;
      activeFog.far = currentFogFar;
    }
    if (scene.fog !== activeFog) scene.fog = activeFog;
  };

  return {
    group,
    terrainMesh,
    emberMeshes,
    daisRing,
    safeBoundaryRing,
    resolveObstacleCollision,
    hasObstacleNear,
    updateAtmosphere,
    setShadowsEnabled: (enabled: boolean) => {
      shadowReceivers.forEach((m) => {
        m.receiveShadow = enabled;
      });
      shadowCasters.forEach((m) => {
        m.castShadow = enabled;
      });
    },
    dispose: () => {
      geometries.forEach((g) => g.dispose());
      materials.forEach((m) => m.dispose());
    },
  };
}

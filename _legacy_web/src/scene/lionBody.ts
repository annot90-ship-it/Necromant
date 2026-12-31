import * as THREE from 'three';

/**
 * Цельная шкура льва: тело задано «мясом» вокруг костей (эллипсоиды и конусные капсулы),
 * сливается в одну поверхность и привязывается к суставам рига (skinning).
 * Все координаты ниже — в позе стойки, метры, +Z вперёд.
 */
type V = [number, number, number];
interface Prim { bone: number; col: THREE.Color; k: number; d: (x: number, y: number, z: number) => number }

export interface LionBones {
  chest: THREE.Object3D; hips: THREE.Object3D; neck1: THREE.Object3D; neck2: THREE.Object3D;
  head: THREE.Object3D; jaw: THREE.Object3D; earL: THREE.Object3D; earR: THREE.Object3D;
  tail: THREE.Object3D[];
  /** FL, FR, HL, HR: upper, lower, (ankle), paw */
  legs: THREE.Object3D[][];
}

const TAN = new THREE.Color(0xb9762a);
const CREAM = new THREE.Color(0xf1dcae);
const MANE = new THREE.Color(0x7a3a14);
const MANE_LIGHT = new THREE.Color(0xa4561d);
const MANE_DARK = new THREE.Color(0x3a1b0c);

const smin = (a: number, b: number, k: number) => {
  const h = Math.max(k - Math.abs(a - b), 0) / k;
  return Math.min(a, b) - h * h * k * 0.25;
};

function ell(bone: number, c: V, r: V, col = TAN, k = 0.07): Prim {
  return { bone, col, k, d: (x, y, z) => {
    const px = (x - c[0]) / r[0], py = (y - c[1]) / r[1], pz = (z - c[2]) / r[2];
    const k0 = Math.sqrt(px * px + py * py + pz * pz);
    const k1 = Math.sqrt((px / r[0]) ** 2 + (py / r[1]) ** 2 + (pz / r[2]) ** 2);
    return k1 > 0 ? (k0 * (k0 - 1)) / k1 : -Math.min(...r);
  } };
}

function cap(bone: number, a: V, b: V, ra: number, rb: number, col = TAN, k = 0.06): Prim {
  const bx = b[0] - a[0], by = b[1] - a[1], bz = b[2] - a[2];
  const len2 = bx * bx + by * by + bz * bz;
  return { bone, col, k, d: (x, y, z) => {
    const px = x - a[0], py = y - a[1], pz = z - a[2];
    const t = Math.max(0, Math.min(1, (px * bx + py * by + pz * bz) / len2));
    const dx = px - bx * t, dy = py - by * t, dz = pz - bz * t;
    return Math.sqrt(dx * dx + dy * dy + dz * dz) - (ra + (rb - ra) * t);
  } };
}

type Field = (x: number, y: number, z: number) => number;
const union = (prims: Prim[]): Field => (x, y, z) => {
  let d = 1e9;
  for (const p of prims) d = smin(d, p.d(x, y, z), p.k);
  return d;
};

/** Surface nets: поверхность нулевого уровня поля. */
function polygonize(f: Field, min: V, max: V, h: number) {
  const nx = Math.ceil((max[0] - min[0]) / h) + 1;
  const ny = Math.ceil((max[1] - min[1]) / h) + 1;
  const nz = Math.ceil((max[2] - min[2]) / h) + 1;
  const val = new Float32Array(nx * ny * nz);
  const id = (i: number, j: number, k: number) => i + nx * (j + ny * k);
  for (let k = 0; k < nz; k++) for (let j = 0; j < ny; j++) for (let i = 0; i < nx; i++)
    val[id(i, j, k)] = f(min[0] + i * h, min[1] + j * h, min[2] + k * h);
  const cell = new Int32Array(nx * ny * nz).fill(-1);
  const pos: number[] = [];
  const index: number[] = [];
  for (let k = 0; k < nz - 1; k++) for (let j = 0; j < ny - 1; j++) for (let i = 0; i < nx - 1; i++) {
    let sx = 0, sy = 0, sz = 0, n = 0;
    for (let axis = 0; axis < 3; axis++) for (let u = 0; u < 2; u++) for (let v = 0; v < 2; v++) {
      const a = [0, 0, 0];
      a[(axis + 1) % 3] = u; a[(axis + 2) % 3] = v;
      const b = [...a]; b[axis] = 1;
      const va = val[id(i + a[0], j + a[1], k + a[2])], vb = val[id(i + b[0], j + b[1], k + b[2])];
      if (va < 0 === vb < 0) continue;
      const t = va / (va - vb);
      sx += a[0] + (b[0] - a[0]) * t; sy += a[1] + (b[1] - a[1]) * t; sz += a[2] + (b[2] - a[2]) * t; n++;
    }
    if (!n) continue;
    cell[id(i, j, k)] = pos.length / 3;
    pos.push(min[0] + (i + sx / n) * h, min[1] + (j + sy / n) * h, min[2] + (k + sz / n) * h);
  }
  for (let k = 1; k < nz - 1; k++) for (let j = 1; j < ny - 1; j++) for (let i = 1; i < nx - 1; i++) {
    const p = [i, j, k];
    for (let axis = 0; axis < 3; axis++) {
      const q = [...p]; q[axis]++;
      const va = val[id(i, j, k)], vb = val[id(q[0], q[1], q[2])];
      if (va < 0 === vb < 0) continue;
      const u = (axis + 1) % 3, v = (axis + 2) % 3;
      const c = (du: number, dv: number) => { const r = [...p]; r[u] -= du; r[v] -= dv; return cell[id(r[0], r[1], r[2])]; };
      const a = c(1, 1), b = c(0, 1), d = c(0, 0), e = c(1, 0);
      if (va < 0) index.push(a, b, d, a, d, e);
      else index.push(a, d, b, a, e, d);
    }
  }
  const nor: number[] = [];
  const g = new THREE.Vector3();
  for (let i = 0; i < pos.length; i += 3) {
    const x = pos[i], y = pos[i + 1], z = pos[i + 2], e = 0.006;
    g.set(f(x + e, y, z) - f(x - e, y, z), f(x, y + e, z) - f(x, y - e, z), f(x, y, z + e) - f(x, y, z - e)).normalize();
    nor.push(g.x, g.y, g.z);
  }
  return { pos, nor, index };
}

/** Веса костей и цвет вершины по близости к объёмам. */
function shade(prims: Prim[], x: number, y: number, z: number) {
  const ds = prims.map((p) => p.d(x, y, z));
  const lo = Math.min(...ds);
  const bones = new Map<number, number>();
  const col = new THREE.Color(0, 0, 0);
  let total = 0, colTotal = 0;
  prims.forEach((p, i) => {
    const w = Math.exp(-(ds[i] - lo) / 0.035);
    if (w < 1e-3) return;
    bones.set(p.bone, (bones.get(p.bone) ?? 0) + w);
    total += w;
    const cw = Math.exp(-(ds[i] - lo) / 0.014);
    col.r += p.col.r * cw; col.g += p.col.g * cw; col.b += p.col.b * cw;
    colTotal += cw;
  });
  col.multiplyScalar(1 / colTotal);
  const top = [...bones].sort((a, b) => b[1] - a[1]).slice(0, 4);
  const sum = top.reduce((s, e) => s + e[1], 0) || total;
  while (top.length < 4) top.push([0, 0]);
  return { idx: top.map((e) => e[0]), wgt: top.map((e) => e[1] / sum), col };
}

class SkinBuilder {
  pos: number[] = []; nor: number[] = []; col: number[] = []; idx: number[] = []; wgt: number[] = []; index: number[] = [];
  vert(p: THREE.Vector3 | V, n: THREE.Vector3 | V, c: THREE.Color, bi: number[], bw: number[]) {
    const a = Array.isArray(p) ? p : p.toArray(), b = Array.isArray(n) ? n : n.toArray();
    this.pos.push(...a); this.nor.push(...b); this.col.push(c.r, c.g, c.b); this.idx.push(...bi); this.wgt.push(...bw);
    return this.pos.length / 3 - 1;
  }
  geometry() {
    const g = new THREE.BufferGeometry();
    g.setAttribute('position', new THREE.Float32BufferAttribute(this.pos, 3));
    g.setAttribute('normal', new THREE.Float32BufferAttribute(this.nor, 3));
    g.setAttribute('color', new THREE.Float32BufferAttribute(this.col, 3));
    g.setAttribute('skinIndex', new THREE.Uint16BufferAttribute(this.idx, 4));
    g.setAttribute('skinWeight', new THREE.Float32BufferAttribute(this.wgt, 4));
    g.setIndex(this.index);
    return g;
  }
}

const HS = 1.18; // увеличение головы
const grow = (p: Prim, c: V): Prim => ({ ...p, d: (x, y, z) =>
  HS * p.d((x - c[0]) / HS + c[0], (y - c[1]) / HS + c[1], (z - c[2]) / HS + c[2]) });

const rnd = (i: number) => { const s = Math.sin(i * 127.1 + 31.7) * 43758.5453; return s - Math.floor(s); };

/** Прядь: плоская изогнутая «капля» с острым концом. */
function addLock(sb: SkinBuilder, p: THREE.Vector3, n: THREE.Vector3, dir: THREE.Vector3, len: number, width: number, c: THREE.Color, bi: number[], bw: number[]) {
  const side = new THREE.Vector3().crossVectors(dir, n).normalize().multiplyScalar(width);
  const mid = p.clone().addScaledVector(dir, len * 0.45).addScaledVector(n, width * 0.75);
  const tip = p.clone().addScaledVector(dir, len).addScaledVector(n, width * 0.35);
  const root = p.clone().addScaledVector(n, -0.012);
  const dark = c.clone().multiplyScalar(0.72), light = c.clone().multiplyScalar(1.18);
  const a = sb.vert(root.clone().add(side), n, dark, bi, bw), b = sb.vert(root.clone().sub(side), n, dark, bi, bw);
  const l = sb.vert(mid.clone().addScaledVector(side, 0.8).addScaledVector(n, -width * 0.4), n, c, bi, bw);
  const r = sb.vert(mid.clone().addScaledVector(side, -0.8).addScaledVector(n, -width * 0.4), n, c, bi, bw);
  const m = sb.vert(mid, n, light, bi, bw), t = sb.vert(tip, n, c, bi, bw);
  sb.index.push(a, m, l, a, b, m, b, r, m, l, m, t, m, r, t);
}

export function buildLionSkin(
  root: THREE.Object3D,
  rb: LionBones,
  isLowPower: boolean,
  geos: THREE.BufferGeometry[],
  mats: THREE.Material[],
) {
  root.updateMatrixWorld(true);
  const list: THREE.Object3D[] = [];
  const bi = (o: THREE.Object3D) => { let i = list.indexOf(o); if (i < 0) i = list.push(o) - 1; return i; };
  const CH = bi(rb.chest), HP = bi(rb.hips), N1 = bi(rb.neck1), N2 = bi(rb.neck2), HD = bi(rb.head), JW = bi(rb.jaw);
  const wp = (o: THREE.Object3D): V => o.getWorldPosition(new THREE.Vector3()).toArray() as V;
  const headW = wp(rb.head);
  const H = (x: number, y: number, z: number): V => [headW[0] + x, headW[1] + y, headW[2] + z];
  const HG = (x: number, y: number, z: number): V => H(x * HS, y * HS, z * HS);

  // ---- туловище: глубокая узкая грудь, подтянутый живот, таз ----
  const torso: Prim[] = [
    ell(CH, [0, 0.95, 0.34], [0.30, 0.345, 0.43]),
    ell(CH, [0, 0.95, 0.63], [0.26, 0.31, 0.25]),
    ell(CH, [0, 1.10, 0.42], [0.19, 0.13, 0.26]),
    cap(CH, [0, 0.98, 0.18], [0, 0.99, -0.45], 0.275, 0.235, TAN, 0.10),
    ell(HP, [0, 1.00, -0.66], [0.26, 0.24, 0.31], TAN, 0.10),
    ell(CH, [0, 0.79, 0.08], [0.18, 0.15, 0.42], CREAM, 0.10),
  ];
  const body: Prim[] = [...torso];

  // ---- ноги: лопатка → плечо → предплечье → лапа; бедро → голень → плюсна → лапа ----
  const pawZ: number[] = [];
  rb.legs.forEach((bones, n) => {
    const s = n % 2 === 0 ? 1 : -1;
    const ids = bones.map(bi);
    const J = bones.map(wp);
    const at = (j: number, x: number, dy = 0, dz = 0): V => [s * x, J[j][1] + dy, J[j][2] + dz];
    const end = J[J.length - 1];
    const pz = end[2] + 0.045;
    pawZ[n] = pz;
    const paw = (b: number) => {
      body.push(ell(b, [s * 0.22, 0.082, pz], [0.118, 0.082, 0.135], TAN, 0.045));
      [-0.072, -0.025, 0.025, 0.072].forEach((dx) =>
        body.push(ell(b, [s * 0.22 + dx, 0.048, pz + 0.115 - Math.abs(dx) * 0.4], [0.030, 0.047, 0.052], CREAM, 0.014)));
    };
    if (n < 2) {
      const [up, low, pw] = ids;
      body.push(
        ell(up, at(0, 0.165, 0.10, -0.03), [0.12, 0.25, 0.17], TAN, 0.10),
        ell(up, at(0, 0.19, -0.05, 0.03), [0.14, 0.20, 0.17], TAN, 0.09),
        cap(up, at(0, 0.21, -0.04, 0.02), at(1, 0.22, 0.01), 0.155, 0.112, TAN, 0.07),
        ell(up, at(1, 0.215, 0.15, -0.025), [0.10, 0.18, 0.125], TAN, 0.06),
        cap(low, at(1, 0.22), at(2, 0.22, 0.20, 0.004), 0.115, 0.086, TAN, 0.05),
        cap(low, at(2, 0.22, 0.20, 0.004), at(2, 0.22, 0.03, 0.01), 0.086, 0.080, TAN, 0.04),
      );
      paw(pw);
    } else {
      const [up, low, ank, pw] = ids;
      const mid = (J[0][1] + J[1][1]) / 2, midZ = (J[0][2] + J[1][2]) / 2;
      body.push(
        ell(up, [s * 0.165, mid + 0.04, midZ - 0.03], [0.14, 0.28, 0.23], TAN, 0.09), // бедро
        ell(up, [s * 0.14, J[0][1] + 0.01, J[0][2] - 0.10], [0.14, 0.19, 0.18], TAN, 0.09), // круп
        cap(up, at(0, 0.18), at(1, 0.21, 0.01), 0.15, 0.098, TAN, 0.07),
        cap(up, at(1, 0.17, 0.05, -0.01), [s * 0.12, 0.84, -0.28], 0.065, 0.085, TAN, 0.10), // паховая складка
        cap(low, at(1, 0.21), at(2, 0.21, 0.02), 0.108, 0.055, TAN, 0.06),
        ell(low, at(2, 0.21, 0.015, -0.02), [0.050, 0.068, 0.055], TAN, 0.04),
        cap(ank, at(2, 0.215), at(3, 0.22, 0.03), 0.058, 0.070, TAN, 0.04),
      );
      paw(pw);
    }
  });

  // ---- шея ----
  body.push(
    cap(N1, [0, 1.02, 0.60], [0, 1.34, 0.76], 0.21, 0.16, TAN, 0.09),
    cap(N2, [0, 1.30, 0.75], [headW[0], headW[1] - 0.03, headW[2] - 0.07], 0.18, 0.15, TAN, 0.07),
  );

  // ---- голова: широкий лоб и скулы, переносица, квадратная морда, подбородок ----
  const headPrims: Prim[] = [
    ell(HD, H(0, 0.02, -0.01), [0.145, 0.135, 0.145], TAN, 0.05),
    ell(HD, H(0.080, -0.035, 0.035), [0.075, 0.085, 0.085], TAN, 0.04),
    ell(HD, H(-0.080, -0.035, 0.035), [0.075, 0.085, 0.085], TAN, 0.04),
    cap(HD, H(0, -0.025, 0.07), H(0, -0.050, 0.215), 0.088, 0.064, TAN, 0.035),
    cap(HD, H(0, 0.055, 0.08), H(0, -0.004, 0.232), 0.055, 0.036, TAN, 0.03),
    ell(HD, H(0.044, -0.068, 0.222), [0.056, 0.048, 0.052], CREAM, 0.012),
    ell(HD, H(-0.044, -0.068, 0.222), [0.056, 0.048, 0.052], CREAM, 0.012),
    cap(JW, H(0, -0.095, 0.03), H(0, -0.122, 0.165), 0.062, 0.036, TAN, 0.018),
    ell(JW, H(0, -0.128, 0.170), [0.052, 0.032, 0.058], CREAM, 0.012),
  ];
  body.push(...headPrims.map((p) => grow(p, headW)));

  // ---- хвост: много коротких звеньев, стыки без «шариков» ----
  const tailPts = rb.tail.map(wp);
  const last = rb.tail[rb.tail.length - 1];
  tailPts.push(last.localToWorld(new THREE.Vector3(0, 0, -0.14)).toArray() as V);
  const tr = (i: number) => 0.066 - 0.032 * Math.min(1, i / (rb.tail.length * 0.8));
  rb.tail.forEach((seg, i) =>
    body.push(cap(bi(seg), tailPts[i], tailPts[i + 1], tr(i), tr(i + 1), TAN, i === 0 ? 0.06 : 0.001)));

  const material = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.82, metalness: 0.0 });
  const hairMat = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.78, metalness: 0.0, side: THREE.DoubleSide });
  mats.push(material, hairMat);

  const skinFrom = (sb: SkinBuilder, mat: THREE.Material, name: string) => {
    const geo = sb.geometry();
    geos.push(geo);
    const mesh = new THREE.SkinnedMesh(geo, mat);
    mesh.name = name;
    mesh.castShadow = mesh.receiveShadow = !isLowPower;
    mesh.frustumCulled = false;
    root.add(mesh);
    return mesh;
  };

  const bodyField = union(body);
  const surf = polygonize(bodyField, [-0.46, -0.02, -2.0], [0.46, 1.80, 1.32], isLowPower ? 0.028 : 0.019);
  const skin = new SkinBuilder();
  for (let i = 0; i < surf.pos.length; i += 3) {
    const x = surf.pos[i], y = surf.pos[i + 1], z = surf.pos[i + 2];
    const s = shade(body, x, y, z);
    // лёгкая неоднородность шерсти и тень снизу
    const fur = 0.93 + rnd(i) * 0.12 - Math.max(0, -surf.nor[i + 1]) * 0.10;
    skin.vert([x, y, z], [surf.nor[i], surf.nor[i + 1], surf.nor[i + 2]], s.col.multiplyScalar(fur), s.idx, s.wgt);
  }
  skin.index = surf.index;
  const meshes = [skinFrom(skin, material, 'LionSkin')];

  // ---- грива: объём вокруг шеи и груди + слои прядей ----
  const core: Prim[] = [
    grow(ell(HD, H(0, -0.01, -0.085), [0.215, 0.235, 0.14], MANE, 0.08), headW),
    cap(N2, [0, 1.40, 0.76], [0, 1.22, 0.70], 0.22, 0.28, MANE, 0.09),
    cap(N1, [0, 1.22, 0.68], [0, 1.02, 0.60], 0.29, 0.30, MANE, 0.09),
    ell(N1, [0, 0.92, 0.72], [0.19, 0.25, 0.17], MANE_DARK, 0.09),
    ell(CH, [0, 1.12, 0.46], [0.23, 0.20, 0.24], MANE, 0.09),
  ];
  const face = grow(ell(0, H(0, -0.045, 0.10), [0.140, 0.160, 0.19]), headW);
  const coreField = union(core);
  const maneField: Field = (x, y, z) => Math.max(coreField(x, y, z), -face.d(x, y, z));
  const msurf = polygonize(maneField, [-0.42, 0.55, 0.15], [0.42, 1.85, 1.15], 0.028);
  const mane = new SkinBuilder();
  const nose = new THREE.Vector3(...HG(0, -0.05, 0.18));
  const p = new THREE.Vector3(), n = new THREE.Vector3(), dir = new THREE.Vector3();
  for (let i = 0; i < msurf.pos.length; i += 3) {
    p.fromArray(msurf.pos, i); n.fromArray(msurf.nor, i);
    const s = shade(core, p.x, p.y, p.z);
    mane.vert(p, n, MANE, s.idx, s.wgt);
  }
  mane.index = msurf.index.slice();
  const count = msurf.pos.length / 3;
  const step = isLowPower ? 4 : 2;
  for (let v = 0; v < count; v += step) {
    p.fromArray(msurf.pos, v * 3); n.fromArray(msurf.nor, v * 3);
    // пряди текут от морды назад и вниз
    dir.copy(p).sub(nose).normalize().add(new THREE.Vector3(0, -0.75, -0.35));
    dir.addScaledVector(n, -dir.dot(n)).normalize();
    const front = THREE.MathUtils.clamp((p.z - 0.62) / 0.3, 0, 1);
    const c = (p.y < 1.08 ? MANE_DARK : MANE).clone().lerp(MANE_LIGHT, p.y > 1.25 ? front * rnd(v) : rnd(v) * 0.25);
    const s = shade(core, p.x, p.y, p.z);
    addLock(mane, p, n, dir, (0.11 + rnd(v + 1) * 0.12) * (p.y > 1.55 ? 0.7 : 1), 0.024 + rnd(v + 2) * 0.016, c, s.idx, s.wgt);
  }
  // кисточка хвоста
  const tip = new THREE.Vector3(...tailPts[tailPts.length - 1]);
  const axis = tip.clone().sub(new THREE.Vector3(...tailPts[tailPts.length - 2])).normalize();
  const tb = [bi(last), 0, 0, 0], tw = [1, 0, 0, 0];
  for (let i = 0; i < 90; i++) {
    const a = i * 2.4, t = rnd(i);
    n.set(Math.cos(a), Math.sin(a), 0).applyQuaternion(new THREE.Quaternion().setFromUnitVectors(new THREE.Vector3(0, 0, 1), axis));
    p.copy(tip).addScaledVector(axis, -0.09 + t * 0.13).addScaledVector(n, 0.026 + Math.sin(t * Math.PI) * 0.028);
    dir.copy(axis).addScaledVector(n, 0.22).normalize();
    addLock(mane, p, n, dir, 0.11 + rnd(i + 9) * 0.09, 0.026, i % 3 ? MANE_DARK : MANE, tb, tw);
  }
  meshes.push(skinFrom(mane, hairMat, 'LionMane'));

  root.updateMatrixWorld(true);
  const skeleton = new THREE.Skeleton(list as unknown as THREE.Bone[]);
  meshes.forEach((m) => m.bind(skeleton, m.matrixWorld));

  // ---- мелкие детали: глаза, нос, рот, уши, когти ----
  const flat = (color: number, rough = 0.5, metal = 0) => {
    const m = new THREE.MeshStandardMaterial({ color, roughness: rough, metalness: metal });
    mats.push(m);
    return m;
  };
  const dark = flat(0x2a140c, 0.45), amber = flat(0xf0a41e, 0.2), inner = flat(0x5a2c18, 0.8), claw = flat(0xe8d9bc, 0.4);
  const tanM = flat(TAN.getHex(), 0.82);
  const ball = new THREE.SphereGeometry(1, 12, 9);
  const cone = new THREE.ConeGeometry(1, 1, 5);
  geos.push(ball, cone);
  const put = (parent: THREE.Object3D, mat: THREE.Material, world: V | THREE.Vector3, sc: V, geo: THREE.BufferGeometry = ball, rz = 0, ry = 0, rx = 0) => {
    const m = new THREE.Mesh(geo, mat);
    m.position.copy(Array.isArray(world) ? new THREE.Vector3(...world) : world);
    parent.worldToLocal(m.position);
    const g = parent === rb.head || parent === rb.earL || parent === rb.earR ? HS : 1;
    m.scale.set(sc[0] * g, sc[1] * g, sc[2] * g);
    m.rotation.set(rx, ry, rz);
    parent.add(m);
    return m;
  };
  /** точка на поверхности головы спереди */
  const front = (x: number, y: number, lift: number) => {
    x *= HS; y *= HS; lift *= HS;
    let z = headW[2] + 0.42;
    while (z > headW[2] - 0.1 && bodyField(headW[0] + x, headW[1] + y, z) > 0) z -= 0.003;
    return new THREE.Vector3(headW[0] + x, headW[1] + y, z + lift);
  };
  for (const s of [-1, 1]) {
    put(rb.head, dark, front(s * 0.068, 0.030, -0.006), [0.036, 0.021, 0.014], ball, s * 0.22, s * 0.35);
    put(rb.head, amber, front(s * 0.068, 0.030, 0.004), [0.022, 0.014, 0.010], ball, s * 0.22, s * 0.35);
    put(rb.head, dark, front(s * 0.067, 0.030, 0.013), [0.0065, 0.009, 0.005]);
    put(rb.head, tanM, front(s * 0.070, 0.058, -0.012), [0.052, 0.017, 0.028], ball, s * 0.26, s * 0.35);
    const ear = s > 0 ? rb.earL : rb.earR;
    const e = HG(s * 0.138, 0.158, -0.02);
    put(ear, tanM, e, [0.058, 0.072, 0.030], ball, -s * 0.38, s * 0.25);
    put(ear, inner, [e[0], e[1] - 0.006, e[2] + 0.028], [0.034, 0.046, 0.014], ball, -s * 0.38, s * 0.25);
    for (let i = 0; i < 3; i++)
      put(rb.head, dark, front(s * (0.040 + i * 0.018), -0.060 - (i % 2) * 0.014, 0.001), [0.004, 0.004, 0.003]);
    put(rb.head, dark, front(s * 0.020, -0.098, -0.008), [0.028, 0.005, 0.012], ball, s * -0.35);
  }
  put(rb.head, dark, front(0, -0.026, 0.000), [0.040, 0.024, 0.020]);
  put(rb.head, dark, front(0, -0.062, -0.006), [0.006, 0.030, 0.010]);
  rb.legs.forEach((bones, n2) => {
    const s = n2 % 2 === 0 ? 1 : -1;
    const z = pawZ[n2] + 0.165;
    for (const dx of [-0.062, -0.022, 0.022, 0.062])
      put(bones[bones.length - 1], claw, [s * 0.22 + dx, 0.022, z - Math.abs(dx) * 0.35], [0.008, 0.028, 0.008], cone, 0, 0, Math.PI * 0.62);
  });

  // ---- седло, попона, подпруга, нагрудник, уздечка ----
  const leather = flat(0x4a2a18, 0.55, 0.05), seat = flat(0x7a4322, 0.45, 0.05), panel = flat(0x33201a, 0.6, 0.05);
  const brass = flat(0xd9a445, 0.3, 0.75);
  const torsoField = union([...torso, ...body.filter((q) => q.bone === N1)]);
  const cover = union([...torso, ...core, ...body.filter((q) => q.bone === N1)]);
  /** точка на поверхности: луч из оси туловища, угол 0 = вверх */
  const surfPt = (field: Field, z: number, a: number, off: number, cy = 0.98) => {
    const sx = Math.sin(a), sy = Math.cos(a);
    let r = 0.75;
    while (r > 0.02 && field(sx * r, cy + sy * r, z) > 0) r -= 0.006;
    return new THREE.Vector3(sx * (r + off), cy + sy * (r + off), z);
  };
  const addMesh = (parent: THREE.Object3D, geo: THREE.BufferGeometry, mat: THREE.Material) => {
    geos.push(geo);
    const m = new THREE.Mesh(geo, mat);
    m.castShadow = !isLowPower;
    parent.add(m);
    return m;
  };
  const tube = (parent: THREE.Object3D, pts: THREE.Vector3[], r: number, mat: THREE.Material, closed = false) => {
    const local = pts.map((q) => parent.worldToLocal(q.clone()));
    return addMesh(parent, new THREE.TubeGeometry(new THREE.CatmullRomCurve3(local, closed), 48, r, 6, closed), mat);
  };
  /** полотнище, облегающее бока */
  const drape = (z0: number, z1: number, aMax: number, off: number, mat: THREE.Material, trim: boolean) => {
    const NZ = 10, NA = 28, v: number[] = [], ix: number[] = [], edge: THREE.Vector3[] = [];
    for (let i = 0; i <= NZ; i++) for (let j = 0; j <= NA; j++) {
      const z = z0 + ((z1 - z0) * i) / NZ, a = -aMax + (2 * aMax * j) / NA;
      const q = surfPt(torsoField, z, a, off);
      rb.chest.worldToLocal(q);
      v.push(q.x, q.y, q.z);
    }
    for (let i = 0; i < NZ; i++) for (let j = 0; j < NA; j++) {
      const a = i * (NA + 1) + j, b = a + NA + 1;
      ix.push(a, b, a + 1, b, b + 1, a + 1);
    }
    const g = new THREE.BufferGeometry();
    g.setAttribute('position', new THREE.Float32BufferAttribute(v, 3));
    g.setIndex(ix);
    g.computeVertexNormals();
    const m = mat.clone() as THREE.MeshStandardMaterial;
    m.side = THREE.DoubleSide;
    mats.push(m);
    addMesh(rb.chest, g, m);
    if (!trim) return;
    for (let j = 0; j <= NA; j += 2) edge.push(surfPt(torsoField, z0, -aMax + (2 * aMax * j) / NA, off + 0.004));
    for (let i = 1; i < NZ; i++) edge.push(surfPt(torsoField, z0 + ((z1 - z0) * i) / NZ, aMax, off + 0.004));
    for (let j = NA; j >= 0; j -= 2) edge.push(surfPt(torsoField, z1, -aMax + (2 * aMax * j) / NA, off + 0.004));
    for (let i = NZ - 1; i > 0; i--) edge.push(surfPt(torsoField, z0 + ((z1 - z0) * i) / NZ, -aMax, off + 0.004));
    tube(rb.chest, edge, 0.012, leather, true);
    edge.forEach((q, i) => { if (i % 3 === 0) put(rb.chest, brass, q.clone().multiply(new THREE.Vector3(1.035, 1, 1)), [0.012, 0.012, 0.012]); });
  };
  drape(-0.22, 0.34, 1.75, 0.022, panel, true);

  // сиденье: прогнутое, с высокими передней и задней луками
  const backY = (z: number) => surfPt(torsoField, z, 0, 0).y;
  const seatPts: { z: number; y: number; w: number; t: number }[] = [
    { z: -0.24, y: 0.135, w: 0.07, t: 0.020 }, { z: -0.20, y: 0.140, w: 0.17, t: 0.045 },
    { z: -0.08, y: 0.070, w: 0.19, t: 0.045 }, { z: 0.08, y: 0.065, w: 0.15, t: 0.045 },
    { z: 0.22, y: 0.110, w: 0.11, t: 0.045 }, { z: 0.29, y: 0.160, w: 0.04, t: 0.030 },
  ];
  const seatTop = Math.max(backY(-0.1), backY(0.1));
  const sv: number[] = [], si: number[] = [], SEG = 18;
  seatPts.forEach((q) => {
    for (let j = 0; j <= SEG; j++) {
      const a = (j / SEG) * Math.PI * 2;
      const l = rb.chest.worldToLocal(new THREE.Vector3(Math.sin(a) * q.w, seatTop + q.y + Math.cos(a) * q.t, q.z));
      sv.push(l.x, l.y, l.z);
    }
  });
  for (let i = 0; i < seatPts.length - 1; i++) for (let j = 0; j < SEG; j++) {
    const a = i * (SEG + 1) + j, b = a + SEG + 1;
    si.push(a, b, a + 1, b, b + 1, a + 1);
  }
  const sg = new THREE.BufferGeometry();
  sg.setAttribute('position', new THREE.Float32BufferAttribute(sv, 3));
  sg.setIndex(si);
  sg.computeVertexNormals();
  addMesh(rb.chest, sg, seat);
  // подушка под сиденьем, чтобы седло читалось над спиной
  put(rb.chest, leather, [0, seatTop + 0.030, 0.0], [0.17, 0.055, 0.24]);
  tube(rb.chest, [new THREE.Vector3(-0.13, seatTop + 0.09, -0.22), new THREE.Vector3(0, seatTop + 0.20, -0.235), new THREE.Vector3(0.13, seatTop + 0.09, -0.22)], 0.028, leather);
  tube(rb.chest, [new THREE.Vector3(-0.09, seatTop + 0.08, 0.27), new THREE.Vector3(0, seatTop + 0.21, 0.29), new THREE.Vector3(0.09, seatTop + 0.08, 0.27)], 0.025, leather);

  const ring = (z: number, r: number) =>
    tube(rb.chest, Array.from({ length: 24 }, (_, i) => surfPt(torsoField, z, (i / 24) * Math.PI * 2, 0.012)), r, leather, true);
  ring(0.22, 0.022);
  ring(-0.14, 0.018);

  const medal = new THREE.CylinderGeometry(1, 1, 1, 24);
  geos.push(medal);
  for (const s of [-1, 1]) {
    const q = surfPt(torsoField, 0.02, s * 1.25, 0.045);
    put(rb.chest, brass, q, [0.075, 0.022, 0.075], medal, Math.PI / 2 - s * 0.25);
    put(rb.chest, leather, surfPt(torsoField, 0.02, s * 1.55, 0.040), [0.018, 0.085, 0.022]);
    put(rb.chest, brass, surfPt(torsoField, 0.02, s * 1.75, 0.045), [0.022, 0.030, 0.035]);
    // нагрудный ремень от седла вокруг груди
    const strap = [surfPt(cover, 0.30, s * 1.35, 0.03), surfPt(cover, 0.48, s * 1.60, 0.05),
      surfPt(cover, 0.66, s * 1.72, 0.06), surfPt(cover, 0.80, s * 1.95, 0.06)];
    strap.push(new THREE.Vector3(0, 0.86, 1.0));
    let z = 1.3;
    while (z > 0.5 && cover(0, 0.86, z) > 0) z -= 0.005;
    strap[4].z = z + 0.035;
    tube(rb.chest, strap, 0.030, leather);
    put(rb.chest, brass, strap[1], [0.040, 0.040, 0.040]);
  }
  let mz = 1.3;
  while (mz > 0.5 && cover(0, 0.86, mz) > 0) mz -= 0.005;
  put(rb.chest, brass, [0, 0.86, mz + 0.065], [0.098, 0.030, 0.098], medal, 0, 0, Math.PI / 2);
  put(rb.chest, leather, [0, 0.86, mz + 0.082], [0.070, 0.012, 0.070], medal, 0, 0, Math.PI / 2);
  put(rb.chest, brass, [0, 0.855, mz + 0.092], [0.035, 0.042, 0.014]);
  for (let i = 0; i < 9; i++) {
    const a = (i / 9) * Math.PI * 2;
    put(rb.chest, brass, [Math.sin(a) * 0.045, 0.86 + Math.cos(a) * 0.045, mz + 0.090], [0.012, 0.012, 0.008]);
  }

  // уздечка: переносный ремень, щёчные ремни, кольца и поводья к передней луке
  const band = Array.from({ length: 16 }, (_, i) => {
    const a = (i / 16) * Math.PI * 2, sx = Math.sin(a), sy = Math.cos(a);
    const c = HG(0, -0.055, 0.165);
    let r = 0.27;
    while (r > 0.02 && bodyField(c[0] + sx * r, c[1] + sy * r, c[2]) > 0) r -= 0.004;
    return new THREE.Vector3(c[0] + sx * (r + 0.008), c[1] + sy * (r + 0.008), c[2]);
  });
  tube(rb.head, band, 0.009, leather, true);
  const torus = new THREE.TorusGeometry(0.030, 0.007, 6, 14);
  geos.push(torus);
  for (const s of [-1, 1]) {
    const bit = new THREE.Vector3(...HG(s * 0.098, -0.080, 0.15));
    put(rb.head, brass, bit, [1, 1, 1], torus, 0, Math.PI / 2);
    tube(rb.head, [bit, new THREE.Vector3(...HG(s * 0.150, -0.01, 0.05)), new THREE.Vector3(...HG(s * 0.170, 0.10, -0.05))], 0.009, leather);
    // поводья растягиваются между головой и седлом
    const curve = new THREE.CatmullRomCurve3([bit, new THREE.Vector3(s * 0.22, 1.14, 0.98),
      new THREE.Vector3(s * 0.34, 1.16, 0.66), new THREE.Vector3(s * 0.23, seatTop + 0.08, 0.34),
      new THREE.Vector3(s * 0.07, seatTop + 0.17, 0.28)]);
    const rg = new THREE.TubeGeometry(curve, 30, 0.009, 5);
    const cnt = rg.attributes.position.count;
    const ri: number[] = [], rw: number[] = [];
    for (let i = 0; i < cnt; i++) {
      const t = Math.floor(i / 6) / 30;
      const w = THREE.MathUtils.clamp(1 - t * 1.4, 0, 1);
      ri.push(HD, CH, 0, 0); rw.push(w, 1 - w, 0, 0);
    }
    rg.setAttribute('skinIndex', new THREE.Uint16BufferAttribute(ri, 4));
    rg.setAttribute('skinWeight', new THREE.Float32BufferAttribute(rw, 4));
    geos.push(rg);
    const rein = new THREE.SkinnedMesh(rg, leather);
    rein.frustumCulled = false;
    root.add(rein);
    rein.bind(skeleton, rein.matrixWorld);
  }

  // ---- сложенные крылья: слои перьев по бокам, позади ноги всадника ----
  const flankField = union([...torso, ...body.filter((q) => q.bone === HP)]);
  const flankX = (z: number, y: number) => {
    let x = 0.6;
    const yy = Math.min(y, 1.12);
    while (x > 0 && flankField(x, yy, z) > 0) x -= 0.008;
    const tail = THREE.MathUtils.clamp((-0.75 - z) / 0.4, 0, 1);
    return THREE.MathUtils.lerp(Math.max(x, 0.12), 0.09, tail);
  };
  const featherMat = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.8, side: THREE.DoubleSide });
  mats.push(featherMat);
  return [1, -1].map((side) => {
    const v: number[] = [], c: number[] = [], ix: number[] = [];
    /** перо: от корня (z0,y0) к кончику (z1,y1), ширина w, слой off */
    const feather = (z0: number, y0: number, z1: number, y1: number, w: number, off: number, col: THREE.Color) => {
      const N = 9, start = v.length / 3;
      const len = Math.hypot(z1 - z0, y1 - y0), pz = -(y1 - y0) / len, py = (z1 - z0) / len;
      for (let i = 0; i <= N; i++) {
        const t = i / N;
        const half = w * 0.5 * Math.pow(Math.sin(Math.PI * (0.12 + t * 0.86)), 0.6);
        for (const k of [-1, 0, 1]) {
          const z = z0 + (z1 - z0) * t + pz * half * k;
          const y = y0 + (y1 - y0) * t + py * half * k + Math.sin(Math.PI * t) * 0.03;
          const q = rb.chest.worldToLocal(new THREE.Vector3(side * (flankX(z, y) + off + t * 0.012 + (k === 0 ? 0.008 : 0)), y, z));
          v.push(q.x, q.y, q.z);
          const shadeK = k === 0 ? 1.15 : k < 0 ? 0.78 : 0.95;
          c.push(col.r * shadeK, col.g * shadeK, col.b * shadeK);
        }
      }
      for (let i = 0; i < N; i++) for (let k = 0; k < 2; k++) {
        const a = start + i * 3 + k, b = a + 3;
        ix.push(a, b, a + 1, b, b + 1, a + 1);
      }
    };
    const primary = new THREE.Color(0x3b2114), second = new THREE.Color(0x6a3a1c);
    const median = new THREE.Color(0x9a5a26), lesser = new THREE.Color(0xbd8140);
    for (let i = 0; i < 8; i++) // маховые: сходятся длинным острым концом за крупом
      feather(-0.34 - i * 0.02, 1.18 - i * 0.045, -1.50 + i * 0.085, 1.10 - i * 0.065, 0.135, 0.040 + i * 0.002, primary);
    for (let i = 0; i < 9; i++)
      feather(0.08 - i * 0.06, 1.17 - i * 0.006, -0.42 - i * 0.075, 0.79 + i * 0.018, 0.155, 0.058 + i * 0.001, second);
    for (let i = 0; i < 9; i++)
      feather(0.15 - i * 0.07, 1.20 - i * 0.004, -0.22 - i * 0.08, 0.95 + i * 0.008, 0.135, 0.076 + i * 0.001, median);
    for (let i = 0; i < 11; i++) // кроющие у плеча и по верхней кромке
      feather(0.22 - i * 0.075, 1.20 + (i % 2) * 0.015, 0.02 - i * 0.09, 1.07, 0.12, 0.094 + i * 0.001, lesser);
    const g = new THREE.BufferGeometry();
    g.setAttribute('position', new THREE.Float32BufferAttribute(v, 3));
    g.setAttribute('color', new THREE.Float32BufferAttribute(c, 3));
    g.setIndex(ix);
    g.computeVertexNormals();
    geos.push(g);
    const wing = new THREE.Group();
    wing.name = side > 0 ? 'LionFoldedWing.L' : 'LionFoldedWing.R';
    const mesh = new THREE.Mesh(g, featherMat);
    mesh.castShadow = !isLowPower;
    wing.add(mesh);
    wing.visible = false;
    rb.chest.add(wing);
    return wing;
  });
}

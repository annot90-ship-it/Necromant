#!/usr/bin/env python3
"""Rework Skeleton_Necromancer.glb appearance to closely match образец.png (v2 refined).

Preserves all 43 joints, inverseBindMatrices, node hierarchy, and 33 animations
from Skeleton_Necromancer_orig.glb while replacing the geometry, PBR materials,
and palette with a moody hand-painted WoW/RPG 512x512 texture atlas and sculpted
dark royal indigo-purple robe, layered winged gunmetal-silver pauldrons, sharp
V-point shoulder mantle, deep drooping pointed hood hiding its rim from behind,
angular dark slate-violet visor mask with glowing violet eyes, wide flared sleeves
with vambraces, espresso-leather belt with clear pale-ivory skull buckle, gloved
armored hands, grounded dark boots, and swirling violet palm flame.
"""

import json
import math
import os
import shutil
import struct
import zlib

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MODEL_DIR = os.path.join(ROOT_DIR, "Новые модели Некроман Скелоты", "Skeletons")
SRC_GLB = os.path.join(MODEL_DIR, "Skeleton_Necromancer.glb")
ORIG_GLB = os.path.join(MODEL_DIR, "Skeleton_Necromancer_orig.glb")


def _png_chunk(tag: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(tag + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)


def encode_png_rgb(width: int, height: int, rgb: bytearray) -> bytes:
    raw = bytearray()
    stride = width * 3
    for y in range(height):
        raw.append(0)
        row = y * stride
        raw.extend(rgb[row:row + stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=9)
    return b"\x89PNG\r\n\x1a\n" + _png_chunk(b"IHDR", ihdr) + _png_chunk(b"IDAT", idat) + _png_chunk(b"IEND", b"")


def read_glb(path: str):
    with open(path, "rb") as f:
        magic, ver, _ = struct.unpack("<4sII", f.read(12))
        assert magic == b"glTF" and ver == 2, f"Invalid GLB: {path}"
        jlen, jtype = struct.unpack("<II", f.read(8))
        assert jtype == 0x4E4F534A
        gltf = json.loads(f.read(jlen).decode("utf-8"))
        blen, btype = struct.unpack("<II", f.read(8))
        assert btype == 0x004E4942
        bin_data = f.read(blen)
    return gltf, bin_data


def read_accessor(gltf, bin_data: bytes, idx: int):
    acc = gltf["accessors"][idx]
    bv = gltf["bufferViews"][acc["bufferView"]]
    off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    fmt_map = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}
    n_map = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
    n = n_map[acc["type"]]
    cf = fmt_map[acc["componentType"]]
    sz = struct.calcsize(cf) * n
    stride = bv.get("byteStride", sz)
    return [struct.unpack_from("<" + cf * n, bin_data, off + i * stride) for i in range(acc["count"])]


def _hash2(x: int, y: int) -> float:
    h = (x * 374761393 + y * 668265263) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFFFF) / float(0xFFFFFF)


def _vnoise(x: float, y: float) -> float:
    ix, iy = math.floor(x), math.floor(y)
    fx, fy = x - ix, y - iy
    ux = fx * fx * (3.0 - 2.0 * fx)
    uy = fy * fy * (3.0 - 2.0 * fy)
    a = _hash2(ix, iy)
    b = _hash2(ix + 1, iy)
    c = _hash2(ix, iy + 1)
    d = _hash2(ix + 1, iy + 1)
    return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy


def _clamp01(v: float) -> float:
    return 0.0 if v < 0.0 else (1.0 if v > 1.0 else v)


def _lerp_rgb(c0, c1, t: float):
    t = _clamp01(t)
    return (
        c0[0] + (c1[0] - c0[0]) * t,
        c0[1] + (c1[1] - c0[1]) * t,
        c0[2] + (c1[2] - c0[2]) * t,
    )


# UV regions (u0, v0, u1, v1) with v=0 at top of PNG
UV_ROBE   = (0.02, 0.02, 0.48, 0.48)  # Deep moody royal indigo-plum cloth
UV_UNDER  = (0.02, 0.52, 0.23, 0.73)  # Deeper dark indigo inner panel
UV_VOID   = (0.27, 0.52, 0.48, 0.73)  # Near-black violet shadow
UV_SILVER = (0.52, 0.02, 0.98, 0.23)  # Forged gothic pewter-silver trim (not harsh white!)
UV_STEEL  = (0.52, 0.27, 0.98, 0.48)  # Dark slate-violet brushed steel plates
UV_MASK   = (0.52, 0.52, 0.73, 0.73)  # Dark obsidian-violet metallic visor mask
UV_LEATH  = (0.77, 0.52, 0.98, 0.73)  # Rich dark espresso stitched leather
UV_BONE   = (0.02, 0.77, 0.23, 0.98)  # Pale aged bone-silver skull buckle
UV_GLOVE  = (0.27, 0.77, 0.48, 0.98)  # Dark slate-brown/plum leather gloves & boots
UV_AMETH  = (0.52, 0.77, 0.73, 0.98)  # Glowing royal amethyst jewel inlay
UV_EYE    = (0.77, 0.77, 0.98, 0.98)  # Rich violet-magenta glow gradient


def generate_atlas_png(size: int = 512) -> bytes:
    """Hand-painted fantasy atlas closely matching the moody tones of образец.png."""
    rgb = bytearray(size * size * 3)
    inv = 1.0 / float(size)

    for py in range(size):
        v = (py + 0.5) * inv
        row = py * size * 3
        for px in range(size):
            u = (px + 0.5) * inv
            n_lo = _vnoise(u * 26.0, v * 26.0)
            n_hi = _vnoise(u * 82.0, v * 82.0)
            grain = (n_lo * 0.62 + n_hi * 0.38) - 0.5

            if u < 0.5 and v < 0.5:
                # Deep moody royal indigo-purple cloth with crisp painted pleats
                lu, lv = u * 2.0, v * 2.0
                pleat = 0.5 + 0.5 * math.sin(lu * math.pi * 6.0)
                fold_ao = 0.62 + 0.42 * (pleat ** 0.95)
                weave = (math.sin(u * size * 1.7) * math.sin(v * size * 1.7)) * 0.025
                grad = 1.06 - 0.38 * (lv ** 1.3)
                shade = _clamp01((fold_ao * grad + grain * 0.14 + weave - 0.08) / 1.02)
                col = _lerp_rgb((20, 14, 38), (78, 56, 114), shade)
                if shade > 0.66:
                    col = _lerp_rgb(col, (104, 76, 146), (shade - 0.66) * 0.52)
            elif u >= 0.5 and v < 0.25:
                # Forged pewter-silver gothic trim (dark gunmetal edge -> crisp steel crest)
                lu, lv = (u - 0.5) * 2.0, v * 4.0
                edge = min(lv, 1.0 - lv)
                bevel = _clamp01(edge * 4.8)
                ridge = math.exp(-((lv - 0.46) / 0.22) ** 2)
                brush = (_vnoise(lu * 64.0, lv * 12.0) - 0.5) * 0.16
                t = _clamp01(0.18 + 0.44 * bevel + 0.34 * ridge + brush + grain * 0.09)
                col = _lerp_rgb((52, 49, 66), (176, 174, 194), t)
            elif u >= 0.5 and v < 0.5:
                # Dark slate-violet brushed steel armor plate
                lu, lv = (u - 0.5) * 2.0, (v - 0.25) * 4.0
                edge_d = min(min(lu, 1.0 - lu), min(lv, 1.0 - lv))
                highlight = math.exp(-((lv - 0.30) / 0.28) ** 2) * 0.34
                rim = 0.28 * (1.0 - _clamp01(edge_d * 8.5))
                t = _clamp01(0.24 + highlight + rim + grain * 0.16 - 0.20 * (lv ** 1.5))
                col = _lerp_rgb((36, 33, 50), (128, 125, 148), t)
            elif u < 0.25 and v < 0.75:
                # Darker royal shadow cloth (inner robe panels)
                lu, lv = u * 4.0, (v - 0.5) * 4.0
                pleat = 0.5 + 0.5 * math.sin(lu * math.pi * 4.0)
                t = _clamp01(0.18 + 0.36 * pleat * (1.0 - 0.30 * lv) + grain * 0.10)
                col = _lerp_rgb((12, 9, 24), (48, 35, 76), t)
            elif u < 0.5 and v < 0.75:
                # Deep void shadow (hood cavity, eye sockets, skull recesses)
                t = _clamp01(0.12 + grain * 0.08)
                col = _lerp_rgb((6, 4, 12), (18, 12, 28), t)
            elif u < 0.75 and v < 0.75:
                # Sculpted dark slate-violet angular visor mask with crisp painted nose ridge
                lu, lv = (u - 0.5) * 4.0, (v - 0.5) * 4.0
                dx = abs(lu - 0.5) * 2.0
                nose_ridge = math.exp(-(dx / 0.13) ** 2) * (1.0 - 0.22 * lv)
                cheek_hi = math.exp(-((dx - 0.44) / 0.20) ** 2) * math.exp(-((lv - 0.50) / 0.24) ** 2)
                brow_ao = 0.34 * math.exp(-((lv - 0.28) / 0.15) ** 2)
                t = _clamp01(0.24 + 0.50 * nose_ridge + 0.30 * cheek_hi - brow_ao + grain * 0.08 - 0.18 * lv)
                col = _lerp_rgb((28, 22, 44), (138, 128, 166), t)
            elif v < 0.75:
                # Rich dark espresso-brown leather belt with subtle stitching
                lu, lv = (u - 0.75) * 4.0, (v - 0.5) * 4.0
                edge = min(lv, 1.0 - lv)
                stitch = 0.18 if ((0.10 < lv < 0.16 or 0.84 < lv < 0.90) and (int(lu * 26.0) % 2 == 0)) else 0.0
                wear = math.exp(-((lv - 0.5) / 0.35) ** 2) * 0.26
                t = _clamp01(0.24 + wear + stitch + grain * 0.20 - 0.28 * (1.0 - _clamp01(edge * 8.0)))
                col = _lerp_rgb((26, 17, 18), (98, 70, 56), t)
            elif u < 0.25:
                # Aged silver-ivory sculpted skull buckle
                lu, lv = u * 4.0, (v - 0.75) * 4.0
                dx, dy = (lu - 0.5) * 2.0, (lv - 0.44) * 2.0
                dome = _clamp01(1.0 - (dx * dx * 0.82 + dy * dy * 0.72))
                t = _clamp01(0.26 + 0.72 * dome + grain * 0.12)
                col = _lerp_rgb((74, 68, 82), (218, 212, 220), t)
            elif u < 0.5:
                # Dark slate-brown gloved leather & grounded boots
                lu, lv = (u - 0.25) * 4.0, (v - 0.75) * 4.0
                hi = math.exp(-((lv - 0.30) / 0.32) ** 2) * 0.28
                t = _clamp01(0.22 + hi + grain * 0.16 - 0.18 * lv)
                col = _lerp_rgb((22, 18, 28), (78, 68, 84), t)
            elif u < 0.75:
                # Royal violet amethyst brooch inlay
                lu, lv = (u - 0.5) * 4.0, (v - 0.75) * 4.0
                d = math.hypot((lu - 0.5) * 2.0, (lv - 0.5) * 2.0)
                t = _clamp01(1.0 - d * 0.88)
                col = _lerp_rgb((56, 14, 112), (214, 102, 255), t)
            else:
                # Intense glowing violet-magenta eyes & arcane fire gradient
                lu, lv = (u - 0.75) * 4.0, (v - 0.75) * 4.0
                d = math.hypot((lu - 0.5) * 2.0, (lv - 0.52) * 1.9)
                t = _clamp01(1.0 - d * 0.92)
                col = _lerp_rgb((108, 18, 208), (255, 198, 255), t ** 0.85)

            k = row + px * 3
            rgb[k] = int(_clamp01(col[0] / 255.0) * 255.0)
            rgb[k + 1] = int(_clamp01(col[1] / 255.0) * 255.0)
            rgb[k + 2] = int(_clamp01(col[2] / 255.0) * 255.0)

    return encode_png_rgb(size, size, rgb)


def _vsub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def _vadd(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def _vscale(a, s): return (a[0] * s, a[1] * s, a[2] * s)
def _vcross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def _vnorm(a):
    l = math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2])
    return (a[0] / l, a[1] / l, a[2] / l) if l > 1e-10 else (0.0, 1.0, 0.0)


def _norm_weights(pairs):
    merged = {}
    for j, w in pairs:
        if w > 1e-5:
            merged[int(j)] = merged.get(int(j), 0.0) + float(w)
    top = sorted(merged.items(), key=lambda kv: -kv[1])[:4]
    if not top:
        return (0, 0, 0, 0), (1.0, 0.0, 0.0, 0.0)
    tot = sum(w for _, w in top) or 1.0
    js = [j for j, _ in top] + [0] * (4 - len(top))
    ws = [w / tot for _, w in top] + [0.0] * (4 - len(top))
    return tuple(js), tuple(ws)


def _uv_in(region, su: float, sv: float):
    u0, v0, u1, v1 = region
    return (u0 + _clamp01(su) * (u1 - u0), v0 + _clamp01(sv) * (v1 - v0))


class PrimBuilder:
    def __init__(self, material_idx: int, skinned: bool = True):
        self.mat = material_idx
        self.skinned = skinned
        self.pos = []
        self.nrm = []
        self.uv = []
        self.joints = []
        self.weights = []

    def add_tri(self, p0, p1, p2, uv0, uv1, uv2, wfn, n_override=None, smooth_nrms=None):
        fn = n_override if n_override is not None else _vnorm(_vcross(_vsub(p1, p0), _vsub(p2, p0)))
        for idx, (p, t) in enumerate(((p0, uv0), (p1, uv1), (p2, uv2))):
            self.pos.append(p)
            self.nrm.append(_vnorm(smooth_nrms[idx]) if smooth_nrms is not None else fn)
            self.uv.append(t)
            if self.skinned:
                j4, w4 = wfn(p)
                self.joints.append(j4)
                self.weights.append(w4)

    def add_quad(self, p0, p1, p2, p3, uv0, uv1, uv2, uv3, wfn, two_sided=False, smooth_nrms=None):
        if smooth_nrms is not None:
            n0, n1, n2, n3 = smooth_nrms
            self.add_tri(p0, p1, p2, uv0, uv1, uv2, wfn, smooth_nrms=(n0, n1, n2))
            self.add_tri(p0, p2, p3, uv0, uv2, uv3, wfn, smooth_nrms=(n0, n2, n3))
            if two_sided:
                rn = lambda v: (-v[0], -v[1], -v[2])
                self.add_tri(p2, p1, p0, uv2, uv1, uv0, wfn, smooth_nrms=(rn(n2), rn(n1), rn(n0)))
                self.add_tri(p3, p2, p0, uv3, uv2, uv0, wfn, smooth_nrms=(rn(n3), rn(n2), rn(n0)))
        else:
            self.add_tri(p0, p1, p2, uv0, uv1, uv2, wfn)
            self.add_tri(p0, p2, p3, uv0, uv2, uv3, wfn)
            if two_sided:
                self.add_tri(p2, p1, p0, uv2, uv1, uv0, wfn)
                self.add_tri(p3, p2, p0, uv3, uv2, uv0, wfn)

    def add_ribbon_strip(self, center_pts, normal_pts, half_widths, thickness, region, wfn):
        n = len(center_pts)
        if n < 2:
            return
        left_f, right_f, left_b, right_b = [], [], [], []
        for i in range(n):
            p = center_pts[i]
            nrm = _vnorm(normal_pts[i])
            if i == 0:
                tang = _vnorm(_vsub(center_pts[1], center_pts[0]))
            elif i == n - 1:
                tang = _vnorm(_vsub(center_pts[-1], center_pts[-2]))
            else:
                tang = _vnorm(_vsub(center_pts[i + 1], center_pts[i - 1]))
            side = _vnorm(_vcross(tang, nrm))
            hw = half_widths[i]
            left_f.append(_vadd(_vadd(p, _vscale(side, -hw)), _vscale(nrm, thickness)))
            right_f.append(_vadd(_vadd(p, _vscale(side, hw)), _vscale(nrm, thickness)))
            left_b.append(_vadd(_vadd(p, _vscale(side, -hw * 1.12)), _vscale(nrm, -thickness * 0.30)))
            right_b.append(_vadd(_vadd(p, _vscale(side, hw * 1.12)), _vscale(nrm, -thickness * 0.30)))
        for i in range(n - 1):
            u0, u1 = i / float(n - 1), (i + 1) / float(n - 1)
            self.add_quad(
                left_f[i], right_f[i], right_f[i + 1], left_f[i + 1],
                _uv_in(region, u0, 0.0), _uv_in(region, u0, 1.0),
                _uv_in(region, u1, 1.0), _uv_in(region, u1, 0.0), wfn, two_sided=True,
            )
            self.add_quad(
                left_b[i], left_f[i], left_f[i + 1], left_b[i + 1],
                _uv_in(region, u0, 0.04), _uv_in(region, u0, 0.32),
                _uv_in(region, u1, 0.32), _uv_in(region, u1, 0.04), wfn, two_sided=True,
            )
            self.add_quad(
                right_f[i], right_b[i], right_b[i + 1], right_f[i + 1],
                _uv_in(region, u0, 0.68), _uv_in(region, u0, 0.96),
                _uv_in(region, u1, 0.96), _uv_in(region, u1, 0.68), wfn, two_sided=True,
            )
        c0 = _uv_in(region, 0.5, 0.5)
        self.add_quad(left_b[0], right_b[0], right_f[0], left_f[0], c0, c0, c0, c0, wfn, two_sided=True)
        self.add_quad(left_f[-1], right_f[-1], right_b[-1], left_b[-1], c0, c0, c0, c0, wfn, two_sided=True)

    def add_diamond_plate(self, center, nrm, up, rx, ry, thick, region, wfn):
        n = _vnorm(nrm)
        u = _vnorm(up)
        s = _vnorm(_vcross(u, n))
        pts_f = [
            _vadd(_vadd(center, _vscale(u, ry)), _vscale(n, thick)),
            _vadd(_vadd(center, _vscale(s, rx)), _vscale(n, thick)),
            _vadd(_vadd(center, _vscale(u, -ry)), _vscale(n, thick)),
            _vadd(_vadd(center, _vscale(s, -rx)), _vscale(n, thick)),
        ]
        apex = _vadd(center, _vscale(n, thick * 1.85))
        uvs = [_uv_in(region, 0.5, 0.05), _uv_in(region, 0.95, 0.5), _uv_in(region, 0.5, 0.95), _uv_in(region, 0.05, 0.5)]
        uv_a = _uv_in(region, 0.5, 0.5)
        for i in range(4):
            j = (i + 1) % 4
            self.add_tri(pts_f[i], pts_f[j], apex, uvs[i], uvs[j], uv_a, wfn)
            bi = _vadd(pts_f[i], _vscale(n, -thick * 1.25))
            bj = _vadd(pts_f[j], _vscale(n, -thick * 1.25))
            self.add_quad(bi, bj, pts_f[j], pts_f[i], uvs[i], uvs[j], uvs[j], uvs[i], wfn, two_sided=True)

    def add_box(self, cx, cy, cz, hx, hy, hz, region, wfn):
        p = [
            (cx - hx, cy - hy, cz - hz), (cx + hx, cy - hy, cz - hz),
            (cx + hx, cy + hy, cz - hz), (cx - hx, cy + hy, cz - hz),
            (cx - hx, cy - hy, cz + hz), (cx + hx, cy - hy, cz + hz),
            (cx + hx, cy + hy, cz + hz), (cx - hx, cy + hy, cz + hz),
        ]
        uv0, uv1, uv2, uv3 = _uv_in(region, 0.1, 0.1), _uv_in(region, 0.9, 0.1), _uv_in(region, 0.9, 0.9), _uv_in(region, 0.1, 0.9)
        for a, b, c, d in [(4, 5, 6, 7), (1, 0, 3, 2), (5, 1, 2, 6), (0, 4, 7, 3), (7, 6, 2, 3), (0, 1, 5, 4)]:
            self.add_quad(p[a], p[b], p[c], p[d], uv0, uv1, uv2, uv3, wfn)


def add_ellipsoid(pb: PrimBuilder, cx, cy, cz, rx, ry, rz, segs, rings, region, wfn, front_bias=0.0):
    grid = []
    for r in range(rings + 1):
        phi = -math.pi * 0.5 + math.pi * (r / float(rings))
        cp, sp = math.cos(phi), math.sin(phi)
        row = []
        for s in range(segs + 1):
            th = 2.0 * math.pi * (s / float(segs))
            ct, st = math.cos(th), math.sin(th)
            x = cx + rx * cp * st
            y = cy + ry * sp
            z = cz + rz * cp * ct + front_bias * (ct if ct > 0 else 0.0) * cp
            n = _vnorm((cp * st / max(1e-4, rx), sp / max(1e-4, ry), cp * ct / max(1e-4, rz)))
            row.append(((x, y, z), n, _uv_in(region, s / float(segs), 1.0 - r / float(rings))))
        grid.append(row)
    for r in range(rings):
        for s in range(segs):
            a, b = grid[r][s], grid[r][s + 1]
            c, d = grid[r + 1][s + 1], grid[r + 1][s]
            pb.add_quad(a[0], b[0], c[0], d[0], a[2], b[2], c[2], d[2], wfn,
                        smooth_nrms=(a[1], b[1], c[1], d[1]))


def build_joint_map(gltf):
    joints = gltf["skins"][0]["joints"]
    return {gltf["nodes"][ni]["name"]: ji for ji, ni in enumerate(joints)}


def build_robe(J):
    cloth = PrimBuilder(0, True)
    metal = PrimBuilder(2, True)

    def robe_w(p):
        x, y, _ = p
        if y >= 1.50:
            return _norm_weights([(J["chest"], 1.0)])
        if y >= 1.24:
            t = (y - 1.24) / 0.26
            return _norm_weights([(J["chest"], 0.25 + 0.75 * t), (J["spine"], 0.75 - 0.75 * t)])
        if y >= 1.07:
            t = (y - 1.07) / 0.17
            return _norm_weights([(J["spine"], 0.45 * t), (J["hips"], 1.0 - 0.45 * t)])
        leg_t = _clamp01((1.07 - y) / 0.48)
        lower_t = _clamp01((0.68 - y) / 0.40)
        side_r = _clamp01((-x + 0.08) / 0.16)
        side_l = 1.0 - side_r
        w_hip = 1.0 - 0.62 * leg_t
        w_leg = 0.62 * leg_t
        ul = w_leg * (1.0 - 0.42 * lower_t)
        ll = w_leg * (0.42 * lower_t)
        return _norm_weights([
            (J["hips"], w_hip),
            (J["upperleg.l"], ul * side_l),
            (J["lowerleg.l"], ll * side_l),
            (J["upperleg.r"], ul * side_r),
            (J["lowerleg.r"], ll * side_r),
        ])

    profile = [
        (0.115, 0.475, 0.320, 0.024),
        (0.28,  0.420, 0.284, 0.020),
        (0.48,  0.348, 0.240, 0.015),
        (0.70,  0.280, 0.196, 0.010),
        (0.92,  0.228, 0.156, 0.006),
        (1.08,  0.192, 0.132, 0.003),
        (1.22,  0.172, 0.122, 0.002),
        (1.40,  0.192, 0.134, 0.002),
        (1.58,  0.220, 0.146, 0.002),
        (1.78,  0.242, 0.148, 0.001),
    ]

    def robe_pt(t_idx, th, expand=0.0):
        y_base, rx, rz, fa = profile[t_idx]
        ct, st = math.cos(th), math.sin(th)
        hem_factor = max(0.0, 1.0 - (y_base - 0.115) / 0.55)
        dip = 0.0
        if hem_factor > 0:
            side_point = (st * st) * (-0.020)
            back_point = max(0.0, -ct) ** 1.8 * (-0.048)   # crisp dramatic back V-hem!
            front_arch = max(0.0, ct) ** 2.6 * (0.042)
            dip = (side_point + back_point + front_arch) * hem_factor
        y = max(0.068, y_base + dip)
        fold = math.cos(th * 8.0) * fa + math.sin(th * 4.0) * fa * 0.32
        return ((rx + expand + fold * 0.85) * st, y, (rz + expand + fold * 0.65) * ct)

    segs = 36
    rings = len(profile)
    verts = [[robe_pt(ri, (si / float(segs)) * math.pi * 2.0) for si in range(segs + 1)] for ri in range(rings)]
    nrms = []
    for ri in range(rings):
        row_n = []
        for si in range(segs + 1):
            du = _vsub(verts[ri][(si + 1) % segs], verts[ri][(si - 1) % segs])
            dv = _vsub(verts[min(rings - 1, ri + 1)][si], verts[max(0, ri - 1)][si])
            row_n.append(_vnorm(_vcross(dv, du)))
        nrms.append(row_n)

    for ri in range(rings - 1):
        v0, v1 = 1.0 - ri / float(rings - 1), 1.0 - (ri + 1) / float(rings - 1)
        for si in range(segs):
            u0, u1 = si / float(segs), (si + 1) / float(segs)
            th_mid = ((si + 0.5) / float(segs)) * math.pi * 2.0
            reg = UV_UNDER if (ri <= 5 and abs(math.sin(th_mid)) < 0.24) else UV_ROBE
            cloth.add_quad(
                verts[ri][si], verts[ri][si + 1], verts[ri + 1][si + 1], verts[ri + 1][si],
                _uv_in(reg, u0, v0), _uv_in(reg, u1, v0),
                _uv_in(reg, u1, v1), _uv_in(reg, u0, v1),
                robe_w, two_sided=True,
                smooth_nrms=(nrms[ri][si], nrms[ri][si + 1], nrms[ri + 1][si + 1], nrms[ri + 1][si]),
            )

    inner_pts = [robe_pt(0, (si / float(segs)) * math.pi * 2.0, expand=-0.032) for si in range(segs + 1)]
    for si in range(segs):
        cloth.add_quad(
            inner_pts[si], inner_pts[si + 1], verts[0][si + 1], verts[0][si],
            _uv_in(UV_VOID, 0.2, 0.2), _uv_in(UV_VOID, 0.8, 0.2),
            _uv_in(UV_UNDER, 0.8, 0.8), _uv_in(UV_UNDER, 0.2, 0.8),
            robe_w, two_sided=True,
        )

    # Broad pewter-silver bottom hem border
    hem_c = [robe_pt(0, (si / float(segs)) * math.pi * 2.0, expand=0.004) for si in range(segs + 1)]
    hem_n = [nrms[0][si] for si in range(segs + 1)]
    metal.add_ribbon_strip(hem_c, hem_n, [0.029] * (segs + 1), 0.011, UV_SILVER, robe_w)

    # Front & Back split-panel gothic borders, clean side chevrons & sculpted diamonds
    for face_sign, th_center in [(1.0, 0.0), (-1.0, math.pi)]:
        for side_s in (-1.0, 1.0):
            pts_l, nrm_l, hw_l = [], [], []
            for ri in range(0, 6):
                ang = th_center + side_s * (0.14 + (5 - ri) * 0.044) * face_sign
                pts_l.append(robe_pt(ri, ang, expand=0.006))
                nrm_l.append((math.sin(ang), 0.12, math.cos(ang)))
                hw_l.append(0.020 if ri == 0 else 0.016)
            metal.add_ribbon_strip(pts_l, nrm_l, hw_l, 0.010, UV_SILVER, robe_w)

            # Crisp straight angled chevron peak on lower skirt sides (matches back & front of образец.png!)
            p_hem_out = robe_pt(0, th_center + side_s * 0.92 * face_sign, expand=0.006)
            p_mid_up = robe_pt(1, th_center + side_s * 0.56 * face_sign, expand=0.007)
            p_hem_in = robe_pt(0, th_center + side_s * 0.36 * face_sign, expand=0.006)
            metal.add_ribbon_strip(
                [p_hem_in, p_mid_up, p_hem_out],
                [(math.sin(th_center + side_s * a * face_sign), 0.12, math.cos(th_center + side_s * a * face_sign)) for a in (0.36, 0.56, 0.92)],
                [0.015, 0.017, 0.015], 0.009, UV_SILVER, robe_w,
            )

            # Upper chest/back V-framing lines sweep seamlessly beneath the mantle border
            pts_u, nrm_u = [], []
            for ri in range(5, 9):
                t = (ri - 5) / 3.0
                ang = th_center + side_s * (0.14 + t * 0.10) * face_sign
                pts_u.append(robe_pt(ri, ang, expand=0.004))
                nrm_u.append((math.sin(ang), 0.05, math.cos(ang)))
            metal.add_ribbon_strip(pts_u, nrm_u, [0.015] * 4, 0.009, UV_SILVER, robe_w)

        # Central sculpted gothic diamond emblems (front & back lower panels)
        for ri_a, rf_a, rx_d, ry_d in [(1, 0.25, 0.036, 0.072), (3, 0.18, 0.026, 0.054)]:
            pa = robe_pt(ri_a, th_center, expand=0.008)
            pb = robe_pt(ri_a + 1, th_center, expand=0.008)
            cp = _vadd(_vscale(pa, 1.0 - rf_a), _vscale(pb, rf_a))
            metal.add_diamond_plate(cp, (0.0, 0.12, face_sign), (0.0, 1.0, 0.0), rx_d, ry_d, 0.010, UV_SILVER, robe_w)

        p_chest_d = robe_pt(6, th_center, expand=0.008)
        metal.add_diamond_plate(p_chest_d, (0.0, 0.06, face_sign), (0.0, 1.0, 0.0), 0.025, 0.044, 0.008, UV_SILVER, robe_w)

    return [cloth, metal]


def build_collar_mantle(J):
    """Sharp angular V-point WoW shoulder mantle/cowl matching front & back of образец.png!"""
    cloth = PrimBuilder(0, True)
    metal = PrimBuilder(2, True)
    wfn = lambda p: _norm_weights([(J["chest"], 1.0)])

    segs = 40
    inner_ring, outer_ring, inner_n, outer_n = [], [], [], []
    for i in range(segs + 1):
        th = (i / float(segs)) * math.pi * 2.0
        st, ct = math.sin(th), math.cos(th)
        ix = 0.165 * st
        iy = 1.860 - 0.015 * max(0.0, ct) + 0.010 * max(0.0, -ct)
        iz = 0.140 * ct
        inner_ring.append((ix, iy, iz))
        inner_n.append(_vnorm((st * 0.5, 0.85, ct * 0.5)))

        # Crisp LINEAR V-shape front & back (no rounded bowl!)
        front_v = max(0.0, ct) ** 1.45 if ct > 0 else 0.0
        back_v = max(0.0, -ct) ** 1.35 if ct < 0 else 0.0
        # Extra sharp peak right at centerline
        f_tip = max(0.0, ct - 0.65) / 0.35
        b_tip = max(0.0, -ct - 0.55) / 0.45
        side_w = abs(st) ** 1.2
        ox = (0.315 + 0.075 * side_w) * st
        oy = 1.795 - 0.215 * front_v - 0.070 * (f_tip ** 1.4) - 0.295 * back_v - 0.095 * (b_tip ** 1.4)
        oz = (0.192 + 0.028 * front_v + 0.036 * back_v) * ct
        outer_ring.append((ox, oy, oz))
        outer_n.append(_vnorm((st * 0.65, 0.48, ct * 0.65)))

    for i in range(segs):
        u0, u1 = i / float(segs), (i + 1) / float(segs)
        cloth.add_quad(
            outer_ring[i], outer_ring[i + 1], inner_ring[i + 1], inner_ring[i],
            _uv_in(UV_ROBE, u0, 0.10), _uv_in(UV_ROBE, u1, 0.10),
            _uv_in(UV_ROBE, u1, 0.65), _uv_in(UV_ROBE, u0, 0.65),
            wfn, two_sided=True,
            smooth_nrms=(outer_n[i], outer_n[i + 1], inner_n[i + 1], inner_n[i]),
        )

    # Thick forged pewter-silver gothic border framing the sharp V-mantle!
    metal.add_ribbon_strip(outer_ring, outer_n, [0.022] * (segs + 1), 0.012, UV_SILVER, wfn)

    # Glowing dark amethyst chest brooch jewel inside sharp front V
    metal.add_diamond_plate((0.0, 1.665, 0.200), (0.0, 0.22, 1.0), (0.0, 1.0, 0.0), 0.030, 0.056, 0.013, UV_SILVER, wfn)
    cloth.add_diamond_plate((0.0, 1.665, 0.210), (0.0, 0.22, 1.0), (0.0, 1.0, 0.0), 0.019, 0.036, 0.009, UV_AMETH, wfn)
    # Back diamond gothic emblem on the sharp back V
    metal.add_diamond_plate((0.0, 1.610, -0.204), (0.0, 0.22, -1.0), (0.0, 1.0, 0.0), 0.032, 0.058, 0.013, UV_SILVER, wfn)

    return [cloth, metal]


def build_pauldrons(J):
    """Wide curved layered WoW steel pauldrons (pulled clear of chest mantle — zero clipping!)."""
    steel = PrimBuilder(2, True)
    accent = PrimBuilder(0, True)

    for side in (-1.0, 1.0):
        arm_j = J["upperarm.l"] if side > 0 else J["upperarm.r"]
        chest_j = J["chest"]

        def pw(p, aj=arm_j, cj=chest_j):
            t = _clamp01((abs(p[0]) - 0.26) / 0.20)
            return _norm_weights([(cj, 1.0 - 0.65 * t), (aj, 0.65 * t)])

        for tier, (x0, x1, y0, flare_y, half_z, thick_y) in enumerate([
            (0.245, 0.59, 1.795, 0.145, 0.185, 0.042),  # broad upper winged plate
            (0.285, 0.51, 1.700, 0.048, 0.168, 0.034),  # lower overlapping shoulder guard
        ]):
            nu, nv = 8, 8
            grid_top, grid_bot, grid_n = [], [], []
            for iu in range(nu + 1):
                u = iu / float(nu)
                row_t, row_b, row_n = [], [], []
                z_taper = 1.0 - 0.84 * (u ** 1.35)
                for iv in range(nv + 1):
                    v = (iv / float(nv)) * 2.0 - 1.0
                    x = side * (x0 + (x1 - x0) * u)
                    arch_z = -0.068 * (v * v)
                    wing_up = flare_y * (u ** 1.25) * (1.0 - 0.42 * v * v)
                    y_top = y0 + arch_z + wing_up
                    z = v * half_z * z_taper - 0.015 * u
                    th = thick_y * (1.0 - 0.60 * u)
                    nrm = _vnorm((side * (0.28 + 0.14 * u), 0.88, v * 0.52))
                    row_t.append((x, y_top, z))
                    row_b.append((x, y_top - th, z))
                    row_n.append(nrm)
                grid_top.append(row_t)
                grid_bot.append(row_b)
                grid_n.append(row_n)

            for iu in range(nu):
                for iv in range(nv):
                    a, b = grid_top[iu][iv], grid_top[iu + 1][iv]
                    c, d = grid_top[iu + 1][iv + 1], grid_top[iu][iv + 1]
                    na, nb, nc, nd = grid_n[iu][iv], grid_n[iu + 1][iv], grid_n[iu + 1][iv + 1], grid_n[iu][iv + 1]
                    ua, ub = iu / float(nu), (iu + 1) / float(nu)
                    va, vb = iv / float(nv), (iv + 1) / float(nv)
                    reg = UV_STEEL if tier == 0 else UV_GLOVE
                    tgt = steel if tier == 0 else accent
                    if side > 0:
                        tgt.add_quad(a, b, c, d, _uv_in(reg, ua, va), _uv_in(reg, ub, va),
                                     _uv_in(reg, ub, vb), _uv_in(reg, ua, vb), pw, two_sided=True,
                                     smooth_nrms=(na, nb, nc, nd))
                        tgt.add_quad(grid_bot[iu][iv + 1], grid_bot[iu + 1][iv + 1],
                                     grid_bot[iu + 1][iv], grid_bot[iu][iv],
                                     _uv_in(UV_VOID, ua, va), _uv_in(UV_VOID, ub, va),
                                     _uv_in(UV_VOID, ub, vb), _uv_in(UV_VOID, ua, vb), pw, two_sided=True)
                    else:
                        tgt.add_quad(d, c, b, a, _uv_in(reg, ua, vb), _uv_in(reg, ub, vb),
                                     _uv_in(reg, ub, va), _uv_in(reg, ua, va), pw, two_sided=True,
                                     smooth_nrms=(nd, nc, nb, na))
                        tgt.add_quad(grid_bot[iu][iv], grid_bot[iu + 1][iv],
                                     grid_bot[iu + 1][iv + 1], grid_bot[iu][iv + 1],
                                     _uv_in(UV_VOID, ua, va), _uv_in(UV_VOID, ub, va),
                                     _uv_in(UV_VOID, ub, vb), _uv_in(UV_VOID, ua, vb), pw, two_sided=True)

            front_edge = [grid_top[iu][nv] for iu in range(nu + 1)]
            back_edge = [grid_top[iu][0] for iu in range(nu + 1)]
            mid_ridge = [grid_top[iu][nv // 2] for iu in range(nu + 1)]
            steel.add_ribbon_strip(front_edge, [grid_n[iu][nv] for iu in range(nu + 1)], [0.017] * (nu + 1), 0.011, UV_SILVER, pw)
            steel.add_ribbon_strip(back_edge, [grid_n[iu][0] for iu in range(nu + 1)], [0.017] * (nu + 1), 0.011, UV_SILVER, pw)
            if tier == 0:
                steel.add_ribbon_strip(mid_ridge, [grid_n[iu][nv // 2] for iu in range(nu + 1)], [0.012] * (nu + 1), 0.009, UV_SILVER, pw)
                inner_edge = [grid_top[0][iv] for iv in range(nv + 1)]
                steel.add_ribbon_strip(inner_edge, [grid_n[0][iv] for iv in range(nv + 1)], [0.016] * (nv + 1), 0.010, UV_SILVER, pw)

    return [accent, steel]


def build_hood_and_mask(J):
    """Pointed deep fantasy hood (crown arches ABOVE brow so back view is fully covered!)
    + angular dark slate-violet visor mask + fierce glowing violet eye slits."""
    cloth = PrimBuilder(0, True)
    glow = PrimBuilder(1, True)
    metal = PrimBuilder(2, True)
    wfn = lambda p: _norm_weights([(J["head"], 1.0)])

    ns, nt = 14, 24

    def hood_slice(s):
        # Crown peaks ABOVE the front opening (s=0.42 is tallest!) and drapes cleanly down the back!
        cy = 2.045 + 0.075 * math.sin(s * math.pi * 0.88) - 0.025 * (s ** 1.6)
        cz = 0.145 - 0.435 * (s ** 0.90)
        envelope = math.sin((1.0 - s) * math.pi * 0.5) ** 0.72
        # Make mid-hood fuller than opening so back view sees only sleek draped purple cloth!
        mid_swell = 1.0 + 0.24 * math.sin(s * math.pi)
        rx = 0.172 * mid_swell * max(0.05, envelope)
        ry_up = 0.228 * mid_swell * max(0.05, envelope)
        ry_dn = 0.195 * max(0.05, (1.0 - s) ** 0.78)
        return cy, cz, rx, ry_up, ry_dn

    grid_p, grid_n = [], []
    for i in range(ns + 1):
        s = i / float(ns)
        cy, cz, rx, ry_up, ry_dn = hood_slice(s)
        row_p, row_n = [], []
        for j in range(nt + 1):
            a = -math.pi + (j / float(nt)) * 2.0 * math.pi  # 0 = top peak
            sa, ca = math.sin(a), math.cos(a)
            # Crisp pointed Gothic brow arch in front & sharp ridge along top!
            point_up = (max(0.0, ca) ** 2.6) * (0.068 * (1.0 - 0.35 * s))
            # Slightly narrower pinched sides at cheeks (assassin triangle shape, not round egg!)
            pinch = 1.0 - 0.14 * max(0.0, ca)
            x = rx * sa * pinch
            y = cy + (ry_up * ca + point_up if ca >= 0 else ry_dn * ca)
            z = cz + 0.042 * max(0.0, ca) * (1.0 - s) - 0.020 * (1.0 - s) * abs(sa)
            if s < 0.14 and ca < -0.45:
                y = max(1.835, y)
            if i == ns:
                x, y, z = 0.0, 2.055, -0.295
            row_p.append((x, y, z))
            row_n.append(_vnorm((sa * 0.85, ca * 0.75, 0.25 - 1.25 * s)))
        grid_p.append(row_p)
        grid_n.append(row_n)

    for i in range(ns):
        v0, v1 = i / float(ns), (i + 1) / float(ns)
        for j in range(nt):
            u0, u1 = j / float(nt), (j + 1) / float(nt)
            cloth.add_quad(
                grid_p[i][j], grid_p[i][j + 1], grid_p[i + 1][j + 1], grid_p[i + 1][j],
                _uv_in(UV_ROBE, u0, v0), _uv_in(UV_ROBE, u1, v0),
                _uv_in(UV_ROBE, u1, v1), _uv_in(UV_ROBE, u0, v1),
                wfn, two_sided=True,
                smooth_nrms=(grid_n[i][j], grid_n[i][j + 1], grid_n[i + 1][j + 1], grid_n[i + 1][j]),
            )

    # Dark inner shadow cavity inside hood opening
    rim_outer = [grid_p[0][j] for j in range(nt + 1)]
    rim_n = [_vnorm((grid_p[0][j][0], grid_p[0][j][1] - 2.04, 0.78)) for j in range(nt + 1)]
    rim_inner = [(p[0] * 0.74, 2.045 + (p[1] - 2.045) * 0.78, p[2] - 0.115) for p in rim_outer]
    for j in range(nt):
        cloth.add_quad(
            rim_inner[j], rim_inner[j + 1], rim_outer[j + 1], rim_outer[j],
            _uv_in(UV_VOID, 0.2, 0.2), _uv_in(UV_VOID, 0.8, 0.2),
            _uv_in(UV_VOID, 0.8, 0.8), _uv_in(UV_VOID, 0.2, 0.8),
            wfn, two_sided=True,
        )

    # Sleek thinner pewter-silver border ONLY along upper/side arch (tapered at bottom chin)
    rim_hw = [0.008 + 0.008 * max(0.0, math.cos(-math.pi + (j / float(nt)) * 2.0 * math.pi)) for j in range(nt + 1)]
    metal.add_ribbon_strip(rim_outer, rim_n, rim_hw, 0.009, UV_SILVER, wfn)

    # --- Sculpted dark slate-violet angular visor mask tucked deeply in hood shadow ---
    mask_rows = [
        (2.190, 0.090, 0.132, 0.088),
        (2.122, 0.114, 0.148, 0.092),
        (2.052, 0.112, 0.156, 0.092),
        (1.964, 0.082, 0.146, 0.088),
        (1.885, 0.022, 0.130, 0.088),
    ]
    cols = [-1.0, -0.50, 0.0, 0.50, 1.0]
    m_pts, m_n = [], []
    for ri, (my, mw, zc, ze) in enumerate(mask_rows):
        rp, rn = [], []
        for ci, cf in enumerate(cols):
            ax = abs(cf)
            x = cf * mw
            z = zc + (ze - zc) * (ax ** 1.18) + (0.015 if ci == 2 and 1 <= ri <= 3 else 0.0)
            y = my + (0.008 if ci == 2 and ri == 1 else 0.0)
            rp.append((x, y, z))
            rn.append(_vnorm((cf * 0.78, 0.10 - 0.08 * ri, 0.80)))
        m_pts.append(rp)
        m_n.append(rn)
    for ri in range(len(mask_rows) - 1):
        v0, v1 = ri / float(len(mask_rows) - 1), (ri + 1) / float(len(mask_rows) - 1)
        for ci in range(len(cols) - 1):
            u0, u1 = ci / float(len(cols) - 1), (ci + 1) / float(len(cols) - 1)
            metal.add_quad(
                m_pts[ri][ci + 1], m_pts[ri][ci], m_pts[ri + 1][ci], m_pts[ri + 1][ci + 1],
                _uv_in(UV_MASK, u1, v0), _uv_in(UV_MASK, u0, v0),
                _uv_in(UV_MASK, u0, v1), _uv_in(UV_MASK, u1, v1),
                wfn, two_sided=True,
                smooth_nrms=(m_n[ri][ci + 1], m_n[ri][ci], m_n[ri + 1][ci], m_n[ri + 1][ci + 1]),
            )

    # Fierce recessed dark eye sockets + glowing violet-magenta almond eye slits
    for side in (-1.0, 1.0):
        sock = [
            (side * 0.020, 2.092, 0.158),
            (side * 0.088, 2.126, 0.130),
            (side * 0.084, 2.078, 0.128),
            (side * 0.024, 2.056, 0.154),
        ]
        p_in = (side * 0.024, 2.076, 0.166)
        p_out = (side * 0.082, 2.110, 0.140)
        p_top = (side * 0.052, 2.112, 0.158)
        p_bot = (side * 0.054, 2.074, 0.158)
        if side > 0:
            cloth.add_quad(sock[0], sock[1], sock[2], sock[3],
                           _uv_in(UV_VOID, 0.2, 0.2), _uv_in(UV_VOID, 0.8, 0.2),
                           _uv_in(UV_VOID, 0.8, 0.8), _uv_in(UV_VOID, 0.2, 0.8), wfn, two_sided=True)
            glow.add_quad(p_in, p_top, p_out, p_bot,
                          _uv_in(UV_EYE, 0.08, 0.5), _uv_in(UV_EYE, 0.5, 0.08),
                          _uv_in(UV_EYE, 0.92, 0.5), _uv_in(UV_EYE, 0.5, 0.92), wfn, two_sided=True)
        else:
            cloth.add_quad(sock[3], sock[2], sock[1], sock[0],
                           _uv_in(UV_VOID, 0.2, 0.2), _uv_in(UV_VOID, 0.8, 0.2),
                           _uv_in(UV_VOID, 0.8, 0.8), _uv_in(UV_VOID, 0.2, 0.8), wfn, two_sided=True)
            glow.add_quad(p_bot, p_out, p_top, p_in,
                          _uv_in(UV_EYE, 0.5, 0.92), _uv_in(UV_EYE, 0.92, 0.5),
                          _uv_in(UV_EYE, 0.5, 0.08), _uv_in(UV_EYE, 0.08, 0.5), wfn, two_sided=True)

    return [cloth, glow, metal]


def build_sleeves(J):
    cloth = PrimBuilder(0, True)
    metal = PrimBuilder(2, True)

    for side in (-1.0, 1.0):
        ua = J["upperarm.l"] if side > 0 else J["upperarm.r"]
        la = J["lowerarm.l"] if side > 0 else J["lowerarm.r"]

        def sw(p, uaj=ua, laj=la):
            ax = abs(p[0])
            if ax < 0.48:
                return _norm_weights([(uaj, 1.0)])
            if ax > 0.68:
                return _norm_weights([(laj, 1.0)])
            t = (ax - 0.48) / 0.20
            return _norm_weights([(uaj, 1.0 - t), (laj, t)])

        stations = [
            (0.20, 0.095, 0.094, 1.730, -0.012),
            (0.36, 0.090, 0.088, 1.730, -0.016),
            (0.54, 0.094, 0.090, 1.728, -0.020),
            (0.76, 0.116, 0.106, 1.726, -0.014),
            (0.928, 0.134, 0.120, 1.724, -0.008),
        ]
        segs = 16
        rings_p, rings_n = [], []
        for idx, (xd, ry, rz, yc, zc) in enumerate(stations):
            rp, rn = [], []
            for j in range(segs + 1):
                th = (j / float(segs)) * math.pi * 2.0
                ct, st = math.cos(th), math.sin(th)
                flare_x = 0.026 * max(0.0, -ct) if idx == len(stations) - 1 else 0.0
                rp.append((side * (xd + flare_x), yc + ry * ct, zc + rz * st))
                rn.append(_vnorm((side * 0.15, ct, st)))
            rings_p.append(rp)
            rings_n.append(rn)

        for i in range(len(stations) - 1):
            u0, u1 = i / float(len(stations) - 1), (i + 1) / float(len(stations) - 1)
            for j in range(segs):
                v0, v1 = j / float(segs), (j + 1) / float(segs)
                p0, p1, p2, p3 = rings_p[i][j], rings_p[i][j + 1], rings_p[i + 1][j + 1], rings_p[i + 1][j]
                n0, n1, n2, n3 = rings_n[i][j], rings_n[i][j + 1], rings_n[i + 1][j + 1], rings_n[i + 1][j]
                if side > 0:
                    cloth.add_quad(p0, p1, p2, p3, _uv_in(UV_ROBE, v0, u0), _uv_in(UV_ROBE, v1, u0),
                                   _uv_in(UV_ROBE, v1, u1), _uv_in(UV_ROBE, v0, u1), sw, two_sided=True,
                                   smooth_nrms=(n0, n1, n2, n3))
                else:
                    cloth.add_quad(p3, p2, p1, p0, _uv_in(UV_ROBE, v0, u1), _uv_in(UV_ROBE, v1, u1),
                                   _uv_in(UV_ROBE, v1, u0), _uv_in(UV_ROBE, v0, u0), sw, two_sided=True,
                                   smooth_nrms=(n3, n2, n1, n0))

        metal.add_ribbon_strip(rings_p[-1], rings_n[-1], [0.021] * (segs + 1), 0.011, UV_SILVER, sw)
        metal.add_ribbon_strip(rings_p[-2], rings_n[-2], [0.015] * (segs + 1), 0.008, UV_STEEL, sw)
        gem_p = (side * 0.85, 1.728, -0.122)
        metal.add_diamond_plate(gem_p, (0.0, 0.0, -1.0), (side, 0.0, 0.0), 0.022, 0.044, 0.008, UV_SILVER, sw)
        cloth.add_diamond_plate((gem_p[0], gem_p[1], gem_p[2] - 0.006), (0.0, 0.0, -1.0), (side, 0.0, 0.0), 0.012, 0.026, 0.006, UV_AMETH, sw)

    return [cloth, metal]


def build_belt(J):
    leather = PrimBuilder(0, True)
    metal = PrimBuilder(2, True)
    wfn = lambda p: _norm_weights([(J["hips"], 1.0)])

    segs = 32
    y_bot, y_top = 1.062, 1.198
    rx, rz = 0.200, 0.144
    pts_b, pts_t, nrms = [], [], []
    for i in range(segs + 1):
        th = (i / float(segs)) * math.pi * 2.0
        st, ct = math.sin(th), math.cos(th)
        dip = -0.024 * (max(0.0, ct) ** 2.6)
        pts_b.append((rx * st, y_bot + dip, rz * ct))
        pts_t.append((rx * st * 0.96, y_top + dip * 0.45, rz * ct * 0.96))
        nrms.append(_vnorm((st / rx, 0.08, ct / rz)))

    for i in range(segs):
        u0, u1 = i / float(segs), (i + 1) / float(segs)
        leather.add_quad(
            pts_b[i], pts_b[i + 1], pts_t[i + 1], pts_t[i],
            _uv_in(UV_LEATH, u0, 0.95), _uv_in(UV_LEATH, u1, 0.95),
            _uv_in(UV_LEATH, u1, 0.05), _uv_in(UV_LEATH, u0, 0.05),
            wfn, two_sided=True,
            smooth_nrms=(nrms[i], nrms[i + 1], nrms[i + 1], nrms[i]),
        )

    metal.add_ribbon_strip(pts_t, nrms, [0.011] * (segs + 1), 0.008, UV_SILVER, wfn)
    metal.add_ribbon_strip(pts_b, nrms, [0.011] * (segs + 1), 0.008, UV_SILVER, wfn)

    for ang_deg in (-120, -60, 60, 120):
        th = math.radians(ang_deg)
        p = ((rx + 0.008) * math.sin(th), 1.125, (rz + 0.008) * math.cos(th))
        metal.add_diamond_plate(p, _vnorm((math.sin(th), 0.0, math.cos(th))), (0.0, 1.0, 0.0), 0.022, 0.036, 0.009, UV_SILVER, wfn)
    metal.add_diamond_plate((0.0, 1.128, -rz - 0.010), (0.0, 0.0, -1.0), (0.0, 1.0, 0.0), 0.048, 0.062, 0.015, UV_SILVER, wfn)

    # Flanking steel wing clasps framing a sharp sculpted ivory skull buckle!
    for s in (-1.0, 1.0):
        metal.add_diamond_plate((s * 0.082, 1.122, rz + 0.010), (s * 0.30, 0.0, 1.0), (0.0, 1.0, 0.0), 0.046, 0.058, 0.014, UV_SILVER, wfn)
    # Rounded cranium + sculpted cheekbones + tapered rounded jaw
    add_ellipsoid(leather, 0.0, 1.150, rz + 0.036, 0.058, 0.056, 0.044, 12, 8, UV_BONE, wfn, front_bias=0.018)
    add_ellipsoid(leather, -0.030, 1.114, rz + 0.050, 0.026, 0.021, 0.024, 8, 6, UV_BONE, wfn)
    add_ellipsoid(leather,  0.030, 1.114, rz + 0.050, 0.026, 0.021, 0.024, 8, 6, UV_BONE, wfn)
    add_ellipsoid(leather,  0.0,   1.078, rz + 0.048, 0.035, 0.026, 0.028, 10, 6, UV_BONE, wfn)
    # Bold forward dark eye sockets, carved nasal triangle & recessed tooth slits
    for s in (-1.0, 1.0):
        add_ellipsoid(leather, s * 0.022, 1.142, rz + 0.080, 0.017, 0.019, 0.013, 8, 6, UV_VOID, wfn)
    add_ellipsoid(leather, 0.0, 1.112, rz + 0.082, 0.010, 0.015, 0.010, 6, 4, UV_VOID, wfn)
    for tx in (-0.016, 0.0, 0.016):
        leather.add_box(tx, 1.076, rz + 0.072, 0.0032, 0.015, 0.006, UV_VOID, wfn)

    return [leather, metal]


def build_boots(J):
    leather = PrimBuilder(0, True)
    metal = PrimBuilder(2, True)

    for side in (-1.0, 1.0):
        fj = J["foot.l"] if side > 0 else J["foot.r"]
        tj = J["toes.l"] if side > 0 else J["toes.r"]
        lj = J["lowerleg.l"] if side > 0 else J["lowerleg.r"]
        cx = side * 0.19

        def bw(p, f_j=fj, t_j=tj, l_j=lj):
            if p[1] > 0.21:
                return _norm_weights([(l_j, 0.65), (f_j, 0.35)])
            if p[2] > 0.06:
                t = _clamp01((p[2] - 0.06) / 0.10)
                return _norm_weights([(f_j, 1.0 - t), (t_j, t)])
            return _norm_weights([(f_j, 1.0)])

        segs = 12
        rings_y = [(0.02, 0.088, 0.102, 0.00), (0.14, 0.078, 0.090, -0.015), (0.31, 0.092, 0.098, -0.015)]
        rp = [[(cx + rx * math.sin(j / segs * math.pi * 2), y, zc + rz * math.cos(j / segs * math.pi * 2))
               for j in range(segs + 1)] for y, rx, rz, zc in rings_y]
        for i in range(len(rings_y) - 1):
            for j in range(segs):
                leather.add_quad(
                    rp[i][j], rp[i][j + 1], rp[i + 1][j + 1], rp[i + 1][j],
                    _uv_in(UV_GLOVE, j / segs, 0.9), _uv_in(UV_GLOVE, (j + 1) / segs, 0.9),
                    _uv_in(UV_GLOVE, (j + 1) / segs, 0.1), _uv_in(UV_GLOVE, j / segs, 0.1),
                    bw, two_sided=True,
                )
        leather.add_box(cx, 0.048, 0.055, 0.086, 0.048, 0.145, UV_GLOVE, bw)
        add_ellipsoid(metal, cx, 0.068, 0.145, 0.080, 0.058, 0.086, 10, 6, UV_STEEL, bw, front_bias=0.026)
        metal.add_box(cx, 0.132, 0.075, 0.072, 0.028, 0.062, UV_STEEL, bw)

    return [leather, metal]


def build_gloved_hands_from_orig(orig_gltf, orig_bin: bytes):
    p0 = orig_gltf["meshes"][3]["primitives"][0]
    pos = read_accessor(orig_gltf, orig_bin, p0["attributes"]["POSITION"])
    nrm = read_accessor(orig_gltf, orig_bin, p0["attributes"]["NORMAL"])
    js = read_accessor(orig_gltf, orig_bin, p0["attributes"]["JOINTS_0"])
    ws = read_accessor(orig_gltf, orig_bin, p0["attributes"]["WEIGHTS_0"])

    pb_glove = PrimBuilder(0, True)
    pb_metal = PrimBuilder(2, True)
    for k in range(0, len(pos), 3):
        tri_p, tri_n, tri_j, tri_w = [], [], [], []
        for idx in (k, k + 1, k + 2):
            p = pos[idx]
            n = _vnorm(nrm[idx])
            tri_p.append((p[0] + n[0] * 0.0042, p[1] + n[1] * 0.0042, p[2] + n[2] * 0.0042))
            tri_n.append(n)
            tri_j.append(js[idx])
            tri_w.append(ws[idx])
        avg_y = (tri_p[0][1] + tri_p[1][1] + tri_p[2][1]) / 3.0
        avg_x = abs((tri_p[0][0] + tri_p[1][0] + tri_p[2][0]) / 3.0)
        is_knuckle = (avg_y > 1.768 and 0.94 < avg_x < 1.05)
        tgt = pb_metal if is_knuckle else pb_glove
        reg = UV_STEEL if is_knuckle else UV_GLOVE
        uvs = [_uv_in(reg, 0.25, 0.25), _uv_in(reg, 0.75, 0.25), _uv_in(reg, 0.5, 0.75)]
        for i in range(3):
            tgt.pos.append(tri_p[i])
            tgt.nrm.append(tri_n[i])
            tgt.uv.append(uvs[i])
            tgt.joints.append(tuple(int(v) for v in tri_j[i]))
            tgt.weights.append(tuple(float(v) for v in tri_w[i]))
    return [pb_glove, pb_metal]


def build_arcane_flame():
    """Larger, graceful swirling violet-magenta arcane flame above the right palm."""
    glow = PrimBuilder(1, skinned=False)
    wisps = [
        (-0.025, 0.060, 0.015, 0.072, 0.225, 0.0),
        (-0.058, 0.045, 0.040, 0.040, 0.145, 1.8),
        (0.018, 0.075, 0.032, 0.038, 0.135, 3.9),
        (-0.015, 0.018, 0.068, 0.030, 0.105, 5.1),
    ]
    segs, rings = 8, 6
    for ox, oy, oz, rad, h, phase in wisps:
        grid = []
        for r in range(rings + 1):
            t = r / float(rings)
            profile = (math.sin(t * math.pi) ** 0.72) * (1.0 - 0.30 * t)
            rr = rad * max(0.03, profile)
            swirl_x = math.sin(t * 4.8 + phase) * 0.024 * t
            swirl_y = math.cos(t * 4.2 + phase) * 0.018 * t
            grid.append([(ox + swirl_x + rr * math.cos(s / segs * math.pi * 2),
                          oy + swirl_y + rr * math.sin(s / segs * math.pi * 2),
                          oz + h * t) for s in range(segs + 1)])
        for r in range(rings):
            for s in range(segs):
                v0, v1 = r / float(rings), (r + 1) / float(rings)
                glow.add_quad(
                    grid[r][s], grid[r][s + 1], grid[r + 1][s + 1], grid[r + 1][s],
                    _uv_in(UV_EYE, s / segs, 1.0 - v0), _uv_in(UV_EYE, (s + 1) / segs, 1.0 - v0),
                    _uv_in(UV_EYE, (s + 1) / segs, 1.0 - v1), _uv_in(UV_EYE, s / segs, 1.0 - v1),
                    None, two_sided=True,
                )
    return [glow]


def append_aligned(buf: bytearray, data: bytes, align: int = 4) -> int:
    while len(buf) % align != 0:
        buf.append(0)
    off = len(buf)
    buf.extend(data)
    return off


def repack_glb(orig_gltf, orig_bin: bytes, out_path: str):
    new_bin = bytearray()
    bv_map, new_bvs, new_accs = {}, [], []

    def add_bv(data: bytes, target=None):
        off = append_aligned(new_bin, data, 4)
        idx = len(new_bvs)
        bv = {"buffer": 0, "byteOffset": off, "byteLength": len(data)}
        if target is not None:
            bv["target"] = target
        new_bvs.append(bv)
        return idx

    acc_remap = {}
    def remap_acc(oi: int) -> int:
        if oi not in acc_remap:
            old_a = orig_gltf["accessors"][oi]
            old_bvi = old_a["bufferView"]
            if old_bvi not in bv_map:
                obv = orig_gltf["bufferViews"][old_bvi]
                raw = orig_bin[obv.get("byteOffset", 0):obv.get("byteOffset", 0) + obv["byteLength"]]
                bv_map[old_bvi] = add_bv(raw, obv.get("target"))
            na = dict(old_a)
            na["bufferView"] = bv_map[old_bvi]
            acc_remap[oi] = len(new_accs)
            new_accs.append(na)
        return acc_remap[oi]

    new_skins = []
    for sk in orig_gltf.get("skins", []):
        ns = dict(sk)
        if "inverseBindMatrices" in ns:
            ns["inverseBindMatrices"] = remap_acc(ns["inverseBindMatrices"])
        new_skins.append(ns)

    new_anims = []
    for a in orig_gltf.get("animations", []):
        na = dict(a)
        na["samplers"] = []
        for s in a.get("samplers", []):
            ns = dict(s)
            ns["input"] = remap_acc(ns["input"])
            ns["output"] = remap_acc(ns["output"])
            na["samplers"].append(ns)
        new_anims.append(na)

    atlas_png = generate_atlas_png(512)
    atlas_bvi = add_bv(atlas_png)
    new_images = [{"name": "necro_atlas", "mimeType": "image/png", "bufferView": atlas_bvi}]
    new_samplers = [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}]
    new_textures = [{"source": 0, "sampler": 0}]
    new_materials = [
        {
            "name": "Necro_Cloth",
            "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0.04, "roughnessFactor": 0.80},
            "doubleSided": True,
        },
        {
            "name": "Necro_Glow",
            "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "baseColorFactor": [0.88, 0.44, 1.0, 1.0],
                                     "metallicFactor": 0.0, "roughnessFactor": 0.25},
            "emissiveFactor": [0.88, 0.26, 1.0],
            "doubleSided": True,
        },
        {
            "name": "Necro_Metal",
            "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0.65, "roughnessFactor": 0.34},
            "doubleSided": True,
        },
    ]

    J = build_joint_map(orig_gltf)
    mesh_builders = [
        ("Robe",              build_robe(J)),
        ("Belt",              build_belt(J)),
        ("Sleeves",           build_sleeves(J)),
        ("Hands",             build_gloved_hands_from_orig(orig_gltf, orig_bin)),
        ("Pauldrons",         build_pauldrons(J)),
        ("Hood",              build_hood_and_mask(J)),
        ("Collar",            build_collar_mantle(J)),
        ("Boots",             build_boots(J)),
        ("Necromancer_Flame", build_arcane_flame()),
    ]

    def write_prim(pb: PrimBuilder):
        n = len(pb.pos)
        pos_b = struct.pack("<" + "f" * (n * 3), *[c for p in pb.pos for c in p])
        nrm_b = struct.pack("<" + "f" * (n * 3), *[c for v in pb.nrm for c in v])
        uv_b = struct.pack("<" + "f" * (n * 2), *[c for t in pb.uv for c in t])
        xs, ys, zs = [p[0] for p in pb.pos], [p[1] for p in pb.pos], [p[2] for p in pb.pos]
        pos_ai = len(new_accs)
        new_accs.append({"bufferView": add_bv(pos_b, 34962), "componentType": 5126, "count": n, "type": "VEC3",
                         "min": [min(xs), min(ys), min(zs)], "max": [max(xs), max(ys), max(zs)]})
        nrm_ai = len(new_accs)
        new_accs.append({"bufferView": add_bv(nrm_b, 34962), "componentType": 5126, "count": n, "type": "VEC3"})
        uv_ai = len(new_accs)
        new_accs.append({"bufferView": add_bv(uv_b, 34962), "componentType": 5126, "count": n, "type": "VEC2"})
        attrs = {"POSITION": pos_ai, "NORMAL": nrm_ai, "TEXCOORD_0": uv_ai}
        if pb.skinned:
            j_b = struct.pack("<" + "B" * (n * 4), *[j for j4 in pb.joints for j in j4])
            w_b = struct.pack("<" + "f" * (n * 4), *[w for w4 in pb.weights for w in w4])
            j_ai = len(new_accs)
            new_accs.append({"bufferView": add_bv(j_b, 34962), "componentType": 5121, "count": n, "type": "VEC4"})
            w_ai = len(new_accs)
            new_accs.append({"bufferView": add_bv(w_b, 34962), "componentType": 5126, "count": n, "type": "VEC4"})
            attrs["JOINTS_0"] = j_ai
            attrs["WEIGHTS_0"] = w_ai
        return {"attributes": attrs, "material": pb.mat, "mode": 4}

    new_meshes, total_tris = [], 0
    for mname, pbs in mesh_builders:
        prims = []
        for pb in pbs:
            if not pb.pos:
                continue
            prims.append(write_prim(pb))
            total_tris += len(pb.pos) // 3
        new_meshes.append({"name": mname, "primitives": prims})

    while len(new_bin) % 4 != 0:
        new_bin.append(0)

    out_gltf = {
        "asset": {"version": "2.0", "generator": "rework_necromancer.py"},
        "scene": orig_gltf.get("scene", 0),
        "scenes": orig_gltf["scenes"],
        "nodes": orig_gltf["nodes"],
        "skins": new_skins,
        "animations": new_anims,
        "meshes": new_meshes,
        "materials": new_materials,
        "textures": new_textures,
        "samplers": new_samplers,
        "images": new_images,
        "accessors": new_accs,
        "bufferViews": new_bvs,
        "buffers": [{"byteLength": len(new_bin)}],
    }

    jbytes = json.dumps(out_gltf, separators=(",", ":")).encode("utf-8")
    while len(jbytes) % 4 != 0:
        jbytes += b" "
    total_len = 12 + 8 + len(jbytes) + 8 + len(new_bin)
    with open(out_path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total_len))
        f.write(struct.pack("<II", len(jbytes), 0x4E4F534A))
        f.write(jbytes)
        f.write(struct.pack("<II", len(new_bin), 0x004E4942))
        f.write(new_bin)

    print(f"Wrote {out_path}: {total_len} bytes, {total_tris} tris, atlas {len(atlas_png)} bytes, "
          f"{len(new_meshes)} meshes, {len(new_anims)} anims")


def main():
    if not os.path.exists(ORIG_GLB):
        shutil.copy2(SRC_GLB, ORIG_GLB)
        print(f"Backed up original to {ORIG_GLB}")
    gltf, bin_data = read_glb(ORIG_GLB)
    repack_glb(gltf, bin_data, SRC_GLB)


if __name__ == "__main__":
    main()

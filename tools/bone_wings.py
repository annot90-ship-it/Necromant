#!/usr/bin/env python3
"""Костяные крылья всадников: строит геометрию, пишет src/BoneWingsData.hpp и картинку-превью.

Пример:  python3 tools/bone_wings.py -o previews
Координаты левого крыла (+X наружу, +Y вверх, +Z вперёд) в метрах модели всадника.
"""
import argparse, os
import numpy as np
from PIL import Image
from model_preview import Model, render

# Плечо на холке коня и длины суставов (те же три сустава, что у крыльев льва).
MOUNT = np.array([0.26, 1.68, 0.36])
ELBOW = np.array([0.66, 0.24, -0.08])
WRIST = np.array([0.80, 0.02, 0.04])
BONE = np.array([218, 208, 180]); CLAW = np.array([92, 82, 70])


def tube(out, a, b, ra, rb, col, n=5):
    a, b = np.array(a, float), np.array(b, float)
    d = (b - a) / np.linalg.norm(b - a)
    u = np.cross(d, [0, 1, 0] if abs(d[1]) < 0.9 else [1, 0, 0]); u /= np.linalg.norm(u)
    v = np.cross(d, u)
    base = len(out[0])
    for p, r in ((a, ra), (b, rb)):
        for k in range(n):
            nr = u * np.cos(2 * np.pi * k / n) + v * np.sin(2 * np.pi * k / n)
            shade = 0.72 + 0.28 * max(0.0, nr @ np.array([-0.3, 0.9, 0.3]))
            out[0].append(p + nr * r); out[1].append(np.clip(col * shade, 0, 255))
    for k in range(n):
        i, j = base + k, base + (k + 1) % n
        out[2].extend([(i, j, j + n), (i, j + n, i + n)])


def chain(out, pts, radii, col=BONE):
    for a, b, ra, rb in zip(pts, pts[1:], radii, radii[1:]):
        tube(out, a, b, ra, rb, col)


def knob(out, p, r):
    p = np.array(p, float)
    tube(out, p - [0, r, 0], p, r * 0.35, r, BONE, 6); tube(out, p, p + [0, r, 0], r, r * 0.35, BONE, 6)


def spike(out, root, length, angle, droop, r):
    """Костяной «шип-перо»: angle — градусы от направления наружу назад."""
    a = np.radians(angle)
    d = np.array([np.cos(a), 0, -np.sin(a)])
    root = np.array(root, float)
    mid = root + d * length * 0.55 + [0, 0.02, 0]
    tip = root + d * length + [0, -droop, 0]
    chain(out, [root, mid, tip - d * 0.09, tip], [r, r * 0.65, r * 0.4, r * 0.08])


def build():
    parts = []
    arm = ([], [], [])
    knob(arm, (0, 0, 0), 0.10); chain(arm, [(0, 0, 0), ELBOW * 0.5 + [0, 0.05, 0.02], ELBOW], [0.075, 0.052, 0.065])
    for i, t in enumerate((0.3, 0.6, 0.88)):
        spike(arm, ELBOW * t, 0.55 + 0.13 * i, 97 - 5 * i, 0.10, 0.032)
    parts.append(arm)
    fore = ([], [], [])
    knob(fore, (0, 0, 0), 0.085)
    chain(fore, [(0, 0, 0), WRIST * 0.5 + [0, 0.035, 0.05], WRIST], [0.045, 0.032, 0.045])
    chain(fore, [(0, -0.02, 0), WRIST * 0.5 + [0, -0.035, -0.05], WRIST], [0.035, 0.025, 0.035])
    for i, t in enumerate((0.12, 0.34, 0.56, 0.78, 0.96)):
        spike(fore, WRIST * t, 0.86 + 0.07 * i, 92 - 6 * i, 0.13, 0.032)
    parts.append(fore)
    hand = ([], [], [])
    knob(hand, (0, 0, 0), 0.072)
    chain(hand, [(0, 0, 0), (0.10, 0.10, 0.10), (0.16, 0.08, 0.20)], [0.035, 0.022, 0.004], CLAW)
    for i, (length, angle) in enumerate(((1.35, 14), (1.38, 30), (1.30, 46), (1.18, 60), (1.05, 73))):
        spike(hand, (0.02 * i, 0, -0.015 * i), length, angle, 0.16, 0.042 - 0.002 * i)
    parts.append(hand)
    return [(np.array(v), np.array(c), np.array(t)) for v, c, t in parts]


def flap(phase):
    """Углы плеча/локтя/кисти в градусах — совпадают с update в GameWorld.cpp."""
    return (8 + 30 * np.sin(phase), 16 * np.sin(phase - 0.7), 20 * np.sin(phase - 1.4))


def header(parts, path):
    o = ['#pragma once', '// Создано tools/bone_wings.py — не править вручную.', 'namespace bonewings {',
         'struct Vertex { float x, y, z; unsigned char r, g, b; };']
    for name, (V, C, T) in zip(('arm', 'fore', 'hand'), parts):
        o.append(f'static const Vertex {name}_vertices[] = {{')
        o += [f'{{{v[0]:.3f}f,{v[1]:.3f}f,{v[2]:.3f}f,{int(c[0])},{int(c[1])},{int(c[2])}}},' for v, c in zip(V, C)]
        o.append('};'); o.append(f'static const unsigned short {name}_indices[] = {{')
        o += [f'{a},{b},{c},' for a, b, c in T]
        o.append('};')
    for name, p in (('mount', MOUNT), ('elbow', ELBOW), ('wrist', WRIST)):
        o.append(f'static const float {name}_offset[3] = {{{p[0]}f, {p[1]}f, {p[2]}f}};')
    o.append('}')
    open(path, 'w').write('\n'.join(o) + '\n')


def posed(parts, phase):
    out = []
    for side in (1, -1):
        M = np.eye(4); M[:3, 3] = MOUNT
        for (V, C, T), off, ang in zip(parts, ((0, 0, 0), ELBOW, WRIST), flap(phase)):
            a = np.radians(ang)
            L = np.eye(4); L[:3, :3] = [[np.cos(a), -np.sin(a), 0], [np.sin(a), np.cos(a), 0], [0, 0, 1]]; L[:3, 3] = off
            M = M @ L
            P = (np.c_[V, np.ones(len(V))] @ M.T)[:, :3] * [side, 1, 1]
            for t in T:
                out.append(dict(P=P[t], I=np.array([[0, 1, 2]]), uv=np.zeros((3, 2)), tex=None,
                                col=C[t].mean(0), glow=False, tint=None))
    return out


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('-o', '--out', default='previews'); args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
    parts = build(); header(parts, os.path.join(root, 'src', 'BoneWingsData.hpp'))
    g = Model(os.path.join(root, 'assets/models/Skeleton_Cavalry_Rapier.glb'))
    g.pose([a for a in g.j['animations'] if a['name'] == 'Gallop'][0], 0.2)
    horse = g.parts({})
    rows = []
    for yaw in (25, 90, 180):
        frames = [render(horse + posed(parts, ph), yaw, [0, 1.7, 0], 5.6, 520, 420) for ph in (1.57, 0, -1.57)]
        row = Image.new('RGB', (1560, 420))
        for k, f in enumerate(frames): row.paste(f, (520 * k, 0))
        rows.append(row)
    sheet = Image.new('RGB', (1560, 1260))
    for k, r in enumerate(rows): sheet.paste(r, (0, 420 * k))
    sheet.save(os.path.join(args.out, 'cavalry_bone_wings.png'))
    print({n: (len(p[0]), len(p[2])) for n, p in zip(('arm', 'fore', 'hand'), parts)},
          'height', np.ptp(np.vstack([p['P'] for p in horse])[:, 1]))

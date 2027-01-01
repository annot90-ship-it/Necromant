#!/usr/bin/env python3
"""Поднимает поводья Крылатого льва от седла к рукам всадника (меняет GLB на месте, запускать один раз).

Пример:  python3 tools/lion_reins.py assets/models/Winged_Lion_animated.glb
"""
import json, struct, sys
import numpy as np

path = sys.argv[1]
data = bytearray(open(path, 'rb').read())
n = struct.unpack('<I', data[12:16])[0]
J = json.loads(data[20:20 + n]); base = 28 + n


def view(i):
    a = J['accessors'][i]; v = J['bufferViews'][a['bufferView']]
    dt = np.dtype({5121: 'u1', 5123: '<u2', 5126: '<f4'}[a['componentType']])
    k = {'VEC3': 3, 'VEC4': 4}[a['type']]
    assert v.get('byteStride', dt.itemsize * k) == dt.itemsize * k
    o = base + v.get('byteOffset', 0) + a.get('byteOffset', 0)
    return np.frombuffer(data, dt, a['count'] * k, o).reshape(-1, k)   # пишет прямо в data


done = 0
for node in J['nodes']:
    if 'skin' not in node or 'mesh' not in node:
        continue
    prim = J['meshes'][node['mesh']]['primitives'][0]
    at = prim['attributes']
    acc = J['accessors'][at['POSITION']]
    # Поводья: две тонкие трубки от удил (z≈1.04) назад к корпусу (z≈0.27).
    if not (abs(acc['min'][2] - 0.271) < 0.01 and abs(acc['max'][2] - 1.056) < 0.01):
        continue
    V = view(at['POSITION']); side = np.sign(V[:, 0].mean())
    names = [J['nodes'][j].get('name') for j in J['skins'][node['skin']]['joints']]
    torso, head = names.index('Torso'), names.index('Head')
    X = lambda p: np.array([p[0] * side, p[1], p[2]])
    old = [X(p) for p in ((.14, 1.308, 1.040), (.196, 1.183, 1.003), (.268, 1.121, .893), (.322, 1.137, .751),
                          (.337, 1.181, .607), (.307, 1.251, .474), (.239, 1.336, .357), (.126, 1.409, .292))]
    # Новая линия: от тех же удил к кулакам сидящего некроманта.
    p0, p1, p2 = old[0], X((.50, 1.40, .76)), X((.085, 1.60, .43))
    new = lambda s: (1 - s) ** 2 * p0 + 2 * s * (1 - s) * p1 + s * s * p2
    line = []   # (точка старой линии, доля длины)
    seg = [np.linalg.norm(b - a) for a, b in zip(old, old[1:])]; total = sum(seg); acc_len = 0
    for a, b, L in zip(old, old[1:], seg):
        line += [(a + (b - a) * t, (acc_len + L * t) / total) for t in np.linspace(0, 1, 40)]
        acc_len += L
    pts = np.array([p for p, _ in line]); S = np.array([s for _, s in line])
    ji = view(at['JOINTS_0']); W = view(at['WEIGHTS_0'])
    assert W.dtype == np.float32
    for i in range(len(V)):
        k = int(np.argmin(((pts - V[i]) ** 2).sum(1))); s = S[k]
        V[i] = new(s) + (V[i] - pts[k])
        h = float((1 - s) ** 1.5)
        ji[i] = (head, torso, 0, 0); W[i] = (h, 1 - h, 0, 0)
    acc['min'] = [float(x) for x in V.min(0)]; acc['max'] = [float(x) for x in V.max(0)]
    done += 1
assert done == 2, done
js = json.dumps(J, separators=(',', ':')).encode()
js += b' ' * (-len(js) % 4)
rest = bytes(data[20 + n:])
out = struct.pack('<4sII', b'glTF', 2, 20 + len(js) + len(rest)) + struct.pack('<I4s', len(js), b'JSON') + js + rest
open(path, 'wb').write(out)
print('поводья подняты')

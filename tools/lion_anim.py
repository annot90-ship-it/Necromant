#!/usr/bin/env python3
"""Складывает крылья льва на земле и пересобирает клип бега в Winged_Lion_animated.glb.

Пример:  python3 tools/lion_anim.py исходный.glb новый.glb
Запускать на исходной модели. Меши, скелет и крепление крыльев (плечо) не меняются.
"""
import json, struct, sys
import numpy as np

src, dst = sys.argv[1], sys.argv[2]
data = open(src, 'rb').read()
n = struct.unpack('<I', data[12:16])[0]
J = json.loads(data[20:20 + n])
BIN = bytearray(data[28 + n:])
N = J['nodes']
idx = {x['name']: i for i, x in enumerate(N) if x.get('name')}
par = {c: i for i, x in enumerate(N) for c in x.get('children', [])}
NC = {'SCALAR': 1, 'VEC3': 3, 'VEC4': 4}
KEYS = ('translation', 'rotation', 'scale')
DEF = {'translation': [0, 0, 0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]}


def unit(v):
    v = np.asarray(v, float)
    return v / np.linalg.norm(v)


def qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return np.array([aw*bx + ax*bw + ay*bz - az*by, aw*by - ax*bz + ay*bw + az*bx,
                     aw*bz + ax*by - ay*bx + az*bw, aw*bw - ax*bx - ay*by - az*bz])


def qmat(q):
    x, y, z, w = unit(q)
    return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                     [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                     [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]])


def mq(m):
    w = np.sqrt(max(0, 1 + m[0, 0] + m[1, 1] + m[2, 2])) / 2
    x = np.sqrt(max(0, 1 + m[0, 0] - m[1, 1] - m[2, 2])) / 2
    y = np.sqrt(max(0, 1 - m[0, 0] + m[1, 1] - m[2, 2])) / 2
    z = np.sqrt(max(0, 1 - m[0, 0] - m[1, 1] + m[2, 2])) / 2
    x = np.copysign(x, m[2, 1] - m[1, 2])
    y = np.copysign(y, m[0, 2] - m[2, 0])
    z = np.copysign(z, m[1, 0] - m[0, 1])
    return unit([x, y, z, w])


def rx(a):
    return np.array([np.sin(a/2), 0, 0, np.cos(a/2)])


def slerp(a, b, t):
    if np.dot(a, b) < 0:
        b = -b
    return unit(a + (b - a) * t)


def acc(i):
    a = J['accessors'][i]
    v = J['bufferViews'][a['bufferView']]
    k = NC[a['type']]
    o = v.get('byteOffset', 0) + a.get('byteOffset', 0)
    return np.frombuffer(bytes(BIN), '<f4', a['count'] * k, o).reshape(-1, k).astype(float)


def add_acc(arr, typ):
    arr = np.asarray(arr, '<f4')
    while len(BIN) % 4:
        BIN.append(0)
    J['bufferViews'].append({'buffer': 0, 'byteOffset': len(BIN), 'byteLength': arr.nbytes})
    BIN.extend(arr.tobytes())
    a = {'bufferView': len(J['bufferViews']) - 1, 'componentType': 5126, 'count': len(arr), 'type': typ}
    if typ == 'SCALAR':
        a['min'], a['max'] = [float(arr.min())], [float(arr.max())]
    J['accessors'].append(a)
    return len(J['accessors']) - 1


class Clip:
    def __init__(self, a):
        self.a = a
        self.tr = {}
        for c in a['channels']:
            s = a['samplers'][c['sampler']]
            self.tr[(c['target']['node'], c['target']['path'])] = (acc(s['input'])[:, 0], acc(s['output']))
        self.dur = max(t.max() for t, _ in self.tr.values())

    def get(self, node, path, t):
        if (node, path) not in self.tr:
            return np.array(N[node].get(path, DEF[path]), float)
        T, V = self.tr[(node, path)]
        k = int(np.searchsorted(T, t, 'right'))
        if k <= 0:
            return V[0].copy()
        if k >= len(T):
            return V[-1].copy()
        f = (t - T[k-1]) / (T[k] - T[k-1])
        if path == 'rotation':
            return slerp(V[k-1], V[k], f)
        return V[k-1] + (V[k] - V[k-1]) * f

    def put(self, node, path, times, vals):
        if np.ptp(vals, axis=0).max() < 1e-5:  # неподвижной дорожке хватает двух ключей
            times, vals = times[[0, -1]], vals[[0, -1]]
        s = {'input': add_acc(times.reshape(-1, 1), 'SCALAR'), 'interpolation': 'LINEAR',
             'output': add_acc(vals, 'VEC4' if path == 'rotation' else 'VEC3')}
        self.a['samplers'].append(s)
        si = len(self.a['samplers']) - 1
        for c in self.a['channels']:
            if c['target'] == {'node': node, 'path': path}:
                c['sampler'] = si
                return
        self.a['channels'].append({'sampler': si, 'target': {'node': node, 'path': path}})


# ---------------------------------------------------------------- сложенные крылья
def frame(x, up=(0, 1, 0)):
    x = unit(x)
    y = unit(np.array(up, float) - x * np.dot(up, x))
    return np.column_stack([x, y, np.cross(x, y)])


def folded(breath):
    """Позы всех узлов крыла относительно корпуса: {узел: (translation, rotation, scale)}."""
    out = {}
    for side, s in (('L', 1), ('R', -1)):
        sh, el, wr = (idx[f'LionWing{p}.{side}'] for p in ('Shoulder', 'Elbow', 'Wrist'))
        k = 0.84  # в сложенном виде крыло компактнее
        tel = np.array(N[el]['translation'], float)
        twr = np.array(N[wr]['translation'], float)
        dirs = [unit((s*0.13, 0.42 + breath, -0.90)), unit((s*0.02, -0.22, 1.0)),
                unit((-s*0.12, -0.16 + breath*0.5, -1.0))]
        # ось кости (смещение дочернего сустава) должна лечь в направление d
        F = [frame(d) @ frame(t).T for d, t in zip(dirs, (tel, twr, np.array([s, 0, 0])))]
        out[sh] = (np.array(N[sh]['translation'], float), mq(F[0]), np.array([k, k, k]))
        out[el] = (tel, mq(F[0].T @ F[1]), np.ones(3))
        out[wr] = (twr, mq(F[1].T @ F[2]), np.ones(3))
        for bone, R, t in ((sh, F[0], tel), (el, F[1], twr), (wr, F[2], np.array([s*0.56, 0, 0]))):
            for c in N[bone].get('children', []):
                name = N[c].get('name', '')
                if not name.startswith(('WowHumSec', 'WowHumMed', 'WowHumLes', 'WowForSec', 'WowForMed',
                                        'WowForLes', 'WowPri', 'WowAlula')):
                    continue
                p = np.array(N[c].get('translation', [0, 0, 0]), float)
                sc = np.array(N[c].get('scale', [1, 1, 1]), float)
                num = int(name.split('_')[-1]) if name[-1].isdigit() else 0
                layer = 2 if 'Les' in name else 1 if ('Med' in name or 'Alula' in name) else 0
                along = p[0] / t[0]
                out_w = 0.015 + 0.028 * layer + num * 0.002
                up_w = -0.05 + 0.045 * layer
                pos = R @ t * along + np.array([s*out_w, up_w, 0])
                pitch = -0.08 - 0.045 * num if name.startswith('WowPri') else -0.34 + 0.025 * num
                d = unit((-s*(0.18 if name.startswith('WowPri') else 0.06), pitch + breath*0.4, -1.0))
                normal = unit(np.array([s, 0.12, 0]) - d * d[0] * s)
                z = -d
                normal = unit(normal - z * np.dot(normal, z))
                W = np.column_stack([np.cross(normal, z), normal, z])
                out[c] = (R.T @ pos, mq(R.T @ W), sc * np.array([1.25 - (0.06 * num if name.startswith('WowPri') else 0.0), 1.0, (1.38 - 0.14 * num) if name.startswith('WowPri') else 1.0]))
    return out


def smooth(u):
    u = min(1.0, max(0.0, u))
    return u * u * (3 - 2 * u)


def apply_wings(clip, times, weight, flap=0.012, cycles=1):
    poses = [folded(flap * np.sin(2*np.pi*cycles*t/clip.dur)) for t in times]
    for node in poses[0]:
        for p, path in enumerate(KEYS):
            vals = []
            for t, pose in zip(times, poses):
                w = weight(t / clip.dur)
                a = clip.get(node, path, t)
                b = pose[node][p]
                vals.append(slerp(unit(a), b, w) if path == 'rotation' else a + (b - a) * w)
            clip.put(node, path, times, np.array(vals))


# ---------------------------------------------------------------- новый бег
RUN_T = 0.80  # мягкий размашистый бег
STANCE = 0.30  # меньше половины цикла: между диагоналями все лапы в воздухе
LEGS = {  # фаза касания, полушаг, кости (сверху вниз)
    # диагонали: левая передняя + правая задняя, затем правая передняя + левая задняя
    'LH': (0.50, 0.50, ['LegLH_1', 'LegLH_2', 'LegLH_3', 'LegLH_4']),
    'RH': (0.00, 0.50, ['LegRH_1', 'LegRH_2', 'LegRH_3', 'LegRH_4']),
    'LF': (0.00, 0.46, ['LegLF_1', 'LegLF_2', 'LegLF_3']),
    'RF': (0.50, 0.46, ['LegRF_1', 'LegRF_2', 'LegRF_3']),
}


def rest_q(i):
    return np.array(N[i].get('rotation', [0, 0, 0, 1]), float)


def angle_x(q):
    return 2 * np.arctan2(q[0], q[3])


def chain(names):
    """Смещения и углы покоя ноги в плоскости (z, y) от точки крепления."""
    ids = [idx[x] for x in names]
    offs = [np.array(N[i].get('translation', [0, 0, 0]), float) for i in ids]
    ang = [angle_x(rest_q(i)) for i in ids]
    return ids, offs, ang


def fk(offs, ang, eff):
    M = np.eye(3)
    p = np.zeros(3)
    for o, a in zip(offs, ang):
        p = p + M @ o
        M = M @ qmat(rx(a))
    return p + M @ eff, M, p


def pivot_pose(ph):
    # качка дважды за цикл: ниже в середине опоры, выше между диагоналями
    y = 0.86 - 0.02 - 0.085 * np.cos(4*np.pi*(ph - STANCE/2))  # присел — оттолкнулся — завис
    pitch = 0.07 * np.sin(4*np.pi*(ph - 0.08))
    return np.array([0, y, 0]), pitch


def solve_leg(leg, ph, air=False):
    phase, half, names = LEGS[leg]
    ids, offs, rest = chain(names)
    hind = len(ids) == 4
    # точка подошвы в покое
    piv = np.array(N[idx['WingedLionBodyPivot']]['translation'], float)
    root = piv + np.array(N[idx[f'Leg{leg}_0']].get('translation', [0, 0, 0]), float)
    _, M, last = fk(offs, rest, np.zeros(3))
    sole_w = np.array([0, 0.06, (root + last)[2] + 0.04])
    eff = M.T @ (sole_w - root - last)
    home = sole_w.copy()
    u = (ph - phase) % 1.0
    if air:  # в воздухе опоры нет: лапа плывёт по плавной дуге без остановок и рывков
        a = 2*np.pi*u
        z = half * np.cos(a)
        y = 0.16 + 0.14 * np.sin(a - np.pi)
        curl = 0.45 - 0.45 * np.sin(a)
    elif u < STANCE:
        v = u / STANCE
        z, y, curl = half - 2*half*v, 0.0, 0.25 * max(0, v - 0.6) / 0.4
    else:
        v = (u - STANCE) / (1 - STANCE)
        z = -half + 2*half*smooth(v)
        y = (0.34 if hind else 0.40) * np.sin(np.pi*v) ** 0.9
        curl = 0.25 * (1 - smooth(v*3)) + 1.0 * np.sin(np.pi*v) * (1 - 0.6*v)
    target = home + np.array([0, y, z])
    bpos, bp = (piv, 0.0) if air else pivot_pose(ph)
    Rb = qmat(rx(bp))
    local = Rb.T @ (target - bpos) - (root - piv)
    foot_world = sum(rest) + curl
    free = [0, 1, 2] if hind else [0, 1]

    def full(x):
        a = list(rest)
        for k, j in enumerate(free):
            a[j] = x[k]
        a[-1] = foot_world - bp - sum(a[:-1])
        return a

    x = np.array([rest[j] for j in free], float)
    x0 = x.copy()
    wreg = np.array([0.03, 0.05, 0.12])[:len(x)]

    def res(x):
        tip = fk(offs, full(x), eff)[0]
        return np.r_[(tip - local)[1:], wreg * (x - x0)]

    for _ in range(25):
        r = res(x)
        Jm = np.column_stack([(res(x + 1e-4*e) - r) / 1e-4 for e in np.eye(len(x))])
        x = x - np.linalg.solve(Jm.T @ Jm + 2e-3*np.eye(len(x)), Jm.T @ r)
        x = np.clip(x, x0 - 1.25, x0 + 1.25)
    return {i: rx(a) for i, a in zip(ids, full(x))}


def build_run(clip):
    times = np.linspace(0, RUN_T, 33)
    old = clip.dur
    rot = {k: [] for k in list(clip.tr) if k[1] == 'rotation'}
    legs, pos, prot = {}, [], []
    for t in times:
        ph = (t / RUN_T) % 1.0
        bpos, bp = pivot_pose(ph)
        pos.append(bpos)
        prot.append(rx(bp))
        for leg in LEGS:
            for i, q in solve_leg(leg, ph).items():
                legs.setdefault(i, []).append(q)
    # остальные дорожки растягиваем на новую длительность
    for (node, path), _ in list(clip.tr.items()):
        vals = np.array([clip.get(node, path, t / RUN_T * old) for t in times])
        clip.put(node, path, times, vals)
    clip.tr = {}
    clip.__init__(clip.a)
    piv = idx['WingedLionBodyPivot']
    clip.put(piv, 'translation', times, np.array(pos))
    clip.put(piv, 'rotation', times, np.array(prot))
    for i, q in legs.items():
        clip.put(i, 'rotation', times, np.array(q))
    w = 2*np.pi*times/RUN_T
    for name, amp, shift in [('Neck1', -0.07, 0.3), ('Head', -0.035, 0.3)] + \
            [(f'Tail{k}', 0.07 if k < 5 else 0.05, -0.55*k) for k in range(1, 10)]:
        i = idx[name]
        base = rest_q(i)
        clip.put(i, 'rotation', times, np.array([qmul(base, rx(amp*np.sin(a + shift))) for a in w]))
    clip.tr = {}
    clip.__init__(clip.a)


# ---------------------------------------------------------------- сборка
clips = {a['name']: Clip(a) for a in J['animations']}
build_run(clips['Run'])


def keys(c, step=0.1):
    return np.linspace(0, c.dur, int(round(c.dur / step)) + 1)


# в полёте (взмахи и планирование) лев плавно «бежит по воздуху»
for name, cycles in (('Fly', 1), ('Glide', 3)):
    c = clips[name]
    times = np.linspace(0, c.dur, cycles * 32 + 1)
    poses = {}
    for t in times:
        for leg in LEGS:
            for i, q in solve_leg(leg, (t / c.dur * cycles) % 1.0, air=True).items():
                poses.setdefault(i, []).append(q)
    for i, q in poses.items():
        c.put(i, 'rotation', times, np.array(q))
    c.__init__(c.a)

for name, flap, cyc in (('Idle', 0.012, 2), ('Idle_Folded', 0.012, 2), ('Walk', 0.015, 2), ('Run', 0.035, 1)):
    c = clips[name]
    apply_wings(c, keys(c, 0.1 if c.dur > 1 else c.dur / 12), lambda u: 1.0, flap, cyc)
# игра показывает взлёт 0.65 с из 1.3 и посадку 0.55 с из 1.4 — переходы укладываем в это окно
apply_wings(clips['TakeOff'], keys(clips['TakeOff'], 0.05), lambda u: 1 - smooth(u / 0.2), 0)
apply_wings(clips['Land'], keys(clips['Land'], 0.05), lambda u: smooth((u - 0.1) / 0.28), 0)
apply_wings(clips['Summon'], keys(clips['Summon'], 0.08), lambda u: smooth((u - 0.65) / 0.35), 0)
apply_wings(clips['Dismiss'], keys(clips['Dismiss'], 0.08), lambda u: 1 - smooth(u / 0.25), 0)

# выбрасываем отвязанные старые дорожки, чтобы файл не рос
for a in J['animations']:
    used = sorted({c['sampler'] for c in a['channels']})
    for c in a['channels']:
        c['sampler'] = used.index(c['sampler'])
    a['samplers'] = [a['samplers'][i] for i in used]


def refs():
    for m in J['meshes']:
        for p in m['primitives']:
            for k in p['attributes']:
                yield p['attributes'], k
            if 'indices' in p:
                yield p, 'indices'
    for s in J.get('skins', []):
        yield s, 'inverseBindMatrices'
    for a in J['animations']:
        for s in a['samplers']:
            yield s, 'input'
            yield s, 'output'


keep = sorted({o[k] for o, k in refs()})
new_acc = [J['accessors'][i] for i in keep]
for o, k in list(refs()):
    o[k] = keep.index(o[k])
J['accessors'] = new_acc
views = sorted({a['bufferView'] for a in new_acc} | {im['bufferView'] for im in J.get('images', []) if 'bufferView' in im})
out = bytearray()
new_views = []
for i in views:
    v = dict(J['bufferViews'][i])
    o = v.get('byteOffset', 0)
    while len(out) % 4:
        out.append(0)
    v['byteOffset'] = len(out)
    out.extend(BIN[o:o + v['byteLength']])
    new_views.append(v)
for a in new_acc:
    a['bufferView'] = views.index(a['bufferView'])
for im in J.get('images', []):
    if 'bufferView' in im:
        im['bufferView'] = views.index(im['bufferView'])
J['bufferViews'] = new_views
while len(out) % 4:
    out.append(0)
J['buffers'] = [{'byteLength': len(out)}]
js = json.dumps(J, separators=(',', ':')).encode()
js += b' ' * (-len(js) % 4)
open(dst, 'wb').write(struct.pack('<4sII', b'glTF', 2, 28 + len(js) + len(out)) +
                      struct.pack('<I4s', len(js), b'JSON') + js + struct.pack('<I4s', len(out), b'BIN\0') + out)
print('готово:', dst)

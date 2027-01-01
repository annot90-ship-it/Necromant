#!/usr/bin/env python3
"""Replaces forward-flight leg animations (Fly, Glide) in Winged_Lion_animated.glb
with a single WoW MoP Jewelcrafting Panther-style feline sky-gallop stride.

Preserves all wing, feather, body pivot, tail, neck, head, rider, mesh, and texture
data unchanged, and garbage-collects the replaced old paddling leg tracks so only
one forward-flight leg animation exists in the file.

Usage:
    python3 tools/lion_fly_legs.py assets/models/Winged_Lion_animated.glb
"""
import json
import math
import struct
import sys

# Staggered big-cat transverse gallop (WoW MoP Jeweled Onyx Panther sky-run feel):
# Front pair leads slightly staggered; hind pair drives with tight coil + full leap extension.
PHASES = {
    "LF": 0.00,
    "RF": 0.18,
    "LH": 0.50,
    "RH": 0.68,
}

# Anatomic rotX keyframes (degrees) relative to vertical DOWN (0 deg).
# Sign convention for this rig: negative rotX swings forward (+Z), positive swings back (-Z).
FRONT_KF = [
    (0.00, (-28.0, -14.0,  24.0)),  # Full forward reach, paw extended gracefully ahead
    (0.15, (  0.0, -14.0,  14.0)),  # Sweeping downward catching air
    (0.30, ( 22.0, -12.0,  10.0)),  # Powerful mid-drive straight under chest
    (0.48, ( 46.0, -10.0,  26.0)),  # Full rear push-off trailing behind chest
    (0.65, ( 48.0, -82.0, 104.0)),  # Crisp feline tuck/fold, wrist curled cleanly back
    (0.82, (  8.0, -56.0,  56.0)),  # Smooth uncurling swing forward under nose
]

HIND_KF = [
    (0.00, (-60.0,  84.0, -30.0,  12.0)),  # Coiled forward under belly/flank
    (0.16, (-32.0,  46.0, -28.0,  10.0)),  # Uncoiling downward
    (0.34, (  6.0,  22.0, -26.0,  12.0)),  # Mid power push past vertical
    (0.52, ( 34.0,  14.0, -18.0,  36.0)),  # Full leaping panther rear extension
    (0.68, (  4.0,  74.0, -76.0,  64.0)),  # Authentic cat hock curl & high recovery lift
    (0.84, (-46.0,  96.0, -52.0,  32.0)),  # Knee surging forward into next bound
]

LEG_BONES = {
    "LF": ["LegLF_1", "LegLF_2", "LegLF_3"],
    "RF": ["LegRF_1", "LegRF_2", "LegRF_3"],
    "LH": ["LegLH_1", "LegLH_2", "LegLH_3", "LegLH_4"],
    "RH": ["LegRH_1", "LegRH_2", "LegRH_3", "LegRH_4"],
}

# Only forward-flight clips get the running-on-air leg stride; Hover/TakeOff/Land/ground stay untouched.
FLIGHT_CLIP_CYCLES = {
    "Fly": 1,    # 1.0 s -> 1 sweeping panther stride per wingbeat
    "Glide": 4,  # 4.0 s -> 4 identical continuous strides while gliding forward
}

SAMPLES_PER_CYCLE = 32


def catmull_periodic(kf, u):
    n = len(kf)
    u = u % 1.0
    seg = n - 1
    for i in range(n):
        if u >= kf[i][0]:
            seg = i

    def get(idx):
        uu, vv = kf[idx % n]
        if idx < 0:
            uu -= 1.0
        elif idx >= n:
            uu += 1.0
        return uu, vv

    u0, p0 = get(seg - 1)
    u1, p1 = get(seg)
    u2, p2 = get(seg + 1)
    u3, p3 = get(seg + 2)
    du = max(1e-6, u2 - u1)
    t = (u - u1) / du
    t2 = t * t
    t3 = t2 * t
    h00 = 2 * t3 - 3 * t2 + 1
    h10 = t3 - 2 * t2 + t
    h01 = -2 * t3 + 3 * t2
    h11 = t3 - t2
    out = []
    for k in range(len(p1)):
        m1 = 0.5 * ((p2[k] - p1[k]) / du + (p1[k] - p0[k]) / max(1e-6, u1 - u0)) * du
        m2 = 0.5 * ((p3[k] - p2[k]) / max(1e-6, u3 - u2) + (p2[k] - p1[k]) / du) * du
        out.append(h00 * p1[k] + h10 * m1 + h01 * p2[k] + h11 * m2)
    return out


def deg_to_rx_quat(deg):
    r = math.radians(deg) * 0.5
    return (math.sin(r), 0.0, 0.0, math.cos(r))


def read_glb(path):
    raw = open(path, "rb").read()
    magic, version, total = struct.unpack_from("<4sII", raw, 0)
    assert magic == b"glTF" and version == 2, f"Unsupported GLB header in {path}"
    json_len, json_type = struct.unpack_from("<II", raw, 12)
    assert json_type == 0x4E4F534A
    J = json.loads(raw[20:20 + json_len].decode("utf-8"))
    bin_off = 20 + json_len
    bin_len, bin_type = struct.unpack_from("<II", raw, bin_off)
    assert bin_type == 0x004E4942
    BIN = bytearray(raw[bin_off + 8:bin_off + 8 + bin_len])
    return J, BIN


def acc_max(J, BIN, acc_idx):
    a = J["accessors"][acc_idx]
    v = J["bufferViews"][a["bufferView"]]
    o = v.get("byteOffset", 0) + a.get("byteOffset", 0)
    vals = struct.unpack_from(f"<{a['count']}f", BIN, o)
    return max(vals)


def add_acc(J, BIN, flat_floats, count, typ):
    while len(BIN) % 4:
        BIN.append(0)
    raw = struct.pack(f"<{len(flat_floats)}f", *flat_floats)
    J["bufferViews"].append({
        "buffer": 0,
        "byteOffset": len(BIN),
        "byteLength": len(raw),
    })
    BIN.extend(raw)
    acc = {
        "bufferView": len(J["bufferViews"]) - 1,
        "componentType": 5126,
        "count": count,
        "type": typ,
    }
    if typ == "SCALAR":
        acc["min"] = [float(min(flat_floats))]
        acc["max"] = [float(max(flat_floats))]
    J["accessors"].append(acc)
    return len(J["accessors"]) - 1


def iter_accessor_refs(J):
    for m in J.get("meshes", []):
        for p in m.get("primitives", []):
            for k in p.get("attributes", {}):
                yield p["attributes"], k
            if "indices" in p:
                yield p, "indices"
            for tgt in p.get("targets", []):
                for k in tgt:
                    yield tgt, k
    for s in J.get("skins", []):
        if "inverseBindMatrices" in s:
            yield s, "inverseBindMatrices"
    for a in J.get("animations", []):
        for s in a.get("samplers", []):
            yield s, "input"
            yield s, "output"


def gc_glb(J, BIN):
    # Remove unused samplers per animation
    for a in J["animations"]:
        used = sorted({c["sampler"] for c in a["channels"]})
        remap = {old: new for new, old in enumerate(used)}
        a["samplers"] = [a["samplers"][i] for i in used]
        for c in a["channels"]:
            c["sampler"] = remap[c["sampler"]]

    # Remove unused accessors
    keep_acc = sorted({obj[k] for obj, k in iter_accessor_refs(J)})
    acc_remap = {old: new for new, old in enumerate(keep_acc)}
    new_accs = [J["accessors"][i] for i in keep_acc]
    for obj, k in list(iter_accessor_refs(J)):
        obj[k] = acc_remap[obj[k]]
    J["accessors"] = new_accs

    # Remove unused bufferViews and repack BIN tightly
    keep_bvs = sorted(
        {a["bufferView"] for a in J["accessors"] if "bufferView" in a}
        | {im["bufferView"] for im in J.get("images", []) if "bufferView" in im}
    )
    bv_remap = {old: new for new, old in enumerate(keep_bvs)}
    new_bin = bytearray()
    new_bvs = []
    for old in keep_bvs:
        bv = dict(J["bufferViews"][old])
        old_off = bv.get("byteOffset", 0)
        while len(new_bin) % 4:
            new_bin.append(0)
        bv["byteOffset"] = len(new_bin)
        new_bin.extend(BIN[old_off:old_off + bv["byteLength"]])
        new_bvs.append(bv)
    while len(new_bin) % 4:
        new_bin.append(0)
    for a in J["accessors"]:
        if "bufferView" in a:
            a["bufferView"] = bv_remap[a["bufferView"]]
    for im in J.get("images", []):
        if "bufferView" in im:
            im["bufferView"] = bv_remap[im["bufferView"]]
    J["bufferViews"] = new_bvs
    J["buffers"] = [{"byteLength": len(new_bin)}]
    return new_bin


def write_glb(path, J, BIN):
    js = json.dumps(J, separators=(",", ":")).encode("utf-8")
    pad = (-len(js)) % 4
    if pad:
        js += b" " * pad
    total = 12 + 8 + len(js) + 8 + len(BIN)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<I4s", len(js), b"JSON"))
        f.write(js)
        f.write(struct.pack("<I4s", len(BIN), b"BIN\x00"))
        f.write(BIN)


def main():
    if len(sys.argv) < 2:
        print("Usage: python3 tools/lion_fly_legs.py <Winged_Lion_animated.glb> [output.glb]")
        sys.exit(1)
    src = sys.argv[1]
    dst = sys.argv[2] if len(sys.argv) >= 3 else src

    J, BIN = read_glb(src)
    node_idx = {n.get("name"): i for i, n in enumerate(J["nodes"]) if n.get("name")}
    all_leg_nodes = {node_idx[b] for bones in LEG_BONES.values() for b in bones}

    for clip_name, cycles in FLIGHT_CLIP_CYCLES.items():
        anim = next((a for a in J["animations"] if a.get("name") == clip_name), None)
        if anim is None:
            raise RuntimeError(f"Animation clip '{clip_name}' not found in {src}")
        dur = max(acc_max(J, BIN, anim["samplers"][c["sampler"]]["input"]) for c in anim["channels"])
        n_keys = cycles * SAMPLES_PER_CYCLE + 1
        times = [dur * k / (n_keys - 1) for k in range(n_keys)]
        times_acc = add_acc(J, BIN, times, n_keys, "SCALAR")

        # Keep every non-leg channel (wings, feathers, body pivot, tail, neck, head, rider) verbatim.
        kept_channels = [
            c for c in anim["channels"]
            if not (c["target"]["node"] in all_leg_nodes and c["target"]["path"] == "rotation")
        ]

        replaced = 0
        for leg, bones in LEG_BONES.items():
            kf = HIND_KF if len(bones) == 4 else FRONT_KF
            phase = PHASES[leg]
            tracks = [[] for _ in bones]
            for t in times:
                u = (t / dur * cycles + phase) % 1.0
                angs = catmull_periodic(kf, u)
                for j, deg in enumerate(angs):
                    tracks[j].extend(deg_to_rx_quat(deg))
            # Enforce exact loop closure on the final frame (avoid 1e-7 float wrap mismatch).
            for j in range(len(bones)):
                tracks[j][-4:] = tracks[j][:4]
                out_acc = add_acc(J, BIN, tracks[j], n_keys, "VEC4")
                anim["samplers"].append({
                    "input": times_acc,
                    "interpolation": "LINEAR",
                    "output": out_acc,
                })
                kept_channels.append({
                    "sampler": len(anim["samplers"]) - 1,
                    "target": {"node": node_idx[bones[j]], "path": "rotation"},
                })
                replaced += 1

        anim["channels"] = kept_channels
        print(f"Updated '{clip_name}': dur={dur:.3f}s, cycles={cycles}, keys={n_keys}, replaced_leg_channels={replaced}")

    new_bin = gc_glb(J, BIN)
    write_glb(dst, J, new_bin)
    print(f"Saved: {dst} ({len(new_bin)} bin bytes)")


if __name__ == "__main__":
    main()
